import Foundation
import CryptoKit
import CoreGraphics

enum Dashboard:Int {
    case idle=0, mac=13, codex=14, desktop=15, standby=16, controls=17, notices=18
    var usesCodex:Bool { self == .codex || self == .desktop || self == .standby }
    var title:String {
        switch self {
        case .idle:return "已配对 · 等待设备请求"
        case .mac:return "Mac 状态"
        case .codex:return "Codex 仪表盘"
        case .desktop:return "桌面小组件"
        case .standby:return "智能待机"
        case .controls:return "Mac 快捷台"
        case .notices:return "通知中心"
        }
    }
    func options(_ base:SourceOptions)->SourceOptions {
        SourceOptions(awake:base.awake,locked:base.locked,system:(self == .mac || self == .desktop || self == .standby) && base.system,
                      events:usesCodex && !base.locked && base.events,
                      quota:self == .codex && !base.locked && base.quota)
    }
}

struct SourceOptions {
    var awake=false, locked=false, system=true, events=false, quota=false
    var flags:Int { (awake ? 1:0) | (locked ? 2:0) | (system ? 4:0) | (events && !locked ? 8:0) | (quota && !locked ? 16:0) }
    static let emptyTask=[0,0,0,-1,-1,0,0]
    func fields(_ m: MacMetrics, _ extra: [Int]) -> [Int] {
        let sys=[m.cpu,m.user,m.system,m.memoryMiB,m.totalMiB,m.pressure,m.swapMiB,
                 m.download < 0 ? -1:m.download/1024,m.upload < 0 ? -1:m.upload/1024,
                 m.diskFreeGiB,m.diskGiB,m.battery,m.external,m.thermal]
        let head=[flags] + (system ? sys : Array(repeating:-1,count:14))
        let allow = extra.count==30 && !locked
        let q = quota && allow ? Array(extra[0..<6]) : Array(repeating:-1,count:6)
        let blank = Self.emptyTask + Self.emptyTask + Self.emptyTask + [0,0,0]
        let body = events && allow ? Array(extra.dropFirst(6)) : blank
        return head + q + body
    }
}
func screenLocked() -> Bool {
    let info = CGSessionCopyCurrentDictionary() as? [String:Any]
    return info?["CGSSessionScreenIsLocked"] as? Bool == true || info?["kCGSSessionOnConsoleKey"] as? Bool == false
}

struct Receipt {
    let seq:UInt64, app:Int, elapsed:Int, display:Int, error:Int, fields:[Int]
}

/// Shared protocol path for both the menu and the bench. All callbacks run on the main queue.
final class LinkSession {
    let endpoint: Endpoint
    private let store: PairStore
    private var key: SymmetricKey?
    private var requested: SymmetricKey?
    private var lastOffer = -100.0
    private var lastSeq:UInt64 = 0
    private var pending:[UInt64:(UInt64,[Int])] = [:]
    // A usage update may advance the next heartbeat, never overtake the latest frame.
    // If a Wi-Fi reply is lost, the regular heartbeat remains the recovery path.
    var awaitingLatest:Bool { pending[lastSeq] != nil }
    private var peer:String?
    private var sid:String?
    private var challenge=""
    private var lastState:UInt64=0
    private var latestCommand:ControlCommand?
    private var cachedReply:Data?
    var onControl:((ControlCommand,@escaping (CommandStatus)->Void)->Void)?
    var onProbe:((UInt64,Int,Int)->Void)?
    private(set) var ip=""
    private(set) var app=0
    private(set) var ready=false
    private(set) var canPair=false
    private(set) var lastReceived = -100.0
    var status:((String)->Void)?
    var onFailure:((String)->Void)?
    var onReady:(()->Void)?
    var onReceipt:((Receipt)->Void)?
    var allowPair=false
    init(endpoint:Endpoint,store:PairStore){
        self.endpoint=endpoint
        self.store=store
        key=store.read()
        endpoint.onError={ [weak self] in self?.onFailure?("USB 已断开") }
        endpoint.onLine={ [weak self] line,ip in self?.read(line,from:ip) }
    }
    func close(){
        endpoint.close()
        ready=false; pending.removeAll(); requested=nil; onReady=nil; onFailure=nil; onReceipt=nil; status=nil
        onControl=nil; onProbe=nil; cachedReply=nil; latestCommand=nil
    }
    func hello(){
        if !endpoint.send(Data("QG?1\n".utf8),to:peer){onFailure?("发送握手失败")}
    }
    private func read(_ line:String,from:String){
        let t=DispatchTime.now().uptimeNanoseconds
        let a=line.split(separator:" ").map(String.init)
        if a.count==2,a[0]=="QGX1",ready,peer==nil || peer==from {
            receiveControl(a[1]);return
        }
        if a.count==4,a[0]=="QGB1",ready,peer==nil || peer==from,
           let seq=UInt64(a[1]),let status=Int(a[2]),(0...5).contains(status),
           let elapsed=Int(a[3]),(0...10_000_000).contains(elapsed) {
            onProbe?(seq,status,elapsed);return
        }
        guard a.count==6 else {return}
        if a[0]=="QG!1" {
            guard a[1].utf8.count==16,a[1].utf8.allSatisfy({ (48...57).contains($0)||(97...102).contains($0) }),
                  let state=Int(a[3]), Dashboard(rawValue:state) != nil else {return}
            if a[2]=="0" && endpoint.kind == .usb {
                lastReceived=ProcessInfo.processInfo.systemUptime
                ready=false; canPair=true
                guard allowPair else {status?("请在此处发起配对");return}
                guard key==nil else {status?("请先撤销本机旧配对");return}
                if requested==nil {requested=SymmetricKey(size:.bits256)}
                if let secret=requested, lastReceived - lastOffer > 8 {
                    lastOffer=lastReceived
                    let value=secret.withUnsafeBytes{Data($0).hex}
                    if endpoint.send(Data("QGP1 \(value)\n".utf8)) {status?("请在栖光屏幕上确认配对")}
                    else {onFailure?("配对请求未送达")}
                }
                return
            }
            guard a[2]=="1" else {return}
            guard let secret=requested ?? key, PacketCodec.tag(a[1],secret)==a[5] else {
                if endpoint.kind == .usb {
                    canPair=false;ready=false;lastReceived=ProcessInfo.processInfo.systemUptime
                    status?("配对不匹配，请在栖光端撤销后重试")
                }
                return
            }
            if requested != nil {
                do {try store.write(secret)} catch {onFailure?(error.localizedDescription);return}
                key=secret; requested=nil;allowPair=false
            }
            canPair=false; lastReceived=ProcessInfo.processInfo.systemUptime
            if endpoint.kind == .wifi {peer=from;ip=from}
            else if Endpoint.validIPv4(a[4]) {ip=a[4]}
            if sid != a[1] {
                pending.removeAll();sid=a[1]
                challenge=String(format:"%016llx",UInt64.random(in:1...UInt64.max))
                latestCommand=nil;cachedReply=nil;lastState=0
            }
            app=state; ready=true
            onReady?()
        } else if a[0]=="QGA1",ready,a[1]==sid,(peer==nil || peer==from),
                  let seq=UInt64(a[2]),let visible=Int(a[3]),Dashboard(rawValue:visible) != nil,
                  let display=Int(a[4]),display>=0,let code=Int(a[5]),let (sent,fields)=pending.removeValue(forKey:seq){
            lastReceived=ProcessInfo.processInfo.systemUptime
            if seq == lastSeq {app=visible}
            onReceipt?(Receipt(seq:seq,app:visible,elapsed:Int((t-sent)/1000),display:display,error:code,fields:fields))
        }
    }
    func send(_ fields:[Int]) throws {
        guard ready,let sid=sid,let key=key else {throw LinkFailure("尚未完成验证")}
        let t=DispatchTime.now().uptimeNanoseconds
        let seq=max(lastSeq+1,UInt64(Date().timeIntervalSince1970*1000))
        let frame=try PacketCodec.encode(sid:sid,seq:seq,fields:fields,key:key)
        pending=pending.filter{t-$0.value.0<5_000_000_000}
        guard endpoint.send(frame,to:peer) else {throw LinkFailure("数据发送失败")}
        pending[seq]=(t,fields)
        lastSeq=seq
    }
    @discardableResult func publish(_ state:ControlState) throws -> UInt64 {
        guard ready,let sid=sid,let key=key else {throw LinkFailure("尚未配对")}
        let seq=max(lastState+1,UInt64(Date().timeIntervalSince1970*1000))
        let frame=try ControlCodec.seal("S \(sid) \(seq) \(challenge) \(try state.payload())",using:key)
        guard endpoint.send(frame,to:peer) else {throw LinkFailure("无法同步快捷状态")}
        lastState=seq
        return seq
    }
    private func receiveControl(_ hex:String) {
        guard let callback=onControl,let sid=sid,let key=key,lastState != 0,
              let request=ControlCodec.command(hex,sid:sid,challenge:challenge,key:key) else{return}
        lastReceived=ProcessInfo.processInfo.systemUptime
        if let last=latestCommand,request.seq<=last.seq {
            if request==last,let data=cachedReply {endpoint.send(data,to:peer)}
            return
        }
        let nonce=challenge
        latestCommand=request; cachedReply=nil
        callback(request) { [weak self] status in
            guard let self=self,self.ready,self.challenge==nonce,self.latestCommand==request,
                  self.cachedReply==nil,let reply=try? ControlCodec.seal("R \(sid) \(request.seq) \(nonce) \(status.rawValue)",using:key) else{return}
            self.cachedReply=reply
            self.endpoint.send(reply,to:self.peer)
        }
    }
}
