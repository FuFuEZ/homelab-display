package main

import (
	"strconv"
	"strings"
	"sync"
	"time"
)

type Stats struct {
	CPU      float64 `json:"cpu"`
	RAM      float64 `json:"ram"`
	RAMTotal float64 `json:"ramTotalGB"`
	RAMUsed  float64 `json:"ramUsedGB"`
	HasGPU   bool    `json:"hasGpu"`
	GPU      float64 `json:"gpu"`
	GPUTemp  float64 `json:"gpuTemp"`
	VRAMUsed float64 `json:"vramUsedGB"`
	VRAMTot  float64 `json:"vramTotalGB"`
	GPUName  string  `json:"gpuName,omitempty"`
}

var (
	statsMu sync.Mutex
	stats   Stats
)

func getStats() Stats { statsMu.Lock(); defer statsMu.Unlock(); return stats }

func statsLoop() {
	var lastIdle, lastTotal uint64
	nextGPU := time.Time{}
	for {
		s := getStats()
		if idle, total, ok := cpuTimes(); ok {
			if lastTotal != 0 && total > lastTotal {
				di, dt := float64(idle-lastIdle), float64(total-lastTotal)
				s.CPU = 100 * (1 - di/dt)
				if s.CPU < 0 {
					s.CPU = 0
				}
			}
			lastIdle, lastTotal = idle, total
		}
		if p, t, a, ok := memInfo(); ok {
			s.RAM = p
			s.RAMTotal = float64(t) / (1 << 30)
			s.RAMUsed = float64(t-a) / (1 << 30)
		}
		if time.Now().After(nextGPU) {
			if g, ok := queryGPU(); ok {
				s.HasGPU, s.GPU, s.GPUTemp, s.VRAMUsed, s.VRAMTot, s.GPUName = true, g.GPU, g.GPUTemp, g.VRAMUsed, g.VRAMTot, g.GPUName
				nextGPU = time.Now().Add(1500 * time.Millisecond)
			} else {
				s.HasGPU = false
				nextGPU = time.Now().Add(60 * time.Second) // kein nvidia-smi → selten neu versuchen
			}
		}
		statsMu.Lock()
		stats = s
		statsMu.Unlock()
		time.Sleep(time.Second)
	}
}

func queryGPU() (Stats, bool) {
	c := hiddenCmd("nvidia-smi", "--query-gpu=utilization.gpu,temperature.gpu,memory.used,memory.total,name", "--format=csv,noheader,nounits")
	done := make(chan struct{})
	var out []byte
	var err error
	go func() { out, err = c.Output(); close(done) }()
	select {
	case <-done:
	case <-time.After(4 * time.Second):
		if c.Process != nil {
			c.Process.Kill()
		}
		return Stats{}, false
	}
	if err != nil {
		return Stats{}, false
	}
	line := strings.SplitN(strings.TrimSpace(string(out)), "\n", 2)[0]
	f := strings.Split(line, ",")
	if len(f) < 4 {
		return Stats{}, false
	}
	num := func(s string) float64 { v, _ := strconv.ParseFloat(strings.TrimSpace(s), 64); return v }
	g := Stats{GPU: num(f[0]), GPUTemp: num(f[1]), VRAMUsed: num(f[2]) / 1024, VRAMTot: num(f[3]) / 1024}
	if len(f) > 4 {
		g.GPUName = strings.TrimSpace(f[4])
	}
	return g, true
}
