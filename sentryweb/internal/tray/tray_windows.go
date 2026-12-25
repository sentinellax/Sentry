//go:build windows

package tray

import (
	"fmt"
	"os"
	"path/filepath"
	"runtime"
	"strings"
	"syscall"
	"unsafe"

	"golang.org/x/sys/windows/registry"
)

const (
	wmApp         = 0x8000
	wmTrayIcon    = wmApp + 1
	wmDestroy     = 0x0002
	wmCommand     = 0x0111
	wmLButtonUp   = 0x0202
	wmLButtonDbl  = 0x0203
	wmRButtonUp   = 0x0205
	wmContextMenu = 0x007B

	nimAdd    = 0x00000000
	nimModify = 0x00000001
	nimDelete = 0x00000002

	nifMessage = 0x00000001
	nifIcon    = 0x00000002
	nifTip     = 0x00000004
	nifInfo    = 0x00000010
	niifInfo   = 0x00000001

	mfString    = 0x00000000
	mfChecked   = 0x00000008
	mfSeparator = 0x00000800
	mfGrayed    = 0x00000001

	tpmRightButton = 0x0002
	tpmBottomAlign = 0x0020
	tpmReturnCmd   = 0x0100

	imageIcon      = 1
	lrLoadFromFile = 0x0010
	lrDefaultSize  = 0x0040

	cfUnicodeText = 13
	gmemMoveable  = 0x0002

	cmdOpenLibrary = 1001
	cmdOpenManager = 1002
	cmdCopyLanURL  = 1003
	cmdToggleAuto  = 1004
	cmdQuit        = 1099

	runRegPath = `Software\Microsoft\Windows\CurrentVersion\Run`
	runRegName = `SENTRYweb`
)

var (
	kernel32 = syscall.NewLazyDLL("kernel32.dll")
	user32   = syscall.NewLazyDLL("user32.dll")
	shell32  = syscall.NewLazyDLL("shell32.dll")

	procGetModuleHandleW = kernel32.NewProc("GetModuleHandleW")
	procCreateMutexW     = kernel32.NewProc("CreateMutexW")
	procGlobalAlloc      = kernel32.NewProc("GlobalAlloc")
	procGlobalLock       = kernel32.NewProc("GlobalLock")
	procGlobalUnlock     = kernel32.NewProc("GlobalUnlock")

	procRegisterClassExW   = user32.NewProc("RegisterClassExW")
	procCreateWindowExW    = user32.NewProc("CreateWindowExW")
	procDefWindowProcW     = user32.NewProc("DefWindowProcW")
	procGetMessageW        = user32.NewProc("GetMessageW")
	procTranslateMessage   = user32.NewProc("TranslateMessage")
	procDispatchMessageW   = user32.NewProc("DispatchMessageW")
	procPostQuitMessage    = user32.NewProc("PostQuitMessage")
	procDestroyWindow      = user32.NewProc("DestroyWindow")
	procCreatePopupMenu    = user32.NewProc("CreatePopupMenu")
	procDestroyMenu        = user32.NewProc("DestroyMenu")
	procAppendMenuW        = user32.NewProc("AppendMenuW")
	procTrackPopupMenu     = user32.NewProc("TrackPopupMenu")
	procGetCursorPos       = user32.NewProc("GetCursorPos")
	procSetForegroundWnd   = user32.NewProc("SetForegroundWindow")
	procPostMessageW       = user32.NewProc("PostMessageW")
	procLoadImageW         = user32.NewProc("LoadImageW")
	procLoadIconW          = user32.NewProc("LoadIconW")
	procOpenClipboard      = user32.NewProc("OpenClipboard")
	procEmptyClipboard     = user32.NewProc("EmptyClipboard")
	procSetClipboardData   = user32.NewProc("SetClipboardData")
	procCloseClipboard     = user32.NewProc("CloseClipboard")

	procShellNotifyIconW = shell32.NewProc("Shell_NotifyIconW")
	procShellExecuteW    = shell32.NewProc("ShellExecuteW")
)

type point struct {
	X, Y int32
}

type wndClassExW struct {
	CbSize        uint32
	Style         uint32
	LpfnWndProc   uintptr
	CbClsExtra    int32
	CbWndExtra    int32
	HInstance     uintptr
	HIcon         uintptr
	HCursor       uintptr
	HbrBackground uintptr
	LpszMenuName  *uint16
	LpszClassName *uint16
	HIconSm       uintptr
}

type msgStruct struct {
	HWnd    uintptr
	Message uint32
	WParam  uintptr
	LParam  uintptr
	Time    uint32
	Pt      point
}

type notifyIconDataW struct {
	CbSize           uint32
	HWnd             uintptr
	UID              uint32
	UFlags           uint32
	UCallbackMessage uint32
	HIcon            uintptr
	SzTip            [128]uint16
	DwState          uint32
	DwStateMask      uint32
	SzInfo           [256]uint16
	UVersion         uint32
	SzInfoTitle      [64]uint16
	DwInfoFlags      uint32
	GuidItem         [16]byte
	HBalloonIcon     uintptr
}

type Config struct {
	LocalURL   string
	LanURL     string
	IconBytes  []byte
	OnQuit     func()
}

var (
	activeCfg  Config
	activeHwnd uintptr
	activeNID  notifyIconDataW
	mutexHnd   uintptr
)

// AcquireSingleInstance creates a Windows named mutex.
// Returns false if another SENTRYweb instance is already running.
func AcquireSingleInstance() bool {
	name, _ := syscall.UTF16PtrFromString("Local\\SENTRYweb_SingleInstance_v1")
	h, _, err := procCreateMutexW.Call(0, 0, uintptr(unsafe.Pointer(name)))
	if h == 0 {
		return true
	}
	// ERROR_ALREADY_EXISTS = 183
	if errno, ok := err.(syscall.Errno); ok && errno == 183 {
		return false
	}
	mutexHnd = h
	return true
}

func OpenBrowser(targetURL string) {
	verb, _ := syscall.UTF16PtrFromString("open")
	u, _ := syscall.UTF16PtrFromString(targetURL)
	procShellExecuteW.Call(0, uintptr(unsafe.Pointer(verb)), uintptr(unsafe.Pointer(u)), 0, 0, 1)
}

func copyToClipboard(text string) {
	u16, err := syscall.UTF16FromString(text)
	if err != nil {
		return
	}
	size := uintptr(len(u16) * 2)
	hMem, _, _ := procGlobalAlloc.Call(gmemMoveable, size)
	if hMem == 0 {
		return
	}
	ptr, _, _ := procGlobalLock.Call(hMem)
	if ptr == 0 {
		return
	}
	dst := unsafe.Slice((*uint16)(unsafe.Pointer(ptr)), len(u16))
	copy(dst, u16)
	procGlobalUnlock.Call(hMem)

	r, _, _ := procOpenClipboard.Call(0)
	if r == 0 {
		return
	}
	defer procCloseClipboard.Call()
	procEmptyClipboard.Call()
	procSetClipboardData.Call(cfUnicodeText, hMem)
}

func isAutostartEnabled() bool {
	k, err := registry.OpenKey(registry.CURRENT_USER, runRegPath, registry.QUERY_VALUE)
	if err != nil {
		return false
	}
	defer k.Close()
	val, _, err := k.GetStringValue(runRegName)
	return err == nil && strings.TrimSpace(val) != ""
}

func setAutostart(enable bool) error {
	k, _, err := registry.CreateKey(registry.CURRENT_USER, runRegPath, registry.SET_VALUE)
	if err != nil {
		return err
	}
	defer k.Close()
	if !enable {
		err = k.DeleteValue(runRegName)
		if err == registry.ErrNotExist {
			return nil
		}
		return err
	}
	exe, err := os.Executable()
	if err != nil {
		return err
	}
	exe, _ = filepath.Abs(exe)
	cmd := fmt.Sprintf(`"%s" -no-browser`, exe)
	return k.SetStringValue(runRegName, cmd)
}

func loadTrayIcon(hInst uintptr, iconBytes []byte) uintptr {
	// 1. Write embedded icon.ico to temp file & load cleanly with LoadImageW
	if len(iconBytes) > 0 {
		tmpIco := filepath.Join(os.TempDir(), "sentryweb_tray.ico")
		if err := os.WriteFile(tmpIco, iconBytes, 0644); err == nil {
			p, _ := syscall.UTF16PtrFromString(tmpIco)
			h, _, _ := procLoadImageW.Call(0, uintptr(unsafe.Pointer(p)), imageIcon, 0, 0, lrLoadFromFile|lrDefaultSize)
			if h != 0 {
				return h
			}
		}
	}
	// 2. Try loading icon embedded in executable resource
	for _, id := range []uintptr{2, 1, 3} {
		h, _, _ := procLoadIconW.Call(hInst, id)
		if h != 0 {
			return h
		}
	}
	// 3. Fallback default system application icon (IDI_APPLICATION = 32512)
	h, _, _ := procLoadIconW.Call(0, 32512)
	return h
}

func setUTF16(dst []uint16, s string) {
	u, _ := syscall.UTF16FromString(s)
	n := len(u)
	if n > len(dst) {
		n = len(dst)
		u[n-1] = 0
	}
	for i := range dst {
		dst[i] = 0
	}
	copy(dst, u[:n])
}

func showBalloon(title, msg string) {
	nid := activeNID
	nid.UFlags = nifInfo
	nid.DwInfoFlags = niifInfo
	setUTF16(nid.SzInfoTitle[:], title)
	setUTF16(nid.SzInfo[:], msg)
	procShellNotifyIconW.Call(nimModify, uintptr(unsafe.Pointer(&nid)))
}

func showContextMenu(hwnd uintptr) {
	hMenu, _, _ := procCreatePopupMenu.Call()
	if hMenu == 0 {
		return
	}
	defer procDestroyMenu.Call(hMenu)

	addItem := func(flags uintptr, id uintptr, label string) {
		p, _ := syscall.UTF16PtrFromString(label)
		procAppendMenuW.Call(hMenu, flags, id, uintptr(unsafe.Pointer(p)))
	}

	addItem(mfString|mfGrayed, 0, "🛡️ SENTRYweb — Rodando")
	addItem(mfSeparator, 0, "")
	addItem(mfString, cmdOpenLibrary, "📖 Abrir Biblioteca ("+activeCfg.LocalURL+")")
	addItem(mfString, cmdOpenManager, "🛡️ Abrir SENTRYmanager")
	if activeCfg.LanURL != "" {
		addItem(mfString, cmdCopyLanURL, "📱 Copiar link do celular ("+activeCfg.LanURL+")")
	}
	addItem(mfSeparator, 0, "")

	autoFlags := uintptr(mfString)
	if isAutostartEnabled() {
		autoFlags |= mfChecked
	}
	addItem(autoFlags, cmdToggleAuto, "Iniciar com o Windows")
	addItem(mfSeparator, 0, "")
	addItem(mfString, cmdQuit, "✕ Sair do SENTRYweb")

	var pt point
	procGetCursorPos.Call(uintptr(unsafe.Pointer(&pt)))
	procSetForegroundWnd.Call(hwnd)
	cmd, _, _ := procTrackPopupMenu.Call(
		hMenu,
		tpmRightButton|tpmBottomAlign|tpmReturnCmd,
		uintptr(pt.X),
		uintptr(pt.Y),
		0,
		hwnd,
		0,
	)
	procPostMessageW.Call(hwnd, 0, 0, 0)

	switch cmd {
	case cmdOpenLibrary:
		OpenBrowser(activeCfg.LocalURL)
	case cmdOpenManager:
		OpenBrowser(activeCfg.LocalURL + "/#/manager")
	case cmdCopyLanURL:
		copyToClipboard(activeCfg.LanURL)
		showBalloon("SENTRYweb", "Link copiado: "+activeCfg.LanURL)
	case cmdToggleAuto:
		next := !isAutostartEnabled()
		if err := setAutostart(next); err == nil {
			if next {
				showBalloon("SENTRYweb", "Início automático com o Windows ATIVADO.")
			} else {
				showBalloon("SENTRYweb", "Início automático com o Windows DESATIVADO.")
			}
		}
	case cmdQuit:
		procDestroyWindow.Call(hwnd)
	}
}

func wndProc(hwnd uintptr, msg uint32, wParam, lParam uintptr) uintptr {
	switch msg {
	case wmTrayIcon:
		ev := uint32(lParam & 0xFFFF)
		switch ev {
		case wmLButtonUp, wmLButtonDbl:
			OpenBrowser(activeCfg.LocalURL)
		case wmRButtonUp, wmContextMenu:
			showContextMenu(hwnd)
		}
		return 0
	case wmDestroy:
		procShellNotifyIconW.Call(nimDelete, uintptr(unsafe.Pointer(&activeNID)))
		procPostQuitMessage.Call(0)
		return 0
	}
	ret, _, _ := procDefWindowProcW.Call(hwnd, uintptr(msg), wParam, lParam)
	return ret
}

// Run blocks on the Windows message loop managing the System Tray icon until Quit is requested.
func Run(cfg Config, stopCh <-chan struct{}) {
	runtime.LockOSThread()
	defer runtime.UnlockOSThread()

	activeCfg = cfg

	hInst, _, _ := procGetModuleHandleW.Call(0)
	clsName, _ := syscall.UTF16PtrFromString("SENTRYwebTrayWindowClass")
	hIcon := loadTrayIcon(hInst, cfg.IconBytes)

	wc := wndClassExW{
		CbSize:        uint32(unsafe.Sizeof(wndClassExW{})),
		LpfnWndProc:   syscall.NewCallback(wndProc),
		HInstance:     hInst,
		HIcon:         hIcon,
		HIconSm:       hIcon,
		LpszClassName: clsName,
	}
	procRegisterClassExW.Call(uintptr(unsafe.Pointer(&wc)))

	hwnd, _, _ := procCreateWindowExW.Call(
		0,
		uintptr(unsafe.Pointer(clsName)),
		uintptr(unsafe.Pointer(clsName)),
		0, 0, 0, 0, 0, 0, 0, hInst, 0,
	)
	if hwnd == 0 {
		<-stopCh
		return
	}
	activeHwnd = hwnd

	activeNID = notifyIconDataW{
		CbSize:           uint32(unsafe.Sizeof(notifyIconDataW{})),
		HWnd:             hwnd,
		UID:              1,
		UFlags:           nifMessage | nifIcon | nifTip | nifInfo,
		UCallbackMessage: wmTrayIcon,
		HIcon:            hIcon,
		DwInfoFlags:      niifInfo,
	}
	setUTF16(activeNID.SzTip[:], "SENTRYweb — "+cfg.LocalURL)
	setUTF16(activeNID.SzInfoTitle[:], "SENTRYweb rodando")
	if cfg.LanURL != "" {
		setUTF16(activeNID.SzInfo[:], "PC: "+cfg.LocalURL+"\nCelular: "+cfg.LanURL)
	} else {
		setUTF16(activeNID.SzInfo[:], "Acesse em "+cfg.LocalURL)
	}
	procShellNotifyIconW.Call(nimAdd, uintptr(unsafe.Pointer(&activeNID)))

	// Listen for OS signals / programmatic shutdown to close tray cleanly
	go func() {
		<-stopCh
		if activeHwnd != 0 {
			procPostMessageW.Call(activeHwnd, wmDestroy, 0, 0)
		}
	}()

	var m msgStruct
	for {
		r, _, _ := procGetMessageW.Call(uintptr(unsafe.Pointer(&m)), 0, 0, 0)
		if int32(r) <= 0 {
			break
		}
		procTranslateMessage.Call(uintptr(unsafe.Pointer(&m)))
		procDispatchMessageW.Call(uintptr(unsafe.Pointer(&m)))
	}

	if cfg.OnQuit != nil {
		cfg.OnQuit()
	}
}
