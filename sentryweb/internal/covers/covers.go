package covers

import (
	"bytes"
	"crypto/sha1"
	"encoding/hex"
	"fmt"
	"image"
	_ "image/gif"
	"image/jpeg"
	_ "image/png"
	"os"
	"path/filepath"
	"runtime"
	"sync"

	"golang.org/x/image/bmp"
	"golang.org/x/image/draw"
	_ "golang.org/x/image/webp"

	"sentryweb/internal/archive"
	"sentryweb/internal/db"
)

const (
	TargetW = 300
	TargetH = 450
)

type Job struct {
	ChapterID      string
	SeriesID       string
	SetSeriesCover bool
	Format         string
	FilePath       string
	InternalPrefix string
	Hash           string
}

type Manager struct {
	dir     string
	db      *db.DB
	queue   chan Job
	mu      sync.Mutex
	queued  map[string]bool
	pending int
	stopCh  chan struct{}
}

func NewManager(dataDir string, database *db.DB) *Manager {
	dir := filepath.Join(dataDir, "covers")
	_ = os.MkdirAll(dir, 0755)
	m := &Manager{
		dir:    dir,
		db:     database,
		queue:  make(chan Job, 2048),
		queued: make(map[string]bool),
		stopCh: make(chan struct{}),
	}
	go m.worker()
	return m
}

func (m *Manager) Stop() {
	close(m.stopCh)
}

func ComputeHash(filePath, internalPrefix string, mtime int64) string {
	h := sha1.New()
	h.Write([]byte(fmt.Sprintf("%s|%s|%d", filePath, internalPrefix, mtime)))
	return hex.EncodeToString(h.Sum(nil))[:16]
}

func (m *Manager) PathFor(hash string) string {
	return filepath.Join(m.dir, hash+".jpg")
}

func (m *Manager) Exists(hash string) bool {
	if hash == "" {
		return false
	}
	_, err := os.Stat(m.PathFor(hash))
	return err == nil
}

func (m *Manager) Enqueue(job Job) {
	if job.Hash == "" || m.Exists(job.Hash) {
		return
	}
	// PDF covers are generated client-side by pdf.js on first open (or fallback placeholder)
	if job.Format == "PDF" {
		return
	}
	m.mu.Lock()
	if m.queued[job.Hash] {
		m.mu.Unlock()
		return
	}
	m.queued[job.Hash] = true
	m.pending++
	m.mu.Unlock()

	select {
	case m.queue <- job:
	default:
		m.mu.Lock()
		delete(m.queued, job.Hash)
		m.pending--
		m.mu.Unlock()
	}
}

func (m *Manager) PendingCount() int {
	m.mu.Lock()
	defer m.mu.Unlock()
	return m.pending
}

// Single low-priority worker goroutine so Raspberry Pi 3 stays <150 MB RAM.
func (m *Manager) worker() {
	for {
		select {
		case <-m.stopCh:
			return
		case job := <-m.queue:
			m.process(job)
			m.mu.Lock()
			delete(m.queued, job.Hash)
			if m.pending > 0 {
				m.pending--
			}
			m.mu.Unlock()
			runtime.Gosched()
		}
	}
}

func (m *Manager) process(job Job) {
	if m.Exists(job.Hash) {
		m.linkHashes(job)
		return
	}
	var raw []byte
	var err error
	if job.Format == "CBR" {
		// Populate CBR page_count for free while extracting its cover
		pages, lerr := archive.GlobalCBR.ListPagesQuick(job.FilePath)
		if lerr != nil {
			return
		}
		pages = archive.FilterPagesByPrefix(pages, job.InternalPrefix)
		if len(pages) == 0 {
			return
		}
		if job.ChapterID != "" {
			_ = m.db.UpdateChapterPageCount(job.ChapterID, len(pages))
		}
		raw, _, err = archive.GlobalCBR.ReadSingleImage(job.FilePath, pages[0])
	} else {
		raw, err = archive.ReadCoverBytes(job.Format, job.FilePath, job.InternalPrefix)
	}
	if err != nil || len(raw) == 0 {
		return
	}
	if err := m.SaveResized(job.Hash, raw); err != nil {
		return
	}
	m.linkHashes(job)
}

func (m *Manager) linkHashes(job Job) {
	if job.ChapterID != "" {
		_ = m.db.UpdateChapterCoverHash(job.ChapterID, job.Hash)
	}
	if job.SetSeriesCover && job.SeriesID != "" {
		_ = m.db.UpdateSeriesCoverHash(job.SeriesID, job.Hash)
	}
}

// SaveResized decodes JPEG/PNG/GIF/WebP/BMP, center-crops/scales to 300x450 JPEG q=82.
func (m *Manager) SaveResized(hash string, raw []byte) error {
	img, _, err := image.Decode(bytes.NewReader(raw))
	if err != nil {
		// Fallback for BMP
		img, err = bmp.Decode(bytes.NewReader(raw))
		if err != nil {
			return fmt.Errorf("decode cover: %w", err)
		}
	}

	b := img.Bounds()
	srcW, srcH := b.Dx(), b.Dy()
	if srcW <= 0 || srcH <= 0 {
		return fmt.Errorf("empty image")
	}

	// Scale to cover 300x450 while keeping aspect ratio (or fit nicely for tall covers)
	dst := image.NewRGBA(image.Rect(0, 0, TargetW, TargetH))

	// Compute center-crop rectangle in source matching 2:3 aspect ratio
	targetAspect := float64(TargetW) / float64(TargetH)
	srcAspect := float64(srcW) / float64(srcH)

	cropRect := b
	if srcAspect > targetAspect {
		// Wider (e.g., double-page spread): keep left/center or crop width
		newW := int(float64(srcH) * targetAspect)
		offsetX := (srcW - newW) / 2
		cropRect = image.Rect(b.Min.X+offsetX, b.Min.Y, b.Min.X+offsetX+newW, b.Max.Y)
	} else if srcAspect < targetAspect {
		// Taller (e.g., webtoon strip): crop from top!
		newH := int(float64(srcW) / targetAspect)
		cropRect = image.Rect(b.Min.X, b.Min.Y, b.Max.X, b.Min.Y+newH)
	}

	draw.BiLinear.Scale(dst, dst.Bounds(), img, cropRect, draw.Over, nil)

	tmpPath := m.PathFor(hash) + ".tmp"
	f, err := os.Create(tmpPath)
	if err != nil {
		return err
	}
	err = jpeg.Encode(f, dst, &jpeg.Options{Quality: 82})
	closeErr := f.Close()
	if err != nil {
		_ = os.Remove(tmpPath)
		return err
	}
	if closeErr != nil {
		_ = os.Remove(tmpPath)
		return closeErr
	}
	return os.Rename(tmpPath, m.PathFor(hash))
}

func (m *Manager) ClearAll() (int, error) {
	entries, err := os.ReadDir(m.dir)
	if err != nil {
		return 0, err
	}
	removed := 0
	for _, e := range entries {
		if !e.IsDir() {
			if err := os.Remove(filepath.Join(m.dir, e.Name())); err == nil {
				removed++
			}
		}
	}
	_, _ = m.db.Conn.Exec(`UPDATE chapters SET cover_hash = ''`)
	_, _ = m.db.Conn.Exec(`UPDATE series SET cover_hash = ''`)
	return removed, nil
}

func (m *Manager) DiskUsage() (int, int64) {
	entries, err := os.ReadDir(m.dir)
	if err != nil {
		return 0, 0
	}
	count := 0
	var size int64
	for _, e := range entries {
		if !e.IsDir() {
			if info, err := e.Info(); err == nil {
				count++
				size += info.Size()
			}
		}
	}
	return count, size
}
