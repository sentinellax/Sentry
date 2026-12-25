/* ============================================================================
 * sentry_audio.c - Player MP3 de Fundo Nativo PS3 (libaudio EventQueue + dr_mp3)
 *                  Usa sincronizacao oficial por hardware (audioCreateNotifyEventQueue
 *                  + sysEventQueueReceive), < 2% CPU, ~250KB RAM e ZERO VRAM!
 * ============================================================================ */

#include "sentry_audio.h"
#include "dr_mp3.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <audio/audio.h>
#include <sys/event_queue.h>
#include <sys/file.h>
#include <sys/mutex.h>
#include <sys/thread.h>

#define AUDIO_MAX_TRACKS     128
#define AUDIO_PATH_MAX       512
#define AUDIO_OUT_RATE       48000U
#define AUDIO_BLOCK_FRAMES   AUDIO_BLOCK_SAMPLES /* 256 */
#define AUDIO_RAM_MAX_BYTES  (16U * 1024U * 1024U) /* Ate 16 MB em RAM: 0 I/O de HDD tocando! */
#define AUDIO_TARGET_AHEAD   16U /* 16 blocos x 256 samples @ 48kHz = ~85 ms sempre cheios */

typedef struct AudioTrack {
    char path[AUDIO_PATH_MAX];
    char title[128];
} AudioTrack;

static AudioTrack        g_tracks[AUDIO_MAX_TRACKS];
static char              g_custom_dir[AUDIO_PATH_MAX];
static int               g_track_count  = 0;
static volatile int      g_cur_track    = 0;
static volatile int      g_enabled      = 0;
static volatile int      g_volume_pct   = 60;
static volatile int      g_skip_req     = 0;
static volatile int      g_select_req   = -1;
static volatile int      g_running      = 0;
static int               g_inited       = 0;
static u32               g_port_num     = 0;
static audioPortConfig   g_port_cfg;
static sys_event_queue_t g_evq;
static sys_ipc_key_t     g_evq_key      = 0;
static sys_ppu_thread_t  g_audio_tid;
static sys_mutex_t       g_audio_mtx;
static int               g_audio_mtx_ok = 0;

static void audio_log(const char *msg) {
    FILE *fp = fopen("/dev_hdd0/game/SNTR00001/USRDIR/sentry_audio.log", "a");
    if (fp) {
        fprintf(fp, "%s\n", msg);
        fclose(fp);
    }
}

static int is_mp3_name(const char *name) {
    if (!name) return 0;
    const char *dot = strrchr(name, '.');
    if (!dot) return 0;
    return (tolower((unsigned char)dot[1]) == 'm' &&
            tolower((unsigned char)dot[2]) == 'p' &&
            tolower((unsigned char)dot[3]) == '3' &&
            dot[4] == '\0');
}

static void add_track(const char *full_path, const char *filename) {
    if (g_track_count >= AUDIO_MAX_TRACKS) return;
    for (int i = 0; i < g_track_count; ++i) {
        if (strcmp(g_tracks[i].path, full_path) == 0) return;
    }
    AudioTrack *t = &g_tracks[g_track_count++];
    snprintf(t->path, sizeof(t->path), "%s", full_path);
    snprintf(t->title, sizeof(t->title), "%.124s", filename);
    char *dot = strrchr(t->title, '.');
    if (dot) *dot = '\0';
}

static void scan_music_dir(const char *dir_path, int depth) {
    if (!dir_path || depth > 2 || g_track_count >= AUDIO_MAX_TRACKS) return;
    s32 fd = -1;
    if (sysLv2FsOpenDir(dir_path, &fd) != 0) return;

    sysFSDirent dent;
    u64 rd = 0;
    while (g_track_count < AUDIO_MAX_TRACKS) {
        memset(&dent, 0, sizeof(dent));
        if (sysLv2FsReadDir(fd, &dent, &rd) != 0 || rd == 0) break;
        if (dent.d_name[0] == '.') continue;
        char full[AUDIO_PATH_MAX];
        snprintf(full, sizeof(full), "%.320s/%.180s", dir_path, dent.d_name);
        if (dent.d_type == 1) {
            if (depth < 2) scan_music_dir(full, depth + 1);
        } else if (is_mp3_name(dent.d_name)) {
            add_track(full, dent.d_name);
        }
    }
    sysLv2FsCloseDir(fd);
}

void sentry_audio_set_custom_dir(const char *dir_path) {
    if (g_audio_mtx_ok) sysMutexLock(g_audio_mtx, 0);
    if (dir_path) snprintf(g_custom_dir, sizeof(g_custom_dir), "%s", dir_path);
    else          g_custom_dir[0] = '\0';
    if (g_audio_mtx_ok) sysMutexUnlock(g_audio_mtx);
    sentry_audio_rescan();
}

int sentry_audio_rescan(void) {
    if (g_audio_mtx_ok) sysMutexLock(g_audio_mtx, 0);
    g_track_count = 0;
    if (g_custom_dir[0] != '\0') scan_music_dir(g_custom_dir, 0);
    scan_music_dir("/dev_hdd0/MUSIC", 0);
    scan_music_dir("/dev_hdd0/music", 0);
    scan_music_dir("/dev_hdd0/game/SNTR00001/USRDIR/music", 0);
    scan_music_dir("/dev_usb000/MUSIC", 0);
    scan_music_dir("/dev_usb000/music", 0);
    if (g_cur_track >= g_track_count) g_cur_track = 0;
    int cnt = g_track_count;
    if (g_audio_mtx_ok) sysMutexUnlock(g_audio_mtx);
    return cnt;
}

static void *load_file_to_ram(const char *path, size_t *out_size) {
    if (out_size) *out_size = 0U;
    if (!path || !path[0]) return NULL;
    FILE *fp = fopen(path, "rb");
    if (!fp) return NULL;
    if (fseek(fp, 0, SEEK_END) != 0) { fclose(fp); return NULL; }
    long sz = ftell(fp);
    if (sz <= 0 || (unsigned long)sz > (unsigned long)AUDIO_RAM_MAX_BYTES) {
        fclose(fp);
        return NULL;
    }
    if (fseek(fp, 0, SEEK_SET) != 0) { fclose(fp); return NULL; }
    void *buf = malloc((size_t)sz);
    if (!buf) { fclose(fp); return NULL; }
    size_t rd = fread(buf, 1U, (size_t)sz, fp);
    fclose(fp);
    if (rd != (size_t)sz) {
        free(buf);
        return NULL;
    }
    if (out_size) *out_size = rd;
    return buf;
}

static void audio_thread_entry(void *arg) {
    (void)arg;
    drmp3 *mp3 = (drmp3 *)calloc(1U, sizeof(drmp3));
    float *in_buf = (float *)malloc(2048U * 2U * sizeof(float));
    if (!mp3 || !in_buf) {
        free(mp3);
        free(in_buf);
        sysThreadExit(0);
        return;
    }

    int    mp3_open  = 0;
    void  *mp3_ram   = NULL;
    u64    in_frames = 0;
    double in_pos    = 0.0;
    float  last_l    = 0.0f, last_r = 0.0f;

    float *ring_base = (float *)(uintptr_t)g_port_cfg.audioDataStart;
    volatile u64 *read_idx_ptr = (volatile u64 *)(uintptr_t)g_port_cfg.readIndex;
    const u32 blk_mask = (u32)(AUDIO_BLOCK_32 - 1U);
    u32 write_blk = (u32)((*read_idx_ptr + 8ULL) & (u64)blk_mask);

    sys_event_t ev;
    while (g_running) {
        /* Aguarda notificacao de hardware do libaudio (a cada ~5.33 ms = 256 samples @ 48kHz) */
        s32 er = sysEventQueueReceive(g_evq, &ev, 25000);
        if (!g_running) break;
        if (er != 0) continue;

        /* Mantem sempre 16 blocos (~85 ms) preenchidos a frente do readIndex do hardware! */
        u32 rblk = (u32)((*read_idx_ptr) & (u64)blk_mask);
        u32 dist = (write_blk - rblk) & blk_mask;
        if (dist == 0U || dist > 26U) {
            write_blk = (rblk + 8U) & blk_mask;
            dist = 8U;
        }

        while (dist < AUDIO_TARGET_AHEAD && g_running) {
            float *dst = ring_base + (write_blk * AUDIO_BLOCK_FRAMES * 2U);

            if (!g_enabled || g_track_count <= 0) {
                if (mp3_open) {
                    drmp3_uninit(mp3);
                    mp3_open = 0;
                }
                if (mp3_ram) {
                    free(mp3_ram);
                    mp3_ram = NULL;
                }
                memset(dst, 0, AUDIO_BLOCK_FRAMES * 2U * sizeof(float));
                write_blk = (write_blk + 1U) & blk_mask;
                dist++;
                continue;
            }

            if (g_select_req >= 0) {
                int req = g_select_req;
                g_select_req = -1;
                if (mp3_open) { drmp3_uninit(mp3); mp3_open = 0; }
                if (mp3_ram)  { free(mp3_ram); mp3_ram = NULL; }
                if (g_track_count > 0 && req < g_track_count) g_cur_track = req;
            } else if (g_skip_req) {
                g_skip_req = 0;
                if (mp3_open) { drmp3_uninit(mp3); mp3_open = 0; }
                if (mp3_ram)  { free(mp3_ram); mp3_ram = NULL; }
                if (g_track_count > 0) g_cur_track = (g_cur_track + 1) % g_track_count;
            }

            if (!mp3_open) {
                char tpath[AUDIO_PATH_MAX];
                tpath[0] = '\0';
                if (g_audio_mtx_ok) sysMutexLock(g_audio_mtx, 0);
                if (g_track_count > 0) {
                    if (g_cur_track >= g_track_count) g_cur_track = 0;
                    snprintf(tpath, sizeof(tpath), "%s", g_tracks[g_cur_track].path);
                }
                if (g_audio_mtx_ok) sysMutexUnlock(g_audio_mtx);

                size_t ram_sz = 0U;
                if (mp3_ram) { free(mp3_ram); mp3_ram = NULL; }
                mp3_ram = load_file_to_ram(tpath, &ram_sz);

                int opened = 0;
                if (mp3_ram && ram_sz > 0U) {
                    opened = drmp3_init_memory(mp3, mp3_ram, ram_sz, NULL) ? 1 : 0;
                    if (!opened) { free(mp3_ram); mp3_ram = NULL; }
                } else if (tpath[0] != '\0') {
                    opened = drmp3_init_file(mp3, tpath, NULL) ? 1 : 0;
                }

                if (opened) {
                    mp3_open  = 1;
                    in_frames = 0;
                    in_pos    = 0.0;
                    last_l    = 0.0f;
                    last_r    = 0.0f;
                    char lmsg[256];
                    snprintf(lmsg, sizeof(lmsg), "play_ok(%s): rate=%u ch=%u file=%.150s",
                             mp3_ram ? "RAM" : "HDD",
                             (unsigned)mp3->sampleRate, (unsigned)mp3->channels, tpath);
                    audio_log(lmsg);
                    /* Re-sincroniza rblk apos carregar o MP3 para a RAM */
                    rblk = (u32)((*read_idx_ptr) & (u64)blk_mask);
                    write_blk = (rblk + 4U) & blk_mask;
                    dist = 4U;
                    dst = ring_base + (write_blk * AUDIO_BLOCK_FRAMES * 2U);
                } else {
                    char lmsg[256];
                    snprintf(lmsg, sizeof(lmsg), "play_fail: file=%.180s", tpath);
                    audio_log(lmsg);
                    memset(dst, 0, AUDIO_BLOCK_FRAMES * 2U * sizeof(float));
                    write_blk = (write_blk + 1U) & blk_mask;
                    dist++;
                    if (g_track_count > 1) g_cur_track = (g_cur_track + 1) % g_track_count;
                    break;
                }
            }

            float  vol  = (float)g_volume_pct * 0.01f;
            double step = (mp3->sampleRate > 0U) ? ((double)mp3->sampleRate / (double)AUDIO_OUT_RATE) : 1.0;
            u32    ch   = (mp3->channels >= 2U) ? 2U : 1U;
            int    eof  = 0;

            for (u32 f = 0U; f < AUDIO_BLOCK_FRAMES; ++f) {
                while (in_pos >= (double)in_frames) {
                    in_pos -= (double)in_frames;
                    in_frames = drmp3_read_pcm_frames_f32(mp3, 2048U, in_buf);
                    if (in_frames == 0U) {
                        eof = 1;
                        break;
                    }
                }
                if (eof) {
                    dst[f * 2U]      = 0.0f;
                    dst[f * 2U + 1U] = 0.0f;
                    continue;
                }
                u32 idx = (u32)in_pos;
                if (idx >= in_frames) idx = (u32)(in_frames - 1U);
                float l = in_buf[idx * ch];
                float r = (ch == 2U) ? in_buf[idx * 2U + 1U] : l;
                last_l = l;
                last_r = r;
                dst[f * 2U]      = last_l * vol;
                dst[f * 2U + 1U] = last_r * vol;
                in_pos += step;
            }

            write_blk = (write_blk + 1U) & blk_mask;
            dist++;

            if (eof) {
                drmp3_uninit(mp3);
                mp3_open = 0;
                if (mp3_ram) { free(mp3_ram); mp3_ram = NULL; }
                if (g_track_count > 0) g_cur_track = (g_cur_track + 1) % g_track_count;
            }
        }
    }

    if (mp3_open) drmp3_uninit(mp3);
    if (mp3_ram) free(mp3_ram);
    free(mp3);
    free(in_buf);
    sysThreadExit(0);
}

int sentry_audio_init(void) {
    if (g_inited) return 0;

    FILE *fp = fopen("/dev_hdd0/game/SNTR00001/USRDIR/sentry_audio.log", "w");
    if (fp) { fprintf(fp, "=== SENTRYps3 Audio Init ===\n"); fclose(fp); }

    sys_mutex_attr_t attr;
    memset(&attr, 0, sizeof(attr));
    attr.attr_protocol  = SYS_MUTEX_PROTOCOL_FIFO;
    attr.attr_recursive = SYS_MUTEX_ATTR_NOT_RECURSIVE;
    attr.attr_pshared   = SYS_MUTEX_ATTR_NOT_PSHARED;
    if (sysMutexCreate(&g_audio_mtx, &attr) == 0) g_audio_mtx_ok = 1;

    sentry_audio_rescan();
    {
        char lm[96];
        snprintf(lm, sizeof(lm), "rescan_tracks=%d", g_track_count);
        audio_log(lm);
    }

    if (audioInit() != 0) {
        audio_log("audioInit_fail");
        return -1;
    }

    audioPortParam params;
    memset(&params, 0, sizeof(params));
    params.numChannels = AUDIO_PORT_2CH;
    params.numBlocks   = AUDIO_BLOCK_32;
    params.attrib      = AUDIO_PORT_INITLEVEL;
    params.level       = 1.0f;

    if (audioPortOpen(&params, &g_port_num) != 0) {
        audio_log("audioPortOpen_fail");
        audioQuit();
        return -2;
    }
    memset(&g_port_cfg, 0, sizeof(g_port_cfg));
    audioGetPortConfig(g_port_num, &g_port_cfg);
    if (g_port_cfg.audioDataStart) {
        memset((void *)(uintptr_t)g_port_cfg.audioDataStart, 0,
               AUDIO_BLOCK_32 * AUDIO_BLOCK_FRAMES * 2U * sizeof(float));
    }

    if (audioCreateNotifyEventQueue(&g_evq, &g_evq_key) != 0) {
        audio_log("audioCreateNotifyEventQueue_fail");
        audioPortClose(g_port_num);
        audioQuit();
        return -3;
    }
    audioSetNotifyEventQueue(g_evq_key);
    sysEventQueueDrain(g_evq);
    audioPortStart(g_port_num);

    g_running = 1;
    if (sysThreadCreate(&g_audio_tid, audio_thread_entry, NULL, 500, 64 * 1024,
                        THREAD_JOINABLE, "sentry_bgm") != 0) {
        g_running = 0;
        audioPortStop(g_port_num);
        audioRemoveNotifyEventQueue(g_evq_key);
        audioPortClose(g_port_num);
        sysEventQueueDestroy(g_evq, 0);
        audioQuit();
        audio_log("thread_fail");
        return -4;
    }

    audio_log("audio_init_ok");
    g_inited = 1;
    return 0;
}

void sentry_audio_shutdown(void) {
    if (!g_inited) return;
    g_enabled = 0;
    g_running = 0;
    u64 ret = 0;
    sysThreadJoin(g_audio_tid, &ret);
    audioPortStop(g_port_num);
    audioRemoveNotifyEventQueue(g_evq_key);
    audioPortClose(g_port_num);
    sysEventQueueDestroy(g_evq, 0);
    audioQuit();
    if (g_audio_mtx_ok) {
        sysMutexDestroy(g_audio_mtx);
        g_audio_mtx_ok = 0;
    }
    g_inited = 0;
}

void sentry_audio_set_enabled(int enabled) {
    g_enabled = enabled ? 1 : 0;
    if (g_enabled && g_track_count == 0) {
        sentry_audio_rescan();
    }
}

int sentry_audio_is_enabled(void) {
    return g_enabled ? 1 : 0;
}

void sentry_audio_set_volume(int vol_percent) {
    if (vol_percent < 10)  vol_percent = 10;
    if (vol_percent > 100) vol_percent = 100;
    g_volume_pct = vol_percent;
}

int sentry_audio_get_volume(void) {
    return g_volume_pct;
}

void sentry_audio_next_track(void) {
    if (g_track_count > 1) g_skip_req = 1;
}

void sentry_audio_select_track(int index) {
    if (index >= 0 && index < g_track_count) {
        g_select_req = index;
        g_enabled    = 1;
    }
}

int sentry_audio_get_track_count(void) {
    return g_track_count;
}

int sentry_audio_get_current_index(void) {
    return g_cur_track;
}

void sentry_audio_get_track_title(int index, char *out, size_t out_sz) {
    if (!out || out_sz == 0U) return;
    out[0] = '\0';
    if (g_audio_mtx_ok) sysMutexLock(g_audio_mtx, 0);
    if (index >= 0 && index < g_track_count) {
        snprintf(out, out_sz, "%s", g_tracks[index].title);
    }
    if (g_audio_mtx_ok) sysMutexUnlock(g_audio_mtx);
}

void sentry_audio_get_current_title(char *out, size_t out_sz) {
    if (!out || out_sz == 0U) return;
    out[0] = '\0';
    if (g_audio_mtx_ok) sysMutexLock(g_audio_mtx, 0);
    if (g_track_count > 0) {
        int idx = g_cur_track;
        if (idx < 0 || idx >= g_track_count) idx = 0;
        snprintf(out, out_sz, "%s", g_tracks[idx].title);
    }
    if (g_audio_mtx_ok) sysMutexUnlock(g_audio_mtx);
}
