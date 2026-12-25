package api

import (
	"crypto/sha256"
	"encoding/hex"
	"encoding/json"
	"net/http"
	"os"
	"path/filepath"
	"runtime"
	"sort"
	"strings"
	"time"

	"sentryweb/internal/applog"
	"sentryweb/internal/archive"
	"sentryweb/internal/natural"
	"sentryweb/internal/sysinfo"
)

func hashPin(pin string) string {
	h := sha256.Sum256([]byte("sentryweb-pin:" + strings.TrimSpace(pin)))
	return hex.EncodeToString(h[:])
}

func (s *Server) isPinEnabled() bool {
	return strings.TrimSpace(s.DB.GetSetting("manager_pin_hash")) != ""
}

// isBlockedSystemPath blocks OS/internal paths while allowing all user media volumes (/library, /mnt/*, /media/*, /DATA/*, custom CasaOS mounts).
func isBlockedSystemPath(clean string) bool {
	norm := filepath.ToSlash(clean)
	if norm == "/" {
		return true
	}
	blockedPrefixes := []string{
		"/bin", "/boot", "/dev", "/etc", "/lib", "/lib64", "/proc",
		"/root", "/run", "/sbin", "/sys", "/tmp", "/usr", "/var",
		"/data", "/DATA/AppData",
	}
	for _, pre := range blockedPrefixes {
		if norm == pre || strings.HasPrefix(norm, pre+"/") {
			return true
		}
	}
	return false
}

// isPathAllowed allows any non-system directory on Linux (including multiple CasaOS volumes & USB drives) and non-root folders on Windows.
func (s *Server) isPathAllowed(target string) bool {
	absTarget, err := filepath.Abs(target)
	if err != nil {
		return false
	}
	if runtime.GOOS == "linux" {
		return !isBlockedSystemPath(absTarget)
	}
	return true
}

func listLinuxVolumes(monitored map[string]bool) []browseItem {
	seen := make(map[string]bool)
	var vols []browseItem

	addVol := func(label, p string) {
		clean := filepath.Clean(p)
		if seen[clean] || isBlockedSystemPath(clean) {
			return
		}
		fi, err := os.Stat(clean)
		if err != nil || !fi.IsDir() {
			return
		}
		entries, err := os.ReadDir(clean)
		if err != nil {
			return
		}
		seen[clean] = true
		subs, books := 0, 0
		for _, e := range entries {
			if natural.IsHiddenPath(e.Name()) {
				continue
			}
			if e.IsDir() {
				subs++
			} else if natural.DetectArchiveFormat(e.Name()) != "" || natural.IsImageFile(e.Name()) {
				books++
			}
		}
		vols = append(vols, browseItem{
			Name:        label,
			Path:        clean,
			IsMonitored: monitored[clean],
			IsDriveRoot: false,
			Subdirs:     subs,
			Books:       books,
		})
	}

	// 1. Default library mount (/library)
	if def := strings.TrimSpace(os.Getenv("SENTRY_DEFAULT_LIBRARY")); def != "" {
		addVol("📚 Biblioteca Principal ("+def+")", def)
	}
	addVol("📚 Biblioteca (/library)", "/library")

	// 2. CasaOS /DATA folders (excluding AppData)
	if entries, err := os.ReadDir("/DATA"); err == nil {
		for _, e := range entries {
			if !e.IsDir() || strings.EqualFold(e.Name(), "AppData") || natural.IsHiddenPath(e.Name()) {
				continue
			}
			full := filepath.Join("/DATA", e.Name())
			addVol("💾 CasaOS: "+full, full)
		}
	}

	// 3. External USB HDDs / SSDs mounted under /mnt/* or /media/* (including CasaOS /media/devmon/*)
	for _, base := range []string{"/mnt", "/media", "/media/devmon"} {
		if entries, err := os.ReadDir(base); err == nil {
			for _, e := range entries {
				if !e.IsDir() || natural.IsHiddenPath(e.Name()) {
					continue
				}
				if base == "/media" && e.Name() == "devmon" {
					continue
				}
				full := filepath.Join(base, e.Name())
				addVol("🔌 Disco Externo: "+full, full)
			}
		}
	}

	// 4. Any custom volume added by user in CasaOS App Settings at container root (e.g. /hd, /usb, /mangas2)
	if rootEntries, err := os.ReadDir("/"); err == nil {
		for _, e := range rootEntries {
			if !e.IsDir() || natural.IsHiddenPath(e.Name()) {
				continue
			}
			full := "/" + e.Name()
			if full == "/mnt" || full == "/media" || full == "/DATA" || full == "/home" || full == "/opt" || full == "/srv" {
				continue
			}
			if !isBlockedSystemPath(full) {
				addVol("📦 Volume Mapeado: "+full, full)
			}
		}
	}

	return vols
}

func (s *Server) checkManagerPin(w http.ResponseWriter, r *http.Request) bool {
	stored := strings.TrimSpace(s.DB.GetSetting("manager_pin_hash"))
	if stored == "" {
		return true
	}
	provided := strings.TrimSpace(r.Header.Get("X-Sentry-Pin"))
	if provided == "" || hashPin(provided) != stored {
		writeJSON(w, http.StatusUnauthorized, map[string]any{
			"error":        "PIN de gerenciador necessário",
			"pin_required": true,
		})
		return false
	}
	return true
}

func (s *Server) registerManagerRoutes(mux *http.ServeMux) {
	mux.HandleFunc("/api/manager/overview", s.handleManagerOverview)
	mux.HandleFunc("/api/manager/logs", s.handleManagerLogs)
	mux.HandleFunc("/api/manager/logs/clear", s.handleManagerLogsClear)
	mux.HandleFunc("/api/manager/clear-cbr", s.handleManagerClearCBR)
	mux.HandleFunc("/api/manager/optimize-db", s.handleManagerOptimizeDB)
	mux.HandleFunc("/api/manager/restart", s.handleManagerRestart)
	mux.HandleFunc("/api/manager/browse", s.handleManagerBrowse)
	mux.HandleFunc("/api/manager/pin", s.handleManagerPin)
	mux.HandleFunc("/api/manager/pin/verify", s.handleManagerPinVerify)
	mux.HandleFunc("/api/manager/protection", s.handleManagerProtection)
}

func (s *Server) handleManagerOverview(w http.ResponseWriter, r *http.Request) {
	if r.Method != http.MethodGet {
		writeErr(w, http.StatusMethodNotAllowed, "method not allowed")
		return
	}
	if !s.checkManagerPin(w, r) {
		return
	}

	var mem runtime.MemStats
	runtime.ReadMemStats(&mem)
	coverCount, coverBytes := s.Covers.DiskUsage()
	cbrBytes, cbrDir := archive.GlobalCBR.CacheStats()
	host := sysinfo.Collect(s.DataDir)
	roots, _ := s.DB.ListRoots()

	var totalSeries, totalChapters int
	_ = s.DB.Conn.QueryRow(`SELECT COUNT(*) FROM series`).Scan(&totalSeries)
	_ = s.DB.Conn.QueryRow(`SELECT COUNT(*) FROM chapters`).Scan(&totalChapters)

	writeJSON(w, http.StatusOK, map[string]any{
		"version":         AppVersion,
		"go_version":      runtime.Version(),
		"os_arch":         runtime.GOOS + "/" + runtime.GOARCH,
		"ram_alloc_mb":    float64(mem.Alloc) / (1024 * 1024),
		"ram_sys_mb":      float64(mem.Sys) / (1024 * 1024),
		"goroutines":      runtime.NumGoroutine(),
		"covers_count":    coverCount,
		"covers_size_mb":  float64(coverBytes) / (1024 * 1024),
		"cbr_cache_mb":    float64(cbrBytes) / (1024 * 1024),
		"cbr_cache_dir":   cbrDir,
		"cbr_tool":        archive.GlobalCBR.ToolInfo(),
		"scan":            s.Scanner.Status(),
		"host":            host,
		"roots":              roots,
		"pin_enabled":        s.isPinEnabled(),
		"content_protection": s.DB.GetSettingBool("content_protection"),
		"total_series":       totalSeries,
		"total_chapters":  totalChapters,
		"default_library": os.Getenv("SENTRY_DEFAULT_LIBRARY"),
	})
}

func (s *Server) handleManagerLogs(w http.ResponseWriter, r *http.Request) {
	if !s.checkManagerPin(w, r) {
		return
	}
	level := r.URL.Query().Get("level")
	writeJSON(w, http.StatusOK, map[string]any{
		"entries": applog.List(level),
	})
}

func (s *Server) handleManagerLogsClear(w http.ResponseWriter, r *http.Request) {
	if r.Method != http.MethodPost {
		writeErr(w, http.StatusMethodNotAllowed, "method not allowed")
		return
	}
	if !s.checkManagerPin(w, r) {
		return
	}
	applog.Clear()
	applog.Info("Buffer de logs em RAM limpo pelo gerenciador")
	writeJSON(w, http.StatusOK, map[string]any{"ok": true})
}

func (s *Server) handleManagerClearCBR(w http.ResponseWriter, r *http.Request) {
	if r.Method != http.MethodPost {
		writeErr(w, http.StatusMethodNotAllowed, "method not allowed")
		return
	}
	if !s.checkManagerPin(w, r) {
		return
	}
	archive.GlobalCBR.CleanupAll()
	applog.Info("Cache CBR em RAM limpo manualmente")
	writeJSON(w, http.StatusOK, map[string]any{"ok": true})
}

func (s *Server) handleManagerOptimizeDB(w http.ResponseWriter, r *http.Request) {
	if r.Method != http.MethodPost {
		writeErr(w, http.StatusMethodNotAllowed, "method not allowed")
		return
	}
	if !s.checkManagerPin(w, r) {
		return
	}
	if _, err := s.DB.Conn.Exec(`PRAGMA wal_checkpoint(TRUNCATE);`); err != nil {
		applog.Warn("WAL checkpoint erro: %v", err)
	}
	if _, err := s.DB.Conn.Exec(`VACUUM;`); err != nil {
		applog.Error("SQLite VACUUM falhou: %v", err)
		writeErr(w, http.StatusInternalServerError, err.Error())
		return
	}
	applog.Info("Banco SQLite otimizado (WAL checkpoint + VACUUM)")
	writeJSON(w, http.StatusOK, map[string]any{"ok": true})
}

func (s *Server) handleManagerRestart(w http.ResponseWriter, r *http.Request) {
	if r.Method != http.MethodPost {
		writeErr(w, http.StatusMethodNotAllowed, "method not allowed")
		return
	}
	if !s.checkManagerPin(w, r) {
		return
	}
	applog.Warn("Reinício do serviço solicitado via SENTRYmanager")
	archive.GlobalCBR.CleanupAll()
	_, _ = s.DB.Conn.Exec(`PRAGMA wal_checkpoint(TRUNCATE);`)
	writeJSON(w, http.StatusOK, map[string]any{
		"ok":      true,
		"message": "Servidor encerrando para reinício automático (Docker/CasaOS ou systemd)",
	})
	if f, ok := w.(http.Flusher); ok {
		f.Flush()
	}
	go func() {
		time.Sleep(350 * time.Millisecond)
		os.Exit(0)
	}()
}

type browseItem struct {
	Name        string `json:"name"`
	Path        string `json:"path"`
	IsMonitored bool   `json:"is_monitored"`
	IsDriveRoot bool   `json:"is_drive_root"`
	Subdirs     int    `json:"subdirs"`
	Books       int    `json:"books"`
}

func (s *Server) handleManagerBrowse(w http.ResponseWriter, r *http.Request) {
	if !s.checkManagerPin(w, r) {
		return
	}
	roots, _ := s.DB.ListRoots()
	monitored := make(map[string]bool)
	for _, rt := range roots {
		monitored[filepath.Clean(rt.Path)] = true
	}

	reqPath := strings.TrimSpace(r.URL.Query().Get("path"))

	// Top-level Volumes / Disks view when path is empty or "__volumes__"
	if reqPath == "" || reqPath == "__volumes__" {
		if runtime.GOOS == "linux" {
			vols := listLinuxVolumes(monitored)
			writeJSON(w, http.StatusOK, map[string]any{
				"current_path": "",
				"parent_path":  "",
				"is_volumes":   true,
				"items":        vols,
			})
			return
		}
		// Windows: list all drive letters
		var drives []browseItem
		for ch := 'C'; ch <= 'Z'; ch++ {
			dp := string(ch) + `:\`
			if fi, err := os.Stat(dp); err == nil && fi.IsDir() {
				drives = append(drives, browseItem{
					Name:        "Unidade " + dp,
					Path:        dp,
					IsMonitored: monitored[filepath.Clean(dp)],
					IsDriveRoot: true,
				})
			}
		}
		writeJSON(w, http.StatusOK, map[string]any{
			"current_path": "",
			"parent_path":  "",
			"is_volumes":   true,
			"items":        drives,
		})
		return
	}

	clean := filepath.Clean(reqPath)
	if !s.isPathAllowed(clean) {
		writeJSON(w, http.StatusOK, map[string]any{
			"current_path": "",
			"parent_path":  "",
			"is_volumes":   true,
			"items":        listLinuxVolumes(monitored),
		})
		return
	}
	entries, err := os.ReadDir(clean)
	if err != nil {
		writeErr(w, http.StatusBadRequest, "não foi possível abrir pasta")
		return
	}

	var items []browseItem
	for _, e := range entries {
		if !e.IsDir() || natural.IsHiddenPath(e.Name()) {
			continue
		}
		full := filepath.Join(clean, e.Name())
		if !s.isPathAllowed(full) {
			continue
		}
		subCount := 0
		bookCount := 0
		if subEntries, err := os.ReadDir(full); err == nil {
			for _, se := range subEntries {
				if natural.IsHiddenPath(se.Name()) {
					continue
				}
				if se.IsDir() {
					subCount++
				} else if natural.DetectArchiveFormat(se.Name()) != "" || natural.IsImageFile(se.Name()) {
					bookCount++
				}
			}
		}
		items = append(items, browseItem{
			Name:        e.Name(),
			Path:        full,
			IsMonitored: monitored[filepath.Clean(full)],
			Subdirs:     subCount,
			Books:       bookCount,
		})
	}
	sort.Slice(items, func(i, j int) bool {
		return natural.Less(items[i].Name, items[j].Name)
	})
	if items == nil {
		items = []browseItem{}
	}

	parent := filepath.Dir(clean)
	if parent == clean || !s.isPathAllowed(parent) {
		// Going up from a top-level volume returns to the Volumes/Disks overview!
		parent = "__volumes__"
	}

	writeJSON(w, http.StatusOK, map[string]any{
		"current_path": clean,
		"parent_path":  parent,
		"is_monitored": monitored[clean],
		"items":        items,
	})
}

func (s *Server) handleManagerPin(w http.ResponseWriter, r *http.Request) {
	if r.Method != http.MethodPost {
		writeErr(w, http.StatusMethodNotAllowed, "method not allowed")
		return
	}
	if !s.checkManagerPin(w, r) {
		return
	}
	var body struct {
		Enabled bool   `json:"enabled"`
		Pin     string `json:"pin"`
	}
	if err := json.NewDecoder(r.Body).Decode(&body); err != nil {
		writeErr(w, http.StatusBadRequest, "json inválido")
		return
	}
	if !body.Enabled {
		_ = s.DB.SetSetting("manager_pin_hash", "")
		applog.Info("PIN do SENTRYmanager desativado")
		writeJSON(w, http.StatusOK, map[string]any{"ok": true, "pin_enabled": false})
		return
	}
	pin := strings.TrimSpace(body.Pin)
	if len(pin) < 4 || len(pin) > 16 {
		writeErr(w, http.StatusBadRequest, "o PIN deve ter entre 4 e 16 caracteres")
		return
	}
	_ = s.DB.SetSetting("manager_pin_hash", hashPin(pin))
	applog.Info("PIN do SENTRYmanager atualizado")
	writeJSON(w, http.StatusOK, map[string]any{"ok": true, "pin_enabled": true})
}

func (s *Server) handleManagerPinVerify(w http.ResponseWriter, r *http.Request) {
	if r.Method != http.MethodPost {
		writeErr(w, http.StatusMethodNotAllowed, "method not allowed")
		return
	}
	var body struct {
		Pin string `json:"pin"`
	}
	_ = json.NewDecoder(r.Body).Decode(&body)
	stored := strings.TrimSpace(s.DB.GetSetting("manager_pin_hash"))
	ok := stored == "" || hashPin(body.Pin) == stored
	if !ok {
		writeErr(w, http.StatusUnauthorized, "PIN incorreto")
		return
	}
	writeJSON(w, http.StatusOK, map[string]any{"ok": true})
}

func (s *Server) handleManagerProtection(w http.ResponseWriter, r *http.Request) {
	if r.Method != http.MethodPost {
		writeErr(w, http.StatusMethodNotAllowed, "method not allowed")
		return
	}
	if !s.checkManagerPin(w, r) {
		return
	}
	var body struct {
		Enabled bool `json:"enabled"`
	}
	if err := json.NewDecoder(r.Body).Decode(&body); err != nil {
		writeErr(w, http.StatusBadRequest, "json inválido")
		return
	}
	val := "false"
	if body.Enabled {
		val = "true"
	}
	_ = s.DB.SetSetting("content_protection", val)
	applog.Info("Proteção anti-cópia e anti-impressão alterada para: %v", body.Enabled)
	writeJSON(w, http.StatusOK, map[string]any{"ok": true, "content_protection": body.Enabled})
}
