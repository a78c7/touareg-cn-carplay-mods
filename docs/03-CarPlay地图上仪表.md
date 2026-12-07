# 03 CarPlay 地图上仪表

[← 目录](README.md)

目标：手机导航 App 的地图画面显示在仪表中间（原车导航地图的位置），断开 CarPlay 自动回到原车地图。对应 U 盘包里的 `VW_HUD_3_CarPlayCluster`。

整体链路：

```
iPhone ──第二路视频 stream 111（加密 H.264）──▶ cl_probe.so（钩在 dio_manager 里：声明仪表屏、收流、解密）
        ──共享内存 /cluster_h264_shm──▶ cl_render（NvMedia 解码，画到 QNX screen 窗口 58）
        ──displaymanager──▶ 仪表（display 4，列表 [58, 33]）
clusterd：有流就拉起 cl_render、通知 Java 插件切仪表列表；断流就停掉并恢复 [33]
```

## 1. 原车仪表地图是怎么来的

- `displaymanager.json`：display 0 = 中控（LVDS1/HDMI1，1920x1020），display 4 = 仪表（LVDS2/INTERNAL2，`displaymanager` 逻辑上报 1920×722；大众官方标称物理屏为 12 英寸 `1920×720`），display 5 = HUD（MOST）。
- 原车导航进程有一个 QNX screen 窗口，id string = **"33"**（1920x639，GLES2），displaymanager 把它合成到仪表。和保时捷 PCM 5 一样。**【MH2p 通用，编号在途锐上验证】**
- 实测：断开 CarPlay、仪表在原车地图页时，往 33 号窗口画东西会出现在仪表中间。
- 车机有 `libnvmedia.so`（H.264 硬解）、libscreen、EGL/GLESv2，够用。

## 2. 让 iPhone 发第二路视频

原厂 `dio_manager.json` 只声明了一块 CarPlay 屏，没有第二路视频，要靠钩子加。本车 libairplay（320.17.1）的相关函数都是导出符号、库内调用走 PLT，所以 LD_PRELOAD 能拦截。钩子 `cl_probe.so`（[`src/cluster-probe`](https://github.com/a78c7/touareg-cn-carplay-mods/tree/main/src/cluster-probe)）和 dio_cluster.so 一起注入：

- `AirPlayCopyServerInfo`：在 `/info` 的 `displays` 数组里加第二块屏（uuid 不同的仪表屏），`extendedFeatures` 加 `altScreen`、`viewAreas`。
- `AirPlayReceiverSessionSetup`：control SETUP 回复里加 `enabledFeatures: [altScreen, viewAreas]`；收到 type 111 的媒体 SETUP（uuid 是我们的仪表屏）时自己开端口接收。
- 本车没有 luka-dev 方案里用的 `AirPlayReceiverSessionScreen_CopyDisplaysInfo`，要绕开；`SendCommand` 是 4 个参数 `(session, cmd, completion, ctx)`。
- 收到第一帧关键帧后发 `showUI`、`setNightMode`、`updateViewArea`。
- 坑：**车机 pf 防火墙**在 carplay0/bcm0 上只放行固定 TCP 端口（5000-5001、5010、6000-6001、6030、6100、6200、7000-7001、7100），随便开的端口收不到连接。用 **6200**。**【途锐验证，MH2p 大概率相同】**
- 结果：iPhone 连上后发 op=1（明文 avcC）、op=0（加密视频帧，约 20 fps，空闲地图约 100 KB/s）、op=5（每秒一次）。高德、苹果地图、百度地图都支持，不是只有苹果地图。

## 3. 解密：不是 AES，是 ChaCha20-Poly1305

本车 libairplay（HomeKit 配对）屏幕流的加密：**【MH2p 通用（同版本 libairplay）】**

- 配对会话：早期通过固定偏移 `*(session + 0x3E4)` 读取（由 `AirPlayReceiverSessionSetHomeKitSecurityContext` 写入）；**自 `v21.1` 起已消除硬编码偏移**，改为直接通过 PLT Hook 截获 `AirPlayReceiverSessionSetHomeKitSecurityContext(session, pairing)` 动态获取配对会话指针（并带 Thumb-2 指令自动探针兜底与安全熔断）。`session + 0x1F8` 是旧的 AES 密钥，没用。
- 密钥 = `PairingSessionDeriveKey(pairing, "DataStream-Salt<connectionID 十进制>", "DataStream-Output-Encryption-Key", 32)`，用的是车机自己的配对会话，不是破解。
- 每个 op=0 包：nonce = 8 字节小端计数器（从 0 开始每帧加 1），AAD = 整个 128 字节包头，正文 = 密文 + 16 字节 tag。
- op=1 是明文 avcC（SPS/PPS，NAL 长度 4 字节）。解出来是 H.264 High@3.2，1920x640，约 20 fps，关键帧很少（38 秒只有 2 个）。
- luka-dev（MHI2Q）代码用的是旧版 AES-CTR，在这台车上不适用。
- 实时解密用自己写的 C 实现，先和 pycryptodome 逐字节比对，录的样本 771/771 帧校验通过。

## 4. 解码显示

用 fifthBro 公开的 `cluster.c`（CC BY-NC-SA 4.0）做 H.264 解码 + 显示（[`src/cl_render`](https://github.com/a78c7/touareg-cn-carplay-mods/tree/main/src/cl_render)），改了几处：

- 花屏：`cb_alloc_picture` 总是选第一个空闲 surface，dpb=1 时新帧覆盖参考帧 → 改为轮转分配。
- 闪烁/不出图：默认的 NvMedia Mixer 在本车 `MixerRender` 直接返回错误 → 编译 `-DUSE_SCREEN_BLIT`（`screen_blit` 做 YUV→RGB）。
- 窗口编号可配置（环境变量 `CL_DISPID`），见第 6 节。
- 窗口状态显示 INVISIBLE，但内容照样被合成到仪表。

## 5. "手机一直不发画面"：权限坑

- 现象：只收到大量 op=1（每秒几百条），没有视频帧。
- 原因：调试用的触发文件是 root 建的，钩子在 dio_manager 里已降权为 uid 1037 删不掉，于是每帧都发一次 `forceKeyFrame`，手机不停重置编码器。`forceKeyFrame` 本身是有效的：发一次就来一个关键帧。
- 解决：命令文件改为**按修改时间触发、从不删除**。

## 6. 断开 CarPlay 后仪表卡在最后一帧（最难的一步）

- 一开始我们的窗口也叫 "33"。displaymanager 把 33 绑定到**最后创建**的窗口，原车导航的 33 被挤掉；我们退出后原车窗口不会重新绑定 → 仪表停在最后一帧，只有按 VIEW 才恢复。fifthBro 代码注释也提到这个问题，他的做法是断开后放 logo 动画一直占着 33。
- 只换成别的编号单独显示：仪表报"加载 CarPlay 失败"。用 `dmdt ts 4` 截图证明车机输出给仪表的画面是正常的，是原车/仪表判断"33 不在显示列表里"。
- **最终方案**：我们用编号 **58**（`DISPLAYABLE_GOOGLE_EARTH_KOMBI_MAP_VIEW`，国内用不到），仪表显示列表设为 `[58, 33]`——**列表第一个在最上层**，原车 33 一直垫在下面"在场"，仪表就不报错；断开时设回 `[33]`，原车地图直接露出来。**【编号途锐验证】**
- 原车在仪表切至导航地图视图时的流程（方向盘右侧左右翻页键进入「导航」菜单，按 `VIEW` 键切换全宽地图视图；反编译 lvdskombi `SwitchToPermanentMapSequenceLVDS` + `ChangeDataRateSequence`）：`showDisplayables(4, [33])` → 地图设可见 → `setUpdateRate(4, 10)`（不可见时为 1）。断开时我们照做一遍。
- 实现：`clusterd`（[`src/clusterd`](../src/clusterd)）看共享内存里有没有流：有流就启动 cl_render，并通过 Java 插件把仪表设为 `[58,33]`，断流 3 秒后停掉并恢复 `[33]`。早期版本每 3 秒重申一次列表；**自 `v21.1` 起 `Rebind.java` 已改为通过 `DSIProxy` 注册 `DSIDisplayManagementListener` 监听仪表屏 4 事件驱动守护**（平时 `[58,33]` 在位时 0 次多余 3 秒盲刷，原车切屏时 ≤100 ms 顶回；不可用固件自动降级 5 秒兜底）。Java 插件通过 OSGi 服务 **`de.vw.mib.display.DisplayManagementService`** 执行 `showDisplayables`/`setUpdateRate` 切屏（**注意**：勿在仪表屏 4 调用 `widgets.DisplayManager.getActiveDisplayables(4)`，在途锐上必抛 `NullPointerException`）。

## 7. 冷启动后要断开重连几次才投上仪表

- 现象：过一晚第一次开车，要断开重连 2～3 次仪表才出地图；接着用就正常。
- 原因在 Java 插件切仪表列表的线程：
  1. 线程启动时记下请求文件的修改时间当作"已处理"，然后先睡 40 秒。CarPlay 无线连接往往在开机 30～40 秒就完成，`clusterd` 在插件启动前写好的请求被当成旧请求跳过。
  2. QNX 文件修改时间精度是 1 秒，断开/重连在同一秒内写两次请求，后一次被漏掉。
- 修复：`clusterd` 每次请求末尾加 `;#<时间>-<计数>`（插件忽略 `#` 开头的段），插件改为比较文件**内容**，5 秒后就开始工作，服务没就绪时下一秒重试。实测：开机第 30 秒 CarPlay 连上，第 31 秒仪表出图。**【MH2p 通用】**

## 8. 夜间模式

- 车机切换日夜时调用 `AirPlayReceiverSessionSetNightMode`，它只对主屏生效。钩子同时给仪表屏发一条带 uuid 的 `setNightMode`；连接时按 `/info` 里的 nightMode 初始化。

## 9. 车标位置：safeArea / viewAreas

- 仪表地图是手机 App 自己画的，车机能影响的只有"安全区"：`/info` 里仪表屏的 `viewAreas` 数组（每项 = 整个可见区域 + 一个 `safeArea` 子矩形），运行中用 `updateViewArea {uuid, viewAreaIndex}` 切换（iPhone 直接执行，毫秒级生效）。**可见区域必须保持整屏**，只改 safeArea。
- 三个 App 对安全区的理解完全不同（截图测量）：
  - **苹果地图**：车标严格在安全区中心（导航和巡航都是），最好控制。
  - **高德巡航**：车标在安全区中心。**高德导航**：横向在安全区中心，纵向固定在整个画面约 85% 高度、不受安全区影响；并且会随**目的地方向**向左或向右偏约 213 像素（见 [R5 的实测记录](reference/R5-CarPlay与iAP2.md)）。
  - **百度导航**：车标在安全区中心右边约 165 像素；**百度巡航**：完全不理安全区。
- 坑：safeArea 设得太低太窄，苹果地图会把车标放到仪表底部的原车信息栏后面看不见。

## 10. 教训：安全区越界会让 iPhone 拒绝整个 CarPlay

- 有一组测试安全区 `y+h=966 > 960`，结果 CarPlay 会话在 `/info` 之后几十毫秒就被拆掉，中控 CarPlay 也连不上，手机连续失败几次后会停一阵不再自动重连。
- 修复：钩子生成 `/info` 时把每个安全区钳在画面内。**【MH2p 通用】**

## 11. 高屏裁切：让车标更低

- 高德导航时车标纵向只认画面高度，安全区压不下去。办法：`/info` 里告诉手机仪表是 **1920×960**（物理高度按比例放大到 146 mm，保持像素密度不变，地图比例尺不变），`cl_render` 只显示其中 640 行（`croptop=230` → 第 230～869 行）。手机照常把车放在 960 高画面的约 85% 处，落到仪表上就靠近底部。
- `cl_render` 改动：解码尺寸大于输出高度时，窗口按输出尺寸建，`screen_blit` 源矩形取 `(0, croptop, 1920, 639)` 一比一拷贝。
- `croptop` 改了只要重启 `cl_render`；`tall` 和安全区列表改了要重连 CarPlay（只在 `/info` 里发一次）。

## 12. 按 App 自动切换安全区

- App 名来自状态文件的 `source_name`（见 [02 篇](02-CarPlay导航上HUD.md) 第 9 节），只在开始导航时发一次，重连后是空的 → `clusterd` 记住最后一次见到的名字。
- `cl.conf` 规则：`rule=<App 名的一部分>,<1 导航中|0 未导航|*>,<安全区编号>`，从上往下第一条匹配生效；`turn=<App>,<左转用的编号>,<右转用的编号>` 在导航中按下一个动作的方向优先匹配。`clusterd` 每秒读一次状态，变化时下发切换命令。
- 早期尝试按下一个路口的转向补偿高德车标偏移。后来实测发现偏移随目的地方向变化，现改为从仪表画面识别车标并平移。

## 13. 对准仪表时钟：用照片定位

- 时钟、到达时间框、挡位等是**仪表自己画的**，`dmdt ts 4` 截不到。
- 办法：拍一张导航中的仪表正面照，量出照片里地图左右边缘和时钟中心，按比例换算到 1920 宽画面：本车时钟在 **x≈965**（不是画面中心 960）。纵向目标约第 556 行（底部信息栏上方一点）。**【途锐特有】**
- 教训：第一次用另一张照片估成 985，调了几轮结果互相矛盾；后来在**已知设置**下再拍一张、用车标反推才准。参照点一定要用同一张照片里的已知量标定。

## 14. 已知限制

- **高德客户端机型与系统门槛**：高德地图要求 **iPhone 12 及以上机型 + iOS 17.4 及以上系统**（并更新高德版本）才会向 CarPlay 第二屏输出视频流（`stream 111`）；旧机型或低版本 iOS 下仅中控第一屏（`stream 110`）正常，仪表不出图（苹果地图自 `iOS 15.4+` 起即支持第二屏，见 [#7](https://github.com/a78c7/touareg-cn-carplay-mods/issues/7)）。
- **第三方无线 CarPlay 转换盒（U2W）限制**：绝大多数外插有线转无线盒子未透传 `/info` 双屏声明与 `altScreen` 第二路视频流，插盒连接只能投中控第一屏、无法投仪表第二屏（见 [#11](https://github.com/a78c7/touareg-cn-carplay-mods/issues/11)）；直接使用原车有线或解锁后的车机原生无线 CarPlay 即可。
- 仪表画面内容由手机 App 决定。高德的"全览"按钮会把中控和仪表的全览状态对调（高德自身的问题）。
- 高德的 `suggestUI` 不给 url，仪表场景由 App 自绘；车机只能 `showUI` + `changeMapZoomLevel`（以屏幕中心缩放），不能"回到车位置"。
- 高德车标识别偶尔会失败，此时保持当前画面位置。百度巡航时车标位置不受控制。
- 车机重启后要等导航 App 重新开始一次导航、发出名字后才会按 App 切换位置。
- 中控 CarPlay 上苹果/百度导航时"我的位置"偏右，和改装无关（App 自身布局）。
- 仪表全宽地图页两侧的半透明方框/圆表盘需在 15 寸中控车机 **「设置 → 组合仪表」** 中隐藏，隐藏后地图即可全宽铺满（方向盘 `VIEW` 键用于切换仪表视图模式，无法直接隐藏全宽地图页两侧的半透明圆表盘）。

## 15. 为什么没做 CarPlay Ultra

纸面调研结论：完整 Ultra 在这台车上做不到。主题资产由苹果按车企 MFi 证书和资产 ID 下发、本地渲染器和资产格式不公开、uiSync / vehicleStateProtocol 等新协议本车 libairplay 不支持，而且途锐的表盘由仪表控制器自己画，车机只能往 33/58 号窗口送画面。能做的是"子集"：仪表地图 + 自己叠加的数据（见 [04 篇](04-仪表信息框.md)）。

## 16. v19.7 试验设置：扩大仪表地图视野

- 在 `cl.conf` 中取消 `wide=2688` 和 `view=85` 两行的注释。此设置默认关闭。手机按 2688 像素宽绘制仪表地图，显示时缩放到 85%，前方和两侧能多看到一截路，车标仍由显示程序平移到时钟下方。
- 【途锐实测】2023 款途锐（P2878）使用高德导航，有线和无线 CarPlay 均已验证。
- 刷机保留车机上已有的 `cl.conf`。已安装的车辆要启用这项设置，需在现有配置中手动加入这两行。

## 17. `cl_render` 启动命令、字库重生成与 GLES2 60fps 通道（v22 / v23.0）

- **默认经典模式（CarPlay H.264 地图 + 信息框/导航卡叠加）**：
  ```sh
  CL_DISPID=58 cl_render capture=h264 xres=1920 yres=639 mode=stretch
  ```
- **`v23.0` / `v23.7` 正式单画布 60fps OpenGL ES 2.0 + QuickJS 皮肤引擎（`src/cl_render/v23_gles.c`，启用 `v23_mode` 标记后自动接管）**：
  - 仍复用窗口 `58`（`[58, 33]`），NVDEC 硬解 CarPlay 实时地图流经 `screen_blit` 写入 5 槽纯 `SCREEN_USAGE_OPENGL_ES2 (0x20)` 离屏表面，默认通过 `EGL_KHR_image_pixmap` 原生硬件零拷贝绑定 GLES2 纹理（CPU 占用仅 `~5%`、`sloginfo` 驱动错误 `0` 条；建 `v23_no_zerocopy` 可切换至 `glTexSubImage2D` 路径），上层矢量仪表、指针、导航卡与文字在 Tegra K1 GPU 上以实车满帧 **60 fps** 合成；复用车机原厂 TTF 字体（`ZYHei_GB18030_c.ttf` + `VWTextCarUI-Bold.ttf`）动态光栅化图集，受 QuickJS 沙盒 + 三层自动保险丝保护；坐标规范见 [`docs/reference/CLUSTER_LAYOUT_SPEC.md`](reference/CLUSTER_LAYOUT_SPEC.md)。
  - **`v23.7` 指令级根治行车 0.1s 大面积红绿宏块花屏、驻车 0.1s 快闪与 60fps 零拷贝满血恢复**：
    1. **修正 `_NVDSequenceInfo` 偏移与 12 槽硬解池（根治多参考帧越界大面积花屏）**：反汇编原厂 `gal`（`0x107db0`）与 `libairplay.so`（`0xbac1e`–`0xbacee`）证实，`si[4]`（`+0x10`）才是 `nDecodeBuffers`（iPhone 高德流为 `5`），而 `si[5]`（`+0x14`）是 `bProgSeq (= 1)`；此前误读 `si[5]` 导致 `NvMediaVideoDecoderCreateEx` 传入 `maxReferences = 1`，当 iPhone High Profile（稳态持有 4 参考帧）在平移/缩放时引用 `ref_idx_l0 >= 1` 即触发硬件参考槽/colMV 越界单帧花屏。`v23.7` 按 `si[4]` 分配 `max_refs >= 8`、补传 `DecoderSetAttr(dec, 1, &prog_seq)`、将 YV12 `BUFFER_SIZE` 修正为 `{W, align16(H)}`（消除 `libqnx-nvutil.so.1` 二次 `×1.5` 显存膨胀）并将硬解池扩至 `12` 槽，同时在 `cb_display_picture` 显式执行 `SurfaceWait` + `SurfaceLock/Unlock` 内存控制器栅栏（弥补 `screen-nvidia.so` `nv_blit` 仅识别 VIC 栅栏魔数 `0x6789abcd` 而对 NVDEC 栅栏失明的盲区）；
    2. **解除 `rate10` 10Hz 合成枷锁 + 开启 `NVWSI_ENABLE_BUFFER_SYNC_OPTS=1`（根治精确 0.1s 快闪/露底）**：反汇编 `displaymanager`（`0x5f2e4`–`0x5f740`）与 `libnvwsi.so`（`0x4630`）证实，窗口 `58` 由 `CGLRenderer` 包装为 `EGLPixmapSurface` 与底层 `33` 软件合成；此前 `clusterd` 发送 `hold58,33;rate10;st` 将 Display 4 合成器锁在 `10 Hz (100 ms = 0.1 s)`，且 `libnvwsi` 默认关闭缓冲区同步（乱序回绕 + `flags=0`），在中控主屏 `dio_manager` 并发提交触发 `/sbin/screen` 全设备锁 `WFD_COMMIT_ENTIRE_DEVICE` 时易跳过顶层 `58` 露底 `1` 个合成周期（恰为 `0.1 秒`）。`v23.7` 将投屏期提升为 `hold58,33;rate60;st`（断开仍恢复 `rate10`），并在进程启动最早期注入 `NVWSI_ENABLE_BUFFER_SYNC_OPTS=1` 开启原生 FIFO 保序回收，经典模式 `cl_pick_render_buf` 亦同步升级为 8 槽 FIFO 轮转；
    3. **纯 `SCREEN_USAGE_OPENGL_ES2` 5 槽两级退役零拷贝 + `160×64` 伴生像素黑匣子**：反汇编 `libqnx-nvutil.so.1`（`0x0c1c: tst r2, #0x0E`）与 `libWFDnvidia.so`（`0xb590`）证实，只要主离屏地图 pixmap 仅设纯 `SCREEN_USAGE_OPENGL_ES2 (0x20)` 而不混入 `READ/WRITE/NATIVE (0x0E)`（避免 Uncached 内存导致 `glTexSubImage2D` 吃满单核掉帧），即可实现零驱动报错、`~5%` CPU、满帧 `60 fps` 硬件零拷贝，并采用 `free / ready / front / retired1 / retired2` 5 槽两级退役（`swaps >= 2 && >= 30 ms`）；同时伴生 `160×64`（`40 KB`）纯 Pitch-Linear 微型画板共用单次 `cl_flush_blits_idle()` 完成自动昼夜滞回测光与三帧脉冲 `[prev, mid, next]` 像素黑匣子（自动捕获 `/tmp/glitch_0..2.ppm`）；
    4. **`cl_probe.so` 原厂 NEON AEAD 128B 包头验签 + 12B 帧尾双哨兵零扣帧 + 单原子字 SHM 游标**：动态接入 `libairplay.so` 导出的 `chacha20_poly1305_decrypt_all_64x64` 完整校验 128B 包头 AAD 与 16B Poly1305 Tag、补齐 `p == n` 尾字节检查，每帧末尾追加原厂 12B 双哨兵 `00 00 00 01 09 e0 00 00 00 01 12 ff` 配合 `ParserSetAttr(parser, 4, 1, &zero_disp_delay)` + `parse_data[3] = 1` 彻底消除驻车 1 帧扣留延迟，SHM 环统一由单字 `total_bytes & (RING_SIZE - 1)` 派生偏移，稳态行车解耦 `6 MB` GOP 水位停止每 `30s` 强刷大 IDR。
  - **多固件 `DSIDisplayManagementListener` 前缀在位守卫（`Rebind.java`）**：在 `P2869` 等固件上，底层原车地图 `33` 不可见时 `showDisplayablesResult(4, ...)` 仅回报可见前缀 `[58]`；`Rebind.isActivePrefix()` 将非空前缀匹配视为顶层 `58` 在位，消除 `[58] != [58, 33]` 引起的 `2 Hz` 周期重刷闪屏（[#14](https://github.com/a78c7/touareg-cn-carplay-mods/issues/14)）。
- **独立 60fps OpenGL ES 2.0 纯 C 通道（`v22.0` 新增，`gles60.c`，由 `8080` 控制台 `gles60_mode` 切换）**：
  ```sh
  CL_DISPID=58 cl_render capture=gles60 xres=1920 yres=639
  ```
  复用窗口 `58`（仍以 `[58, 33]` 覆盖在原车地图上方），通过 `eglGetProcAddress` 动态解析 `gl*` 符号（不直接链接 `-lGLESv2`），以 `eglSwapInterval(dpy, 1)` 锁死硬件 60fps VSync，并叠加 `dash.c` 预渲染的 `g_dash_pxbuf[0..1]` 文本与刻度纹理。
- **预渲染字库与跨编译适配**：`src/cl_render/dash_font.h` 基于 Noto Sans CJK SC（SIL OFL 1.1）预生成，重新生成命令为 `python3 src/cl_render/gen_dash_font.py > src/cl_render/dash_font.h`；`glchar.h` / `shim.c` / `src/common/aeabi_shim.h` 用于适配 Clang + QNX 6.6 libc 交叉编译。版权署名与 CC BY-NC-SA 4.0 许可声明见 [`LICENSES/THIRD_PARTY_NOTICES.md`](../LICENSES/THIRD_PARTY_NOTICES.md)。

## 18. 排坑实录：彻底根治“精确 0.1 秒”大面积花屏与驻车快闪（`v23.4` → `v23.7`）

这一轮排障横跨经典模式与 `v23` 60fps 模式，也是整个仪表投屏链路最隐蔽的底层坑，记录完整排错路径供其他 MH2p 车型避坑：**【MH2p / Tegra K1 通用】**

1. **现象拆分（两种不同毛病被拉成了同一种 0.1 秒体感）**：
   - **子问题 A（行车大面积红/绿/宏块花屏）**：在经典模式、`v23.5`、`v23.6` 均偶发出现，高德白天宽屏高码率（`2688×960`、`3–8 Mbps`）平移缩放时易发，每次持续约 `0.1 s` 后自动恢复；
   - **子问题 B（原地驻车 4 fps 也出现的快闪/白横条）**：连车停在原地不动也会每逢整分钟偶尔闪 `0.1 s`；
   - **为什么每次都刚好是 `0.1 秒`**：反汇编 `displaymanager`（`0x5f2e4`–`0x5f740`）证实，窗口 `58` 与 `33` 并非硬件直通叠加层，而是由 `CGLRenderer` 包装为 `EGLPixmapSurface` 按 `[33 → 58]` 顺序在 GLES2 中软件合成；此前 `clusterd` 下发 `hold58,33;rate10;st` 将仪表屏 4 合成器锁死在 **10 Hz（每帧恰好 `100 ms = 0.1 s`）**，导致 60fps 画面 83% 被丢弃，任何单帧异常或跳过绘制都在物理屏上固定驻留整整 `0.1 秒`。
2. **走过的弯路与逐项排雷**：
   - **`v23.4` 解决跨线程 `screen_context_t` 碰撞**：早先 GL 线程与解码线程共用 `g_dec.scr_ctx`，实测 7 分钟内发生数千次命令环并发重入；拆成独立 `own_ctx` + `4` 缓冲窗口后碰撞归零，但大面积花屏与整分快闪依然残留。
   - **一票否决 Wi-Fi 扫描与 30s IDR 假说**：将驻车快闪精确到毫秒对齐系统 `sloginfo` 与 `cl_probe.log`，确认前一次 `forceKeyFrame` 远在 46 秒前、`bcm0` 扫描发生在闪屏之后；唯一毫秒重合的硬件事件是**沉睡整整 60 秒的中控主屏 `dio_manager` 因 iPhone 顶栏时钟整分跳变突然唤醒硬解**。
   - **`v23.6` 的副作用教训（为何 `glTexSubImage2D` 掉帧）**：`v23.5` 曾因同时给离屏 pixmap 挂 `READ|WRITE|NATIVE` 与 `OPENGL_ES2` 触发驱动 `Sev 2` 报错；`v23.6` 去掉 `OPENGL_ES2` 改走纯 Pitch-Linear + `glTexSubImage2D` 后驱动报错虽归零，但实测帧率掉至 `13–48 fps`、单核 CPU 飙升至 ~20%。反汇编 `/lib/libWFDnvidia.so` 证实：带 CPU 读写属性的 `nvmap` 显存默认 `Coherency=0`（Uncached），ARMv7 CPU 读取 `4.91 MB` 做软件贴图耗时高达 `25–45 ms`/帧；反汇编 `/lib/libqnx-nvutil.so.1`（`0x0c1c: tst r2, #0x0E`）后发现，只要主离屏 pixmap **仅设纯 `SCREEN_USAGE_OPENGL_ES2 (0x20)`（完全去掉 `READ|WRITE|NATIVE`）**，就能 0 报错跑满 60fps 硬件零拷贝，CPU 回到 ~5%。
3. **最终指令级定位与 `v23.7` 一揽子根治**：
   - **子问题 A 根因**：反汇编原厂 `gal`（`0x107db0`、`0x108e8c`）与 `libairplay.so`（`0xbac1e`）发现 `_NVDSequenceInfo` 中 `si[4]` 才是 `nDecodeBuffers`（iPhone 流为 `5`），`si[5]` 是逐行扫描标志 `bProgSeq (= 1)`；此前 `cluster.c` 误读 `si[5]` 导致 `NvMediaVideoDecoderCreateEx` 永远传入 `maxReferences = 1`，遇到 High Profile 多参考帧（`ref_idx_l0 >= 1`）即参考槽/colMV 越界写花单帧，下一帧切回 `ref_idx=0` 自愈。同时 `screen-nvidia.so` 的 `nv_blit` 仅识别 VIC 栅栏魔数 `0x6789abcd` 而对 NVDEC 完成栅栏失明 → 改为按 `si[4]` 设 `max_refs >= 8`、12 槽 YV12 `{W, align16(H)}` 表面池 + `SurfaceWait` + `SurfaceLock/Unlock` 内存控制器栅栏。
   - **子问题 B 根因**：中控主屏唤醒提交时触发 `/sbin/screen`（`0x0806e4e2`）升级全设备锁 `WFD_COMMIT_ENTIRE_DEVICE`，且 `libnvwsi.so` 默认关闭 FIFO 缓冲区同步（`NVWSI_ENABLE_BUFFER_SYNC_OPTS=0`、`flags=0`），锁竞争时 `displaymanager` `eglBindTexImage` 瞬态失败会跳过顶层 `58` 露底 `33` 整整一个合成周期 → 投屏期提升至 **`rate60`**（断开恢复 `rate10`，保留 `[58, 33]` 不触发仪表“加载失败”）并注入 **`NVWSI_ENABLE_BUFFER_SYNC_OPTS=1`**。
   - **链路与黑匣子收口**：`cl_probe.so` 动态接入 `libairplay.so` 原厂 `chacha20_poly1305_decrypt_all_64x64` 做 128B 包头 AEAD 验签 + 追加原厂 12B 帧尾双哨兵消除扣帧延迟 + 单原子字 SHM 游标 + 停止每 30s 强刷 IDR；`v23_gles.c` 伴生 `160×64`（`40 KB`）纯 Pitch-Linear 小画板共用同一次 `cl_flush_blits_idle()` 完成自动昼夜测光与三帧脉冲异常抓图（`/tmp/glitch_0..2.ppm`），便于后续任何固件零门槛视觉定界。
