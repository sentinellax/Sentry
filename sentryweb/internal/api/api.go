package api

import (
	"compress/gzip"
	"encoding/json"
	"fmt"
	"io"
	"net/http"
	"os"
	"path/filepath"
	"regexp"
	"runtime"
	"sort"
	"strconv"
	"strings"
	"time"

	"sentryweb/internal/archive"
	"sentryweb/internal/covers"
	"sentryweb/internal/db"
	"sentryweb/internal/metadata"
	"sentryweb/internal/natural"
	"sentryweb/internal/scanner"
	"sentryweb/internal/stats"
)

const AppVersion = "1.0.0"

var validHashRe = regexp.MustCompile(`^[a-fA-F0-9]{8,32}$`)

type Server struct {
	DB      *db.DB
	Covers  *covers.Manager
	Scanner *scanner.Scanner
	DataDir string
}

func NewServer(database *db.DB, coverMgr *covers.Manager, sc *scanner.Scanner, dataDir string) *Server {
	return &Server{
		DB:      database,
		Covers:  coverMgr,
		Scanner: sc,
		DataDir: dataDir,
	}
}

func (s *Server) RegisterRoutes(mux *http.ServeMux) {
	mux.HandleFunc("/api/library", s.withGzip(s.handleLibrary))
	mux.HandleFunc("/api/series/", s.handleSeriesDispatch)
	mux.HandleFunc("/api/covers/", s.handleCover)
	mux.HandleFunc("/api/chapters/", s.handleChapterDispatch)
	mux.HandleFunc("/api/history", s.withGzip(s.handleHistory))
	mux.HandleFunc("/api/stats", s.withGzip(s.handleStats))
	mux.HandleFunc("/api/achievements/ack", s.handleAchievementsAck)
	mux.HandleFunc("/api/settings", s.handleSettings)
	mux.HandleFunc("/api/roots", s.handleRoots)
	mux.HandleFunc("/api/roots/", s.handleRootByID)
	mux.HandleFunc("/api/scan", s.handleScanStart)
	mux.HandleFunc("/api/scan/status", s.handleScanStatus)
	mux.HandleFunc("/api/avatar", s.handleAvatar)
	mux.HandleFunc("/api/users", s.handleUsers)
	mux.HandleFunc("/api/users/verify", s.handleUserVerify)
	mux.HandleFunc("/api/users/", s.handleUserByID)
	mux.HandleFunc("/api/maintenance/clear-covers", s.handleClearCovers)
	mux.HandleFunc("/api/maintenance/reset", s.handleReset)
	mux.HandleFunc("/api/backup", s.handleBackup)
	mux.HandleFunc("/api/system/info", s.handleSystemInfo)
	s.registerManagerRoutes(mux)
}

// --- Middleware & JSON helpers ---

type gzipResponseWriter struct {
	io.Writer
	http.ResponseWriter
}

func (w gzipResponseWriter) Write(b []byte) (int, error) {
	return w.Writer.Write(b)
}

func (s *Server) withGzip(next http.HandlerFunc) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		if !strings.Contains(r.Header.Get("Accept-Encoding"), "gzip") {
			next(w, r)
			return
		}
		w.Header().Set("Content-Encoding", "gzip")
		w.Header().Add("Vary", "Accept-Encoding")
		gz := gzip.NewWriter(w)
		defer gz.Close()
		next(gzipResponseWriter{Writer: gz, ResponseWriter: w}, r)
	}
}

func writeJSON(w http.ResponseWriter, status int, v any) {
	w.Header().Set("Content-Type", "application/json; charset=utf-8")
	w.WriteHeader(status)
	_ = json.NewEncoder(w).Encode(v)
}

func writeErr(w http.ResponseWriter, status int, msg string) {
	writeJSON(w, status, map[string]any{"error": msg})
}

func (s *Server) resolveUser(r *http.Request) string {
	raw := strings.TrimSpace(r.Header.Get("X-Sentry-User"))
	if raw == "" {
		raw = strings.TrimSpace(r.URL.Query().Get("user"))
	}
	return s.DB.ResolveUserID(raw)
}

func (s *Server) checkUserPin(w http.ResponseWriter, r *http.Request, userID string) bool {
	u, err := s.DB.GetUser(userID)
	if err != nil || u.PinHash == "" {
		return true
	}
	provided := strings.TrimSpace(r.Header.Get("X-Sentry-User-Pin"))
	if provided == "" || hashPin(provided) != u.PinHash {
		writeJSON(w, http.StatusUnauthorized, map[string]any{
			"error":        "PIN do perfil incorreto ou ausente",
			"pin_required": true,
			"user_id":      userID,
		})
		return false
	}
	return true
}

// --- GET /api/library ---

type librarySeriesDTO struct {
	ID                string   `json:"id"`
	Title             string   `json:"title"`
	CoverHash         string   `json:"cover_hash"`
	IsFavorite        bool     `json:"is_favorite"`
	IsHidden          bool     `json:"is_hidden"`
	ReadingState      string   `json:"reading_state"`
	Format            string   `json:"format"`
	Formats           []string `json:"formats"`
	TotalChapters     int      `json:"total_chapters"`
	CompletedChapters int      `json:"completed_chapters"`
	ProgressPercent   int      `json:"progress_percent"`
	LastReadAt        int64    `json:"last_read_at"`
	UpdatedAt         int64    `json:"updated_at"`
	NextChapterID     string   `json:"next_chapter_id"`
	NextChapterTitle  string   `json:"next_chapter_title"`
	Author            string   `json:"author,omitempty"`
	Synopsis          string   `json:"synopsis,omitempty"`
	Genres            []string `json:"genres,omitempty"`
}

type inProgressDTO struct {
	SeriesID       string `json:"series_id"`
	SeriesTitle    string `json:"series_title"`
	ChapterID      string `json:"chapter_id"`
	ChapterTitle   string `json:"chapter_title"`
	CoverHash      string `json:"cover_hash"`
	Format         string `json:"format"`
	CurrentPage    int    `json:"current_page"`
	PageCount      int    `json:"page_count"`
	Percent        int    `json:"percent"`
	RemainingPages int    `json:"remaining_pages"`
	LastReadAt     int64  `json:"last_read_at"`
	IsHidden       bool   `json:"is_hidden"`
}

func (s *Server) handleLibrary(w http.ResponseWriter, r *http.Request) {
	if r.Method != http.MethodGet {
		writeErr(w, http.StatusMethodNotAllowed, "method not allowed")
		return
	}

	userID := s.resolveUser(r)
	if !s.checkUserPin(w, r, userID) {
		return
	}
	allSeries, err := s.DB.ListAllSeriesForUser(userID)
	if err != nil {
		writeErr(w, http.StatusInternalServerError, err.Error())
		return
	}
	includeHidden := r.URL.Query().Get("include_hidden") != "false"
	allChapters, err := s.DB.ListAllChaptersForUser(userID)
	if err != nil {
		writeErr(w, http.StatusInternalServerError, err.Error())
		return
	}
	settings, _ := s.DB.GetAllSettingsForUser(userID)

	chBySeries := make(map[string][]db.Chapter)
	for _, c := range allChapters {
		chBySeries[c.SeriesID] = append(chBySeries[c.SeriesID], c)
	}

	var seriesDTOs []librarySeriesDTO
	var inProgress []inProgressDTO

	for _, ser := range allSeries {
		if !includeHidden && ser.IsHidden {
			continue
		}
		chs := chBySeries[ser.ID]
		if len(chs) == 0 {
			continue
		}
		total := len(chs)
		completed := 0
		var lastRead int64
		var latestActive *db.Chapter
		var firstUnread *db.Chapter
		fmtSet := map[string]bool{}
		primaryFmt := ""
		coverHash := ser.CoverHash

		for i := range chs {
			c := &chs[i]
			if primaryFmt == "" {
				primaryFmt = c.Format
			}
			fmtSet[c.Format] = true
			if coverHash == "" && c.CoverHash != "" {
				coverHash = c.CoverHash
			}
			if c.IsCompleted {
				completed++
			} else if firstUnread == nil {
				firstUnread = c
			}
			if c.LastReadAt > lastRead {
				lastRead = c.LastReadAt
			}
			if c.LastReadAt > 0 && !c.IsCompleted && (latestActive == nil || c.LastReadAt > latestActive.LastReadAt) {
				latestActive = c
			}
		}

		var formats []string
		for f := range fmtSet {
			formats = append(formats, f)
		}
		sort.Strings(formats)

		// Compute effective reading state and percentage
		pct := 0
		if total > 0 {
			pct = (completed * 100) / total
		}
		if total == 1 && completed == 0 && chs[0].PageCount > 0 && chs[0].CurrentPage > 0 {
			pct = (chs[0].CurrentPage * 100) / chs[0].PageCount
		}

		nextCh := latestActive
		if nextCh == nil {
			nextCh = firstUnread
		}
		if nextCh == nil {
			nextCh = &chs[0]
		}

		effectiveState := ser.ReadingState
		if completed == total {
			effectiveState = "completed"
		} else if effectiveState == "" {
			if completed > 0 || lastRead > 0 {
				effectiveState = "reading"
			} else {
				effectiveState = "plan"
			}
		}

		seriesDTOs = append(seriesDTOs, librarySeriesDTO{
			ID:                ser.ID,
			Title:             ser.Title,
			CoverHash:         coverHash,
			IsFavorite:        ser.IsFavorite,
			IsHidden:          ser.IsHidden,
			ReadingState:      effectiveState,
			Format:            primaryFmt,
			Formats:           formats,
			TotalChapters:     total,
			CompletedChapters: completed,
			ProgressPercent:   pct,
			LastReadAt:        lastRead,
			UpdatedAt:         ser.UpdatedAt,
			NextChapterID:     nextCh.ID,
			NextChapterTitle:  nextCh.Title,
			Author:            ser.Author,
			Synopsis:          ser.Synopsis,
			Genres:            ser.Genres,
		})

		// Add to "EM ANDAMENTO" carousel if actively being read (unfinished chapter with progress, or series in 'reading')
		if latestActive != nil || (effectiveState == "reading" && completed < total && lastRead > 0) {
			ch := latestActive
			if ch == nil {
				ch = nextCh
			}
			cur := ch.CurrentPage
			if cur == 0 && ch.PageCount > 0 {
				cur = 1
			}
			pPct := 0
			rem := 0
			if ch.PageCount > 0 {
				pPct = (cur * 100) / ch.PageCount
				if pPct > 100 {
					pPct = 100
				}
				rem = ch.PageCount - cur
				if rem < 0 {
					rem = 0
				}
			}
			chCover := ch.CoverHash
			if chCover == "" {
				chCover = coverHash
			}
			inProgress = append(inProgress, inProgressDTO{
				SeriesID:       ser.ID,
				SeriesTitle:    ser.Title,
				ChapterID:      ch.ID,
				ChapterTitle:   ch.Title,
				CoverHash:      chCover,
				Format:         ch.Format,
				CurrentPage:    cur,
				PageCount:      ch.PageCount,
				Percent:        pPct,
				RemainingPages: rem,
				LastReadAt:     lastRead,
				IsHidden:       ser.IsHidden,
			})
		}
	}

	sort.Slice(seriesDTOs, func(i, j int) bool {
		return natural.Less(seriesDTOs[i].Title, seriesDTOs[j].Title)
	})
	sort.Slice(inProgress, func(i, j int) bool {
		return inProgress[i].LastReadAt > inProgress[j].LastReadAt
	})
	if len(inProgress) > 12 {
		inProgress = inProgress[:12]
	}
	if seriesDTOs == nil {
		seriesDTOs = []librarySeriesDTO{}
	}
	if inProgress == nil {
		inProgress = []inProgressDTO{}
	}

	roots, _ := s.DB.ListRoots()
	pendingAch, _ := stats.EvaluateAndUnlock(s.DB, userID)
	users, _ := s.DB.ListUsers()

	writeJSON(w, http.StatusOK, map[string]any{
		"version":              AppVersion,
		"active_user":          userID,
		"users":                users,
		"total_files":          len(allChapters),
		"total_series":         len(seriesDTOs),
		"roots_count":          len(roots),
		"series":               seriesDTOs,
		"in_progress":          inProgress,
		"settings":             settings,
		"scan":                 s.Scanner.Status(),
		"pending_achievements": pendingAch,
	})
}

// --- /api/series/:id and /api/series/:id/metadata ---

func (s *Server) handleSeriesDispatch(w http.ResponseWriter, r *http.Request) {
	rest := strings.TrimPrefix(r.URL.Path, "/api/series/")
	parts := strings.Split(strings.Trim(rest, "/"), "/")
	if len(parts) == 0 || parts[0] == "" {
		writeErr(w, http.StatusBadRequest, "missing series id")
		return
	}
	id := parts[0]

	if len(parts) == 2 && parts[1] == "metadata" {
		if r.Method != http.MethodPost {
			writeErr(w, http.StatusMethodNotAllowed, "method not allowed")
			return
		}
		s.handleSeriesMetadata(w, r, id)
		return
	}

	if len(parts) == 1 {
		switch r.Method {
		case http.MethodGet:
			s.handleGetSeries(w, r, id)
		case http.MethodPatch:
			s.handlePatchSeries(w, r, id)
		default:
			writeErr(w, http.StatusMethodNotAllowed, "method not allowed")
		}
		return
	}
	writeErr(w, http.StatusNotFound, "not found")
}

func (s *Server) handleGetSeries(w http.ResponseWriter, r *http.Request, id string) {
	userID := s.resolveUser(r)
	if !s.checkUserPin(w, r, userID) {
		return
	}
	ser, err := s.DB.GetSeriesForUser(userID, id)
	if err != nil {
		writeErr(w, http.StatusNotFound, "série não encontrada")
		return
	}
	chs, err := s.DB.ListChaptersBySeriesForUser(userID, id)
	if err != nil {
		writeErr(w, http.StatusInternalServerError, err.Error())
		return
	}
	sort.Slice(chs, func(i, j int) bool {
		return natural.Less(chs[i].Title, chs[j].Title)
	})

	individualCovers := s.DB.GetSettingBool("individual_covers")
	seriesCover := ser.CoverHash
	if seriesCover == "" && len(chs) > 0 {
		seriesCover = chs[0].CoverHash
	}
	if !individualCovers {
		for i := range chs {
			chs[i].CoverHash = seriesCover
		}
	} else {
		for i := range chs {
			if chs[i].CoverHash == "" {
				chs[i].CoverHash = seriesCover
			}
		}
	}

	// Determine next chapter to read
	completed := 0
	var latestActive *db.Chapter
	var firstUnread *db.Chapter
	primaryFmt := ""
	for i := range chs {
		c := &chs[i]
		if primaryFmt == "" {
			primaryFmt = c.Format
		}
		if c.IsCompleted {
			completed++
		} else if firstUnread == nil {
			firstUnread = c
		}
		if c.LastReadAt > 0 && !c.IsCompleted && (latestActive == nil || c.LastReadAt > latestActive.LastReadAt) {
			latestActive = c
		}
	}
	nextCh := latestActive
	if nextCh == nil {
		nextCh = firstUnread
	}
	if nextCh == nil && len(chs) > 0 {
		nextCh = &chs[0]
	}

	effectiveState := ser.ReadingState
	if len(chs) > 0 && completed == len(chs) {
		effectiveState = "completed"
	}

	nextID, nextTitle := "", ""
	if nextCh != nil {
		nextID = nextCh.ID
		nextTitle = nextCh.Title
	}

	writeJSON(w, http.StatusOK, map[string]any{
		"series": map[string]any{
			"id":                 ser.ID,
			"title":              ser.Title,
			"cover_hash":         seriesCover,
			"is_favorite":        ser.IsFavorite,
			"is_hidden":          ser.IsHidden,
			"reading_state":      effectiveState,
			"synopsis":           ser.Synopsis,
			"author":             ser.Author,
			"genres":             ser.Genres,
			"meta_status":        ser.MetaStatus,
			"meta_year":          ser.MetaYear,
			"meta_source":        ser.MetaSource,
			"meta_updated_at":    ser.MetaUpdatedAt,
			"format":             primaryFmt,
			"total_chapters":     len(chs),
			"completed_chapters": completed,
			"next_chapter_id":    nextID,
			"next_chapter_title": nextTitle,
		},
		"chapters": chs,
	})
}

func (s *Server) handlePatchSeries(w http.ResponseWriter, r *http.Request, id string) {
	userID := s.resolveUser(r)
	if !s.checkUserPin(w, r, userID) {
		return
	}
	ser, err := s.DB.GetSeriesForUser(userID, id)
	if err != nil {
		writeErr(w, http.StatusNotFound, "série não encontrada")
		return
	}

	var body struct {
		IsFavorite   *bool   `json:"is_favorite"`
		IsHidden     *bool   `json:"is_hidden"`
		ReadingState *string `json:"reading_state"`
		Action       string  `json:"action"` // "mark_all_read" | "unmark_all_read"
	}
	if err := json.NewDecoder(r.Body).Decode(&body); err != nil {
		writeErr(w, http.StatusBadRequest, "json inválido")
		return
	}

	now := time.Now().UnixMilli()
	_, _ = s.DB.Conn.Exec(`INSERT OR IGNORE INTO user_series_state (user_id, series_id, updated_at) VALUES (?, ?, ?)`, userID, ser.ID, now)

	if body.IsFavorite != nil {
		v := 0
		if *body.IsFavorite {
			v = 1
		}
		_, _ = s.DB.Conn.Exec(`UPDATE user_series_state SET is_favorite = ?, updated_at = ? WHERE user_id = ? AND series_id = ?`, v, now, userID, ser.ID)
	}
	if body.IsHidden != nil {
		v := 0
		if *body.IsHidden {
			v = 1
		}
		_, _ = s.DB.Conn.Exec(`UPDATE user_series_state SET is_hidden = ?, updated_at = ? WHERE user_id = ? AND series_id = ?`, v, now, userID, ser.ID)
	}

	if body.Action == "mark_all_read" {
		_, _ = s.DB.Conn.Exec(`
			INSERT INTO user_chapter_progress (user_id, chapter_id, current_page, is_completed, last_read_at)
			SELECT ?, id, page_count, 1, ? FROM chapters WHERE series_id = ?
			ON CONFLICT(user_id, chapter_id) DO UPDATE SET
				is_completed = 1,
				current_page = CASE WHEN excluded.current_page > 0 THEN excluded.current_page ELSE user_chapter_progress.current_page END,
				last_read_at = CASE WHEN user_chapter_progress.last_read_at = 0 THEN excluded.last_read_at ELSE user_chapter_progress.last_read_at END
		`, userID, now, ser.ID)
		_, _ = s.DB.Conn.Exec(`UPDATE user_series_state SET reading_state = 'completed', updated_at = ? WHERE user_id = ? AND series_id = ?`, now, userID, ser.ID)
	} else if body.Action == "unmark_all_read" {
		_, _ = s.DB.Conn.Exec(`UPDATE user_chapter_progress SET is_completed = 0, current_page = 0 WHERE user_id = ? AND chapter_id IN (SELECT id FROM chapters WHERE series_id = ?)`, userID, ser.ID)
		_, _ = s.DB.Conn.Exec(`UPDATE user_series_state SET reading_state = 'plan', updated_at = ? WHERE user_id = ? AND series_id = ?`, now, userID, ser.ID)
	} else if body.ReadingState != nil {
		st := *body.ReadingState
		switch st {
		case "plan", "reading", "completed":
			if st == "completed" {
				_, _ = s.DB.Conn.Exec(`
					INSERT INTO user_chapter_progress (user_id, chapter_id, current_page, is_completed, last_read_at)
					SELECT ?, id, page_count, 1, 0 FROM chapters WHERE series_id = ?
					ON CONFLICT(user_id, chapter_id) DO UPDATE SET
						is_completed = 1,
						current_page = CASE WHEN excluded.current_page > 0 THEN excluded.current_page ELSE user_chapter_progress.current_page END
				`, userID, ser.ID)
			} else if st == "plan" && ser.ReadingState == "completed" {
				_, _ = s.DB.Conn.Exec(`UPDATE user_chapter_progress SET is_completed = 0, current_page = 0 WHERE user_id = ? AND chapter_id IN (SELECT id FROM chapters WHERE series_id = ?)`, userID, ser.ID)
			}
			_, _ = s.DB.Conn.Exec(`UPDATE user_series_state SET reading_state = ?, updated_at = ? WHERE user_id = ? AND series_id = ?`, st, now, userID, ser.ID)
		default:
			writeErr(w, http.StatusBadRequest, "reading_state inválido (use plan, reading ou completed)")
			return
		}
	}

	newlyUnlocked, _ := stats.EvaluateAndUnlock(s.DB, userID)
	writeJSON(w, http.StatusOK, map[string]any{
		"ok":             true,
		"newly_unlocked": newlyUnlocked,
	})
}

func (s *Server) handleSeriesMetadata(w http.ResponseWriter, r *http.Request, id string) {
	ser, err := s.DB.GetSeries(id)
	if err != nil {
		writeErr(w, http.StatusNotFound, "série não encontrada")
		return
	}
	var body struct {
		CustomQuery  string `json:"custom_query"`
		ForceRefresh bool   `json:"force_refresh"`
	}
	_ = json.NewDecoder(r.Body).Decode(&body)

	if !body.ForceRefresh && body.CustomQuery == "" && ser.Synopsis != "" && ser.MetaUpdatedAt > 0 {
		writeJSON(w, http.StatusOK, map[string]any{
			"ok":       true,
			"cached":   true,
			"synopsis": ser.Synopsis,
			"author":   ser.Author,
			"genres":   ser.Genres,
			"status":   ser.MetaStatus,
			"year":     ser.MetaYear,
			"source":   ser.MetaSource,
		})
		return
	}

	meta := metadata.Fetch(ser.Title, body.CustomQuery)
	if meta == nil {
		writeJSON(w, http.StatusOK, map[string]any{
			"ok":      false,
			"message": "Nenhuma sinopse encontrada para esta obra. Tente informar um termo ou ID ([al:123]).",
		})
		return
	}

	genresBytes, _ := json.Marshal(meta.Genres)
	now := time.Now().UnixMilli()
	_, _ = s.DB.Conn.Exec(`
		UPDATE series
		SET synopsis = ?, author = ?, genres_json = ?, meta_status = ?, meta_year = ?, meta_source = ?, meta_updated_at = ?
		WHERE id = ?`,
		meta.Synopsis, meta.Author, string(genresBytes), meta.Status, meta.Year, meta.Source, now, ser.ID)

	writeJSON(w, http.StatusOK, map[string]any{
		"ok":       true,
		"cached":   false,
		"synopsis": meta.Synopsis,
		"author":   meta.Author,
		"genres":   meta.Genres,
		"status":   meta.Status,
		"year":     meta.Year,
		"source":   meta.Source,
	})
}

// --- GET /api/covers/:hash ---

func (s *Server) handleCover(w http.ResponseWriter, r *http.Request) {
	hash := strings.TrimPrefix(r.URL.Path, "/api/covers/")
	hash = strings.TrimSuffix(hash, ".jpg")
	if !validHashRe.MatchString(hash) {
		http.NotFound(w, r)
		return
	}
	p := s.Covers.PathFor(hash)
	f, err := os.Open(p)
	if err != nil {
		http.NotFound(w, r)
		return
	}
	defer f.Close()
	fi, err := f.Stat()
	if err != nil {
		http.NotFound(w, r)
		return
	}
	etag := `"` + hash + `"`
	w.Header().Set("Content-Type", "image/jpeg")
	w.Header().Set("Cache-Control", "public, max-age=31536000, immutable")
	w.Header().Set("ETag", etag)
	if r.Header.Get("If-None-Match") == etag {
		w.WriteHeader(http.StatusNotModified)
		return
	}
	http.ServeContent(w, r, hash+".jpg", fi.ModTime(), f)
}

// --- /api/chapters/:id/* ---

func (s *Server) handleChapterDispatch(w http.ResponseWriter, r *http.Request) {
	rest := strings.TrimPrefix(r.URL.Path, "/api/chapters/")
	parts := strings.Split(rest, "/")
	if len(parts) < 2 || parts[0] == "" {
		writeErr(w, http.StatusBadRequest, "invalid chapter path")
		return
	}
	chID := parts[0]
	action := parts[1]

	switch action {
	case "manifest":
		s.handleChapterManifest(w, r, chID)
	case "page":
		if len(parts) < 3 {
			writeErr(w, http.StatusBadRequest, "missing page index")
			return
		}
		idx, err := strconv.Atoi(parts[2])
		if err != nil || idx < 0 {
			writeErr(w, http.StatusBadRequest, "invalid page index")
			return
		}
		s.handleChapterPage(w, r, chID, idx)
	case "raw":
		s.handleChapterRaw(w, r, chID)
	case "epub":
		asset := strings.Join(parts[2:], "/")
		s.handleChapterEpubAsset(w, r, chID, asset)
	case "progress":
		s.handleChapterProgress(w, r, chID)
	case "cover":
		s.handleChapterCoverUpload(w, r, chID)
	default:
		writeErr(w, http.StatusNotFound, "unknown chapter endpoint")
	}
}

func (s *Server) handleChapterManifest(w http.ResponseWriter, r *http.Request, chID string) {
	userID := s.resolveUser(r)
	if !s.checkUserPin(w, r, userID) {
		return
	}
	ch, err := s.DB.GetChapterForUser(userID, chID)
	if err != nil {
		writeErr(w, http.StatusNotFound, "capítulo não encontrado")
		return
	}
	ser, _ := s.DB.GetSeriesForUser(userID, ch.SeriesID)
	siblings, _ := s.DB.ListChaptersBySeriesForUser(userID, ch.SeriesID)
	sort.Slice(siblings, func(i, j int) bool {
		return natural.Less(siblings[i].Title, siblings[j].Title)
	})

	prevID, nextID := "", ""
	for i, c := range siblings {
		if c.ID == ch.ID {
			if i > 0 {
				prevID = siblings[i-1].ID
			}
			if i+1 < len(siblings) {
				nextID = siblings[i+1].ID
			}
			break
		}
	}

	resp := map[string]any{
		"id":              ch.ID,
		"series_id":       ch.SeriesID,
		"series_title":    "",
		"title":           ch.Title,
		"format":          ch.Format,
		"page_count":      ch.PageCount,
		"current_page":    ch.CurrentPage,
		"is_completed":    ch.IsCompleted,
		"prev_chapter_id": prevID,
		"next_chapter_id": nextID,
		"chapters":        siblings,
		"has_cover":       ch.CoverHash != "" && s.Covers.Exists(ch.CoverHash),
	}
	if ser != nil {
		resp["series_title"] = ser.Title
	}

	switch ch.Format {
	case "CBZ", "CBR", "IMG":
		pages, err := archive.ListPages(ch.Format, ch.FilePath, ch.InternalPrefix)
		if err != nil {
			writeErr(w, http.StatusInternalServerError, err.Error())
			return
		}
		if len(pages) != ch.PageCount {
			_ = s.DB.UpdateChapterPageCount(ch.ID, len(pages))
		}
		resp["page_count"] = len(pages)
		resp["pages_url_template"] = fmt.Sprintf("/api/chapters/%s/page/{index}", ch.ID)
	case "PDF":
		resp["raw_url"] = fmt.Sprintf("/api/chapters/%s/raw", ch.ID)
	case "EPUB":
		ep, err := archive.ParseEpub(ch.FilePath)
		if err != nil {
			writeErr(w, http.StatusInternalServerError, err.Error())
			return
		}
		if len(ep.Spine) != ch.PageCount {
			_ = s.DB.UpdateChapterPageCount(ch.ID, len(ep.Spine))
		}
		resp["page_count"] = len(ep.Spine)
		resp["epub"] = ep
		resp["epub_base_url"] = fmt.Sprintf("/api/chapters/%s/epub/", ch.ID)
		resp["raw_url"] = fmt.Sprintf("/api/chapters/%s/raw", ch.ID)
	case "MOBI":
		mb, err := archive.ParseMobi(ch.FilePath)
		if err != nil {
			writeErr(w, http.StatusInternalServerError, err.Error())
			return
		}
		if len(mb.Spine) != ch.PageCount {
			_ = s.DB.UpdateChapterPageCount(ch.ID, len(mb.Spine))
		}
		resp["page_count"] = len(mb.Spine)
		resp["epub"] = mb
		resp["epub_base_url"] = fmt.Sprintf("/api/chapters/%s/epub/", ch.ID)
		resp["raw_url"] = fmt.Sprintf("/api/chapters/%s/raw", ch.ID)
	}

	writeJSON(w, http.StatusOK, resp)
}

func (s *Server) handleChapterPage(w http.ResponseWriter, r *http.Request, chID string, idx int) {
	ch, err := s.DB.GetChapter(chID)
	if err != nil {
		http.NotFound(w, r)
		return
	}
	etag := fmt.Sprintf(`"%s-%d-%d"`, ch.ID, ch.FileMtime, idx)
	if r.Header.Get("If-None-Match") == etag {
		w.WriteHeader(http.StatusNotModified)
		return
	}

	data, mimeType, err := archive.ReadPage(ch.Format, ch.FilePath, ch.InternalPrefix, idx)
	if err != nil {
		http.Error(w, err.Error(), http.StatusNotFound)
		return
	}
	w.Header().Set("Content-Type", mimeType)
	w.Header().Set("ETag", etag)
	w.Header().Set("Cache-Control", "public, max-age=86400")
	w.Header().Set("Content-Length", strconv.Itoa(len(data)))
	_, _ = w.Write(data)
}

func (s *Server) handleChapterRaw(w http.ResponseWriter, r *http.Request, chID string) {
	ch, err := s.DB.GetChapter(chID)
	if err != nil || (ch.Format != "PDF" && ch.Format != "EPUB" && ch.Format != "MOBI") {
		http.NotFound(w, r)
		return
	}
	f, err := os.Open(ch.FilePath)
	if err != nil {
		http.NotFound(w, r)
		return
	}
	defer f.Close()
	fi, err := f.Stat()
	if err != nil {
		http.NotFound(w, r)
		return
	}
	switch ch.Format {
	case "EPUB":
		w.Header().Set("Content-Type", "application/epub+zip")
	case "MOBI":
		w.Header().Set("Content-Type", "application/x-mobipocket-ebook")
	default:
		w.Header().Set("Content-Type", "application/pdf")
	}
	w.Header().Set("Cache-Control", "public, max-age=3600")
	// http.ServeContent natively handles Range: bytes=... (206 Partial Content) for pdf.js & native clients!
	http.ServeContent(w, r, filepath.Base(ch.FilePath), fi.ModTime(), f)
}

func (s *Server) handleChapterEpubAsset(w http.ResponseWriter, r *http.Request, chID, asset string) {
	ch, err := s.DB.GetChapter(chID)
	if err != nil || (ch.Format != "EPUB" && ch.Format != "MOBI") {
		http.NotFound(w, r)
		return
	}
	var data []byte
	var mimeType string
	if ch.Format == "MOBI" {
		data, mimeType, err = archive.ReadMobiAsset(ch.FilePath, asset)
	} else {
		data, mimeType, err = archive.ReadEpubAsset(ch.FilePath, asset)
	}
	if err != nil {
		http.NotFound(w, r)
		return
	}
	w.Header().Set("Content-Type", mimeType)
	w.Header().Set("Cache-Control", "public, max-age=86400")
	_, _ = w.Write(data)
}

// POST /api/chapters/:id/cover allows pdf.js on client to upload page-1 cover thumbnail once.
func (s *Server) handleChapterCoverUpload(w http.ResponseWriter, r *http.Request, chID string) {
	if r.Method != http.MethodPost {
		writeErr(w, http.StatusMethodNotAllowed, "method not allowed")
		return
	}
	ch, err := s.DB.GetChapter(chID)
	if err != nil {
		writeErr(w, http.StatusNotFound, "capítulo não encontrado")
		return
	}
	raw, err := io.ReadAll(io.LimitReader(r.Body, 4*1024*1024))
	if err != nil || len(raw) == 0 {
		writeErr(w, http.StatusBadRequest, "imagem vazia")
		return
	}
	hash := covers.ComputeHash(ch.FilePath, ch.InternalPrefix, ch.FileMtime)
	if err := s.Covers.SaveResized(hash, raw); err != nil {
		writeErr(w, http.StatusBadRequest, err.Error())
		return
	}
	_ = s.DB.UpdateChapterCoverHash(ch.ID, hash)
	if ser, err := s.DB.GetSeries(ch.SeriesID); err == nil && ser.CoverHash == "" {
		_ = s.DB.UpdateSeriesCoverHash(ser.ID, hash)
	}
	writeJSON(w, http.StatusOK, map[string]any{"ok": true, "cover_hash": hash})
}

func (s *Server) handleChapterProgress(w http.ResponseWriter, r *http.Request, chID string) {
	if r.Method != http.MethodPost {
		writeErr(w, http.StatusMethodNotAllowed, "method not allowed")
		return
	}
	userID := s.resolveUser(r)
	if !s.checkUserPin(w, r, userID) {
		return
	}
	ch, err := s.DB.GetChapterForUser(userID, chID)
	if err != nil {
		writeErr(w, http.StatusNotFound, "capítulo não encontrado")
		return
	}

	var body struct {
		CurrentPage *int  `json:"current_page"`
		PageCount   *int  `json:"page_count"`
		IsCompleted *bool `json:"is_completed"`
		DeltaSec    int   `json:"delta_sec"`
		DeltaPages  int   `json:"delta_pages"`
	}
	if err := json.NewDecoder(r.Body).Decode(&body); err != nil {
		writeErr(w, http.StatusBadRequest, "json inválido")
		return
	}

	curPage := ch.CurrentPage
	if body.CurrentPage != nil {
		curPage = *body.CurrentPage
		if curPage < 0 {
			curPage = 0
		}
	}
	pageCount := ch.PageCount
	if body.PageCount != nil && *body.PageCount > 0 {
		pageCount = *body.PageCount
	}
	isCompleted := ch.IsCompleted
	if body.IsCompleted != nil {
		isCompleted = *body.IsCompleted
	}
	compInt := 0
	if isCompleted {
		compInt = 1
	}

	now := time.Now()
	nowMs := now.UnixMilli()

	// Only stamp last_read_at when actually reading or completing (not when unmarking completed)
	lastReadAt := ch.LastReadAt
	if body.IsCompleted == nil || *body.IsCompleted || body.DeltaSec > 0 || body.DeltaPages > 0 || (body.CurrentPage != nil && *body.CurrentPage > 0) {
		lastReadAt = nowMs
	}

	if pageCount != ch.PageCount && pageCount > 0 {
		_ = s.DB.UpdateChapterPageCount(ch.ID, pageCount)
	}
	_, err = s.DB.Conn.Exec(`
		INSERT INTO user_chapter_progress (user_id, chapter_id, current_page, is_completed, last_read_at)
		VALUES (?, ?, ?, ?, ?)
		ON CONFLICT(user_id, chapter_id) DO UPDATE SET
			current_page = excluded.current_page,
			is_completed = excluded.is_completed,
			last_read_at = excluded.last_read_at`,
		userID, ch.ID, curPage, compInt, lastReadAt)
	if err != nil {
		writeErr(w, http.StatusInternalServerError, err.Error())
		return
	}

	// Clamp suspiciously large heartbeat deltas (e.g., sleep/suspend) to 5 minutes max
	deltaSec := body.DeltaSec
	if deltaSec > 300 {
		deltaSec = 300
	}
	if deltaSec < 0 {
		deltaSec = 0
	}
	deltaPages := body.DeltaPages
	if deltaPages < 0 {
		deltaPages = 0
	}
	if deltaPages > 200 {
		deltaPages = 200
	}

	if deltaSec > 0 || deltaPages > 0 {
		dayKey := now.Format("2006-01-02")
		_, _ = s.DB.Conn.Exec(`
			INSERT INTO reading_sessions (user_id, chapter_id, started_at, duration_sec, pages_read, hour_of_day, day_key)
			VALUES (?, ?, ?, ?, ?, ?, ?)`,
			userID, ch.ID, nowMs, deltaSec, deltaPages, now.Hour(), dayKey)
	}

	_ = s.DB.SyncSeriesStateFromChaptersForUser(userID, ch.SeriesID)

	// Check if entire series is now 100% completed
	seriesCompleted := false
	if siblings, err := s.DB.ListChaptersBySeriesForUser(userID, ch.SeriesID); err == nil && len(siblings) > 0 {
		allDone := true
		for _, sib := range siblings {
			if !sib.IsCompleted {
				allDone = false
				break
			}
		}
		seriesCompleted = allDone
	}

	newlyUnlocked, _ := stats.EvaluateAndUnlock(s.DB, userID)
	writeJSON(w, http.StatusOK, map[string]any{
		"ok":               true,
		"series_completed": seriesCompleted,
		"newly_unlocked":   newlyUnlocked,
	})
}

// --- GET /api/history ---

func (s *Server) handleHistory(w http.ResponseWriter, r *http.Request) {
	userID := s.resolveUser(r)
	if !s.checkUserPin(w, r, userID) {
		return
	}
	includeHidden := r.URL.Query().Get("include_hidden") != "false"
	rows, err := s.DB.Conn.Query(`
		SELECT c.id, c.series_id, s.title, c.title, c.format, c.page_count, ucp.current_page,
		       ucp.is_completed, ucp.last_read_at, COALESCE(NULLIF(c.cover_hash,''), s.cover_hash, ''),
		       COALESCE(uss.is_hidden, 0)
		FROM user_chapter_progress ucp
		JOIN chapters c ON c.id = ucp.chapter_id
		JOIN series s ON s.id = c.series_id
		LEFT JOIN user_series_state uss ON uss.series_id = s.id AND uss.user_id = ucp.user_id
		WHERE ucp.user_id = ? AND ucp.last_read_at > 0
		ORDER BY ucp.last_read_at DESC
		LIMIT 150
	`, userID)
	if err != nil {
		writeErr(w, http.StatusInternalServerError, err.Error())
		return
	}
	defer rows.Close()

	type historyItem struct {
		ChapterID    string `json:"chapter_id"`
		SeriesID     string `json:"series_id"`
		SeriesTitle  string `json:"series_title"`
		ChapterTitle string `json:"chapter_title"`
		Format       string `json:"format"`
		PageCount    int    `json:"page_count"`
		CurrentPage  int    `json:"current_page"`
		IsCompleted  bool   `json:"is_completed"`
		LastReadAt   int64  `json:"last_read_at"`
		CoverHash    string `json:"cover_hash"`
		Percent      int    `json:"percent"`
		IsHidden     bool   `json:"is_hidden"`
	}

	var items []historyItem
	for rows.Next() {
		var it historyItem
		var comp, hidden int
		if err := rows.Scan(&it.ChapterID, &it.SeriesID, &it.SeriesTitle, &it.ChapterTitle, &it.Format,
			&it.PageCount, &it.CurrentPage, &comp, &it.LastReadAt, &it.CoverHash, &hidden); err == nil {
			it.IsCompleted = comp != 0
			it.IsHidden = hidden != 0
			if !includeHidden && it.IsHidden {
				continue
			}
			if it.IsCompleted {
				it.Percent = 100
			} else if it.PageCount > 0 {
				it.Percent = (it.CurrentPage * 100) / it.PageCount
			}
			items = append(items, it)
		}
	}
	if items == nil {
		items = []historyItem{}
	}
	writeJSON(w, http.StatusOK, map[string]any{"items": items})
}

// --- GET /api/stats & POST /api/achievements/ack ---

func (s *Server) handleStats(w http.ResponseWriter, r *http.Request) {
	userID := s.resolveUser(r)
	if !s.checkUserPin(w, r, userID) {
		return
	}
	includeHidden := s.DB.GetSettingBoolForUser(userID, "show_hidden")
	if q := r.URL.Query().Get("include_hidden"); q != "" {
		includeHidden = q == "true"
	}
	st, err := stats.ComputeWithOptions(s.DB, userID, includeHidden)
	if err != nil {
		writeErr(w, http.StatusInternalServerError, err.Error())
		return
	}
	writeJSON(w, http.StatusOK, st)
}

func (s *Server) handleAchievementsAck(w http.ResponseWriter, r *http.Request) {
	if r.Method != http.MethodPost {
		writeErr(w, http.StatusMethodNotAllowed, "method not allowed")
		return
	}
	userID := s.resolveUser(r)
	if !s.checkUserPin(w, r, userID) {
		return
	}
	var body struct {
		IDs []string `json:"ids"`
	}
	if err := json.NewDecoder(r.Body).Decode(&body); err != nil {
		writeErr(w, http.StatusBadRequest, "json inválido")
		return
	}
	if err := stats.AckAchievements(s.DB, userID, body.IDs); err != nil {
		writeErr(w, http.StatusInternalServerError, err.Error())
		return
	}
	writeJSON(w, http.StatusOK, map[string]any{"ok": true})
}

// --- GET / PATCH /api/settings ---

func (s *Server) handleSettings(w http.ResponseWriter, r *http.Request) {
	userID := s.resolveUser(r)
	if !s.checkUserPin(w, r, userID) {
		return
	}
	switch r.Method {
	case http.MethodGet:
		all, err := s.DB.GetAllSettingsForUser(userID)
		if err != nil {
			writeErr(w, http.StatusInternalServerError, err.Error())
			return
		}
		writeJSON(w, http.StatusOK, all)
	case http.MethodPatch:
		var patch map[string]any
		if err := json.NewDecoder(r.Body).Decode(&patch); err != nil {
			writeErr(w, http.StatusBadRequest, "json inválido")
			return
		}
		for k, v := range patch {
			if k == "content_protection" || k == "manager_pin_hash" {
				if !s.checkManagerPin(w, r) {
					return
				}
			}
			_ = s.DB.SetSettingForUser(userID, k, fmt.Sprintf("%v", v))
		}
		all, _ := s.DB.GetAllSettingsForUser(userID)
		writeJSON(w, http.StatusOK, all)
	default:
		writeErr(w, http.StatusMethodNotAllowed, "method not allowed")
	}
}

// --- /api/roots ---

func (s *Server) handleRoots(w http.ResponseWriter, r *http.Request) {
	switch r.Method {
	case http.MethodGet:
		roots, err := s.DB.ListRoots()
		if err != nil {
			writeErr(w, http.StatusInternalServerError, err.Error())
			return
		}
		writeJSON(w, http.StatusOK, map[string]any{"roots": roots})
	case http.MethodPost:
		if !s.checkManagerPin(w, r) {
			return
		}
		var body struct {
			Path string `json:"path"`
		}
		if err := json.NewDecoder(r.Body).Decode(&body); err != nil || strings.TrimSpace(body.Path) == "" {
			writeErr(w, http.StatusBadRequest, "informe um caminho válido")
			return
		}
		clean := filepath.Clean(strings.TrimSpace(body.Path))
		if filepath.Dir(clean) == clean {
			writeErr(w, http.StatusBadRequest, "abra a unidade e selecione uma pasta específica (não o disco inteiro como C:\\ ou /)")
			return
		}
		if !s.isPathAllowed(clean) {
			writeErr(w, http.StatusForbidden, "caminho fora da pasta permitida da biblioteca")
			return
		}
		fi, err := os.Stat(clean)
		if err != nil || !fi.IsDir() {
			writeErr(w, http.StatusBadRequest, "pasta não encontrada no servidor")
			return
		}
		s.Scanner.StopAndWait()
		root, err := s.DB.AddRoot(clean)
		if err != nil {
			writeErr(w, http.StatusConflict, "esta pasta já está cadastrada")
			return
		}
		s.Scanner.StartAsync()
		writeJSON(w, http.StatusCreated, root)
	default:
		writeErr(w, http.StatusMethodNotAllowed, "method not allowed")
	}
}

func (s *Server) handleRootByID(w http.ResponseWriter, r *http.Request) {
	if r.Method != http.MethodDelete {
		writeErr(w, http.StatusMethodNotAllowed, "method not allowed")
		return
	}
	if !s.checkManagerPin(w, r) {
		return
	}
	idStr := strings.TrimPrefix(r.URL.Path, "/api/roots/")
	id, err := strconv.ParseInt(strings.Trim(idStr, "/"), 10, 64)
	if err != nil {
		writeErr(w, http.StatusBadRequest, "id inválido")
		return
	}
	s.Scanner.StopAndWait()
	if err := s.DB.DeleteRoot(id); err != nil {
		writeErr(w, http.StatusInternalServerError, err.Error())
		return
	}
	writeJSON(w, http.StatusOK, map[string]any{"ok": true})
}

// --- /api/scan & /api/scan/status ---

func (s *Server) handleScanStart(w http.ResponseWriter, r *http.Request) {
	if r.Method != http.MethodPost {
		writeErr(w, http.StatusMethodNotAllowed, "method not allowed")
		return
	}
	started := s.Scanner.StartAsync()
	writeJSON(w, http.StatusOK, map[string]any{"started": started, "status": s.Scanner.Status()})
}

func (s *Server) handleScanStatus(w http.ResponseWriter, r *http.Request) {
	writeJSON(w, http.StatusOK, s.Scanner.Status())
}

// --- /api/avatar ---

func (s *Server) handleAvatar(w http.ResponseWriter, r *http.Request) {
	userID := s.resolveUser(r)
	avatarsDir := filepath.Join(s.DataDir, "avatars")
	_ = os.MkdirAll(avatarsDir, 0755)
	avatarPath := filepath.Join(avatarsDir, userID+".jpg")
	legacyPath := filepath.Join(s.DataDir, "avatar.jpg")

	switch r.Method {
	case http.MethodGet:
		openPath := avatarPath
		if _, err := os.Stat(openPath); err != nil && userID == db.DefaultUserID {
			openPath = legacyPath
		}
		f, err := os.Open(openPath)
		if err != nil {
			http.NotFound(w, r)
			return
		}
		defer f.Close()
		fi, err := f.Stat()
		if err != nil {
			http.NotFound(w, r)
			return
		}
		w.Header().Set("Content-Type", "image/jpeg")
		w.Header().Set("Cache-Control", "no-cache")
		http.ServeContent(w, r, "avatar.jpg", fi.ModTime(), f)
	case http.MethodPost:
		if !s.checkUserPin(w, r, userID) {
			return
		}
		data, err := io.ReadAll(io.LimitReader(r.Body, 4*1024*1024))
		if err != nil || len(data) == 0 {
			writeErr(w, http.StatusBadRequest, "imagem inválida")
			return
		}
		if err := os.WriteFile(avatarPath, data, 0644); err != nil {
			writeErr(w, http.StatusInternalServerError, err.Error())
			return
		}
		writeJSON(w, http.StatusOK, map[string]any{"ok": true})
	default:
		writeErr(w, http.StatusMethodNotAllowed, "method not allowed")
	}
}

// --- /api/users ---

func (s *Server) handleUsers(w http.ResponseWriter, r *http.Request) {
	switch r.Method {
	case http.MethodGet:
		users, err := s.DB.ListUsers()
		if err != nil {
			writeErr(w, http.StatusInternalServerError, err.Error())
			return
		}
		writeJSON(w, http.StatusOK, map[string]any{"users": users})
	case http.MethodPost:
		if !s.checkManagerPin(w, r) {
			return
		}
		var body struct {
			Name string `json:"name"`
			Pin  string `json:"pin"`
		}
		if err := json.NewDecoder(r.Body).Decode(&body); err != nil {
			writeErr(w, http.StatusBadRequest, "json inválido")
			return
		}
		pinHash := ""
		if strings.TrimSpace(body.Pin) != "" {
			pinHash = hashPin(body.Pin)
		}
		u, err := s.DB.CreateUser(body.Name, pinHash)
		if err != nil {
			writeErr(w, http.StatusBadRequest, err.Error())
			return
		}
		writeJSON(w, http.StatusCreated, map[string]any{"user": u})
	default:
		writeErr(w, http.StatusMethodNotAllowed, "method not allowed")
	}
}

func (s *Server) handleUserByID(w http.ResponseWriter, r *http.Request) {
	id := strings.Trim(strings.TrimPrefix(r.URL.Path, "/api/users/"), "/")
	if id == "" {
		writeErr(w, http.StatusBadRequest, "missing user id")
		return
	}
	switch r.Method {
	case http.MethodPatch:
		if !s.checkManagerPin(w, r) {
			return
		}
		var body struct {
			Name     *string `json:"name"`
			Pin      *string `json:"pin"`
			ClearPin bool    `json:"clear_pin"`
		}
		if err := json.NewDecoder(r.Body).Decode(&body); err != nil {
			writeErr(w, http.StatusBadRequest, "json inválido")
			return
		}
		var pinHashPtr *string
		if body.ClearPin {
			empty := ""
			pinHashPtr = &empty
		} else if body.Pin != nil && strings.TrimSpace(*body.Pin) != "" {
			h := hashPin(*body.Pin)
			pinHashPtr = &h
		}
		if err := s.DB.UpdateUser(id, body.Name, pinHashPtr); err != nil {
			writeErr(w, http.StatusBadRequest, err.Error())
			return
		}
		u, _ := s.DB.GetUser(id)
		writeJSON(w, http.StatusOK, map[string]any{"ok": true, "user": u})
	case http.MethodDelete:
		if !s.checkManagerPin(w, r) {
			return
		}
		if err := s.DB.DeleteUser(id); err != nil {
			writeErr(w, http.StatusBadRequest, err.Error())
			return
		}
		_ = os.Remove(filepath.Join(s.DataDir, "avatars", id+".jpg"))
		writeJSON(w, http.StatusOK, map[string]any{"ok": true})
	default:
		writeErr(w, http.StatusMethodNotAllowed, "method not allowed")
	}
}

func (s *Server) handleUserVerify(w http.ResponseWriter, r *http.Request) {
	if r.Method != http.MethodPost {
		writeErr(w, http.StatusMethodNotAllowed, "method not allowed")
		return
	}
	var body struct {
		UserID string `json:"user_id"`
		Pin    string `json:"pin"`
	}
	if err := json.NewDecoder(r.Body).Decode(&body); err != nil {
		writeErr(w, http.StatusBadRequest, "json inválido")
		return
	}
	u, err := s.DB.GetUser(body.UserID)
	if err != nil {
		writeErr(w, http.StatusNotFound, "perfil não encontrado")
		return
	}
	ok := u.PinHash == "" || (strings.TrimSpace(body.Pin) != "" && hashPin(body.Pin) == u.PinHash)
	writeJSON(w, http.StatusOK, map[string]any{"ok": ok, "user": u})
}

// --- Maintenance & System Info ---

func (s *Server) handleClearCovers(w http.ResponseWriter, r *http.Request) {
	if r.Method != http.MethodPost {
		writeErr(w, http.StatusMethodNotAllowed, "method not allowed")
		return
	}
	if !s.checkManagerPin(w, r) {
		return
	}
	removed, err := s.Covers.ClearAll()
	if err != nil {
		writeErr(w, http.StatusInternalServerError, err.Error())
		return
	}
	s.Scanner.StartAsync()
	writeJSON(w, http.StatusOK, map[string]any{"ok": true, "removed": removed})
}

func (s *Server) handleReset(w http.ResponseWriter, r *http.Request) {
	if r.Method != http.MethodPost {
		writeErr(w, http.StatusMethodNotAllowed, "method not allowed")
		return
	}
	if !s.checkManagerPin(w, r) {
		return
	}
	var body struct {
		Confirm bool `json:"confirm"`
	}
	if err := json.NewDecoder(r.Body).Decode(&body); err != nil || !body.Confirm {
		writeErr(w, http.StatusBadRequest, "confirmação obrigatória")
		return
	}
	userID := s.resolveUser(r)
	if err := s.DB.ResetUserDataForUser(userID); err != nil {
		writeErr(w, http.StatusInternalServerError, err.Error())
		return
	}
	writeJSON(w, http.StatusOK, map[string]any{"ok": true})
}

func (s *Server) handleSystemInfo(w http.ResponseWriter, r *http.Request) {
	var mem runtime.MemStats
	runtime.ReadMemStats(&mem)
	coverCount, coverBytes := s.Covers.DiskUsage()
	cbrBytes, cbrDir := archive.GlobalCBR.CacheStats()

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
	})
}

// --- Backup Export / Import (sentry_backup.json) ---

type backupPayload struct {
	Version      string              `json:"version"`
	ExportedAt   int64               `json:"exported_at"`
	Settings     map[string]string   `json:"settings"`
	SeriesState  []backupSeries      `json:"series"`
	Chapters     []backupChapter     `json:"chapters"`
	Sessions     []db.ReadingSession `json:"reading_sessions"`
	Achievements []backupAchievement `json:"achievements"`
}

type backupSeries struct {
	ID           string `json:"id"`
	Title        string `json:"title"`
	IsFavorite   bool   `json:"is_favorite"`
	ReadingState string `json:"reading_state"`
}

type backupChapter struct {
	ID          string `json:"id"`
	SeriesID    string `json:"series_id"`
	Title       string `json:"title"`
	CurrentPage int    `json:"current_page"`
	IsCompleted bool   `json:"is_completed"`
	LastReadAt  int64  `json:"last_read_at"`
}

type backupAchievement struct {
	ID         string `json:"id"`
	UnlockedAt int64  `json:"unlocked_at"`
	Notified   int    `json:"notified"`
}

func (s *Server) handleBackup(w http.ResponseWriter, r *http.Request) {
	switch r.Method {
	case http.MethodGet:
		payload := backupPayload{
			Version:    AppVersion,
			ExportedAt: time.Now().UnixMilli(),
		}
		payload.Settings, _ = s.DB.GetAllSettings()

		if seriesList, err := s.DB.ListAllSeries(); err == nil {
			for _, ser := range seriesList {
				payload.SeriesState = append(payload.SeriesState, backupSeries{
					ID:           ser.ID,
					Title:        ser.Title,
					IsFavorite:   ser.IsFavorite,
					ReadingState: ser.ReadingState,
				})
			}
		}
		if chList, err := s.DB.ListAllChapters(); err == nil {
			for _, ch := range chList {
				if ch.CurrentPage > 0 || ch.IsCompleted || ch.LastReadAt > 0 {
					payload.Chapters = append(payload.Chapters, backupChapter{
						ID:          ch.ID,
						SeriesID:    ch.SeriesID,
						Title:       ch.Title,
						CurrentPage: ch.CurrentPage,
						IsCompleted: ch.IsCompleted,
						LastReadAt:  ch.LastReadAt,
					})
				}
			}
		}
		if rows, err := s.DB.Conn.Query(`SELECT id, chapter_id, started_at, duration_sec, pages_read, hour_of_day, day_key FROM reading_sessions`); err == nil {
			for rows.Next() {
				var rs db.ReadingSession
				if rows.Scan(&rs.ID, &rs.ChapterID, &rs.StartedAt, &rs.DurationSec, &rs.PagesRead, &rs.HourOfDay, &rs.DayKey) == nil {
					payload.Sessions = append(payload.Sessions, rs)
				}
			}
			rows.Close()
		}
		if rows, err := s.DB.Conn.Query(`SELECT id, unlocked_at, notified FROM achievements`); err == nil {
			for rows.Next() {
				var a backupAchievement
				if rows.Scan(&a.ID, &a.UnlockedAt, &a.Notified) == nil {
					payload.Achievements = append(payload.Achievements, a)
				}
			}
			rows.Close()
		}

		w.Header().Set("Content-Type", "application/json; charset=utf-8")
		w.Header().Set("Content-Disposition", `attachment; filename="sentry_backup.json"`)
		_ = json.NewEncoder(w).Encode(payload)

	case http.MethodPost:
		if !s.checkManagerPin(w, r) {
			return
		}
		var payload backupPayload
		if err := json.NewDecoder(io.LimitReader(r.Body, 25*1024*1024)).Decode(&payload); err != nil {
			writeErr(w, http.StatusBadRequest, "arquivo de backup inválido")
			return
		}
		for k, v := range payload.Settings {
			_ = s.DB.SetSetting(k, v)
		}
		restoredSeries := 0
		for _, bs := range payload.SeriesState {
			fav := 0
			if bs.IsFavorite {
				fav = 1
			}
			res, err := s.DB.Conn.Exec(`UPDATE series SET is_favorite = ?, reading_state = ? WHERE id = ? OR title = ?`, fav, bs.ReadingState, bs.ID, bs.Title)
			if err == nil {
				if n, _ := res.RowsAffected(); n > 0 {
					restoredSeries++
				}
			}
		}
		restoredCh := 0
		for _, bc := range payload.Chapters {
			comp := 0
			if bc.IsCompleted {
				comp = 1
			}
			res, err := s.DB.Conn.Exec(`UPDATE chapters SET current_page = ?, is_completed = ?, last_read_at = ? WHERE id = ?`, bc.CurrentPage, comp, bc.LastReadAt, bc.ID)
			if err == nil {
				if n, _ := res.RowsAffected(); n > 0 {
					restoredCh++
				}
			}
		}
		if len(payload.Sessions) > 0 {
			_, _ = s.DB.Conn.Exec(`DELETE FROM reading_sessions`)
			for _, rs := range payload.Sessions {
				_, _ = s.DB.Conn.Exec(`INSERT INTO reading_sessions (chapter_id, started_at, duration_sec, pages_read, hour_of_day, day_key) VALUES (?, ?, ?, ?, ?, ?)`,
					rs.ChapterID, rs.StartedAt, rs.DurationSec, rs.PagesRead, rs.HourOfDay, rs.DayKey)
			}
		}
		for _, a := range payload.Achievements {
			_, _ = s.DB.Conn.Exec(`INSERT OR REPLACE INTO achievements (id, unlocked_at, notified) VALUES (?, ?, ?)`, a.ID, a.UnlockedAt, a.Notified)
		}
		writeJSON(w, http.StatusOK, map[string]any{
			"ok":                true,
			"restored_series":   restoredSeries,
			"restored_chapters": restoredCh,
			"restored_sessions": len(payload.Sessions),
		})
	default:
		writeErr(w, http.StatusMethodNotAllowed, "method not allowed")
	}
}
