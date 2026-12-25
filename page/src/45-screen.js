/* R1.4.3：看板（设备端渲染日历 / 天气 / 时钟）的页面接线。
 *
 * 流量很小：配置读一次、写两次、刷屏一次（202 + 轮询）。
 * 为什么刷屏要轮询：一次整帧刷新 ~30 s，httpd 是单任务循环，
 * 同步做会把整站卡住；固件统一「立即 202 + 后台任务」。
 *
 * 看板离开网络就没有内容（时间要 NTP、天气要 wttr.in），所以这里除了配置，
 * 还负责把「设备到底连上没有」讲清楚 —— 未联网时画布顶部挂一条提示条。
 */
(function () {
  "use strict";

  var busyTimer = null;
  var netState = null;

  /* wifi_err_reason_t → 一句人话（与 60-device.js 的说法保持一致） */
  var REASON = {
    1: "网络没开", 2: "密码不对", 3: "找不到这个 WiFi", 4: "连接失败",
    15: "密码不对", 200: "信号太弱", 201: "扫不到这个 WiFi",
    202: "正在连接", 203: "认证超时", 204: "握手超时", 205: "路由器拒绝"
  };

  function el(id) { return document.getElementById(id); }

  function getJSON(path) {
    return fetch(api(path), { cache: "no-store" }).then(function (r) {
      return r.ok ? r.json() : null;
    }).catch(function () { return null; });
  }

  function post(path, body) {
    return fetch(api(path), {
      method: "POST",
      headers: { "Content-Type": "application/x-www-form-urlencoded" },
      body: body
    }).then(function (r) {
      return r.json().catch(function () { return null; });
    }).catch(function () { return null; });
  }

  function say(text) {
    /* R1.4.3-21：保存按钮搬进「节奏」，反馈写两处 —— tplMsg 在按钮下面，
       tplState 在「操作」里，同一句话两边都能看到。
       ✓/✗ 开头自动映射 ok/err 色（与其他设置页状态提示同款配色）。 */
    var c = "busy";
    if (text && text.charAt(0) === "✓") c = "ok";
    else if (text && text.charAt(0) === "✗") c = "err";
    ["tplMsg", "tplState"].forEach(function (id) {
      var m = el(id);
      if (!m) return;
      if (id === "tplMsg") {           /* 节奏里的状态位：没消息就不占位 */
        m.textContent = text || "";
        m.style.display = text ? "" : "none";
        if (text) m.className = "savestate " + c;
        return;
      }
      m.textContent = text || "—";
      m.className = "savestate " + c;
    });
  }

  /* 操作按钮的忙碌态：置灰防连点，结束后恢复 */
  function busyBtn(id, on) {
    var b = el(id);
    if (b) b.disabled = !!on;
  }

  /* ---------- 联网状态 ---------- */

  var bdTipSkip = false;    /* 「稍后再说」：本次看板会话不再弹配网弹窗 */

  function netLine(n) {
    if (!n) return "查不到联网状态（老固件没有 /api/net），看板可能取不到时间和天气。";
    if (n.connected) {
      return "已连接路由器 · " + (n.ssid || "—") + (n.ip ? "（" + n.ip + "）" : "") +
             "，时间与天气都能正常拉取。";
    }
    if (!n.on) return "设备没开「连接路由器」。打开它并填一个 WiFi，看板才有时间和天气。";
    if (n.trying) return "正在连接「" + (n.trying_ssid || "") + "」…";
    if (n.count === 0) return "还没保存过任何 WiFi。填一个名称和密码，让设备连上路由器。";
    var why = REASON[n.reason];
    return "连不上路由器" + (why ? "：" + why : "") + "。换个 2.4G 网络或靠近路由器再试。";
  }

  function paintNet(n) {
    netState = n;
    var online = !!(!n || n.connected);   /* 老固件查不到时不误报 */

    var box = el("bdNet");
    if (box) {
      box.textContent = netLine(n);
      box.className = "hint";
      box.style.color = online ? "" : "#B31C14";
    }
    /* R1.4.3-12：弹窗形态。点过「稍后再说」本次不再弹（bdTipSkip），
       切进看板模式（boardRefresh）时清掉，下次没网还会提醒。 */
    var tip = el("bdTip");
    if (tip) tip.hidden = online || bdTipSkip;
  }

  function checkNet() {
    return getJSON("/api/net").then(function (n) {
      paintNet(n);
      /* 联网自动拉取：进看板/重新检查时，若还没时间或天气，静默取一次。
         固件 screen_task 刷屏时也会拉，这里是让面板上的状态先亮起来。 */
      if (n && n.connected && !autoFetched) {
        autoFetched = true;
        Promise.all([getJSON("/api/time"), getJSON("/api/weather")]).then(function (r) {
          var t = r && r[0], w = r && r[1];
          if (t && !t.valid) {
            var unix = Math.floor(Date.now() / 1000);
            post("/api/time", "unix=" + unix);
          }
          if (w && !w.valid) getJSON("/api/weather?fetch=1");
        });
      }
      return n;
    }).catch(function () { paintNet(null); });
  }
  var autoFetched = false;

  /* ---------- 数据 ---------- */

  function state(screen, time, wx) {
    var box = el("tplData");              /* R1.4.3-13：数据状态与操作反馈分家 */
    if (!box) return;
    var parts = [];
    parts.push(time && time.valid ? "时间：" + time.h + ":" + ("0" + time.mi).slice(-2) : "时间：未同步");
    if (wx && wx.valid) {
      parts.push("天气：" + wx.temp + "°C " + (wx.summary || ""));
    } else {
      parts.push("天气：还没取到");
    }
    if (screen) {
      parts.push(screen.auto ? "自动换页：开（每 " + screen.min + " 分钟）" : "自动换页：关");
      if (screen.busy) parts.push("正在刷屏…");
    }
    box.textContent = parts.join(" · ");
  }

  function fill(screen) {
    if (!screen) return;
    var sel = el("tplSel");
    if (sel) sel.value = String(screen.tpl || 0);
    var min = el("tplMin");
    /* R1.4.3-21：勾选框已删除，「自动换页」由间隔表达（0 = 关）。
       固件会把 0 夹成 AUTO_MIN_MIN(5)，所以 auto 关闭时必须显示 0，
       不能直接把 screen.min 回填进下拉框。 */
    if (min) min.value = screen.auto ? String(screen.min || 0) : "0";
    var city = el("tplCity");
    if (city && !city.dataset.touched) city.value = screen.city || "";

    var cards = document.querySelectorAll("#autoWrap .acard");
    for (var i = 0; i < cards.length; i++) {
      cards[i].classList.toggle("on", +cards[i].dataset.tpl === +(screen.tpl || 0));
    }
  }

  function refresh() {
    var screen = null;
    getJSON("/api/screen").then(function (s) {
      screen = s;
      fill(s);
      return Promise.all([getJSON("/api/time"), getJSON("/api/weather")]);
    }).then(function (r) {
      state(screen, r && r[0], r && r[1]);
    }).catch(function () {});
    checkNet();
  }

  /* 手填时间：浏览器钟通常比设备准，也不需要等 NTP。 */
  function syncTime() {
    var unix = Math.floor(Date.now() / 1000);
    busyBtn("tplTime", true);
    say("校时中…");
    post("/api/time", "unix=" + unix).then(function (j) {
      busyBtn("tplTime", false);
      if (j && j.ok) {
        say("✓ 已校时");
        refresh();
      } else {
        say("✗ 校时失败");
      }
    });
  }

  /* 取天气：202 后轮询，最多等 12 s。 */
  function fetchWeather() {
    var city = el("tplCity") ? el("tplCity").value.trim() : "";
    busyBtn("tplWx", true);
    say("取天气中…（最长十几秒）");
    getJSON("/api/weather?fetch=1&city=" + encodeURIComponent(city)).then(function (j) {
      if (!j) { busyBtn("tplWx", false); say("✗ 取天气失败"); return; }
      var tries = 0;
      var t = setInterval(function () {
        tries++;
        getJSON("/api/weather").then(function (w) {
          if (!w) return;
          if (w.valid && !w.busy) {
            clearInterval(t);
            busyBtn("tplWx", false);
            say("✓ 天气已更新");
            refresh();
          } else if (tries > 8) {
            clearInterval(t);
            busyBtn("tplWx", false);
            say("✗ 天气没取到 —— 先确认设备连上了 WiFi");
            checkNet();
          }
        });
      }, 1500);
    });
  }

  function payload(extra) {
    var body = "tpl=" + (el("tplSel") ? el("tplSel").value : "0") +
      "&auto=" + (el("tplMin") && +el("tplMin").value !== 0 ? "1" : "0") +
      "&min=" + (el("tplMin") ? el("tplMin").value : "60") +
      "&city=" + encodeURIComponent(el("tplCity") ? el("tplCity").value.trim() : "");
    return extra ? body + "&" + extra : body;
  }

  function save() {
    busyBtn("tplSave", true);
    say("保存中…");
    post("/api/screen", payload()).then(function (j) {
      busyBtn("tplSave", false);
      if (j && j.ok) {
        say("✓ 已保存");
        refresh();
      } else {
        say("✗ 保存失败");
      }
    });
  }

  /* 立即刷屏：模板每次都要重新取数据，所以先校时（有网络再让固件补 NTP）。 */
  window.screenApply = function () { apply(); };

  function apply() {
    if (netState && !netState.connected) {
      say("设备还没联网，先配网再刷");
      checkNet();
      return;
    }
    busyBtn("tplShow", true);
    say("开始刷屏，约 30 秒…");
    post("/api/screen", payload("apply=1")).then(function (j) {
      if (!j) { busyBtn("tplShow", false); say("✗ 刷屏请求失败"); return; }
      if (!j.busy && j.tpl === 0) { busyBtn("tplShow", false); say("已关闭，先选一个模板"); return; }
      if (busyTimer) clearInterval(busyTimer);
      var tries = 0;
      busyTimer = setInterval(function () {
        tries++;
        getJSON("/api/screen").then(function (s) {
          if (!s) return;
          if (!s.busy) {
            clearInterval(busyTimer);
            busyTimer = null;
            busyBtn("tplShow", false);
            say("✓ 已刷到屏上");
            refresh();
          } else if (tries > 40) {
            clearInterval(busyTimer);
            busyTimer = null;
            busyBtn("tplShow", false);
            say("还在刷（整帧约 30 秒，慢的话再等等）");
          }
        });
      }, 1500);
    });
  }

  function wireCards() {
    var cards = document.querySelectorAll("#autoWrap .acard");
    for (var i = 0; i < cards.length; i++) {
      cards[i].addEventListener("click", function () {
        for (var k = 0; k < cards.length; k++) cards[k].classList.remove("on");
        this.classList.add("on");
        var sel = el("tplSel");
        if (sel) {
          sel.value = this.dataset.tpl;
          /* 选卡即写设备，省掉「先保存再刷」的一次点击 */
          if (el("tplSave")) el("tplSave").click();
        }
      });
    }
  }

  /* 「去配网」：直接跳设备设置并展开「联网」那一折。 */
  function goPair() {
    if (typeof showView === "function") showView("dev");
    var d = el("netDetails");
    if (d) {
      d.open = true;
      setTimeout(function () { d.scrollIntoView({ block: "start", behavior: "smooth" }); }, 60);
    }
  }

  function wire() {
    if (!el("tplSave")) return;
    if (el("tplTime")) el("tplTime").addEventListener("click", syncTime);
    if (el("tplWx")) el("tplWx").addEventListener("click", fetchWeather);
    if (el("tplSave")) el("tplSave").addEventListener("click", save);
    if (el("tplShow")) el("tplShow").addEventListener("click", apply);
    if (el("tplSel")) el("tplSel").addEventListener("change", save);
    if (el("bdRecheck")) el("bdRecheck").addEventListener("click", checkNet);
    if (el("bdGoPair")) el("bdGoPair").addEventListener("click", goPair);
    if (el("bdTipGo")) el("bdTipGo").addEventListener("click", function () { bdTipSkip = true; goPair(); });
    if (el("bdTipLater")) el("bdTipLater").addEventListener("click", function () { bdTipSkip = true; paintNet(netState); });
    var city = el("tplCity");
    if (city) city.addEventListener("input", function () { city.dataset.touched = "1"; });
    /* R1.4.3-21：勾选框删除后不需要联动；间隔改完点「保存设置」生效。 */
    refresh();
  }

  /* 切回看板模式时重查一次网（切模式本身不发请求）；
     重置「稍后再说」，没网就再弹一次配网弹窗。 */
  window.boardRefresh = function () { bdTipSkip = false; return refresh(); };

  if (document.readyState === "loading") {
    document.addEventListener("DOMContentLoaded", function () { wire(); wireCards(); });
  } else {
    wire();
    wireCards();
  }
})();
