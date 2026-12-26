package metadata

import (
	"bytes"
	"encoding/json"
	"fmt"
	"io"
	"net/http"
	"net/url"
	"regexp"
	"strconv"
	"strings"
	"time"
)

type SynopsisMetadata struct {
	Title    string   `json:"title"`
	Synopsis string   `json:"synopsis"`
	Genres   []string `json:"genres"`
	Status   string   `json:"status"`
	Author   string   `json:"author"`
	Year     string   `json:"year"`
	Source   string   `json:"source"`
}

var httpClient = &http.Client{Timeout: 9 * time.Second}

var (
	bracketNoiseRe  = regexp.MustCompile(`\[[^\]]*\]`)
	parenYearRe     = regexp.MustCompile(`\(\s*\d{4}\s*\)`)
	parenNoiseRe    = regexp.MustCompile(`(?i)\([^)]*\)`)
	volCapRe        = regexp.MustCompile(`(?i)\b(vol|volume|cap|capitulo|chapter|v|c)\.?\s*\d+(\.\d+)?\b`)
	formatNoiseRe   = regexp.MustCompile(`(?i)\b(scan|ptbr|pt-br|digital|hq|manga|cbr|cbz|pdf|epub)\b`)
	multiSpaceRe    = regexp.MustCompile(`\s+`)
	nonAlnumRe      = regexp.MustCompile(`[^a-z0-9\s]`)
	htmlBrRe        = regexp.MustCompile(`(?i)<br\s*/?>`)
	htmlTagRe       = regexp.MustCompile(`(?i)</?[a-z0-9]+[^>]*>`)
	malRewriteRe    = regexp.MustCompile(`(?i)\[Written by MAL Rewrite\]`)
	multiNewlineRe  = regexp.MustCompile(`\n{3,}`)
	aniListTagRe    = regexp.MustCompile(`(?i)\[?(?:al|anilist):(\d+)\]?`)
	malTagRe        = regexp.MustCompile(`(?i)\[?(?:mal:|mal-)(\d+)\]?`)
	mdUuidRe        = regexp.MustCompile(`(?i)([0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12})`)
	stripIdTagRe    = regexp.MustCompile(`(?i)\[?(?:al|anilist|mal|md|mangadex):[^\]\s]+\]?`)
)

func CleanTitle(raw string) string {
	// Keep explicit ID tags before cleaning
	alTag := aniListTagRe.FindString(raw)
	malTag := malTagRe.FindString(raw)
	mdTag := mdUuidRe.FindString(raw)

	clean := bracketNoiseRe.ReplaceAllString(raw, " ")
	clean = parenYearRe.ReplaceAllString(clean, " ")
	// Preserve known subtitles inside parens
	clean = parenNoiseRe.ReplaceAllStringFunc(clean, func(m string) string {
		low := strings.ToLower(m)
		if strings.Contains(low, "new waves") || strings.Contains(low, "eternal force") || strings.Contains(low, "ragnarok") {
			return m
		}
		return " "
	})
	clean = strings.ReplaceAll(clean, "_", " ")
	clean = volCapRe.ReplaceAllString(clean, " ")
	clean = formatNoiseRe.ReplaceAllString(clean, " ")
	clean = strings.TrimSpace(multiSpaceRe.ReplaceAllString(clean, " "))

	if alTag != "" {
		clean = strings.TrimSpace(clean + " " + alTag)
	}
	if malTag != "" {
		clean = strings.TrimSpace(clean + " " + malTag)
	}
	if mdTag != "" {
		clean = strings.TrimSpace(clean + " " + mdTag)
	}
	if clean == "" {
		return strings.TrimSpace(raw)
	}
	return clean
}

// Fetch runs AniList -> MangaDex (PT-BR enrichment) -> Jikan MAL (1:1 with MetadataService.kt).
func Fetch(title, customQuery string) *SynopsisMetadata {
	rawQuery := strings.TrimSpace(customQuery)
	if rawQuery == "" {
		rawQuery = CleanTitle(title)
	}
	if len(rawQuery) < 2 {
		return nil
	}

	var meta *SynopsisMetadata

	// Explicit ID lookup
	if m := aniListTagRe.FindStringSubmatch(rawQuery); len(m) == 2 {
		if id, err := strconv.Atoi(m[1]); err == nil {
			meta = fetchAniListByID(id, rawQuery)
		}
	}
	if meta == nil {
		if m := malTagRe.FindStringSubmatch(rawQuery); len(m) == 2 {
			if id, err := strconv.Atoi(m[1]); err == nil {
				meta = fetchJikanByID(id, rawQuery)
			}
		}
	}
	if meta == nil {
		if m := mdUuidRe.FindStringSubmatch(rawQuery); len(m) == 2 {
			meta = fetchMangaDexByID(m[1], rawQuery)
		}
	}

	cleanSearch := stripIdTagRe.ReplaceAllString(rawQuery, " ")
	cleanSearch = mdUuidRe.ReplaceAllString(cleanSearch, " ")
	cleanSearch = strings.TrimSpace(multiSpaceRe.ReplaceAllString(cleanSearch, " "))

	if meta == nil && len(cleanSearch) >= 2 {
		meta = fetchAniList(cleanSearch)
	}
	if meta == nil && len(cleanSearch) >= 2 {
		meta = fetchMangaDex(cleanSearch)
	} else if meta != nil && meta.Synopsis != "" && !strings.Contains(strings.ToUpper(meta.Source), "PT-BR") && len(cleanSearch) >= 2 {
		if md := fetchMangaDex(cleanSearch); md != nil && strings.Contains(strings.ToUpper(md.Source), "PT-BR") {
			meta.Synopsis = md.Synopsis
			meta.Source = "AniList + MangaDex (PT-BR)"
		}
	}
	if meta == nil && len(cleanSearch) >= 2 {
		meta = fetchJikan(cleanSearch)
	}

	return meta
}

// --- Engine 1: AniList GraphQL ---

type aniListMedia struct {
	ID    int `json:"id"`
	Title struct {
		Romaji  string `json:"romaji"`
		English string `json:"english"`
		Native  string `json:"native"`
	} `json:"title"`
	Status    string `json:"status"`
	StartDate struct {
		Year int `json:"year"`
	} `json:"startDate"`
	Genres      []string `json:"genres"`
	Description string   `json:"description"`
	Staff       struct {
		Edges []struct {
			Role string `json:"role"`
			Node struct {
				Name struct {
					Full string `json:"full"`
				} `json:"name"`
			} `json:"node"`
		} `json:"edges"`
	} `json:"staff"`
}

func fetchAniList(query string) *SynopsisMetadata {
	gql := `query ($search: String) {
		Page(page: 1, perPage: 6) {
			media(search: $search, type: MANGA, format_in: [MANGA, ONE_SHOT, NOVEL]) {
				id
				title { romaji english native }
				status
				startDate { year }
				genres
				description(asHtml: false)
				staff(perPage: 5) { edges { role node { name { full } } } }
			}
		}
	}`
	body, _ := json.Marshal(map[string]any{
		"query":     gql,
		"variables": map[string]any{"search": query},
	})
	respBytes, err := postJSON("https://graphql.anilist.co", body)
	if err != nil {
		return nil
	}
	var parsed struct {
		Data struct {
			Page struct {
				Media []aniListMedia `json:"media"`
			} `json:"Page"`
		} `json:"data"`
	}
	if json.Unmarshal(respBytes, &parsed) != nil {
		return nil
	}

	var best *aniListMedia
	bestScore := -1.0
	bestYear := 999999
	for i := range parsed.Data.Page.Media {
		m := &parsed.Data.Page.Media[i]
		if strings.TrimSpace(m.Description) == "" {
			continue
		}
		score := max3(
			calcPrecision(query, m.Title.Romaji),
			calcPrecision(query, m.Title.English),
			calcPrecision(query, m.Title.Native),
		)
		year := m.StartDate.Year
		if year == 0 {
			year = 9999
		}
		if score >= 0.45 {
			if score > bestScore || (score == bestScore && year < bestYear) {
				bestScore = score
				bestYear = year
				best = m
			}
		}
	}
	if best == nil {
		return nil
	}
	return parseAniListMedia(best, query)
}

func fetchAniListByID(id int, query string) *SynopsisMetadata {
	gql := `query ($id: Int) {
		Media(id: $id, type: MANGA) {
			id
			title { romaji english native }
			status
			startDate { year }
			genres
			description(asHtml: false)
			staff(perPage: 5) { edges { role node { name { full } } } }
		}
	}`
	body, _ := json.Marshal(map[string]any{
		"query":     gql,
		"variables": map[string]any{"id": id},
	})
	respBytes, err := postJSON("https://graphql.anilist.co", body)
	if err != nil {
		return nil
	}
	var parsed struct {
		Data struct {
			Media *aniListMedia `json:"Media"`
		} `json:"data"`
	}
	if json.Unmarshal(respBytes, &parsed) != nil || parsed.Data.Media == nil {
		return nil
	}
	return parseAniListMedia(parsed.Data.Media, query)
}

func parseAniListMedia(m *aniListMedia, query string) *SynopsisMetadata {
	if strings.TrimSpace(m.Description) == "" {
		return nil
	}
	title := m.Title.English
	if title == "" {
		title = m.Title.Romaji
	}
	if title == "" {
		title = query
	}
	status := map[string]string{
		"FINISHED":  "Concluído",
		"RELEASING": "Em Lançamento",
		"HIATUS":    "Em Hiato",
		"CANCELLED": "Cancelado",
	}[m.Status]

	year := ""
	if m.StartDate.Year > 0 {
		year = strconv.Itoa(m.StartDate.Year)
	}

	var authors []string
	seenA := map[string]bool{}
	for _, e := range m.Staff.Edges {
		r := strings.ToLower(e.Role)
		n := strings.TrimSpace(e.Node.Name.Full)
		if n != "" && !seenA[n] && (strings.Contains(r, "story") || strings.Contains(r, "art") || strings.Contains(r, "original")) {
			seenA[n] = true
			authors = append(authors, n)
			if len(authors) == 2 {
				break
			}
		}
	}

	var genres []string
	seenG := map[string]bool{}
	for _, g := range m.Genres {
		tg := translateGenre(g)
		if !seenG[tg] {
			seenG[tg] = true
			genres = append(genres, tg)
			if len(genres) == 5 {
				break
			}
		}
	}

	cleaned := cleanDescription(m.Description)
	pt := translateToPortuguese(cleaned)
	return &SynopsisMetadata{
		Title:    title,
		Synopsis: cleanDescription(pt),
		Genres:   genres,
		Status:   status,
		Author:   strings.Join(authors, " • "),
		Year:     year,
		Source:   "AniList",
	}
}

// --- Engine 2: MangaDex ---

type mdManga struct {
	Attributes struct {
		Title       map[string]string `json:"title"`
		Description map[string]string `json:"description"`
		Status      string            `json:"status"`
		Year        int               `json:"year"`
		Tags        []struct {
			Attributes struct {
				Group string            `json:"group"`
				Name  map[string]string `json:"name"`
			} `json:"attributes"`
		} `json:"tags"`
	} `json:"attributes"`
	Relationships []struct {
		Type       string `json:"type"`
		Attributes struct {
			Name string `json:"name"`
		} `json:"attributes"`
	} `json:"relationships"`
}

func fetchMangaDex(query string) *SynopsisMetadata {
	u := "https://api.mangadex.org/manga?title=" + url.QueryEscape(query) + "&limit=6&includes[]=author&contentRating[]=safe&contentRating[]=suggestive"
	data, err := getBytes(u)
	if err != nil {
		return nil
	}
	var parsed struct {
		Data []mdManga `json:"data"`
	}
	if json.Unmarshal(data, &parsed) != nil {
		return nil
	}

	var best *mdManga
	bestScore := -1.0
	bestYear := 999999
	for i := range parsed.Data {
		item := &parsed.Data[i]
		d := item.Attributes.Description
		if d["pt-br"] == "" && d["pt"] == "" && d["en"] == "" {
			continue
		}
		score := max3(
			calcPrecision(query, item.Attributes.Title["en"]),
			calcPrecision(query, item.Attributes.Title["ja-ro"]),
			calcPrecision(query, item.Attributes.Title["pt-br"]),
		)
		y := item.Attributes.Year
		if y == 0 {
			y = 9999
		}
		if score >= 0.45 && (score > bestScore || (score == bestScore && y < bestYear)) {
			bestScore = score
			bestYear = y
			best = item
		}
	}
	if best == nil {
		return nil
	}
	return parseMangaDex(best, query)
}

func fetchMangaDexByID(uuid, query string) *SynopsisMetadata {
	u := fmt.Sprintf("https://api.mangadex.org/manga/%s?includes[]=author", url.PathEscape(uuid))
	data, err := getBytes(u)
	if err != nil {
		return nil
	}
	var parsed struct {
		Data *mdManga `json:"data"`
	}
	if json.Unmarshal(data, &parsed) != nil || parsed.Data == nil {
		return nil
	}
	return parseMangaDex(parsed.Data, query)
}

func parseMangaDex(item *mdManga, query string) *SynopsisMetadata {
	title := item.Attributes.Title["en"]
	if title == "" {
		for _, v := range item.Attributes.Title {
			title = v
			break
		}
	}
	if title == "" {
		title = query
	}

	var genres []string
	seenG := map[string]bool{}
	for _, t := range item.Attributes.Tags {
		if t.Attributes.Group == "genre" || t.Attributes.Group == "theme" {
			if name := t.Attributes.Name["en"]; name != "" {
				tg := translateGenre(name)
				if !seenG[tg] {
					seenG[tg] = true
					genres = append(genres, tg)
					if len(genres) == 5 {
						break
					}
				}
			}
		}
	}

	status := map[string]string{
		"ongoing":   "Em Lançamento",
		"completed": "Concluído",
		"hiatus":    "Em Hiato",
		"cancelled": "Cancelado",
	}[item.Attributes.Status]

	year := ""
	if item.Attributes.Year > 0 {
		year = strconv.Itoa(item.Attributes.Year)
	}

	author := ""
	for _, rel := range item.Relationships {
		if rel.Type == "author" && rel.Attributes.Name != "" {
			author = rel.Attributes.Name
			break
		}
	}

	pt := item.Attributes.Description["pt-br"]
	if pt == "" {
		pt = item.Attributes.Description["pt"]
	}
	if strings.TrimSpace(pt) != "" {
		cleanedPt := cleanDescription(pt)
		if looksEnglish(cleanedPt) {
			cleanedPt = cleanDescription(translateToPortuguese(cleanedPt))
		}
		return &SynopsisMetadata{
			Title:    title,
			Synopsis: cleanedPt,
			Genres:   genres,
			Status:   status,
			Author:   author,
			Year:     year,
			Source:   "MangaDex (PT-BR)",
		}
	}
	en := item.Attributes.Description["en"]
	if strings.TrimSpace(en) != "" {
		return &SynopsisMetadata{
			Title:    title,
			Synopsis: cleanDescription(translateToPortuguese(en)),
			Genres:   genres,
			Status:   status,
			Author:   author,
			Year:     year,
			Source:   "MangaDex",
		}
	}
	return nil
}

// --- Engine 3: Jikan MAL v4 ---

type jikanManga struct {
	Title        string `json:"title"`
	TitleEnglish string `json:"title_english"`
	Synopsis     string `json:"synopsis"`
	Status       string `json:"status"`
	Published    struct {
		Prop struct {
			From struct {
				Year int `json:"year"`
			} `json:"from"`
		} `json:"prop"`
	} `json:"published"`
	Genres []struct {
		Name string `json:"name"`
	} `json:"genres"`
	Authors []struct {
		Name string `json:"name"`
	} `json:"authors"`
}

func fetchJikan(query string) *SynopsisMetadata {
	u := "https://api.jikan.moe/v4/manga?q=" + url.QueryEscape(query) + "&limit=5"
	data, err := getBytes(u)
	if err != nil {
		return nil
	}
	var parsed struct {
		Data []jikanManga `json:"data"`
	}
	if json.Unmarshal(data, &parsed) != nil {
		return nil
	}
	var best *jikanManga
	bestScore := -1.0
	bestYear := 999999
	for i := range parsed.Data {
		item := &parsed.Data[i]
		if strings.TrimSpace(item.Synopsis) == "" {
			continue
		}
		score := max3(calcPrecision(query, item.Title), calcPrecision(query, item.TitleEnglish), 0)
		y := item.Published.Prop.From.Year
		if y == 0 {
			y = 9999
		}
		if score >= 0.45 && (score > bestScore || (score == bestScore && y < bestYear)) {
			bestScore = score
			bestYear = y
			best = item
		}
	}
	if best == nil {
		return nil
	}
	return parseJikan(best, query)
}

func fetchJikanByID(id int, query string) *SynopsisMetadata {
	u := fmt.Sprintf("https://api.jikan.moe/v4/manga/%d", id)
	data, err := getBytes(u)
	if err != nil {
		return nil
	}
	var parsed struct {
		Data *jikanManga `json:"data"`
	}
	if json.Unmarshal(data, &parsed) != nil || parsed.Data == nil {
		return nil
	}
	return parseJikan(parsed.Data, query)
}

func parseJikan(item *jikanManga, query string) *SynopsisMetadata {
	if strings.TrimSpace(item.Synopsis) == "" {
		return nil
	}
	title := item.Title
	if title == "" {
		title = query
	}
	status := map[string]string{
		"Publishing":   "Em Lançamento",
		"Finished":     "Concluído",
		"On Hiatus":    "Em Hiato",
		"Discontinued": "Descontinuado",
	}[item.Status]

	year := ""
	if item.Published.Prop.From.Year > 0 {
		year = strconv.Itoa(item.Published.Prop.From.Year)
	}
	author := ""
	if len(item.Authors) > 0 {
		author = item.Authors[0].Name
	}
	var genres []string
	seenG := map[string]bool{}
	for _, g := range item.Genres {
		tg := translateGenre(g.Name)
		if !seenG[tg] {
			seenG[tg] = true
			genres = append(genres, tg)
			if len(genres) == 5 {
				break
			}
		}
	}
	return &SynopsisMetadata{
		Title:    title,
		Synopsis: cleanDescription(translateToPortuguese(item.Synopsis)),
		Genres:   genres,
		Status:   status,
		Author:   author,
		Year:     year,
		Source:   "MyAnimeList",
	}
}

// --- Helpers ---

func calcPrecision(query, candidate string) float64 {
	if strings.TrimSpace(query) == "" || strings.TrimSpace(candidate) == "" {
		return 0
	}
	qNorm := normalize(query)
	cNorm := normalize(candidate)
	if qNorm == cNorm {
		return 1.0
	}
	cues := []string{
		"new waves", "eternal force", "ragnarok", "season 2", "season 3", "season 4",
		"part 2", "part 3", "shippuden", "brotherhood", "before the fall", "side story", "gaiden",
	}
	for _, cue := range cues {
		qHas := strings.Contains(qNorm, cue)
		cHas := strings.Contains(cNorm, cue)
		if qHas && !cHas {
			return 0.0
		}
		if !qHas && cHas {
			return 0.2
		}
	}
	qToks := tokenSet(qNorm)
	cToks := tokenSet(cNorm)
	if len(qToks) == 0 || len(cToks) == 0 {
		return 0
	}
	inter := 0
	union := map[string]bool{}
	for t := range qToks {
		union[t] = true
		if cToks[t] {
			inter++
		}
	}
	for t := range cToks {
		union[t] = true
	}
	score := float64(inter) / float64(len(union))
	if strings.HasPrefix(cNorm, qNorm) || strings.HasPrefix(qNorm, cNorm) {
		score += 0.2
	}
	if score > 1.0 {
		score = 1.0
	}
	return score
}

func normalize(s string) string {
	s = strings.ToLower(s)
	s = nonAlnumRe.ReplaceAllString(s, " ")
	return strings.TrimSpace(multiSpaceRe.ReplaceAllString(s, " "))
}

func tokenSet(norm string) map[string]bool {
	out := map[string]bool{}
	for _, p := range strings.Fields(norm) {
		if len(p) > 1 {
			out[p] = true
		}
	}
	return out
}

func max3(a, b, c float64) float64 {
	m := a
	if b > m {
		m = b
	}
	if c > m {
		m = c
	}
	return m
}

func postJSON(u string, body []byte) ([]byte, error) {
	req, err := http.NewRequest(http.MethodPost, u, bytes.NewReader(body))
	if err != nil {
		return nil, err
	}
	req.Header.Set("Content-Type", "application/json")
	req.Header.Set("Accept", "application/json")
	req.Header.Set("User-Agent", "SENTRYweb/1.0 (SelfHosted)")
	resp, err := httpClient.Do(req)
	if err != nil {
		return nil, err
	}
	defer resp.Body.Close()
	if resp.StatusCode != 200 {
		return nil, fmt.Errorf("status %d", resp.StatusCode)
	}
	return io.ReadAll(resp.Body)
}

func getBytes(u string) ([]byte, error) {
	req, err := http.NewRequest(http.MethodGet, u, nil)
	if err != nil {
		return nil, err
	}
	req.Header.Set("User-Agent", "SENTRYweb/1.0 (SelfHosted)")
	resp, err := httpClient.Do(req)
	if err != nil {
		return nil, err
	}
	defer resp.Body.Close()
	if resp.StatusCode != 200 {
		return nil, fmt.Errorf("status %d", resp.StatusCode)
	}
	return io.ReadAll(resp.Body)
}

func looksEnglish(text string) bool {
	low := " " + strings.ToLower(text) + " "
	enCues := []string{" the ", " and ", " with ", " that ", " his ", " her ", " from ", " this ", " into ", " who ", " have ", " world ", " slave "}
	ptCues := []string{" que ", " uma ", " para ", " com ", " seu ", " sua ", " dos ", " das ", " não ", " como ", " pelo ", " pela ", " mundo "}
	enScore, ptScore := 0, 0
	for _, w := range enCues {
		if strings.Contains(low, w) {
			enScore++
		}
	}
	for _, w := range ptCues {
		if strings.Contains(low, w) {
			ptScore++
		}
	}
	return enScore >= 3 && enScore > ptScore
}

func truncateRunes(s string, max int) string {
	r := []rune(s)
	if len(r) <= max {
		return s
	}
	return string(r[:max])
}

func translateToPortuguese(text string) string {
	trimmed := strings.TrimSpace(truncateRunes(text, 1800))
	if trimmed == "" {
		return text
	}

	// Engine A: Google Translate via POST (avoids URL length limits & handles long synopses reliably)
	if out := translateGooglePost(trimmed); out != "" && strings.TrimSpace(out) != trimmed {
		return out
	}

	// Engine B: Fallback to MyMemory API (chunked <= 450 chars)
	if out := translateMyMemory(trimmed); out != "" && strings.TrimSpace(out) != trimmed {
		return out
	}

	return text
}

func translateGooglePost(text string) string {
	form := url.Values{}
	form.Set("q", text)
	u := "https://translate.googleapis.com/translate_a/single?client=gtx&sl=en&tl=pt-BR&dt=t"
	req, err := http.NewRequest(http.MethodPost, u, strings.NewReader(form.Encode()))
	if err != nil {
		return ""
	}
	req.Header.Set("Content-Type", "application/x-www-form-urlencoded; charset=utf-8")
	req.Header.Set("User-Agent", "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36")

	resp, err := httpClient.Do(req)
	if err != nil {
		return ""
	}
	defer resp.Body.Close()
	if resp.StatusCode != 200 {
		return ""
	}
	data, err := io.ReadAll(resp.Body)
	if err != nil {
		return ""
	}
	var raw []any
	if json.Unmarshal(data, &raw) != nil || len(raw) == 0 {
		return ""
	}
	sentences, ok := raw[0].([]any)
	if !ok {
		return ""
	}
	var sb strings.Builder
	for _, s := range sentences {
		if pair, ok := s.([]any); ok && len(pair) > 0 {
			if part, ok := pair[0].(string); ok {
				sb.WriteString(part)
			}
		}
	}
	return strings.TrimSpace(sb.String())
}

func translateMyMemory(text string) string {
	// Split by newline/sentence into <= 450 char chunks (MyMemory free API limit is 500 bytes/req)
	paragraphs := strings.Split(text, "\n")
	var translatedParts []string
	for _, p := range paragraphs {
		p = strings.TrimSpace(p)
		if p == "" {
			continue
		}
		chunk := truncateRunes(p, 450)
		u := "https://api.mymemory.translated.net/get?q=" + url.QueryEscape(chunk) + "&langpair=en|pt-BR"
		data, err := getBytes(u)
		if err != nil {
			translatedParts = append(translatedParts, p)
			continue
		}
		var parsed struct {
			ResponseData struct {
				TranslatedText string `json:"translatedText"`
			} `json:"responseData"`
		}
		if json.Unmarshal(data, &parsed) == nil && strings.TrimSpace(parsed.ResponseData.TranslatedText) != "" {
			translatedParts = append(translatedParts, strings.TrimSpace(parsed.ResponseData.TranslatedText))
		} else {
			translatedParts = append(translatedParts, p)
		}
	}
	return strings.Join(translatedParts, "\n\n")
}

func cleanDescription(raw string) string {
	s := malRewriteRe.ReplaceAllString(raw, "")
	s = htmlBrRe.ReplaceAllString(s, "\n")
	s = htmlTagRe.ReplaceAllString(s, "")
	s = strings.ReplaceAll(s, "\r", "")
	s = multiNewlineRe.ReplaceAllString(s, "\n\n")
	return strings.TrimSpace(s)
}

func translateGenre(g string) string {
	m := map[string]string{
		"action":        "Ação",
		"adventure":     "Aventura",
		"comedy":        "Comédia",
		"drama":         "Drama",
		"fantasy":       "Fantasia",
		"horror":        "Terror",
		"mystery":       "Mistério",
		"psychological": "Psicológico",
		"romance":       "Romance",
		"sci-fi":        "Ficção Científica",
		"slice of life": "Cotidiano",
		"supernatural":  "Sobrenatural",
		"thriller":      "Suspense",
		"martial arts":  "Artes Marciais",
		"historical":    "Histórico",
		"school life":   "Vida Escolar",
		"sports":        "Esportes",
		"mecha":         "Mecha",
		"isekai":        "Isekai",
		"magic":         "Magia",
		"military":      "Militar",
		"monsters":      "Monstros",
		"super power":   "Superpoderes",
		"vampire":       "Vampiro",
		"survival":      "Sobrevivência",
	}
	if pt, ok := m[strings.ToLower(strings.TrimSpace(g))]; ok {
		return pt
	}
	return g
}
