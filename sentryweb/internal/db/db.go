package db

import (
	"crypto/sha1"
	"database/sql"
	"encoding/hex"
	"encoding/json"
	"fmt"
	"os"
	"path/filepath"
	"strings"
	"time"

	_ "modernc.org/sqlite"
)

type DB struct {
	Conn    *sql.DB
	DataDir string
}

type LibraryRoot struct {
	ID      int64  `json:"id"`
	Path    string `json:"path"`
	Enabled bool   `json:"enabled"`
}

type Series struct {
	ID            string   `json:"id"`
	RootID        int64    `json:"root_id"`
	Title         string   `json:"title"`
	FolderPath    string   `json:"-"` // Never expose raw host disk paths
	CoverHash     string   `json:"cover_hash"`
	CustomCover   string   `json:"custom_cover"`
	IsFavorite    bool     `json:"is_favorite"`
	IsHidden      bool     `json:"is_hidden"`
	ReadingState  string   `json:"reading_state"` // "plan", "reading", "completed"
	Synopsis      string   `json:"synopsis"`
	Author        string   `json:"author"`
	Genres        []string `json:"genres"`
	MetaStatus    string   `json:"meta_status"`
	MetaYear      string   `json:"meta_year"`
	MetaSource    string   `json:"meta_source"`
	MetaUpdatedAt int64    `json:"meta_updated_at"`
	UpdatedAt     int64    `json:"updated_at"`
}

type Chapter struct {
	ID             string `json:"id"`
	SeriesID       string `json:"series_id"`
	Title          string `json:"title"`
	FilePath       string `json:"-"` // Never expose raw host disk paths
	InternalPrefix string `json:"internal_prefix,omitempty"`
	Format         string `json:"format"`
	FileSize       int64  `json:"file_size"`
	FileMtime      int64  `json:"file_mtime"`
	PageCount      int    `json:"page_count"`
	CoverHash      string `json:"cover_hash"`
	CurrentPage    int    `json:"current_page"`
	IsCompleted    bool   `json:"is_completed"`
	LastReadAt     int64  `json:"last_read_at"`
	SortOrder      int    `json:"sort_order"`
}

const DefaultUserID = "default"

type User struct {
	ID        string `json:"id"`
	Name      string `json:"name"`
	PinHash   string `json:"-"`
	HasPin    bool   `json:"has_pin"`
	IsAdmin   bool   `json:"is_admin"`
	CreatedAt int64  `json:"created_at"`
}

func IsUserSettingKey(key string) bool {
	switch key {
	case "show_hidden", "default_read_mode", "reader_dimmer",
		"use_system_brightness", "keep_screen_on", "haptics_enabled",
		"steam_popup_enabled", "achievements_initialized":
		return true
	default:
		return false
	}
}

type ReadingSession struct {
	ID          int64  `json:"id"`
	ChapterID   string `json:"chapter_id"`
	StartedAt   int64  `json:"started_at"`
	DurationSec int    `json:"duration_sec"`
	PagesRead   int    `json:"pages_read"`
	HourOfDay   int    `json:"hour_of_day"`
	DayKey      string `json:"day_key"`
}

var DefaultSettings = map[string]string{
	"use_system_brightness": "true",
	"reader_dimmer":         "100",
	"haptics_enabled":       "true",
	"steam_popup_enabled":   "true",
	"cbz_subfolders":        "true",
	"individual_covers":     "true",
	"online_metadata":       "true",
	"default_read_mode":     "ltr",
	"keep_screen_on":        "true",
	"content_protection":    "true",
	"show_hidden":           "false",
}

func StableID(parts ...string) string {
	h := sha1.New()
	for i, p := range parts {
		if i > 0 {
			h.Write([]byte{0})
		}
		h.Write([]byte(p))
	}
	return hex.EncodeToString(h.Sum(nil))[:16]
}

func Open(dataDir string) (*DB, error) {
	if err := os.MkdirAll(dataDir, 0755); err != nil {
		return nil, fmt.Errorf("create data dir: %w", err)
	}
	dbPath := filepath.Join(dataDir, "sentry.db")

	conn, err := sql.Open("sqlite", dbPath)
	if err != nil {
		return nil, fmt.Errorf("open sqlite: %w", err)
	}
	conn.SetMaxOpenConns(1)
	conn.SetMaxIdleConns(1)

	pragmas := []string{
		"PRAGMA journal_mode = WAL;",
		"PRAGMA synchronous = NORMAL;",
		"PRAGMA temp_store = MEMORY;",
		"PRAGMA cache_size = -8000;",
		"PRAGMA foreign_keys = ON;",
		"PRAGMA busy_timeout = 5000;",
	}
	for _, p := range pragmas {
		if _, err := conn.Exec(p); err != nil {
			conn.Close()
			return nil, fmt.Errorf("exec %s: %w", p, err)
		}
	}

	d := &DB{Conn: conn, DataDir: dataDir}
	if err := d.migrate(); err != nil {
		conn.Close()
		return nil, err
	}
	return d, nil
}

func (d *DB) Close() error {
	return d.Conn.Close()
}

func (d *DB) migrate() error {
	schema := `
CREATE TABLE IF NOT EXISTS library_roots (
	id INTEGER PRIMARY KEY AUTOINCREMENT,
	path TEXT UNIQUE NOT NULL,
	enabled INTEGER DEFAULT 1
);

CREATE TABLE IF NOT EXISTS series (
	id TEXT PRIMARY KEY,
	root_id INTEGER,
	title TEXT NOT NULL,
	folder_path TEXT UNIQUE NOT NULL,
	cover_hash TEXT DEFAULT '',
	custom_cover TEXT DEFAULT '',
	is_favorite INTEGER DEFAULT 0,
	is_hidden INTEGER DEFAULT 0,
	reading_state TEXT DEFAULT 'plan',
	synopsis TEXT DEFAULT '',
	author TEXT DEFAULT '',
	genres_json TEXT DEFAULT '[]',
	meta_status TEXT DEFAULT '',
	meta_year TEXT DEFAULT '',
	meta_source TEXT DEFAULT '',
	meta_updated_at INTEGER DEFAULT 0,
	updated_at INTEGER DEFAULT 0
);

CREATE TABLE IF NOT EXISTS chapters (
	id TEXT PRIMARY KEY,
	series_id TEXT NOT NULL REFERENCES series(id) ON DELETE CASCADE,
	title TEXT NOT NULL,
	file_path TEXT NOT NULL,
	internal_prefix TEXT DEFAULT '',
	format TEXT NOT NULL,
	file_size INTEGER DEFAULT 0,
	file_mtime INTEGER DEFAULT 0,
	page_count INTEGER DEFAULT 0,
	cover_hash TEXT DEFAULT '',
	current_page INTEGER DEFAULT 0,
	is_completed INTEGER DEFAULT 0,
	last_read_at INTEGER DEFAULT 0,
	sort_order INTEGER DEFAULT 0,
	UNIQUE(file_path, internal_prefix)
);

CREATE INDEX IF NOT EXISTS idx_chapters_series ON chapters(series_id, sort_order);
CREATE INDEX IF NOT EXISTS idx_chapters_last_read ON chapters(last_read_at DESC);

CREATE TABLE IF NOT EXISTS reading_sessions (
	id INTEGER PRIMARY KEY AUTOINCREMENT,
	chapter_id TEXT NOT NULL,
	started_at INTEGER NOT NULL,
	duration_sec INTEGER NOT NULL,
	pages_read INTEGER NOT NULL,
	hour_of_day INTEGER NOT NULL,
	day_key TEXT NOT NULL
);

CREATE INDEX IF NOT EXISTS idx_sessions_day ON reading_sessions(day_key);
CREATE INDEX IF NOT EXISTS idx_sessions_chapter ON reading_sessions(chapter_id);

CREATE TABLE IF NOT EXISTS achievements (
	id TEXT PRIMARY KEY,
	unlocked_at INTEGER NOT NULL,
	notified INTEGER DEFAULT 0
);

CREATE TABLE IF NOT EXISTS settings (
	key TEXT PRIMARY KEY,
	value TEXT NOT NULL
);

CREATE TABLE IF NOT EXISTS users (
	id TEXT PRIMARY KEY,
	name TEXT NOT NULL,
	pin_hash TEXT DEFAULT '',
	is_admin INTEGER DEFAULT 0,
	created_at INTEGER NOT NULL
);

CREATE TABLE IF NOT EXISTS user_series_state (
	user_id TEXT NOT NULL REFERENCES users(id) ON DELETE CASCADE,
	series_id TEXT NOT NULL REFERENCES series(id) ON DELETE CASCADE,
	is_favorite INTEGER DEFAULT 0,
	is_hidden INTEGER DEFAULT 0,
	reading_state TEXT DEFAULT 'plan',
	updated_at INTEGER DEFAULT 0,
	PRIMARY KEY (user_id, series_id)
);

CREATE TABLE IF NOT EXISTS user_chapter_progress (
	user_id TEXT NOT NULL REFERENCES users(id) ON DELETE CASCADE,
	chapter_id TEXT NOT NULL REFERENCES chapters(id) ON DELETE CASCADE,
	current_page INTEGER DEFAULT 0,
	is_completed INTEGER DEFAULT 0,
	last_read_at INTEGER DEFAULT 0,
	PRIMARY KEY (user_id, chapter_id)
);

CREATE TABLE IF NOT EXISTS user_settings (
	user_id TEXT NOT NULL REFERENCES users(id) ON DELETE CASCADE,
	key TEXT NOT NULL,
	value TEXT NOT NULL,
	PRIMARY KEY (user_id, key)
);

CREATE TABLE IF NOT EXISTS user_achievements (
	user_id TEXT NOT NULL REFERENCES users(id) ON DELETE CASCADE,
	id TEXT NOT NULL,
	unlocked_at INTEGER NOT NULL,
	notified INTEGER DEFAULT 0,
	PRIMARY KEY (user_id, id)
);
`
	if _, err := d.Conn.Exec(schema); err != nil {
		return fmt.Errorf("migrate schema: %w", err)
	}
	_, _ = d.Conn.Exec(`ALTER TABLE series ADD COLUMN is_hidden INTEGER DEFAULT 0`)
	_, _ = d.Conn.Exec(`ALTER TABLE reading_sessions ADD COLUMN user_id TEXT NOT NULL DEFAULT 'default'`)
	_, _ = d.Conn.Exec(`CREATE INDEX IF NOT EXISTS idx_sessions_user ON reading_sessions(user_id, day_key)`)
	for k, v := range DefaultSettings {
		_, _ = d.Conn.Exec(`INSERT OR IGNORE INTO settings (key, value) VALUES (?, ?)`, k, v)
	}
	if err := d.migrateUsers(); err != nil {
		return err
	}
	return nil
}

func (d *DB) migrateUsers() error {
	var userCount int
	if err := d.Conn.QueryRow(`SELECT COUNT(*) FROM users`).Scan(&userCount); err != nil {
		return err
	}
	if userCount == 0 {
		now := time.Now().UnixMilli()
		if _, err := d.Conn.Exec(`INSERT INTO users (id, name, pin_hash, is_admin, created_at) VALUES (?, ?, '', 1, ?)`, DefaultUserID, "Principal", now); err != nil {
			return err
		}
	}

	var migrated string
	_ = d.Conn.QueryRow(`SELECT value FROM settings WHERE key = 'multi_user_migrated'`).Scan(&migrated)
	if migrated == "true" {
		return nil
	}

	// Copy legacy per-user series state to default user
	_, _ = d.Conn.Exec(`
		INSERT OR IGNORE INTO user_series_state (user_id, series_id, is_favorite, is_hidden, reading_state, updated_at)
		SELECT 'default', id, is_favorite, COALESCE(is_hidden,0), COALESCE(reading_state,'plan'), COALESCE(updated_at,0)
		FROM series
		WHERE is_favorite != 0 OR COALESCE(is_hidden,0) != 0 OR COALESCE(reading_state,'plan') != 'plan'
	`)

	// Copy legacy per-user chapter progress to default user
	_, _ = d.Conn.Exec(`
		INSERT OR IGNORE INTO user_chapter_progress (user_id, chapter_id, current_page, is_completed, last_read_at)
		SELECT 'default', id, current_page, is_completed, last_read_at
		FROM chapters
		WHERE current_page > 0 OR is_completed != 0 OR last_read_at > 0
	`)

	// Copy legacy achievements to default user
	_, _ = d.Conn.Exec(`
		INSERT OR IGNORE INTO user_achievements (user_id, id, unlocked_at, notified)
		SELECT 'default', id, unlocked_at, notified FROM achievements
	`)

	// Copy legacy per-user settings to default user
	rows, err := d.Conn.Query(`SELECT key, value FROM settings`)
	if err == nil {
		type kv struct{ k, v string }
		var toCopy []kv
		for rows.Next() {
			var k, v string
			if rows.Scan(&k, &v) == nil && IsUserSettingKey(k) {
				toCopy = append(toCopy, kv{k, v})
			}
		}
		rows.Close()
		for _, item := range toCopy {
			_, _ = d.Conn.Exec(`INSERT OR IGNORE INTO user_settings (user_id, key, value) VALUES ('default', ?, ?)`, item.k, item.v)
		}
	}

	_, _ = d.Conn.Exec(`INSERT OR REPLACE INTO settings (key, value) VALUES ('multi_user_migrated', 'true')`)
	return nil
}

func (d *DB) GetAllSettings() (map[string]string, error) {
	out := make(map[string]string, len(DefaultSettings))
	for k, v := range DefaultSettings {
		out[k] = v
	}
	rows, err := d.Conn.Query(`SELECT key, value FROM settings`)
	if err != nil {
		return nil, err
	}
	defer rows.Close()
	for rows.Next() {
		var k, v string
		if err := rows.Scan(&k, &v); err == nil {
			out[k] = v
		}
	}
	return out, nil
}

func (d *DB) GetSetting(key string) string {
	var val string
	err := d.Conn.QueryRow(`SELECT value FROM settings WHERE key = ?`, key).Scan(&val)
	if err != nil {
		return DefaultSettings[key]
	}
	return val
}

func (d *DB) GetSettingBool(key string) bool {
	return strings.EqualFold(d.GetSetting(key), "true")
}

func (d *DB) SetSetting(key, value string) error {
	_, err := d.Conn.Exec(`INSERT INTO settings (key, value) VALUES (?, ?) ON CONFLICT(key) DO UPDATE SET value = excluded.value`, key, value)
	return err
}

func (d *DB) ListRoots() ([]LibraryRoot, error) {
	rows, err := d.Conn.Query(`SELECT id, path, enabled FROM library_roots ORDER BY id ASC`)
	if err != nil {
		return nil, err
	}
	defer rows.Close()
	var res []LibraryRoot
	for rows.Next() {
		var r LibraryRoot
		var en int
		if err := rows.Scan(&r.ID, &r.Path, &en); err == nil {
			r.Enabled = en != 0
			res = append(res, r)
		}
	}
	if res == nil {
		res = []LibraryRoot{}
	}
	return res, nil
}

func (d *DB) AddRoot(p string) (LibraryRoot, error) {
	clean := filepath.Clean(strings.TrimSpace(p))
	res, err := d.Conn.Exec(`INSERT INTO library_roots (path, enabled) VALUES (?, 1)`, clean)
	if err != nil {
		return LibraryRoot{}, err
	}
	id, _ := res.LastInsertId()
	return LibraryRoot{ID: id, Path: clean, Enabled: true}, nil
}

func (d *DB) EnsureDefaultRoot(p string) (bool, error) {
	p = strings.TrimSpace(p)
	if p == "" {
		return false, nil
	}
	clean := filepath.Clean(p)
	fi, err := os.Stat(clean)
	if err != nil || !fi.IsDir() {
		return false, nil
	}
	var count int
	if err := d.Conn.QueryRow(`SELECT COUNT(*) FROM library_roots`).Scan(&count); err != nil {
		return false, err
	}
	if count > 0 {
		return false, nil
	}
	_, err = d.AddRoot(clean)
	return err == nil, err
}

func (d *DB) DeleteRoot(id int64) error {
	_, _ = d.Conn.Exec(`DELETE FROM series WHERE root_id = ?`, id)
	_, err := d.Conn.Exec(`DELETE FROM library_roots WHERE id = ?`, id)
	_, _ = d.Conn.Exec(`DELETE FROM series WHERE root_id NOT IN (SELECT id FROM library_roots)`)
	return err
}

func ParseGenres(raw string) []string {
	var g []string
	if err := json.Unmarshal([]byte(raw), &g); err != nil || g == nil {
		return []string{}
	}
	return g
}

func (d *DB) GetSeries(id string) (*Series, error) {
	row := d.Conn.QueryRow(`
		SELECT id, COALESCE(root_id,0), title, folder_path, COALESCE(cover_hash,''), COALESCE(custom_cover,''),
		       is_favorite, COALESCE(is_hidden,0), COALESCE(reading_state,'plan'), COALESCE(synopsis,''), COALESCE(author,''),
		       COALESCE(genres_json,'[]'), COALESCE(meta_status,''), COALESCE(meta_year,''), COALESCE(meta_source,''),
		       COALESCE(meta_updated_at,0), COALESCE(updated_at,0)
		FROM series WHERE id = ?`, id)

	var s Series
	var fav, hidden int
	var genresRaw string
	err := row.Scan(
		&s.ID, &s.RootID, &s.Title, &s.FolderPath, &s.CoverHash, &s.CustomCover,
		&fav, &hidden, &s.ReadingState, &s.Synopsis, &s.Author,
		&genresRaw, &s.MetaStatus, &s.MetaYear, &s.MetaSource,
		&s.MetaUpdatedAt, &s.UpdatedAt,
	)
	if err != nil {
		return nil, err
	}
	s.IsFavorite = fav != 0
	s.IsHidden = hidden != 0
	s.Genres = ParseGenres(genresRaw)
	return &s, nil
}

func (d *DB) ListAllSeries() ([]Series, error) {
	rows, err := d.Conn.Query(`
		SELECT id, COALESCE(root_id,0), title, folder_path, COALESCE(cover_hash,''), COALESCE(custom_cover,''),
		       is_favorite, COALESCE(is_hidden,0), COALESCE(reading_state,'plan'), COALESCE(synopsis,''), COALESCE(author,''),
		       COALESCE(genres_json,'[]'), COALESCE(meta_status,''), COALESCE(meta_year,''), COALESCE(meta_source,''),
		       COALESCE(meta_updated_at,0), COALESCE(updated_at,0)
		FROM series`)
	if err != nil {
		return nil, err
	}
	defer rows.Close()
	var list []Series
	for rows.Next() {
		var s Series
		var fav, hidden int
		var genresRaw string
		if err := rows.Scan(
			&s.ID, &s.RootID, &s.Title, &s.FolderPath, &s.CoverHash, &s.CustomCover,
			&fav, &hidden, &s.ReadingState, &s.Synopsis, &s.Author,
			&genresRaw, &s.MetaStatus, &s.MetaYear, &s.MetaSource,
			&s.MetaUpdatedAt, &s.UpdatedAt,
		); err == nil {
			s.IsFavorite = fav != 0
			s.IsHidden = hidden != 0
			s.Genres = ParseGenres(genresRaw)
			list = append(list, s)
		}
	}
	if list == nil {
		list = []Series{}
	}
	return list, nil
}

func (d *DB) ListChaptersBySeries(seriesID string) ([]Chapter, error) {
	rows, err := d.Conn.Query(`
		SELECT id, series_id, title, file_path, COALESCE(internal_prefix,''), format,
		       file_size, file_mtime, page_count, COALESCE(cover_hash,''),
		       current_page, is_completed, last_read_at, sort_order
		FROM chapters WHERE series_id = ? ORDER BY sort_order ASC`, seriesID)
	if err != nil {
		return nil, err
	}
	defer rows.Close()
	var list []Chapter
	for rows.Next() {
		var c Chapter
		var comp int
		if err := rows.Scan(
			&c.ID, &c.SeriesID, &c.Title, &c.FilePath, &c.InternalPrefix, &c.Format,
			&c.FileSize, &c.FileMtime, &c.PageCount, &c.CoverHash,
			&c.CurrentPage, &comp, &c.LastReadAt, &c.SortOrder,
		); err == nil {
			c.IsCompleted = comp != 0
			list = append(list, c)
		}
	}
	if list == nil {
		list = []Chapter{}
	}
	return list, nil
}

func (d *DB) ListAllChapters() ([]Chapter, error) {
	rows, err := d.Conn.Query(`
		SELECT id, series_id, title, file_path, COALESCE(internal_prefix,''), format,
		       file_size, file_mtime, page_count, COALESCE(cover_hash,''),
		       current_page, is_completed, last_read_at, sort_order
		FROM chapters ORDER BY series_id, sort_order ASC`)
	if err != nil {
		return nil, err
	}
	defer rows.Close()
	var list []Chapter
	for rows.Next() {
		var c Chapter
		var comp int
		if err := rows.Scan(
			&c.ID, &c.SeriesID, &c.Title, &c.FilePath, &c.InternalPrefix, &c.Format,
			&c.FileSize, &c.FileMtime, &c.PageCount, &c.CoverHash,
			&c.CurrentPage, &comp, &c.LastReadAt, &c.SortOrder,
		); err == nil {
			c.IsCompleted = comp != 0
			list = append(list, c)
		}
	}
	if list == nil {
		list = []Chapter{}
	}
	return list, nil
}

func (d *DB) GetChapter(id string) (*Chapter, error) {
	row := d.Conn.QueryRow(`
		SELECT id, series_id, title, file_path, COALESCE(internal_prefix,''), format,
		       file_size, file_mtime, page_count, COALESCE(cover_hash,''),
		       current_page, is_completed, last_read_at, sort_order
		FROM chapters WHERE id = ?`, id)
	var c Chapter
	var comp int
	err := row.Scan(
		&c.ID, &c.SeriesID, &c.Title, &c.FilePath, &c.InternalPrefix, &c.Format,
		&c.FileSize, &c.FileMtime, &c.PageCount, &c.CoverHash,
		&c.CurrentPage, &comp, &c.LastReadAt, &c.SortOrder,
	)
	if err != nil {
		return nil, err
	}
	c.IsCompleted = comp != 0
	return &c, nil
}

func (d *DB) UpdateChapterPageCount(chapterID string, pageCount int) error {
	_, err := d.Conn.Exec(`UPDATE chapters SET page_count = ? WHERE id = ?`, pageCount, chapterID)
	return err
}

func (d *DB) UpdateChapterCoverHash(chapterID, hash string) error {
	_, err := d.Conn.Exec(`UPDATE chapters SET cover_hash = ? WHERE id = ?`, hash, chapterID)
	return err
}

func (d *DB) UpdateSeriesCoverHash(seriesID, hash string) error {
	_, err := d.Conn.Exec(`UPDATE series SET cover_hash = ? WHERE id = ?`, hash, seriesID)
	return err
}

func (d *DB) SyncSeriesStateFromChapters(seriesID string) error {
	chapters, err := d.ListChaptersBySeries(seriesID)
	if err != nil || len(chapters) == 0 {
		return err
	}
	total := len(chapters)
	completed := 0
	started := 0
	var maxRead int64
	for _, c := range chapters {
		if c.IsCompleted {
			completed++
		}
		if c.CurrentPage > 0 || c.LastReadAt > 0 || c.IsCompleted {
			started++
		}
		if c.LastReadAt > maxRead {
			maxRead = c.LastReadAt
		}
	}

	var newState string
	if completed == total {
		newState = "completed"
	} else if started > 0 {
		newState = "reading"
	} else {
		return nil
	}

	now := time.Now().UnixMilli()
	if maxRead > now {
		now = maxRead
	}
	_, err = d.Conn.Exec(`UPDATE series SET reading_state = ?, updated_at = ? WHERE id = ?`, newState, now, seriesID)
	return err
}

func (d *DB) ResetUserData() error {
	stmts := []string{
		`UPDATE chapters SET current_page = 0, is_completed = 0, last_read_at = 0`,
		`UPDATE series SET is_favorite = 0, is_hidden = 0, reading_state = 'plan', synopsis = '', author = '', genres_json = '[]', meta_status = '', meta_year = '', meta_source = '', meta_updated_at = 0`,
		`DELETE FROM reading_sessions`,
		`DELETE FROM achievements`,
		`DELETE FROM settings`,
	}
	for _, s := range stmts {
		if _, err := d.Conn.Exec(s); err != nil {
			return err
		}
	}
	for k, v := range DefaultSettings {
		_, _ = d.Conn.Exec(`INSERT OR IGNORE INTO settings (key, value) VALUES (?, ?)`, k, v)
	}
	return nil
}


// --- Multi-User / Profile Helpers ---

func (d *DB) ListUsers() ([]User, error) {
	rows, err := d.Conn.Query(`SELECT id, name, pin_hash, is_admin, created_at FROM users ORDER BY is_admin DESC, created_at ASC`)
	if err != nil {
		return nil, err
	}
	defer rows.Close()
	var list []User
	for rows.Next() {
		var u User
		var adm int
		if rows.Scan(&u.ID, &u.Name, &u.PinHash, &adm, &u.CreatedAt) == nil {
			u.IsAdmin = adm != 0
			u.HasPin = u.PinHash != ""
			list = append(list, u)
		}
	}
	if list == nil {
		list = []User{}
	}
	return list, nil
}

func (d *DB) GetUser(id string) (*User, error) {
	id = strings.TrimSpace(id)
	if id == "" {
		id = DefaultUserID
	}
	var u User
	var adm int
	err := d.Conn.QueryRow(`SELECT id, name, pin_hash, is_admin, created_at FROM users WHERE id = ?`, id).
		Scan(&u.ID, &u.Name, &u.PinHash, &adm, &u.CreatedAt)
	if err != nil {
		return nil, err
	}
	u.IsAdmin = adm != 0
	u.HasPin = u.PinHash != ""
	return &u, nil
}

func (d *DB) ResolveUserID(raw string) string {
	id := strings.TrimSpace(raw)
	if id == "" {
		return DefaultUserID
	}
	if u, err := d.GetUser(id); err == nil && u != nil {
		return u.ID
	}
	return DefaultUserID
}

func (d *DB) CreateUser(name, pinHash string) (*User, error) {
	name = strings.TrimSpace(name)
	if name == "" {
		return nil, fmt.Errorf("nome inválido")
	}
	now := time.Now().UnixMilli()
	id := StableID("user", name, fmt.Sprintf("%d", now))
	_, err := d.Conn.Exec(`INSERT INTO users (id, name, pin_hash, is_admin, created_at) VALUES (?, ?, ?, 0, ?)`, id, name, pinHash, now)
	if err != nil {
		return nil, err
	}
	return &User{ID: id, Name: name, PinHash: pinHash, HasPin: pinHash != "", IsAdmin: false, CreatedAt: now}, nil
}

func (d *DB) UpdateUser(id string, name *string, pinHash *string) error {
	if name != nil {
		n := strings.TrimSpace(*name)
		if n == "" {
			return fmt.Errorf("nome inválido")
		}
		if _, err := d.Conn.Exec(`UPDATE users SET name = ? WHERE id = ?`, n, id); err != nil {
			return err
		}
	}
	if pinHash != nil {
		if _, err := d.Conn.Exec(`UPDATE users SET pin_hash = ? WHERE id = ?`, *pinHash, id); err != nil {
			return err
		}
	}
	return nil
}

func (d *DB) DeleteUser(id string) error {
	if id == "" || id == DefaultUserID {
		return fmt.Errorf("não é possível excluir o perfil principal")
	}
	_, _ = d.Conn.Exec(`DELETE FROM reading_sessions WHERE user_id = ?`, id)
	_, err := d.Conn.Exec(`DELETE FROM users WHERE id = ?`, id)
	return err
}

func (d *DB) GetAllSettingsForUser(userID string) (map[string]string, error) {
	out, err := d.GetAllSettings()
	if err != nil {
		return nil, err
	}
	rows, err := d.Conn.Query(`SELECT key, value FROM user_settings WHERE user_id = ?`, userID)
	if err == nil {
		defer rows.Close()
		for rows.Next() {
			var k, v string
			if rows.Scan(&k, &v) == nil {
				out[k] = v
			}
		}
	}
	return out, nil
}

func (d *DB) GetSettingForUser(userID, key string) string {
	if IsUserSettingKey(key) {
		var val string
		if err := d.Conn.QueryRow(`SELECT value FROM user_settings WHERE user_id = ? AND key = ?`, userID, key).Scan(&val); err == nil {
			return val
		}
		if def, ok := DefaultSettings[key]; ok {
			return def
		}
		return ""
	}
	return d.GetSetting(key)
}

func (d *DB) GetSettingBoolForUser(userID, key string) bool {
	return strings.EqualFold(d.GetSettingForUser(userID, key), "true")
}

func (d *DB) SetSettingForUser(userID, key, value string) error {
	if IsUserSettingKey(key) {
		_, err := d.Conn.Exec(`
			INSERT INTO user_settings (user_id, key, value) VALUES (?, ?, ?)
			ON CONFLICT(user_id, key) DO UPDATE SET value = excluded.value`, userID, key, value)
		return err
	}
	return d.SetSetting(key, value)
}

func (d *DB) GetSeriesForUser(userID, id string) (*Series, error) {
	row := d.Conn.QueryRow(`
		SELECT s.id, COALESCE(s.root_id,0), s.title, s.folder_path, COALESCE(s.cover_hash,''), COALESCE(s.custom_cover,''),
		       COALESCE(uss.is_favorite,0), COALESCE(uss.is_hidden,0), COALESCE(uss.reading_state,'plan'),
		       COALESCE(s.synopsis,''), COALESCE(s.author,''), COALESCE(s.genres_json,'[]'),
		       COALESCE(s.meta_status,''), COALESCE(s.meta_year,''), COALESCE(s.meta_source,''),
		       COALESCE(s.meta_updated_at,0), COALESCE(NULLIF(uss.updated_at,0), s.updated_at, 0)
		FROM series s
		LEFT JOIN user_series_state uss ON uss.series_id = s.id AND uss.user_id = ?
		WHERE s.id = ?`, userID, id)

	var s Series
	var fav, hidden int
	var genresRaw string
	err := row.Scan(
		&s.ID, &s.RootID, &s.Title, &s.FolderPath, &s.CoverHash, &s.CustomCover,
		&fav, &hidden, &s.ReadingState, &s.Synopsis, &s.Author,
		&genresRaw, &s.MetaStatus, &s.MetaYear, &s.MetaSource,
		&s.MetaUpdatedAt, &s.UpdatedAt,
	)
	if err != nil {
		return nil, err
	}
	s.IsFavorite = fav != 0
	s.IsHidden = hidden != 0
	s.Genres = ParseGenres(genresRaw)
	return &s, nil
}

func (d *DB) ListAllSeriesForUser(userID string) ([]Series, error) {
	rows, err := d.Conn.Query(`
		SELECT s.id, COALESCE(s.root_id,0), s.title, s.folder_path, COALESCE(s.cover_hash,''), COALESCE(s.custom_cover,''),
		       COALESCE(uss.is_favorite,0), COALESCE(uss.is_hidden,0), COALESCE(uss.reading_state,'plan'),
		       COALESCE(s.synopsis,''), COALESCE(s.author,''), COALESCE(s.genres_json,'[]'),
		       COALESCE(s.meta_status,''), COALESCE(s.meta_year,''), COALESCE(s.meta_source,''),
		       COALESCE(s.meta_updated_at,0), COALESCE(NULLIF(uss.updated_at,0), s.updated_at, 0)
		FROM series s
		LEFT JOIN user_series_state uss ON uss.series_id = s.id AND uss.user_id = ?`, userID)
	if err != nil {
		return nil, err
	}
	defer rows.Close()
	var list []Series
	for rows.Next() {
		var s Series
		var fav, hidden int
		var genresRaw string
		if err := rows.Scan(
			&s.ID, &s.RootID, &s.Title, &s.FolderPath, &s.CoverHash, &s.CustomCover,
			&fav, &hidden, &s.ReadingState, &s.Synopsis, &s.Author,
			&genresRaw, &s.MetaStatus, &s.MetaYear, &s.MetaSource,
			&s.MetaUpdatedAt, &s.UpdatedAt,
		); err == nil {
			s.IsFavorite = fav != 0
			s.IsHidden = hidden != 0
			s.Genres = ParseGenres(genresRaw)
			list = append(list, s)
		}
	}
	if list == nil {
		list = []Series{}
	}
	return list, nil
}

func (d *DB) ListChaptersBySeriesForUser(userID, seriesID string) ([]Chapter, error) {
	rows, err := d.Conn.Query(`
		SELECT c.id, c.series_id, c.title, c.file_path, COALESCE(c.internal_prefix,''), c.format,
		       c.file_size, c.file_mtime, c.page_count, COALESCE(c.cover_hash,''),
		       COALESCE(ucp.current_page,0), COALESCE(ucp.is_completed,0), COALESCE(ucp.last_read_at,0), c.sort_order
		FROM chapters c
		LEFT JOIN user_chapter_progress ucp ON ucp.chapter_id = c.id AND ucp.user_id = ?
		WHERE c.series_id = ? ORDER BY c.sort_order ASC`, userID, seriesID)
	if err != nil {
		return nil, err
	}
	defer rows.Close()
	var list []Chapter
	for rows.Next() {
		var c Chapter
		var comp int
		if err := rows.Scan(
			&c.ID, &c.SeriesID, &c.Title, &c.FilePath, &c.InternalPrefix, &c.Format,
			&c.FileSize, &c.FileMtime, &c.PageCount, &c.CoverHash,
			&c.CurrentPage, &comp, &c.LastReadAt, &c.SortOrder,
		); err == nil {
			c.IsCompleted = comp != 0
			list = append(list, c)
		}
	}
	if list == nil {
		list = []Chapter{}
	}
	return list, nil
}

func (d *DB) ListAllChaptersForUser(userID string) ([]Chapter, error) {
	rows, err := d.Conn.Query(`
		SELECT c.id, c.series_id, c.title, c.file_path, COALESCE(c.internal_prefix,''), c.format,
		       c.file_size, c.file_mtime, c.page_count, COALESCE(c.cover_hash,''),
		       COALESCE(ucp.current_page,0), COALESCE(ucp.is_completed,0), COALESCE(ucp.last_read_at,0), c.sort_order
		FROM chapters c
		LEFT JOIN user_chapter_progress ucp ON ucp.chapter_id = c.id AND ucp.user_id = ?
		ORDER BY c.series_id, c.sort_order ASC`, userID)
	if err != nil {
		return nil, err
	}
	defer rows.Close()
	var list []Chapter
	for rows.Next() {
		var c Chapter
		var comp int
		if err := rows.Scan(
			&c.ID, &c.SeriesID, &c.Title, &c.FilePath, &c.InternalPrefix, &c.Format,
			&c.FileSize, &c.FileMtime, &c.PageCount, &c.CoverHash,
			&c.CurrentPage, &comp, &c.LastReadAt, &c.SortOrder,
		); err == nil {
			c.IsCompleted = comp != 0
			list = append(list, c)
		}
	}
	if list == nil {
		list = []Chapter{}
	}
	return list, nil
}

func (d *DB) GetChapterForUser(userID, id string) (*Chapter, error) {
	row := d.Conn.QueryRow(`
		SELECT c.id, c.series_id, c.title, c.file_path, COALESCE(c.internal_prefix,''), c.format,
		       c.file_size, c.file_mtime, c.page_count, COALESCE(c.cover_hash,''),
		       COALESCE(ucp.current_page,0), COALESCE(ucp.is_completed,0), COALESCE(ucp.last_read_at,0), c.sort_order
		FROM chapters c
		LEFT JOIN user_chapter_progress ucp ON ucp.chapter_id = c.id AND ucp.user_id = ?
		WHERE c.id = ?`, userID, id)
	var c Chapter
	var comp int
	err := row.Scan(
		&c.ID, &c.SeriesID, &c.Title, &c.FilePath, &c.InternalPrefix, &c.Format,
		&c.FileSize, &c.FileMtime, &c.PageCount, &c.CoverHash,
		&c.CurrentPage, &comp, &c.LastReadAt, &c.SortOrder,
	)
	if err != nil {
		return nil, err
	}
	c.IsCompleted = comp != 0
	return &c, nil
}

func (d *DB) SyncSeriesStateFromChaptersForUser(userID, seriesID string) error {
	chapters, err := d.ListChaptersBySeriesForUser(userID, seriesID)
	if err != nil || len(chapters) == 0 {
		return err
	}
	total := len(chapters)
	completed := 0
	started := 0
	var maxRead int64
	for _, c := range chapters {
		if c.IsCompleted {
			completed++
		}
		if c.CurrentPage > 0 || c.LastReadAt > 0 || c.IsCompleted {
			started++
		}
		if c.LastReadAt > maxRead {
			maxRead = c.LastReadAt
		}
	}

	var newState string
	if completed == total {
		newState = "completed"
	} else if started > 0 {
		newState = "reading"
	} else {
		return nil
	}

	now := time.Now().UnixMilli()
	if maxRead > now {
		now = maxRead
	}
	_, err = d.Conn.Exec(`
		INSERT INTO user_series_state (user_id, series_id, reading_state, updated_at)
		VALUES (?, ?, ?, ?)
		ON CONFLICT(user_id, series_id) DO UPDATE SET reading_state = excluded.reading_state, updated_at = excluded.updated_at`,
		userID, seriesID, newState, now)
	return err
}

func (d *DB) ResetUserDataForUser(userID string) error {
	stmts := []string{
		`DELETE FROM user_chapter_progress WHERE user_id = ?`,
		`DELETE FROM user_series_state WHERE user_id = ?`,
		`DELETE FROM reading_sessions WHERE user_id = ?`,
		`DELETE FROM user_achievements WHERE user_id = ?`,
		`DELETE FROM user_settings WHERE user_id = ?`,
	}
	for _, s := range stmts {
		if _, err := d.Conn.Exec(s, userID); err != nil {
			return err
		}
	}
	return nil
}
