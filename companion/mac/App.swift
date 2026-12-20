import SwiftUI
import ServiceManagement

@main
struct Entry {
    @MainActor static func main() {
        if CodexSource.runCLI() {return}
        if CommandLine.arguments.dropFirst().contains(where:{$0.hasPrefix("--")}) {exit(Bench().run())}
        MenuApp.main()
    }
}
struct MenuApp: App {
    @StateObject private var link=Companion()
    var body: some Scene {
        MenuBarExtra {
            LinkPanel(model:link)
        } label: {
            Image(systemName:link.paused ? "pause.circle" : link.channel==nil ? "display" : "waveform.path.ecg.rectangle")
                .accessibilityLabel("栖光伴侣")
        }.menuBarExtraStyle(.window)
    }
}

private struct LinkPanel: View {
    @ObservedObject var model:Companion
    @State private var page=0
    @State private var ip=""
    @State private var confirm=false
    @Environment(\.colorScheme) var scheme
    var body: some View {
        VStack(alignment:.leading,spacing:12) {
            HStack(spacing:9) {
                Image(nsImage:NSApplication.shared.applicationIconImage).resizable().frame(width:34,height:34)
                Text("栖光伴侣").font(.system(size:16,weight:.semibold))
                Spacer()
                Circle().fill(model.channel != nil ? Color.green : model.paused ? Color.orange : Color.secondary).frame(width:7,height:7)
                Text(model.channel ?? (model.paused ? "已暂停" : "未连接")).font(.callout).foregroundStyle(.secondary)
            }
            HStack(spacing:12) {
                Image(systemName:model.channel=="Wi-Fi" ? "wifi":"display").font(.title2).foregroundStyle(.blue)
                    .frame(width:36,height:36).background(.blue.opacity(0.10),in:RoundedRectangle(cornerRadius:10))
                VStack(alignment:.leading,spacing:4){
                    Text("栖光 · 晨屿").font(.headline)
                    Text(model.message).font(.callout).foregroundStyle(.secondary).fixedSize(horizontal:false,vertical:true)
                }
                Spacer(minLength:0)
                if model.pairing {
                    Button("取消"){model.reconnect()}
                }else if !model.paired {
                    Button("配对"){model.pair()}.buttonStyle(.borderedProminent)
                }else{
                    Button(model.paused ? "继续":"暂停"){model.pause()}.help("暂停时立即释放串口，供烧录或调试使用")
                }
            }.padding(12).background(.blue.opacity(scheme == .light ? 0.08 : 0.15),in:RoundedRectangle(cornerRadius:13))
            Picker("页面",selection:$page){
                Text("同步").tag(0)
                Text("快捷键").tag(1)
                Text("权限").tag(2)
                Text("连接与设置").tag(3)
            }.pickerStyle(.segmented).labelsHidden()
            switch page {
            case 1: keys
            case 2: permissions
            case 3: settings
            default: dashboard
            }
            if !model.warning.isEmpty {
                Text(model.warning).foregroundStyle(.orange).font(.callout).fixedSize(horizontal:false,vertical:true)
            }
            Divider()
            HStack {
                Text(model.detail.isEmpty ? "本机同步 · 仅限已配对设备" : model.detail)
                    .font(.caption).foregroundStyle(.secondary).monospacedDigit()
                Spacer()
                Button("退出伴侣"){model.release();NSApp.terminate(nil)}.keyboardShortcut("q")
            }
        }.padding(16).frame(width:392).toggleStyle(.switch).controlSize(.small)
        .onAppear {ip=model.address}
        .confirmationDialog("移除此 Mac 保存的设备配对？",isPresented:$confirm) {
            Button("移除配对",role:.destructive){model.forget();ip=""}
            Button("取消",role:.cancel){}
        }message:{Text("会停用无线、控制和个人数据源。在栖光端也需撤销，之后才能重新配对。")}
    }
    private func setting(_ key:ReferenceWritableKeyPath<Companion,Bool>)->Binding<Bool>{
        Binding(get:{model[keyPath:key]},set:{v in model[keyPath:key]=v;model.preferences()})
    }
    private func row(_ symbol:String,_ text:String,_ key:ReferenceWritableKeyPath<Companion,Bool>,_ color:Color)->some View {
        Toggle(isOn:setting(key)) {
            HStack(spacing:8){
                Image(systemName:symbol).foregroundStyle(color).font(.system(size:14,weight:.medium)).frame(width:20)
                Text(text).font(.body)
                Spacer()
            }
        }.padding(.vertical,2)
    }
    private var dashboard:some View {
        VStack(alignment:.leading,spacing:10){
            row("cpu","Mac 系统指标",\.allowMac,.blue)
            row("waveform.path.ecg","本机 Codex 任务事件",\.allowEvents,.teal)
            row("speedometer","Codex 账户额度",\.allowLimits,.purple)
            if model.allowEvents || model.allowLimits {
                Text(model.codexStatus).font(.callout).foregroundStyle(.secondary).lineLimit(3)
            }
            Text("仪表盘、桌面和待机页按需采样。Codex 仅同步数值和状态，不传输对话。锁屏时隐藏任务和额度。")
                .font(.caption).foregroundStyle(.secondary).fixedSize(horizontal:false,vertical:true)
            if let note=Bundle.main.url(forResource:"README",withExtension:"md",subdirectory:"Codex") {
                Button("区间均速与实时估算说明"){
                    NSWorkspace.shared.open(note)
                }.buttonStyle(.link)
            }
            Divider()
            row("sun.max","USB 接电时仪表盘常亮",\.keepAwake,.orange)
        }
    }
    private func controlToggle(_ symbol:String,_ title:String,_ key:ReferenceWritableKeyPath<Companion,Bool>,_ color:Color)->some View {
        Toggle(isOn:Binding(get:{model[keyPath:key]},set:{model[keyPath:key]=$0;model.controlPreferences()})){
            HStack(spacing:8){
                Image(systemName:symbol).foregroundStyle(color).font(.system(size:14,weight:.medium)).frame(width:20)
                Text(title).font(.body)
                Spacer()
            }
        }.padding(.vertical,2)
    }
    private var keys:some View {
        VStack(alignment:.leading,spacing:10){
            Picker("快捷台",selection:Binding(get:{model.profile},set:{model.profile=$0;model.controlPreferences()})){
                Text("常用").tag(0)
                Text("影音").tag(1)
                Text("会议").tag(2)
            }.pickerStyle(.segmented).labelsHidden()
            LazyVGrid(columns:[GridItem(.flexible()),GridItem(.flexible())],spacing:8){
                ForEach(0..<8,id:\.self){ index in
                    let id=model.decks[model.profile][index]
                    let current=MacAction(rawValue:id) ?? .notes
                    Menu {
                        ForEach(MacAction.assignable,id:\.self){ item in
                            if let command=MacAction(rawValue:item){
                                Button{model.assign(item,to:index)}label:{
                                    Label(command.title,systemImage:id==item ? "checkmark":command.symbol)
                                }
                            }
                        }
                    } label:{
                        HStack(spacing:6){
                            Text(String(format:"%02d",index+1)).foregroundStyle(.secondary).font(.caption2).monospacedDigit()
                            Image(systemName:current.symbol).foregroundStyle(.teal).frame(width:18)
                            Text(current.title).lineLimit(1)
                            Spacer(minLength:1)
                            Image(systemName:"chevron.down").foregroundStyle(.secondary).font(.caption2)
                        }.padding(9).contentShape(Rectangle())
                    }.menuStyle(.borderlessButton).menuIndicator(.hidden)
                     .background(Color.secondary.opacity(0.09),in:RoundedRectangle(cornerRadius:9))
                     .accessibilityLabel("第 \(index+1) 个快捷键，\(current.title)")
                }
            }
            if !model.allowControls {
                Button("前往权限页启用快捷控制"){page=2}.buttonStyle(.link)
            } else {
                Text(model.controlMessage.isEmpty ? "选择已有操作会交换两个键位，修改后自动保存。" : model.controlMessage)
                    .font(.caption).foregroundStyle(.secondary).fixedSize(horizontal:false,vertical:true)
            }
            Text("构建与会议按键调用本机同名快捷指令，例如「栖光运行构建」「栖光麦克风」。请先在“快捷指令”中创建。")
                .font(.caption).foregroundStyle(.secondary).fixedSize(horizontal:false,vertical:true)
        }
    }
    private var permissions:some View {
        VStack(alignment:.leading,spacing:9){
            controlToggle("command","允许快捷控制",\.allowControls,.teal)
            controlToggle("doc.on.clipboard","同步最近三条短文本",\.allowClips,.purple).disabled(!model.allowControls)
            controlToggle("music.note","同步音乐播放信息",\.allowPlaying,.pink)
            controlToggle("bell","任务和操作结果通知",\.allowNotices,.orange)
            controlToggle("macwindow.on.rectangle","跟随前台应用切换快捷台",\.followApp,.blue)
            Text("仅响应已配对设备的预设按键，锁屏时暂停。截屏、锁屏和显示桌面需辅助功能权限，播放控制需自动化权限。同时开启任务事件和通知后，后台也会读取任务状态。")
                .font(.caption).foregroundStyle(.secondary).fixedSize(horizontal:false,vertical:true)
            Text("剪贴板为单独授权，仅在快捷台打开时读取。预览会出现在设备上，请勿复制敏感内容。记录仅暂存在内存中。")
                .font(.caption).foregroundStyle(.secondary).fixedSize(horizontal:false,vertical:true)
        }
    }
    private var settings:some View {
        VStack(alignment:.leading,spacing:10){
            Picker("连接方式",selection:Binding(get:{model.route},set:{model.setRoute($0)})){
                ForEach(Route.allCases,id:\.rawValue){v in Text(v.rawValue).tag(v)}
            }.labelsHidden().pickerStyle(.segmented)
            row("wifi","允许已配对的局域网连接",\.wireless,.blue)
            if model.wireless {
                HStack {
                    TextField("设备 IPv4 地址，留空自动发现",text:$ip)
                        .onSubmit{model.commitAddress(ip)}
                    Button("应用"){model.commitAddress(ip)}.disabled(ip==model.address)
                }
                Text("自动模式优先使用 USB。仅在可信局域网启用无线同步。")
                    .font(.caption).foregroundStyle(.secondary).fixedSize(horizontal:false,vertical:true)
            }
            Toggle(isOn:Binding(get:{model.startup},set:{model.login($0)})) {
                HStack{Image(systemName:"person.crop.circle").foregroundStyle(.secondary).frame(width:20);Text("登录时启动").font(.body);Spacer()}
            }
            if model.approval {Button("在系统设置中允许登录项"){SMAppService.openSystemSettingsLoginItems()}}
            Divider()
            HStack{
                Button("重新连接"){model.reconnect()}.disabled(model.paused||model.pairing)
                Spacer()
                if model.paired {Button("移除本机配对",role:.destructive){confirm=true}}
            }
            Text("需要刷机或查看串口日志时，请先暂停同步。").font(.caption).foregroundStyle(.secondary)
        }
    }
}
