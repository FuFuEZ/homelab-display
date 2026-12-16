package main

// SteelSeries Sonar (GG) – inoffizielle lokale REST-API:
//  coreProps.json → ggEncryptedAddress → GET https://<addr>/subApps → sonar.metadata.webServerAddress
//  GET  <web>/volumeSettings/classic             → Lautstärken + Stumm je Kanal
//  PUT  <web>/volumeSettings/classic/<ch>/Volume/<0..1>
//  PUT  <web>/volumeSettings/classic/<ch>/Mute/<true|false>
//  GET  <web>/chatMix ; PUT <web>/chatMix?balance=<-1..1>
//  GET  <web>/mode    → "classic" | "stream"

import (
	"crypto/tls"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"net/http"
	"os"
	"path/filepath"
	"strconv"
	"strings"
	"sync"
	"time"
)

var SonarChannels = []string{"master", "game", "chatRender", "media", "aux", "chatCapture"}

type SonarState struct {
	OK      bool               `json:"ok"`
	Error   string             `json:"error,omitempty"`
	Mode    string             `json:"mode"`   // classic | stream
	Volume  map[string]float64 `json:"volume"` // 0..1
	Muted   map[string]bool    `json:"muted"`
	ChatMix float64            `json:"chatMix"` // -1..1 (−1 = nur Spiel)
	HasMix  bool               `json:"hasChatMix"`
	Raw     json.RawMessage    `json:"raw,omitempty"`
	Missing []string           `json:"missing,omitempty"` // Kanäle, die es gerade nicht gibt
	Backend string             `json:"backend"`           // sonar | pipewire
}

type sonarClient struct {
	mu      sync.Mutex
	base    string // webServerAddress, z. B. http://127.0.0.1:12268
	state   SonarState
	http    *http.Client
	lastErr time.Time
}

// audioBackend: Windows = SteelSeries Sonar (GG), Linux = PipeWire mit den novapro-Kanälen.
type audioBackend interface {
	poll()
	get() SonarState
	SetVolume(ch string, v float64) error
	SetMute(ch string, m bool) error
	ToggleMute(ch string) error
	SetChatMix(b float64) error
}

var sonar audioBackend = newAudioBackend()

func newSonarClient() *sonarClient {
	return &sonarClient{http: &http.Client{Timeout: 3 * time.Second,
		Transport: &http.Transport{TLSClientConfig: &tls.Config{InsecureSkipVerify: true}, Proxy: nil}}}
}

func corePropsPaths() []string {
	pd := os.Getenv("ProgramData")
	if pd == "" {
		pd = `C:\ProgramData`
	}
	return []string{
		filepath.Join(pd, "SteelSeries", "SteelSeries Engine 3", "coreProps.json"),
		filepath.Join(pd, "SteelSeries", "GG", "coreProps.json"),
	}
}

func (s *sonarClient) discover() (string, error) {
	var addr string
	for _, p := range corePropsPaths() {
		b, err := os.ReadFile(p)
		if err != nil {
			continue
		}
		var m map[string]any
		if json.Unmarshal(b, &m) == nil {
			if a, ok := m["ggEncryptedAddress"].(string); ok && a != "" {
				addr = a
				break
			}
		}
	}
	if addr == "" {
		return "", errors.New("SteelSeries GG nicht gefunden (coreProps.json fehlt)")
	}
	resp, err := s.http.Get("https://" + addr + "/subApps")
	if err != nil {
		return "", fmt.Errorf("SteelSeries GG antwortet nicht: %v", err)
	}
	defer resp.Body.Close()
	var sa struct {
		SubApps map[string]struct {
			IsEnabled bool `json:"isEnabled"`
			IsReady   bool `json:"isReady"`
			IsRunning bool `json:"isRunning"`
			Metadata  struct {
				WebServerAddress string `json:"webServerAddress"`
			} `json:"metadata"`
		} `json:"subApps"`
	}
	if err := json.NewDecoder(resp.Body).Decode(&sa); err != nil {
		return "", fmt.Errorf("subApps unlesbar: %v", err)
	}
	so, ok := sa.SubApps["sonar"]
	if !ok || !so.IsEnabled {
		return "", errors.New("Sonar ist in GG nicht aktiviert")
	}
	if !so.IsRunning || !so.IsReady || so.Metadata.WebServerAddress == "" || so.Metadata.WebServerAddress == "null" {
		return "", errors.New("Sonar startet noch")
	}
	return strings.TrimRight(so.Metadata.WebServerAddress, "/"), nil
}

func (s *sonarClient) baseURL() (string, error) {
	s.mu.Lock()
	b := s.base
	s.mu.Unlock()
	if b != "" {
		return b, nil
	}
	b, err := s.discover()
	if err != nil {
		return "", err
	}
	s.mu.Lock()
	s.base = b
	s.mu.Unlock()
	return b, nil
}

func (s *sonarClient) do(method, path string) ([]byte, error) {
	b, err := s.baseURL()
	if err != nil {
		return nil, err
	}
	req, _ := http.NewRequest(method, b+path, nil)
	if method == "PUT" {
		req.ContentLength = 0
	}
	resp, err := s.http.Do(req)
	if err != nil {
		s.mu.Lock()
		s.base = "" // Port ändert sich bei jedem GG-Neustart → neu suchen
		s.mu.Unlock()
		return nil, err
	}
	defer resp.Body.Close()
	body, _ := io.ReadAll(io.LimitReader(resp.Body, 1<<20))
	if resp.StatusCode >= 300 {
		return body, fmt.Errorf("Sonar %s %s: HTTP %d", method, path, resp.StatusCode)
	}
	return body, nil
}

// findVolMute sucht in einem beliebig verschachtelten JSON das erste Objekt mit "volume"/"muted".
func findVolMute(v any) (float64, bool, bool) {
	return findVolMuteIn(v, []string{"classic", "monitoring"})
}

// findVolMuteIn sucht "volume"/"muted" (bzw. "isMuted"), auch verschachtelt unter den angegebenen Schlüsseln.
func findVolMuteIn(v any, keys []string) (float64, bool, bool) {
	switch t := v.(type) {
	case map[string]any:
		if vol, ok := t["volume"].(float64); ok {
			m, ok2 := t["muted"].(bool)
			if !ok2 {
				m, _ = t["isMuted"].(bool)
			}
			return vol, m, true
		}
		for _, k := range keys {
			if c, ok := t[k]; ok {
				if a, b, ok := findVolMuteIn(c, keys); ok {
					return a, b, true
				}
			}
		}
	}
	return 0, false, false
}

func parseVolumeSettings(raw []byte) (map[string]float64, map[string]bool, error) {
	return parseVolumeSettingsMode(raw, "classic")
}

func parseVolumeSettingsMode(raw []byte, mode string) (map[string]float64, map[string]bool, error) {
	keys := []string{"classic", "monitoring"}
	if mode == "stream" {
		keys = []string{"stream", "streamer", "monitoring"}
	}
	var m map[string]any
	if err := json.Unmarshal(raw, &m); err != nil {
		return nil, nil, err
	}
	vol := map[string]float64{}
	mut := map[string]bool{}
	if ms, ok := m["masters"]; ok {
		if a, b, ok := findVolMuteIn(ms, keys); ok {
			vol["master"], mut["master"] = a, b
		}
	}
	devs, _ := m["devices"].(map[string]any)
	for _, ch := range SonarChannels[1:] {
		if d, ok := devs[ch]; ok {
			if a, b, ok := findVolMuteIn(d, keys); ok {
				vol[ch], mut[ch] = a, b
			}
		}
	}
	if len(vol) == 0 {
		return nil, nil, errors.New("Format der Lautstärke-Daten unbekannt")
	}
	return vol, mut, nil
}

func (s *sonarClient) poll() {
	st := SonarState{Volume: map[string]float64{}, Muted: map[string]bool{}, Mode: "classic", Backend: "sonar"}
	if b, e := s.do("GET", "/mode"); e == nil {
		if m := strings.Trim(strings.TrimSpace(string(b)), `"`); m != "" {
			st.Mode = m
		}
	}
	path := "/volumeSettings/classic"
	if st.Mode == "stream" {
		path = "/volumeSettings/streamer"
	}
	raw, err := s.do("GET", path)
	if err == nil {
		st.Raw = raw
		st.Volume, st.Muted, err = parseVolumeSettingsMode(raw, st.Mode)
	}
	if err != nil {
		st.Error = err.Error()
	} else {
		st.OK = true
		if b, e := s.do("GET", "/chatMix"); e == nil {
			var cm map[string]any
			if json.Unmarshal(b, &cm) == nil {
				if v, ok := cm["balance"].(float64); ok {
					st.ChatMix, st.HasMix = v, true
				}
			}
		}
	}
	s.mu.Lock()
	s.state = st
	s.mu.Unlock()
}

// putFirst probiert mehrere Schreibweisen der Sonar-API (unterscheiden sich je nach GG-Version/Modus).
func (s *sonarClient) putFirst(paths ...string) error {
	var err error
	for _, p := range paths {
		if _, err = s.do("PUT", p); err == nil {
			return nil
		}
		if !strings.Contains(err.Error(), "HTTP 4") {
			return err // Verbindungsfehler: nicht weiter probieren
		}
	}
	return err
}

func (s *sonarClient) get() SonarState {
	s.mu.Lock()
	defer s.mu.Unlock()
	return s.state
}

func validChannel(ch string) bool {
	for _, c := range SonarChannels {
		if c == ch {
			return true
		}
	}
	return false
}

func (s *sonarClient) SetVolume(ch string, v float64) error {
	if !validChannel(ch) {
		return fmt.Errorf("unbekannter Sonar-Kanal %q", ch)
	}
	if v < 0 {
		v = 0
	}
	if v > 1 {
		v = 1
	}
	val := strconv.FormatFloat(v, 'f', 2, 64)
	var err error
	if s.get().Mode == "stream" {
		err = s.putFirst("/volumeSettings/streamer/monitoring/"+ch+"/volume/"+val, "/volumeSettings/streamer/monitoring/"+ch+"/Volume/"+val)
	} else {
		err = s.putFirst("/volumeSettings/classic/"+ch+"/Volume/"+val, "/volumeSettings/classic/"+ch+"/volume/"+val)
	}
	if err == nil {
		s.mu.Lock()
		if s.state.Volume != nil {
			s.state.Volume[ch] = v
		}
		s.mu.Unlock()
	}
	return err
}

func (s *sonarClient) SetMute(ch string, m bool) error {
	if !validChannel(ch) {
		return fmt.Errorf("unbekannter Sonar-Kanal %q", ch)
	}
	b := strconv.FormatBool(m)
	var err error
	if s.get().Mode == "stream" {
		err = s.putFirst("/volumeSettings/streamer/monitoring/"+ch+"/isMuted/"+b, "/volumeSettings/streamer/monitoring/"+ch+"/Mute/"+b)
	} else {
		err = s.putFirst("/volumeSettings/classic/"+ch+"/Mute/"+b, "/volumeSettings/classic/"+ch+"/isMuted/"+b, "/volumeSettings/classic/"+ch+"/mute/"+b)
	}
	if err == nil {
		go func() { time.Sleep(300 * time.Millisecond); s.poll() }() // echten Zustand gleich nachlesen
	}
	if err == nil {
		s.mu.Lock()
		if s.state.Muted != nil {
			s.state.Muted[ch] = m
		}
		s.mu.Unlock()
	}
	return err
}

func (s *sonarClient) ToggleMute(ch string) error {
	return s.SetMute(ch, !s.get().Muted[ch])
}

func (s *sonarClient) SetChatMix(b float64) error {
	if b < -1 {
		b = -1
	}
	if b > 1 {
		b = 1
	}
	_, err := s.do("PUT", "/chatMix?balance="+strconv.FormatFloat(b, 'f', 2, 64))
	if err == nil {
		s.mu.Lock()
		s.state.ChatMix = b
		s.mu.Unlock()
	}
	return err
}
