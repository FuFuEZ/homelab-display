package main

import (
	"fmt"
	"log"
	"net"
	"os"
	"os/signal"
	"path/filepath"
	"strconv"
	"strings"
	"sync"
	"syscall"
	"time"
)

const Version = "1.3.0"

var (
	logMu   sync.Mutex
	logger  *log.Logger
	logRing []string
)

func logf(format string, a ...any) {
	s := fmt.Sprintf(format, a...)
	logMu.Lock()
	defer logMu.Unlock()
	line := time.Now().Format("02.01. 15:04:05 ") + s
	logRing = append(logRing, line)
	if len(logRing) > 200 {
		logRing = logRing[len(logRing)-200:]
	}
	if logger != nil {
		logger.Println(s)
	} else {
		fmt.Println(line)
	}
}

func recentLog() []string {
	logMu.Lock()
	defer logMu.Unlock()
	return append([]string(nil), logRing...)
}

func setupLog() {
	dir := configDir()
	os.MkdirAll(dir, 0o755)
	p := filepath.Join(dir, "deck.log")
	if st, err := os.Stat(p); err == nil && st.Size() > 1<<20 {
		os.Rename(p, p+".alt")
	}
	f, err := os.OpenFile(p, os.O_CREATE|os.O_APPEND|os.O_WRONLY, 0o644)
	if err == nil {
		logger = log.New(f, "", log.Ldate|log.Ltime)
	}
}

func sonarLoop() {
	for {
		sonar.poll()
		if sonar.get().OK {
			time.Sleep(time.Second)
		} else {
			time.Sleep(4 * time.Second)
		}
	}
}

// shutdownCleanly: Display Bescheid geben, Einstellungen sichern, beenden.
func shutdownCleanly(why string) {
	logf("Beende: %s", why)
	deck.send(map[string]any{"t": "bye"})
	saveConfig()
	deck.reconnect()
	os.Exit(0)
}

func hasArg(a string) bool {
	for _, x := range os.Args[1:] {
		if x == a {
			return true
		}
	}
	return false
}

func main() {
	setupLog()
	_, statErr := os.Stat(filepath.Join(configDir(), "deck.json"))
	firstRun := os.IsNotExist(statErr)
	loadConfig()
	c := getConfig()
	editorURL := "http://127.0.0.1:" + strconv.Itoa(c.EditorPort) + "/"

	updated := hasArg("--updated")
	if !updated && selfInstall() {
		return
	}
	var ln net.Listener
	var err error
	for i := 0; ; i++ {
		ln, err = net.Listen("tcp", "127.0.0.1:"+strconv.Itoa(c.EditorPort))
		if err == nil || !updated || i >= 30 {
			break
		}
		time.Sleep(500 * time.Millisecond) // alte Version beendet sich gerade
	}
	if err != nil {
		// Läuft schon → einfach den Editor öffnen (ersetzt das Tray-Symbol)
		if strings.Contains(err.Error(), "address already in use") || strings.Contains(strings.ToLower(err.Error()), "only one usage") ||
			strings.Contains(err.Error(), "bind") {
			openBrowser(editorURL)
			return
		}
		messageBox("Homelab Deck", "Editor-Port "+strconv.Itoa(c.EditorPort)+" belegt: "+err.Error())
		return
	}
	logf("Homelab Deck %s gestartet, Editor %s, Konfig %s (%s)", Version, editorURL, cfgPath, versionMarker)
	if c.Autostart {
		if err := setAutostart(true); err != nil {
			logf("Autostart: %v", err)
		}
	}
	go statsLoop()
	go sonarLoop()
	go connectLoop()
	go contextLoop()
	go updateLoop()
	go sessionWindow()
	go func() {
		sig := make(chan os.Signal, 1)
		signal.Notify(sig, syscall.SIGTERM, syscall.SIGINT)
		s := <-sig
		shutdownCleanly("Signal " + s.String())
	}()
	if firstRun || hasArg("--editor") {
		go func() { time.Sleep(400 * time.Millisecond); openBrowser(editorURL) }()
	}
	serveEditor(ln)
}
