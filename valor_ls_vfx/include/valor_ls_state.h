#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ============================================================================
 * Valor Longsword x Gilberta VFX v2 — Verified MHGU 1.4.0 State & Offset Contract
 *
 * All offsets verified via static ARM32 disassembly of main_image.bin (MHGU 1.4.0)
 * and w07_m5.arc command tables:
 *   - Longsword weapon ID = 7 (w07; NOT w03 which is Lance)
 *   - Valor/Brave style   = 5 (NOT 4)
 *   - Longsword vtable    = MAIN_BASE + 0x174CF64
 *   - Brave Sheath (LS)   = group 1, 0x114 (start), 0x115 (hold), 0x116 (Y-evade),
 *                           0x117 (stamina exit), 0x118 (normal end)
 *   - Hold-Y Follow-up    = prev (1, 0x115) -> (0x10, 0x56/0x57/0x63..0x66/0x86)
 * ============================================================================ */

#define VALOR_MHGU_MAIN_BASE             0x00200000U
#define VALOR_MHGU_S_PLAYER_OFF          0x01885B58U
#define VALOR_MHGU_LOCAL_SLOT_MGR_OFF    0x0188CA48U
#define VALOR_MHGU_LS_VTABLE_OFF         0x0174CF64U

/* Verified uPlayer offsets */
#define VALOR_OFF_VTABLE                 0x0000U /* u32 guest ptr */
#define VALOR_OFF_ACTION_PHASE           0x0005U /* u8 */
#define VALOR_OFF_ACTION_SUBFLAG         0x0006U /* u8 (sheath input/exit helper) */
#define VALOR_OFF_WORLD_POS              0x0040U /* float[3] (true feet/ground world pos) */
#define VALOR_OFF_RAW_ANIM_ID            0x04B4U /* u16 */
#define VALOR_OFF_ANIM_FRAME             0x0500U /* f32 */
#define VALOR_OFF_ANIM_END_FRAME         0x0504U /* f32 */
#define VALOR_OFF_EQUIP_INFO_PTR         0x13C4U /* u32 guest ptr -> E */
#define VALOR_OFF_HP_CUR                 0x13D6U /* i16 */
#define VALOR_OFF_HP_MAX                 0x13D8U /* i16 */
#define VALOR_OFF_HP_RED                 0x13DAU /* i16 */
#define VALOR_OFF_ACTION_GROUP           0x2506U /* u16 (1=common, 0x10=LS) */
#define VALOR_OFF_PREV_ACTION_GROUP      0x2508U /* u16 */
#define VALOR_OFF_ACTION_ID              0x250AU /* u16 */
#define VALOR_OFF_PREV_ACTION_ID         0x250CU /* u16 */
#define VALOR_OFF_ACTION_FLAGS           0x2510U /* u32 (&0x10 = GP guard window) */
#define VALOR_OFF_PREV_ACTION_FLAGS      0x2518U /* u32 */
#define VALOR_OFF_ACTION_TEMP_TIMER      0x2528U /* f32 */
#define VALOR_OFF_ACTION_ELAPSED         0x2534U /* f32 */
#define VALOR_OFF_PREV_ACTION_ELAPSED    0x2538U /* f32 */
#define VALOR_OFF_VALOR_FLAG_BYTE        0x274AU /* u8  (&0x40 = valor active) */
#define VALOR_OFF_SPIRIT_GAUGE           0x2780U /* i32 (0..100) */
#define VALOR_OFF_VALOR_GAUGE            0x2790U /* i32 (0..1000) */
#define VALOR_OFF_VALOR_DECAY_TIMER      0x27DCU /* f32 (resets to 60.0 on hit) */
#define VALOR_OFF_VALOR_DELAY_TIMER      0x27E0U /* f32 */
#define VALOR_OFF_VALOR_CACHE_CUR        0x2844U /* u32 (&0x40000 = cached active) */
#define VALOR_OFF_VALOR_CACHE_PREV       0x284CU /* u32 (&0x40000 = prev active) */
#define VALOR_OFF_HURT_SOURCE            0x3256U /* u8  */
#define VALOR_OFF_SPIRIT_TIMER           0x332CU /* f32 */
#define VALOR_OFF_SPIRIT_LEVEL           0x3330U /* i32 (0..3 normal, 4=valor blue) */
#define VALOR_OFF_SPIRIT_FULL_TIMER      0x3334U /* f32 */
#define VALOR_OFF_HIT_FLAG_333C          0x333CU /* u8  */
#define VALOR_OFF_HIT_FLAG_333D          0x333DU /* u8  */

/* Equip info E offsets */
#define VALOR_EQUIP_OFF_WEAPON_TYPE      0x04D4U /* u8 (7 = Longsword) */
#define VALOR_EQUIP_OFF_HUNTING_STYLE    0x04D9U /* u8 (5 = Valor/Brave) */

#define VALOR_WEAPON_LONGSWORD           7U
#define VALOR_STYLE_BRAVE                5U
#define VALOR_ACTION_GROUP_COMMON        0x0001U
#define VALOR_ACTION_GROUP_LS            0x0010U
#define VALOR_SPIRIT_LEVEL_BLUE          4

/* 44 samples * ~0.42s trail gives full vanilla-length Longsword arc */
#define VALOR_BLADE_CURVE_MAX            8
#define VALOR_SLASH_TRAIL_MAX            44
#define VALOR_PROBE_LOG_MAX              120

/* Burst L1..L8 layer mask bits */
#define VALOR_BURST_LAYER_L1_STAR        (1U << 0)
#define VALOR_BURST_LAYER_L2_FIELD       (1U << 1)
#define VALOR_BURST_LAYER_L3_RING        (1U << 2)
#define VALOR_BURST_LAYER_L4_SPIKES      (1U << 3)
#define VALOR_BURST_LAYER_L5_MIST        (1U << 4)
#define VALOR_BURST_LAYER_L6_DUST        (1U << 5)
#define VALOR_BURST_LAYER_L7_ORBS        (1U << 6)
#define VALOR_BURST_LAYER_L8_LIGHT       (1U << 7)
#define VALOR_BURST_LAYERS_ALL           0xFFU

typedef bool (*ValorGuestReadFn)(uint32_t guest_addr, void *dst, size_t size, void *user);

/* User-tunable parameters exposed in ImGui (bound to GilbertaEndfield skin) */
typedef struct ValorLsParams {
    bool  master_enabled;           /* Master switch (only runs when Gilberta skin is enabled) */
    bool  require_valor_ls;         /* True: require weapon==7 && style==5 && LS vtable */

    /* Individual toggles for all 7 effects */
    bool  fx_burst_enabled;         /* 1. Enter Valor Mode (8-layer Plunge Burst) */
    bool  fx_skirt_lattice_enabled; /* 2. Valor Skirt golden-orange triangular lattice (below pelvis) */
    bool  fx_slash_ribbon_enabled;  /* 3. Valor Slash full-sweep ~210 deg mint-white blade arc */
    bool  fx_blade_aura_enabled;    /* 4. Valor Blade mint-cyan aura along skinned blade curve */
    bool  fx_gp_ribbon_enabled;     /* 5. GP Success bold orbiting cyan-white silk ribbons */
    bool  fx_sheath_spiral_enabled; /* 6. Hold-Y Brave Sheath airy 3-ring wind vortex + motes */
    bool  fx_body_contour_enabled;  /* 7. Hold-Y Follow-up / Y-Evade 2D Billboard contour ring */

    /* Visual tuning */
    float global_intensity;         /* Default 1.0 */
    float burst_scale;              /* Default 1.0 */
    float burst_duration;           /* Default 1.35s (split Valor rhythm; 2.00s in mode 1) */
    int   burst_time_mode;          /* 0 = Valor split 1.35s, 1 = Full 2.00s */
    uint8_t burst_layer_mask;       /* Bitmask L1..L8 (default 0xFF) */

    float skirt_intensity;          /* Default 1.0 */
    float slash_intensity;          /* Default 1.0 */
    float slash_blade_length;       /* World cm from hilt to tip (default 240.0 cm, LS median 246 cm) */
    float slash_blade_hilt_offset;  /* Offset along +Z blade axis (default 10.0 cm) */
    float blade_aura_intensity;     /* Default 1.0 */
    float gp_ribbon_duration;       /* Default 1.15s */
    float gp_ribbon_radius;         /* Default 118.0 cm */
    float sheath_intensity;         /* Default 0.90 */
    float contour_duration;         /* Default 0.72s (Hold-Y attack / Y-evade 2D contour ring) */
    float contour_intensity;        /* Default 1.0 */

    /* Palette (default Gilberta mint cyan #5CF2E8 + ice white #E0FFFC) */
    float cyan_color[3];
    float core_color[3];
    float skirt_gold_color[3];
    float skirt_orange_color[3];

    /* Debug / Live memory probe / Burst timeline inspector */
    bool  show_memory_probe;
    bool  include_sheath_leadin;    /* Also fade in during 0x114 lead-in */
    bool  contour_on_attack_hit;    /* Trigger Effect 7 on Hold-Y follow-up attack (0x115 -> LS attack) */
    bool  contour_on_hurt;          /* Trigger Effect 7 on Y-Evade (0x115 -> 0x116) */
    bool  debug_burst_loop;         /* Loop Valor Burst continuously for tuning */
    bool  debug_burst_scrub_enabled;/* Override burst timer with debug_burst_scrub_t */
    float debug_burst_scrub_t;      /* Manual timeline scrub in seconds (0.0 .. 2.0) */
} ValorLsParams;

/* Raw snapshot read from MHGU guest memory */
typedef struct ValorLsRawState {
    bool     valid;
    uint32_t player_obj;
    uint32_t vtable;
    uint32_t equip_ptr;
    uint8_t  weapon_type;
    uint8_t  hunting_style;
    bool     is_valor_longsword;

    float    world_pos[3];          /* True feet/ground position (uPlayer + 0x40) */
    int32_t  valor_gauge;
    bool     valor_active;
    bool     valor_cache_cur;
    bool     valor_cache_prev;
    float    valor_decay_timer;
    float    valor_delay_timer;

    uint16_t action_group;
    uint16_t prev_action_group;
    uint16_t action_id;
    uint16_t prev_action_id;
    uint8_t  action_phase;
    uint8_t  action_subflag;
    uint32_t action_flags;
    uint32_t prev_action_flags;
    float    action_temp_timer;
    float    action_elapsed;
    float    prev_action_elapsed;

    uint16_t raw_anim_id;
    uint16_t logical_anim_id;
    float    anim_frame;
    float    anim_end_frame;

    int16_t  hp_cur;
    int16_t  hp_max;
    int16_t  hp_red;
    uint8_t  hurt_source;

    int32_t  spirit_gauge;
    int32_t  spirit_level;
    float    spirit_timer;
    float    spirit_full_timer;
    uint8_t  hit_flag_333c;
    uint8_t  hit_flag_333d;
} ValorLsRawState;

/* Per-sample slash trail mode flags (allows solo non-Valor Y-contour or Valor stacked!) */
#define VALOR_SLASH_FLAG_VALOR           (1U << 0)
#define VALOR_SLASH_FLAG_Y_CONTOUR       (1U << 1)

typedef struct ValorSlashSample {
    float   hilt[3];
    float   tip[3];
    float   age;
    float   speed;
    bool    valid;
    uint8_t flags;
} ValorSlashSample;

typedef struct ValorProbeEntry {
    float    timestamp_sec;
    char     event_tag[24];
    uint16_t group;
    uint16_t action_id;
    uint16_t prev_action_id;
    int32_t  valor_gauge;
    int32_t  spirit_gauge;
    int32_t  spirit_level;
    int16_t  hp_cur;
    uint8_t  valor_active;
} ValorProbeEntry;

    /* Live runtime state machine driving all 7 effects */
typedef struct ValorLsRuntime {
    ValorLsRawState cur;
    ValorLsRawState prev;
    bool            has_prev;
    float           last_time_sec;
    float           last_dt;
    bool            defer_blade_trail; /* True: host calls valor_ls_update_blade_trail() after snap_weapon() */

    /* Real weapon world-space hilt/tip captured from snap_weapon() (skinned blade curve) */
    bool  weapon_live_valid;
    uint8_t weapon_curve_count;
    float weapon_curve[VALOR_BLADE_CURVE_MAX][3];
    float weapon_hilt[3];
    float weapon_tip[3];
    float weapon_axis[3];

    /* 1. Valor Burst (0 -> 1 edge) */
    bool  burst_playing;
    float burst_elapsed;
    float burst_anchor[3];          /* Ground/feet world position */

    /* 2. Valor Skirt Lattice (smooth 0..1) */
    float skirt_alpha;

    /* 3. Valor Slash Ribbon + 8. Hold-Y Follow-up Ultra-Narrow Beaded S-Wave Contour Slash */
    bool             slash_active;         /* True when either valor_slash_active or y_slash_combo_active */
    bool             valor_slash_active;   /* Valor-mode #3 blade arc */
    bool             y_slash_combo_active; /* Hold-Y attack & continuous group 0x10 follow-up chain (#8) */
    ValorSlashSample trail[VALOR_SLASH_TRAIL_MAX];
    int              trail_count;
    float            last_tip_pos[3];
    bool             has_last_tip;
    float            slash_spark_pulse;

    /* 4. Valor Blade Mint-Cyan Aura (smooth 0..1) */
    float blade_aura_alpha;

    /* 5. GP Success Orbiting Ribbons */
    bool     gp_playing;
    float    gp_elapsed;
    uint16_t gp_last_triggered_action;
    float    gp_last_triggered_elapsed;

    /* 6. Hold-Y Brave Sheath Airy 3-Ring Wind Vortex + Motes (+ 0.45s post-attack linger) */
    bool  sheath_active;
    float sheath_alpha;
    float sheath_time;
    float sheath_linger_timer;

    /* 7. Hold-Y Follow-up Attack / Y-Evade 2D Billboard Contour Ring */
    bool  contour_playing;
    float contour_elapsed;
    int   contour_kind;             /* 1 = Hold-Y attack, 2 = Y-Evade */
    float contour_cooldown;
    float contour_anchor[3];        /* Ground/feet world position */

    /* Pending external notifications (optional) */
    bool  pending_external_hit;
    bool  pending_external_hurt;

    /* Packed vec4 for Gilberta EF2 character shader (u_valor_vfx):
     *   x = skirt_lattice_alpha (below pelvis, bind_y in [-72..-16])
     *   y = L8 burst bottom point light intensity (0..1)
     *   z = L8 burst bottom point light color mix (0=#6BFFB8 -> 1=#4CE0D8)
     *   w = valor_active_smooth (0..1) */
    float ef2_shader_vec4[4];

    /* 120-entry probe ring buffer for ImGui live verification */
    ValorProbeEntry probe_log[VALOR_PROBE_LOG_MAX];
    int             probe_head;
    int             probe_count;
} ValorLsRuntime;

/* Initialization & defaults */
void valor_ls_params_init_defaults(ValorLsParams *out_params);
void valor_ls_runtime_reset(ValorLsRuntime *rt);

/* Publish real Longsword hilt/tip world coordinates captured by snap_weapon() */
void valor_ls_set_live_blade_curve(ValorLsRuntime *rt, const float pts[][3], unsigned count);
void valor_ls_set_live_weapon_axis(ValorLsRuntime *rt,
                                   const float hilt[3],
                                   const float tip[3]);
void valor_ls_clear_live_weapon_axis(ValorLsRuntime *rt);

/* Read guest memory snapshot via callback */
bool valor_ls_read_raw_state(ValorGuestReadFn read_fn, void *user, ValorLsRawState *out_raw);

/* Advance all 7 effect timers & edge detectors from raw state + live weapon axis */
void valor_ls_runtime_update(ValorLsRuntime *rt,
                             const ValorLsParams *params,
                             const ValorLsRawState *raw,
                             const float weapon_r_mat[16], /* retained for API compatibility */
                             const float player_root[3],   /* pelvis root fallback if raw invalid */
                             float now_sec);

/* Hosts with multiple scene passes age once, then sample on the first live pass. */
void valor_ls_age_blade_trail(ValorLsRuntime *rt, float dt);
void valor_ls_follow_blade(ValorLsRuntime *rt, float dt);

/* Zero-latency blade trail sampling called after snap_weapon() within the same RenderPass */
void valor_ls_update_blade_trail(ValorLsRuntime *rt,
                                 const ValorLsParams *params,
                                 const float weapon_r_mat[16],
                                 float dt);

/* Optional external notifications */
void valor_ls_notify_attack_hit(ValorLsRuntime *rt);
void valor_ls_notify_player_hurt(ValorLsRuntime *rt);

/* Manual ImGui test triggers for instant visual tuning in hub/training */
void valor_ls_trigger_test_burst(ValorLsRuntime *rt, const float anchor[3]);
void valor_ls_trigger_test_gp(ValorLsRuntime *rt);
void valor_ls_trigger_test_contour(ValorLsRuntime *rt, int kind, const float anchor[3]);

/* Helper classifiers (exposed for unit tests & diagnostics) */
bool valor_ls_is_gp_success_transition(uint16_t group, uint16_t prev_group,
                                       uint16_t action, uint16_t prev_action);
bool valor_ls_is_sheath_hold_action(uint16_t group, uint16_t action, bool include_leadin);
bool valor_ls_is_y_evade_transition(uint16_t group, uint16_t prev_group,
                                    uint16_t action, uint16_t prev_action);
bool valor_ls_is_y_followup_attack_transition(uint16_t group, uint16_t prev_group,
                                              uint16_t action, uint16_t prev_action);
bool valor_ls_is_slash_action(uint16_t group, uint16_t action);

#ifdef __cplusplus
}
#endif
