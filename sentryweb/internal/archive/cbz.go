package archive

import (
	"archive/zip"
	"fmt"
	"io"
	"path"
	"sort"
	"strings"

	"sentryweb/internal/natural"
)

type CBZSubfolder struct {
	Prefix    string
	Title     string
	PageCount int
}

// InspectCBZSubfolders detects if a CBZ contains multiple distinct subfolders of images.
func InspectCBZSubfolders(filePath string) ([]CBZSubfolder, int, error) {
	zr, err := zip.OpenReader(filePath)
	if err != nil {
		return nil, 0, err
	}
	defer zr.Close()

	dirCounts := make(map[string]int)
	totalImages := 0

	for _, f := range zr.File {
		if f.FileInfo().IsDir() {
			continue
		}
		name := strings.ReplaceAll(f.Name, "\\", "/")
		if !natural.IsImageFile(name) {
			continue
		}
		totalImages++
		dir := path.Dir(name)
		if dir == "." {
			dir = ""
		} else {
			dir = strings.TrimPrefix(dir, "./") + "/"
		}
		dirCounts[dir]++
	}

	if len(dirCounts) <= 1 {
		return nil, totalImages, nil
	}

	var subs []CBZSubfolder
	for prefix, count := range dirCounts {
		title := strings.TrimSuffix(prefix, "/")
		if title == "" {
			title = "Raiz"
		} else {
			parts := strings.Split(title, "/")
			if len(parts) > 1 {
				title = strings.Join(parts[len(parts)-2:], " - ")
			}
		}
		subs = append(subs, CBZSubfolder{
			Prefix:    prefix,
			Title:     title,
			PageCount: count,
		})
	}
	sort.Slice(subs, func(i, j int) bool {
		return natural.Less(subs[i].Prefix, subs[j].Prefix)
	})
	return subs, totalImages, nil
}

func ListCBZPages(filePath, internalPrefix string) ([]string, error) {
	zr, err := zip.OpenReader(filePath)
	if err != nil {
		return nil, err
	}
	defer zr.Close()

	var pages []string
	for _, f := range zr.File {
		if f.FileInfo().IsDir() {
			continue
		}
		name := strings.ReplaceAll(f.Name, "\\", "/")
		if !natural.IsImageFile(name) {
			continue
		}
		if internalPrefix != "" {
			dir := path.Dir(name)
			if dir == "." {
				dir = ""
			} else {
				dir = strings.TrimPrefix(dir, "./") + "/"
			}
			if dir != internalPrefix {
				continue
			}
		}
		pages = append(pages, f.Name)
	}

	sort.Slice(pages, func(i, j int) bool {
		return natural.Less(pages[i], pages[j])
	})
	return pages, nil
}

func ReadCBZEntry(filePath, entryName string) ([]byte, string, error) {
	zr, err := zip.OpenReader(filePath)
	if err != nil {
		return nil, "", err
	}
	defer zr.Close()

	for _, f := range zr.File {
		if f.Name == entryName {
			rc, err := f.Open()
			if err != nil {
				return nil, "", err
			}
			defer rc.Close()
			data, err := io.ReadAll(rc)
			if err != nil {
				return nil, "", err
			}
			return data, MimeFromName(f.Name), nil
		}
	}
	return nil, "", fmt.Errorf("entry not found: %s", entryName)
}
