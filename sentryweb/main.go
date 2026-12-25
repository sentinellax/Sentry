package main

import (
	"context"
	"embed"
	"flag"
	"fmt"
	"io/fs"
	"log"
	"net"
	"net/http"
	"os"
	"os/signal"
	"path/filepath"
	"runtime"
	"strconv"
	"strings"
	"syscall"
	"time"

	"sentryweb/internal/api"
	"sentryweb/internal/applog"
	"sentryweb/internal/archive"
	"sentryweb/internal/covers"
	"sentryweb/internal/db"
	"sentryweb/internal/scanner"
	"sentryweb/internal/sysinfo"
	"sentryweb/internal/tray"
)

//go:embed all:web
var embeddedWeb embed.FS

func envOr(key, fallback string) string {
	if v := strings.TrimSpace(os.Getenv(key)); v != "" {
		return v
	}
	return fallback
}

func defaultDataDir() string {
	if v := strings.TrimSpace(os.Getenv("SENTRY_DATA_DIR")); v != "" {
		return v
	}
	// On Windows portable mode, keep data/ next to SENTRYweb.exe even if launched via shortcut or Windows Run key
	if runtime.GOOS == "windows" {
		if exe, err := os.Executable(); err == nil {
			exeDir := filepath.Dir(exe)
			// If running from dist/ inside dev repo, store next to exe
			return filepath.Join(exeDir, "data")
		}
	}
	return "./data"
}

func pickBestLanIP(ips []string) string {
	// Prefer typical home LAN IPs (192.168.x.x, 10.x.x.x) over WSL/VPN adapters
	for _, ip := range ips {
		if strings.HasPrefix(ip, "192.168.") {
			return ip
		}
	}
	for _, ip := range ips {
		if strings.HasPrefix(ip, "10.") {
			return ip
		}
	}
	if len(ips) > 0 {
		return ips[0]
	}
	return ""
}

func listenWithFallback(host string, requestedPort int) (net.Listener, int, error) {
	// Try requestedPort first; on Windows auto-fallback up to +20 ports if busy
	maxAttempts := 1
	if runtime.GOOS == "windows" {
		maxAttempts = 20
	}
	var lastErr error
	for i := 0; i < maxAttempts; i++ {
		p := requestedPort + i
		ln, err := net.Listen("tcp", fmt.Sprintf("%s:%d", host, p))
		if err == nil {
			return ln, p, nil
		}
		lastErr = err
	}
	return nil, 0, lastErr
}

func main() {
	defaultPort := envOr("SENTRY_PORT", "8080")
	defaultData := defaultDataDir()
	defaultLib := envOr("SENTRY_DEFAULT_LIBRARY", "")
	defaultCbrTmp := envOr("SENTRY_CBR_TMP", "")

	port := flag.String("port", defaultPort, "HTTP listen port")
	host := flag.String("host", "0.0.0.0", "HTTP listen host")
	dataDir := flag.String("data", defaultData, "Directory for SQLite DB, covers cache and avatar")
	libDir := flag.String("library", defaultLib, "Optional default library folder (auto-registered if DB has no roots)")
	cbrTmp := flag.String("cbr-tmp", defaultCbrTmp, "Optional tmpfs/RAM directory for CBR LRU cache")
	noBrowser := flag.Bool("no-browser", false, "Do not auto-open browser on Windows startup")
	noTray := flag.Bool("no-tray", false, "Run headless without Windows system tray icon")
	flag.Parse()

	absData, err := filepath.Abs(*dataDir)
	if err != nil {
		log.Fatalf("invalid data dir: %v", err)
	}
	_ = os.MkdirAll(absData, 0755)
	activeURLFile := filepath.Join(absData, "active_url.txt")

	// Windows single-instance check: if SENTRYweb.exe is already running in tray, just open its URL!
	if runtime.GOOS == "windows" && !*noTray {
		if !tray.AcquireSingleInstance() {
			target := "http://localhost:" + *port
			if raw, err := os.ReadFile(activeURLFile); err == nil {
				if s := strings.TrimSpace(string(raw)); s != "" {
					target = s
				}
			}
			if !*noBrowser {
				tray.OpenBrowser(target)
			}
			return
		}
	}

	if *cbrTmp != "" {
		archive.GlobalCBR.SetBaseDir(*cbrTmp)
	}

	database, err := db.Open(absData)
	if err != nil {
		log.Fatalf("failed to open sqlite db: %v", err)
	}
	defer database.Close()

	if *libDir != "" {
		if added, err := database.EnsureDefaultRoot(*libDir); err != nil {
			applog.Warn("Default library root %q: %v", *libDir, err)
		} else if added {
			applog.Scan("Auto-registered default library root: %s", *libDir)
		}
	}

	coverMgr := covers.NewManager(absData, database)
	defer coverMgr.Stop()

	sc := scanner.New(database, coverMgr)

	if roots, err := database.ListRoots(); err == nil {
		if len(roots) > 0 {
			sc.StartAsync()
		} else {
			_, _ = database.Conn.Exec(`DELETE FROM series`)
		}
	}

	apiServer := api.NewServer(database, coverMgr, sc, absData)

	mux := http.NewServeMux()
	apiServer.RegisterRoutes(mux)

	webFS, err := fs.Sub(embeddedWeb, "web")
	if err != nil {
		log.Fatalf("failed to open embedded web fs: %v", err)
	}
	fileServer := http.FileServer(http.FS(webFS))
	mux.HandleFunc("/", func(w http.ResponseWriter, r *http.Request) {
		p := strings.TrimPrefix(r.URL.Path, "/")
		if p == "" {
			p = "index.html"
		}
		if strings.HasPrefix(p, "vendor/") {
			w.Header().Set("Cache-Control", "public, max-age=604800")
		} else if p == "sw.js" || p == "manifest.json" || p == "index.html" {
			w.Header().Set("Cache-Control", "no-cache")
		}
		if _, err := fs.Stat(webFS, p); err != nil {
			r.URL.Path = "/"
		}
		fileServer.ServeHTTP(w, r)
	})

	reqPort, err := strconv.Atoi(*port)
	if err != nil || reqPort <= 0 {
		reqPort = 8080
	}
	ln, boundPort, err := listenWithFallback(*host, reqPort)
	if err != nil {
		log.Fatalf("failed to bind port %d: %v", reqPort, err)
	}

	localURL := fmt.Sprintf("http://localhost:%d", boundPort)
	lanIP := pickBestLanIP(sysinfo.Collect(absData).LanIPs)
	lanURL := ""
	if lanIP != "" {
		lanURL = fmt.Sprintf("http://%s:%d", lanIP, boundPort)
	}
	_ = os.WriteFile(activeURLFile, []byte(localURL), 0644)

	srv := &http.Server{
		Handler:           mux,
		ReadHeaderTimeout: 15 * time.Second,
	}

	stopCh := make(chan struct{})
	sigCh := make(chan os.Signal, 1)
	signal.Notify(sigCh, os.Interrupt, syscall.SIGTERM)
	go func() {
		<-sigCh
		close(stopCh)
	}()

	go func() {
		if boundPort != reqPort {
			applog.Warn("Porta %d ocupada — usando porta alternativa %d", reqPort, boundPort)
		}
		applog.Info("🛡️ SENTRYweb v%s listening on http://%s:%d (data=%s, cbr_tool=%s)", api.AppVersion, *host, boundPort, absData, archive.GlobalCBR.ToolInfo())
		if err := srv.Serve(ln); err != nil && err != http.ErrServerClosed {
			log.Fatalf("server error: %v", err)
		}
	}()

	// Auto-open browser on Windows double-click (unless -no-browser)
	if runtime.GOOS == "windows" && !*noBrowser {
		go func() {
			time.Sleep(450 * time.Millisecond)
			tray.OpenBrowser(localURL)
		}()
	}

	shutdown := func() {
		applog.Info("Encerrando SENTRYweb...")
		_ = os.Remove(activeURLFile)
		archive.GlobalCBR.CleanupAll()
		ctx, cancel := context.WithTimeout(context.Background(), 5*time.Second)
		defer cancel()
		_ = srv.Shutdown(ctx)
	}

	if runtime.GOOS == "windows" && !*noTray {
		iconBytes, _ := embeddedWeb.ReadFile("web/icon.ico")
		tray.Run(tray.Config{
			LocalURL:  localURL,
			LanURL:    lanURL,
			IconBytes: iconBytes,
			OnQuit:    shutdown,
		}, stopCh)
	} else {
		<-stopCh
		shutdown()
	}
}
