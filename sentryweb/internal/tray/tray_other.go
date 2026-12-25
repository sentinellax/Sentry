//go:build !windows

package tray

type Config struct {
	LocalURL  string
	LanURL    string
	IconBytes []byte
	OnQuit    func()
}

func AcquireSingleInstance() bool { return true }
func OpenBrowser(_ string)        {}

// Run on Linux/Pi 3 simply blocks until stopCh is closed (headless server mode).
func Run(cfg Config, stopCh <-chan struct{}) {
	<-stopCh
	if cfg.OnQuit != nil {
		cfg.OnQuit()
	}
}
