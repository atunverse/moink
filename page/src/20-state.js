/* ==================================================================
   20-state.js —— DOM 句柄 / 配置持久化 / 载入迁移
   ================================================================== */
/* ---------- DOM 句柄 ----------
   这一行之后才开始碰 DOM；上面的 10~13 是纯函数段（smoke 会单独抽出来跑）。 */
var $ = function(id){ return document.getElementById(id); };
/* 禁止 Safari 放大整页；裁剪区的图片缩放仍由 Cropper 处理。 */
function stopViewportGesture(e){ e.preventDefault(); }
document.addEventListener("gesturestart", stopViewportGesture, { passive:false });
document.addEventListener("gesturechange", stopViewportGesture, { passive:false });
var fileEl = $("file"), coreEl = $("core"), dmodeEl = $("dmode");
var levelsEl = $("levels"), spaceEl = $("space");
var cropImgEl = $("cropImg"), objLayerEl = $("objLayer"), prevWrapEl = $("prevWrap");
var prevEl = $("prev"), goEl = $("go"), goOnlyEl = $("goOnly"), msgEl = $("msg");
var barEl = $("bar"), fillEl = $("fill"), statHintEl = $("stathint");
var txtEl = $("txt");
var workLoadingEl = $("workLoading"), workLoadingTextEl = $("workLoadingText");

function showWorkLoading(text){
  workLoadingTextEl.textContent = text || "正在处理…";
  workLoadingEl.classList.add("show");
  document.body.classList.add("workLocked");
  workLoadingEl.setAttribute("aria-hidden", "false");
}
function updateWorkLoading(text){ workLoadingTextEl.textContent = text; }
function hideWorkLoading(){
  workLoadingEl.classList.remove("show");
  document.body.classList.remove("workLocked");
  workLoadingEl.setAttribute("aria-hidden", "true");
}
/* 同步 Canvas 计算会占满主线程；跨过两个动画帧，确保 loading 已经真正绘制到屏幕。 */
function afterLoadingPaint(fn){
  requestAnimationFrame(function(){ requestAnimationFrame(fn); });
}

var captivePage = /(?:^|[?&])moink_captive=1(?:&|$)/.test(location.search);

var cfg = Object.assign({}, DEF);
var img = null;
var curRot = 0;   /* 取景框角度（-45..45），只转框不转照片 */
var previewTimer = null, previewBusy = false, previewWant = null;
var previewOK = false;   /* 图像管线离线跑通标记：预览成功才允许上传（用户要求：先离线跑通再 OTA） */
/* 裸页面以 file:// 打开（未注入 MOINK_BASE）= 纯本地预览：
   渲染/裁剪可用，但 API 全部不可达——上传类操作给出明确提示而非「net」。 */
var LOCAL_PREVIEW = (location.protocol === "file:" && !BASE);

var _msgTmr = 0;
/* hold > 0 时到点自动清空 —— 成功回执（「预览就绪」）没必要时时压在照片上 */
function msg(s, cls, hold){
  if (_msgTmr){ clearTimeout(_msgTmr); _msgTmr = 0; }
  msgEl.textContent = s; msgEl.className = cls || "";
  var line = document.getElementById("statusLine");
  if (line) line.classList.toggle("hid", !s);
  if (s && hold){
    _msgTmr = setTimeout(function(){
      _msgTmr = 0;
      msgEl.textContent = ""; msgEl.className = "";
      if (line) line.classList.add("hid");
    }, hold);
  }
}

/* ---------- 统一的「人话」错误文案 ----------
   固件回的是英文短句（bad gpio preset / size mismatch / remote disabled…），
   JS 抛的是 TypeError。原样甩给用户等于没说 —— 典型就是撞锁时只显示
   「上传失败：busy」。这里统一翻成「能照着做」的中文，原文只进控制台。
   顺序有意义：先匹配具体短语，再按 HTTP 状态兜底。 */
var ERR_MAP = [
  ["frame buffer in use",    "设备正在刷屏，请等 5 秒再试"],
  ["size mismatch",          "数据长度不对：请刷新页面后重新上传"],
  ["bad thumb",              "缩略图异常：请刷新页面后重试"],
  ["remote disabled",        "还没配置远程图槽（设备设置 → 远程图槽）"],
  ["remote upload failed",   "上传到远程服务器失败：请检查地址、账号与目录权限"],
  ["bad gpio preset",        "接法档位无效：请重新选择"],
  ["invalid pin map",        "引脚设置不合法（有重复或超出范围）"],
  ["custom pins incomplete", "自定义引脚没填完"],
  ["url too long",           "地址太长（超过 192 字符）"],
  ["auth too long",          "账号或密码太长"],
  ["missing ssid",           "请先填 WiFi 名称"],
  ["bad ssid",               "WiFi 名称不合法（不能为空或过长）"],
  ["bad idx",                "这个网络已经不在了，请刷新列表"],
  ["wifi not in sta mode",   "设备当前不是联网模式，无法扫描"],
  ["scan failed",            "扫描失败：请靠近路由器再试"],
  ["no mem",                 "设备资源不足：请重启设备后再试"],
  ["clear failed",           "清理失败：请重试"],
  ["carousel full",          "轮播已满 8 张：请先删除或清空"],
  ["bad action",             "这个操作当前固件不支持"],
  ["no action",              "没有要改的内容"],
  ["busy",                   "设备正忙（可能在刷屏），请等几秒再试"]
];

/* 把「HTTP 状态 + 响应体」翻成一句人话。x 可以是 {status,text|body} 或纯文本。 */
function errText(x, what){
  what = what || "操作";
  var raw = "", code = 0;
  if (x && typeof x === "object"){
    raw  = String(x.body || x.text || x.responseText || "");
    code = +x.status || 0;
  } else {
    raw = String(x || "");
  }
  var low = raw.toLowerCase();
  for (var i = 0; i < ERR_MAP.length; i++){
    if (low.indexOf(ERR_MAP[i][0]) >= 0) return ERR_MAP[i][1];
  }
  if (code === 404) return what + "失败：设备上没有这个接口，固件可能过旧，请用 USB 线刷升级";
  if (code === 503) return what + "失败：设备正忙，请等几秒再试";
  if (code === 500) return what + "失败：设备内部错误，请重试；反复出现请重启设备";
  if (code >= 500)  return what + "失败：设备异常（HTTP " + code + "），请重试";
  if (code >= 400)  return what + "失败：参数不对（HTTP " + code + "），请刷新页面重试";
  return raw ? (what + "失败，请重试") : (what + "失败");
}

/* fetch 失败时 e.message 是英文（Failed to fetch / Unexpected token…），
   而自己 throw 的已经是 errText 翻好的中文 —— 这里按「有没有中文」分流，
   保证英文短路信息不会漏到界面上。 */
function failText(e, what){
  what = what || "操作";
  var m = String((e && e.message) || e || "");
  if (/[\u4e00-\u9fa5]/.test(m)) return m;
  if (/JSON|Unexpected token|parse/i.test(m))
    return what + "失败：设备返回的数据不完整，请刷新页面重试";
  if (/NetworkError|Failed to fetch|Load failed|network/i.test(m))
    return what + "失败：连不上设备，请确认已连接 MoInk 热点";
  if (/Timeout|timed out/i.test(m)) return what + "失败：超时，请重试";
  return what + "失败，请重试";
}

/* JS 异常（多半是 canvas / 图片解码）：只说用户能做什么，原文进控制台。 */
function jsErrText(e, what){
  what = what || "处理";
  if (window.console && window.console.warn) console.warn("[moink] " + what + "失败", e);
  var m = String((e && e.message) || "");
  if (/memory|allocation|too large|Invalid array/i.test(m))
    return what + "失败：图片太大，换一张小一点的";
  if (/tainted|SecurityError|insecure/i.test(m))
    return what + "失败：图片受安全限制，请重新选择";
  return what + "失败，请重试；反复出现就换一张图或刷新页面";
}

var LS_KEY = "moink.cfg4";
var LS_KEY_OLD = "einkframe.cfg4";
/* R1.4.1（用户要求）：刷图页面的特效 / 文字只在本次会话有效，重新连上设备后
   从默认值重新开始 —— 以前整份 cfg 都落盘，换新图时会把上次选的风格悄悄套上去，
   表现就是「我什么都没选，它自己变暖了 / 自己加边框了」。
   所以本机只记下面这一串：
     vrot            上下倒装（跟设备怎么装有关，不是画面内容）
     geomW / geomH   编辑空间几何（坐标基准，必须跟已存坐标一致）
     m16rot          竖屏化一次性迁移标记
     noteDoc         便签正文 —— 便签是「写的东西」，刷新丢了太扎心，
                     用户点名的是刷图页面，这里不连带清掉。
   ⚠ 往白名单里加键前先想清楚：它会跨会话影响下一张图。 */
var LS_KEEP = ["vrot", "geomW", "geomH", "m16rot", "noteDoc"];
function lsSlice(src, keys){
  var out = {};
  keys.forEach(function(k){ if (src && src[k] !== undefined) out[k] = src[k]; });
  return out;
}
/* FB-005：saveCfg 节流（前沿 + 300ms 拖尾）。滑杆拖动等高频调用不再逐次写
   localStorage，最后一次改动保证落盘；调用点保持原样无需改动。 */
var _saveLast = 0, _saveTmr = null;
function _saveNow(){
  try {
    localStorage.setItem(LS_KEY, JSON.stringify(lsSlice(cfg, LS_KEEP)));
    _saveLast = Date.now();
  } catch(e){}
}
function saveCfg(){
  if (_saveTmr){ clearTimeout(_saveTmr); _saveTmr = null; }
  var gap = Date.now() - _saveLast;
  if (gap >= 300){ _saveNow(); }
  else { _saveTmr = setTimeout(function(){ _saveTmr = null; _saveNow(); }, 300 - gap); }
}
function normObjs(a){
  if (!Array.isArray(a)) return [];
  return a.map(function(o){
    if (o && o.type === "date")
      return { type:"date",
               /* R1.4.6：手写体已取消，老存档里的 ink 一律落到「普通」 */
               style: (o.style === "ink") ? "txt"
                      : ((typeof DATE_STYLE !== "undefined" && DATE_STYLE[o.style]) ? o.style : "dot"),
               fmt: (typeof DATE_FMT !== "undefined" && DATE_FMT[o.fmt]) ? o.fmt : "ymd",
               text:String(o.text == null ? "" : o.text),
               x:+o.x||0, y:+o.y||0,
               size:clamp(+o.size||60,12,240),
               color:clamp(+o.color|0,0,3),
               rot:clamp(+o.rot||0,-180,180) };
    if (o && o.type === "stk")
      return { type:"stk",
               kind:(o.kind === "img" || o.kind === "emoji") ? o.kind : "glyph",
               ch:String(o.ch||""), src:String(o.src||""),
               color:clamp(+o.color|0,0,3),
               x:+o.x||0, y:+o.y||0,
               w:clamp(+o.w||200,24,2000), h:clamp(+o.h||200,24,2000),
               rot:clamp(+o.rot||0,-180,180) };
    return { type:"text", x:+o.x||0, y:+o.y||0, text:String(o.text==null?"":o.text),
             font:clamp(+o.font|0,0,FONTS.length-1), size:clamp(+o.size||48,16,240),
             color:clamp(+o.color|0,0,3), rot:clamp(+o.rot||0,-180,180),
             stroke:clamp(+o.stroke||0,0,10), strokeC:clamp(+o.strokeC|0,0,3),
             bg:clamp(+o.bg|0,0,4), wrap:+o.wrap||0 };
  });
}
function loadCfg(){
  try {
    var t = localStorage.getItem(LS_KEY) || localStorage.getItem(LS_KEY_OLD);
    /* R1.4.1：只认白名单里的键，老存档里那些特效 / 模板 / 便签正文一律不载入
       （不是不能用，是「不该跨会话生效」）。 */
    if (t) Object.assign(cfg, lsSlice(JSON.parse(t), LS_KEEP));
  } catch(e){}
  /* 迁移：旧版单条 cfg.text → 单个文字对象（拍立得/便签各一份） */
  if (!Array.isArray(cfg.objsImg) && !Array.isArray(cfg.objsNote) &&
      String(cfg.text||"").replace(/\s+$/, "")){
    var px = clamp(Math.round(45 * clamp(+cfg.textSize, 40, 260) / 100), 16, 240);
    var o = { x:EW/2, y:EH/2, text:cfg.text, font:cfg.textFont|0,
              size:px, color:cfg.textColor|0, rot:0, stroke:0,
              strokeC:(cfg.textColor === C_W) ? 0 : 1, bg:0, wrap:0 };
    cfg.objsImg = [JSON.parse(JSON.stringify(o))];
    cfg.objsNote = [JSON.parse(JSON.stringify(o))];
  }
  cfg.objsImg = normObjs(cfg.objsImg);
  cfg.objsNote = normObjs(cfg.objsNote);
  /* 文字框不再落盘（R1.4.1：连 objsImg/objsNote 都不读存档了），
     这里再清一次，兼容老版本写进去的存档。 */
  cfg.objsImg = [];
  cfg.objsNote = [];
  cfg.text = "";
  /* R1.0.16 竖屏化一次性迁移：旧横屏坐标(768x552)逆时针映射到竖屏(552x768)，
     保证设备输出不变（rotateCW(新) === 旧）；m16rot 防重入 */
  if (!cfg.m16rot){
    [cfg.objsImg, cfg.objsNote].forEach(function(arr){
      (arr || []).forEach(function(o){
        var nx = clamp(Math.round(+o.y || 0), 0, EW), ny = clamp(Math.round(767 - (+o.x || 0)), 0, EH);
        o.x = nx; o.y = ny;
      });
    });
    cfg.m16rot = 1; saveCfg();
  }
  /* R1.1.0：已存坐标所依据的编辑空间几何（老工程 = 竖屏 552x768）。
     设备信息到达后由 applyPanelGeom() 校正，必要时按比例迁移。 */
  /* R1.4.5：边框参数（cfg.frame / padT..padR）已废，改成一个 cfg.tpl。
     老存档里选过「白边」的按拍立得接上，其余一律无边框。 */
  if (!cfg.tpl){
    cfg.tpl = (+cfg.frame === 1) ? "polaroid" : "none";
  }
  delete cfg.frame; delete cfg.padOn;
  delete cfg.padT; delete cfg.padB; delete cfg.padL; delete cfg.padR;
  /* R1.4.0：便签文档是「要贴在屏上的内容」，跨刷新保留（在 LS_KEEP 白名单里）。 */
  cfg.noteDoc = noteNorm(cfg.noteDoc);
  GEOM_SRC = { w: (+cfg.geomW || 552), h: (+cfg.geomH || 768) };
  cfg.geomW = GEOM_SRC.w; cfg.geomH = GEOM_SRC.h;
  PANEL.w = GEOM_SRC.h; PANEL.h = GEOM_SRC.w;
  EW = GEOM_SRC.w; EH = GEOM_SRC.h;
  /* R1.0.13 的 m13bg 白底迁移已按用户要求撤销（R1.0.15）：新对象默认透明底，
     已被迁移成白底的旧对象保持不变，可在面板逐对象改回。 */
  curRot = clamp(Math.round(+cfg.cropRot || 0), -45, 45);
  /* 老存档里那一整包特效 / 便签正文还躺在 localStorage 里 —— 立刻按白名单重写一遍，
     免得以后有人误以为「还在缓存里只是没读」。 */
  _saveNow();
}
