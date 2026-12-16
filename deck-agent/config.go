package main

import (
	"crypto/rand"
	"encoding/hex"
	"encoding/json"
	"fmt"
	"os"
	"path/filepath"
	"sort"
	"strings"
	"sync"
	"time"
)

// Action ist alles, was ein Knopf / langes Drücken auslösen kann.
type Action struct {
	Type   string   `json:"type"`             // launch, url, keys, media, system, sonar, page, http, run, seq, wait
	Target string   `json:"target,omitempty"` // launch: Programm; url: Adresse; run: Befehlszeile
	Args   string   `json:"args,omitempty"`
	Keys   string   `json:"keys,omitempty"` // z. B. "ctrl+shift+m"
	Cmd    string   `json:"cmd,omitempty"`  // media/system/sonar
	Ch     string   `json:"ch,omitempty"`   // sonar-Kanal
	Page   string   `json:"page,omitempty"`
	Method string   `json:"method,omitempty"`
	Body   string   `json:"body,omitempty"`
	Ms     int      `json:"ms,omitempty"`
	Steps  []Action `json:"steps,omitempty"`
}

// Bind sagt, woher ein Baustein seinen Wert bekommt (und was ein Regler verstellt).
type Bind struct {
	Src string `json:"src"`          // sonar.volume, sonar.mute, sonar.chatmix, stat.cpu, stat.ram, stat.gpu, stat.gputemp, stat.vram, none
	Ch  string `json:"ch,omitempty"` // sonar-Kanal
}

type Widget struct {
	ID    string  `json:"id"`
	Kind  string  `json:"kind"` // vs, hs, btn, tog, val
	X     int     `json:"x"`
	Y     int     `json:"y"`
	W     int     `json:"w"`
	H     int     `json:"h"`
	Label string  `json:"label"`
	Sub   string  `json:"sub,omitempty"`
	Icon  string  `json:"icon,omitempty"`
	Color string  `json:"color,omitempty"`
	Bind  Bind    `json:"bind"`
	Tap   *Action `json:"tap,omitempty"`
	Long  *Action `json:"long,omitempty"`
}

type Page struct {
	ID      string   `json:"id"`
	Title   string   `json:"title"`
	Sub     string   `json:"sub,omitempty"`
	Cols    int      `json:"cols"`
	Rows    int      `json:"rows"`
	Hidden  bool     `json:"hidden,omitempty"` // nur über Regel/Seitenlink erreichbar
	Widgets []Widget `json:"widgets"`
}

type Rule struct {
	Process string `json:"process"` // z. B. cs2.exe (ohne Groß/klein)
	Page    string `json:"page"`
	Open    bool   `json:"open"` // Display auch aus dem Bildschirmschoner/Startseite holen
}

type DisplayCfg struct {
	Host string `json:"host"`
	Port int    `json:"port"`
	Key  string `json:"key"`
}

type Config struct {
	Display    DisplayCfg `json:"display"`
	Pages      []Page     `json:"pages"`
	Rules      []Rule     `json:"rules"`
	Autostart  bool       `json:"autostart"`
	EditorPort int        `json:"editorPort"`
	// UpdateSource: Datei, aus der Updates geholt werden (z. B. die exe im iCloud-Ordner). Leer = keine Updates.
	UpdateSource string `json:"updateSource,omitempty"`
}

var (
	cfgMu   sync.RWMutex
	cfg     Config
	cfgPath string
	cfgRev  int
)

func configDir() string {
	if d := os.Getenv("HOMELAB_DECK_DIR"); d != "" {
		return d
	}
	base := os.Getenv("APPDATA")
	if base == "" {
		base, _ = os.UserConfigDir()
	}
	return filepath.Join(base, "HomelabDeck")
}

func randKey() string {
	b := make([]byte, 12)
	rand.Read(b)
	return hex.EncodeToString(b)
}

func loadConfig() {
	dir := configDir()
	os.MkdirAll(dir, 0o755)
	cfgPath = filepath.Join(dir, "deck.json")
	c := defaultConfig()
	if b, err := os.ReadFile(cfgPath); err == nil {
		var x Config
		if json.Unmarshal(b, &x) == nil {
			c = x
		} else {
			logf("deck.json fehlerhaft – Standard wird benutzt (Datei bleibt als deck.json.kaputt)")
			os.WriteFile(cfgPath+".kaputt", b, 0o644)
		}
	}
	if c.Display.Port == 0 {
		c.Display.Port = 7777
	}
	if c.EditorPort == 0 {
		c.EditorPort = 8099
	}
	fixIDs(&c)
	cfgMu.Lock()
	cfg = c
	cfgRev++
	cfgMu.Unlock()
	saveConfig()
}

func fixIDs(c *Config) {
	n := 0
	seen := map[string]bool{}
	for pi := range c.Pages {
		p := &c.Pages[pi]
		if p.Cols < 1 || p.Cols > 6 {
			p.Cols = 6
		}
		if p.Rows < 1 || p.Rows > 4 {
			p.Rows = 4
		}
		for wi := range p.Widgets {
			w := &p.Widgets[wi]
			if w.ID == "" || seen[w.ID] {
				n++
				w.ID = p.ID + "_" + hex.EncodeToString([]byte{byte(n), byte(wi)})
			}
			seen[w.ID] = true
			if w.W < 1 {
				w.W = 1
			}
			if w.H < 1 {
				w.H = 1
			}
		}
	}
}

func saveConfig() error {
	cfgMu.RLock()
	b, _ := json.MarshalIndent(cfg, "", "  ")
	cfgMu.RUnlock()
	if old, err := os.ReadFile(cfgPath); err == nil && string(old) != string(b) && len(old) > 0 {
		backupConfig(old) // vorherigen Stand sichern
	}
	tmp := cfgPath + ".tmp"
	if err := os.WriteFile(tmp, b, 0o644); err != nil {
		return err
	}
	return os.Rename(tmp, cfgPath)
}

func backupDir() string { return filepath.Join(configDir(), "sicherungen") }

// backupConfig legt eine Kopie ab; höchstens eine pro Minute (Autosave), es bleiben die neuesten 40.
func backupConfig(b []byte) {
	dir := backupDir()
	os.MkdirAll(dir, 0o755)
	name := "deck-" + time.Now().Format("2006-01-02_15-04") + ".json"
	os.WriteFile(filepath.Join(dir, name), b, 0o644)
	l := listBackups()
	for i := 40; i < len(l); i++ {
		os.Remove(filepath.Join(dir, l[i].Name))
	}
}

type BackupInfo struct {
	Name  string `json:"name"`
	Label string `json:"label"`
}

func listBackups() []BackupInfo {
	ents, _ := os.ReadDir(backupDir())
	var out []BackupInfo
	for _, e := range ents {
		n := e.Name()
		if !strings.HasPrefix(n, "deck-") || !strings.HasSuffix(n, ".json") {
			continue
		}
		t, err := time.ParseInLocation("2006-01-02_15-04", strings.TrimSuffix(strings.TrimPrefix(n, "deck-"), ".json"), time.Local)
		label := n
		if err == nil {
			label = t.Format("02.01.2006 15:04")
		}
		out = append(out, BackupInfo{n, label})
	}
	sort.Slice(out, func(i, j int) bool { return out[i].Name > out[j].Name })
	return out
}

func restoreBackup(name string) error {
	if strings.ContainsAny(name, `/\`) || !strings.HasPrefix(name, "deck-") {
		return fmt.Errorf("ungültiger Name")
	}
	b, err := os.ReadFile(filepath.Join(backupDir(), name))
	if err != nil {
		return err
	}
	var c Config
	if err := json.Unmarshal(b, &c); err != nil || len(c.Pages) == 0 {
		return fmt.Errorf("Sicherung ist beschädigt")
	}
	cur := getConfig()
	c.UpdateSource = cur.UpdateSource // Update-Quelle nicht zurückdrehen
	setConfig(c)
	return nil
}

func getConfig() Config {
	cfgMu.RLock()
	defer cfgMu.RUnlock()
	b, _ := json.Marshal(cfg)
	var c Config
	json.Unmarshal(b, &c)
	return c
}

func setConfig(c Config) {
	fixIDs(&c)
	cfgMu.Lock()
	cfg = c
	cfgRev++
	cfgMu.Unlock()
	saveConfig()
}

func findWidget(c *Config, id string) (*Page, *Widget) {
	for pi := range c.Pages {
		for wi := range c.Pages[pi].Widgets {
			if c.Pages[pi].Widgets[wi].ID == id {
				return &c.Pages[pi], &c.Pages[pi].Widgets[wi]
			}
		}
	}
	return nil, nil
}
