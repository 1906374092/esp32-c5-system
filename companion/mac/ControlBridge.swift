import AppKit
import Foundation

extension MacAction {
    var title:String {
        ["进入工作","终端","VS Code","运行构建","截取区域","剪贴板","专注计时","锁定 Mac",
         "音乐","上一首","播放 / 暂停","下一首","静音","降低音量","提高音量","显示桌面",
         "麦克风","摄像头","共享屏幕","免打扰","加入会议","邮件","备忘录","显示器休眠",
         "音量","复制","进度","置顶","清空","读取音量","测试"][rawValue-1]
    }
    var symbol:String {
        ["bolt","terminal","chevron.left.forwardslash.chevron.right","play","camera","doc.on.clipboard","moon","lock",
         "music.note","backward.end.fill","playpause","forward.end.fill","speaker.slash","speaker.minus","speaker.plus","desktopcomputer",
         "mic","video","rectangle.on.rectangle","bell.slash","calendar","envelope","square.and.pencil","powersleep",
         "speaker","doc.on.doc","clock","pin","trash","speaker","checkmark"][rawValue-1]
    }
    var shortcutName:String? {
        switch self {
        case .build,.mic,.camera,.share,.quiet,.join: return "栖光"+title
        default:return nil
        }
    }
}

struct ClipShelf {
    // Never persist clipboard content. Hide private pasteboard types, large data and token-like values.
    private(set) var values:[String]=[]
    private(set) var pinned=false
    private var revision:UInt64=0
    private var versions:[UInt32:(UInt64,Double)]=[:]
    static func acceptable(_ value:String)->Bool {
        let text=value.trimmingCharacters(in:.whitespacesAndNewlines)
        guard !text.isEmpty,value.utf8.count<=256,
              !text.contains("\0"),!text.contains("\n"),!text.contains("\r") else{return false}
        let deny=#"(?i)(?:password|token|secret|授权码|验证码|密码|private key|bearer\s|sk-[A-Za-z]|https?://[^ /]+@|[a-zA-Z0-9_-]{24,}|^\d{4,10}$)"#
        return text.range(of:deny,options:.regularExpression)==nil
    }
    mutating func add(_ value:String) {
        guard Self.acceptable(value),values.first != value else {return}
        revision &+= 1
        values.removeAll(where:{$0==value})
        values.insert(value,at:pinned ? 1:0)
        values=Array(values.prefix(3))
    }
    mutating func sent(_ seq:UInt64,at now:Double) {
        versions=versions.filter{now-$0.value.1<=6}
        versions[UInt32(seq%10000000)]=(revision,now)
    }
    func slot(_ arg:UInt32,at now:Double)->Int? {
        guard let (rev,time)=versions[arg/10],rev==revision,now-time<=6,now>=time,
              values.indices.contains(Int(arg%10)) else {return nil}
        return Int(arg%10)
    }
    mutating func pin(_ index:Int){
        revision &+= 1
        pinned = !(pinned && index==0)
        values.insert(values.remove(at:index),at:0)
    }
    mutating func clear(){
        revision &+= 1
        values=pinned ? Array(values.prefix(1)):[]
    }
}

/// The wire format carries numeric actions only. Scripts and program paths are fixed locally.
final class ControlBridge {
    private var shelf=ClipShelf(), lastPasteboard = -1
    private var focusUntil=0.0,noticeUntil=0.0,notice=""
    private var lastTask:[Int:Int]=[:]
    private var musicApp="",title="",artist="",playing=false,position=0,duration=0,stamp=0.0
    private var mic=false,camera=false,sharing=false,meeting=false,quiet=false
    private var observers:[NSObjectProtocol]=[]
    private var jobs:[MacAction:Process]=[:]
    private var now:Double {ProcessInfo.processInfo.systemUptime}
    var changed:(()->Void)?
    var feedback:((String)->Void)?
    var activeClips=false, media=false, push=false
    private var privacyEpoch=0
    init(){
        let center=DistributedNotificationCenter.default()
        for (name,id) in [("com.apple.Music.playerInfo","com.apple.Music"),("com.spotify.client.PlaybackStateChanged","com.spotify.client")] {
            let observer=center.addObserver(forName:Notification.Name(name),object:nil,queue:.main){ [weak self] note in
                guard let self=self,self.media,!screenLocked(),let info=note.userInfo,
                      let state=info["Player State"] as? String,
                      state=="Playing" || self.musicApp==id else{return}
                self.musicApp=id
                self.playing=state=="Playing"
                self.title=String((info["Name"] as? String ?? "").prefix(64))
                self.artist=String((info["Artist"] as? String ?? "").prefix(64))
                let ms=(info["Total Time"] as? NSNumber ?? info["Duration"] as? NSNumber)?.intValue ?? 0
                self.duration=min(86400,max(0,ms/1000))
                self.position=min(86400,max(0,(info["Player Position"] as? NSNumber)?.intValue ?? 0))
                self.stamp=self.now
                self.changed?()
            }
            observers.append(observer)
        }
    }
    deinit {for observer in observers {DistributedNotificationCenter.default().removeObserver(observer)}}
    func privacy() {
        privacyEpoch &+= 1
        shelf=ClipShelf();lastPasteboard = -1;activeClips=false
        media=false;push=false;lastTask=[:];notice="";noticeUntil=0
        playing=false;musicApp="";title="";artist="";position=0;duration=0
    }
    func post(_ value:String) {
        guard push else{return}
        notice=value;noticeUntil=now+5
    }
    func task(_ fields:[Int]) {
        guard push,fields.count==30 else {lastTask=[:];return}
        var next:[Int:Int]=[:],event=""
        for i in [6,13,20] where fields[i] != 0 {
            let id=fields[i],state=fields[i+1]
            if let last=lastTask[id],last != state {
                if state==5 {event="Codex 已完成"}
                if state==6 {event="Codex 已停止"}
                if state==8 {event="Codex 等待确认"}
            }
            next[id]=state
        }
        lastTask=next
        if !event.isEmpty {post(event);changed?()}
    }
    private func readClip(){
        let board=NSPasteboard.general
        guard lastPasteboard != board.changeCount else{return}
        lastPasteboard=board.changeCount
        guard let types=board.types,types.contains(.string),
              !types.contains(where:{type in
                let v=type.rawValue.lowercased()
                return ["concealed","transient","autogenerated","1password","keepass","password","sensitive"].contains(where:v.contains)
              }),
              let value=board.string(forType:.string),board.changeCount==lastPasteboard else {return}
        shelf.add(value)
    }
    func sent(_ seq:UInt64) {if activeClips {shelf.sent(seq,at:now)}}
    func state(_ base:ControlState,clipsVisible:Bool,mediaEnabled:Bool)->ControlState {
        var value=base
        guard !value.locked else{privacy();return value}
        push=value.notify
        if !push {notice="";lastTask=[:]}
        media=mediaEnabled
        if !media {playing=false;musicApp="";title="";artist="";position=0;duration=0}
        activeClips=value.clips && clipsVisible
        if activeClips {readClip();value.previews=shelf.values}
        else if !value.clips {shelf=ClipShelf();lastPasteboard = -1}
        if value.follow {
            let app=NSWorkspace.shared.frontmostApplication?.bundleIdentifier ?? ""
            if ["us.zoom.xos","com.microsoft.teams2","com.microsoft.teams","com.apple.FaceTime","com.tencent.meeting"].contains(app) {value.profile=2}
            else if ["com.microsoft.VSCode","com.apple.Terminal","com.apple.dt.Xcode","com.openai.codex","com.googlecode.iterm2","dev.warp.Warp-Stable"].contains(app) {value.profile=0}
            else {value.profile=1}
        }
        if value.enabled || mediaEnabled,let audio=OutputAudio() {
            value.volume=audio.percent ?? 255;value.muted=audio.muted ?? false
        }
        if !musicApp.isEmpty && NSRunningApplication.runningApplications(withBundleIdentifier:musicApp).isEmpty {
            musicApp="";title="";artist="";playing=false;position=0;duration=0
        }
        value.playing=playing;value.title=title;value.artist=artist;value.duration=duration
        value.position=min(duration,position+(playing ? max(0,Int(now-stamp)):0))
        value.notice=now<noticeUntil ? notice:""
        value.focus=focusUntil>now;value.meeting=meeting
        value.mic=mic;value.camera=camera;value.share=sharing;value.quiet=quiet
        return value
    }
    private func launch(_ id:String,reply:@escaping (CommandStatus)->Void){
        guard let app=NSWorkspace.shared.urlForApplication(withBundleIdentifier:id) else {reply(.unavailable);return}
        NSWorkspace.shared.openApplication(at:app,configuration:NSWorkspace.OpenConfiguration()){ _,error in
            DispatchQueue.main.async { reply(error==nil ? .ok:.failed) }
        }
    }
    private func key(_ code:CGKeyCode,_ flags:CGEventFlags,reply:(CommandStatus)->Void){
        guard CGPreflightPostEventAccess(),let down=CGEvent(keyboardEventSource:nil,virtualKey:code,keyDown:true),
              let up=CGEvent(keyboardEventSource:nil,virtualKey:code,keyDown:false) else {reply(.unavailable);return}
        down.flags=flags;up.flags=flags
        down.post(tap:.cghidEventTap);up.post(tap:.cghidEventTap);reply(.ok)
    }
    private func report(_ action:MacAction,ok:Bool) {
        if ok {
            switch action {
            case .mic:mic.toggle()
            case .camera:camera.toggle()
            case .share:sharing.toggle()
            case .quiet:quiet.toggle()
            case .join:meeting.toggle();if !meeting {mic=false;camera=false;sharing=false}
            default:break
            }
        }
        let message=action.title+(ok ? "已完成":"执行失败")
        feedback?(message)
        if !ok || action == .build {post(message)}
        changed?()
    }
    // A long shortcut is acknowledged as dispatched. A short one (including missing
    // shortcuts) reports its actual exit status instead. Never block the UI queue.
    private func run(_ action:MacAction,_ path:String,_ args:[String],reply:@escaping (CommandStatus)->Void){
        guard jobs[action]==nil,jobs.count<4 else {reply(.failed);return}
        let process=Process(),epoch=privacyEpoch
        var answered=false
        let finish:(CommandStatus)->Void={ status in
            if !answered {answered=true;reply(status)}
        }
        process.executableURL=URL(fileURLWithPath:path);process.arguments=args
        process.standardInput=FileHandle.nullDevice;process.standardOutput=FileHandle.nullDevice;process.standardError=FileHandle.nullDevice
        process.terminationHandler={ [weak self] p in
            DispatchQueue.main.async {
                guard let self=self else{return}
                self.jobs[action]=nil
                finish(p.terminationStatus==0 ? .ok:.failed)
                if epoch==self.privacyEpoch && !screenLocked() {self.report(action,ok:p.terminationStatus==0)}
            }
        }
        do {
            try process.run();jobs[action]=process
            DispatchQueue.main.asyncAfter(deadline:.now()+0.7){finish(.ok)}
        }catch {reply(.unavailable)}
    }
    func execute(_ request:ControlCommand,reply:@escaping (CommandStatus)->Void) {
        let action=request.action, arg=request.arg
        switch action {
        case .setVolume:guard arg<=100 else {reply(.failed);return}
        case .seek:guard arg<=86400 && arg<=duration else {reply(.failed);return}
        case .copyClip,.pinClip,.clearClips:break
        default:guard arg==0 else {reply(.failed);return}
        }
        if let name=action.shortcutName {
            run(action,"/usr/bin/shortcuts",["run",name],reply:reply);return
        }
        switch action {
        case .work:
            let epoch=privacyEpoch
            launch("com.microsoft.VSCode") { [weak self] result in
                guard let self=self,result == .ok else {reply(result);return}
                guard epoch==self.privacyEpoch,!screenLocked() else {reply(.locked);return}
                self.focusUntil=self.now+1500;self.launch("com.apple.Terminal",reply:reply)
            }
        case .terminal:launch("com.apple.Terminal",reply:reply)
        case .code:launch("com.microsoft.VSCode",reply:reply)
        case .mail:launch("com.apple.mail",reply:reply)
        case .notes:launch("com.apple.Notes",reply:reply)
        case .music:launch("com.apple.Music",reply:reply)
        case .focus:focusUntil=focusUntil>now ? 0:now+1500;reply(.ok)
        case .capture:key(21,[.maskCommand,.maskShift],reply:reply)
        case .lock:key(12,[.maskCommand,.maskControl],reply:reply)
        case .desktop:key(103,[.maskSecondaryFn],reply:reply)
        case .sleep:run(action,"/usr/bin/pmset",["displaysleepnow"],reply:reply)
        case .previous,.next,.play,.seek:
            let app=musicApp=="com.spotify.client" ? "com.spotify.client":"com.apple.Music"
            let verb=action == .previous ? "previous track":action == .next ? "next track":action == .play ? "playpause":"set player position to \(arg)"
            if action == .seek {position=Int(arg);stamp=now}
            run(action,"/usr/bin/osascript",["-e","tell application id \"\(app)\" to \(verb)"],reply:reply)
        case .mute,.softer,.louder,.setVolume:
            guard let device=OutputAudio() else {reply(.unavailable);return}
            if action == .mute {reply(device.toggleMute());return}
            if action == .setVolume {reply(device.setVolume(Int(arg)));return}
            guard let level=device.percent else {reply(.unavailable);return}
            reply(device.setVolume(min(100,max(0,level+(action == .louder ? 5:-5)))))
        case .clipboard:reply(activeClips ? .ok:.disabled)
        case .copyClip,.pinClip,.clearClips:
            guard activeClips else {reply(.disabled);return}
            guard let index=shelf.slot(arg,at:now) else {reply(.unavailable);return}
            if action == .pinClip {shelf.pin(index);reply(.ok);return}
            if action == .clearClips {shelf.clear();reply(.ok);return}
            let board=NSPasteboard.general
            board.clearContents()
            let success=board.setString(shelf.values[index],forType:.string)
            lastPasteboard=board.changeCount
            reply(success ? .ok:.failed)
        default:reply(.unavailable)
        }
    }
}
