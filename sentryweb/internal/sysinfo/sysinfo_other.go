//go:build !windows

package sysinfo

import (
	"os"
	"runtime"
	"strconv"
	"strings"
)

func collectPlatformMetrics(m *HostMetrics) {
	m.CPUCores = runtime.NumCPU()
	m.CPUTempC = readCPUTemp()
	m.LoadAvg = readLoadAvg()
	m.SysMemTotalMB, m.SysMemUsedMB = readLinuxMem()

	// Detect Raspberry Pi vs PC Linux
	model := ""
	if raw, err := os.ReadFile("/proc/device-tree/model"); err == nil {
		model = strings.TrimSpace(strings.TrimRight(string(raw), "\x00"))
	}
	if strings.Contains(strings.ToLower(model), "raspberry pi") || runtime.GOARCH == "arm" || runtime.GOARCH == "arm64" {
		m.PlatformType = "pi"
		if model != "" {
			// Shorten "Raspberry Pi 3 Model B Rev 1.2" -> "Raspberry Pi 3"
			if strings.Contains(model, "Raspberry Pi 3") {
				m.PlatformLabel = "Raspberry Pi 3"
			} else {
				m.PlatformLabel = model
			}
			m.CPUModel = model
		} else {
			m.PlatformLabel = "Raspberry Pi"
		}
	} else {
		m.PlatformType = "pc"
		m.PlatformLabel = "PC Linux"
		m.CPUModel = readLinuxCPUName()
	}
}

func readLinuxCPUName() string {
	raw, err := os.ReadFile("/proc/cpuinfo")
	if err != nil {
		return ""
	}
	for _, line := range strings.Split(string(raw), "\n") {
		if strings.HasPrefix(line, "model name") {
			parts := strings.SplitN(line, ":", 2)
			if len(parts) == 2 {
				return strings.TrimSpace(parts[1])
			}
		}
	}
	return ""
}

func readCPUTemp() *float64 {
	raw, err := os.ReadFile("/sys/class/thermal/thermal_zone0/temp")
	if err != nil {
		return nil
	}
	v, err := strconv.ParseFloat(strings.TrimSpace(string(raw)), 64)
	if err != nil {
		return nil
	}
	if v > 1000 {
		v = v / 1000.0
	}
	return &v
}

func readLoadAvg() string {
	raw, err := os.ReadFile("/proc/loadavg")
	if err != nil {
		return ""
	}
	parts := strings.Fields(string(raw))
	if len(parts) >= 3 {
		return parts[0] + " / " + parts[1] + " / " + parts[2]
	}
	return ""
}

func readLinuxMem() (totalMB, usedMB float64) {
	raw, err := os.ReadFile("/proc/meminfo")
	if err != nil {
		return 0, 0
	}
	var totalKB, availKB float64
	for _, line := range strings.Split(string(raw), "\n") {
		fields := strings.Fields(line)
		if len(fields) < 2 {
			continue
		}
		val, err := strconv.ParseFloat(fields[1], 64)
		if err != nil {
			continue
		}
		switch fields[0] {
		case "MemTotal:":
			totalKB = val
		case "MemAvailable:":
			availKB = val
		}
	}
	if totalKB > 0 {
		totalMB = totalKB / 1024.0
		usedMB = (totalKB - availKB) / 1024.0
		if usedMB < 0 {
			usedMB = 0
		}
	}
	return totalMB, usedMB
}
