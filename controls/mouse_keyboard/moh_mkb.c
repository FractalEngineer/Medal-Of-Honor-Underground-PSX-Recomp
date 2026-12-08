#include "mod_plugins.h"
#include "moh_mkb.h"
#include "psx_keybinds.h"
#include "mod_input_binding.h"
#include "cpu_state.h"
#include "psx_openxr.h"
#include "psx_cycle_freeze.h"

#include <stdint.h>
#include <stdio.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#ifndef PSX_NO_DEBUG_TOOLS
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
static atomic_uint diagnostic_request;
static int diagnostic_capture;
static int diagnostic_aim;
static atomic_uint diagnostic_event_state;
static uint32_t diagnostic_event_motion;
static uint64_t diagnostic_event_ticks;
#endif

#define PLUGIN_ID "mohu.input.mouse-keyboard"
#define SP_PLAYER_ROOT 0x800AA17Cu
#define SP_PLAYER_INPUT_OFFSET 0x3FCu
#define SP_PLAYER_CLASS 1u
#define SP_PAUSE 0x800A70F0u
#define SP_FRONTEND_ACTIVE 0x800A5110u
#define SP_GAMEPLAY_ACTIVE 0x800A0480u
#define MP_PLAYER2_ROOT 0x800A3608u
#define MP_PLAYER_INPUT_OFFSET 0x400u

#define PSX_R2 0x0200u
#define PSX_START 0x0008u

#define SNIPER_WEAPON_ID 5u
#define CAMERA_WEAPON_ID 7u

static int native_aim_weapon(uint32_t weapon) {
    return weapon == SNIPER_WEAPON_ID || weapon == CAMERA_WEAPON_ID;
}

static int leaves_native_aim(uint32_t previous, int aiming) {
    return aiming && native_aim_weapon(previous);
}

/* Leaving native aim for an optical weapon with the aim button still held must
 * not ease up from focal 400: the native view is already zoomed. */
static int keeps_aim_zoom(uint32_t previous, uint32_t next, int aiming) {
    return leaves_native_aim(previous, aiming) &&
        mohu_mkb_zoom_supported(next);
}

static int active;
static int mouse_captured;
static uint32_t mouse_strafe = 128;
static MohuMkbMouse mouse;
static uint32_t direct_player, prepared_camera, prepared_result;
static int preparing;
static int wheel_steps, requested_slot = -1, selecting_slot = -1;
static double wheel_remainder;
static int profile_context = -1;
static double mouse_gain = 0.5, scoped_gain = 0.4;
static double aimed_zoom = 1.25;
/* Default-off experiment: one late, rollback-only view between native draws. */
static int fresh_view_enabled, fresh_view_ready, fresh_view_running;
static int fresh_view_probe;
static uint32_t fresh_view_args[4], fresh_view_projection[3];
static uint32_t fresh_view_owner, fresh_view_camera, fresh_view_tick;
static uint64_t fresh_view_next, fresh_view_cost;
static uint64_t mouse_input_ticks, native_input_ticks;

static void pump_mouse(void) {
    (void)mohu_mkb_pump_local_mouse();
#ifndef PSX_NO_DEBUG_TOOLS
    if (atomic_load_explicit(&diagnostic_event_state, memory_order_acquire) == 2u) {
        const unsigned motion = diagnostic_event_motion;
        mouse_input_ticks = diagnostic_event_ticks;
        mohu_mkb_mouse_motion(&mouse, (int)(motion >> 16) - 2048,
                              (int)(motion & 0xFFFFu) - 2048);
        atomic_store_explicit(&diagnostic_event_state, 0u, memory_order_release);
    }
#endif
}
enum { FORWARD, BACKWARD, LEFT, RIGHT, FIRE, AIM, RELOAD, USE, JUMP, CROUCH,
       NEXT_WEAPON, PREV_WEAPON, PAUSE, OBJECTIVES, MENU_UP, MENU_DOWN,
       MENU_LEFT, MENU_RIGHT, MENU_CONFIRM, MENU_BACK, ACTION_COUNT };
static const struct { const char* id; const char* defaults; } actions[ACTION_COUNT] = {
    {"forward", "key:26"}, {"backward", "key:22"},
    {"left", "key:4"}, {"right", "key:7"},
    {"fire", "mouse:1,key:40"}, {"aim", "mouse:3"},
    {"reload", "key:21"}, {"use", "key:8"},
    {"jump", "key:44,key:42"}, {"crouch", "key:224"},
    {"next_weapon", "key:20,wheel:down"}, {"prev_weapon", "wheel:up"},
    {"pause", "key:19"}, {"objectives", "key:43"},
    {"menu_up", "key:26,key:82"}, {"menu_down", "key:22,key:81"},
    {"menu_left", "key:4,key:80"}, {"menu_right", "key:7,key:79"},
    {"menu_confirm", "key:8,key:40,mouse:1"}, {"menu_back", "key:20,key:42"}
};
static PSXModInputBindings bindings[ACTION_COUNT];
static int cycle_held[2];
static int zoom_held;
static double zoom_amount;
static uint32_t reticle_stack;
static void reset_look(void);

static int integer_option(const char* name, int fallback, int minimum, int maximum) {
    char value[16], *end;
    if (!psx_mod_option_value(PLUGIN_ID, "mouse-keyboard", name, value, sizeof(value)))
        return fallback;
    const long number = strtol(value, &end, 10);
    return end != value && !*end && number >= minimum && number <= maximum ? (int)number : fallback;
}

static void refresh_sensitivity(void) {
    mouse_gain = integer_option("look_sensitivity", 5, 1, 10) / 10.0;
    scoped_gain = integer_option("aim_sensitivity", 4, 1, 10) / 10.0;
    aimed_zoom = integer_option("aimed_zoom", 125, 100, 250) / 100.0;
}

static int sensitivity_changed(const char* option, const char* value);

static int direct_mode_supported(uint32_t mode) {
    return mode == 7u || mode == 8u || mode == 9u;
}

static uint32_t code_hash(uint32_t address, uint32_t size) {
    uint32_t hash = 2166136261u;
    for (uint32_t i = 0; i < size; ++i)
        hash = (hash ^ psx_mod_read_byte(address + i)) * 16777619u;
    return hash;
}

static void reset_look(void) {
    mohu_mkb_mouse_reset(&mouse);
    direct_player = prepared_camera = 0;
    preparing = 0;
    reticle_stack = 0;
    fresh_view_ready = 0;
    fresh_view_next = 0;
    mouse_input_ticks = native_input_ticks = 0;
    if (fresh_view_enabled && !g_psx_render_pass_active) psx_mod_render_mono_reset();
}

static void reset_weapon_input(void) {
    wheel_steps = 0;
    wheel_remainder = 0;
    requested_slot = selecting_slot = -1;
    cycle_held[0] = cycle_held[1] = 0;
}

/* Only this session's host profile is replaced. Physical pads and saved
 * profiles remain owned by the framework; configured host actions fold below. */
static const PsxPlayerBinds profile = {0};

static void refresh_bindings(void) {
    for (int i = 0; i < ACTION_COUNT; ++i) {
        char id[64], value[96];
        snprintf(id, sizeof(id), "bind_%s", actions[i].id);
        if (!psx_mod_option_value(PLUGIN_ID, "mouse-keyboard", id, value, sizeof(value)) ||
            !psx_mod_parse_input_bindings(value, &bindings[i]))
            (void)psx_mod_parse_input_bindings(actions[i].defaults, &bindings[i]);
    }
}

static SDL_Scancode control_code(PSXModInputBinding binding) {
    return binding.kind == PSX_MOD_BIND_MOUSE ? PSXKB_MOUSE_SC(binding.code) :
        binding.kind == PSX_MOD_BIND_KEY ? (SDL_Scancode)binding.code : SDL_SCANCODE_UNKNOWN;
}

static int raw_down(PSXModInputBinding binding, const uint8_t* keys, uint32_t buttons) {
    if (binding.kind == PSX_MOD_BIND_KEY) return keys && keys[binding.code];
    if (binding.kind == PSX_MOD_BIND_MOUSE) return (buttons & (1u << (binding.code - 1))) != 0;
    return 0;
}

static void contextual_controls(int suppress_held) {
    const uint8_t* keys = SDL_GetKeyboardState(NULL);
    const uint32_t buttons = SDL_GetMouseState(NULL, NULL);
    /* Also release old bindings removed while held. They no longer occur in
     * the action table, but must not remain suppressed after their key-up. */
    for (int sc = 1; sc < SDL_NUM_SCANCODES; ++sc)
        if (!keys || !keys[sc]) psx_keybinds_release_control(1, (SDL_Scancode)sc);
    for (int button = 1; button <= 5; ++button)
        if (!(buttons & (1u << (button - 1))))
            psx_keybinds_release_control(1, PSXKB_MOUSE_SC(button));
    if (!suppress_held) return;
    for (int i = 0; i < ACTION_COUNT; ++i)
        for (int j = 0; j < bindings[i].count; ++j) {
            const PSXModInputBinding binding = bindings[i].input[j];
            const SDL_Scancode sc = control_code(binding);
            if (!sc) continue;
            if (raw_down(binding, keys, buttons)) psx_keybinds_suppress_control(1, sc);
        }
}

static int action_down(int action, const uint8_t* keys, uint32_t buttons) {
    for (int i = 0; i < bindings[action].count; ++i) {
        const PSXModInputBinding binding = bindings[action].input[i];
        if (!psx_keybinds_control_suppressed(1, control_code(binding)) &&
            raw_down(binding, keys, buttons)) return 1;
    }
    return 0;
}

static int sensitivity_changed(const char* option, const char* value) {
    (void)value;
    if (!strncmp(option, "bind_", 5)) {
        contextual_controls(1);
        refresh_bindings();
        contextual_controls(1);
        reset_weapon_input();
    } else if (!strcmp(option, "look_sensitivity") || !strcmp(option, "aim_sensitivity") ||
               !strcmp(option, "aimed_zoom")) {
        refresh_sensitivity();
    } else return 0;
    reset_look();
    return 1;
}

static uint32_t split_screen_player2(void) {
    const uint32_t player = psx_mod_read_word(MP_PLAYER2_ROOT);
    if (player < 0x800B0000u || player > 0x801FC000u || (player & 3u) ||
        psx_mod_read_word(player + 8u) != SP_PLAYER_CLASS)
        return 0;
    const uint32_t input = psx_mod_read_word(player + 0x39Cu);
    return input == player + MP_PLAYER_INPUT_OFFSET ? player : 0;
}

static uint32_t owned_player_input(void) {
    if (!psx_mod_game_started() || psx_openxr_session_active() ||
        split_screen_player2()) return 0;
    const uint32_t player = psx_mod_read_word(SP_PLAYER_ROOT);
    if (player < 0x800B0000u || player > 0x801FC000u || (player & 3u) ||
        psx_mod_read_word(player + 8u) != SP_PLAYER_CLASS)
        return 0;
    const uint32_t input = psx_mod_read_word(player + 0x39Cu);
    return input == player + SP_PLAYER_INPUT_OFFSET ? input : 0;
}

/* Mission debriefs and the codename/save screens keep the stale campaign
 * player and input objects, so those pointers cannot identify a frontend. The
 * native scene state flips to frontend=1, gameplay=0 there, while the pause
 * menu keeps the gameplay pair (and is already handled by SP_PAUSE). */
static int frontend_active(void) {
    return psx_mod_read_word(SP_FRONTEND_ACTIVE) == 1u &&
           psx_mod_read_word(SP_GAMEPLAY_ACTIVE) == 0u;
}

static int in_menu(void) {
    return !owned_player_input() || psx_mod_read_word(SP_PAUSE) != 0 ||
           frontend_active();
}

static int refresh_profile(void) {
    const int menu = in_menu();
    contextual_controls(profile_context >= 0 && profile_context != menu);
    if (profile_context == menu) return 1;
    if (!psx_keybinds_set_session_player(1, &profile)) return 0;
    reset_weapon_input();
    profile_context = menu;
    return 1;
}

static void input_context(void) {
    (void)refresh_profile();
}

static uint32_t owned_camera(uint32_t player) {
    const uint32_t camera = psx_mod_read_word(0x800AA160u);
    if ((camera & 3u) || camera < 0x800B0000u || camera > 0x801FC000u ||
        psx_mod_read_word(camera + 8u) != 2u ||
        psx_mod_read_word(camera + 0x39Cu) != camera + 0x3FCu ||
        psx_mod_read_word(camera + 0x380u) != 0x8004A744u) return 0;
    const uint32_t handle = psx_mod_read_word(camera + 0x408u);
    if (!handle || (handle & 0xFFFFu) >= 512u ||
        psx_mod_read_word(0x800AA1A0u + 4u * (handle & 0xFFFFu)) != player)
        return 0;
    return camera;
}

/* The mounted player and gun updates resolve the same actor handle. */
static uint32_t mounted_gun(uint32_t input) {
    if (!input || !(psx_mod_read_word(input) & 0x4000u)) return 0;
    const uint32_t player = input - SP_PLAYER_INPUT_OFFSET;
    if (psx_mod_read_word(player + 0x380u) != 0x80088B7Cu ||
        code_hash(0x80088B7Cu, 0x584u) != 0x9AA0A7D3u ||
        code_hash(0x8006806Cu, 0x6E0u) != 0x16508E60u) return 0;
    const uint32_t handle = psx_mod_read_word(input + 0x1BCu);
    if (!handle || (handle & 0xFFFFu) >= 512u) return 0;
    const uint32_t gun = psx_mod_read_word(0x800AA1A0u + 4u * (handle & 0xFFFFu));
    if (gun < 0x800B0000u || gun > 0x801FC000u || (gun & 3u) ||
        psx_mod_read_word(gun + 8u) != 0x1772u ||
        psx_mod_read_word(gun + 0x380u) != 0x8006806Cu ||
        !psx_mod_read_word(gun + 0x70u)) return 0;
    return gun;
}

static int mounted_target(uint32_t gun, int32_t* anchor, int* limit) {
    const uint32_t model = psx_mod_read_word(gun + 0x114u);
    if (model < 0x800B0000u || model > 0x801FF000u || (model & 3u)) return 0;
    const uint32_t definition = psx_mod_read_word(model + 8u);
    if (definition < 0x800B0000u || definition > 0x801FF000u || (definition & 3u)) return 0;
    if (psx_mod_read_word(definition) == 0x17BB2CA0u) {
        *anchor = 0; *limit = 0; return 1;
    }
    const uint32_t other = psx_mod_read_word(gun + 0x84u);
    if (other) {
        if (other < 0x800B0000u || other > 0x801FC000u || (other & 3u) ||
            !(psx_mod_read_word(other + 12u) & 0x400000u)) return 0;
        *anchor = (int32_t)psx_mod_read_word(other + 0x240u);
        *limit = 330;
    } else {
        const uint32_t parent = psx_mod_read_word(gun + 0x1Cu);
        if (parent < 0x800B0000u || parent > 0x801FF000u || (parent & 3u)) return 0;
        const uint32_t base = psx_mod_read_word(parent + 4u);
        if (base < 0x800B0000u || base > 0x801FF000u || (base & 3u)) return 0;
        *anchor = (int32_t)(int16_t)psx_mod_read_half(base + 0x1Au) * 65536;
        *limit = 660;
    }
    return 1;
}

static int captured(void) {
#ifndef PSX_NO_DEBUG_TOOLS
    return mouse_captured || diagnostic_capture;
#else
    return mouse_captured;
#endif
}

static int firearm_zoom_eligible(uint32_t input) {
    return input && captured() && !psx_mod_read_word(SP_PAUSE) &&
        mohu_mkb_zoom_supported(psx_mod_read_byte(input + 93u));
}

static int firearm_zooming(uint32_t input) {
    return firearm_zoom_eligible(input) && zoom_amount > 0;
}

static int aim_held(void) {
    int held = zoom_held;
#ifndef PSX_NO_DEBUG_TOOLS
    held |= diagnostic_aim;
#endif
    return held;
}

static int firearm_aiming(uint32_t input) {
    return firearm_zoom_eligible(input) && aim_held();
}

/* Mounted guns use the same reticle packets but do not pass through the
 * player's zoom classifier, so treat an active mount as aimed for the HUD. */
static int reticle_aiming(uint32_t input) {
    return firearm_aiming(input) || (input && mounted_gun(input) != 0);
}

static double firearm_zoom_ratio(void) {
    return 1 + (aimed_zoom - 1) * mohu_mkb_zoom_ease(zoom_amount);
}

static void firearm_focal(CPUState* cpu, uint32_t site) {
    if (!cpu || !active || g_psx_render_pass_active) return;
    const uint32_t input = owned_player_input();
    if (!firearm_zoom_eligible(input)) return;
    if (site == 0x8008A0E8u && cpu->gpr[16] == input &&
        cpu->gpr[17] == input - SP_PLAYER_INPUT_OFFSET && cpu->gpr[2] == 400u &&
        code_hash(0x800892C8u, 0xF20u) == 0xF4D6C439u) {
        zoom_amount = mohu_mkb_zoom_step(zoom_amount, firearm_aiming(input));
        cpu->gpr[2] = (uint32_t)lround(400 * firearm_zoom_ratio());
        if (zoom_amount > 0) psx_mod_counter_add("mohu.mkb.firearm.zoom", 1);
    } else if (site == 0x8008D854u && cpu->gpr[4] == input - SP_PLAYER_INPUT_OFFSET &&
               cpu->gpr[19] == input &&
               code_hash(0x8008D81Cu, 0x1058u) == 0x787AC4B0u) {
        cpu->gpr[2] = 400u; /* Refresh the ordinary crosshair ray at zoom >400. */
    } else if (site == 0x8008ABACu && cpu->gpr[16] == input &&
               cpu->gpr[17] == input - SP_PLAYER_INPUT_OFFSET &&
               code_hash(0x8008AB84u, 0x160u) == 0xED5849B4u) {
        /* Native held-weapon rendering normally requires focal length 400.
         * Bypass only that visibility comparison, keeping the real zoom. */
        cpu->gpr[3] = 400u;
        psx_mod_counter_add("mohu.mkb.firearm.weapon.visible", 1);
    }
}

/* R2 still owns the native sniper scope and objective-camera view. Only the
 * control-mode result and the two locomotion tests see ordinary walking
 * semantics; the real aim flags remain available to camera, weapon and HUD
 * consumers. */
static void sniper_controls(CPUState* cpu, uint32_t site) {
    if (!cpu || !active || !captured() || g_psx_render_pass_active ||
        psx_mod_read_word(SP_PAUSE)) return;
    firearm_focal(cpu, site);
    const uint32_t input = owned_player_input();
    if (!input || !native_aim_weapon(psx_mod_read_byte(input + 93u))) return;
    const uint32_t player = input - SP_PLAYER_INPUT_OFFSET;
    if (site == 0x800894FCu) {
        const uint32_t weapon = psx_mod_read_byte(input + 93u);
        const uint32_t stationary = weapon == CAMERA_WEAPON_ID ? 6u : 2u;
        if (cpu->gpr[17] == player && cpu->gpr[16] == input &&
            cpu->gpr[2] == stationary &&
            code_hash(0x80087790u, 0xBCu) == 0x8728EEBCu) {
            cpu->gpr[2] = 7u;
            psx_mod_counter_add("mohu.mkb.scope.walk", 1);
        }
    } else if (site == 0x8008D854u && cpu->gpr[4] == player &&
               cpu->gpr[19] == input && (psx_mod_read_word(input) & 0x20u) &&
               code_hash(0x8008D81Cu, 0x1058u) == 0x787AC4B0u) {
        /* Native walking normally skips its cached ray at scope zoom (>400).
         * Keep the actual zoom for projection and refresh the ray normally. */
        cpu->gpr[2] = 400u;
    } else if ((site == 0x8008D9D8u || site == 0x8008D9E4u ||
                site == 0x8008DA00u || site == 0x8008E06Cu) &&
               cpu->gpr[22] == player && cpu->gpr[19] == input &&
               (psx_mod_read_word(input) & 0x20u) &&
               code_hash(0x8008D81Cu, 0x1058u) == 0x787AC4B0u) {
        /* Scope artwork is centred. Its ray must not inherit the ordinary
         * weapon's movable reticle or native off-centre target-score blend. */
        if (site == 0x8008D9D8u) cpu->gpr[4] = 256u;
        else if (site == 0x8008D9E4u) cpu->gpr[3] = cpu->gpr[2];
        /* The focal-plane vector is signed 16-bit. Zoom >2047 would wrap Z
         * behind the player; centre rays can use the ordinary 400-unit plane. */
        else if (site == 0x8008DA00u) cpu->gpr[2] = 400u;
        else cpu->gpr[18] = cpu->gpr[30];
    } else if ((site == 0x8008EB3Cu || site == 0x8008EB50u) &&
               cpu->gpr[20] == player && cpu->gpr[16] == input &&
               code_hash(0x8008EAF0u, 0xF04u) == 0x389240BCu) {
        cpu->gpr[2] &= ~0x20u;
    }
}

static int precise_view(CPUState* cpu, uint32_t site) {
    if (!cpu || site != 0x8004C2BCu || !active || !captured() ||
        g_psx_render_pass_active || psx_mod_read_word(SP_PAUSE)) return 0;
    const uint32_t input = owned_player_input();
    const uint32_t player = input ? input - SP_PLAYER_INPUT_OFFSET : 0;
    const uint32_t camera = player ? owned_camera(player) : 0;
    if (!camera || direct_player != player || cpu->gpr[4] != camera + 0x4E0u ||
        cpu->gpr[5] != camera || cpu->gpr[31] != 0x8004C5B8u ||
        !direct_mode_supported(psx_mod_read_word(input + 0x1D4u)) ||
        (psx_mod_read_word(camera + 0x498u) & 0x1800u) ||
        code_hash(0x8004C2BCu, 0x250u) != 0xB7059F78u ||
        code_hash(0x8004C50Cu, 0x204u) != 0xFD960C32u) return 0;
    int32_t eye[3], translation[3];
    int16_t rotation[9];
    for (unsigned i = 0; i < 3; ++i)
        eye[i] = (int32_t)psx_mod_read_word(camera + 0x220u + 4u * i);
    mohu_mkb_view_matrix((int32_t)psx_mod_read_word(player + 0x23Cu),
        (int32_t)psx_mod_read_word(player + 0x240u), eye, rotation, translation);
    const uint32_t matrix = camera + 0x4FCu;
    for (unsigned i = 0; i < 9; ++i)
        psx_mod_write_half(matrix + 2u * i, (uint16_t)rotation[i]);
    for (unsigned i = 0; i < 3; ++i)
        psx_mod_write_word(matrix + 0x14u + 4u * i, (uint32_t)translation[i]);
    cpu->gpr[2] = (uint32_t)translation[2];
    psx_mod_counter_add("mohu.mkb.view.precise", 1);
    return 1;
}

static void precise_shot(CPUState* cpu, uint32_t site) {
    if (!cpu || site != 0x80076CB8u || !active || !captured() ||
        g_psx_render_pass_active || psx_mod_read_word(SP_PAUSE)) return;
    const uint32_t input = owned_player_input();
    if (!input || psx_mod_read_byte(input + 93u) != SNIPER_WEAPON_ID ||
        !(psx_mod_read_word(input) & 0x20u)) return;
    const uint32_t shot = cpu->gpr[16], sp = cpu->gpr[29];
    if (shot < 0x800B0000u || shot > 0x801FC000u || (shot & 3u) ||
        psx_mod_read_word(shot + 8u) != 0x13F6u || cpu->gpr[17] != shot + 0x354u ||
        sp < 0x800B0000u || sp > 0x801FFF00u ||
        psx_mod_read_word(sp + 0x44u) != 0x8004860Cu ||
        psx_mod_read_word(sp + 0x40u) != input - SP_PLAYER_INPUT_OFFSET ||
        code_hash(0x80076C28u, 0x104u) != 0xD4FD2F11u) return;
    int32_t origin[3], target[3];
    int16_t rotation[9];
    for (unsigned i = 0; i < 3; ++i) {
        origin[i] = (int32_t)psx_mod_read_word(shot + 0x220u + 4u * i);
        target[i] = (int32_t)psx_mod_read_word(input + 0x1B0u + 4u * i);
    }
    if (!mohu_mkb_shot_matrix(origin, target, rotation)) return;
    for (unsigned i = 0; i < 9; ++i)
        psx_mod_write_half(shot + 0x354u + 2u * i, (uint16_t)rotation[i]);
    psx_mod_counter_add("mohu.mkb.scope.shot.precise", 1);
}

static void scoped_origin(CPUState* cpu, uint32_t site) {
    if (!cpu || !active || !captured() || g_psx_render_pass_active ||
        psx_mod_read_word(SP_PAUSE) || site < 0x800481A0u || site > 0x800481A8u) return;
    const uint32_t input = owned_player_input();
    const int scoped = input && native_aim_weapon(psx_mod_read_byte(input + 93u)) &&
        (psx_mod_read_word(input) & 0x20u);
    if (!input || (!scoped && !firearm_zooming(input)) || cpu->gpr[2] != input ||
        cpu->gpr[17] != input + 0x1B0u) return;
    const uint32_t shot = cpu->gpr[16];
    const uint32_t camera = owned_camera(input - SP_PLAYER_INPUT_OFFSET);
    if (!camera || shot < 0x800B0000u || shot > 0x801FC000u || (shot & 3u)) return;
    const uint32_t type = psx_mod_read_word(shot + 8u);
    if (cpu->gpr[18] != shot + 0x220u ||
        (type != 0x13F6u && type != 0x13F7u && type != 0x13F1u) ||
        code_hash(0x8004815Cu, 0xDCu) != 0x073B3393u) return;
    /* A zoomed viewmodel may not refresh the normal muzzle cache.
     * Use this scope's current eye for construction, without changing that cache. */
    const unsigned axis = (site - 0x800481A0u) / 4u;
    cpu->gpr[8u + axis] = psx_mod_read_word(camera + 0x220u + 4u * axis);
    if (!axis) psx_mod_counter_add(scoped ? "mohu.mkb.scope.origin" : "mohu.mkb.firearm.origin", 1);
}

/* The native aim-assist target sits below the camera axis, so every weapon
 * reticle and shot lands low. Rebuild that target on the camera's forward
 * axis at the native range, which keeps the reticle and the shot together at
 * screen centre for firearms, throwables, the camera and the mounted gun. */
static void center_aim_target(CPUState* cpu, uint32_t site) {
    if (!cpu || site != 0x8008E204u || !active || !captured() ||
        g_psx_render_pass_active || psx_mod_read_word(SP_PAUSE) ||
        code_hash(0x8008D81Cu, 0x1058u) != 0x787AC4B0u) return;
    const uint32_t input = owned_player_input();
    if (!input || cpu->gpr[19] != input) return;
    const uint32_t player = input - SP_PLAYER_INPUT_OFFSET;
    const uint32_t camera = owned_camera(player);
    if (!camera) return;
    int32_t eye[3], target[3], centered[3];
    for (unsigned i = 0; i < 3; ++i) {
        eye[i] = (int32_t)psx_mod_read_word(camera + 0x220u + 4u * i);
        target[i] = (int32_t)psx_mod_read_word(input + 0x1B0u + 4u * i);
    }
    if (!mohu_mkb_center_target(eye, target,
            (int32_t)psx_mod_read_word(player + 0x23Cu),
            (int32_t)psx_mod_read_word(player + 0x240u), centered)) return;
    for (unsigned i = 0; i < 3; ++i)
        psx_mod_write_word(input + 0x1B0u + 4u * i, (uint32_t)centered[i]);
    psx_mod_counter_add("mohu.mkb.aim.center", 1);
}

/* This is the previously measured camera-before-player boundary. Apply the
 * complete displacement here, before the native view matrix and firing ray
 * are rebuilt. No pad curve, VBlank pulse, delta-time multiplier or turn cap. */
static double look_gain(uint32_t input) {
    if (firearm_zooming(input)) {
        const double blend = mohu_mkb_zoom_ease(zoom_amount);
        return (mouse_gain * (1 - blend) + scoped_gain * blend) / firearm_zoom_ratio();
    }
    if (native_aim_weapon(psx_mod_read_byte(input + 93u)) &&
        (psx_mod_read_word(input) & 0x20u))
        return scoped_gain * 400.0 / fmax(400.0, psx_mod_read_word(input + 0xACu));
    return mouse_gain;
}

typedef struct FreshViewRequest {
    uint32_t args[4], projection[3], player, camera;
    int32_t pitch, yaw;
} FreshViewRequest;

static void fresh_view_run(CPUState* cpu, uint32_t input);

static int fresh_view_draw(CPUState* cpu, void* user, uint32_t alpha) {
    (void)alpha;
    const FreshViewRequest* req = (const FreshViewRequest*)user;
    const uint32_t context = 0x800A7138u;
    const uint32_t index = psx_mod_read_word(context + 0x2204u);
    uint32_t ot = psx_mod_read_word(context + 0x2218u);
    if (index > 1 || ot < 0x80000000u || ot > 0x801FF800u || (ot & 3u)) return 0;
    int32_t eye[3], translation[3];
    int16_t rotation[9];
    for (unsigned i = 0; i < 3; ++i)
        eye[i] = (int32_t)psx_mod_read_word(req->camera + 0x220u + 4u * i);
    mohu_mkb_view_matrix(req->pitch, req->yaw, eye, rotation, translation);
    for (unsigned i = 0; i < 9; ++i)
        psx_mod_write_half(req->camera + 0x4FCu + 2u * i, (uint16_t)rotation[i]);
    for (unsigned i = 0; i < 3; ++i)
        psx_mod_write_word(req->camera + 0x510u + 4u * i, (uint32_t)translation[i]);
    psx_mod_write_word(req->player + 0x23Cu, (uint32_t)req->pitch);
    psx_mod_write_word(req->player + 0x240u, (uint32_t)req->yaw);
    memcpy(cpu->gte_ctrl + 24, req->projection, sizeof req->projection);
    const uint32_t ra = cpu->gpr[31];
    const uint32_t env = context + 16u + 184u * index;
    /* The transaction captures the y=0 surface regardless of the native
     * double-buffer index; redirect the replay's draw environment there. */
    psx_mod_write_half(env + 2u, 0u);
    psx_mod_write_half(env + 6u, 240u);
    psx_mod_write_half(env + 10u, 0u);
    (void)psx_mod_call_guest(cpu, 0x80018BB8u, ra, env, 0, 0, 0);
    static const uint32_t setup[] = {0xE3000000u, 0xE403BDFFu, 0xE5000000u,
                                     0xE100060Au, 0xE2000000u, 0xE6000000u};
    for (unsigned i = 0; i < sizeof setup / sizeof setup[0]; ++i)
        psx_mod_write_word(0x1F801810u, setup[i]);
    psx_mod_write_word(0x1F801810u, 0x02000000u);
    psx_mod_write_word(0x1F801810u, 0u);
    psx_mod_write_word(0x1F801810u, (240u << 16) | 512u);
    (void)psx_mod_call_guest(cpu, 0x80053BB4u, ra,
        req->args[0], req->args[1], req->args[2], req->args[3]);
    ot = psx_mod_read_word(context + 0x2218u);
    if (ot < 0x80000000u || ot > 0x801FF800u || (ot & 3u)) return 0;
    (void)psx_mod_call_guest(cpu, 0x80018B48u, ra, ot + 511u * 4u, 0, 0, 0);
    psx_mod_render_input_stamp(mouse_input_ticks, 0, 0);
    return 1;
}

static void native_view_stamp(CPUState* cpu, uint32_t site) {
    if (!cpu || site != 0x80018B48u || !active || g_psx_render_pass_active ||
        cpu->gpr[31] != 0x80053D38u || !native_input_ticks) return;
    const uint32_t context = 0x800A7138u;
    const uint32_t index = psx_mod_read_word(context + 0x2204u);
    if (index > 1u) return;
    const uint32_t env = context + 16u + 184u * index;
    psx_mod_render_input_stamp(native_input_ticks, psx_mod_read_half(env),
                               psx_mod_read_half(env + 2u));
}

static int fresh_view_skip(CPUState* cpu, uint32_t site) {
    (void)cpu;
    if (!fresh_view_enabled || !fresh_view_running || !g_psx_render_pass_active) return 0;
    if (site == 0x80053CFCu) return code_hash(site, 80u) == 0xA7A38EA0u;
    if (site == 0x8009D828u) return code_hash(site, 440u) == 0x77C771DEu;
    if (site == 0x8004356Cu) return code_hash(site, 1588u) == 0x5B83DE00u;
    return 0;
}

static void fresh_view_frame(CPUState* cpu, uint32_t site) {
    if (!fresh_view_enabled || !active || !cpu || g_psx_render_pass_active ||
        site != 0x80053BB4u) return;
    psx_mod_counter_add("mohu.mkb.fresh.frame", 1);
    fresh_view_ready = 0;
    const uint32_t input = owned_player_input();
    const uint32_t player = input ? input - SP_PLAYER_INPUT_OFFSET : 0;
    const uint32_t camera = player ? owned_camera(player) : 0;
    if (!captured() || !camera || player != direct_player || in_menu() ||
        (psx_mod_read_word(input) & 0x4000u) || native_aim_weapon(psx_mod_read_byte(input + 93u)) ||
        !direct_mode_supported(psx_mod_read_word(input + 0x1D4u)) ||
        code_hash(0x80053BB4u, 240u) != 0xA2BCF1A9u ||
        code_hash(0x80017628u, 376u) != 0xC04D3214u ||
        code_hash(0x8009D828u, 440u) != 0x77C771DEu ||
        code_hash(0x80053CFCu, 80u) != 0xA7A38EA0u ||
        code_hash(0x8004356Cu, 1588u) != 0x5B83DE00u ||
        code_hash(0x80018B48u, 112u) != 0x8A6D3CE2u ||
        code_hash(0x80018BB8u, 192u) != 0x232CC04Bu) {
        psx_mod_counter_add("mohu.mkb.fresh.guard", 1);
        psx_mod_render_mono_reset();
        return;
    }
    for (unsigned i = 0; i < 4; ++i) fresh_view_args[i] = cpu->gpr[4u + i];
    memcpy(fresh_view_projection, cpu->gte_ctrl + 24, sizeof fresh_view_projection);
    fresh_view_owner = player;
    fresh_view_camera = camera;
    fresh_view_tick = psx_mod_read_word(0x80031A6Cu);
    fresh_view_ready = 1;
    psx_mod_counter_add("mohu.mkb.fresh.armed", 1);
    if (fresh_view_probe) fresh_view_run(cpu, input);
}

static void fresh_view_wait(CPUState* cpu, uint32_t site) {
    if (!fresh_view_enabled || !fresh_view_ready || !cpu ||
        g_psx_render_pass_active || site != 0x80017628u || cpu->gpr[4] != UINT32_MAX) return;
    psx_mod_counter_add("mohu.mkb.fresh.wait", 1);
    const uint32_t ra = cpu->gpr[31];
    if (ra != 0x8009D85Cu && ra != 0x8009D884u &&
        ra != 0x8009D8B8u && ra != 0x8009D8F0u) {
#ifndef PSX_NO_DEBUG_TOOLS
        static uint32_t reported_ra;
        if (reported_ra != ra) {
            reported_ra = ra;
            fprintf(stderr, "mohu-mkb-fresh: other VSync query ra=%08X caller=%08X tick=%u elapsed=%u\n", ra,
                    psx_mod_read_word(cpu->gpr[29] + 16u), psx_mod_read_word(0x80031A6Cu),
                    psx_mod_read_word(0x80031A6Cu) - fresh_view_tick);
        }
#endif
        return;
    }
    psx_mod_counter_add("mohu.mkb.fresh.wait_site", 1);
    const uint32_t elapsed = psx_mod_read_word(0x80031A6Cu) - fresh_view_tick;
    const uint32_t input = owned_player_input();
    if (!input || input - SP_PLAYER_INPUT_OFFSET != fresh_view_owner ||
        owned_camera(fresh_view_owner) != fresh_view_camera || !captured() || in_menu() || elapsed > 2u) {
        fresh_view_ready = 0;
        psx_mod_render_mono_reset();
        return;
    }
    /* Run only inside the native wait, outside IRQ/device service. Borrow
     * the existing pacer's idle interval; never move its deadline or guest
     * clock. Sampling happens AFTER the host wait, immediately before draw. */
    const uint64_t frequency = SDL_GetPerformanceFrequency();
    const uint64_t period = frequency / 120u;
    const uint64_t deadline = psx_mod_render_mono_deadline();
    if (!deadline) return;
    uint64_t now = SDL_GetPerformanceCounter();
    if (!fresh_view_next || now > fresh_view_next + period)
        fresh_view_next = now;
    for (unsigned views = 0; views < 2u && fresh_view_ready; ++views) {
        const uint64_t cost = fresh_view_cost ? fresh_view_cost : period;
        const uint64_t reserve = cost + cost / 4u + frequency / 1000u;
        const uint64_t at = fresh_view_next > now ? fresh_view_next : now;
        if (at >= deadline || reserve >= deadline - at) {
            psx_mod_counter_add("mohu.mkb.fresh.budget", 1);
            break;
        }
        while ((now = SDL_GetPerformanceCounter()) < at) {
            if (at - now > frequency / 500u) SDL_Delay(1);
        }
        fresh_view_run(cpu, input);
        fresh_view_next += period;
        now = SDL_GetPerformanceCounter();
    }
}

static void fresh_view_run(CPUState* cpu, uint32_t input) {
    pump_mouse();
    /* Focus/capture can be revoked by the late event pump. */
    if (!fresh_view_ready || !captured() || in_menu() ||
        owned_player_input() != input) return;
    FreshViewRequest req = {0};
    memcpy(req.args, fresh_view_args, sizeof req.args);
    memcpy(req.projection, fresh_view_projection, sizeof req.projection);
    req.player = fresh_view_owner; req.camera = fresh_view_camera;
    if (!mohu_mkb_mouse_preview_angles(&mouse, look_gain(input),
            (int32_t)psx_mod_read_word(req.player + 0x23Cu),
            (int32_t)psx_mod_read_word(req.player + 0x240u), &req.pitch, &req.yaw)) return;
    PSXModRenderPass rect = {sizeof rect, 0, 0, 0, 512, 240};
    const uint64_t start = SDL_GetPerformanceCounter();
    fresh_view_running = 1;
    int ok = psx_mod_render_mono(cpu, &rect, fresh_view_draw, &req);
    fresh_view_running = 0;
    if (ok && !fresh_view_probe) ok = psx_mod_render_mono_present();
    const uint64_t duration = SDL_GetPerformanceCounter() - start;
    fresh_view_cost = duration;
    psx_mod_counter_add(ok ? "mohu.mkb.fresh.rendered" : "mohu.mkb.fresh.refused", 1);
#ifndef PSX_NO_DEBUG_TOOLS
    if (fresh_view_probe)
        fprintf(stderr, "mohu-mkb-fresh: probe ok=%d duration_ms=%.3f\n", ok,
                1000.0 * (double)duration / (double)SDL_GetPerformanceFrequency());
#endif
    /* An expensive replay must not repeatedly slow the native clock. */
    if (!ok || (!fresh_view_probe && duration > SDL_GetPerformanceFrequency() / 120u)) {
        psx_mod_render_mono_reset();
        fresh_view_ready = 0;
        psx_mod_counter_add("mohu.mkb.fresh.disabled", 1);
    }
}

static void fresh_view_wait_entry(CPUState* cpu, uint32_t site) {
    if (!fresh_view_enabled || !fresh_view_ready || !cpu ||
        g_psx_render_pass_active || site != 0x8009D828u) return;
    psx_mod_counter_add("mohu.mkb.fresh.wait_entry", 1);
}

static void direct_camera(CPUState* cpu, uint32_t site) {
    if (!cpu || site != 0x8004A744u || !active || g_psx_render_pass_active) return;
#ifndef PSX_NO_DEBUG_TOOLS
    const unsigned request = atomic_exchange_explicit(&diagnostic_request, 0, memory_order_acquire);
    if ((request & 15u) == 3u) {
        requested_slot = (int)(request >> 4) - 1;
    } else if ((request & 15u) == 4u) {
        wheel_steps = (int)(request >> 4) - 16;
    } else if ((request & 15u) == 5u) {
        diagnostic_aim = (request >> 4) != 0;
        diagnostic_capture = 1;
    } else if (request) {
        reset_look();
        diagnostic_capture = request != 1u;
        if (!diagnostic_capture) diagnostic_aim = 0;
        if (diagnostic_capture) {
            const int dx = (int)((request >> 16) & 0xFFFu) - 2048;
            const int dy = (int)((request >> 4) & 0xFFFu) - 2048;
            mohu_mkb_mouse_motion(&mouse, dx, dy);
        }
    }
#endif
    if (!cpu || site != 0x8004A744u || !active || !captured() ||
        g_psx_render_pass_active) return;
    const uint32_t input = owned_player_input();
    const uint32_t player = input ? input - SP_PLAYER_INPUT_OFFSET : 0;
    const uint32_t camera = player ? owned_camera(player) : 0;
    const uint32_t mode = input ? psx_mod_read_word(input + 0x1D4u) : 0;
    if (!camera || cpu->gpr[4] != camera || cpu->gpr[31] != 0x800784DCu ||
        psx_mod_read_word(SP_PAUSE) || !direct_mode_supported(mode) ||
        code_hash(0x800892C8u, 0xF20u) != 0xF4D6C439u ||
        code_hash(0x8004A744u, 0x1E8u) != 0xA707D113u ||
        code_hash(0x8008D81Cu, 0x1058u) != 0x787AC4B0u ||
        code_hash(0x8008AD04u, 0x130u) != 0xC1B54110u) {
        reset_look();
        return;
    }
    prepared_camera = 0;
    direct_player = player;
    pump_mouse();
    int64_t dyaw = 0, dpitch = 0;
    mohu_mkb_mouse_take_scaled(&mouse, look_gain(input), &dyaw, &dpitch);
    native_input_ticks = mouse_input_ticks;
    const int32_t old_pitch = (int32_t)psx_mod_read_word(player + 0x23Cu);
    int32_t pitch, yaw;
    mohu_mkb_angles(old_pitch, (int32_t)psx_mod_read_word(player + 0x240u),
                    dpitch, dyaw, &pitch, &yaw);
    const uint32_t gun = mounted_gun(input);
    if (gun) {
        int32_t anchor, target, applied;
        int limit;
        if (!mounted_target(gun, &anchor, &limit)) { reset_look(); return; }
        const uint32_t definition = psx_mod_read_word(psx_mod_read_word(gun + 0x114u) + 8u);
        const uint32_t camera_input = camera + 0x3FCu;
        const int32_t center = (int16_t)psx_mod_read_half(gun + 0x226u) +
            (int16_t)psx_mod_read_half(definition + 0xDCu) -
            (int16_t)psx_mod_read_half(player + 0x21Eu);
        const int32_t old_target = (int32_t)psx_mod_read_word(camera_input + 0x28u);
        if (!mohu_mkb_mounted_pitch(center,
                (int16_t)psx_mod_read_half(camera_input + 0x26u),
                (int16_t)psx_mod_read_half(camera_input + 0x2Eu),
                psx_mod_read_word(gun + 0x84u) != 0,
                pitch, &target, &applied)) { reset_look(); return; }
        pitch = applied;
        psx_mod_write_word(camera_input + 0x28u, (uint32_t)target);
        psx_mod_write_word(camera_input + 0x1Cu,
            psx_mod_read_word(camera_input + 0x1Cu) + (uint32_t)target - (uint32_t)old_target);
    }
    if (gun && dyaw) {
        int32_t anchor;
        int limit;
        if (!mounted_target(gun, &anchor, &limit)) { reset_look(); return; }
        yaw = mohu_mkb_mounted_yaw((int32_t)psx_mod_read_word(gun + 0x240u),
                                    anchor, dyaw, limit);
        psx_mod_write_word(gun + 0x240u, (uint32_t)yaw);
    }
    psx_mod_write_word(player + 0x23Cu, (uint32_t)pitch);
    psx_mod_write_word(player + 0x240u, (uint32_t)yaw);
    psx_mod_write_word(input + 0x184u, (uint32_t)pitch);
    psx_mod_write_word(input + 0x190u, (uint32_t)yaw);
    if (!gun && pitch != old_pitch && (mode == 7u || mode == 9u)) {
        const uint32_t camera_input = camera + 0x3FCu;
        const uint32_t old_target = psx_mod_read_word(camera_input + 0x28u);
        preparing = 1;
        prepared_result = psx_mod_call_guest(cpu, 0x8008AD04u, 0x8008F9C8u,
            player, input, camera_input, 0);
        preparing = 0;
        psx_mod_write_word(camera_input + 0x1Cu,
            psx_mod_read_word(camera_input + 0x1Cu) +
            psx_mod_read_word(camera_input + 0x28u) - old_target);
        prepared_camera = camera;
    }
    psx_mod_counter_add("mohu.mkb.look.update", 1);
    if (dyaw || dpitch) psx_mod_counter_add("mohu.mkb.look.motion", 1);
}

static void direct_adjust(CPUState* cpu, uint32_t site) {
    if (!cpu || !active || !captured() || !direct_player ||
        g_psx_render_pass_active || psx_mod_read_word(SP_PAUSE) ||
        owned_player_input() != direct_player + SP_PLAYER_INPUT_OFFSET) return;
    const uint32_t input = direct_player + SP_PLAYER_INPUT_OFFSET;
    const uint32_t mode = psx_mod_read_word(input + 0x1D4u);
    if (!direct_mode_supported(mode)) return;
    if (site == 0x8008F984u) {
        if (cpu->gpr[20] != direct_player || cpu->gpr[16] != input) return;
        /* The neutral pad's pitch-centering must not pull the mouse target
         * back after the camera update. Keep native ray construction intact. */
        psx_mod_write_word(input + 0x184u, psx_mod_read_word(direct_player + 0x23Cu));
        psx_mod_write_word(input + 0x190u, psx_mod_read_word(direct_player + 0x240u));
    } else if (cpu->gpr[22] == direct_player && cpu->gpr[19] == input) {
        cpu->gpr[2] = 0; /* Suppress only the measured angular increment store. */
    }
}

static int prepared_pitch(CPUState* cpu, uint32_t site) {
    if (!cpu || preparing || !prepared_camera || !direct_player ||
        site != 0x8008AD04u || cpu->gpr[4] != direct_player ||
        cpu->gpr[5] != direct_player + SP_PLAYER_INPUT_OFFSET ||
        cpu->gpr[6] != prepared_camera + 0x3FCu ||
        cpu->gpr[31] != 0x8008F9C8u) return 0;
    prepared_camera = 0;
    cpu->gpr[2] = prepared_result;
    return 1;
}

static void restored(void) {
    reset_look();
    reset_weapon_input();
    mouse_captured = 0;
    zoom_held = 0;
    zoom_amount = 0;
    mouse_strafe = 128;
#ifndef PSX_NO_DEBUG_TOOLS
    diagnostic_capture = 0;
    diagnostic_aim = 0;
    atomic_store_explicit(&diagnostic_request, 0, memory_order_release);
#endif
}

static void selected_weapon(CPUState* cpu, uint32_t site) {
    if (cpu && selecting_slot >= 0 && site == 0x800891D0u &&
        cpu->gpr[17] == owned_player_input() &&
        cpu->gpr[18] == cpu->gpr[17] - SP_PLAYER_INPUT_OFFSET)
        cpu->gpr[2] = (uint32_t)selecting_slot;
}

static void weapon_update(CPUState* cpu, uint32_t site) {
    if (!active || !cpu || site != 0x800892C8u || g_psx_render_pass_active) return;
    const uint32_t input = owned_player_input();
    if (!input || psx_mod_read_word(SP_PAUSE) ||
        cpu->gpr[4] != input - SP_PLAYER_INPUT_OFFSET || cpu->gpr[31] != 0x800784DCu)
        return;
    if (requested_slot < 0 && !wheel_steps) return;
    const uint32_t count = psx_mod_read_word(0x800AB5B4u);
    const uint32_t current = psx_mod_read_byte(input + 92u);
    if (!count || count > 8 || current >= count ||
        code_hash(0x800891ACu, 0x11Cu) != 0x5A361CFBu) {
        reset_weapon_input(); return;
    }
    int16_t reserve[8], clip[8];
    uint16_t flags[8];
    for (unsigned i = 0; i < count; ++i) {
        reserve[i] = (int16_t)psx_mod_read_half(input + 0x5Eu + 2u * i);
        clip[i] = (int16_t)psx_mod_read_half(input + 0x6Eu + 2u * i);
        const uint32_t weapon = psx_mod_read_byte(0x800ABAD4u + i);
        if (weapon >= 18u) { reset_weapon_input(); return; }
        flags[i] = psx_mod_read_half(0x800AB60Cu + weapon * 68u + 42u);
    }
    const int slot = mohu_mkb_weapon_slot(reserve, clip, flags, count, current, wheel_steps, requested_slot);
    if (requested_slot >= 0) requested_slot = -1;
    else wheel_steps += wheel_steps > 0 ? -1 : 1;
    if (slot < 0 || (unsigned)slot == current) return;
    /* Reuse the full native switch routine. Only its next-slot result is
     * replaced for this call; inventory, ammo and viewmodel setup stay native. */
    const uint32_t previous = psx_mod_read_byte(input + 93u);
    selecting_slot = slot;
    (void)psx_mod_call_guest(cpu, 0x800891ACu, 0x800784DCu,
        input - SP_PLAYER_INPUT_OFFSET, input, 0, 0);
    selecting_slot = -1;
    const int aiming = aim_held();
    if (leaves_native_aim(previous, aiming)) {
        /* The camera's native aim target stays far ahead when the weapon
         * switches. The owned update moves the actor toward that target in
         * one step, so snap the target back to the current position and drop
         * any pending displacement before the update continues. */
        const uint32_t player = input - SP_PLAYER_INPUT_OFFSET;
        for (unsigned i = 0; i < 3; ++i) {
            psx_mod_write_word(input + 0x98u + 4u * i,
                psx_mod_read_word(player + 0x220u + 4u * i));
            psx_mod_write_word(player + 0x204u + 4u * i, 0);
        }
        psx_mod_counter_add("mohu.mkb.weapon.move.hold", 1);
    }
    if (keeps_aim_zoom(previous, psx_mod_read_byte(input + 93u), aiming)) {
        zoom_amount = 1;
        psx_mod_counter_add("mohu.mkb.weapon.zoom.hold", 1);
    }
    psx_mod_counter_add("mohu.mkb.weapon.select", 1);
}

#ifndef PSX_NO_DEBUG_TOOLS
/* Explicit diagnostic input to this same update path; the debug thread only
 * queues a request. It never reads or writes guest state. */
static int test_motion(const char* args, char* reply, int capacity) {
    int dx, dy, used = 0;
    if (sscanf(args, "event %d %d %n", &dx, &dy, &used) == 2 && used &&
        !args[used] && dx >= -2048 && dx < 2048 && dy >= -2048 && dy < 2048) {
        unsigned empty = 0;
        if (!atomic_compare_exchange_strong_explicit(&diagnostic_event_state, &empty, 1u,
                memory_order_acquire, memory_order_relaxed)) return 0;
        diagnostic_event_ticks = SDL_GetPerformanceCounter();
        diagnostic_event_motion = ((unsigned)(dx + 2048) << 16) | (unsigned)(dy + 2048);
        atomic_store_explicit(&diagnostic_event_state, 2u, memory_order_release);
    } else if (!strcmp(args, "release")) {
        atomic_store_explicit(&diagnostic_request, 1, memory_order_release);
    } else if (sscanf(args, "aim %d %n", &dx, &used) == 1 && used &&
               !args[used] && (dx == 0 || dx == 1)) {
        atomic_store_explicit(&diagnostic_request, ((unsigned)dx << 4) | 5u, memory_order_release);
    } else if (sscanf(args, "motion %d %d %n", &dx, &dy, &used) == 2 &&
               used && !args[used] && dx >= -2048 && dx < 2048 &&
               dy >= -2048 && dy < 2048) {
        const unsigned request = ((unsigned)(dx + 2048) << 16) |
                                 ((unsigned)(dy + 2048) << 4) | 2u;
        atomic_store_explicit(&diagnostic_request, request, memory_order_release);
    } else if (sscanf(args, "select %d %n", &dx, &used) == 1 && used &&
               !args[used] && dx >= 1 && dx <= 8) {
        atomic_store_explicit(&diagnostic_request, ((unsigned)dx << 4) | 3u, memory_order_release);
    } else if (sscanf(args, "wheel %d %n", &dx, &used) == 1 && used &&
               !args[used] && dx >= -8 && dx <= 8 && dx) {
        atomic_store_explicit(&diagnostic_request, ((unsigned)(dx + 16) << 4) | 4u, memory_order_release);
    } else return 0;
    snprintf(reply, capacity, "queued");
    return 1;
}
#endif

/* Only this renderer's visibility-test scratch register changes. Later reads
 * of the real flags retain native scope/style selection; no aim flag is ever
 * written to the player. The complete supported renderer is byte-guarded. */
static void native_reticle(CPUState* cpu, uint32_t address) {
    const uint32_t input = owned_player_input();
    if (!active || !cpu || (address != 0x8008C1B4u && address != 0x8008C1FCu) || !input ||
        cpu->gpr[6] != input || cpu->gpr[16] != input - SP_PLAYER_INPUT_OFFSET ||
        psx_mod_read_word(SP_PAUSE) != 0 ||
        (native_aim_weapon(psx_mod_read_byte(input + 93u)) &&
         (psx_mod_read_word(input) & 0x20u))) return;
    uint32_t hash = 2166136261u;
    for (uint32_t p = 0x8008C124u; p < 0x8008C620u; ++p)
        hash = (hash ^ psx_mod_read_byte(p)) * 16777619u;
    if (hash != 0x71C28163u) return;
    const int aiming = reticle_aiming(input);
    if (address == 0x8008C1B4u) {
        reticle_stack = aiming ? cpu->gpr[29] : 0;
        if (aiming) {
            cpu->gpr[2] |= 0x20u;
            psx_mod_counter_add("mohu.mkb.reticle.visible", 1);
        } else cpu->gpr[2] &= ~0x20u;
    } else if (!aiming) {
        cpu->gpr[2] = 0; /* Skip the optional non-aimed reticle path too. */
        psx_mod_counter_add("mohu.mkb.reticle.hidden", 1);
    }
}

static void tighten_reticle(CPUState* cpu, uint32_t site) {
    if (!cpu || !active || site != 0x8008C5D4u || !reticle_stack ||
        cpu->gpr[29] != reticle_stack || g_psx_render_pass_active ||
        !reticle_aiming(owned_player_input()) ||
        code_hash(0x8008C124u, 0x4FCu) != 0x71C28163u) return;
    const uint32_t base = cpu->gpr[22] - 48u;
    const uint32_t physical = base & 0x1FFFFFFFu;
    if (physical < 0xB0000u || physical > 0x1FFFC0u || (base & 3u)) return;
    const int16_t centre[2] = {(int16_t)cpu->gpr[19], (int16_t)cpu->gpr[20]};
    int16_t screen_centre[2];
    mohu_mkb_screen_centre(psx_mod_display_width(), psx_mod_display_height(),
        screen_centre);
    const int16_t original[8][2] = {{0,-12},{0,-5},{0,12},{0,5},
                                   {-18,0},{-8,0},{18,0},{8,0}};
    const int16_t tight[8][2] = {{0,-8},{0,-3},{0,8},{0,3},
                                {-12,0},{-5,0},{12,0},{5,0}};
    /* Only the four ordinary line packets, with every original coordinate
     * validated. Scope/special reticles and weapon accuracy are untouched.
     * The native reticle sits below the camera axis; redraw it at screen
     * centre so it matches the centred shot target. */
    for (unsigned p = 0; p < 8; ++p)
        for (unsigned axis = 0; axis < 2; ++axis)
            if ((int16_t)psx_mod_read_half(base + 16u * (p / 2u) + 8u + 4u * (p % 2u) + 2u * axis)
                != centre[axis] + original[p][axis]) return;
    for (unsigned p = 0; p < 8; ++p)
        for (unsigned axis = 0; axis < 2; ++axis)
            psx_mod_write_half(base + 16u * (p / 2u) + 8u + 4u * (p % 2u) + 2u * axis,
                (uint16_t)(screen_centre[axis] + original[p][axis] +
                    lround((tight[p][axis] - original[p][axis]) * mohu_mkb_zoom_ease(zoom_amount))));
    reticle_stack = 0;
    psx_mod_counter_add("mohu.mkb.firearm.reticle.tight", 1);
}

static int mouse_eligible(uint32_t native_buttons) {
    if ((native_buttons & PSX_START) == 0) return 0;
    const uint32_t input = owned_player_input();
    return input && psx_mod_read_word(SP_PAUSE) == 0 ? 1 : 0;
}

static void mouse_event(const PSXModMouseEvent* event) {
    if (!event || event->struct_size != sizeof(*event)) return;
#ifndef PSX_NO_DEBUG_TOOLS
    /* An explicitly injected diagnostic stream has no focused SDL window.
     * Its release command/session reset owns its lifetime; physical capture
     * resets must not silently cancel a headless render/latency probe. */
    if (diagnostic_capture && event->type == PSX_MOD_MOUSE_RESET) return;
#endif
    if (event->type == PSX_MOD_MOUSE_RESET ||
        event->type == PSX_MOD_MOUSE_ACQUIRED ||
        event->type == PSX_MOD_MOUSE_HOLD_RELEASE) {
        reset_look();
        reset_weapon_input();
        mouse_captured = event->type == PSX_MOD_MOUSE_ACQUIRED;
#ifndef PSX_NO_DEBUG_TOOLS
        if (!diagnostic_capture) {
#endif
        zoom_held = 0;
        zoom_amount = 0;
#ifndef PSX_NO_DEBUG_TOOLS
        }
#endif
        mouse_strafe = 128;
    } else if (event->type == PSX_MOD_MOUSE_MOTION) {
        mohu_mkb_mouse_motion(&mouse, event->dx, event->dy);
        mouse_input_ticks = SDL_GetPerformanceCounter();
    } else if (event->type == PSX_MOD_MOUSE_WHEEL && mouse_captured) {
        double whole;
        wheel_remainder = modf(wheel_remainder + event->dy, &whole);
        const int direction = whole > 0 ? 1 : -1;
        for (int action = NEXT_WEAPON; action <= PREV_WEAPON; ++action)
            for (int i = 0; i < bindings[action].count; ++i)
                if (bindings[action].input[i].kind == PSX_MOD_BIND_WHEEL &&
                    bindings[action].input[i].code == direction) {
                    wheel_steps = (int)fmax(-16, fmin(16, wheel_steps +
                        fabs(whole) * (action == NEXT_WEAPON ? 1 : -1)));
                    break;
                }
    }
}

static void mouse_sample(uint64_t now_ns, PSXModMouseOutput* output) {
    (void)now_ns;
    if (!output || output->struct_size != sizeof(*output)) return;
    output->override_right = 1;
    output->ry = 128;
    /* Underground strafes on RX. Keyboard strafe is presented here so the
     * generic right-stick takeover gate does not mistake A/D for mouse-look. */
    output->rx = mouse_strafe;
}

/* Work on the resolved pad so native sticks survive and R2 cannot be
 * reasserted by the physical-button merge after our suppression. */
static int gameplay_pad(const PSXModPadFrame* frame, PSXModPadOutput* out) {
    zoom_held = 0;
    if (!frame || !out || frame->struct_size != sizeof(*frame) ||
        out->struct_size != sizeof(*out)) return 0;
    if (psx_openxr_session_active() || split_screen_player2()) return 0;

    uint8_t filtered_keys[SDL_NUM_SCANCODES];
    psx_keybinds_host_keys(SDL_GetKeyboardState(NULL), filtered_keys);
    const uint32_t buttons = SDL_GetMouseState(NULL, NULL);
    int down[ACTION_COUNT];
    for (int i = 0; i < ACTION_COUNT; ++i)
        down[i] = action_down(i, filtered_keys, buttons);
    if (in_menu()) {
        zoom_amount = 0;
        out->buttons = mohu_mkb_menu_buttons((uint16_t)out->buttons,
            down[MENU_LEFT], down[MENU_RIGHT], down[MENU_UP], down[MENU_DOWN],
            down[MENU_CONFIRM], down[MENU_BACK]);
        if (down[PAUSE]) out->buttons &= ~PSX_START;
        mouse_strafe = 128;
        reset_weapon_input();
        if (down[MENU_UP] || down[MENU_DOWN] || down[MENU_LEFT] || down[MENU_RIGHT])
            out->lx = out->ly = out->rx = out->ry = 128;
        return 1;
    }
    if (down[FIRE]) out->buttons &= ~0x4000u;
    if (down[AIM]) out->buttons &= ~PSX_R2;
    if (down[RELOAD] || down[USE]) out->buttons &= ~0x8000u;
    if (down[JUMP]) out->buttons &= ~0x1000u;
    if (down[CROUCH]) out->buttons &= ~0x0100u;
    if (down[PAUSE]) out->buttons &= ~PSX_START;
    if (down[OBJECTIVES]) out->buttons &= ~0x0001u;
    for (int i = 0; i < 2; ++i) {
        const int held = down[NEXT_WEAPON + i];
        if (mouse_captured && held && !cycle_held[i])
            wheel_steps = (int)fmax(-16, fmin(16, wheel_steps + (i ? -1 : 1)));
        cycle_held[i] = held;
    }
    uint8_t lx = 128, ly = 128;
    mohu_mkb_stick_pair(down[LEFT], down[RIGHT], down[FORWARD], down[BACKWARD], &lx, &ly);
    const int movement = down[LEFT] || down[RIGHT] || down[FORWARD] || down[BACKWARD];
    const uint32_t input = owned_player_input();
    const int mounted = mounted_gun(input) != 0;
    if (movement) {
        out->lx = mounted ? lx : 128;
        out->rx = mounted ? 128 : lx; /* Native RX strafes; native LX turns. */
        out->ly = ly;
    }
#ifndef PSX_NO_DEBUG_TOOLS
    if (diagnostic_aim) out->buttons &= ~PSX_R2;
#endif
    zoom_held = input && (out->buttons & PSX_R2) == 0;
    if (!input || !mohu_mkb_zoom_supported(psx_mod_read_byte(input + 93u)))
        zoom_amount = 0;
    mouse_strafe = out->rx;
    if (input && psx_mod_read_word(SP_PAUSE) == 0 && mouse_captured) {
        if (!mounted) out->lx = 128;
        if (movement) out->rx = 128;
    }
    if (input && psx_mod_read_word(SP_PAUSE) == 0 &&
        !native_aim_weapon(psx_mod_read_byte(input + 93u)))
        out->buttons |= PSX_R2; /* Active-low: release ordinary aim. */
    return 1;
}

static void deactivate(void) {
    active = 0;
    if (fresh_view_enabled) psx_mod_render_mono_reset();
    fresh_view_enabled = fresh_view_ready = 0;
    mouse_captured = 0;
    mouse_strafe = 128;
    restored();
    (void)psx_mod_set_pad_transform(0, NULL);
    psx_keybinds_clear_session_players();
    profile_context = -1;
    (void)psx_mod_set_local_mouse_persistent_capture(0);
    (void)psx_mod_set_local_mouse_capture_across_transitions(0);
}

static void activate(void) {
    if (active) return;
    refresh_sensitivity();
    refresh_bindings();
    mohu_mkb_mouse_reset(&mouse);
    const PSXModPadTransform transform = {
        .struct_size = sizeof(transform),
        .allowed_types = PSX_MOD_PAD_TYPE_BIT(PSX_MOD_PAD_DUALSHOCK),
        .initial_type = PSX_MOD_PAD_DUALSHOCK,
        .transform = gameplay_pad,
    };
    if (!refresh_profile() ||
        !psx_mod_set_controller_mode_override(0, PSX_MOD_CONTROLLER_ANALOG) ||
        !psx_mod_set_pad_transform(0, &transform)) {
        deactivate();
        return;
    }

    const PSXModMousePolicy policy = {
        .struct_size = sizeof(policy),
        .hold_control = PSX_MOD_MOUSE_HOLD_NONE,
        .eligible = mouse_eligible,
        .event = mouse_event,
        .sample = mouse_sample,
    };
    if (!psx_mod_set_local_mouse_policy(&policy) ||
        !psx_mod_set_local_mouse_persistent_capture(1)) {
        deactivate();
        return;
    }
    active = 1;
    const char* fresh = getenv("MOHU_MKB_FRESH_VIEW");
    fresh_view_enabled = fresh && fresh[0] == '1' && !fresh[1];
#ifndef PSX_NO_DEBUG_TOOLS
    const char* probe = getenv("MOHU_MKB_FRESH_PROBE");
    fresh_view_probe = fresh_view_enabled && probe && probe[0] == '1' && !probe[1];
#else
    fresh_view_probe = 0;
#endif
}

PSX_MOD_CONSTRUCTOR(register_mohu_mkb) {
    (void)psx_mod_register_activation_plugin(PLUGIN_ID, activate);
    (void)psx_mod_register_session_reset_plugin(PLUGIN_ID, deactivate);
    (void)psx_mod_register_savestate_plugin(PLUGIN_ID, restored);
    (void)psx_mod_register_vblank_plugin(PLUGIN_ID, input_context);
    (void)psx_mod_register_option_changed_plugin(PLUGIN_ID, sensitivity_changed);
    (void)psx_mod_register_function_filter_plugin(PLUGIN_ID, 0x8004C2BCu, precise_view);
    (void)psx_mod_register_function_entry_plugin(PLUGIN_ID, 0x8004A744u, direct_camera);
    (void)psx_mod_register_function_entry_plugin(PLUGIN_ID, 0x80018B48u, native_view_stamp);
    (void)psx_mod_register_function_entry_plugin(PLUGIN_ID, 0x80053BB4u, fresh_view_frame);
    (void)psx_mod_register_function_entry_plugin(PLUGIN_ID, 0x80017628u, fresh_view_wait);
    (void)psx_mod_register_function_entry_plugin(PLUGIN_ID, 0x8009D828u, fresh_view_wait_entry);
    (void)psx_mod_register_function_filter_plugin(PLUGIN_ID, 0x80053CFCu, fresh_view_skip);
    (void)psx_mod_register_function_filter_plugin(PLUGIN_ID, 0x8009D828u, fresh_view_skip);
    (void)psx_mod_register_function_filter_plugin(PLUGIN_ID, 0x8004356Cu, fresh_view_skip);
    (void)psx_mod_register_function_entry_plugin(PLUGIN_ID, 0x800892C8u, weapon_update);
    (void)psx_mod_register_instruction_plugin(PLUGIN_ID, 0x800891D0u, 0x00408021u, selected_weapon);
    (void)psx_mod_register_instruction_plugin(PLUGIN_ID, 0x800894FCu, 0xAE0201D4u, sniper_controls);
    (void)psx_mod_register_instruction_plugin(PLUGIN_ID, 0x8008A0E8u, 0xAE0200ACu, firearm_focal);
    (void)psx_mod_register_instruction_plugin(PLUGIN_ID, 0x8008ABACu, 0x1462002Cu, firearm_focal);
    (void)psx_mod_register_instruction_plugin(PLUGIN_ID, 0x8008C5D4u, 0x8FC20004u, tighten_reticle);
    (void)psx_mod_register_instruction_plugin(PLUGIN_ID, 0x8008D854u, 0x2C420191u, sniper_controls);
    (void)psx_mod_register_instruction_plugin(PLUGIN_ID, 0x8008D9D8u, 0x2484FF00u, sniper_controls);
    (void)psx_mod_register_instruction_plugin(PLUGIN_ID, 0x8008D9E4u, 0x00621823u, sniper_controls);
    (void)psx_mod_register_instruction_plugin(PLUGIN_ID, 0x8008DA00u, 0x00021180u, sniper_controls);
    (void)psx_mod_register_instruction_plugin(PLUGIN_ID, 0x8008E06Cu, 0x125E0059u, sniper_controls);
    (void)psx_mod_register_instruction_plugin(PLUGIN_ID, 0x8008E204u, 0x8EC20114u, center_aim_target);
    (void)psx_mod_register_instruction_plugin(PLUGIN_ID, 0x80076CB8u, 0x86020222u, precise_shot);
    (void)psx_mod_register_instruction_plugin(PLUGIN_ID, 0x800481A0u, 0xAE080220u, scoped_origin);
    (void)psx_mod_register_instruction_plugin(PLUGIN_ID, 0x800481A4u, 0xAE090224u, scoped_origin);
    (void)psx_mod_register_instruction_plugin(PLUGIN_ID, 0x800481A8u, 0xAE0A0228u, scoped_origin);
    (void)psx_mod_register_instruction_plugin(PLUGIN_ID, 0x8008EB3Cu, 0x30420020u, sniper_controls);
    (void)psx_mod_register_instruction_plugin(PLUGIN_ID, 0x8008EB50u, 0x30420020u, sniper_controls);
    (void)psx_mod_register_function_filter_plugin(PLUGIN_ID, 0x8008AD04u, prepared_pitch);
    (void)psx_mod_register_instruction_plugin(PLUGIN_ID, 0x8008F984u, 0x26A2FFF9u, direct_adjust);
    /* Every nonzero angular store in the guarded native adjustment routine,
     * including its near-collision / steep-pitch projection fallback. */
    const uint32_t stores[] = {
        0x8008D8C8u, 0x8008D8F4u, 0x8008D910u, 0x8008E660u,
        0x8008E7A8u, 0x8008E4A0u, 0x8008E4A8u, 0x8008E4F4u
    };
    for (unsigned i = 0; i < sizeof(stores) / sizeof(stores[0]); ++i)
        (void)psx_mod_register_instruction_plugin(PLUGIN_ID, stores[i],
            i == 2 || i == 3 || i == 5 || i == 6 ? 0xAEC2024Cu : 0xAEC20248u,
            direct_adjust);
#ifndef PSX_NO_DEBUG_TOOLS
    (void)psx_mod_register_command("mohu.mkb.test", test_motion);
#endif
    (void)psx_mod_register_instruction_plugin(
        PLUGIN_ID, 0x8008C1B4u, 0x30420020u, native_reticle);
    (void)psx_mod_register_instruction_plugin(
        PLUGIN_ID, 0x8008C1FCu, 0x104000FCu, native_reticle);
}
