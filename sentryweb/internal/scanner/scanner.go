package scanner

import (
	"context"
	"os"
	"path/filepath"
	"sort"
	"strings"
	"sync"
	"time"

	"sentryweb/internal/applog"
	"sentryweb/internal/archive"
	"sentryweb/internal/covers"
	"sentryweb/internal/db"
	"sentryweb/internal/natural"
)

type Status struct {
	Running       bool   `json:"running"`
	Phase         string `json:"phase"`
	ScannedSeries int    `json:"scanned_series"`
	ScannedFiles  int    `json:"scanned_files"`
	LastRunAt     int64  `json:"last_run_at"`
	LastError     string `json:"last_error,omitempty"`
	CoversPending int    `json:"covers_pending"`
}

type Scanner struct {
	db     *db.DB
	covers *covers.Manager
	mu     sync.Mutex
	status Status
	cancel context.CancelFunc
	doneCh chan struct{}
}

func New(database *db.DB, coverMgr *covers.Manager) *Scanner {
	return &Scanner{
		db:     database,
		covers: coverMgr,
	}
}

func (s *Scanner) Status() Status {
	s.mu.Lock()
	st := s.status
	s.mu.Unlock()
	st.CoversPending = s.covers.PendingCount()
	return st
}

// StopAndWait cancels any running scan and waits until it fully stops.
func (s *Scanner) StopAndWait() {
	s.mu.Lock()
	cancel := s.cancel
	done := s.doneCh
	s.mu.Unlock()
	if cancel != nil {
		cancel()
	}
	if done != nil {
		<-done
	}
}

func (s *Scanner) StartAsync() bool {
	s.mu.Lock()
	if s.status.Running {
		s.mu.Unlock()
		return false
	}
	ctx, cancel := context.WithCancel(context.Background())
	done := make(chan struct{})
	s.cancel = cancel
	s.doneCh = done
	s.status.Running = true
	s.status.Phase = "Escaneando pastas..."
	s.status.ScannedSeries = 0
	s.status.ScannedFiles = 0
	s.status.LastError = ""
	s.mu.Unlock()

	go func() {
		defer close(done)
		defer cancel()
		s.run(ctx)
	}()
	return true
}

func (s *Scanner) RunSync() {
	s.StopAndWait()
	s.mu.Lock()
	ctx, cancel := context.WithCancel(context.Background())
	done := make(chan struct{})
	s.cancel = cancel
	s.doneCh = done
	s.status.Running = true
	s.status.Phase = "Escaneando pastas..."
	s.status.ScannedSeries = 0
	s.status.ScannedFiles = 0
	s.status.LastError = ""
	s.mu.Unlock()
	defer close(done)
	defer cancel()
	s.run(ctx)
}

type discoveredChapter struct {
	Title          string
	FilePath       string
	InternalPrefix string
	Format         string
	FileSize       int64
	FileMtime      int64
	PageCount      int
}

type discoveredSeries struct {
	RootID     int64
	Title      string
	FolderPath string
	Chapters   []discoveredChapter
}

func isSystemJunkDir(name string) bool {
	switch strings.ToLower(strings.TrimSpace(name)) {
	case "windows", "program files", "program files (x86)", "programdata",
		"$recycle.bin", "system volume information", "appdata", "perflogs",
		"recovery", "msocache", "node_modules", ".git", "proc", "sys", "dev":
		return true
	default:
		return false
	}
}

func (s *Scanner) run(ctx context.Context) {
	started := time.Now()
	applog.Scan("Scan incremental iniciado")
	defer func() {
		s.mu.Lock()
		s.status.Running = false
		s.status.Phase = "Pronto"
		s.status.LastRunAt = time.Now().UnixMilli()
		s.cancel = nil
		seriesN := s.status.ScannedSeries
		filesN := s.status.ScannedFiles
		s.mu.Unlock()
		applog.Scan("Scan concluído: %d obras, %d capítulos em %.2fs", seriesN, filesN, time.Since(started).Seconds())
	}()

	roots, err := s.db.ListRoots()
	if err != nil {
		s.setErr(err.Error())
		return
	}

	if len(roots) == 0 {
		// No monitored roots: clean any leftover series/chapters strictly
		_, _ = s.db.Conn.Exec(`DELETE FROM series`)
		return
	}

	cbzSubfolders := s.db.GetSettingBool("cbz_subfolders")
	individualCovers := s.db.GetSettingBool("individual_covers")
	lastSubfoldersMode := s.db.GetSetting("last_cbz_subfolders")
	cbzSubfoldersChanged := (lastSubfoldersMode != "" && (lastSubfoldersMode == "true") != cbzSubfolders) || (cbzSubfolders && s.db.GetSetting("cbr_subfolders_migrated") != "true")
	if cbzSubfolders {
		_ = s.db.SetSetting("last_cbz_subfolders", "true")
		_ = s.db.SetSetting("cbr_subfolders_migrated", "true")
	} else {
		_ = s.db.SetSetting("last_cbz_subfolders", "false")
	}

	// Existing chapters indexed by FilePath for instant incremental rescans (0 file opens for unchanged files!)
	existingByPath := make(map[string][]db.Chapter)
	if allCh, err := s.db.ListAllChapters(); err == nil {
		for _, ch := range allCh {
			existingByPath[ch.FilePath] = append(existingByPath[ch.FilePath], ch)
		}
	}

	seenSeries := make(map[string]bool)
	seenChapters := make(map[string]bool)

	for _, root := range roots {
		if ctx.Err() != nil {
			return
		}
		if !root.Enabled {
			continue
		}
		fi, err := os.Stat(root.Path)
		if err != nil || !fi.IsDir() {
			continue
		}

		seriesList := s.discoverRoot(ctx, root, cbzSubfolders, cbzSubfoldersChanged, existingByPath)
		for _, ds := range seriesList {
			if ctx.Err() != nil {
				return
			}
			if len(ds.Chapters) == 0 {
				continue
			}

			// Natural sort chapters inside the series
			sort.Slice(ds.Chapters, func(i, j int) bool {
				return natural.Less(ds.Chapters[i].Title, ds.Chapters[j].Title)
			})

			seriesID := db.StableID("series", ds.FolderPath)
			seenSeries[seriesID] = true

			tx, err := s.db.Conn.Begin()
			if err != nil {
				continue
			}

			now := time.Now().UnixMilli()
			_, err = tx.Exec(`
				INSERT INTO series (id, root_id, title, folder_path, updated_at)
				VALUES (?, ?, ?, ?, ?)
				ON CONFLICT(folder_path) DO UPDATE SET
					title = excluded.title,
					root_id = excluded.root_id
			`, seriesID, ds.RootID, ds.Title, ds.FolderPath, now)
			if err != nil {
				_ = tx.QueryRow(`SELECT id FROM series WHERE folder_path = ?`, ds.FolderPath).Scan(&seriesID)
				seenSeries[seriesID] = true
			}

			var firstChapterJob *covers.Job
			var firstCoverHash string
			var coverJobs []covers.Job

			for idx, ch := range ds.Chapters {
				chID := db.StableID("chapter", ch.FilePath, ch.InternalPrefix)
				seenChapters[chID] = true

				coverHash := covers.ComputeHash(ch.FilePath, ch.InternalPrefix, ch.FileMtime)
				hasCoverFile := s.covers.Exists(coverHash)
				storedCoverHash := ""
				if hasCoverFile {
					storedCoverHash = coverHash
				}

				_, _ = tx.Exec(`
					INSERT INTO chapters (id, series_id, title, file_path, internal_prefix, format, file_size, file_mtime, page_count, cover_hash, sort_order)
					VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)
					ON CONFLICT(file_path, internal_prefix) DO UPDATE SET
						series_id = excluded.series_id,
						title = excluded.title,
						format = excluded.format,
						file_size = excluded.file_size,
						file_mtime = excluded.file_mtime,
						page_count = CASE WHEN excluded.page_count > 0 THEN excluded.page_count ELSE chapters.page_count END,
						cover_hash = CASE WHEN excluded.cover_hash != '' THEN excluded.cover_hash ELSE chapters.cover_hash END,
						sort_order = excluded.sort_order
				`, chID, seriesID, ch.Title, ch.FilePath, ch.InternalPrefix, ch.Format, ch.FileSize, ch.FileMtime, ch.PageCount, storedCoverHash, idx)

				if idx == 0 {
					firstCoverHash = coverHash
					job := covers.Job{
						ChapterID:      chID,
						SeriesID:       seriesID,
						SetSeriesCover: true,
						Format:         ch.Format,
						FilePath:       ch.FilePath,
						InternalPrefix: ch.InternalPrefix,
						Hash:           coverHash,
					}
					firstChapterJob = &job
					if hasCoverFile {
						_, _ = tx.Exec(`UPDATE series SET cover_hash = ? WHERE id = ?`, coverHash, seriesID)
					}
				} else if individualCovers && !hasCoverFile && ch.Format != "PDF" {
					coverJobs = append(coverJobs, covers.Job{
						ChapterID:      chID,
						SeriesID:       seriesID,
						SetSeriesCover: false,
						Format:         ch.Format,
						FilePath:       ch.FilePath,
						InternalPrefix: ch.InternalPrefix,
						Hash:           coverHash,
					})
				}

				s.mu.Lock()
				s.status.ScannedFiles++
				s.mu.Unlock()
			}

			_ = tx.Commit()

			// Enqueue series cover first so the shelf populates covers immediately!
			if firstChapterJob != nil && !s.covers.Exists(firstCoverHash) {
				s.covers.Enqueue(*firstChapterJob)
			}
			for _, j := range coverJobs {
				s.covers.Enqueue(j)
			}

			s.mu.Lock()
			s.status.ScannedSeries++
			s.mu.Unlock()
		}
	}

	// Strictly prune anything outside the currently configured roots or deleted from disk
	if ctx.Err() == nil {
		s.pruneMissing(roots, seenSeries, seenChapters)
	}
}

func (s *Scanner) setErr(msg string) {
	s.mu.Lock()
	s.status.LastError = msg
	s.mu.Unlock()
}

// discoverRoot follows BookFormat.kt 1:1 rules:
// - Folder containing archive/book files (.cbz/.zip/.cbr/.rar/.pdf/.epub) is a Series, NEVER an IMG book.
// - Folder containing only images is an IMG book/chapter.
// - Loose archive files at root level become 1-file Series (or multi-chapter if CBZ has subfolders).
func (s *Scanner) discoverRoot(ctx context.Context, root db.LibraryRoot, cbzSubfolders, cbzSubfoldersChanged bool, existingByPath map[string][]db.Chapter) []discoveredSeries {
	var results []discoveredSeries
	entries, err := os.ReadDir(root.Path)
	if err != nil {
		return nil
	}

	// Check if root itself is an IMG-only folder
	rootHasBooks := false
	rootHasSubdirs := false
	rootImgCount := 0
	for _, e := range entries {
		if natural.IsHiddenPath(e.Name()) {
			continue
		}
		if e.IsDir() {
			rootHasSubdirs = true
		} else if natural.DetectArchiveFormat(e.Name()) != "" {
			rootHasBooks = true
		} else if natural.IsImageFile(e.Name()) {
			rootImgCount++
		}
	}

	if !rootHasBooks && !rootHasSubdirs && rootImgCount > 0 {
		info, _ := os.Stat(root.Path)
		mtime := int64(0)
		if info != nil {
			mtime = info.ModTime().Unix()
		}
		results = append(results, discoveredSeries{
			RootID:     root.ID,
			Title:      filepath.Base(root.Path),
			FolderPath: root.Path,
			Chapters: []discoveredChapter{{
				Title:     filepath.Base(root.Path),
				FilePath:  root.Path,
				Format:    "IMG",
				FileMtime: mtime,
				PageCount: rootImgCount,
			}},
		})
		return results
	}

	for _, e := range entries {
		if ctx.Err() != nil {
			return results
		}
		if natural.IsHiddenPath(e.Name()) {
			continue
		}
		fullPath := filepath.Join(root.Path, e.Name())

		if e.IsDir() {
			if isSystemJunkDir(e.Name()) {
				continue
			}
			if ds := s.scanSeriesFolder(ctx, root.ID, fullPath, cbzSubfolders, cbzSubfoldersChanged, existingByPath); ds != nil {
				results = append(results, *ds)
			}
		} else {
			fmtName := natural.DetectArchiveFormat(e.Name())
			if fmtName == "" {
				continue
			}
			info, err := e.Info()
			if err != nil {
				continue
			}
			chapters := s.inspectBookFile(fullPath, fmtName, info, cbzSubfolders, cbzSubfoldersChanged, existingByPath)
			if len(chapters) > 0 {
				results = append(results, discoveredSeries{
					RootID:     root.ID,
					Title:      natural.CleanDisplayName(e.Name()),
					FolderPath: fullPath,
					Chapters:   chapters,
				})
			}
		}
	}

	return results
}

func (s *Scanner) scanSeriesFolder(ctx context.Context, rootID int64, dirPath string, cbzSubfolders, cbzSubfoldersChanged bool, existingByPath map[string][]db.Chapter) *discoveredSeries {
	if ctx.Err() != nil {
		return nil
	}
	entries, err := os.ReadDir(dirPath)
	if err != nil {
		return nil
	}

	var chapters []discoveredChapter
	hasBookArchives := false
	directImgCount := 0

	for _, e := range entries {
		if natural.IsHiddenPath(e.Name()) {
			continue
		}
		if !e.IsDir() {
			if natural.DetectArchiveFormat(e.Name()) != "" {
				hasBookArchives = true
			} else if natural.IsImageFile(e.Name()) {
				directImgCount++
			}
		}
	}

	// Process archives and child subdirectories inside this series folder
	for _, e := range entries {
		if ctx.Err() != nil {
			return nil
		}
		if natural.IsHiddenPath(e.Name()) {
			continue
		}
		fullPath := filepath.Join(dirPath, e.Name())
		if !e.IsDir() {
			fmtName := natural.DetectArchiveFormat(e.Name())
			if fmtName == "" {
				continue
			}
			info, err := e.Info()
			if err != nil {
				continue
			}
			chapters = append(chapters, s.inspectBookFile(fullPath, fmtName, info, cbzSubfolders, cbzSubfoldersChanged, existingByPath)...)
		} else {
			if isSystemJunkDir(e.Name()) {
				continue
			}
			subChapters := s.scanNestedDir(ctx, fullPath, e.Name(), 1, cbzSubfolders, cbzSubfoldersChanged, existingByPath)
			chapters = append(chapters, subChapters...)
		}
	}

	// BookFormat.kt Rule 1: ONLY treat folder as IMG book if it has NO book archives and NO sub-chapters
	if !hasBookArchives && len(chapters) == 0 && directImgCount > 0 {
		info, _ := os.Stat(dirPath)
		mtime := int64(0)
		if info != nil {
			mtime = info.ModTime().Unix()
		}
		chapters = append(chapters, discoveredChapter{
			Title:     filepath.Base(dirPath),
			FilePath:  dirPath,
			Format:    "IMG",
			FileMtime: mtime,
			PageCount: directImgCount,
		})
	}

	if len(chapters) == 0 {
		return nil
	}

	return &discoveredSeries{
		RootID:     rootID,
		Title:      filepath.Base(dirPath),
		FolderPath: dirPath,
		Chapters:   chapters,
	}
}

func (s *Scanner) scanNestedDir(ctx context.Context, dirPath, prefixTitle string, depth int, cbzSubfolders, cbzSubfoldersChanged bool, existingByPath map[string][]db.Chapter) []discoveredChapter {
	if ctx.Err() != nil || depth > 3 {
		return nil
	}
	entries, err := os.ReadDir(dirPath)
	if err != nil {
		return nil
	}
	var out []discoveredChapter
	hasArchives := false
	imgCount := 0
	for _, e := range entries {
		if ctx.Err() != nil {
			return out
		}
		if natural.IsHiddenPath(e.Name()) {
			continue
		}
		full := filepath.Join(dirPath, e.Name())
		if !e.IsDir() {
			if fmtName := natural.DetectArchiveFormat(e.Name()); fmtName != "" {
				hasArchives = true
				if info, err := e.Info(); err == nil {
					chs := s.inspectBookFile(full, fmtName, info, cbzSubfolders, cbzSubfoldersChanged, existingByPath)
					for i := range chs {
						if !strings.HasPrefix(strings.ToLower(chs[i].Title), strings.ToLower(prefixTitle)) {
							chs[i].Title = prefixTitle + " - " + chs[i].Title
						}
					}
					out = append(out, chs...)
				}
			} else if natural.IsImageFile(e.Name()) {
				imgCount++
			}
		} else {
			if isSystemJunkDir(e.Name()) {
				continue
			}
			sub := s.scanNestedDir(ctx, full, prefixTitle+" - "+e.Name(), depth+1, cbzSubfolders, cbzSubfoldersChanged, existingByPath)
			out = append(out, sub...)
		}
	}
	if !hasArchives && len(out) == 0 && imgCount > 0 {
		info, _ := os.Stat(dirPath)
		mtime := int64(0)
		if info != nil {
			mtime = info.ModTime().Unix()
		}
		out = append(out, discoveredChapter{
			Title:     prefixTitle,
			FilePath:  dirPath,
			Format:    "IMG",
			FileMtime: mtime,
			PageCount: imgCount,
		})
	}
	return out
}

func (s *Scanner) inspectBookFile(filePath, fmtName string, info os.FileInfo, cbzSubfolders, cbzSubfoldersChanged bool, existingByPath map[string][]db.Chapter) []discoveredChapter {
	size := info.Size()
	mtime := info.ModTime().Unix()
	baseTitle := natural.CleanDisplayName(info.Name())

	// Incremental fast-path: if file size & mtime haven't changed, reuse cached DB chapters immediately (0 disk reads!)
	if prevList, ok := existingByPath[filePath]; ok && len(prevList) > 0 {
		if !((fmtName == "CBZ" || fmtName == "CBR") && cbzSubfoldersChanged) && prevList[0].FileSize == size && prevList[0].FileMtime == mtime {
			var reused []discoveredChapter
			for _, p := range prevList {
				reused = append(reused, discoveredChapter{
					Title:          p.Title,
					FilePath:       p.FilePath,
					InternalPrefix: p.InternalPrefix,
					Format:         p.Format,
					FileSize:       size,
					FileMtime:      mtime,
					PageCount:      p.PageCount,
				})
			}
			return reused
		}
	}

	switch fmtName {
	case "CBZ":
		subs, total, err := archive.InspectCBZSubfolders(filePath)
		if err != nil {
			return nil
		}
		if cbzSubfolders && len(subs) > 1 {
			var out []discoveredChapter
			for _, sub := range subs {
				out = append(out, discoveredChapter{
					Title:          sub.Title,
					FilePath:       filePath,
					InternalPrefix: sub.Prefix,
					Format:         "CBZ",
					FileSize:       size,
					FileMtime:      mtime,
					PageCount:      sub.PageCount,
				})
			}
			return out
		}
		if total == 0 {
			return nil
		}
		return []discoveredChapter{{
			Title:     baseTitle,
			FilePath:  filePath,
			Format:    "CBZ",
			FileSize:  size,
			FileMtime: mtime,
			PageCount: total,
		}}

	case "CBR":
		if cbzSubfolders {
			if subs, total, err := archive.InspectCBRSubfolders(filePath); err == nil {
				if len(subs) > 1 {
					var out []discoveredChapter
					for _, sub := range subs {
						out = append(out, discoveredChapter{
							Title:          sub.Title,
							FilePath:       filePath,
							InternalPrefix: sub.Prefix,
							Format:         "CBR",
							FileSize:       size,
							FileMtime:      mtime,
							PageCount:      sub.PageCount,
						})
					}
					return out
				}
				if total > 0 {
					return []discoveredChapter{{
						Title:     baseTitle,
						FilePath:  filePath,
						Format:    "CBR",
						FileSize:  size,
						FileMtime: mtime,
						PageCount: total,
					}}
				}
			}
		}
		// Fast catalog fallback when tool is unavailable; page_count is filled automatically by cover worker or on first open!
		return []discoveredChapter{{
			Title:     baseTitle,
			FilePath:  filePath,
			Format:    "CBR",
			FileSize:  size,
			FileMtime: mtime,
			PageCount: 0,
		}}

	case "EPUB":
		pageCount := 0
		if m, err := archive.ParseEpub(filePath); err == nil {
			pageCount = len(m.Spine)
		}
		return []discoveredChapter{{
			Title:     baseTitle,
			FilePath:  filePath,
			Format:    "EPUB",
			FileSize:  size,
			FileMtime: mtime,
			PageCount: pageCount,
		}}

	case "MOBI":
		pageCount := 0
		if m, err := archive.ParseMobi(filePath); err == nil {
			pageCount = len(m.Spine)
		}
		return []discoveredChapter{{
			Title:     baseTitle,
			FilePath:  filePath,
			Format:    "MOBI",
			FileSize:  size,
			FileMtime: mtime,
			PageCount: pageCount,
		}}

	case "PDF":
		return []discoveredChapter{{
			Title:     baseTitle,
			FilePath:  filePath,
			Format:    "PDF",
			FileSize:  size,
			FileMtime: mtime,
			PageCount: 0,
		}}
	}

	return nil
}

func isInsideAnyRoot(target string, roots []db.LibraryRoot) bool {
	absTarget, err := filepath.Abs(target)
	if err != nil {
		return false
	}
	for _, r := range roots {
		if !r.Enabled {
			continue
		}
		absRoot, err := filepath.Abs(r.Path)
		if err != nil {
			continue
		}
		rel, err := filepath.Rel(absRoot, absTarget)
		if err == nil && (rel == "." || (!strings.HasPrefix(rel, "..") && !filepath.IsAbs(rel))) {
			return true
		}
	}
	return false
}

func (s *Scanner) pruneMissing(roots []db.LibraryRoot, seenSeries, seenChapters map[string]bool) {
	activeRootIDs := make(map[int64]bool)
	for _, r := range roots {
		if r.Enabled {
			activeRootIDs[r.ID] = true
		}
	}

	if allCh, err := s.db.ListAllChapters(); err == nil {
		for _, ch := range allCh {
			if !seenChapters[ch.ID] {
				// Delete if outside active roots OR no longer exists on disk
				if !isInsideAnyRoot(ch.FilePath, roots) {
					_, _ = s.db.Conn.Exec(`DELETE FROM chapters WHERE id = ?`, ch.ID)
				} else if _, err := os.Stat(ch.FilePath); os.IsNotExist(err) {
					_, _ = s.db.Conn.Exec(`DELETE FROM chapters WHERE id = ?`, ch.ID)
				}
			}
		}
	}
	if allS, err := s.db.ListAllSeries(); err == nil {
		for _, ser := range allS {
			if !activeRootIDs[ser.RootID] || !isInsideAnyRoot(ser.FolderPath, roots) {
				_, _ = s.db.Conn.Exec(`DELETE FROM series WHERE id = ?`, ser.ID)
				continue
			}
			if !seenSeries[ser.ID] {
				var cnt int
				_ = s.db.Conn.QueryRow(`SELECT COUNT(*) FROM chapters WHERE series_id = ?`, ser.ID).Scan(&cnt)
				if cnt == 0 {
					_, _ = s.db.Conn.Exec(`DELETE FROM series WHERE id = ?`, ser.ID)
				}
			}
		}
	}
}
