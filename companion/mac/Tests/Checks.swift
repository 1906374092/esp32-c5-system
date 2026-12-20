import Foundation
import CryptoKit

@main struct Checks {
    static func main() throws {
        let noChange=MacSampler.usage((1,2,3,4),(1,2,3,4))
        precondition(noChange == (-1,-1))
        precondition(MacSampler.usage((0,0,0,0),(10,20,60,10)) == (20,20))
        precondition(MacSampler.usage((UInt32.max,0,0,0),(0,1,2,0)) == (25,25))
        let a=MacSampler.Traffic(device:"en0",input:100,output:100,time:1)
        let b=MacSampler.Traffic(device:"en0",input:600,output:400,time:1.5)
        let c=MacSampler.Traffic(device:"en1",input:600,output:400,time:1.5)
        precondition(MacSampler.rates(a,b)==(1000,600))
        precondition(MacSampler.rates(a,c)==(-1,-1))
        precondition(MacSampler.rates(b,a)==(-1,-1))
        let data=Array(100...129)
        var opts=SourceOptions(awake:true,locked:false,system:true,events:true,quota:true)
        let stats=MacMetrics(user:23,system:8,memoryMiB:123,totalMiB:234,pressure:0,swapMiB:20,download:4096,upload:2048,diskFreeGiB:22,diskGiB:55,battery:42,external:1,thermal:3)
        let valid=opts.fields(stats,data)
        let mac=Dashboard(rawValue:13)!, codex=Dashboard(rawValue:14)!
        precondition(mac.title=="Mac 状态" && codex.title=="Codex 仪表盘")
        let routedMac=mac.options(opts).fields(stats,data)
        let routedCodex=codex.options(opts).fields(stats,data)
        precondition(routedMac[0]==5 && routedMac[1]==31 && routedMac[21]==0 && routedMac[24] == -1)
        precondition(routedCodex[0]==25 && routedCodex[1] == -1 && routedCodex[21]==106 && routedCodex[24]==109)
        precondition(!Dashboard.idle.options(opts).events && !Dashboard.idle.options(opts).system)
        precondition(Dashboard(rawValue:19)==nil)
        for mode in [Dashboard.desktop,.standby] {
            let fields=mode.options(opts).fields(stats,data)
            precondition(fields[0]==13 && fields[1]==31 && fields[21]==106 && fields[15] == -1)
        }
        precondition(!Dashboard.controls.options(opts).events && !Dashboard.notices.options(opts).system)
        precondition(valid.count==45 && Array(valid.prefix(15))==[29,31,23,8,123,234,0,20,4,2,22,55,42,1,3])
        precondition(Array(valid.suffix(30))==data)
        opts.events=false
        let q=opts.fields(stats,data)
        precondition(Array(q[15..<21])==Array(100...105) && q[21]==0 && q[24] == -1 && q.last==0)
        opts.events=true;opts.quota=false
        let e=opts.fields(stats,data)
        precondition(e[15] == -1 && e[20] == -1 && e[21]==106 && e[44]==129)
        opts.quota=true;opts.locked=true;opts.system=false
        let hidden=opts.fields(stats,data)
        precondition(hidden[0]==3 && hidden[1..<21].allSatisfy{$0 == -1})
        precondition(hidden[21]==0 && hidden[24] == -1 && hidden[25] == -1 && hidden[44]==0)
        let secret=SymmetricKey(size:.bits256)
        var deck=MacAction.decks
        precondition(deck[0]==[23,22,16,9,5,6,7,8] && MacAction.valid(deck))
        precondition(MacAction.allCases.map(\.rawValue)==Array(4...31))
        precondition(MacAction.allCases.allSatisfy{!$0.title.isEmpty && !$0.symbol.isEmpty})
        precondition(MacAction.build.shortcutName=="栖光运行构建" && MacAction.notes.title=="备忘录")
        let old=[[1,3,2,4,5,6,7,8],deck[1],deck[2]]
        precondition(!MacAction.valid(old) && MacAction.migrated(old)==deck)
        let custom=[[1,23,2,4,5,6,7,8],[3,11,11,13,5,16,6,8],deck[2]]
        let migrated=MacAction.migrated(custom)
        precondition(migrated[0]==[22,23,16,4,5,6,7,8] && migrated[1]==deck[1])
        precondition(migrated[2]==deck[2] && MacAction.valid(migrated) && MacAction.migrated(migrated)==migrated)
        precondition(MacAction.migrated([[1],deck[1]])==deck)
        for id in [1,2,3,30] {
            MacAction.assign(id,profile:0,slot:0,in:&deck)
            precondition(deck==MacAction.decks)
        }
        MacAction.assign(22,profile:0,slot:0,in:&deck)
        precondition(deck[0].prefix(2)==[22,23] && MacAction.valid(deck))
        precondition(ControlBridge.profile(for:"com.apple.Notes")==0)
        precondition(ControlBridge.profile(for:"com.spotify.client")==1)
        precondition(ControlBridge.profile(for:"us.zoom.xos")==2)
        precondition(ControlState.field("A中文",4)==Data("A中".utf8).hex)
        let locked=ControlState(locked:true,enabled:true,clips:true,notify:true,title:"music",artist:"artist",notice:"event",previews:["hello"])
        let payload=try locked.payload().split(separator:" ")
        precondition(payload[0]=="1" && payload.suffix(6).allSatisfy{$0=="-"})
        let maxState=ControlState(clips:true,notify:true,title:String(repeating:"长",count:20),artist:String(repeating:"长",count:20),notice:String(repeating:"长",count:20),previews:Array(repeating:String(repeating:"A",count:25),count:3))
        let maxPayload=try maxState.payload()
        precondition(maxPayload.utf8.count<520)
        var shelf=ClipShelf()
        for s in ["543210","token=123","private key","password123","跳过\n多行","sk-REDACTED",String(repeating:"a",count:300)] {
            precondition(!ClipShelf.acceptable(s))
        }
        for s in ["一","二","三","四"] {shelf.add(s)}
        shelf.sent(42,at:10)
        precondition(shelf.values==["四","三","二"] && shelf.slot(421,at:11)==1)
        precondition(shelf.slot(421,at:17)==nil && shelf.slot(410,at:11)==nil)
        shelf.pin(2);shelf.add("五")
        precondition(shelf.slot(421,at:11)==nil && shelf.values==["二","五","四"])
        shelf.clear()
        precondition(shelf.values==["二"])
        let bridge=ControlBridge()
        let publicState=ControlState(notify:true)
        _=bridge.state(publicState,clipsVisible:false,mediaEnabled:false)
        var events=Array(repeating:0,count:30)
        events[6]=13;events[7]=7;bridge.task(events)
        events[7]=5;bridge.task(events)
        let pulse=bridge.state(publicState,clipsVisible:false,mediaEnabled:false)
        precondition(pulse.notice=="Codex 已完成")
        bridge.privacy()
        let redacted=bridge.state(publicState,clipsVisible:false,mediaEnabled:false)
        precondition(redacted.notice.isEmpty && redacted.previews.isEmpty)
        print("PASS: dashboard routing, deck assignment, UTF-8 limits, clipboard lifetime, redaction and stale previews")
        let wire=try PacketCodec.encode(sid:"0001020304050607",seq:321,fields:hidden,key:secret)
        precondition(wire.starts(with:Data("QGD1 ".utf8)) && wire.count<1000 && wire.last==10)
        let folder=URL(fileURLWithPath:CommandLine.arguments[1]).appendingPathComponent(UUID().uuidString)
        let store=PairStore(path:folder.path)
        try store.write(secret)
        precondition(store.read()==secret)
        try store.remove()
        precondition(store.read()==nil)
        try FileManager.default.removeItem(at:folder)
        print("PASS: CPU wrap, primary interface changes, all 45 fields, opt-outs, lock redaction, key lifecycle")
    }
}
