/*
 * ============================================================================
 * 独立最小示例皮肤：苹果 CarPlay 风格毛玻璃音乐模式（Standalone Demo）
 * ============================================================================
 * 用途：
 *   - 供车主与 AI 直接参考 bus.media.* 数据总线与 3 个媒体渲染原语的正确写法：
 *       1) ctx.drawCoverBlur({ alpha, darken, vignette })
 *       2) ctx.drawCover(x, y, w, h, { radius, alpha, borderWidth, borderColor })
 *       3) ctx.drawMediaText(slot, str, x, y, { size, bold, color, align, baseline, maxWidth, shadow })
 *   - 可直接替换 my_theme.js 或作为 THEMES[] 里的独立皮肤项接入。
 *   - 画布坐标严格避开途锐 12 寸仪表原车顶栏与车道指引扩展带（y=0..190，全部组件顶边对齐 y>=200）、
 *     底左右挡位/车速斜梯形（y>=518）与底部正中 ACC 扩展区（y>=495）。
 *   - 通吃汽水音乐 / QQ 音乐 / 网易云音乐 / 酷狗音乐 / Apple Music / 电台 LIVE 流。
 * ============================================================================
 */

const THEME = {
  id: "apple_carplay_music_demo",
  name: "苹果毛玻璃音乐模式 (独立示例)",
  author: "Community Contribution (for touareg-cn-carplay-mods)",
  version: "1.1",
  desc: "苹果 CarPlay 风格毛玻璃播放页：实时专辑封面模糊底 + 实时歌词 + 胶囊进度条",
  shader: ""
};

/* 预分配样式对象（零每帧 GC 分配） */
const MUSIC_STYLES = {
  blurOpt:      { alpha: 1.0, darken: 0.24, vignette: 0.22 },
  blurPaused:   { alpha: 1.0, darken: 0.34, vignette: 0.28 },
  coverShadow:  { fill: "rgba(0,0,0,0.42)", radius: 24, glow: 28, glowColor: "rgba(0,0,0,0.52)" },
  coverOpt:     { radius: 22, alpha: 1.0, borderWidth: 1.2, borderColor: "rgba(255,255,255,0.18)" },
  coverPaused:  { radius: 22, alpha: 0.88, borderWidth: 1.2, borderColor: "rgba(255,255,255,0.14)" },
  coverEmpty:   { fill: "rgba(255,255,255,0.08)", fill2: "rgba(255,255,255,0.04)", gradDir: "v", stroke: "rgba(255,255,255,0.16)", lineWidth: 1.2, radius: 22 },
  noteHead:     { fill: "rgba(255,255,255,0.34)" },
  noteStem:     { color: "rgba(255,255,255,0.34)", lineWidth: 7 },
  priText:      { size: 46, bold: true,  color: "#ffffff",                 align: "center", baseline: "middle", maxWidth: 850, shadow: 0.44 },
  priIdle:      { size: 42, bold: true,  color: "rgba(255,255,255,0.88)",  align: "center", baseline: "middle", maxWidth: 820, shadow: 0.36 },
  secText:      { size: 28, bold: false, color: "rgba(255,255,255,0.78)",  align: "center", baseline: "middle", maxWidth: 820, shadow: 0.34 },
  secIdle:      { size: 24, bold: false, color: "rgba(255,255,255,0.54)",  align: "center", baseline: "middle", maxWidth: 820, shadow: 0.25 },
  barTrack:     { fill: "rgba(255,255,255,0.28)", radius: 5.5 },
  barFill:      { fill: "rgba(255,255,255,0.92)", radius: 5.5 },
  barFillPause: { fill: "rgba(255,255,255,0.62)", radius: 5.5 },
  thumb:        { fill: "#ffffff", radius: 7.5, glow: 6, glowColor: "rgba(255,255,255,0.34)" },
  thumbPause:   { fill: "rgba(255,255,255,0.82)", radius: 7.5 },
  timeLeft:     { size: 22, bold: false, color: "rgba(255,255,255,0.82)",  align: "right",  baseline: "middle" },
  timeRight:    { size: 22, bold: false, color: "rgba(255,255,255,0.82)",  align: "left",   baseline: "middle" },
  livePill:     { fill: "rgba(255,255,255,0.14)", stroke: "rgba(255,255,255,0.24)", lineWidth: 1.0, radius: 14 },
  liveDot:      { fill: "#ff3b30" },
  liveText:     { size: 18, bold: true,  color: "rgba(255,255,255,0.88)",  align: "left",   baseline: "middle" }
};

/* 过滤汽水/QQ/网易云歌曲前奏常见无效歌词占位行（如「作词：/」「作曲：/」「/」「-」） */
const MUSIC_JUNK_RE = /^(作词|作曲|编曲|制作人|制作|混音|词|曲|和声|吉他|贝斯|鼓|录音|母带|出品|发行|监制|统筹|OP|SP)\s*[:：]\s*([/\\\-—_无空]*)\s*$/i;

function musicIsJunkTitle(s) {
  if (!s) return true;
  var t = s.trim();
  if (!t || t === "/" || t === "-" || t === "—" || t === "···" || t === "...") return true;
  return MUSIC_JUNK_RE.test(t);
}

function musicFormatTime(ms, isRemain) {
  if (!(ms >= 0)) ms = 0;
  var sec = Math.floor(ms / 1000);
  var m = Math.floor(sec / 60);
  var s = sec % 60;
  var str = m + ":" + (s < 10 ? "0" : "") + s;
  return isRemain ? ("-" + str) : str;
}

function render(ctx, bus, state) {
  var m = bus.media || {};
  var active = !!m.active;
  var playing = !!m.playing;
  var hasCover = !!m.hasCover;
  var rawTitle = m.title || "";
  var rawArtist = m.artist || "";
  var rawAlbum = m.album || "";
  var rawApp = m.app || "";
  var posMs = m.posMs > 0 ? m.posMs : 0;
  var durMs = m.durMs > 0 ? m.durMs : 0;

  ctx.clear(10, 12, 18, 1);

  // 1) 全屏苹果光学毛玻璃封面背景（自带 0.65s 切歌叠化 + 左侧柔暗可读性蒙版）
  if (typeof ctx.drawCoverBlur === "function") {
    ctx.drawCoverBlur((active && !playing) ? MUSIC_STYLES.blurPaused : MUSIC_STYLES.blurOpt);
  }

  // 2) 右侧高清圆角方形专辑封面（x=1236, y=200, 308x308：严格落在全天候安全区 y=200..508，避开顶栏/车道扩展带与底右斜梯形）
  var covX = 1236, covY = 200, covS = 308;
  ctx.rect(covX, covY + 8, covS, covS, MUSIC_STYLES.coverShadow);
  if (hasCover && typeof ctx.drawCover === "function") {
    ctx.drawCover(covX, covY, covS, covS, (active && !playing) ? MUSIC_STYLES.coverPaused : MUSIC_STYLES.coverOpt);
  } else {
    ctx.rect(covX, covY, covS, covS, MUSIC_STYLES.coverEmpty);
    var nx = covX + covS * 0.5, ny = covY + covS * 0.5;
    ctx.line(nx - 24, ny + 38, nx - 24, ny - 36, MUSIC_STYLES.noteStem);
    ctx.line(nx + 34, ny + 26, nx + 34, ny - 46, MUSIC_STYLES.noteStem);
    ctx.line(nx - 24, ny - 36, nx + 34, ny - 46, MUSIC_STYLES.noteStem);
    ctx.circle(nx - 38, ny + 42, 16, MUSIC_STYLES.noteHead);
    ctx.circle(nx + 20, ny + 30, 16, MUSIC_STYLES.noteHead);
  }

  // 3) 左侧核心信息区（水平中心 cx=742，宽度 850px，垂直与 y=200..508 封面居中对齐）
  var leftCx = 742;
  var hasDrawMediaText = (typeof ctx.drawMediaText === "function");

  if (!active && !rawTitle && !rawArtist && !hasCover) {
    if (hasDrawMediaText) {
      ctx.drawMediaText(0, "未在播放", leftCx, 324, MUSIC_STYLES.priIdle);
      ctx.drawMediaText(1, "播放 CarPlay 音乐后自动同步封面与歌词", leftCx, 384, MUSIC_STYLES.secIdle);
    } else {
      ctx.text("未在播放", leftCx, 334, MUSIC_STYLES.priIdle);
    }
    return;
  }

  // 智能多 App 格式化 + 无效歌词行过滤（兼容 汽水 / QQ / 网易云 / 酷狗 / Apple Music / Spotify）
  var trackKey = rawArtist + "|" + rawAlbum + "|" + Math.round(durMs / 1000);
  if (state.musicTrackKey !== trackKey) {
    state.musicTrackKey = trackKey;
    state.musicLastGoodTitle = "";
  }

  var priStr = rawTitle;
  var secStr = rawArtist;

  if (musicIsJunkTitle(priStr)) {
    if (state.musicLastGoodTitle) {
      priStr = state.musicLastGoodTitle;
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
    state.musicLastGoodTitle = priStr;
  }

  if (rawAlbum && secStr && secStr.indexOf("·") < 0 && rawAlbum !== priStr && secStr.indexOf(rawAlbum) < 0) {
    secStr = secStr + " — " + rawAlbum;
  } else if (!secStr && rawAlbum && rawAlbum !== priStr) {
    secStr = rawAlbum;
  } else if (!secStr && rawApp && rawApp !== priStr) {
    secStr = rawApp;
  }

  var hasBar = (durMs > 0);
  var priY = hasBar ? 304 : 330;
  var secY = hasBar ? 364 : 390;

  if (hasDrawMediaText) {
    ctx.drawMediaText(0, priStr, leftCx, priY, MUSIC_STYLES.priText);
    if (secStr) ctx.drawMediaText(1, secStr, leftCx, secY, MUSIC_STYLES.secText);
  } else {
    ctx.text(priStr, leftCx, priY, MUSIC_STYLES.priText);
    if (secStr) ctx.text(secStr, leftCx, secY, MUSIC_STYLES.secText);
  }

  // 4) 苹果风格横向白色胶囊进度条 +「已播 / -剩余」（底边 y=465 严格避开 ACC 扩展区 y>=495；电台流 dur=0 自动切换 LIVE 标识）
  if (hasBar) {
    var barX = 416, barY = 454, barW = 652, barH = 11;
    var frac = posMs / durMs;
    if (frac < 0) frac = 0;
    if (frac > 1) frac = 1;
    var fillW = barW * frac;
    if (fillW < barH) fillW = barH;

    ctx.rect(barX, barY, barW, barH, MUSIC_STYLES.barTrack);
    ctx.rect(barX, barY, fillW, barH, playing ? MUSIC_STYLES.barFill : MUSIC_STYLES.barFillPause);

    var thumbW = 28, thumbH = 15;
    var thumbX = barX + frac * (barW - thumbW);
    ctx.rect(thumbX, barY - 2, thumbW, thumbH, playing ? MUSIC_STYLES.thumb : MUSIC_STYLES.thumbPause);

    var remMs = durMs - posMs;
    if (remMs < 0) remMs = 0;
    ctx.text(musicFormatTime(posMs, false), barX - 18, barY + 5.5, MUSIC_STYLES.timeLeft);
    ctx.text(musicFormatTime(remMs, true),  barX + barW + 18, barY + 5.5, MUSIC_STYLES.timeRight);
  } else if (playing) {
    ctx.rect(leftCx - 48, 442, 96, 28, MUSIC_STYLES.livePill);
    ctx.circle(leftCx - 28, 456, 4.5, MUSIC_STYLES.liveDot);
    ctx.text("LIVE", leftCx - 14, 456, MUSIC_STYLES.liveText);
  }
}
