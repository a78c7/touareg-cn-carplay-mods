/*
 * ============================================================================
 * 途锐 MH2p Ultra 双主题大字仪表皮肤（v25.0 公开版）
 * ============================================================================
 * 仅保留 2 套高频实用大字主题（支持 U 盘配置器选装或 8080 控制台热上传）：
 *   1. 全屏地图 · 原版信息框（ultra_nav_big）
 *      - CarPlay 满屏地图底图（绝不截断底边），100% 沿用用户在 dash.conf / 8080
 *        里配置好的左右信息框（drawDashBox）与原版大字导航卡（drawNavCard），绝不擅改布局
 *      - 断开 CarPlay 时自动切清爽大字纯仪表（保留原版左右信息框）
 *   2. 苹果大封面黑胶音乐版（ultra_vinyl_music）
 *      - 未导航时：零多余默认信息框，整屏纯粹呈现苹果光学毛玻璃封面 + 顶部状态胶囊 + 居中 56px 大字歌词/进度条 + 右侧 216px 旋转黑胶唱片
 *      - 导航中（bus.nav.live）：左侧自动弹出原生大字导航信息卡（drawNavCard），退出导航立刻自动收起
 *      - 方向盘 ▲/▼ 切皮肤，双击 OK 切换原车地图。自动展开越野仪表时，双击 OK 退出越野。
 *      - 提示：受苹果 iAP2 媒体总线节拍限制，CarPlay 歌词同步存在约 0.5 秒延迟属正常现象
 *
 * 严格遵循 THEME_API_SPEC.md（v25.0 规范）与防闪/安全区设计：
 *   - 播放 / 暂停全程锁定恒定光学毛玻璃 blurOpt 与封面不透明度 alpha=1.0，彻底杜绝切歌/暂停瞬间背景明暗跳闪
 *   - 全部文字与标注字号 >= 24px，严守顶栏/底梯形/ACC 安全区（y=200..508 / 中央进度条底边 y<=462）
 *   - 预分配样式对象，单帧零 GC 抖动，稳锁 30fps（使用 bus.sys.dt 与帧率解耦）
 * ============================================================================
 */

/* ======================== 通用工具与预分配样式（零每帧 GC） ======================== */

var MUSIC_JUNK_RE = /^(作词|作曲|编曲|制作人|制作|混音|词|曲|和声|吉他|贝斯|鼓|录音|母带|出品|发行|监制|统筹|OP|SP)\s*[:：]\s*([/\\\-—_无空]*)\s*$/i;

function isJunkLyric(s) {
  if (!s) return true;
  var t = s.trim();
  if (!t || t === "/" || t === "-" || t === "—" || t === "···" || t === "...") return true;
  return MUSIC_JUNK_RE.test(t);
}

function fmtMmSs(ms, isRemain) {
  if (!(ms >= 0)) ms = 0;
  var sec = Math.floor(ms / 1000);
  var m = Math.floor(sec / 60);
  var s = sec % 60;
  var str = m + ":" + (s < 10 ? "0" : "") + s;
  return isRemain ? ("-" + str) : str;
}

function clamp01(v) {
  if (!(v > 0)) return 0;
  return v > 1 ? 1 : v;
}

function safeGearText(bus) {
  var g = (bus && bus.gear) ? String(bus.gear) : "-";
  return g.length > 0 ? g : "-";
}

/* 主题 1：全屏地图 · 原版信息框样式（复用车机原生 drawDashBox / drawNavCard） */
var MAP_STYLES = {
  mapOpt:       { alpha: 1.0 },
  navCardOpt:   { alpha: 200 },
  idleBg:       { fill: "#070c16", fill2: "#101b2e", gradDir: "v" },
  idleRingBg:   { color: "rgba(148,163,184,0.18)", lineWidth: 16, cap: "round" },
  idleRingFg:   { color: "#22d3ee", lineWidth: 16, cap: "round", glow: 14 },
  idleSpeed:    { size: 96, bold: true, color: "#ffffff", align: "center", baseline: "alphabetic" },
  idleGear:     { size: 26, bold: true, color: "#22d3ee", align: "center", baseline: "alphabetic" }
};

/* 主题 2：苹果大封面黑胶音乐版样式（零多余默认框；全部字号 >= 24px） */
var VINYL_STYLES = {
  idleBg:       { fill: "#132038", fill2: "#1e3354", gradDir: "v" },
  /* 恒定光学毛玻璃与封面不透明度：播放/暂停绝不突变明暗，根治亮度跳闪 */
  blurOpt:      { alpha: 1.0, darken: 0.22, vignette: 0.22 },
  navCardOpt:   { alpha: 200 },

  /* 黑胶唱片与唱臂（discShadow 外晕收紧至 glow:10，确保连光晕也 100% 落于 y=200..518 安全区内） */
  discShadow:   { fill: "rgba(0,0,0,0.42)", glow: 10, glowColor: "rgba(0,0,0,0.48)" },
  discBody:     { fill: "#111622", stroke: "rgba(255,255,255,0.26)", lineWidth: 2.5 },
  groove1:      { stroke: "rgba(255,255,255,0.10)", lineWidth: 1.4 },
  groove2:      { stroke: "rgba(255,255,255,0.08)", lineWidth: 1.2 },
  sheenArc:     { color: "rgba(255,255,255,0.18)", lineWidth: 4, cap: "round" },
  coverSpin:    { radius: 108, alpha: 1.0, borderWidth: 2, borderColor: "rgba(255,255,255,0.30)", rotationDeg: 0 },
  coverEmpty:   { fill: "rgba(255,255,255,0.12)", stroke: "rgba(255,255,255,0.26)", lineWidth: 2 },
  spindleRing:  { fill: "rgba(15,20,30,0.88)", stroke: "rgba(255,255,255,0.62)", lineWidth: 2.2 },
  spindlePin:   { fill: "#f1f5f9" },
  armPivotOut:  { fill: "rgba(226,232,240,0.28)", stroke: "rgba(255,255,255,0.48)", lineWidth: 2 },
  armPivotIn:   { fill: "#e2e8f0" },
  armRod:       { color: "rgba(241,245,249,0.88)", lineWidth: 6 },
  armHead:      { fill: "#f8fafc", stroke: "#0f172a", lineWidth: 1.5 },
  noteStem:     { color: "rgba(255,255,255,0.42)", lineWidth: 7 },
  noteHead:     { fill: "rgba(255,255,255,0.42)" },

  /* 中央大字歌名/歌词与进度条（全部 >= 24px；纯音乐态与导航态分别预分配防 GC） */
  priWide:      { size: 56, bold: true,  color: "#ffffff",                 align: "center", baseline: "middle", maxWidth: 1120, shadow: 0.48 },
  priNav:       { size: 52, bold: true,  color: "#ffffff",                 align: "center", baseline: "middle", maxWidth: 980,  shadow: 0.48 },
  priIdleWide:  { size: 50, bold: true,  color: "rgba(255,255,255,0.92)",  align: "center", baseline: "middle", maxWidth: 1080, shadow: 0.36 },
  priIdleNav:   { size: 46, bold: true,  color: "rgba(255,255,255,0.92)",  align: "center", baseline: "middle", maxWidth: 940,  shadow: 0.36 },
  secWide:      { size: 32, bold: false, color: "rgba(255,255,255,0.88)",  align: "center", baseline: "middle", maxWidth: 1080, shadow: 0.36 },
  secNav:       { size: 30, bold: false, color: "rgba(255,255,255,0.88)",  align: "center", baseline: "middle", maxWidth: 940,  shadow: 0.36 },
  secIdleWide:  { size: 28, bold: false, color: "rgba(255,255,255,0.72)",  align: "center", baseline: "middle", maxWidth: 1080, shadow: 0.28 },
  secIdleNav:   { size: 26, bold: false, color: "rgba(255,255,255,0.72)",  align: "center", baseline: "middle", maxWidth: 940,  shadow: 0.28 },
  statusPill:   { fill: "rgba(255,255,255,0.16)", stroke: "rgba(255,255,255,0.30)", lineWidth: 1.5, radius: 18 },
  statusText:   { size: 24, bold: true,  color: "#ffffff",                 align: "center", baseline: "middle", maxWidth: 252 },
  barTrack:     { fill: "rgba(255,255,255,0.28)", radius: 6 },
  barFillPlay:  { fill: "rgba(255,255,255,0.96)", radius: 6 },
  barFillPause: { fill: "rgba(255,255,255,0.64)", radius: 6 },
  thumbPlay:    { fill: "#ffffff", radius: 8, glow: 8, glowColor: "rgba(255,255,255,0.42)" },
  thumbPause:   { fill: "rgba(255,255,255,0.82)", radius: 8 },
  timeLeft:     { size: 26, bold: true,  color: "rgba(255,255,255,0.92)",  align: "right",  baseline: "middle" },
  timeRight:    { size: 26, bold: true,  color: "rgba(255,255,255,0.92)",  align: "left",   baseline: "middle" },
  livePill:     { fill: "rgba(239,68,68,0.26)", stroke: "rgba(248,113,113,0.65)", lineWidth: 1.5, radius: 18 },
  liveDot:      { fill: "#ef4444" },
  liveText:     { size: 24, bold: true,  color: "#ffffff",                 align: "left",   baseline: "middle" }
};

/* ======================== 主题 1：全屏地图 · 原版信息框 ======================== */

function renderUltraNavBig(ctx, bus) {
  var sys = bus.sys || {};
  var nav = bus.nav || {};
  var conf = bus.conf || {};
  var acc = conf.accent ? conf.accent : "#22d3ee";

  ctx.clear(6, 10, 16, 1);

  if (sys.mapLive) {
    // 满屏绘制 CarPlay 实时地图（直达 y=639，绝不截断底边）
    ctx.drawMap(0, 0, 1920, 639, MAP_STYLES.mapOpt);
  } else {
    ctx.rect(0, 0, 1920, 639, MAP_STYLES.idleBg);
    // 严守全天候安全区 y=200..508：cy=354, r=132, lineWidth=16(hw=8), glow=14 -> 外沿 [200, 508]
    var cx = 960, cy = 354, r = 132;
    ctx.arc(cx, cy, r, 135, 405, MAP_STYLES.idleRingBg);
    var rf = clamp01((bus.rpm > 0 ? bus.rpm : 0) / 6800);
    MAP_STYLES.idleRingFg.color = (rf > 0.82) ? "#ef4444" : acc;
    ctx.arc(cx, cy, r, 135, 135 + 270 * rf, MAP_STYLES.idleRingFg);
    ctx.text(String(Math.round(bus.speed > 0 ? bus.speed : 0)), cx, cy + 16, MAP_STYLES.idleSpeed);
    MAP_STYLES.idleGear.color = acc;
    ctx.text("km/h  ·  " + safeGearText(bus), cx, cy + 58, MAP_STYLES.idleGear);
  }

  // 100% 沿用用户在 dash.conf / 8080 控制台配置的左右信息框与原版大字导航卡（严格互斥防重影）
  var navActive = (conf.nav_box === 2) || (conf.nav_box === 1 && !!nav.live);
  var navLeft = (conf.nav_side === "left");
  MAP_STYLES.navCardOpt.alpha = (typeof conf.alpha === "number") ? conf.alpha : 200;

  if (navActive && navLeft) {
    ctx.drawNavCard(5, 200, 295, 308, MAP_STYLES.navCardOpt);
  } else if (conf.show !== false) {
    ctx.drawDashBox(5, 200, 295, "left");
  }

  if (navActive && !navLeft) {
    ctx.drawNavCard(1620, 200, 295, 308, MAP_STYLES.navCardOpt);
  } else if (conf.r_show) {
    ctx.drawDashBox(1620, 200, 295, "right");
  }
}

/* ======================== 主题 2：苹果大封面黑胶音乐版 ======================== */

function renderUltraVinylMusic(ctx, bus, state) {
  var sys = bus.sys || {};
  var nav = bus.nav || {};
  var conf = bus.conf || {};
  var m = bus.media || {};
  var active = !!m.active;
  var playing = !!m.playing;
  var hasCover = !!m.hasCover;
  var navLive = !!nav.live;
  var rawTitle = m.title || "";
  var rawArtist = m.artist || "";
  var rawAlbum = m.album || "";
  var rawApp = m.app || "";
  var posMs = m.posMs > 0 ? m.posMs : 0;
  var durMs = m.durMs > 0 ? m.durMs : 0;
  var dt = (sys.dt > 0 && sys.dt < 0.25) ? sys.dt : (1 / 30);

  // 黑胶旋转角速度平滑过渡（播放时稳速 24°/s 优雅慢转，暂停时柔和刹停）
  if (typeof state.vinylDeg !== "number") state.vinylDeg = 0;
  if (typeof state.vinylVel !== "number") state.vinylVel = 0;
  if (typeof state.armBlend !== "number") state.armBlend = playing ? 1 : 0;

  var targetVel = playing ? 24.0 : 0.0;
  state.vinylVel += (targetVel - state.vinylVel) * Math.min(1.0, dt * 6.0);
  if (Math.abs(state.vinylVel) < 0.05 && !playing) state.vinylVel = 0;
  state.vinylDeg += state.vinylVel * dt;
  if (state.vinylDeg >= 360000) state.vinylDeg -= 360000;

  var targetArm = playing ? 1.0 : 0.0;
  state.armBlend += (targetArm - state.armBlend) * Math.min(1.0, dt * 5.0);

  ctx.clear(14, 22, 38, 1);

  // 1) 全屏恒定光学毛玻璃专辑封面背景（播放/暂停绝不突变明暗；无封面时绘制清爽深蓝渐变底）
  if (hasCover && typeof ctx.drawCoverBlur === "function") {
    ctx.drawCoverBlur(VINYL_STYLES.blurOpt);
  } else {
    ctx.rect(0, 0, 1920, 639, VINYL_STYLES.idleBg);
  }

  // 2) 左侧仅在「导航中」按需弹出原生大字导航信息卡；非导航零多余框，保持纯粹全屏黑胶视觉
  if (navLive) {
    VINYL_STYLES.navCardOpt.alpha = (typeof conf.alpha === "number") ? conf.alpha : 200;
    ctx.drawNavCard(5, 200, 295, 308, VINYL_STYLES.navCardOpt);
  }

  // 3) 右侧超大圆形黑胶旋转唱片（中心 cx=1580, cy=354, 外半径 148 -> 含光晕 y=200..516，完全避开顶栏与底右斜梯形）
  var cx = 1580, cy = 354;
  ctx.circle(cx, cy + 4, 148, VINYL_STYLES.discShadow);
  ctx.circle(cx, cy, 148, VINYL_STYLES.discBody);
  ctx.circle(cx, cy, 136, VINYL_STYLES.groove1);
  ctx.circle(cx, cy, 124, VINYL_STYLES.groove2);
  ctx.circle(cx, cy, 113, VINYL_STYLES.groove1);
  ctx.arc(cx, cy, 130, -52, -14, VINYL_STYLES.sheenArc);
  ctx.arc(cx, cy, 130, 128, 166, VINYL_STYLES.sheenArc);

  if (hasCover && typeof ctx.drawCover === "function") {
    VINYL_STYLES.coverSpin.rotationDeg = state.vinylDeg;
    ctx.drawCover(cx - 108, cy - 108, 216, 216, VINYL_STYLES.coverSpin);
  } else {
    ctx.circle(cx, cy, 108, VINYL_STYLES.coverEmpty);
    ctx.line(cx - 22, cy + 32, cx - 22, cy - 34, VINYL_STYLES.noteStem);
    ctx.line(cx + 30, cy + 20, cx + 30, cy - 44, VINYL_STYLES.noteStem);
    ctx.line(cx - 22, cy - 34, cx + 30, cy - 44, VINYL_STYLES.noteStem);
    ctx.circle(cx - 34, cy + 36, 15, VINYL_STYLES.noteHead);
    ctx.circle(cx + 18, cy + 24, 15, VINYL_STYLES.noteHead);
  }

  // 黑胶中心轴孔（压在旋转封面上方，增强实体唱片质感）
  ctx.circle(cx, cy, 18, VINYL_STYLES.spindleRing);
  ctx.circle(cx, cy, 6, VINYL_STYLES.spindlePin);

  // 极简黑胶唱臂（支点 x=1746, y=232；暂停 92° 停于盘外，播放 106° 精准落于沟槽环不压中心封面）
  var pivX = 1746, pivY = 232;
  var armRad = (92 + state.armBlend * 14) * Math.PI / 180;
  var armLen = 152;
  var tipX = pivX + Math.cos(armRad) * armLen;
  var tipY = pivY + Math.sin(armRad) * armLen;
  ctx.line(pivX, pivY, tipX, tipY, VINYL_STYLES.armRod);
  ctx.circle(pivX, pivY, 15, VINYL_STYLES.armPivotOut);
  ctx.circle(pivX, pivY, 6, VINYL_STYLES.armPivotIn);
  ctx.circle(tipX, tipY, 8, VINYL_STYLES.armHead);

  // 4) 大字歌词/歌名主舞台：未导航舒展居中（cx=760），导航中让位左导航卡（cx=866），全天候高于 ACC 区 y=495
  var midCx = navLive ? 866 : 760;
  var hasMediaText = (typeof ctx.drawMediaText === "function");

  if (!active && !rawTitle && !rawArtist && !hasCover) {
    var idlePri = navLive ? VINYL_STYLES.priIdleNav : VINYL_STYLES.priIdleWide;
    var idleSec = navLive ? VINYL_STYLES.secIdleNav : VINYL_STYLES.secIdleWide;
    if (hasMediaText) {
      ctx.drawMediaText(0, "等待播放音乐", midCx, 316, idlePri);
      ctx.drawMediaText(1, "打开 CarPlay 任意音乐 App 自动同步封面与歌词", midCx, 384, idleSec);
    } else {
      ctx.text("等待播放音乐", midCx, 316, idlePri);
      ctx.text("打开 CarPlay 任意音乐 App 自动同步封面与歌词", midCx, 384, idleSec);
    }
    return;
  }

  // 过滤音乐前奏无意义占位词条（作词：/ 作曲：/），兼容 ±3s 时长抖动与滚动歌词副行「歌名 — 歌手」
  var durSec = durMs > 0 ? Math.round(durMs / 1000) : 0;
  var baseKey = rawArtist + "|" + rawAlbum;
  var sameTrack = (state.musicBaseKey === baseKey) &&
    (durSec === 0 || state.musicDurSec === 0 || Math.abs(durSec - state.musicDurSec) <= 3);
  if (!sameTrack) {
    state.musicBaseKey = baseKey;
    state.musicDurSec = durSec;
    state.musicSongName = "";
    state.musicLastGoodTitle = "";
    state.musicLyricMode = false;
  } else if (durSec > 0 && state.musicDurSec === 0) {
    state.musicDurSec = durSec;
  }

  var priStr = rawTitle;
  var secStr = rawArtist;
  if (isJunkLyric(priStr)) {
    if (state.musicLastGoodTitle) {
      priStr = state.musicLastGoodTitle;
    } else if (state.musicSongName) {
      priStr = state.musicSongName;
    } else if (rawArtist) {
      var dotIdx = rawArtist.indexOf(" · ");
      if (dotIdx > 0) {
        priStr = rawArtist.substring(0, dotIdx).trim();
        secStr = rawArtist.substring(dotIdx + 3).trim();
      } else {
        var sepIdx = rawArtist.indexOf(" - ");
        if (sepIdx > 0) {
          priStr = rawArtist.substring(0, sepIdx).trim();
          secStr = rawArtist.substring(sepIdx + 3).trim();
        } else {
          priStr = rawArtist;
          secStr = rawAlbum || rawApp || "";
        }
      }
    } else {
      priStr = rawApp || "正在播放";
    }
  } else {
    if (!state.musicSongName) {
      state.musicSongName = priStr;
    } else if (priStr !== state.musicSongName) {
      state.musicLyricMode = true;
    }
    state.musicLastGoodTitle = priStr;
  }

  if (state.musicLyricMode && state.musicSongName && priStr !== state.musicSongName) {
    if (rawArtist && state.musicSongName.indexOf(rawArtist) < 0) {
      secStr = state.musicSongName + " — " + rawArtist;
    } else {
      secStr = state.musicSongName;
    }
  } else if (rawAlbum && secStr && secStr.indexOf("·") < 0 && rawAlbum !== priStr && secStr.indexOf(rawAlbum) < 0) {
    secStr = secStr + " · " + rawAlbum;
  } else if (!secStr && rawAlbum && rawAlbum !== priStr) {
    secStr = rawAlbum;
  } else if (!secStr && rawApp && rawApp !== priStr) {
    secStr = rawApp;
  }

  // 顶部极简状态胶囊（宽 280px > maxWidth 252px，字号 24px）
  var badgeText = !playing ? "已暂停" : (rawApp || "正在播放");
  ctx.rect(midCx - 140, 212, 280, 38, VINYL_STYLES.statusPill);
  ctx.text(badgeText, midCx, 231, VINYL_STYLES.statusText);

  // 主行超大歌词/歌名（56/52px）+ 副行歌手/专辑（32/30px）
  var priOpt = navLive ? VINYL_STYLES.priNav : VINYL_STYLES.priWide;
  var secOpt = navLive ? VINYL_STYLES.secNav : VINYL_STYLES.secWide;
  if (hasMediaText) {
    ctx.drawMediaText(0, priStr, midCx, 308, priOpt);
    if (secStr) ctx.drawMediaText(1, secStr, midCx, 378, secOpt);
  } else {
    ctx.text(priStr, midCx, 308, priOpt);
    if (secStr) ctx.text(secStr, midCx, 378, secOpt);
  }

  // 5) 苹果风格白色胶囊进度条 + 大字时间（barY=444，底边 y=462，距 ACC 遮挡区 y=495 留足 33px 呼吸缝）
  if (durMs > 0) {
    var barW = navLive ? 720 : 820;
    var barX = midCx - Math.floor(barW / 2);
    var barY = 444, barH = 12;
    var frac = clamp01(posMs / durMs);
    var fillW = barW * frac;
    if (fillW < barH) fillW = barH;

    ctx.rect(barX, barY, barW, barH, VINYL_STYLES.barTrack);
    ctx.rect(barX, barY, fillW, barH, playing ? VINYL_STYLES.barFillPlay : VINYL_STYLES.barFillPause);

    var thumbW = 28, thumbH = 16;
    var thumbX = barX + frac * (barW - thumbW);
    ctx.rect(thumbX, barY - 2, thumbW, thumbH, playing ? VINYL_STYLES.thumbPlay : VINYL_STYLES.thumbPause);

    var remMs = durMs - posMs;
    if (remMs < 0) remMs = 0;
    ctx.text(fmtMmSs(posMs, false), barX - 20, barY + 6, VINYL_STYLES.timeLeft);
    ctx.text(fmtMmSs(remMs, true),  barX + barW + 20, barY + 6, VINYL_STYLES.timeRight);
  } else if (playing) {
    ctx.rect(midCx - 66, 434, 132, 36, VINYL_STYLES.livePill);
    ctx.circle(midCx - 38, 452, 6, VINYL_STYLES.liveDot);
    ctx.text("LIVE", midCx - 20, 452, VINYL_STYLES.liveText);
  }
}

/* ======================== 导出 2 套 Ultra 双主题大字皮肤 ======================== */

const THEMES = [
  {
    id: "ultra_nav_big",
    name: "全屏地图 · 原版信息框",
    author: "touareg-cn-carplay-mods",
    version: "25.0",
    desc: "CarPlay 满屏地图，100% 保留用户在 dash.conf / 8080 配置的原版左右信息框与导航卡",
    shader: "",
    render: renderUltraNavBig
  },
  {
    id: "ultra_vinyl_music",
    name: "苹果大封面黑胶音乐版",
    author: "touareg-cn-carplay-mods",
    version: "25.0",
    desc: "恒定光学毛玻璃大封面 + 216px 圆形旋转黑胶唱片 + 56px 大字歌词与顶部状态胶囊（未导航零多余框，导航中左侧自动弹出原生导航卡）",
    shader: "",
    render: renderUltraVinylMusic
  }
];
