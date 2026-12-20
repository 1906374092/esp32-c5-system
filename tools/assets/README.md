# 栖光 OS 静态资源

固件直接编译 [main/assets](../../main/assets) 中的生成文件。日常用 ESP-IDF 构建和运行时不需要 Node.js、图形转换器或字体源文件。

## 文件约定

| 文件 | 像素和排列 |
| --- | --- |
| `lake_land.bin` / `lake_port.bin` | 480 × 320 和 320 × 480，两份均为 307,200 字节，壁纸为晨屿。原生小端 RGB565，逐行连续排列。已经预合成首页渐变 |
| `scenes.bin` | 松岚、暮海、窗边咖啡，逐款保存 240 × 160、160 × 240 两张 RGB565。进入桌面时仅展开当前方向，缓存占 300 KiB |
| `qg_han.c` | 16 像素 2 bpp 常用汉字回退字库，由 GB2312 汉字区和标点生成 |
| `icons.bin` | 12 个 50 × 50 图标，依次为小智、日程、专注、音乐、天气、设置、相机、相册、计算器、设备信息、应用库、时钟。末尾附两枚 20 × 20 底栏图标。小端 ARGB8888，内存顺序 BGRA，非预乘 alpha。前八项偏移为 `(app_id - 1) * QG_ICON_BYTES`，计算器与设备信息为第 8、9 号槽（从 0 开始），每行 200 字节 |
| `qg_14.c`、`qg_18.c`、`qg_24.c` | 4 bpp 灰度抗锯齿，无压缩，LVGL 9 使用 `&qg_14`、`&qg_18`、`&qg_24`。以实际 `line_height` 为准 |
| `qg_assets.h` | 字体声明、图标边长、数量和单图字节数 |
| `OFL.txt` | 字体版权与 SIL Open Font License 1.1，再分发时请保留 |

图标源文件为 [icons.svg](icons.svg)，单列从上到下按图集顺序排列。日程图标使用勾选日历，避免显示虚构日期。晨屿、松岚、暮海的矢量源图及横竖屏遮罩保存在 [daybreak.svg](daybreak.svg)，通过静态栅格化和有序抖动生成 RGB565 数据。暮海竖屏版将月亮移到时钟下方。窗边咖啡继续使用 [coffee.webp](coffee.webp)，保留原版像素。固件传屏时只在板级驱动处处理 RGB565 总线字节序。

## 更新中文文案

先修改代码，再从仓库根目录按以下方式重建字体。使用 Node.js 22、lv_font_conv 1.5.3 和 [Noto Sans SC Medium 2.004](https://github.com/notofonts/noto-cjk/tree/main/Sans/SubsetOTF/SC)。生成器会校验字体 SHA-256，拒绝静默替换上游版本。

```sh
tools_dir="$(mktemp -d)"
npm install --prefix "$tools_dir" --ignore-scripts --no-audit --no-fund --no-save lv_font_conv@1.5.3
curl -fsSL https://raw.githubusercontent.com/notofonts/noto-cjk/main/Sans/SubsetOTF/SC/NotoSansSC-Medium.otf -o "$tools_dir/NotoSansSC-Medium.otf"
export QG_FONT="$tools_dir/NotoSansSC-Medium.otf"
export LV_FONT_CONV="$tools_dir/node_modules/.bin/lv_font_conv"
node tools/assets/build.mjs fonts
```

脚本会收集 `main/` 直属 C、C++ 源文件和头文件双引号内直接出现的 Unicode 字符，并合并 [symbols.txt](symbols.txt) 和可打印 ASCII。外部模块、转义形式的字符和运行时拼接的文字须补进该清单。转换后逐个检查覆盖范围，缺字时停止并报告。额外扫描界面 .inc 文件，并生成 16 像素、2 位灰度的常用简体汉字回退字库。小智字幕、歌曲和日程中的生僻字、emoji 或其他文字仍可能缺字。

## 更新壁纸和图标

执行 `node tools/assets/build.mjs images`。本次使用 librsvg 2.61.3 的 `rsvg-convert` 和 ImageMagick 7.1.2 的 `magick`。两者应在 PATH 中。脚本校验每个图标的透明角、实心中心和位图长度。未改变的文件不会重写。省略模式参数会同时处理图片和字体。

## 0.7 语音和天气

在工程根目录运行 `node tools/assets/voice-orb.mjs` 生成语音表情图集。设置前文的 `QG_FONT` 后运行 `node tools/assets/weather.mjs` 生成天气背景、图标、温度数字和数据偏移表。两个脚本使用 rsvg-convert 与 ImageMagick，设备无须安装这些工具。生成结果已随工程保存，正常构建不需要再次生成。

天气图集使用 RGB565 游程编码，设备只解开当前方向的一张场景。语音页使用预绘头像，状态变化时更新表情，持续更新仅涉及波形和时间。对应的构建输入见 `main/CMakeLists.txt` 和 `tests/preview_assets.S`。
