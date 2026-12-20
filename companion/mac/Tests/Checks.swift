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
        precondition(Dashboard(rawValue:15)==nil)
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
