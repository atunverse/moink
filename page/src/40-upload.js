/* ==================================================================
   40-upload.js —— 上传（刷新 / 只存图库 / 存远程）
   ================================================================== */
/* ---------- 上传 ---------- */
function setBar(frac){ barEl.style.display = "block"; fillEl.style.width = Math.round(frac*100) + "%"; }

/* 上传轮次。新一轮开始后，上一轮挂着的「已刷新完成」回调必须作废，
   否则连点两次会把第二轮的状态被第一轮的定时器改掉。 */
var upSeq = 0;

/* 最近一次已知的「设备正在刷屏」。200 之后刷屏还在继续，这期间必须挡住重复上传，
   否则第二次请求会撞上帧锁（固件此时回 503 + Retry-After）。 */
var DEV_DISP = false;

/* 按钮统一由这里控制：只有真的空闲、且图片就绪时才放开。 */
function upBtns(idle){
  var off = !idle || (MODE === 0 && !img);
  goEl.disabled = off;
  goOnlyEl.disabled = off;
}

/* 收到 503：按 Retry-After 做秒级倒计时，而不是甩一句「上传失败：busy」。
   倒计时期间按钮保持禁用，倒完自动放开并提示可以再试。 */
function upCooldown(xhr){
  var n = parseInt(xhr.getResponseHeader("Retry-After"), 10);
  if (!(n > 0)) n = 8;          /* 老固件没有这个头时给个保守值 */
  if (n > 60) n = 60;
  var left = n;
  DEV_DISP = true;
  upBtns(false);
  function tick(){
    if (left <= 0){
      DEV_DISP = false;
      upBtns(true);
      msg("可以重新上传了", "ok", 2500);
      return;
    }
    /* 常驻文案（不传 hold），每秒刷新剩余秒数 */
    msg("设备正在刷新屏幕，请等 " + left + " 秒再试", "err");
    left--;
    setTimeout(tick, 1000);
  }
  tick();
}

/* 轮询 /api/info 直到某个布尔标志变 false。
   ★ 为什么必须轮询：200 是在**开始刷屏之前**就回的 —— 固件收到整帧、放开锁
     那一刻就应答，真正刷屏由独立任务做，之后不会再推送任何事件。页面只知道
     「已送达」，不知道「已刷完」。早先直接写死「屏幕刷新中…」，于是屏 15 秒
     就刷完了、文案还一直挂着（用户反馈的正是这个）。
   key = "disp"（刷屏中）/ "clearing"（清残影中）。 */
function waitIdleFlag(key, onDone){
  var t0 = Date.now(), seen = false, done = false;
  function finish(){ if (done) return; done = true; onDone(); }
  function tick(){
    fetch(api("/api/info")).then(function(r){ return r.json(); }).then(function(j){
      if (j && j[key]){
        seen = true;
        if (Date.now() - t0 < 120000){ setTimeout(tick, 900); return; }   /* 兜底 2 分钟 */
      } else if (!seen && Date.now() - t0 < 2500){
        setTimeout(tick, 500);        /* 显示任务还没起手（要等 httpd 放锁），再等等 */
        return;
      }
      finish();
    }).catch(function(){
      if (Date.now() - t0 < 120000) setTimeout(tick, 1500);
      else finish();
    });
  }
  setTimeout(tick, 600);
}
function upload(){
  if (LOCAL_PREVIEW){
    msg("本地预览模式：请连接 MoInk 热点后打开 http://192.168.4.1 上传", "err");
    return;
  }
  if (DEV_DISP){ msg("设备正在刷新屏幕，请等几秒再试", "err"); return; }
  if (MODE === 0 && !img){ msg("请先选择图片", "err"); return; }
  if (MODE === 0 && !previewOK){ msg("预览生成中，请稍候再上传", "err"); return; }
  upBtns(false);
  msg("正在合成画面…", "");
  showWorkLoading("正在生成上传数据…");
  afterLoadingPaint(function(){ buildAndUpload("show"); });
}
/* R1.3.4（FB-018）：上传到图库 —— 占一个轮播槽但不刷新屏幕，
   批量入库不必逐张等刷屏；图库列表随即更新。 */
function uploadOnly(){
  if (LOCAL_PREVIEW){
    msg("本地预览模式：请连接 MoInk 热点后打开 http://192.168.4.1 上传", "err");
    return;
  }
  if (DEV_DISP){ msg("设备正在刷新屏幕，请等几秒再试", "err"); return; }
  if (MODE === 0 && !img){ msg("请先选择图片", "err"); return; }
  if (MODE === 0 && !previewOK){ msg("预览生成中，请稍候再上传", "err"); return; }
  upBtns(false);
  msg("正在合成画面…", "");
  showWorkLoading("正在生成上传数据…");
  afterLoadingPaint(function(){ buildAndUpload("save"); });
}
function buildAndUpload(mode){
  var mySeq = ++upSeq;
  var doSave = (mode === "save");
  var payload;
  try { payload = packFull(); }
  catch(e){
    hideWorkLoading();
    msg(jsErrText(e, "合成画面"), "err");
    upBtns(true);
    return;
  }
  var body = frameWithHeader(payload);
  /* R1.3.4（FB-018）：「上传并刷新屏幕」走无 save 的 /api/frame —— 只显示、
     不占轮播槽、不擦写 flash；「上传到图库」才用 save=1&noshow=1。
     R1.3.3 的彩色 JPEG 缩略只服务图库列表，不入库时不必生成与上传。 */
  var url = api(doSave ? "/api/frame?save=1&noshow=1" : "/api/frame");
  if (doSave) {
    try {
      var thumb = buildThumbJpeg();
      var nb = new Uint8Array(body.length + thumb.length);
      nb.set(body, 0); nb.set(thumb, body.length);
      body = nb;
      url += "&tlen=" + (thumb.length - 16);
    } catch(e){ /* 缩略生成失败：不带缩略上传，图库回退实时抽稀 */ }
  }
  msg("正在上传 " + (body.length/1024).toFixed(0) + " KB…", "");
  updateWorkLoading("正在上传… 0%");
  setBar(0);
  var xhr = new XMLHttpRequest();
  /* R1.3.4（FB-018）：doSave=true 才入库（save=1&noshow=1），
     否则只刷新不占槽；入库时轮播满 8 张固件回 507 */
  xhr.open("POST", url);
  /* R1.4.1：45 s。收帧本身 1~2 s，但 httpd 可能正被别的长操作占着
     （清残影 / 远程 PUT），30 s 会把「已排队」误判成「上传失败」。 */
  xhr.timeout = 45000;
  xhr.ontimeout = function(){
    hideWorkLoading();
    barEl.style.display = "none";
    msg("上传超时：设备忙或信号弱，请等 10 秒再试（勿连续点击）", "err");
    upBtns(true);
  };
  xhr.upload.onprogress = function(e){
    if (e.lengthComputable){
      var frac = e.loaded/e.total;
      setBar(frac);
      updateWorkLoading("正在上传… " + Math.round(frac*100) + "%");
    }
  };
  xhr.onload = function(){
    hideWorkLoading();
    barEl.style.display = "none";
    var idleNow = true;          /* 是否立刻放开按钮 */
    if (xhr.status === 200){
      if (doSave){
        msg("已存入图库（未刷新屏幕），双击设备按键可循环播放", "ok");
        refreshGallery();
      } else {
        /* ★ 200 只代表「已送达」，刷屏还在进行。这段必须继续禁着按钮 ——
           之前这里立刻放开，用户再点一次就撞帧锁，拿到一个看不懂的 busy。 */
        idleNow = false;
        DEV_DISP = true;
        msg("屏幕刷新中…（约 10~40 秒，未加入图库）", "ok");
        waitIdleFlag("disp", function(){
          DEV_DISP = false;
          if (mySeq === upSeq){
            msg("已刷新完成", "ok");
            upBtns(true);
          }
        });
      }
    } else if (xhr.status === 507){
      msg("轮播已满 8 张：请先删除或清空再上传", "err");
      refreshGallery();
    } else if (xhr.status === 503){
      /* 帧缓冲被占（上一张还在刷 / 正在清残影）：按固件给的 Retry-After 倒计时 */
      idleNow = false;
      upCooldown(xhr);
    } else {
      /* 固件回的是英文短句（size mismatch / flash / bad thumb…），翻译后再给用户 */
      msg(errText({ status: xhr.status, text: xhr.responseText }, "上传"), "err");
    }
    if (idleNow) upBtns(true);
  };
  xhr.onerror = function(){
    hideWorkLoading();
    barEl.style.display = "none";
    msg("网络错误：请确认已连接设备热点", "err");
    upBtns(true);
  };
  xhr.send(body);
}
goEl.addEventListener("click", function(){
  /* 看板模式：不出图、不上传帧，直接让设备自己渲染并刷屏 */
  if (MODE === 2){
    if (typeof window.screenApply === "function") window.screenApply();
    return;
  }
  upload();
});
goOnlyEl.addEventListener("click", uploadOnly);
