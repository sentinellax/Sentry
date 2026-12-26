package stats

import (
	"fmt"
	"sort"
	"strings"
	"time"

	"sentryweb/internal/db"
)

type Achievement struct {
	ID           string `json:"id"`
	Icon         string `json:"icon"`
	Title        string `json:"title"`
	Description  string `json:"description"`
	ProgressText string `json:"progress_text"`
	IsUnlocked   bool   `json:"is_unlocked"`
	UnlockedAt   int64  `json:"unlocked_at,omitempty"`
}

type GenreStat struct {
	Name  string `json:"name"`
	Count int    `json:"count"`
}

type HeatmapDay struct {
	Date      string `json:"date"`
	Intensity int    `json:"intensity"` // 0..3
	Minutes   int    `json:"minutes"`
}

type FavoriteSeriesItem struct {
	ID               string `json:"id"`
	Title            string `json:"title"`
	CoverHash        string `json:"cover_hash"`
	Format           string `json:"format"`
	ReadingState     string `json:"reading_state"`
	TotalChapters    int    `json:"total_chapters"`
	FinishedChapters int    `json:"finished_chapters"`
	ProgressPercent  int    `json:"progress_percent"`
	NextChapterID    string `json:"next_chapter_id"`
	NextChapterTitle string `json:"next_chapter_title"`
	ActionLabel      string `json:"action_label"` // "Começar", "Continuar", "Reler"
	ReadingTimeSec   int64  `json:"reading_time_sec"`
	IsHidden         bool   `json:"is_hidden"`
}

type StatsResponse struct {
	TotalReadingTimeMs    int64                `json:"total_reading_time_ms"`
	TotalPagesRead        int                  `json:"total_pages_read"`
	TotalChaptersFinished int                  `json:"total_chapters_finished"`
	TotalSeriesCompleted  int                  `json:"total_series_completed"`
	CurrentStreakDays     int                  `json:"current_streak_days"`
	BestStreakDays        int                  `json:"best_streak_days"`
	ActiveDaysCount       int                  `json:"active_days_count"`
	AvgDailyReadingTimeMs int64                `json:"avg_daily_reading_time_ms"`
	SecondsPerPage        int                  `json:"seconds_per_page"`
	ReaderProfileTitle    string               `json:"reader_profile_title"`
	ReaderProfileSubtitle string               `json:"reader_profile_subtitle"`
	TopDayOfWeek          string               `json:"top_day_of_week"`
	TopGenres             []GenreStat          `json:"top_genres"`
	HeatmapDays           []HeatmapDay         `json:"heatmap_days"`
	Achievements          []Achievement        `json:"achievements"`
	Favorites             []FavoriteSeriesItem `json:"favorites"`
	FavoritesTotalTimeSec int64                `json:"favorites_total_time_sec"`
}

func formatIntBR(n int) string {
	s := fmt.Sprintf("%d", n)
	if len(s) <= 3 {
		return s
	}
	var out []byte
	rem := len(s) % 3
	if rem > 0 {
		out = append(out, s[:rem]...)
	}
	for i := rem; i < len(s); i += 3 {
		if len(out) > 0 {
			out = append(out, '.')
		}
		out = append(out, s[i:i+3]...)
	}
	return string(out)
}

func Compute(d *db.DB, userID string) (*StatsResponse, error) {
	return ComputeWithOptions(d, userID, true)
}

func ComputeWithOptions(d *db.DB, userID string, includeHidden bool) (*StatsResponse, error) {
	userID = d.ResolveUserID(userID)
	rawSeries, err := d.ListAllSeriesForUser(userID)
	if err != nil {
		return nil, err
	}
	allChapters, err := d.ListAllChaptersForUser(userID)
	if err != nil {
		return nil, err
	}

	hiddenSeries := make(map[string]bool)
	var allSeries []db.Series
	for _, s := range rawSeries {
		if !includeHidden && s.IsHidden {
			hiddenSeries[s.ID] = true
			continue
		}
		allSeries = append(allSeries, s)
	}

	chaptersBySeries := make(map[string][]db.Chapter)
	chapterToSeries := make(map[string]string)
	chaptersFinished := 0
	formatsReadSet := make(map[string]bool)

	for _, c := range allChapters {
		if hiddenSeries[c.SeriesID] {
			continue
		}
		chaptersBySeries[c.SeriesID] = append(chaptersBySeries[c.SeriesID], c)
		chapterToSeries[c.ID] = c.SeriesID
		if c.IsCompleted {
			chaptersFinished++
		}
		if c.CurrentPage > 0 || c.IsCompleted {
			formatsReadSet[c.Format] = true
		}
	}

	seriesCompleted := 0
	favoritesCount := 0
	for _, s := range allSeries {
		if s.IsFavorite {
			favoritesCount++
		}
		chs := chaptersBySeries[s.ID]
		if len(chs) > 0 {
			done := 0
			for _, c := range chs {
				if c.IsCompleted {
					done++
				}
			}
			if done == len(chs) {
				seriesCompleted++
			}
		}
	}

	// Aggregate reading_sessions strictly from real session records (never Unix timestamps!)
	rows, err := d.Conn.Query(`SELECT chapter_id, duration_sec, pages_read, hour_of_day, day_key, started_at FROM reading_sessions WHERE user_id = ?`, userID)
	if err != nil {
		return nil, err
	}
	defer rows.Close()

	var totalSec int64
	var totalPages int
	morningSessions := 0
	afternoonSessions := 0
	nightSessions := 0    // 00:00..04:59 for night_owl achievement
	eveningNightSlot := 0 // 18:00..04:59 for profile
	dowCounts := [7]int{} // 0=Sunday .. 6=Saturday
	daySeconds := make(map[string]int64)
	seriesSessionSec := make(map[string]int64)

	for rows.Next() {
		var chID, dayKey string
		var durSec, pages, hour int
		var startedAt int64
		if err := rows.Scan(&chID, &durSec, &pages, &hour, &dayKey, &startedAt); err != nil {
			continue
		}
		if _, ok := chapterToSeries[chID]; !includeHidden && !ok {
			continue
		}
		if durSec > 0 {
			totalSec += int64(durSec)
			daySeconds[dayKey] += int64(durSec)
			if sid, ok := chapterToSeries[chID]; ok {
				seriesSessionSec[sid] += int64(durSec)
			}
		}
		if pages > 0 {
			totalPages += pages
		}
		if hour >= 0 && hour <= 4 {
			nightSessions++
		}
		if hour >= 5 && hour <= 11 {
			morningSessions++
		} else if hour >= 12 && hour <= 17 {
			afternoonSessions++
		} else {
			eveningNightSlot++
		}

		if t, err := time.ParseInLocation("2006-01-02", dayKey, time.Local); err == nil {
			dowCounts[int(t.Weekday())]++
		}
	}

	// Calculate current & best streak from active day_keys
	currentStreak, bestStreak := computeStreaks(daySeconds)
	activeDaysCount := len(daySeconds)
	totalTimeMs := totalSec * 1000
	avgDailyMs := int64(0)
	if activeDaysCount > 0 {
		avgDailyMs = totalTimeMs / int64(activeDaysCount)
	}
	secondsPerPage := 0
	if totalPages > 0 && totalSec > 0 {
		secondsPerPage = int(totalSec / int64(totalPages))
	}

	// Reader Profile (1:1 with ReadingStatsManager.kt)
	totalSlotSessions := morningSessions + afternoonSessions + eveningNightSlot
	weekendReads := dowCounts[0] + dowCounts[6]
	profileTitle, profileSubtitle := computeProfile(
		currentStreak, totalPages, chaptersFinished, totalSlotSessions, weekendReads,
		morningSessions, afternoonSessions, eveningNightSlot,
	)

	// Top day of week
	dowNames := []string{"Domingo", "Segunda", "Terça", "Quarta", "Quinta", "Sexta", "Sábado"}
	topDow := "Variado"
	maxDow := 0
	for i, cnt := range dowCounts {
		if cnt > maxDow {
			maxDow = cnt
			topDow = dowNames[i]
		}
	}

	// Top genres
	topGenres := computeTopGenres(allSeries)

	// 30-day heatmap
	now := time.Now()
	heatmap := make([]HeatmapDay, 0, 30)
	for daysAgo := 29; daysAgo >= 0; daysAgo-- {
		day := now.AddDate(0, 0, -daysAgo).Format("2006-01-02")
		sec := daySeconds[day]
		mins := int(sec / 60)
		intensity := 0
		if sec > 0 {
			switch {
			case mins >= 45:
				intensity = 3
			case mins >= 15:
				intensity = 2
			default:
				intensity = 1
			}
		}
		heatmap = append(heatmap, HeatmapDay{Date: day, Intensity: intensity, Minutes: mins})
	}

	// Unlocked timestamps from DB
	unlockedTimes := make(map[string]int64)
	if aRows, err := d.Conn.Query(`SELECT id, unlocked_at FROM user_achievements WHERE user_id = ?`, userID); err == nil {
		for aRows.Next() {
			var id string
			var ts int64
			if aRows.Scan(&id, &ts) == nil {
				unlockedTimes[id] = ts
			}
		}
		aRows.Close()
	}

	// Exact 16 Achievements (1:1 with SENTRYweb_SPEC.md & ReadingStatsManager.kt)
	totalBooks := len(allSeries)
	if len(allChapters) > totalBooks {
		totalBooks = len(allChapters)
	}
	speedText := "Iniciando..."
	if secondsPerPage > 0 {
		speedText = fmt.Sprintf("~%d seg / pág", secondsPerPage)
	}

	achievements := []Achievement{
		{
			ID: "streak_5", Icon: "🔥", Title: "Constante",
			Description:  "Leu por 5 dias seguidos sem quebrar a sequência.",
			ProgressText: fmt.Sprintf("%d / 5 dias seguidos", currentStreak),
			IsUnlocked:   currentStreak >= 5 || bestStreak >= 5,
		},
		{
			ID: "pages_1000", Icon: "📖", Title: "Devorador",
			Description:  "Leu mais de 1.000 páginas no aplicativo.",
			ProgressText: fmt.Sprintf("%s / 1.000 páginas", formatIntBR(totalPages)),
			IsUnlocked:   totalPages >= 1000,
		},
		{
			ID: "night_owl", Icon: "🦉", Title: "Coruja",
			Description:  "Fez leituras de madrugada (entre 00:00 e 04:59).",
			ProgressText: fmt.Sprintf("%d sessões noturnas registradas", nightSessions),
			IsUnlocked:   nightSessions > 0,
		},
		{
			ID: "morning_owl", Icon: "🌅", Title: "Alvorada",
			Description:  "Fez leituras no início da manhã (entre 05:00 e 11:59).",
			ProgressText: fmt.Sprintf("%d sessões matinais registradas", morningSessions),
			IsUnlocked:   morningSessions > 0,
		},
		{
			ID: "marathon", Icon: "⚡", Title: "Maratona",
			Description:  "Leu 5 ou mais capítulos no aplicativo.",
			ProgressText: fmt.Sprintf("%d / 5 capítulos", chaptersFinished),
			IsUnlocked:   chaptersFinished >= 5,
		},
		{
			ID: "collector", Icon: "📚", Title: "Coleção",
			Description:  "Manteve 50 ou mais obras/arquivos na sua biblioteca.",
			ProgressText: fmt.Sprintf("%d / 50 catalogados", totalBooks),
			IsUnlocked:   totalBooks >= 50,
		},
		{
			ID: "speed", Icon: "⏱️", Title: "Velocista",
			Description:  "Alcançou ritmo de leitura ágil abaixo de 45s por página.",
			ProgressText: speedText,
			IsUnlocked:   secondsPerPage >= 1 && secondsPerPage <= 45,
		},
		{
			ID: "finisher", Icon: "🎯", Title: "Fiel",
			Description:  "Concluiu 100% de pelo menos 1 obra completa.",
			ProgressText: fmt.Sprintf("%d / 1 obra finalizada", seriesCompleted),
			IsUnlocked:   seriesCompleted >= 1,
		},
		{
			ID: "centurion", Icon: "👑", Title: "Centurião",
			Description:  "Concluiu a leitura de 100 capítulos.",
			ProgressText: fmt.Sprintf("%d / 100 capítulos", chaptersFinished),
			IsUnlocked:   chaptersFinished >= 100,
		},
		{
			ID: "versatile", Icon: "📦", Title: "Versátil",
			Description:  "Leu obras em 3 ou mais formatos diferentes.",
			ProgressText: fmt.Sprintf("%d / 3 formatos lidos", len(formatsReadSet)),
			IsUnlocked:   len(formatsReadSet) >= 3,
		},
		{
			ID: "focus", Icon: "🧘", Title: "Foco",
			Description:  "Acumulou mais de 45 minutos lendo quadrinhos.",
			ProgressText: fmt.Sprintf("%d / 45 min acumulados", totalSec/60),
			IsUnlocked:   totalTimeMs >= 45*60*1000,
		},
		{
			ID: "immersion", Icon: "💎", Title: "Imersão",
			Description:  "Acumulou mais de 10 horas de leitura no aplicativo.",
			ProgressText: fmt.Sprintf("%d / 10 horas acumuladas", totalSec/3600),
			IsUnlocked:   totalTimeMs >= 10*3600*1000,
		},
		{
			ID: "curator", Icon: "⭐", Title: "Curador",
			Description:  "Marcou e organizou 5 ou mais obras na sua lista de Favoritos.",
			ProgressText: fmt.Sprintf("%d / 5 favoritos marcados", favoritesCount),
			IsUnlocked:   favoritesCount >= 5,
		},
		{
			ID: "grandmaster", Icon: "🎓", Title: "Sábio",
			Description:  "Leu mais de 2.500 páginas no aplicativo.",
			ProgressText: fmt.Sprintf("%s / 2.500 páginas", formatIntBR(totalPages)),
			IsUnlocked:   totalPages >= 2500,
		},
		{
			ID: "legend", Icon: "🏆", Title: "Lenda",
			Description:  "Manteve sequência de 30 dias ou acumulou 24h de leitura.",
			ProgressText: fmt.Sprintf("%d / 30 dias recorde • %d / 24h", bestStreak, totalSec/3600),
			IsUnlocked:   bestStreak >= 30 || totalTimeMs >= 24*3600*1000,
		},
		{
			ID: "sentinel", Icon: "🛡️", Title: "Sentinela",
			Description:  "O guardião supremo da leitura. Acumule 50h de leitura ou mais de 5.000 páginas no SENTRYweb.",
			ProgressText: fmt.Sprintf("%s / 5.000 páginas • %d / 50h", formatIntBR(totalPages), totalSec/3600),
			IsUnlocked:   totalPages >= 5000 || totalTimeMs >= 50*3600*1000,
		},
	}

	for i := range achievements {
		if ts, ok := unlockedTimes[achievements[i].ID]; ok {
			achievements[i].UnlockedAt = ts
		}
	}

	// Favorites list with REAL accumulated time (zero Unix-timestamp bugs!)
	var favorites []FavoriteSeriesItem
	var favTotalSec int64
	avgSecPerPage := int64(secondsPerPage)
	if avgSecPerPage <= 0 {
		avgSecPerPage = 20 // fallback estimate if pages exist without recorded session time
	}

	for _, s := range allSeries {
		if !s.IsFavorite {
			continue
		}
		chs := chaptersBySeries[s.ID]
		totalCh := len(chs)
		doneCh := 0
		format := ""
		coverHash := s.CoverHash
		var nextCh *db.Chapter
		var lastReadCh *db.Chapter
		var favPagesRead int64

		for i := range chs {
			c := &chs[i]
			if format == "" {
				format = c.Format
			}
			if coverHash == "" && c.CoverHash != "" {
				coverHash = c.CoverHash
			}
			if c.IsCompleted {
				doneCh++
				if c.PageCount > 0 {
					favPagesRead += int64(c.PageCount)
				}
			} else {
				favPagesRead += int64(c.CurrentPage)
				if nextCh == nil {
					nextCh = c
				}
			}
			if c.LastReadAt > 0 && (lastReadCh == nil || c.LastReadAt > lastReadCh.LastReadAt) {
				lastReadCh = c
			}
		}

		// Prioritize resuming the last read unfinished chapter
		chosen := nextCh
		if lastReadCh != nil && !lastReadCh.IsCompleted {
			chosen = lastReadCh
		}
		if chosen == nil && len(chs) > 0 {
			chosen = &chs[0]
		}

		pct := 0
		if totalCh > 0 {
			pct = (doneCh * 100) / totalCh
		}
		actionLabel := "Começar"
		if totalCh > 0 && doneCh == totalCh {
			actionLabel = "Reler"
		} else if doneCh > 0 || (lastReadCh != nil && lastReadCh.CurrentPage > 0) {
			actionLabel = "Continuar"
		}

		serSec := seriesSessionSec[s.ID]
		if serSec == 0 && favPagesRead > 0 {
			serSec = favPagesRead * avgSecPerPage
		}
		favTotalSec += serSec

		item := FavoriteSeriesItem{
			ID:               s.ID,
			Title:            s.Title,
			CoverHash:        coverHash,
			Format:           format,
			ReadingState:     s.ReadingState,
			TotalChapters:    totalCh,
			FinishedChapters: doneCh,
			ProgressPercent:  pct,
			ActionLabel:      actionLabel,
			ReadingTimeSec:   serSec,
			IsHidden:         s.IsHidden,
		}
		if chosen != nil {
			item.NextChapterID = chosen.ID
			item.NextChapterTitle = chosen.Title
		}
		favorites = append(favorites, item)
	}
	if favorites == nil {
		favorites = []FavoriteSeriesItem{}
	}

	return &StatsResponse{
		TotalReadingTimeMs:    totalTimeMs,
		TotalPagesRead:        totalPages,
		TotalChaptersFinished: chaptersFinished,
		TotalSeriesCompleted:  seriesCompleted,
		CurrentStreakDays:     currentStreak,
		BestStreakDays:        bestStreak,
		ActiveDaysCount:       activeDaysCount,
		AvgDailyReadingTimeMs: avgDailyMs,
		SecondsPerPage:        secondsPerPage,
		ReaderProfileTitle:    profileTitle,
		ReaderProfileSubtitle: profileSubtitle,
		TopDayOfWeek:          topDow,
		TopGenres:             topGenres,
		HeatmapDays:           heatmap,
		Achievements:          achievements,
		Favorites:             favorites,
		FavoritesTotalTimeSec: favTotalSec,
	}, nil
}

// EvaluateAndUnlock inserts newly unlocked achievements into DB and returns those not yet notified.
// Honors silent initialization on first run so existing unlocks never flood the user.
func EvaluateAndUnlock(d *db.DB, userID string) ([]Achievement, error) {
	userID = d.ResolveUserID(userID)
	st, err := Compute(d, userID)
	if err != nil {
		return nil, err
	}

	initialized := d.GetSettingBoolForUser(userID, "achievements_initialized")
	now := time.Now().UnixMilli()

	// Load existing DB rows
	existing := make(map[string]int) // id -> notified (0/1)
	if rows, err := d.Conn.Query(`SELECT id, notified FROM user_achievements WHERE user_id = ?`, userID); err == nil {
		for rows.Next() {
			var id string
			var notif int
			if rows.Scan(&id, &notif) == nil {
				existing[id] = notif
			}
		}
		rows.Close()
	}

	if !initialized {
		for _, a := range st.Achievements {
			if a.IsUnlocked {
				_, _ = d.Conn.Exec(`INSERT OR IGNORE INTO user_achievements (user_id, id, unlocked_at, notified) VALUES (?, ?, ?, 1)`, userID, a.ID, now)
			}
		}
		_ = d.SetSettingForUser(userID, "achievements_initialized", "true")
		return []Achievement{}, nil
	}

	var newlyUnlocked []Achievement
	for _, a := range st.Achievements {
		if !a.IsUnlocked {
			continue
		}
		notif, ok := existing[a.ID]
		if !ok {
			_, _ = d.Conn.Exec(`INSERT OR IGNORE INTO user_achievements (user_id, id, unlocked_at, notified) VALUES (?, ?, ?, 0)`, userID, a.ID, now)
			a.UnlockedAt = now
			newlyUnlocked = append(newlyUnlocked, a)
		} else if notif == 0 {
			newlyUnlocked = append(newlyUnlocked, a)
		}
	}
	if newlyUnlocked == nil {
		newlyUnlocked = []Achievement{}
	}
	return newlyUnlocked, nil
}

func AckAchievements(d *db.DB, userID string, ids []string) error {
	userID = d.ResolveUserID(userID)
	for _, id := range ids {
		_, err := d.Conn.Exec(`UPDATE user_achievements SET notified = 1 WHERE user_id = ? AND id = ?`, userID, id)
		if err != nil {
			return err
		}
	}
	return nil
}

func computeStreaks(daySeconds map[string]int64) (int, int) {
	if len(daySeconds) == 0 {
		return 0, 0
	}
	var days []time.Time
	for k, sec := range daySeconds {
		if sec <= 0 {
			continue
		}
		if t, err := time.ParseInLocation("2006-01-02", k, time.Local); err == nil {
			days = append(days, t)
		}
	}
	if len(days) == 0 {
		return 0, 0
	}
	sort.Slice(days, func(i, j int) bool { return days[i].Before(days[j]) })

	best := 1
	run := 1
	for i := 1; i < len(days); i++ {
		diff := int(days[i].Sub(days[i-1]).Hours() / 24)
		if diff == 1 {
			run++
			if run > best {
				best = run
			}
		} else if diff > 1 {
			run = 1
		}
	}

	// Current streak is valid if the last active day is today or yesterday
	today := time.Now()
	todayMidnight := time.Date(today.Year(), today.Month(), today.Day(), 0, 0, 0, 0, time.Local)
	last := days[len(days)-1]
	gap := int(todayMidnight.Sub(last).Hours() / 24)
	current := 0
	if gap <= 1 {
		current = run
	}
	return current, best
}

func computeProfile(streak, totalPages, chaptersFinished, totalSessions, weekendReads, morning, afternoon, night int) (string, string) {
	switch {
	case streak >= 7:
		return "Leitor Implacável 🔥", "Sequência impressionante de 7+ dias seguidos lendo!"
	case streak >= 4:
		return "Leitor Focado 🎯", "Mantendo um ritmo firme e consistente todos os dias."
	case totalPages >= 1000:
		return "Devorador de Páginas ⚡", "Mais de 1.000 páginas viradas na sua jornada!"
	case chaptersFinished >= 20:
		return "Mestre dos Capítulos 🏆", "Vinte ou mais capítulos já finalizados na estante."
	case totalSessions >= 5 && weekendReads*2 >= totalSessions:
		return "Maratonista de FDS 🏃", "Você concentra a maior parte da sua leitura nos fins de semana."
	case night >= morning && night >= afternoon && night > 0:
		return "Coruja Noturna 🦉", "A maioria das suas leituras acontecem à noite ou madrugada."
	case afternoon >= morning && afternoon >= night && afternoon > 0:
		return "Leitor Vespertino ☕", "Você aproveita a tarde para colocar suas histórias em dia."
	case morning > 0:
		return "Madrugador 🌅", "Você prefere começar o dia lendo logo cedo pela manhã."
	default:
		return "Leitor Curioso 📚", "Descobrindo novas histórias a cada página virada."
	}
}

func computeTopGenres(allSeries []db.Series) []GenreStat {
	counts := make(map[string]int)
	for _, s := range allSeries {
		for _, g := range s.Genres {
			g = strings.TrimSpace(g)
			if g != "" {
				counts[g]++
			}
		}
	}
	if len(counts) == 0 {
		for _, s := range allSeries {
			t := strings.ToLower(s.Title)
			switch {
			case strings.Contains(t, "breaker") || strings.Contains(t, "action") || strings.Contains(t, "shounen") || strings.Contains(t, "solo"):
				counts["Ação / Shounen"]++
			case strings.Contains(t, "berserk") || strings.Contains(t, "seinen") || strings.Contains(t, "dark") || strings.Contains(t, "monster"):
				counts["Seinen / Dark"]++
			case strings.Contains(t, "love") || strings.Contains(t, "romance") || strings.Contains(t, "shoujo"):
				counts["Romance"]++
			case strings.Contains(t, "piece") || strings.Contains(t, "aventura") || strings.Contains(t, "adventure"):
				counts["Aventura / Fantasia"]++
			case strings.Contains(t, "mystery") || strings.Contains(t, "detective") || strings.Contains(t, "thriller"):
				counts["Mistério / Suspense"]++
			default:
				counts["Mangá / Quadrinho"]++
			}
		}
	}
	var out []GenreStat
	for k, v := range counts {
		out = append(out, GenreStat{Name: k, Count: v})
	}
	sort.Slice(out, func(i, j int) bool {
		if out[i].Count != out[j].Count {
			return out[i].Count > out[j].Count
		}
		return out[i].Name < out[j].Name
	})
	if len(out) > 4 {
		out = out[:4]
	}
	if out == nil {
		out = []GenreStat{}
	}
	return out
}
