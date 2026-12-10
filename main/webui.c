#include "webui.h"

const char WEBUI_HTML_HEAD[] =
    "<!DOCTYPE html><html lang=\"de\"><head><meta charset=\"utf-8\">"
    "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1,viewport-fit=cover\">"
    "<meta name=\"color-scheme\" content=\"dark\">"
    "<meta name=\"robots\" content=\"noindex,nofollow\">"
    "<title>";

const char WEBUI_HTML_STYLE[] =
    "</title><style>"
    "*{box-sizing:border-box}"
    "html,body{margin:0}"
    "body{font-family:system-ui,-apple-system,'Segoe UI',sans-serif;background:#0d1117;"
    "color:#e6edf3;-webkit-text-size-adjust:100%}"
    "header{display:flex;align-items:center;gap:12px;padding:10px 14px;background:#161b22;"
    "border-bottom:1px solid #21262d;position:sticky;top:0;z-index:5}"
    "header h1{font-size:16px;font-weight:600;margin:0;flex:1;overflow:hidden;"
    "text-overflow:ellipsis;white-space:nowrap}"
    ".icon{display:inline-flex;align-items:center;justify-content:center;width:40px;height:40px;"
    "border-radius:10px;background:#21262d;color:#c9d1d9;text-decoration:none;flex:none}"
    ".icon:hover,.icon:active{background:#30363d}"
    "main{padding:12px;max-width:1000px;margin:0 auto}"
    ".frame{background:#000;border-radius:12px;overflow:hidden;aspect-ratio:16/9;"
    "display:flex;align-items:center;justify-content:center;cursor:zoom-in}"
    ".frame img{width:100%;height:100%;object-fit:contain;display:block}"
    "body.fs .frame{position:fixed;inset:0;z-index:20;border-radius:0;aspect-ratio:auto;"
    "cursor:zoom-out}"
    "body.fs header,body.fs .bar,body.fs main>.note{display:none}"
    "body.fs{overflow:hidden}"
    ".bar{display:flex;flex-wrap:wrap;gap:6px 18px;margin:12px 2px 0;font-size:13px;color:#8b949e}"
    ".bar b{color:#e6edf3;font-weight:600}"
    ".warn{color:#f0883e}"
    "fieldset{border:1px solid #21262d;border-radius:12px;margin:0 0 16px;padding:12px 16px 18px}"
    "legend{padding:0 6px;font-size:12px;color:#8b949e;letter-spacing:.06em;text-transform:uppercase}"
    "label{display:block;font-size:13px;color:#9aa4b2;margin:14px 0 6px}"
    "input[type=text],input[type=password],input[type=number],select{width:100%;padding:11px;"
    "font-size:16px;border-radius:8px;border:1px solid #2c3844;background:#161b22;color:#e6edf3}"
    "input:focus,select:focus,button:focus{outline:2px solid #2f81f7;outline-offset:1px}"
    ".chk{display:flex;align-items:center;gap:10px;margin-top:14px;font-size:15px;color:#e6edf3}"
    ".chk input{width:20px;height:20px;margin:0;flex:none}"
    ".row{display:flex;gap:10px;margin-top:6px}"
    "button{flex:1;padding:14px;font-size:16px;font-weight:600;border-radius:10px;border:0;"
    "cursor:pointer}"
    ".save{background:#238636;color:#fff}"
    ".cancel{background:#21262d;color:#c9d1d9}"
    ".note{font-size:13px;color:#8b949e;line-height:1.5;margin:10px 0 0}"
    "a{color:#58a6ff}"
    "code{background:#161b22;padding:2px 6px;border-radius:5px}"
    "</style></head><body>";

const char WEBUI_GEAR_BUTTON[] =
    "<a class=\"icon\" href=\"config\" title=\"Einstellungen\" aria-label=\"Einstellungen\">"
    "<svg viewBox=\"0 0 24 24\" width=\"22\" height=\"22\" fill=\"none\" stroke=\"currentColor\" "
    "stroke-width=\"1.8\" stroke-linecap=\"round\" stroke-linejoin=\"round\">"
    "<circle cx=\"12\" cy=\"12\" r=\"3\"/>"
    "<path d=\"M19.4 15a1.65 1.65 0 0 0 .33 1.82l.06.06a2 2 0 1 1-2.83 2.83l-.06-.06a1.65 1.65 "
    "0 0 0-1.82-.33 1.65 1.65 0 0 0-1 1.51V21a2 2 0 1 1-4 0v-.09A1.65 1.65 0 0 0 9 19.4a1.65 "
    "1.65 0 0 0-1.82.33l-.06.06a2 2 0 1 1-2.83-2.83l.06-.06a1.65 1.65 0 0 0 .33-1.82 1.65 1.65 "
    "0 0 0-1.51-1H3a2 2 0 1 1 0-4h.09A1.65 1.65 0 0 0 4.6 9a1.65 1.65 0 0 0-.33-1.82l-.06-.06a2 "
    "2 0 1 1 2.83-2.83l.06.06a1.65 1.65 0 0 0 1.82.33H9a1.65 1.65 0 0 0 1-1.51V3a2 2 0 1 1 4 "
    "0v.09a1.65 1.65 0 0 0 1 1.51 1.65 1.65 0 0 0 1.82-.33l.06-.06a2 2 0 1 1 2.83 2.83l-.06.06a1.65 "
    "1.65 0 0 0-.33 1.82V9a1.65 1.65 0 0 0 1.51 1H21a2 2 0 1 1 0 4h-.09a1.65 1.65 0 0 0-1.51 1z\"/>"
    "</svg></a>";

/*
 * The stream runs inside an <img>, so the browser keeps the TCP connection open
 * as long as the element has a source.  Taking the source away (or hiding the
 * tab) ends the connection, and the idle timeout in camera.c switches the
 * sensor off.  A failed or refused stream is retried with a growing delay.
 *
 * Every URL in here is relative and without host or port: the page also has to
 * work when a reverse proxy serves it under a prefix such as /cams/kamera1/.
 */
const char WEBUI_INDEX_SCRIPT[] =
    "(function(){"
    "var img=document.getElementById('live'),state=document.getElementById('state'),"
    "meta=document.getElementById('meta'),info=document.getElementById('info'),"
    "frame=document.getElementById('frame'),"
    "wanted=false,timer=null,backoff=1000,"
    "blank='data:image/gif;base64,R0lGODlhAQABAIAAAAAAAP///yH5BAEAAAAALAAAAAABAAEAAAIBRAA7';"
    "function label(text,warn){state.textContent=text;state.className=warn?'warn':'';}"
    /*
     * Fullscreen by tapping the picture.  The class alone already fills the
     * viewport (works on iOS Safari, which refuses requestFullscreen on a div);
     * where the browser supports it the real fullscreen API is used as well.
     */
    "function fullscreen(on){"
    "document.body.classList.toggle('fs',on);"
    "if(on){if(frame.requestFullscreen){frame.requestFullscreen().catch(function(){});}}"
    "else if(document.fullscreenElement&&document.exitFullscreen){document.exitFullscreen();}"
    "}"
    "frame.addEventListener('click',function(){"
    "fullscreen(!document.body.classList.contains('fs'));"
    "});"
    "document.addEventListener('keydown',function(e){"
    "if(e.key==='Escape')fullscreen(false);"
    "});"
    "document.addEventListener('fullscreenchange',function(){"
    "if(!document.fullscreenElement&&document.body.classList.contains('fs'))fullscreen(false);"
    "});"
    "function start(){"
    "wanted=true;clearTimeout(timer);"
    "if(document.visibilityState!=='visible'){label('bereit');return;}"
    "img.src='stream?t='+Date.now();"
    "label('Kamera wird gestartet …');"
    "}"
    "function stop(){wanted=false;clearTimeout(timer);img.src=blank;label('Kamera aus');}"
    "img.addEventListener('load',function(){backoff=1000;label('live');});"
    "img.addEventListener('error',function(){"
    "if(!wanted)return;"
    "label('keine Verbindung – neuer Versuch …',true);"
    "timer=setTimeout(start,backoff);backoff=Math.min(backoff*2,8000);"
    "});"
    "document.addEventListener('visibilitychange',function(){"
    "if(document.visibilityState==='visible')start();else stop();"
    "});"
    "window.addEventListener('pagehide',stop);"
    "function refresh(){"
    "fetch('api/status',{cache:'no-store'}).then(function(r){return r.json();}).then(function(s){"
    "var c=s.camera;"
    "meta.textContent=c.framesize+' · '+c.fps+' B/s · JPEG '+c.quality"
    "+(s.lamp&&s.lamp.on?' · Licht an':'');"
    "info.textContent=(s.temp_c!==null?'Chip '+s.temp_c.toFixed(1)+' °C · ':'')"
    "+s.ip+(s.rssi?' · '+s.rssi+' dBm':'');"
    "}).catch(function(){});"
    "}"
    "setInterval(refresh,5000);refresh();start();"
    "})();";
