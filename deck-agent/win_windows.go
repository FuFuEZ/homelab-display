//go:build windows

package main

import (
	"errors"
	"fmt"
	"os"
	"os/exec"
	"path/filepath"
	"strings"
	"syscall"
	"time"
	"unsafe"
)

var (
	user32   = syscall.NewLazyDLL("user32.dll")
	kernel32 = syscall.NewLazyDLL("kernel32.dll")
	shell32  = syscall.NewLazyDLL("shell32.dll")
	powrprof = syscall.NewLazyDLL("powrprof.dll")

	pKeybdEvent          = user32.NewProc("keybd_event")
	pMapVirtualKey       = user32.NewProc("MapVirtualKeyW")
	pLockWorkStation     = user32.NewProc("LockWorkStation")
	pPostMessage         = user32.NewProc("PostMessageW")
	pGetForegroundWindow = user32.NewProc("GetForegroundWindow")
	pGetWindowThreadPID  = user32.NewProc("GetWindowThreadProcessId")
	pMessageBox          = user32.NewProc("MessageBoxW")

	pGetSystemTimes        = kernel32.NewProc("GetSystemTimes")
	pGlobalMemoryStatusEx  = kernel32.NewProc("GlobalMemoryStatusEx")
	pOpenProcess           = kernel32.NewProc("OpenProcess")
	pCloseHandle           = kernel32.NewProc("CloseHandle")
	pQueryFullProcessImage = kernel32.NewProc("QueryFullProcessImageNameW")
	pCreateToolhelp32      = kernel32.NewProc("CreateToolhelp32Snapshot")
	pProcess32First        = kernel32.NewProc("Process32FirstW")
	pProcess32Next         = kernel32.NewProc("Process32NextW")

	pShellExecute    = shell32.NewProc("ShellExecuteW")
	pSetSuspendState = powrprof.NewProc("SetSuspendState")
)

const (
	keyeventfExtended = 0x0001
	keyeventfKeyup    = 0x0002
)

func u16(s string) *uint16 {
	p, _ := syscall.UTF16PtrFromString(s)
	return p
}

func hiddenCmd(name string, args ...string) *exec.Cmd {
	c := exec.Command(name, args...)
	c.SysProcAttr = &syscall.SysProcAttr{HideWindow: true, CreationFlags: 0x08000000} // CREATE_NO_WINDOW
	return c
}

var vkNames = map[string]uint16{
	"ctrl": 0x11, "strg": 0x11, "control": 0x11, "shift": 0x10, "alt": 0x12, "win": 0x5B, "lwin": 0x5B,
	"enter": 0x0D, "return": 0x0D, "esc": 0x1B, "escape": 0x1B, "tab": 0x09, "space": 0x20, "leer": 0x20,
	"backspace": 0x08, "del": 0x2E, "delete": 0x2E, "entf": 0x2E, "ins": 0x2D, "insert": 0x2D, "einfg": 0x2D,
	"home": 0x24, "pos1": 0x24, "end": 0x23, "ende": 0x23, "pgup": 0x21, "pageup": 0x21, "pgdn": 0x22, "pagedown": 0x22,
	"left": 0x25, "up": 0x26, "right": 0x27, "down": 0x28, "links": 0x25, "hoch": 0x26, "rechts": 0x27, "runter": 0x28,
	"printscreen": 0x2C, "druck": 0x2C, "pause": 0x13, "capslock": 0x14, "numlock": 0x90, "scrolllock": 0x91,
	"playpause": 0xB3, "nexttrack": 0xB0, "prevtrack": 0xB1, "stop": 0xB2, "volmute": 0xAD, "volup": 0xAF, "voldown": 0xAE,
	"num0": 0x60, "num1": 0x61, "num2": 0x62, "num3": 0x63, "num4": 0x64, "num5": 0x65, "num6": 0x66, "num7": 0x67, "num8": 0x68, "num9": 0x69,
	"num*": 0x6A, "num+": 0x6B, "num-": 0x6D, "num.": 0x6E, "num/": 0x6F,
	"+": 0xBB, ",": 0xBC, "-": 0xBD, ".": 0xBE, "#": 0xBF,
}

var extendedVK = map[uint16]bool{0x5B: true, 0x2E: true, 0x2D: true, 0x24: true, 0x23: true, 0x21: true, 0x22: true,
	0x25: true, 0x26: true, 0x27: true, 0x28: true, 0x2C: true, 0x90: true, 0x6F: true,
	0xB3: true, 0xB0: true, 0xB1: true, 0xB2: true, 0xAD: true, 0xAF: true, 0xAE: true}

func parseKey(k string) (uint16, error) {
	k = strings.ToLower(strings.TrimSpace(k))
	if vk, ok := vkNames[k]; ok {
		return vk, nil
	}
	if len(k) == 1 {
		c := k[0]
		if c >= 'a' && c <= 'z' {
			return uint16(c - 'a' + 'A'), nil
		}
		if c >= '0' && c <= '9' {
			return uint16(c), nil
		}
	}
	if len(k) >= 2 && k[0] == 'f' {
		var n int
		if _, err := fmt.Sscanf(k[1:], "%d", &n); err == nil && n >= 1 && n <= 24 {
			return uint16(0x70 + n - 1), nil
		}
	}
	return 0, fmt.Errorf("unbekannte Taste %q", k)
}

func keyEvent(vk uint16, up bool) {
	var fl uintptr
	if extendedVK[vk] {
		fl |= keyeventfExtended
	}
	if up {
		fl |= keyeventfKeyup
	}
	scan, _, _ := pMapVirtualKey.Call(uintptr(vk), 0)
	pKeybdEvent.Call(uintptr(vk), scan&0xff, fl, 0)
}

// sendKeys: "ctrl+shift+m"; mehrere Kombinationen mit Leerzeichen: "ctrl+c ctrl+v"
func sendKeys(spec string) error {
	for _, combo := range strings.Fields(spec) {
		var vks []uint16
		parts := strings.Split(combo, "+")
		// "ctrl++" → Plus-Taste
		if strings.HasSuffix(combo, "++") {
			parts = append(strings.Split(strings.TrimSuffix(combo, "++"), "+"), "+")
		}
		for _, p := range parts {
			if p == "" {
				continue
			}
			vk, err := parseKey(p)
			if err != nil {
				return err
			}
			vks = append(vks, vk)
		}
		for _, vk := range vks {
			keyEvent(vk, false)
			time.Sleep(8 * time.Millisecond)
		}
		for i := len(vks) - 1; i >= 0; i-- {
			keyEvent(vks[i], true)
			time.Sleep(8 * time.Millisecond)
		}
		time.Sleep(30 * time.Millisecond)
	}
	return nil
}

func mediaKey(cmd string) error {
	m := map[string]uint16{"playpause": 0xB3, "play": 0xB3, "pause": 0xB3, "next": 0xB0, "prev": 0xB1, "stop": 0xB2,
		"mute": 0xAD, "volup": 0xAF, "voldown": 0xAE}
	vk, ok := m[cmd]
	if !ok {
		return fmt.Errorf("unbekannter Medienbefehl %q", cmd)
	}
	keyEvent(vk, false)
	keyEvent(vk, true)
	return nil
}

func openTarget(target, args string) error {
	var a *uint16
	if args != "" {
		a = u16(args)
	}
	dir := ""
	if st, err := os.Stat(target); err == nil && !st.IsDir() {
		dir = filepath.Dir(target)
	}
	var d *uint16
	if dir != "" {
		d = u16(dir)
	}
	r, _, _ := pShellExecute.Call(0, uintptr(unsafe.Pointer(u16("open"))), uintptr(unsafe.Pointer(u16(target))),
		uintptr(unsafe.Pointer(a)), uintptr(unsafe.Pointer(d)), 1)
	if r <= 32 {
		return fmt.Errorf("konnte %q nicht öffnen (Code %d)", target, r)
	}
	return nil
}

func systemCmd(cmd string) error {
	switch cmd {
	case "lock":
		r, _, err := pLockWorkStation.Call()
		if r == 0 {
			return err
		}
		return nil
	case "monitoroff":
		// HWND_BROADCAST, WM_SYSCOMMAND, SC_MONITORPOWER, 2 = aus
		pPostMessage.Call(0xFFFF, 0x0112, 0xF170, 2)
		return nil
	case "sleep":
		go func() { time.Sleep(300 * time.Millisecond); pSetSuspendState.Call(0, 0, 0) }()
		return nil
	case "hibernate":
		go func() { time.Sleep(300 * time.Millisecond); pSetSuspendState.Call(1, 0, 0) }()
		return nil
	case "shutdown":
		return hiddenCmd("shutdown", "/s", "/t", "0").Start()
	case "restart":
		return hiddenCmd("shutdown", "/r", "/t", "0").Start()
	case "logoff":
		return hiddenCmd("shutdown", "/l").Start()
	}
	return fmt.Errorf("unbekannter Systembefehl %q", cmd)
}

func runCommand(line string) error {
	return hiddenCmd("cmd", "/c", line).Start()
}

func foregroundProcess() string {
	hwnd, _, _ := pGetForegroundWindow.Call()
	if hwnd == 0 {
		return ""
	}
	var pid uint32
	pGetWindowThreadPID.Call(hwnd, uintptr(unsafe.Pointer(&pid)))
	if pid == 0 {
		return ""
	}
	h, _, _ := pOpenProcess.Call(0x1000, 0, uintptr(pid))
	if h == 0 {
		return ""
	}
	defer pCloseHandle.Call(h)
	buf := make([]uint16, 520)
	n := uint32(len(buf))
	r, _, _ := pQueryFullProcessImage.Call(h, 0, uintptr(unsafe.Pointer(&buf[0])), uintptr(unsafe.Pointer(&n)))
	if r == 0 {
		return ""
	}
	return strings.ToLower(filepath.Base(syscall.UTF16ToString(buf[:n])))
}

type processEntry32 struct {
	Size            uint32
	Usage           uint32
	ProcessID       uint32
	DefaultHeapID   uintptr
	ModuleID        uint32
	Threads         uint32
	ParentProcessID uint32
	PriClassBase    int32
	Flags           uint32
	ExeFile         [260]uint16
}

func runningProcesses() map[string]bool {
	out := map[string]bool{}
	snap, _, _ := pCreateToolhelp32.Call(2, 0)
	if snap == 0 || snap == ^uintptr(0) {
		return out
	}
	defer pCloseHandle.Call(snap)
	var e processEntry32
	e.Size = uint32(unsafe.Sizeof(e))
	r, _, _ := pProcess32First.Call(snap, uintptr(unsafe.Pointer(&e)))
	for r != 0 {
		out[strings.ToLower(syscall.UTF16ToString(e.ExeFile[:]))] = true
		r, _, _ = pProcess32Next.Call(snap, uintptr(unsafe.Pointer(&e)))
	}
	return out
}

func ft2u(lo, hi uint32) uint64 { return uint64(hi)<<32 | uint64(lo) }

func cpuTimes() (idle, total uint64, ok bool) {
	var i, k, u [2]uint32
	r, _, _ := pGetSystemTimes.Call(uintptr(unsafe.Pointer(&i)), uintptr(unsafe.Pointer(&k)), uintptr(unsafe.Pointer(&u)))
	if r == 0 {
		return 0, 0, false
	}
	idle = ft2u(i[0], i[1])
	return idle, ft2u(k[0], k[1]) + ft2u(u[0], u[1]), true // kernel enthält idle
}

type memoryStatusEx struct {
	Length               uint32
	MemoryLoad           uint32
	TotalPhys            uint64
	AvailPhys            uint64
	TotalPageFile        uint64
	AvailPageFile        uint64
	TotalVirtual         uint64
	AvailVirtual         uint64
	AvailExtendedVirtual uint64
}

func memInfo() (usedPct float64, total, avail uint64, ok bool) {
	var m memoryStatusEx
	m.Length = uint32(unsafe.Sizeof(m))
	r, _, _ := pGlobalMemoryStatusEx.Call(uintptr(unsafe.Pointer(&m)))
	if r == 0 {
		return 0, 0, 0, false
	}
	return float64(m.TotalPhys-m.AvailPhys) * 100 / float64(m.TotalPhys), m.TotalPhys, m.AvailPhys, true
}

func setAutostart(on bool) error {
	exe, err := os.Executable()
	if err != nil {
		return err
	}
	key := `HKCU\Software\Microsoft\Windows\CurrentVersion\Run`
	if on {
		return hiddenCmd("reg", "add", key, "/v", "HomelabDeck", "/t", "REG_SZ", "/d", `"`+exe+`"`, "/f").Run()
	}
	err = hiddenCmd("reg", "delete", key, "/v", "HomelabDeck", "/f").Run()
	var ee *exec.ExitError
	if errors.As(err, &ee) {
		return nil // war nicht eingetragen
	}
	return err
}

func messageBox(title, text string) {
	pMessageBox.Call(0, uintptr(unsafe.Pointer(u16(text))), uintptr(unsafe.Pointer(u16(title))), 0x40)
}

func openBrowser(url string) { openTarget(url, "") }

func newAudioBackend() audioBackend { return newSonarClient() }

func foregroundSupported() bool { return true }
