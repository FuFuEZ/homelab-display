//go:build !windows && !linux

package main

import (
	"fmt"
	"os/exec"
)

// Stubs für Tests unter Linux – tun nichts außer protokollieren.

func hiddenCmd(name string, args ...string) *exec.Cmd { return exec.Command(name, args...) }
func sendKeys(spec string) error                      { logf("[stub] Tasten %s", spec); return nil }
func mediaKey(cmd string) error                       { logf("[stub] Medien %s", cmd); return nil }
func openTarget(t, a string) error                    { logf("[stub] öffnen %s %s", t, a); return nil }
func systemCmd(cmd string) error {
	switch cmd {
	case "lock", "monitoroff", "sleep", "hibernate", "shutdown", "restart", "logoff":
		logf("[stub] System %s", cmd)
		return nil
	}
	return fmt.Errorf("unbekannter Systembefehl %q", cmd)
}
func runCommand(line string) error             { logf("[stub] run %s", line); return nil }
func foregroundProcess() string                { return stubForeground }
func runningProcesses() map[string]bool        { return map[string]bool{stubForeground: stubForeground != ""} }
func cpuTimes() (uint64, uint64, bool)         { return 0, 0, false }
func memInfo() (float64, uint64, uint64, bool) { return 0, 0, 0, false }
func setAutostart(on bool) error               { logf("[stub] Autostart %v", on); return nil }
func messageBox(title, text string)            { logf("[box] %s: %s", title, text) }
func openBrowser(url string)                   { logf("[stub] Browser %s", url) }

var stubForeground = ""

func foregroundSupported() bool { return false }
