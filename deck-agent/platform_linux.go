//go:build linux

package main

// Linux (getestet für CachyOS / KDE Plasma, Wayland und X11).
// Tasten: eigenes virtuelles Keyboard über /dev/uinput (funktioniert auch unter Wayland).
// Medien: playerctl (MPRIS), Lautstärke über PipeWire. System: loginctl / systemctl.

import (
	"bufio"
	"errors"
	"fmt"
	"os"
	"os/exec"
	"path/filepath"
	"strconv"
	"strings"
	"sync"
	"syscall"
	"time"
	"unsafe"
)

func hiddenCmd(name string, args ...string) *exec.Cmd { return exec.Command(name, args...) }

func have(cmd string) bool { _, err := exec.LookPath(cmd); return err == nil }

// startDetached startet ein Programm, das unabhängig vom Agent weiterläuft.
func startDetached(name string, args ...string) error {
	c := exec.Command(name, args...)
	c.SysProcAttr = &syscall.SysProcAttr{Setsid: true}
	c.Stdin, c.Stdout, c.Stderr = nil, nil, nil
	if err := c.Start(); err != nil {
		return err
	}
	go c.Wait()
	return nil
}

// ---------------------------------------------------------------- uinput-Tastatur

const (
	evSyn = 0x00
	evKey = 0x01

	uiSetEvBit  = 0x40045564
	uiSetKeyBit = 0x40045565
	uiDevSetup  = 0x405c5503
	uiDevCreate = 0x5501
)

type uinputSetup struct {
	Bustype, Vendor, Product, Version uint16
	Name                              [80]byte
	FFEffectsMax                      uint32
}

type inputEvent struct {
	Sec, Usec int64
	Type      uint16
	Code      uint16
	Value     int32
}

var (
	kbdMu  sync.Mutex
	kbd    *os.File
	kbdErr error
)

func ioctl(fd uintptr, req, arg uintptr) error {
	if _, _, e := syscall.Syscall(syscall.SYS_IOCTL, fd, req, arg); e != 0 {
		return e
	}
	return nil
}

func keyboard() (*os.File, error) {
	if kbd != nil {
		return kbd, nil
	}
	f, err := os.OpenFile("/dev/uinput", os.O_WRONLY|syscall.O_NONBLOCK, 0)
	if err != nil {
		return nil, fmt.Errorf("kein Zugriff auf /dev/uinput – install.sh ausführen (udev-Regel) und neu anmelden (%v)", err)
	}
	fd := f.Fd()
	if err := ioctl(fd, uiSetEvBit, evKey); err != nil {
		f.Close()
		return nil, err
	}
	for k := 1; k < 256; k++ {
		ioctl(fd, uiSetKeyBit, uintptr(k))
	}
	var st uinputSetup
	st.Bustype, st.Vendor, st.Product, st.Version = 0x06, 0x1d6b, 0x0104, 1 // BUS_VIRTUAL
	copy(st.Name[:], "Homelab Deck Tastatur")
	if err := ioctl(fd, uiDevSetup, uintptr(unsafe.Pointer(&st))); err != nil {
		f.Close()
		return nil, err
	}
	if err := ioctl(fd, uiDevCreate, 0); err != nil {
		f.Close()
		return nil, err
	}
	time.Sleep(300 * time.Millisecond) // Desktop muss das neue Gerät erst erkennen
	kbd = f
	return kbd, nil
}

func emit(f *os.File, typ, code uint16, val int32) {
	ev := inputEvent{Type: typ, Code: code, Value: val}
	now := time.Now()
	ev.Sec, ev.Usec = now.Unix(), int64(now.Nanosecond()/1000)
	b := (*[24]byte)(unsafe.Pointer(&ev))[:]
	f.Write(b)
}

func pressKeys(codes []uint16) error {
	kbdMu.Lock()
	defer kbdMu.Unlock()
	f, err := keyboard()
	if err != nil {
		return err
	}
	for _, c := range codes {
		emit(f, evKey, c, 1)
		emit(f, evSyn, 0, 0)
		time.Sleep(8 * time.Millisecond)
	}
	for i := len(codes) - 1; i >= 0; i-- {
		emit(f, evKey, codes[i], 0)
		emit(f, evSyn, 0, 0)
		time.Sleep(8 * time.Millisecond)
	}
	return nil
}

// Linux-Tastencodes (input-event-codes.h), Buchstaben nach US-Lage
var linuxKeys = map[string]uint16{
	"esc": 1, "escape": 1, "1": 2, "2": 3, "3": 4, "4": 5, "5": 6, "6": 7, "7": 8, "8": 9, "9": 10, "0": 11,
	"-": 12, "minus": 12, "=": 13, "backspace": 14, "tab": 15,
	"q": 16, "w": 17, "e": 18, "r": 19, "t": 20, "y": 21, "u": 22, "i": 23, "o": 24, "p": 25,
	"enter": 28, "return": 28, "ctrl": 29, "strg": 29, "control": 29,
	"a": 30, "s": 31, "d": 32, "f": 33, "g": 34, "h": 35, "j": 36, "k": 37, "l": 38,
	"shift": 42, "#": 43, "z": 44, "x": 45, "c": 46, "v": 47, "b": 48, "n": 49, "m": 50, ",": 51, ".": 52,
	"rshift": 54, "num*": 55, "alt": 56, "space": 57, "leer": 57, "capslock": 58,
	"f1": 59, "f2": 60, "f3": 61, "f4": 62, "f5": 63, "f6": 64, "f7": 65, "f8": 66, "f9": 67, "f10": 68,
	"numlock": 69, "scrolllock": 70, "num7": 71, "num8": 72, "num9": 73, "num-": 74, "num4": 75, "num5": 76, "num6": 77,
	"num+": 78, "num1": 79, "num2": 80, "num3": 81, "num0": 82, "num.": 83, "f11": 87, "f12": 88,
	"rctrl": 97, "num/": 98, "printscreen": 99, "druck": 99, "altgr": 100, "ralt": 100,
	"home": 102, "pos1": 102, "up": 103, "hoch": 103, "pgup": 104, "pageup": 104, "left": 105, "links": 105,
	"right": 106, "rechts": 106, "end": 107, "ende": 107, "down": 108, "runter": 108, "pgdn": 109, "pagedown": 109,
	"ins": 110, "insert": 110, "einfg": 110, "del": 111, "delete": 111, "entf": 111,
	"volmute": 113, "voldown": 114, "volup": 115, "pause": 119, "win": 125, "super": 125, "meta": 125,
	"nexttrack": 163, "playpause": 164, "prevtrack": 165, "stop": 166,
	"f13": 183, "f14": 184, "f15": 185, "f16": 186, "f17": 187, "f18": 188, "f19": 189, "f20": 190,
	"f21": 191, "f22": 192, "f23": 193, "f24": 194, "+": 27,
}

var (
	layoutOnce sync.Once
	layoutDE   bool
)

// deutsche Tastatur: y und z sind vertauscht
func germanLayout() bool {
	layoutOnce.Do(func() {
		for _, f := range []string{os.Getenv("HOME") + "/.config/kxkbrc", "/etc/vconsole.conf", "/etc/X11/xorg.conf.d/00-keyboard.conf"} {
			b, err := os.ReadFile(f)
			if err != nil {
				continue
			}
			s := strings.ToLower(string(b))
			for _, l := range strings.Split(s, "\n") {
				if (strings.Contains(l, "layoutlist=") || strings.Contains(l, "keymap=") || strings.Contains(l, "xkblayout")) &&
					(strings.Contains(l, "=de") || strings.Contains(l, "\"de") || strings.Contains(l, "de-")) {
					layoutDE = true
					return
				}
			}
		}
		layoutDE = strings.HasPrefix(os.Getenv("LANG"), "de")
	})
	return layoutDE
}

func sendKeys(spec string) error {
	for _, combo := range strings.Fields(spec) {
		parts := strings.Split(combo, "+")
		if strings.HasSuffix(combo, "++") {
			parts = append(strings.Split(strings.TrimSuffix(combo, "++"), "+"), "+")
		}
		var codes []uint16
		for _, p := range parts {
			p = strings.ToLower(strings.TrimSpace(p))
			if p == "" {
				continue
			}
			if germanLayout() && (p == "y" || p == "z") {
				p = map[string]string{"y": "z", "z": "y"}[p]
			}
			c, ok := linuxKeys[p]
			if !ok {
				return fmt.Errorf("unbekannte Taste %q", p)
			}
			codes = append(codes, c)
		}
		if err := pressKeys(codes); err != nil {
			return err
		}
		time.Sleep(30 * time.Millisecond)
	}
	return nil
}

// ---------------------------------------------------------------- Medien

func mediaKey(cmd string) error {
	pc := map[string]string{"playpause": "play-pause", "play": "play", "pause": "pause", "next": "next", "prev": "previous", "stop": "stop"}
	if a, ok := pc[cmd]; ok {
		if have("playerctl") {
			if err := exec.Command("playerctl", a).Run(); err == nil {
				return nil
			}
		}
		key := map[string]string{"playpause": "playpause", "play": "playpause", "pause": "playpause", "next": "nexttrack", "prev": "prevtrack", "stop": "stop"}[cmd]
		return sendKeys(key)
	}
	switch cmd {
	case "mute":
		_, err := pactl("set-sink-mute", "@DEFAULT_SINK@", "toggle")
		return err
	case "volup":
		_, err := pactl("set-sink-volume", "@DEFAULT_SINK@", "+5%")
		return err
	case "voldown":
		_, err := pactl("set-sink-volume", "@DEFAULT_SINK@", "-5%")
		return err
	}
	return fmt.Errorf("unbekannter Medienbefehl %q", cmd)
}

// ---------------------------------------------------------------- Öffnen / Starten

func expandHome(s string) string {
	s = os.ExpandEnv(s)
	if strings.HasPrefix(s, "~/") || s == "~" {
		s = filepath.Join(os.Getenv("HOME"), strings.TrimPrefix(s, "~"))
	}
	// Windows-Pfade aus alten Einstellungen übersetzen
	if strings.Contains(s, `%USERPROFILE%`) {
		s = strings.ReplaceAll(strings.ReplaceAll(s, `%USERPROFILE%`, os.Getenv("HOME")), `\`, "/")
	}
	return s
}

func openTarget(target, args string) error {
	target = expandHome(strings.TrimSpace(target))
	if target == "" {
		return errors.New("kein Ziel angegeben")
	}
	// .desktop-Eintrag (z. B. "discord.desktop" oder voller Pfad)
	if strings.HasSuffix(target, ".desktop") {
		if have("gtk-launch") {
			return startDetached("gtk-launch", strings.TrimSuffix(filepath.Base(target), ".desktop"))
		}
		if have("kioclient") {
			return startDetached("kioclient", "exec", target)
		}
	}
	// ausführbares Programm (Pfad oder Befehl im PATH)
	if !strings.Contains(target, "://") && !strings.HasSuffix(target, ":") {
		if p, err := exec.LookPath(target); err == nil {
			if st, err := os.Stat(p); err == nil && !st.IsDir() && st.Mode()&0o111 != 0 {
				return startDetached(p, strings.Fields(expandHome(args))...)
			}
		}
	}
	// alles andere: Adresse, Datei, Ordner, steam://…, spotify: …
	if have("xdg-open") {
		return startDetached("xdg-open", target)
	}
	return fmt.Errorf("xdg-open fehlt")
}

func openBrowser(url string) { openTarget(url, "") }

// runCommand: Fehler, die innerhalb von 3 s auftreten (z. B. „novapro: Station nicht gefunden“), werden gemeldet;
// länger laufende Befehle laufen einfach weiter.
func runCommand(line string) error {
	c := exec.Command("sh", "-c", expandHome(line))
	c.SysProcAttr = &syscall.SysProcAttr{Setsid: true}
	var errBuf strings.Builder
	c.Stderr = &errBuf
	if err := c.Start(); err != nil {
		return err
	}
	done := make(chan error, 1)
	go func() { done <- c.Wait() }()
	select {
	case err := <-done:
		if err != nil {
			msg := strings.TrimSpace(errBuf.String())
			if i := strings.LastIndex(msg, "\n"); i >= 0 {
				msg = msg[i+1:]
			}
			if msg == "" {
				msg = err.Error()
			}
			return errors.New(msg)
		}
	case <-time.After(3 * time.Second):
	}
	return nil
}

// ---------------------------------------------------------------- System

func firstWorking(cmds ...[]string) error {
	var last error = errors.New("kein passender Befehl gefunden")
	for _, c := range cmds {
		if !have(c[0]) {
			continue
		}
		if err := exec.Command(c[0], c[1:]...).Run(); err == nil {
			return nil
		} else {
			last = fmt.Errorf("%s: %v", c[0], err)
		}
	}
	return last
}

func systemCmd(cmd string) error {
	switch cmd {
	case "lock":
		return firstWorking([]string{"loginctl", "lock-session"}, []string{"xdg-screensaver", "lock"})
	case "monitoroff":
		go func() {
			time.Sleep(500 * time.Millisecond) // Finger vom Display weg
			firstWorking(
				[]string{"kscreen-doctor", "--dpms", "off"},
				[]string{"qdbus6", "org.kde.kglobalaccel", "/component/org_kde_powerdevil", "invokeShortcut", "Turn Off Screen"},
				[]string{"qdbus", "org.kde.kglobalaccel", "/component/org_kde_powerdevil", "invokeShortcut", "Turn Off Screen"},
				[]string{"xset", "dpms", "force", "off"})
		}()
		return nil
	case "sleep":
		go func() { time.Sleep(300 * time.Millisecond); exec.Command("systemctl", "suspend").Run() }()
		return nil
	case "hibernate":
		go func() { time.Sleep(300 * time.Millisecond); exec.Command("systemctl", "hibernate").Run() }()
		return nil
	case "shutdown":
		return exec.Command("systemctl", "poweroff").Start()
	case "restart":
		return exec.Command("systemctl", "reboot").Start()
	case "logoff":
		err := firstWorking(
			[]string{"qdbus6", "org.kde.Shutdown", "/Shutdown", "org.kde.Shutdown.logout"},
			[]string{"qdbus", "org.kde.Shutdown", "/Shutdown", "org.kde.Shutdown.logout"},
			[]string{"gnome-session-quit", "--logout", "--no-prompt"})
		if err != nil && os.Getenv("XDG_SESSION_ID") != "" {
			return exec.Command("loginctl", "terminate-session", os.Getenv("XDG_SESSION_ID")).Run()
		}
		return err
	}
	return fmt.Errorf("unbekannter Systembefehl %q", cmd)
}

// ---------------------------------------------------------------- Prozesse

// procNames: Name aus /proc/PID/comm plus Programmname aus der Befehlszeile
// (bei Windows-Spielen über Proton/Wine steht dort z. B. "Z:\...\game.exe").
func procNames(pid string) []string {
	var out []string
	if b, err := os.ReadFile("/proc/" + pid + "/comm"); err == nil {
		out = append(out, strings.ToLower(strings.TrimSpace(string(b))))
	}
	if b, err := os.ReadFile("/proc/" + pid + "/cmdline"); err == nil && len(b) > 0 {
		arg0 := strings.SplitN(string(b), "\x00", 2)[0]
		arg0 = arg0[strings.LastIndexAny(arg0, `/\`)+1:]
		if arg0 != "" {
			out = append(out, strings.ToLower(arg0))
		}
	}
	return out
}

func runningProcesses() map[string]bool {
	out := map[string]bool{}
	ents, _ := os.ReadDir("/proc")
	for _, e := range ents {
		if _, err := strconv.Atoi(e.Name()); err != nil {
			continue
		}
		for _, n := range procNames(e.Name()) {
			out[n] = true
		}
	}
	return out
}

// foregroundSupported: aktives Fenster lässt sich nur mit kdotool (KDE/Wayland) oder xdotool (X11) bestimmen.
func foregroundSupported() bool {
	return have("kdotool") || (os.Getenv("WAYLAND_DISPLAY") == "" && have("xdotool"))
}

func foregroundProcess() string {
	var out []byte
	var err error
	switch {
	case have("kdotool"):
		out, err = exec.Command("kdotool", "getactivewindow", "getwindowpid").Output()
	case os.Getenv("WAYLAND_DISPLAY") == "" && have("xdotool"):
		out, err = exec.Command("xdotool", "getactivewindow", "getwindowpid").Output()
	default:
		return ""
	}
	if err != nil {
		return ""
	}
	pid := strings.TrimSpace(string(out))
	names := procNames(pid)
	if len(names) == 0 {
		return ""
	}
	// lieber den .exe-Namen (Wine/Proton), sonst comm
	for _, n := range names {
		if strings.HasSuffix(n, ".exe") {
			return n
		}
	}
	return names[0]
}

// ---------------------------------------------------------------- Werte

func cpuTimes() (idle, total uint64, ok bool) {
	f, err := os.Open("/proc/stat")
	if err != nil {
		return 0, 0, false
	}
	defer f.Close()
	sc := bufio.NewScanner(f)
	if !sc.Scan() {
		return 0, 0, false
	}
	fs := strings.Fields(sc.Text())
	if len(fs) < 5 || fs[0] != "cpu" {
		return 0, 0, false
	}
	for i, v := range fs[1:] {
		n, _ := strconv.ParseUint(v, 10, 64)
		total += n
		if i == 3 || i == 4 { // idle + iowait
			idle += n
		}
	}
	return idle, total, true
}

func memInfo() (usedPct float64, total, avail uint64, ok bool) {
	b, err := os.ReadFile("/proc/meminfo")
	if err != nil {
		return 0, 0, 0, false
	}
	for _, l := range strings.Split(string(b), "\n") {
		fs := strings.Fields(l)
		if len(fs) < 2 {
			continue
		}
		v, _ := strconv.ParseUint(fs[1], 10, 64)
		switch fs[0] {
		case "MemTotal:":
			total = v * 1024
		case "MemAvailable:":
			avail = v * 1024
		}
	}
	if total == 0 {
		return 0, 0, 0, false
	}
	return float64(total-avail) * 100 / float64(total), total, avail, true
}

// ---------------------------------------------------------------- Autostart / Meldungen

func autostartFile() string {
	base := os.Getenv("XDG_CONFIG_HOME")
	if base == "" {
		base = filepath.Join(os.Getenv("HOME"), ".config")
	}
	return filepath.Join(base, "autostart", "homelab-deck.desktop")
}

func setAutostart(on bool) error {
	if !on {
		err := os.Remove(autostartFile())
		if os.IsNotExist(err) {
			return nil
		}
		return err
	}
	exe, err := os.Executable()
	if err != nil {
		return err
	}
	os.MkdirAll(filepath.Dir(autostartFile()), 0o755)
	content := "[Desktop Entry]\nType=Application\nName=Homelab Deck\nComment=PC-Deck-Agent für das Homelab-Display\n" +
		"Exec=\"" + exe + "\"\nIcon=input-keyboard\nTerminal=false\nX-GNOME-Autostart-enabled=true\nX-KDE-autostart-after=panel\n"
	return os.WriteFile(autostartFile(), []byte(content), 0o644)
}

func messageBox(title, text string) {
	logf("%s: %s", title, text)
	if have("notify-send") {
		exec.Command("notify-send", "-a", "Homelab Deck", title, text).Start()
	}
}
