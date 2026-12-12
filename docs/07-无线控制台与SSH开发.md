# 07 无线控制台与 SSH 开发

[← 目录](README.md)

前面 01 篇用 D-Link DUB-E100（AX88772C）USB 网卡连车机调试，稳定但有三个痛点：每次都要带网卡和转接头上车；插有线 CarPlay 时车机会切掉 USB 口的网卡供电；普通车主想改一次仪表信息框或把行车记录 CSV 拷到手机上，只能拔 U 盘回电脑改完再刷。这一篇记录车机无线控制台（`v24.2+` 默认直走无线 CarPlay 局域网 `bcm0` `10.174.189.1:8080` 零干扰免开热点，需要电脑 SSH/调试时再按需临时开启 30 分钟 `bcm2` 热点与 `:2012` SSH）的实现过程与安全护栏。

## 1. 双层网络架构：日常直连无线 CarPlay `bcm0`（零干扰），调试按需切 `bcm2` 临时热点

`v24.2+` / `v25.0` 将日常调表与开发者无线 SSH 拆成两层零冲突通道：

- **日常 `8080` 控制台（默认零干扰 · 直走无线 CarPlay `bcm0` `10.174.189.1:8080`）**：手机连接无线 CarPlay 时，车机 AP 接口 `bcm0`（`10.174.189.1`）与 iPhone 之间已天然建立私有局域网，且 iOS 不会将 5G 蜂窝外网路由劫持到 CarPlay Wi-Fi 上。`touareg_netd` 直接监听 `10.174.189.1:8080`（6 槽 HTTP/1.1 Keep-Alive 池，原厂 `pf` 已放行），开机**默认不扫描 `bcm2`、不改写 `pf`、不常驻 `sshd`**，彻底消除早期 `v20–v24.1` 后台常驻 `bcm2` 扫频对同片博通无线 CarPlay 的干扰。
- **为什么电脑 / AI 无线 SSH 调试另走 `bcm2` 临时热点（且不用中控界面「连接 Wi-Fi」）**：
  - 电脑或安卓调试设备无法加入车机私有 CarPlay AP，手动连车机自带热点又会把设备默认外网路由切向无流量或慢速的车机 eSIM，导致无法一边查资料或跑云端接口客户端（如 [DSH Go](https://github.com/ccch1mneyyy/dsh-go)）一边连车机；
  - 国行车机插着内置 4G 模块（`ecm0`）时，在中控设置界面点连接外部 Wi-Fi 会被界面层直接弹窗拦截：「WLAN 不可用。已使用了其他数据连接。」**【途锐实测】**
  - 因此仅在需要电脑或 AI 助手通过 `:2012` SSH 调试时，才由车主在 `http://10.174.189.1:8080` → **网络** 手动点「临时开启热点 / SSH（30 分钟）」，按需拉起闲置客户端网卡 `bcm2` 连手机热点，到期或重启自动关闭回收。

## 2. 按需拉起的闲置 `bcm2` 客户端接口（临时热点 / SSH 通道）

查看车机网络接口（`ifconfig`）和博通驱动配置，无线芯片分出了多个虚接口：`bcm0` 跑原厂热点与无线 CarPlay AP（也是现行 `8080` 控制台默认主通道），而 **`bcm2` 是闲置的 STA（客户端）接口**。**【途锐实测，MH2p 大概率通用】**

车机自带 `/mnt/app/armle/usr/sbin/wpa_supplicant-2.5-wapi`，支持的驱动名不是 Linux 常见的 `nl80211`，而是 QNX 专用的 **`qwdi`**（`wpa_supplicant -D qwdi -i bcm2 -c wpa.conf`）。绕开 HMI 界面限制按需在后台拉起 `wpa_supplicant` 后，`bcm2` 就能扫描并关联手机个人热点，同时完全不影响 `ecm0` 上的原车 4G 车联网（早期 `v20–v24.1` 开机常驻拉起 `bcm2`，现已改为默认按需 30 分钟触发，仅老用户显式建 `auto_bcm2` 标记时开机自启）。

## 3. 路由隔离：不碰原车 4G（`ecm0`）

关联上手机热点后需要拿 IP。如果直接跑默认参数的 `dhcp.client -i bcm2`，它会把手机热点设成整机默认网关并覆盖 `/etc/resolv.conf`，影响原车车联网通道。

解决办法是加上 `-n -R` 参数：

- `-n`：不写入默认路由（只生成 `bcm2` 所在热点子网的直连路由，比如 `172.20.10.0/28` 或 `192.168.43.0/24`，同热点的手机和电脑直连车机毫无障碍，车机外网仍走原厂 `ecm0`）；
- `-R`：不覆盖系统 DNS；
- `-h touareg -H`：向手机热点上报主机名 `touareg`，方便在安卓热点的「已连接设备」列表里一眼认出车机 IP。**【MH2p 通用】**

另外，当车主关掉热点或切换到另一个热点时，`bcm2` 断开关联不会自动清掉上一次拿到的旧 IPv4 地址；守护脚本在检测到 `status: active` 消失时需要主动停掉 `bcm2` 的 `dhcp.client` 并清掉旧地址，下次关联新热点才会立即重新请求 IP。

## 4. 踩坑：开机过早初始化撞崩 `io-pkt` 导致重启

第一版开机自启脚本一上电就立刻加载规则并拉起 `wpa_supplicant`，结果车机开机几十秒后自动重启。

查 `/mnt/crashlogs/core/` 定位到原因：开机前几十秒原厂正在初始化博通无线固件、`hostapd`、`ecm0` 拨号以及包过滤表（含 `altq` 队列）；这时候抢着操作 `bcm2` 驱动或频繁重载规则，会导致 QNX 网络协议栈进程 `io-pkt-v6-hc` 崩溃，车机看门狗检测到网络栈挂掉便触发整机复位。**【途锐实测，MH2p 通用教训】**

做了三层防护解决：

1. **延后启动与默认零干扰（`v24.2+` / `v24.3.1`）**：`v24.2+` 起日常开机默认**不启 `bcm2`、不改 `pf`、不启 `sshd`**，直接复用无线 CarPlay 局域网接口 `bcm0` 提供 `http://10.174.189.1:8080`（等原厂 `/tmp/startupFinishedFlag` 出现或满 15s 且 `bcm0` 就绪即启动）；仅当车主在 `8080` → **网络** 手动点「临时开启热点 / SSH（30 分钟）」或手动开启 `auto_bcm2` 时，才在开机稳定后按需拉起 `bcm2`；
2. **单实例与限次检查**：严格保证 `wpa_supplicant` 只启动一个实例，网络规则只在尚未生效时加载且单次开机最多尝试 3 次，运行期绝不反复刷新；
3. **零闪存写入熔断**：安装时记录当时 `/mnt/crashlogs/core/io-pkt-v6-hc*.core.gz` 的文件数量；以后每次开机先比对数量，一旦发现安装后新增过网络栈崩溃记录，脚本自动停止自启并写日志退出，绝不让车机陷入无限重启循环；
4. **多车型 `pf` 防火墙底表自适应与在线规则兜底（`v23.2` / `v23.3`）**：早期脚本仅用 `pfctl -sr | grep -q "on bcm2"` 判断是否已放行，且固定优先读取 `/etc/pf.ecm0.conf`。实测部分无 4G 模块（无 `ecm0`）或启用 `/etc/pf.mlan0.conf` 的同平台车型默认规则已含 `block ... on bcm2`，导致误判“规则已加载”而漏开 `8080` / `2012` 端口。现改为精确核对 `pass in quick on bcm2 ... port = 8080`（开启 SSH 时同步核对 `2012`），按实车 `ifconfig ecm0` 状态动态轮询 `/etc/pf.ecm0.conf`、`/etc/pf.mlan0.conf` 与 `/etc/pf.conf` 底表，并在静态底表均未命中时基于 `pfctl -sr/-sn/-sq` 在线生效规则叠加 `bcm2` 放行作为第 3 级兜底，经 `pfctl -nf` 语法预检后加载。

## 5. iPhone 个人热点的三个细节

实车用 iPhone 开热点测试时遇到三个很容易卡住新手的现象：

1. **弯撇号问题**：iOS 默认把热点名叫成 `XX’s iPhone`，里面的撇号不是键盘敲出来的英文直单引号 `'`（`0x27`），而是 UTF-8 弯撇号 `’`（`0xe2 0x80 0x99`）；而且 QNX 上的 `wpa_supplicant` 对中文和非 ASCII 名称最稳的写法是不加引号的小写十六进制字节串。因此「改装设置」和网页端在生成 `wpa.conf` 时统一把名称转成十六进制、加上 `scan_ssid=1`，遇到英文单引号自动双写一条弯撇号配置。
2. **省电休眠策略**：iPhone 退出「设置 → 个人热点」页面或锁屏一段时间后，如果当前没有设备连着，会停止广播热点信标。首次让车机连 iPhone 热点时，手机需要打开「最大兼容性」并停留在「个人热点」页面亮屏 3～5 秒，连上之后就可以正常锁屏切走了；安卓热点（选 WPA2）锁屏状态下也能随时自动连上。
3. **同一部 iPhone 个人热点与无线 CarPlay 不同时在线**：车机端的 `bcm0`（5GHz CarPlay AP）与 `bcm2`（热点客户端）本身支持 RSDB 并发，但**同一部 iPhone 受单 Wi-Fi 通道限制，无法一边开「个人热点」给车机连 `8080/SSH`，一边又去连车机的无线 CarPlay**。日常用车只要关掉手机个人热点，无线 CarPlay 就会自动恢复正常；如果需要一边看 CarPlay 一边连 `8080/SSH` 调试，插上数据线跑**有线 CarPlay + 开个人热点**（或用另一台手机/电脑开热点）即可完全稳定共存。

## 6. OpenSSH 7.4 主机密钥与客户端兼容

车机自带的 `sshd` 是 OpenSSH 7.4（2016 年底版本），原厂配置默认只挂了旧式 `ssh-rsa` 主机密钥。现代 macOS、Windows 11 以及移动端新版本 SSH 客户端（如 [DSH Go](https://github.com/ccch1mneyyy/dsh-go) —— DeepSeek Harness 安卓手机客户端，iPhone 暂无公开包）默认已禁用 `ssh-rsa` 签名算法，连上去会报 `no matching host key type found`，而在手机客户端里往往不便手填旧版兼容参数。

好在车机这版 OpenSSH 7.4 本身已经支持 **`ssh-ed25519`**。在「改装设置」勾选开启无线开发终端时，程序会在电脑本地用标准库随机生成这台车专属的 Ed25519 主机密钥和登录密钥对（私钥存电脑桌面，绝不共用默认密钥），车机启动 `sshd` 时通过 `-h` 追加加载这把 Ed25519 主机密钥，手机和电脑客户端就能免任何额外参数直连 `2012` 端口。

## 7. `touareg_netd`：主绑 `bcm0`（`10.174.189.1:8080`）与按需副绑 `bcm2` / `touareg.local`

为了让不想碰命令行的车主也能用手机改设置，写了一个纯 C 守护进程 `touareg_netd`（`v25.0` 集成 Ed25519 验签 OTA、脱敏诊断、Seqlock SHM 实时大屏、原车便利开关与 `v23` 皮肤接口后约 190 KB；源码在 `src/touareg_netd`，只依赖 `libc` 和 `libsocket`；网页端内置 **仪表 / 大屏 / 运维 / 日志 / 网络** 5 个浅色明亮页签，支持一键切换夜间）：

- **主绑 `bcm0` + 按需副绑 `bcm2`（绝不监听 `ecm0`）**：车机本地 `127.0.0.1:8080` 原本就有内部服务占用。`touareg_netd` 默认主监听无线 CarPlay 局域网 `10.174.189.1:8080`（日常免开热点、零扫频干扰），并在用户于 **网络** 页按需开启 30 分钟临时热点时同步副监听 `<bcm2_ip>:8080`（IP 变化自动重绑），既避开本地端口冲突，又保证绝不在 `ecm0` 车联网接口上监听。
- **内置轻量 mDNS 响应器（UDP 5353）**：监听 `224.0.0.251:5353`，按请求来源 `/24` 网段将 `touareg.local`（A 记录）响应到当前无线 CarPlay `bcm0`（`10.174.189.1`）或按需开启的热点 `bcm2` 地址。无线 CarPlay 下日常直访 `http://10.174.189.1:8080`（临时热点下可访 `http://touareg.local:8080` 或连 `root@touareg.local`）。（注：部分安卓端原生编译程序内置 DNS 解析器不走系统 mDNS，连不上 `.local` 时填热点列表里 `touareg` 的实际 IP 即可。）
- **口令与行车安全锁**：
  - 除首页 HTML 外壳外，所有 `/api/` 接口默认 **fail-closed** 强制核对管理口令 `web.pin`（无有效口令时一律返回 `503` 拒绝访问）；
  - **首次启动自动生成与旧版平滑升级**：若早期旧版升级或手动部署未配置 `web.pin`，`touareg_netd` 启动时会自动从 `/dev/urandom` 生成 6 位随机数字口令写入 `web.pin`（`0600`）与 `web.pin.unconfirmed` 标记，并同步写入内存盘 `/tmp/touareg_setup_pin`（`0600`），由 `cl_render`（`navbox.c`）在仪表屏弹出大字初始口令提示卡；若当次未连 CarPlay 即熄火，下次重启会自动恢复上屏提示，直至手机首次成功登录 `8080` 后永久清除两个提示/标记文件（已有 `web.pin` 时开机零闪存写入、不弹提示）；
  - 口令仅通过 HTTP 请求头 `X-Pin` 传递（禁止 URL query 传参，文件与诊断包下载走 `fetch` + `Blob`），并按客户端来源 IP 独立计数阶梯退避限速（16 槽静态表，满槽全锁定时直接拒绝新 IP 防多 IP 轮换挤占；连续输错 5 次依次锁定 30s → 120s → 300s → 900s）；桌面「改装设置」要求新设口令为 **6～16 位**字母/数字（车机端兼容旧版 4～8 位）；
  - 所有修改类接口优先无锁读取 Seqlock 共享内存 `/dev/shmem/touareg_dash_shm`（以单调时钟 `mono_ms` 校验新鲜度，未挂载或超时才回退 `/tmp/dash.state`）核对实时车速，车速 > 3 km/h 时拒绝写入，只允许停车状态改配置；
  - 写 `dash.conf`、`cl.conf`、`wpa.conf` 与保存自定义皮肤（`POST /api/theme/save`，先全量收进内存校验再短暂挂载可写）一律走同分区 `.new` 写入 + `fsync` + `rename` 原子替换，写完立刻把 `/mnt/app` 恢复只读挂载（`mount -ur /mnt/app`）。
- **按需分离权限**：普通车主在「改装设置」里不勾选开发终端时，模块写入 `no_ssh` 标记，车机只开放 `8080` 网页控制台和 `5353` mDNS，不启动 `2012` 端口、也不写登录公钥；如果安装在未刷途锐仪表模块的同平台其他品牌 MH2p 车机上，网页检测到没有 `dash.conf` 会自动隐藏途锐专属仪表卡片，保留 Wi-Fi 管理、系统日志下载和车机软重启功能。

## 8. 离线无线升级（OTA）与一键回滚（v22.0 / v22.1 签名加固）

已安装 `v22.1+` 无线控制台后，后续升级核心程序不再需要反复拔插 U 盘（`v22.01` 及更早版本首次升级到 `v22.1` 须先走 U 盘覆盖刷入一次）：

- **先内存验签、再触碰 eMMC（v24.3.3 加固）**：在手机浏览器打开 `http://10.174.189.1:8080`（或热点下 `http://touareg.local:8080`）→ **运维 → 离线无线升级**，上传从官方 Release 下载的 `touareg-ota-<版本>.tar`（上限 `6 MB`）。`touareg_netd` 先将升级包流式接收至 `/tmp/touareg_ota_pkg.tar` 并在内存中完成全量签名与完整性预检，**全部通过后才短暂挂载 `/mnt/app` 写入 eMMC**，杜绝无效/伪造包反复擦写闪存。
- **官方 Ed25519 多槽公钥验签与两阶段白名单校验**：解析 POSIX `ustar` 归档时强制校验八进制长度防 32 位溢出，拒绝 `..` 路径穿越、子目录、符号链接、设备节点与重复条目，仅放行 6 个白名单核心组件（`cl_render`、`clusterd`、`cl_probe.so`、`touareg_netd`、`VWClusterNav_v6.jar`、`VWPopupFilter.jar`）及版本/清单元数据；第一阶段用内置 2 槽公钥轮换表（`src/touareg_netd/ota_pubkey.h` 的 `OTA_TRUSTED_PUBKEYS`）完成纯 C RFC 8032 **Ed25519** 验签与 `version.txt` 校验；验签通过后再解包逐文件完成 FIPS 180-4 SHA-256 校验，任意字节不匹配即整体中止，不触碰车机任何现役文件。（注：`v22.01` 及更早版本因旧版白名单不含 `manifest.sha256.sig`，升级到新版须先用 U 盘刷入一次；开发者若需测试本地未签名开发包，可通过 SSH 手动在车机创建 `/mnt/app/eso/bin/apps/wifi_dev/allow_unsigned_ota` 显式放行，该开关绝不通过网页暴露。）
- **单批原子备份与一键回滚**：校验通过后先在临时目录 `.ota_backup.new/` 完整备份本批待替换的现役文件并原子写入 `backup.manifest`，全部完成后再原子切换至 `/mnt/app/eso/bin/apps/.ota_backup/`（备份中途失败绝不销毁上一版合法备份），随后用同分区 `.new` → `fsync` → `rename` 事务化替换（任一组件失败自动当场回滚本批），写完立刻把 `/mnt/app` 恢复只读。若新版异常，可在网页点 **「回滚上一版备份」** 按 `backup.manifest` 严格单批还原。

## 9. 一键脱敏排障诊断包（v22.0 → v25.0）

在 `8080` 控制台 **日志** 页点击 **「下载脱敏诊断包」**（`GET /api/diag`），车机会在内存中即时组装 `touareg_diag_sanitized.txt`，包含：当前版本与安全模式熔断状态、全部开关位、`dash.conf`/`cl.conf`、`/mnt/crashlogs/{java,core}` 文件名列表、过滤高频心跳噪声后的脱敏 `sloginfo`、以及白名单内 `/tmp/*.log`（含 `carlife_probe.log` / `v23_cover.log`，超 12 KB 自动保留前 4 KB 握手头 + 后 10 KB 尾部）。

输出前逐行经 `diag_sanitize_line()` 过滤器脱敏，自动把 `psk`、`pin`、`password`、`key`、`token`、SSH 私钥块、iPhone 设备名/`deviceID`、6 段 MAC 地址、17 位车架号（VIN）与 11 位手机号替换为 `[REDACTED]`，方便直接发往 GitHub Issue 或车友群定位问题。（注：页面下方单文件 `/tmp` 原始日志下载仅供本机查看、未经脱敏，请勿直接公开上传。）

## 10. 3 次崩溃零闪存损耗安全模式熔断（v22.0）

为避免自定义改件或 AI 误改代码导致车机反复崩溃死循环，`v22.0` 将原本仅覆盖 `io-pkt` 的零损耗熔断机制扩展至**全链路四个核心节点**：

| 保护目标 | 基线记录文件（仅安装/重置时写 1 次） | 触发条件（开机只读比对，零 eMMC 写入） | 熔断行为 |
| :--- | :--- | :--- | :--- |
| J9 HMI 插件（Bundle 97 / 98） | `cluster/j9_base_crashes` | `/mnt/crashlogs/java/*` 新增 ≥ 3 次 | 创建 `/tmp/vw_hmi_safe_mode`，跳过 `VWClusterNav` 与 `VWPopupFilter` |
| CarPlay 探针（`cl_probe.so`） | `cluster/dio_base_cores` | `dio_manager*.core.gz` 新增 ≥ 3 次 | 创建 `/tmp/vw_dio_safe_mode`，探针直通原厂不做拦截 |
| 仪表渲染守护（`clusterd` / `cl_render`） | `cluster/render_base_cores` + 运行期 30 秒计数 | 新增 ≥ 3 次 core，或 `cl_render` 30 秒内连崩 3 次 | 开机核查写 `/tmp/vw_cluster_safe_mode` 跳过自启；运行期 30s 连崩 3 次写 `/tmp/cl_render_fused` 并切回原车地图 `[33]` |
| 无线网络栈（`VW_WiFi_Dev`） | `wifi_dev/iopkt_base_cores` | `io-pkt-v6-hc*.core.gz` 新增 ≥ 1 次 | 停止拉起 `bcm2`，不碰原车网络栈 |

随时也可在 `8080` 网页勾选 **「手动安全模式（`safe_mode`）」** 临时退回纯原厂；排除故障后点 **「清除安全模式并刷新崩溃基线」** 即可恢复。

## 11. AI 无线开发边界与车机硬件护栏（开发者与 AI 必读）

无论你用 DeepSeek Harness、Claude Code、Cursor 还是安卓端 DSH Go 无线修改车机，都请把以下 5 条硬件硬边界写进工作流程，避免“AI 写得没错、但把车机拖卡或写伤闪存”：

1. **内存总量仅 ~2 GB，且 `/tmp` 是内存盘（tmpfs）**：禁止往 `/tmp` 拷大文件、未截断的无限增长日志、或把多帧未压缩 `1920×639` RGBA 位图常驻堆内存；新增常驻进程内存占用应压在 20 MB 以内。
2. **eMMC 寿命红线（禁止高频写闪存）**：`/mnt/app`、`/mnt/ota`、`/mnt/system` 均为车规 eMMC 闪存。**绝对不要**把每秒数次的传感器数据、心跳计数或状态缓存写进 `/mnt/app`（必须放 `/tmp` 内存盘）；`/mnt/app` 平时始终保持只读挂载，仅在保存配置或 OTA 时短暂 `mount -uw`，用 `.new` + `fsync` + `mv` 原子替换后立即 `sync && mount -ur /mnt/app`。
3. **锁车休眠与电瓶寄生耗电**：熄火锁车后 MH2p 主机随整车 CAN 总线休眠彻底断电，本仓库所有后台服务均随主机一同停止，**不会产生锁车静态寄生耗电**；开发新功能时严禁尝试阻止车机电源管理（`ooc`）休眠。
4. **渲染架构与帧率边界（CPU 软渲 vs OpenGL ES 2.0 硬件加速）**：
   - `cl_render` 默认的 **`capture=h264`** 模式采用 **Tegra K1 NVDEC 硬解 + QNX `screen_blit` 硬件合成**，`dash.c` 仅在 CPU 上绘制两侧 `295×308` 小框。这套架构显示数字与轻量运动条极稳，配合 `v22.0` 的 `10Hz` 采样 + `smooth=1` 指数阻尼插值已足够跟手；**但千万不要让 AI 在 `dash.c` 里用 CPU 循环做全屏 `1920×639` 逐像素动画或高频大面积重绘**，否则必然掉帧发卡！
   - 若要实现 **全屏自定义仪表指针、弧形转速表、发光渐变、同屏 CarPlay 地图、Ultra 大字导航或黑胶音乐动效主题**，统一使用正式的单画布 OpenGL ES 2.0 + QuickJS 引擎 **`src/cl_render/v23_gles.c`**（启用 `v23_mode`，单离屏暂存 pixmap + **3 槽无锁 cached CPU 缓冲 `cpu_buf[3]` + 3 槽私有 GLES2 纹理池 `map_tex_fb[3]` / `dash_tex[2][3]` / `nav_tex[3]` + QuickJS 持久化 `bus` 对象**，实车稳锁 **30 fps** 零黑闪合成，详见 `docs/reference/CLUSTER_LAYOUT_SPEC.md`；已证伪必黑闪的 `EGLImage` 零拷贝、`rate60`、`NVWSI=1`、动态 ROI、早期 `canim` 开机动画与旧版试验通道 `gles60.c` 均已在 `v25.0` 彻底移除）。
5. **先本地回放预览，再上车验证**：修改信息框布局或动画参数前，先在电脑双击打开 [`tools/preview/index.html`](../tools/preview/index.html)，拖入真实 `drive_logs/*.csv` 或切换内置场景实时预览，确认观感与帧率后再上车部署，并欢迎把满意的 `dash.conf` 与截图发到仓库 **GitHub Discussions** 共享给车友。

### 11.1 给 AI 编程助手的免手配连车提示词模板

使用电脑端 [DeepSeek Harness](https://github.com/deepseek-ai/deepseek-harness) / Claude Code / Cursor，或安卓端 [DSH Go](https://github.com/ccch1mneyyy/dsh-go) 无线连车调试前，先在车机 `http://10.174.189.1:8080` → **网络**（临时热点与 SSH）点「临时开启热点 / SSH（30 分钟）」并打开手机热点，再把桌面 `途锐无线SSH密钥/touareg_ed25519` 私钥与下面整段发给 AI：

```text
这是我车机的 SSH 私钥文件 `touareg_ed25519`（电脑默认在桌面 `途锐无线SSH密钥/` 文件夹，安卓手机端请直接读取我上传或放在 Download 目录下的 `touareg_ed25519`）。
请你读取这把私钥并配置保存好车机 SSH 连接（端口 `2012`，用户名 `root`）：
- 先尝试连接 `touareg.local:2012`；如果当前系统不解析 `.local`，请你自动读取本机热点路由/ARP 邻居表或扫描当前热点子网开放 `2012` 端口的设备找到车机 IP 并连上，无需让我手动查 IP。

车机环境、硬件资源与渲染安全护栏（请严格遵守，不可违背）：
1. 系统是 QNX 6.6.0 (ARMv7 Tegra K1，总内存约 2 GB)，shell 是 ksh（无 bash / sed -i / wc）。
2. 严禁改动原厂只读分区（/ifs、/mnt/system），不要频繁重载 pfctl 避免冲击 io-pkt；锁车后整机随 CAN 休眠断电，禁止干扰车机电源管理。
3. 内存与 eMMC 寿命红线：`/tmp` 与 `/dev/shmem` 是内存盘，严禁往 `/tmp` 塞大文件、视频或无限增长日志；严禁高频周期性写 `/mnt/app` 或 `/mnt/ota` 闪存（实时遥测与媒体主通道为 `lo0` UDP `127.0.0.1:47201` → 无锁 Seqlock SHM `/dev/shmem/touareg_dash_shm`，仅节流镜像至 `/tmp/dash.state` 兼容诊断，导航快照在 `/tmp/cluster_cp.state`）。
4. `/mnt/app` 默认只读：改文件前先 `mount -uw /mnt/app` 并备份原文件，用 `.new` 写完原子 `mv` 替换后立刻 `sync && mount -ur /mnt/app` 恢复只读；改完仪表配置执行 `slay -f cl_render` 秒级刷新（无需重启车机）。
5. 渲染架构与帧率护栏（极重要）：
   - `cl_render` 的 `capture=h264` 地图模式走 NVDEC 硬解 + `screen_blit`，`dash.c` 是 CPU 软渲两侧 295×308 小框（开启 `smooth=1` 即可流畅显示数字与运动条）；严禁在 `dash.c` 里用 CPU 循环做 1920×639 全屏复杂动画，必然掉帧发卡！
   - 若要开发全屏动效仪表、指针、Ultra 大字导航、黑胶音乐或同屏 CarPlay 地图自定义主题，统一使用正式的 `src/cl_render/v23_gles.c`（`v23_mode`，QuickJS 持久化 `bus` + OpenGL ES 2.0 + 独立 `own_ctx` + 单离屏暂存 pixmap + **3 槽 cached CPU 缓冲 `cpu_buf[3]` + 3 槽私有 GLES2 纹理池 `map_tex_fb[3]`**，实车稳锁 **30 fps** 零黑闪单画布引擎；切勿重启已证伪必黑闪的 `EGLImage` 零拷贝、`rate60` 或 `NVWSI=1`，旧版 `gles60.c` 已在 v25.0 彻底移除）。
   - 车机已启用 3 次崩溃安全模式熔断（`/mnt/app/eso/bin/apps/cluster/safe_mode` 或 `/tmp/vw_*_safe_mode`），改动前请先用电脑端 `tools/preview/index.html` 本地验证。
6. 完整接口表与开发界限见公开仓库：https://github.com/a78c7/touareg-cn-carplay-mods/tree/main/docs

现在请自动连上车机，只读查看一下当前车速/油温、安全模式状态和已安装的模块，向我汇报连接成功，然后听我用大白话吩咐修改。
```

## 12. 已改装车与二手车冲突排查（改装店锁死入口与残留公钥）

本开源项目所有功能均遵循原厂电源管理与 ModKit 标准启动链：**不碰 `challenge`、不在后台定时覆写系统分区、锁车随 CAN 总线彻底断电**。但若车辆此前在改装店或第三方付费刷过全屏 / 无线 CarPlay / 仪表投屏 / FEC 破解，实车已确认存在两类主流商业锁死变体与历史遗留隐患（真实取证案例见 [Issue #10](https://github.com/a78c7/touareg-cn-carplay-mods/issues/10) 与 [Issue #16](https://github.com/a78c7/touareg-cn-carplay-mods/issues/16)）：

### 12.1 典型现象与两类商业锁死变体
- **共同故障表现**：插 U 盘刷入本开源包时各模块日志多为正常，但重启后仪表始终停在原车地图（或只显示旧商业包、没有本包左右运动信息框）、手机无线控制台起不来，车机内从不生成 `_ModKit_Persist.log`，插 `cluster_logs` 日志盘也永远为空。
- **变体 A（#10 实测：开机 2 分钟定时覆写入口）**：部分早期商业改装方案会在车机内埋入**定时还原机制**——每次正常开机约 2 分钟后，自动将 `/mnt/app/eso/bin/servicemgrmibhigh` 强行覆写回约 109 字节的店家脚本（同目录通常伴生时间戳一致的 `del` 与 `shadow` 文件），内容仅拉起原厂 `servicemgrmibhigh0` 并反复强杀 `challenge` 与 `sshd`：
  ```sh
  #!/bin/sh
  /eso/bin/servicemgrmibhigh0 &
  slay -9 challenge ; slay -9 challenge
  slay -9 sshd ; slay -9 sshd
  ```
  结果就是 ModKit 写入的标准启动入口在下一次开机前即被抹回，所有依赖 `modkit_persist.sh` 的开源模块从未执行。
- **变体 B（#16 实测：双件套替换 `servicemgrmibhigh_orgapp` + `dio_manager.org` + 隐藏黑盒 `.j` + 每 3 秒死循环杀进程）**：另有一类已刷过商业仪表/HUD 投屏与 `1680×760` 全屏的车辆，原厂 `servicemgrmibhigh` 被改名为 `/eso/bin/servicemgrmibhigh_orgapp`（不存在 `servicemgrmibhigh0`），同时 `/mnt/app/eso/bin/apps/dio_manager`（原厂约 `958 KB`）会被同步替换为一个约 `110 KB` 的商业壳程序（原厂程序被改名备份为 `dio_manager.org`）；入口脚本被替换为约 350 字节第三方脚本，开机以最高实时优先级拉起闭源隐藏程序 `/eso/hmi/lsd/.j`、挂载 `/mnt/ota/challenge.pub` 与 `/eso/bin/autorunner` 软链，并在后台死循环每 3 秒强杀 `sshd` 与 `challenge`：
  ```sh
  #!/bin/sh
  ln -sP /mnt/ota/challenge.pub /ifs/challenge.pub >/dev/null 2>&1
  ln -sP /eso/bin/autorunner /usr/bin/autorunner >/dev/null 2>&1
  rm -f /tmp/.j.ready
  on -p 63 /eso/hmi/lsd/.j &
  /eso/bin/servicemgrmibhigh_orgapp &
  ( while true; do slay -f sshd; slay -f challenge; sleep 3; done ) &
  ```
  因为 `servicemgrmibhigh` 已是脚本且缺少原生 ELF `servicemgrmibhigh0`，刷机末尾 `_ModKit_Update.log` 会直接报 **`error: unknown patch state`** 退出，导致本包 `Persist` 持久化自启链根本未挂上（注意该报错是 ModKit 入口校验失败，与全屏模块跳过无关）；同时若 `VW_HUD_1`/`VW_HUD_3` 的 `LD_PRELOAD` 被注入到 110 KB 商业壳 `dio_manager` 上，还可能触发 `dio_manager` 崩溃。

### 12.2 休眠异常与电瓶亏电隐患（#10 实车案例）
- 在 [#10](https://github.com/a78c7/touareg-cn-carplay-mods/issues/10) 中，一台 4 年前曾在改装店刷过全屏与无线 CarPlay 的国行途锐长期存在两个顽疾：**停在无蜂窝信号的地下车库会反复亏电**（常规静置电流 30–40 mA 正常，属间歇性异常唤醒，修理厂反复排查无果），以及**行驶中偶发误判熄火黑屏待机**（日志为正常待机流程、非崩溃）。
- **实车验证结果**：车主断掉改装店遗留的定时还原脚本、停止每轮开机 `slay -9 challenge` 后，困扰 4 年的地下车库暗电流亏电随即消失。如你的已改装车/二手车也有类似无故亏电现象，建议优先排查车机内是否存在上述两类强杀 `challenge` 的商业锁死脚本。

### 12.3 快速确认与正确处理方式
1. **零门槛自查**：刷入新版 `VW_HUD_1_RouteGuidance` 或 `VW_WiFi_Dev` 后，查看 U 盘 `Logs/` 下对应日志开头的只读体检输出；若出现 `WARN: suspected shop`、`servicemgrmibhigh0 is MISSING`、`dio_manager.org` 或 `.j / challenge.pub / autorunner` 告警，可直接刷入仓库独立工具 [`tools/shop-recovery/VW_ShopAudit`](../tools/shop-recovery/README.md)（严格只读，不改动车机任何文件）抓出完整现场。
2. **推荐洗白 / 接管路径（二选一）**：
   - **官方售后洗白（通用最省心）**：前往 4S 店通过大众官方正规售后渠道（ODIS）重刷原厂固件（如升级至原厂 `P2878`）彻底洗白，清空全部历史暗桩（含 `.j` 黑盒、死循环杀进程脚本、残留公钥与非标 `1680×760` 皮肤）后再干净安装本开源包（**切勿从闲鱼或网盘购买来路不明的第三方 `2878` 整合包自行刷机**，既有断电黑砖风险，还可能二次刷入带锁死脚本的商业改包；如车上有后改辅助驾驶/自动泊车编码，升级前务必用 5054/ODIS 备份 `5F`/`A5`/`17`/`19` 编码并交代只单独升 `5F` 禁做全车 SVM）。
   - **变体 B 零损定点接管（#16 `P2838` 实车验证通过，不动任何 5F / 辅助驾驶编码）**：先用 `VW_ShopAudit` 确认整机无定时还原暗桩、且 `servicemgrmibhigh_orgapp` 与 `dio_manager.org` 均为原生原厂 ELF 后，可使用配套纯明文工具 [`tools/shop-recovery/VW_ShopTakeover`](../tools/shop-recovery/README.md)（自带 U 盘全量备份 `ShopBackup/orig/`、双件套原子切换回原厂 `dio_manager` + `servicemgrmibhigh0`、精准清除 `rsa-key-20210318` 陌生公钥且不删除任何 `.org` / `.j` 原文件）与一键回滚后悔药 [`tools/shop-recovery/VW_ShopRollback`](../tools/shop-recovery/README.md)（**严禁只停 `.j` 恢复入口却漏还原 `dio_manager.org`**，否则 110 KB 商业壳 `dio_manager` 失去 `.j` 后会导致 CarPlay 异常或崩溃）。
3. **短期暂不洗白时的半安装态撤回（变体 B 特别提醒）**：若因 `error: unknown patch state` 导致 `Persist` 未挂载，但 `VW_HUD_1/2/3/5` 的插件文件已在 `Update` 阶段落盘，为避免本包 `VWClusterNav_v6.jar` 与旧商业包 `.j` 共存抢占仪表/HUD 控制权，可用「改装设置」将对应模块选为「卸载」刷一次即可在报错前干净撤回（`VW_NoBtAuthPopup` 与 `VW_NoSimPopup` 不依赖 `Persist`，可按需保留）。
4. **避坑提醒（不推荐改写 `servicemgrmibhigh0`）**：虽然把原厂 ELF `servicemgrmibhigh0` 改名套一层 shell wrapper 可以绕过变体 A 的入口覆写，但上游带签名的 `modkit_install.sh` 强制要求 `servicemgrmibhigh` 或 `servicemgrmibhigh0` 至少有一个为原生 ELF——套壳后会导致**后续所有 U 盘官方升级直接报错 `error: unknown patch state` 失败**，且无法停掉后台还原进程与 `slay -9 challenge`，根除不了暗电流风险。

### 12.4 开启无线 SSH（`:2012`）前核查改装店残留公钥
- 店家脚本里出现 `slay -9 sshd`，往往意味着当年曾向 `/mnt/app/root/.ssh/authorized_keys` 写入过改装店自己的 SSH 公钥，完工后只杀了进程、未删公钥。
- 自 `v25.0` 起，无线临时 SSH 已通过 `-o AuthorizedKeysFile=/mnt/app/eso/bin/apps/wifi_dev/authorized_keys` 在代码层彻底物理隔离旧公钥（仅接受本车专属密钥，不信任 `/mnt/app/root/.ssh/authorized_keys` 中的改装店残留公钥）；同时保留 `/mnt/app/root/.ssh/authorized_keys` 兼容有线 USB 网卡调试。若已改装车或二手车开启过有线调试，仍建议连上后核查清理旧公钥：
  ```sh
  ls -l /mnt/app/root/.ssh/
  cat /mnt/app/root/.ssh/authorized_keys
  grep -l -i sshd /mnt/ota/modkit/Mods/*/Persist/install.sh 2>/dev/null
  ```

## 13. 自动化测试、静态分析与 CI 门禁（v25.0 统一门禁）

所有提交与发布前均由 [`.github/workflows/ci.yml`](../.github/workflows/ci.yml) 及本地唯一一键脚本 [`tools/tests/pre_release_check.sh`](../tools/tests/pre_release_check.sh) 执行六大类自动校验：

1. **Go 配置器检查**：`go vet ./...` 与 `go test -count=1 -race -v ./...`（覆盖模块依赖联动、PIN 6～16 位策略、Ed25519 SSH 密钥生成、Ultra / 黑胶皮肤选装、99 槽 Siri 控车模块与 U 盘默认全关验证）。
2. **C 主机单测（6 套件，ASan + UBSan）**：[`tools/tests/run_c_tests.sh`](../tools/tests/run_c_tests.sh) 以 `-Wall -Wextra -Werror -fsanitize=address,undefined` 编译运行 `test_wired_rg`、`test_ota`、`test_netd`、`test_v23_theme`（含黑胶/Ultra 皮肤 0 闪烁与持久化 `bus` 回归）、`test_glitch_fixes`（含 Seqlock SHM 5,000 次多线程并发压测与白闪拦截）及 `test_vhpatch`（双 Profile 独立/共存/回滚与 `tag` 保护）。
3. **静态分析（`cppcheck` 7 核）**：对 `touareg_netd.c`、`clusterd.c`、`cl_probe.c`、`cl_wired.c`、`cl_wired_rg.c`、`vhpatch.c`、`carlife_probe.c` 执行 `--enable=warning,performance,portability --error-exitcode=1` 零告警门禁。
4. **52 项遥测对齐、SHA-256 与 99 号槽位沙盒**：自动比对 `dash.c`、`package.go`、`web_ui.html` 全部 52 项遥测键名一致；校验 `tools/VERSION` 唯一真相源、`web_ui_data.h` 逐字节 SHA-256、皮肤双副本一致、前端裸 DOM ID、`Update/*.sh` 禁重挂 `/mnt/app` 或 `/mnt/system` 只读、直跑 `VW_HUD_2` 与 `VW_VoiceClimate` `awk` 逻辑验证 97/98/99 槽位正交保护。
5. **QNX ARMv7 ABI & IBM J9 Java 1.4 字节码门禁**：`tools/check_qnx_abi.py` 强验全部核心二进制 `ldqnx.so.2`、`DT_HASH+GNU_HASH`、0 `libz`/0 直接 `gl*`；`tools/check_j9_jar.py` 强验 `VWClusterNav_v6.jar`、`VWPopupFilter.jar` 与 `VWVoiceClimate.jar`（`--pkg vwcn / vwpopup / vwvc`）所有 `.class` 均为 `major=48.0` 且严格落在 J2ME Foundation Profile 1.1 白名单内。
6. **全脚本语法与 16 场景商改沙盒 + Release 签名**：全量 `sh -n` / `bash -n` 语法检査 + `tools/shop-recovery/test_shop_recovery.sh` 16 场景全绿；[`.github/workflows/release.yml`](../.github/workflows/release.yml) 现场编译双端配置器、校验 Ed25519 公私钥匹配后生成签名 OTA 包与 `SHA256SUMS.txt`。
