package main

import (
	_ "embed"
	"encoding/json"
	"io"
	"net"
	"net/http"
	"os"
	"runtime"
	"sort"
	"strconv"
	"strings"
	"time"
)

//go:embed editor.html
var editorHTML []byte

func writeJSON(w http.ResponseWriter, v any) {
	w.Header().Set("Content-Type", "application/json; charset=utf-8")
	w.Header().Set("Cache-Control", "no-store")
	json.NewEncoder(w).Encode(v)
}

// Schutz: nur localhost, und schreibende Aufrufe nur mit eigenem Header
// (Browser verlangen dafür einen CORS-Preflight, den wir nie erlauben → fremde Webseiten können nichts auslösen).
func guard(h http.HandlerFunc) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		host, _, err := net.SplitHostPort(r.Host)
		if err != nil {
			host = r.Host
		}
		if host != "127.0.0.1" && host != "localhost" {
			http.Error(w, "nur lokal", http.StatusForbidden)
			return
		}
		if r.Method != http.MethodGet && r.Header.Get("X-Deck") != "1" {
			http.Error(w, "verboten", http.StatusForbidden)
			return
		}
		h(w, r)
	}
}

// configWithRev: Konfiguration plus Stand-Nummer. Der Editor schickt sie beim Speichern mit;
// passt sie nicht (z. B. alter Browser-Tab), wird nicht überschrieben.
func configWithRev() map[string]any {
	cfgMu.RLock()
	rev := cfgRev
	cfgMu.RUnlock()
	var m map[string]any
	b, _ := json.Marshal(getConfig())
	json.Unmarshal(b, &m)
	m["_rev"] = revString(rev)
	return m
}

var startID = strconv.FormatInt(time.Now().UnixNano()%1e9, 36)

// revString: Stand-Nummer + Start-Kennung, damit ein Tab von vor einem Agent-Neustart als veraltet erkannt wird.
func revString(rev int) string { return startID + "-" + strconv.Itoa(rev) }

func serveEditor(ln net.Listener) {
	mux := http.NewServeMux()
	mux.HandleFunc("/", guard(func(w http.ResponseWriter, r *http.Request) {
		if r.URL.Path != "/" {
			http.NotFound(w, r)
			return
		}
		w.Header().Set("Content-Type", "text/html; charset=utf-8")
		w.Header().Set("Cache-Control", "no-store")
		w.Write(editorHTML)
	}))
	mux.HandleFunc("/api/config", guard(func(w http.ResponseWriter, r *http.Request) {
		if r.Method == http.MethodGet {
			writeJSON(w, configWithRev())
			return
		}
		b, _ := io.ReadAll(io.LimitReader(r.Body, 2<<20))
		var meta struct {
			Rev *string `json:"_rev"`
		}
		json.Unmarshal(b, &meta)
		cfgMu.RLock()
		curRev := cfgRev
		cfgMu.RUnlock()
		if meta.Rev != nil && *meta.Rev != revString(curRev) {
			writeJSON(w, map[string]any{"ok": false, "stale": true, "error": "Die Einstellungen wurden inzwischen woanders geändert (anderer Tab oder Agent-Neustart). Der aktuelle Stand wurde geladen.", "config": configWithRev()})
			return
		}
		var c Config
		if err := json.Unmarshal(b, &c); err != nil {
			writeJSON(w, map[string]any{"ok": false, "error": "Ungültige Daten: " + err.Error()})
			return
		}
		if c.Display.Port == 0 {
			c.Display.Port = 7777
		}
		if c.EditorPort == 0 {
			c.EditorPort = 8099
		}
		old := getConfig()
		setConfig(c)
		if c.Autostart != old.Autostart {
			if err := setAutostart(c.Autostart); err != nil {
				logf("Autostart: %v", err)
			}
		}
		if c.Display != old.Display {
			deck.reconnect()
		}
		logf("Konfiguration gespeichert")
		writeJSON(w, map[string]any{"ok": true, "config": configWithRev(), "restart": c.EditorPort != old.EditorPort})
	}))
	mux.HandleFunc("/api/status", guard(func(w http.ResponseWriter, r *http.Request) {
		so := sonar.get()
		so.Raw = nil
		lg := recentLog()
		if len(lg) > 40 {
			lg = lg[len(lg)-40:]
		}
		writeJSON(w, map[string]any{"version": Version, "platform": runtime.GOOS, "fgSupported": foregroundSupported(), "deck": deck.status(), "sonar": so, "stats": getStats(),
			"foreground": foregroundProcess(), "log": lg, "configPath": cfgPath})
	}))
	mux.HandleFunc("/api/sonar", guard(func(w http.ResponseWriter, r *http.Request) {
		sonar.poll()
		writeJSON(w, sonar.get())
	}))
	mux.HandleFunc("/api/processes", guard(func(w http.ResponseWriter, r *http.Request) {
		var l []string
		for p := range runningProcesses() {
			if p != "" && !strings.HasPrefix(p, "[") {
				l = append(l, p)
			}
		}
		sort.Strings(l)
		writeJSON(w, l)
	}))
	mux.HandleFunc("/api/test", guard(func(w http.ResponseWriter, r *http.Request) {
		var a Action
		if err := json.NewDecoder(io.LimitReader(r.Body, 1<<20)).Decode(&a); err != nil {
			writeJSON(w, map[string]any{"ok": false, "error": err.Error()})
			return
		}
		if err := runAction(&a); err != nil {
			writeJSON(w, map[string]any{"ok": false, "error": err.Error()})
			return
		}
		writeJSON(w, map[string]any{"ok": true})
	}))
	mux.HandleFunc("/api/show", guard(func(w http.ResponseWriter, r *http.Request) {
		var q struct{ Page string }
		json.NewDecoder(r.Body).Decode(&q)
		if err := deck.showPage(q.Page, true); err != nil {
			writeJSON(w, map[string]any{"ok": false, "error": err.Error()})
			return
		}
		writeJSON(w, map[string]any{"ok": true})
	}))
	mux.HandleFunc("/api/update", guard(func(w http.ResponseWriter, r *http.Request) {
		if r.Method == http.MethodGet {
			updMu.Lock()
			inf := updInfo
			updMu.Unlock()
			if inf.Current == "" {
				inf = checkUpdate(false)
			}
			writeJSON(w, inf)
			return
		}
		writeJSON(w, checkUpdate(true))
	}))
	mux.HandleFunc("/api/backups", guard(func(w http.ResponseWriter, r *http.Request) {
		writeJSON(w, listBackups())
	}))
	mux.HandleFunc("/api/restore", guard(func(w http.ResponseWriter, r *http.Request) {
		var q struct{ Name string }
		json.NewDecoder(io.LimitReader(r.Body, 4096)).Decode(&q)
		if err := restoreBackup(q.Name); err != nil {
			writeJSON(w, map[string]any{"ok": false, "error": err.Error()})
			return
		}
		deck.reconnect()
		logf("Sicherung %s wiederhergestellt", q.Name)
		writeJSON(w, map[string]any{"ok": true, "config": configWithRev()})
	}))
	mux.HandleFunc("/api/reconnect", guard(func(w http.ResponseWriter, r *http.Request) {
		deck.reconnect()
		writeJSON(w, map[string]any{"ok": true})
	}))
	mux.HandleFunc("/api/quit", guard(func(w http.ResponseWriter, r *http.Request) {
		writeJSON(w, map[string]any{"ok": true})
		logf("Beendet über Editor")
		go func() { time.Sleep(300 * time.Millisecond); os.Exit(0) }()
	}))
	srv := &http.Server{Handler: mux, ReadHeaderTimeout: 10 * time.Second}
	if err := srv.Serve(ln); err != nil {
		logf("Editor: %v", err)
	}
}
