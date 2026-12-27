#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>

#include "gilberta_voice.h"
#include "valor_ls_state.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ============================================================================
 * 26 Loudness-Normalized 48kHz 16-bit Mono PCM WAV Clips
 * ============================================================================ */
typedef struct VoiceClip {
    const char *filename;
    int16_t    *pcm;
    uint32_t    num_samples;
    uint32_t    sample_rate;
    float       duration_sec;
} VoiceClip;

enum {
    CLIP_LIGHT_01 = 0,
    CLIP_LIGHT_02,
    CLIP_LIGHT_03,
    CLIP_LIGHT_04,
    CLIP_SLASH_01,
    CLIP_SLASH_02,
    CLIP_SLASH_03,
    CLIP_SLASH_04,
    CLIP_HEAVY_01,
    CLIP_HEAVY_02,
    CLIP_HEAVY_03,
    CLIP_HEAVY_04,
    CLIP_GP_01,
    CLIP_GP_02,
    CLIP_GP_03,
    CLIP_ART_01,
    CLIP_ART_02,
    CLIP_ART_03,
    CLIP_ART_04,
    CLIP_EVADE_01,
    CLIP_EVADE_02,
    CLIP_AIR_01,
    CLIP_AIR_02,
    CLIP_HURT_01,
    CLIP_HURT_02,
    CLIP_COUNT
};

static const char *const k_clip_names[CLIP_COUNT] = {
    "light_01.wav", "light_02.wav", "light_03.wav", "light_04.wav",
    "slash_01.wav", "slash_02.wav", "slash_03.wav", "slash_04.wav",
    "heavy_01.wav", "heavy_02.wav", "heavy_03.wav", "heavy_04.wav",
    "gp_01.wav",    "gp_02.wav",    "gp_03.wav",
    "art_01.wav",   "art_02.wav",   "art_03.wav",   "art_04.wav",
    "evade_01.wav", "evade_02.wav",
    "air_01.wav",   "air_02.wav",
    "hurt_01.wav",  "hurt_02.wav"
};

typedef struct PoolEntry {
    int clip_id;
    int weight;
} PoolEntry;

typedef struct CategoryPool {
    int       priority;
    float     base_prob;
    float     base_cooldown;
    int       count;
    PoolEntry entries[4];
} CategoryPool;

static const CategoryPool k_pools[GILB_VO_CAT_COUNT] = {
    /* 01 轻击与突刺 */
    [GILB_VO_LIGHT] = {
        2, 0.80f, 0.55f, 4,
        {{CLIP_LIGHT_01, 35}, {CLIP_LIGHT_02, 35}, {CLIP_LIGHT_03, 20}, {CLIP_LIGHT_04, 10}}
    },
    /* 02 挥斩与追击 */
    [GILB_VO_SLASH] = {
        3, 0.90f, 0.50f, 4,
        {{CLIP_SLASH_01, 35}, {CLIP_SLASH_02, 30}, {CLIP_SLASH_03, 20}, {CLIP_SLASH_04, 15}}
    },
    /* 03 重击与连段收招 */
    [GILB_VO_HEAVY] = {
        5, 1.00f, 0.45f, 4,
        {{CLIP_HEAVY_01, 28}, {CLIP_HEAVY_02, 28}, {CLIP_HEAVY_03, 22}, {CLIP_HEAVY_04, 22}}
    },
    /* 04 GP反击与刚气刃斩 (已按确认移除原第2条 29_上扬发力) */
    [GILB_VO_GP] = {
        8, 1.00f, 0.40f, 3,
        {{CLIP_GP_01, 40}, {CLIP_GP_02, 30}, {CLIP_GP_03, 30}}
    },
    /* 05 狩技大招与入勇气爆发 */
    [GILB_VO_ART_VALOR] = {
        9, 1.00f, 1.00f, 4,
        {{CLIP_ART_01, 28}, {CLIP_ART_02, 24}, {CLIP_ART_03, 24}, {CLIP_ART_04, 24}}
    },
    /* 06 翻滚与侧步 */
    [GILB_VO_EVADE] = {
        1, 0.80f, 0.60f, 2,
        {{CLIP_EVADE_01, 65}, {CLIP_EVADE_02, 35}}
    },
    /* 07 勇气纳刀与Y回避 */
    [GILB_VO_VALOR_EVADE] = {
        4, 1.00f, 0.50f, 2,
        {{CLIP_EVADE_02, 60}, {CLIP_EVADE_01, 40}}
    },
    /* 08a 起跳 (已按要求移除 jump_01.wav) */
    [GILB_VO_JUMP] = {
        3, 0.00f, 1.00f, 0,
        {{0, 0}}
    },
    /* 08b 空中下劈 */
    [GILB_VO_AERIAL] = {
        3, 1.00f, 0.50f, 2,
        {{CLIP_AIR_01, 55}, {CLIP_AIR_02, 45}}
    },
    /* 09a 轻受击 */
    [GILB_VO_HURT_LIGHT] = {
        10, 0.95f, 0.60f, 1,
        {{CLIP_HURT_01, 100}}
    },
    /* 09b 重受击/击飞 */
    [GILB_VO_HURT_HEAVY] = {
        10, 1.00f, 0.60f, 1,
        {{CLIP_HURT_02, 100}}
    },
    /* 10 低体力/耐力耗尽喘息 */
    [GILB_VO_BREATH] = {
        1, 0.55f, 5.00f, 2,
        {{CLIP_HURT_01, 60}, {CLIP_EVADE_02, 40}}
    },
};

/* ============================================================================
 * Internal State
 * ============================================================================ */
static CRITICAL_SECTION g_vo_lock;
static bool             g_vo_lock_init = false;
static bool             g_vo_inited    = false;
static wchar_t          g_dll_dir[MAX_PATH];
static wchar_t          g_ini_path[MAX_PATH];

static VoiceClip        g_clips[CLIP_COUNT];
static uint32_t         g_loaded_clips = 0;

/* Single-channel winmm waveOut playback */
static HWAVEOUT         g_waveout       = NULL;
static WAVEHDR          g_wavehdr;
static bool             g_hdr_prepared  = false;
static int16_t         *g_play_buf      = NULL;
static uint32_t         g_play_buf_cap  = 0;

/* Active playback tracking */
static int              g_playing_clip_id   = -1;
static int              g_playing_cat       = -1;
static int              g_playing_prio      = 0;
static double           g_play_start_sec    = 0.0;
static double           g_play_end_sec      = 0.0;
static float            g_smoothed_mouth    = 0.0f;
static double           g_last_mouth_sec    = 0.0;

/* Scheduler state */
static uint32_t         g_rng_state         = 0x9E3779B9u;
static int              g_last_clip_in_cat[GILB_VO_CAT_COUNT];
static double           g_cat_last_time[GILB_VO_CAT_COUNT];
static double           g_global_last_time  = -100.0;

/* Edge tracking from ValorLsRawState */
static bool             g_have_prev_raw     = false;
static uint32_t         g_prev_player_obj   = 0;
static uint16_t         g_prev_group        = 0;
static uint16_t         g_prev_action       = 0;
static bool             g_prev_valor_active = false;
static int32_t          g_prev_valor_gauge  = 0;
static int16_t          g_prev_hp_cur       = 0;
static int16_t          g_prev_hp_max       = 0;

/* Config persistence debounce */
static bool             g_cfg_dirty         = false;
static double           g_cfg_dirty_sec     = 0.0;

/* Telemetry */
static uint32_t         g_total_played      = 0;
static uint32_t         g_vanilla_hits      = 0;
static char             g_last_clip_name[48];
static char             g_last_reason[48];

/* ============================================================================
 * Helpers
 * ============================================================================ */
static float clampf_vo(float v, float lo, float hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

static uint32_t rng_next(void) {
    uint32_t x = g_rng_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    g_rng_state = x ? x : 0xA341316Cu;
    return g_rng_state;
}

static float rng_float01(void) {
    return (float)(rng_next() & 0x00FFFFFFu) / 16777216.0f;
}

static double host_now_sec(void) {
    static LARGE_INTEGER freq = {0};
    LARGE_INTEGER now;
    if (freq.QuadPart == 0) QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&now);
    return (double)now.QuadPart / (double)freq.QuadPart;
}

static bool load_wav_file(const wchar_t *path, VoiceClip *out) {
    HANDLE hf = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL,
                            OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hf == INVALID_HANDLE_VALUE) return false;
    DWORD file_size = GetFileSize(hf, NULL);
    if (file_size < 44 || file_size > 16u * 1024u * 1024u) {
        CloseHandle(hf);
        return false;
    }
    uint8_t *buf = (uint8_t *)malloc(file_size);
    if (!buf) { CloseHandle(hf); return false; }
    DWORD got = 0;
    BOOL ok = ReadFile(hf, buf, file_size, &got, NULL);
    CloseHandle(hf);
    if (!ok || got != file_size) { free(buf); return false; }

    if (memcmp(buf, "RIFF", 4) != 0 || memcmp(buf + 8, "WAVE", 4) != 0) {
        free(buf);
        return false;
    }

    uint16_t audio_fmt = 0, channels = 0, bits = 0;
    uint32_t sample_rate = 0;
    const uint8_t *data_ptr = NULL;
    uint32_t data_size = 0;

    uint32_t off = 12;
    while (off + 8 <= file_size) {
        uint32_t chunk_sz = 0;
        memcpy(&chunk_sz, buf + off + 4, 4);
        if (off + 8 + chunk_sz > file_size) break;
        if (memcmp(buf + off, "fmt ", 4) == 0 && chunk_sz >= 16) {
            memcpy(&audio_fmt,   buf + off + 8,  2);
            memcpy(&channels,    buf + off + 10, 2);
            memcpy(&sample_rate, buf + off + 12, 4);
            memcpy(&bits,        buf + off + 22, 2);
        } else if (memcmp(buf + off, "data", 4) == 0) {
            data_ptr  = buf + off + 8;
            data_size = chunk_sz;
        }
        off += 8 + chunk_sz + (chunk_sz & 1u);
    }

    if (audio_fmt != 1 || channels != 1 || bits != 16 || sample_rate != 48000 ||
        !data_ptr || data_size < 2) {
        free(buf);
        return false;
    }

    uint32_t n_samples = data_size / 2;
    int16_t *pcm = (int16_t *)malloc(n_samples * sizeof(int16_t));
    if (!pcm) { free(buf); return false; }
    memcpy(pcm, data_ptr, n_samples * sizeof(int16_t));
    free(buf);

    out->pcm          = pcm;
    out->num_samples  = n_samples;
    out->sample_rate  = sample_rate;
    out->duration_sec = (float)n_samples / (float)sample_rate;
    return true;
}

static bool ensure_waveout_locked(void) {
    if (g_waveout) return true;
    WAVEFORMATEX wfx;
    memset(&wfx, 0, sizeof(wfx));
    wfx.wFormatTag      = WAVE_FORMAT_PCM;
    wfx.nChannels       = 1;
    wfx.nSamplesPerSec  = 48000;
    wfx.wBitsPerSample  = 16;
    wfx.nBlockAlign     = 2;
    wfx.nAvgBytesPerSec = 48000 * 2;
    MMRESULT mr = waveOutOpen(&g_waveout, WAVE_MAPPER, &wfx, 0, 0, CALLBACK_NULL);
    return (mr == MMSYSERR_NOERROR && g_waveout != NULL);
}

static void stop_waveout_locked(void) {
    if (g_waveout) {
        waveOutReset(g_waveout);
        if (g_hdr_prepared) {
            waveOutUnprepareHeader(g_waveout, &g_wavehdr, sizeof(g_wavehdr));
            g_hdr_prepared = false;
        }
    }
    g_playing_clip_id = -1;
    g_playing_cat     = -1;
    g_playing_prio    = 0;
    g_play_end_sec    = 0.0;
}

#define VOICE_LEAD_PAD_SAMPLES  960u   /* 20ms leading silence to avoid Windows audio wake-up clipping */
#define VOICE_TAIL_PAD_SAMPLES  3840u  /* 80ms trailing silence to prevent tail cut-off */

static bool play_clip_locked(int clip_id, int cat, int prio, float volume, double now_sec, const char *reason) {
    if (clip_id < 0 || clip_id >= CLIP_COUNT) return false;
    const VoiceClip *c = &g_clips[clip_id];
    if (!c->pcm || c->num_samples == 0) return false;
    if (!ensure_waveout_locked()) return false;

    /* Preempt any previous playback cleanly */
    stop_waveout_locked();

    uint32_t total_samples = VOICE_LEAD_PAD_SAMPLES + c->num_samples + VOICE_TAIL_PAD_SAMPLES;
    if (total_samples > g_play_buf_cap) {
        int16_t *nb = (int16_t *)realloc(g_play_buf, total_samples * sizeof(int16_t));
        if (!nb) return false;
        g_play_buf     = nb;
        g_play_buf_cap = total_samples;
    }

    memset(g_play_buf, 0, VOICE_LEAD_PAD_SAMPLES * sizeof(int16_t));
    float gain = clampf_vo(volume, 0.0f, 2.0f);
    const uint32_t fade_in  = 192; /* ~4ms click-free attack */
    const uint32_t fade_out = 192; /* ~4ms click-free release */
    for (uint32_t i = 0; i < c->num_samples; ++i) {
        float s = (float)c->pcm[i] * gain;
        if (i < fade_in) s *= (float)i / (float)fade_in;
        if (c->num_samples > fade_out && i >= c->num_samples - fade_out) {
            s *= (float)(c->num_samples - i) / (float)fade_out;
        }
        /* Soft-limit above 29000 to prevent harsh digital clipping at >100% volume */
        if (s > 29000.0f)       s = 29000.0f + 3767.0f * tanhf((s - 29000.0f) / 8000.0f);
        else if (s < -29000.0f) s = -29000.0f + 3767.0f * tanhf((s + 29000.0f) / 8000.0f);
        if (s > 32767.0f) s = 32767.0f;
        if (s < -32768.0f) s = -32768.0f;
        g_play_buf[VOICE_LEAD_PAD_SAMPLES + i] = (int16_t)lrintf(s);
    }
    memset(g_play_buf + VOICE_LEAD_PAD_SAMPLES + c->num_samples, 0, VOICE_TAIL_PAD_SAMPLES * sizeof(int16_t));

    memset(&g_wavehdr, 0, sizeof(g_wavehdr));
    g_wavehdr.lpData         = (LPSTR)g_play_buf;
    g_wavehdr.dwBufferLength = total_samples * sizeof(int16_t);
    if (waveOutPrepareHeader(g_waveout, &g_wavehdr, sizeof(g_wavehdr)) != MMSYSERR_NOERROR)
        return false;
    g_hdr_prepared = true;

    if (waveOutWrite(g_waveout, &g_wavehdr, sizeof(g_wavehdr)) != MMSYSERR_NOERROR) {
        waveOutUnprepareHeader(g_waveout, &g_wavehdr, sizeof(g_wavehdr));
        g_hdr_prepared = false;
        return false;
    }

    g_playing_clip_id = clip_id;
    g_playing_cat     = cat;
    g_playing_prio    = prio;
    g_play_start_sec  = now_sec + (double)VOICE_LEAD_PAD_SAMPLES / 48000.0;
    g_play_end_sec    = now_sec + (double)total_samples / 48000.0;
    g_total_played++;
    snprintf(g_last_clip_name, sizeof(g_last_clip_name), "%s", c->filename ? c->filename : "?");
    snprintf(g_last_reason, sizeof(g_last_reason), "%s", reason ? reason : "");
    return true;
}

static bool is_playing_locked(double now_sec) {
    if (g_playing_clip_id < 0) return false;
    bool hw_done = !g_hdr_prepared || ((g_wavehdr.dwFlags & WHDR_DONE) != 0);
    if (hw_done && now_sec >= g_play_end_sec) {
        g_playing_clip_id = -1;
        g_playing_cat     = -1;
        g_playing_prio    = 0;
        return false;
    }
    return true;
}

/* Weighted random selection with strict anti-repeat (never same clip twice in a row) */
static int pick_clip_from_pool_locked(GilbertaVoiceCategory cat) {
    const CategoryPool *pool = &k_pools[cat];
    if (pool->count <= 0) return -1;
    if (pool->count == 1) return pool->entries[0].clip_id;

    int last = g_last_clip_in_cat[cat];
    int total_w = 0;
    for (int i = 0; i < pool->count; ++i) {
        if (pool->entries[i].clip_id == last) continue;
        if (!g_clips[pool->entries[i].clip_id].pcm) continue;
        total_w += pool->entries[i].weight;
    }
    if (total_w <= 0) {
        /* Fallback if only the previous clip is loaded */
        for (int i = 0; i < pool->count; ++i)
            if (g_clips[pool->entries[i].clip_id].pcm) return pool->entries[i].clip_id;
        return -1;
    }
    int r = (int)(rng_next() % (uint32_t)total_w);
    int acc = 0;
    for (int i = 0; i < pool->count; ++i) {
        if (pool->entries[i].clip_id == last) continue;
        if (!g_clips[pool->entries[i].clip_id].pcm) continue;
        acc += pool->entries[i].weight;
        if (r < acc) {
            g_last_clip_in_cat[cat] = pool->entries[i].clip_id;
            return pool->entries[i].clip_id;
        }
    }
    return pool->entries[0].clip_id;
}

static bool try_trigger_locked(const GilbertaVoiceParams *p,
                               GilbertaVoiceCategory cat,
                               int prio_override,
                               float prob_override,
                               bool bypass_global_cd,
                               double now_sec,
                               const char *reason) {
    if (!p || !p->enabled || g_loaded_clips == 0) return false;
    if (cat < 0 || cat >= GILB_VO_CAT_COUNT) return false;

    const CategoryPool *pool = &k_pools[cat];
    int prio = (prio_override > 0) ? prio_override : pool->priority;

    /* Category-level switches & cooldown tuning */
    float cat_cd = pool->base_cooldown;
    float prob   = (prob_override >= 0.0f) ? prob_override : pool->base_prob;

    switch (cat) {
        case GILB_VO_LIGHT:
        case GILB_VO_SLASH:
        case GILB_VO_HEAVY:
            prob *= clampf_vo(p->attack_prob_scale, 0.0f, 1.5f);
            cat_cd = fmaxf(0.25f, pool->base_cooldown * (clampf_vo(p->attack_cooldown_sec, 0.25f, 3.0f) / 0.35f));
            break;
        case GILB_VO_EVADE:
        case GILB_VO_VALOR_EVADE:
            prob = (cat == GILB_VO_VALOR_EVADE) ? fminf(1.0f, p->evade_prob * 1.25f) : p->evade_prob;
            cat_cd = clampf_vo(p->evade_cooldown_sec, 0.4f, 4.0f);
            break;
        case GILB_VO_GP:
        case GILB_VO_ART_VALOR:
            if (!p->gp_art_enabled) return false;
            prob = clampf_vo(p->gp_art_prob, 0.0f, 1.0f);
            bypass_global_cd = true;
            break;
        case GILB_VO_HURT_LIGHT:
        case GILB_VO_HURT_HEAVY:
            if (!p->hurt_enabled) return false;
            cat_cd = clampf_vo(p->hurt_cooldown_sec, 0.3f, 2.0f);
            bypass_global_cd = true;
            break;
        case GILB_VO_BREATH:
            if (!p->low_hp_breath_enabled) return false;
            cat_cd = clampf_vo(p->breath_cooldown_sec, 2.0f, 15.0f);
            break;
        default:
            break;
    }

    /* Priority & anti-overlap check: only allow emergency high-priority events (GP=8 / Art=9 / Hurt=10)
     * to preempt an in-flight clip so normal attacks/evades never chop each other off mid-word. */
    if (is_playing_locked(now_sec)) {
        if (prio < 8 || prio <= g_playing_prio) return false;
    }

    /* Cooldowns */
    if (!bypass_global_cd && prio <= 5) {
        double g_cd = (double)clampf_vo(p->attack_cooldown_sec, 0.25f, 3.0f);
        if (now_sec - g_global_last_time < g_cd) return false;
    }
    if (now_sec - g_cat_last_time[cat] < (double)cat_cd) return false;

    /* Probability roll */
    prob = clampf_vo(prob, 0.0f, 1.0f);
    if (prob <= 0.001f) return false;
    if (prob < 0.999f && rng_float01() > prob) return false;

    int clip_id = pick_clip_from_pool_locked(cat);
    if (clip_id < 0) return false;

    if (!play_clip_locked(clip_id, (int)cat, prio, p->volume, now_sec, reason))
        return false;

    g_cat_last_time[cat] = now_sec;
    g_global_last_time   = now_sec;
    return true;
}

/* Check if a Longsword action_id is a known heavy finisher (only used when vanilla voice fires) */
static bool is_ls_heavy_action(uint16_t action_id) {
    switch (action_id) {
        case 0x45U: case 0x46U: case 0x47U: /* Spirit III / Roundslash */
        case 0x4DU: case 0x4EU: case 0x4FU:
        case 0x56U: case 0x57U:             /* Hold-Y heavy followups */
        case 0x65U: case 0x66U: case 0x6EU: /* Valor Spirit III / Finisher */
        case 0x6FU: case 0x70U: case 0x86U:
            return true;
        default:
            return false;
    }
}

/* ============================================================================
 * Public API: Defaults & INI Persistence
 * ============================================================================ */
void gilberta_voice_params_init_defaults(GilbertaVoiceParams *p) {
    if (!p) return;
    memset(p, 0, sizeof(*p));
    p->enabled                = true;
    p->volume                 = 1.00f;

    p->attack_prob_scale      = 1.00f;
    p->attack_cooldown_sec    = 0.35f;
    p->evade_prob             = 0.80f;
    p->evade_cooldown_sec     = 0.60f;
    p->gp_art_enabled         = true;
    p->gp_art_prob            = 1.00f;
    p->hurt_enabled           = true;
    p->hurt_cooldown_sec      = 0.60f;

    p->valor_boost_enabled    = true;
    p->valor_prob_bonus       = 0.20f;
    p->blue_spirit_upgrade    = true;
    p->combo_throttle_enabled = false;
    p->low_hp_breath_enabled  = true;
    p->low_hp_threshold_pct   = 35.0f;
    p->breath_cooldown_sec    = 5.00f;

    p->lip_sync_enabled       = true;
    p->all_weapons_fallback   = true;
}

static float ini_read_float(const wchar_t *path, const wchar_t *key, float def_val) {
    wchar_t buf[64];
    DWORD n = GetPrivateProfileStringW(L"Voice", key, L"", buf, 64, path);
    if (n == 0) return def_val;
    wchar_t *end = NULL;
    float v = wcstof(buf, &end);
    return (end != buf && isfinite(v)) ? v : def_val;
}

static bool ini_read_bool(const wchar_t *path, const wchar_t *key, bool def_val) {
    UINT v = GetPrivateProfileIntW(L"Voice", key, def_val ? 1u : 0u, path);
    return v != 0;
}

static void ini_write_float(const wchar_t *path, const wchar_t *key, float v) {
    wchar_t buf[64];
    swprintf(buf, 64, L"%.3f", v);
    WritePrivateProfileStringW(L"Voice", key, buf, path);
}

static void ini_write_bool(const wchar_t *path, const wchar_t *key, bool v) {
    WritePrivateProfileStringW(L"Voice", key, v ? L"1" : L"0", path);
}

bool gilberta_voice_load_config(GilbertaVoiceParams *p) {
    if (!p || !g_ini_path[0]) return false;
    DWORD attr = GetFileAttributesW(g_ini_path);
    if (attr == INVALID_FILE_ATTRIBUTES) return false;

    p->enabled                = ini_read_bool (g_ini_path, L"enabled",                p->enabled);
    p->volume                 = clampf_vo(ini_read_float(g_ini_path, L"volume",      p->volume), 0.0f, 2.0f);
    p->attack_prob_scale      = clampf_vo(ini_read_float(g_ini_path, L"attack_prob_scale",   p->attack_prob_scale), 0.0f, 1.5f);
    p->attack_cooldown_sec    = clampf_vo(ini_read_float(g_ini_path, L"attack_cooldown_sec", p->attack_cooldown_sec), 0.25f, 3.0f);
    p->evade_prob             = clampf_vo(ini_read_float(g_ini_path, L"evade_prob",          p->evade_prob), 0.0f, 1.0f);
    p->evade_cooldown_sec     = clampf_vo(ini_read_float(g_ini_path, L"evade_cooldown_sec",  p->evade_cooldown_sec), 0.4f, 4.0f);
    p->gp_art_enabled         = ini_read_bool (g_ini_path, L"gp_art_enabled",         p->gp_art_enabled);
    p->gp_art_prob            = clampf_vo(ini_read_float(g_ini_path, L"gp_art_prob",  p->gp_art_prob), 0.0f, 1.0f);
    p->hurt_enabled           = ini_read_bool (g_ini_path, L"hurt_enabled",           p->hurt_enabled);
    p->hurt_cooldown_sec      = clampf_vo(ini_read_float(g_ini_path, L"hurt_cooldown_sec", p->hurt_cooldown_sec), 0.3f, 2.0f);

    p->valor_boost_enabled    = ini_read_bool (g_ini_path, L"valor_boost_enabled",    p->valor_boost_enabled);
    p->valor_prob_bonus       = clampf_vo(ini_read_float(g_ini_path, L"valor_prob_bonus", p->valor_prob_bonus), 0.0f, 0.5f);
    p->blue_spirit_upgrade    = ini_read_bool (g_ini_path, L"blue_spirit_upgrade",    p->blue_spirit_upgrade);
    p->combo_throttle_enabled = ini_read_bool (g_ini_path, L"combo_throttle_enabled", p->combo_throttle_enabled);
    p->low_hp_breath_enabled  = ini_read_bool (g_ini_path, L"low_hp_breath_enabled",  p->low_hp_breath_enabled);
    p->low_hp_threshold_pct   = clampf_vo(ini_read_float(g_ini_path, L"low_hp_threshold_pct", p->low_hp_threshold_pct), 15.0f, 50.0f);
    p->breath_cooldown_sec    = clampf_vo(ini_read_float(g_ini_path, L"breath_cooldown_sec",  p->breath_cooldown_sec), 3.0f, 12.0f);

    p->lip_sync_enabled       = ini_read_bool (g_ini_path, L"lip_sync_enabled",       p->lip_sync_enabled);
    p->all_weapons_fallback   = ini_read_bool (g_ini_path, L"all_weapons_fallback",   p->all_weapons_fallback);
    return true;
}

bool gilberta_voice_save_config(const GilbertaVoiceParams *p) {
    if (!p || !g_ini_path[0]) return false;
    ini_write_bool (g_ini_path, L"enabled",                p->enabled);
    ini_write_float(g_ini_path, L"volume",                 p->volume);
    ini_write_float(g_ini_path, L"attack_prob_scale",      p->attack_prob_scale);
    ini_write_float(g_ini_path, L"attack_cooldown_sec",    p->attack_cooldown_sec);
    ini_write_float(g_ini_path, L"evade_prob",             p->evade_prob);
    ini_write_float(g_ini_path, L"evade_cooldown_sec",     p->evade_cooldown_sec);
    ini_write_bool (g_ini_path, L"gp_art_enabled",         p->gp_art_enabled);
    ini_write_float(g_ini_path, L"gp_art_prob",            p->gp_art_prob);
    ini_write_bool (g_ini_path, L"hurt_enabled",           p->hurt_enabled);
    ini_write_float(g_ini_path, L"hurt_cooldown_sec",      p->hurt_cooldown_sec);

    ini_write_bool (g_ini_path, L"valor_boost_enabled",    p->valor_boost_enabled);
    ini_write_float(g_ini_path, L"valor_prob_bonus",       p->valor_prob_bonus);
    ini_write_bool (g_ini_path, L"blue_spirit_upgrade",    p->blue_spirit_upgrade);
    ini_write_bool (g_ini_path, L"combo_throttle_enabled", p->combo_throttle_enabled);
    ini_write_bool (g_ini_path, L"low_hp_breath_enabled",  p->low_hp_breath_enabled);
    ini_write_float(g_ini_path, L"low_hp_threshold_pct",   p->low_hp_threshold_pct);
    ini_write_float(g_ini_path, L"breath_cooldown_sec",    p->breath_cooldown_sec);

    ini_write_bool (g_ini_path, L"lip_sync_enabled",       p->lip_sync_enabled);
    ini_write_bool (g_ini_path, L"all_weapons_fallback",   p->all_weapons_fallback);
    g_cfg_dirty = false;
    return true;
}

void gilberta_voice_mark_config_dirty(void) {
    g_cfg_dirty     = true;
    g_cfg_dirty_sec = host_now_sec();
}

/* ============================================================================
 * Lifecycle
 * ============================================================================ */
static bool scan_mods_for_voices_dir(const wchar_t *mods_parent, wchar_t *out_dir, size_t out_cap) {
    wchar_t pattern[1024];
    if (_snwprintf(pattern, 1024, L"%ls\\*", mods_parent) <= 0) return false;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) return false;
    bool found = false;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
        if (fd.cFileName[0] == L'.' && (fd.cFileName[1] == L'\0' || (fd.cFileName[1] == L'.' && fd.cFileName[2] == L'\0'))) continue;
        int len = _snwprintf(out_dir, out_cap, L"%ls\\%ls\\romfs\\nativeNX\\gilberta\\voices", mods_parent, fd.cFileName);
        if (len > 0 && (size_t)len < out_cap) {
            DWORD attr = GetFileAttributesW(out_dir);
            if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY)) {
                found = true;
                break;
            }
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return found;
}

static bool try_game_root_for_voices(const wchar_t *game_root, wchar_t *out_dir, size_t out_cap) {
    if (!game_root || !game_root[0]) return false;
    wchar_t scan_dir[1024];
    if (_snwprintf(scan_dir, 1024, L"%ls\\mods\\MHGU_Wardrobe_Forge\\romfs\\nativeNX\\skin\\mods", game_root) > 0 &&
        scan_mods_for_voices_dir(scan_dir, out_dir, out_cap)) {
        return true;
    }
    if (_snwprintf(scan_dir, 1024, L"%ls\\mods", game_root) > 0 &&
        scan_mods_for_voices_dir(scan_dir, out_dir, out_cap)) {
        return true;
    }
    return false;
}

static bool resolve_voices_dir(const wchar_t *dll_dir, wchar_t *out_dir, size_t out_cap) {
    /* 1. Derive game root from dll_dir (<game_root>\engine_modules\GilbertaEndfield) */
    if (dll_dir && dll_dir[0]) {
        wchar_t root[1024];
        wcsncpy(root, dll_dir, 1023);
        root[1023] = L'\0';
        wchar_t *s1 = wcsrchr(root, L'\\');
        if (s1) {
            *s1 = L'\0';
            wchar_t *s2 = wcsrchr(root, L'\\');
            if (s2) {
                *s2 = L'\0';
                if (try_game_root_for_voices(root, out_dir, out_cap)) return true;
            }
        }
    }
    /* 2. Derive game root from exe path (handles both <root>\mhgurecomp.exe and <root>\runtime\mhgurecomp.exe) */
    wchar_t exe_root[1024];
    DWORD en = GetModuleFileNameW(NULL, exe_root, 1024);
    if (en > 0 && en < 1024) {
        wchar_t *slash = wcsrchr(exe_root, L'\\');
        if (slash) {
            *slash = L'\0';
            if (try_game_root_for_voices(exe_root, out_dir, out_cap)) return true;
            wchar_t *parent = wcsrchr(exe_root, L'\\');
            if (parent) {
                *parent = L'\0';
                if (try_game_root_for_voices(exe_root, out_dir, out_cap)) return true;
            }
        }
    }
    /* 3. Current working directory */
    wchar_t cwd[1024];
    DWORD cn = GetCurrentDirectoryW(1024, cwd);
    if (cn > 0 && cn < 1024) {
        if (try_game_root_for_voices(cwd, out_dir, out_cap)) return true;
    }
    /* 4. Legacy fallback: beside DLL */
    if (dll_dir && dll_dir[0]) {
        int len = _snwprintf(out_dir, out_cap, L"%ls\\voices", dll_dir);
        if (len > 0 && (size_t)len < out_cap) {
            DWORD attr = GetFileAttributesW(out_dir);
            if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY)) {
                return true;
            }
        }
    }
    return false;
}

bool gilberta_voice_init(const wchar_t *dll_dir) {
    if (!g_vo_lock_init) {
        InitializeCriticalSection(&g_vo_lock);
        g_vo_lock_init = true;
    }
    EnterCriticalSection(&g_vo_lock);
    if (g_vo_inited) {
        LeaveCriticalSection(&g_vo_lock);
        return true;
    }

    memset(g_clips, 0, sizeof(g_clips));
    for (int i = 0; i < GILB_VO_CAT_COUNT; ++i) {
        g_last_clip_in_cat[i] = -1;
        g_cat_last_time[i]    = -100.0;
    }
    g_rng_state = (uint32_t)GetTickCount() ^ 0x51A7F3C1u;

    g_dll_dir[0] = L'\0';
    g_ini_path[0] = L'\0';
    if (dll_dir && dll_dir[0]) {
        wcsncpy(g_dll_dir, dll_dir, MAX_PATH - 1);
        g_dll_dir[MAX_PATH - 1] = L'\0';
        swprintf(g_ini_path, MAX_PATH, L"%ls\\gilberta_voice.ini", g_dll_dir);
    }

    wchar_t voices_dir[1024];
    bool has_voices_dir = resolve_voices_dir(g_dll_dir, voices_dir, 1024);

    g_loaded_clips = 0;
    for (int i = 0; i < CLIP_COUNT; ++i) {
        g_clips[i].filename = k_clip_names[i];
        if (!has_voices_dir) continue;
        wchar_t path[1024];
        if (_snwprintf(path, 1024, L"%ls\\%hs", voices_dir, k_clip_names[i]) > 0 &&
            load_wav_file(path, &g_clips[i])) {
            g_loaded_clips++;
        }
    }

    ensure_waveout_locked();
    g_vo_inited = true;
    LeaveCriticalSection(&g_vo_lock);
    return g_loaded_clips > 0;
}

void gilberta_voice_shutdown(void) {
    if (!g_vo_lock_init) return;
    EnterCriticalSection(&g_vo_lock);
    stop_waveout_locked();
    if (g_waveout) {
        waveOutClose(g_waveout);
        g_waveout = NULL;
    }
    if (g_play_buf) {
        free(g_play_buf);
        g_play_buf     = NULL;
        g_play_buf_cap = 0;
    }
    for (int i = 0; i < CLIP_COUNT; ++i) {
        if (g_clips[i].pcm) {
            free(g_clips[i].pcm);
            g_clips[i].pcm = NULL;
        }
    }
    g_loaded_clips = 0;
    g_vo_inited    = false;
    LeaveCriticalSection(&g_vo_lock);
    DeleteCriticalSection(&g_vo_lock);
    g_vo_lock_init = false;
}

/* ============================================================================
 * Per-frame Combat State Update
 * ============================================================================ */
void gilberta_voice_update(const GilbertaVoiceParams *p,
                           bool skin_active,
                           const struct ValorLsRawState *raw,
                           double now_sec) {
    if (!g_vo_lock_init || !g_vo_inited || !p) return;

    EnterCriticalSection(&g_vo_lock);

    /* Debounced INI auto-save (keeps F9 toggle persistence working) */
    if (g_cfg_dirty && (now_sec - g_cfg_dirty_sec) >= 0.60) {
        gilberta_voice_save_config(p);
    }

    if (!skin_active || !p->enabled || !raw || !raw->valid) {
        g_have_prev_raw = false;
        if ((!skin_active || !p->enabled) && g_playing_clip_id >= 0) {
            stop_waveout_locked();
            g_playing_clip_id = -1;
            g_playing_prio = 0;
        }
        LeaveCriticalSection(&g_vo_lock);
        return;
    }
    if (!g_have_prev_raw || g_prev_player_obj != raw->player_obj) {
        g_have_prev_raw = true;
        g_prev_player_obj = raw->player_obj;
        g_prev_group = raw->action_group;
        g_prev_action = raw->action_id;
        g_prev_valor_active = raw->valor_active;
        g_prev_hp_cur = raw->hp_cur;
        g_prev_hp_max = raw->hp_max;
        g_prev_valor_gauge = raw->valor_gauge;
        LeaveCriticalSection(&g_vo_lock);
        return;
    }
    bool entered = raw->action_group != g_prev_group || raw->action_id != g_prev_action;
    if (raw->hp_cur > 0 && raw->hp_cur < g_prev_hp_cur && raw->hp_max == g_prev_hp_max) {
        try_trigger_locked(p, GILB_VO_HURT_LIGHT, 0, -1.0f, true, now_sec, "hp_loss");
    } else if (p->valor_boost_enabled && raw->valor_active && !g_prev_valor_active) {
        try_trigger_locked(p, GILB_VO_ART_VALOR, 0, -1.0f, true, now_sec, "valor_enter");
    } else if (entered && raw->weapon_type == 7u && raw->action_group == VALOR_ACTION_GROUP_LS) {
        GilbertaVoiceCategory cat = GILB_VO_SLASH;
        if (raw->is_valor_longsword &&
            (raw->action_id == 0x6CU || raw->action_id == 0x6DU)) {
            cat = GILB_VO_GP;
        } else if (raw->action_id == 0x36U ||
                   (raw->action_id >= 0x37U && raw->action_id <= 0x39U) ||
                   raw->action_id == 0x3CU || raw->action_id == 0x3DU ||
                   raw->action_id == 0x5AU) {
            cat = GILB_VO_ART_VALOR;
        } else if (is_ls_heavy_action(raw->action_id)) {
            cat = GILB_VO_HEAVY;
        }
        try_trigger_locked(p, cat, 0, -1.0f, false, now_sec, "ls_action");
    } else if (entered && raw->is_valor_longsword &&
               raw->action_group == VALOR_ACTION_GROUP_COMMON) {
        if (raw->action_id == 0x116U)
            try_trigger_locked(p, GILB_VO_VALOR_EVADE, 0, -1.0f, false, now_sec, "valor_evade");
    }
    if (p->low_hp_breath_enabled && raw->hp_max > 0 &&
        100.0f * raw->hp_cur / raw->hp_max <= p->low_hp_threshold_pct)
        try_trigger_locked(p, GILB_VO_BREATH, 0, -1.0f, false, now_sec, "low_hp");
    g_prev_group = raw->action_group;
    g_prev_action = raw->action_id;
    g_prev_valor_active = raw->valor_active;
    g_prev_hp_cur = raw->hp_cur;
    g_prev_hp_max = raw->hp_max;
    g_prev_valor_gauge = raw->valor_gauge;
    LeaveCriticalSection(&g_vo_lock);
}

/* ============================================================================
 * Vanilla sound\se\pl\vo\ Intercept Handler (Retired — Native 01.arc Mode)
 * ============================================================================ */
void gilberta_voice_on_vanilla_event(const GilbertaVoiceParams *p,
                                     bool skin_active,
                                     const struct ValorLsRawState *raw,
                                     const char *vanilla_path,
                                     uint32_t vanilla_dur_ms,
                                     double now_sec) {
    (void)vanilla_dur_ms;
    if (!g_vo_lock_init || !g_vo_inited || !p || !p->enabled ||
        !skin_active || !raw || !raw->valid || !vanilla_path) return;
    EnterCriticalSection(&g_vo_lock);
    ++g_vanilla_hits;
    /* Longsword transitions are handled by update; use the guest cue for other weapons. */
    if (p->all_weapons_fallback && raw->weapon_type != 7u &&
        strcmp(vanilla_path, "local_vo") == 0)
        try_trigger_locked(p, GILB_VO_SLASH, 0, -1.0f, false, now_sec, "local_vo");
    LeaveCriticalSection(&g_vo_lock);
}

/* ============================================================================
 * Manual Preview & Real-time Lip-Sync Envelope
 * ============================================================================ */
void gilberta_voice_play_preview(const GilbertaVoiceParams *p, int category_or_neg1) {
    if (!g_vo_lock_init || !g_vo_inited || !p) return;
    EnterCriticalSection(&g_vo_lock);
    GilbertaVoiceCategory cat = (category_or_neg1 >= 0 && category_or_neg1 < GILB_VO_CAT_COUNT)
                                ? (GilbertaVoiceCategory)category_or_neg1
                                : GILB_VO_GP;
    int clip_id = pick_clip_from_pool_locked(cat);
    if (clip_id >= 0) {
        play_clip_locked(clip_id, (int)cat, 10, p->volume, host_now_sec(), "manual_preview");
    }
    LeaveCriticalSection(&g_vo_lock);
}

float gilberta_voice_get_mouth_open(const GilbertaVoiceParams *p, double now_sec) {
    if (!g_vo_lock_init || !g_vo_inited || !p || !p->enabled || !p->lip_sync_enabled) {
        g_smoothed_mouth = 0.0f;
        return 0.0f;
    }

    EnterCriticalSection(&g_vo_lock);
    float target = 0.0f;
    if (is_playing_locked(now_sec) && g_playing_clip_id >= 0 && g_playing_clip_id < CLIP_COUNT) {
        const VoiceClip *c = &g_clips[g_playing_clip_id];
        double elapsed = now_sec - g_play_start_sec;
        if (c->pcm && elapsed >= 0.0 && elapsed < (double)c->duration_sec) {
            uint32_t center = (uint32_t)(elapsed * (double)c->sample_rate);
            uint32_t half_w = 600; /* ~25ms RMS window */
            uint32_t s0 = (center > half_w) ? (center - half_w) : 0;
            uint32_t s1 = center + half_w;
            if (s1 > c->num_samples) s1 = c->num_samples;
            double sum_sq = 0.0;
            uint32_t n = (s1 > s0) ? (s1 - s0) : 0;
            for (uint32_t i = s0; i < s1; ++i) {
                double v = (double)c->pcm[i] / 32768.0;
                sum_sq += v * v;
            }
            if (n > 0) {
                float rms = (float)sqrt(sum_sq / (double)n);
                /* Map normalized RMS (~0.02..0.28) smoothly into jawOpen [0.0..0.82] */
                target = clampf_vo((rms - 0.015f) * 3.4f, 0.0f, 0.82f);
            }
        }
    }

    float dt = (g_last_mouth_sec > 0.0 && now_sec > g_last_mouth_sec)
               ? (float)(now_sec - g_last_mouth_sec) : (1.0f / 60.0f);
    if (dt > 0.1f) dt = 0.1f;
    g_last_mouth_sec = now_sec;

    /* Fast open (22/s), smooth close (14/s) */
    float rate = (target > g_smoothed_mouth) ? 22.0f : 14.0f;
    float alpha = 1.0f - expf(-rate * dt);
    g_smoothed_mouth += alpha * (target - g_smoothed_mouth);
    if (g_smoothed_mouth < 0.004f) g_smoothed_mouth = 0.0f;
    float out = g_smoothed_mouth;
    LeaveCriticalSection(&g_vo_lock);
    return out;
}

void gilberta_voice_get_telemetry(GilbertaVoiceTelemetry *out) {
    if (!out) return;
    memset(out, 0, sizeof(*out));
    if (!g_vo_lock_init) return;
    EnterCriticalSection(&g_vo_lock);
    out->initialized         = g_vo_inited;
    out->audio_device_ok     = (g_waveout != NULL);
    out->playing             = is_playing_locked(host_now_sec());
    out->loaded_clips        = g_loaded_clips;
    out->total_played        = g_total_played;
    out->vanilla_intercepted = g_vanilla_hits;
    out->current_category    = g_playing_cat;
    out->current_priority    = g_playing_prio;
    out->mouth_open          = g_smoothed_mouth;
    snprintf(out->last_clip_name, sizeof(out->last_clip_name), "%s", g_last_clip_name);
    snprintf(out->last_reason, sizeof(out->last_reason), "%s", g_last_reason);
    LeaveCriticalSection(&g_vo_lock);
}
