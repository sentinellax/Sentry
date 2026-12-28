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

// GroupImageSubfolders groups sorted image entry paths into internal subfolder chapters.
func GroupImageSubfolders(imagePaths []string) []CBZSubfolder {
	dirCounts := make(map[string]int)
	for _, rawName := range imagePaths {
		name := strings.ReplaceAll(rawName, "\\", "/")
		dir := path.Dir(name)
		if dir == "." {
			dir = ""
		} else {
			dir = strings.TrimPrefix(dir, "./") + "/"
		}
		dirCounts[dir]++
	}
	if len(dirCounts) <= 1 {
		return nil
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
	return subs
}

// FilterPagesByPrefix filters archive entry paths by internalPrefix (if non-empty).
func FilterPagesByPrefix(pages []string, internalPrefix string) []string {
	if internalPrefix == "" {
		return append([]string(nil), pages...)
	}
	var out []string
	for _, rawName := range pages {
		name := strings.ReplaceAll(rawName, "\\", "/")
		dir := path.Dir(name)
		if dir == "." {
			dir = ""
		} else {
			dir = strings.TrimPrefix(dir, "./") + "/"
		}
		if dir == internalPrefix {
			out = append(out, rawName)
		}
	}
	return out
}

// InspectCBZSubfolders detects if a CBZ contains multiple distinct subfolders of images.
func InspectCBZSubfolders(filePath string) ([]CBZSubfolder, int, error) {
	zr, err := zip.OpenReader(filePath)
	if err != nil {
		return nil, 0, err
	}
	defer zr.Close()

	var imagePaths []string
	for _, f := range zr.File {
		if f.FileInfo().IsDir() {
			continue
		}
		name := strings.ReplaceAll(f.Name, "\\", "/")
		if !natural.IsImageFile(name) {
			continue
		}
		imagePaths = append(imagePaths, name)
	}
	return GroupImageSubfolders(imagePaths), len(imagePaths), nil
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
