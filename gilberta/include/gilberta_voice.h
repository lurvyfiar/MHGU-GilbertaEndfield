#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct ValorLsRawState;

/* ============================================================================
 * Gilberta Endfield Independent Voice Engine (MHGU 1.4.0)
 *   - 26 loudness-normalized 48kHz 16-bit mono WAV clips
 *   - Power-scaled 10-tier pools + weighted no-repeat RNG
 *   - Global & per-category cooldowns + single-channel priority preemption
 *   - Valor state boost, Blue-spirit upgrade, Combo throttle, Low-HP/Stamina breath
 *   - Real-time audio RMS envelope for 52-ARKit jawOpen lip-sync
 *   - Automatic INI persistence alongside GilbertaEndfield.dll
 * ============================================================================ */

typedef enum GilbertaVoiceCategory {
    GILB_VO_LIGHT       = 0,  /* 01 轻击与突刺 (prio 2) */
    GILB_VO_SLASH       = 1,  /* 02 挥斩与追击 (prio 3) */
    GILB_VO_HEAVY       = 2,  /* 03 重击与连段收招 (prio 5) */
    GILB_VO_GP          = 3,  /* 04 GP反击与刚气刃斩 (prio 8) */
    GILB_VO_ART_VALOR   = 4,  /* 05 狩技大招与入勇气爆发 (prio 9) */
    GILB_VO_EVADE       = 5,  /* 06 翻滚与侧步 (prio 1) */
    GILB_VO_VALOR_EVADE = 6,  /* 07 勇气纳刀与Y回避 (prio 4) */
    GILB_VO_JUMP        = 7,  /* 08a 起跳 (prio 3) */
    GILB_VO_AERIAL      = 8,  /* 08b 空中下劈 (prio 3) */
    GILB_VO_HURT_LIGHT  = 9,  /* 09a 轻受击 (prio 10) */
    GILB_VO_HURT_HEAVY  = 10, /* 09b 重受击/击飞 (prio 10) */
    GILB_VO_BREATH      = 11, /* 10 低体力/耐力耗尽喘息 (prio 1) */
    GILB_VO_CAT_COUNT   = 12
} GilbertaVoiceCategory;

typedef struct GilbertaVoiceParams {
    bool  enabled;                 /* Master switch (only active when Gilberta skin active) */
    float volume;                  /* 0.0 .. 2.0 (default 1.0) */

    /* Category probability / cooldown controls */
    float attack_prob_scale;       /* Multiplier on 01/02/03 attack probs (0.0 .. 1.5, default 1.0) */
    float attack_cooldown_sec;     /* Global & attack cooldown base (0.25 .. 3.0, default 0.55) */
    float evade_prob;              /* 06/07 evade prob scale (0.0 .. 1.0, default 0.35) */
    float evade_cooldown_sec;      /* 06/07 cooldown (0.4 .. 4.0, default 1.60) */
    bool  gp_art_enabled;          /* Enable 04 GP & 05 Art/Valor burst */
    float gp_art_prob;             /* 04/05 trigger prob (0.0 .. 1.0, default 1.0) */
    bool  hurt_enabled;            /* Enable 09 hurt/knockback */
    float hurt_cooldown_sec;       /* 09 cooldown (0.3 .. 2.0, default 0.80) */

    /* Dynamic combat state linkages */
    bool  valor_boost_enabled;     /* Boost attack voice prob in Valor state + burst yell on entry */
    float valor_prob_bonus;        /* Additive prob bonus in Valor (0.0 .. 0.5, default 0.20) */
    bool  blue_spirit_upgrade;     /* In Valor blue spirit (lvl 4), slash can upgrade to heavy pool */
    bool  combo_throttle_enabled;  /* Suppress mid-combo chatter, favor opener & finisher */
    bool  low_hp_breath_enabled;   /* Panting when HP <= threshold or stamina exhausted */
    float low_hp_threshold_pct;    /* 15.0 .. 50.0 (default 35.0%) */
    float breath_cooldown_sec;     /* 3.0 .. 12.0 (default 5.0s) */

    /* Integration options */
    bool  lip_sync_enabled;        /* Drive jawOpen ARKit shapekey from live voice RMS */
    bool  all_weapons_fallback;    /* Map vanilla sound\se\pl\vo\ events for non-LS weapons */
} GilbertaVoiceParams;

typedef struct GilbertaVoiceTelemetry {
    bool     initialized;
    bool     audio_device_ok;
    bool     playing;
    uint32_t loaded_clips;
    uint32_t total_played;
    uint32_t vanilla_intercepted;
    int      current_category;
    int      current_priority;
    float    mouth_open;           /* 0.0 .. 0.85 live jawOpen envelope */
    char     last_clip_name[48];
    char     last_reason[48];
} GilbertaVoiceTelemetry;

/* Lifecycle */
void gilberta_voice_params_init_defaults(GilbertaVoiceParams *p);
bool gilberta_voice_init(const wchar_t *dll_dir);
void gilberta_voice_shutdown(void);

/* INI persistence (auto-saved alongside GilbertaEndfield.dll) */
bool gilberta_voice_load_config(GilbertaVoiceParams *p);
bool gilberta_voice_save_config(const GilbertaVoiceParams *p);
void gilberta_voice_mark_config_dirty(void);

/* Per-frame update & event ingestion */
void gilberta_voice_update(const GilbertaVoiceParams *p,
                           bool skin_active,
                           const struct ValorLsRawState *raw,
                           double now_sec);

/* Called when Guest NRO intercepts a vanilla sound\se\pl\vo\ play_source call */
void gilberta_voice_on_vanilla_event(const GilbertaVoiceParams *p,
                                     bool skin_active,
                                     const struct ValorLsRawState *raw,
                                     const char *vanilla_path,
                                     uint32_t vanilla_dur_ms,
                                     double now_sec);

/* Manual preview trigger from F9 / '+' MOD menu */
void gilberta_voice_play_preview(const GilbertaVoiceParams *p, int category_or_neg1);

/* Real-time lip-sync envelope (0.0 .. 0.85) for ef_expressions() jawOpen */
float gilberta_voice_get_mouth_open(const GilbertaVoiceParams *p, double now_sec);

/* Read-only telemetry */
void gilberta_voice_get_telemetry(GilbertaVoiceTelemetry *out);

#ifdef __cplusplus
}
#endif
