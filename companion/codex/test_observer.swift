import Foundation

// A synthetic rollout in a fresh temporary home, including duplicates, an incomplete line, and a child thread.
@main struct ObserverTest {
    static func main() throws {
        let fm = FileManager.default
        let root = fm.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        let df=DateFormatter();df.dateFormat="yyyy/MM/dd"
        let dir=root.appendingPathComponent("sessions/"+df.string(from:Date()))
        try fm.createDirectory(at:dir,withIntermediateDirectories:true)
        defer {try? fm.removeItem(at:root)}
        unsetenv("CODEX_THREAD_ID")
        setenv("CODEX_HOME",root.path,1)
        let now=Int(Date().timeIntervalSince1970)
        let fmt=ISO8601DateFormatter()
        fmt.formatOptions=[.withInternetDateTime,.withFractionalSeconds]
        func record(_ kind:String, _ dt:Int, _ payload:[String:Any]) throws ->Data{
            let stamp=fmt.string(from:Date(timeIntervalSince1970:Double(now+dt)))
            var data=try JSONSerialization.data(withJSONObject:["timestamp":stamp,"type":kind,"payload":payload],options:[.sortedKeys])
            data.append(10)
            return data
        }
        func sample(_ delta:Int,_ output:Int,turn:String="a") throws ->Data{
            try record("token_usage_record",delta,["turn_id":turn,"root_turn_id":turn,"turn_token_usage":["output_tokens":output]])
        }
        let url=dir.appendingPathComponent("rollout-main.jsonl")
        let header=try record("session_meta",-100,["source":"desktop"])
        let first=try record("event_msg",-33,["type":"task_started","turn_id":"a","started_at":now-33])
        let rate=try record("event_msg",-22,["type":"token_count","rate_limits":["limit_id":"codex","primary":["used_percent":18,"window_minutes":10080,"resets_at":now+3600]]])
        let dupe=try sample(-10,700)
        let pending=try sample(-7,775)
        let child=try record("session_meta",-100,["source":["subagent":1],"parent_thread_id":"parent"])
        let childURL=dir.appendingPathComponent("rollout-child.jsonl")
        try (child+first+dupe).write(to:childURL)
        var all=header+first+rate
        all.append(try sample(-15,500))
        all.append(dupe)
        all.append(dupe)
        all.append(pending.dropLast(10))
        try all.write(to:url)
        let observer=CodexSource()
        func waitFor(_ predicate:([Int])->Bool) -> [Int] {
            let end=Date(timeIntervalSinceNow:4)
            repeat {
                RunLoop.main.run(until:Date(timeIntervalSinceNow:0.025))
                let arr=observer.sample()
                if predicate(arr) {return arr}
            } while Date()<end
            fatalError("snapshot timeout")
        }
        let na=Int(UInt32.max)
        observer.start()
        let a=waitFor { $0[10]==700 }
        assert(a.count==30 && a[0]==82 && a[1]==10080 && a[3]==na)
        assert(a[9]==400 && a[12]==3 && a[13]==0 && a[27]==5000)
        let file=try FileHandle(forWritingTo:url)
        try file.seekToEnd()
        try file.write(contentsOf:pending.suffix(10))
        let b=waitFor { $0[10]==775 }
        assert(b[9]==250 && b[27]==3000)
        try file.write(contentsOf:record("event_msg",-6,["type":"turn_aborted","turn_id":"a"]))
        let c=waitFor { $0[7]==6 }
        assert(c[9]==na && c[12]==0)
        try file.write(contentsOf:record("event_msg",-2,["type":"task_started","turn_id":"b","started_at":now-2]))
        try file.write(contentsOf:sample(-1,215,turn:"b"))
        let d=waitFor { $0[10]==215 }
        assert(d[9]==na && d[12]==0)
        observer.includeEvents=false
        let e=waitFor { $0[0]==82 }
        assert(e[6]==0)
        observer.includeLimits=false
        assert(observer.sample()[0]==na)
        observer.stop()
        try file.close()
        print("PASS 30 fields, quota, duplicate, torn record, separate turns, abort, no children, privacy switches")
    }
}
