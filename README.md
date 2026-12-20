# 栖光 OS 0.20.0 · ESP32-C5 个人助手

微雪 [ESP32-C5-Touch-LCD-3.5-C](https://docs.waveshare.net/ESP32-C5-Touch-LCD-3.5/) 上运行的横竖屏个人助手。首次使用有八个应用，底部横条返回桌面，右下角打开最近任务。小智使用微雪官方 AIChats 适配，点一次「开始对话」，回答结束后自动听下一句。设备侧没有打字框、自建模型和自定义工具。

[0.6.0 真机记录与限制](design/M6-验收记录.md) · [功能清单](design/栖光OS-功能清单.md) · [M2 回退记录](design/M2-验收记录.md)

## 0.20.0 实体按键与独立 Mac 控制

[操作指南与实测](design/0.20.0-按键与控制.md) · [Mac 控制安装包](apps/mac_control/15.qapp) · [应用源码和 SDK 接口](apps/mac_control/README.md)

![实体按键](design/m20/buttons.png) ![Mac 控制](design/m20/control.png)

- PWR 单击亮屏或熄屏，双击进入或退出智能待机。BOOT 单击回桌面，双击显示最近任务，长按 0.6 秒开始或结束小智连续对话。熄屏时首次操作只唤醒。
- 在「设置 → 实体按键」点选手势，可改为打开任意已安装应用。右上角齿轮可关闭应用内的 BOOT 单击动作，调整长按时间或恢复默认。按键测试页只计数，PWR 硬件长按关机始终有效。
- 在 0.20.0 或更新版本上传并安装 `15.qapp`，即可从「全部应用」或组件桌面底栏进入 Mac 控制。卸载后底栏隐藏入口，重装后恢复。Mac 状态、Codex 和 Mac 控制分别管理。沿用栖光伴侣 1.1.1 与原有配对。

## 智能待机、组件与 Mac 联动

[快捷台更新](design/0.19.1-快捷台.md) · [0.19.0 性能基准](design/0.19.0-验收记录.md) · [栖光伴侣 1.1.1 使用说明](companion/mac/README.md)

![日常桌面](design/m19/daily.png) ![海岸晨光](design/m19/coast.png) ![常用快捷台](design/m191/deck.png)

- 开机进入「日常」。向左滑依次查看「开发」「生活」，向右滑可回到经典桌面。长按组件或点右上角铅笔，拖动换位、调整尺寸、增删或替换，点完成保存。横竖屏共用布局。
- 点底栏最右侧的日出图标进入待机，左右滑切换八个场景，点左下角可固定场景，右下角管理低亮与隐私。上滑回桌面。接电时默认按照熄屏时间进入待机，设置为「从不」时只在桌面或待机页闲置两分钟后调暗。
- 安装「Mac 控制」后，从组件桌面底栏最左侧打开。先在已配对的栖光伴侣 1.1.1「权限」中打开「允许快捷控制」。常用、影音、会议各有八个可换按键。常用页默认显示备忘录、邮件、显示桌面、音乐、截取区域、剪贴板、专注计时和锁定 Mac。构建和会议操作需要在 Mac 配置同名快捷指令。设备只发送固定操作编号和有限参数。
- 从桌面下滑或点铃铛查看通知。Mac 任务、媒体、剪贴板分别授权。服务卡显示本机 Mac 伴侣的连接和最近指令往返时间。

仓库中的图片使用相同的 LVGL 页面和演示数据渲染。固件默认不含测试命令。原有配对可沿用，更新前先暂停旧伴侣，避免串口冲突。

## 历史版 0.15.0 下载与安装

在 [v0.15.0 发布页](https://github.com/1906374092/esp32-c5-system/releases/tag/v0.15.0) 下载安装包和 SHA-256 校验文件。

| 下载 | 适用范围 |
| --- | --- |
| [栖光 OS 固件与应用包](https://github.com/1906374092/esp32-c5-system/releases/download/v0.15.0/QiguangOS-0.15.0-ESP32C5.zip) | ESP32-C5 应用分区镜像、TF 卡应用库、四个签名独立应用、SDK 和说明 |
| [栖光伴侣 Universal](https://github.com/1906374092/esp32-c5-system/releases/download/v0.15.0/Qiguang-Mac-Universal.zip) | macOS 13 及以上，支持 Intel 和 Apple 芯片。本地签名，未经 Apple 公证 |

**刷写前请核对板型和[分区表](partitions.csv)，备份原有 Flash。** 固件压缩包中的镜像仅用于已有对应栖光分区的设备，不能直接写入原厂分区。独立应用可通过[无线管理](web/README.md)安装。自建固件若需自行签名，请使用自己的开发密钥，参见 [SDK 说明](sdk/README.md)。

![Mac 状态](design/m15/mac-480.png) ![Codex](design/m15/codex-interval-480.png)

## 0.15.0 双仪表盘

[实机验收和速度口径](design/0.15.0-验收记录.md) · [栖光伴侣](companion/mac/README.md) · [Mac 状态](apps/dashboards/13.qapp) · [Codex](apps/dashboards/14.qapp)

打开「全部应用」里的 Mac 状态或 Codex。在 Mac 启动栖光伴侣，通过菜单栏显示器图标管理同步。首次配对使用 USB 数据线，在两端确认。若要在拔线后继续同步，在设备连接页和伴侣「连接与设置」中分别允许局域网。要使用串口或重新刷机，先暂停或退出伴侣。

默认开启 Mac 系统指标。查看 Codex 时，在伴侣「同步」中按需打开「本机 Codex 任务事件」和「Codex 账户额度」。本地会话通常只能提供相邻统计点的区间均速，可能包含推理与工具输出。接入匹配分词器的流式客户端后才能展示最近三秒的可见文本速度。详见[数据源与速率](companion/codex/README.md)。

两款应用可独立卸载和重装。0.11.0 或更早的系统需先升级宿主以提供图表与伴侣接口。两个仪表盘共享一次配对，卸载应用不会解除配对。

## 0.11.0 晨屿

[设备界面与实机验收](design/0.11.0-验收记录.md) · [计算器 v2](apps/calculator/v2/11.qapp) · [设备信息 v4](apps/service_demo/v4/12.qapp)

默认横屏。轻点时间进入时钟，轻点日期进入日程，轻点天气查看八小时或三日预报。左下九点图标打开全部应用，右上角「编辑桌面」可调整快捷方式。先点掉要替换的编号，再点新图标并保存。设置固定在最后一格，其他五格可留空。旧版默认布局仅迁移一次，个人排列、亮度和方向保留。

「设置 → 壁纸」可选晨屿、松岚、暮海、窗边咖啡和相册照片。在「显示」切换方向。最近任务保留最多三张可见卡片的绘制缓存，三项以上可循环滑动。关闭卡片会结束对应任务。小智继续使用官方语音服务，离开对话页停止采音。

安装包与固件分别升级。使用同一开发密钥，计算器选择 `apps/calculator/v2/calculator.c`，版本设为 2。设备信息选择 `apps/service_demo/v4/service_demo.c`，版本设为 4，并带上 `--services`。旧入口继续生成旧包。桌面和应用页的离线测试运行 `sh tests/preview_render.sh`、`sh tests/preview_check.sh --stress`、`sh tests/preview_apps.sh`、`sh tests/preview_store.sh` 和 `sh tests/preview_native.sh`。

## 0.10.1 文件管理

[操作指南](web/README.md) · [目录与传输实测](design/0.10.1-验收记录.md)

在浏览器「文件管理」里从 TF 卡根目录进入任意文件夹，也可以新建子目录。上传区显示实际目标路径，支持选择文件和拖入。点路径栏可以直接回到任意上级。目录分页按需读取，不索引整张卡，已有同名文件不会被替换。已配对的客户端能浏览应用数据，请只在可信网络使用。

## 0.10.0 无线管理

[连接与使用](web/README.md) · [设备信息 v2](apps/service_demo/v2/12.qapp) · [验收记录](design/0.10.0-验收记录.md)

在「设置 → Wi-Fi → 无线管理」开启 10 分钟的本地管理窗口。手机扫码，电脑输入设备显示的网址和六位配对码。浏览器可上传、安装、更新、卸载和重装签名独立应用，双向传输文件，并查看系统版本、电量与 TF 卡空间。传输使用本地 HTTP，请选可信网络。离开设备管理页即关闭服务。没有路由器时在「手机配网」中连接临时加密热点，打开热点首页上的「无线管理」。

开发调试可运行 `node tests/test_manager_ui.mjs`、`sh tests/test_transfer.sh` 和 `sh tests/test_deploy.sh apps/service_demo/v2/12.qapp`。最后一项需要本机 mbedcrypto 库，详见测试脚本。专用诊断开关 `QG_WIRE_TEST=ON` 会在设备连接 Wi-Fi 后通过真实 HTTP 接口测试文件往返，且仅在 12 号位空闲时执行设备信息安装、升级、卸载和重装，保留 v2。测试期间不要操作屏幕。日常构建需关闭此开关。

## 0.9.0 桌面和任务卡片

[真机对照和测量数据](design/0.9.0-验收记录.md) · [扩展 SDK](sdk/README.md) · [设备信息示例包](apps/service_demo/12.qapp)

桌面和应用列表复用最近一次完整绘制，时间、天气、布局、壁纸、网络及电量发生变化时重新生成。最近任务横向滑动只更新移动区域，保留原来的点击恢复和上滑关闭手势。运行中的专注倒计时、内存不足和纵向手势使用普通绘制路径。

SDK 新增异步 HTTPS GET、按应用编号分开的 TF 键值读写，以及时间、电池、Wi-Fi、屏幕方向和可用内存查询。已有的计算器继续使用原包。「设备信息」是可选示例，不会自动安装到日常系统。示例联网只请求固定坐标的公开天气数据。

## 从 TF 卡运行独立应用

本机的「全部应用 → 计算器」使用独立的 [11.qapp](apps/calculator/11.qapp)。在最近任务中可以继续上一次计算，上滑关闭会清空结果。日常固件没有链接计算器程序。安装记录和签名对应的内容摘要放在设备上，每次从 TF 卡加载原包，因此请保留卡内文件。

[计算器源码](apps/calculator/calculator.c) · [应用开发与签名](sdk/README.md) · [真机对照结果](design/0.8.0-验收记录.md)

![横屏计算器](design/m8/calculator.png) ![竖屏计算器](design/m8/calculator-portrait.png)

保持 ABI 1 的应用可以独立编译和安装。ABI 提供文本、按钮、色块、格式化和 512 字节会话状态。扩展系统接口或补充未包含的字形仍需更新固件。独立应用与系统同权限，仅运行自己编译并签名的代码。

## 应用库和语音助手

![应用库](design/m7/library.png)

从「全部应用」或「设置」打开「应用库」。点「可安装 → 快捷指南 → 安装」即可试用。点「放到首页」可选择要替换的图标。若有空位，系统会优先填入。长按图标进入详情，卸载时会检查卡内原包并要求确认。个人数据留在原处。系统设置始终可用。

[安装、重装和自制卡片指南](app-library/README.md) · [验收与性能边界](design/0.7.0-验收记录.md) · [换位置](design/m7/replace.png) · [竖屏应用库](design/m7/library-portrait.png)

![小智回答](design/m7/speaking.png)

小智按一次开始，播完自动切回收音。播报中可点「打断」，暂时离开可「暂停」。右上角回看最近 8 轮，记录只放在内存中，开始新对话或关闭任务时清空。离开页面会停止收音。90 秒未识别到语音时暂停，点「继续」恢复。本机已验证两轮自动衔接。此版本采用轮流说话的方式，播报时想插话需先点「打断」。

![天气](design/m7/weather.png)

天气支持[逐时与三日预报](design/m7/daily.png)。点明天或后天能看对应天气，点「回到现在」复位。顶部点城市进入手机设置。断网时用上次成功的数据，并标明缓存。以上图片由固件界面渲染，内容为模拟样例。

## 第一次使用

1. 在「设置 → Wi-Fi → 手机配网」打开临时热点。已有网络时，入口叫「手机设置」。用手机相机扫描热点码，提示无互联网时选择保留连接。未识别时可按屏幕上的名称和密码手动加入。设备只接受一部手机，热点约 10 分钟后自动关闭。
2. 手机接入后会尝试弹出设置页。如果没有弹窗，扫设备上的第二个码，或在浏览器打开 [http://192.168.4.1/](http://192.168.4.1/)。点选附近网络，输入路由器密码后连接。隐藏网络可手动填写。试连时手机可能因信道切换而断开，请看设备结果。失败可重新加入同一个热点，直接更正并重试。取得 IP 并保存成功后热点自动关闭。更换网络失败时，退出配网会恢复原设置。
   如需更改城市、时区、日程，请在提交 Wi-Fi 前保存，或随时重新进入「手机设置」。填写城市后才向 Open-Meteo 请求预报。时区为固定 UTC 偏移，不自动跟随夏令时。
3. 在「小智」点「开始对话」。出现激活码时，用自己的手机访问 [小智](https://xiaozhi.me) 完成绑定，返回设备点「开始对话」。设备显示「正在听」后说话。离开前台即请求停止录音和播报，关掉任务卡会清除字幕。小智需要网络，音频由官方服务处理。若激活码已过期，重新点按。
4. 从「全部应用」开启相机或相册。拍照存入 TF 卡的 `/photo` 目录。相册内左右滑动切图，删除需确认。选作桌面壁纸时可预览两个方向，应用后保存在板载 Flash。内置壁纸、时钟、专注和本地日程可离线使用。
5. 把 MP3 放在 TF 卡的 `/music` 根目录，最多索引 512 首。点播放器图标可重扫，拖动进度条按文件位置跳转，VBR 曲目进度为近似值。回桌面继续播放，关闭卡片停止。开始小智对话会自动暂停音乐，结束后手动继续。
6. 「设置 → 蓝牙」仅支持 BLE 外设。开启后点扫描，10 秒后停止。点设备行确认配对，核对配对码。可重新连接、断开、忘记，保留最多 3 个绑定和 1 个活动连接。加密连接后可识别 TI FFE1 或 Nordic LBS 按钮通知，不提供经典蓝牙耳机播放。
7. 取卡前在「设置 → 存储」安全卸载。歌曲播放时先暂停，照片写入完成后再取卡。清理缓存仅清相册可重建文件。请勿在操作中拔卡。设备不会格式化 TF 卡。

Wi-Fi 凭据、配对信息和小智身份保存在板上。此开发板未开启 Flash 加密，物理读取可能取得凭据。手机管理页仅在临时 WPA2 热点内提供 HTTP 服务。请勿分享二维码、密码、激活码、整片 Flash 备份或未脱敏的串口日志。

## 配网说明与 0.6.1 验证记录

设备打开临时热点后会自动扫描。手机按信号强度查看最多 10 个不同名称的网络，列表显示频段、信号强度和密码要求。同名网络仅显示信号最强的一项。点选后设备会从刚测得的信道开始尝试连接。支持开放网络、WPA2 和 WPA3 个人网络，暂不支持企业账号认证。密码只在手机上输入，不会回传到状态接口。

- 若提示「未找到网络」，先点「重新扫描」。确认设备在路由器附近，隐藏网络需手动输入完整名称。
- 若提示「认证失败」，可点「显示」核对密码后重试。选择另一个网络会清空旧密码。若提示「获取地址超时」，请检查路由器的 DHCP 地址分配。
- 若手机因频段切换离开热点，请先看设备结果。若未成功，重新连接设备屏幕上的同一个热点，再打开设置页。页面不会自动重发密码。
- 「已连接」表示路由器已分配 IP 且网络设置已写入板载存储。外网可用性、小智激活和天气更新需要分别确认。

设备使用 [ESP-IDF 的 AP 与 STA 共存模式](https://docs.espressif.com/projects/esp-idf/en/release-v5.5/esp32c5/api-guides/wifi.html)，通过[热点引导页](https://github.com/espressif/esp-idf/tree/v5.5.5/examples/protocols/http_server/captive_portal)兼容手机自动弹窗。只有热点接口可访问 HTTP 设置服务，路由器的 DNS 配置不变。

本次板上验证中，两次双频扫描均发现 3 个网络。调整被动信道停留时间后，从开始扫描到结果返回由 12.15 秒降为 6.89 秒，耗时会随环境变化。板内通过热点地址访问设置页、状态接口和模拟系统探测，分别得到 200、200 和 303。连续两次连接随机不存在的网络均返回未找到网络，热点凭据与原设置保持不变。

日常版 0.6.1 在同一台 ESP32-C5 上完成手机实测。热点启动后约 6.83 秒扫描到 3 个网络。手机接入、打开页面并提交选网信息后，设备用 2.18 秒取得路由器分配的 IP 并写入配置，随后完成网络校时。用户确认屏幕显示「已连接并保存」。临时热点关闭后仍保持联网。上述时间来自本次串口记录，未记录网络名或密码。

![横屏桌面](design/m6/home.png)

上图及本段链接为 0.6 系列的历史截图。时间、电量、天气、相片和日程使用仅供测试的样例。另见[设置](design/m6/settings.png)、[小智](design/m6/voice.png)、[竖屏设置](design/m6/portrait.png)、[最近任务](design/m6/tasks.png)、[壁纸](design/m6/walls.png)、[天气](design/m6/weather.png)、[相册](design/m6/album.png)、[日程](design/m6/agenda.png)和[音乐](design/m6/music.png)。

## 上手

| 操作 | 结果 |
| --- | --- |
| 轻点专注，选 15、25 或 45 分钟，点开始 | 可暂停、继续和重置。回桌面后顶部显示剩余时间，点数字恢复。到期亮屏提示 |
| 点底部横条 | 回到桌面。计时继续，任务保留 |
| 从底边上滑，或点右下叠卡 | 左右切换，点卡恢复。上滑当前卡或点 × 结束。关闭专注会停止计时 |
| 设置 → 显示 | 调亮度、切换方向、轻点自动熄屏一行循环选择 30 秒、2 分钟、5 分钟、从不。默认 2 分钟。熄屏后第一触只唤醒 |
| 左滑或点全部应用 | 浏览已安装的应用，左右翻页。长按图标管理首页位置、替换、移出或隐藏。设置在末位且不能隐藏 |
| 设置 → 应用库 | 安装、卸载、重装或恢复隐藏的图标。移出首页和关闭任务互不影响。修改布局后可点撤销 |
| 设置 → 关于 | 核对 TF 卡可用空间、RTC 和偏好保存状态。桌面电池填充为绿色时表示正在充电 |

偏好写入独立的 `qg_prefs` 分区，连续调节结束约半秒后保存。重启恢复方向、亮度、熄屏时长和图标布局。最近任务和进行中的计时仅保留在内存。时间来自 PCF85063。若时钟掉电，桌面显示「时间待同步」。TF 挂载失败时仍可使用桌面和专注，不会自动格式化。

## 阶段范围

| 阶段 | 实现位置 |
| --- | --- |
| M0 | [分区表](partitions.csv)与[依赖准备脚本](tools/prepare_lvgl.py)。整片原厂备份单独保存在仓库外 |
| M1 | [板级驱动](main/board.c)负责 ST7796、FT6336、CH32 扩展器、AXP2101、RTC 和共用 SPI2 的 TF 卡。[主任务](main/main.c)负责双缓冲、时钟、NVS 和存储工作线程 |
| M2 | [状态模型](main/shell_model.c)管理稳定应用 ID、首页、隐藏、迁移、任务和计时。[LVGL 界面](main/shell_ui.c)处理页面、手势、按下反馈和休眠 |
| M3 | 小智只按微雪 [AIChats](https://github.com/waveshareteam/ESP32-C5-Touch-LCD-3.5/blob/main/examples/factory/components/XiaozhiApp/README_ZH.md) 官方路径适配。点一次发起连续对话，不注册自定义工具 |
| M4 | [媒体服务](main/qg_media.c) 在独立任务上执行取景、照片编解码、文件和双槽壁纸写入 |
| M5 | [低功耗蓝牙](main/qg_ble.c) 使用 NimBLE Central。[设置与应用页面](main/apps_ui.inc) 只读服务状态和提交命令 |
| M6 | [网络服务](main/qg_net.c) 提供本地手机页面、日程和天气缓存。[音频服务](main/qg_audio.cpp) 统一管理音量、音乐、专注提示与对话 |
| M7 | [原生加载器](main/qg_native.c) 校验签名，检查 ELF 结构，在 PSRAM 中加载和释放程序。系统仅在前台保留一个独立应用的代码 |
| M8 | [SDK](sdk/README.md)、[计算器](apps/calculator/calculator.c)、[界面与生命周期](main/native_ui.inc)、[真机基准](tests/native_device.inc) |
| M9–M11 | [桌面缓存和任务卡片](main/render_cache.inc)、[无线管理](web/README.md)、桌面与内置应用样式 |
| M12–M15 | [栖光伴侣](companion/mac/README.md)、[双仪表盘](apps/dashboards)、[板上记录](design/0.15.0-验收记录.md) |
| M16 | [待机场景](main/sundial.inc)、[亮度与供电](main/board.c) |
| M17 | [组件渲染与编辑](main/widgets_ui.inc)、[布局规则](main/widget_layout.h) |
| M18 | [Mac 快捷台](main/console_ui.inc)、[操作回执](main/qg_control.inc)、[Mac 操作实现](companion/mac/ControlBridge.swift) |
| M19 | [通知、隐私与操作反馈](main/sundial_events.inc)、[交互和性能验证](tests/sundial_device.inc) |


[功能清单](design/栖光OS-功能清单.md) · [实现与验收计划](design/栖光OS-实现与验收.md) · [M16–M19 验收记录](design/0.19.0-验收记录.md) · [历史 v3 网页原型](design/栖光OS-v3.html)。网页中的预设服务和后续应用仅供早期设计评审。

## 构建日常版

已使用 ESP-IDF 5.5.5、Python 3.13、RISC-V GCC 14.2 和 LVGL 9.6.0 在本机验证。以下命令从本仓库根目录执行，工具链位于当前工作区。换机器时使用现有 ESP-IDF 5.5.5 环境，省略前三行本机路径设置。

```sh
export PATH="/usr/local/opt/python@3.13/Frameworks/Python.framework/Versions/3.13/bin:$PATH"
export IDF_TOOLS_PATH="$(cd ../../work/esp-idf-tools && pwd)"
source ../../work/esp-idf-v5.5.5/export.sh
export IDF_COMPONENT_MANAGER=0 IDF_TARGET=esp32c5
python tools/prepare_lvgl.py
python tools/prepare_components.py
idf.py -B build -D SDKCONFIG="$PWD/build/sdkconfig" -D QG_ACCEPTANCE=OFF -D QG_DIAGNOSTICS=OFF -D QG_PORTAL_TEST=OFF -D QG_LIBRARY_TEST=OFF -D QG_NATIVE_TEST=OFF -D QG_RENDER_TEST=OFF -D QG_SERVICE_TEST=OFF -D QG_WIRE_TEST=OFF -D QG_PULSE_TEST=OFF build
```

本版将 Mbed TLS 的大整数运算切换到软件实现，保留安装包和 TLS 校验。沿用已有构建目录时，请在 menuconfig 中关闭大整数硬件加速，或使用新的构建目录以应用 sdkconfig.defaults。构建完成后请确认 CONFIG_MBEDTLS_HARDWARE_MPI 未启用。

依赖准备脚本只在首次运行时下载并校验固定的上游归档。离线可用 `python tools/prepare_lvgl.py ../../work/vendor/lvgl-9.6.0.tar.gz`。字体、图标和壁纸均已随源码提供，改文案后按[资源生成说明](tools/assets/README.md)重新裁剪字体。

## 0.9.0 回归与板上验证

使用 Python 3.10 或更高版本，进入已激活的 IDF 环境。以下命令均从项目根目录运行。

~~~sh
python sdk/test_sdk.py
sh tests/test_services.sh -fsanitize=address,undefined
sh tests/run_native_tests.sh apps/calculator/11.qapp apps/service_demo/12.qapp
sh tests/preview_render.sh
python tests/render_metrics.py design/m9/before.csv design/m9/after.csv
~~~

单独构建诊断版时，按日常版步骤设置渲染测试为 ON，服务测试也设为 ON 会附加联网、临时存储和旧应用验证。等待横屏桌面稳定约 30 秒，期间不要触控屏幕。测试关闭背光，保持显示传输。服务示例在未占用的 12 号槽位进行临时验证，不写入安装记录。测试结束后切回所有测试开关均为 OFF 的日常版。详见 [0.9.0 记录](design/0.9.0-验收记录.md)。

## 测试和部署

在已配置的开发环境中，用下面的命令测试应用签名、加载和界面。日常固件关闭所有测试选项。需要在测试板上重跑基准时，先备份 11 号应用和桌面配置，使用单独构建目录，仅开启 `QG_NATIVE_TEST=ON`。这个选项会嵌入测试包与对照程序，在空闲的 11 号槽安装示例。横屏启动后不要操作屏幕，约 32 秒后自动运行，完成后重新写入日常版。记录方法见[0.8.0 验收](design/0.8.0-验收记录.md)。

```sh
python sdk/test_sdk.py
sh tests/run_native_tests.sh apps/calculator/11.qapp
sh tests/preview_native.sh
# Python 3.10+，输入为测试固件的串口日志
python tests/native_metrics.py serial.log build/measurements
```

其他功能的回归测试如下。

```sh
tests/run_model_tests.sh
tests/run_package_tests.sh -fsanitize=address,undefined
c++ -std=c++17 -I main tests/test_voice_turn.cpp -o ../../work/m6/turn7 && ../../work/m6/turn7
tests/preview_store.sh
tests/run_media_tests.sh
tests/run_net_tests.sh
node tests/test_portal.mjs
tests/preview_apps.sh
c++ -std=c++17 tests/test_mp3.cpp -o ../../work/m6/test_mp3 && ../../work/m6/test_mp3
tests/preview_check.sh --stress
tests/preview.sh 202,226 page:focus 340,166 240,307 page:home
```

主机测试使用 C/C++ 编译器、Node.js、make、zlib、ESP-IDF 的 cJSON 及上述 LVGL 源码，无需串口。用 `tests/preview.sh --portrait save:../../work/portrait.png` 导出竖屏。若复用其他版本的本机构建，设置一个新的 `PREVIEW_BUILD` 目录。

**仅限当前已备份、已安装本分区表的板卡**，更新日常版应用可在完成构建后运行下列命令。先核对端口。使用[乐鑫建议的完整复位](https://docs.espressif.com/projects/esptool/en/latest/esp32c5/troubleshooting.html#leaving-download-mode-in-usb-serial-jtag-mode)退出手动下载模式。

```sh
python -m esptool --chip esp32c5 --port "${PORT:?请先设置已核对的设备串口 PORT}" --baud 921600 --after watchdog_reset write_flash 0xa00000 build/esp32_personal_assistant.bin
```

全新板卡需另行核对型号、容量、原分区与恢复路径。此应用的偏移由当前分区表决定，不能直接烧到原厂布局。本版未提供在线升级或自动回滚。

M2 升级到 0.6.x、0.7.0、0.8.0 或 0.9.0 时须同步更新分区表。已有栖光分区 `qg_prefs` 和应用地址不变。独立默认 NVS 从 `0x9c0000` 开始，照片壁纸缓存区从 `0x1b00000` 开始。首次初始化仅创建内部壁纸文件系统。原厂备份和 M2 回退包单独保留。

使用 `-D QG_DIAGNOSTICS=ON` 的工程版会自动执行内存编解码、扫描、短时取景和未配网引导。诊断期间不保存相机画面、不读麦克风。测试从合成色条生成 20 张 JPEG，在 TF 卡以排他方式创建临时文件、回读并清理。日常版关闭自检。旧版 M2 的 `QG_ACCEPTANCE` 自动点击不用于日常固件。

配网回归测试可运行 `sh tests/run_net_tests.sh -fsanitize=address,undefined`、`node tests/test_portal.mjs` 和 `sh tests/preview_apps.sh`。仅测试板可选用 `-D QG_PORTAL_TEST=ON`，经热点 IP 在板内发出 HTTP 请求，连续尝试不存在的随机网络，并检查原设置和热点密码是否保留。日常构建须关闭此项。设备日志仅记录配网阶段和断连原因编号。
