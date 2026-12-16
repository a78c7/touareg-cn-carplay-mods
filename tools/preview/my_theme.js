/*
 * ============================================================================
 * 途锐 MH2p v23 仪表自定义皮肤模板（API 冻结版 · 给 AI 直接编写用）
 * ============================================================================
 *
 * 【车主怎么用（3 步零编程）】
 *   1. 直接把这个 my_theme.js 文件发给任意 AI（DeepSeek / ChatGPT / Claude / 手机 DSH Go），
 *      用大白话告诉它你想要什么风格（例如：“帮我在这个文件里写 2 套皮肤：一套运动双表盘中间嵌高德地图，
 *      一套苹果毛玻璃音乐封面+实时歌词风格”）。
 *   2. AI 改好保存后，双击打开浏览器参考沙盒（发布包内为 v23皮肤模板/preview.html，仓库源码为
 *      tools/preview/index.html），把本文件直接拖进网页里预览布局与数据结构（键盘 W 油门 / S 刹车 /
 *      A D 转向 / 空格弹射 / O 键模拟方向盘 OK）。
 *      * 说明：浏览器参考沙盒用于快速校验安全区、数据结构与安全红线；车机实车默认稳锁 30fps（匹配
 *        Tegra WFD 节拍），且 Canvas2D 与车机 GLES2 存在物理渲染差异，最终观感请以上车实测为准。
 *   3. 浏览器里试驾顺滑且右上角绿灯「运行正常」后：
 *      - 【推荐，无需连 8080】运行 U 盘根目录的「改装设置」程序导入本 my_theme.js 并点击「保存到 U 盘」
 *        后安全弹出，上车插 U 盘一次写入即生效；
 *      - 【进阶】如车机已装「手机无线控制台」，连无线 CarPlay 后可直接打开 http://10.174.189.1:8080 热上传生效。
 *
 * ----------------------------------------------------------------------------
 * 【给 AI 的编写规范（API 已冻结，必须严格遵守，严禁使用本文档未列出的字段或参数！）】
 * 1. 本文件支持写「1 套或多套皮肤」：直接往下面的 THEMES 数组里追加对象即可（建议 1~5 套，最多 8 套）。
 *    每套皮肤包含：{ id, name, author, desc, shader(可选), render(ctx, bus, state) }。
 *    （也兼容单皮肤写法：顶层 const THEME = {...}; function render(ctx, bus, state) {...}）
 *    * 车机实车默认稳锁 30fps（非 60fps），请使用 bus.sys.dt / bus.sys.time 做与帧率无关的动画。
 *
 * 2. 途锐实车画布分辨率固定为 1920 × 639（官方物理屏 12 英寸 1920×720，车机 Display 4 逻辑上报 1920×722），
 *    必须避开实车正面标定的原车遮挡区：
 *    - 顶部全黑原车状态栏：y = 0 .. 82（时钟中心 x = 965），画在此处完全不可见
 *    - 顶部半透明原车导航栏 + 车道指引扩展带：常态 y = 82 .. 154，百度/苹果下发车道指引时撑高至 y = 190
 *      （190..200 为 10px 呼吸缝），所有卡片/封面/文字/组件顶边请统一对齐 y >= 200
 *    - 左下原车挡位斜梯形：(0,518) → (314,518) → (468,639) → (0,639)
 *    - 右下原车车速斜梯形：(1612,518) → (1920,518) → (1920,639) → (1458,639)
 *    - 【重要】底部正中原车小路图标（即使挂 P 挡 / ACC 关闭也常驻！）：
 *      (890,580) → (1035,580) → (1130,639) → (795,639)，y = 580..639 居中区全天候禁放文字或进度条！
 *    - 【重要】底部正中 ACC 扩展遮挡区：当 bus.sys.acc === true 时向上扩大至 x = 760..1160, y = 495..639
 *      （实车按 dash.conf 的 car_up=35 + acc_up=55 = 90px 上限，开 ACC 时相对常态再上移 55px），
 *      底部居中文字/数字/进度条请在 bus.sys.acc 为 true 时自动上移/拆分避让！
 *    - 【切勿截断地图底图】上述 y = 495..639 / 580..639 仅限制文字、数字和进度条；CarPlay 实时地图底图
 *      ctx.drawMap(...) 完全可以直接往下铺到 y = 575 甚至满铺到 639（切勿在 y = 495 截断留出大片黑底空挡）！
 *    - 黄金标准对齐框（与原车边框严丝合缝且永久避开车道顶栏，强烈推荐）：
 *      * 左翼黄金栏：x = 5 .. 300（宽 295px），y = 200 .. 508（高 308px，上下均留 10px 呼吸缝）
 *      * 右翼黄金栏：x = 1620 .. 1915（宽 295px），y = 200 .. 508（高 308px，严格镜像）
 *      * 加宽侧翼/圆盘建议宽 <= 340px 且底边停在 y <= 508
 *      * 中央全天候无遮挡主舞台：x = 312 .. 1608, y = 200 .. 512（宽 1296px）
 *      * 底部斜边夹缝安全槽：x = 476 .. 1448, y = 518 .. 576（ACC 开时避开 x = 760..1160）
 *
 * 3. 可用的显卡高速画笔 ctx（共 20 个接口，仅列真机 GLES2 实际生效的参数）：
 *    - ctx.clear(r, g, b, a)
 *    - ctx.drawMap(x, y, w, h, { radius, alpha, vignette, shape:"rect"|"circle", borderColor, borderWidth })
 *      * 提示：用 bus.sys.mapLive 判断当前是否连着 CarPlay 地图；断开时请自行绘制全屏自绘仪表内容。
 *    - ctx.drawShader({ blend:"normal"|"add" })
 *      * 若皮肤填写了 shader（标准 GLSL ES 1.00 片段着色器，<= 8KB），调用此函数叠画显卡光效（不支持外部 alpha，
 *        透明度请在 gl_FragColor.a 中控制）；
 *      * 统一 uniforms（分母与真机一致）: u_res(vec2), u_time(float), u_rpm(rpm/7000), u_speed(speed/240),
 *        u_power(power/265), u_pedal(pedal/100), u_brake(brake/80), u_g(vec2: glat,glong), u_map_live(0/1), u_night(0/1)
 *    - ctx.rect(x, y, w, h, { fill, fill2, gradDir:"v"|"h", stroke, lineWidth, radius, glow, glowColor })
 *    - ctx.circle(cx, cy, r, { fill, stroke, lineWidth, glow, glowColor })
 *    - ctx.line(x1, y1, x2, y2, { color, lineWidth, glow, glowColor })      // 平头线段，无 cap 参数
 *    - ctx.poly([[x,y], ...], { fill, stroke, lineWidth, glow, glowColor }) // 最多 64 顶点；fill 仅支持凸多边形！
 *      * 注意：车机端 poly 填充采用三角扇，凹多边形会渲染错乱，请拆分为多个凸多边形或仅用 stroke 绘制；glow 仅作用于 stroke。
 *    - ctx.arc(cx, cy, r, startDeg, endDeg, { color, lineWidth, cap:"round"|"butt", glow, glowColor })
 *    - ctx.ticks(cx, cy, rIn, rOut, startDeg, endDeg, count, { color, majorEvery, majorLen, lineWidth, majorWidth, redFromFrac, redColor })
 *    - ctx.needle(cx, cy, len, tail, angleDeg, { color, tipColor, width, hubRadius, hubColor })
 *    - ctx.segBar(x, y, w, h, frac, { segs, redSegs, color, warnColor, redColor, pulse })
 *    - ctx.biBar(x, y, w, h, signedFrac, { posColor, negColor })
 *    - ctx.rangeBar(x, y, w, h, frac, { color, tickLo, tickHi })
 *    - 文字、单位和标签均不小于 24 px，建议辅助标签 26–32 px，主读数 64–96 px。
 *    - ctx.text(str, x, y, { size, bold, color, align:"left"|"center"|"right", baseline:"alphabetic"|"middle"|"top", maxWidth })
 *    - ctx.drawDashBox(x, y, w, "left"|"right")        // 复用用户 dash.conf 信息框（无第 5 参数 opts）
 *    - ctx.drawNavCard(x, y, w, h)                     // 复用大字导航卡（无 alpha 覆盖参数，透明度由 dash.conf 控制）
 *    - ctx.drawTurnArrow(x, y, size, bus.nav.turnType, { color }) // 支持 straight/left/right/slight_left/slight_right/uturn/roundabout
 *    - ctx.drawCoverBlur({ alpha, darken, vignette })  // 全屏专辑封面毛玻璃模糊底（自带切歌 0.65s 叠化与护目暗幕）
 *    - ctx.drawCover(x, y, w, h, { radius, alpha, borderWidth, borderColor, rotationDeg }) // 高清圆角专辑封面（需先判 bus.media.hasCover；rotationDeg 支持跨 360° 持续累加黑胶旋转）
 *    - ctx.drawMediaText(slot, str, x, y, { size, bold, color, align, baseline, maxWidth, shadow })
 *      * 音乐歌词/歌名专用独立 2 槽纹理（slot: 0 主行 / 1 副行），高频刷新歌词不挤占主表盘 512 槽字形图集，内置自动缩字与省略号截断。
 *
 * 4. 可用的车辆、导航与媒体数据总线 bus（与车机真机逐字段严格对齐）：
 *    - 【重要】全总线仅有 3 个 *Raw 字段：rpmRaw、speedRaw、realSpeedRaw；其余字段一律无 *Raw 后缀，严禁编造！
 *    - 动力速度：rpm, rpmRaw, rpmPeak, speed(表显), speedRaw, realSpeed(真实无虚高车速), realSpeedRaw,
 *      power(kW), torque(Nm), pedal(%), brake(bar), gear("D4"/"S1"/"E4"/"P"), gearNum, steer(° 左正右负), yaw(°/s)
 *    - 车身动态：g(合G), glong(纵G), glat(横G), pitch(俯仰°), roll(侧倾°), alt(海拔m), heading(GNSS真航向角0..359°), wfl, wfr, wrl, wrr(四轮轮速 km/h)
 *    - 温度油量：oil(机油°C), gearbox(波箱°C), coolant(水温°C), cabin(车内温度°C), outside(车外°C), cons(L/100km), fuel(L或%), range(km)
 *    - 胎压极值：tpfl, tpfr, tprl, tprr(bar), tires, t100(0-100秒), t100Running, pmax, tqmax, gmax
 *    - 行车电脑：trip, tripdist, tripspeed, triptime, refuel, refueldist, refuelspeed, refueltime, total, totaldist, totalspeed, totaltime, tripkm
 *    - 底盘工况：cond.{ flags, kickdown, coasting, braking, esp, eds, hdc, brakeHot, coolantWarn, gearboxWarn }
 *    - 导航状态：nav.{ live, distM, remDistKm, remMin, eta, road, nextRoad, action, turnType, lanes }
 *      * 注意：bus.nav.lanes 当前版本车机固定返回空数组 []，请勿依赖它绘制车道。
 *    - 实时媒体与歌词：media.{ active, playing, hasCover, coverSeq, posMs, durMs, source("carplay"|"carlife"|""),
 *      app, title(歌名或实时歌词), artist(歌手或"歌名 · 歌手"), album }（完整范例见同目录 apple_music_demo.js）
 *    - 系统状态：sys.{ mapLive, night, acc, time, dt, fps, mapFps, width, height }
 *    - 用户配置：conf.{ show, r_show, bars, alpha, nav_box, tank_l, nav_side, accent }
 *      * 严禁访问不存在的 conf.items / conf.r_items / conf.smooth！
 *    - 传感器就绪标志：ready.{ power, torque, oil, gearbox, tires, alt, t100, cabin, wheels, heading, incline }（车机保证所有数值字段永远为有限数字、
 *      不会是 null/NaN，可直接安全调用 .toFixed()；部分车型不上报功率/扭矩时 ready.power/torque 为 false，无空悬车型 ready.incline 为 false，皮肤可自动隐藏或替补显示）
 *
 * 5. 安全红线（车机端强制校验，违者自动熔断回退内置默认皮肤并在 y = 200 弹报错横幅）：
 *    - 禁止使用 window / document / fetch / XMLHttpRequest / WebSocket / localStorage / sessionStorage / eval / Function / importScripts / setTimeout / setInterval
 *    - 禁止死循环或超大数组分配（建议单帧脚本耗时 < 10 ms 以保证流畅；车机单帧硬中断上限 80 ms，连续 3 帧超 80 ms 或连续 60 帧 > 32 ms 熔断；JS 内存上限 4 MB）
 *    - 禁止引用任何外部图片 URL，车标与图形全部用矢量 ctx 函数绘制（专辑封面用 ctx.drawCover / ctx.drawCoverBlur）
 *
 * 6. 【给 AI 的必执行收尾提示】
 *    写完或修改完本 my_theme.js 后，请务必明确提示用户：
 *    「皮肤已写入 my_theme.js！请双击打开浏览器参考沙盒（发布包内为 v23皮肤模板/preview.html，仓库内为
 *    tools/preview/index.html），把本 my_theme.js 拖进页面（或点击“导入 .js”）即可按键盘 W/S 踩油门刹车、
 *    切换 ACC 巡航/冷车测试。上下键切皮肤，双击 O 模拟双击 OK 切换原车地图，回到原车地图后上下键缩放。
 *    自动展开越野仪表时双击 OK 退出越野。请检验安全区布局和数据结构（注：车机实车默认稳锁 30fps，
 *    最终视觉效果以上车实测为准）！验证通过后用 U 盘「改装设置」导入保存并安全弹出，或连无线 CarPlay 打开
 *    http://10.174.189.1:8080 热上传即可上车生效。」
 * ============================================================================
 */

const THEMES = [
  // ======================== 皮肤 1（请让 AI 直接修改或替换为你的设计） ========================
  {
    id: "my_custom_1",
    name: "我的自定义皮肤 1（空白模板）",
    author: "车主 / AI",
    version: "1.0",
    desc: "请把本文件交给 AI，告诉它你想要的仪表或音乐封面风格；也可在 THEMES 数组里一次写多套皮肤",
    shader: "",
    render: function (ctx, bus, state) {
      ctx.clear(8, 12, 20, 1);

      // 连着 CarPlay 时满屏显示实时地图，断开时铺深色座舱底板
      if (bus.sys.mapLive) {
        ctx.drawMap(0, 0, 1920, 639, { alpha: 1.0 });
      } else {
        ctx.rect(0, 0, 1920, 639, { fill: "#070c16", fill2: "#101b2e", gradDir: "v" });
      }

      // 模板占位提示卡（AI 修改时请删除这里，换成你的正式表盘/动效；支持读取 bus.conf.accent 匹配氛围灯主色）
      var acc = (bus.conf && bus.conf.accent) ? bus.conf.accent : "#22d3ee";
      ctx.rect(580, 210, 760, 200, {
        fill: "rgba(10,16,28,0.82)", stroke: acc, lineWidth: 2, radius: 18
      });
      ctx.text("空白自定义模板已加载 (my_theme.js)", 960, 272, {
        size: 30, bold: true, color: acc, align: "center"
      });
      ctx.text("当前车速 " + Math.round(bus.speed) + " km/h · " + Math.round(bus.rpmRaw) + " rpm · " + bus.gear, 960, 326, {
        size: 24, bold: true, color: "#ffffff", align: "center"
      });
      ctx.text("写好 my_theme.js 后拖回预览器试驾", 960, 374, {
        size: 24, color: "#94a3b8", align: "center"
      });
    }
  }

  // AI 如需一次生成第 2 套、第 3 套皮肤，直接在上方大括号后加逗号并继续添加同结构对象即可：
  // , { id: "my_custom_2", name: "我的自定义皮肤 2", ..., render: function(ctx, bus, state) { ... } }
];
