import Foundation
import Darwin
import CryptoKit

final class Bench {
    private let args=Array(CommandLine.arguments.dropFirst())
    private let source=CodexSource(), sampler=MacSampler()
    private var sent=0, got=0, shown=0, next=0.0, first=true
    private var result:Int32?
    private var session:LinkSession!
    private var options=SourceOptions()
    private var rounds=1,interval=1.0
    private var deadline=0.0, started=0.0
    private var latest=""
    private var reading=false
    private var push=false, queued=false
    private var probing=false, ping=false, probeFailures=0
    private var cpuTime:[UInt64:UInt64]=[:]
    private func probe(_ command:ControlCommand,reply:@escaping (CommandStatus)->Void) {
        guard command.action==(ping ? MacAction.ping:.readVolume),command.arg==0 else {reply(.disabled);return}
        let start=DispatchTime.now().uptimeNanoseconds
        let status:CommandStatus=ping || OutputAudio()?.percent != nil ? .ok:.unavailable
        cpuTime[command.seq]=(DispatchTime.now().uptimeNanoseconds-start)/1000
        sent+=1
        reply(status)
    }
    private func measured(_ seq:UInt64,_ code:Int,_ elapsed:Int){
        guard let host=cpuTime.removeValue(forKey:seq) else {return}
        got+=1
        if code != 0 {probeFailures+=1}
        print("\(seq),\(session.endpoint.kind.rawValue),\(ping ? "ping":"volume"),\(elapsed),\(code),\(host)")
        fflush(stdout)
        if got==rounds {result=probeFailures==0 ? 0:3}
    }
    private func arg(_ k:String)->String?{
        guard let i=args.firstIndex(of:k), args.indices.contains(i+1),!args[i+1].hasPrefix("--") else{return nil}
        return args[i+1]
    }
    private func log(_ text:String) { FileHandle.standardError.write(Data((text+"\n").utf8)) }
    private func status(_ s:String){if latest != s {log(s); latest=s}}
    private func measure(_ r:Receipt){
        got+=1
        if r.error==0 && r.app != 0 { shown+=1 }
        if args.contains("--csv"){
            let f=r.fields
            let fields=[String(r.seq),session.endpoint.kind.rawValue,String(r.app),String(r.elapsed),String(r.display),String(r.error)]
            let data=[f[1],f[22],f[24],f[25],f[27],f[42]].map{String(UInt32(exactly:$0) ?? UInt32.max)}
            print((fields+data).joined(separator:","))
        }else{print("ack seq=\(r.seq) app=\(r.app) rtt_us=\(r.elapsed) display_us=\(r.display) err=\(r.error)")}
        fflush(stdout)
        if got==rounds {result=0}
        if reading && Dashboard(rawValue:session.app)?.usesCodex != true {source.stop(); reading=false; queued=false}
        if queued && result==nil && !session.awaitingLatest {step()}
    }
    private func step(){
        let now=ProcessInfo.processInfo.systemUptime
        if now>=deadline {result=2;log("timeout");return}
        if !session.ready {
            if now>=next {next=now+0.6;session.hello()}
            return
        }
        if first {
            first=false
            log("authenticated transport=\(session.endpoint.kind.rawValue) app=\(session.app) has_ip=\(!session.ip.isEmpty)")
            if rounds==0 {result=0;return}
            next=now
        }
        if probing {
            guard now>=next else {return}
            next=now+1.9
            do {try session.publish(ControlState(enabled:true,bench:true,ping:ping))}
            catch {log(error.localizedDescription);result=2}
            return
        }
        if sent>=rounds {
            if now>next+3 {result=2}
            return
        }
        if now<next && !(queued && !session.awaitingLatest) {return}
        queued=false
        let dashboard=Dashboard(rawValue:session.app) ?? .idle
        let wantsCodex=dashboard.usesCodex && options.events && !screenLocked()
        if wantsCodex != reading {
            reading=wantsCodex
            if reading {source.start();next=now+(push ? 1:1.8);return}
            else {source.stop()}
        }
        if dashboard == .idle && !args.contains("--force") {next=now+0.8;session.hello();return}
        next=now+interval
        options.locked=screenLocked()
        let active=dashboard.options(options)
        let m=active.system ? sampler.sample():MacMetrics()
        let extra=active.events ? source.sample():[]
        do {
            try session.send(active.fields(m,extra))
            sent+=1
        }catch{log(error.localizedDescription);result=2}
    }
    func run()->Int32{
        do{
            let store=PairStore(path:arg("--store"))
            if let from=arg("--import"){
                guard let key=PairStore(path:from).read() else {throw LinkFailure("配对记录无效")}
                if let old=store.read(),old != key {throw LinkFailure("已有其他配对，请先在伴侣中移除")}
                try store.write(key); log("pairing imported"); return 0
            }
            if args.contains("--metrics") { _=sampler.sample();Thread.sleep(forTimeInterval:1);print(sampler.sample()); return 0 }
            if args.contains("--ports") {print(espPorts().joined(separator:"\n"));return 0}
            guard args.contains("--usb") != args.contains("--wifi") else {
                log("Qiguang --usb /dev/cu.usbmodem… [--pair] | --wifi auto|IPv4 [--rounds N] [--interval-ms N] [--csv] [--store directory] [--codex-on [--push]]")
                return args.contains("--help") ? 0:2
            }
            let kind:Transport=args.contains("--wifi") ? .wifi:.usb
            let target:String
            if kind == .usb {
                #if QG_PTY_TEST
                target=arg("--usb") ?? ""
                #else
                let available=espPorts()
                guard let name=arg("--usb") ?? (available.count==1 ? available.first:nil),available.contains(name) else {throw LinkFailure("未找到指定的 ESP USB 设备")}
                target=name
                #endif
            }else{
                guard !args.contains("--pair"), store.read() != nil else {throw LinkFailure("请通过 USB 完成配对")}
                let address=arg("--wifi") ?? "auto"
                target=address=="auto" ? "255.255.255.255":address
            }
            rounds=min(100000,max(0,Int(arg("--rounds") ?? "1") ?? 1))
            probing=args.contains("--control-bench")
            ping=args.contains("--ping")
            guard !probing || (!args.contains("--pair") && store.read() != nil && !args.contains("--codex-on"))
            else {throw LinkFailure("控制测试仅允许已配对设备，不采集个人数据")}
            interval=max(0.10,min(60,(Double(arg("--interval-ms") ?? "1000") ?? 1000)/1000))
            options.awake=kind == .usb && args.contains("--awake")
            options.events=args.contains("--codex-on")
            options.quota=options.events
            push=options.events && args.contains("--push")
            if push {
                source.onPush={ [weak self] in
                    guard let self=self,self.reading,self.result==nil,self.session.ready,
                          Dashboard(rawValue:self.session.app)?.usesCodex==true else{return}
                    self.queued=true
                    if !self.session.awaitingLatest {self.step()}
                }
            }
            session=try LinkSession(endpoint:Endpoint(kind,target),store:store)
            session.allowPair=args.contains("--pair")
            session.status={ [weak self] in self?.status($0) }
            session.onFailure={ [weak self] e in self?.log(e);self?.result=2 }
            session.onReceipt={ [weak self] r in self?.measure(r) }
            if probing {
                session.onControl={ [weak self] c,done in self?.probe(c,reply:done) }
                session.onProbe={ [weak self] seq,code,us in self?.measured(seq,code,us) }
            }
            started=ProcessInfo.processInfo.systemUptime
            deadline=started+(Double(arg("--timeout") ?? "") ?? (Double(rounds)*interval+40))
            source.includeEvents=options.events
            source.includeLimits=options.quota
            if probing {print("seq,transport,command,board_rtt_us,status,host_us");fflush(stdout)}
            else if args.contains("--csv"){print("seq,transport,app,rtt_us,display_us,err,cpu,task_state,speed_x10,output,kind,interval_ms");fflush(stdout)}
            while result==nil {autoreleasepool{step();RunLoop.main.run(until:Date(timeIntervalSinceNow:0.015))}}
            if probing && session.ready {_ = try? session.publish(ControlState())}
            session.close()
            if reading {source.stop()}
            log(probing ? "requests=\(sent) acks=\(got) errors=\(probeFailures)" : "sent=\(sent) acks=\(got) displayed=\(shown)")
            return result ?? 2
        }catch{log(error.localizedDescription);return 2}
    }
}
