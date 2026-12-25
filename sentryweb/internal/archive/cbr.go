package archive

import (
	"crypto/sha1"
	"encoding/hex"
	"fmt"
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

type CBRManager struct {
	mu       sync.Mutex
	baseDir  string
	toolName string
	toolPath string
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
	for _, c := range candidates {
		for _, bin := range c.bins {
			if bin == "" || bin == "unrar.exe" || bin == "UnRAR.exe" || bin == "7z.exe" {
				continue
			}
			if p, err := exec.LookPath(bin); err == nil {
				m.toolName = c.name
				m.toolPath = p
				return
			}
			if _, err := os.Stat(bin); err == nil {
				m.toolName = c.name
				m.toolPath = bin
				return
			}
		}
	}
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
	m.mu.Lock()
	key := fileKey(filePath)
	if entry, ok := m.entries[key]; ok {
		entry.lastUsed = time.Now()
		cp := append([]string(nil), entry.pages...)
		m.mu.Unlock()
		return cp, nil
	}
	toolName := m.toolName
	toolPath := m.toolPath
	m.mu.Unlock()

	if toolPath == "" {
		return nil, fmt.Errorf("nenhum extrator RAR encontrado (instale unrar, bsdtar ou 7z)")
	}

	var cmd *exec.Cmd
	switch toolName {
	case "unrar":
		cmd = exec.Command(toolPath, "lb", "-p-", filePath)
	case "bsdtar":
		cmd = exec.Command(toolPath, "-tf", filePath)
	case "7z":
		cmd = exec.Command(toolPath, "l", "-slt", "-ba", filePath)
	}
	out, err := cmd.Output()
	if err != nil {
		return nil, fmt.Errorf("list cbr (%s): %w", toolName, err)
	}

	var pages []string
	lines := strings.Split(string(out), "\n")
	for _, line := range lines {
		line = strings.TrimSpace(strings.TrimSuffix(line, "\r"))
		if toolName == "7z" {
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

func (m *CBRManager) ReadSingleImage(filePath, entryName string) ([]byte, string, error) {
	if m.toolPath == "" {
		return nil, "", fmt.Errorf("extrator RAR indisponível")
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
	toolName := m.toolName
	toolPath := m.toolPath
	m.mu.Unlock()

	var cmd *exec.Cmd
	switch toolName {
	case "unrar":
		cmd = exec.Command(toolPath, "p", "-inul", "-p-", filePath, entryName)
	case "bsdtar":
		cmd = exec.Command(toolPath, "-xOf", filePath, entryName)
	case "7z":
		cmd = exec.Command(toolPath, "e", "-so", "-bd", filePath, entryName)
	}
	data, err := cmd.Output()
	if err != nil {
		return nil, "", fmt.Errorf("extract cbr entry: %w", err)
	}
	return data, MimeFromName(entryName), nil
}

func (m *CBRManager) EnsureExtracted(filePath string) (*cbrCacheEntry, error) {
	m.mu.Lock()
	defer m.mu.Unlock()

	if m.toolPath == "" {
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
	_ = os.RemoveAll(targetDir)
	if err := os.MkdirAll(targetDir, 0755); err != nil {
		return nil, err
	}

	var cmd *exec.Cmd
	switch m.toolName {
	case "unrar":
		cmd = exec.Command(m.toolPath, "x", "-o+", "-inul", "-p-", filePath, targetDir+string(os.PathSeparator))
	case "bsdtar":
		cmd = exec.Command(m.toolPath, "-xf", filePath, "-C", targetDir)
	case "7z":
		cmd = exec.Command(m.toolPath, "x", "-y", "-bd", "-o"+targetDir, filePath)
	}
	if out, err := cmd.CombinedOutput(); err != nil {
		_ = os.RemoveAll(targetDir)
		return nil, fmt.Errorf("extract cbr failed (%s): %v %s", m.toolName, err, string(out))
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

func (m *CBRManager) ReadPage(filePath string, idx int) ([]byte, string, error) {
	entry, err := m.EnsureExtracted(filePath)
	if err != nil {
		return nil, "", err
	}
	if idx < 0 || idx >= len(entry.pages) {
		return nil, "", fmt.Errorf("page index out of bounds: %d/%d", idx, len(entry.pages))
	}
	rel := entry.pages[idx]
	full := filepath.Join(entry.dir, filepath.FromSlash(rel))
	data, err := os.ReadFile(full)
	if err != nil {
		return nil, "", err
	}
	return data, MimeFromName(rel), nil
}
