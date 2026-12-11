// Menú de opciones (SELECT+START) delegado a menu-extras-vita (vita_menu.h).
// Mantiene la API de options.h y el filtro de controles HUD (L+R).
#include <psp2/ctrl.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/touch.h>
#include <stdio.h>
#include <string.h>
#include <vitaGL.h>

#include "hle.h"
#include "input.h"
#include "log.h"
#include "options.h"
#include "port_config.h"
#include "vita_menu.h"

#ifndef PORT_STRETCH
#define PORT_STRETCH 0
#endif
#ifdef PORT_ROTATION
extern int port_rotation;
#define HAS_ROT 1
#else
static int port_rotation;
#define HAS_ROT 0
#endif

int opt_filter = FILTER_SHARP, opt_msaa = 0, opt_msaa_active = 0, opt_stretch = PORT_STRETCH;
int opt_show_fps = 0, opt_fps_cap = 0, opt_hud_hidden = 0;
float opt_deadzone = 0.12f;
int opt_gyro_aim = 0, opt_gyro_activation = 1, opt_gyro_sens = 5, opt_gyro_invert_y = 0, opt_rear_touch = 0;
static volatile int open_req, active;

extern const unsigned char font8x8[];
const struct {
    unsigned char *glyphs;
} psvDebugScreenFont = { (unsigned char *)font8x8 };

static vita_menu_action_t menu_actions[VITA_MENU_MAX_ACTIONS];
static char menu_action_labels[VITA_MENU_MAX_ACTIONS][32];

static void apply_config(const vita_menu_config_t *cfg, void *user_ctx) {
    (void)user_ctx;
    if (!cfg)
        return;
    opt_hud_hidden = !cfg->vbuttons_visible;
    opt_stretch = !cfg->aspect_original;
    opt_filter = cfg->filter_nearest ? FILTER_PIXEL : FILTER_BILINEAR;
    opt_msaa = (cfg->msaa == 2) ? 4 : (cfg->msaa == 1) ? 2 : 0;
    opt_show_fps = cfg->fps_counter;
    opt_fps_cap = (cfg->fps_limit == 1) ? 30 : (cfg->fps_limit == 2) ? 60 : 0;
    opt_deadzone = cfg->stick_deadzone / 100.0f;
    opt_gyro_aim = cfg->gyro_aim;
    opt_gyro_activation = cfg->gyro_activation;
    opt_gyro_sens = cfg->gyro_sens;
    opt_gyro_invert_y = cfg->gyro_invert_y;
    opt_rear_touch = cfg->rear_touch;
    if (HAS_ROT && cfg->rotation >= 0 && cfg->rotation <= 2)
        port_rotation = cfg->rotation;

    int nb = input_bind_count();
    if (nb > VITA_MENU_MAX_ACTIONS)
        nb = VITA_MENU_MAX_ACTIONS;
    int binds_dirty = 0;
    for (int i = 0; i < nb; i++) {
        if (input_bind_mask(i) != cfg->bindings[i]) {
            input_bind_set(i, cfg->bindings[i]);
            binds_dirty = 1;
        }
    }
    if (binds_dirty)
        input_save_controls();

    int nc = cfg->custom_touch_count;
    if (nc < 0) nc = 0;
    if (nc > VITA_MENU_MAX_CUSTOM_TOUCH) nc = VITA_MENU_MAX_CUSTOM_TOUCH;
    input_set_custom_touch_count(nc);
    for (int i = 0; i < nc; i++)
        input_set_custom_touch_item(i, cfg->custom_touch[i].btn_mask, cfg->custom_touch[i].x, cfg->custom_touch[i].y);
}

void options_load(void) {
    int nb = input_bind_count();
    if (nb > VITA_MENU_MAX_ACTIONS)
        nb = VITA_MENU_MAX_ACTIONS;
    for (int i = 0; i < nb; i++) {
        const char *lbl = input_bind_label(i);
        if (lbl && lbl[0])
            snprintf(menu_action_labels[i], sizeof(menu_action_labels[i]), "%s", lbl);
        else
            snprintf(menu_action_labels[i], sizeof(menu_action_labels[i]), "Action %d", i + 1);
        menu_actions[i].label = menu_action_labels[i];
        menu_actions[i].default_mask = input_bind_mask(i);
        menu_actions[i].user_id = i;
    }

    vita_menu_desc_t desc;
    memset(&desc, 0, sizeof(desc));
    desc.game_title = PORT_NAME;
    desc.data_slug = PORT_SLUG;
    desc.app_version = "1.00";
    desc.github_repo = "MetalSyntax/HAWX-vita";
    desc.base_w = 480;
    desc.base_h = 320;
    desc.capabilities = VITA_CAP_VBUTTONS | VITA_CAP_DEADZONE | VITA_CAP_REAR_TOUCH | VITA_CAP_GYRO |
                        VITA_CAP_ASPECT | VITA_CAP_FILTER |
                        (HAS_ROT ? VITA_CAP_ROTATION : 0) | VITA_CAP_MSAA | VITA_CAP_SHADER |
                        VITA_CAP_FPS_LIMIT | VITA_CAP_FPS_COUNTER | VITA_CAP_POWER_PROFILE |
                        VITA_CAP_LANG | VITA_CAP_GITHUB_UPDATE | VITA_CAP_GITHUB_ISSUE;
    desc.actions = menu_actions;
    desc.num_actions = nb;
    desc.on_apply = apply_config;
    desc.user_ctx = NULL;

    vita_menu_init(&desc);
    apply_config(vita_menu_get_config(), NULL);
    opt_msaa_active = opt_msaa;
    l_info("vita_menu_init: MSAA %dx, stretch %d, filter %d, fps_cap %d, hud_hidden %d",
           opt_msaa, opt_stretch, opt_filter, opt_fps_cap, opt_hud_hidden);
}

int options_msaa_mode(void) {
    return (int)vita_menu_msaa_mode();
}

int options_pending(void) { return open_req || vita_menu_active(); }
int options_active(void) { return active || vita_menu_active(); }

void options_poll(uint32_t b) {
    static uint32_t prev;
    const uint32_t menu = SCE_CTRL_SELECT | SCE_CTRL_START, lr = SCE_CTRL_LTRIGGER | SCE_CTRL_RTRIGGER;
    if ((b & menu) == menu && (prev & menu) != menu)
        open_req = 1;
    if ((b & lr) == lr && (prev & lr) != lr) {
        opt_hud_hidden = !opt_hud_hidden;
        l_info("controles en pantalla %s (L+R)", opt_hud_hidden ? "ocultos" : "visibles");
    }
    prev = b;
}

// L+R alterna los controles en pantalla; L y R suelen ser acciones del juego (freno, giro, sacudón...). Un L o R
// recién apretado solo se entrega al juego si en LR_WAIT_US no llega el otro; con los dos juntos, ninguno hasta
// soltar ambos. ponytail: 80 ms de retardo en L/R solos; bajarlo si en consola se nota en el freno/acelerador.
#define LR_WAIT_US 80000
uint32_t options_filter_buttons(uint32_t b) {
    static uint64_t since;
    static int combo;
    const uint32_t lr = SCE_CTRL_LTRIGGER | SCE_CTRL_RTRIGGER;
    if ((b & lr) == lr)
        combo = 1;
    else if (!(b & lr))
        combo = 0, since = 0;
    if (combo)
        return b & ~lr;
    if (b & lr) {
        uint64_t now = sceKernelGetProcessTimeWide();
        if (!since)
            since = now;
        if (now - since < LR_WAIT_US)
            return b & ~lr;
    }
    return b;
}

void options_run(void (*draw_game)(void)) {
    open_req = 0;
    active = 1;
    if (!vita_menu_active())
        vita_menu_open();

    SceCtrlData ctrl;
    sceCtrlPeekBufferPositive(0, &ctrl, 1);
    uint32_t prev = vita_menu_read_pad(&ctrl);
    l_info("menú de opciones abierto");

    for (;;) {
        sceCtrlPeekBufferPositive(0, &ctrl, 1);
        uint32_t b = vita_menu_read_pad(&ctrl);
        uint32_t p = b & ~prev;
        prev = b;

        SceTouchData touch;
        if (sceTouchPeek(SCE_TOUCH_PORT_FRONT, &touch, 1) < 1)
            touch.reportNum = 0;

        if (vita_menu_update(b, p, &touch) || !vita_menu_active())
            break;

        draw_game();
        vita_menu_render();
        vita_menu_mark_stable();
        vglSwapBuffers(GL_FALSE);
    }

    do {
        draw_game();
        vglSwapBuffers(GL_FALSE);
        sceCtrlPeekBufferPositive(0, &ctrl, 1);
    } while (vita_menu_read_pad(&ctrl));

    vita_menu_save();
    apply_config(vita_menu_get_config(), NULL);
    active = 0;
    draw_game();
}

// ---------------------------------------------------------------- FPS / Overlay / Stability

static int frame3d, last3d; // options_hud_filter: el frame tuvo dibujos en perspectiva (partida, no un menú 2D)

void options_frame(void) {
    static uint64_t last;
    last3d = frame3d, frame3d = 0;

    vita_menu_render();
    vita_menu_mark_stable();

    if (opt_fps_cap) {
        uint64_t now = sceKernelGetProcessTimeWide();
        uint64_t frame_us = 1000000 / opt_fps_cap;
        if (last && now - last < frame_us)
            sceKernelDelayThread(frame_us - (now - last));
        last = sceKernelGetProcessTimeWide();
    }
}

// ---------------------------------------------------------------- controles en pantalla ocultos (L+R)
// Ocultar = opacidad 0 %: el dibujo se hace igual pero sin escribir color (glColorMask apagado), así profundidad y
// stencil quedan como el juego los espera. Sin saber qué textura es el HUD de cada juego: va invisible un rectángulo 2D (proyección ortográfica) de menos de
// HUD_MAX del drawable por lado que contiene un punto que toca un botón (controls.txt), o cualquier pieza 2D que cabe
// entera en la zona de un pad táctil (STICK: cruceta = base + flechas que no tocan el centro). Si el juego manda
// varios rectángulos en una tanda (GL_TRIANGLES de a 6 índices = un quad), se decide quad por quad y se dibuja el resto
// con índices propios. Solo en frames que también dibujaron 3D: en un menú 2D los botones en esos puntos son del menú.
// Los toques siguen funcionando (la entrada no depende del dibujo).
// ponytail: tiras (TRIANGLE_STRIP) de varios quads se deciden enteras; calibrar con el log "HUD" en consola.
#define HUD_MAX 0.3f
#define HUD_MAX_IDX 3072
static int hud_logs;
static uint16_t hud_idx[HUD_MAX_IDX], hud_hid[HUD_MAX_IDX];
static int hud_nhid;

static float comp(const uint8_t *e, unsigned type, int c) {
    switch (type) {
    case GL_FLOAT:
        return ((const float *)e)[c];
    case GL_FIXED:
        return ((const int32_t *)e)[c] / 65536.0f;
    case GL_SHORT:
        return ((const int16_t *)e)[c];
    default:
        return ((const int8_t *)e)[c];
    }
}

static struct {
    GLfloat pm[16], mv[16];
    const uint8_t *vtx;
    unsigned type;
    int size, stride;
    float pts[16][4]; // x, y, media zona x, y (0 = botón: regla del punto)
    int npts;
} hc;

static int vertex_index(const void *idx, unsigned itype, int first, int k) {
    return !idx ? first + k
         : itype == GL_UNSIGNED_BYTE ? ((const uint8_t *)idx)[k]
         : itype == GL_UNSIGNED_SHORT ? ((const uint16_t *)idx)[k] : (int)((const uint32_t *)idx)[k];
}

// 1 si los vértices [k0, k0+n) forman un rectángulo chico sobre un punto de botón.
static int hud_hit(const void *idx, unsigned itype, int first, int k0, int n, float *box) {
    const GLfloat *pm = hc.pm, *mv = hc.mv;
    float x0 = 2, y0 = 2, x1 = -1, y1 = -1;
    for (int k = k0; k < k0 + n; k++) {
        const uint8_t *e = hc.vtx + vertex_index(idx, itype, first, k) * hc.stride;
        float vx = comp(e, hc.type, 0), vy = comp(e, hc.type, 1), vz = hc.size > 2 ? comp(e, hc.type, 2) : 0;
        float ex = mv[0] * vx + mv[4] * vy + mv[8] * vz + mv[12], ey = mv[1] * vx + mv[5] * vy + mv[9] * vz + mv[13];
        float ez = mv[2] * vx + mv[6] * vy + mv[10] * vz + mv[14], ew = mv[3] * vx + mv[7] * vy + mv[11] * vz + mv[15];
        float cx = pm[0] * ex + pm[4] * ey + pm[8] * ez + pm[12] * ew;
        float cy = pm[1] * ex + pm[5] * ey + pm[9] * ez + pm[13] * ew, cw = pm[15] * ew;
        if (cw == 0)
            return 0;
        float nx = (cx / cw + 1) / 2, ny = (1 - cy / cw) / 2;
        x0 = nx < x0 ? nx : x0, x1 = nx > x1 ? nx : x1, y0 = ny < y0 ? ny : y0, y1 = ny > y1 ? ny : y1;
        if (x1 - x0 > 0.6f || y1 - y0 > 0.6f) // más grande que cualquier zona: no es un control
            return 0;
    }
    box[0] = x0, box[1] = y0, box[2] = x1, box[3] = y1;
    int small = x1 - x0 <= HUD_MAX && y1 - y0 <= HUD_MAX, near = 0;
    for (int i = 0; i < hc.npts; i++) {
        const float *p = hc.pts[i];
        if (p[2] > 0 && x0 >= p[0] - p[2] && x1 <= p[0] + p[2] && y0 >= p[1] - p[3] && y1 <= p[1] + p[3])
            return 1; // dentro de la zona del pad
        if (small && p[0] >= x0 - 0.01f && p[0] <= x1 + 0.01f && p[1] >= y0 - 0.01f && p[1] <= y1 + 0.01f)
            return 1;
        float cx = (x0 + x1) / 2 - p[0], cy = (y0 + y1) / 2 - p[1];
        near |= cx * cx + cy * cy < 0.15f * 0.15f;
    }
    static int near_logs;
    if (near && near_logs < 30) // ponytail: diagnóstico de lo que queda visible junto a un control; quitar al calibrar
        near_logs++, l_info("HUD visible cerca de un control: (%.2f,%.2f)-(%.2f,%.2f), %d vértices", x0, y0, x1, y1, n);
    return 0;
}

int options_hud_filter(unsigned mode, const void *vtx, unsigned type, int size, int stride, const void *idx,
                       unsigned itype, int first, int count, const uint16_t **out) {
#ifdef PORT_NATIVE_HUD_HIDE
    (void)mode; (void)vtx; (void)type; (void)size; (void)stride;
    (void)idx; (void)itype; (void)first; (void)count; (void)out;
    return -1;
#endif
    if (!opt_hud_hidden || count <= 0)
        return -1;
    glGetFloatv(GL_PROJECTION_MATRIX, hc.pm);
    if (hc.pm[3] != 0 || hc.pm[7] != 0 || hc.pm[11] != 0) { // perspectiva: 3D, no es HUD
        frame3d = 1;
        return -1;
    }
    if (!last3d || !vtx || size < 2 || count > HUD_MAX_IDX)
        return -1;
    glGetFloatv(GL_MODELVIEW_MATRIX, hc.mv);
    int esz = type == GL_FLOAT || type == GL_FIXED ? 4 : type == GL_SHORT ? 2 : 1;
    hc.vtx = vtx, hc.type = type, hc.size = size, hc.stride = stride ? stride : size * esz;
    hc.npts = input_hud_points(hc.pts, 16);
    float box[4];
    if (mode != GL_TRIANGLES || count % 6 || count == 6) { // un solo rectángulo (o forma desconocida): entero
        int skip = hud_hit(idx, itype, first, 0, count, box);
        if (skip && hud_logs < 40)
            hud_logs++, l_info("HUD oculto: draw (%.2f,%.2f)-(%.2f,%.2f)", box[0], box[1], box[2], box[3]);
        return skip ? 0 : -1;
    }
    int n = 0, hidden = 0;
    for (int q = 0; q < count; q += 6) {
        int hit = hud_hit(idx, itype, first, q, 6, box);
        if (hit && hud_logs < 40)
            hud_logs++, l_info("HUD oculto: quad (%.2f,%.2f)-(%.2f,%.2f) de una tanda de %d", box[0], box[1], box[2],
                               box[3], count / 6);
        for (int k = q; k < q + 6; k++) {
            int v = vertex_index(idx, itype, first, k);
            if (v > 0xffff)
                return -1;
            if (hit)
                hud_hid[hidden++] = v;
            else
                hud_idx[n++] = v;
        }
    }
    if (!hidden)
        return -1;
    hud_nhid = hidden;
    *out = hud_idx;
    return n; // 0 = toda la tanda invisible
}

// Opacidad 0 % para el glDraw* que sigue (on = 1) y vuelta a la máscara del juego (on = 0).
void options_hud_mask(int on) {
    static GLboolean m[4];
    if (on) {
        glGetBooleanv(GL_COLOR_WRITEMASK, m);
        glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    } else {
        glColorMask(m[0], m[1], m[2], m[3]);
    }
}

// Tanda partida: los quads visibles normal y los ocultos con opacidad 0 % (índices de cliente).
void options_hud_draw(const uint16_t *idx, int n) {
    GLint eb = 0;
    glGetIntegerv(GL_ELEMENT_ARRAY_BUFFER_BINDING, &eb);
    if (eb)
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    glDrawElements(GL_TRIANGLES, n, GL_UNSIGNED_SHORT, idx);
    options_hud_mask(1);
    glDrawElements(GL_TRIANGLES, hud_nhid, GL_UNSIGNED_SHORT, hud_hid);
    options_hud_mask(0);
    if (eb)
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, eb);
}
