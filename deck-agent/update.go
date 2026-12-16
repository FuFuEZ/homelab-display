package main

// Selbst-Installation + Selbst-Update.
// Startet man HomelabDeck.exe z. B. aus dem iCloud-Ordner, kopiert sie sich nach
// %LOCALAPPDATA%\HomelabDeck\HomelabDeck.exe und merkt sich den Ordner als Update-Quelle.
// Liegt dort später eine neuere Version, tauscht sich der Agent selbst aus und startet neu.

import (
	"bytes"
	"fmt"
	"io"
	"net/http"
	"os"
	"os/exec"
	"path/filepath"
	"regexp"
	"runtime"
	"strconv"
	"strings"
	"sync"
	"time"
)

// Markierung in der exe, damit die Version aus einer Datei gelesen werden kann.
var versionMarker = "HLDECK" + "VER:" + Version + ":END"

var verRe = regexp.MustCompile(`HLDECKVER:(\d+\.\d+\.\d+):END`)

type UpdateInfo struct {
	Current   string `json:"current"`
	Source    string `json:"source"`
	Available string `json:"available,omitempty"`
	Error     string `json:"error,omitempty"`
	Checked   string `json:"checked,omitempty"`
	Installed string `json:"installed"`
}

var (
	updMu   sync.Mutex
	updInfo UpdateInfo
)

func installDir() string {
	base := os.Getenv("LOCALAPPDATA")
	if base == "" {
		base = configDir()
	}
	return filepath.Join(base, "HomelabDeck")
}

func installedExe() string { return filepath.Join(installDir(), "HomelabDeck.exe") }

func samePath(a, b string) bool {
	a, _ = filepath.Abs(a)
	b, _ = filepath.Abs(b)
	return strings.EqualFold(filepath.Clean(a), filepath.Clean(b))
}

func fileVersion(path string) (string, error) {
	b, err := os.ReadFile(path)
	if err != nil {
		return "", err
	}
	m := verRe.FindSubmatch(b)
	if m == nil {
		return "", fmt.Errorf("keine gültige HomelabDeck.exe")
	}
	return string(m[1]), nil
}

// newer: a > b (x.y.z)
func newer(a, b string) bool {
	pa, pb := strings.Split(a, "."), strings.Split(b, ".")
	for i := 0; i < 3; i++ {
		x, _ := strconv.Atoi(pa[i])
		y, _ := strconv.Atoi(pb[i])
		if x != y {
			return x > y
		}
	}
	return false
}

func copyFile(src, dst string) error {
	in, err := os.Open(src)
	if err != nil {
		return err
	}
	defer in.Close()
	out, err := os.OpenFile(dst, os.O_CREATE|os.O_TRUNC|os.O_WRONLY, 0o755)
	if err != nil {
		return err
	}
	if _, err := io.Copy(out, in); err != nil {
		out.Close()
		return err
	}
	return out.Close()
}

// laufenden Agent (gleicher Editor-Port) beenden
func stopRunning(port int) {
	req, _ := http.NewRequest("POST", fmt.Sprintf("http://127.0.0.1:%d/api/quit", port), bytes.NewReader(nil))
	req.Header.Set("X-Deck", "1")
	if resp, err := (&http.Client{Timeout: 2 * time.Second}).Do(req); err == nil {
		resp.Body.Close()
		time.Sleep(1500 * time.Millisecond)
	}
}

// replaceInstalled legt src als installierte exe ab (laufende Datei wird vorher umbenannt).
func replaceInstalled(src string) error {
	os.MkdirAll(installDir(), 0o755)
	dst := installedExe()
	tmp := filepath.Join(installDir(), "HomelabDeck.neu.exe")
	old := filepath.Join(installDir(), "HomelabDeck.alt.exe")
	if err := copyFile(src, tmp); err != nil {
		return err
	}
	if v, err := fileVersion(tmp); err != nil || v == "" {
		os.Remove(tmp)
		return fmt.Errorf("kopierte Datei unvollständig")
	}
	os.Remove(old)
	if _, err := os.Stat(dst); err == nil {
		if err := os.Rename(dst, old); err != nil {
			os.Remove(tmp)
			return err
		}
	}
	if err := os.Rename(tmp, dst); err != nil {
		os.Rename(old, dst)
		return err
	}
	return nil
}

// selfInstall: läuft die exe nicht aus dem Installationsordner, wird installiert und die installierte Kopie gestartet.
// true = dieser Prozess soll sich beenden.
func selfInstall() bool {
	if runtime.GOOS != "windows" || os.Getenv("HOMELAB_DECK_NOINSTALL") != "" {
		return false
	}
	self, err := os.Executable()
	if err != nil || samePath(self, installedExe()) {
		return false
	}
	c := getConfig()
	stopRunning(c.EditorPort)
	if err := replaceInstalled(self); err != nil {
		messageBox("Homelab Deck", "Installation fehlgeschlagen: "+err.Error()+"\n\nDer Agent läuft jetzt direkt aus diesem Ordner.")
		return false
	}
	c.UpdateSource = self
	setConfig(c)
	logf("Installiert nach %s, Update-Quelle %s", installedExe(), self)
	exec.Command(installedExe(), "--updated", "--editor").Start()
	return true
}

func checkUpdate(apply bool) UpdateInfo {
	c := getConfig()
	inf := UpdateInfo{Current: Version, Source: c.UpdateSource, Installed: installedExe(), Checked: time.Now().Format("15:04")}
	if c.UpdateSource != "" {
		v, err := fileVersion(c.UpdateSource)
		if err != nil {
			inf.Error = "Update-Quelle nicht lesbar: " + shortErr(err)
		} else if newer(v, Version) {
			inf.Available = v
			if apply {
				logf("Update %s → %s aus %s", Version, v, c.UpdateSource)
				if err := replaceInstalled(c.UpdateSource); err != nil {
					inf.Error = "Update fehlgeschlagen: " + err.Error()
					logf("%s", inf.Error)
				} else {
					deck.toast("PC-Deck-Agent wird auf " + v + " aktualisiert …")
					if err := exec.Command(installedExe(), "--updated").Start(); err == nil {
						go func() { time.Sleep(300 * time.Millisecond); os.Exit(0) }()
					} else {
						inf.Error = "Neustart fehlgeschlagen: " + err.Error()
						logf("%s", inf.Error)
					}
				}
			}
		}
	}
	updMu.Lock()
	updInfo = inf
	updMu.Unlock()
	return inf
}

func updateLoop() {
	os.Remove(filepath.Join(installDir(), "HomelabDeck.alt.exe"))
	time.Sleep(20 * time.Second)
	for {
		checkUpdate(true)
		time.Sleep(10 * time.Minute)
	}
}
