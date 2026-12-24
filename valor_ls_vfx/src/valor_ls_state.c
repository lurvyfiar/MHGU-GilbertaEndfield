#include "valor_ls_state.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static float clampf_v(float x, float lo, float hi) {
    return (x < lo) ? lo : ((x > hi) ? hi : x);
}

static float smoothstep_v(float e0, float e1, float x) {
    float t = clampf_v((x - e0) / (e1 - e0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

static float approach_v(float cur, float target, float max_delta) {
    if (cur < target) {
        float next = cur + max_delta;
        return (next > target) ? target : next;
    } else {
        float next = cur - max_delta;
        return (next < target) ? target : next;
    }
}

static bool read_u32(ValorGuestReadFn fn, void *u, uint32_t a, uint32_t *out) {
    return fn(a, out, sizeof(*out), u);
}

static void push_probe(ValorLsRuntime *rt, const char *tag, float now_sec, const ValorLsRawState *r) {
    if (!rt || !r) return;
    ValorProbeEntry *e = &rt->probe_log[rt->probe_head];
    e->timestamp_sec  = now_sec;
    snprintf(e->event_tag, sizeof(e->event_tag), "%s", tag ? tag : "chg");
    e->group          = r->action_group;
    e->action_id      = r->action_id;
    e->prev_action_id = r->prev_action_id;
    e->valor_gauge    = r->valor_gauge;
    e->spirit_gauge   = r->spirit_gauge;
    e->spirit_level   = r->spirit_level;
    e->hp_cur         = r->hp_cur;
    e->valor_active   = r->valor_active ? 1U : 0U;

    rt->probe_head = (rt->probe_head + 1) % VALOR_PROBE_LOG_MAX;
    if (rt->probe_count < VALOR_PROBE_LOG_MAX) rt->probe_count++;
}

void valor_ls_params_init_defaults(ValorLsParams *p) {
    if (!p) return;
    memset(p, 0, sizeof(*p));
    p->master_enabled           = true;
    p->require_valor_ls         = true;

    p->fx_burst_enabled         = true;
    p->fx_skirt_lattice_enabled = true;
    p->fx_slash_ribbon_enabled  = true;
    p->fx_blade_aura_enabled    = true;
    p->fx_gp_ribbon_enabled     = true;
    p->fx_sheath_spiral_enabled = true;
    p->fx_body_contour_enabled  = true;

    p->global_intensity         = 1.00f;
    p->burst_scale              = 1.00f;
    p->burst_duration           = 2.70f; /* Doubled Valor burst duration (was 1.35s) */
    p->burst_time_mode          = 0;
    p->burst_layer_mask         = VALOR_BURST_LAYERS_ALL;

    p->skirt_intensity          = 1.00f;
    p->slash_intensity          = 1.00f;
    p->slash_blade_length       = 240.0f; /* Verified median of 123 MHGU w07 Longsword MODs = 246 cm */
    p->slash_blade_hilt_offset  = 10.0f;
    p->blade_aura_intensity     = 1.00f;
    p->gp_ribbon_duration       = 0.90f;
    p->gp_ribbon_radius         = 118.0f;
    p->sheath_intensity         = 0.90f;
    p->contour_duration         = 0.62f;
    p->contour_intensity        = 1.00f;

    /* Gilberta Endfield mint cyan (#5CF2E8) & ice white (#E0FFFC) */
    p->cyan_color[0]            = 0.361f;
    p->cyan_color[1]            = 0.949f;
    p->cyan_color[2]            = 0.910f;

    p->core_color[0]            = 0.878f;
    p->core_color[1]            = 1.000f;
    p->core_color[2]            = 0.988f;

    /* Skirt triangular lattice: warm cream-gold (#FFE98A) -> warm orange (#FF702E) */
    p->skirt_gold_color[0]      = 1.000f;
    p->skirt_gold_color[1]      = 0.914f;
    p->skirt_gold_color[2]      = 0.541f;

    p->skirt_orange_color[0]    = 1.000f;
    p->skirt_orange_color[1]    = 0.439f;
    p->skirt_orange_color[2]    = 0.180f;

    p->show_memory_probe        = false;
    p->include_sheath_leadin    = true;  /* Trigger immediately on Hold-Y startup (0x114) with zero delay */
    p->contour_on_attack_hit    = true;  /* Hold-Y follow-up attack */
    p->contour_on_hurt          = true; /* Y-Evade */
    p->debug_burst_loop         = false;
    p->debug_burst_scrub_enabled = false;
    p->debug_burst_scrub_t      = 0.32f;
}

void valor_ls_runtime_reset(ValorLsRuntime *rt) {
    if (!rt) return;
    memset(rt, 0, sizeof(*rt));
}

void valor_ls_clear_live_weapon_axis(ValorLsRuntime *rt) {
    if (!rt) return;
    rt->weapon_live_valid = false;
    rt->weapon_curve_count = 0;
}

void valor_ls_set_live_blade_curve(ValorLsRuntime *rt, const float pts[][3], unsigned count) {
    if (!rt) return;
    valor_ls_clear_live_weapon_axis(rt);
    if (!pts || count < 2 || count > VALOR_BLADE_CURVE_MAX) return;
    for (unsigned i = 0; i < count; ++i)
        for (unsigned j = 0; j < 3; ++j)
            if (!isfinite(pts[i][j])) return;
    float axis[3], len2 = 0;
    for (int j = 0; j < 3; ++j) {
        axis[j] = pts[count-1][j] - pts[0][j];
        len2 += axis[j]*axis[j];
    }
    if (len2 < 25.0f || !isfinite(len2)) return;
    float inv = 1.0f / sqrtf(len2);
    for (int j = 0; j < 3; ++j) rt->weapon_axis[j] = axis[j]*inv;
    memmove(rt->weapon_curve, pts, count*sizeof(*pts));
    memcpy(rt->weapon_hilt, rt->weapon_curve[0], sizeof(rt->weapon_hilt));
    memcpy(rt->weapon_tip, rt->weapon_curve[count-1], sizeof(rt->weapon_tip));
    rt->weapon_curve_count = (uint8_t)count;
    rt->weapon_live_valid = true;
}

void valor_ls_set_live_weapon_axis(ValorLsRuntime *rt, const float hilt[3], const float tip[3]) {
    if (!hilt || !tip) {
        valor_ls_clear_live_weapon_axis(rt);
        return;
    }
    const float pts[2][3] = {{hilt[0],hilt[1],hilt[2]}, {tip[0],tip[1],tip[2]}};
    valor_ls_set_live_blade_curve(rt, pts, 2);
}

bool valor_ls_is_gp_success_transition(uint16_t group, uint16_t prev_group,
                                       uint16_t action, uint16_t prev_action) {
    if (group != VALOR_ACTION_GROUP_LS || prev_group != VALOR_ACTION_GROUP_LS) {
        return false;
    }
    if (action == 0x6DU) {
        switch (prev_action) {
            case 0x6BU: case 0x82U: case 0x83U: case 0x84U:
            case 0x97U: case 0x98U: case 0x99U:
                return true;
            default:
                return false;
        }
    }
    if (action == 0x6CU) {
        switch (prev_action) {
            case 0x85U: case 0x94U: case 0x95U: case 0x96U:
                return true;
            default:
                return false;
        }
    }
    return false;
}

bool valor_ls_is_sheath_hold_action(uint16_t group, uint16_t action, bool include_leadin) {
    if (group != VALOR_ACTION_GROUP_COMMON) return false;
    /* Verified in w07_m5.arc: Longsword uses 0x114 (start) / 0x115 (hold) */
    if (action == 0x115U) return true;
    if (include_leadin && action == 0x114U) return true;
    return false;
}

bool valor_ls_is_y_evade_transition(uint16_t group, uint16_t prev_group,
                                    uint16_t action, uint16_t prev_action) {
    /* Verified in w07_m5.arc table 45 & 0x4EE93C: (1, 0x114/0x115) -> (1, 0x116) */
    return (prev_group == VALOR_ACTION_GROUP_COMMON) &&
           (prev_action == 0x115U || prev_action == 0x114U) &&
           (group == VALOR_ACTION_GROUP_COMMON) &&
           (action == 0x116U);
}

bool valor_ls_is_y_followup_attack_transition(uint16_t group, uint16_t prev_group,
                                              uint16_t action, uint16_t prev_action) {
    /* Verified in w07_m5.arc table 45 & 0x139F920: (1, 0x114/0x115) -> (0x10, 56/57/63..66/86) */
    if (prev_group != VALOR_ACTION_GROUP_COMMON ||
        (prev_action != 0x115U && prev_action != 0x114U)) return false;
    if (group != VALOR_ACTION_GROUP_LS) return false;
    return (action == 0x56U || action == 0x57U ||
            (action >= 0x63U && action <= 0x66U) ||
            action == 0x86U);
}

bool valor_ls_is_slash_action(uint16_t group, uint16_t action) {
    /* Cover ALL Longsword weapon actions (normal, fade, Valor Spirit I/II/III/Finisher,
     * GP counter, Hold-Y followups, Hunter Arts). Tip speed gating in valor_ls_follow_blade()
     * ensures stationary/sheathing poses never emit false slash ribbons. */
    if (group != VALOR_ACTION_GROUP_LS) return false;
    (void)action;
    return true;
}

static uint8_t  rd_u8(const uint8_t *b, size_t off)  { return b[off]; }
static uint16_t rd_u16(const uint8_t *b, size_t off) { uint16_t v; memcpy(&v, b + off, 2); return v; }
static int16_t  rd_i16(const uint8_t *b, size_t off) { int16_t v;  memcpy(&v, b + off, 2); return v; }
static uint32_t rd_u32(const uint8_t *b, size_t off) { uint32_t v; memcpy(&v, b + off, 4); return v; }
static int32_t  rd_i32(const uint8_t *b, size_t off) { int32_t v;  memcpy(&v, b + off, 4); return v; }
static float    rd_f32(const uint8_t *b, size_t off) { float v;    memcpy(&v, b + off, 4); return v; }

bool valor_ls_read_raw_state(ValorGuestReadFn read_fn, void *user, ValorLsRawState *out) {
    if (!read_fn || !out) return false;
    memset(out, 0, sizeof(*out));

    /* Batched guest reads: cuts ReadProcessMemory syscalls from 36 down to 10 per frame */
    uint32_t s_player_ptr = 0, slot_mgr = 0, slot_idx = 0, player_obj = 0;
    if (!read_u32(read_fn, user, VALOR_MHGU_MAIN_BASE + VALOR_MHGU_S_PLAYER_OFF, &s_player_ptr) ||
        s_player_ptr < 0x10000U) {
        return false;
    }
    if (!read_u32(read_fn, user, VALOR_MHGU_MAIN_BASE + VALOR_MHGU_LOCAL_SLOT_MGR_OFF, &slot_mgr) ||
        slot_mgr < 0x10000U ||
        !read_u32(read_fn, user, slot_mgr + 0x30U, &slot_idx) || slot_idx >= 4U ||
        !read_u32(read_fn, user, s_player_ptr + 0x1CU + slot_idx * 4U, &player_obj) ||
        player_obj < 0x10000U || player_obj > 0xF0000000U - 0x4000U) {
        return false;
    }

    out->player_obj = player_obj;

    /* Block 1: uPlayer + 0x0000 .. 0x004C (vtable, phase, subflag, world_pos) */
    uint8_t blk_head[0x4CU];
    if (!read_fn(player_obj + 0x0000U, blk_head, sizeof(blk_head), user)) return false;
    out->vtable         = rd_u32(blk_head, VALOR_OFF_VTABLE);
    out->action_phase   = rd_u8(blk_head,  VALOR_OFF_ACTION_PHASE);
    out->action_subflag = rd_u8(blk_head,  VALOR_OFF_ACTION_SUBFLAG);
    memcpy(out->world_pos, blk_head + VALOR_OFF_WORLD_POS, sizeof(out->world_pos));

    /* Block 2: uPlayer + 0x13C4 .. 0x13DC (equip_ptr, hp_cur/max/red) */
    uint8_t blk_eqhp[0x18U];
    if (!read_fn(player_obj + 0x13C4U, blk_eqhp, sizeof(blk_eqhp), user)) return false;
    out->equip_ptr = rd_u32(blk_eqhp, 0x00U);
    out->hp_cur    = rd_i16(blk_eqhp, VALOR_OFF_HP_CUR - 0x13C4U);
    out->hp_max    = rd_i16(blk_eqhp, VALOR_OFF_HP_MAX - 0x13C4U);
    out->hp_red    = rd_i16(blk_eqhp, VALOR_OFF_HP_RED - 0x13C4U);

    /* Equip block: E + 0x04D4 .. 0x04DA (weapon_type + hunting_style) */
    uint8_t blk_equip[0x06U];
    if (out->equip_ptr < 0x10000U || out->equip_ptr > 0xF0000000U - 0x600U ||
        !read_fn(out->equip_ptr + VALOR_EQUIP_OFF_WEAPON_TYPE, blk_equip, sizeof(blk_equip), user)) {
        return false;
    }
    out->weapon_type   = blk_equip[0];
    out->hunting_style = blk_equip[VALOR_EQUIP_OFF_HUNTING_STYLE - VALOR_EQUIP_OFF_WEAPON_TYPE];
    out->is_valor_longsword =
        (out->weapon_type == VALOR_WEAPON_LONGSWORD) &&
        (out->hunting_style == VALOR_STYLE_BRAVE) &&
        (out->vtable == VALOR_MHGU_MAIN_BASE + VALOR_MHGU_LS_VTABLE_OFF);

    /* Block 3: uPlayer + 0x2506 .. 0x253C (action group/id/prev/flags/elapsed) */
    uint8_t blk_act[0x36U];
    if (!read_fn(player_obj + 0x2506U, blk_act, sizeof(blk_act), user)) return false;
    out->action_group        = rd_u16(blk_act, VALOR_OFF_ACTION_GROUP        - 0x2506U);
    out->prev_action_group   = rd_u16(blk_act, VALOR_OFF_PREV_ACTION_GROUP   - 0x2506U);
    out->action_id           = rd_u16(blk_act, VALOR_OFF_ACTION_ID           - 0x2506U);
    out->prev_action_id      = rd_u16(blk_act, VALOR_OFF_PREV_ACTION_ID      - 0x2506U);
    out->action_flags        = rd_u32(blk_act, VALOR_OFF_ACTION_FLAGS        - 0x2506U);
    out->prev_action_flags   = rd_u32(blk_act, VALOR_OFF_PREV_ACTION_FLAGS   - 0x2506U);
    out->action_temp_timer   = rd_f32(blk_act, VALOR_OFF_ACTION_TEMP_TIMER   - 0x2506U);
    out->action_elapsed      = rd_f32(blk_act, VALOR_OFF_ACTION_ELAPSED      - 0x2506U);
    out->prev_action_elapsed = rd_f32(blk_act, VALOR_OFF_PREV_ACTION_ELAPSED - 0x2506U);

    /* Block 4: uPlayer + 0x274A .. 0x2850 (valor flag, spirit gauge, valor gauge, timers, cache) */
    uint8_t blk_val[0x106U];
    if (!read_fn(player_obj + 0x274AU, blk_val, sizeof(blk_val), user)) return false;
    uint8_t  valor_byte = rd_u8(blk_val,  VALOR_OFF_VALOR_FLAG_BYTE   - 0x274AU);
    uint32_t vcache_cur = rd_u32(blk_val, VALOR_OFF_VALOR_CACHE_CUR   - 0x274AU);
    uint32_t vcache_prv = rd_u32(blk_val, VALOR_OFF_VALOR_CACHE_PREV  - 0x274AU);
    out->spirit_gauge      = rd_i32(blk_val, VALOR_OFF_SPIRIT_GAUGE      - 0x274AU);
    out->valor_gauge       = rd_i32(blk_val, VALOR_OFF_VALOR_GAUGE       - 0x274AU);
    out->valor_decay_timer = rd_f32(blk_val, VALOR_OFF_VALOR_DECAY_TIMER - 0x274AU);
    out->valor_delay_timer = rd_f32(blk_val, VALOR_OFF_VALOR_DELAY_TIMER - 0x274AU);
    out->valor_active      = (valor_byte & 0x40U) != 0U;
    out->valor_cache_cur   = (vcache_cur & 0x40000U) != 0U;
    out->valor_cache_prev  = (vcache_prv & 0x40000U) != 0U;

    /* Block 5: uPlayer + 0x332C .. 0x333E (spirit timer/level/full_timer + hit flags) */
    uint8_t blk_sp[0x12U];
    if (!read_fn(player_obj + 0x332CU, blk_sp, sizeof(blk_sp), user)) return false;
    out->spirit_timer      = rd_f32(blk_sp, VALOR_OFF_SPIRIT_TIMER      - 0x332CU);
    out->spirit_level      = rd_i32(blk_sp, VALOR_OFF_SPIRIT_LEVEL      - 0x332CU);
    out->spirit_full_timer = rd_f32(blk_sp, VALOR_OFF_SPIRIT_FULL_TIMER - 0x332CU);
    out->hit_flag_333c     = rd_u8(blk_sp,  VALOR_OFF_HIT_FLAG_333C     - 0x332CU);
    out->hit_flag_333d     = rd_u8(blk_sp,  VALOR_OFF_HIT_FLAG_333D     - 0x332CU);

    out->valid = true;
    return true;
}

static void clear_active_effects(ValorLsRuntime *rt) {
    valor_ls_clear_live_weapon_axis(rt);
    rt->burst_playing         = false;
    rt->burst_elapsed         = 0.0f;
    rt->skirt_alpha           = 0.0f;
    rt->slash_active          = false;
    rt->valor_slash_active    = false;
    rt->y_slash_combo_active  = false;
    rt->trail_count           = 0;
    rt->has_last_tip          = false;
    rt->slash_spark_pulse     = 0.0f;
    rt->blade_aura_alpha      = 0.0f;
    rt->gp_playing            = false;
    rt->gp_elapsed            = 0.0f;
    rt->sheath_active         = false;
    rt->sheath_alpha          = 0.0f;
    rt->sheath_time           = 0.0f;
    rt->sheath_linger_timer   = 0.0f;
    rt->contour_playing       = false;
    rt->contour_elapsed       = 0.0f;
    rt->contour_kind          = 0;
    rt->contour_cooldown      = 0.0f;
    rt->pending_external_hit  = false;
    rt->pending_external_hurt = false;
    rt->ef2_shader_vec4[0]    = 0.0f;
    rt->ef2_shader_vec4[1]    = 0.0f;
    rt->ef2_shader_vec4[2]    = 0.0f;
    rt->ef2_shader_vec4[3]    = 0.0f;
}

void valor_ls_age_blade_trail(ValorLsRuntime *rt, float dt) {
    if (!rt) return;
    if (dt < 0.0f || dt > 0.10f) dt = 0.016f;

    for (int i = 0; i < rt->trail_count; ++i) {
        rt->trail[i].age += dt;
    }
    int write_idx = 0;
    for (int i = 0; i < rt->trail_count; ++i) {
        if (rt->trail[i].age < 0.42f) {
            if (write_idx != i) rt->trail[write_idx] = rt->trail[i];
            write_idx++;
        }
    }
    rt->trail_count = write_idx;
    rt->slash_spark_pulse = approach_v(rt->slash_spark_pulse, 0.0f, dt * 3.6f);
}

void valor_ls_follow_blade(ValorLsRuntime *rt, float dt) {
    if (!rt) return;
    if (!rt->slash_active || !rt->weapon_live_valid) {
        rt->has_last_tip = false;
        return;
    }
    if (dt < 0.0f || dt > 0.10f) dt = 0.016f;
    float dist = 0.0f, speed = 0.0f;
    if (rt->has_last_tip) {
        float dx = rt->weapon_tip[0]-rt->last_tip_pos[0];
        float dy = rt->weapon_tip[1]-rt->last_tip_pos[1];
        float dz = rt->weapon_tip[2]-rt->last_tip_pos[2];
        dist = sqrtf(dx*dx + dy*dy + dz*dz);
        if (dt > 1e-4f) speed = dist / dt;
    }
    /* Only break the existing ribbon if the previous sample is genuinely stale
     * or the tip teleported across a huge discontinuity (never wipe on 30fps steps!). */
    if (!rt->has_last_tip) {
        if (rt->trail_count > 0 && rt->trail[rt->trail_count - 1].age > 0.16f) {
            rt->trail_count = 0;
        }
    } else if (dist > 220.0f) {
        rt->trail_count = 0;
    }
    if (!rt->trail_count || speed > 155.0f || dist > 9.0f) {
        if (rt->trail_count == VALOR_SLASH_TRAIL_MAX) {
            memmove(rt->trail, rt->trail+1, (VALOR_SLASH_TRAIL_MAX-1)*sizeof(*rt->trail));
            --rt->trail_count;
        }
        ++rt->trail_count;
    }
    ValorSlashSample *s = rt->trail + rt->trail_count-1;
    memcpy(s->hilt, rt->weapon_hilt, sizeof(s->hilt));
    memcpy(s->tip, rt->weapon_tip, sizeof(s->tip));
    memcpy(rt->last_tip_pos, s->tip, sizeof(s->tip));
    rt->has_last_tip = true;
    s->age = 0;
    s->speed = speed;
    s->valid = true;
    s->flags = (uint8_t)((rt->valor_slash_active ? VALOR_SLASH_FLAG_VALOR : 0U) |
                         (rt->y_slash_combo_active ? VALOR_SLASH_FLAG_Y_CONTOUR : 0U));
    if (rt->valor_slash_active && speed > 420.0f) rt->slash_spark_pulse = 1.0f;
}

void valor_ls_update_blade_trail(ValorLsRuntime *rt, const ValorLsParams *params,
                                 const float weapon_r_mat[16], float dt) {
    (void)weapon_r_mat;
    if (!rt || !params) return;
    valor_ls_age_blade_trail(rt, dt);
    valor_ls_follow_blade(rt, dt);
}

void valor_ls_runtime_update(ValorLsRuntime *rt,
                             const ValorLsParams *params,
                             const ValorLsRawState *raw,
                             const float weapon_r_mat[16],
                             const float player_root[3],
                             float now_sec) {
    if (!rt || !params) return;

    float dt = 0.016f;
    if (rt->last_time_sec > 0.0f && now_sec >= rt->last_time_sec) {
        dt = now_sec - rt->last_time_sec;
        if (dt > 0.10f) dt = 0.016f;
    }
    rt->last_time_sec = now_sec;
    rt->last_dt       = dt;

    if (!params->master_enabled) {
        clear_active_effects(rt);
        rt->has_prev = false;
        rt->cur.valid = false;
        return;
    }

    bool have_raw = (raw != NULL && raw->valid);
    bool allow_vfx = !params->require_valor_ls || (have_raw && raw->is_valor_longsword);

    bool same_identity = have_raw && rt->has_prev &&
                         (raw->player_obj == rt->prev.player_obj) &&
                         (raw->vtable == rt->prev.vtable) &&
                         (raw->weapon_type == rt->prev.weapon_type) &&
                         (raw->hunting_style == rt->prev.hunting_style) &&
                         (raw->is_valor_longsword == rt->prev.is_valor_longsword);
    bool same_player = same_identity && (!params->require_valor_ls || rt->prev.is_valor_longsword);

    if (have_raw && rt->has_prev && !same_identity) {
        clear_active_effects(rt);
    }
    if (!allow_vfx) {
        clear_active_effects(rt);
        if (have_raw) {
            rt->cur = *raw;
            rt->prev = *raw;
            rt->has_prev = true;
        } else {
            rt->cur.valid = false;
            rt->has_prev = false;
        }
        return;
    }

    if (have_raw) {
        rt->cur = *raw;
    } else {
        rt->cur.valid = false;
    }

    /* True ground/feet anchor: prefer guest uPlayer+0x40; fallback to pelvis root minus 105 cm */
    float feet_anchor[3] = { 0.0f, 0.0f, 0.0f };
    if (have_raw) {
        feet_anchor[0] = raw->world_pos[0];
        feet_anchor[1] = raw->world_pos[1];
        feet_anchor[2] = raw->world_pos[2];
    } else if (player_root) {
        feet_anchor[0] = player_root[0];
        feet_anchor[1] = player_root[1] - 105.0f;
        feet_anchor[2] = player_root[2];
    }

    /* --------------------------------------------------------------------
     * 1. Enter Valor Mode (8-layer Plunge Burst, 0 -> 1 edge)
     * -------------------------------------------------------------------- */
    float burst_dur = (params->burst_time_mode == 1) ? 4.00f
                      : ((params->burst_duration > 0.2f) ? params->burst_duration : 2.70f);

    if (params->debug_burst_scrub_enabled && params->fx_burst_enabled) {
        rt->burst_playing = true;
        rt->burst_elapsed = clampf_v(params->debug_burst_scrub_t, 0.0f, burst_dur);
        rt->burst_anchor[0] = feet_anchor[0];
        rt->burst_anchor[1] = feet_anchor[1];
        rt->burst_anchor[2] = feet_anchor[2];
    } else {
        if (allow_vfx && same_player && params->fx_burst_enabled) {
            if (!rt->prev.valor_active && raw->valor_active) {
                rt->burst_playing = true;
                rt->burst_elapsed = 0.0f;
                rt->burst_anchor[0] = feet_anchor[0];
                rt->burst_anchor[1] = feet_anchor[1];
                rt->burst_anchor[2] = feet_anchor[2];
                push_probe(rt, "VALOR_BURST", now_sec, raw);
            }
        }
        if (params->debug_burst_loop && params->fx_burst_enabled && !rt->burst_playing) {
            rt->burst_playing = true;
            rt->burst_elapsed = 0.0f;
            rt->burst_anchor[0] = feet_anchor[0];
            rt->burst_anchor[1] = feet_anchor[1];
            rt->burst_anchor[2] = feet_anchor[2];
        }
        if (rt->burst_playing) {
            rt->burst_elapsed += dt;
            if (rt->burst_elapsed >= burst_dur) {
                if (params->debug_burst_loop && params->fx_burst_enabled) {
                    rt->burst_elapsed = fmodf(rt->burst_elapsed, burst_dur);
                    rt->burst_anchor[0] = feet_anchor[0];
                    rt->burst_anchor[1] = feet_anchor[1];
                    rt->burst_anchor[2] = feet_anchor[2];
                } else {
                    rt->burst_playing = false;
                    rt->burst_elapsed = burst_dur;
                }
            }
        }
    }

    /* --------------------------------------------------------------------
     * 2. Valor Skirt Triangular Lattice (smooth fade in/out with valor_active)
     * -------------------------------------------------------------------- */
    float target_skirt = (allow_vfx && have_raw && raw->valor_active && params->fx_skirt_lattice_enabled)
                         ? 1.0f : 0.0f;
    rt->skirt_alpha = approach_v(rt->skirt_alpha, target_skirt, dt * (target_skirt > 0.5f ? 3.5f : 2.5f));

    /* --------------------------------------------------------------------
     * 3 & 8. Valor Slash (#3) + Hold-Y Attack & Chained Follow-up Contour Slash (#8)
     *    - #3 Valor Slash: active on all Longsword actions in Valor mode.
     *    - #8 Y-Contour Slash: starts on Hold-Y (1, 0x114/0x115) -> LS follow-up attack,
     *      persists through every continuous chained group 0x10 follow-up move, and clears
     *      immediately upon leaving group 0x10 (idle/walk/evade/sheathe/hurt).
     *      Solo in non-Valor mode; stacked on top of #3 in Valor mode.
     * -------------------------------------------------------------------- */
    bool in_valor_slash = allow_vfx && have_raw && raw->valor_active &&
                          params->fx_slash_ribbon_enabled &&
                          valor_ls_is_slash_action(raw->action_group, raw->action_id);

    if (!allow_vfx || !have_raw || !params->fx_slash_ribbon_enabled ||
        raw->action_group != VALOR_ACTION_GROUP_LS) {
        rt->y_slash_combo_active = false;
    } else {
        bool entered_y_atk = valor_ls_is_y_followup_attack_transition(
            raw->action_group, raw->prev_action_group,
            raw->action_id, raw->prev_action_id);
        if (!entered_y_atk && same_player) {
            entered_y_atk = valor_ls_is_y_followup_attack_transition(
                raw->action_group, rt->prev.action_group,
                raw->action_id, rt->prev.action_id);
        }
        if (entered_y_atk) {
            rt->y_slash_combo_active = true;
        }
    }

    rt->valor_slash_active = in_valor_slash;
    rt->slash_active = in_valor_slash || rt->y_slash_combo_active;
    if (!rt->defer_blade_trail) {
        valor_ls_update_blade_trail(rt, params, weapon_r_mat, dt);
    }

    /* --------------------------------------------------------------------
     * 4. Valor Blade Mint-Cyan Aura (active throughout Valor mode, matching skirt_alpha)
     * -------------------------------------------------------------------- */
    bool blue_aura_on = allow_vfx && have_raw && params->fx_blade_aura_enabled &&
                        raw->valor_active;
    rt->blade_aura_alpha = approach_v(rt->blade_aura_alpha, blue_aura_on ? 1.0f : 0.0f, dt * 4.5f);

    /* --------------------------------------------------------------------
     * 5. GP Success Orbiting Ribbons (strict 0x6C/0x6D derivation check)
     * -------------------------------------------------------------------- */
    if (allow_vfx && same_player && params->fx_gp_ribbon_enabled) {
        bool gp_now = valor_ls_is_gp_success_transition(
            raw->action_group, raw->prev_action_group,
            raw->action_id, raw->prev_action_id);
        bool entered_gp = gp_now &&
                          (raw->action_id != rt->prev.action_id ||
                           raw->action_elapsed < rt->prev.action_elapsed - 0.01f);
        if (entered_gp) {
            rt->gp_playing = true;
            rt->gp_elapsed = 0.0f;
            rt->gp_last_triggered_action = raw->action_id;
            rt->gp_last_triggered_elapsed = raw->action_elapsed;
            push_probe(rt, "GP_SUCCESS", now_sec, raw);
        }
    }
    if (rt->gp_playing) {
        rt->gp_elapsed += dt;
        float dur = (params->gp_ribbon_duration > 0.2f) ? params->gp_ribbon_duration : 1.15f;
        if (rt->gp_elapsed >= dur) {
            rt->gp_playing = false;
            rt->gp_elapsed = dur;
        }
    }

    /* --------------------------------------------------------------------
     * 6. Hold-Y Brave Sheath Airy 3-Ring Wind Vortex + Motes (0x114/0x115)
     *    + Post-Y-Followup Attack Body Linger (0.45s matching vanilla MHGU!)
     * -------------------------------------------------------------------- */
    bool holding_y = allow_vfx && have_raw && params->fx_sheath_spiral_enabled &&
                     valor_ls_is_sheath_hold_action(raw->action_group, raw->action_id,
                                                    params->include_sheath_leadin);
    if (holding_y && !rt->sheath_active && have_raw) {
        push_probe(rt, "SHEATH_HOLD", now_sec, raw);
    }
    if (holding_y) {
        rt->sheath_linger_timer = 0.0f;
    } else if (rt->sheath_linger_timer > 0.0f) {
        rt->sheath_linger_timer = approach_v(rt->sheath_linger_timer, 0.0f, dt);
    }
    rt->sheath_active = holding_y;

    /* --------------------------------------------------------------------
     * 7. Hold-Y Follow-up Attack / Y-Evade True 3D Volumetric Contour Impact
     *    Strictly triggered ONLY on verified w07_m5 transitions from (1, 0x114/0x115):
     *      - Y-Evade:         (1, 0x114/0x115) -> (1, 0x116)
     *      - Hold-Y Attack:   (1, 0x114/0x115) -> (0x10, 0x56/0x57/0x63..0x66/0x86)
     * -------------------------------------------------------------------- */
    if (!params->fx_body_contour_enabled) {
        rt->contour_playing       = false;
        rt->contour_elapsed       = 0.0f;
        rt->pending_external_hit  = false;
        rt->pending_external_hurt = false;
    }

    if (rt->contour_cooldown > 0.0f) {
        rt->contour_cooldown = approach_v(rt->contour_cooldown, 0.0f, dt);
    }

    int trigger_yburst_kind = 0;
    if (rt->pending_external_hurt) {
        rt->pending_external_hurt = false;
        if (allow_vfx && params->fx_body_contour_enabled && params->contour_on_hurt) {
            trigger_yburst_kind = 2;
        }
    } else if (rt->pending_external_hit) {
        rt->pending_external_hit = false;
        if (allow_vfx && params->fx_body_contour_enabled && params->contour_on_attack_hit) {
            trigger_yburst_kind = 1;
        }
    }

    if (trigger_yburst_kind == 0 && allow_vfx && same_player && params->fx_body_contour_enabled) {
        bool action_entered = (raw->action_group != rt->prev.action_group) ||
                              (raw->action_id != rt->prev.action_id) ||
                              (raw->action_elapsed < rt->prev.action_elapsed - 0.01f);
        if (action_entered) {
            if (params->contour_on_hurt &&
                valor_ls_is_y_evade_transition(raw->action_group, raw->prev_action_group,
                                               raw->action_id, raw->prev_action_id)) {
                trigger_yburst_kind = 2;
                push_probe(rt, "Y_EVADE", now_sec, raw);
            } else if (params->contour_on_attack_hit &&
                       valor_ls_is_y_followup_attack_transition(raw->action_group, raw->prev_action_group,
                                                                raw->action_id, raw->prev_action_id)) {
                trigger_yburst_kind = 1;
                push_probe(rt, "Y_FOLLOWUP", now_sec, raw);
            }
        }
    }

    if (trigger_yburst_kind != 0 && params->fx_body_contour_enabled && rt->contour_cooldown <= 0.0f) {
        rt->contour_playing   = true;
        rt->contour_elapsed   = 0.0f;
        rt->contour_kind      = trigger_yburst_kind;
        rt->contour_cooldown  = 0.14f;
        rt->contour_anchor[0] = feet_anchor[0];
        rt->contour_anchor[1] = feet_anchor[1];
        rt->contour_anchor[2] = feet_anchor[2];
        /* Hold-Y followup attack retains Hold-Y body sheath effect for ~0.45s like vanilla! */
        if (trigger_yburst_kind == 1 && params->fx_sheath_spiral_enabled) {
            rt->sheath_linger_timer = 0.45f;
            if (rt->sheath_alpha < 0.85f) rt->sheath_alpha = 0.90f;
        }
    }

    if (holding_y) {
        rt->sheath_alpha = approach_v(rt->sheath_alpha, 1.0f, dt * 16.0f);
    } else if (rt->sheath_linger_timer > 0.0f && params->fx_sheath_spiral_enabled) {
        float linger_target = smoothstep_v(0.0f, 0.45f, rt->sheath_linger_timer);
        rt->sheath_alpha = linger_target;
    } else {
        rt->sheath_alpha = approach_v(rt->sheath_alpha, 0.0f, dt * 5.0f);
    }
    if (rt->sheath_alpha > 0.001f) {
        rt->sheath_time += dt;
    } else {
        rt->sheath_time = 0.0f;
    }

    if (rt->contour_playing) {
        rt->contour_elapsed += dt;
        float dur = (params->contour_duration > 0.15f) ? params->contour_duration : 0.62f;
        if (rt->contour_elapsed >= dur) {
            rt->contour_playing = false;
            rt->contour_elapsed = dur;
        }
    }

    /* Record significant action transitions in probe log when probe is open */
    if (params->show_memory_probe && same_player &&
        (raw->action_group != rt->prev.action_group || raw->action_id != rt->prev.action_id)) {
        push_probe(rt, "ACT", now_sec, raw);
    }

    /* Pack vec4 for Gilberta EF2 character fragment shader:
     *   x = skirt triangular lattice alpha (below pelvis, bind_y in [-72..-16])
     *   y = Layer 8 dynamic bottom point light intensity (0.04..0.48s during Valor Burst)
     *   z = Layer 8 point light color mix (0 = #6BFFB8, 1 = #4CE0D8)
     *   w = valor_active flag */
    float l8_intensity = 0.0f;
    float l8_col_mix   = 0.0f;
    if (rt->burst_playing && params->fx_burst_enabled &&
        (params->burst_layer_mask & VALOR_BURST_LAYER_L8_LIGHT)) {
        /* Map to 0..2.0s canonical burst time so L8 matches preview timing */
        float canon_t = (params->burst_time_mode == 1)
                        ? rt->burst_elapsed
                        : (rt->burst_elapsed * (2.00f / burst_dur));
        float rise = smoothstep_v(0.02f, 0.10f, canon_t);
        float fall = 1.0f - smoothstep_v(0.18f, 0.56f, canon_t);
        l8_intensity = rise * fall * params->global_intensity;
        l8_col_mix   = smoothstep_v(0.08f, 0.42f, canon_t);
    }

    rt->ef2_shader_vec4[0] = rt->skirt_alpha * params->skirt_intensity * params->global_intensity;
    rt->ef2_shader_vec4[1] = l8_intensity;
    rt->ef2_shader_vec4[2] = l8_col_mix;
    rt->ef2_shader_vec4[3] = (have_raw && raw->valor_active && allow_vfx) ? 1.0f : 0.0f;

    if (have_raw) {
        rt->prev = *raw;
        rt->has_prev = true;
    } else {
        rt->has_prev = false;
    }
}

void valor_ls_notify_attack_hit(ValorLsRuntime *rt) {
    if (rt) rt->pending_external_hit = true;
}

void valor_ls_notify_player_hurt(ValorLsRuntime *rt) {
    if (rt) rt->pending_external_hurt = true;
}

void valor_ls_trigger_test_burst(ValorLsRuntime *rt, const float anchor[3]) {
    if (!rt) return;
    rt->burst_playing = true;
    rt->burst_elapsed = 0.0f;
    if (anchor) {
        rt->burst_anchor[0] = anchor[0];
        rt->burst_anchor[1] = anchor[1];
        rt->burst_anchor[2] = anchor[2];
    }
}

void valor_ls_trigger_test_gp(ValorLsRuntime *rt) {
    if (!rt) return;
    rt->gp_playing = true;
    rt->gp_elapsed = 0.0f;
}

void valor_ls_trigger_test_contour(ValorLsRuntime *rt, int kind, const float anchor[3]) {
    if (!rt) return;
    rt->contour_playing  = true;
    rt->contour_elapsed  = 0.0f;
    rt->contour_kind     = (kind == 2) ? 2 : 1;
    rt->contour_cooldown = 0.0f;
    if (rt->contour_kind == 1) {
        rt->sheath_linger_timer = 0.45f;
        rt->sheath_alpha = 0.92f;
    }
    if (anchor) {
        rt->contour_anchor[0] = anchor[0];
        rt->contour_anchor[1] = anchor[1];
        rt->contour_anchor[2] = anchor[2];
    }
}
