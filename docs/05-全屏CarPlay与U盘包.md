# 05 全屏 CarPlay 与 U 盘包

[← 目录](README.md)

<div align="center">
  <img src="img/carplay_viewport.svg" alt="15 寸 Discover Premium (1920×1020) CarPlay 视口扩展几何示意：1152×592 扩至 1673×748" width="96%">
</div>

## 1. 全屏 CarPlay 改了什么

- 原厂 CarPlay 画面是带黑边的小窗。要改两处：
  - `skin3/info.txt` 里的 CarPlay 画面尺寸：1152×592 → 1673×748（注意这个文件是 CRLF 换行，用 sed 时不能用 `$` 锚定；此处修改的是大众 HMI 皮肤视图容器视口尺寸，区别于 [R4](reference/R4-显示系统.md) 第 1 节记录的 AirPlay 协议协商主屏视频流尺寸 `1540×720`）。
  - 国行皮肤 `skin3/viewhandler.zip`（1246 个编译后的界面 jxe）里在 `P2878` 上仅修改 `Am.jxe`、`Cm_0409.jxe` 两个文件（大小不变，各 19 字节、共 38 字节）。几何数值参考了 [davecozens/touareg-carplay](https://github.com/davecozens/touareg-carplay)（英国右舵途锐）。
- 自 `v23.4` 起，`vhpatch` 支持**双模式就地适配**：`P2878` 继续走精确 CRC-32 补丁表（零改动）；`P2838`/`P2853`/`P2869`/`P2876`/`P2661`/`P2497`/`P9832` 等其余国行 15 寸 `P` 版自动启用严格 J9 字节码指纹定位引擎，无需手工重算偏移；非 15 寸屏或遇到任何歧义仍安全退出不改文件。**【途锐特有】**

## 2. 不分发大众文件：在车上就地打补丁

- 第一版直接分发一份改好的 `viewhandler.zip`（14.6 MB，里面是大众编译后的界面程序），后来又附带一份原厂文件用于卸载。这等于在网上传播大众的程序，不妥，于是改成在车上就地修改。
- 对比原厂和改装版，`mkpatch.py` 把 `P2878` 差异写成补丁表（条目名、大小、改前/改后 CRC-32、"偏移 原值 新值"），**只有这些数字进仓库**。
- `vhpatch`（C，zlib 静态编进去，只依赖 libc，统一多 Profile 源码 [`src/vhpatch/vhpatch.c`](https://github.com/a78c7/touareg-cn-carplay-mods/tree/main/src/vhpatch)——自 `v25.0` 起已合并 CarPlay 与 CarLife 两个独立 Profile，`--profile=carplay` 改 `Am.jxe`/`Cm_0409.jxe` 共 38 字节，`--profile=carlife` 改 `Cm_429C.jxe` 共 19 字节，亦可按 `argv[0]` 自动切换，不再维护两套重复补丁器源码）：
  - **精确模式（`P2878`）**：读车上的 zip，按中央目录核对两个条目的大小和 CRC，判断"原厂 / 已改 / 未知"；解压逐字节核对原值、改完核对新 CRC、重新压缩，其余条目原样拷贝。
  - **跨版本指纹模式（其他国行 15 寸 `P` 版）**：当精确表不命中时，全包扫描 `.jxe` 自动定位 CarPlay / Android Auto 的 `1152×592` / `1224×656` 矩形与边框透明度字节码模式（抗偏移漂移、常量池重排、文件改名及图库 ID 变动），写前独立重扫结果 zip 双重自检；遇任何歧义、半改或非 15 寸屏均直接返回 `unknown` 不动文件；同时提供 `vhpatch probe` 只读诊断日志。
- 安装流程：先把车上原文件按当前固件版本号分存到 U 盘（`backup/viewhandler_${RELEASE_VERSION}.zip` 与 `info_${RELEASE_VERSION}.txt`，防止同一根 U 盘刷多台不同固件车辆时串车还原），改好的文件先写在 U 盘上自检，再拷到车机同分区 `viewhandler.zip.new` 复核补丁有效后才原子 `mv -f` 替换原厂包，失败不破坏原文件且可随时按本版本备份恢复。
- 坑：U 盘可能是 noexec 挂载，程序要先复制到 `/tmp` 再运行。
- 卸载：优先用 U 盘里匹配当前 `RELEASE_VERSION` 的备份（兼容旧版 `P2878` 备份），没有就在车上按精确表或字节码指纹原地还原，所以换了 U 盘也能安全卸载。

## 3. 其它改动都能原地还原

- `smartphone_integrator.json`：去掉我们加的 LD_PRELOAD。
- `bundles.properties`：自 `v25.0` 起弹窗过滤已整合进 97 号插件（`VWClusterNav`，安装时自动安全退役自有 98 号槽位且绝不触碰 99 号及第三方槽位）；仅在未装 97 号插件（纯弹窗过滤独立装机）或兼容旧版 `v24.x` 车机时按需使用 98 号共享弹窗过滤插件（`VWPopupFilter`）；可选装的 Siri / Apple「家庭」控车插件 `VWVoiceClimate.jar` 独占 99 号槽位，与 97/98 双向正交隔离（见 [09 篇](09-Siri与家庭控车.md)）。
- 无线 CarPlay / Android Auto 的功能授权由 LawPaul 的模块写入，车上有它自己的 `granted.fecs.bak`。

## 4. ModKit 的机制（写模块前要知道）

- U 盘 `Mods/` 下每个模块，刷机时都会跑它的 `Update` 脚本。
- 已装模块的 `Persist` 部分会存到车机 `/mnt/ota/modkit/Mods/`，**每次开机都跑**，与 U 盘无关——开机自启的东西放这里。
- U 盘一直插在车上会每次进入刷机。想只收日志不刷机，可以把 `Data`、`Meta` 改名（如 `_Data`、`_Meta`）。
- Mac 复制到 U 盘会产生 `._*`、`.DS_Store`，车机刷机会被它们卡住，要删掉。

## 5. 「改装设置」程序

- 改配置文件、删文件夹对多数人太麻烦，于是在 U 盘根目录放一个小程序（Go 写的，Windows / Mac 通用版，[`tools/configurator`](https://github.com/a78c7/touareg-cn-carplay-mods/tree/main/tools/configurator)）：双击后在本机 127.0.0.1 起一个只有本次有效口令的网页，提供「驾驶推荐全套」与「满血全功能」（含 99 槽 Siri 控车与 Ultra 皮肤）两档快捷预设，支持逐项选功能（安装 / 卸载 / 不处理）、实时联动 12 寸模拟屏配置 52 项遥测与原车便利增强（自动关启停 / 低速转向 360，默认关闭）；保存时把不刷的模块移出 `Mods`（ModKit 只跑 `Mods/*`）、给卸载的模块放 `uninstall.txt`、改写 `dash.conf`（保留注释），并清掉 Mac 的隐藏文件。
- 依赖在程序里强制：装仪表地图或短按 Siri 必须同时装 HUD（插件版本要配套）；卸载 HUD 会同步卸载仪表地图与短按 Siri。
- 为什么不用纯网页：网页改不了 U 盘上的文件夹（只有 Chrome/Edge 的文件系统接口能做，而且对 U 盘根目录有限制），Safari 用户更做不到；本地程序 + 浏览器界面两个系统都能用，代价是第一次打开有系统安全提示。

## 6. 国行固件演进（`P9832`～`P2878`）、跨版本兼容边界与非官方包风险

社区反馈中常见一个误区：部分老固件车主看到全屏模块标注 `P2878`，误以为整套开源包必须先升级 `P2878` 才能用，进而去闲鱼或网盘找来路不明的 `2878` 系统包自行刷机。结合实车日志（[#7](https://github.com/a78c7/touareg-cn-carplay-mods/issues/7)、[#10](https://github.com/a78c7/touareg-cn-carplay-mods/issues/10)、[#11](https://github.com/a78c7/touareg-cn-carplay-mods/issues/11)、[#14](https://github.com/a78c7/touareg-cn-carplay-mods/issues/14)、[Discussion #35](https://github.com/a78c7/touareg-cn-carplay-mods/discussions/35)）记录底层事实如下：**【途锐实测】**

1. **固件演进线与硬件代号隔离**：
   - 2019–2023 款中规改款前 15 英寸 Discover Premium（Alpine MH2p）已知演进线为 `P9832` / `P2497` → `P2661` → `P2838` → `P2853` → `P2869` / `P2876` → **`MH2p_CN_VWG36_P2878`**（2025 款起中规换代为 15.05 寸 Asterix，MH2p 分支已封版）。
   - 2019 及 2021–2022 款低配 **9.2 英寸领航（特别）版**（Discover Pro + 机械指针表盘、无 HUD）固件代号为 **`VWG33`**（物理屏 `1280×640`，无 `1152×592` 小窗特征），与 15 寸 **`VWG36`** 天然隔离；各途锐专属模块安装脚本首行校验 `VWG36`，插在 9.2 寸小屏车上第一秒即安全退出。
2. **`P2878` 相对早期国行版本的实测底层差异**：
   - **CarPlay 第二屏（仪表流）兼容性提升**：早期 `P9832` 原厂协议栈下，百度地图无法向仪表输出第二屏视频流（苹果地图、高德地图正常）；同一台车升级至 `P2878` 后百度地图即可正常投上仪表（见 [#7](https://github.com/a78c7/touareg-cn-carplay-mods/issues/7)）。而在 **`MH2p_CN_VWG36_P2661`** 上已实车验证无需升 `P2878` 即可直接跑通 12 寸仪表 + 百度地图第二屏 + HUD + 5 车道线指引（见 [Discussion #35](https://github.com/a78c7/touareg-cn-carplay-mods/discussions/35)）。
   - **新增 5GHz 无线国家码校验**：`P2878` 启用了更严格的 5GHz 信道区域检查，早期版本跨代升上 `P2878` 后常出现“有线 CarPlay 正常、无线 CarPlay 搜不到或连不上”，勾选本仓库 `VW_Wireless5GHzFix` 即可修复。
   - **皮肤包字节偏移差异**：各小版本重新打包过 `skin3/viewhandler.zip`，`Am.jxe` / `Cm_0409.jxe` 内字节偏移略有浮动。自 `v23.4` 起，`vhpatch` 对 `P2878` 保持精确 CRC-32 核对，对 `P2838`/`P2853`/`P2869`/`P2876`/`P2661`/`P2497`/`P9832` 等其余国行 15 寸 `P` 版自动走严格 J9 字节码指纹定位与写前双重自检（若遇到未知变体仍自动安全跳过不改文件）；全套**全屏 CarPlay、仪表大地图、HUD 路线指引、无线 CarPlay、去弹窗与无线控制台均无需升级整机系统即可在原车 `P` 版固件上直接使用**。
3. **为什么不在仓库提供 `P2878` 整机固件包**：
   - 整机固件属大众汽车版权文件，公开托管违反版权且会导致仓库封禁；
   - 整机固件重刷耗时数十分钟，U 盘掉速或中途断电存在刷成黑砖（更换主机总成成本极高）的真实硬件风险；且网传/闲鱼流通的部分非官方整合包混有商业改装店定时还原暗桩（见 [07 篇第 12 节](07-无线控制台与SSH开发.md#12-已改装车与二手车冲突排查改装店锁死入口与残留公钥)）。如确有升级整机固件需求，仅建议前往 4S 店通过官方 ODIS 正规渠道升级。
