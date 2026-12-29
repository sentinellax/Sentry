package archive

import (
	"bytes"
	"encoding/binary"
	"fmt"
	"os"
	"path/filepath"
	"regexp"
	"strconv"
	"strings"
	"unicode/utf8"
)

type mobiParsed struct {
	Manifest   *EpubManifest
	Sections   [][]byte
	CoverData  []byte
	FirstImage int
	Records    [][]byte
}

var (
	reRecIndex   = regexp.MustCompile(`(?i)\brecindex\s*=\s*["']?(\d+)["']?`)
	rePageBreak  = regexp.MustCompile(`(?i)<mbp:pagebreak[^>]*>`)
	reHeadingTag = regexp.MustCompile(`(?is)<h[1-3][^>]*>(.*?)</h[1-3]>`)
	reStripTags  = regexp.MustCompile(`<[^>]+>`)
)

func sniffImageMime(b []byte) string {
	if len(b) >= 3 && b[0] == 0xFF && b[1] == 0xD8 && b[2] == 0xFF {
		return "image/jpeg"
	}
	if len(b) >= 8 && b[0] == 0x89 && b[1] == 0x50 && b[2] == 0x4E && b[3] == 0x47 {
		return "image/png"
	}
	if len(b) >= 6 && (string(b[:6]) == "GIF87a" || string(b[:6]) == "GIF89a") {
		return "image/gif"
	}
	if len(b) >= 12 && string(b[:4]) == "RIFF" && string(b[8:12]) == "WEBP" {
		return "image/webp"
	}
	if len(b) >= 2 && b[0] == 'B' && b[1] == 'M' {
		return "image/bmp"
	}
	return ""
}

func readPalmDBRecords(data []byte) ([][]byte, error) {
	if len(data) < 78 {
		return nil, fmt.Errorf("arquivo MOBI inválido (muito pequeno)")
	}
	numRecords := int(binary.BigEndian.Uint16(data[76:78]))
	if numRecords <= 0 || 78+numRecords*8 > len(data) {
		return nil, fmt.Errorf("tabela de registros PalmDB inválida")
	}
	offsets := make([]int, numRecords)
	for i := 0; i < numRecords; i++ {
		off := int(binary.BigEndian.Uint32(data[78+i*8 : 82+i*8]))
		if off < 0 || off > len(data) {
			return nil, fmt.Errorf("offset PalmDB fora do limite")
		}
		offsets[i] = off
	}
	records := make([][]byte, numRecords)
	for i := 0; i < numRecords; i++ {
		start := offsets[i]
		end := len(data)
		if i+1 < numRecords {
			end = offsets[i+1]
		}
		if end < start {
			end = start
		}
		records[i] = data[start:end]
	}
	return records, nil
}

func trimTrailingData(rec []byte, extraFlags uint16) []byte {
	if extraFlags == 0 || len(rec) == 0 {
		return rec
	}
	// Strip multi-byte trailing entries (bits 1..15)
	for bit := uint(1); bit < 16; bit++ {
		if extraFlags&(1<<bit) != 0 {
			val, n := readTrailingVarInt(rec)
			if n <= 0 || val > len(rec) {
				break
			}
			rec = rec[:len(rec)-val]
		}
	}
	// Bit 0: multibyte char overlap
	if extraFlags&1 != 0 && len(rec) > 0 {
		overlap := int(rec[len(rec)-1]&0x03) + 1
		if overlap <= len(rec) {
			rec = rec[:len(rec)-overlap]
		}
	}
	return rec
}

func readTrailingVarInt(b []byte) (int, int) {
	val := 0
	shift := 0
	count := 0
	for i := len(b) - 1; i >= 0 && count < 4; i-- {
		c := b[i]
		val |= int(c&0x7F) << shift
		shift += 7
		count++
		if c&0x80 != 0 {
			return val, count
		}
	}
	return val, count
}

func decompressPalmDOC(src []byte) []byte {
	out := make([]byte, 0, len(src)*2)
	i := 0
	for i < len(src) {
		b := src[i]
		i++
		switch {
		case b == 0 || (b >= 9 && b <= 0x7F):
			out = append(out, b)
		case b >= 1 && b <= 8:
			n := int(b)
			if i+n > len(src) {
				n = len(src) - i
			}
			out = append(out, src[i:i+n]...)
			i += n
		case b >= 0x80 && b <= 0xBF:
			if i >= len(src) {
				break
			}
			next := src[i]
			i++
			pair := (uint16(b) << 8) | uint16(next)
			dist := int((pair >> 3) & 0x07FF)
			length := int(pair&0x07) + 3
			if dist == 0 || dist > len(out) {
				continue
			}
			for j := 0; j < length; j++ {
				out = append(out, out[len(out)-dist])
			}
		default: // 0xC0..0xFF
			out = append(out, ' ', b^0x80)
		}
	}
	return out
}

func decodeLatin1ToUTF8(b []byte) []byte {
	if utf8.Valid(b) {
		return b
	}
	var buf bytes.Buffer
	buf.Grow(len(b) + len(b)/8)
	for _, c := range b {
		if c < 0x80 {
			buf.WriteByte(c)
		} else {
			buf.WriteRune(rune(c))
		}
	}
	return buf.Bytes()
}

func parseMobiFull(filePath string) (*mobiParsed, error) {
	raw, err := os.ReadFile(filePath)
	if err != nil {
		return nil, err
	}
	records, err := readPalmDBRecords(raw)
	if err != nil {
		return nil, err
	}
	rec0 := records[0]
	if len(rec0) < 16 {
		return nil, fmt.Errorf("cabeçalho PalmDOC ausente")
	}

	compression := binary.BigEndian.Uint16(rec0[0:2])
	textRecCount := int(binary.BigEndian.Uint16(rec0[8:10]))
	encryption := binary.BigEndian.Uint16(rec0[12:14])
	if encryption != 0 {
		return nil, fmt.Errorf("MOBI protegido por DRM não suportado")
	}

	title := strings.TrimSuffix(filepath.Base(filePath), filepath.Ext(filePath))
	author := ""
	textEncoding := uint32(65001)
	firstImageIdx := textRecCount + 1
	coverOffset := -1
	thumbOffset := -1
	var extraFlags uint16

	if len(rec0) >= 32 && string(rec0[16:20]) == "MOBI" {
		mobiLen := int(binary.BigEndian.Uint32(rec0[20:24]))
		textEncoding = binary.BigEndian.Uint32(rec0[28:32])
		if len(rec0) >= 92 {
			tOff := int(binary.BigEndian.Uint32(rec0[84:88]))
			tLen := int(binary.BigEndian.Uint32(rec0[88:92]))
			if tOff > 0 && tLen > 0 && tOff+tLen <= len(rec0) {
				if t := strings.TrimSpace(string(rec0[tOff : tOff+tLen])); t != "" {
					title = t
				}
			}
		}
		if len(rec0) >= 112 {
			fi := int(binary.BigEndian.Uint32(rec0[108:112]))
			if fi > 0 && fi < len(records) {
				firstImageIdx = fi
			}
		}
		if mobiLen >= 228 && len(rec0) >= 244 {
			extraFlags = binary.BigEndian.Uint16(rec0[242:244])
		}
		if len(rec0) >= 132 {
			exthFlags := binary.BigEndian.Uint32(rec0[128:132])
			exthStart := 16 + mobiLen
			if exthFlags&0x40 != 0 && exthStart+12 <= len(rec0) && string(rec0[exthStart:exthStart+4]) == "EXTH" {
				exthCount := int(binary.BigEndian.Uint32(rec0[exthStart+8 : exthStart+12]))
				pos := exthStart + 12
				for i := 0; i < exthCount && pos+8 <= len(rec0); i++ {
					rType := binary.BigEndian.Uint32(rec0[pos : pos+4])
					rLen := int(binary.BigEndian.Uint32(rec0[pos+4 : pos+8]))
					if rLen < 8 || pos+rLen > len(rec0) {
						break
					}
					val := rec0[pos+8 : pos+rLen]
					switch rType {
					case 100:
						if a := strings.TrimSpace(string(val)); a != "" {
							author = a
						}
					case 503:
						if t := strings.TrimSpace(string(val)); t != "" {
							title = t
						}
					case 201:
						if len(val) >= 4 {
							coverOffset = int(binary.BigEndian.Uint32(val[:4]))
						}
					case 202:
						if len(val) >= 4 {
							thumbOffset = int(binary.BigEndian.Uint32(val[:4]))
						}
					}
					pos += rLen
				}
			}
		}
	}

	// Find embedded cover bytes
	var coverData []byte
	tryImg := func(idx int) []byte {
		if idx >= 1 && idx < len(records) && sniffImageMime(records[idx]) != "" {
			return records[idx]
		}
		return nil
	}
	if coverOffset >= 0 {
		coverData = tryImg(firstImageIdx + coverOffset)
	}
	if coverData == nil && thumbOffset >= 0 {
		coverData = tryImg(firstImageIdx + thumbOffset)
	}
	if coverData == nil {
		for idx := firstImageIdx; idx < len(records); idx++ {
			if c := tryImg(idx); c != nil {
				coverData = c
				break
			}
		}
	}

	// Decompress text records
	var textBuf bytes.Buffer
	maxTextRec := textRecCount
	if maxTextRec >= len(records) {
		maxTextRec = len(records) - 1
	}
	for i := 1; i <= maxTextRec; i++ {
		rec := trimTrailingData(records[i], extraFlags)
		switch compression {
		case 1:
			textBuf.Write(rec)
		case 2:
			textBuf.Write(decompressPalmDOC(rec))
		case 17480:
			return nil, fmt.Errorf("compressão HuffCDIC (AZW/MOBI antigo) não suportada")
		default:
			return nil, fmt.Errorf("compressão MOBI desconhecida (%d)", compression)
		}
	}

	rawHTML := textBuf.Bytes()
	if textEncoding == 1252 {
		rawHTML = decodeLatin1ToUTF8(rawHTML)
	}
	htmlStr := string(rawHTML)

	// Rewrite recindex="00001" -> src="images/1"
	htmlStr = reRecIndex.ReplaceAllStringFunc(htmlStr, func(m string) string {
		sub := reRecIndex.FindStringSubmatch(m)
		if len(sub) < 2 {
			return m
		}
		idx, err := strconv.Atoi(sub[1])
		if err != nil || idx <= 0 {
			return m
		}
		return fmt.Sprintf(`src="images/%d"`, idx)
	})

	// Extract body inner HTML if full document
	if bIdx := strings.Index(strings.ToLower(htmlStr), "<body"); bIdx >= 0 {
		if gt := strings.IndexByte(htmlStr[bIdx:], '>'); gt >= 0 {
			htmlStr = htmlStr[bIdx+gt+1:]
		}
		if eIdx := strings.LastIndex(strings.ToLower(htmlStr), "</body>"); eIdx >= 0 {
			htmlStr = htmlStr[:eIdx]
		}
	}

	chunks := splitMobiSections(htmlStr)
	var spine []EpubSpineRef
	var toc []EpubTOCItem
	sections := make([][]byte, 0, len(chunks))

	for i, chunk := range chunks {
		href := fmt.Sprintf("section_%d.html", i)

		secTitle := fmt.Sprintf("Parte %d", i+1)
		if m := reHeadingTag.FindStringSubmatch(chunk); len(m) >= 2 {
			clean := strings.TrimSpace(reStripTags.ReplaceAllString(m[1], ""))
			clean = strings.Join(strings.Fields(clean), " ")
			if clean != "" {
				if len(clean) > 60 {
					clean = clean[:57] + "..."
				}
				secTitle = clean
			}
		}
		spine = append(spine, EpubSpineRef{Index: i, Href: href, Title: secTitle})
		toc = append(toc, EpubTOCItem{Title: secTitle, Href: href})

		doc := fmt.Sprintf("<!DOCTYPE html><html><head><meta charset=\"utf-8\"><title>%s</title></head><body>%s</body></html>", title, chunk)
		sections = append(sections, []byte(doc))
	}

	return &mobiParsed{
		Manifest: &EpubManifest{
			Title:  title,
			Author: author,
			Spine:  spine,
			TOC:    toc,
		},
		Sections:   sections,
		CoverData:  coverData,
		FirstImage: firstImageIdx,
		Records:    records,
	}, nil
}

func splitMobiSections(htmlStr string) []string {
	rawParts := rePageBreak.Split(htmlStr, -1)
	const maxChunkBytes = 28 * 1024
	var out []string
	for _, part := range rawParts {
		part = strings.TrimSpace(part)
		if part == "" {
			continue
		}
		if len(part) <= maxChunkBytes {
			out = append(out, part)
			continue
		}
		// Split oversized section cleanly at paragraph/div boundaries
		for len(part) > maxChunkBytes {
			cut := maxChunkBytes
			if idx := strings.LastIndex(strings.ToLower(part[:cut]), "</p>"); idx > maxChunkBytes/3 {
				cut = idx + 4
			} else if idx := strings.LastIndex(strings.ToLower(part[:cut]), "</div>"); idx > maxChunkBytes/3 {
				cut = idx + 6
			} else if idx := strings.LastIndexByte(part[:cut], '>'); idx > maxChunkBytes/3 {
				cut = idx + 1
			}
			chunk := strings.TrimSpace(part[:cut])
			if chunk != "" {
				out = append(out, chunk)
			}
			part = strings.TrimSpace(part[cut:])
		}
		if part != "" {
			out = append(out, part)
		}
	}
	if len(out) == 0 {
		out = append(out, "<p>(Sem conteúdo legível)</p>")
	}
	return out
}

func ParseMobi(filePath string) (*EpubManifest, error) {
	p, err := parseMobiFull(filePath)
	if err != nil {
		return nil, err
	}
	return p.Manifest, nil
}

func ExtractMobiCover(filePath string) ([]byte, error) {
	p, err := parseMobiFull(filePath)
	if err != nil {
		return nil, err
	}
	if len(p.CoverData) == 0 {
		return nil, fmt.Errorf("no cover in mobi")
	}
	return p.CoverData, nil
}

func ReadMobiAsset(filePath, assetPath string) ([]byte, string, error) {
	p, err := parseMobiFull(filePath)
	if err != nil {
		return nil, "", err
	}
	clean := strings.TrimPrefix(strings.ReplaceAll(assetPath, "\\", "/"), "/")
	if strings.HasPrefix(clean, "section_") && strings.HasSuffix(clean, ".html") {
		numStr := strings.TrimSuffix(strings.TrimPrefix(clean, "section_"), ".html")
		idx, err := strconv.Atoi(numStr)
		if err != nil || idx < 0 || idx >= len(p.Sections) {
			return nil, "", fmt.Errorf("mobi section not found: %s", clean)
		}
		return p.Sections[idx], "text/html; charset=utf-8", nil
	}
	if strings.HasPrefix(clean, "images/") {
		numStr := strings.TrimPrefix(clean, "images/")
		recIdx1Based, err := strconv.Atoi(numStr)
		if err == nil && recIdx1Based > 0 {
			recIdx := p.FirstImage + recIdx1Based - 1
			if recIdx >= 0 && recIdx < len(p.Records) {
				b := p.Records[recIdx]
				if mime := sniffImageMime(b); mime != "" {
					return b, mime, nil
				}
			}
		}
	}
	return nil, "", fmt.Errorf("mobi asset not found: %s", clean)
}
