package archive

import (
	"crypto/sha1"
	"encoding/hex"
	"fmt"
	"io"
	"os"
	"os/exec"
	"path/filepath"
	"runtime"
	"sort"
	"strings"
	"sync"
	"time"

	"sentryweb/internal/natural"
)

const MaxCBRCacheBytes int64 = 64 * 1024 * 1024 // 64 MB RAM cache cap

type cbrCacheEntry struct {
	key       string
	dir       string
	pages     []string
	sizeBytes int64
	lastUsed  time.Time
}

type cbrTool struct {
	name string
	path string
}

type CBRManager struct {
	mu       sync.Mutex
	baseDir  string
	toolName string
	toolPath string
	tools    []cbrTool
	entries  map[string]*cbrCacheEntry
	total    int64
}

var GlobalCBR = newCBRManager()

func newCBRManager() *CBRManager {
	baseDir := strings.TrimSpace(os.Getenv("SENTRY_CBR_TMP"))
	if baseDir == "" {
		baseDir = filepath.Join(os.TempDir(), "sentryweb_cbr")
		if runtime.GOOS == "linux" {
			if fi, err := os.Stat("/dev/shm"); err == nil && fi.IsDir() {
				baseDir = "/dev/shm/sentryweb_cbr"
			}
		}
	}
	_ = os.MkdirAll(baseDir, 0755)

	m := &CBRManager{
		baseDir: baseDir,
		entries: make(map[string]*cbrCacheEntry),
	}
	m.detectTool()
	return m
}

func (m *CBRManager) SetBaseDir(dir string) {
	if strings.TrimSpace(dir) == "" {
		return
	}
	m.mu.Lock()
	defer m.mu.Unlock()
	m.baseDir = dir
	_ = os.MkdirAll(dir, 0755)
}

func (m *CBRManager) detectTool() {
	exeDir := ""
	if exe, err := os.Executable(); err == nil {
		exeDir = filepath.Dir(exe)
	}
	candidates := []struct {
		name string
		bins []string
	}{
		{"unrar", []string{
			filepath.Join(exeDir, "unrar.exe"),
			filepath.Join(exeDir, "UnRAR.exe"),
			"unrar", "unrar-nonfree",
			`C:\Program Files\WinRAR\UnRAR.exe`,
			`C:\Program Files (x86)\WinRAR\UnRAR.exe`,
		}},
		{"bsdtar", []string{"bsdtar"}},
		{"7z", []string{
			filepath.Join(exeDir, "7z.exe"),
			"7z", "7zz",
			`C:\Program Files\7-Zip\7z.exe`,
			`C:\Program Files (x86)\7-Zip\7z.exe`,
		}},
	}
	m.tools = nil
	m.toolName = ""
	m.toolPath = ""
	seen := make(map[string]bool)
	for _, c := range candidates {
		for _, bin := range c.bins {
			if bin == "" || bin == "unrar.exe" || bin == "UnRAR.exe" || bin == "7z.exe" {
				continue
			}
			var found string
			if p, err := exec.LookPath(bin); err == nil {
				found = p
			} else if _, err := os.Stat(bin); err == nil {
				found = bin
			}
			if found != "" && !seen[c.name] {
				seen[c.name] = true
				m.tools = append(m.tools, cbrTool{name: c.name, path: found})
				if m.toolName == "" {
					m.toolName = c.name
					m.toolPath = found
				}
				break
			}
		}
	}
}

func isZipMagic(filePath string) bool {
	f, err := os.Open(filePath)
	if err != nil {
		return false
	}
	defer f.Close()
	var hdr [2]byte
	if _, err := io.ReadFull(f, hdr[:]); err != nil {
		return false
	}
	return hdr[0] == 'P' && hdr[1] == 'K'
}

func (m *CBRManager) ToolInfo() string {
	if m.toolName == "" {
		return "none (instale unrar, bsdtar ou 7z)"
	}
	return m.toolName
}

func (m *CBRManager) CacheStats() (int64, string) {
	m.mu.Lock()
	defer m.mu.Unlock()
	return m.total, m.baseDir
}

func (m *CBRManager) CleanupAll() {
	m.mu.Lock()
	defer m.mu.Unlock()
	for k, e := range m.entries {
		_ = os.RemoveAll(e.dir)
		delete(m.entries, k)
	}
	m.total = 0
}

func fileKey(filePath string) string {
	h := sha1.Sum([]byte(filePath))
	return hex.EncodeToString(h[:])[:16]
}

func (m *CBRManager) ListPagesQuick(filePath string) ([]string, error) {
	if isZipMagic(filePath) {
		return ListCBZPages(filePath, "")
	}
	m.mu.Lock()
	key := fileKey(filePath)
	if entry, ok := m.entries[key]; ok {
		entry.lastUsed = time.Now()
		cp := append([]string(nil), entry.pages...)
		m.mu.Unlock()
		return cp, nil
	}
	tools := append([]cbrTool(nil), m.tools...)
	m.mu.Unlock()

	if len(tools) == 0 {
		return nil, fmt.Errorf("nenhum extrator RAR encontrado (instale unrar, bsdtar ou 7z)")
	}

	var lastErr error
	for _, tl := range tools {
		var cmd *exec.Cmd
		switch tl.name {
		case "unrar":
			cmd = exec.Command(tl.path, "lb", "-p-", filePath)
		case "bsdtar":
			cmd = exec.Command(tl.path, "-tf", filePath)
		case "7z":
			cmd = exec.Command(tl.path, "l", "-slt", "-ba", filePath)
		}
		out, err := cmd.Output()
		if err != nil {
			lastErr = fmt.Errorf("list cbr (%s): %w", tl.name, err)
			continue
		}

		var pages []string
		lines := strings.Split(string(out), "\n")
		for _, line := range lines {
			line = strings.TrimSpace(strings.TrimSuffix(line, "\r"))
			if tl.name == "7z" {
				if !strings.HasPrefix(line, "Path = ") {
					continue
				}
				line = strings.TrimPrefix(line, "Path = ")
			}
			if line == "" {
				continue
			}
			if natural.IsImageFile(line) {
				pages = append(pages, line)
			}
		}
		sort.Slice(pages, func(i, j int) bool {
			return natural.Less(pages[i], pages[j])
		})
		return pages, nil
	}
	return nil, lastErr
}

func (m *CBRManager) ReadSingleImage(filePath, entryName string) ([]byte, string, error) {
	if isZipMagic(filePath) {
		return ReadCBZEntry(filePath, entryName)
	}
	m.mu.Lock()
	if entry, ok := m.entries[fileKey(filePath)]; ok {
		entry.lastUsed = time.Now()
		for _, p := range entry.pages {
			if p == entryName || filepath.Base(p) == filepath.Base(entryName) {
				full := filepath.Join(entry.dir, filepath.FromSlash(p))
				m.mu.Unlock()
				data, err := os.ReadFile(full)
				return data, MimeFromName(p), err
			}
		}
	}
	tools := append([]cbrTool(nil), m.tools...)
	m.mu.Unlock()

	if len(tools) == 0 {
		return nil, "", fmt.Errorf("extrator RAR indisponível")
	}

	var lastErr error
	for _, tl := range tools {
		var cmd *exec.Cmd
		switch tl.name {
		case "unrar":
			cmd = exec.Command(tl.path, "p", "-inul", "-p-", filePath, entryName)
		case "bsdtar":
			cmd = exec.Command(tl.path, "-xOf", filePath, entryName)
		case "7z":
			cmd = exec.Command(tl.path, "e", "-so", "-bd", filePath, entryName)
		}
		data, err := cmd.Output()
		if err != nil {
			lastErr = fmt.Errorf("extract cbr entry (%s): %w", tl.name, err)
			continue
		}
		return data, MimeFromName(entryName), nil
	}
	return nil, "", lastErr
}

func (m *CBRManager) EnsureExtracted(filePath string) (*cbrCacheEntry, error) {
	if isZipMagic(filePath) {
		pages, err := ListCBZPages(filePath, "")
		if err != nil {
			return nil, err
		}
		return &cbrCacheEntry{key: fileKey(filePath), pages: pages}, nil
	}

	m.mu.Lock()
	defer m.mu.Unlock()

	if len(m.tools) == 0 {
		return nil, fmt.Errorf("nenhum utilitário RAR encontrado no sistema (instale unrar, bsdtar ou 7z)")
	}

	key := fileKey(filePath)
	if e, ok := m.entries[key]; ok {
		if _, err := os.Stat(e.dir); err == nil {
			e.lastUsed = time.Now()
			return e, nil
		}
		m.total -= e.sizeBytes
		delete(m.entries, key)
	}

	m.evictLocked(MaxCBRCacheBytes / 2)

	targetDir := filepath.Join(m.baseDir, key)
	var extracted bool
	var lastErr error
	for _, tl := range m.tools {
		_ = os.RemoveAll(targetDir)
		if err := os.MkdirAll(targetDir, 0755); err != nil {
			return nil, err
		}
		var cmd *exec.Cmd
		switch tl.name {
		case "unrar":
			cmd = exec.Command(tl.path, "x", "-o+", "-inul", "-p-", filePath, targetDir+string(os.PathSeparator))
		case "bsdtar":
			cmd = exec.Command(tl.path, "-xf", filePath, "-C", targetDir)
		case "7z":
			cmd = exec.Command(tl.path, "x", "-y", "-bd", "-o"+targetDir, filePath)
		}
		if out, err := cmd.CombinedOutput(); err != nil {
			lastErr = fmt.Errorf("extract cbr failed (%s): %v %s", tl.name, err, string(out))
			continue
		}
		extracted = true
		break
	}
	if !extracted {
		_ = os.RemoveAll(targetDir)
		return nil, lastErr
	}

	var pages []string
	var sizeBytes int64
	_ = filepath.Walk(targetDir, func(p string, info os.FileInfo, err error) error {
		if err != nil || info.IsDir() {
			return nil
		}
		sizeBytes += info.Size()
		rel, err := filepath.Rel(targetDir, p)
		if err != nil {
			return nil
		}
		relSlash := filepath.ToSlash(rel)
		if natural.IsImageFile(relSlash) {
			pages = append(pages, relSlash)
		}
		return nil
	})

	sort.Slice(pages, func(i, j int) bool {
		return natural.Less(pages[i], pages[j])
	})

	entry := &cbrCacheEntry{
		key:       key,
		dir:       targetDir,
		pages:     pages,
		sizeBytes: sizeBytes,
		lastUsed:  time.Now(),
	}
	m.entries[key] = entry
	m.total += sizeBytes

	m.evictExceptLocked(MaxCBRCacheBytes, key)

	return entry, nil
}

func (m *CBRManager) evictLocked(targetBytes int64) {
	m.evictExceptLocked(targetBytes, "")
}

func (m *CBRManager) evictExceptLocked(targetBytes int64, keepKey string) {
	for m.total > targetBytes {
		var oldest *cbrCacheEntry
		for k, e := range m.entries {
			if k == keepKey {
				continue
			}
			if oldest == nil || e.lastUsed.Before(oldest.lastUsed) {
				oldest = e
			}
		}
		if oldest == nil {
			break
		}
		_ = os.RemoveAll(oldest.dir)
		m.total -= oldest.sizeBytes
		if m.total < 0 {
			m.total = 0
		}
		delete(m.entries, oldest.key)
	}
}

func InspectCBRSubfolders(filePath string) ([]CBZSubfolder, int, error) {
	pages, err := GlobalCBR.ListPagesQuick(filePath)
	if err != nil {
		return nil, 0, err
	}
	return GroupImageSubfolders(pages), len(pages), nil
}

func (m *CBRManager) ReadPage(filePath, internalPrefix string, idx int) ([]byte, string, error) {
	if isZipMagic(filePath) {
		pages, err := ListCBZPages(filePath, internalPrefix)
		if err != nil {
			return nil, "", err
		}
		if idx < 0 || idx >= len(pages) {
			return nil, "", fmt.Errorf("page index out of bounds: %d/%d", idx, len(pages))
		}
		return ReadCBZEntry(filePath, pages[idx])
	}
	entry, err := m.EnsureExtracted(filePath)
	if err != nil {
		return nil, "", err
	}
	pages := FilterPagesByPrefix(entry.pages, internalPrefix)
	if idx < 0 || idx >= len(pages) {
		return nil, "", fmt.Errorf("page index out of bounds: %d/%d", idx, len(pages))
	}
	rel := pages[idx]
	full := filepath.Join(entry.dir, filepath.FromSlash(rel))
	data, err := os.ReadFile(full)
	if err != nil {
		return nil, "", err
	}
	return data, MimeFromName(rel), nil
}
