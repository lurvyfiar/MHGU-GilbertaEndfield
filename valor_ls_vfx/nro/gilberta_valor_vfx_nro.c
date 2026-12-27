#include "shared/forge_sdk.h"

/* ============================================================================
 * GilbertaValorVfx.nro — Companion Forge NRO for GilbertaEndfield (MHGU 1.4.0)
 *
 * Verified ARM32 hooks (MHGU_MAIN_BASE = 0x200000):
 *   1. Option 1 Native Valor Weapon Blade Glow -> Gilberta Mint-Cyan (#5CF2E8):
 *      - 0x73AF7C (LR == 0x510D54, part == 2): 0x00FF8000 -> 0x00E8F25C (keep alpha)
 *      - 0x73B0E4 (LR == 0x510D68, part == 2): 0x00FF8000 -> 0x00E8F25C (keep alpha)
 *   2. Clean Vanilla Valor VFX Suppression (local Valor LS only):
 *      - 0x4825E4 (LR == 0x49E898, slot == 0x14, id == 0x8B): Valor Burst rays
 *      - 0x4826F4 (LR == 0x4AE81C, slot == 0x12, id == 0x8A): Hold-Y Sheath smoke
 *      - 0x4825C4 (LR == 0x4ABCBC, id == 0x89 + Y-action):    Hold-Y Follow-up / Y-Evade
 *   3. HARD GP PROTECTION:
 *      - Zero hooks on W07 weapon-specific managers (0x482624/44/BC/72C).
 *      - 100% of vanilla GP parry VFX (W07 ID 8/9, PEL UID 515/520) are preserved!
 *   4. Zero-I/O Skin Toggle Bridge:
 *      - Exported g_gilberta_vfx_bridge_v1 defaults to flags = 0 (100% vanilla).
 *      - GilbertaEndfield.dll resolves symbol via loader_find_symbol() and writes
 *        bitmask flags only when the skin/VFX toggles change.
 * ============================================================================ */

#define GILBERTA_BRIDGE_MAGIC           0x474C4256U /* "GLBV" */
#define GILBERTA_BRIDGE_VERSION         2U

#define GILBERTA_VFX_FLAG_RECOLOR_BLADE   (1U << 0)
#define GILBERTA_VFX_FLAG_HIDE_BURST      (1U << 1)
#define GILBERTA_VFX_FLAG_HIDE_SHEATH     (1U << 2)
#define GILBERTA_VFX_FLAG_HIDE_YBURST     (1U << 3)
#define GILBERTA_VFX_FLAG_MUTE_LOCAL_VO   (1U << 5)

typedef struct GilbertaVfxBridge {
    uint32_t          magic;
    uint32_t          version;
    volatile uint32_t flags;
    volatile uint32_t voice_seq;
    volatile uint32_t voice_dur_ms;
    char              voice_path[64];
} GilbertaVfxBridge;

FORGE_EXPORT __attribute__((used, aligned(4)))
GilbertaVfxBridge g_gilberta_vfx_bridge_v1 = {
    GILBERTA_BRIDGE_MAGIC,
    GILBERTA_BRIDGE_VERSION,
    0U,
    0U,
    0U,
    {0}
};

static uint32_t g_text_base = 0U;

static inline uint32_t A(uint32_t recomp_addr) {
    return mhgu_addr(g_text_base, recomp_addr);
}

static inline uint32_t rd_u32(const void *base, uint32_t off) {
    return *(const volatile uint32_t *)((const uint8_t *)base + off);
}

static inline uint16_t rd_u16(const void *base, uint32_t off) {
    return *(const volatile uint16_t *)((const uint8_t *)base + off);
}

static inline uint8_t rd_u8(const void *base, uint32_t off) {
    return *(const volatile uint8_t *)((const uint8_t *)base + off);
}

static inline const void *rd_ptr(const void *base, uint32_t off) {
    return (const void *)(uintptr_t)rd_u32(base, off);
}

static inline uint32_t bridge_flags(void) {
    return __atomic_load_n(&g_gilberta_vfx_bridge_v1.flags, __ATOMIC_ACQUIRE);
}

static bool local_valor_ls(const void *p) {
    if (!p || !g_text_base) return false;
    const void *mgr   = rd_ptr((const void *)(uintptr_t)g_text_base, 0x1885B58U);
    const void *slots = rd_ptr((const void *)(uintptr_t)g_text_base, 0x188CA48U);
    if (!mgr || !slots) return false;

    uint32_t idx = rd_u32(slots, 0x30U);
    if (idx >= 4U || rd_ptr(mgr, 0x1CU + 4U * idx) != p) return false;

    /* Verified MHGU 1.4.0 Longsword vtable + EquipInfo (weapon=7 LS, style=5 Valor) */
    if (rd_u32(p, 0x00U) != (g_text_base + 0x174CF64U)) return false;
    const void *eq = rd_ptr(p, 0x13C4U);
    if (!eq) return false;
    return (rd_u8(eq, 0x4D4U) == 7U) && (rd_u8(eq, 0x4D9U) == 5U);
}

static bool is_yburst_action(const void *player) {
    uint16_t group  = rd_u16(player, 0x2506U);
    uint16_t action = rd_u16(player, 0x250AU);
    if (group == 1U && action == 0x116U) return true;
    if (group == 0x10U &&
        (action == 0x56U || action == 0x57U ||
         (action >= 0x63U && action <= 0x66U) ||
         action == 0x86U)) {
        return true;
    }
    return false;
}

/* ============================================================================
 * 1. Valor Weapon Surface Glow Recolor (0x00FF8000 -> 0x00E8F25C #5CF2E8)
 * ============================================================================ */
typedef void (*SetRgb1Fn)(void *obj, uint32_t part, const uint32_t *rgba, uint32_t reset);
typedef void (*SetRgb2Fn)(void *obj, uint32_t part, const uint32_t *rgba);

static SetRgb1Fn orig_set_rgb1 = NULL;
static SetRgb2Fn orig_set_rgb2 = NULL;

__attribute__((noinline))
static void hook_set_rgb1(void *obj, uint32_t part, const uint32_t *rgba, uint32_t reset) {
    uintptr_t lr = (uintptr_t)__builtin_return_address(0);
    uint32_t recolored = 0U;
    if ((bridge_flags() & GILBERTA_VFX_FLAG_RECOLOR_BLADE) &&
        lr == A(0x510D54U) &&
        obj && part == 2U && rgba &&
        ((*rgba & 0x00FFFFFFU) == 0x00FF8000U) &&
        local_valor_ls(rd_ptr(obj, 0x30U))) {
        recolored = (*rgba & 0xFF000000U) | 0x00E8F25CU;
        rgba = &recolored;
    }
    orig_set_rgb1(obj, part, rgba, reset);
}

__attribute__((noinline))
static void hook_set_rgb2(void *obj, uint32_t part, const uint32_t *rgba) {
    uintptr_t lr = (uintptr_t)__builtin_return_address(0);
    uint32_t recolored = 0U;
    if ((bridge_flags() & GILBERTA_VFX_FLAG_RECOLOR_BLADE) &&
        lr == A(0x510D68U) &&
        obj && part == 2U && rgba &&
        ((*rgba & 0x00FFFFFFU) == 0x00FF8000U) &&
        local_valor_ls(rd_ptr(obj, 0x30U))) {
        recolored = (*rgba & 0xFF000000U) | 0x00E8F25CU;
        rgba = &recolored;
    }
    orig_set_rgb2(obj, part, rgba);
}

/* ============================================================================
 * 2. Vanilla Common Valor VFX Suppression (100% GP-Safe Isolation)
 * ============================================================================ */
typedef void *(*SpawnCommonFn)(void *player, uint32_t id, void *param, uint32_t flag);
typedef void *(*SpawnCommonSlotFn)(void *player, uint32_t slot, uint32_t id,
                                   void *param, uint32_t replace, uint32_t flag);
typedef void *(*SpawnCommonPersistFn)(void *player, uint32_t slot, uint32_t id,
                                      void *param, uint32_t replace);

static SpawnCommonFn        orig_spawn_common         = NULL;
static SpawnCommonSlotFn    orig_spawn_common_slot    = NULL;
static SpawnCommonPersistFn orig_spawn_common_persist = NULL;

__attribute__((noinline))
static void *hook_spawn_common(void *player, uint32_t id, void *param, uint32_t flag) {
    uintptr_t lr = (uintptr_t)__builtin_return_address(0);
    if ((bridge_flags() & GILBERTA_VFX_FLAG_HIDE_YBURST) &&
        lr == A(0x4ABCBCU) &&
        id == 0x89U &&
        local_valor_ls(player) &&
        is_yburst_action(player)) {
        return NULL;
    }
    return orig_spawn_common(player, id, param, flag);
}

__attribute__((noinline))
static void *hook_spawn_common_slot(void *player, uint32_t slot, uint32_t id,
                                    void *param, uint32_t replace, uint32_t flag) {
    uintptr_t lr = (uintptr_t)__builtin_return_address(0);
    if ((bridge_flags() & GILBERTA_VFX_FLAG_HIDE_BURST) &&
        lr == A(0x49E898U) &&
        slot == 0x14U &&
        id == 0x8BU &&
        local_valor_ls(player)) {
        return NULL;
    }
    return orig_spawn_common_slot(player, slot, id, param, replace, flag);
}

__attribute__((noinline))
static void *hook_spawn_common_persist(void *player, uint32_t slot, uint32_t id,
                                       void *param, uint32_t replace) {
    uintptr_t lr = (uintptr_t)__builtin_return_address(0);
    if ((bridge_flags() & GILBERTA_VFX_FLAG_HIDE_SHEATH) &&
        lr == A(0x4AE81CU) &&
        slot == 0x12U &&
        id == 0x8AU &&
        local_valor_ls(player)) {
        return NULL;
    }
    return orig_spawn_common_persist(player, slot, id, param, replace);
}

/* ============================================================================
 * 3. Local voice cue interception (BOTH cSoundManager request queues!)
 *    - Queue 1: main_text + 0x00BF07C4 (recomp 0x00DF07C4)
 *    - Queue 2: main_text + 0x00BF13B8 (recomp 0x00DF13B8) — used by uPlayer GP / Hunter Arts
 *    Suppresses all local player voice cues while the host waveOut engine is active,
 *    with a 1.5s anti-flicker grace window so brief off-screen / Hunter Art camera cuts
 *    cannot momentarily drop GILBERTA_VFX_FLAG_MUTE_LOCAL_VO.
 * ============================================================================ */
typedef uint32_t (*SoundRequestFn)(void *mgr, void *requester, uint32_t cue_id, uint32_t a3,
                                   uint32_t a4, uint32_t a5, uint32_t a6, uint32_t a7,
                                   uint32_t a8, uint32_t a9, uint32_t a10);
static SoundRequestFn orig_sound_request_q1 = NULL;
static SoundRequestFn orig_sound_request_q2 = NULL;

static volatile uint32_t g_vo_mute_grace_ms = 0U;

static const void *get_local_player(void) {
    if (!g_text_base) return NULL;
    const void *mgr   = rd_ptr((const void *)(uintptr_t)g_text_base, 0x1885B58U);
    const void *slots = rd_ptr((const void *)(uintptr_t)g_text_base, 0x188CA48U);
    if (!mgr || !slots) return NULL;
    uint32_t idx = rd_u32(slots, 0x30U);
    if (idx >= 4U) return NULL;
    return rd_ptr(mgr, 0x1CU + 4U * idx);
}

static bool is_vo_mute_active(void) {
    if (bridge_flags() & GILBERTA_VFX_FLAG_MUTE_LOCAL_VO) return true;
    return __atomic_load_n(&g_vo_mute_grace_ms, __ATOMIC_ACQUIRE) > 0U;
}

static bool is_player_voice_path(const char *path) {
    if (!path) return false;
    for (int i = 0; i < 58 && path[i]; ++i) {
        char c0 = (char)(path[i] | 0x20);
        char c1 = (char)(path[i + 1] | 0x20);
        char c2 = path[i + 2];
        char c3 = (char)(path[i + 3] | 0x20);
        char c4 = (char)(path[i + 4] | 0x20);
        if (c0 == 'p' && c1 == 'l' && (c2 == '\\' || c2 == '/') && c3 == 'v' && c4 == 'o') {
            return true;
        }
    }
    return false;
}

static bool is_local_player_voice_req(const void *requester, uint32_t owner_arg) {
    if (!requester || !g_text_base) return false;
    const void *local_p = get_local_player();
    if (!local_p) return false;

    /* Primary check: exact pointer match against uPlayer's voice rSoundRequest (+0x129C) */
    if (rd_ptr(local_p, 0x129CU) == requester) return true;

    /* Secondary safety net: any rSoundRequest owned by local_p whose resource path is pl\vo */
    if ((uintptr_t)owner_arg == (uintptr_t)local_p &&
        rd_u32(requester, 0x00U) == (g_text_base + 0x01794210U)) {
        const char *path = (const char *)((const uint8_t *)requester + 0x08U);
        if (is_player_voice_path(path)) return true;
    }
    return false;
}

static void notify_local_vo_muted(void) {
    GilbertaVfxBridge *b = &g_gilberta_vfx_bridge_v1;
    const char tag[] = "local_vo";
    for (unsigned i = 0; i < sizeof(tag); ++i) b->voice_path[i] = tag[i];
    b->voice_dur_ms = 0U;
    __atomic_add_fetch(&b->voice_seq, 1U, __ATOMIC_RELEASE);
}

__attribute__((noinline))
static uint32_t hook_sound_request_q1(void *mgr, void *requester, uint32_t cue_id, uint32_t a3,
                                      uint32_t a4, uint32_t a5, uint32_t a6, uint32_t a7,
                                      uint32_t a8, uint32_t a9, uint32_t a10) {
    if (is_vo_mute_active() && is_local_player_voice_req(requester, a3)) {
        notify_local_vo_muted();
        return 0U;
    }
    return orig_sound_request_q1(mgr, requester, cue_id, a3, a4, a5, a6, a7, a8, a9, a10);
}

__attribute__((noinline))
static uint32_t hook_sound_request_q2(void *mgr, void *requester, uint32_t cue_id, uint32_t a3,
                                      uint32_t a4, uint32_t a5, uint32_t a6, uint32_t a7,
                                      uint32_t a8, uint32_t a9, uint32_t a10) {
    if (is_vo_mute_active() && is_local_player_voice_req(requester, a3)) {
        notify_local_vo_muted();
        return 0U;
    }
    return orig_sound_request_q2(mgr, requester, cue_id, a3, a4, a5, a6, a7, a8, a9, a10);
}

/* ============================================================================
 * Safe Opcode-Verified Hook Installer & Forge Entrypoints
 * ============================================================================ */
static bool install_checked_hook(uint32_t recomp_addr, uint32_t op0, uint32_t op1,
                                 void *detour, void **out_orig, const char *label) {
    uint32_t addr = A(recomp_addr);
    const uint32_t *ins = (const uint32_t *)(uintptr_t)addr;
    if (ins[0] != op0 || ins[1] != op1) {
        forge_log(FORGE_LOG_WARN, "[GilbertaValorVfx] opcode mismatch at 0x%08X (%s): got %08X %08X",
                  recomp_addr, label, ins[0], ins[1]);
        return false;
    }
    ForgeHook hk = forge_hook_create((void *)(uintptr_t)addr, detour, out_orig);
    if (!hk.original || !*out_orig) {
        forge_log(FORGE_LOG_ERROR, "[GilbertaValorVfx] hook failed at 0x%08X (%s)", recomp_addr, label);
        return false;
    }
    return true;
}

static bool install_chainable_hook(uint32_t recomp_addr, void *detour, void **out_orig, const char *label) {
    uint32_t addr = A(recomp_addr);
    ForgeHook hk = forge_hook_create((void *)(uintptr_t)addr, detour, out_orig);
    if (!hk.original || !*out_orig) {
        forge_log(FORGE_LOG_ERROR, "[GilbertaValorVfx] hook failed at 0x%08X (%s)", recomp_addr, label);
        return false;
    }
    return true;
}

static void copy_name(char *dst, const char *src, int cap) {
    int i = 0;
    while (src[i] && i < cap - 1) { dst[i] = src[i]; ++i; }
    dst[i] = '\0';
}

FORGE_EXPORT void forge_onLoad(PluginInitParam *param) {
    if (!param) return;
    param->major = 2;
    param->minor = 0;
    param->patch = 0;
    copy_name(param->name, "Gilberta Valor VFX Companion", sizeof(param->name));
}

FORGE_EXPORT void forge_onInit(void) {
    g_text_base = forge_mem_getMainTextAddr();
    if (!g_text_base) {
        forge_log(FORGE_LOG_ERROR, "[GilbertaValorVfx] main text base unavailable");
        return;
    }
    int ok = 0;
    ok += install_checked_hook(0x73AF7CU, 0xE92D4BF0U, 0xE28DB018U, (void *)hook_set_rgb1,             (void **)&orig_set_rgb1,             "SetRGB1");
    ok += install_checked_hook(0x73B0E4U, 0xE92D4BF0U, 0xE28DB018U, (void *)hook_set_rgb2,             (void **)&orig_set_rgb2,             "SetRGB2");
    ok += install_checked_hook(0x4825C4U, 0xE302C630U, 0xE790000CU, (void *)hook_spawn_common,         (void **)&orig_spawn_common,         "SpawnCommon");
    ok += install_checked_hook(0x4825E4U, 0xE302C630U, 0xE790000CU, (void *)hook_spawn_common_slot,    (void **)&orig_spawn_common_slot,    "SpawnCommonSlot");
    ok += install_checked_hook(0x4826F4U, 0xE302C630U, 0xE790000CU, (void *)hook_spawn_common_persist, (void **)&orig_spawn_common_persist, "SpawnCommonPersist");
    /* Native sound request Queue 1 (g_text_base + 0x00BF07C4U -> recomp 0x00DF07C4U) */
    ok += install_chainable_hook(0xDF07C4U, (void *)hook_sound_request_q1, (void **)&orig_sound_request_q1, "SoundRequestVoiceQ1");
    /* Native sound request Queue 2 (g_text_base + 0x00BF13B8U -> recomp 0x00DF13B8U) */
    ok += install_chainable_hook(0xDF13B8U, (void *)hook_sound_request_q2, (void **)&orig_sound_request_q2, "SoundRequestVoiceQ2");
    forge_log(FORGE_LOG_INFO, "[GilbertaValorVfx] initialized (%d/7 hooks active, bridge=0x%08X)",
              ok, (uint32_t)(uintptr_t)&g_gilberta_vfx_bridge_v1);
}

FORGE_EXPORT void forge_onUpdate(float dt) {
    if (bridge_flags() & GILBERTA_VFX_FLAG_MUTE_LOCAL_VO) {
        __atomic_store_n(&g_vo_mute_grace_ms, 1500U, __ATOMIC_RELEASE);
    } else {
        uint32_t rem = __atomic_load_n(&g_vo_mute_grace_ms, __ATOMIC_ACQUIRE);
        if (rem > 0U) {
            /* Clamp per-frame drain to 50ms so hitstop / loading stalls cannot expire grace immediately */
            uint32_t step = (dt > 0.0f && dt < 0.05f) ? (uint32_t)(dt * 1000.0f) : 16U;
            if (step == 0U) step = 1U;
            __atomic_store_n(&g_vo_mute_grace_ms, (rem > step) ? (rem - step) : 0U, __ATOMIC_RELEASE);
        }
    }
}
