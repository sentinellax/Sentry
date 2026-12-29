package natural

import (
	"path/filepath"
	"regexp"
	"strconv"
	"strings"
)

var numericChunkRe = regexp.MustCompile(`\d+(\.\d+)?`)

// Compare compares two strings using natural numeric ordering (1:1 with SENTRYdroid NaturalOrderComparator).
func Compare(s1, s2 string) int {
	m1 := numericChunkRe.FindAllStringIndex(s1, -1)
	m2 := numericChunkRe.FindAllStringIndex(s2, -1)

	pos1, pos2 := 0, 0
	n := len(m1)
	if len(m2) < n {
		n = len(m2)
	}

	for i := 0; i < n; i++ {
		text1 := strings.ToLower(s1[pos1:m1[i][0]])
		text2 := strings.ToLower(s2[pos2:m2[i][0]])
		if text1 != text2 {
			if text1 < text2 {
				return -1
			}
			return 1
		}

		num1, err1 := strconv.ParseFloat(s1[m1[i][0]:m1[i][1]], 64)
		num2, err2 := strconv.ParseFloat(s2[m2[i][0]:m2[i][1]], 64)
		if err1 == nil && err2 == nil && num1 != num2 {
			if num1 < num2 {
				return -1
			}
			return 1
		}

		pos1 = m1[i][1]
		pos2 = m2[i][1]
	}

	rest1 := strings.ToLower(s1[pos1:])
	rest2 := strings.ToLower(s2[pos2:])
	if rest1 < rest2 {
		return -1
	}
	if rest1 > rest2 {
		return 1
	}
	return 0
}

func Less(s1, s2 string) bool {
	return Compare(s1, s2) < 0
}

func IsHiddenPath(p string) bool {
	norm := strings.ReplaceAll(p, "\\", "/")
	parts := strings.Split(norm, "/")
	for _, part := range parts {
		if part == "" {
			continue
		}
		lower := strings.ToLower(part)
		if lower == "__macosx" || lower == ".ds_store" || lower == "thumbs.db" || lower == "desktop.ini" {
			return true
		}
		if strings.HasPrefix(part, ".") {
			return true
		}
	}
	return false
}

func IsImageFile(name string) bool {
	if IsHiddenPath(name) {
		return false
	}
	switch strings.ToLower(filepath.Ext(name)) {
	case ".jpg", ".jpeg", ".png", ".webp", ".avif", ".jxl", ".gif", ".bmp":
		return true
	default:
		return false
	}
}

func DetectArchiveFormat(name string) string {
	switch strings.ToLower(filepath.Ext(name)) {
	case ".cbz", ".zip":
		return "CBZ"
	case ".cbr", ".rar":
		return "CBR"
	case ".pdf":
		return "PDF"
	case ".epub":
		return "EPUB"
	case ".mobi", ".prc", ".azw":
		return "MOBI"
	default:
		return ""
	}
}

func CleanDisplayName(filename string) string {
	ext := filepath.Ext(filename)
	name := strings.TrimSpace(strings.TrimSuffix(filename, ext))
	if name == "" {
		return filename
	}
	return name
}
