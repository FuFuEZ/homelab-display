package main

// Verbindung zum Display (Protokoll v1: JSON-Zeilen über TCP, Display lauscht, Agent verbindet sich).

import (
	"bufio"
	"encoding/json"
	"errors"
	"fmt"
	"math"
	"net"
	"os"
	"strconv"
	"strings"
	"sync"
	"time"
)

const protoVersion = 1

var errOffline = errors.New("Display nicht verbunden")

type deckConn struct {
	mu        sync.Mutex
	c         net.Conn
	connected bool
	since     time.Time
	lastErr   string
	dispName  string
	dispVer   string
	curPage   string
	sent      map[string]string    // letzter gesendeter Wert je Widget
	touched   map[string]time.Time // Regler gerade bedient → nicht zurückschreiben
	layoutRev int

	slMu     sync.Mutex
	slLatest map[string]float64
	slKick   chan struct{}
}

var deck = &deckConn{sent: map[string]string{}, touched: map[string]time.Time{},
	slLatest: map[string]float64{}, slKick: make(chan struct{}, 1)}

type DeckStatus struct {
	Connected bool   `json:"connected"`
	Since     string `json:"since,omitempty"`
	Error     string `json:"error,omitempty"`
	Display   string `json:"display,omitempty"`
	Version   string `json:"version,omitempty"`
	Page      string `json:"page,omitempty"`
}

func (d *deckConn) status() DeckStatus {
	d.mu.Lock()
	defer d.mu.Unlock()
	s := DeckStatus{Connected: d.connected, Error: d.lastErr, Display: d.dispName, Version: d.dispVer, Page: d.curPage}
	if d.connected {
		s.Since = d.since.Format("15:04:05")
	}
	return s
}

func (d *deckConn) send(v any) error {
	b, err := json.Marshal(v)
	if err != nil {
		return err
	}
	d.mu.Lock()
	defer d.mu.Unlock()
	if d.c == nil || !d.connected {
		return errOffline
	}
	d.c.SetWriteDeadline(time.Now().Add(3 * time.Second))
	_, err = d.c.Write(append(b, '\n'))
	if err != nil {
		d.c.Close()
	}
	return err
}

// reconnect schließt die Verbindung, der Loop baut sie mit der neuen Konfiguration wieder auf.
func (d *deckConn) reconnect() {
	d.mu.Lock()
	if d.c != nil {
		d.c.Close()
	}
	d.mu.Unlock()
}

func (d *deckConn) showPage(id string, open bool) error {
	c := getConfig()
	found := false
	for _, p := range c.Pages {
		if p.ID == id {
			found = true
		}
	}
	if !found {
		return fmt.Errorf("Seite %q gibt es nicht", id)
	}
	return d.send(map[string]any{"t": "show", "page": id, "open": open})
}

func (d *deckConn) toast(msg string) { d.send(map[string]any{"t": "toast", "msg": msg}) }

func connectLoop() {
	go sliderWorker()
	wait := 2 * time.Second
	for {
		c := getConfig()
		if c.Display.Host == "" {
			d := deck
			d.mu.Lock()
			d.lastErr = "Keine Display-Adresse eingetragen"
			d.mu.Unlock()
			time.Sleep(3 * time.Second)
			continue
		}
		start := time.Now()
		err := deck.session(c)
		deck.mu.Lock()
		deck.connected = false
		deck.c = nil
		if err != nil {
			deck.lastErr = err.Error()
		}
		deck.mu.Unlock()
		if err != nil {
			logf("Display: %v", err)
		}
		if time.Since(start) > 30*time.Second {
			wait = 2 * time.Second
		} else if wait < 15*time.Second {
			wait += 2 * time.Second
		}
		time.Sleep(wait)
	}
}

func localMAC(ip net.IP) string {
	ifs, _ := net.Interfaces()
	for _, i := range ifs {
		addrs, _ := i.Addrs()
		for _, a := range addrs {
			if n, ok := a.(*net.IPNet); ok && n.IP.Equal(ip) {
				return strings.ToUpper(i.HardwareAddr.String())
			}
		}
	}
	return ""
}

func (d *deckConn) session(c Config) error {
	addr := net.JoinHostPort(c.Display.Host, strconv.Itoa(c.Display.Port))
	conn, err := net.DialTimeout("tcp", addr, 4*time.Second)
	if err != nil {
		return fmt.Errorf("%s nicht erreichbar (%v)", addr, shortErr(err))
	}
	defer conn.Close()
	if tc, ok := conn.(*net.TCPConn); ok {
		tc.SetNoDelay(true)
		tc.SetKeepAlive(true)
	}
	host, _ := os.Hostname()
	la := conn.LocalAddr().(*net.TCPAddr)
	hello := map[string]any{"t": "hello", "v": protoVersion, "key": c.Display.Key, "name": host, "ver": Version,
		"mac": localMAC(la.IP), "ip": la.IP.String()}
	b, _ := json.Marshal(hello)
	conn.SetWriteDeadline(time.Now().Add(3 * time.Second))
	if _, err := conn.Write(append(b, '\n')); err != nil {
		return err
	}
	rd := bufio.NewReaderSize(conn, 8192)
	conn.SetReadDeadline(time.Now().Add(6 * time.Second))
	line, err := rd.ReadBytes('\n')
	if err != nil {
		return fmt.Errorf("keine Antwort vom Display (%v)", shortErr(err))
	}
	var m map[string]any
	if json.Unmarshal(line, &m) != nil {
		return errors.New("Display antwortet unverständlich")
	}
	if m["t"] == "error" {
		return fmt.Errorf("Display lehnt ab: %v", m["msg"])
	}
	if m["t"] != "welcome" {
		return errors.New("unerwartete Antwort vom Display")
	}
	d.mu.Lock()
	d.c = conn
	d.connected = true
	d.since = time.Now()
	d.lastErr = ""
	d.dispName, _ = m["name"].(string)
	d.dispVer, _ = m["ver"].(string)
	d.curPage, _ = m["page"].(string)
	d.sent = map[string]string{}
	d.mu.Unlock()
	logf("Display verbunden: %s (%s)", addr, d.dispVer)

	if err := d.pushLayout(); err != nil {
		return err
	}
	stop := make(chan struct{})
	defer close(stop)
	go d.pushLoop(stop)

	lastPong := time.Now()
	go func() {
		t := time.NewTicker(10 * time.Second)
		defer t.Stop()
		for {
			select {
			case <-stop:
				return
			case <-t.C:
				d.send(map[string]any{"t": "ping"})
			}
		}
	}()
	for {
		conn.SetReadDeadline(time.Now().Add(25 * time.Second))
		line, err := rd.ReadBytes('\n')
		if err != nil {
			if time.Since(lastPong) > 25*time.Second {
				return errors.New("Display antwortet nicht mehr")
			}
			return fmt.Errorf("Verbindung getrennt (%v)", shortErr(err))
		}
		lastPong = time.Now()
		var msg struct {
			T  string  `json:"t"`
			ID string  `json:"id"`
			E  string  `json:"e"`
			V  float64 `json:"v"`
		}
		if json.Unmarshal(line, &msg) != nil {
			continue
		}
		switch msg.T {
		case "ping":
			d.send(map[string]any{"t": "pong"})
		case "page":
			d.mu.Lock()
			d.curPage = msg.ID
			d.mu.Unlock()
		case "in":
			d.handleInput(msg.ID, msg.E, msg.V)
		case "hello?": // Display wurde neu konfiguriert → Layout neu
			d.pushLayout()
		}
	}
}

func shortErr(err error) string {
	s := err.Error()
	if i := strings.LastIndex(s, ": "); i >= 0 {
		s = s[i+2:]
	}
	return s
}

// ---------- Layout ----------

func round(v float64) float64 { return math.Round(v) }

// effectiveBind: Tasten ohne Verknüpfung, deren Aktion Sonar-Stumm schaltet, zeigen trotzdem den Stumm-Zustand.
func effectiveBind(w Widget) Bind {
	if (w.Bind.Src == "" || w.Bind.Src == "none") && w.Tap != nil && w.Tap.Type == "sonar" && strings.HasPrefix(w.Tap.Cmd, "mute") {
		ch := w.Tap.Ch
		if ch == "" {
			ch = "master"
		}
		return Bind{Src: "sonar.mute", Ch: ch}
	}
	return w.Bind
}

func widgetState(w Widget) map[string]any {
	w.Bind = effectiveBind(w)
	m := map[string]any{"dis": false, "al": false}
	st := getStats()
	so := sonar.get()
	pct := func(v float64) { m["v"] = round(v); m["vt"] = fmt.Sprintf("%.0f%%", v) }
	switch w.Bind.Src {
	case "sonar.volume":
		if !so.OK || missing(so, w.Bind.Ch) {
			m["dis"] = true
			m["vt"] = "–"
			break
		}
		v := so.Volume[w.Bind.Ch] * 100
		m["v"] = round(v)
		m["vt"] = fmt.Sprintf("%.0f", v)
		m["on"] = so.Muted[w.Bind.Ch]
		m["al"] = so.Muted[w.Bind.Ch] // rot anzeigen
		if so.Muted[w.Bind.Ch] {
			m["vt"] = "stumm"
		}
	case "sonar.mute":
		if !so.OK || missing(so, w.Bind.Ch) {
			m["dis"] = true
			break
		}
		m["on"] = so.Muted[w.Bind.Ch]
		m["al"] = so.Muted[w.Bind.Ch]
	case "sonar.chatmix":
		if !so.OK || !so.HasMix {
			m["dis"] = true
			break
		}
		m["v"] = round(so.ChatMix * 100)
		switch {
		case so.ChatMix < -0.02:
			m["vt"] = fmt.Sprintf("Spiel %.0f%%", -so.ChatMix*100)
		case so.ChatMix > 0.02:
			m["vt"] = fmt.Sprintf("Chat %.0f%%", so.ChatMix*100)
		default:
			m["vt"] = "Mitte"
		}
	case "stat.cpu":
		pct(st.CPU)
	case "stat.ram":
		pct(st.RAM)
		m["s2"] = fmt.Sprintf("%.1f / %.0f GB", st.RAMUsed, st.RAMTotal)
	case "stat.gpu":
		if !st.HasGPU {
			m["vt"] = "–"
			m["dis"] = true
			break
		}
		pct(st.GPU)
	case "stat.gputemp":
		if !st.HasGPU {
			m["vt"] = "–"
			m["dis"] = true
			break
		}
		m["v"] = round(st.GPUTemp)
		m["vt"] = fmt.Sprintf("%.0f°C", st.GPUTemp)
	case "stat.vram":
		if !st.HasGPU || st.VRAMTot == 0 {
			m["vt"] = "–"
			m["dis"] = true
			break
		}
		m["v"] = round(st.VRAMUsed * 100 / st.VRAMTot)
		m["vt"] = fmt.Sprintf("%.1f GB", st.VRAMUsed)
	}
	return m
}

func missing(so SonarState, ch string) bool {
	for _, m := range so.Missing {
		if m == ch {
			return true
		}
	}
	return false
}

func widgetLayout(w Widget) map[string]any {
	m := map[string]any{"id": w.ID, "k": w.Kind, "x": w.X, "y": w.Y, "w": w.W, "h": w.H, "l": w.Label}
	if w.Sub != "" {
		m["s"] = w.Sub
	}
	if w.Icon != "" {
		m["i"] = w.Icon
	}
	if w.Color != "" {
		m["c"] = w.Color
	}
	if w.Kind == "vs" || w.Kind == "hs" {
		m["min"], m["max"] = 0, 100
		if w.Bind.Src == "sonar.chatmix" {
			m["min"] = -100
		}
	}
	if w.Long != nil && w.Long.Type != "" && w.Long.Type != "none" {
		m["lp"] = true // Display zeigt kleine Markierung „lange drücken“
	}
	for k, v := range widgetState(w) {
		m[k] = v
	}
	return m
}

func (d *deckConn) pushLayout() error {
	c := getConfig()
	pages := []map[string]any{}
	d.mu.Lock()
	d.sent = map[string]string{}
	d.mu.Unlock()
	for _, p := range c.Pages {
		ws := []map[string]any{}
		for _, w := range p.Widgets {
			ws = append(ws, widgetLayout(w))
			d.rememberSent(w.ID, widgetState(w))
		}
		pm := map[string]any{"id": p.ID, "title": p.Title, "cols": p.Cols, "rows": p.Rows, "w": ws}
		if p.Sub != "" {
			pm["sub"] = p.Sub
		}
		if p.Hidden {
			pm["hidden"] = true
		}
		pages = append(pages, pm)
	}
	cfgMu.RLock()
	rev := cfgRev
	cfgMu.RUnlock()
	d.mu.Lock()
	d.layoutRev = rev
	d.mu.Unlock()
	return d.send(map[string]any{"t": "layout", "rev": rev, "pages": pages})
}

func (d *deckConn) rememberSent(id string, st map[string]any) {
	b, _ := json.Marshal(st)
	d.mu.Lock()
	d.sent[id] = string(b)
	d.mu.Unlock()
}

func (d *deckConn) pushLoop(stop chan struct{}) {
	t := time.NewTicker(300 * time.Millisecond)
	defer t.Stop()
	for {
		select {
		case <-stop:
			return
		case <-t.C:
		}
		c := getConfig()
		cfgMu.RLock()
		rev := cfgRev
		cfgMu.RUnlock()
		d.mu.Lock()
		stale := rev != d.layoutRev
		d.mu.Unlock()
		if stale {
			d.pushLayout()
			continue
		}
		for _, p := range c.Pages {
			for _, w := range p.Widgets {
				if b := effectiveBind(w); b.Src == "" || b.Src == "none" {
					continue
				}
				st := widgetState(w)
				b, _ := json.Marshal(st)
				d.mu.Lock()
				same := d.sent[w.ID] == string(b)
				busy := time.Since(d.touched[w.ID]) < 1500*time.Millisecond
				d.mu.Unlock()
				if same || busy {
					continue
				}
				st["t"] = "set"
				st["id"] = w.ID
				if d.send(st) == nil {
					d.mu.Lock()
					d.sent[w.ID] = string(b)
					d.mu.Unlock()
				}
			}
		}
	}
}

// ---------- Eingaben vom Display ----------

func (d *deckConn) handleInput(id, e string, v float64) {
	c := getConfig()
	_, w := findWidget(&c, id)
	if w == nil {
		return
	}
	isSlider := w.Kind == "vs" || w.Kind == "hs"
	switch {
	case isSlider && (e == "chg" || e == "rel"):
		d.mu.Lock()
		d.touched[id] = time.Now()
		d.mu.Unlock()
		d.slMu.Lock()
		d.slLatest[id] = v
		d.slMu.Unlock()
		select {
		case d.slKick <- struct{}{}:
		default:
		}
		return
	case e == "tap":
		if w.Tap != nil && w.Tap.Type != "" && w.Tap.Type != "none" {
			go d.run(w.Tap, w.Label)
			return
		}
		switch effectiveBind(*w).Src {
		case "sonar.mute", "sonar.volume":
			go d.run(&Action{Type: "sonar", Cmd: "mute-toggle", Ch: w.Bind.Ch}, w.Label)
		}
	case e == "long":
		if w.Long != nil {
			go d.run(w.Long, w.Label)
		}
	}
}

func (d *deckConn) run(a *Action, label string) {
	if err := runAction(a); err != nil {
		logf("Aktion %q: %v", label, err)
		d.toast(label + ": " + err.Error())
	}
}

// Regler-Werte zusammenfassen: immer nur den neuesten Wert anwenden, höchstens ~12×/s.
func sliderWorker() {
	for range deck.slKick {
		for {
			deck.slMu.Lock()
			if len(deck.slLatest) == 0 {
				deck.slMu.Unlock()
				break
			}
			work := deck.slLatest
			deck.slLatest = map[string]float64{}
			deck.slMu.Unlock()
			c := getConfig()
			for id, v := range work {
				_, w := findWidget(&c, id)
				if w == nil {
					continue
				}
				var err error
				switch w.Bind.Src {
				case "sonar.volume":
					err = sonar.SetVolume(w.Bind.Ch, v/100)
				case "sonar.chatmix":
					err = sonar.SetChatMix(v / 100)
				}
				if err != nil {
					logf("Regler %s: %v", w.Label, err)
				}
				deck.mu.Lock()
				deck.touched[id] = time.Now()
				deck.mu.Unlock()
			}
			time.Sleep(80 * time.Millisecond)
		}
	}
}

// ---------- Kontext-Seiten ----------

// procMatch vergleicht Regel und Prozessname ohne Groß/klein und ohne ".exe"
// (cs2.exe passt also auch auf das Linux-Programm cs2).
func procMatch(rule, name string) bool {
	norm := func(x string) string { return strings.TrimSuffix(strings.ToLower(strings.TrimSpace(x)), ".exe") }
	r := norm(rule)
	return r != "" && r == norm(name)
}

func ruleRunning(rule string, running map[string]bool) bool {
	for n := range running {
		if procMatch(rule, n) {
			return true
		}
	}
	return false
}

func contextLoop() {
	var lastFG, activeRule, pageBefore string
	wasRunning := map[string]bool{}
	for {
		time.Sleep(time.Second)
		c := getConfig()
		running := runningProcesses()
		if activeRule != "" && !ruleRunning(activeRule, running) {
			// Regel bleibt aktiv, solange das Programm läuft (auch bei Alt+Tab)
			logf("Kontext: %s beendet → zurück zu %q", activeRule, pageBefore)
			if pageBefore != "" {
				deck.showPage(pageBefore, false)
			}
			activeRule, pageBefore = "", ""
		}
		trigger := func(r Rule) {
			if activeRule != "" && procMatch(activeRule, r.Process) {
				return
			}
			if activeRule == "" {
				pageBefore = deck.status().Page
			}
			activeRule = r.Process
			logf("Kontext: %s → Seite %q", r.Process, r.Page)
			deck.showPage(r.Page, r.Open)
		}
		if foregroundSupported() {
			fg := foregroundProcess()
			if fg == lastFG || fg == "" {
				continue
			}
			lastFG = fg
			for _, r := range c.Rules {
				if r.Page != "" && procMatch(r.Process, fg) {
					trigger(r)
					break
				}
			}
			continue
		}
		// ohne Fensterinfo (z. B. Wayland ohne kdotool): auslösen, sobald das Programm startet
		for _, r := range c.Rules {
			now := ruleRunning(r.Process, running)
			if now && !wasRunning[r.Process] && r.Page != "" {
				trigger(r)
			}
			wasRunning[r.Process] = now
		}
	}
}
