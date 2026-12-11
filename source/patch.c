// Parches específicos de Tom Clancy's H.A.W.X (iOS v1.1.3 -> PS Vita).
// Evidencia: desensamblado de ux0_data/hawx/game_app/Hawx con tools/annotate.py.
//  1) HUDBase::Update (vtables 0x0096fd6c y 0x0096fdd0 -> 0x002e0770): oculta/restaura los
//     controles virtuales de gameswf (m_visible en +0xde) según opt_hud_hidden, sin usar el
//     filtro genérico por glGetFloatv en cada draw call.
//  2) Controls::Update (callsite bl 0x002b7790 -> 0x002c1f44) + NOP en 0x00392044: inyecta los
//     botones físicos de la Vita directamente en GamePad::KeyboardKeyPressed/Released y llama
//     a GamePad::KeyboardUpdateKeys en el mismo frame.
//  3) HawxGame::SetMaxFrameRate (0x00390e04): permite 60 FPS en el timer del juego (el límite
//     opcional de 30/60 FPS lo controla options_frame en vita_menu).
#include <psp2/ctrl.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/touch.h>
#include <stdint.h>
#include <stddef.h>

#include "imports.h"
#include "input.h"
#include "log.h"
#include "macho.h"
#include "options.h"
#include "patch.h"
#include "vita_menu.h"

extern void ml_align_call(void);

const import_entry patch_imports[] = {
    {"", 0, 0},
};
TABLE_END(patch)

// Símbolos / direcciones del Mach-O (sin slide)
#define ADDR_HUD_UPDATE         0x002e0770u
#define ADDR_HUDMIX1_VT_UPDATE  0x0096fd6cu
#define ADDR_HUDBASE_VT_UPDATE  0x0096fdd0u
#define ADDR_CONTROLS_CALL      0x002b7790u
#define ADDR_CONTROLS_UPDATE    0x002c1f44u
#define ADDR_KB_UPDATE_CALL     0x00392044u
#define ADDR_GAMEPAD_MGR_PTR    0x009b0868u
#define ADDR_DEVICE_PTR         0x009b0884u

static void *sym_renderfx_find;
static void *sym_new;
static void *sym_gp_mgr_ctor;
static void *sym_get_gamepad;
static void *sym_kb_pressed;
static void *sym_kb_released;
static void *sym_kb_update;
static void *sym_device_set_max_fps;

// ---------------------------------------------------------------- 1. Ocultar controles virtuales

static void *cached_rfx;
static uint8_t *vctrl_chars[8];
static int prev_hud_hidden = -1;

static const char *const vctrl_names[8] = {
    "btnSpeedBase",
    "btnSpeed",
    "Joystick_LeftBase",
    "Joystick_Left",
    "weapon_base",
    "btn_fire1",
    "btn_cannon",
    "btn_flares",
};

static void hook_hud_update(void *hud) {
    call_guest((void *)(MACHO_SLIDE + ADDR_HUD_UPDATE), (uint32_t)hud, 0, 0, 0);

    void *rfx = *(void **)((uint8_t *)hud + 4);
    if (!rfx || !sym_renderfx_find)
        return;

    if (rfx != cached_rfx) {
        cached_rfx = rfx;
        for (int i = 0; i < 8; i++)
            vctrl_chars[i] = (uint8_t *)call_guest(sym_renderfx_find, (uint32_t)rfx, (uint32_t)vctrl_names[i], 0, 0);
        prev_hud_hidden = -1;
    }

    if (opt_hud_hidden) {
        for (int i = 0; i < 8; i++) {
            if (vctrl_chars[i])
                vctrl_chars[i][0xde] = 0;
        }
        prev_hud_hidden = 1;
    } else if (prev_hud_hidden == 1) {
        // Restaurar controles al volver a mostrarlos (btn_flares [7] lo gestiona el juego).
        for (int i = 0; i < 7; i++) {
            if (vctrl_chars[i])
                vctrl_chars[i][0xde] = 1;
        }
        prev_hud_hidden = 0;
    }
}

// ---------------------------------------------------------------- 2. Controles físicos -> GamePad

// Máscaras de GamePad verificadas en Controls::Update (0x002c1f44) y PlayerController::UpdateInput
#define GP_ROLL_RIGHT   0x00000001u
#define GP_ROLL_LEFT    0x00000002u
#define GP_PITCH_DOWN   0x00000004u
#define GP_PITCH_UP     0x00000008u
#define GP_VIRTUAL_JOY  0x00000010u
#define GP_AFTERBURNER  0x00000200u
#define GP_TARGET       0x00000400u
#define GP_AIRBRAKE     0x00000800u
#define GP_SWITCH_WPN   0x00001000u
#define GP_FIRE_MISSILE 0x00002000u
#define GP_FIRE_CANNON  0x00004000u
#define GP_FLARES       0x10000000u
#define GP_SPECIAL      0x20000000u

static const uint32_t bind_gp_bits[6] = {
    GP_FIRE_CANNON,   // 0: Cannon (CROSS)
    GP_FIRE_MISSILE,  // 1: Missile (CIRCLE)
    GP_SWITCH_WPN,    // 2: Switch_Weapon (SQUARE)
    GP_TARGET,        // 3: Target (TRIANGLE)
    GP_AFTERBURNER,   // 4: Afterburner (RTRIGGER)
    GP_AIRBRAKE,      // 5: Airbrake (LTRIGGER)
};

static uint32_t prev_gp_mask;
static uint64_t last_ingame_us;

int patch_is_ingame(void) {
    return last_ingame_us && (sceKernelGetProcessTimeWide() - last_ingame_us) < 250000ULL;
}

static void *ensure_gamepad(void) {
    void **mgr_ptr = (void **)(MACHO_SLIDE + ADDR_GAMEPAD_MGR_PTR);
    if (!*mgr_ptr) {
        if (!sym_new || !sym_gp_mgr_ctor)
            return NULL;
        void *mgr = (void *)call_guest(sym_new, 20, 0, 0, 0);
        if (!mgr)
            return NULL;
        call_guest(sym_gp_mgr_ctor, (uint32_t)mgr, 0, 0, 0);
        *mgr_ptr = mgr;
    }
    return (void *)call_guest(sym_get_gamepad, (uint32_t)*mgr_ptr, 0, 0, 0);
}

static void hook_controls_update(void *controls, long dt) {
    last_ingame_us = sceKernelGetProcessTimeWide();
    void *gp = ensure_gamepad();
    if (gp && sym_kb_pressed && sym_kb_released && sym_kb_update) {
        uint32_t cur_gp = 0;
        int32_t jx = 0, jy = 0;
        if (!options_active()) {
            SceCtrlData pad;
            sceCtrlPeekBufferPositive(0, &pad, 1);
            uint32_t b = options_filter_buttons(vita_menu_read_pad(&pad));
            int nb = input_bind_count();
            if (nb > 6)
                nb = 6;
            for (int i = 0; i < nb; i++) {
                uint32_t m = input_bind_mask(i);
                if (m && (b & m))
                    cur_gp |= bind_gp_bits[i];
            }
            if (b & SCE_CTRL_UP)
                cur_gp |= GP_PITCH_DOWN;
            if (b & SCE_CTRL_DOWN)
                cur_gp |= GP_PITCH_UP;
            if (b & SCE_CTRL_LEFT)
                cur_gp |= GP_ROLL_LEFT;
            if (b & SCE_CTRL_RIGHT)
                cur_gp |= GP_ROLL_RIGHT;

            float rx = (pad.rx - 128) / 127.0f;
            if (rx < -opt_deadzone)
                cur_gp |= GP_ROLL_LEFT;
            else if (rx > opt_deadzone)
                cur_gp |= GP_ROLL_RIGHT;

            float sx = 0.0f, sy = 0.0f;
            input_stick(&sx, &sy);
            if (opt_gyro_aim) {
                SceTouchData back;
                if (sceTouchPeek(SCE_TOUCH_PORT_BACK, &back, 1) < 1)
                    back.reportNum = 0;
                float gx = 0.0f, gy = 0.0f;
                if (vita_menu_read_gyro(&pad, &back, &gx, &gy)) {
                    sx += gx * 2.5f;
                    sy += gy * 2.5f;
                    if (sx > 1.0f) sx = 1.0f;
                    if (sx < -1.0f) sx = -1.0f;
                    if (sy > 1.0f) sy = 1.0f;
                    if (sy < -1.0f) sy = -1.0f;
                }
            }
            jx = (int32_t)(sx * 80.0f);
            jy = (int32_t)(sy * 80.0f);
            if (jx != 0 || jy != 0)
                cur_gp |= GP_VIRTUAL_JOY;
        }
        *(int32_t *)((uint8_t *)controls + 0x2c) = jx;
        *(int32_t *)((uint8_t *)controls + 0x30) = jy;
        uint32_t pressed = cur_gp & ~prev_gp_mask;
        uint32_t released = prev_gp_mask & ~cur_gp;
        if (pressed)
            call_guest(sym_kb_pressed, (uint32_t)gp, pressed, 0, 0);
        if (released)
            call_guest(sym_kb_released, (uint32_t)gp, released, 0, 0);
        prev_gp_mask = cur_gp;
        call_guest(sym_kb_update, (uint32_t)gp, 0, 0, 0);
    }
    call_guest((void *)(MACHO_SLIDE + ADDR_CONTROLS_UPDATE), (uint32_t)controls, (uint32_t)dt, 0, 0);
}

// ---------------------------------------------------------------- 3. FPS máximo del timer (60 Hz)

static void hook_set_max_fps(void *game, int fps) {
    (void)fps;
    *(int *)((uint8_t *)game + 0xd8) = 60;
    void **dev = (void **)(MACHO_SLIDE + ADDR_DEVICE_PTR);
    if (*dev && sym_device_set_max_fps)
        call_guest(sym_device_set_max_fps, (uint32_t)*dev, 60, 0, 0);
}

// ---------------------------------------------------------------- patch_init

static void patch_bl(uint32_t vm, uintptr_t target) {
    int32_t off = ((int32_t)target - (int32_t)(MACHO_SLIDE + vm + 8)) >> 2;
    uint32_t insn = 0xEB000000u | ((uint32_t)off & 0x00FFFFFFu);
    macho_patch_text(vm, &insn, 4);
}

void patch_init(void) {
    sym_renderfx_find = (void *)macho_sym("__ZN8RenderFX4FindEPKc");
    sym_new = (void *)macho_sym("__Znwm");
    sym_gp_mgr_ctor = (void *)macho_sym("__ZN14GamePadManagerC1Ev");
    sym_get_gamepad = (void *)macho_sym("__ZN14GamePadManager10GetGamePadEi");
    sym_kb_pressed = (void *)macho_sym("__ZN7GamePad18KeyboardKeyPressedEi");
    sym_kb_released = (void *)macho_sym("__ZN7GamePad19KeyboardKeyReleasedEi");
    sym_kb_update = (void *)macho_sym("__ZN7GamePad18KeyboardUpdateKeysEv");
    sym_device_set_max_fps = (void *)macho_sym("__ZN6Device9SetMaxFPSEi");

    // 1) Vtables de HUDBase y HUDMix1 para ocultar controles virtuales limpiamente
    uintptr_t hud_thunk = macho_thunk((uint32_t)hook_hud_update, ml_align_call);
    *(uint32_t *)(MACHO_SLIDE + ADDR_HUDMIX1_VT_UPDATE) = (uint32_t)hud_thunk;
    *(uint32_t *)(MACHO_SLIDE + ADDR_HUDBASE_VT_UPDATE) = (uint32_t)hud_thunk;

    // 2) Controls::Update + anular KeyboardUpdateKeys duplicado al final del frame
    uintptr_t ctrl_thunk = macho_thunk((uint32_t)hook_controls_update, ml_align_call);
    patch_bl(ADDR_CONTROLS_CALL, ctrl_thunk);
    uint32_t nop = 0xE1A00000u; // mov r0, r0
    macho_patch_text(ADDR_KB_UPDATE_CALL, &nop, 4);

    // 3) Desbloquear timer de juego a 60 FPS (40 Hz -> 60 Hz)
    macho_hook("__ZN8HawxGame15SetMaxFrameRateEi", hook_set_max_fps);

    l_info("patch_init: HUD nativo, GamePad físico y timer 60 Hz listos");
}
