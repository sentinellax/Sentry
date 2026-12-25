package applog

import (
	"fmt"
	"log"
	"sync"
	"time"
)

const maxEntries = 200

type Entry struct {
	Timestamp string `json:"timestamp"`
	Level     string `json:"level"` // "info" | "scan" | "warn" | "error"
	Message   string `json:"message"`
}

var (
	mu      sync.RWMutex
	entries []Entry
)

func Add(level, format string, args ...any) {
	msg := fmt.Sprintf(format, args...)
	ts := time.Now().Format("15:04:05")
	log.Printf("[%s] %s", level, msg)

	mu.Lock()
	entries = append(entries, Entry{
		Timestamp: ts,
		Level:     level,
		Message:   msg,
	})
	if len(entries) > maxEntries {
		entries = entries[len(entries)-maxEntries:]
	}
	mu.Unlock()
}

func Info(format string, args ...any)  { Add("info", format, args...) }
func Scan(format string, args ...any)  { Add("scan", format, args...) }
func Warn(format string, args ...any)  { Add("warn", format, args...) }
func Error(format string, args ...any) { Add("error", format, args...) }

func List(levelFilter string) []Entry {
	mu.RLock()
	defer mu.RUnlock()
	out := make([]Entry, 0, len(entries))
	for i := len(entries) - 1; i >= 0; i-- {
		e := entries[i]
		if levelFilter == "" || levelFilter == "all" || e.Level == levelFilter || (levelFilter == "warn" && (e.Level == "warn" || e.Level == "error")) {
			out = append(out, e)
		}
	}
	return out
}

func Clear() {
	mu.Lock()
	entries = nil
	mu.Unlock()
}
