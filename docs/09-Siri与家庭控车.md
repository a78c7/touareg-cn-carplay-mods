# 09 Siri 与 Apple「家庭」控车（34 配件 + 忘关提醒）

[← 目录](README.md)

`VW_VoiceClimate`（源码目录 [`src/voice-climate/`](../src/voice-climate)）是面向改款前第三代途锐（CR7，15 寸 Discover Premium / MH2p）的**可选装独立控车模块**（默认关闭，按需在「改装设置」勾选刷入）。它独占车机 OSGi **99 槽位**，与 97 槽位（HUD / 仪表大地图）和 98 槽位（弹窗屏蔽）完全解耦零冲突，让车主在连上无线或有线 CarPlay 后，直接通过 **iPhone「家庭」App、Siri 语音、`:6001` 浅色遥控面板及 2 条免 App 中文快捷指令** 控制车内常用舒适与底盘功能，并在下车时收到车窗/天窗/车门/后备箱的**纯只读忘关提醒**。

> [!TIP]
> **配对置顶避坑（强烈建议）：请专门新建一个名为「途锐」的独立家庭，不要直接添加进日常的「我的家」！**
> 1. 先打开 iPhone「家庭」App → 点右上角 **`+`** → **「添加家庭」**，新建一个独立家庭命名为 **「途锐」**，再切到「途锐」家庭里添加车机配件。
> 2. **为什么一定要建独立家庭**：下车离开车辆后，平时打开「我的家」不会挂满 34 个灰色的「未响应」配件污染家里智能家居；同时 **Apple Siri 原生支持跨家庭语音识别**——只要车机配件名不与家里设备重名，上车连 CarPlay 喊 Siri 无需切换家庭即可直接控车。

<div align="center">
  <img src="img/voice_console.png" alt="途锐 :6001 浅色全车遥控面板与 2 条免 App 快捷指令下载区" width="92%">
  <br>
  <sub>车机 <code>http://touareg.local:6001/</code> 浅色遥控面板（仅显示本车真实配备功能，底部可一键下载 2 条已签名中文快捷指令）。</sub>
</div>

---

## 1. 能控什么：34 个原生 Apple「家庭」配件 + 纯只读忘关检测

模块内置 QNX 6.6 ARMv7 原生 HAP-IP 桥接守护进程 `vw_homekit`，启动后会向原车读取各控制器的硬件选装掩码（`ViewOptions`），**只暴露本车真实配备的功能**，低配车自动隐藏无对应硬件的开关，不出现僵尸按钮。

### 1.1 原生 Apple「家庭」34 配件分组清单

| 分组 | 数量 | 配件清单（`aid` 与默认中文名） | HomeKit 控件类型与说明 |
| :--- | :---: | :--- | :--- |
| **桥接器本体** | 1 | `1` 途锐控车（`CR7-MH2p`） | 桥接器（`Bridge`，广播名 `TouaregAC`） |
| **空调与空气质量** | 8 | `3` 主驾空调、`5` 副驾空调、`14` 后排空调（四区高配自动解锁）、`12` 空调风速、`4` 前挡除雾、`9` 后挡除雾、`10` 内循环、`11` 空气净化（Air Care） | 三区独立恒温器（`16.0°C～29.5°C`，步进 `0.5°C`）、风速调速风扇、除雾/循环/净化开关 |
| **座椅与方向盘** | 7 | `2` 主驾座椅加热、`6` 副驾座椅加热、`7` 主驾座椅通风、`8` 副驾座椅通风、`13` 方向盘加热、`16` 主驾座椅按摩、`17` 副驾座椅按摩 | 加热/通风/方向盘加热为 3 档调速控件（`33%/66%/100%` 对应 1/2/3 档，默认开 3 档）；按摩为开关 |
| **30 色氛围灯** | 1 | `15` 氛围灯 | 彩色灯泡（开关、亮度 `0～100%`、色相与饱和度，自动对齐原厂 30 色 RGB 色盘；冷启保护不灭仪表背光） |
| **驾驶模式** | 7 | `30` 经济驾驶、`31` 舒适驾驶、`32` 标准驾驶、`18` 运动驾驶、`19` 越野驾驶、`33` 雪地驾驶、`34` 个性驾驶 | 互斥模式开关（按原车 `CharismaViewOptions` 配备几项就显示几项） |
| **空悬、启停与 HUD** | 5 | `20` 空气悬挂最高（举升）、`29` 空气悬挂最低（装载/装卸）、`21` 启停开关（**正向极性**：开 = 启停开，关 = 启停关）、`22` 抬头显示、`23` 抬头显示雪地 | 原车开关（无空气悬架/无 HUD/无启停车型自动隐藏） |
| **只读车况传感器** | 5 | `24` 车内温度、`25` 车外温度、`26` 机油温度、`27` 剩余油量、`28` 驻车状态 | 3 路温度传感器 + 百分比传感器（HomeKit 以湿度百分比 `0～100%` 承载剩余油量）+ 驻车占用传感器（P 挡且车速 = 0 时触发） |

> 合计 1 个桥接器 + 33 个功能/传感器配件 = **34 个原生配件**。当车机软件升级或首次探测齐扩展能力时，桥接器会自动递增 HAP 配置版本号（`c#`），已配对 iPhone 无需删桥重配即可自动同步。

### 1.2 车窗 / 天窗 / 车门 / 后备箱：100% 纯只读忘关检测

- 支持通过 **`途锐下车查车快照` 快捷指令**、`途锐全车AI控车` 语音询问（如“车窗和后备箱关了吗”）以及 `:6001/snapshot` 接口实时核查**四门车窗、天窗、车门与后备箱是否未关**；
- **硬安全底线**：日常控车业务（`ClimateController` / `VehicleExtController`）不绑定 `DSICarComfort`，全仓零门锁/车窗/尾门写入调用与 HomeKit `LockMechanism (0x45)` 服务（仅开发者手动触发 `/probe_all_vo` 只读探针时会临时只读订阅其 `ViewOptions` 并在探完后自动释放）；`/ext` 与语音解析器均主动拦截所有开关窗/解锁/开尾门指令——**绝不越权控制门锁或升降车窗**。

### 1.3 离线中文语音引擎与 `:6001` 遥控面板

- 连 CarPlay 后在手机浏览器打开 **`http://touareg.local:6001/`**（无线 CarPlay 亦可直连 **`http://10.174.189.1:6001/`**），可直接使用浅色大按钮遥控面板控车，也可输入或语音发送**一句多意图复合指令**（如“主驾调高两度、打开主驾座椅按摩、把氛围灯换成暖橙色、报一下胎压”）；
- 内置纯离线中文解析器（零云端依赖、支持中文数字、半度相对调节、丹拿音响均衡器/声场切换及常见 Siri 同音错字容错）。

---

## 2. 3 步上手

### 第 1 步：通过电脑端 U 盘「改装设置」勾选刷入

1. 下载最新版 `touareg-cn-carplay-mods-版本.zip`（如 `v25.1`）解压到 ≤ 32 GB FAT32 格式 U 盘根目录；
2. 打开 **`改装设置（Windows）.exe`** 或 **`改装设置（Mac）.command`**：
   - 如需一步到位体验全部新特性，直接点 **「一键选：满血全功能」**（包含全屏/无线 CarPlay + HUD + 仪表地图 + 8080 无线控制台 + **Siri / 家庭控车** + 预置 **Ultra 双主题大字皮肤**）；
   - 如只需在既有方案上单独加装控车，在「① 选装功能」中将 **「Siri / 家庭控车」** 切为「安装」即可；
3. 点 **「保存到 U 盘」** → 安全弹出 U 盘 → 发动车辆插前排数据 USB 口自动刷入并重启。
   - **老用户无损保留配对**：升级覆盖刷入时，安装脚本会完整保留车机 `/mnt/persist_new/vw_homekit/state.dat`，已配对好的 34 配件无需重配。

### 第 2 步：新建「途锐」独立家庭并添加 `TouaregAC`

1. 上车连上无线或有线 CarPlay（确保手机已与车机建立 CarPlay 连接）；
2. 打开 iPhone **「家庭」App** → 右上角 **`+`** → **「添加家庭」**，新建一个独立家庭命名为 **「途锐」**；
3. 切到「途锐」家庭 → 点右上角 **`+`** → **「添加配件」** → 点底部的 **「更多选项...」**；
4. 在附近配件列表中点选 **`TouaregAC`** → 看到「未认证的配件」提示时点 **「仍然添加」**；
5. 输入 8 位默认配对码 **`202-61-129`**，等待数秒完成配对，本车支持的配件会自动全部出现。

> 配对完成后，可以把「家庭」App 切回平时的「我的家」。以后上车连上 CarPlay 直接喊 Siri（如“打开主驾座椅加热”“把主驾空调调到 23 度”“打开舒适驾驶”“打开空气悬挂最高”）即可跨家庭直接生效。

### 第 3 步：一键导入 2 条免 App 中文快捷指令

提供两种完全等价的导入方式（均已匿名签名，无需安装任何第三方 App）：

- **方式 A（车上直下，最方便）**：连上 CarPlay 后在 iPhone Safari 打开 **`http://touareg.local:6001/`**（无线 CarPlay 亦可打开 **`http://10.174.189.1:6001/`**），展开页面底部的 **「一键安装 2 条 iPhone 快捷指令」**，分别点击下载并在 Safari 下载列表里点文件名 → **「添加快捷指令」**；
- **方式 B（电脑隔空投送）**：将发布压缩包内 `iPhone快捷指令/` 目录下的 2 个 `.shortcut` 文件通过 AirDrop 发送到 iPhone 直接导入。

2 条快捷指令的用途与推荐配置：

1. **`途锐全车AI控车`**：听写或输入一句话（支持一句多控，POST 到 `http://touareg.local:6001/voice`），自动朗读执行结果并弹通知。
2. **`途锐下车查车快照`**：抓取 `http://touareg.local:6001/snapshot` 车况摘要与当前 GPS 停车位置，自动保存至本机文件 `途锐离车快照.txt`；若检测到**车窗、天窗、车门或后备箱任一未关**，立即弹出带声音的 **「⚠️ 途锐忘关提醒！」** 强提醒，全车关好则静默保存。
   - **自动化绑定**：打开 iPhone「快捷指令 → 自动化 → `+` → CarPlay 车载 → 断开连接 → 立即运行 → 选择 `途锐下车查车快照`」。
   - **实车小贴士**：个别车型熄火开门瞬间 CarPlay Wi-Fi 断开很快，可能导致“断开自动化”偶尔抓不到快照；若遇此情况，在挂 P 挡准备熄火前手动点一次快捷指令或喊 Siri 查一次窗门最稳妥。

---

## 3. 安全架构、网络边界与免责声明（源码实证）

本节每一项结论均已逐行核对 [`src/voice-climate/`](../src/voice-climate) 源码，据实告知能力边界与注意事项，不隐瞒任何限制：

### 3.1 窗门后备箱严格只读

- 车窗、天窗与车门状态仅来自 `ClimateController.java` 中 `updateAirconPureAirExtended` 的只读状态位；后备箱仅通过 `VehicleExtController.java` 只读订阅 `DSICarParkingSystem` 的 `ATTR_VPSVIDEOINFO` / `ATTR_PDCINFO`；
- 日常控车控制器（`ClimateController` / `VehicleExtController`）不绑定 `DSICarComfort`（仅开发者显式调用 `/probe_all_vo` 只读探针时临时订阅其 `ViewOptions` 并在采样窗口结束后自动 `clearNotification` 释放，全程零写入调用）；`/caps` 固定返回 `hasBoot: false`，`/ext` 显式拒绝 `boot_open`，`VoiceParser.java` 拦截所有涉及车窗/天窗/车门/后备箱的控制语并返回只读检查结果；`vw_homekit.c` 34 个配件中无任何门锁（`0x45`）或窗门写入特征。

### 3.2 空悬升降与驾驶模式的行车安全边界（代码侧车速护栏 + 原车 ECU 双重互锁）

- **空气悬挂精准车速护栏（`VehicleExtController.java` + 大众原车底盘 ECU 双重保护）**：当车机存在实时 `/tmp/dash.state` 车速与挡位遥测（5 秒内有效刷新）时，代码侧在写入 DSI 前即主动施加精准护栏（拦截时通过 `/ext` 返回 `409 Conflict` 并附清晰中文提示，HomeKit 自动回滚状态）：
  - **空气悬挂最低（装载模式 `setSuspensionLoading(true)`）**：仅允许 **挂 P 挡驻车或车速 ≤ 5 km/h** 开启，超速直接代码侧拦截；退出装载模式（`setSuspensionLoading(false)`）随时放行；
  - **空气悬挂最高（举升模式 `setSuspensionLift(true)`）**：**不锁死 P 挡**（保留 D 挡低速越野举升刚需），精准限制 **车速 ≤ 30 km/h** 放行，车速 **> 30 km/h** 代码侧直接拦截；关闭举升恢复标准高度（`setSuspensionLift(false)`）随时放行；
  - 若车主仅单装 99 槽位未安装仪表遥测（无 `/tmp/dash.state`）或遥测暂未刷新，代码侧不误伤正常使用，继续由大众原车底盘 ECU 自身硬件车速互锁兜底。
- **驾驶模式与自动启停**：按原厂逻辑保持行车中随时可调（`setCharismaActiveProfile` / `setEAStartStop` 不加驻车锁），氛围灯、W-HUD 与丹拿音响仅校验 DSI 服务就绪状态、`ViewOptions` 硬件配备标记与参数上下限。
- **行车安全红线**：驾驶期间请专注路况，**严禁分心操作手机遥控面板或随意切换空气悬挂高度/驾驶模式**。使用本模块的一切行车与质保风险由使用者自行承担。

### 3.3 网络访问边界（仅限车机私有 CarPlay 链路）

| 服务与进程 | 监听端口 | 访问控制与加密边界 |
| :--- | :---: | :--- |
| **`vw_homekit`**（QNX ARMv7 原生 HAP-IP 守护进程） | **TCP `7100`**（默认）<br>mDNS `_hap._tcp` 仅广播于 CarPlay 网卡 | `accept()` 后立即校验 `peer_ip_allowed()`：生产模式（`g_allow_all_ips=0`）**仅放行本机 `127.0.0.1`、活跃 CarPlay 网卡（`bcm0`/`bcm1`/`carplay*`/`ncm*`）同子网及 CarPlay 固定网段（`10.174.189.*`、`10.173.189.*`、`169.254.*`）**；外部 Wi-Fi/热点/以太网/公网在 TCP 层直接 `close()` 拒绝，无口令后门。应用层全走 SRP-3072 配对握手、Ed25519/X25519 验签与 ChaCha20-Poly1305 AEAD 帧加密，回连 Java 后端硬编码本机 `127.0.0.1:6001`。 |
| **`VoiceHttpServer`**（`VWVoiceClimate.jar`，OSGi 99 槽位） | **TCP `6001`** | 除 `/ping` 存活探测返回 `"ok"` 外，全部接口经 `isAuthorized()` 鉴权：CarPlay 私有链路默认放行（如需额外加口令可在车机建 `/mnt/app/eso/bin/apps/voice/require_token` 并配置 `http_token`）；非 CarPlay 的外部局域网（如 `192.168.*`）**默认直接返回 `403 Forbidden`**（仅开发者手动放置口令文件并携带 `?t=` 时放行）；车机热点网卡 `bcm2` 原厂 `pf` 防火墙默认亦不放行 `6001`；公网无条件拒绝。 |

### 3.4 非 Apple MFi 认证声明

- `vw_homekit` 是面向个人非商业车主的独立 HAP-IP 协议实现（底层加密原语使用 BSD-2-Clause / CC0-1.0 开源库 `Monocypher`），**并非 Apple MFi 官方认证配件**，添加时 iOS 弹出“未认证配件”提示属正常行为；与 Apple Inc.、Volkswagen AG 均无官方关联。

### 3.5 配对安全、自定义配对码与多车使用注意

- **装完尽快完成本人首次配对**：`vw_homekit` 默认使用配对码 `202-61-129`（支持启动参数 `--pin <XXX-XX-XXX>` 自定义）。首次初始化 `/mnt/persist_new/vw_homekit/state.dat` 会通过 `/dev/urandom` 为本车生成独立的随机 Ed25519 身份密钥对；**一旦首位管理员 iPhone 完成配对，车机会立即锁定 `/pair-setup`（拒绝任何后续新配对请求，同时将 mDNS 状态位 `sf` 置 `0`）**。因此安装后请尽快用本人 iPhone 完成配对，避免未配对空窗期被同车他人抢配。
- **如需重新配对**：先在 iPhone「家庭」App 移除 `TouaregAC` 桥接器（或通过 SSH 删除 `/mnt/persist_new/vw_homekit/state.dat` 后长按音量旋钮 10 秒重启车机），即可恢复待配对状态。
- **单车 vs 多车说明**：
  - **单车（绝大多数车主）**：每台车各自生成独立随机 Ed25519 密钥对，不同车主之间互不影响；
  - **同一台 iPhone / 同一个 Apple ID 同时配对 ≥2 台装本模块的途锐**：由于 `vw_homekit.c` 默认固定了桥接器标识 `g_device_id = "14:72:A1:C0:71:00"`，两台车标识相同但公钥不同会导致 Apple HomeKit 身份冲突、`Pair-Verify` 校验失败。多车用户如需同时接入同一账号，请修改 `src/voice-climate/vw_homekit/vw_homekit.c` 中的 `g_device_id`（并可同步修改 `--pin`）自行交叉编译，或仅在主力车上配对 HomeKit。

### 3.6 开发者诊断接口 `/probe_all_vo` 隐私提醒

- 平时不触发时零额外 DSI 订阅、零敏感采集；仅当开发者显式请求 `GET /probe_all_vo`（需通过 `:6001` 鉴权）时，模块会只读探查全车 `ViewOptions` 并同时读取 `ATTR_VINDATA`（真实车架号 VIN）与车机蓝牙/Wi-Fi 名称，结果写入内存盘 `/tmp/vw_all_vo_probe.json`（车机重启自动清空）。**如曾手动抓取该诊断输出并准备发到社区排查，请务必先彻底手工脱敏其中的 VIN 与蓝牙/Wi-Fi 名称。**

---

## 4. 一键无损卸载与从源码构建

### 4.1 一键无损卸载

打开电脑端 U 盘「改装设置」→ 将 **「Siri / 家庭控车」** 设为 **「卸载」** → 保存并安全弹出 → 上车插盘刷一次即可干净移除 99 槽位 `VWVoiceClimate.jar` 与 `vw_homekit`（不会影响 97 槽位仪表/HUD 或 98 槽位弹窗屏蔽，安装与卸载均对未知第三方 99 槽位做防误覆盖保护）。

### 4.2 从源码构建（开发者）

编译依赖 JDK（目标字节码 `-source 1.4 -target 1.4`，通过 `tools/check_j9_jar.py --pkg vwvc` 门禁）与 QNX 6.6 ARMv7 交叉工具链，构建脚本 [`src/voice-climate/build.sh`](../src/voice-climate/build.sh) 通过环境变量传入工具路径：

```sh
JDK=/path/to/jdk8 \
QNX_TARGET=/path/to/sdp/target/qnx6 \
sh src/voice-climate/build.sh
```

快捷指令由 [`src/voice-climate/build_shortcuts.py`](../src/voice-climate/build_shortcuts.py) 生成，并在 macOS 上通过 `shortcuts sign -m anyone` 完成匿名签名。

---

## 5. 核心实现原理与跨车型移植指南

本模块采用 **「车机本地跑纯 C Apple HomeKit HAP 桥接 + 本机回环 HTTP 桥接原车总线」** 范式：无需外接树莓派/CAN 盒子、无需车企云端 API、无需 HomePod/Apple TV 家庭中枢，直接借助 CarPlay 私有链路将原厂车机原生接入 iPhone「家庭」App 与 Siri。其他车型开发者或 AI 助手可直接参考以下三层结构复用或移植。

### 5.1 三层解耦架构

```text
iPhone Siri / Apple「家庭」App / 快捷指令
   │  无线 CarPlay (bcm0/bcm1) 或有线 CarPlay (USB NCM 169.254.x.y) 私有局域网
   │  mDNS 发现 (_hap._tcp.local) + HAP-IP R2 (SRP-3072 / Ed25519 / X25519 / ChaCha20-Poly1305)
   ▼
[协议层 · 100% 车型无关] vw_homekit (纯 C + Monocypher，TCP :7100)
   │  • 零 Node.js / Python / OpenSSL 依赖，仅需标准 POSIX Socket + Monocypher (BSD/CC0)
   │  • 源码：src/voice-climate/vw_homekit/{vw_homekit.c, srp3072.c, hap_tlv.c, hap_mdns.c, car_bridge.c}
   │  • 持久化：state.dat（保存配对公钥、cap_mask 与 HAP 配置号 c#）
   │  • 本机回环 HTTP (127.0.0.1:6001)：GET /caps | GET /ac?k=&v= | POST /ext
   ▼
[车控适配层 · 按车型替换] VWVoiceClimate.jar (OSGi 99 槽位，Java 1.4，TCP :6001)
   │  • 同时提供 :6001 浅色网页遥控面板、离线中文多意图语音解析 (/voice) 与离车快照 (/snapshot)
   │  • 通过反射动态绑定大众原厂 QNX DSI 接口，按 ViewOptions 自动过滤本车真实选装配置
   ▼
途锐原车各控制单元（空调 / 座椅 / 氛围灯 / 驾驶模式 / 空气悬架 / 启停 / W-HUD / 音响）
```

### 5.2 本车控车 DSI 接口速查（大众集团 MH2p / MIB 同平台参考）

| 能力模块 | 原厂 DSI 服务（均通过反射调用，兼容不同固件小版本） | 源码文件 |
| :--- | :--- | :--- |
| 三区空调、风速、除雾、内外循环、Air Care、座椅加热/通风、方向盘加热、窗门只读状态 | `org.dsi.ifc.caraircondition.DSICarAirCondition` | `ClimateController.java` |
| 30 色氛围灯（开关、亮度、RGB 色盘） | `org.dsi.ifc.carlight.DSICarLight` | `VehicleExtController.java` |
| 前排座椅按摩 | `org.dsi.ifc.carseat.DSICarSeat` | `VehicleExtController.java` |
| 驾驶模式（7 种）与空气悬架举升/装载 | `org.dsi.ifc.cardrivingcharacteristics.DSICarDrivingCharacteristics` | `VehicleExtController.java` |
| 自动启停开关 | `org.dsi.ifc.careco.DSICarEco` | `VehicleExtController.java` |
| W-HUD 抬头显示开关与雪地模式 | `org.dsi.ifc.carkombi.DSICarKombi` | `VehicleExtController.java` |
| 丹拿音响均衡器 / 声场 | `org.dsi.ifc.audio.DSISound` | `VehicleExtController.java` |
| 后备箱只读开启状态 | `org.dsi.ifc.carparkingsystem.DSICarParkingSystem` | `VehicleExtController.java` |
| 车内/车外/机油温、油量与 P 挡车速护栏 | 复用本仓 `/tmp/dash.state` 实时状态 | `VehicleExtController.java` |

### 5.3 移植到其他车型 / 车机的关键要点

1. **同平台大众集团 MH2p（奥迪 A6/A7/A8/Q7/Q8/e-tron、保时捷 PCM 5、宾利、兰博基尼）**：
   - `vw_homekit` 与 OSGi 99 槽位框架可直接复用；先用 `GET /probe_all_vo` 核对目标车型 `ViewOptions` 配备位与 `bundles.properties` 槽位占用（若 99 槽位已被占用则换用空闲号）；
   - 不同品牌在 `DSICarDrivingCharacteristics` 驾驶模式枚举值、`DSICarLight` 氛围灯分区或空调温度步进上可能有差异，先只读探针核对后再放开写入。
2. **其他品牌车机（Linux / QNX / Android 车机，只要与 iPhone 处于同一 CarPlay 或车内局域网）**：
   - **可直接整套搬走 [`src/voice-climate/vw_homekit/`](../src/voice-climate/vw_homekit)**（标准 C99 + `Monocypher`，主机 Linux/macOS/QNX 均可直编，并自带 22+ 项 `test_hap_e2e.py` 端到端自动回归测试）；
   - 只需在目标车机上用任意语言（C / Go / Rust / Android Service）实现一个监听 `127.0.0.1:6001` 的轻量后端，按 `car_bridge.c` 约定的 `GET /caps`、`GET /ac?k=&v=`、`POST /ext` 返回 JSON 并转发至目标车机总线（如 `SocketCAN`、`SOME/IP` 或 Android `CarPropertyManager`）即可。
3. **4 条实车避坑经验**：
   - **硬件掩码单调锁**：实车模式下未收到完整 `ViewOptions` 前严禁改写 `state.dat` 或递增 `c#`，且遥测类传感器位只增不减，防止冷启时配件数跳变导致 iPhone「家庭」掉房间配置；
   - **单调时钟 + 动态网卡重绑**：车机系统时间冷启常归零且 CarPlay 网卡晚于主进程拉起，mDNS 广播与所有超时一律用 `CLOCK_MONOTONIC` 并周期探测网卡重绑；
   - **安全红线**：严禁暴露门锁/车窗/尾门写入特性，底盘/空悬类写入必须在代码侧加车速护栏并保留原车 ECU 硬件互锁；
   - **独立家庭配对体验**：引导车主在 iPhone「家庭」新建独立车辆家庭，避免下车后满屏「未响应」污染日常智能家居。
