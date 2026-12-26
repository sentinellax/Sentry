package archive

import (
	"archive/zip"
	"encoding/xml"
	"fmt"
	"io"
	"net/url"
	"path"
	"strings"
)

type EpubManifest struct {
	Title     string         `json:"title"`
	Author    string         `json:"author"`
	Spine     []EpubSpineRef `json:"spine"`
	TOC       []EpubTOCItem  `json:"toc"`
	CoverHref string         `json:"cover_href,omitempty"`
}

type EpubSpineRef struct {
	Index int    `json:"index"`
	Href  string `json:"href"`
	Title string `json:"title"`
}

type EpubTOCItem struct {
	Title string `json:"title"`
	Href  string `json:"href"`
}

type containerXML struct {
	Rootfiles []struct {
		FullPath string `xml:"full-path,attr"`
	} `xml:"rootfiles>rootfile"`
}

type opfPackage struct {
	Metadata struct {
		Titles   []string `xml:"title"`
		Creators []string `xml:"creator"`
		Metas    []struct {
			Name     string `xml:"name,attr"`
			Content  string `xml:"content,attr"`
			Property string `xml:"property,attr"`
		} `xml:"meta"`
	} `xml:"metadata"`
	Manifest struct {
		Items []struct {
			ID         string `xml:"id,attr"`
			Href       string `xml:"href,attr"`
			MediaType  string `xml:"media-type,attr"`
			Properties string `xml:"properties,attr"`
		} `xml:"item"`
	} `xml:"manifest"`
	Spine struct {
		Toc      string `xml:"toc,attr"`
		Itemrefs []struct {
			IDRef string `xml:"idref,attr"`
		} `xml:"itemref"`
	} `xml:"spine"`
}

type ncxDoc struct {
	NavMap struct {
		Points []ncxPoint `xml:"navPoint"`
	} `xml:"navMap"`
}

type ncxPoint struct {
	Label struct {
		Text string `xml:"text"`
	} `xml:"navLabel"`
	Content struct {
		Src string `xml:"src,attr"`
	} `xml:"content"`
	Children []ncxPoint `xml:"navPoint"`
}

func ParseEpub(filePath string) (*EpubManifest, error) {
	zr, err := zip.OpenReader(filePath)
	if err != nil {
		return nil, err
	}
	defer zr.Close()

	readZip := func(target string) ([]byte, error) {
		clean := strings.TrimPrefix(path.Clean("/"+strings.ReplaceAll(target, "\\", "/")), "/")
		for _, f := range zr.File {
			fn := strings.TrimPrefix(path.Clean("/"+strings.ReplaceAll(f.Name, "\\", "/")), "/")
			if strings.EqualFold(fn, clean) {
				rc, err := f.Open()
				if err != nil {
					return nil, err
				}
				defer rc.Close()
				return io.ReadAll(rc)
			}
		}
		return nil, fmt.Errorf("not found in epub: %s", target)
	}

	opfPath := ""
	if cBytes, err := readZip("META-INF/container.xml"); err == nil {
		var c containerXML
		if xml.Unmarshal(cBytes, &c) == nil && len(c.Rootfiles) > 0 {
			opfPath = c.Rootfiles[0].FullPath
		}
	}
	if opfPath == "" {
		for _, f := range zr.File {
			if strings.HasSuffix(strings.ToLower(f.Name), ".opf") {
				opfPath = f.Name
				break
			}
		}
	}
	if opfPath == "" {
		return nil, fmt.Errorf("arquivo OPF não encontrado no EPUB")
	}

	opfBytes, err := readZip(opfPath)
	if err != nil {
		return nil, err
	}
	var opf opfPackage
	if err := xml.Unmarshal(opfBytes, &opf); err != nil {
		return nil, fmt.Errorf("erro ao ler OPF: %w", err)
	}

	opfDir := path.Dir(strings.ReplaceAll(opfPath, "\\", "/"))
	if opfDir == "." {
		opfDir = ""
	}
	resolve := func(href string) string {
		if u, err := url.PathUnescape(href); err == nil {
			href = u
		}
		if opfDir == "" {
			return strings.TrimPrefix(path.Clean("/"+href), "/")
		}
		return strings.TrimPrefix(path.Clean("/"+opfDir+"/"+href), "/")
	}

	manifest := &EpubManifest{
		Spine: []EpubSpineRef{},
		TOC:   []EpubTOCItem{},
	}
	if len(opf.Metadata.Titles) > 0 {
		manifest.Title = strings.TrimSpace(opf.Metadata.Titles[0])
	}
	if len(opf.Metadata.Creators) > 0 {
		manifest.Author = strings.TrimSpace(opf.Metadata.Creators[0])
	}

	var coverMetaID string
	for _, m := range opf.Metadata.Metas {
		if strings.EqualFold(m.Name, "cover") && m.Content != "" {
			coverMetaID = m.Content
		}
	}

	idToHref := make(map[string]string)
	var ncxHref string
	var firstImageHref string

	for _, item := range opf.Manifest.Items {
		full := resolve(item.Href)
		idToHref[item.ID] = full

		if strings.Contains(item.Properties, "cover-image") {
			manifest.CoverHref = full
		}
		if coverMetaID != "" && item.ID == coverMetaID && strings.HasPrefix(item.MediaType, "image/") {
			manifest.CoverHref = full
		}
		if strings.HasPrefix(item.MediaType, "image/") && firstImageHref == "" {
			if strings.Contains(strings.ToLower(item.ID+item.Href), "cover") {
				manifest.CoverHref = full
			}
			firstImageHref = full
		}
		if item.ID == opf.Spine.Toc || item.MediaType == "application/x-dtbncx+xml" {
			ncxHref = full
		}
	}
	if manifest.CoverHref == "" {
		manifest.CoverHref = firstImageHref
	}

	hrefTitleMap := make(map[string]string)
	if ncxHref != "" {
		if ncxBytes, err := readZip(ncxHref); err == nil {
			ncxDir := path.Dir(ncxHref)
			if ncxDir == "." {
				ncxDir = ""
			}
			var ncx ncxDoc
			if xml.Unmarshal(ncxBytes, &ncx) == nil {
				var walk func(pts []ncxPoint)
				walk = func(pts []ncxPoint) {
					for _, pt := range pts {
						lbl := strings.TrimSpace(pt.Label.Text)
						src := strings.TrimSpace(pt.Content.Src)
						if src != "" {
							cleanSrc := src
							if hashIdx := strings.Index(cleanSrc, "#"); hashIdx >= 0 {
								cleanSrc = cleanSrc[:hashIdx]
							}
							if u, err := url.PathUnescape(cleanSrc); err == nil {
								cleanSrc = u
							}
							var fullSrc string
							if ncxDir == "" {
								fullSrc = strings.TrimPrefix(path.Clean("/"+cleanSrc), "/")
							} else {
								fullSrc = strings.TrimPrefix(path.Clean("/"+ncxDir+"/"+cleanSrc), "/")
							}
							manifest.TOC = append(manifest.TOC, EpubTOCItem{
								Title: lbl,
								Href:  fullSrc,
							})
							if lbl != "" {
								if _, exists := hrefTitleMap[fullSrc]; !exists {
									hrefTitleMap[fullSrc] = lbl
								}
							}
						}
						if len(pt.Children) > 0 {
							walk(pt.Children)
						}
					}
				}
				walk(ncx.NavMap.Points)
			}
		}
	}

	for i, ref := range opf.Spine.Itemrefs {
		href, ok := idToHref[ref.IDRef]
		if !ok {
			continue
		}
		title := hrefTitleMap[href]
		if title == "" {
			title = fmt.Sprintf("Seção %d", i+1)
		}
		manifest.Spine = append(manifest.Spine, EpubSpineRef{
			Index: len(manifest.Spine),
			Href:  href,
			Title: title,
		})
	}

	return manifest, nil
}

func ReadEpubAsset(filePath, assetPath string) ([]byte, string, error) {
	zr, err := zip.OpenReader(filePath)
	if err != nil {
		return nil, "", err
	}
	defer zr.Close()

	clean := strings.TrimPrefix(path.Clean("/"+strings.ReplaceAll(assetPath, "\\", "/")), "/")
	if strings.Contains(clean, "..") {
		return nil, "", fmt.Errorf("invalid asset path")
	}

	for _, f := range zr.File {
		fn := strings.TrimPrefix(path.Clean("/"+strings.ReplaceAll(f.Name, "\\", "/")), "/")
		if fn == clean || strings.EqualFold(fn, clean) {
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
	return nil, "", fmt.Errorf("epub asset not found: %s", clean)
}
