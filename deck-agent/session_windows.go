//go:build windows

package main

// Unsichtbares Fenster, damit Windows beim Herunterfahren/Neustarten/Abmelden eine Antwort bekommt.
// Ohne Fenster und Nachrichtenschleife listet Windows die App als „verhindert das Herunterfahren“.

import (
	"runtime"
	"syscall"
	"unsafe"
)

var (
	pRegisterClassEx  = user32.NewProc("RegisterClassExW")
	pCreateWindowEx   = user32.NewProc("CreateWindowExW")
	pDefWindowProc    = user32.NewProc("DefWindowProcW")
	pGetMessage       = user32.NewProc("GetMessageW")
	pTranslateMessage = user32.NewProc("TranslateMessage")
	pDispatchMessage  = user32.NewProc("DispatchMessageW")
	pGetModuleHandle  = kernel32.NewProc("GetModuleHandleW")
	pSetProcShutdown  = kernel32.NewProc("SetProcessShutdownParameters")
)

type wndClassEx struct {
	Size       uint32
	Style      uint32
	WndProc    uintptr
	ClsExtra   int32
	WndExtra   int32
	Instance   uintptr
	Icon       uintptr
	Cursor     uintptr
	Background uintptr
	MenuName   *uint16
	ClassName  *uint16
	IconSm     uintptr
}

type winMsg struct {
	Hwnd    uintptr
	Message uint32
	WParam  uintptr
	LParam  uintptr
	Time    uint32
	Pt      [2]int32
	Private uint32
}

const (
	wmClose           = 0x0010
	wmQueryEndSession = 0x0011
	wmEndSession      = 0x0016
)

func sessionWindow() {
	runtime.LockOSThread()
	// früh beenden lassen (vor normalen Apps)
	pSetProcShutdown.Call(0x3FF, 0)
	inst, _, _ := pGetModuleHandle.Call(0)
	cls := u16("HomelabDeckSession")
	proc := syscall.NewCallback(func(hwnd, msg, wp, lp uintptr) uintptr {
		switch msg {
		case wmQueryEndSession:
			return 1 // Herunterfahren erlauben
		case wmEndSession:
			if wp != 0 {
				shutdownCleanly("Windows fährt herunter")
			}
			return 0
		case wmClose:
			return 0 // Fenster bleibt (unsichtbar)
		}
		r, _, _ := pDefWindowProc.Call(hwnd, msg, wp, lp)
		return r
	})
	wc := wndClassEx{WndProc: proc, Instance: inst, ClassName: cls}
	wc.Size = uint32(unsafe.Sizeof(wc))
	if r, _, err := pRegisterClassEx.Call(uintptr(unsafe.Pointer(&wc))); r == 0 {
		logf("Sitzungsfenster: %v", err)
		return
	}
	// normales (unsichtbares) Hauptfenster – kein Message-Only-Fenster, die bekommen kein WM_QUERYENDSESSION
	h, _, err := pCreateWindowEx.Call(0, uintptr(unsafe.Pointer(cls)), uintptr(unsafe.Pointer(u16("Homelab Deck"))), 0,
		0, 0, 0, 0, 0, 0, inst, 0)
	if h == 0 {
		logf("Sitzungsfenster: %v", err)
		return
	}
	var m winMsg
	for {
		r, _, _ := pGetMessage.Call(uintptr(unsafe.Pointer(&m)), 0, 0, 0)
		if int32(r) <= 0 {
			return
		}
		pTranslateMessage.Call(uintptr(unsafe.Pointer(&m)))
		pDispatchMessage.Call(uintptr(unsafe.Pointer(&m)))
	}
}
