//go:build linux

package main

// Audio unter Linux: PipeWire (pipewire-pulse) über pactl.
// Die Kanäle entsprechen den virtuellen Ausgängen von novapro (github.com/FuFuEZ/nova-pro-linux):
//   game → NovaGame, chatRender → NovaChat, media → NovaMedia, aux → NovaAux
//   master → Ausgang des Headsets (sonst Standardausgang), chatCapture → Mikrofon des Headsets (sonst Standardeingang)

import (
	"encoding/json"
	"errors"
	"fmt"
	"math"
	"os/exec"
	"strconv"
	"strings"
	"sync"
	"time"
)

const headsetHint = "steelseries_arctis_nova_pro"

var pwSinkFor = map[string]string{"game": "NovaGame", "chatRender": "NovaChat", "media": "NovaMedia", "aux": "NovaAux"}

type pwDev struct {
	Name        string `json:"name"`
	Description string `json:"description"`
	Mute        bool   `json:"mute"`
	Volume      map[string]struct {
		ValuePercent string `json:"value_percent"`
	} `json:"volume"`
	MonitorOf string `json:"monitor_source"`
}

func (d pwDev) percent() float64 {
	var sum float64
	n := 0
	for _, c := range d.Volume {
		v, err := strconv.ParseFloat(strings.TrimSuffix(strings.TrimSpace(c.ValuePercent), "%"), 64)
		if err == nil {
			sum += v
			n++
		}
	}
	if n == 0 {
		return 0
	}
	return sum / float64(n)
}

type pipewireClient struct {
	mu    sync.Mutex
	state SonarState
	// aufgelöste Gerätenamen je Kanal (sink oder source)
	target map[string]string
}

func newAudioBackend() audioBackend { return &pipewireClient{target: map[string]string{}} }

func pactl(args ...string) ([]byte, error) {
	c := exec.Command("pactl", args...)
	done := make(chan struct{})
	var out []byte
	var err error
	go func() { out, err = c.Output(); close(done) }()
	select {
	case <-done:
	case <-time.After(3 * time.Second):
		if c.Process != nil {
			c.Process.Kill()
		}
		return nil, errors.New("pactl antwortet nicht")
	}
	if err != nil {
		var ee *exec.ExitError
		if errors.As(err, &ee) {
			return nil, fmt.Errorf("pactl %s: %s", args[0], strings.TrimSpace(string(ee.Stderr)))
		}
		if errors.Is(err, exec.ErrNotFound) {
			return nil, errors.New("pactl fehlt (Paket libpulse bzw. pipewire-pulse)")
		}
		return nil, err
	}
	return out, nil
}

func pwList(kind string) ([]pwDev, error) {
	b, err := pactl("-f", "json", "list", kind)
	if err != nil {
		return nil, err
	}
	var l []pwDev
	if err := json.Unmarshal(b, &l); err != nil {
		return nil, fmt.Errorf("pactl-Ausgabe unlesbar (pactl ab Version 16 nötig)")
	}
	return l, nil
}

func pwDefault(kind string) string {
	b, err := pactl("get-default-" + kind)
	if err != nil {
		return ""
	}
	return strings.TrimSpace(string(b))
}

func (p *pipewireClient) poll() {
	st := SonarState{Volume: map[string]float64{}, Muted: map[string]bool{}, Mode: "pipewire", Backend: "pipewire"}
	target := map[string]string{}
	sinks, err := pwList("sinks")
	var sources []pwDev
	if err == nil {
		sources, err = pwList("sources")
	}
	if err != nil {
		st.Error = err.Error()
	} else {
		st.OK = true
		byName := map[string]pwDev{}
		for _, s := range sinks {
			byName[s.Name] = s
		}
		// Headset-Ausgang (bei novapro laufen die Kanäle per Loopback darauf)
		master := ""
		for _, s := range sinks {
			if strings.Contains(strings.ToLower(s.Name), headsetHint) {
				master = s.Name
				break
			}
		}
		if master == "" {
			master = pwDefault("sink")
		}
		if d, ok := byName[master]; ok {
			target["master"] = master
			st.Volume["master"], st.Muted["master"] = d.percent()/100, d.Mute
		} else {
			st.Missing = append(st.Missing, "master")
		}
		for ch, name := range pwSinkFor {
			if d, ok := byName[name]; ok {
				target[ch] = name
				st.Volume[ch], st.Muted[ch] = d.percent()/100, d.Mute
			} else {
				st.Missing = append(st.Missing, ch)
			}
		}
		// Mikrofon
		mic := ""
		for _, s := range sources {
			n := strings.ToLower(s.Name)
			if strings.Contains(n, headsetHint) && !strings.HasSuffix(n, ".monitor") && s.MonitorOf == "" {
				mic = s.Name
				break
			}
		}
		if mic == "" {
			mic = pwDefault("source")
		}
		found := false
		for _, s := range sources {
			if s.Name == mic {
				target["chatCapture"] = "@source:" + mic
				st.Volume["chatCapture"], st.Muted["chatCapture"] = s.percent()/100, s.Mute
				found = true
			}
		}
		if !found {
			st.Missing = append(st.Missing, "chatCapture")
		}
		// ChatMix aus den Lautstärken von Spiel und Chat ableiten
		if g, ok := st.Volume["game"]; ok {
			if c, ok2 := st.Volume["chatRender"]; ok2 {
				st.HasMix = true
				switch {
				case c < 0.999 && g >= 0.999:
					st.ChatMix = -(1 - c)
				case g < 0.999 && c >= 0.999:
					st.ChatMix = 1 - g
				}
			}
		}
		raw, _ := json.Marshal(map[string]any{"ziele": target, "ausgaenge": names(sinks), "eingaenge": names(sources)})
		st.Raw = raw
	}
	p.mu.Lock()
	p.state = st
	p.target = target
	p.mu.Unlock()
}

func names(l []pwDev) []string {
	var out []string
	for _, d := range l {
		out = append(out, d.Name)
	}
	return out
}

func (p *pipewireClient) get() SonarState {
	p.mu.Lock()
	defer p.mu.Unlock()
	return p.state
}

func (p *pipewireClient) dev(ch string) (kind, name string, err error) {
	if !validChannel(ch) {
		return "", "", fmt.Errorf("unbekannter Kanal %q", ch)
	}
	p.mu.Lock()
	t := p.target[ch]
	p.mu.Unlock()
	if t == "" {
		if _, ok := pwSinkFor[ch]; ok {
			return "", "", fmt.Errorf("Kanal %s fehlt – läuft novapro (Mixer an)?", ch)
		}
		return "", "", fmt.Errorf("Gerät für %s nicht gefunden", ch)
	}
	if strings.HasPrefix(t, "@source:") {
		return "source", strings.TrimPrefix(t, "@source:"), nil
	}
	return "sink", t, nil
}

func (p *pipewireClient) SetVolume(ch string, v float64) error {
	kind, name, err := p.dev(ch)
	if err != nil {
		return err
	}
	v = math.Max(0, math.Min(1, v))
	_, err = pactl("set-"+kind+"-volume", name, fmt.Sprintf("%d%%", int(math.Round(v*100))))
	if err == nil {
		p.mu.Lock()
		if p.state.Volume != nil {
			p.state.Volume[ch] = v
		}
		p.mu.Unlock()
	}
	return err
}

func (p *pipewireClient) SetMute(ch string, m bool) error {
	kind, name, err := p.dev(ch)
	if err != nil {
		return err
	}
	val := "0"
	if m {
		val = "1"
	}
	_, err = pactl("set-"+kind+"-mute", name, val)
	if err == nil {
		p.mu.Lock()
		if p.state.Muted != nil {
			p.state.Muted[ch] = m
		}
		p.mu.Unlock()
	}
	return err
}

func (p *pipewireClient) ToggleMute(ch string) error { return p.SetMute(ch, !p.get().Muted[ch]) }

// ChatMix: -1 = nur Spiel (Chat leise), +1 = nur Chat (Spiel leise), 0 = beide voll
func (p *pipewireClient) SetChatMix(b float64) error {
	b = math.Max(-1, math.Min(1, b))
	game, chat := 1.0, 1.0
	if b > 0 {
		game = 1 - b
	} else if b < 0 {
		chat = 1 + b
	}
	if err := p.SetVolume("game", game); err != nil {
		return err
	}
	if err := p.SetVolume("chatRender", chat); err != nil {
		return err
	}
	p.mu.Lock()
	p.state.ChatMix = b
	p.mu.Unlock()
	return nil
}
