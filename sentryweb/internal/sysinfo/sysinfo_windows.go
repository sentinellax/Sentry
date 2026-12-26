//go:build windows

package sysinfo

import (
	"runtime"
	"strings"
	"sync"
	"syscall"
	"unsafe"

	"golang.org/x/sys/windows/registry"
)

var (
	k32                      = syscall.NewLazyDLL("kernel32.dll")
	procGlobalMemoryStatusEx = k32.NewProc("GlobalMemoryStatusEx")
	procGetSystemTimes       = k32.NewProc("GetSystemTimes")
)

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

type fileTime struct {
	LowDateTime  uint32
	HighDateTime uint32
}

func (f fileTime) uint64() uint64 {
	return (uint64(f.HighDateTime) << 32) | uint64(f.LowDateTime)
}

var (
	cpuMu     sync.Mutex
	prevIdle  uint64
	prevTotal uint64
	hasPrev   bool
	cachedCPU string
)

func init() {
	// Prime baseline CPU times on startup so the very first Manager request already has a real %
	_, _ = sampleWindowsCPU()
	cachedCPU = readWindowsCPUName()
}

func readWindowsCPUName() string {
	k, err := registry.OpenKey(registry.LOCAL_MACHINE, `HARDWARE\DESCRIPTION\System\CentralProcessor\0`, registry.QUERY_VALUE)
	if err != nil {
		return ""
	}
	defer k.Close()
	val, _, err := k.GetStringValue("ProcessorNameString")
	if err != nil {
		return ""
	}
	return strings.TrimSpace(val)
}

func sampleWindowsCPU() (float64, bool) {
	var idle, kernel, user fileTime
	r, _, _ := procGetSystemTimes.Call(
		uintptr(unsafe.Pointer(&idle)),
		uintptr(unsafe.Pointer(&kernel)),
		uintptr(unsafe.Pointer(&user)),
	)
	if r == 0 {
		return 0, false
	}
	curIdle := idle.uint64()
	curTotal := kernel.uint64() + user.uint64()

	cpuMu.Lock()
	defer cpuMu.Unlock()
	if !hasPrev {
		prevIdle = curIdle
		prevTotal = curTotal
		hasPrev = true
		return 0, false
	}
	dIdle := curIdle - prevIdle
	dTotal := curTotal - prevTotal
	prevIdle = curIdle
	prevTotal = curTotal
	if dTotal == 0 {
		return 0, true
	}
	pct := (1.0 - float64(dIdle)/float64(dTotal)) * 100.0
	if pct < 0 {
		pct = 0
	}
	if pct > 100 {
		pct = 100
	}
	return pct, true
}

func collectPlatformMetrics(m *HostMetrics) {
	m.PlatformType = "pc"
	m.PlatformLabel = "PC Windows"
	m.CPUCores = runtime.NumCPU()
	m.CPUModel = cachedCPU

	var ms memoryStatusEx
	ms.Length = uint32(unsafe.Sizeof(ms))
	if r, _, _ := procGlobalMemoryStatusEx.Call(uintptr(unsafe.Pointer(&ms))); r != 0 && ms.TotalPhys > 0 {
		m.SysMemTotalMB = float64(ms.TotalPhys) / (1024 * 1024)
		m.SysMemUsedMB = float64(ms.TotalPhys-ms.AvailPhys) / (1024 * 1024)
	}

	if pct, ok := sampleWindowsCPU(); ok {
		m.CPUUsagePct = &pct
	}
}
