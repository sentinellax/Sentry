package main

import (
	"archive/zip"
	"bytes"
	"encoding/binary"
	"flag"
	"fmt"
	"image"
	_ "image/gif"
	"image/jpeg"
	_ "image/png"
	"io"
	"os"
	"path/filepath"
	"runtime"
	"sort"
	"strconv"
	"strings"
	"sync"
	"syscall"
	"unicode"
	"unsafe"

	_ "golang.org/x/image/bmp"
	"golang.org/x/image/draw"
	_ "golang.org/x/image/webp"
)

const (
	sentVersion  = 1
	sentAlign    = 128
	pixDXT1      = 1
	headerSize   = 64
	tocEntrySize = 32
)

type sliceOut struct {
	logicalPage uint32
	sliceY      uint16
	width       uint16
	height      uint16
	stride      uint32
	flags       uint8
	payload     []byte
}

func alignUp(v, a int) int { return (v + a - 1) &^ (a - 1) }

func naturalLess(a, b string) bool {
	ia, ib := 0, 0
	for ia < len(a) && ib < len(b) {
		ca, cb := rune(a[ia]), rune(b[ib])
		if unicode.IsDigit(ca) && unicode.IsDigit(cb) {
			ja := ia
			for ja < len(a) && unicode.IsDigit(rune(a[ja])) {
				ja++
			}
			jb := ib
			for jb < len(b) && unicode.IsDigit(rune(b[jb])) {
				jb++
			}
			na, _ := strconv.Atoi(a[ia:ja])
			nb, _ := strconv.Atoi(b[ib:jb])
			if na != nb {
				return na < nb
			}
			ia, ib = ja, jb
			continue
		}
		la, lb := unicode.ToLower(ca), unicode.ToLower(cb)
		if la != lb {
			return la < lb
		}
		ia++
		ib++
	}
	return len(a) < len(b)
}

func isImgName(name string) bool {
	switch strings.ToLower(filepath.Ext(name)) {
	case ".jpg", ".jpeg", ".png", ".webp", ".bmp", ".gif":
		return true
	}
	return false
}

func rgb888To565(r, g, b uint8) uint16 {
	return (uint16(r>>3) << 11) | (uint16(g>>2) << 5) | uint16(b>>3)
}

func encodeDXT1(img image.Image) ([]byte, int, int, int) {
	b := img.Bounds()
	w, h := b.Dx(), b.Dy()
	nw := max(4, (w+3)&^3)
	nh := max(4, (h+3)&^3)

	rgba := image.NewRGBA(image.Rect(0, 0, nw, nh))
	draw.Draw(rgba, image.Rect(0, 0, w, h), img, b.Min, draw.Src)

	out := make([]byte, (nw/4)*(nh/4)*8)
	pos := 0
	pix := rgba.Pix
	stride := rgba.Stride

	for by := 0; by < nh; by += 4 {
		for bx := 0; bx < nw; bx += 4 {
			var block [16][3]uint8
			minR, minG, minB := uint8(255), uint8(255), uint8(255)
			maxR, maxG, maxB := uint8(0), uint8(0), uint8(0)
			idx := 0
			for dy := 0; dy < 4; dy++ {
				rowOff := (by+dy)*stride + bx*4
				for dx := 0; dx < 4; dx++ {
					off := rowOff + dx*4
					r, g, bl := pix[off], pix[off+1], pix[off+2]
					block[idx] = [3]uint8{r, g, bl}
					idx++
					if r < minR {
						minR = r
					}
					if g < minG {
						minG = g
					}
					if bl < minB {
						minB = bl
					}
					if r > maxR {
						maxR = r
					}
					if g > maxG {
						maxG = g
					}
					if bl > maxB {
						maxB = bl
					}
				}
			}

			c0 := rgb888To565(maxR, maxG, maxB)
			c1 := rgb888To565(minR, minG, minB)
			if c0 < c1 {
				c0, c1 = c1, c0
				maxR, maxG, maxB, minR, minG, minB = minR, minG, minB, maxR, maxG, maxB
			}

			var bits uint32
			if c0 != c1 {
				pal := [4][3]int{
					{int(maxR), int(maxG), int(maxB)},
					{int(minR), int(minG), int(minB)},
					{(2*int(maxR) + int(minR)) / 3, (2*int(maxG) + int(minG)) / 3, (2*int(maxB) + int(minB)) / 3},
					{(int(maxR) + 2*int(minR)) / 3, (int(maxG) + 2*int(minG)) / 3, (int(maxB) + 2*int(minB)) / 3},
				}
				for i := 0; i < 16; i++ {
					r, g, bl := int(block[i][0]), int(block[i][1]), int(block[i][2])
					bestI, bestD := 0, 1<<30
					for pi := 0; pi < 4; pi++ {
						dr, dg, db := r-pal[pi][0], g-pal[pi][1], bl-pal[pi][2]
						if d := dr*dr + dg*dg + db*db; d < bestD {
							bestD, bestI = d, pi
						}
					}
					bits |= uint32(bestI) << (uint(i) * 2)
				}
			}

			binary.LittleEndian.PutUint16(out[pos:], c0)
			binary.LittleEndian.PutUint16(out[pos+2:], c1)
			binary.LittleEndian.PutUint32(out[pos+4:], bits)
			pos += 8
		}
	}
	return out, nw, nh, (nw / 4) * 8
}

func resizeImage(src image.Image, newW, newH int) image.Image {
	dst := image.NewRGBA(image.Rect(0, 0, newW, newH))
	draw.CatmullRom.Scale(dst, dst.Bounds(), src, src.Bounds(), draw.Over, nil)
	return dst
}

func makeCoverThumb(img image.Image) []byte {
	b := img.Bounds()
	cw, ch := b.Dx(), b.Dy()
	cropH := ch
	if cropH > cw*2 {
		cropH = min(ch, (cw*4)/3)
	}
	sub := image.NewRGBA(image.Rect(0, 0, cw, cropH))
	draw.Draw(sub, sub.Bounds(), img, image.Pt(b.Min.X, b.Min.Y), draw.Src)

	tw, th := 272, (cropH*272)/cw
	if th > 384 {
		th = 384
		tw = (cw * 384) / cropH
	}
	tw, th = max(4, tw), max(4, th)
	scaled := resizeImage(sub, tw, th)
	var buf bytes.Buffer
	_ = jpeg.Encode(&buf, scaled, &jpeg.Options{Quality: 92})
	return buf.Bytes()
}

type rawPage struct {
	name string
	data []byte
}

func loadRawPages(srcPath string) ([]rawPage, error) {
	info, err := os.Stat(srcPath)
	if err != nil {
		return nil, err
	}
	var pages []rawPage
	if info.IsDir() {
		err = filepath.Walk(srcPath, func(p string, fi os.FileInfo, e error) error {
			if e != nil || fi.IsDir() || !isImgName(fi.Name()) {
				return nil
			}
			rel, _ := filepath.Rel(srcPath, p)
			if b, rerr := os.ReadFile(p); rerr == nil {
				pages = append(pages, rawPage{name: rel, data: b})
			}
			return nil
		})
		if err != nil {
			return nil, err
		}
	} else {
		zr, err := zip.OpenReader(srcPath)
		if err != nil {
			return nil, fmt.Errorf("abra uma pasta ou arquivo .cbz/.zip valido: %w", err)
		}
		defer zr.Close()
		for _, f := range zr.File {
			if f.FileInfo().IsDir() || !isImgName(f.Name) {
				continue
			}
			rc, oerr := f.Open()
			if oerr != nil {
				continue
			}
			b, rerr := io.ReadAll(rc)
			rc.Close()
			if rerr == nil {
				pages = append(pages, rawPage{name: f.Name, data: b})
			}
		}
	}
	sort.Slice(pages, func(i, j int) bool { return naturalLess(pages[i].name, pages[j].name) })
	return pages, nil
}

func convertToSent(srcPath, outPath string, isWebtoon, isRTL bool, maxW, sliceH int, logFn func(string)) error {
	maxW = max(4, maxW&^3)
	sliceH = max(4, sliceH&^3)

	rawPages, err := loadRawPages(srcPath)
	if err != nil {
		return err
	}
	if len(rawPages) == 0 {
		return fmt.Errorf("nenhuma imagem encontrada em %s", srcPath)
	}

	logFn(fmt.Sprintf("Convertendo %d paginas (%d nucleos)...", len(rawPages), runtime.NumCPU()))

	perPageSlices := make([][]sliceOut, len(rawPages))
	var coverJPEG []byte
	var coverOnce sync.Once
	var firstErr error
	var errOnce sync.Once

	jobs := make(chan int, len(rawPages))
	for i := range rawPages {
		jobs <- i
	}
	close(jobs)

	var wg sync.WaitGroup
	workers := min(8, runtime.NumCPU())
	for w := 0; w < workers; w++ {
		wg.Add(1)
		go func() {
			defer wg.Done()
			for idx := range jobs {
				img, _, derr := image.Decode(bytes.NewReader(rawPages[idx].data))
				if derr != nil {
					errOnce.Do(func() { firstErr = fmt.Errorf("erro ao decodificar %s: %w", rawPages[idx].name, derr) })
					continue
				}
				if idx == 0 {
					coverOnce.Do(func() { coverJPEG = makeCoverThumb(img) })
				}
				b := img.Bounds()
				iw, ih := b.Dx(), b.Dy()
				if iw > maxW {
					nh := max(4, int(float64(ih)*(float64(maxW)/float64(iw))+0.5))
					img = resizeImage(img, maxW, nh)
					b = img.Bounds()
					iw, ih = b.Dx(), b.Dy()
				}

				needSlice := isWebtoon || ih > 2048 || iw > 2048
				if !needSlice {
					pay, pw, ph, stride := encodeDXT1(img)
					perPageSlices[idx] = []sliceOut{{
						logicalPage: uint32(idx), width: uint16(pw), height: uint16(ph), stride: uint32(stride), payload: pay,
					}}
					logFn(fmt.Sprintf("[%d] %s: %dx%d DXT1 (%d KB)", idx+1, rawPages[idx].name, pw, ph, len(pay)/1024))
				} else {
					var list []sliceOut
					part := 0
					for y := 0; y < ih; y += sliceH {
						sh := min(sliceH, ih-y)
						crop := image.NewRGBA(image.Rect(0, 0, iw, sh))
						draw.Draw(crop, crop.Bounds(), img, image.Pt(b.Min.X, b.Min.Y+y), draw.Src)
						pay, pw, ph, stride := encodeDXT1(crop)
						fl := uint8(0)
						if part > 0 {
							fl = 1
						}
						list = append(list, sliceOut{
							logicalPage: uint32(idx), sliceY: uint16(y), width: uint16(pw), height: uint16(ph),
							stride: uint32(stride), flags: fl, payload: pay,
						})
						part++
					}
					perPageSlices[idx] = list
					logFn(fmt.Sprintf("[%d] %s: %dx%d -> %d fatias DXT1", idx+1, rawPages[idx].name, iw, ih, part))
				}
			}
		}()
	}
	wg.Wait()
	if firstErr != nil {
		return firstErr
	}

	var allSlices []sliceOut
	for _, list := range perPageSlices {
		allSlices = append(allSlices, list...)
	}

	tocOffset := headerSize
	thumbOffset, thumbSize := 0, len(coverJPEG)
	curOff := alignUp(tocOffset+len(allSlices)*tocEntrySize, sentAlign)
	if thumbSize > 0 {
		thumbOffset = curOff
		curOff = alignUp(thumbOffset+thumbSize, sentAlign)
	}

	f, err := os.Create(outPath)
	if err != nil {
		return err
	}
	defer f.Close()

	hFlags := uint16(0)
	if isWebtoon {
		hFlags |= 1
	}
	if isRTL {
		hFlags |= 2
	}

	hdr := make([]byte, headerSize)
	copy(hdr[0:4], "SENT")
	binary.LittleEndian.PutUint16(hdr[4:6], sentVersion)
	binary.LittleEndian.PutUint16(hdr[6:8], hFlags)
	binary.LittleEndian.PutUint32(hdr[8:12], uint32(len(rawPages)))
	binary.LittleEndian.PutUint32(hdr[12:16], uint32(len(allSlices)))
	binary.LittleEndian.PutUint32(hdr[16:20], uint32(tocOffset))
	binary.LittleEndian.PutUint32(hdr[20:24], sentAlign)
	binary.LittleEndian.PutUint32(hdr[24:28], uint32(thumbOffset))
	binary.LittleEndian.PutUint32(hdr[28:32], uint32(thumbSize))
	if _, err := f.Write(hdr); err != nil {
		return err
	}

	offsets := make([]int, len(allSlices))
	toc := make([]byte, len(allSlices)*tocEntrySize)
	for i, s := range allSlices {
		offsets[i] = curOff
		e := toc[i*tocEntrySize:]
		binary.LittleEndian.PutUint64(e[0:8], uint64(curOff))
		binary.LittleEndian.PutUint32(e[8:12], uint32(len(s.payload)))
		binary.LittleEndian.PutUint16(e[12:14], s.width)
		binary.LittleEndian.PutUint16(e[14:16], s.height)
		binary.LittleEndian.PutUint32(e[16:20], s.stride)
		binary.LittleEndian.PutUint32(e[20:24], s.logicalPage)
		binary.LittleEndian.PutUint16(e[24:26], s.sliceY)
		e[26], e[27] = pixDXT1, s.flags
		curOff = alignUp(curOff+len(s.payload), sentAlign)
	}
	if _, err := f.Write(toc); err != nil {
		return err
	}

	writePad := func(target int) error {
		pos, _ := f.Seek(0, io.SeekCurrent)
		if int(pos) < target {
			_, werr := f.Write(make([]byte, target-int(pos)))
			return werr
		}
		return nil
	}
	if thumbSize > 0 {
		if err := writePad(thumbOffset); err != nil {
			return err
		}
		if _, err := f.Write(coverJPEG); err != nil {
			return err
		}
	}
	for i, s := range allSlices {
		if err := writePad(offsets[i]); err != nil {
			return err
		}
		if _, err := f.Write(s.payload); err != nil {
			return err
		}
	}
	if err := writePad(curOff); err != nil {
		return err
	}

	mb := float64(curOff) / (1024.0 * 1024.0)
	logFn(fmt.Sprintf("Pronto: %s (%.2f MB | %d paginas | %d fatias DXT1)", outPath, mb, len(rawPages), len(allSlices)))
	return nil
}

// ============================================================================
// Interface Nativa Win32 Pura (Zero Edge, Zero Python, ~2.4 MB)
// ============================================================================
var (
	user32   = syscall.NewLazyDLL("user32.dll")
	gdi32    = syscall.NewLazyDLL("gdi32.dll")
	kernel32 = syscall.NewLazyDLL("kernel32.dll")
	comdlg32 = syscall.NewLazyDLL("comdlg32.dll")
	shell32  = syscall.NewLazyDLL("shell32.dll")
	ole32    = syscall.NewLazyDLL("ole32.dll")

	pRegisterClassExW   = user32.NewProc("RegisterClassExW")
	pCreateWindowExW    = user32.NewProc("CreateWindowExW")
	pDefWindowProcW     = user32.NewProc("DefWindowProcW")
	pGetMessageW        = user32.NewProc("GetMessageW")
	pTranslateMessage   = user32.NewProc("TranslateMessage")
	pDispatchMessageW   = user32.NewProc("DispatchMessageW")
	pPostQuitMessage    = user32.NewProc("PostQuitMessage")
	pShowWindow         = user32.NewProc("ShowWindow")
	pUpdateWindow       = user32.NewProc("UpdateWindow")
	pSendMessageW       = user32.NewProc("SendMessageW")
	pPostMessageW       = user32.NewProc("PostMessageW")
	pSetWindowTextW     = user32.NewProc("SetWindowTextW")
	pGetWindowTextW     = user32.NewProc("GetWindowTextW")
	pGetWindowTextLenW  = user32.NewProc("GetWindowTextLengthW")
	pEnableWindow       = user32.NewProc("EnableWindow")
	pMessageBoxW        = user32.NewProc("MessageBoxW")
	pLoadCursorW        = user32.NewProc("LoadCursorW")
	pGetModuleHandleW   = kernel32.NewProc("GetModuleHandleW")
	pCreateFontW        = gdi32.NewProc("CreateFontW")
	pCreateSolidBrush   = gdi32.NewProc("CreateSolidBrush")
	pSetTextColor       = gdi32.NewProc("SetTextColor")
	pSetBkColor         = gdi32.NewProc("SetBkColor")
	pDragAcceptFiles    = shell32.NewProc("DragAcceptFiles")
	pDragQueryFileW     = shell32.NewProc("DragQueryFileW")
	pDragFinish         = shell32.NewProc("DragFinish")
)

const (
	idSrcEdit = 101
	idBtnCbz  = 102
	idBtnDir  = 103
	idDstEdit = 104
	idBtnSave = 105
	idChkWt   = 106
	idChkRtl  = 107
	idLogEdit = 108
	idBtnGo   = 109

	wmDestroy        = 0x0002
	wmCommand        = 0x0111
	wmCtlColorEdit   = 0x0133
	wmCtlColorStatic = 0x0138
	wmDropFiles      = 0x0233
	wmAppLog         = 0x8001
	wmAppDone        = 0x8002
)

var (
	gHwndMain uintptr
	gHwndSrc  uintptr
	gHwndDst  uintptr
	gHwndWt   uintptr
	gHwndRtl  uintptr
	gHwndLog  uintptr
	gHwndGo   uintptr

	gBrushBg   uintptr
	gBrushEdit uintptr
	gFontUI    uintptr
	gFontMono  uintptr

	gLogMu   sync.Mutex
	gLogBuf  string
	gLastErr string
	gRunning bool
)

func u16(s string) *uint16 {
	p, _ := syscall.UTF16PtrFromString(s)
	return p
}

func getText(hwnd uintptr) string {
	n, _, _ := pGetWindowTextLenW.Call(hwnd)
	if n == 0 {
		return ""
	}
	buf := make([]uint16, n+1)
	pGetWindowTextW.Call(hwnd, uintptr(unsafe.Pointer(&buf[0])), n+1)
	return syscall.UTF16ToString(buf)
}

func setText(hwnd uintptr, s string) {
	pSetWindowTextW.Call(hwnd, uintptr(unsafe.Pointer(u16(s))))
}

func defaultOutPath(src string) string {
	base := strings.TrimRight(src, "\\/")
	ext := filepath.Ext(base)
	if ext != "" && !isDirPath(base) {
		return strings.TrimSuffix(base, ext) + ".sent"
	}
	return base + ".sent"
}

func isDirPath(p string) bool {
	fi, err := os.Stat(p)
	return err == nil && fi.IsDir()
}

func winFileDialog(hwnd uintptr, save bool) string {
	procName := "GetOpenFileNameW"
	if save {
		procName = "GetSaveFileNameW"
	}
	proc := comdlg32.NewProc(procName)
	type openFileName struct {
		lStructSize       uint32
		hwndOwner         uintptr
		hInstance         uintptr
		lpstrFilter       *uint16
		lpstrCustomFilter *uint16
		nMaxCustFilter    uint32
		nFilterIndex      uint32
		lpstrFile         *uint16
		nMaxFile          uint32
		lpstrFileTitle    *uint16
		nMaxFileTitle     uint32
		lpstrInitialDir   *uint16
		lpstrTitle        *uint16
		flags             uint32
		nFileOffset       uint16
		nFileExtension    uint16
		lpstrDefExt       *uint16
		lCustData         uintptr
		lpfnHook          uintptr
		lpTemplateName    *uint16
		pvReserved        uintptr
		dwReserved        uint32
		flagsEx           uint32
	}
	buf := make([]uint16, 1024)
	filter := "CBZ / ZIP (*.cbz;*.zip)\x00*.cbz;*.zip\x00Todos (*.*)\x00*.*\x00\x00"
	title := "Selecionar CBZ / ZIP"
	flags := uint32(0x00080000 | 0x00001000 | 0x00000800)
	if save {
		filter = "SENTRY DXT1 (*.sent;*.sentr)\x00*.sent;*.sentr\x00\x00"
		title = "Salvar como .sent"
		flags = uint32(0x00080000 | 0x00000002)
	}
	ofn := openFileName{
		lStructSize: uint32(unsafe.Sizeof(openFileName{})),
		hwndOwner:   hwnd,
		lpstrFilter: u16(filter),
		lpstrFile:   &buf[0],
		nMaxFile:    uint32(len(buf)),
		lpstrTitle:  u16(title),
		lpstrDefExt: u16("sent"),
		flags:       flags,
	}
	ret, _, _ := proc.Call(uintptr(unsafe.Pointer(&ofn)))
	if ret == 0 {
		return ""
	}
	return syscall.UTF16ToString(buf)
}

func winFolderDialog(hwnd uintptr) string {
	_, _, _ = ole32.NewProc("CoInitializeEx").Call(0, 2)
	shBrowse := shell32.NewProc("SHBrowseForFolderW")
	shGetPath := shell32.NewProc("SHGetPathFromIDListW")
	coTaskMemFree := ole32.NewProc("CoTaskMemFree")
	type browseInfo struct {
		hwndOwner      uintptr
		pidlRoot       uintptr
		pszDisplayName *uint16
		lpszTitle      *uint16
		ulFlags        uint32
		lpfn           uintptr
		lParam         uintptr
		iImage         int32
	}
	bi := browseInfo{hwndOwner: hwnd, lpszTitle: u16("Selecionar Pasta de Imagens"), ulFlags: 0x00000041}
	pidl, _, _ := shBrowse.Call(uintptr(unsafe.Pointer(&bi)))
	if pidl == 0 {
		return ""
	}
	defer coTaskMemFree.Call(pidl)
	buf := make([]uint16, 1024)
	ok, _, _ := shGetPath.Call(pidl, uintptr(unsafe.Pointer(&buf[0])))
	if ok == 0 {
		return ""
	}
	return syscall.UTF16ToString(buf)
}

func wndProc(hwnd uintptr, msg uint32, wParam, lParam uintptr) uintptr {
	switch msg {
	case wmCtlColorStatic:
		pSetTextColor.Call(wParam, 0x00FCF8F8) // #F8FAFC (BGR)
		pSetBkColor.Call(wParam, 0x00190F0B)   // #0B0F19 (BGR)
		return gBrushBg
	case wmCtlColorEdit:
		pSetTextColor.Call(wParam, 0x00FCF8F8)
		pSetBkColor.Call(wParam, 0x00332016) // #162033 (BGR)
		return gBrushEdit
	case wmDropFiles:
		buf := make([]uint16, 1024)
		n, _, _ := pDragQueryFileW.Call(wParam, 0, uintptr(unsafe.Pointer(&buf[0])), uintptr(len(buf)))
		pDragFinish.Call(wParam)
		if n > 0 {
			p := syscall.UTF16ToString(buf)
			setText(gHwndSrc, p)
			setText(gHwndDst, defaultOutPath(p))
		}
		return 0
	case wmAppLog:
		gLogMu.Lock()
		txt := gLogBuf
		gLogMu.Unlock()
		setText(gHwndLog, txt)
		n, _, _ := pGetWindowTextLenW.Call(gHwndLog)
		pSendMessageW.Call(gHwndLog, 0x00B1, n, n) // EM_SETSEL
		pSendMessageW.Call(gHwndLog, 0x00B7, 0, 0) // EM_SCROLLCARET
		return 0
	case wmAppDone:
		gRunning = false
		pEnableWindow.Call(gHwndGo, 1)
		setText(gHwndGo, "CONVERTER PARA .SENT (DXT1)")
		if gLastErr != "" {
			pMessageBoxW.Call(hwnd, uintptr(unsafe.Pointer(u16(gLastErr))), uintptr(unsafe.Pointer(u16("Erro"))), 0x10)
		} else {
			pMessageBoxW.Call(hwnd, uintptr(unsafe.Pointer(u16("Arquivo gerado:\n"+getText(gHwndDst)))), uintptr(unsafe.Pointer(u16("Concluido"))), 0x40)
		}
		return 0
	case wmCommand:
		id := uint16(wParam & 0xFFFF)
		switch id {
		case idBtnCbz:
			if p := winFileDialog(hwnd, false); p != "" {
				setText(gHwndSrc, p)
				setText(gHwndDst, defaultOutPath(p))
			}
		case idBtnDir:
			if p := winFolderDialog(hwnd); p != "" {
				setText(gHwndSrc, p)
				setText(gHwndDst, defaultOutPath(p))
			}
		case idBtnSave:
			if p := winFileDialog(hwnd, true); p != "" {
				setText(gHwndDst, p)
			}
		case idBtnGo:
			if gRunning {
				return 0
			}
			src := strings.Trim(getText(gHwndSrc), "\" ")
			dst := strings.Trim(getText(gHwndDst), "\" ")
			if src == "" || dst == "" {
				pMessageBoxW.Call(hwnd, uintptr(unsafe.Pointer(u16("Selecione a origem e o destino."))), uintptr(unsafe.Pointer(u16("Atencao"))), 0x30)
				return 0
			}
			wtRes, _, _ := pSendMessageW.Call(gHwndWt, 0x00F0, 0, 0) // BM_GETCHECK
			rtlRes, _, _ := pSendMessageW.Call(gHwndRtl, 0x00F0, 0, 0)
			isWt := wtRes == 1
			isRtl := rtlRes == 1

			gRunning = true
			gLastErr = ""
			gLogMu.Lock()
			gLogBuf = ""
			gLogMu.Unlock()
			setText(gHwndLog, "")
			pEnableWindow.Call(gHwndGo, 0)
			setText(gHwndGo, "Convertendo DXT1...")

			go func() {
				err := convertToSent(src, dst, isWt, isRtl, 1280, 1024, func(line string) {
					gLogMu.Lock()
					if gLogBuf != "" {
						gLogBuf += "\r\n"
					}
					gLogBuf += line
					gLogMu.Unlock()
					pPostMessageW.Call(gHwndMain, wmAppLog, 0, 0)
				})
				if err != nil {
					gLastErr = err.Error()
				}
				pPostMessageW.Call(gHwndMain, wmAppDone, 0, 0)
			}()
		}
		return 0
	case wmDestroy:
		pPostQuitMessage.Call(0)
		return 0
	}
	ret, _, _ := pDefWindowProcW.Call(hwnd, uintptr(msg), wParam, lParam)
	return ret
}

func launchWin32GUI(initialSrc string) {
	runtime.LockOSThread()
	hInst, _, _ := pGetModuleHandleW.Call(0)
	gBrushBg, _, _ = pCreateSolidBrush.Call(0x00190F0B)   // #0B0F19
	gBrushEdit, _, _ = pCreateSolidBrush.Call(0x00332016) // #162033

	gFontUI, _, _ = pCreateFontW.Call(16, 0, 0, 0, 400, 0, 0, 0, 1, 0, 0, 5, 0, uintptr(unsafe.Pointer(u16("Segoe UI"))))
	gFontMono, _, _ = pCreateFontW.Call(14, 0, 0, 0, 400, 0, 0, 0, 1, 0, 0, 5, 0, uintptr(unsafe.Pointer(u16("Consolas"))))

	type wndClassEx struct {
		cbSize        uint32
		style         uint32
		lpfnWndProc   uintptr
		cbClsExtra    int32
		cbWndExtra    int32
		hInstance     uintptr
		hIcon         uintptr
		hCursor       uintptr
		hbrBackground uintptr
		lpszMenuName  *uint16
		lpszClassName *uint16
		hIconSm       uintptr
	}

	clsName := u16("SentrySentConverterWnd")
	cur, _, _ := pLoadCursorW.Call(0, 32512) // IDC_ARROW
	wc := wndClassEx{
		cbSize:        uint32(unsafe.Sizeof(wndClassEx{})),
		lpfnWndProc:   syscall.NewCallback(wndProc),
		hInstance:     hInst,
		hCursor:       cur,
		hbrBackground: gBrushBg,
		lpszClassName: clsName,
	}
	pRegisterClassExW.Call(uintptr(unsafe.Pointer(&wc)))

	// WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX
	wsMain := uintptr(0x00000000 | 0x00C00000 | 0x00080000 | 0x00020000)
	gHwndMain, _, _ = pCreateWindowExW.Call(0, uintptr(unsafe.Pointer(clsName)),
		uintptr(unsafe.Pointer(u16("SENTRYps3 - Conversor .SENT (DXT1 RSX)"))),
		wsMain, 200, 150, 640, 470, 0, 0, hInst, 0)

	mk := func(exStyle uintptr, cls, text string, style, x, y, w, h, id uintptr, font uintptr) uintptr {
		hw, _, _ := pCreateWindowExW.Call(exStyle, uintptr(unsafe.Pointer(u16(cls))),
			uintptr(unsafe.Pointer(u16(text))), style|0x40000000|0x10000000,
			x, y, w, h, gHwndMain, id, hInst, 0)
		if font != 0 {
			pSendMessageW.Call(hw, 0x0030, font, 1) // WM_SETFONT
		}
		return hw
	}

	mk(0, "STATIC", "SENTRYps3  ·  Conversor Nativo DXT1 (.sent / .sentr) — Arraste CBZ ou Pasta aqui", 0x0001, 16, 12, 592, 22, 0, gFontUI)

	mk(0, "STATIC", "Origem (CBZ/Pasta):", 0, 16, 46, 130, 22, 0, gFontUI)
	gHwndSrc = mk(0x00000200, "EDIT", initialSrc, 0x0080, 150, 43, 342, 25, idSrcEdit, gFontUI)
	mk(0, "BUTTON", "CBZ", 0, 498, 43, 52, 25, idBtnCbz, gFontUI)
	mk(0, "BUTTON", "Pasta", 0, 554, 43, 54, 25, idBtnDir, gFontUI)

	mk(0, "STATIC", "Destino (.sent):", 0, 16, 80, 130, 22, 0, gFontUI)
	initDst := ""
	if initialSrc != "" {
		initDst = defaultOutPath(initialSrc)
	}
	gHwndDst = mk(0x00000200, "EDIT", initDst, 0x0080, 150, 77, 342, 25, idDstEdit, gFontUI)
	mk(0, "BUTTON", "Salvar", 0, 498, 77, 110, 25, idBtnSave, gFontUI)

	gHwndWt = mk(0, "BUTTON", "Modo Webtoon (pre-fatiar 1024px)", 0x0003, 16, 114, 270, 22, idChkWt, gFontUI)
	gHwndRtl = mk(0, "BUTTON", "Manga RTL (Direita -> Esquerda)", 0x0003, 300, 114, 280, 22, idChkRtl, gFontUI)
	pSendMessageW.Call(gHwndRtl, 0x00F1, 1, 0) // BM_SETCHECK = checked

	// Edit multiline com scrollbar vertical
	gHwndLog = mk(0x00000200, "EDIT", "Arraste um .cbz ou pasta nesta janela, ou clique em CBZ / Pasta...",
		0x0004|0x0800|0x00200000|0x0040, 16, 146, 592, 226, idLogEdit, gFontMono)

	gHwndGo = mk(0, "BUTTON", "CONVERTER PARA .SENT (DXT1)", 0x0001, 16, 382, 592, 38, idBtnGo, gFontUI)

	pDragAcceptFiles.Call(gHwndMain, 1)
	pShowWindow.Call(gHwndMain, 5) // SW_SHOW
	pUpdateWindow.Call(gHwndMain)

	var msg [7]uintptr
	for {
		r, _, _ := pGetMessageW.Call(uintptr(unsafe.Pointer(&msg[0])), 0, 0, 0)
		if int32(r) <= 0 {
			break
		}
		pTranslateMessage.Call(uintptr(unsafe.Pointer(&msg[0])))
		pDispatchMessageW.Call(uintptr(unsafe.Pointer(&msg[0])))
	}
}

func main() {
	webtoon := flag.Bool("webtoon", false, "Pre-fatia imagens altas em tiras de 1024px")
	rtl := flag.Bool("rtl", true, "Leitura padrao Manga RTL (Direita -> Esquerda)")
	maxW := flag.Int("maxw", 1280, "Largura maxima (multiplo de 4)")
	sliceH := flag.Int("sliceh", 1024, "Altura por fatia Webtoon (multiplo de 4)")
	outArg := flag.String("o", "", "Arquivo .sent de saida")
	cliMode := flag.Bool("cli", false, "Executa direto sem janela grafica")
	flag.Parse()

	if *cliMode && flag.NArg() >= 1 {
		src := flag.Arg(0)
		dst := *outArg
		if dst == "" {
			dst = defaultOutPath(src)
		}
		_ = convertToSent(src, dst, *webtoon, *rtl, *maxW, *sliceH, func(s string) { fmt.Println(s) })
		return
	}

	initialSrc := ""
	if flag.NArg() >= 1 {
		initialSrc = flag.Arg(0)
	}
	launchWin32GUI(initialSrc)
}
