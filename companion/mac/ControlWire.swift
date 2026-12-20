import Foundation
import CryptoKit

enum MacAction: Int, CaseIterable {
    // IDs 1–3 are retired. Keep all later wire IDs stable across upgrades.
    case build=4, capture, clipboard, focus, lock
    case music, previous, play, next, mute, softer, louder, desktop
    case mic, camera, share, quiet, join, mail, notes, sleep
    case setVolume, copyClip, seek, pinClip, clearClips, readVolume, ping
    static let assignable = build.rawValue...sleep.rawValue
    static let decks = [[23,22,16,9,5,6,7,8],[10,11,12,13,5,16,6,8],[21,17,18,19,23,20,13,8]]
    static func valid(_ decks:[[Int]]) -> Bool {
        decks.count==3 && decks.allSatisfy { $0.count==8 && Set($0).count==8 && $0.allSatisfy { assignable.contains($0) } }
    }
    static func migrated(_ saved:[[Int]]) -> [[Int]] {
        decks.indices.map { profile in
            let defaults=decks[profile]
            guard saved.indices.contains(profile),saved[profile].count==defaults.count else {return defaults}
            var row=saved[profile]
            if profile==0 && row==[1,3,2,4,5,6,7,8] {return defaults}
            // Reserve surviving custom slots before filling gaps with unused defaults.
            var used=Set<Int>()
            for i in row.indices {
                if !assignable.contains(row[i]) || !used.insert(row[i]).inserted {row[i]=0}
            }
            var replacements=defaults.filter { !used.contains($0) }.makeIterator()
            for i in row.indices where row[i]==0 {
                guard let id=replacements.next() else {return defaults}
                row[i]=id
            }
            return row
        }
    }
    static func assign(_ id:Int, profile:Int, slot:Int, in decks:inout [[Int]]) {
        guard valid(decks), assignable.contains(id), (0..<3).contains(profile), (0..<8).contains(slot) else { return }
        if let old=decks[profile].firstIndex(of:id) { decks[profile].swapAt(old,slot) }
        else { decks[profile][slot]=id }
    }
}

struct ControlState {
    var locked=false, enabled=false, clips=false, notify=false, playing=false
    var mic=false, camera=false, share=false, quiet=false, meeting=false, follow=false
    var bench=false, muted=false, focus=false, ping=false
    var profile=0, volume=255, position=0, duration=0
    var decks=MacAction.decks
    var title="",artist="",notice="",previews:[String]=[]
    var flags:Int {
        let list=[locked,enabled && !locked,clips && !locked,notify && !locked,playing && !locked,
                  mic && !locked,camera && !locked,share && !locked,quiet && !locked,meeting && !locked,
                  follow && !locked,bench,muted && !locked,focus && !locked,ping]
        return list.enumerated().reduce(0){$1.element ? $0 | 1 << $1.offset : $0}
    }
    static func field(_ text:String,_ limit:Int)->String {
        var data=Data()
        for scalar in text.unicodeScalars {
            if CharacterSet.controlCharacters.contains(scalar) {continue}
            let b=String(scalar).utf8
            if data.count+b.count>limit {break}
            data.append(contentsOf:b)
        }
        return data.isEmpty ? "-" : data.hex
    }
    func payload() throws -> String {
        guard MacAction.valid(decks), (0...2).contains(profile), (0...100).contains(volume) || volume==255,
              (0...86400).contains(position), (0...86400).contains(duration) else {throw LinkFailure("快捷状态无效")}
        let raw=Data(decks.joined().map{ UInt8($0) }).hex
        let values=[flags,locked ? 0:profile,locked ? 255:volume,locked ? 0:position,locked ? 0:duration]
        var strings=[raw,Self.field(locked ? "":title,36),Self.field(locked ? "":artist,24),
                     Self.field(notify && !locked ? notice:"",48)]
        for i in 0..<3 {strings.append(Self.field(clips && !locked && previews.indices.contains(i) ? previews[i]:"",24))}
        return (values.map(String.init)+strings).joined(separator:" ")
    }
}

enum CommandStatus:Int { case ok=0, disabled, locked, unavailable, failed }

struct ControlCommand: Equatable {
    let seq:UInt64, action:MacAction, arg:UInt32
}

enum ControlCodec {
    static func seal(_ body:String,using key:SymmetricKey) throws -> Data {
        let value=Data(body.utf8)
        guard value.count<=650,let encrypted=try AES.GCM.seal(value,using:key).combined else {throw LinkFailure("控制帧过长")}
        return Data("QGX1 \(encrypted.hex)\n".utf8)
    }
    static func command(_ hex:String,sid:String,challenge:String,key:SymmetricKey)->ControlCommand? {
        guard hex.utf8.count<=246,hex.utf8.count>=58,hex.utf8.count%2==0 else {return nil}
        var bytes=Data(), high:UInt8?
        for c in hex.utf8 {
            let v:UInt8
            switch c {
            case 48...57:v=c-48
            case 97...102:v=c-87
            default:return nil
            }
            if let h=high {bytes.append((h<<4)|v);high=nil} else {high=v}
        }
        guard let box=try? AES.GCM.SealedBox(combined:bytes),
              let body=try? AES.GCM.open(box,using:key),
              let text=String(data:body,encoding:.ascii) else {return nil}
        let a=text.split(separator:" ",omittingEmptySubsequences:false)
        guard a.count==6,a[0]=="C",a[1]==sid,a[3]==challenge,
              [a[2],a[4],a[5]].allSatisfy({$0.utf8.allSatisfy{(48...57).contains($0)}}),
              let seq=UInt64(a[2]),seq>0,seq<=UInt64(UInt32.max),
              let id=Int(a[4]),let action=MacAction(rawValue:id),let arg=UInt32(a[5]) else {return nil}
        return ControlCommand(seq:seq,action:action,arg:arg)
    }
}
