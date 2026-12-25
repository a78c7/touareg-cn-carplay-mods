# 03 CarPlay 地图上仪表

[← 目录](README.md)

目标：手机导航 App 的地图画面显示在仪表中间（原车导航地图的位置），断开 CarPlay 自动回到原车地图。对应 U 盘包里的 `VW_HUD_3_CarPlayCluster`。

整体链路：

```
iPhone ──第二路视频 stream 111（加密 H.264）──▶ cl_probe.so（钩在 dio_manager 里：声明仪表屏、收流、解密）
        ──共享内存 /dev/shmem/cluster_h264_shm──▶ cl_render（NvMedia 硬解，经典 screen_blit 或 30fps GLES2/QuickJS 单画布画到窗口 58）
        ──displaymanager──▶ 仪表（display 4，列表 [58, 33]）
clusterd：有流就拉起 cl_render、通知 Java 插件切仪表列表，同时经 lo0 UDP (127.0.0.1:47201) 接收遥测/媒体写入无锁 Seqlock SHM (/dev/shmem/touareg_dash_shm)；断流就停掉并恢复 [33]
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
- 闪烁/不出图：默认的 NvMedia Mixer 在本车 `MixerRender` 直接返回错误 → 现行代码已无条件内置 `screen_blit` 做 YUV→RGB 转换（早期曾用 `-DUSE_SCREEN_BLIT` 宏切换，`v25.0` 已彻底移除该死宏）。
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
- 仪表全宽地图页两侧的半透明方框/圆表盘需在 15 寸中控车机 **「数字驾驶舱」**（部分固件路径为 **「设置 → 组合仪表」**）中将组合仪表两侧信息设为 **「空」**（隐藏后地图即可全宽铺满，自定义左右信息框也不会被原厂表盘遮挡；方向盘 `VIEW` 键用于切换仪表视图模式，无法直接隐藏全宽地图页两侧的半透明圆表盘）。

## 15. 为什么没做 CarPlay Ultra

纸面调研结论：完整 Ultra 在这台车上做不到。主题资产由苹果按车企 MFi 证书和资产 ID 下发、本地渲染器和资产格式不公开、uiSync / vehicleStateProtocol 等新协议本车 libairplay 不支持，而且途锐的表盘由仪表控制器自己画，车机只能往 33/58 号窗口送画面。能做的是"子集"：仪表地图 + 自己叠加的数据（见 [04 篇](04-仪表信息框.md)）。

## 16. v19.7 试验设置：扩大仪表地图视野

- 在 `cl.conf` 中取消 `wide=2688` 和 `view=85` 两行的注释。此设置默认关闭。手机按 2688 像素宽绘制仪表地图，显示时缩放到 85%，前方和两侧能多看到一截路，车标仍由显示程序平移到时钟下方。
- 【途锐实测】2023 款途锐（P2878）使用高德导航，有线和无线 CarPlay 均已验证。
- 刷机保留车机上已有的 `cl.conf`。已安装的车辆要启用这项设置，需在现有配置中手动加入这两行。

## 17. `cl_render` 启动命令、字库重生成与 GLES2 30fps 皮肤通道（v23 → v25.0）

- **默认经典模式（CarPlay H.264 地图 + 信息框/导航卡叠加）**：
  ```sh
  CL_DISPID=58 cl_render capture=h264 xres=1920 yres=639 mode=stretch
  ```
- **`v23` / `v25.0` 正式单画布 30fps OpenGL ES 2.0 + QuickJS 皮肤引擎（`src/cl_render/v23_gles.c`，启用 `v23_mode` 标记后自动接管）**：
  - 仍复用窗口 `58`（`[58, 33]`），NVDEC 硬解 CarPlay 实时地图流经 `screen_blit` 写入单一 nvmap 离屏暂存 pixmap（优先 VIC 16-bit `RGB565`，硬件自检失败自动回退 `RGBX8888`）→ 解码线程预拷贝进 **3 槽无锁 cached CPU 缓冲（`cpu_buf[3]`）** → GL 线程通过 `glTexSubImage2D` 稳定上传至 **3 槽私有 GLES2 纹理池（`map_tex_fb[3]`）**；左右信息框 `dash_tex[2][3]` 与导航卡 `nav_tex[3]` 同样采用 3 槽乒乓并按需惰性上传（实车稳锁 **30 fps** + `rate30` 匹配 Tegra WFD 节拍，告别虚标 60fps 与硬件零拷贝随机黑闪）；
  - 未装自定义皮肤时直接走纯 C 经典绘制分支 `v23_render_classic_c()`（免建常驻 QuickJS 沙箱）；装有自定义皮肤（含 `v25.0` 官方可选装的 **Ultra 双主题大字皮肤 `ultra_dual_theme.js`** 与 **黑胶唱片音乐皮肤 `vinyl_music_theme.js`**）时通过 **QuickJS 持久化 `bus` 主对象 + 6 个子对象 + 预缓存 JSAtom** 消除稳态每帧 130+ 次堆分配，遥测与媒体直读无锁 Seqlock 共享内存 `/dev/shmem/touareg_dash_shm`，复用车机原厂 TTF 字体（`ZYHei_GB18030_c.ttf` + `VWTextCarUI-Bold.ttf`）动态光栅化图集，全程受 QuickJS 沙盒 + 三层自动保险丝保护；坐标规范见 [`docs/reference/CLUSTER_LAYOUT_SPEC.md`](reference/CLUSTER_LAYOUT_SPEC.md)。
  - **已证伪并彻底切除的历史方案（防踩旧坑，严禁重新启用）**：经 `v24.0`–`v24.1` 9 轮实车 A/B 测试证实，`EGL_KHR_image_pixmap` 5 槽硬件零拷贝、`rate60` 与 `NVWSI_ENABLE_BUFFER_SYNC_OPTS=1` 会引发间歇性单帧整屏黑闪；`v25.0` 已彻底删除 `EGLImage` 零拷贝、动态 ROI 状态机、`gles60.c` / `gles60_mode` 试验通道、早期 2 秒开机动画 `canim`（`boot_canim_data.h` 已于 `v23.0` 移除）以及 `cl_probe.c` 中 8 MB `g_gop` 死缓冲，不再建议在 MH2p Tegra K1 上启用上述路径。
  - **多固件 `DSIDisplayManagementListener` 前缀在位守卫（`Rebind.java`）**：在 `P2869` 等固件上，底层原车地图 `33` 不可见时 `showDisplayablesResult(4, ...)` 仅回报可见前缀 `[58]`；`Rebind.isActivePrefix()` 将非空前缀匹配视为顶层 `58` 在位，消除 `[58] != [58, 33]` 引起的 `2 Hz` 周期重刷闪屏（[#14](https://github.com/a78c7/touareg-cn-carplay-mods/issues/14)）。
- **预渲染字库与跨编译适配**：`src/cl_render/dash_font.h` 基于 Noto Sans CJK SC（SIL OFL 1.1）预生成，重新生成命令为 `python3 src/cl_render/gen_dash_font.py > src/cl_render/dash_font.h`；`glchar.h` / `shim.c` / `src/common/aeabi_shim.h` 用于适配 Clang + QNX 6.6 libc 交叉编译。版权署名与 CC BY-NC-SA 4.0 许可声明见 [`docs/licenses/THIRD_PARTY_NOTICES.md`](licenses/THIRD_PARTY_NOTICES.md)。

## 18. 排坑实录：根治 0.1 秒大面积花屏、黑闪与高德白闪（`v23.4` → `v25.0`）

这一轮排障横跨经典模式与 `v23` 引擎，记录完整排错路径与最终实车定案，供其他 MH2p 车型避坑：**【MH2p / Tegra K1 通用】**

1. **大面积红/绿宏块花屏的真正根因（`_NVDSequenceInfo` 偏移误读）**：
   - 反汇编原厂 `gal`（`0x107db0`、`0x108e8c`）与 `libairplay.so`（`0xbac1e`）证实，`si[4]`（`+0x10`）才是 `nDecodeBuffers`（iPhone 高德流为 `5`），`si[5]`（`+0x14`）是 `bProgSeq (= 1)`。此前误读 `si[5]` 导致 `NvMediaVideoDecoderCreateEx` 仅分配 `maxReferences = 1`，遇到 High Profile 多参考帧即越界花屏。
   - **最终定案**：按 `si[4]` 分配 `max_refs >= 8`、12 槽 YV12 `{W, align16(H)}` 表面池，并在 `cb_display_picture` 显式执行 `SurfaceWait` + `SurfaceLock/Unlock` 内存控制器栅栏（弥补 `screen-nvidia.so` 对 NVDEC 栅栏失明）；同时在 `cl_probe.so` 接入原厂 `chacha20_poly1305_decrypt_all_64x64` 128B 包头 AEAD 验签 + 12B 帧尾双哨兵消除扣帧延迟。
2. **整屏单帧黑闪的排雷与最终定案（为何放弃 60fps 零拷贝）**：
   - `v23.4` 先把 GL 线程与解码线程拆成独立 `own_ctx` 消除了跨线程 `screen_context_t` 碰撞；`v23.7` 一度尝试 `EGL_KHR_image_pixmap` 5 槽纯 `OPENGL_ES2` 零拷贝 + `rate60` + `NVWSI_ENABLE_BUFFER_SYNC_OPTS=1`。
   - 经 `v24.0`–`v24.1` 9 轮长途实车 A/B 实测，确认 **`EGL_KHR_image_pixmap` 跨进程零拷贝纹理、`rate60` 与 `NVWSI=1` 正是偶发单帧黑闪的唯一诱因**。`v25.0` 最终收敛为：**合成器 `rate30`（可经 8080 `v23_rate10` 开关做对照）、`NVWSI=0`、单离屏暂存 pixmap + 3 槽 cached CPU 缓冲（`cpu_buf[3]`）+ 3 槽私有 GLES2 纹理池（`map_tex_fb[3]`）+ `glTexSubImage2D` 30fps 稳态上传**，彻底实现 0 黑闪。
3. **高德白天浅色城区/留湖泊白闪穿透根治（`v25.0`）**：
   - 针对 iPhone 高德白天重绘偶发瞬态全白/留蓝湖半清空空帧，`v23_white_streak.h` 引入同坐标逐像素底图纯白蒸发判据 `v23_detect_white_evap()`（保留 650 ms 超时放行护栏），并补齐 `dash_tex[2][3]` / `nav_tex[3]` 3 槽乒乓纹理池与退出防抖，彻底消除闪框与闪白。

## 19. 区分小图失效、主图异常与显示提交失败

第 18 节记录的是当时的修复判断。后续仍有短暂亮闪反馈，尚不能将所有亮闪归到某一个原因。

- 主图复制与同步均成功、仅探针复制报错时，在已确认尺寸和格式的线性主图上按写入矩形取样。沿用原有亮度、日夜和白帧判断。无法确认边界时跳过本帧检测，不读取旧小图。经典直贴路径没有可复核的干净主图。渲染器返回成功也不能证明物理仪表已经显示。
- 现有诊断包的 `v23_diag.log` 启动行中，`probe=1` 表示小图可用，`sample_ok=1` 表示主图元数据符合补采条件。检查 `cl_render_dbg` 的 `DISPLAY_EVT enabled=1` 和下列事件。仅新增数字和固定事件名，不附带图像或导航内容。
- 方括号为单调毫秒，`wall_ms` 与 Java 日志使用同一系统墙钟，授时跳变前后分段比较。`pid` 区分进程，`n` 为本进程同类事件累计次数，`rc/err` 为返回值和错误码。按进程及时间关联，不能只看帧号。
- 解码事件的 `frame` 为显示回调计数，`slot` 为解码槽，`seq` 为通过时的目标地图序号或拦截时已发布的地图序号。EGL 事件的 `frame` 是提交尝试次数，`seq` 是本次所持地图序号，`slot` 为纹理槽。独立叠层与直贴没有地图序号。

| 事件 | 意义 |
|---|---|
| sample_pass / sample_hold | 仅探针复制失败，从主图补采后放行或拦截 |
| no_sample | 探针复制失败且主图不满足安全采样条件，未更新检测历史 |
| classic / probe_only | 直贴或合并帧的探针不可用，本次跳过检测 |
| blit / sync | 主图提交失败或整批同步失败，未送入绘制队列 |
| egl / overlay / post | 主窗口、独立叠层或直贴提交失败 |

事件队列 16 项，后台异步写入。每类前两条后至少间隔 10 秒，每进程每类最多 24 条。锁忙、队列满、进程退出或日志截取都可能丢记录。未出现事件不能排除驱动静默失败、图层切换或其他原因。

宿主回归运行 `python3 tools/tests/test_probe_pipeline.py` 和 `sh tools/tests/run_c_tests.sh`。前者可追加本地 P6 异常样本路径，首两格须为正常与异常的 160×64 小图。测试使用模拟的 QNX 驱动，私有样本不进仓库。
