import Foundation
import AppKit
import ServiceManagement

enum Route: String, CaseIterable {
    case auto = "自动", usb = "仅 USB", wifi = "仅 Wi-Fi"
}

final class Companion: ObservableObject {
    @Published var route: Route = .auto
    @Published var wireless = false
    @Published var allowMac = true
    @Published var allowEvents = false
    @Published var allowLimits = false
    @Published var keepAwake = false
    @Published var allowControls=false
    @Published var allowClips=false
    @Published var allowNotices=false
    @Published var allowPlaying=false
    @Published var followApp=false
    @Published var profile=0
    @Published private(set) var decks=MacAction.decks
    @Published private(set) var controlMessage=""
    @Published var address = ""
    @Published var paused = false
    @Published private(set) var message = "请用 USB 数据线连接栖光"
    @Published private(set) var channel: String?
    @Published private(set) var detail = ""
    @Published private(set) var codexStatus = "未启用"
    @Published private(set) var paired = false
    @Published private(set) var pairing = false
    @Published private(set) var startup = false
    @Published private(set) var approval = false
    @Published private(set) var warning = ""
    private let defaults = UserDefaults.standard
    private let keys = PairStore()
    private let source = CodexSource()
    private let sampler = MacSampler()
    private let bridge=ControlBridge()
    private var lastControl = -100.0, lastProfilePage = -1
    private var link: LinkSession?
    private var alarm: Timer?
    private var asleep = false, locked = false, reading = false
    private var queuedPush=false
    private var nextUSBCheck = 0.0, tryUSB = 0.0, pairTill = 0.0
    private var opened = 0.0, ackAt = 0.0, wrongUSB = false
    private var now: Double { ProcessInfo.processInfo.systemUptime }

    init(){
        paired = keys.read() != nil
        route = Route(rawValue:defaults.string(forKey:"route") ?? "") ?? .auto
        wireless = defaults.bool(forKey:"wireless")
        allowMac = !defaults.bool(forKey:"disableMac")
        allowEvents = defaults.bool(forKey:"events")
        allowLimits = defaults.bool(forKey:"limits")
        keepAwake = defaults.bool(forKey:"awake")
        allowControls=defaults.bool(forKey:"controls")
        allowClips=defaults.bool(forKey:"clips")
        allowNotices=defaults.bool(forKey:"notices")
        allowPlaying=defaults.bool(forKey:"playing")
        followApp=defaults.bool(forKey:"followApp")
        profile=max(0,min(2,defaults.integer(forKey:"controlProfile")))
        if let saved=defaults.array(forKey:"controlDecks") as? [[Int]] {
            decks=MacAction.migrated(saved)
            if decks != saved {defaults.set(decks,forKey:"controlDecks")}
        }
        paused = defaults.bool(forKey:"paused")
        address = defaults.string(forKey:"address") ?? ""
        locked = screenLocked()
        bridge.changed={ [weak self] in self?.syncControls(force:true) }
        bridge.feedback={ [weak self] text in self?.controlMessage=text }
        source.onPush={ [weak self] in self?.pushUsage() }
        syncLaunch()
        let ws = NSWorkspace.shared.notificationCenter
        ws.addObserver(forName:NSWorkspace.didActivateApplicationNotification,object:nil,queue:.main){ [weak self] _ in
            if self?.followApp==true {self?.syncControls(force:true)}
        }
        ws.addObserver(forName:NSWorkspace.willSleepNotification,object:nil,queue:.main){ [weak self] _ in self?.sleep(true) }
        ws.addObserver(forName:NSWorkspace.didWakeNotification,object:nil,queue:.main){ [weak self] _ in self?.sleep(false) }
        ws.addObserver(forName:NSWorkspace.sessionDidResignActiveNotification,object:nil,queue:.main){ [weak self] _ in self?.lock(true) }
        ws.addObserver(forName:NSWorkspace.sessionDidBecomeActiveNotification,object:nil,queue:.main){ [weak self] _ in self?.lock(screenLocked()) }
        let dc = DistributedNotificationCenter.default()
        dc.addObserver(forName:NSNotification.Name("com.apple.screenIsLocked"),object:nil,queue:.main){ [weak self] _ in self?.lock(true) }
        dc.addObserver(forName:NSNotification.Name("com.apple.screenIsUnlocked"),object:nil,queue:.main){ [weak self] _ in self?.lock(false) }
        if paused {message="同步已暂停，串口已释放"}
        else if paired {schedule(0.1)}
    }

    private func syncLaunch() {
        let status=SMAppService.mainApp.status
        startup=status == .enabled || status == .requiresApproval
        approval=status == .requiresApproval
    }
    func login(_ enabled:Bool) {
        do {
            warning=""
            if enabled {try SMAppService.mainApp.register()} else {try SMAppService.mainApp.unregister()}
        } catch { warning="登录项未更新，请从应用程序文件夹启动伴侣后重试" }
        syncLaunch()
    }
    func setRoute(_ value:Route) {
        route=value
        if value == .wifi {wireless=true}
        preferences()
    }
    func commitAddress(_ new:String) {
        let ip=new.trimmingCharacters(in:.whitespacesAndNewlines)
        guard ip.isEmpty || Endpoint.validIPv4(ip) else {warning="请输入有效的 IPv4 地址，留空可自动发现";return}
        address=ip
        preferences()
    }
    func preferences() {
        warning=""
        if !wireless && route == .wifi {route = .auto}
        defaults.set(route.rawValue,forKey:"route")
        defaults.set(wireless,forKey:"wireless")
        defaults.set(address,forKey:"address")
        defaults.set(!allowMac,forKey:"disableMac")
        defaults.set(allowEvents,forKey:"events")
        defaults.set(allowLimits,forKey:"limits")
        defaults.set(keepAwake,forKey:"awake")
        defaults.set(paused,forKey:"paused")
        reconnect()
    }
    func pause() {paused.toggle();preferences()}
    func assign(_ action:Int,to slot:Int) {
        MacAction.assign(action,profile:profile,slot:slot,in:&decks)
        controlPreferences()
    }
    func controlPreferences() {
        defaults.set(allowControls,forKey:"controls")
        defaults.set(allowClips,forKey:"clips")
        defaults.set(allowNotices,forKey:"notices")
        defaults.set(allowPlaying,forKey:"playing")
        defaults.set(followApp,forKey:"followApp")
        defaults.set(profile,forKey:"controlProfile")
        defaults.set(decks,forKey:"controlDecks")
        controlMessage=""
        syncControls(force:true)
    }
    private func syncControls(force:Bool=false) {
        guard !paused,!asleep,let active=link,active.ready,
              force || now-lastControl>=1.8 || active.app != lastProfilePage else{return}
        let privacy=locked || screenLocked()
        let base=ControlState(locked:privacy,enabled:allowControls,clips:allowControls && allowClips,
                              notify:allowNotices,follow:followApp,profile:profile,decks:decks)
        let state=bridge.state(base,clipsVisible:active.app==Dashboard.controls.rawValue,mediaEnabled:allowPlaying)
        do {
            bridge.sent(try active.publish(state))
            lastControl=now;lastProfilePage=active.app
        }catch {controlMessage="快捷状态未送达，将自动重试"}
    }
    private func control(_ c:ControlCommand,reply:@escaping (CommandStatus)->Void) {
        guard !paused,!asleep,allowControls else {reply(.disabled);return}
        guard !locked,!screenLocked() else {reply(.locked);return}
        switch c.action {
        case .readVolume,.ping:reply(.disabled);return
        case .clipboard,.copyClip,.pinClip,.clearClips:
            guard allowClips,link?.app==Dashboard.controls.rawValue else{reply(.disabled);return}
        // Locally remapped keys on the device use the same finite MacAction list.
        default:break
        }
        bridge.execute(c) { [weak self] status in
            reply(status)
            guard let self=self else{return}
            if status == .ok {
                self.controlMessage=c.action.title+" · 已响应"
            } else {self.controlMessage=c.action.title+" · 请检查权限和应用状态"}
            self.syncControls(force:true)
        }
    }
    func reconnect() {
        pairing=false
        release()
        tryUSB=0
        paired=keys.read() != nil
        if paused {message="同步已暂停，串口已释放"}
        else if paired {message="正在查找已配对设备";schedule(0.2)}
        else {message="请用 USB 数据线连接栖光"}
    }
    func pair(){
        guard !screenLocked() else {return}
        paused=false
        defaults.set(false,forKey:"paused")
        warning=""
        release()
        pairing=true
        pairTill=now+45
        tryUSB=0
        message="正在查找 USB 设备"
        schedule(0.1)
    }
    func forget(){
        release()
        pairing=false
        do {
            try keys.remove()
            paired=false
            allowEvents=false;allowLimits=false;wireless=false;route = .auto;address=""
            allowControls=false;allowPlaying=false;allowClips=false;allowNotices=false;followApp=false
            controlPreferences()
            preferences()
            message="已移除本机配对，请在栖光端同时撤销"
        }catch{warning=error.localizedDescription;reconnect()}
    }
    private func lock(_ value:Bool) {
        locked=value
        if value {stopSource();bridge.privacy();controlMessage=""}
        syncControls(force:true)
        if link?.ready==true {schedule(0.05)}
    }
    private func sleep(_ value:Bool){
        if value {
            locked=true;asleep=true;release()
        } else {asleep=false;locked=screenLocked();reconnect()}
    }
    private func stopSource(){
        queuedPush=false
        if reading {source.stop();reading=false}
        codexStatus=allowEvents || allowLimits ? (locked ? "已锁屏" : "打开仪表盘后读取") : "未启用"
    }
    private func pushUsage() {
        guard reading,allowEvents,!paused,!asleep,!locked,let active=link,active.ready,
              Dashboard(rawValue:active.app)?.usesCodex==true else {queuedPush=false;return}
        queuedPush=active.awaitingLatest
        if !queuedPush {step()}
    }
    func release(){
        alarm?.invalidate();alarm=nil
        if let active=link,active.ready {_ = try? active.publish(ControlState(locked:true))}
        link?.close();link=nil
        bridge.privacy();lastControl = -100;lastProfilePage = -1
        channel=nil;detail=""
        stopSource();sampler.reset()
    }
    private func schedule(_ delay:Double) {
        alarm?.invalidate()
        guard !paused,!asleep else{return}
        let timer=Timer(timeInterval:delay,repeats:false){ [weak self] _ in self?.step() }
        timer.tolerance=min(0.12,delay/20)
        RunLoop.main.add(timer,forMode:.common)
        alarm=timer
    }
    private func failure(_ info:String) {
        let usb=link?.endpoint.kind == .usb
        release()
        message=info
        if usb && !pairing {tryUSB=now+10}
        schedule(usb && route == .auto && wireless ? 0.2:3.5)
    }
    private func open() {
        let useUSB=pairing || (route != .wifi && (now>=tryUSB || !wireless || route == .usb))
        if useUSB {
            let ports=espPorts()
            if ports.count==1 {
                do {try install(.usb,ports[0]);return}
                catch {message=error.localizedDescription;tryUSB=now+10}
            } else {message=ports.isEmpty ? "等待 USB 数据线连接":"请仅保留要连接的一台 ESP 设备"}
        }
        if !pairing && route != .usb && wireless && paired {
            do {
                nextUSBCheck=max(now+6,tryUSB)
                try install(.wifi,address.isEmpty ? "255.255.255.255":address)
                return
            }catch{message=error.localizedDescription}
        }
        schedule(3)
    }
    private func install(_ type:Transport,_ target:String) throws {
        let endpoint=try Endpoint(type,target)
        let connection=LinkSession(endpoint:endpoint,store:keys)
        connection.allowPair=pairing
        link=connection
        opened=now
        wrongUSB=false
        ackAt=0
        connection.status={ [weak self] text in
            guard let self=self else{return}
            self.message=text
            self.wrongUSB = !self.pairing || self.link?.canPair==false
        }
        connection.onFailure={ [weak self] error in self?.failure(error) }
        connection.onControl={ [weak self] request,reply in self?.control(request,reply:reply) }
        connection.onReady={ [weak self] in
            guard let self=self,let active=self.link else{return}
            let fresh=self.channel==nil
            self.channel=type.rawValue
            self.paired=true
            self.pairing=false
            self.message=(Dashboard(rawValue:active.app) ?? .idle).title
            if Dashboard(rawValue:active.app)?.usesCodex != true && self.reading && !self.backgroundEvents {self.stopSource()}
            self.syncControls(force:fresh)
            if fresh {self.schedule(0.02)}
        }
        connection.onReceipt={ [weak self] a in
            guard let self=self else{return}
            self.ackAt=self.now
            self.message=(Dashboard(rawValue:a.app) ?? .idle).title
            self.detail = a.app==0 ? "" : (a.error==0 ? "显示往返 \(Int(round(Double(a.elapsed)/1000))) ms":"本次未显示")
            if Dashboard(rawValue:a.app)?.usesCodex != true && self.reading && !self.backgroundEvents {self.stopSource()}
            if self.lastProfilePage != a.app {self.syncControls()}
            if self.queuedPush {self.pushUsage()}
        }
        message="正在验证 \(type.rawValue)"
        schedule(0.8)
        connection.hello()
    }
    private var backgroundEvents:Bool {allowEvents && allowNotices && !locked}
    private func step(){
        guard !paused,!asleep else{return}
        if pairing && now>=pairTill {pairing=false;release();message="配对超时，请重新发起";return}
        guard let active=link else {open();return}
        if active.endpoint.kind == .wifi && route == .auto && now>=nextUSBCheck {
            nextUSBCheck=now+8
            if espPorts().count==1 {release();open();return}
        }
        if !active.ready {
            if !pairing && (wrongUSB || now-opened>4) {
                failure(wrongUSB ? message:"尚未发现栖光，稍后重试")
                return
            }
            schedule(0.8);active.hello();return
        }
        if now-active.lastReceived>7 {failure("连接已断开，正在重新查找");return}
        let dashboard=Dashboard(rawValue:active.app) ?? .idle
        syncControls()
        let privacy=locked || screenLocked()
        let options=dashboard.options(SourceOptions(awake:keepAwake && active.endpoint.kind == .usb,locked:privacy,system:allowMac,events:allowEvents,quota:allowLimits))
        var extra:[Int]=[]
        if options.events || options.quota || (backgroundEvents && !privacy) {
            source.includeEvents=options.events || (backgroundEvents && !privacy)
            source.includeLimits=options.quota
            if !reading {
                reading=true;source.start()
                if options.events {schedule(1);return}
            }
            extra=source.sample()
            bridge.task(extra)
            codexStatus=source.status
        }else{stopSource()}
        if dashboard == .idle {
            detail=""
            schedule(2.5);active.hello()
            return
        }
        if ackAt>0 && now-ackAt>3 {detail="正在等待设备回执"}
        let current=options.system ? sampler.sample() : MacMetrics()
        queuedPush=false
        do {try active.send(options.fields(current,extra));schedule(1)}
        catch {failure(error.localizedDescription)}
    }
}
