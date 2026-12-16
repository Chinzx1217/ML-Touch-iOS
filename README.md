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
| 按住约 0.5 秒后松手 | 右键 | 右键 |
| 按住约 0.5 秒后移动 | 按住左键拖动 | 按住右键移动 |

五指同时点屏幕可以呼出键盘。

## 设置

都在 app 的设置页最下面「触控操作（ML Touch）」：

- 连接时的操作方式（每次询问，或固定一种）
- 视角灵敏度、按键大小、按键不透明度
- 空白处点击：触控板式 / 点哪里就点哪里
- 编辑按键位置：动作和射击各存一套，可以恢复默认

## 编译

不需要自己有 Mac。推送到 `touch-ios12` 分支，GitHub Actions 就会编出**未签名**的 IPA（在该次运行的 Artifacts 里，名字是 `Moonlight-Touch`）。

```
git clone --recursive -b touch-ios12 https://github.com/Chinzx1217/moonlight-touch.git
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
| `Limelight/Database/TemporarySettings.h` | 操作方式和设置项 |
| `Limelight/ViewControllers/MainFrameViewController.m` | 连接时的选单、预设电脑 |
| `Limelight/ViewControllers/SettingsViewController.m` | 设置页的触控区块 |
| `Limelight/Crypto/` | 读取预设的配对身份 |
| `.github/workflows/build-ipa.yml` | 云端编译 |

## 致谢与许可

串流功能来自 [Moonlight](https://github.com/moonlight-stream) 团队，电脑端使用 [Sunshine](https://github.com/LizardByte/Sunshine)。本修改版与它们没有官方关系，问题请不要反馈给原作者。

沿用 [GPLv3](LICENSE.txt)。
