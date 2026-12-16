#include "webui.h"
#include "config.h"
#include "settings.h"
#include "eventlog.h"
#include "hal_display.h"
#include "net.h"
#include "app_state.h"
#include "ui/ui.h"
#include "bridge_files.h"
#include "calendar.h"
#include "worker.h"
#include "bridge_client.h"
#include "wol.h"
#include "deck.h"
#include <WebServer.h>
#include <Update.h>
#include <WiFi.h>
#include <ArduinoJson.h>
#include <mbedtls/md.h>

static WebServer server(80);
static std::function<void()> s_onCalibrate, s_onConfigChanged;
static bool s_rebootPending = false;
static uint32_t s_rebootAt = 0;
static bool s_uploadAuthOk = false;

static const char PAGE[] PROGMEM = R"HTML(<!doctype html>
<html lang="de"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Homelab-Display</title>
<style>
:root{--bg:#0b0e14;--card:#131722;--line:#1e2533;--text:#e6e9ef;--muted:#9aa4b2;--acc:#22d3ee;--ok:#34d399;--warn:#fbbf24;--err:#f87171}
*{box-sizing:border-box}body{margin:0;background:var(--bg);color:var(--text);font:15px/1.5 system-ui,sans-serif}
.shell{display:flex;min-height:100vh}main{flex:1;min-width:0;max-width:900px;padding:24px}h1{font-size:18px;margin:0 0 2px}
nav{width:220px;flex-shrink:0;background:var(--card);border-right:1px solid var(--line);padding:18px 10px;position:sticky;top:0;height:100vh;overflow-y:auto}
nav .brand{padding:0 10px 14px}nav .brand small{display:block;color:var(--muted);font-size:12px;line-height:1.4}
nav a{display:flex;gap:10px;align-items:center;padding:9px 12px;border-radius:8px;color:var(--muted);text-decoration:none;margin-bottom:2px;font-size:14px}
nav a:hover{color:var(--text);background:var(--bg)}nav a.act{background:#0d2a33;color:var(--acc)}nav a i{font-style:normal;width:18px;text-align:center}
section[data-page]{display:none}section.show{display:block}
@media(max-width:760px){.shell{flex-direction:column}nav{width:auto;height:auto;display:flex;overflow-x:auto;padding:8px;border-right:0;border-bottom:1px solid var(--line);z-index:5}
nav .brand{display:none}nav a{white-space:nowrap;margin:0 2px}main{padding:14px}}
.hgrid{display:grid;grid-template-columns:repeat(3,minmax(0,1fr));gap:8px;max-width:460px}.hpage{margin-bottom:16px}
.htile{background:var(--bg);border:1px solid var(--line);border-radius:10px;padding:8px 10px;min-height:76px;display:flex;flex-direction:column;justify-content:space-between}
.htile b{font-size:14px}.htile .tb{display:flex;gap:4px;flex-wrap:wrap}.htile .tb button{padding:3px 8px;font-size:12px}
.htile.free{border-style:dashed;justify-content:center}.htile select{background:var(--bg);color:var(--muted);border:1px solid var(--line);border-radius:6px;padding:6px;width:100%}h2{font-size:16px;margin:0 0 12px}
.sub{color:var(--muted);margin:0 0 20px}.card{background:var(--card);border:1px solid var(--line);border-radius:12px;padding:16px;margin-bottom:16px}
.grid{display:grid;grid-template-columns:repeat(auto-fill,minmax(180px,1fr));gap:10px}.kv{background:var(--bg);border-radius:8px;padding:8px 10px}
.kv b{display:block;font-size:12px;color:var(--muted);font-weight:500}textarea{width:100%;min-height:420px;background:var(--bg);color:var(--text);
border:1px solid var(--line);border-radius:8px;padding:10px;font:13px/1.45 ui-monospace,monospace}
button,.btn{background:var(--acc);color:var(--bg);border:0;border-radius:8px;padding:10px 16px;font-weight:600;cursor:pointer;font-size:14px}
button.sec{background:transparent;color:var(--acc);border:1px solid var(--acc)}button.danger{background:transparent;color:var(--err);border:1px solid var(--err)}
.row{display:flex;gap:10px;flex-wrap:wrap;align-items:center;margin-top:12px}.msg{color:var(--muted)}.ok{color:var(--ok)}.err{color:var(--err)}
progress{width:100%;height:10px}label{color:var(--muted)}
table{width:100%;border-collapse:collapse;font-size:14px}th,td{text-align:left;padding:8px 6px;border-bottom:1px solid var(--line);white-space:nowrap}
th{color:var(--muted);font-weight:500;font-size:12px}td button{padding:6px 10px;font-size:13px}
.dot{display:inline-block;width:9px;height:9px;border-radius:5px}.fgrid{display:grid;grid-template-columns:repeat(auto-fill,minmax(220px,1fr));gap:12px}
.fgrid label{display:flex;flex-direction:column;gap:4px;font-size:13px}.fgrid input,.fgrid select{background:var(--bg);color:var(--text);border:1px solid var(--line);border-radius:8px;padding:9px;font-size:14px}
.fgrid .chk{flex-direction:row;align-items:center;gap:8px;margin-top:22px}
</style></head><body><div class="shell">
<nav id="nav"><div class="brand"><h1>Homelab-Display</h1><small id="ver">…</small></div>
<a href="#status"><i>◉</i>Übersicht</a><a href="#home"><i>▦</i>Startseite</a><a href="#ha"><i>⌂</i>Home Assistant</a>
<a href="#wol"><i>⏻</i>Server-Start</a><a href="#deck"><i>⌨</i>PC-Deck</a><a href="#display"><i>☾</i>Bildschirmschoner</a><a href="#printer"><i>⎙</i>3D-Drucker</a><a href="#cal"><i>▤</i>Kalender</a><a href="#svc"><i>⇄</i>Dienste &amp; Ports</a>
<a href="#bridge"><i>⛓</i>Display-Bridge</a><a href="#fw"><i>⤓</i>Firmware</a><a href="#cfg"><i>{ }</i>Erweitert</a></nav><main>
<section class="card" data-page="status"><h2>Status</h2><div class="grid" id="status"></div></section>
<section class="card" data-page="home"><h2>Startseite des Displays</h2>
<p class="msg">So sind die Kacheln auf dem Display verteilt: bis zu 6 pro Seite, bis zu 4 Seiten. Auf dem Display wischst du nach links/rechts zwischen den Seiten.
Mit ◀ ▶ verschieben (auch auf die Nachbarseite), mit ✕ ausblenden, über „frei“ hinzufügen.</p>
<div id="hpages"></div><p class="msg" id="hunused"></p>
<div class="row"><button onclick="hpSave()">Speichern</button><button class="sec" onclick="hpAddPage()">+ Seite</button>
<button class="sec" onclick="hpLoad()">Verwerfen</button><span id="hpmsg" class="msg"></span></div></section>
<section class="card" data-page="wol"><h2>Server-Start (Wake-on-LAN)</h2>
<p class="msg">Das Display prüft den Proxmox-Server alle 20 s direkt (ohne Bridge). Ist er länger aus, schickt es ein Weck-Signal –
z. B. nach einem Stromausfall. Danach weitere Versuche im eingestellten Abstand, höchstens 6. Die MAC-Adresse wird über die Bridge automatisch erkannt und gespeichert.</p>
<div class="grid" id="wolstat" style="margin-bottom:12px"></div>
<div class="fgrid"><label class="chk"><input id="wl_en" type="checkbox"> automatisch wecken</label>
<label>MAC-Adresse<input id="wl_mac" placeholder="wird automatisch erkannt"></label>
<label>Server-Adresse<input id="wl_host" placeholder="leer = Proxmox-Adresse"></label>
<label>Wecken nach (Minuten aus)<input id="wl_after" type="number" min="1" max="60"></label>
<label>Wiederholen alle (Minuten)<input id="wl_rep" type="number" min="2" max="120"></label></div>
<div class="row"><button onclick="wlSave()">Speichern</button><button class="sec" onclick="wlNow()">Jetzt aufwecken</button><span id="wlmsg" class="msg"></span></div>
<p class="msg" style="margin-top:14px"><b>Am Server einmalig einstellen:</b> im BIOS „Wake on LAN“ bzw. „Power On by PCI-E“ an, „ErP/Deep Sleep“ aus,
und am besten „Restore on AC Power Loss: Power On“ – dann startet er nach einem Stromausfall sogar ganz von selbst. In Proxmox jede VM/jeden LXC unter
Optionen auf „Beim Booten starten: Ja“ stellen.</p></section>
<section class="card" data-page="deck"><h2>PC-Deck</h2>
<p class="msg">Das Display wird zum Stream-Deck für deinen Windows-PC: Lautstärke-Regler (SteelSeries Sonar), Apps, Tastenkürzel, Makros, PC-Werte.
Auf dem PC läuft dafür <b>HomelabDeck.exe</b> – dort baust du die Seiten im Browser-Editor. Der Agent verbindet sich selbst mit dem Display.</p>
<div class="grid" id="dkstat" style="margin-bottom:12px"></div>
<div class="fgrid"><label class="chk"><input id="dk_en" type="checkbox"> PC-Deck aktiv</label>
<label class="chk"><input id="dk_auto" type="checkbox"> immer zeigen, wenn der PC an ist</label>
<label>Port<input id="dk_port" type="number" min="1" max="65535"></label>
<label>Schlüssel (wie im Agent unter „Verbindung“)<input id="dk_key" placeholder="mind. 8 Zeichen" autocomplete="off"></label></div>
<div class="row"><button onclick="dkSave()">Speichern</button><button class="sec" onclick="dkGen()">Neuen Schlüssel erzeugen</button>
<button class="sec" onclick="dkWake()">PC einschalten</button><span id="dkmsg" class="msg"></span></div>
<p class="msg" style="margin-top:14px"><b>Einrichtung:</b> 1. <b>HomelabDeck.exe</b> auf dem PC starten – der Editor öffnet sich.
2. Dort unter <b>Verbindung</b> die Display-Adresse eintragen und den Schlüssel kopieren. 3. Hier einfügen und speichern.
Die Kachel <b>PC</b> kannst du unter „Startseite“ hinzufügen. Für „PC einschalten“ im BIOS des PCs Wake-on-LAN aktivieren.</p></section>
<section class="card" data-page="display"><h2>Bildschirmschoner</h2>
<p class="msg">Zeigt Uhr, Wetter, Termine und den Gesamtstatus. Antippen öffnet das Dashboard. Über das Schloss oben in der Mitte der Startseite geht es sofort zum Bildschirmschoner.</p>
<div class="fgrid"><label class="chk"><input id="sv_en" type="checkbox"> Bildschirmschoner aktiv</label>
<label>Wechseln nach (ohne Berührung)<select id="sv_to"><option value="30">30 Sekunden</option><option value="60">1 Minute</option><option value="120">2 Minuten</option>
<option value="300">5 Minuten</option><option value="600">10 Minuten</option><option value="900">15 Minuten</option><option value="1800">30 Minuten</option><option value="3600">1 Stunde</option></select></label>
<label>Wetter-Ort (Name)<input id="wx_name" maxlength="24"></label>
<label>Breitengrad<input id="wx_lat" type="number" step="0.0001"></label><label>Längengrad<input id="wx_lon" type="number" step="0.0001"></label></div>
<div class="row"><button onclick="dsSave()">Speichern</button><span id="dsmsg" class="msg"></span></div></section>
<section class="card" data-page="printer"><h2>3D-Drucker (Bambu Lab)</h2>
<p class="msg">Wird über die Display-Bridge direkt im Heimnetz abgefragt (ohne Cloud). Am Drucker unter <b>Einstellungen → WLAN</b> stehen
<b>IP-Adresse</b> und <b>Zugangscode</b> (LAN Access Code). Die <b>Seriennummer</b> findest du am Drucker unter Einstellungen → Gerät/Info oder in Bambu Studio bzw. der App unter Gerät.
Tipp: dem Drucker in der FritzBox eine feste IP geben.</p>
<div class="fgrid"><label>Name auf dem Display<input id="bb_name" maxlength="20" placeholder="3D-Drucker"></label>
<label>IP-Adresse<input id="bb_host" placeholder="192.168.178.xx"></label>
<label>Seriennummer<input id="bb_serial" placeholder="01P00A..."></label>
<label>Zugangscode<input id="bb_code" type="password" placeholder="8-stellig, vom Drucker-Display"></label></div>
<div class="row"><button onclick="bbSave()">Speichern</button><span id="bbstate" class="msg"></span><span id="bbmsg" class="msg"></span></div></section>
<section class="card" data-page="bridge"><h2>Display-Bridge</h2>
<p class="msg">Nach der Installation hält sich die Bridge selbst aktuell: nach jedem Neustart bzw. Update des Displays holt sie sich die passende Version (signiert mit dem Schlüssel).</p>
<p class="msg">Die Bridge läuft in einem kleinen LXC und übernimmt Proxmox, HTTPS- und Minecraft-Checks (spart RAM auf dem Display).
<b>Installation</b> in einem neuen Debian-LXC als root:</p>
<div class="row"><code id="brcmd" style="background:var(--bg);padding:8px 10px;border-radius:8px;user-select:all"></code>
<button class="sec" onclick="navigator.clipboard&&navigator.clipboard.writeText($('brcmd').textContent);$('brmsg').textContent='Kopiert'">Kopieren</button></div>
<div class="fgrid" style="margin-top:12px">
<label>Bridge-Adresse<input id="br_url" placeholder="http://192.168.178.90:8088"></label>
<label>Schlüssel<input id="br_key" placeholder="vom Installationsskript"></label></div>
<div class="row"><button onclick="brSave()">Speichern</button><span id="brstate" class="msg"></span><span id="brmsg" class="msg"></span></div></section>
<section class="card" data-page="ha"><h2>Home Assistant</h2>
<p class="msg">Token: Home Assistant → Profil → Sicherheit → „Langlebige Zugangstoken“. Danach speichern, „Geräte laden“ und bis zu 12 Geräte auswählen.</p>
<div class="fgrid"><label>Adresse<input id="ha_url" placeholder="http://192.168.178.75:8123"></label>
<label>Token<input id="ha_token" type="password" placeholder="langlebiger Zugangstoken"></label></div>
<div class="row"><button onclick="haSave()">Speichern</button><button class="sec" onclick="haLoad()">Geräte laden</button><span id="hamsg" class="msg"></span></div>
<div id="halist" style="margin-top:10px;max-height:60vh;overflow:auto"></div></section>
<section class="card" data-page="cal"><h2>Kalender</h2>
<p class="msg">iCal-Links (einer pro Zeile, max. 5). Google: Kalender-Einstellungen → „Privatadresse im iCal-Format“.
iCloud: Kalender teilen → „Öffentlicher Kalender“ (webcal://…). Wird über die Bridge abgeholt.</p>
<textarea id="cal_urls" style="min-height:90px" spellcheck="false" placeholder="https://calendar.google.com/calendar/ical/.../basic.ics"></textarea>
<div class="fgrid" style="margin-top:10px"><label>Tage im Voraus<input id="cal_days" type="number" min="1" max="31" value="7"></label></div>
<div class="row"><button onclick="calSave()">Speichern</button>
<button class="sec" onclick="fetch('/api/calendar/refresh',{method:'POST'}).then(()=>$('calmsg').innerHTML='<span class=&quot;ok&quot;>Wird aktualisiert – in ca. 10–20 s auf dem Display.</span>')">Jetzt aktualisieren</button>
<span id="calmsg" class="msg"></span></div></section>
<section class="card" data-page="svc"><h2>Dienste &amp; Ports</h2>
<p class="msg">Jeder Eintrag ist ein Check, den das Display regelmäßig prüft. Wählst du einen Gast, wird automatisch dessen IP benutzt.</p>
<div style="overflow-x:auto"><table id="svtab"><thead><tr><th></th><th>Name</th><th>Gast / Adresse</th><th>Art</th><th>Port</th><th>Status</th><th></th></tr></thead><tbody></tbody></table></div>
<div class="row"><button onclick="svEdit(-1)">+ Port hinzufügen</button><span id="svmsg" class="msg"></span></div>
<form id="svform" class="card" style="display:none;margin-top:12px" onsubmit="svSave(event)">
<div class="fgrid">
<label>Name<input id="f_name" required placeholder="z. B. Home Assistant"></label>
<label>Gast<select id="f_vmid" onchange="svGuest()"></select></label>
<label>Adresse (nur ohne Gast)<input id="f_host" placeholder="192.168.178.75 oder ha.tamaragha.de"></label>
<label>Art<select id="f_type" onchange="svType()"><option value="http">HTTP</option><option value="https">HTTPS</option><option value="tcp">TCP (Port offen?)</option><option value="dns">DNS</option><option value="minecraft">Minecraft</option></select></label>
<label>Port<input id="f_port" type="number" min="1" max="65535" required></label>
<label id="l_path">Pfad<input id="f_path" value="/"></label>
<label id="l_query">DNS-Name zum Testen<input id="f_query" value="google.com"></label>
<label class="chk"><input id="f_en" type="checkbox" checked> aktiv</label>
</div>
<div class="row"><button type="submit">Speichern</button><button type="button" class="sec" onclick="svClose()">Abbrechen</button></div>
</form></section>
<section class="card" data-page="cfg"><h2>Konfiguration (JSON)</h2>
<p class="msg">Änderungen an Display und LED wirken sofort. Hostname, Netzwerk (feste IP), Zeitzone und Passwort nach einem Neustart.
<br><b>Proxmox:</b> unter <code>hosts</code> den <code>tokenSecret</code> eintragen.
<code>ignoreVmids</code>: Gäste, die aus sein dürfen, z. B. <code>[200]</code>.
<code>ipOverrides</code>: IP-Anzeige für VMs ohne Guest Agent, z. B. <code>{"100": "192.168.178.75"}</code>.</p>
<textarea id="cfg" spellcheck="false"></textarea>
<div class="row"><button onclick="saveCfg()">Speichern</button><button class="sec" onclick="loadCfg()">Neu laden</button>
<a class="btn" style="background:transparent;color:var(--acc);border:1px solid var(--acc);text-decoration:none" href="/api/config?download=1">Backup herunterladen</a>
<span id="cfgmsg" class="msg"></span></div></section>
<section class="card" data-page="fw"><h2>Firmware-Update</h2>
<p class="msg">Datei <code>homelab-display-…-ota-update.bin</code> auswählen. Die Konfiguration bleibt erhalten.</p>
<input type="file" id="fw" accept=".bin"><div class="row"><button onclick="upload()">Hochladen und installieren</button></div>
<progress id="prog" value="0" max="100" hidden></progress><p id="fwmsg" class="msg"></p></section>
<section class="card" data-page="status"><h2>Aktionen</h2><div class="row">
<button class="sec" onclick="post('/api/calibrate','Kalibrierung läuft am Display')">Touch kalibrieren</button>
<button class="sec" onclick="post('/api/reboot','Neustart …')">Neustart</button>
<button class="danger" onclick="if(confirm('WLAN-Zugangsdaten löschen? Danach startet der Einrichtungs-Hotspot.'))post('/api/wifireset','WLAN gelöscht, Neustart …')">WLAN zurücksetzen</button>
<span id="actmsg" class="msg"></span></div></section>
</main></div><script>
const $=id=>document.getElementById(id);
function kv(k,v){return `<div class="kv"><b>${k}</b>${v}</div>`}
async function status(){try{const s=await (await fetch('/api/status')).json();
$('ver').innerHTML=`Firmware ${s.version}<br>${s.hostname}.local · ${s.ip}`;
wlStat(s);dkStat(s);$('bbstate').innerHTML=!s.bambu?'nicht eingerichtet':s.bambuOk?'<span class="ok">'+esc(s.bambu)+'</span>':'<span class="err">'+esc(s.bambu)+'</span>';
$('brcmd').textContent=`bash <(curl -fsSL http://${s.ip}/bridge/install.sh)`;
$('brstate').innerHTML=(!s.bridgeUrl?'nicht eingerichtet (Display fragt Proxmox direkt)':s.bridgeOk?'<span class="ok">verbunden</span>':'<span class="err">keine Verbindung</span>')+
(s.bridgeVer=='alt'?' · <span class="err">veraltet – Installationsbefehl einmal neu ausführen</span>':s.bridgeVer?` · Version ${esc(s.bridgeVer)} (aktualisiert sich selbst)`:'');
$('status').innerHTML=kv('WLAN',`${s.ssid} (${s.rssi} dBm)`)+kv('Laufzeit',s.uptime)+kv('Freier RAM',`${s.heapKB} KB (Block ${s.maxBlockKB} KB, min ${s.minHeapKB} KB)`)+
kv('SD-Karte',s.sd?`${s.sdUsedMB} / ${s.sdTotalMB} MB`:'<span class="err">nicht gefunden</span>')+
kv('Lichtsensor (roh)',s.ldr)+kv('Helligkeit',`${s.brightness} %`)+kv('Datenquelle',s.demo?'<span style="color:var(--warn)">Demo</span>':'Live')+
kv('Probleme',s.problems?`<span class="err">${s.problems}</span>`:'<span class="ok">keine</span>')}catch(e){}}
async function loadCfg(){const r=await fetch('/api/config');$('cfg').value=await r.text();$('cfgmsg').textContent=''}
async function saveCfg(){let t=$('cfg').value;try{JSON.parse(t)}catch(e){$('cfgmsg').innerHTML='<span class="err">Ungültiges JSON: '+e.message+'</span>';return}
const r=await fetch('/api/config',{method:'POST',headers:{'Content-Type':'application/json'},body:t});const m=await r.text();
$('cfgmsg').innerHTML=r.ok?'<span class="ok">'+m+'</span>':'<span class="err">'+m+'</span>';if(r.ok)loadCfg()}
async function post(u,m){$('actmsg').textContent=m;await fetch(u,{method:'POST'})}
function upload(){const f=$('fw').files[0];if(!f){$('fwmsg').textContent='Bitte zuerst eine .bin-Datei wählen.';return}
const x=new XMLHttpRequest(),fd=new FormData();fd.append('firmware',f);$('prog').hidden=false;
x.upload.onprogress=e=>{if(e.lengthComputable)$('prog').value=e.loaded/e.total*100};
x.onload=()=>{$('fwmsg').innerHTML=x.status==200?'<span class="ok">Installiert – das Display startet neu.</span>':'<span class="err">Fehler: '+x.responseText+'</span>'};
x.open('POST','/update');x.send(fd);$('fwmsg').textContent='Lade hoch …'}
let CFG=null,GUESTS=[],SVST=[],EDIT=-1;
const PORTS={http:80,https:443,dns:53,minecraft:25565,tcp:''};
const COL={ok:'var(--ok)',warn:'var(--warn)',error:'var(--err)',unknown:'var(--muted)'};
async function brSave(){CFG.bridge={url:$('br_url').value.trim().replace(/\/+$/,''),key:$('br_key').value.trim()};
$('brmsg').textContent='';if(await svPost()){$('brmsg').innerHTML='<span class="ok">Gespeichert – Daten kommen in ca. 10 s über die Bridge.</span>'}}
let HAENT=[];
async function haSave(){CFG.homeassistant=Object.assign(CFG.homeassistant||{},{url:$('ha_url').value.trim().replace(/\/+$/,''),token:$('ha_token').value.trim()});
const sel=[...document.querySelectorAll('.hachk:checked')].map(c=>({id:c.value,name:(document.querySelector('.hanm[data-id="'+c.value+'"]')||{value:''}).value.trim().slice(0,24),icon:(document.querySelector('.haic[data-id="'+c.value+'"]')||{value:''}).value}));
if(HAENT.length)CFG.homeassistant.entities=sel;
if(sel.length>12){$('hamsg').innerHTML='<span class="err">Maximal 12 Geräte</span>';return}
if(await svPost())$('hamsg').innerHTML='<span class="ok">Gespeichert</span>'}
async function haLoad(){$('hamsg').textContent='Lade Geräte ...';const r=await (await fetch('/api/ha/entities')).json();
if(!r.ok){$('hamsg').innerHTML='<span class="err">'+esc(r.error)+'</span>';return}
HAENT=r.entities;const cur=((CFG.homeassistant||{}).entities||[]);const chosen=new Set(cur.map(e=>e.id));const NM={},IC={};cur.forEach(e=>{NM[e.id]=e.name||'';IC[e.id]=e.icon||''});
HAENT.sort((a,b)=>{const ia=cur.findIndex(e=>e.id==a.id),ib=cur.findIndex(e=>e.id==b.id);return (ia<0?999:ia)-(ib<0?999:ib)});
const ICO=[['','Symbol: automatisch'],['light','Licht'],['plug','Steckdose'],['switch','Schalter'],['fan','Ventilator'],['heat','Heizung'],['thermo','Thermometer'],['ac','Klima'],['tv','Fernseher'],['pc','Computer'],['server','Server'],['music','Musik'],['coffee','Kaffee'],['water','Wasser'],['door','Tür'],['garage','Garage'],['blinds','Rollladen'],['lock','Schloss'],['scene','Szene'],['power','Strom']];
const L={light:'Licht',switch:'Schalter',input_boolean:'Schalter',fan:'Ventilator',scene:'Szene',script:'Skript',button:'Knopf',input_button:'Knopf',cover:'Tor/Rollladen',lock:'Schloss',climate:'Thermostat',automation:'Automation',siren:'Sirene',humidifier:'Luftbefeuchter'};
$('halist').innerHTML='<div style="overflow-x:auto"><table><tbody>'+HAENT.map(e=>`<tr><td><input type="checkbox" class="hachk" value="${esc(e.id)}" ${chosen.has(e.id)?'checked':''}></td><td><input class="hanm" data-id="${esc(e.id)}" placeholder="${esc(e.name)}" value="${esc(NM[e.id]||'')}" style="width:11em" title="Eigener Name fürs Display (leer = Name aus Home Assistant)"></td><td><select class="haic" data-id="${esc(e.id)}" title="Symbol auf dem Display">${ICO.map(o=>`<option value="${o[0]}" ${(IC[e.id]||'')==o[0]?'selected':''}>${o[1]}</option>`).join('')}</select></td><td class="msg">${L[e.domain]||e.domain}</td><td class="msg">${esc(e.id)}</td></tr>`).join('')+'</tbody></table></div>';
$('hamsg').innerHTML=`${HAENT.length} Geräte gefunden – Haken setzen, optional eigenen Namen eintragen, dann <b>Speichern</b>`}
async function calSave(){CFG.calendar={urls:$('cal_urls').value.split(/\n/).map(s=>s.trim()).filter(s=>s),days:parseInt($('cal_days').value)||7};
$('calmsg').textContent='';if(await svPost())$('calmsg').innerHTML='<span class="ok">Gespeichert – Termine erscheinen in ca. 10–20 s.</span>'}
async function svLoad(){CFG=await (await fetch('/api/config')).json();const b=CFG.bridge||{};
const h=CFG.homeassistant||{};if(document.activeElement.id!='ha_url'&&document.activeElement.id!='ha_token'){$('ha_url').value=h.url||'';$('ha_token').value=h.token||'';}
const c=CFG.calendar||{};if(document.activeElement.id!='cal_urls'){$('cal_urls').value=(c.urls||[]).join('\n');$('cal_days').value=c.days||7;}
if(document.activeElement.id!='br_url'&&document.activeElement.id!='br_key'){$('br_url').value=b.url||'';$('br_key').value=b.key||'';}bbFill();dsFill();wlFill();dkFill();GUESTS=await (await fetch('/api/guests')).json();await svStatus();}
async function svStatus(){try{SVST=await (await fetch('/api/services')).json()}catch(e){SVST=[]}svRender()}
function gName(v){const g=GUESTS.find(x=>x.vmid==v);return g?`${g.name} (${g.vmid})`:`Gast ${v}`}
function esc(s){return String(s??'').replace(/[&<>"]/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;'}[c]))}
function svRender(){const tb=document.querySelector('#svtab tbody');if(!CFG)return;
tb.innerHTML=(CFG.services||[]).map((s,i)=>{const st=SVST.find(x=>x.name==s.name)||{};
const where=s.vmid?gName(s.vmid)+(s.host?' · '+esc(s.host):''):esc(s.host);
const txt=s.enabled===false?'aus':st.health=='ok'?(st.ms+' ms'+(st.extra?' · '+esc(st.extra):'')):(esc(st.problem)||'–');
return `<tr><td><span class="dot" style="background:${COL[st.health]||COL.unknown}"></span></td><td>${esc(s.name)}</td><td>${where}</td><td>${s.type.toUpperCase()}</td><td>${s.port}</td><td>${txt}</td>
<td><button class="sec" onclick="svEdit(${i})">Bearbeiten</button> <button class="danger" onclick="svDel(${i})">Löschen</button></td></tr>`}).join('')||'<tr><td colspan="7" class="msg">Noch keine Ports eingetragen.</td></tr>'}
function svType(){const t=$('f_type').value;$('l_path').style.display=(t=='http'||t=='https')?'':'none';$('l_query').style.display=t=='dns'?'':'none';
if(EDIT<0||!$('f_port').value)$('f_port').value=PORTS[t]}
function svGuest(){$('f_host').disabled=false;if($('f_vmid').value!='0')$('f_host').placeholder='leer = IP des Gasts';else $('f_host').placeholder='192.168.178.75 oder ha.tamaragha.de'}
function svEdit(i){EDIT=i;const s=i>=0?CFG.services[i]:{name:'',vmid:0,host:'',type:'http',port:80,path:'/',query:'google.com',enabled:true};
$('f_vmid').innerHTML='<option value="0">— kein Gast (Adresse angeben) —</option>'+GUESTS.map(g=>`<option value="${g.vmid}">${esc(g.name)} (${g.vmid})${g.ip?' – '+g.ip:''}</option>`).join('');
$('f_name').value=s.name;$('f_vmid').value=s.vmid||0;$('f_host').value=s.host||'';$('f_type').value=s.type;$('f_port').value=s.port;
$('f_path').value=s.path||'/';$('f_query').value=s.query||'google.com';$('f_en').checked=s.enabled!==false;
$('svform').style.display='';svType();svGuest();$('f_name').focus()}
function svClose(){$('svform').style.display='none';EDIT=-1}
async function svPost(){const r=await fetch('/api/config',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(CFG)});
const m=await r.text();$('svmsg').innerHTML=r.ok?'<span class="ok">Gespeichert – das Display prüft gleich neu.</span>':'<span class="err">'+esc(m)+'</span>';
if(r.ok){await svLoad();loadCfg();setTimeout(svStatus,4000)}return r.ok}
async function svSave(e){e.preventDefault();const t=$('f_type').value,vm=parseInt($('f_vmid').value)||0,host=$('f_host').value.trim();
if(!vm&&!host){$('svmsg').innerHTML='<span class="err">Bitte einen Gast wählen oder eine Adresse eingeben.</span>';return}
const s={name:$('f_name').value.trim(),vmid:vm,host:host,type:t,port:parseInt($('f_port').value),enabled:$('f_en').checked};
if(t=='http'||t=='https')s.path=$('f_path').value||'/';if(t=='dns')s.query=$('f_query').value||'google.com';
const backup=JSON.stringify(CFG.services);CFG.services=CFG.services||[];if(EDIT>=0)CFG.services[EDIT]=s;else CFG.services.push(s);
if(await svPost())svClose();else CFG.services=JSON.parse(backup)}
async function svDel(i){if(!confirm('"'+CFG.services[i].name+'" löschen?'))return;CFG.services.splice(i,1);await svPost()}
function nav(){const pg=(location.hash||'#status').slice(1);let found=false;
document.querySelectorAll('section[data-page]').forEach(s=>{const on=s.dataset.page==pg;s.classList.toggle('show',on);if(on)found=true});
if(!found){location.hash='#status';return}
document.querySelectorAll('#nav a').forEach(a=>a.classList.toggle('act',a.getAttribute('href')=='#'+pg));window.scrollTo(0,0)}
window.addEventListener('hashchange',nav);nav();
// ---- Startseite (Kacheln) ----
const TILES={pve:'Proxmox',guests:'Gäste',ha:'Zuhause',net:'Internet',events:'Ereignisse',system:'System',bambu:'3D-Drucker',calendar:'Termine',weather:'Wetter',pc:'PC'};
let HP=null;
function hpLoad(){HP=JSON.parse(JSON.stringify(((CFG||{}).home||{}).pages||[["pve","guests","ha","net","events","bambu"],["system"]]));hpRender();$('hpmsg').textContent=''}
function hpUnused(){const used=new Set(HP.flat());return Object.keys(TILES).filter(k=>!used.has(k))}
function hpRender(){const un=hpUnused();
$('hpages').innerHTML=HP.map((p,i)=>`<div class="hpage"><div class="row" style="margin:0 0 6px"><b>Seite ${i+1}</b>${HP.length>1?`<button class="danger" style="padding:3px 10px;font-size:12px" onclick="hpDelPage(${i})">Seite entfernen</button>`:''}</div><div class="hgrid">`+
[0,1,2,3,4,5].map(j=>{const k=p[j];if(k)return `<div class="htile"><b>${TILES[k]||k}</b><div class="tb"><button class="sec" onclick="hpMove(${i},${j},-1)" title="nach links">◀</button><button class="sec" onclick="hpMove(${i},${j},1)" title="nach rechts">▶</button>${k=='system'?'':`<button class="danger" onclick="hpDel(${i},${j})" title="ausblenden">✕</button>`}</div></div>`;
if(j==p.length&&un.length)return `<div class="htile free"><select onchange="hpAdd(${i},this.value)"><option value="">+ frei</option>${un.map(u=>`<option value="${u}">${TILES[u]}</option>`).join('')}</select></div>`;
return `<div class="htile free"><span class="msg" style="text-align:center">frei</span></div>`}).join('')+'</div></div>').join('');
$('hunused').textContent=un.length?'Nicht angezeigt: '+un.map(u=>TILES[u]).join(', '):''}
function hpMove(i,j,d){const p=HP[i];const k=p[j];
if(j+d>=0&&j+d<p.length){p[j]=p[j+d];p[j+d]=k}
else if(d<0&&i>0&&HP[i-1].length<6){p.splice(j,1);HP[i-1].push(k)}
else if(d>0&&i<HP.length-1&&HP[i+1].length<6){p.splice(j,1);HP[i+1].unshift(k)}
HP=HP.filter((x,n)=>x.length||HP.length==1);hpRender()}
function hpDel(i,j){HP[i].splice(j,1);if(!HP[i].length&&HP.length>1)HP.splice(i,1);hpRender()}
function hpAdd(i,k){if(k&&HP[i].length<6)HP[i].push(k);hpRender()}
function hpAddPage(){if(HP.length>=4){$('hpmsg').innerHTML='<span class="err">Maximal 4 Seiten</span>';return}HP.push([]);hpRender()}
function hpDelPage(i){if(HP[i].includes('system')){$('hpmsg').innerHTML='<span class="err">Die System-Kachel muss bleiben – erst auf eine andere Seite schieben.</span>';return}HP.splice(i,1);hpRender()}
async function hpSave(){const pages=HP.filter(p=>p.length);if(!pages.length)return;CFG.home={pages:pages};
if(await svPost()){$('hpmsg').innerHTML='<span class="ok">Gespeichert – das Display baut die Startseite neu auf.</span>'}else $('hpmsg').innerHTML=$('svmsg').innerHTML}
// ---- Wake-on-LAN ----
let WLS={};
function wlFill(){if(['wl_mac','wl_host','wl_after','wl_rep'].includes(document.activeElement.id))return;const w=(CFG||{}).wol||{};
$('wl_en').checked=!!w.enabled;$('wl_mac').value=w.mac||'';$('wl_host').value=w.host||'';$('wl_after').value=w.afterMin||3;$('wl_rep').value=w.repeatMin||10}
function wlStat(s){$('wolstat').innerHTML=kv('Server',s.wolReach==1?'<span class="ok">an</span>':s.wolReach==0?'<span class="err">aus / nicht erreichbar</span>':'wird geprüft')+
kv('Adresse',esc(s.wolHost||'–'))+kv('MAC',esc(s.wolMac||'noch nicht erkannt'))+kv('Zuletzt geweckt',esc(s.wolSent||'–')+(s.wolTries?` (Versuch ${s.wolTries})`:''))}
async function wlSave(){const mac=$('wl_mac').value.trim().toUpperCase().replace(/-/g,':');
CFG.wol={enabled:$('wl_en').checked,mac:mac,host:$('wl_host').value.trim(),port:((CFG.wol||{}).port)||8006,afterMin:parseInt($('wl_after').value)||3,repeatMin:parseInt($('wl_rep').value)||10};
if(await svPost())$('wlmsg').innerHTML='<span class="ok">Gespeichert</span>';else $('wlmsg').innerHTML=$('svmsg').innerHTML}
async function wlNow(){const r=await fetch('/api/wol',{method:'POST'});$('wlmsg').innerHTML=(r.ok?'<span class="ok">':'<span class="err">')+esc(await r.text())+'</span>'}
// ---- PC-Deck ----
function dkFill(){if(['dk_port','dk_key'].includes(document.activeElement.id))return;const d=(CFG||{}).deck||{};
$('dk_en').checked=d.enabled!==false;$('dk_auto').checked=d.autoShow!==false;$('dk_port').value=d.port||7777;$('dk_key').value=d.key||''}
function dkStat(s){const d=s.deck||{};$('dkstat').innerHTML=kv('Agent',d.connected?'<span class="ok">verbunden</span>':d.enabled?'wartet auf Verbindung':'aus')+
kv('PC',esc(d.pcName||'–')+(d.pcIp?' · '+esc(d.pcIp):''))+kv('Agent-Version',esc(d.agentVer||'–'))+kv('MAC (für Einschalten)',esc(d.pcMac||'noch unbekannt'))+
(d.error?kv('Letzte Meldung','<span class="err">'+esc(d.error)+'</span>'):'')}
function dkGen(){const b=new Uint8Array(12);crypto.getRandomValues(b);$('dk_key').value=[...b].map(x=>x.toString(16).padStart(2,'0')).join('');
$('dkmsg').textContent='Speichern nicht vergessen – und denselben Schlüssel im Agent eintragen'}
async function dkSave(){const old=(CFG||{}).deck||{};CFG.deck={enabled:$('dk_en').checked,autoShow:$('dk_auto').checked,port:parseInt($('dk_port').value)||7777,key:$('dk_key').value.trim(),pcMac:old.pcMac||'',pcName:old.pcName||''};
if(await svPost())$('dkmsg').innerHTML='<span class="ok">Gespeichert</span>';else $('dkmsg').innerHTML=$('svmsg').innerHTML}
async function dkWake(){const r=await fetch('/api/deck/wake',{method:'POST'});$('dkmsg').innerHTML=(r.ok?'<span class="ok">':'<span class="err">')+esc(await r.text())+'</span>'}
// ---- Bildschirmschoner ----
function dsFill(){if(['sv_to','wx_name','wx_lat','wx_lon'].includes(document.activeElement.id))return;const s=(CFG||{}).screensaver||{},w=(CFG||{}).weather||{};
$('sv_en').checked=s.enabled!==false;const to=s.timeoutS||120,sel=$('sv_to');
if(![...sel.options].some(o=>o.value==to)){const o=document.createElement('option');o.value=to;o.textContent=to+' Sekunden';sel.appendChild(o)}sel.value=to;
$('wx_name').value=w.name||'';$('wx_lat').value=w.lat??'';$('wx_lon').value=w.lon??''}
async function dsSave(){CFG.screensaver={enabled:$('sv_en').checked,timeoutS:parseInt($('sv_to').value)||120};
CFG.weather={name:$('wx_name').value.trim()||'Wetter',lat:parseFloat($('wx_lat').value)||51.2198,lon:parseFloat($('wx_lon').value)||7.6273};
if(await svPost())$('dsmsg').innerHTML='<span class="ok">Gespeichert – gilt sofort.</span>';else $('dsmsg').innerHTML=$('svmsg').innerHTML}
// ---- 3D-Drucker ----
function bbFill(){const b=(CFG||{}).bambu||{};if(['bb_name','bb_host','bb_serial','bb_code'].includes(document.activeElement.id))return;
$('bb_name').value=b.name||'3D-Drucker';$('bb_host').value=b.host||'';$('bb_serial').value=b.serial||'';$('bb_code').value=b.code||''}
async function bbSave(){CFG.bambu={name:$('bb_name').value.trim()||'3D-Drucker',host:$('bb_host').value.trim(),serial:$('bb_serial').value.trim().toUpperCase(),code:$('bb_code').value.trim()};
if(await svPost())$('bbmsg').innerHTML='<span class="ok">Gespeichert – erste Daten nach ca. 10–20 s.</span>';else $('bbmsg').innerHTML=$('svmsg').innerHTML}
status();loadCfg();svLoad().then(()=>{hpLoad();bbFill()});setInterval(status,5000);setInterval(svStatus,10000);
</script></body></html>)HTML";

static bool auth() {
  if (server.authenticate(WEB_USER, g_settings.webPassword.c_str())) return true;
  server.requestAuthentication(BASIC_AUTH, FW_NAME, "Anmeldung erforderlich");
  return false;
}

static String uptimeStr() {
  uint32_t s = millis() / 1000;
  char b[32];
  snprintf(b, sizeof(b), "%u T %02u:%02u:%02u", s / 86400, (s % 86400) / 3600, (s % 3600) / 60, s % 60);
  return b;
}

static String fmtTime(uint32_t epoch) {
  time_t t = epoch; struct tm tm; localtime_r(&t, &tm);
  char b[24]; strftime(b, sizeof(b), "%d.%m. %H:%M", &tm);
  return b;
}

static void scheduleReboot() { s_rebootPending = true; s_rebootAt = millis() + 800; }

namespace webui {

void begin(std::function<void()> onCalibrate, std::function<void()> onConfigChanged) {
  s_onCalibrate = onCalibrate;
  s_onConfigChanged = onConfigChanged;

  server.on("/", HTTP_GET, []() {
    if (!auth()) return;
    server.send_P(200, "text/html; charset=utf-8", PAGE);
  });

  server.on("/api/status", HTTP_GET, []() {
    if (!auth()) return;
    JsonDocument d;
    d["version"] = FW_VERSION;
    d["hostname"] = g_settings.hostname;
    d["ip"] = net::ip();
    d["ssid"] = WiFi.SSID();
    d["rssi"] = net::rssi();
    d["uptime"] = uptimeStr();
    d["heapKB"] = ESP.getFreeHeap() / 1024;
    d["maxBlockKB"] = ESP.getMaxAllocHeap() / 1024;
    d["minHeapKB"] = ESP.getMinFreeHeap() / 1024;
    d["sd"] = settings::sdMounted();
    d["sdUsedMB"] = (uint32_t)settings::sdUsedMB();
    d["sdTotalMB"] = (uint32_t)settings::sdTotalMB();
    d["ldr"] = hal_display::ldrRaw();
    d["brightness"] = hal_display::brightness() * 100 / 255;
    d["demo"] = g_state.demo;
    d["problems"] = g_state.problems.size();
    d["bridgeUrl"] = g_settings.bridgeUrl;
    {
      wol::Status ws = wol::status();
      d["wolReach"] = ws.reachable;
      d["wolHost"] = ws.host;
      d["wolMac"] = ws.mac;
      d["wolSent"] = ws.lastSentEpoch ? fmtTime(ws.lastSentEpoch) : String("");
      d["wolTries"] = ws.tries;
    }
    {
      deck::Status ds = deck::status();
      JsonObject dk = d["deck"].to<JsonObject>();
      dk["enabled"] = ds.enabled;
      dk["connected"] = ds.connected;
      dk["pcName"] = ds.pcName.length() ? ds.pcName : g_settings.deckPcName;
      dk["pcIp"] = ds.pcIp;
      dk["pcMac"] = ds.pcMac.length() ? ds.pcMac : g_settings.deckPcMac;
      dk["agentVer"] = ds.agentVer;
      dk["error"] = ds.lastError;
    }
    d["bridgeVer"] = bridge::remoteVersion();
    d["bridgeWant"] = BRIDGE_VERSION;
    bool bridgeErr = false;
    for (auto &p : g_state.problems) if (p.title == "Display-Bridge") bridgeErr = true;
    d["bridgeOk"] = g_settings.bridgeUrl.length() && !bridgeErr && !g_state.nodes.empty();
    {
      const BambuInfo &b = g_state.bambu;
      d["bambu"] = !b.configured ? "" : b.ok ? (b.stateText + (b.state == "RUNNING" ? " · " + String(b.progress) + " %" : String(""))) : String("– ") + b.error;
      d["bambuOk"] = b.ok;
    }
    String out; serializeJson(d, out);
    server.send(200, "application/json", out);
  });

  // Bridge-Installation: ohne Anmeldung, enthält keine Geheimnisse
  server.on("/bridge/bridge.py", HTTP_GET, []() {
    server.send_P(200, "text/x-python; charset=utf-8", BRIDGE_PY);
  });
  // Selbst-Aktualisierung der Bridge: Version abfragen bzw. signierte bridge.py holen
  server.on("/bridge/version", HTTP_GET, []() { server.send(200, "text/plain", BRIDGE_VERSION); });
  server.on("/bridge/update", HTTP_GET, []() {
    if (!g_settings.bridgeKey.length()) { server.send(404, "text/plain", "kein Bridge-Schlüssel eingetragen"); return; }
    static String sig, sigKey;
    if (sigKey != g_settings.bridgeKey || !sig.length()) {   // HMAC-SHA256(Schlüssel, bridge.py), einmal berechnen
      uint8_t mac[32];
      mbedtls_md_hmac(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), (const uint8_t *)g_settings.bridgeKey.c_str(),
                      g_settings.bridgeKey.length(), (const uint8_t *)BRIDGE_PY, strlen_P(BRIDGE_PY), mac);
      sig = "";
      for (uint8_t b : mac) { char h[3]; snprintf(h, 3, "%02x", b); sig += h; }
      sigKey = g_settings.bridgeKey;
    }
    server.sendHeader("X-Bridge-Sig", sig);
    server.sendHeader("X-Bridge-Version", BRIDGE_VERSION);
    server.send_P(200, "text/x-python; charset=utf-8", BRIDGE_PY);
  });
  server.on("/bridge/install.sh", HTTP_GET, []() {
    String s = FPSTR(BRIDGE_INSTALL);
    s.replace("__DISPLAY_URL__", "http://" + net::ip());
    server.send(200, "text/x-shellscript; charset=utf-8", s);
  });

  server.on("/api/wol", HTTP_POST, []() {
    if (!auth()) return;
    bool ok = wol::wakeNow();
    server.send(ok ? 200 : 400, "text/plain", ok ? "Weck-Signal gesendet" : "Keine MAC-Adresse bekannt oder WLAN getrennt");
  });

  server.on("/api/deck/wake", HTTP_POST, []() {
    if (!auth()) return;
    bool ok = deck::wakePc();
    server.send(ok ? 200 : 400, "text/plain", ok ? "Weck-Signal an den PC gesendet" : "MAC-Adresse des PCs unbekannt (Agent einmal verbinden) oder WLAN getrennt");
  });

  server.on("/api/guests", HTTP_GET, []() {
    if (!auth()) return;
    JsonDocument d;
    JsonArray a = d.to<JsonArray>();
    for (auto &g : g_state.guests) {
      JsonObject o = a.add<JsonObject>();
      o["vmid"] = g.vmid; o["name"] = g.name; o["ip"] = g.ip; o["running"] = g.running; o["lxc"] = g.isLxc;
    }
    String out; serializeJson(d, out);
    server.send(200, "application/json; charset=utf-8", out);
  });

  server.on("/api/services", HTTP_GET, []() {
    if (!auth()) return;
    JsonDocument d;
    JsonArray a = d.to<JsonArray>();
    for (auto &x : g_state.services) {
      JsonObject o = a.add<JsonObject>();
      o["name"] = x.name; o["target"] = x.target; o["ms"] = x.responseMs; o["problem"] = x.problem; o["extra"] = x.extra;
      o["health"] = x.health == Health::Ok ? "ok" : x.health == Health::Warn ? "warn" : x.health == Health::Error ? "error" : "unknown";
    }
    String out; serializeJson(d, out);
    server.send(200, "application/json; charset=utf-8", out);
  });

  server.on("/api/config", HTTP_GET, []() {
    if (!auth()) return;
    if (server.hasArg("download"))
      server.sendHeader("Content-Disposition", "attachment; filename=homelab-display-config.json");
    server.send(200, "application/json; charset=utf-8", settings::toJson(true));
  });

  server.on("/api/config", HTTP_POST, []() {
    if (!auth()) return;
    String err;
    if (!settings::fromJson(server.arg("plain"), err)) { server.send(400, "text/plain; charset=utf-8", err); return; }
    if (!settings::save()) { server.send(500, "text/plain; charset=utf-8", "Speichern fehlgeschlagen"); return; }
    eventlog::add(Health::Unknown, "Konfiguration geändert (Web)");
    if (s_onConfigChanged) s_onConfigChanged();
    server.send(200, "text/plain; charset=utf-8", "Gespeichert.");
  });

  // Geräteliste aus Home Assistant (über die Bridge, die hat genug RAM für die große Antwort)
  server.on("/api/ha/entities", HTTP_GET, []() {
    if (!auth()) return;
    if (!g_settings.bridgeUrl.length()) {
      server.send(200, "application/json", "{\"ok\":false,\"error\":\"Für die Geräteliste wird die Bridge benötigt\",\"entities\":[]}");
      return;
    }
    if (!g_settings.haToken.length()) {
      server.send(200, "application/json", "{\"ok\":false,\"error\":\"Bitte zuerst Adresse und Token speichern\",\"entities\":[]}");
      return;
    }
    JsonDocument req;
    req["url"] = g_settings.haUrl;
    req["token"] = g_settings.haToken;
    String json, body;
    serializeJson(req, json);
    int code = bridge::post("/api/v1/ha/entities", json, body, 15000);
    if (code != 200) body = "{\"ok\":false,\"error\":\"Bridge nicht erreichbar\",\"entities\":[]}";
    server.send(200, "application/json; charset=utf-8", body);
  });

  server.on("/api/calendar/refresh", HTTP_POST, []() {
    if (!auth()) return;
    calendar::refresh();
    worker::wake();
    server.send(200, "text/plain; charset=utf-8", "OK");
  });

  server.on("/api/reboot", HTTP_POST, []() {
    if (!auth()) return;
    server.send(200, "text/plain", "OK");
    scheduleReboot();
  });

  server.on("/api/calibrate", HTTP_POST, []() {
    if (!auth()) return;
    server.send(200, "text/plain", "OK");
    if (s_onCalibrate) s_onCalibrate();
  });

  server.on("/api/wifireset", HTTP_POST, []() {
    if (!auth()) return;
    server.send(200, "text/plain", "OK");
    net::resetWifi();
    scheduleReboot();
  });

  // Firmware-Update per Browser
  server.on("/update", HTTP_POST,
    []() {
      if (!s_uploadAuthOk) { server.requestAuthentication(BASIC_AUTH, FW_NAME); return; }
      bool ok = !Update.hasError();
      server.send(ok ? 200 : 500, "text/plain; charset=utf-8", ok ? "OK" : Update.errorString());
      if (ok) scheduleReboot();
    },
    []() {
      HTTPUpload &up = server.upload();
      if (up.status == UPLOAD_FILE_START) {
        s_uploadAuthOk = server.authenticate(WEB_USER, g_settings.webPassword.c_str());
        if (!s_uploadAuthOk) return;
        Serial.printf("[web] Firmware-Upload: %s\n", up.filename.c_str());
        ui::showBoot("Firmware-Update läuft ...\nBitte nicht ausschalten");
        if (!Update.begin(UPDATE_SIZE_UNKNOWN, U_FLASH)) Update.printError(Serial);
      } else if (!s_uploadAuthOk) {
        return;
      } else if (up.status == UPLOAD_FILE_WRITE) {
        if (Update.write(up.buf, up.currentSize) != up.currentSize) Update.printError(Serial);
        static uint32_t lastShown = 0;
        if (up.totalSize - lastShown >= 128 * 1024 || up.totalSize < lastShown) {
          lastShown = up.totalSize;
          String t = "Firmware-Update läuft ...\n" + String(up.totalSize / 1024) + " KB empfangen\nBitte nicht ausschalten";
          ui::showBoot(t.c_str());
        }
      } else if (up.status == UPLOAD_FILE_END) {
        if (Update.end(true)) {
          ui::showBoot("Update fertig – Neustart ...");
          Serial.printf("[web] Update ok, %u Bytes\n", up.totalSize);
          eventlog::add(Health::Unknown, "Firmware per Web aktualisiert");
        } else {
          Update.printError(Serial);
          ui::showHome();
          ui::toast("Update fehlgeschlagen");
        }
      } else if (up.status == UPLOAD_FILE_ABORTED) {
        Update.abort();
        ui::showHome();
      }
    });

  server.onNotFound([]() { server.send(404, "text/plain", "Nicht gefunden"); });
  server.begin();
}

void loop() {
  server.handleClient();
  if (s_rebootPending && (int32_t)(millis() - s_rebootAt) > 0) ESP.restart();
}

} // namespace webui
