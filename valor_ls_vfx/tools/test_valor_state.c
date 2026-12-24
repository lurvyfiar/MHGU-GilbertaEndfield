#include "valor_ls_state.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(cond) do { \
    if (!(cond)) { \
        fprintf(stderr, "[FAIL] %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        return 1; \
    } \
} while (0)

typedef struct FakeMem {
    uint32_t s_player_ptr;
    uint32_t slot_mgr_ptr;
    uint32_t slot_idx;
    uint32_t player_obj;
    uint32_t equip_ptr;

    uint8_t  player_buf[0x4000];
    uint8_t  equip_buf[0x600];
} FakeMem;

static bool fake_read(uint32_t addr, void *dst, size_t size, void *user) {
    const FakeMem *m = (const FakeMem *)user;
    if (addr == VALOR_MHGU_MAIN_BASE + VALOR_MHGU_S_PLAYER_OFF && size == 4) {
        memcpy(dst, &m->s_player_ptr, 4);
        return true;
    }
    if (addr == VALOR_MHGU_MAIN_BASE + VALOR_MHGU_LOCAL_SLOT_MGR_OFF && size == 4) {
        memcpy(dst, &m->slot_mgr_ptr, 4);
        return true;
    }
    if (addr == m->slot_mgr_ptr + 0x30U && size == 4) {
        memcpy(dst, &m->slot_idx, 4);
        return true;
    }
    if (addr == m->s_player_ptr + 0x1CU + m->slot_idx * 4U && size == 4) {
        memcpy(dst, &m->player_obj, 4);
        return true;
    }
    if (addr >= m->player_obj && addr + size <= m->player_obj + sizeof(m->player_buf)) {
        memcpy(dst, m->player_buf + (addr - m->player_obj), size);
        return true;
    }
    if (addr >= m->equip_ptr && addr + size <= m->equip_ptr + sizeof(m->equip_buf)) {
        memcpy(dst, m->equip_buf + (addr - m->equip_ptr), size);
        return true;
    }
    return false;
}

static void wr_u8(uint8_t *b, uint32_t off, uint8_t v)   { memcpy(b + off, &v, 1); }
static void wr_u16(uint8_t *b, uint32_t off, uint16_t v) { memcpy(b + off, &v, 2); }
static void wr_i16(uint8_t *b, uint32_t off, int16_t v)  { memcpy(b + off, &v, 2); }
static void wr_u32(uint8_t *b, uint32_t off, uint32_t v) { memcpy(b + off, &v, 4); }
static void wr_i32(uint8_t *b, uint32_t off, int32_t v)  { memcpy(b + off, &v, 4); }
static void wr_f32(uint8_t *b, uint32_t off, float v)    { memcpy(b + off, &v, 4); }

static void init_valor_ls_mem(FakeMem *m) {
    memset(m, 0, sizeof(*m));
    m->s_player_ptr = 0x10000000U;
    m->slot_mgr_ptr = 0x10010000U;
    m->slot_idx     = 0;
    m->player_obj   = 0x20000000U;
    m->equip_ptr    = 0x20100000U;

    wr_u32(m->player_buf, VALOR_OFF_VTABLE, VALOR_MHGU_MAIN_BASE + VALOR_MHGU_LS_VTABLE_OFF);
    wr_u32(m->player_buf, VALOR_OFF_EQUIP_INFO_PTR, m->equip_ptr);
    wr_u8(m->equip_buf, VALOR_EQUIP_OFF_WEAPON_TYPE, VALOR_WEAPON_LONGSWORD);
    wr_u8(m->equip_buf, VALOR_EQUIP_OFF_HUNTING_STYLE, VALOR_STYLE_BRAVE);
    wr_i16(m->player_buf, VALOR_OFF_HP_CUR, 150);
    wr_i16(m->player_buf, VALOR_OFF_HP_MAX, 150);
}

static void make_weapon_mat(float out[16], float x, float y, float z) {
    memset(out, 0, 16 * sizeof(float));
    out[0] = 1.0f; out[5] = 1.0f; out[10] = 1.0f; out[15] = 1.0f;
    out[12] = x;   out[13] = y;   out[14] = z;
}

static int test_y_transitions(void) {
    const uint16_t common = VALOR_ACTION_GROUP_COMMON, ls = VALOR_ACTION_GROUP_LS;
    CHECK(valor_ls_is_y_evade_transition(common,common,0x116,0x115));
    CHECK(valor_ls_is_y_evade_transition(common,common,0x116,0x114));
    CHECK(!valor_ls_is_y_evade_transition(ls,common,0x116,0x115));
    CHECK(!valor_ls_is_y_evade_transition(common,ls,0x116,0x115));
    CHECK(!valor_ls_is_y_evade_transition(common,common,0x117,0x115));
    CHECK(!valor_ls_is_y_evade_transition(common,common,0x118,0x115));
    CHECK(!valor_ls_is_y_followup_attack_transition(common,common,0x56,0x115));
    CHECK(!valor_ls_is_y_followup_attack_transition(ls,ls,0x56,0x115));
    CHECK(valor_ls_is_y_followup_attack_transition(ls,common,0x56,0x114));
    CHECK(!valor_ls_is_y_followup_attack_transition(ls,common,0x58,0x115));
    CHECK(!valor_ls_is_y_followup_attack_transition(ls,common,0x62,0x115));
    CHECK(!valor_ls_is_y_followup_attack_transition(ls,common,0x67,0x115));

    const uint16_t actions[] = {0x56,0x57,0x63,0x64,0x65,0x66,0x86,0x116};
    for (uint16_t from = 0x114; from <= 0x115; ++from)
    for (size_t i = 0; i < sizeof(actions)/sizeof(actions[0]); ++i) {
        bool evade = actions[i] == 0x116;
        if (!evade) CHECK(valor_ls_is_y_followup_attack_transition(ls,common,actions[i],from));
        ValorLsParams p;
        valor_ls_params_init_defaults(&p);
        ValorLsRuntime rt = {0};
        ValorLsRawState raw = {.valid=true, .is_valor_longsword=true, .world_pos={20,-5,90},
                               .action_group=common, .action_id=from};
        valor_ls_runtime_update(&rt,&p,&raw,NULL,NULL,1.0f);
        CHECK(rt.sheath_active && !rt.contour_playing);
        raw.prev_action_group = common;
        CHECK(p.include_sheath_leadin && fabsf(rt.sheath_alpha-0.256f)<1e-5f);
        raw.prev_action_id = from;
        raw.action_group = evade ? common : ls;
        raw.action_id = actions[i];
        valor_ls_runtime_update(&rt,&p,&raw,NULL,NULL,1.05f);
        CHECK(rt.contour_playing && rt.contour_kind == (evade ? 2 : 1));
        CHECK(!memcmp(rt.contour_anchor,raw.world_pos,sizeof(raw.world_pos)));
        /* The event remains anchored as the player moves. A persistent previous
         * action in guest memory must not replay after the cooldown. */
        raw.world_pos[0] += 120;
        for (int f = 1; f <= 16; ++f) {
            raw.action_elapsed += 0.05f;
            valor_ls_runtime_update(&rt,&p,&raw,NULL,NULL,1.05f+0.05f*f);
            CHECK(rt.contour_anchor[0] == 20);
        }
        CHECK(!rt.contour_playing);
    }
    return 0;
}

static int test_weapon_axis(void) {
    ValorLsRuntime rt = {0};
    ValorLsParams p;
    valor_ls_params_init_defaults(&p);
    ValorLsRawState raw = {.valid=true, .is_valor_longsword=true, .valor_active=true,
                           .action_group=VALOR_ACTION_GROUP_LS, .action_id=0x10};
    float mat[16];
    make_weapon_mat(mat,10,20,30);
    /* Hand motion alone must never create a blade or ribbon. */
    valor_ls_runtime_update(&rt,&p,&raw,mat,NULL,1.00f);
    mat[12] = 40;
    valor_ls_runtime_update(&rt,&p,&raw,mat,NULL,1.05f);
    CHECK(rt.trail_count == 0 && !rt.has_last_tip);

    float hilt[] = {100,80,60}, tip[] = {220,240,60};
    valor_ls_set_live_weapon_axis(&rt,hilt,hilt);
    CHECK(!rt.weapon_live_valid);
    valor_ls_set_live_weapon_axis(&rt,hilt,tip);
    CHECK(rt.weapon_live_valid);
    CHECK(!memcmp(rt.weapon_hilt,hilt,sizeof(hilt)) && !memcmp(rt.weapon_tip,tip,sizeof(tip)));
    CHECK(fabsf(rt.weapon_axis[0]-0.6f) < 1e-5f);
    CHECK(fabsf(rt.weapon_axis[1]-0.8f) < 1e-5f && rt.weapon_axis[2] == 0);
    valor_ls_runtime_update(&rt,&p,&raw,mat,NULL,1.10f);
    CHECK(rt.trail_count == 1 && rt.weapon_curve_count == 2);
    float curve[][3] = {{101,80,60},{100,80,195},{170,260,140},{260,250,60}};
    valor_ls_set_live_blade_curve(&rt,curve,4);
    CHECK(rt.weapon_curve_count == 4 && !memcmp(rt.weapon_curve,curve,sizeof(curve)));
    valor_ls_runtime_update(&rt,&p,&raw,mat,NULL,1.15f);
    CHECK(rt.trail_count == 2 && rt.trail[1].valid && rt.slash_spark_pulse == 1);
    CHECK(!memcmp(rt.trail[1].hilt,curve[0],12) && !memcmp(rt.trail[1].tip,curve[3],12));
    curve[3][0] += 1; /* Slow motion updates the leading edge only. */
    valor_ls_set_live_blade_curve(&rt,curve,4);
    valor_ls_runtime_update(&rt,&p,&raw,mat,NULL,1.20f);
    CHECK(rt.trail_count == 2 && rt.trail[1].tip[0] == 261 && rt.trail[1].age == 0);
    CHECK(!memcmp(rt.trail[0].tip,tip,12));
    valor_ls_clear_live_weapon_axis(&rt);
    CHECK(!rt.weapon_live_valid && rt.weapon_curve_count == 0);
    valor_ls_runtime_update(&rt,&p,&raw,mat,NULL,1.25f);
    CHECK(rt.trail_count == 2 && !rt.has_last_tip && rt.trail[1].age > 0);
    for (int f = 1; f <= 8; ++f) valor_ls_runtime_update(&rt,&p,&raw,mat,NULL,1.25f+0.05f*f);
    CHECK(rt.trail_count == 0);
    valor_ls_set_live_blade_curve(&rt,curve,VALOR_BLADE_CURVE_MAX+1);
    CHECK(!rt.weapon_live_valid);
    curve[1][2] = NAN;
    valor_ls_set_live_blade_curve(&rt,curve,4);
    CHECK(!rt.weapon_live_valid);
    return 0;
}

static int test_l8_light(void) {
    ValorLsParams p;
    valor_ls_params_init_defaults(&p);
    CHECK(p.burst_layer_mask == VALOR_BURST_LAYERS_ALL);
    p.debug_burst_scrub_enabled = true;
    p.global_intensity = 0.75f;
    p.burst_layer_mask = VALOR_BURST_LAYER_L8_LIGHT;
    ValorLsRawState raw = {.valid=true, .is_valor_longsword=true, .valor_active=true,
                           .world_pos={-15,24,100}};
    for (int mode = 0; mode <= 1; ++mode) {
        ValorLsRuntime rt = {0};
        p.burst_time_mode = mode;
        float scale = mode ? 1.0f : p.burst_duration/2;
        p.debug_burst_scrub_t = 0;
        valor_ls_runtime_update(&rt,&p,&raw,NULL,NULL,1.00f);
        CHECK(rt.burst_playing && !memcmp(rt.burst_anchor,raw.world_pos,sizeof(raw.world_pos)));
        CHECK(rt.ef2_shader_vec4[1] == 0 && rt.ef2_shader_vec4[2] == 0);
        p.debug_burst_scrub_t = 0.06f*scale;
        valor_ls_runtime_update(&rt,&p,&raw,NULL,NULL,1.05f);
        CHECK(fabsf(rt.ef2_shader_vec4[1]-0.375f) < 1e-5f && rt.ef2_shader_vec4[2] == 0);
        p.debug_burst_scrub_t = 0.14f*scale;
        valor_ls_runtime_update(&rt,&p,&raw,NULL,NULL,1.10f);
        CHECK(rt.ef2_shader_vec4[0] == rt.skirt_alpha*p.skirt_intensity*p.global_intensity);
        CHECK(rt.ef2_shader_vec4[1] == p.global_intensity && rt.ef2_shader_vec4[3] == 1);
        p.debug_burst_scrub_t = 0.25f*scale;
        valor_ls_runtime_update(&rt,&p,&raw,NULL,NULL,1.15f);
        CHECK(rt.ef2_shader_vec4[1] > 0 && rt.ef2_shader_vec4[1] < p.global_intensity);
        CHECK(fabsf(rt.ef2_shader_vec4[2]-0.5f) < 1e-5f);
        p.burst_layer_mask = VALOR_BURST_LAYERS_ALL & ~VALOR_BURST_LAYER_L8_LIGHT;
        valor_ls_runtime_update(&rt,&p,&raw,NULL,NULL,1.20f);
        CHECK(rt.ef2_shader_vec4[1] == 0 && rt.ef2_shader_vec4[2] == 0);
        p.burst_layer_mask = VALOR_BURST_LAYER_L8_LIGHT;
        p.debug_burst_scrub_t = 0.6f*scale;
        valor_ls_runtime_update(&rt,&p,&raw,NULL,NULL,1.25f);
        CHECK(rt.ef2_shader_vec4[1] == 0 && rt.ef2_shader_vec4[2] == 1);
        p.fx_burst_enabled = false;
        valor_ls_runtime_update(&rt,&p,&raw,NULL,NULL,1.30f);
        CHECK(rt.ef2_shader_vec4[1] == 0 && rt.ef2_shader_vec4[2] == 0);
        p.fx_burst_enabled = true;
    }
    return 0;
}

static int test_y_contour_slash(void) {
    const uint16_t common = VALOR_ACTION_GROUP_COMMON, ls = VALOR_ACTION_GROUP_LS;
    ValorLsParams p;
    valor_ls_params_init_defaults(&p);
    ValorLsRuntime rt = {0};
    float hilt[3] = {10, 100, 20}, tip[3] = {10, 100, 260};

    /* 1. Non-Valor ordinary LS attack (not from Hold-Y) must NOT emit any slash trail */
    ValorLsRawState raw = {.valid=true, .is_valor_longsword=true, .valor_active=false,
                           .action_group=ls, .action_id=0x10,
                           .prev_action_group=common, .prev_action_id=0x01};
    valor_ls_set_live_weapon_axis(&rt, hilt, tip);
    valor_ls_runtime_update(&rt, &p, &raw, NULL, NULL, 1.00f);
    CHECK(!rt.slash_active && !rt.valor_slash_active && !rt.y_slash_combo_active);
    CHECK(rt.trail_count == 0);

    /* 2. Non-Valor Hold-Y (1, 0x115) -> Y-followup attack (0x10, 0x57) -> solo Y-contour slash! */
    raw.action_group = common; raw.action_id = 0x115;
    valor_ls_runtime_update(&rt, &p, &raw, NULL, NULL, 1.05f);
    CHECK(rt.sheath_active && !rt.y_slash_combo_active);

    raw.prev_action_group = common; raw.prev_action_id = 0x115;
    raw.action_group = ls; raw.action_id = 0x57;
    valor_ls_runtime_update(&rt, &p, &raw, NULL, NULL, 1.10f);
    CHECK(rt.y_slash_combo_active && !rt.valor_slash_active && rt.slash_active);
    CHECK(rt.trail_count == 1 && rt.trail[0].flags == VALOR_SLASH_FLAG_Y_CONTOUR);

    /* 3. Subsequent chained follow-up move (0x10, 0x57 -> 0x10, 0x12) keeps Y-contour active! */
    raw.prev_action_group = ls; raw.prev_action_id = 0x57;
    raw.action_group = ls; raw.action_id = 0x12;
    tip[0] += 60;
    valor_ls_set_live_weapon_axis(&rt, hilt, tip);
    valor_ls_runtime_update(&rt, &p, &raw, NULL, NULL, 1.13f);
    CHECK(rt.y_slash_combo_active && !rt.valor_slash_active && rt.slash_active);
    CHECK(rt.trail_count == 2 && rt.trail[1].flags == VALOR_SLASH_FLAG_Y_CONTOUR);

    /* 4. Exiting group 0x10 (back to common idle/roll) immediately ends y_slash_combo_active */
    raw.prev_action_group = ls; raw.prev_action_id = 0x12;
    raw.action_group = common; raw.action_id = 0x01;
    valor_ls_runtime_update(&rt, &p, &raw, NULL, NULL, 1.18f);
    CHECK(!rt.y_slash_combo_active && !rt.slash_active);

    /* 5. In Valor mode, Hold-Y attack & follow-up STACKS both Valor + Y-contour flags! */
    raw.valor_active = true;
    raw.action_group = common; raw.action_id = 0x115;
    valor_ls_runtime_update(&rt, &p, &raw, NULL, NULL, 1.25f);
    raw.prev_action_group = common; raw.prev_action_id = 0x115;
    raw.action_group = ls; raw.action_id = 0x63;
    tip[0] += 60;
    valor_ls_set_live_weapon_axis(&rt, hilt, tip);
    valor_ls_runtime_update(&rt, &p, &raw, NULL, NULL, 1.28f);
    CHECK(rt.valor_slash_active && rt.y_slash_combo_active && rt.slash_active);
    CHECK(rt.trail_count > 0 &&
          rt.trail[rt.trail_count - 1].flags == (VALOR_SLASH_FLAG_VALOR | VALOR_SLASH_FLAG_Y_CONTOUR));
    return 0;
}

int main(void) {
    CHECK(test_y_transitions() == 0);
    CHECK(test_weapon_axis() == 0);
    CHECK(test_l8_light() == 0);
    CHECK(test_y_contour_slash() == 0);
    FakeMem mem;
    init_valor_ls_mem(&mem);

    ValorLsParams params;
    valor_ls_params_init_defaults(&params);

    ValorLsRuntime rt;
    valor_ls_runtime_reset(&rt);

    ValorLsRawState raw;
    float root[3] = { 10.0f, 0.0f, 20.0f };
    float wmat[16];
    make_weapon_mat(wmat, 10.0f, 100.0f, 20.0f);

    /* 0. Verify triple check accepts Valor LS and rejects Lance (w03) */
    CHECK(valor_ls_read_raw_state(fake_read, &mem, &raw));
    CHECK(raw.is_valor_longsword);

    wr_u8(mem.equip_buf, VALOR_EQUIP_OFF_WEAPON_TYPE, 3); /* Lance */
    CHECK(valor_ls_read_raw_state(fake_read, &mem, &raw));
    CHECK(!raw.is_valor_longsword);
    wr_u8(mem.equip_buf, VALOR_EQUIP_OFF_WEAPON_TYPE, VALOR_WEAPON_LONGSWORD);

    /* 1. Initial frame (not in Valor) -> no burst, no skirt */
    CHECK(valor_ls_read_raw_state(fake_read, &mem, &raw));
    valor_ls_runtime_update(&rt, &params, &raw, wmat, root, 1.00f);
    CHECK(!rt.burst_playing);
    CHECK(rt.skirt_alpha == 0.0f);

    /* 2. Enter Valor (0 -> 1 edge) -> burst triggers, skirt fades in, blade aura activates with level 4 */
    wr_u8(mem.player_buf, VALOR_OFF_VALOR_FLAG_BYTE, 0x40);
    wr_i32(mem.player_buf, VALOR_OFF_VALOR_GAUGE, 1000);
    wr_i32(mem.player_buf, VALOR_OFF_SPIRIT_LEVEL, 4);
    CHECK(valor_ls_read_raw_state(fake_read, &mem, &raw));
    valor_ls_runtime_update(&rt, &params, &raw, wmat, root, 1.05f);
    CHECK(rt.burst_playing);
    CHECK(rt.skirt_alpha > 0.0f);
    CHECK(rt.blade_aura_alpha > 0.0f);

    /* 3. Valor slash emits ribbon samples when blade moves quickly */
    wr_u16(mem.player_buf, VALOR_OFF_ACTION_GROUP, VALOR_ACTION_GROUP_LS);
    wr_u16(mem.player_buf, VALOR_OFF_ACTION_ID, 0x10U);
    CHECK(valor_ls_read_raw_state(fake_read, &mem, &raw));
    float hilt[3] = {10,100,20}, tip[3] = {10,100,260};
    valor_ls_set_live_weapon_axis(&rt,hilt,tip);
    valor_ls_runtime_update(&rt, &params, &raw, wmat, root, 1.10f);
    tip[0] += 50;
    valor_ls_set_live_weapon_axis(&rt,hilt,tip);
    valor_ls_runtime_update(&rt, &params, &raw, wmat, root, 1.12f);
    CHECK(rt.slash_active);
    CHECK(rt.trail_count == 2);

    /* 4. GP whiff (0x6B with guard window bit 0x10) must NOT trigger GP ribbon */
    wr_u16(mem.player_buf, VALOR_OFF_PREV_ACTION_GROUP, VALOR_ACTION_GROUP_LS);
    wr_u16(mem.player_buf, VALOR_OFF_PREV_ACTION_ID, 0x10U);
    wr_u16(mem.player_buf, VALOR_OFF_ACTION_GROUP, VALOR_ACTION_GROUP_LS);
    wr_u16(mem.player_buf, VALOR_OFF_ACTION_ID, 0x6BU);
    wr_u32(mem.player_buf, VALOR_OFF_ACTION_FLAGS, 0x10U);
    CHECK(valor_ls_read_raw_state(fake_read, &mem, &raw));
    valor_ls_runtime_update(&rt, &params, &raw, wmat, root, 1.20f);
    CHECK(!rt.gp_playing);

    /* 5. GP success derivation (0x6B -> 0x6D) MUST trigger GP ribbon */
    wr_u16(mem.player_buf, VALOR_OFF_PREV_ACTION_GROUP, VALOR_ACTION_GROUP_LS);
    wr_u16(mem.player_buf, VALOR_OFF_PREV_ACTION_ID, 0x6BU);
    wr_u16(mem.player_buf, VALOR_OFF_ACTION_GROUP, VALOR_ACTION_GROUP_LS);
    wr_u16(mem.player_buf, VALOR_OFF_ACTION_ID, 0x6DU);
    wr_f32(mem.player_buf, VALOR_OFF_ACTION_ELAPSED, 0.01f);
    CHECK(valor_ls_read_raw_state(fake_read, &mem, &raw));
    valor_ls_runtime_update(&rt, &params, &raw, wmat, root, 1.25f);
    CHECK(rt.gp_playing);

    /* 6. Hold-Y Brave Sheath (group 1, action 0x115) activates sheath spiral
     *    and Brave Sheath HP self-drain must NOT false-trigger hurt contour! */
    wr_u16(mem.player_buf, VALOR_OFF_ACTION_GROUP, VALOR_ACTION_GROUP_COMMON);
    wr_u16(mem.player_buf, VALOR_OFF_ACTION_ID, 0x115U);
    wr_i16(mem.player_buf, VALOR_OFF_HP_CUR, 146); /* self-drain while holding Y */
    CHECK(valor_ls_read_raw_state(fake_read, &mem, &raw));
    valor_ls_runtime_update(&rt, &params, &raw, wmat, root, 1.35f);
    CHECK(rt.sheath_active);
    CHECK(rt.sheath_alpha > 0.0f);
    CHECK(!rt.contour_playing);

    /* 7. Ordinary hit, gauge gain and non-Y damage must never produce a contour. */
    wr_u16(mem.player_buf, VALOR_OFF_PREV_ACTION_GROUP, VALOR_ACTION_GROUP_COMMON);
    wr_u16(mem.player_buf, VALOR_OFF_PREV_ACTION_ID, 0x115U);
    wr_u16(mem.player_buf, VALOR_OFF_ACTION_GROUP, VALOR_ACTION_GROUP_LS);
    wr_u16(mem.player_buf, VALOR_OFF_ACTION_ID, 0x01U);
    wr_i32(mem.player_buf, VALOR_OFF_SPIRIT_GAUGE, 25);
    wr_u8(mem.player_buf, VALOR_OFF_HIT_FLAG_333C, 1);
    CHECK(valor_ls_read_raw_state(fake_read, &mem, &raw));
    valor_ls_runtime_update(&rt, &params, &raw, wmat, root, 1.40f);
    CHECK(!rt.contour_playing && rt.contour_cooldown == 0);

    wr_u16(mem.player_buf, VALOR_OFF_PREV_ACTION_GROUP, VALOR_ACTION_GROUP_LS);
    wr_u16(mem.player_buf, VALOR_OFF_PREV_ACTION_ID, 0x01U);
    wr_u16(mem.player_buf, VALOR_OFF_ACTION_GROUP, VALOR_ACTION_GROUP_COMMON);
    wr_u16(mem.player_buf, VALOR_OFF_ACTION_ID, 0x04U);
    wr_i16(mem.player_buf, VALOR_OFF_HP_CUR, 110);
    wr_u8(mem.player_buf, VALOR_OFF_HURT_SOURCE, 2);
    CHECK(valor_ls_read_raw_state(fake_read, &mem, &raw));
    valor_ls_runtime_update(&rt, &params, &raw, wmat, root, 1.45f);
    CHECK(!rt.contour_playing && rt.contour_kind == 0 && rt.contour_cooldown == 0);

    const float anchor[] = {-24,35,123};
    valor_ls_trigger_test_contour(&rt, 1, anchor);
    CHECK(rt.contour_playing && rt.contour_kind == 1 && rt.contour_elapsed == 0);
    CHECK(!memcmp(rt.contour_anchor,anchor,sizeof(anchor)));
    valor_ls_trigger_test_contour(&rt, 2, raw.world_pos);
    CHECK(rt.contour_playing && rt.contour_kind == 2);
    CHECK(!memcmp(rt.contour_anchor,raw.world_pos,sizeof(raw.world_pos)));

    /* 8. Disabling master switch cleanly resets runtime so re-enabling does not replay stale VFX */
    params.master_enabled = false;
    valor_ls_runtime_update(&rt, &params, &raw, wmat, root, 2.00f);
    CHECK(!rt.contour_playing);
    CHECK(!rt.gp_playing);
    CHECK(rt.trail_count == 0);
    CHECK(!rt.has_prev);

    params.master_enabled = true;
    valor_ls_runtime_update(&rt, &params, &raw, wmat, root, 2.05f);
    CHECK(!rt.burst_playing); /* Already in Valor when re-enabled -> no false burst */

    printf("[OK] All 7 Valor LS effects, Y transitions, weapon axis and L8 packing passed!\n");
    return 0;
}
