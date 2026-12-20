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
    @State private var setup=false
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
            Picker("页面",selection:$setup){
                Text("同步").tag(false)
                Text("连接与设置").tag(true)
            }.pickerStyle(.segmented).labelsHidden()
            if setup {settings} else {dashboard}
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
        }.padding(16).frame(width:352).toggleStyle(.switch).controlSize(.small)
        .onAppear {ip=model.address}
        .confirmationDialog("移除此 Mac 保存的设备配对？",isPresented:$confirm) {
            Button("移除配对",role:.destructive){model.forget();ip=""}
            Button("取消",role:.cancel){}
        }message:{Text("会停用无线与 Codex 数据源。在栖光端也需撤销，之后才能重新配对。")}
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
            row("terminal","本机 Codex 任务事件",\.allowEvents,.teal)
            row("speedometer","Codex 账户额度",\.allowLimits,.purple)
            if model.allowEvents || model.allowLimits {
                Text(model.codexStatus).font(.callout).foregroundStyle(.secondary).lineLimit(3)
            }
            Text("仅在对应仪表盘打开时采样。Codex 从本机近期记录提取数值和状态，不保存或传输对话正文。锁屏时隐藏任务和额度。")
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
