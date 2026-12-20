import Foundation

// Wire values are numbers only. Never keep message text, command arguments or account identifiers.
private let absent = Int(UInt32.max)
private let noSlot = [0, 0, 0, absent, absent, 0, 0]
private let noQuota = [Int](repeating: absent, count: 6)
private let noData = noQuota + noSlot + noSlot + noSlot + [0, 0, 0]

private struct Limit: Decodable {
    let used_percent: Double?
    let window_minutes: Int?
    let resets_at: Int?
    func snapshot(_ current: Int) -> [Int]? {
        guard let used = used_percent, 0...100 ~= used,
              let minutes = window_minutes, (1..<absent).contains(minutes),
              let reset = resets_at, (current..<absent).contains(reset), reset > current else { return nil }
        return [Int((100 - used).rounded()), minutes, reset]
    }
}
private struct Limits: Decodable {
    let limit_id: String?
    let primary, secondary: Limit?
    func snapshot(_ current: Int) -> [Int] {
        var result = [primary, secondary].compactMap { $0?.snapshot(current) }.sorted { $0[1] < $1[1] }.flatMap { $0 }
        if result.count < 6 { result += Array(noQuota.prefix(6-result.count)) }
        return result
    }
}
private struct Usage: Decodable { let output_tokens: Int? }
private struct Event: Decodable {
    struct Payload: Decodable {
        let type, turn_id, root_turn_id: String?
        let started_at: Int?
        let turn_token_usage: Usage?
        let rate_limits: Limits?
    }
    let type, timestamp: String
    let payload: Payload
}
private struct Header: Decodable {
    struct Meta: Decodable { let parent_thread_id, agent_path, source: String? }
    let type: String
    let payload: Meta
}
private struct Snapshot {
    var id: Int, state: Int, started: Int, stamp: Int, speed = absent, output = absent, kind = 0, ms = 0
    func fields(_ now: Int) -> [Int] {
        let end = [5, 6].contains(state) ? stamp : now
        let elapsed = started > 0 ? max(0, end-started) : absent
        return [id, state, elapsed, speed, output, stamp, kind]
    }
}
private struct Burst: Codable {
    let ms: Int
    let tokens: Int
    let speed10: Int
}
private let decoder = JSONDecoder()
private let iso: ISO8601DateFormatter = {
    let f = ISO8601DateFormatter()
    f.formatOptions = [.withInternetDateTime, .withFractionalSeconds]
    return f
}()

// One cursor per main session. We read complete lines, keeping neither message bodies nor partial lines.
private final class Rollout {
    let url: URL
    let alias: Int
    var pos: UInt64 = 0
    var inode: UInt64 = 0
    var valid: Bool?
    var task: Snapshot?
    var quota: Limits?
    var quotaStamp = 0
    var turn = ""
    var previousMS: Int?
    var capture: ((Burst)->Void)?
    var starts: (()->Void)?

    init(_ url: URL, _ id: Int) { self.url=url; alias=id }
    func consume(_ bytes: Data, events: Bool, limits: Bool) {
        // Trusted schema markers only. Skip instructions, chat messages, reasoning and tools before JSON decoding.
        let prefix = bytes.prefix(220)
        let record = prefix.range(of: Data(#""type":"token_usage_record""#.utf8)) != nil
        guard (events && record) || (prefix.range(of: Data(#""type":"event_msg""#.utf8)) != nil &&
            ((limits && prefix.range(of: Data(#""type":"token_count""#.utf8)) != nil) ||
            (events && ["task_started","task_complete","turn_aborted","approval_request"].contains { prefix.range(of: Data(("\"type\":\"" + $0 + "\"").utf8)) != nil }))) else { return }
        guard let e = try? decoder.decode(Event.self, from:bytes),
              let time = iso.date(from:e.timestamp) else { return }
        let ms = Int((time.timeIntervalSince1970 * 1000).rounded()), stamp = ms/1000
        guard (1..<absent).contains(stamp) else { return }
        let p = e.payload
        if e.type == "event_msg", p.type == "token_count", limits, let q = p.rate_limits,
           q.limit_id == nil || q.limit_id == "codex" {
            quota = q
            quotaStamp = stamp
            return
        }
        guard events, let t=p.turn_id, !t.isEmpty, p.root_turn_id == nil || p.root_turn_id == t else { return }
        if e.type == "event_msg" {
            if p.type == "task_started" {
                turn=t; previousMS=nil
                task=Snapshot(id:alias,state:7,started:p.started_at ?? stamp,stamp:stamp)
                starts?()
            } else if t == turn, p.type == "task_complete" || p.type == "turn_aborted" {
                task?.state = p.type == "task_complete" ? 5 : 6
                task?.stamp = stamp
                task?.speed = absent; task?.kind=0; task?.ms=0; previousMS=nil
            } else if p.type == "approval_request", t == turn {
                task?.state=8; task?.stamp=stamp; task?.speed=absent; task?.kind=0; task?.ms=0; previousMS=nil
            }
            return
        }
        guard e.type == "token_usage_record", let count=p.turn_token_usage?.output_tokens,
              (0..<absent).contains(count) else { return }
        if t != turn || task == nil {
            turn=t; previousMS=nil
            task=Snapshot(id:alias,state:7,started:0,stamp:stamp)
            starts?()
        }
        guard var entry=task, entry.state != 5, entry.state != 6 else { return }
        if let prev=previousMS, entry.output != absent {
            guard ms>prev, count != entry.output else {return}
            let interval=ms-prev, delta=count-entry.output
            // Explicit interval throughput. Do not invent per-second points between records.
            if delta>0 && interval>=100 && interval<=600_000 {
                let deci = Int((Double(delta)*10000.0 / Double(interval)).rounded())
                if deci < absent {
                    entry.speed=deci; entry.kind=3; entry.ms=interval
                    capture?(Burst(ms:interval,tokens:delta,speed10:deci))
                }
            } else {entry.speed=absent;entry.kind=0;entry.ms=0}
        }
        previousMS=ms
        entry.state=7; entry.stamp=stamp; entry.output=count
        task=entry
    }
    func read(events: Bool, limits: Bool, full: Bool=false) {
        guard let a=try? FileManager.default.attributesOfItem(atPath:url.path),
              a[.type] as? FileAttributeType == .typeRegular, let size=a[.size] as? UInt64,
              let ino=a[.systemFileNumber] as? UInt64 else { return }
        if inode != ino || size<pos {pos=0; valid=nil; inode=ino; task=nil; quota=nil; quotaStamp=0; turn=""; previousMS=nil}
        guard size>pos, valid != false, let fd=try? FileHandle(forReadingFrom:url) else {return}
        defer {try? fd.close()}
        do {
            if valid == nil {
                guard let block = try fd.read(upToCount:256*1024), let end=block.firstIndex(of:10) else { return }
                // Child sessions may contain a copied prefix of their parent. Reject the whole file.
                guard let h=try? decoder.decode(Header.self,from:block[..<end]), h.type=="session_meta",
                      h.payload.parent_thread_id==nil, h.payload.agent_path==nil, h.payload.source != nil else {
                    valid=false; return
                }
                valid=true
                pos=UInt64(end)+1
            }
            var skip=false
            if !full && size-pos>2*1024*1024 {
                pos=size-2*1024*1024; skip=true
                previousMS=nil; task=nil; turn=""
            }
            try fd.seek(toOffset:pos)
            var unconsumed=Data()
            while let data=try fd.read(upToCount:128*1024), !data.isEmpty {
                var start=data.startIndex
                while let end=data[start...].firstIndex(of:10) {
                    if !skip && unconsumed.count+end-start<=96*1024 {
                        unconsumed.append(data[start..<end])
                        consume(unconsumed,events:events,limits:limits)
                    }
                    pos+=UInt64(end-start+1)
                    unconsumed.removeAll(keepingCapacity:true); skip=false; start=end+1
                }
                let tail = data[start...]
                if unconsumed.count+tail.count>96*1024 {skip=true}
                if !skip {unconsumed.append(tail)}
                pos+=UInt64(tail.count)
            }
            if !skip {pos-=UInt64(unconsumed.count)}
        } catch { return }
    }
}

// An opt-in official stream adapter drops only a numeric, short-lived snapshot here.
private struct LiveFeed: Decodable {
    let stamp, started, kind, state, speed10, output, ms: Int
    static func read(_ now:Int) -> Snapshot? {
        // Darwin Foundation does not always follow TMPDIR. Match Python's tempfile selection
        // when the user explicitly chooses a private directory for both processes.
        let fm=FileManager.default,env=ProcessInfo.processInfo.environment
        let override=["TMPDIR","TEMP","TMP"].compactMap { env[$0] }.first {
            $0.hasPrefix("/") && fm.isWritableFile(atPath:$0) && (try? URL(fileURLWithPath:$0).resourceValues(forKeys:[.isDirectoryKey]).isDirectory) == true
        }
        let root=override.map{URL(fileURLWithPath:$0,isDirectory:true)} ?? fm.temporaryDirectory
        let directory=root.appendingPathComponent("qiguang-codex-\(getuid())",isDirectory:true)
        var st=stat()
        guard lstat(directory.path,&st)==0, st.st_mode & S_IFMT == S_IFDIR,
              st.st_uid==getuid(),st.st_mode & 0o077==0 else {return nil}
        let url=directory.appendingPathComponent("sample.json")
        guard let a=try? FileManager.default.attributesOfItem(atPath:url.path),
              a[.type] as? FileAttributeType == .typeRegular, a[.ownerAccountID] as? UInt32 == getuid(),
              (a[.size] as? Int ?? 5000) < 1024, let bytes=try? Data(contentsOf:url),
              let f=try? decoder.decode(Self.self,from:bytes), f.stamp<=now+1, f.stamp>now-(f.kind==2 ? 60:4),
              (1...now+1).contains(f.started), f.started<=f.stamp,
              (0...absent).contains(f.output), (0...absent).contains(f.speed10),
              (0...600000).contains(f.ms), (0...2).contains(f.kind), (0...9).contains(f.state),
              (f.kind == 0 && f.speed10==absent || f.kind>0 && f.speed10<absent && f.ms>0) else {return nil}
        return Snapshot(id:9999,state:f.state,started:f.started,stamp:f.stamp,speed:f.speed10,output:f.output,kind:f.kind,ms:f.ms)
    }
}

private final class Scanner {
    var files=[URL:Rollout]()
    var discovered=0
    var nextID=1
    // Accessed only on the scanner queue. O_EVTONLY neither consumes data nor holds a
    // deleted rollout open. Events are merged while an append is still in progress.
    private var watches=[URL:(inode:UInt64,source:DispatchSourceFileSystemObject)]()
    private var noticeQueued=false
    private var nextNotice=DispatchTime.now()
    deinit { for w in watches.values {w.source.cancel()} }
    private func notice(_ queue:DispatchQueue,_ changed:@escaping ()->Void) {
        guard !noticeQueued else {return}
        noticeQueued=true
        let when=max(DispatchTime.now() + .milliseconds(12),nextNotice)
        queue.asyncAfter(deadline:when) { [weak self] in
            guard let self=self else{return}
            self.noticeQueued=false
            self.nextNotice = .now() + .milliseconds(65)
            changed()
        }
    }
    func watch(_ queue:DispatchQueue,_ changed:@escaping ()->Void) {
        let active=files.values.filter{$0.valid==true}.sorted {
            let l=$0.task?.stamp ?? 0,r=$1.task?.stamp ?? 0
            return l==r ? $0.alias<$1.alias : l>r
        }.prefix(3)
        for (url,w) in watches where !active.contains(where:{$0.url==url && $0.inode==w.inode}) {
            w.source.cancel()
            watches.removeValue(forKey:url)
        }
        for file in active where watches[file.url]==nil {
            let url=file.url
            let fd=open(url.path,O_EVTONLY | O_CLOEXEC | O_NOFOLLOW)
            guard fd>=0 else {continue}
            let source=DispatchSource.makeFileSystemObjectSource(fileDescriptor:fd,
                  eventMask:[.extend,.write,.rename,.delete,.revoke], queue:queue)
            source.setCancelHandler { close(fd) }
            source.setEventHandler { [weak self] in
                guard let self=self,let w=self.watches[url] else {return}
                if !w.source.data.intersection([.rename,.delete,.revoke]).isEmpty {
                    self.watches.removeValue(forKey:url)?.source.cancel()
                    self.discovered=0
                }
                self.notice(queue,changed)
            }
            watches[url]=(file.inode,source)
            source.resume()
            // Cover the gap between the first tail read and subscribing.
            var st=stat()
            if fstat(fd,&st)==0 && (st.st_ino != file.inode || st.st_size != file.pos) {
                notice(queue,changed)
            }
        }
    }
    let base: URL
    let filter: String?
    init() {
        let env=ProcessInfo.processInfo.environment
        let home=env["CODEX_HOME"].map {URL(fileURLWithPath:$0)} ?? FileManager.default.homeDirectoryForCurrentUser.appendingPathComponent(".codex")
        base=home.appendingPathComponent("sessions")
        filter=env["CODEX_THREAD_ID"].flatMap { UUID(uuidString:$0) == nil ? nil:$0 }
    }
    func discover(_ now:Int){
        if now-discovered < 5 && now>=discovered {return}
        discovered=now
        let fm=FileManager.default
        let df=DateFormatter();df.locale=Locale(identifier:"en_US_POSIX"); df.dateFormat="yyyy/MM/dd"
        let keys:Set<URLResourceKey>=[.contentModificationDateKey,.isRegularFileKey,.isSymbolicLinkKey]
        var filesByDate=[(URL,TimeInterval)]()
        for d in 0..<14 {
            let path=base.appendingPathComponent(df.string(from:Date(timeIntervalSince1970:Double(now-86400*d))))
            guard let list=try? fm.contentsOfDirectory(at:path,includingPropertiesForKeys:Array(keys),options:[.skipsHiddenFiles]) else {continue}
            for url in list where url.pathExtension=="jsonl" && url.lastPathComponent.hasPrefix("rollout-") {
                if let thread=filter, !url.lastPathComponent.hasSuffix(thread+".jsonl") {continue}
                guard let r=try? url.resourceValues(forKeys:keys), r.isRegularFile==true,r.isSymbolicLink==false,
                    let modified=r.contentModificationDate?.timeIntervalSince1970,modified>Double(now-86400) else {continue}
                filesByDate.append((url,modified))
            }
        }
        var fresh=[URL:Rollout]()
        for (url,_) in filesByDate.sorted(by:{$0.1>$1.1}).prefix(14) {
            if let f = files[url] {fresh[url]=f}
            else {fresh[url]=Rollout(url,nextID);nextID=(nextID%9998)+1}
        }
        files=fresh
    }
    func snapshot(events: Bool, limits: Bool, now:Int)->([Int],String){
        discover(now)
        for f in files.values { f.read(events:events,limits:limits) }
        let quota = limits ? files.values.max(by:{$0.quotaStamp<$1.quotaStamp})?.quota?.snapshot(now) ?? noQuota : noQuota
        var slots = events ? files.values.compactMap { $0.task }.filter { $0.stamp<=now+2 && $0.stamp>now-86400 }.sorted { $0.stamp>$1.stamp } : []
        if events, let stream=LiveFeed.read(now) { slots=[stream] }
        var body=quota
        var intervals=[Int]()
        for i in 0..<3 {
            if i<slots.count {
                var task=slots[i]
                if task.kind==3 && now-task.stamp>120 {task.kind=0; task.speed=absent;task.ms=0}
                body+=task.fields(now); intervals.append(task.ms)
            } else {body+=noSlot;intervals.append(0)}
        }
        let kind=body[12]
        let text = !events ? "任务已关闭" : slots.isEmpty ? "未读取到事件" :
            kind==1 ? "文本流估算" : kind==2 ? "请求均速" : kind==3 ? "本机区间均速" :
            [5,6].contains(body[7]) ? "本轮已结束" : "等待用量事件"
        return (body+intervals,text + (limits ? (quota[0]==absent ? " · 暂无额度" : " · 已读额度") : ""))
    }
}

// The menu and transport call this object only on the main queue. Tail I/O never blocks them.
final class CodexSource {
    private let queue = DispatchQueue(label:"net.qiguang.codex",qos:.utility)
    private var generation=0
    private var pending=false, enabled=false
    private var refresh:DispatchSourceTimer?
    private var scanner:Scanner?
    private var fields=noData
    // Set before start(). The first snapshot unblocks initial display. Subsequent
    // notifications are for new local cumulative usage only, never stream estimates.
    var onPush:(()->Void)?
    private var initial=true
    var includeEvents=true { didSet { if oldValue != includeEvents { reset() } } }
    var includeLimits=true { didSet { if oldValue != includeLimits { reset() } } }
    private(set) var status="未启用"
    private func reset(){
        generation+=1; pending=false;initial=true;fields=noData; status="未启用"
        refresh?.cancel()
        refresh=nil
        scanner=enabled && (includeEvents || includeLimits) ? Scanner():nil
        guard scanner != nil else {return}
        let timer=DispatchSource.makeTimerSource(queue:.main)
        let period = onPush == nil ? 500 : 1000
        timer.schedule(deadline:.now()+0.45,repeating:.milliseconds(period),leeway:.milliseconds(40))
        timer.setEventHandler {[weak self] in self?.load()}
        refresh=timer
        timer.resume()
        load()
    }
    private func load(){
        guard let scanner=scanner, !pending else {return}
        let g=generation, events=includeEvents, limits=includeLimits, watching=includeEvents && onPush != nil
        let worker=queue
        pending=true
        queue.async {[weak self] in
            let snap=scanner.snapshot(events:events,limits:limits,now:Int(Date().timeIntervalSince1970))
            if watching {
                scanner.watch(worker) { [weak self] in
                    DispatchQueue.main.async { [weak self] in
                        guard let self=self, self.generation==g else {return}
                        self.load()
                    }
                }
            }
            DispatchQueue.main.async {[weak self] in
                guard let self=self, self.generation==g else {return}
                let push = watching && (self.initial || Self.newUsage(self.fields,snap.0))
                self.fields=snap.0;self.status=snap.1;self.pending=false
                self.initial=false
                if push {self.onPush?()}
            }
        }
    }
    private static func newUsage(_ old:[Int],_ new:[Int])->Bool {
        let slots=[6,13,20]
        for i in slots where (1...9998).contains(new[i]) && new[i+4] != absent {
            if !slots.contains(where:{old[$0]==new[i] && old[$0+4]==new[i+4]}) {return true}
        }
        return false
    }
    func start(){if !enabled {enabled=true; reset()}}
    func stop(){enabled=false;reset()}
    func sample()->[Int]{fields}
    static func runCLI()->Bool {
        let args=CommandLine.arguments
        guard args.contains("--codex-probe") else {return false}
        let scanner=Scanner()
        if args.contains("--intervals") {
            guard scanner.filter != nil else { print("请选择当前 Codex 线程后读取区间。"); return true }
            scanner.discover(Int(Date().timeIntervalSince1970))
            var samples:[Burst]=[]
            if let file=scanner.files.values.first {
                file.starts={samples.removeAll()}
                file.capture={samples.append($0)}
                file.read(events:true,limits:false,full:true)
            }
            print("sample,interval_ms,output_delta,speed_x10")
            for (index,item) in samples.enumerated() {
                print("\(index+1),\(item.ms),\(item.tokens),\(item.speed10)")
            }
            return true
        }
        let sample=scanner.snapshot(events:true,limits:true,now:Int(Date().timeIntervalSince1970))
        let x=sample.0
        print("Codex \(sample.1) | state=\(x[7]) speed_kind=\(x[12]) speed_x10=\(x[9]) window_ms=\(x[27]) output=\(x[10])")
        return true
    }
}
