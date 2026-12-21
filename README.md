<div align="center">

<img src="Limelight/Images.xcassets/AppIcon.appiconset/1024x%20icon.png" width="112" alt="ML Touch">

# ML Touch

**给旧 iPad 用的 Moonlight 触控版：不用手柄，也能用手指玩电脑游戏**

![iOS 12+](https://img.shields.io/badge/iOS-12%2B-black?logo=apple)
![arm64](https://img.shields.io/badge/arch-arm64-blue)
![Sunshine](https://img.shields.io/badge/host-Sunshine-orange)
[![License: GPL v3](https://img.shields.io/badge/license-GPLv3-green)](LICENSE.txt)

</div>

> [!IMPORTANT]
> **声明 / Disclaimer**：本项目仅供学习与研究交流使用，不得用于任何商业或违法用途；与 Moonlight 官方、Sunshine 官方及任何游戏厂商无关。使用本项目产生的一切后果由使用者自行承担。
> This project is for learning and research only. Not affiliated with Moonlight, Sunshine or any game publisher. Use at your own risk. Licensed under GPL-3.0 like the upstream project.
>
> 发布的 IPA **不带任何预设电脑地址或配对证书**：装好后在 app 里自己添加电脑、输入 PIN 配对即可。

基于 [moonlight-ios](https://github.com/moonlight-stream/moonlight-ios)（还支持 iOS 12 时的版本）修改。串流部分保持原样，改的是**操作方式**：每次连接都可以选一种，键盘鼠标类的游戏也能直接用手指玩。

<div align="center">
<img src="docs/keys-action.png" width="49%" alt="按键·动作 键位">
<img src="docs/keys-shooter.png" width="49%" alt="按键·射击 键位">

<sub>两套默认键位。这是按程序里的坐标画的示意图，不是真机截图；每个按键都能自己移动。</sub>
</div>

## 操作方式

连接时弹出选单，上次用的排在第一个；也可以在设置里固定用某一种，以后不再询问。

| 方式 | 适合 | 怎么操作 |
|---|---|---|
| **按键 · 动作** | 原神这类动作游戏 | 左边摇杆 = WASD，右边是普攻 / E / Q / 跳 / 冲刺，空白处滑动转视角 |
| **按键 · 射击** | 射击游戏 | 开火 / 瞄准 / 蹲 / 换弹，摇杆推到底自动按住 Shift 跑步 |
| **多点触控** | 本身支持触屏的 Windows 程序 | 每根手指都当成真正的触摸传给电脑 |
| **触控板 / 直点** | 桌面操作、屏幕手柄 | Moonlight 原版的两种方式 |
| **跟随设置** | — | 用原版设置里选好的方式 |

### 按键层的手势

| 手势（空白处） | 触控板式 | 点哪里就点哪里 |
|---|---|---|
| 轻点 | 左键 | 在该处按左键 |
| 滑动 | 移动鼠标 / 转视角 | 按住左键拖动 |
| 按住约 0.5 秒后松手 | 右键 | 一直按着左键 |
| 按住约 0.5 秒后移动 | 按住左键拖动 | 按住左键拖动（可以选文字） |

「点哪里就点哪里」不会再因为长按变成右键，右键用「瞄准」键。

### 鼠标 · 点击（直点）

- 轻点 = 左键；按住拖动 = 一直按着左键拖动，长按文字可以选取
- **两指轻点 = 右键**

**操作方式可以随时切换**：在侧边栏最上面一行选 多点触控 / 鼠标·点击 / 鼠标·触控板 / 按键层，马上生效，不用重新连接。

五指同时点屏幕可以呼出键盘。

## 侧边栏（类似手机的游戏助手）

屏幕边上有一根细细的小把手：

- **向屏幕内滑**才会打开侧边栏，点一下不会打开，避免误触
- **长按把手**可以上下拖动，也能拖到左边，位置会记住

侧边栏里：

| 项目 | 作用 |
|---|---|
| 延迟 | 实时网络延迟（绿 / 黄 / 红），下面一行显示当前分辨率、帧率、码率 |
| 时间、电量 | 本机的时间和电量（充电时显示「充电」）。**点一下**就常驻显示在画面左上角，再点一下关掉；两个可以分开开关，默认关闭 |
| ⌨ 键盘 | 点一下打开系统键盘；**长按打开透明键盘**（完整键盘，可以同时按住几个键，适合游戏） |
| ⊞ Win | Windows 键 |
| ⇄ Alt+Tab | 连点切换窗口，停手 1 秒自动松开 Alt |
| ⚡ 快捷键 | Esc、Tab、Enter、Delete、Alt+F4、Alt+Enter、复制、粘贴、剪切、全选、撤销、任务管理器、显示桌面、截图、F11 |
| ▣ 画质 | 分辨率（跟随本机 / 跟随电脑 / 其他）、帧率、码率、手柄类型，点「应用」几秒内用新画质重连，不用退出 |
| ✚ 自定义按键 | 点一下开 / 关，长按进入编辑 |
| ◎ 陀螺仪 | 点一下开 / 关陀螺仪瞄准，长按调模式、灵敏度、上下反转 |
| ▤ 性能显示 | 开 / 关左上角的性能信息，每一项都可以单独开关 |
| 结束串流 | 连点两次才结束（原来从左边缘滑动退出的手势已取消，不会再误触） |

> Ctrl+Alt+Del 是 Windows 的安全键，任何远程软件都无法发送；要结束程序请用「任务管理器」。

**透明键盘**（侧边栏长按「键盘」，或滑一下橙色键盘把手）：

- 半透明，深色底配白字，任何画面上都看得清
- 拖顶上的横条可以移动到任何位置（位置会记住），「⤓ 贴底」放回下面，「▾ 收起」或橙色把手快速隐藏
- **中/英**键：像谷歌拼音一样一键切换中英文（发送单独的 Shift，电脑上的微软拼音 / 谷歌拼音 / 搜狗都用 Shift 切换）。用电脑上的输入法打字，候选字直接显示在串流画面里，按数字或空格选字。电脑还没有中文输入法的话，先在 Windows 设置里加一个
- Shift、Ctrl、Alt、Win 点一下锁定给下一个键用（例如 Win 然后空格 = 切换输入法）

**两个把手**：白色 = 侧边栏，橙色（带 ⌨）= 透明键盘。用法一样：往屏幕里面滑才会打开 / 收起，点一下不会触发；长按可以拖到任何高度或另一边。长度、厚度、不透明度在侧边栏「⚙ 把手」或设置页调整；橙色把手也可以关掉。

键盘上方那一排按键可以点「✎ 编辑」自己选要放哪些键。连着蓝牙键盘时 iOS 只显示这一排、不显示键盘，这时会自动弹出透明键盘。

中文输入：拼音选字的过程不会发出去，选好字后整段一次发送，不会重复。

## 超低延迟模式（音游，默认关闭）

在侧边栏「画质」或设置页打开，重新连接后生效：

- 每一帧收齐就马上交给解码器，不等屏幕刷新，也不留缓冲帧
- 解码好立刻显示
- 声音缓冲从约 50 ms 缩短到约 15 ms，iOS 音频缓冲设成 5 ms
- 固定 60 FPS

清晰度不变（码率、分辨率照旧）。代价是网络不稳时画面可能偶尔抖一下。

## 性能显示（默认关闭）

左上角的小框，每一项都可以单独开关：网络延迟、电脑处理（截屏 + 编码）、设备接收、估算总延迟、电脑 FPS、本机 FPS、网络丢帧、本机 CPU、画质信息。每秒只更新一次文字，几乎不占性能。电脑的 CPU / 显卡占用 Sunshine 不会传过来，所以没有这一项。

## 陀螺仪（默认关闭）

- **瞄准**：转动 iPad 就像移动鼠标。原神、鸣潮这类用鼠标转视角 / 瞄准的电脑游戏都能用。
- **体感手柄**：电脑上出现一个带陀螺仪的 PlayStation 手柄，iPad 的陀螺仪和加速度计数据会传过去。只有本身支持手柄陀螺仪的游戏（或用 Steam 输入映射）才会用到；切换后要重新连接一次。

## 竖屏

串流画面支持竖屏（菜单仍是横屏）。键盘挡住画面时，画面会平滑地往上移，收起键盘后恢复。

## 手柄类型

屏幕手柄、自定义手柄键和 MFi 手柄在电脑上可以是 **Xbox（XInput，默认）** 或 **PlayStation（DirectInput）**，在设置页或侧边栏「画质」里切换，老游戏只认 DirectInput 时选 PlayStation。

## 自定义屏幕按键（默认关闭）

在侧边栏长按「自定义按键」进入编辑：

- **＋键盘/鼠标**：字母、数字、F1–F12、空格、Shift、Ctrl、Alt、Win、方向键、鼠标左/右/中键
- **＋手柄键**：A B X Y、LB RB LT RT、十字键、Start、Back、L3、R3、Home
- 拖动摆放，点一下选中后可以**变大 / 变小 / 删除**，位置自动保存
- 和多点触控、按键层同时使用都可以；按在自定义按键上的手指不会再传给游戏

## 外接键盘 / 手柄

- **外接键盘 / 手柄**开关：关掉后外接键盘不再发送按键。
- **iOS 12 键盘直连**开关（默认关闭）：iOS 12 原本只能把蓝牙键盘的按键当成「快捷键」收到，会慢一拍、也不能按住（走路的 W 按不住）。打开后每次按下 / 松开都会立刻发给电脑，可以按住不放；键盘模式的蓝牙手柄同样适用。MFi 手柄一直照常支持。

## 设置

都在 app 的设置页最下面「触控操作（ML Touch）」：

- 连接时的操作方式（每次询问，或固定一种）
- 视角灵敏度、按键大小、按键不透明度
- 空白处点击：触控板式 / 点哪里就点哪里
- 编辑按键位置：动作和射击各存一套，可以恢复默认

## 编译

不需要自己有 Mac。推送到 `touch-ios12` 分支，GitHub Actions 就会编出**未签名**的 IPA（在该次运行的 Artifacts 里，名字是 `Moonlight-Touch`）。

```
git clone --recursive -b touch-ios12 https://github.com/Chinzx1217/ML-Touch-iOS.git
```

装到设备上要自己签名（Impactor、Sideloadly 等）。只改文档时，提交信息里加 `[skip ci]` 就不会触发编译。

## 预设电脑和配对（可选）

把下面的文件放进 IPA 的 `Moonlight.app/preset/`，装好后会自动加入这台电脑，也不用再输 PIN：

| 文件 | 内容 |
|---|---|
| `host.txt` | 电脑地址，IPv6 要加方括号，例如 `[2001:db8::1]` |
| `client.crt` / `client.key` | 这台设备的身份；证书要先登记到 Sunshine |
| `server.crt` | Sunshine 的证书 |

> [!WARNING]
> `client.key` 是私钥。不要提交到仓库，也不要把带着它的 IPA 发给别人，拿到的人可以连上你的电脑。

## 已知限制

- **电脑版原神不认触屏。** 选「多点触控」时，Windows 会把手指当成鼠标点击，转不了视角。请用「按键 · 动作」。
- 连不上时先确认 iPad 的 Wi‑Fi 已连接，再看 Sunshine 有没有开。
- 为 iPad mini 2（iOS 12.5.8）制作，其他设备没有试过。长按手势是最新加的，手感还在调整。

## 改动在哪里

| 文件 | 内容 |
|---|---|
| `Limelight/Input/MLKeyOverlay.h` | 按键层、手势、键位编辑 |
| `Limelight/Input/StreamView.m` | 多点触控直传、各种方式的切换 |
| `Limelight/Input/MLStreamExtras.h` | 侧边栏、自定义按键、透明键盘、性能显示、陀螺仪 |
| `Limelight/Stream/VideoDecoderRenderer.m`、`Connection.m` | 超低延迟模式、性能统计 |
| `Limelight/Database/TemporarySettings.h` | 操作方式和设置项 |
| `Limelight/ViewControllers/MainFrameViewController.m` | 连接时的选单、预设电脑 |
| `Limelight/ViewControllers/SettingsViewController.m` | 设置页的触控区块 |
| `Limelight/Crypto/` | 读取预设的配对身份 |
| `.github/workflows/build-ipa.yml` | 云端编译 |

## 致谢与许可

串流功能来自 [Moonlight](https://github.com/moonlight-stream) 团队，电脑端使用 [Sunshine](https://github.com/LizardByte/Sunshine)。本修改版与它们没有官方关系，问题请不要反馈给原作者。

沿用 [GPLv3](LICENSE.txt)。
