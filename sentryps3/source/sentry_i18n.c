/* ============================================================================
 * sentry_i18n.c - Internacionalizacao 10 Idiomas (PT, EN, ES, IT, FR, DE, TR, RU, KO, JA)
 *                 UTF-8 nativo com cache dinamico de glifos FreeType/RSX
 * ============================================================================ */

#include "sentry_i18n.h"

static SentryLang g_cur_lang = LANG_PT;

static const char *g_lang_codes[LANG_COUNT] = {
    "pt", "en", "es", "it", "fr", "de", "tr", "ru", "ko", "ja"
};

static const char *g_lang_labels[LANG_COUNT] = {
    "Portugues (BR)",
    "English",
    "Espanol",
    "Italiano",
    "Francais",
    "Deutsch",
    "Türkçe",
    "Русский",
    "한국어",
    "日本語"
};

static const char *g_strings[STR_COUNT][LANG_COUNT] = {
    /* Abas */
    [STR_TAB_SHELF]      = { "Estante", "Library", "Biblioteca", "Libreria", "Bibliotheque", "Bibliothek", "Kitaplık", "Библиотека", "서재", "本棚" },
    [STR_TAB_HISTORY]    = { "Historico", "History", "Historial", "Cronologia", "Historique", "Verlauf", "Geçmiş", "История", "기록", "履歴" },
    [STR_TAB_CENTRAL]    = { "Central", "Stats", "Central", "Statist.", "Succes", "Statistik", "İstatistik", "Статист.", "통계", "統計" },
    [STR_TAB_EXPLORE]    = { "Explorar", "Explore", "Explorar", "Esplora", "Explorer", "Dateien", "Keşfet", "Обзор", "탐색", "探索" },
    [STR_TAB_SETTINGS]   = { "Ajustes", "Settings", "Ajustes", "Impostaz.", "Parametres", "Optionen", "Ayarlar", "Настройки", "설정", "設定" },

    /* Pilulas e Status */
    [STR_PILL_ALL]       = { "Todos", "All", "Todos", "Tutti", "Tous", "Alle", "Tümü", "Все", "전체", "すべて" },
    [STR_PILL_READING]   = { "Lendo", "Reading", "Leyendo", "In corso", "En cours", "Lese ich", "Okunuyor", "Читаю", "읽는 중", "読書中" },
    [STR_PILL_PLAN]      = { "Vou Ler", "Plan", "Pendiente", "Da leggere", "A lire", "Geplant", "Planlanan", "В планах", "읽을 예정", "読む予定" },
    [STR_PILL_DONE]      = { "Lidos", "Done", "Leidos", "Letti", "Lus", "Fertig", "Bitti", "Прочитано", "완독", "読了" },
    [STR_PILL_FAV]       = { "Fav", "Fav", "Fav", "Pref", "Fav", "Fav", "Fav", "Избр.", "즐겨", "お気" },
    [STR_SORT_NAME]      = { "Nome", "Name", "Nombre", "Nome", "Nom", "Name", "Ad", "Имя", "이름", "名前" },
    [STR_SORT_DATE]      = { "Data", "Date", "Fecha", "Data", "Date", "Datum", "Tarih", "Дата", "날짜", "日付" },
    [STR_STATUS_PLAN]    = { "Vou Ler", "Plan", "Pendiente", "Da leggere", "A lire", "Geplant", "Planlanan", "В планах", "읽을 예정", "読む予定" },
    [STR_STATUS_READING] = { "Lendo", "Reading", "Leyendo", "In corso", "En cours", "Lese ich", "Okunuyor", "Читаю", "읽는 중", "読書中" },
    [STR_STATUS_DONE]    = { "Lido", "Done", "Leido", "Letto", "Lu", "Fertig", "Bitti", "Прочитано", "완독", "読了" },

    /* Estante & Em Andamento */
    [STR_IN_PROGRESS]    = { "EM ANDAMENTO", "CONTINUE READING", "EN CURSO", "IN CORSO", "EN COURS", "WEITERLESEN", "DEVAM EDEN", "ПРОДОЛЖИТЬ", "이어 읽기", "続きを読む" },
    [STR_QUICK_RESUME]   = { "RETOMAR RAPIDO", "QUICK RESUME", "REANUDAR", "RIPRENDI", "REPRENDRE", "FORTSETZEN", "HIZLI DEVAM", "ПРОДОЛЖИТЬ", "빠른 이어보기", "クイック再開" },
    [STR_EMPTY_TITLE]    = {
        "Sua estante esta pronta para receber obras",
        "Your library is ready for comics and manga",
        "Tu biblioteca esta lista para tus obras",
        "La tua libreria e pronta per i fumetti",
        "Votre bibliotheque est prete",
        "Deine Bibliothek ist bereit",
        "Kitaplığınız çizgi roman ve manga için hazır",
        "Ваша библиотека готова к комиксам и манге",
        "서재가 만화와 코믹스를 받을 준비가 되었습니다",
        "本棚の準備ができました"
    },
    [STR_EMPTY_SUB1]     = {
        "Envie seus .cbz/.zip para /dev_hdd0/MANGAS ou conecte um USB",
        "Copy .cbz/.zip files to /dev_hdd0/MANGAS or connect USB",
        "Envia tus .cbz/.zip a /dev_hdd0/MANGAS o conecta un USB",
        "Copia i .cbz/.zip in /dev_hdd0/MANGAS o collega una USB",
        "Copiez vos .cbz/.zip dans /dev_hdd0/MANGAS ou via USB",
        "Kopiere .cbz/.zip nach /dev_hdd0/MANGAS oder per USB",
        ".cbz/.zip dosyalarını /dev_hdd0/MANGAS dizinine kopyalayın veya USB bağlayın",
        "Скопируйте .cbz/.zip в /dev_hdd0/MANGAS или подключите USB",
        ".cbz/.zip 파일을 /dev_hdd0/MANGAS에 넣거나 USB를 연결하세요",
        ".cbz/.zipファイルを /dev_hdd0/MANGAS にコピーするかUSBを接続してください"
    },
    [STR_EMPTY_SUB2]     = {
        "Ou pressione R1 ate Explorar / Ajustes para conectar SENTRYweb ou SMB",
        "Or press R1 to Explore / Settings to connect SENTRYweb or SMB",
        "O pulsa R1 hasta Explorar / Ajustes para conectar SENTRYweb o SMB",
        "Oppure premi R1 su Esplora / Impostaz. per SENTRYweb o SMB",
        "Ou appuyez sur R1 vers Explorer / Parametres (SENTRYweb / SMB)",
        "Oder druecke R1 zu Dateien / Optionen (SENTRYweb / SMB)",
        "Veya SENTRYweb ya da SMB bağlamak için R1 ile Keşfet / Ayarlar'a geçin",
        "Или нажмите R1 до Обзор / Настройки для подключения SENTRYweb или SMB",
        "또는 R1을 눌러 탐색 / 설정에서 SENTRYweb이나 SMB를 연결하세요",
        "またはR1で探索・設定へ移動し、SENTRYwebやSMBに接続してください"
    },

    /* Detalhes & Sinopse */
    [STR_SYNOPSIS]       = { "SINOPSE", "SYNOPSIS", "SINOPSIS", "SINOSSI", "SYNOPSIS", "INHALTSANGABE", "ÖZET", "ОПИСАНИЕ", "줄거리", "あらすじ" },
    [STR_READ_FULL]      = { "Tri: Ler toda", "Tri: Read all", "Tri: Leer todo", "Tri: Leggi", "Tri: Lire tout", "Tri: Alles", "Üçgen: Tümünü oku", "Треуг.: Читать все", "세모: 전체 보기", "△: 全文を読む" },
    [STR_TRANSLATING]    = { "Traduzindo...", "Translating...", "Traduciendo...", "Traducendo...", "Traduction...", "Uebersetze...", "Çevriliyor...", "Перевод...", "번역 중...", "翻訳中..." },
    [STR_NO_SYNOPSIS]    = {
        "Sinopse nao disponivel para esta obra.",
        "No synopsis available for this title.",
        "Sinopsis no disponible para esta obra.",
        "Sinossi non disponibile per questa opera.",
        "Synopsis indisponible pour cette oeuvre.",
        "Keine Inhaltsangabe verfuegbar.",
        "Bu eser için özet mevcut değil.",
        "Описание для этого произведения недоступно.",
        "이 작품의 줄거리가 없습니다.",
        "この作品のあらすじはありません。"
    },
    [STR_CHAPTERS_AVAIL] = {
        "CAPITULOS DISPONIVEIS", "AVAILABLE CHAPTERS", "CAPITULOS DISPONIBLES",
        "CAPITOLI DISPONIBILI",  "CHAPITRES DISPONIBLES", "VERFUEGBARE KAPITEL",
        "MEVCUT BÖLÜMLER",       "ДОСТУПНЫЕ ГЛАВЫ",      "이용 가능한 화", "利用可能な話"
    },
    [STR_READ_CAP]       = { "Ler CAP", "Read CH", "Leer CAP", "Leggi CAP", "Lire CH", "Lese KAP", "Bölüm Oku", "Читать гл.", "화 읽기", "話を読む" },
    [STR_DONE_BADGE]     = { "LIDO", "READ", "LEIDO", "LETTO", "LU", "GELESEN", "OKUNDU", "ПРОЧТ.", "완독", "既読" },
    [STR_FAVORITE]       = { "Favorito", "Favorite", "Favorito", "Preferito", "Favori", "Favorit", "Favori", "Избранное", "즐겨찾기", "お気に入り" },
    [STR_CONFIRM]        = { "Confirmar", "Confirm", "Confirmar", "Conferma", "Confirmer", "Bestaetigen", "Onayla", "Подтвердить", "확인", "決定" },
    [STR_CLOSE]          = { "Fechar", "Close", "Cerrar", "Chiudi", "Fermer", "Schliessen", "Kapat", "Закрыть", "닫기", "閉じる" },
    [STR_BACK]           = { "Voltar", "Back", "Volver", "Indietro", "Retour", "Zurueck", "Geri", "Назад", "뒤로", "戻る" },
    [STR_OPEN]           = { "Abrir", "Open", "Abrir", "Apri", "Ouvrir", "Oeffnen", "Aç", "Открыть", "열기", "開く" },
    [STR_SERIES_MENU]    = { "Menu Obra", "Series Menu", "Menu Obra", "Menu Opera", "Menu Oeuvre", "Werk-Menue", "Eser Menüsü", "Меню", "작품 메뉴", "作品メニュー" },
    [STR_FORMAT]         = { "Formato", "Format", "Formato", "Formato", "Format", "Format", "Biçim", "Формат", "형식", "形式" },
    [STR_PILLS]          = { "Pilulas", "Filters", "Filtros", "Filtri", "Filtres", "Filter", "Filtreler", "Фильтры", "필터", "フィルター" },
    [STR_SORT]           = { "Ordenar", "Sort", "Ordenar", "Ordina", "Trier", "Sortieren", "Sırala", "Сортир.", "정렬", "並び替え" },
    [STR_RESUME]         = { "Retomar", "Resume", "Reanudar", "Riprendi", "Reprendre", "Fortsetzen", "Devam Et", "Продолжить", "이어보기", "再開" },

    /* Modos de Leitura */
    [STR_MODE_WESTERN]   = { "Ocidental", "Western", "Occidental", "Occidentale", "Occidental", "Westlich", "Batı", "Западный", "좌→우", "左開き" },
    [STR_MODE_MANGA]     = { "Manga", "Manga", "Manga", "Manga", "Manga", "Manga", "Manga", "Манга", "망가(우→좌)", "マンガ(右開き)" },
    [STR_MODE_DOUBLE]    = { "Dupla", "Double", "Doble", "Doppia", "Double", "Doppelseite", "Çift", "Двойная", "양면", "見開き" },
    [STR_MODE_WEBTOON]   = { "Webtoon", "Webtoon", "Webtoon", "Webtoon", "Webtoon", "Webtoon", "Webtoon", "Вебтун", "웹툰", "Webtoon" },

    /* Historico & Central */
    [STR_HIST_HEADER]    = {
        "Historico Cronologico Puro", "Reading History", "Historial de Lectura",
        "Cronologia di Lettura",      "Historique de Lecture", "Leseverlauf",
        "Okuma Geçmişi",              "История чтения",        "읽기 기록", "読書履歴"
    },
    [STR_HIST_EMPTY]     = {
        "Nenhuma leitura registrada ainda. Abra uma obra na Estante!",
        "No reading history yet. Open a title from your Library!",
        "Sin lecturas registradas aun. Abre una obra en la Biblioteca!",
        "Nessuna lettura registrata. Apri un fumetto dalla Libreria!",
        "Aucune lecture enregistree. Ouvrez une oeuvre!",
        "Noch kein Verlauf. Oeffne ein Werk in der Bibliothek!",
        "Henüz okuma geçmişi yok. Kitaplıktan bir eser açın!",
        "История чтения пуста. Откройте произведение в библиотеке!",
        "아직 읽기 기록이 없습니다. 서재에서 작품을 열어보세요!",
        "読書履歴はまだありません。本棚から作品を開いてください！"
    },
    [STR_CONQUESTS]      = { "Conquistas", "Achievements", "Logros", "Trofei", "Succes", "Erfolge", "Başarımlar", "Достижения", "업적", "実績" },

    /* Ajustes */
    [STR_SET_HEADER]     = {
        "Ajustes & Preferencias", "Settings & Preferences",
        "Ajustes y Preferencias", "Impostazioni e Preferenze",
        "Parametres et Preferences", "Einstellungen",
        "Ayarlar ve Tercihler", "Настройки и параметры", "설정 및 환경설정", "設定と環境設定"
    },
    [STR_SET_LANG]       = {
        "Idioma / Language (Interface e Sinopse)", "Language (UI & Synopsis)",
        "Idioma (Interfaz y Sinopsis)",            "Lingua (Interfaccia e Sinossi)",
        "Langue (Interface et Synopsis)",          "Sprache (UI & Inhaltsangabe)",
        "Dil (Arayüz ve Özet)",                    "Язык (Интерфейс и описание)",
        "언어 (UI 및 줄거리)",                      "言語 (UIとあらすじ)"
    },
    [STR_SET_MUSIC]      = {
        "Musica de Fundo MP3", "Background Music MP3", "Musica de Fondo MP3",
        "Musica di Sottofondo MP3", "Musique de Fond MP3", "Hintergrundmusik MP3",
        "Arka Plan Müziği MP3", "Фоновая музыка MP3", "배경 음악 MP3", "BGM MP3"
    },
    [STR_SET_NTFS]       = {
        "USB NTFS / exFAT (HDs Externos)", "USB NTFS / exFAT (External Drives)",
        "USB NTFS / exFAT (Discos Externos)", "USB NTFS / exFAT (Dischi Esterni)",
        "USB NTFS / exFAT (Disques Externes)", "USB NTFS / exFAT (Externe Festplatten)",
        "USB NTFS / exFAT (Harici Diskler)", "USB NTFS / exFAT (Внешние диски)",
        "USB NTFS / exFAT (외장 드라이브)", "USB NTFS / exFAT (外付けドライブ)"
    },
    [STR_SET_HAPTIC]     = {
        "Resposta Tatil DualShock 3 (Vibracao)", "DualShock 3 Haptic Vibration",
        "Vibracion DualShock 3", "Vibrazione DualShock 3",
        "Vibration DualShock 3", "DualShock 3 Vibration",
        "DualShock 3 Titreşim", "Вибрация DualShock 3",
        "DualShock 3 진동", "DualShock 3 振動"
    },
    [STR_SET_POPUP]      = {
        "Pop-up de Conquistas (Estilo Steam)", "Achievement Pop-up (Steam Style)",
        "Avisos de Logros (Estilo Steam)", "Pop-up Trofei (Stile Steam)",
        "Notifications de Succes (Style Steam)", "Erfolgs-Benachrichtigungen",
        "Başarım Bildirimi (Steam Tarzı)", "Всплывающие достижения",
        "업적 알림 (Steam 스타일)", "実績ポップアップ (Steam風)"
    },
    [STR_SET_CROP]       = {
        "Recorte Automatico de Margens (Auto-Crop)", "Automatic Margin Crop (Auto-Crop)",
        "Recorte Automatico de Margenes", "Ritaglio Automatico Margini",
        "Recadrage Automatique des Marges", "Automatischer Randzuschnitt",
        "Otomatik Kenar Kırpma (Auto-Crop)", "Автообрезка полей",
        "자동 여백 자르기 (Auto-Crop)", "自動余白トリミング"
    },
    [STR_SET_MODE]       = {
        "Modo de Leitura Padrao (novas obras)", "Default Reading Mode (new series)",
        "Modo de Lectura Predeterminado", "Modalita Lettura Predefinita",
        "Mode de Lecture Par Defaut", "Standard-Lesemodus",
        "Varsayılan Okuma Modu", "Режим чтения по умолчанию",
        "기본 읽기 모드 (새 작품)", "デフォルトの読書モード"
    },
    [STR_SET_SENTRYWEB]  = {
        "Servidor SENTRYweb (Biblioteca Online)", "SENTRYweb Server (Online Library)",
        "Servidor SENTRYweb (Biblioteca Online)", "Server SENTRYweb (Libreria Online)",
        "Serveur SENTRYweb (Bibliotheque)", "SENTRYweb Server (Online-Bibliothek)",
        "SENTRYweb Sunucusu (Çevrimiçi)", "Сервер SENTRYweb (Онлайн)",
        "SENTRYweb 서버 (온라인 서재)", "SENTRYwebサーバー (オンライン)"
    },
    [STR_SET_SMB]        = {
        "Servidor SMB / NAS (Pasta na Rede)", "SMB / NAS Server (Network Share)",
        "Servidor SMB / NAS (Carpeta en Red)", "Server SMB / NAS (Cartella di Rete)",
        "Serveur SMB / NAS (Partage Reseau)", "SMB / NAS Server (Netzwerkordner)",
        "SMB / NAS Sunucusu (Ağ Paylaşımı)", "Сервер SMB / NAS (Сеть)",
        "SMB / NAS 서버 (네트워크 공유)", "SMB / NASサーバー (共有)"
    },
    [STR_SET_RESCAN]     = {
        "Re-escanear Biblioteca (Local + Rede)", "Rescan Library (Local + Network)",
        "Re-escanear Biblioteca (Local + Red)", "Riscansiona Libreria (Locale + Rete)",
        "Rescanner la Bibliotheque (Local + Reseau)", "Bibliothek neu scannen (Lokal + Netz)",
        "Kitaplığı Yeniden Tara (Yerel + Ağ)", "Пересканировать библиотеку",
        "서재 다시 스캔 (로컬 + 네트워크)", "ライブラリを再スキャン"
    },
    [STR_SET_CLEARCACHE] = {
        "Limpar Cache de Capas (HD + VRAM)", "Clear Cover Cache (HDD + VRAM)",
        "Limpiar Cache de Portadas (HD + VRAM)", "Svuota Cache Copertine (HD + VRAM)",
        "Vider le Cache des Couvertures", "Cover-Cache leeren (HDD + VRAM)",
        "Kapak Önbelleğini Temizle (HDD + VRAM)", "Очистить кэш обложек",
        "표지 캐시 지우기 (HDD + VRAM)", "表紙キャッシュをクリア"
    },

    /* Barra do Leitor & Modal MP3 */
    [STR_RD_TOC_TITLE]    = { "SUMARIO DE CAPITULOS", "CHAPTER LIST", "LISTA DE CAPITULOS", "INDICE CAPITOLI", "LISTE DES CHAPITRES", "KAPITELLISTE", "BÖLÜM LİSTESİ", "СПИСОК ГЛАВ", "화 목록", "チャプター一覧" },
    [STR_RD_MODE_PREFIX]  = { "Modo", "Mode", "Modo", "Modo", "Mode", "Modus", "Mod", "Режим", "모드", "モード" },
    [STR_RD_FIT_WIDTH]    = { "Fit: Largura", "Fit: Width", "Ajuste: Ancho", "Adatta: Largh.", "Ajuster: Larg.", "Breite", "Sığdır: Genişlik", "По ширине", "너비 맞춤", "幅に合わせる" },
    [STR_RD_FIT_HEIGHT]   = { "Fit: Altura", "Fit: Height", "Ajuste: Alto", "Adatta: Alt.", "Ajuster: Haut.", "Hoehe", "Sığdır: Yükseklik", "По высоте", "높이 맞춤", "高さに合わせる" },
    [STR_RD_CH_DONE]      = { "Cap Lido", "Ch. Read", "Cap Leido", "Cap Letto", "Ch. Lu", "Gelesen", "Bölüm Okundu", "Прочитана", "완독", "既読" },
    [STR_RD_MARK_DONE]    = { "Marcar Lido", "Mark Read", "Marcar Leido", "Segna Letto", "Marquer Lu", "Als Gelesen", "Okundu İşaretle", "Отметить", "읽음 표시", "既読にする" },
    [STR_RD_TOC_OPEN]     = { "Sumario", "Chapters", "Capitulos", "Capitoli", "Chapitres", "Kapitel", "Bölümler", "Главы", "목차", "目次" },
    [STR_RD_TOC_CLOSE]    = { "Fechar Sum.", "Close List", "Cerrar Lista", "Chiudi Ind.", "Fermer Liste", "Schliessen", "Listeyi Kapat", "Закрыть", "목록 닫기", "閉じる" },
    [STR_RD_MUSIC]        = { "Musica", "Music", "Musica", "Musica", "Musique", "Musik", "Müzik", "Музыка", "음악", "音楽" },
    [STR_RD_MUSIC_ON]     = { "Musica: ON", "Music: ON", "Musica: ON", "Musica: ON", "Musique: ON", "Musik: AN", "Müzik: AÇIK", "Музыка: ВКЛ", "음악: ON", "音楽: ON" },
    [STR_RD_MUSIC_TITLE]  = { "Musica de Fundo MP3", "Background Music MP3", "Musica de Fondo MP3", "Musica di Sottofondo MP3", "Musique de Fond MP3", "Hintergrundmusik MP3", "Arka Plan Müziği MP3", "Фоновая музыка MP3", "배경 음악 MP3", "BGM MP3" },
    [STR_RD_MUSIC_EMPTY1] = {
        "Nenhum arquivo .mp3 encontrado.", "No .mp3 files found.", "No se encontraron archivos .mp3.",
        "Nessun file .mp3 trovato.", "Aucun fichier .mp3 trouve.", "Keine .mp3-Dateien gefunden.",
        ".mp3 dosyası bulunamadı.", "Файлы .mp3 не найдены.", ".mp3 파일을 찾을 수 없습니다.", ".mp3ファイルが見つかりません。"
    },
    [STR_RD_MUSIC_EMPTY2] = {
        "Copie .mp3 para /dev_hdd0/MUSIC ou escolha uma pasta em Explorar (START).",
        "Copy .mp3 to /dev_hdd0/MUSIC or pick a folder in Explore (START).",
        "Copia .mp3 a /dev_hdd0/MUSIC o elige una carpeta en Explorar (START).",
        "Copia .mp3 in /dev_hdd0/MUSIC o scegli una cartella in Esplora (START).",
        "Copiez .mp3 dans /dev_hdd0/MUSIC ou choisissez un dossier dans Explorer (START).",
        "Kopiere .mp3 nach /dev_hdd0/MUSIC oder waehle einen Ordner in Dateien (START).",
        ".mp3 dosyalarını /dev_hdd0/MUSIC dizinine kopyalayın veya Keşfet'ten seçin (START).",
        "Скопируйте .mp3 в /dev_hdd0/MUSIC или выберите папку в Обзоре (START).",
        "/dev_hdd0/MUSIC에 .mp3를 복사하거나 탐색에서 폴더를 선택하세요 (START).",
        ".mp3を /dev_hdd0/MUSIC にコピーするか、探索でフォルダを選択 (START)。"
    },
    [STR_RD_PLAYING]      = { "TOCANDO", "PLAYING", "SONANDO", "IN RIPROD.", "EN COURS", "LAEUFT", "ÇALIYOR", "ИГРАЕТ", "재생 중", "再生中" },
    [STR_RD_MUSIC_LEGEND] = {
        "X: Tocar faixa   ·   Quad: Ligar/Desligar   ·   Esq/Dir: Vol   ·   O: Fechar",
        "X: Play track   ·   Square: On/Off   ·   Left/Right: Vol   ·   O: Close",
        "X: Reproducir   ·   Cuad: On/Off   ·   Izq/Der: Vol   ·   O: Cerrar",
        "X: Riproduci   ·   Quad: On/Off   ·   Sin/Des: Vol   ·   O: Chiudi",
        "X: Lire piste   ·   Carre: On/Off   ·   G/D: Vol   ·   O: Fermer",
        "X: Abspielen   ·   Viereck: An/Aus   ·   L/R: Vol   ·   O: Schliessen",
        "X: Çal   ·   Kare: Aç/Kapat   ·   Sol/Sağ: Ses   ·   O: Kapat",
        "X: Играть   ·   Квадр.: Вкл/Выкл   ·   Влево/Вправо: Громк.   ·   O: Закр.",
        "X: 재생   ·   네모: 켜기/끄기   ·   좌/우: 음량   ·   O: 닫기",
        "X: 再生   ·   □: オン/オフ   ·   左右: 音量   ·   O: 閉じる"
    },
    [STR_RD_PAGE_STEP]    = { "L1/R1 Pag", "L1/R1 Page", "L1/R1 Pag", "L1/R1 Pag", "L1/R1 Page", "L1/R1 Seite", "L1/R1 Sayfa", "L1/R1 Стр.", "L1/R1 페이지", "L1/R1 ページ" },

    /* Rodapes & Popup de Conquista */
    [STR_ACH_UNLOCKED]    = { "CONQUISTA DESBLOQUEADA", "ACHIEVEMENT UNLOCKED", "LOGRO DESBLOQUEADO", "TROFEO SBLOCCATO", "SUCCES DEBLOQUE", "ERFOLG FREIGESCHALTET", "BAŞARIM AÇILDI", "ДОСТИЖЕНИЕ ОТКРЫТО", "업적 달성", "実績解除" },
    [STR_FT_OPEN_CONFIRM] = { "Abrir / Confirmar", "Open / Confirm", "Abrir / Confirmar", "Apri / Conferma", "Ouvrir / Confirmer", "Oeffnen / OK", "Aç / Onayla", "Открыть / ОК", "열기 / 확인", "開く / 決定" },
    [STR_FT_FULL_SYN]     = { "Sinopse Completa", "Full Synopsis", "Sinopsis Completa", "Sinossi Completa", "Synopsis Complet", "Volle Inhaltsang.", "Tam Özet", "Полное описание", "전체 줄거리", "あらすじ全文" },
    [STR_FT_ACT_CHAPS]    = { "Acoes / Capitulos", "Actions / Ch.", "Acciones / Cap.", "Azioni / Cap.", "Actions / Chap.", "Aktionen / Kap.", "İşlemler / Böl.", "Действия / Гл.", "작업 / 화", "操作 / 話" },
    [STR_FT_RESUME_CH]    = { "Retomar Capitulo", "Resume Chapter", "Reanudar Capitulo", "Riprendi Cap.", "Reprendre Chap.", "Kapitel fortsetzen", "Bölüme Devam Et", "Продолжить гл.", "화 이어보기", "話を再開" },
    [STR_FT_SWITCH_TAB]   = { "Trocar Aba", "Switch Tab", "Cambiar Pestana", "Cambia Scheda", "Changer Onglet", "Tab wechseln", "Sekme Değiştir", "Сменить вкладку", "탭 전환", "タブ切替" },
    [STR_FT_INSPECT_ACH]  = { "Inspecionar Conquistas", "Inspect Achievements", "Ver Logros", "Vedi Trofei", "Voir les Succes", "Erfolge ansehen", "Başarımları Gör", "Смотреть достиж.", "업적 보기", "実績を見る" },
    [STR_FT_ADD_SHELF]    = { "Add Estante", "Add Library", "Anadir Bibl.", "Agg. Libreria", "Ajout. Bibl.", "Zur Bibliothek", "Kitaplığa Ekle", "В библиотеку", "서재 추가", "本棚に追加" },
    [STR_FT_MP3_FOLDER]   = { "Pasta MP3", "MP3 Folder", "Carpeta MP3", "Cartella MP3", "Dossier MP3", "MP3-Ordner", "MP3 Klasörü", "Папка MP3", "MP3 폴더", "MP3フォルダ" },
    [STR_FT_CONFIG_RUN]   = { "Configurar / Executar", "Configure / Run", "Configurar / Usar", "Configura / Esegui", "Configurer / Lancer", "Einstellen / Start", "Ayarla / Çalıştır", "Настроить / Запуск", "설정 / 실행", "設定 / 実行" },
    [STR_FT_TOGGLE_NET]   = { "Ligar/Desligar", "Toggle On/Off", "Activar/Desact.", "Attiva/Disatt.", "Activer/Desact.", "Ein/Ausschalten", "Aç / Kapat", "Вкл / Выкл", "켜기/끄기", "オン/オフ" },

    /* Perfis de Leitor */
    [STR_PROF_CURIOUS]    = { "Leitor Curioso", "Curious Reader", "Lector Curioso", "Lettore Curioso", "Lecteur Curieux", "Neugieriger Leser", "Meraklı Okuyucu", "Любопытный", "호기심 많은 독자", "好奇心旺盛な読者" },
    [STR_PROF_UNSTOPPABLE]= { "Leitor Implacavel", "Unstoppable Reader", "Lector Implacable", "Lettore Inarrestabile", "Lecteur Implacable", "Unaufhaltsamer Leser", "Durdurulamaz", "Неудержимый", "멈추지 않는 독자", "止まらない読者" },
    [STR_PROF_FOCUSED]    = { "Leitor Focado", "Focused Reader", "Lector Enfocado", "Lettore Concentrato", "Lecteur Concentre", "Fokussierter Leser", "Odaklı Okuyucu", "Сосредоточенный", "집중하는 독자", "集中した読者" },
    [STR_PROF_DEVOURER]   = { "Devorador de Paginas", "Page Devourer", "Devorador Paginas", "Divoratore Pagine", "Devoreur de Pages", "Seitenfresser", "Sayfa Kurdu", "Пожиратель", "페이지 포식자", "ページ食い" },
    [STR_PROF_MASTER]     = { "Mestre dos Capitulos", "Chapter Master", "Maestro Capitulos", "Maestro Capitoli", "Maitre Chapitres", "Kapitelmeister", "Bölüm Ustası", "Мастер глав", "화의 달인", "チャプターマスター" },
    [STR_PROF_NIGHT_OWL]  = { "Coruja Noturna", "Night Owl", "Buho Nocturno", "Gufo Notturno", "Chouette Nocturne", "Nachteule", "Gece Kuşu", "Полуночник", "올빼미 독자", "夜更かし読者" },
    [STR_PROF_AFTERNOON]  = { "Leitor Vespertino", "Afternoon Reader", "Lector Vespertino", "Lettore Pomeridiano", "Lecteur d'Apres-midi", "Nachmittagsleser", "Öğleden Sonra", "Дневной читатель", "오후의 독자", "午後の読者" },
    [STR_PROF_EARLY_BIRD] = { "Madrugador", "Early Bird", "Madrugador", "Mattiniero", "Leve-tot", "Fruehaufsteher", "Erkenci Kuş", "Ранняя пташка", "아침형 독자", "早起き読者" },

    /* Ocultar Obras Manualmente */
    [STR_SET_SHOW_HIDDEN]     = { "Exibir Obras Ocultas", "Show Hidden Works", "Mostrar Ocultas", "Mostra Nascoste", "Afficher Masquees", "Versteckte zeigen", "Gizli Eserleri Göster", "Показать скрытые", "숨긴 작품 표시", "非表示作品を表示" },
    [STR_SET_SHOW_HIDDEN_TIP] = {
        "Exibe na estante obras ocultadas manualmente (OFF por padrao).",
        "Shows manually hidden works on the shelf (OFF by default).",
        "Muestra en la estanteria las obras ocultadas manualmente (OFF por defecto).",
        "Mostra nella libreria le opere nascoste manualmente (OFF di default).",
        "Affiche les oeuvres masquees manuellement (OFF par defaut).",
        "Zeigt manuell versteckte Werke im Regal (Standard: AUS).",
        "Gizlenen eserleri kitaplıkta gösterir (varsayılan: KAPALI).",
        "Показывает скрытые вручную произведения (по ум.: ВЫКЛ).",
        "수동으로 숨긴 작품을 서재에 표시합니다 (기본값: OFF).",
        "手動で非表示にした作品を本棚に表示します (初期値: OFF)。"
    },
    [STR_BTN_HIDE]        = { "Ocultar", "Hide", "Ocultar", "Nascondi", "Masquer", "Verstecken", "Gizle", "Скрыть", "숨기기", "非表示" },
    [STR_BTN_UNHIDE]      = { "Exibir", "Show", "Mostrar", "Mostra", "Afficher", "Anzeigen", "Göster", "Показать", "표시", "表示" },
    [STR_TOAST_HIDDEN]    = { "Obra ocultada", "Work hidden", "Obra ocultada", "Opera nascosta", "Oeuvre masquee", "Werk versteckt", "Eser gizlendi", "Произведение скрыто", "작품을 숨겼습니다", "作品を非表示にしました" },
    [STR_TOAST_UNHIDDEN]  = { "Obra exibida novamente", "Work visible again", "Obra visible de nuevo", "Opera di nuovo visibile", "Oeuvre a nouveau visible", "Werk wieder sichtbar", "Eser tekrar görünür", "Произведение показано", "작품이 다시 표시됩니다", "作品を再表示しました" },
    [STR_BADGE_HIDDEN]    = { "OCULTA", "HIDDEN", "OCULTA", "NASCOSTA", "MASQUEE", "VERSTECKT", "GİZLİ", "СКРЫТО", "숨김", "非表示" },

    /* Avanco Automatico de Capitulo */
    [STR_SET_AUTO_ADV]     = { "Avanco Automatico de Capitulo", "Auto-Advance Chapter", "Avance Automatico Capitulo", "Avanzamento Auto Capitolo", "Chapitre Suivant Auto", "Auto-Kapitelwechsel", "Otomatik Bölüm Geçişi", "Автопереход главы", "다음 화 자동 이동", "自動チャプター送り" },
    [STR_SET_AUTO_ADV_TIP] = {
        "Na ultima pagina, avanca automaticamente para o proximo capitulo (ON por padrao).",
        "On the last page, automatically advances to the next chapter (ON by default).",
        "En la ultima pagina, avanza automaticamente al siguiente capitulo (ON por defecto).",
        "All'ultima pagina, passa automaticamente al capitolo successivo (ON di default).",
        "A la derniere page, passe automatiquement au chapitre suivant (ON par defaut).",
        "Wechselt auf der letzten Seite automatisch zum naechsten Kapitel (Standard: AN).",
        "Son sayfada otomatik olarak sonraki bölüme geçer (varsayılan: AÇIK).",
        "На последней странице автоматически открывает следующую главу (ВКЛ).",
        "마지막 페이지에서 자동으로 다음 화로 이동합니다 (기본값: ON).",
        "最終ページで自動的に次の話へ進みます (初期値: ON)。"
    },
    [STR_TOAST_NEXT_CHAP]  = { "Proximo capitulo", "Next chapter", "Siguiente capitulo", "Capitolo successivo", "Chapitre suivant", "Naechstes Kapitel", "Sonraki bölüm", "Следующая глава", "다음 화", "次の話" },

    /* Central, Progresso de Conquistas, Secoes e Saida */
    [STR_ACH_UNLOCKED_BADGE] = { "Desbloqueada", "Unlocked", "Desbloqueado", "Sbloccato", "Debloque", "Freigeschaltet", "Açıldı", "Открыто", "달성됨", "解除済み" },
    [STR_KPI_SERIES]         = { "Obras", "Series", "Obras", "Opere", "Oeuvres", "Werke", "Eser", "Произв.", "작품", "作品" },
    [STR_KPI_PAGES]          = { "Paginas", "Pages", "Paginas", "Pagine", "Pages", "Seiten", "Sayfa", "Стр.", "페이지", "ページ" },
    [STR_KPI_CHAPS]          = { "Capitulos", "Chapters", "Capitulos", "Capitoli", "Chapitres", "Kapitel", "Bölüm", "Главы", "화", "話" },
    [STR_KPI_TIME]           = { "Tempo", "Time", "Tiempo", "Tempo", "Temps", "Zeit", "Süre", "Время", "시간", "時間" },
    [STR_KPI_STREAK]         = { "Sequencia", "Streak", "Racha", "Serie", "Serie", "Serie", "Seri", "Серия", "연속", "連続" },
    [STR_KPI_DAYS]           = { "dias", "days", "dias", "giorni", "jours", "Tage", "gün", "дн.", "일", "日" },
    [STR_ACH_P_STREAK]       = { "dias seguidos", "day streak", "dias seguidos", "giorni di fila", "jours de suite", "Tage in Folge", "gün üst üste", "дней подряд", "일 연속", "日連続" },
    [STR_ACH_P_PAGES]        = { "paginas", "pages", "paginas", "pagine", "pages", "Seiten", "sayfa", "страниц", "페이지", "ページ" },
    [STR_ACH_P_NIGHT]        = { "sessoes noturnas", "night sessions", "sesiones nocturnas", "sessioni notturne", "sessions nocturnes", "Nacht-Sessions", "gece okuması", "ночных сессий", "야간 읽기", "夜間読書" },
    [STR_ACH_P_MORN]         = { "sessoes matinais", "morning sessions", "sesiones matinales", "sessioni mattutine", "sessions matinales", "Morgen-Sessions", "sabah okuması", "утренних сессий", "아침 읽기", "早朝読書" },
    [STR_ACH_P_CHAPS]        = { "capitulos", "chapters", "capitulos", "capitoli", "chapitres", "Kapitel", "bölüm", "глав", "화", "話" },
    [STR_ACH_P_SERIES]       = { "obras catalogadas", "series in library", "obras en biblioteca", "opere in libreria", "oeuvres ajoutees", "Werke im Regal", "kayıtlı eser", "произв. в библ.", "등록된 작품", "登録作品" },
    [STR_ACH_P_INIT]         = { "Iniciando...", "Starting...", "Iniciando...", "Inizio...", "Demarrage...", "Startet...", "Başlıyor...", "Начало...", "시작 중...", "開始中..." },
    [STR_ACH_P_DONE1]        = { "obra finalizada", "completed series", "obra completada", "opera completata", "oeuvre terminee", "abgeschl. Werk", "tamamlanan eser", "завершено", "완독 작품", "読了作品" },
    [STR_ACH_P_FMTS]         = { "formatos lidos", "formats read", "formatos leidos", "formati letti", "formats lus", "gelesene Formate", "farklı biçim", "форматов", "읽은 형식", "形式" },
    [STR_ACH_P_MINS]         = { "min acumulados", "min read", "min acumulados", "min accumulati", "min cumules", "Min. gelesen", "dakika okuma", "мин. чтения", "분 누적", "分累計" },
    [STR_ACH_P_HRS]          = { "horas acumuladas", "hours read", "horas acumuladas", "ore accumulate", "heures cumulees", "Std. gelesen", "saat okuma", "ч. чтения", "시간 누적", "時間累計" },
    [STR_ACH_P_FAVS]         = { "obras favoritas", "favorite series", "obras favoritas", "opere preferite", "oeuvres favorites", "Favoriten", "favori eser", "в избранном", "즐겨찾기", "お気に入り" },
    [STR_SET_SEC_READ]       = { "Leitura & Feedback", "Reading & Feedback", "Lectura y Feedback", "Lettura e Feedback", "Lecture et Retours", "Lesen & Feedback", "Okuma ve Geri Bildirim", "Чтение и отклик", "읽기 및 피드백", "読書とフィードバック" },
    [STR_SET_SEC_NET]        = { "Biblioteca & Rede", "Library & Network", "Biblioteca y Red", "Libreria e Rete", "Bibliotheque & Reseau", "Bibliothek & Netz", "Kitaplık ve Ağ", "Библиотека и сеть", "서재 및 네트워크", "本棚とネットワーク" },
    [STR_SET_SEC_SYS]        = { "Armazenamento / Sistema", "Storage / System", "Almacenamiento / Sist.", "Archiviazione / Sist.", "Stockage / Systeme", "Speicher / System", "Depolama / Sistem", "Хранилище / Сист.", "저장소 / 시스템", "ストレージ / システム" },
    [STR_SET_SW_PROFILE]     = { "Perfil SENTRYweb", "SENTRYweb Profile", "Perfil SENTRYweb", "Profilo SENTRYweb", "Profil SENTRYweb", "SENTRYweb-Profil", "SENTRYweb Profili", "Профиль SENTRYweb", "SENTRYweb 프로필", "SENTRYwebプロフィール" },
    [STR_SET_SW_PROFILE_TIP] = { "X: Trocar perfil de usuario SENTRYweb (suporta PIN)", "X: Switch SENTRYweb user profile (PIN supported)", "X: Cambiar perfil SENTRYweb (soporta PIN)", "X: Cambia profilo SENTRYweb (supporta PIN)", "X: Changer de profil SENTRYweb (PIN supporte)", "X: SENTRYweb-Profil wechseln (PIN-Unterstuetzung)", "X: SENTRYweb profilini değiştir (PIN destekli)", "X: Сменить профиль SENTRYweb (с PIN)", "X: SENTRYweb 프로필 변경 (PIN 지원)", "X: SENTRYwebプロフィール切替 (PIN対応)" },
    [STR_SET_EXIT]           = { "Sair do SENTRYps3", "Exit SENTRYps3", "Salir de SENTRYps3", "Esci da SENTRYps3", "Quitter SENTRYps3", "SENTRYps3 beenden", "SENTRYps3'ten Çık", "Выйти из SENTRYps3", "SENTRYps3 종료", "SENTRYps3を終了" },
    [STR_SET_EXIT_TIP]       = { "X: Abrir confirmacao para sair do SENTRYps3 para a XMB", "X: Confirm exiting SENTRYps3 to XMB", "X: Confirmar salida de SENTRYps3 al XMB", "X: Conferma uscita da SENTRYps3 alla XMB", "X: Confirmer la sortie vers le XMB", "X: Beenden zum XMB bestaetigen", "X: XMB'ye çıkış onayını aç", "X: Подтвердить выход в XMB", "X: XMB로 종료 확인 열기", "X: XMBへ終了の確認を開く" },
    [STR_EXIT_TITLE]         = { "Deseja sair do SENTRYps3?", "Exit SENTRYps3?", "Salir de SENTRYps3?", "Uscire da SENTRYps3?", "Quitter SENTRYps3 ?", "SENTRYps3 beenden?", "SENTRYps3'ten çıkılsın mı?", "Выйти из SENTRYps3?", "SENTRYps3를 종료하시겠습니까?", "SENTRYps3を終了しますか？" },
    [STR_EXIT_SUB]           = { "Seu progresso e configuracoes serao salvos antes de voltar a XMB.", "Your progress and settings will be saved before returning to XMB.", "Tu progreso y ajustes se guardaran antes de volver al XMB.", "Progressi e impostazioni saranno salvati prima di tornare alla XMB.", "Votre progression sera sauvegardee avant le retour au XMB.", "Fortschritt und Einstellungen werden vor dem XMB-Wechsel gespeichert.", "XMB'ye dönmeden önce ilerleme ve ayarlarınız kaydedilecek.", "Прогресс и настройки будут сохранены перед выходом в XMB.", "XMB로 돌아가기 전에 진행 상황과 설정이 저장됩니다.", "XMBに戻る前に進行状況と設定が保存されます。" },
    [STR_EXIT_CANCEL]        = { "Cancelar", "Cancel", "Cancelar", "Annulla", "Annuler", "Abbrechen", "İptal", "Отмена", "취소", "キャンセル" },
    [STR_EXIT_CONFIRM]       = { "Sair (XMB)", "Exit (XMB)", "Salir (XMB)", "Esci (XMB)", "Quitter (XMB)", "Beenden (XMB)", "Çık (XMB)", "Выйти (XMB)", "종료 (XMB)", "終了 (XMB)" },
    [STR_PROF_MODAL_TITLE]   = { "Selecionar Perfil SENTRYweb", "Select SENTRYweb Profile", "Seleccionar Perfil SENTRYweb", "Seleziona Profilo SENTRYweb", "Choisir Profil SENTRYweb", "SENTRYweb-Profil waehlen", "SENTRYweb Profili Seç", "Выберите профиль SENTRYweb", "SENTRYweb 프로필 선택", "SENTRYwebプロフィール選択" },
    [STR_EXP_ROOT]           = { "Dispositivos de Armazenamento", "Storage Devices", "Dispositivos de Almacenamiento", "Dispositivi di Archiviazione", "Peripheriques de Stockage", "Speichergeraete", "Depolama Aygıtları", "Устройства хранения", "저장 장치", "ストレージデバイス" },
    [STR_EXP_HDD]            = { "HD Interno", "Internal HDD", "Disco Interno", "HDD Interno", "Disque Interne", "Interne Festplatte", "Dahili Disk", "Внутр. диск", "내장 HDD", "内蔵HDD" },
    [STR_EXP_USB]            = { "Porta USB", "USB Port", "Puerto USB", "Porta USB", "Port USB", "USB-Anschluss", "USB Portu", "Порт USB", "USB 포트", "USBポート" },
    [STR_EXP_LAN]            = { "Rede LAN", "LAN Network", "Red LAN", "Rete LAN", "Reseau LAN", "LAN-Netzwerk", "LAN Ağı", "Локальная сеть", "LAN 네트워크", "LANネットワーク" },
    [STR_PAGE_SHORT]         = { "Pag", "Pg", "Pag", "Pag", "P.", "S.", "Syf", "Стр.", "P.", "P." },
    [STR_SET_CHAP_COVERS]    = { "Capas Individuais por Capitulo", "Individual Chapter Covers", "Portadas por Capitulo", "Copertine per Capitolo", "Couvertures par Chapitre", "Eigene Kapitel-Cover", "Bölüme Özel Kapaklar", "Обложки для каждой главы", "챕터별 개별 표지", "チャプター別カバー表示" },
    [STR_SET_CHAP_COVERS_TIP]= { "X/Quad: Extrai a 1a pagina real de cada capitulo no indice", "X/Square: Show each chapter's real 1st page cover in index", "X/Cuad: Muestra la 1a pagina real de cada capitulo", "X/Quad: Mostra la 1a pagina reale di ogni capitolo", "X/Carre: Affiche la 1re page reelle de chaque chapitre", "X/Quadrat: Zeigt das echte 1. Seiten-Cover je Kapitel", "X/Kare: Her bölümün gerçek ilk sayfa kapağını gösterir", "X/Квадрат: Показывать обложку 1-й стр. каждой главы", "X/네모: 목록에서 각 챕터의 실제 첫 페이지 표지 표시", "X/□: 目次に各話の実際の1ページ目カバーを表示" },
    [STR_SET_SPU_DXT1]       = { "Compressao DXT1 SPU (Economizar VRAM)", "SPU DXT1 Compression (Save VRAM)", "Compresion DXT1 SPU (Ahorrar VRAM)", "Compressione DXT1 SPU (Risparmia VRAM)", "Compression DXT1 SPU (Economiser VRAM)", "SPU-DXT1-Kompression (VRAM sparen)", "SPU DXT1 Sıkıştırma (VRAM Tasarrufu)", "Сжатие DXT1 на SPU (экономия VRAM)", "SPU DXT1 압축 (VRAM 절약)", "SPU DXT1圧縮 (VRAM節約)" },
    [STR_SET_SPU_DXT1_TIP]   = { "X/Quad: Comprime CBZ/WebP para DXT1 (8x menos VRAM, leve perda)", "X/Square: Compress CBZ/WebP to DXT1 (8x less VRAM, slight loss)", "X/Cuad: Comprime CBZ/WebP a DXT1 (8x menos VRAM, leve perdida)", "X/Quad: Comprime CBZ/WebP in DXT1 (8x meno VRAM, lieve perdita)", "X/Carre: Compresse CBZ/WebP en DXT1 (8x moins de VRAM)", "X/Quadrat: Komprimiert CBZ/WebP zu DXT1 (8x weniger VRAM)", "X/Kare: CBZ/WebP'yi DXT1'e sıkıştırır (8x daha az VRAM)", "X/Квадрат: Сжимает CBZ/WebP в DXT1 (в 8 раз меньше VRAM)", "X/네모: CBZ/WebP를 DXT1로 압축 (VRAM 8배 절약)", "X/□: CBZ/WebPをDXT1圧縮 (VRAM 8分の1)" }
};

/* 16 Conquistas traduzidas nos 10 idiomas */
static const char *g_ach_titles[16][LANG_COUNT] = {
    { "Constante",  "Consistent",  "Constante",   "Costante",    "Constant",    "Bestaendig",   "İstikrarlı", "Постоянный", "꾸준한 독자", "継続は力" },
    { "Devorador",  "Devourer",    "Devorador",   "Divoratore",  "Devoreur",    "Verschlinger", "Oburluk",    "Пожиратель", "다독가",     "ページ食い" },
    { "Coruja",     "Night Owl",   "Buho",        "Gufo",        "Chouette",    "Nachteule",    "Gece Kuşu",  "Сова",       "올빼미",     "夜更かし" },
    { "Alvorada",   "Early Bird",  "Alborada",    "Alba",        "Aurore",      "Morgengrauen", "Erkenci",    "Жаворонок",  "아침형",     "早起き" },
    { "Maratona",   "Marathon",    "Maraton",     "Maratona",    "Marathon",    "Marathon",     "Maraton",    "Марафон",    "마라톤",     "マラソン" },
    { "Colecao",    "Collector",   "Coleccion",   "Collezione",  "Collection",  "Sammler",      "Koleksiyoner","Коллекционер","수집가",    "コレクター" },
    { "Velocista",  "Speedster",   "Velocista",   "Velocista",   "Sprinter",    "Sprinter",     "Hızlı",      "Спринтер",   "스피드스터", "スプリンター" },
    { "Fiel",       "Finisher",    "Fiel",        "Fedele",      "Fidele",      "Vollender",    "Tamamlayıcı","Завершитель","완독자",     "完結" },
    { "Centuriao",  "Centurion",   "Centurion",   "Centurione",  "Centurion",   "Zenturio",     "Yüzbaşı",    "Центурион",  "백부장",     "百人隊長" },
    { "Versatil",   "Versatile",   "Versatil",    "Versatile",   "Polyvalent",  "Vielseitig",   "Çok Yönlü",  "Разносторон.","다재다능",  "万能" },
    { "Foco",       "Focused",     "Enfoque",     "Concentrato", "Concentre",   "Fokus",        "Odaklı",     "Фокус",      "집중",       "集中" },
    { "Imersao",    "Immersion",   "Inmersion",   "Immersione",  "Immersion",   "Eintauchen",   "Derinlik",   "Погружение", "몰입",       "没入" },
    { "Curador",    "Curator",     "Curador",     "Curatore",    "Conservateur","Kurator",      "Küratör",    "Куратор",    "큐레이터",   "キュレーター" },
    { "Sabio",      "Grandmaster", "Sabio",       "Saggio",      "Sage",        "Grossmeister", "Büyük Usta", "Гроссмейстер","현자",      "賢者" },
    { "Lenda",      "Legend",      "Leyenda",     "Leggenda",    "Legende",     "Legende",      "Efsane",     "Легенда",    "전설",       "伝説" },
    { "Sentinela",  "Sentinel",    "Centinela",   "Sentinella",  "Sentinelle",  "Waechter",     "Nöbetçi",    "Страж",      "파수꾼",     "センチネル" }
};

static const char *g_ach_descs[16][LANG_COUNT] = {
    {
        "Leu por 5 dias seguidos sem quebrar a sequencia.",
        "Read for 5 consecutive days without breaking your streak.",
        "Leiste 5 dias seguidos sin romper la racha.",
        "Hai letto per 5 giorni di fila senza interrompere la serie.",
        "Lu pendant 5 jours consecutifs sans briser la serie.",
        "5 Tage hintereinander gelesen ohne die Serie zu brechen.",
        "Seriyi bozmadan art arda 5 gün okudun.",
        "Читали 5 дней подряд без перерыва.",
        "연속 5일 동안 끊기지 않고 읽었습니다.",
        "5日連続で途切れず読書しました。"
    },
    {
        "Leu mais de 1.000 paginas no SENTRYps3.",
        "Read over 1,000 pages in SENTRYps3.",
        "Leiste mas de 1.000 paginas en SENTRYps3.",
        "Hai letto piu di 1.000 pagine su SENTRYps3.",
        "Plus de 1 000 pages lues sur SENTRYps3.",
        "Ueber 1.000 Seiten in SENTRYps3 gelesen.",
        "SENTRYps3'te 1.000'den fazla sayfa okudun.",
        "Прочитано более 1 000 страниц в SENTRYps3.",
        "SENTRYps3에서 1,000페이지 이상 읽었습니다.",
        "SENTRYps3で1,000ページ以上読みました。"
    },
    {
        "Fez leituras a noite ou de madrugada.",
        "Read comics at night or late at night.",
        "Leiste de noche o de madrugada.",
        "Hai letto di notte o a tarda notte.",
        "Lectures effectuees la nuit ou tard le soir.",
        "Nachts oder spaet in der Nacht gelesen.",
        "Gece veya geç saatlerde okuma yaptın.",
        "Читали комиксы ночью или поздно вечером.",
        "밤이나 새벽 시간대에 독서를 했습니다.",
        "夜間または深夜に読書しました。"
    },
    {
        "Fez leituras no inicio da manha (05h-11h).",
        "Read in the early morning (05:00-11:00).",
        "Leiste temprano en la manana (05h-11h).",
        "Hai letto la mattina presto (05:00-11:00).",
        "Lectures effectuees tot le matin (05h-11h).",
        "Fruehmorgens gelesen (05:00-11:00).",
        "Sabah erken saatlerde okudun (05:00-11:00).",
        "Читали ранним утром (05:00-11:00).",
        "이른 아침 시간대(05시-11시)에 읽었습니다.",
        "早朝(05:00-11:00)に読書しました。"
    },
    {
        "Leu 5 ou mais capitulos no aplicativo.",
        "Read 5 or more chapters in the app.",
        "Leiste 5 o mas capitulos en la aplicacion.",
        "Hai letto 5 o piu capitoli nell'app.",
        "Lu 5 chapitres ou plus dans l'application.",
        "5 oder mehr Kapitel in der App gelesen.",
        "Uygulamada 5 veya daha fazla bölüm okudun.",
        "Прочитано 5 и более глав в приложении.",
        "앱에서 5화 이상 읽었습니다.",
        "アプリで5話以上読みました。"
    },
    {
        "Manteve 25 ou mais obras reais na biblioteca.",
        "Kept 25 or more series in your library.",
        "Mantuviste 25 o mas obras en la biblioteca.",
        "Hai 25 o piu opere nella tua libreria.",
        "25 oeuvres ou plus dans votre bibliotheque.",
        "25 oder mehr Werke in deiner Bibliothek.",
        "Kitaplığında 25 veya daha fazla eser bulundurdun.",
        "В библиотеке 25 или более произведений.",
        "서재에 25개 이상의 작품을 보유했습니다.",
        "本棚に25作品以上を登録しました。"
    },
    {
        "Ritmo de leitura agil abaixo de 45s por pagina.",
        "Fast reading pace under 45 seconds per page.",
        "Ritmo de lectura agil menor a 45s por pagina.",
        "Ritmo di lettura rapido sotto i 45s per pagina.",
        "Rythme de lecture rapide sous 45s par page.",
        "Schnelles Lesetempo unter 45 Sek. pro Seite.",
        "Sayfa başına 45 saniyenin altında hızlı okuma.",
        "Быстрый темп чтения: менее 45 сек. на страницу.",
        "페이지당 45초 미만의 빠른 읽기 속도.",
        "1ページ45秒未満の速読ペース。"
    },
    {
        "Concluiu 100% de pelo menos 1 obra completa.",
        "Finished 100% of at least 1 complete series.",
        "Completaste el 100% de al menos 1 obra.",
        "Hai completato al 100% almeno 1 opera.",
        "Termine a 100% au moins 1 oeuvre complete.",
        "Mindestens 1 komplettes Werk zu 100% beendet.",
        "En az 1 eseri %100 tamamladın.",
        "Завершено на 100% хотя бы 1 произведение.",
        "최소 1개의 작품을 100% 완독했습니다.",
        "少なくとも1作品を100%読了しました。"
    },
    {
        "Conclua a leitura de 100 capitulos.",
        "Finish reading 100 chapters.",
        "Completa la lectura de 100 capitulos.",
        "Completa la lettura di 100 capitoli.",
        "Terminez la lecture de 100 chapitres.",
        "100 Kapitel vollstaendig gelesen.",
        "100 bölüm okumayı tamamla.",
        "Прочитайте 100 глав.",
        "100화 읽기를 완료하세요.",
        "100話の読書を完了しました。"
    },
    {
        "Leia obras em 3 ou mais formatos diferentes.",
        "Read titles in 3 or more different formats.",
        "Lee obras en 3 o mas formatos diferentes.",
        "Leggi opere in 3 o piu formati diversi.",
        "Lisez des oeuvres dans 3 formats differents.",
        "Werke in 3 oder mehr Formaten gelesen.",
        "3 veya daha fazla farklı biçimde eser oku.",
        "Читайте произведения в 3 и более форматах.",
        "3가지 이상의 다른 형식으로 작품을 읽으세요.",
        "3種類以上の形式で作品を読みました。"
    },
    {
        "Acumulou mais de 45 minutos lendo quadrinhos.",
        "Accumulated over 45 minutes of reading time.",
        "Acumulaste mas de 45 minutos leyendo.",
        "Hai accumulato piu di 45 minuti di lettura.",
        "Plus de 45 minutes de lecture cumulees.",
        "Ueber 45 Minuten Lesezeit gesammelt.",
        "45 dakikadan fazla okuma süresi biriktirdin.",
        "Накоплено более 45 минут времени чтения.",
        "총 45분 이상의 읽기 시간을 누적했습니다.",
        "累計45分以上読書しました。"
    },
    {
        "Acumulou mais de 10 horas de leitura.",
        "Accumulated over 10 hours of reading time.",
        "Acumulaste mas de 10 horas de lectura.",
        "Hai accumulato piu di 10 ore di lettura.",
        "Plus de 10 heures de lecture cumulees.",
        "Ueber 10 Stunden Lesezeit gesammelt.",
        "10 saatten fazla okuma süresi biriktirdin.",
        "Накоплено более 10 часов чтения.",
        "총 10시간 이상의 읽기 시간을 누적했습니다.",
        "累計10時間以上読書しました。"
    },
    {
        "Marque 5 ou mais obras reais como Favoritas.",
        "Mark 5 or more series as Favorites.",
        "Marca 5 o mas obras como Favoritas.",
        "Segna 5 o piu opere come Preferite.",
        "Marquez 5 oeuvres ou plus en Favoris.",
        "5 oder mehr Werke als Favoriten markiert.",
        "5 veya daha fazla eseri Favori olarak işaretle.",
        "Отметьте 5 или более произведений избранными.",
        "5개 이상의 작품을 즐겨찾기로 표시하세요.",
        "5作品以上をお気に入りに登録しました。"
    },
    {
        "Leu mais de 2.500 paginas no aplicativo.",
        "Read over 2,500 pages in the app.",
        "Leiste mas de 2.500 paginas en la aplicacion.",
        "Hai letto piu di 2.500 pagine nell'app.",
        "Plus de 2 500 pages lues dans l'application.",
        "Ueber 2.500 Seiten in der App gelesen.",
        "Uygulamada 2.500'den fazla sayfa okudun.",
        "Прочитано более 2 500 страниц в приложении.",
        "앱에서 2,500페이지 이상 읽었습니다.",
        "アプリで2,500ページ以上読みました。"
    },
    {
        "Sequencia de 30 dias ou 24h de leitura.",
        "30-day reading streak or 24 hours read.",
        "Racha de 30 dias o 24h de lectura.",
        "Serie di 30 giorni o 24 ore di lettura.",
        "Serie de 30 jours ou 24h de lecture.",
        "30-Tage-Serie oder 24 Stunden Lesezeit.",
        "30 günlük seri veya 24 saat okuma.",
        "Серия 30 дней или 24 часа чтения.",
        "30일 연속 읽기 또는 24시간 독서.",
        "30日連続読書または累計24時間達成。"
    },
    {
        "Guardiao supremo: 50h ou 5.000 paginas lidas.",
        "Supreme guardian: 50h or 5,000 pages read.",
        "Guardian supremo: 50h o 5.000 paginas leidas.",
        "Guardiano supremo: 50h o 5.000 pagine lette.",
        "Gardien supreme: 50h ou 5 000 pages lues.",
        "Oberster Waechter: 50h oder 5.000 Seiten gelesen.",
        "Yüce koruyucu: 50 saat veya 5.000 sayfa okundu.",
        "Верховный страж: 50 ч или 5 000 страниц.",
        "최고의 수호자: 50시간 또는 5,000페이지 돌파.",
        "究極の守護者: 50時間または5,000ページ読破。"
    }
};

void sentry_i18n_set_lang(SentryLang lang) {
    if ((int)lang >= 0 && (int)lang < LANG_COUNT) {
        g_cur_lang = lang;
    }
}

SentryLang sentry_i18n_get_lang(void) {
    return g_cur_lang;
}

const char *sentry_lang_code(SentryLang lang) {
    if ((int)lang < 0 || (int)lang >= LANG_COUNT) return "pt";
    return g_lang_codes[(int)lang];
}

const char *sentry_lang_label(SentryLang lang) {
    if ((int)lang < 0 || (int)lang >= LANG_COUNT) return g_lang_labels[0];
    return g_lang_labels[(int)lang];
}

const char *tr(UiStrId id) {
    if ((int)id < 0 || (int)id >= STR_COUNT) return "";
    const char *s = g_strings[(int)id][(int)g_cur_lang];
    return s ? s : g_strings[(int)id][LANG_PT];
}

const char *sentry_i18n_ach_title(int idx) {
    if (idx < 0 || idx >= 16) return "";
    return g_ach_titles[idx][(int)g_cur_lang];
}

const char *sentry_i18n_ach_desc(int idx) {
    if (idx < 0 || idx >= 16) return "";
    return g_ach_descs[idx][(int)g_cur_lang];
}
