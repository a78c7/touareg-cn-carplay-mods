/*
 * ============================================================================
 * 途锐 MH2p 官方公开双主题皮肤：经典导航地图 + 旋转黑胶音乐（v25.0）
 * ============================================================================
 * 说明：
 *   - 皮肤 1（classic_nav_map）：全屏 CarPlay 实时导航地图 + 100% 沿用用户 dash.conf
 *     原版左右信息框与原版大字导航卡（严格互斥防重影）；断开 CarPlay 自动切换清爽大字纯仪表。
 *   - 皮肤 2（vinyl_music）：全屏专辑封面光学毛玻璃底 + 右侧旋转黑胶唱片 + 居中 56px 大字
 *     歌词与苹果风格胶囊进度条；未导航零多余框，导航中左侧自动弹出原生大字导航卡。
 *   - 方向盘 ▲/▼ 切皮肤，双击 OK 切换原车地图。自动展开越野仪表时，双击 OK 退出越野。
 *   - 提示：苹果 iAP2 媒体总线固有节拍下，CarPlay 实时歌词存在约 0.5 秒延迟属正常现象。
 *   - 安全与防闪设计：
 *       1) 播放 / 暂停全程锁定唯一恒定毛玻璃参数 blurOpt 与封面不透明度 alpha=1.0，
 *          彻底杜绝切歌/暂停瞬间背景明暗闪烁；
 *       2) 全部组件顶边 y>=200、进度条底边严格避开底部 ACC 扩展区 y>=495、字号均 >=24px；
 *       3) 所有绘制样式对象全局预分配，每帧零临时对象分配（零 GC 抖动）。
 * ============================================================================
 */

/* -------------------- 全局预分配样式表（零每帧 GC） -------------------- */

const CLASSIC_STYLES = {
  mapOpt:      { alpha: 1.0 },
  idleBg:      { fill: "#070c16", fill2: "#101b2e", gradDir: "v" },
  arcTrack:    { color: "rgba(148,163,184,0.18)", lineWidth: 16, cap: "round" },
  arcActive:   { color: "#22d3ee", lineWidth: 16, cap: "round", glow: 12, glowColor: "#22d3ee" },
  arcRed:      { color: "#ef4444", lineWidth: 16, cap: "round", glow: 14, glowColor: "#ef4444" },
  speedText:   { size: 92, bold: true, color: "#ffffff", align: "center", baseline: "middle" },
  subText:     { size: 26, bold: true, color: "#22d3ee", align: "center", baseline: "middle" }
};

const VINYL_STYLES = {
  /* 恒定光学毛玻璃与封面不透明度：播放/暂停绝不突变明暗，根治亮度闪烁 */
  blurOpt:       { alpha: 1.0, darken: 0.24, vignette: 0.22 },
  coverSpin:     { radius: 92, alpha: 1.0, borderWidth: 1.8, borderColor: "rgba(255,255,255,0.22)", rotationDeg: 0 },
  discShadow:    { fill: "rgba(0,0,0,0.46)" },
  discBody:      { fill: "#12151c", stroke: "rgba(255,255,255,0.18)", lineWidth: 2 },
  grooveOuter:   { stroke: "rgba(255,255,255,0.08)", lineWidth: 1.2 },
  grooveMid:     { stroke: "rgba(255,255,255,0.06)", lineWidth: 1.0 },
  grooveInner:   { stroke: "rgba(255,255,255,0.08)", lineWidth: 1.2 },
  sheenArc:      { color: "rgba(255,255,255,0.10)", lineWidth: 18, cap: "round" },
  coverEmpty:    { fill: "rgba(255,255,255,0.09)", stroke: "rgba(255,255,255,0.20)", lineWidth: 1.5 },
  noteHead:      { fill: "rgba(255,255,255,0.42)" },
  noteStem:      { color: "rgba(255,255,255,0.42)", lineWidth: 6 },
  spindleRing:   { fill: "#101319", stroke: "rgba(255,255,255,0.38)", lineWidth: 2 },
  spindlePin:    { fill: "#e2e8f0" },
  armPivot:      { fill: "#1e2430", stroke: "rgba(255,255,255,0.34)", lineWidth: 2 },
  armPivotDot:   { fill: "#cbd5e1" },
  armShaft:      { color: "rgba(226,232,240,0.82)", lineWidth: 5 },
  armHead:       { color: "#f8fafc", lineWidth: 8 },
  priText:       { size: 56, bold: true,  color: "#ffffff",                align: "center", baseline: "middle", maxWidth: 960, shadow: 0.45 },
  priIdle:       { size: 46, bold: true,  color: "rgba(255,255,255,0.88)", align: "center", baseline: "middle", maxWidth: 920, shadow: 0.36 },
  secText:       { size: 28, bold: false, color: "rgba(255,255,255,0.82)", align: "center", baseline: "middle", maxWidth: 920, shadow: 0.34 },
  secIdle:       { size: 26, bold: false, color: "rgba(255,255,255,0.58)", align: "center", baseline: "middle", maxWidth: 920, shadow: 0.26 },
  barTrack:      { fill: "rgba(255,255,255,0.28)", radius: 6 },
  barFill:       { fill: "rgba(255,255,255,0.94)", radius: 6 },
  barFillPause:  { fill: "rgba(255,255,255,0.68)", radius: 6 },
  thumb:         { fill: "#ffffff", radius: 8, glow: 6, glowColor: "rgba(255,255,255,0.32)" },
  thumbPause:    { fill: "rgba(255,255,255,0.86)", radius: 8 },
  timeLeft:      { size: 24, bold: false, color: "rgba(255,255,255,0.84)", align: "right",  baseline: "middle" },
  timeRight:     { size: 24, bold: false, color: "rgba(255,255,255,0.84)", align: "left",   baseline: "middle" },
  livePill:      { fill: "rgba(255,255,255,0.14)", stroke: "rgba(255,255,255,0.26)", lineWidth: 1.2, radius: 18 },
  liveDot:       { fill: "#ff3b30" },
  liveText:      { size: 24, bold: true,  color: "rgba(255,255,255,0.92)", align: "left",   baseline: "middle" }
};

/* 过滤汽水/QQ/网易云/酷狗歌曲前奏常见无效歌词占位行 */
const VINYL_JUNK_RE = /^(作词|作曲|编曲|制作人|制作|混音|词|曲|和声|吉他|贝斯|鼓|录音|母带|出品|发行|监制|统筹|OP|SP)\s*[:：]\s*([/\\\-—_无空]*)\s*$/i;

function vinylIsJunkTitle(s) {
  if (!s) return true;
  var t = s.trim();
  if (!t || t === "/" || t === "-" || t === "—" || t === "···" || t === "...") return true;
  return VINYL_JUNK_RE.test(t);
}

function vinylFormatTime(ms, isRemain) {
  if (!(ms >= 0)) ms = 0;
  var sec = Math.floor(ms / 1000);
  var m = Math.floor(sec / 60);
  var s = sec % 60;
  var str = m + ":" + (s < 10 ? "0" : "") + s;
  return isRemain ? ("-" + str) : str;
}

const THEMES = [
  /* ======================== 主题 1：经典全屏导航地图 ======================== */
  {
    id: "classic_nav_map",
    name: "经典导航地图",
    author: "touareg-cn-carplay-mods",
    version: "25.0",
    desc: "全屏 CarPlay 导航地图 + 100% 沿用 dash.conf 原版左右信息框与大字导航卡，断流自动切清爽大字仪表",
    shader: "",
    render: function (ctx, bus, state) {
      var sys = bus.sys || {};
      var conf = bus.conf || {};
      var nav = bus.nav || {};
      var acc = conf.accent || "#22d3ee";

      ctx.clear(6, 10, 16, 1);

      if (sys.mapLive) {
        ctx.drawMap(0, 0, 1920, 639, CLASSIC_STYLES.mapOpt);
      } else {
        /* 断开 CarPlay 时切换清爽大字纯仪表（严格落在 y=200..494 全天候安全区） */
        ctx.rect(0, 0, 1920, 639, CLASSIC_STYLES.idleBg);
        var cx = 960, cy = 352, R = 142;
        var rpmVal = bus.rpm > 0 ? bus.rpm : 0;
        var rpmFrac = rpmVal / 6800;
        if (rpmFrac < 0) rpmFrac = 0;
        if (rpmFrac > 1) rpmFrac = 1;

        if (CLASSIC_STYLES.arcActive.color !== acc) {
          CLASSIC_STYLES.arcActive.color = acc;
          CLASSIC_STYLES.arcActive.glowColor = acc;
          CLASSIC_STYLES.subText.color = acc;
        }
        ctx.arc(cx, cy, R, 135, 405, CLASSIC_STYLES.arcTrack);
        if (rpmFrac > 0.005) {
          ctx.arc(cx, cy, R, 135, 135 + 270 * rpmFrac,
                  rpmFrac > 0.82 ? CLASSIC_STYLES.arcRed : CLASSIC_STYLES.arcActive);
        }
        ctx.text(String(Math.round(bus.speed || 0)), cx, cy - 8, CLASSIC_STYLES.speedText);
        ctx.text("km/h · " + (bus.gear || "-") + " · " + Math.round(rpmVal) + " rpm",
                 cx, cy + 56, CLASSIC_STYLES.subText);
      }

      /* 左右信息框与大字导航卡严格互斥防重影，100% 沿用 dash.conf 配置 */
      var navActive = (conf.nav_box === 2) || (conf.nav_box === 1 && !!nav.live);
      var navLeft = (conf.nav_side === "left");

      if (navActive && navLeft) {
        ctx.drawNavCard(5, 200, 295, 308);
      } else if (conf.show !== false) {
        ctx.drawDashBox(5, 200, 295, "left");
      }

      if (navActive && !navLeft) {
        ctx.drawNavCard(1620, 200, 295, 308);
      } else if (conf.r_show) {
        ctx.drawDashBox(1620, 200, 295, "right");
      }
    }
  },

  /* ======================== 主题 2：旋转黑胶唱片音乐 ======================== */
  {
    id: "vinyl_music",
    name: "黑胶唱片音乐",
    author: "touareg-cn-carplay-mods",
    version: "25.0",
    desc: "旋转黑胶唱片 + 恒定光学毛玻璃底 + 居中 56px 大字歌词 + 苹果胶囊进度条（约 0.5 秒歌词延迟），导航时左侧自动弹原生导航卡",
    shader: "",
    render: function (ctx, bus, state) {
      var m = bus.media || {};
      var sys = bus.sys || {};
      var nav = bus.nav || {};
      var active = !!m.active;
      var playing = !!m.playing;
      var hasCover = !!m.hasCover;
      var rawTitle = m.title || "";
      var rawArtist = m.artist || "";
      var rawAlbum = m.album || "";
      var rawApp = m.app || "";
      var posMs = m.posMs > 0 ? m.posMs : 0;
      var durMs = m.durMs > 0 ? m.durMs : 0;
      var dt = sys.dt > 0 ? sys.dt : 0.033;
      if (dt > 0.1) dt = 0.1;

      ctx.clear(10, 12, 18, 1);

      /* 1) 全屏恒定光学毛玻璃底（播放/暂停绝不改 darken/vignette，零亮度闪烁） */
      if (typeof ctx.drawCoverBlur === "function") {
        ctx.drawCoverBlur(VINYL_STYLES.blurOpt);
      }

      /* 2) 未导航零多余框；导航中左侧安全区（x=5..300, y=200..508）自动弹出原生大字导航卡 */
      if (nav.live && typeof ctx.drawNavCard === "function") {
        ctx.drawNavCard(5, 200, 295, 308);
      }

      /* 3) 右侧旋转黑胶唱片（中心 1620, 354，外径 296 -> y=206..502 严守安全区） */
      var vx = 1620, vy = 354, discR = 148, covR = 92;
      if (typeof state.vinylDeg !== "number") state.vinylDeg = 0;
      if (typeof state.vinylVel !== "number") state.vinylVel = 0;
      if (typeof state.armBlend !== "number") state.armBlend = 0;

      var targetVel = (active && playing) ? 36.0 : 0.0;
      var velRate = dt * 6.0;
      if (velRate > 1.0) velRate = 1.0;
      state.vinylVel += (targetVel - state.vinylVel) * velRate;
      if (state.vinylVel < 0.05 && targetVel === 0.0) state.vinylVel = 0.0;
      state.vinylDeg += state.vinylVel * dt;
      if (state.vinylDeg >= 360000.0) state.vinylDeg -= 360000.0;

      var targetArm = (active && playing) ? 1.0 : 0.0;
      state.armBlend += (targetArm - state.armBlend) * velRate;

      /* 唱片底影 + 哑光黑胶盘身 + 同心纹路 + 柔和高光弧 */
      ctx.circle(vx, vy + 6, discR + 4, VINYL_STYLES.discShadow);
      ctx.circle(vx, vy, discR, VINYL_STYLES.discBody);
      ctx.circle(vx, vy, 136, VINYL_STYLES.grooveOuter);
      ctx.circle(vx, vy, 122, VINYL_STYLES.grooveMid);
      ctx.circle(vx, vy, 108, VINYL_STYLES.grooveInner);
      ctx.arc(vx, vy, 124, -52, -16, VINYL_STYLES.sheenArc);
      ctx.arc(vx, vy, 124, 128, 164, VINYL_STYLES.sheenArc);

      /* 中央旋转圆形专辑封面（恒定 alpha=1.0，零暂停闪烁） */
      if (hasCover && typeof ctx.drawCover === "function") {
        VINYL_STYLES.coverSpin.rotationDeg = state.vinylDeg;
        ctx.drawCover(vx - covR, vy - covR, covR * 2, covR * 2, VINYL_STYLES.coverSpin);
      } else {
        ctx.circle(vx, vy, covR, VINYL_STYLES.coverEmpty);
        ctx.line(vx - 16, vy + 24, vx - 16, vy - 26, VINYL_STYLES.noteStem);
        ctx.line(vx + 24, vy + 16, vx + 24, vy - 34, VINYL_STYLES.noteStem);
        ctx.line(vx - 16, vy - 26, vx + 24, vy - 34, VINYL_STYLES.noteStem);
        ctx.circle(vx - 26, vy + 26, 11, VINYL_STYLES.noteHead);
        ctx.circle(vx + 14, vy + 18, 11, VINYL_STYLES.noteHead);
      }

      /* 中心轴孔与唱臂（坐标全部落在 y=220..420 安全区内） */
      ctx.circle(vx, vy, 14, VINYL_STYLES.spindleRing);
      ctx.circle(vx, vy, 5.5, VINYL_STYLES.spindlePin);

      var pivX = 1766, pivY = 232;
      var elbowX = 1742 - state.armBlend * 18;
      var elbowY = 342 + state.armBlend * 10;
      var tipX = 1726 - state.armBlend * 32;
      var tipY = 376 + state.armBlend * 18;
      ctx.line(pivX, pivY, elbowX, elbowY, VINYL_STYLES.armShaft);
      ctx.line(elbowX, elbowY, tipX, tipY, VINYL_STYLES.armHead);
      ctx.circle(pivX, pivY, 13, VINYL_STYLES.armPivot);
      ctx.circle(pivX, pivY, 5, VINYL_STYLES.armPivotDot);

      /* 4) 中央大字歌词与曲目信息（cx=875，严格留白避开左侧导航卡 x<=300 与右侧唱片 x>=1472） */
      var textCx = 875;
      var hasDrawMediaText = (typeof ctx.drawMediaText === "function");

      if (!active && !rawTitle && !rawArtist && !hasCover) {
        if (hasDrawMediaText) {
          ctx.drawMediaText(0, "黑胶音乐待机中", textCx, 318, VINYL_STYLES.priIdle);
          ctx.drawMediaText(1, "播放 CarPlay 音乐后自动旋转唱片并同步歌词", textCx, 386, VINYL_STYLES.secIdle);
        } else {
          ctx.text("黑胶音乐待机中", textCx, 318, VINYL_STYLES.priIdle);
          ctx.text("播放 CarPlay 音乐后自动旋转唱片并同步歌词", textCx, 386, VINYL_STYLES.secIdle);
        }
        return;
      }

      /* 智能过滤无效前奏占位行，兼容 ±3s 时长抖动与滚动歌词副行「歌名 — 歌手」 */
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
      if (vinylIsJunkTitle(priStr)) {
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
        secStr = secStr + " — " + rawAlbum;
      } else if (!secStr && rawAlbum && rawAlbum !== priStr) {
        secStr = rawAlbum;
      } else if (!secStr && rawApp && rawApp !== priStr) {
        secStr = rawApp;
      }

      var hasBar = (durMs > 0);
      var priY = hasBar ? 298 : 326;
      var secY = hasBar ? 372 : 400;

      if (hasDrawMediaText) {
        ctx.drawMediaText(0, priStr, textCx, priY, VINYL_STYLES.priText);
        if (secStr) ctx.drawMediaText(1, secStr, textCx, secY, VINYL_STYLES.secText);
      } else {
        ctx.text(priStr, textCx, priY, VINYL_STYLES.priText);
        if (secStr) ctx.text(secStr, textCx, secY, VINYL_STYLES.secText);
      }

      /* 5) 苹果风格横向白色胶囊进度条（底边 y=458，时间字底边 y=464，严格避开 ACC 区 y>=495） */
      if (hasBar) {
        var barX = 520, barY = 446, barW = 710, barH = 12;
        var frac = posMs / durMs;
        if (frac < 0) frac = 0;
        if (frac > 1) frac = 1;
        var fillW = barW * frac;
        if (fillW < barH) fillW = barH;

        ctx.rect(barX, barY, barW, barH, VINYL_STYLES.barTrack);
        ctx.rect(barX, barY, fillW, barH, playing ? VINYL_STYLES.barFill : VINYL_STYLES.barFillPause);

        var thumbW = 30, thumbH = 16;
        var thumbX = barX + frac * (barW - thumbW);
        ctx.rect(thumbX, barY - 2, thumbW, thumbH, playing ? VINYL_STYLES.thumb : VINYL_STYLES.thumbPause);

        var remMs = durMs - posMs;
        if (remMs < 0) remMs = 0;
        ctx.text(vinylFormatTime(posMs, false), barX - 18, barY + 6, VINYL_STYLES.timeLeft);
        ctx.text(vinylFormatTime(remMs, true),  barX + barW + 18, barY + 6, VINYL_STYLES.timeRight);
      } else if (playing) {
        ctx.rect(textCx - 58, 434, 116, 36, VINYL_STYLES.livePill);
        ctx.circle(textCx - 34, 452, 5.5, VINYL_STYLES.liveDot);
        ctx.text("LIVE", textCx - 18, 452, VINYL_STYLES.liveText);
      }
    }
  }
];
