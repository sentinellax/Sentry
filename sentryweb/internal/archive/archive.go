package archive

import (
	"fmt"
	"os"
	"path/filepath"
	"sort"
	"strings"

	"sentryweb/internal/natural"
)

func MimeFromName(name string) string {
	switch strings.ToLower(filepath.Ext(name)) {
	case ".jpg", ".jpeg":
		return "image/jpeg"
	case ".png":
		return "image/png"
	case ".webp":
		return "image/webp"
	case ".avif":
		return "image/avif"
	case ".jxl":
		return "image/jxl"
	case ".gif":
		return "image/gif"
	case ".bmp":
		return "image/bmp"
	case ".svg":
		return "image/svg+xml"
	case ".xhtml", ".html", ".htm":
		return "text/html; charset=utf-8"
	case ".css":
		return "text/css; charset=utf-8"
	case ".js":
		return "application/javascript; charset=utf-8"
	case ".woff":
		return "font/woff"
	case ".woff2":
		return "font/woff2"
	case ".ttf":
		return "font/ttf"
	case ".otf":
		return "font/otf"
	case ".xml", ".ncx", ".opf":
		return "application/xml; charset=utf-8"
	default:
		return "application/octet-stream"
	}
}

func ListImgFolderPages(dirPath string) ([]string, error) {
	entries, err := os.ReadDir(dirPath)
	if err != nil {
		return nil, err
	}
	var pages []string
	for _, e := range entries {
		if e.IsDir() {
			continue
		}
		if natural.IsImageFile(e.Name()) {
			pages = append(pages, e.Name())
		}
	}
	sort.Slice(pages, func(i, j int) bool {
		return natural.Less(pages[i], pages[j])
	})
	return pages, nil
}

func ListPages(format, filePath, internalPrefix string) ([]string, error) {
	switch format {
	case "CBZ":
		return ListCBZPages(filePath, internalPrefix)
	case "CBR":
		entry, err := GlobalCBR.EnsureExtracted(filePath)
		if err != nil {
			return nil, err
		}
		return FilterPagesByPrefix(entry.pages, internalPrefix), nil
	case "IMG":
		return ListImgFolderPages(filePath)
	default:
		return nil, fmt.Errorf("ListPages unsupported for format %s", format)
	}
}

func ReadPage(format, filePath, internalPrefix string, pageIdx int) ([]byte, string, error) {
	switch format {
	case "CBZ":
		pages, err := ListCBZPages(filePath, internalPrefix)
		if err != nil {
			return nil, "", err
		}
		if pageIdx < 0 || pageIdx >= len(pages) {
			return nil, "", fmt.Errorf("page out of range")
		}
		return ReadCBZEntry(filePath, pages[pageIdx])
	case "CBR":
		return GlobalCBR.ReadPage(filePath, internalPrefix, pageIdx)
	case "IMG":
		pages, err := ListImgFolderPages(filePath)
		if err != nil {
			return nil, "", err
		}
		if pageIdx < 0 || pageIdx >= len(pages) {
			return nil, "", fmt.Errorf("page out of range")
		}
		p := filepath.Join(filePath, pages[pageIdx])
		data, err := os.ReadFile(p)
		if err != nil {
			return nil, "", err
		}
		return data, MimeFromName(pages[pageIdx]), nil
	default:
		return nil, "", fmt.Errorf("ReadPage unsupported for format %s", format)
	}
}

func ReadCoverBytes(format, filePath, internalPrefix string) ([]byte, error) {
	switch format {
	case "CBZ":
		pages, err := ListCBZPages(filePath, internalPrefix)
		if err != nil || len(pages) == 0 {
			return nil, fmt.Errorf("no cover page in cbz")
		}
		data, _, err := ReadCBZEntry(filePath, pages[0])
		return data, err
	case "CBR":
		pages, err := GlobalCBR.ListPagesQuick(filePath)
		if err != nil {
			return nil, fmt.Errorf("no cover page in cbr")
		}
		pages = FilterPagesByPrefix(pages, internalPrefix)
		if len(pages) == 0 {
			return nil, fmt.Errorf("no cover page in cbr")
		}
		data, _, err := GlobalCBR.ReadSingleImage(filePath, pages[0])
		return data, err
	case "IMG":
		pages, err := ListImgFolderPages(filePath)
		if err != nil || len(pages) == 0 {
			return nil, fmt.Errorf("no cover image in folder")
		}
		return os.ReadFile(filepath.Join(filePath, pages[0]))
	case "EPUB":
		m, err := ParseEpub(filePath)
		if err != nil || m.CoverHref == "" {
			return nil, fmt.Errorf("no cover in epub")
		}
		data, _, err := ReadEpubAsset(filePath, m.CoverHref)
		return data, err
	case "MOBI":
		return ExtractMobiCover(filePath)
	default:
		return nil, fmt.Errorf("no server-side cover extractor for %s", format)
	}
}
