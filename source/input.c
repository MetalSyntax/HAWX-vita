// Touch frontal + botones de la Vita -> toques de UIKit (uikit.c) en coordenadas de la vista.
//
// La pantalla muestra el drawable girado/escalado (gles_present); acá se hace el mapeo inverso:
// punto de pantalla -> normalizado en el rectángulo destino -> coordenadas de la vista de iOS.
// Botones: cada uno "toca" un punto configurable en ux0:data/<slug>/controls.txt, en coordenadas
// lógicas de lo que se ve (p. ej. 480x320 para un juego apaisado):
//     CROSS 420 260
//     RTRIGGER 440 160
// Texto opcional al final de la línea: nombre de la acción (menú). Se edita por FTP sin recompilar o desde el
// menú de opciones (SELECT+START, options.c); L+R muestra/oculta los controles táctiles del juego.
#include <psp2/ctrl.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/touch.h>
#include <stdio.h>
#include <string.h>

#include "gles.h"
#include "hle.h"
#include "input.h"
#include "log.h"
#include "options.h"
#include "patch.h"
#include "vita_menu.h"

#define FINGERS 6
#define BTN_FINGER0 2 // los botones usan dedos virtuales 2..7 (los reales, 0..1)

static struct {
    int id, down;
} fingers[2];
static uint32_t prev_buttons;
static float stick_x, stick_y;

static const struct {
    const char *name;
    uint32_t mask;
} names[] = {
    {"CROSS", SCE_CTRL_CROSS},       {"CIRCLE", SCE_CTRL_CIRCLE}, {"SQUARE", SCE_CTRL_SQUARE},
    {"TRIANGLE", SCE_CTRL_TRIANGLE}, {"LTRIGGER", SCE_CTRL_LTRIGGER}, {"RTRIGGER", SCE_CTRL_RTRIGGER},
    {"START", SCE_CTRL_START},       {"SELECT", SCE_CTRL_SELECT}, {"UP", SCE_CTRL_UP},
    {"DOWN", SCE_CTRL_DOWN},         {"LEFT", SCE_CTRL_LEFT},     {"RIGHT", SCE_CTRL_RIGHT},
};
#define MAX_BIND 6
static struct {
    uint32_t mask;
    float x, y;     // lógicas (lo que se ve)
    char label[32]; // nombre de la acción (menú de opciones)
} binds[MAX_BIND];
static int nbinds;

static struct {
    uint32_t mask;
    int x, y;
    int down;
} ctouch[VITA_MENU_MAX_CUSTOM_TOUCH];
static int ncustom;

static void load_controls(void) {
    FILE *f = fopen(DATA_PATH "controls.txt", "r");
    if (!f) {
        l_info("sin controls.txt: solo touch + stick (acelerómetro)");
        return;
    }
    char line[128], n[32];
    float x, y;
    while (fgets(line, sizeof(line), f) && nbinds < MAX_BIND) {
        char label[32] = "";
        if (line[0] == '#' || sscanf(line, "%31s %f %f %31[^\r\n]", n, &x, &y, label) < 3)
            continue;
        uint32_t m = 0;
        for (unsigned i = 0; i < sizeof(names) / sizeof(names[0]); i++)
            if (!strcmp(n, names[i].name))
                m = names[i].mask;
        if (m || !strcmp(n, "NONE")) {
            binds[nbinds] = (typeof(binds[0])){m, x, y, ""};
            strcpy(binds[nbinds++].label, label);
        }
    }
    fclose(f);
    l_info("controls.txt: %d botones", nbinds);
}

void input_init(void) {
    sceTouchSetSamplingState(SCE_TOUCH_PORT_FRONT, SCE_TOUCH_SAMPLING_STATE_START);
    sceTouchSetSamplingState(SCE_TOUCH_PORT_BACK, SCE_TOUCH_SAMPLING_STATE_START);
    sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG);
    load_controls();
}

void input_stick(float *x, float *y) {
    *x = stick_x;
    *y = stick_y;
}

// Normalizado [0,1] en lo que se ve -> coordenadas de la vista (ver uv_rot en gles.c).
static void to_view(float nx, float ny, float *vx, float *vy) {
    switch (gles_rotation()) {
    case 1:
        *vx = (1 - ny) * fb_w, *vy = nx * fb_h;
        break;
    case 2:
        *vx = ny * fb_w, *vy = (1 - nx) * fb_h;
        break;
    default:
        *vx = nx * fb_w, *vy = ny * fb_h;
    }
}

static int screen_to_view(int sx, int sy, float *vx, float *vy) {
    int dx, dy, dw, dh;
    gles_dest_rect(&dx, &dy, &dw, &dh);
    float nx = (sx - dx) / (float)dw, ny = (sy - dy) / (float)dh;
    if (nx < 0 || nx > 1 || ny < 0 || ny > 1)
        return 0;
    to_view(nx, ny, vx, vy);
    return 1;
}

static void screen_to_view_clamped(int sx, int sy, float *vx, float *vy) {
    int dx, dy, dw, dh;
    gles_dest_rect(&dx, &dy, &dw, &dh);
    float nx = dw > 0 ? (sx - dx) / (float)dw : 0.5f;
    float ny = dh > 0 ? (sy - dy) / (float)dh : 0.5f;
    if (nx < 0.0f) nx = 0.0f;
    if (nx > 1.0f) nx = 1.0f;
    if (ny < 0.0f) ny = 0.0f;
    if (ny > 1.0f) ny = 1.0f;
    to_view(nx, ny, vx, vy);
}

static void logical_size(float *w, float *h) {
    *w = gles_rotation() ? fb_h : fb_w;
    *h = gles_rotation() ? fb_w : fb_h;
}

void input_poll(void) {
    SceTouchData t;
    if (sceTouchPeek(SCE_TOUCH_PORT_FRONT, &t, 1) < 1)
        t.reportNum = 0;
    // dos dedos como máximo (los juegos de 2009 rara vez usan más)
    for (int k = 0; k < 2; k++) {
        int found = -1;
        for (int i = 0; i < (int)t.reportNum; i++)
            if (fingers[k].down && t.report[i].id == fingers[k].id)
                found = i;
        if (fingers[k].down && found < 0) {
            fingers[k].down = 0;
            ui_touch_event(k, 3, -1, -1);
        }
    }
    for (int i = 0; i < (int)t.reportNum && i < 2; i++) {
        float vx, vy;
        if (!screen_to_view(t.report[i].x / 2, t.report[i].y / 2, &vx, &vy))
            continue;
        int k = -1;
        for (int j = 0; j < 2; j++)
            if (fingers[j].down && fingers[j].id == t.report[i].id)
                k = j;
        if (k < 0) {
            for (int j = 0; j < 2 && k < 0; j++)
                if (!fingers[j].down)
                    k = j;
            if (k < 0)
                continue;
            fingers[k].down = 1;
            fingers[k].id = t.report[i].id;
            ui_touch_event(k, 0, vx, vy);
        } else {
            ui_touch_event(k, 1, vx, vy);
        }
    }

    SceCtrlData pad;
    sceCtrlPeekBufferPositive(0, &pad, 1);
    stick_x = (pad.lx - 128) / 127.0f;
    stick_y = (pad.ly - 128) / 127.0f;
    if (stick_x > -opt_deadzone && stick_x < opt_deadzone)
        stick_x = 0;
    if (stick_y > -opt_deadzone && stick_y < opt_deadzone)
        stick_y = 0;
    options_poll(pad.buttons); // SELECT+START: menú de opciones; L+R: controles en pantalla
    uint32_t b = options_filter_buttons(vita_menu_read_pad(&pad)), changed = b ^ prev_buttons; // L+R no llega al juego
#ifndef PORT_NATIVE_CONTROLS
    for (int i = 0; i < nbinds; i++) {
        if (!(changed & binds[i].mask))
            continue;
        float lw, lh, vx, vy;
        logical_size(&lw, &lh);
        to_view(binds[i].x / lw, binds[i].y / lh, &vx, &vy);
        ui_touch_event(BTN_FINGER0 + i, (b & binds[i].mask) ? 0 : 3, vx, vy);
    }
#else
    (void)changed;
#endif
    int act = !options_active();
    int ingame = patch_is_ingame();
    static int menu_cont_down;
    int want_cont = act && !ingame && (b & (SCE_CTRL_CROSS | SCE_CTRL_START));
    if (want_cont != menu_cont_down) {
        menu_cont_down = want_cont;
        float vx, vy;
        screen_to_view_clamped(480, 460, &vx, &vy);
        ui_touch_event(7, want_cont ? 0 : 3, vx, vy);
    }
    for (int i = 0; i < ncustom; i++) {
        int is_down = act && ingame && ctouch[i].mask && ((b & ctouch[i].mask) == ctouch[i].mask);
        if (is_down != ctouch[i].down) {
            ctouch[i].down = is_down;
            float vx, vy;
            screen_to_view_clamped(ctouch[i].x, ctouch[i].y, &vx, &vy);
            ui_touch_event(8 + i, is_down ? 0 : 3, vx, vy);
        }
    }
    prev_buttons = b;
}

// ---------------------------------------------------------------- options.c: editor de botones y HUD oculto
int input_bind_count(void) { return nbinds; }
const char *input_bind_label(int i) { return binds[i].label; }
uint32_t input_bind_mask(int i) { return binds[i].mask; }
void input_bind_set(int i, uint32_t mask) { binds[i].mask = mask; }

void input_set_custom_touch_count(int count) {
    if (count < 0) count = 0;
    if (count > VITA_MENU_MAX_CUSTOM_TOUCH) count = VITA_MENU_MAX_CUSTOM_TOUCH;
    for (int i = count; i < ncustom; i++) {
        if (ctouch[i].down) {
            ctouch[i].down = 0;
            ui_touch_event(8 + i, 3, -1, -1);
        }
    }
    ncustom = count;
}

void input_set_custom_touch_item(int idx, uint32_t mask, int x, int y) {
    if (idx < 0 || idx >= VITA_MENU_MAX_CUSTOM_TOUCH) return;
    if (ctouch[idx].down && (ctouch[idx].mask != mask || ctouch[idx].x != x || ctouch[idx].y != y)) {
        ctouch[idx].down = 0;
        ui_touch_event(8 + idx, 3, -1, -1);
    }
    ctouch[idx].mask = mask;
    ctouch[idx].x = x;
    ctouch[idx].y = y;
}

void input_save_controls(void) {
    FILE *f = fopen(DATA_PATH "controls.txt", "w");
    if (!f)
        return;
    fprintf(f, "# Botón -> toque en coordenadas de lo que se ve (origen arriba a la izquierda) y nombre opcional.\n"
               "# NONE = sin botón. Escrito por el menú de opciones (SELECT+START); se puede editar por FTP.\n");
    for (int i = 0; i < nbinds; i++) {
        const char *n = "NONE";
        for (unsigned k = 0; k < sizeof(names) / sizeof(names[0]); k++)
            if (binds[i].mask == names[k].mask)
                n = names[k].name;
        fprintf(f, "%s %g %g %s\n", n, binds[i].x, binds[i].y, binds[i].label);
    }
    fclose(f);
    l_info("controls.txt guardado (%d acciones)", nbinds);
}

int input_hud_points(float (*pts)[4], int max) {
    float lw, lh;
    int n = 0;
    logical_size(&lw, &lh);
    for (int i = 0; i < nbinds && n < max; i++, n++) {
        to_view(binds[i].x / lw, binds[i].y / lh, &pts[n][0], &pts[n][1]);
        pts[n][0] /= fb_w, pts[n][1] /= fb_h, pts[n][2] = pts[n][3] = 0;
    }
    return n;
}
