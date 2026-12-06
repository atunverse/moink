/* ══════════════════════════════════════════════════════════════════
   模块 69 · 首次引导
   ------------------------------------------------------------------
   何时弹：设备 NVS 里的 setup_done == 0（新机 / 刚恢复出厂）。

   ★ 为什么判定放固件、界面放网页：
     引导第一步就得选「硬件接法」和「屏幕型号」，而这两项不对时屏根本不亮 ——
     这时候在屏上做引导等于把人关在门外。而热点 + HTTP 不依赖屏，网页一定能开。
     判定必须跨浏览器、跨设备可靠地记住，所以只能存设备侧（NVS）。

   ★ 为什么不用单独做「重置引导」：
     恢复出厂走的是 nvs_erase_all()，setup_done 会被一起擦掉，下次打开页面
     自然回到引导。少一个入口，少一处不一致。

   三步：接法（含排线版本）→ 屏幕 A0/A1 → WiFi（可跳过）。
   接法与屏型改动要重启才生效，最后一步会问。
   ══════════════════════════════════════════════════════════════════ */

var OBS = { step: 0, total: 3, wifiOk: false };
var OB_ORIG = { gpio: 0, panel: 0 };

function obEl(id){ return document.getElementById(id); }

function obPanes(){
  return Array.prototype.slice.call(document.querySelectorAll("#ob section[data-ob]"));
}

function obRadio(name){
  var el = document.querySelector('#ob input[name="' + name + '"]:checked');
  return el ? (+el.value || 0) : 0;
}

function obPick(name, v){
  var el = document.querySelector('#ob input[name="' + name + '"][value="' + v + '"]');
  if (el) el.checked = true;
}

/* 选项高亮：不依赖 :has()（老 Android WebView 尚未支持），由这里手动加类。 */
function obPaintOpts(){
  Array.prototype.slice.call(document.querySelectorAll("#ob .obOpts label")).forEach(function(lb){
    var input = lb.querySelector("input");
    lb.classList.toggle("on", !!(input && input.checked));
  });
}

function obRender(){
  obPanes().forEach(function(p){
    p.hidden = (+p.getAttribute("data-ob") !== OBS.step);
  });
  obEl("obStep").textContent = "第 " + (OBS.step + 1) + " / " + OBS.total + " 步";
  obEl("obBack").disabled = (OBS.step === 0);
  obEl("obNext").disabled = false;
  /* R1.4.3-12：最后一步的大按钮是「连接」（保存并连网）——
     以前叫「完成」，很多人输完密码顺手点了它，其实什么都没保存，配网直接失败。 */
  obEl("obNext").textContent = (OBS.step === OBS.total - 1) ? "连接" : "下一步";
  obEl("obMsg").textContent = "";
  /* 排线版本只在选「排线」时才有意义 */
  obEl("obLine").hidden = (obRadio("obG") !== 1);
  obPaintOpts();
}

/* 硬件项立即落盘：用户中途关掉浏览器，已选的接法/屏型不会丢。 */
function obSaveHardware(){
  var body = "gpio_preset=" + obRadio("obG") + "&panel=" + obRadio("obP");
  if (obRadio("obG") === 1) body += "&line_v=" + obRadio("obL");
  return fetch(api("/api/settings"), {
    method: "POST",
    headers: { "Content-Type": "application/x-www-form-urlencoded" },
    body: body
  }).then(function(r){
    if (!r.ok) throw new Error("HTTP " + r.status);
  });
}

function obApplyPanel(){
  var pv = obRadio("obP");
  if (typeof applyPanelGeom === "function") applyPanelGeom(pv);
  if (typeof onGeomChanged === "function") onGeomChanged();
}

function obFinish(){
  obEl("obNext").disabled = true;
  document.body.classList.remove("obopen");
  obEl("obMsg").textContent = "保存中…";
  fetch(api("/api/settings"), {
    method: "POST",
    headers: { "Content-Type": "application/x-www-form-urlencoded" },
    body: "setup_done=1"
  }).then(function(r){
    if (!r.ok) throw new Error("HTTP " + r.status);
    var changed = (obRadio("obG") !== OB_ORIG.gpio) || (obRadio("obP") !== OB_ORIG.panel);
    obEl("ob").hidden = true;
    if (changed){
      msg("设置已保存：接法 / 屏型需要重启才生效", "ok", 6000);
      if (confirm("接法 / 屏型已改动，需要重启设备才生效。现在重启？")){
        fetch(api("/api/reboot"), { method: "POST" }).catch(function(){});
        msg("设备重启中…请稍后重新连接热点", "", 8000);
      }
    } else {
      msg("设置已保存", "ok");
    }
  }).catch(function(e){
    obEl("obNext").disabled = false;
    obEl("obMsg").textContent = jsErrText(e, "保存");
  });
}

function onboardInit(){
  var box = obEl("ob");
  if (!box) return;

  /* 单选变化：联动刷新（排线版本显隐 / 高亮） */
  box.addEventListener("change", function(ev){
    if (ev.target && ev.target.type === "radio"){
      obEl("obLine").hidden = (obRadio("obG") !== 1);
      obPaintOpts();
      if (ev.target.name === "obP") obApplyPanel();
    }
  });

  obEl("obBack").onclick = function(){
    if (OBS.step === 0) return;
    OBS.step--;
    obRender();
  };

  obEl("obNext").onclick = function(){
    /* R1.4.3-12：最后一步的大按钮 = 「连接」（保存 WiFi 并连上，成功才收尾），
       不再是只关掉引导的「完成」。 */
    if (OBS.step === OBS.total - 1){ obConnect(); return; }
    obEl("obNext").disabled = true;
    obEl("obMsg").textContent = "保存中…";
    obSaveHardware().then(function(){
      OBS.step++;
      obRender();
      if (OBS.step === 1) obApplyPanel();
    }).catch(function(e){
      obEl("obNext").disabled = false;
      obEl("obMsg").textContent = jsErrText(e, "保存");
    });
  };

  /* 扫描：点一次扫一次，绝不定时扫 —— 扫描要把射频挪到别的信道，
     连着热点的手机每次都会卡 1~2 秒。 */
  obEl("obScan").onclick = function(){
    var btn = obEl("obScan"), list = obEl("obApList");
    btn.disabled = true;
    list.innerHTML = "";
    obEl("obScanMsg").textContent = "扫描中…";
    fetch(api("/api/scan"))
      .then(function(r){ return r.text().then(function(t){ return { ok: r.ok, text: t, status: r.status }; }); })
      .then(function(x){
        if (!x.ok) throw new Error(errText(x, "扫描"));
        var d = JSON.parse(x.text), arr = d.list || [];
        if (!arr.length){ obEl("obScanMsg").textContent = "没扫到，靠近路由器再试"; return; }
        obEl("obScanMsg").textContent = "✓ " + arr.length + " 个";
        arr.forEach(function(a){
          var row = document.createElement("div");
          row.className = "apRow";
          var nm = document.createElement("span");
          nm.textContent = a.ssid;
          var meta = document.createElement("em");
          meta.textContent = (a.lock ? "加密" : "开放") + (a.rssi ? " · " + a.rssi + " dBm" : "");
          row.appendChild(nm);
          row.appendChild(meta);
          row.onclick = function(){ obEl("obSsid").value = a.ssid; obEl("obPass").focus(); };
          list.appendChild(row);
        });
      })
      .catch(function(e){ obEl("obScanMsg").textContent = failText(e, "扫描"); })
      .then(function(){ btn.disabled = false; });
  };

  /* R1.4.3-12：连接动作（原 obConn 小按钮逻辑搬到引导大按钮 obNext 上）。
     保存 WiFi → 打开联网开关 → 成功才走 obFinish 落 setup_done 关引导；
     失败留在本步并给出原因。 */
  function obConnect(){
    var ssid = obEl("obSsid").value.trim();
    var pass = obEl("obPass").value;
    if (!ssid){ obEl("obConnMsg").textContent = "请先填 WiFi 名称（或点「先不连，跳过」）"; return; }
    obEl("obNext").disabled = true;
    obEl("obConnMsg").textContent = "连接中…（保存并连上路由器）";
    var hdr = { "Content-Type": "application/x-www-form-urlencoded" };
    fetch(api("/api/net"), {
      method: "POST", headers: hdr,
      body: "action=add&ssid=" + encodeURIComponent(ssid) + "&pass=" + encodeURIComponent(pass)
    }).then(function(r){
      return r.text().then(function(t){
        if (!r.ok) throw new Error(errText({ status: r.status, text: t }, "连接 WiFi"));
        /* 存过就默认允许联网（R1.4.1 口径：不再要求用户额外勾选） */
        return fetch(api("/api/net"), { method: "POST", headers: hdr, body: "on=1" });
      });
    }).then(function(){
      OBS.wifiOk = true;
      obEl("obConnMsg").textContent = "✓ 已保存，正在连路由器";
      obFinish();
    }).catch(function(e){
      obEl("obNext").disabled = false;
      obEl("obConnMsg").textContent = failText(e, "连接 WiFi");
    });
  }

  obEl("obSkip").onclick = function(){ obFinish(); };
}

/* 入口：由 70-boot.js 在最末调用。 */
function onboardMaybe(){
  var box = obEl("ob");
  if (!box) return;
  if (typeof LOCAL_PREVIEW !== "undefined" && LOCAL_PREVIEW) return;
  onboardInit();
  fetch(api("/api/settings")).then(function(r){ return r.json(); }).then(function(s){
    if (!s) return;
    if (+s.setup_done === 1) return;          /* 已配置过，不打扰 */
    OB_ORIG.gpio  = +s.gpio_preset || 0;
    OB_ORIG.panel = +s.panel || 0;
    obPick("obG", OB_ORIG.gpio);
    obPick("obL", +s.line_v || 0);
    obPick("obP", OB_ORIG.panel);
    OBS.step = 0;
    obRender();
    box.hidden = false;
    document.body.classList.add("obopen");
  }).catch(function(){ /* 拿不到设置就当已配置，不挡创作 */ });
}
