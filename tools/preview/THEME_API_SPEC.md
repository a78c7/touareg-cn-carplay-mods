# 途锐 MH2p v23 纯文本 `.js` 仪表皮肤规范（API 冻结版 · v25.0）

> [!IMPORTANT]
> **API 冻结与渲染边界说明**
> - **脚本 API 已冻结**：本规范与车机真机源码（`src/cl_render/v23_sandbox.h`、`src/cl_render/v23_gles.c`）严格对齐，不再扩展新字段或新绘制原语。**严禁使用本文档未列出的字段或选项参数**，否则极易在实车触发 `TypeError` 熔断或被静默忽略。
> - **实车帧率实话实说**：车机实车默认稳锁 **30fps**（匹配 Tegra Display 4 WFD `rate30` 节拍以降低帧率抖动，非 60fps；仅显式建实验标志 `v23_rate60` 时尝试 60fps）。
> - **参考沙盒定位（非 1:1 像素级等价）**：浏览器端 [`index.html`](./index.html)（发布包中为 `v23皮肤模板/preview.html`）是**布局与数据结构参考沙盒**，其 `bus` 数据结构与字段集合与车机端严格一致，但浏览器 Canvas2D / WebGL1 与车机 Tegra K1 OpenGL ES 2.0 存在物理差异（例如字体光栅化微差、抗锯齿/阴影质感差异，以及车机 `ctx.poly` 填充采用三角扇**仅支持凸多边形**）。最终视觉效果请以上车实测为准。

一套皮肤就是一个独立的纯文本 UTF-8 `.js` 文件（上限 `128 KB`，建议 `≤ 64 KB`，不含任何外部图片），复制粘贴即可在车友群或 GitHub Discussions 分享。

---

## 1. 皮肤文件基本骨架

```js
const THEME = {
  id: "my_custom_skin",
  name: "我的运动仪表",
  author: "你的昵称",
  version: "1.0",
  desc: "一句话介绍风格特点",
  // 可选：GLSL ES 1.00 片段着色器（<= 8 KB，车机 GLES2 与浏览器 WebGL1 同源）
  // 留空或不写则不启用自定义光效
  shader: ""
};

// 车机实车默认稳锁 30fps（建议单帧脚本耗时 < 10 ms 以保证流畅；
// 车机端 QuickJS 单帧硬中断上限 80 ms，连续 3 帧超时或连续 60 帧 > 32 ms 或报错自动回退内置默认经典版）
// ctx: 显卡高速画笔（逻辑坐标系固定 1920x639）
// bus: 统一车辆/导航/媒体数据总线（连续量已做平滑插值）
// state: 皮肤私有的持久化状态对象（可用于拖尾、粒子、过渡动画）
function render(ctx, bus, state) {
  ctx.clear(8, 12, 18, 1);
  if (bus.sys.mapLive) {
    ctx.drawMap(0, 0, 1920, 639);
  }
  ctx.text(Math.round(bus.speed) + " km/h", 960, 340, {
    size: 72, bold: true, align: "center", color: "#ffffff"
  });
}
```

---

## 2. 途锐实车 1920×639 精确安全可视区（实车正面像素标定，详见本目录 `CLUSTER_LAYOUT_SPEC.md` / 仓库路径 [`docs/reference/CLUSTER_LAYOUT_SPEC.md`](../../docs/reference/CLUSTER_LAYOUT_SPEC.md)；官方物理屏 12 英寸 `1920×720`，车机 Display 4 逻辑上报 `1920×722`）

| 区域 | 精确坐标范围 | 说明 |
| :--- | :--- | :--- |
| 顶部全黑原车状态栏 | `y = 0 .. 82`（时钟中心 `x = 965`） | 原车不透明黑底（方向/时钟/车外温），画在此处完全不可见 |
| 顶部半透明原车导航栏 + 车道扩展带 | 常态 `y = 82 .. 154`；发车道指引时撑至 **`y = 190`**（`190..200` 为 10px 呼吸缝） | 原车顶栏与底边白线盖在最上层，所有组件顶边请统一对齐 **`y >= 200`** |
| 左下原车挡位斜梯形 | `(0,518) → (314,518) → (468,639) → (0,639)` | 顶边 `y = 518`，斜边扩至底边 `x = 468` |
| 右下原车车速斜梯形 | `(1612,518) → (1920,518) → (1920,639) → (1458,639)` | 顶边 `y = 518`，斜边扩至底边 `x = 1458` |
| **底部正中原车小路（常驻！）** | `(890,580) → (1035,580) → (1130,639) → (795,639)` | **挂 P 挡/关 ACC 也常驻**，`y = 580..639` 居中区全天候禁放文字或进度条 |
| **底部正中 ACC 扩展区** | `x = 760 .. 1160, y = 495 .. 639` | `bus.sys.acc === true` 时向上扩大（实车按 `dash.conf` 的 `car_up=35 + acc_up=55 = 90px` 上限，开 ACC 相对常态再上移 55px），底部居中文字/数字/进度条需避让；**`ctx.drawMap` 地图底图可直接铺至 `y = 575` 甚至 `639`，切勿在 `495` 截断留黑空挡** |
| **左 / 右翼黄金标准框** | 左 `x = 5..300` / 右 `x = 1620..1915`，`y = 200..508`（`295×308`） | 永久避开原车车道指引扩展顶栏（`y=190`）和下方斜梯形（`y=518`），上下均留 10px 呼吸缝；加宽圆盘建议宽 ≤ `340` 且底边 `y <= 508` |
| **中央全天候主舞台 / 底部夹缝** | 主区 `x = 312..1608, y = 200..512`；底槽 `x = 476..1448, y = 518..576` | 主区宽 `1296px`；底部细长槽同时避开左右斜梯形与正中常驻小路（ACC 开时避开 `x=760..1160`） |

---

## 3. 统一数据总线 `bus`（与 `v23_sandbox.h` 逐字段对齐）

### 3.1 动态车辆数据
> **重要约束**：全总线**仅有 3 个 `*Raw` 原始值字段**：`bus.rpmRaw`、`bus.speedRaw`、`bus.realSpeedRaw`。**其余字段一律不存在 `*Raw` 后缀**（严禁访问 `bus.powerRaw`、`bus.torqueRaw`、`bus.oilRaw` 等未定义属性，否则上车直接触发 `TypeError` 熔断）。

- 动力：`bus.rpm` (0..7000，按车型动力而异：2.0T/3.0T 最大功率上限 6400–6500 rpm，eHybrid 2.0T 为 6000 rpm), `bus.rpmRaw` (10Hz 原始转速), `bus.rpmPeak` (峰值滞留), `bus.power` (kW), `bus.torque` (Nm), `bus.pedal` (0..100%), `bus.brake` (bar)
- 速度与挡位：`bus.speed` (表显车速 km/h), `bus.speedRaw` (10Hz 原始表显车速), `bus.realSpeed` (真实无虚高车速 km/h), `bus.realSpeedRaw` (10Hz 原始真实车速), `bus.gear` (如 `"D4"`, `"S1"`, `"M6"`, `"E4"`, `"B2"`, `"P"`, `"R"`, `"N"`, `"-"`), `bus.gearNum` (0..10), `bus.steer` (° 左正右负), `bus.yaw` (横摆角速度 °/s)
- 车身动态与轮速：`bus.g` (带符号合 G), `bus.glong` (纵向 g), `bus.glat` (横向 g), `bus.pitch` (俯仰 °), `bus.roll` (侧倾 °), `bus.alt` (海拔 m), `bus.heading` (第 52 项：原车 GNSS 实时真航向角 0..359°，无空悬车型倾角缺省时可优雅替补), `bus.wfl` / `bus.wfr` / `bus.wrl` / `bus.wrr` (四轮独立轮速 km/h)
- 温度与油量：`bus.oil` (°C), `bus.gearbox` (°C), `bus.coolant` (°C), `bus.cabin` (车内空调实测温度 °C), `bus.outside` (°C), `bus.cons` (L/100km), `bus.fuel` (L 或 %), `bus.range` (km)
- 四轮胎压：`bus.tpfl`, `bus.tpfr`, `bus.tprl`, `bus.tprr` (bar), `bus.tires` (前后均值串，如 `"2.4·2.3"`，未就绪为 `"--·--"`)
- 性能极值：`bus.t100` (最近/实时 0-100 秒), `bus.t100Running` (boolean 是否正在冲刺计时), `bus.pmax`, `bus.tqmax`, `bus.gmax`
- 底盘工况与热告警 `bus.cond`：`{ flags, kickdown, coasting, braking, esp, eds, hdc, brakeHot, coolantWarn, gearboxWarn }`（布尔值，直接可用）
- 行车电脑：`bus.trip`, `bus.tripdist`, `bus.tripspeed`, `bus.triptime`, `bus.refuel`, `bus.refueldist`, `bus.refuelspeed`, `bus.refueltime`, `bus.total`, `bus.totaldist`, `bus.totalspeed`, `bus.totaltime`, `bus.tripkm`

### 3.2 导航数据 `bus.nav`
- `bus.nav.live` (boolean 是否导航中), `bus.nav.distM` (下一路口距离 m), `bus.nav.remDistKm` (剩余里程 km), `bus.nav.remMin` (剩余分钟), `bus.nav.eta` (如 `"14:25"` 或 `"--:--"`)
- `bus.nav.road` (下一路名), `bus.nav.nextRoad` (下下路名), `bus.nav.action` (如 `"前方右转"`), `bus.nav.turnType` (`"straight"|"left"|"right"|"slight_left"|"slight_right"|"uturn"|"roundabout"`)
- `bus.nav.lanes`：**当前版本车机固定返回空数组 `[]`**（仅保留空数组字段防脚本报错，不包含实际车道数据，请勿依赖 `bus.nav.lanes` 绘制车道指引）

### 3.3 系统、冷车就绪与用户配置
- `bus.sys`: `{ mapLive, night, acc, time, dt, fps, mapFps, width: 1920, height: 639 }`
- `bus.ready`: `{ power, torque, oil, gearbox, tires, alt, t100, cabin, wheels, heading, incline }`（车机端强制保证所有数值字段永远为有限数字、绝不传 `null`/`NaN`；部分车型出厂网关不上报功率/扭矩时 `power`/`torque` 自动置 `false`，无空悬车型不上报俯仰/侧倾时 `incline` 为 `false`，未定位时 `heading` 为 `false`，皮肤可据此自动切换显示其他真数据）
- `bus.conf`: **仅导出 8 个字段** `{ show, r_show, bars, alpha, nav_box, tank_l, nav_side, accent }`：
  - `show` / `r_show` (boolean 左/右信息框开关), `bars` (boolean 进度条开关), `alpha` (0..255 背景不透明度), `nav_box` (`0`=关 / `1`=导航时显示 / `2`=常驻), `tank_l` (油箱容积 L，0 表示按百分比), `nav_side` (`"left"|"right"`), `accent` (氛围灯主题色 `#RRGGBB`，默认 `"#22d3ee"`)。
  - **严禁访问 `bus.conf.items`、`bus.conf.r_items`、`bus.conf.smooth`**（车机端不导出这三个字段，访问 `bus.conf.items.map(...)` 等会直接触发 `TypeError` 崩溃）。

### 3.4 实时媒体与封面 `bus.media`（CarPlay / CarLife `NowPlaying` 同步）
- `bus.media.active` (boolean 是否有活跃媒体会话), `bus.media.playing` (boolean 是否正在播放), `bus.media.hasCover` (boolean 专辑封面纹理是否已解码就绪), `bus.media.coverSeq` (number 封面更新序号)
- `bus.media.posMs` (播放进度 ms，车机端已做平滑插值), `bus.media.durMs` (曲目总时长 ms，电台直播流为 `0`)
- `bus.media.source` (`"carplay"` / `"carlife"` / `""`), `bus.media.app` (播放器名，如 `"汽水音乐"` / `"QQ音乐"` / `"音乐"`), `bus.media.title` (歌名或实时歌词), `bus.media.artist` (歌手或 `"歌名 · 歌手"`), `bus.media.album` (专辑名)

> **多皮肤包与统一方向盘按键（零开关）**：单个 `.js` 文件既支持单皮肤（`const THEME = {...}; function render(ctx, bus, state) {...}`），也支持多皮肤包（`const THEMES = [ { id, name, shader, render(ctx, bus, state) {...} }, ... ]`，最多 8 套，见 [`my_theme.js`](./my_theme.js)）。预览器用键盘 ↑/↓ 模拟方向盘 ▲/▼，用 O 模拟 OK。W/S 控制油门和刹车：
> - **方向盘上下键（▲/▼）**：自定义皮肤在位时直接切换皮肤（▲ 下一套，▼ 上一套，300ms 防抖；切回原车地图后自动透传缩放原车地图）；
> - **方向盘双击 `OK` 键**：**0 延迟**直接在 CarPlay 仪表 ↔ 原车仪表地图间切换（自动展开的越野仪表优先退出，手选越野皮肤仍切换地图。预览器以「自动 · 山路越野」模拟自动展开，双击 O 返回手动试驾）。

---

## 3.5 车规物理尺度与大字大图硬红线（写皮肤必守！）

> 途锐 12.3 寸仪表物理尺寸仅约 **`29 cm × 11 cm`**（`1 mm ≈ 6.6 px`），驾驶位视距 **`75–80 cm`**，安全区 `y = 200..508`（`308 px`）物理高度仅有 **`4.6 厘米`**，同样像素在车上的观感只有 27 寸桌面屏的约 **1/4**！
> - **严禁蚂蚁字**：全屏任何可读文字与标签**严禁 `< 24 px`**（底层 `ctx.text` 虽技术允许 `10..180`，但 **`< 24 px` 仅限极少数内部符号，皮肤正文/标签绝对禁用**）；推荐辅助标签 `26–32 px`、副读数 `34–48 px`、核心主读数 `64–96 px` 粗体；
> - **核心图形要大**：车体/表盘/唱片等主角需占安全区卡片高度 **`65%–90%`**（`200–280 px`），禁止画 `< 15 px` 细装饰柱或邮票小图标；
> - **宁少勿挤**：单屏主分区 `≤ 3` 个，每区最多 `1 个视觉主角 + 1 项大字辅助`，绝不把所有总线字段全塞上屏；
> - **视距模拟审图**：验收预览图必须缩小到约 **1/3 屏宽** 模拟 75 cm 视距扫 0.5 秒，看不清的字和图一律砍掉或放大（详见 [`CLUSTER_LAYOUT_SPEC.md`](../../docs/reference/CLUSTER_LAYOUT_SPEC.md)）。

---

## 4. 显卡高速画笔 `ctx`（共 20 个接口，仅列真机实际生效参数）

所有方法在车机端均映射为 OpenGL ES 2.0 硬件绘制，单帧几十次调用总耗时通常 `< 1.5 ms`：

- `ctx.clear(r, g, b, a)` — 清空画布（`r, g, b` 为 `0..255`，`a` 为 `0..1`）
- `ctx.drawMap(x, y, w, h, opts)` — 绘制 CarPlay 实时地图窗口；`opts`: `{ radius, alpha, vignette, shape: "rect"|"circle", borderColor, borderWidth }`
- `ctx.drawShader(opts)` — 绘制 `THEME.shader` 自定义 GLSL 光效；`opts`: `{ blend: "normal"|"add" }`（不支持外部 `alpha` 参数，透明度请在片元着色器 `gl_FragColor.a` 中自行控制）
  - 统一暴露 Uniforms（归一化分母与真机 `v23_gles.c` 一致）：`u_res (vec2)`, `u_time (float)`, `u_rpm (rpm / 7000.0)`, `u_speed (speed / 240.0)`, `u_power (power / 265.0)`, `u_pedal (pedal / 100.0)`, `u_brake (brake / 80.0)`, `u_g (vec2: glat, glong)`, `u_map_live (0.0 | 1.0)`, `u_night (0.0 | 1.0)`
- `ctx.rect(x, y, w, h, opts)` — 圆角矩形/渐变卡片；`opts`: `{ fill, fill2, gradDir: "v"|"h", stroke, lineWidth, radius, glow, glowColor }`
- `ctx.circle(cx, cy, r, opts)` — 圆与圆环；`opts`: `{ fill, stroke, lineWidth, glow, glowColor }`
- `ctx.line(x1, y1, x2, y2, opts)` — 矢量直线（平头端点，不支持圆头 `cap`）；`opts`: `{ color, lineWidth, glow, glowColor }`
- `ctx.poly(points, opts)` — 矢量多边形（`points` 为 `[[x, y], ...]`，最多 `64` 个顶点）；`opts`: `{ fill, stroke, lineWidth, glow, glowColor }`（**重要物理限制：车机端 `fill` 采用以第 0 顶点为中心的三角扇渲染，仅支持凸多边形；凹多边形请拆分为多个凸多边形或仅用 `stroke` 绘制**；`glow` 仅作用于 `stroke`）
- `ctx.arc(cx, cy, r, startDeg, endDeg, opts)` — 抗锯齿圆弧（0°=3 点钟，顺时针递增）；`opts`: `{ color, lineWidth, cap: "round"|"butt", glow, glowColor }`
- `ctx.ticks(cx, cy, rIn, rOut, startDeg, endDeg, count, opts)` — 仪表盘刻度线（`count` 限制 `1..180`）；`opts`: `{ color, majorEvery, majorLen, lineWidth, majorWidth, redFromFrac, redColor }`
- `ctx.needle(cx, cy, len, tail, angleDeg, opts)` — 运动指针；`opts`: `{ color, tipColor, width, hubRadius, hubColor }`
- `ctx.segBar(x, y, w, h, frac, opts)` — 斜切分段运动条（`segs` 限制 `4..48`；当 `redSegs >= 3` 时红区前 2 格自动取 `warnColor`）；`opts`: `{ segs, redSegs, color, warnColor, redColor, pulse }`
- `ctx.biBar(x, y, w, h, signedFrac, opts)` — 中点双极条（`-1..+1`）；`opts`: `{ posColor, negColor }`
- `ctx.rangeBar(x, y, w, h, frac, opts)` — 温压区间条（`0..1`）；`opts`: `{ color, tickLo, tickHi }`
- `ctx.text(str, x, y, opts)` — 任意字号中英文文本（引擎支持 `10..180`，**车规皮肤硬红线：可读文字严禁 `< 24`，推荐标签 `26–32`、主读数 `64–96`**）；`opts`: `{ size, bold, color, align: "left"|"center"|"right", baseline: "alphabetic"|"middle"|"top", maxWidth }`
- `ctx.drawDashBox(x, y, w, side)` — 渲染兼容 `dash.conf` 的左/右信息框（`side: "left"|"right"`，无额外 `opts` 参数）
- `ctx.drawNavCard(x, y, w, h)` — 渲染大字 CarPlay 导航卡（无额外 `opts` 参数，透明度由 `dash.conf` `alpha` 统一控制）
- `ctx.drawTurnArrow(x, y, size, turnType, opts)` — 单独绘制转向矢量图标（`turnType`: `"straight"|"left"|"right"|"slight_left"|"slight_right"|"uturn"|"roundabout"`；`opts`: `{ color }`）
- `ctx.drawCoverBlur(opts)` — 渲染全屏专辑封面光学毛玻璃背景（硬件双线性模糊 + 切歌 0.65s 叠化 + 左侧柔暗护目蒙版；无封面时自动绘深色渐变底）；`opts`: `{ alpha, darken, vignette }`
- `ctx.drawCover(x, y, w, h, opts)` — 绘制圆角高清专辑封面（384×384 居中裁方，需结合 `bus.media.hasCover`）；`opts`: `{ radius, alpha, borderWidth, borderColor, rotationDeg }`（`rotationDeg` 围绕封面中心顺时针旋转角度，支持跨 `360°` 持续累加实现黑胶旋转）
- `ctx.drawMediaText(slot, str, x, y, opts)` — 在独立 2 槽动态歌词纹理（`slot`: `0` 主行 / `1` 副行）中绘制高频刷新歌词/歌名，**不挤占主 512 槽表盘字形图集**，内置自动缩字与省略号截断；`opts`: `{ size, bold, color, align, baseline, maxWidth, shadow }`

---

## 5. 安全红线（车机端强制执行）
1. 禁止访问外部网络、文件系统、DOM 或定时器：`window`、`document`、`fetch`、`XMLHttpRequest`、`WebSocket`、`localStorage`、`sessionStorage`、`eval`、`Function`、`importScripts`、`setTimeout`、`setInterval`；
2. 禁止死循环或超大数组分配：
   - **建议单帧脚本耗时 `< 10 ms` 以保证流畅**；
   - 车机端单帧 QuickJS 硬中断上限为 **`80 ms`**（偶发 1~2 帧超时保持上一帧防闪屏，连续 **3 帧**超 `80 ms`、连续 **60 帧** `> 32 ms` 掉帧看门狗、运行时报错或超出 `4 MB` 堆 / `256 KB` 栈封顶时即刻熔断，0 黑屏补画内置默认经典版并在安全区顶边 **`y = 200`** 弹报错横幅）；
3. 自定义 `shader` 长度 `≤ 8 KB`；编译失败仅跳过光效层，不影响主画面。

---

## 6. 装皮肤前的自动体检（「改装设置」v25.4.4 起）

网页保存、`--deploy-theme` 和 `--verify` 共用同一道检查。它运行的是车机同一份沙盒代码，依次模拟：刚通电没数据、正常行驶、ACC 夜间听歌、断开地图、P 挡静止、本车没有功率和倾角、高速、倒车、急刹车。

| 检查项 | 标准 | 结果 |
| :--- | :--- | :--- |
| 加载和运行 | 语法错、缺 `render`、用了不存在的字段或方法导致报错、死循环、无限递归 | 拦下 |
| 内存 | 超过 4 MB，或只涨不降、连续开车 8 小时内会用完（历史数据必须限制长度） | 拦下 |
| 错误文字 | 画出 `undefined`、`NaN`、`[object Object]`，或独立的 `null` / `Infinity`（如除零结果） | 拦下 |
| 空白 | 所有模拟场景均无可见内容时拦下；若仅在无地图/无音乐等部分场景空白（如 CarPlay 专属或纯音乐皮肤）则改为警告 | 全空白拦下 / 部分场景警告 |
| 无效数字 | 坐标、长度或进度算出 `NaN` 或无穷大（多半是字段名写错） | 警告 |
| 字号 | 含字母、数字或汉字的文字 `< 24`（`●`、`▲` 等纯符号不限） | 警告 |
| 遮挡 | 文字、进度条、信息框、导航卡、封面或转向箭头有一半以上落在第 2 节的遮挡区（`y < 154`、两侧斜梯形、底部小路、ACC 扩展区）或画布外，并持续约 0.5 秒 | 警告 |
| 光效 | `shader` 超过 8 KB（车上会跳过光效） | 警告 |

- **拦下**：不写入 U 盘，必须修好。
- **警告**：先不写入，车主确认后可以继续（网页点「仍然保存」，命令行加 `--allow-skin-warnings`）。AI 应先修好或问过车主，不要自行加这个参数。
- **U 盘里原有、这次没换的皮肤**：只提醒，不影响保存其他设置。

体检**不检查**：光效能否编译、配色和美观、车上的实际帧率、`y = 154..200` 的车道指引预留带。这些仍需按前文规范自查，并以实车为准。
