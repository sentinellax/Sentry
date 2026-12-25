package sysinfo

import (
	"net"
	"os"
	"path/filepath"
	"runtime"
	"time"
)

var StartedAt = time.Now()

type HostMetrics struct {
	PlatformType  string   `json:"platform_type"`  // "pc" | "pi"
	PlatformLabel string   `json:"platform_label"` // "PC Windows" | "PC Linux" | "Raspberry Pi 3"
	CPUModel      string   `json:"cpu_model"`
	CPUCores      int      `json:"cpu_cores"`
	CPUUsagePct   *float64 `json:"cpu_usage_pct"` // Real CPU % on Windows
	CPUTempC      *float64 `json:"cpu_temp_c"`    // Real CPU °C on Linux/Pi
	LoadAvg       string   `json:"load_avg"`      // "0.24 / 0.19 / 0.15" on Linux
	SysMemTotalMB float64  `json:"sys_mem_total_mb"`
	SysMemUsedMB  float64  `json:"sys_mem_used_mb"`
	UptimeSec     int64    `json:"uptime_sec"`
	DBSizeMB      float64  `json:"db_size_mb"`
	LanIPs        []string `json:"lan_ips"`
	IsLinux       bool     `json:"is_linux"`
}

func Collect(dataDir string) HostMetrics {
	m := HostMetrics{
		UptimeSec: int64(time.Since(StartedAt).Seconds()),
		LanIPs:    detectLanIPs(),
		IsLinux:   runtime.GOOS == "linux",
	}

	var dbBytes int64
	for _, name := range []string{"sentry.db", "sentry.db-wal", "sentry.db-shm"} {
		if fi, err := os.Stat(filepath.Join(dataDir, name)); err == nil {
			dbBytes += fi.Size()
		}
	}
	m.DBSizeMB = float64(dbBytes) / (1024 * 1024)

	collectPlatformMetrics(&m)
	return m
}

func detectLanIPs() []string {
	var ips []string
	ifaces, err := net.Interfaces()
	if err != nil {
		return ips
	}
	for _, iface := range ifaces {
		if iface.Flags&net.FlagUp == 0 || iface.Flags&net.FlagLoopback != 0 {
			continue
		}
		addrs, err := iface.Addrs()
		if err != nil {
			continue
		}
		for _, a := range addrs {
			if ipnet, ok := a.(*net.IPNet); ok && ipnet.IP != nil {
				if ip4 := ipnet.IP.To4(); ip4 != nil && !ip4.IsLinkLocalUnicast() {
					ips = append(ips, ip4.String())
				}
			}
		}
	}
	if ips == nil {
		ips = []string{}
	}
	return ips
}
