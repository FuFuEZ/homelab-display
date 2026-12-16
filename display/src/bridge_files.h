#pragma once
// automatisch erzeugt von tools/gen_bridge_header.py – nicht von Hand bearbeiten
#include <Arduino.h>
#define BRIDGE_VERSION "1.5.2"
static const char BRIDGE_PY[] PROGMEM = R"BRPY(#!/usr/bin/env python3
"""Homelab-Display-Bridge

Kleiner Vermittler zwischen dem ESP32-Display und dem Homelab. Erledigt alles,
was auf dem ESP32 zu viel RAM braucht (HTTPS zu Proxmox, HTTPS-Checks,
Minecraft-Status) und liefert dem Display kleine, fertige JSON-Antworten per HTTP.

Nur Python-Standardbibliothek. Konfiguration: /etc/display-bridge/config.json
"""
import hashlib
import hmac
import http.client
import http.server
import json
import os
import socket
import socketserver
import ssl
import struct
import sys
import threading
import time
import urllib.error
import urllib.parse
import urllib.request

VERSION = "1.5.2"
CONFIG_PATH = os.environ.get("BRIDGE_CONFIG", "/etc/display-bridge/config.json")


def log(*a):
    print(time.strftime("%H:%M:%S"), *a, flush=True)


def load_config():
    with open(CONFIG_PATH) as f:
        c = json.load(f)
    c.setdefault("listen", "0.0.0.0")
    c.setdefault("port", 8088)
    c.setdefault("key", "")
    c.setdefault("pollInterval", 10)
    c.setdefault("hosts", [])
    return c


CFG = load_config()
UNVERIFIED = ssl._create_unverified_context()   # Proxmox nutzt ein selbstsigniertes Zertifikat (Heimnetz)


# ---------------------------------------------------------------- Proxmox

class PveError(Exception):
    pass


class Pve:
    def __init__(self, host):
        self.name = host.get("name", "pve")
        self.url = host["url"].rstrip("/")
        self.auth = "PVEAPIToken=%s=%s" % (host["tokenId"], host["tokenSecret"])

    def _req(self, method, path, timeout=8):
        req = urllib.request.Request(self.url + "/api2/json" + path, method=method,
                                     headers={"Authorization": self.auth})
        try:
            with urllib.request.urlopen(req, timeout=timeout, context=UNVERIFIED) as r:
                return json.loads(r.read().decode("utf-8"))["data"]
        except urllib.error.HTTPError as e:
            if e.code == 401:
                raise PveError("Token ungültig (401)")
            if e.code == 403:
                raise PveError("Keine Berechtigung (403)")
            raise PveError("HTTP-Fehler %d" % e.code)
        except (urllib.error.URLError, socket.timeout, OSError) as e:
            raise PveError("Nicht erreichbar (%s)" % getattr(e, "reason", e))

    def get(self, path, timeout=8):
        return self._req("GET", path, timeout)

    def post(self, path):
        return self._req("POST", path)


def subnet_prefix(url):
    host = urllib.parse.urlparse(url).hostname or ""
    parts = host.split(".")
    if len(parts) == 4 and all(p.isdigit() for p in parts):
        return ".".join(parts[:3]) + "."
    return ""


def pick_ip(addresses, prefix):
    best = fallback = docker = ""
    for ip in addresses:
        if not ip or ":" in ip or ip.startswith("127.") or ip.startswith("169.254."):
            continue
        if prefix and ip.startswith(prefix):
            return ip
        if ip.startswith("172."):
            docker = docker or ip
        else:
            fallback = fallback or ip
    return best or fallback or docker


STATE_LOCK = threading.Lock()
STATE = {"ts": 0, "hosts": [], "nodes": [], "guests": []}
IP_CACHE = {}        # (hostIdx, vmid) -> ip
IP_NEXT = {}         # (hostIdx, vmid) -> Zeitpunkt des nächsten Versuchs
VERSIONS = {}


def poll_host(idx, h):
    api = Pve(h)
    res = api.get("/cluster/resources")
    if idx not in VERSIONS:
        try:
            VERSIONS[idx] = api.get("/version").get("version", "")
        except PveError:
            pass
    prefix = subnet_prefix(api.url)
    overrides = {str(k): v for k, v in (h.get("ipOverrides") or {}).items()}
    nodes, guests = [], []
    now = time.time()
    for r in res:
        t = r.get("type")
        if t == "node":
            nodes.append({
                "h": idx, "name": r.get("node", "?"), "online": r.get("status") == "online",
                "cpu": round(r.get("cpu", 0) or 0, 4), "mem": int(r.get("mem", 0) or 0), "maxmem": int(r.get("maxmem", 0) or 0),
                "disk": int(r.get("disk", 0) or 0), "maxdisk": int(r.get("maxdisk", 0) or 0), "uptime": int(r.get("uptime", 0) or 0),
                "version": VERSIONS.get(idx, ""),
            })
        elif t in ("qemu", "lxc"):
            vmid = r.get("vmid", 0)
            g = {
                "h": idx, "vmid": vmid, "name": r.get("name") or ("%s %d" % ("CT" if t == "lxc" else "VM", vmid)),
                "lxc": t == "lxc", "running": r.get("status") == "running", "node": r.get("node", ""),
                "cpu": round(r.get("cpu", 0) or 0, 4), "mem": int(r.get("mem", 0) or 0), "maxmem": int(r.get("maxmem", 0) or 0),
                "uptime": int(r.get("uptime", 0) or 0), "template": bool(r.get("template", 0)), "ip": "",
            }
            key = (idx, vmid)
            if str(vmid) in overrides:
                g["ip"] = overrides[str(vmid)]
            elif g["running"] and not g["template"] and IP_NEXT.get(key, 0) <= now:
                ip = ""
                try:
                    if g["lxc"]:
                        data = api.get("/nodes/%s/lxc/%d/interfaces" % (g["node"], vmid), timeout=4)
                        ip = pick_ip([(i.get("inet") or "").split("/")[0] for i in data if i.get("name") != "lo"], prefix)
                    else:
                        data = api.get("/nodes/%s/qemu/%d/agent/network-get-interfaces" % (g["node"], vmid), timeout=4)
                        addrs = []
                        for i in data.get("result", []):
                            if i.get("name") == "lo":
                                continue
                            for a in i.get("ip-addresses", []):
                                if a.get("ip-address-type") == "ipv4":
                                    addrs.append(a.get("ip-address", ""))
                        ip = pick_ip(addrs, prefix)
                except PveError:
                    pass
                if ip:
                    IP_CACHE[key] = ip
                    IP_NEXT[key] = now + 60
                else:
                    IP_NEXT[key] = now + 300
            if not g["ip"]:
                g["ip"] = IP_CACHE.get(key, "")
            guests.append(g)
    return nodes, guests


def arp_mac(url):
    """MAC-Adresse des Proxmox-Hosts aus der ARP-Tabelle (für Wake-on-LAN am Display)."""
    try:
        ip = socket.gethostbyname(urllib.parse.urlparse(url).hostname or "")
        with open("/proc/net/arp") as f:
            for line in f.read().splitlines()[1:]:
                p = line.split()
                if len(p) >= 4 and p[0] == ip and p[3] != "00:00:00:00:00:00":
                    return p[3].upper()
    except Exception:
        pass
    return ""


def poll_loop():
    while True:
        start = time.time()
        hosts, nodes, guests = [], [], []
        for idx, h in enumerate(CFG["hosts"]):
            if not h.get("enabled", True):
                continue
            hr = {"h": idx, "name": h.get("name", "pve"), "url": h.get("url", ""), "ok": False, "error": ""}
            try:
                n, g = poll_host(idx, h)
                nodes += n
                guests += g
                hr["ok"] = True
                hr["mac"] = arp_mac(hr["url"])
            except PveError as e:
                hr["error"] = str(e)
                log("Proxmox", hr["name"], hr["error"])
            except Exception as e:  # unerwartet: weiterlaufen
                hr["error"] = "Fehler: %s" % e
                log("Proxmox", hr["name"], repr(e))
            hosts.append(hr)
        guests.sort(key=lambda g: (g["h"], g["vmid"]))
        with STATE_LOCK:
            STATE.update(ts=int(time.time()), hosts=hosts, nodes=nodes, guests=guests)
        time.sleep(max(1, CFG["pollInterval"] - (time.time() - start)))


# ---------------------------------------------------------------- Checks

def check_tcp(host, port, **_):
    t = time.time()
    with socket.create_connection((host, port), timeout=3):
        pass
    return {"ms": int((time.time() - t) * 1000)}


def check_http(host, port, path="/", https=False, **_):
    t = time.time()
    if https:
        conn = http.client.HTTPSConnection(host, port, timeout=6, context=UNVERIFIED)
    else:
        conn = http.client.HTTPConnection(host, port, timeout=6)
    try:
        conn.request("GET", path or "/", headers={"User-Agent": "Homelab-Display-Bridge"})
        r = conn.getresponse()
        r.read(1024)
        ms = int((time.time() - t) * 1000)
        if r.status >= 500:
            return {"ok": False, "ms": ms, "error": "HTTP %d" % r.status}
        return {"ms": ms, "extra": "HTTP %d" % r.status}
    finally:
        conn.close()


def _varint(n):
    out = b""
    n &= 0xFFFFFFFF
    while True:
        b = n & 0x7F
        n >>= 7
        out += bytes([b | (0x80 if n else 0)])
        if not n:
            return out


def _read_varint(sock):
    n = 0
    for i in range(5):
        b = sock.recv(1)
        if not b:
            raise OSError("Verbindung geschlossen")
        n |= (b[0] & 0x7F) << (7 * i)
        if not b[0] & 0x80:
            return n
    raise OSError("ungültige Antwort")


def check_minecraft(host, port, **_):
    t = time.time()
    with socket.create_connection((host, port), timeout=4) as s:
        s.settimeout(8)
        hb = host.encode()
        body = _varint(0) + _varint(767) + _varint(len(hb)) + hb + struct.pack(">H", port) + _varint(1)
        s.sendall(_varint(len(body)) + body + b"\x01\x00")
        _read_varint(s)                  # Paketlänge
        if _read_varint(s) != 0:
            raise OSError("unerwartetes Paket")
        length = _read_varint(s)
        data = b""
        while len(data) < length:
            chunk = s.recv(min(65536, length - len(data)))
            if not chunk:
                break
            data += chunk
        ms = int((time.time() - t) * 1000)
    info = json.loads(data.decode("utf-8", "replace"))
    p = info.get("players", {})
    return {"ms": ms, "extra": "%d/%d Spieler" % (p.get("online", 0), p.get("max", 0))}


def check_dns(host, port, query="google.com", **_):
    tid = os.urandom(2)
    q = tid + b"\x01\x00\x00\x01\x00\x00\x00\x00\x00\x00"
    for label in query.strip(".").split("."):
        q += bytes([len(label)]) + label.encode()
    q += b"\x00\x00\x01\x00\x01"
    t = time.time()
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
        s.settimeout(2)
        s.sendto(q, (host, port))
        r, _ = s.recvfrom(512)
    ms = int((time.time() - t) * 1000)
    if r[:2] != tid:
        return {"ok": False, "ms": ms, "error": "falsche Antwort"}
    rcode = r[3] & 0x0F
    answers = struct.unpack(">H", r[6:8])[0]
    if rcode != 0 or not answers:
        return {"ok": False, "ms": ms, "error": {2: "SERVFAIL", 3: "Name unbekannt", 5: "abgelehnt"}.get(rcode, "leere Antwort")}
    return {"ms": ms}


CHECKS = {
    "tcp": check_tcp,
    "http": lambda **k: check_http(https=False, **k),
    "https": lambda **k: check_http(https=True, **k),
    "minecraft": check_minecraft,
    "dns": check_dns,
}


def run_check(params):
    typ = params.get("type", "tcp")
    host = params.get("host", "")
    try:
        port = int(params.get("port", "0"))
    except ValueError:
        port = 0
    if typ not in CHECKS or not host or not port:
        return {"ok": False, "ms": 0, "error": "ungültige Anfrage"}
    try:
        res = CHECKS[typ](host=host, port=port, path=params.get("path", "/"), query=params.get("query", "google.com"))
        res.setdefault("ok", True)
        res.setdefault("error", "")
        res.setdefault("extra", "")
        return res
    except socket.timeout:
        return {"ok": False, "ms": 0, "error": "Timeout", "extra": ""}
    except ConnectionRefusedError:
        return {"ok": False, "ms": 0, "error": "Verbindung abgelehnt", "extra": ""}
    except socket.gaierror:
        return {"ok": False, "ms": 0, "error": "Name nicht auflösbar", "extra": ""}
    except Exception as e:
        return {"ok": False, "ms": 0, "error": str(e)[:60] or e.__class__.__name__, "extra": ""}


# ---------------------------------------------------------------- Wetter (Open-Meteo, ohne Anmeldung)

WMO = {0: "Klar", 1: "Überwiegend klar", 2: "Teilweise bewölkt", 3: "Bewölkt", 45: "Nebel", 48: "Reifnebel",
       51: "Leichter Niesel", 53: "Niesel", 55: "Starker Niesel", 56: "Gefrierender Niesel", 57: "Gefrierender Niesel",
       61: "Leichter Regen", 63: "Regen", 65: "Starker Regen", 66: "Gefrierender Regen", 67: "Gefrierender Regen",
       71: "Leichter Schnee", 73: "Schnee", 75: "Starker Schnee", 77: "Schneegriesel",
       80: "Regenschauer", 81: "Regenschauer", 82: "Starke Schauer", 85: "Schneeschauer", 86: "Schneeschauer",
       95: "Gewitter", 96: "Gewitter mit Hagel", 99: "Gewitter mit Hagel"}
WDAYS = ["Mo", "Di", "Mi", "Do", "Fr", "Sa", "So"]
WEATHER_CACHE = {}   # (lat, lon) -> (zeit, antwort)


def weather(lat, lon):
    key = (round(lat, 3), round(lon, 3))
    hit = WEATHER_CACHE.get(key)
    if hit and time.time() - hit[0] < 600:
        return hit[1]
    url = ("https://api.open-meteo.com/v1/forecast?latitude=%s&longitude=%s"
           "&current=temperature_2m,weather_code,is_day"
           "&daily=weather_code,temperature_2m_max,temperature_2m_min,precipitation_probability_max"
           "&timezone=auto&forecast_days=4") % (key[0], key[1])
    with urllib.request.urlopen(url, timeout=10) as r:
        d = json.loads(r.read().decode("utf-8"))
    cur, daily = d["current"], d["daily"]
    days = []
    for i, date in enumerate(daily["time"]):
        wd = time.strptime(date, "%Y-%m-%d").tm_wday
        days.append({"d": WDAYS[wd], "code": daily["weather_code"][i],
                     "max": round(daily["temperature_2m_max"][i]), "min": round(daily["temperature_2m_min"][i]),
                     "rain": daily["precipitation_probability_max"][i] or 0})
    res = {"ok": True, "temp": round(cur["temperature_2m"], 1), "code": cur["weather_code"],
           "day": bool(cur.get("is_day", 1)), "text": WMO.get(cur["weather_code"], ""), "days": days,
           "ts": int(time.time())}
    WEATHER_CACHE[key] = (time.time(), res)
    return res


# ---------------------------------------------------------------- Kalender (iCal-Links)

import datetime as _dt
try:
    from zoneinfo import ZoneInfo
except ImportError:          # sehr altes Python
    ZoneInfo = None

LOCAL_TZ_NAME = "Europe/Berlin"
ICS_CACHE = {}               # url -> (zeit, text)
WD_ICS = {"MO": 0, "TU": 1, "WE": 2, "TH": 3, "FR": 4, "SA": 5, "SU": 6}


def _tz(name):
    try:
        return ZoneInfo(name) if ZoneInfo and name else None
    except Exception:
        return None


LOCAL_TZ = _tz(LOCAL_TZ_NAME) or _dt.timezone.utc


def fetch_ics(url):
    url = url.strip()
    if url.startswith("webcal://"):
        url = "https://" + url[len("webcal://"):]
    hit = ICS_CACHE.get(url)
    if hit and time.time() - hit[0] < 900:
        return hit[1]
    req = urllib.request.Request(url, headers={"User-Agent": "Homelab-Display-Bridge"})
    with urllib.request.urlopen(req, timeout=15) as r:
        text = r.read().decode("utf-8", "replace")
    ICS_CACHE[url] = (time.time(), text)
    return text


def ics_unfold(text):
    lines = []
    for raw in text.replace("\r\n", "\n").replace("\r", "\n").split("\n"):
        if raw[:1] in (" ", "\t") and lines:
            lines[-1] += raw[1:]
        else:
            lines.append(raw)
    return lines


def ics_prop(line):
    """'DTSTART;TZID=Europe/Berlin:20261031T140000' -> ('DTSTART', {'TZID': 'Europe/Berlin'}, '2026...')"""
    head, _, value = line.partition(":")
    parts = head.split(";")
    params = {}
    for p in parts[1:]:
        k, _, v = p.partition("=")
        params[k.upper()] = v.strip('"')
    return parts[0].upper(), params, value


def ics_text(v):
    return v.replace("\\n", " ").replace("\\N", " ").replace("\\,", ",").replace("\\;", ";").replace("\\\\", "\\").strip()


def ics_time(value, params):
    """-> (datetime in lokaler Zone, ganztägig?)"""
    v = value.strip()
    if params.get("VALUE") == "DATE" or (len(v) == 8 and v.isdigit()):
        d = _dt.datetime.strptime(v[:8], "%Y%m%d")
        return d.replace(tzinfo=LOCAL_TZ), True
    if v.endswith("Z"):
        d = _dt.datetime.strptime(v[:15], "%Y%m%dT%H%M%S").replace(tzinfo=_dt.timezone.utc)
        return d.astimezone(LOCAL_TZ), False
    d = _dt.datetime.strptime(v[:15], "%Y%m%dT%H%M%S")
    tz = _tz(params.get("TZID")) or LOCAL_TZ
    return d.replace(tzinfo=tz).astimezone(LOCAL_TZ), False


def ics_duration(v):
    sign = -1 if v.startswith("-") else 1
    v = v.lstrip("+-").lstrip("P")
    days = secs = 0
    num = ""
    in_time = False
    for ch in v:
        if ch == "T":
            in_time = True
        elif ch.isdigit():
            num += ch
        else:
            n = int(num or 0)
            num = ""
            if ch == "W": days += 7 * n
            elif ch == "D": days += n
            elif ch == "H": secs += 3600 * n
            elif ch == "M" and in_time: secs += 60 * n
            elif ch == "S": secs += n
    return sign * _dt.timedelta(days=days, seconds=secs)


def _add_months(d, n):
    m = d.month - 1 + n
    y = d.year + m // 12
    m = m % 12 + 1
    import calendar as _cal
    day = min(d.day, _cal.monthrange(y, m)[1])
    return d.replace(year=y, month=m, day=day)


def _nth_weekday(year, month, wd, nth):
    import calendar as _cal
    days = [day for day in range(1, _cal.monthrange(year, month)[1] + 1)
            if _dt.date(year, month, day).weekday() == wd]
    try:
        return days[nth - 1] if nth > 0 else days[nth]
    except IndexError:
        return None


def rrule_occurrences(start, rule, win_start, win_end, exdates, limit=3000):
    """Startzeitpunkte einer Wiederholung im Fenster (lokale Wanduhrzeit, sommerzeitfest)."""
    r = {}
    for part in rule.split(";"):
        k, _, v = part.partition("=")
        r[k.upper()] = v
    freq = r.get("FREQ", "")
    interval = max(1, int(r.get("INTERVAL", "1") or 1))
    count = int(r["COUNT"]) if "COUNT" in r else None
    until = None
    if "UNTIL" in r:
        until, _ = ics_time(r["UNTIL"], {})
    byday = [x for x in r.get("BYDAY", "").split(",") if x]
    bymonthday = [int(x) for x in r.get("BYMONTHDAY", "").split(",") if x.lstrip("-").isdigit()]
    naive = start.replace(tzinfo=None)
    tz = start.tzinfo
    out, n, i = [], 0, 0

    def emit(nd):
        nonlocal n
        cand = nd.replace(tzinfo=tz)
        if cand < start:
            return True
        if until and cand > until:
            return False
        n += 1
        if count and n > count:
            return False
        if cand >= win_start and cand.replace(second=0) not in exdates:
            out.append(cand)
        return cand <= win_end

    while i < limit:
        if freq == "DAILY":
            if not emit(naive + _dt.timedelta(days=i * interval)): break
        elif freq == "WEEKLY":
            week0 = naive - _dt.timedelta(days=naive.weekday()) + _dt.timedelta(weeks=i * interval)
            days = sorted(WD_ICS[d[-2:]] for d in byday if d[-2:] in WD_ICS) or [naive.weekday()]
            go = True
            for wd in days:
                if not emit(week0 + _dt.timedelta(days=wd)):
                    go = False
                    break
            if not go: break
        elif freq == "MONTHLY":
            base = _add_months(naive.replace(day=1), i * interval)
            cands = []
            if byday:
                for d in byday:
                    nth = int(d[:-2]) if d[:-2].lstrip("+-").isdigit() else 0
                    if nth and d[-2:] in WD_ICS:
                        day = _nth_weekday(base.year, base.month, WD_ICS[d[-2:]], nth)
                        if day: cands.append(base.replace(day=day))
            elif bymonthday:
                import calendar as _cal
                last = _cal.monthrange(base.year, base.month)[1]
                for md in bymonthday:
                    day = md if md > 0 else last + md + 1
                    if 1 <= day <= last: cands.append(base.replace(day=day))
            else:
                import calendar as _cal
                if naive.day <= _cal.monthrange(base.year, base.month)[1]:
                    cands.append(base.replace(day=naive.day))
            go = True
            for c in sorted(cands):
                if not emit(c):
                    go = False
                    break
            if not go: break
        elif freq == "YEARLY":
            try:
                c = naive.replace(year=naive.year + i * interval)
            except ValueError:          # 29. Februar
                i += 1
                continue
            if not emit(c): break
        else:
            break
        i += 1
    return out


def calendar_events(urls, days=7):
    now = _dt.datetime.now(LOCAL_TZ)
    today = now.replace(hour=0, minute=0, second=0, microsecond=0)
    win_start, win_end = today, today + _dt.timedelta(days=days)
    events, errors = [], []
    for ci, url in enumerate(urls):
        try:
            lines = ics_unfold(fetch_ics(url))
        except Exception as e:
            errors.append("Kalender %d: %s" % (ci + 1, getattr(e, "reason", e)))
            continue
        vevents, cur = [], None
        for line in lines:
            if line == "BEGIN:VEVENT":
                cur = {"EXDATE": []}
            elif line == "END:VEVENT" and cur is not None:
                vevents.append(cur)
                cur = None
            elif cur is not None and ":" in line:
                name, params, value = ics_prop(line)
                if name == "EXDATE":
                    for v in value.split(","):
                        try:
                            cur["EXDATE"].append(ics_time(v, params)[0].replace(second=0))
                        except ValueError:
                            pass
                else:
                    cur[name] = (params, value)
        # geänderte Einzeltermine einer Serie (RECURRENCE-ID) ersetzen das Original
        overridden = set()
        for ev in vevents:
            if "RECURRENCE-ID" in ev and "UID" in ev:
                try:
                    overridden.add((ev["UID"][1], ics_time(ev["RECURRENCE-ID"][1], ev["RECURRENCE-ID"][0])[0].replace(second=0)))
                except ValueError:
                    pass
        for ev in vevents:
            try:
                if "DTSTART" not in ev or ev.get("STATUS", ({}, ""))[1].upper() == "CANCELLED":
                    continue
                start, all_day = ics_time(ev["DTSTART"][1], ev["DTSTART"][0])
                if "DTEND" in ev:
                    end, _ = ics_time(ev["DTEND"][1], ev["DTEND"][0])
                elif "DURATION" in ev:
                    end = start + ics_duration(ev["DURATION"][1])
                else:
                    end = start + (_dt.timedelta(days=1) if all_day else _dt.timedelta(0))
                dur = end - start
                title = ics_text(ev.get("SUMMARY", ({}, "(ohne Titel)"))[1]) or "(ohne Titel)"
                uid = ev.get("UID", ({}, ""))[1]
                if "RRULE" in ev and "RECURRENCE-ID" not in ev:
                    starts = rrule_occurrences(start, ev["RRULE"][1], win_start - dur, win_end, set(ev["EXDATE"]))
                    starts = [s for s in starts if (uid, s.replace(second=0)) not in overridden]
                else:
                    starts = [start]
                for s in starts:
                    e = s + dur
                    if e <= win_start or s >= win_end or (e <= now and not all_day):
                        continue
                    if all_day and e <= today:
                        continue
                    events.append({"start": int(s.timestamp()), "end": int(e.timestamp()), "allDay": all_day,
                                   "title": title[:60], "cal": ci})
            except Exception as e:  # einzelner kaputter Termin: überspringen
                log("Kalender: Termin übersprungen:", repr(e))
    events.sort(key=lambda x: (x["start"], not x["allDay"]))
    return {"ok": not errors or bool(events), "errors": errors, "events": events[:30], "ts": int(time.time())}


# ---------------------------------------------------------------- Home Assistant: Geräteliste zum Auswählen

HA_DOMAINS = ("climate", "light", "switch", "input_boolean", "fan", "scene", "script", "button", "input_button",
              "cover", "lock", "automation", "siren", "humidifier")


def ha_entities(url, token):
    req = urllib.request.Request(url.rstrip("/") + "/api/states",
                                 headers={"Authorization": "Bearer " + token, "Content-Type": "application/json"})
    try:
        with urllib.request.urlopen(req, timeout=10, context=UNVERIFIED) as r:
            states = json.loads(r.read().decode("utf-8"))
    except urllib.error.HTTPError as e:
        return {"ok": False, "error": "Token ungültig (401)" if e.code == 401 else "HTTP-Fehler %d" % e.code, "entities": []}
    except Exception as e:
        return {"ok": False, "error": "Home Assistant nicht erreichbar (%s)" % getattr(e, "reason", e), "entities": []}
    out = []
    for s in states:
        eid = s.get("entity_id", "")
        dom = eid.split(".")[0]
        if dom in HA_DOMAINS:
            out.append({"id": eid, "name": s.get("attributes", {}).get("friendly_name") or eid,
                        "domain": dom, "state": s.get("state", "")})
    order = {d: i for i, d in enumerate(HA_DOMAINS)}
    out.sort(key=lambda x: (order.get(x["domain"], 99), x["name"].lower()))
    return {"ok": True, "error": "", "entities": out[:400]}


# ---------------------------------------------------------------- Aktionen (Phase 5)

# ---------------------------------------------------------------------------
# Bambu Lab 3D-Drucker (lokales MQTT im Heimnetz, Port 8883, Benutzer "bblp", Passwort = LAN-Zugangscode)
# Der Drucker schickt beim Verbinden bzw. auf "pushall" den vollen Zustand, danach nur Änderungen.
# ---------------------------------------------------------------------------
BAMBU_STATES = {"IDLE": "Bereit", "PREPARE": "Vorbereitung", "RUNNING": "Druckt", "PAUSE": "Pausiert",
                "FINISH": "Fertig", "FAILED": "Abgebrochen", "SLICING": "Slicen"}


def _mqtt_str(s):
    b = s.encode("utf-8")
    return struct.pack("!H", len(b)) + b


def _mqtt_packet(ptype, payload):
    n, rem = len(payload), b""
    while True:
        d = n % 128
        n //= 128
        rem += bytes([d | (0x80 if n else 0)])
        if not n:
            break
    return bytes([ptype]) + rem + payload


class BambuClient:
    def __init__(self, host, serial, code):
        self.host, self.serial, self.code = host, serial, code
        self.data = {}          # zusammengeführter "print"-Zustand
        self.connected = False
        self.error = "verbinde ..."
        self.last_msg = 0
        self.last_used = time.time()
        self.stop = False
        self.lock = threading.Lock()
        threading.Thread(target=self._run, daemon=True).start()

    def _recv_exact(self, s, n):
        buf = b""
        while len(buf) < n:
            c = s.recv(n - len(buf))
            if not c:
                raise ConnectionError("Verbindung vom Drucker geschlossen")
            buf += c
        return buf

    def _read_packet(self, s):
        h = self._recv_exact(s, 1)[0]
        mult, length = 1, 0
        while True:
            b = self._recv_exact(s, 1)[0]
            length += (b & 127) * mult
            mult *= 128
            if not b & 128:
                break
        return h, self._recv_exact(s, length) if length else b""

    def _publish(self, s, topic, obj):
        s.sendall(_mqtt_packet(0x30, _mqtt_str(topic) + json.dumps(obj).encode()))

    def _session(self):
        raw = socket.create_connection((self.host, 8883), timeout=8)
        s = UNVERIFIED.wrap_socket(raw, server_hostname=self.host)   # Drucker hat ein eigenes Zertifikat
        try:
            cid = "display-bridge-%d" % (int(time.time()) % 100000)
            payload = _mqtt_str("MQTT") + bytes([4, 0xC2]) + struct.pack("!H", 60) + _mqtt_str(cid) + \
                _mqtt_str("bblp") + _mqtt_str(self.code)
            s.sendall(_mqtt_packet(0x10, payload))
            h, body = self._read_packet(s)
            if h >> 4 != 2 or len(body) < 2:
                raise ConnectionError("unerwartete Antwort")
            if body[1] != 0:
                raise PermissionError("Zugangscode oder Seriennummer falsch" if body[1] in (4, 5) else "abgelehnt (%d)" % body[1])
            s.sendall(_mqtt_packet(0x82, struct.pack("!H", 1) + _mqtt_str("device/%s/report" % self.serial) + b"\x00"))
            req = "device/%s/request" % self.serial
            self._publish(s, req, {"pushing": {"sequence_id": "0", "command": "pushall"}})
            with self.lock:
                self.connected, self.error = True, ""
            log("Bambu: verbunden mit", self.host)
            s.settimeout(20)
            last_ping = last_push = time.time()
            while not self.stop:
                if time.time() - self.last_used > 600:      # Display fragt nicht mehr -> Verbindung schließen
                    self.stop = True
                    break
                try:
                    h, body = self._read_packet(s)
                except socket.timeout:
                    h = None
                now = time.time()
                if now - last_ping > 30:
                    s.sendall(b"\xc0\x00")
                    last_ping = now
                if now - last_push > 300:                   # ab und zu kompletten Zustand holen
                    self._publish(s, req, {"pushing": {"sequence_id": "0", "command": "pushall"}})
                    last_push = now
                if h is None or h >> 4 != 3:
                    continue
                tl = struct.unpack("!H", body[:2])[0]
                start = 2 + tl + (2 if (h >> 1) & 3 else 0)
                try:
                    msg = json.loads(body[start:].decode("utf-8", "replace"))
                except ValueError:
                    continue
                pr = msg.get("print")
                if isinstance(pr, dict):
                    with self.lock:
                        self.data.update(pr)
                        self.last_msg = now
        finally:
            try:
                s.close()
            except Exception:
                pass

    def _run(self):
        delay = 5
        while not self.stop:
            try:
                self._session()
                delay = 5
            except PermissionError as e:
                with self.lock:
                    self.connected, self.error = False, str(e)
                delay = 120
            except Exception as e:
                with self.lock:
                    self.connected = False
                    self.error = "Drucker nicht erreichbar" if isinstance(e, (OSError, socket.timeout)) else str(e)
                delay = min(delay * 2, 60)
            if self.stop:
                break
            time.sleep(delay)

    def summary(self):
        self.last_used = time.time()
        with self.lock:
            d = dict(self.data)
            res = {"ok": self.connected and bool(d), "error": self.error if not self.connected else ""}
        if not d:
            if not res["error"]:
                res["error"] = "warte auf Daten"
            return res

        def num(k, default=0):
            try:
                return float(d.get(k, default))
            except (TypeError, ValueError):
                return default
        st = str(d.get("gcode_state", "") or "IDLE").upper()
        res.update({
            "state": st,
            "stateText": BAMBU_STATES.get(st, st.capitalize()),
            "progress": int(num("mc_percent")),
            "remainingMin": int(num("mc_remaining_time")),
            "file": str(d.get("subtask_name") or d.get("gcode_file") or "")[:60],
            "layer": int(num("layer_num")),
            "layers": int(num("total_layer_num")),
            "nozzle": round(num("nozzle_temper"), 1),
            "nozzleTarget": round(num("nozzle_target_temper"), 1),
            "bed": round(num("bed_temper"), 1),
            "bedTarget": round(num("bed_target_temper"), 1),
            "chamber": round(num("chamber_temper"), 1),
            "speed": int(num("spd_lvl", 2)),
            "printError": int(num("print_error")),
            "hms": len(d.get("hms") or []),
            "wifi": str(d.get("wifi_signal", "")),
            "age": int(time.time() - self.last_msg) if self.last_msg else -1,
        })
        return res


BAMBU = {}           # (host, serial, code) -> BambuClient
BAMBU_LOCK = threading.Lock()


def bambu_status(host, serial, code):
    host, serial, code = (host or "").strip(), (serial or "").strip(), (code or "").strip()
    if not host or not serial or not code:
        return {"ok": False, "error": "Drucker nicht eingerichtet"}
    key = (host, serial, code)
    with BAMBU_LOCK:
        for k in list(BAMBU):
            if k != key or BAMBU[k].stop:      # alte Einstellungen bzw. eingeschlafene Verbindung entfernen
                BAMBU[k].stop = True
                del BAMBU[k]
        if key not in BAMBU:
            BAMBU[key] = BambuClient(host, serial, code)
        c = BAMBU[key]
    return c.summary()


# ---------------------------------------------------------------------------
# Selbst-Aktualisierung: Das Display liefert die passende bridge.py mit. Sie wird nur übernommen,
# wenn sie mit dem Bridge-Schlüssel signiert ist (HMAC-SHA256) – fremde Geräte im Netz können nichts unterschieben.
# ---------------------------------------------------------------------------
UPDATE_LOCK = threading.Lock()
DISPLAY = {"url": CFG.get("display", ""), "last": 0}


def self_update(reason=""):
    url, key = DISPLAY["url"].rstrip("/"), CFG.get("key", "")
    if not url or not key:
        return {"ok": False, "error": "Display-Adresse oder Schlüssel fehlt"}
    with UPDATE_LOCK:
        DISPLAY["last"] = time.time()
        try:
            with urllib.request.urlopen(url + "/bridge/version", timeout=8) as r:
                want = r.read().decode().strip()
        except Exception as e:
            return {"ok": False, "error": "Display nicht erreichbar (%s)" % e}
        if not want or want == VERSION:
            return {"ok": True, "version": VERSION, "updated": False}
        try:
            with urllib.request.urlopen(url + "/bridge/update", timeout=20) as r:
                code = r.read()
                sig = r.headers.get("X-Bridge-Sig", "")
        except Exception as e:
            return {"ok": False, "error": "Download fehlgeschlagen (%s)" % e}
        good = hmac.new(key.encode(), code, hashlib.sha256).hexdigest()
        if not hmac.compare_digest(good, sig.lower()):
            log("Update abgelehnt: Signatur passt nicht")
            return {"ok": False, "error": "Signatur ungültig"}
        try:
            compile(code, "bridge.py", "exec")      # nur syntaktisch gültigen Code übernehmen
        except SyntaxError as e:
            return {"ok": False, "error": "neue Version fehlerhaft (%s)" % e}
        path = os.path.abspath(__file__)
        tmp = path + ".new"
        with open(tmp, "wb") as f:
            f.write(code)
        os.chmod(tmp, 0o755)
        os.replace(tmp, path)
        log("Aktualisiert %s -> %s %s, starte neu ..." % (VERSION, want, reason))

        def restart():
            time.sleep(1)
            os.execv(sys.executable, [sys.executable, path])
        threading.Thread(target=restart, daemon=True).start()
        return {"ok": True, "version": want, "updated": True}


def remember_display(url):
    url = (url or "").strip().rstrip("/")
    if not url.startswith("http://") or url == DISPLAY["url"]:
        return
    DISPLAY["url"] = url
    try:                                      # merken, damit es auch nach einem Neustart der Bridge klappt
        with open(CONFIG_PATH) as f:
            c = json.load(f)
        c["display"] = url
        with open(CONFIG_PATH + ".tmp", "w") as f:
            json.dump(c, f, indent=2)
        os.replace(CONFIG_PATH + ".tmp", CONFIG_PATH)
    except Exception as e:
        log("Display-Adresse nicht gespeichert:", e)


def update_loop():
    time.sleep(20)
    while True:
        if DISPLAY["url"]:
            res = self_update("(regelmäßige Prüfung)")
            if not res.get("ok"):
                log("Update-Prüfung:", res.get("error"))
        time.sleep(1800)


ACTIONS = {"start", "shutdown", "reboot", "stop"}


def guest_action(vmid, action):
    if action not in ACTIONS:
        return 400, {"ok": False, "error": "unbekannte Aktion"}
    with STATE_LOCK:
        g = next((x for x in STATE["guests"] if x["vmid"] == vmid), None)
    if not g:
        return 404, {"ok": False, "error": "Gast nicht gefunden"}
    h = CFG["hosts"][g["h"]]
    api = Pve(h)
    path = "/nodes/%s/%s/%d/status/%s" % (g["node"], "lxc" if g["lxc"] else "qemu", vmid, action)
    try:
        upid = api.post(path)
        log("Aktion", action, vmid, g["name"])
        return 200, {"ok": True, "upid": upid, "name": g["name"]}
    except PveError as e:
        msg = str(e)
        if "403" in msg:
            msg = "Keine Berechtigung – in Proxmox fehlt das Recht VM.PowerMgmt"
        log("Aktion fehlgeschlagen", action, vmid, msg)
        return 200, {"ok": False, "error": msg}


# ---------------------------------------------------------------- HTTP-Server

class Handler(http.server.BaseHTTPRequestHandler):
    server_version = "DisplayBridge/" + VERSION

    def log_message(self, fmt, *args):
        pass

    def _send(self, code, obj):
        body = json.dumps(obj, separators=(",", ":"), ensure_ascii=False).encode("utf-8")
        self.send_response(code)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Connection", "close")
        self.end_headers()
        self.wfile.write(body)

    def _auth(self):
        key = CFG.get("key", "")
        if key and self.headers.get("X-Bridge-Key", "") != key:
            self._send(401, {"ok": False, "error": "falscher Bridge-Schlüssel"})
            return False
        return True

    def do_GET(self):
        u = urllib.parse.urlparse(self.path)
        if u.path == "/api/v1/health":
            return self._send(200, {"ok": True, "version": VERSION, "ts": int(time.time())})
        if not self._auth():
            return
        if u.path == "/api/v1/proxmox":
            with STATE_LOCK:
                return self._send(200, STATE)
        if u.path == "/api/v1/weather":
            q = {k: v[0] for k, v in urllib.parse.parse_qs(u.query).items()}
            try:
                return self._send(200, weather(float(q.get("lat", "51.22")), float(q.get("lon", "7.63"))))
            except Exception as e:
                return self._send(200, {"ok": False, "error": "Wetter nicht abrufbar (%s)" % e})
        if u.path == "/api/v1/check":
            params = {k: v[0] for k, v in urllib.parse.parse_qs(u.query).items()}
            return self._send(200, run_check(params))
        self._send(404, {"ok": False, "error": "unbekannt"})

    def do_POST(self):
        if not self._auth():
            return
        path = urllib.parse.urlparse(self.path).path
        if path == "/api/v1/calendar":
            try:
                n = int(self.headers.get("Content-Length", "0") or 0)
                req = json.loads(self.rfile.read(n).decode("utf-8") or "{}")
                urls = [u for u in req.get("urls", []) if isinstance(u, str) and u.strip()][:5]
                if req.get("force"):          # Knopf "Jetzt aktualisieren": Zwischenspeicher verwerfen
                    ICS_CACHE.clear()
                return self._send(200, calendar_events(urls, int(req.get("days", 7))))
            except Exception as e:
                return self._send(200, {"ok": False, "errors": ["Kalender: %s" % e], "events": []})
        if path == "/api/v1/ha/entities":
            try:
                n = int(self.headers.get("Content-Length", "0") or 0)
                req = json.loads(self.rfile.read(n).decode("utf-8") or "{}")
                return self._send(200, ha_entities(req.get("url", ""), req.get("token", "")))
            except Exception as e:
                return self._send(200, {"ok": False, "error": str(e), "entities": []})
        if path == "/api/v1/selfupdate":
            # das Display meldet sich nach jedem Start: Adresse merken und ggf. sofort aktualisieren
            try:
                n = int(self.headers.get("Content-Length", "0") or 0)
                req = json.loads(self.rfile.read(n).decode("utf-8") or "{}")
                remember_display(req.get("display", ""))
                if req.get("version") and req.get("version") == VERSION:
                    return self._send(200, {"ok": True, "version": VERSION, "updated": False})
                return self._send(200, self_update("(vom Display angestoßen)"))
            except Exception as e:
                return self._send(200, {"ok": False, "error": str(e)})
        if path == "/api/v1/bambu":
            try:
                n = int(self.headers.get("Content-Length", "0") or 0)
                req = json.loads(self.rfile.read(n).decode("utf-8") or "{}")
                return self._send(200, bambu_status(req.get("host"), req.get("serial"), req.get("code")))
            except Exception as e:
                return self._send(200, {"ok": False, "error": str(e)})
        parts = path.strip("/").split("/")
        # /api/v1/guest/<vmid>/<action>
        if len(parts) == 5 and parts[:3] == ["api", "v1", "guest"] and parts[3].isdigit():
            code, obj = guest_action(int(parts[3]), parts[4])
            return self._send(code, obj)
        self._send(404, {"ok": False, "error": "unbekannt"})


class Server(socketserver.ThreadingMixIn, http.server.HTTPServer):
    daemon_threads = True
    allow_reuse_address = True


def main():
    log("Display-Bridge", VERSION, "– %d Proxmox-Host(s), Port %d" % (len(CFG["hosts"]), CFG["port"]))
    threading.Thread(target=poll_loop, daemon=True).start()
    threading.Thread(target=update_loop, daemon=True).start()
    Server((CFG["listen"], int(CFG["port"])), Handler).serve_forever()


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        sys.exit(0)
)BRPY";
static const char BRIDGE_INSTALL[] PROGMEM = R"BRSH(#!/usr/bin/env bash
# Installiert / aktualisiert die Homelab-Display-Bridge (Debian/Ubuntu-LXC).
# Aufruf im LXC:   bash <(curl -fsSL http://IP-DES-DISPLAYS/bridge/install.sh)
set -euo pipefail
SRC="__DISPLAY_URL__"
DIR=/opt/display-bridge
CFG=/etc/display-bridge/config.json

echo "== Homelab-Display-Bridge =="
if [ "$(id -u)" != "0" ]; then echo "Bitte als root ausführen."; exit 1; fi

echo "-> Pakete (python3, curl) ..."
apt-get update -qq >/dev/null
DEBIAN_FRONTEND=noninteractive apt-get install -y -qq python3 curl ca-certificates >/dev/null

echo "-> Programm laden ..."
mkdir -p "$DIR" /etc/display-bridge
curl -fsSL "$SRC/bridge/bridge.py" -o "$DIR/bridge.py"
chmod 755 "$DIR/bridge.py"

if [ ! -f "$CFG" ]; then
  echo
  echo "Proxmox-Zugang (der Token aus Datacenter > Permissions > API Tokens):"
  read -rp "  Proxmox-Adresse [https://192.168.178.69:8006]: " PVE </dev/tty
  PVE=${PVE:-https://192.168.178.69:8006}
  read -rp "  Token-ID [dashboard@pve!display]: " TID </dev/tty
  TID=${TID:-dashboard@pve!display}
  read -rsp "  Token-Secret (wird nicht angezeigt): " TSEC </dev/tty; echo
  KEY=$(python3 -c "import secrets; print(secrets.token_urlsafe(18))")
  PVE="$PVE" TID="$TID" TSEC="$TSEC" KEY="$KEY" python3 - "$CFG" <<'PY'
import json, os, sys
cfg = {"port": 8088, "key": os.environ["KEY"], "pollInterval": 10,
       "hosts": [{"name": "pve", "url": os.environ["PVE"].rstrip("/"), "tokenId": os.environ["TID"],
                  "tokenSecret": os.environ["TSEC"], "enabled": True, "ipOverrides": {}}]}
with open(sys.argv[1], "w") as f:
    json.dump(cfg, f, indent=2)
PY
  chmod 600 "$CFG"
else
  echo "-> Vorhandene Konfiguration bleibt erhalten ($CFG)"
fi

cat > /etc/systemd/system/display-bridge.service <<'UNIT'
[Unit]
Description=Homelab-Display-Bridge
After=network-online.target
Wants=network-online.target

[Service]
ExecStart=/usr/bin/python3 /opt/display-bridge/bridge.py
Restart=always
RestartSec=5
DynamicUser=no
User=root

[Install]
WantedBy=multi-user.target
UNIT
systemctl daemon-reload
systemctl enable --now display-bridge >/dev/null 2>&1
systemctl restart display-bridge
sleep 4

IP=$(hostname -I | awk '{print $1}')
KEY=$(python3 -c "import json;print(json.load(open('$CFG'))['key'])")
PORT=$(python3 -c "import json;print(json.load(open('$CFG')).get('port',8088))")
echo
if curl -fsS "http://127.0.0.1:$PORT/api/v1/health" >/dev/null; then
  STATUS=$(curl -fsS -H "X-Bridge-Key: $KEY" "http://127.0.0.1:$PORT/api/v1/proxmox" | python3 -c "import json,sys;d=json.load(sys.stdin);print(', '.join(h['name']+': '+('OK' if h['ok'] else h['error']) for h in d['hosts']) or 'noch keine Daten')" || echo "?")
  echo "Bridge läuft.  Proxmox: $STATUS"
else
  echo "ACHTUNG: Bridge antwortet nicht. Log ansehen: journalctl -u display-bridge -n 30"
fi
echo
echo "================================================================"
echo " Im Display (Weboberfläche > Bridge) eintragen:"
echo "   Adresse:   http://$IP:$PORT"
echo "   Schlüssel: $KEY"
echo "================================================================"
)BRSH";
