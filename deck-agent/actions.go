package main

import (
	"fmt"
	"io"
	"net/http"
	"os"
	"regexp"
	"strconv"
	"strings"
	"time"
)

var envRe = regexp.MustCompile(`%([A-Za-z_][A-Za-z0-9_()]*)%`)

func expandEnv(s string) string {
	return envRe.ReplaceAllStringFunc(s, func(m string) string {
		if v, ok := os.LookupEnv(m[1 : len(m)-1]); ok {
			return v
		}
		return m
	})
}

func runAction(a *Action) error { return runActionDepth(a, 0) }

func runActionDepth(a *Action, depth int) error {
	if a == nil || a.Type == "" || a.Type == "none" {
		return nil
	}
	if depth > 8 {
		return fmt.Errorf("Makro zu tief verschachtelt")
	}
	switch a.Type {
	case "launch":
		return openTarget(expandEnv(a.Target), expandEnv(a.Args))
	case "url":
		return openTarget(expandEnv(a.Target), "")
	case "keys":
		return sendKeys(a.Keys)
	case "media":
		return mediaKey(a.Cmd)
	case "system":
		return systemCmd(a.Cmd)
	case "run":
		return runCommand(expandEnv(a.Target))
	case "page":
		return deck.showPage(a.Page, true)
	case "sonar":
		return sonarAction(a)
	case "http":
		m := strings.ToUpper(a.Method)
		if m == "" {
			m = "GET"
		}
		var body io.Reader
		if a.Body != "" {
			body = strings.NewReader(a.Body)
		}
		req, err := http.NewRequest(m, expandEnv(a.Target), body)
		if err != nil {
			return err
		}
		if a.Body != "" && strings.HasPrefix(strings.TrimSpace(a.Body), "{") {
			req.Header.Set("Content-Type", "application/json")
		}
		resp, err := (&http.Client{Timeout: 8 * time.Second}).Do(req)
		if err != nil {
			return err
		}
		resp.Body.Close()
		if resp.StatusCode >= 300 {
			return fmt.Errorf("HTTP %d", resp.StatusCode)
		}
		return nil
	case "wait":
		ms := a.Ms
		if ms > 30000 {
			ms = 30000
		}
		time.Sleep(time.Duration(ms) * time.Millisecond)
		return nil
	case "seq":
		for i := range a.Steps {
			if err := runActionDepth(&a.Steps[i], depth+1); err != nil {
				return fmt.Errorf("Schritt %d: %v", i+1, err)
			}
		}
		return nil
	}
	return fmt.Errorf("unbekannte Aktion %q", a.Type)
}

func sonarAction(a *Action) error {
	ch := a.Ch
	if ch == "" {
		ch = "master"
	}
	st := sonar.get()
	switch a.Cmd {
	case "mute-toggle", "mute":
		return sonar.ToggleMute(ch)
	case "mute-on":
		return sonar.SetMute(ch, true)
	case "mute-off":
		return sonar.SetMute(ch, false)
	case "volup", "voldown":
		step := 0.05
		if a.Cmd == "voldown" {
			step = -step
		}
		return sonar.SetVolume(ch, st.Volume[ch]+step)
	case "set":
		v, err := strconv.ParseFloat(strings.TrimSpace(a.Args), 64)
		if err != nil {
			return fmt.Errorf("Wert für Lautstärke fehlt")
		}
		return sonar.SetVolume(ch, v/100)
	case "chatmix":
		v, err := strconv.ParseFloat(strings.TrimSpace(a.Args), 64)
		if err != nil {
			return fmt.Errorf("Wert für ChatMix fehlt")
		}
		return sonar.SetChatMix(v / 100)
	}
	return fmt.Errorf("unbekannter Sonar-Befehl %q", a.Cmd)
}
