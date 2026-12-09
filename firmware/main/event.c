// "OnStage" — DevFest event guide (Los Devins hackathon, 9 Dec 2026). SPEC-001-mvp.md.
// Data = one JSON (rooms, talks, faq, checklist, staff, announcement). Built-in copy (assets/event.json), then
// refreshed every 60 s from the team repo on GitHub so organizers update every Tab5 by editing one file.
#include "notes.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <time.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "ui_priv.h"
#include "papp.h"
#include "papp_http.h"
#include "settings.h"
#include <strings.h>

static const char *TAG = "event";
#define EV_URL "https://raw.githubusercontent.com/zenilify/GDG_CDMX/main/data/event.json"
extern const char ev_json_start[] asm("_binary_event_json_start");

static lv_obj_t *s_scr, *s_banner, *s_bannertxt, *s_status, *s_pane[7], *s_nav[7], *s_bld_box[16], *s_here;
static char *s_json;                 // current data (malloc'd)
static char s_src[48] = "integrado";
static char s_sel[16] = "";          // map building highlighted
static int s_tab;
static lv_obj_t *s_bar;            // campus room buttons (map pane)
static TaskHandle_t s_task;
static volatile bool s_up;

// ---------- tiny JSON helpers (objects inside one array) ----------
static int objs(const char *j, const char *key, const char **st, const char **en, int max)
{
    char pat[32]; snprintf(pat, sizeof pat, "\"%s\"", key);
    const char *p = j ? strstr(j, pat) : NULL; if (!p) return 0;
    p = strchr(p, '['); if (!p) return 0;
    int n = 0, d = 0; bool str = false;
    for (const char *e = p + 1; *e && n < max; e++) {
        if (str) { if (*e == '\\' && e[1]) e++; else if (*e == '"') str = false; continue; }
        if (*e == '"') str = true;
        else if (*e == '{') { if (d++ == 0) st[n] = e; }
        else if (*e == '}') { if (--d == 0) en[n++] = e + 1; }
        else if (*e == ']' && d == 0) break;
    }
    return n;
}
static char *fld(const char *s, const char *e, const char *k)     // field k of object [s,e)
{
    size_t n = e - s; char *t = malloc(n + 1); if (!t) return NULL;
    memcpy(t, s, n); t[n] = 0;
    char *v = json_str(t, k); free(t);
    return v ? v : strdup("");
}
static char *top(const char *k)
{
    // top-level string before "rooms" (announcement, event, venue, here, updated)
    const char *r = strstr(s_json, "\"rooms\"");
    size_t n = r ? (size_t)(r - s_json) : strlen(s_json);
    char *t = malloc(n + 2); memcpy(t, s_json, n); t[n] = '}'; t[n + 1] = 0;
    char *v = json_str(t, k); free(t);
    return v ? v : strdup("");
}

// ---------- map (schematic of the main campus, from the campus sign) ----------
typedef struct { const char *id, *name; int x, y, w, h; } bld_t;
static const bld_t B[] = {
    { "aulas1",   "Aulas I",          190,  40, 210, 60 },
    { "plaza",    "Plaza Tec",        420,  40, 130, 60 },
    { "aulas2",   "Aulas II",         570,  40, 250, 60 },
    { "cenote",   "Cenote",           190, 150, 150, 90 },
    { "biblio",   "BiblioTEC",        370, 140, 140, 90 },
    { "cedetec",  "CEDETEC",          370, 250, 170, 100 },
    { "life",     "LiFE Rooms",       700, 130, 160, 60 },
    { "servicios","Edif. Servicios",  660, 210, 330, 120 },
    { "central",  "Central Plant",    100, 290, 80, 60 },
    { "aulas3",   "Aulas III",          0, 280, 70, 80 },
    { "acceso",   "Acceso / Registro",820, 345, 170, 36 },
};
#define BN (int)(sizeof B / sizeof B[0])

static void map_paint(void)
{
    for (int i = 0; i < BN; i++) {
        bool on = s_sel[0] && !strcmp(s_sel, B[i].id);
        lv_obj_set_style_bg_color(s_bld_box[i], lv_color_hex(on ? C_PINK : C_PANEL), 0);
        lv_obj_set_style_border_color(s_bld_box[i], lv_color_hex(on ? C_TEXT : C_LINE), 0);
    }
}
static void on_room(lv_event_t *e)
{
    const char *m = lv_event_get_user_data(e);
    snprintf(s_sel, sizeof s_sel, "%s", m ? m : "");
    map_paint();
}

static lv_obj_t *pane(lv_obj_t *p)
{
    lv_obj_t *c = lv_obj_create(p); plain(c, C_BG);
    lv_obj_set_size(c, 1010, 540); lv_obj_align(c, LV_ALIGN_TOP_RIGHT, 0, 54);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN); lv_obj_set_style_pad_row(c, 8, 0);
    lv_obj_set_scroll_dir(c, LV_DIR_VER);
    return c;
}
static lv_obj_t *row(lv_obj_t *p, uint32_t bg)
{
    lv_obj_t *r = lv_obj_create(p); plain(r, bg);
    lv_obj_set_size(r, LV_PCT(100), LV_SIZE_CONTENT); lv_obj_set_style_radius(r, 12, 0);
    lv_obj_set_style_pad_all(r, 12, 0); lv_obj_remove_flag(r, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_COLUMN); lv_obj_set_style_pad_row(r, 4, 0);
    return r;
}
static lv_obj_t *wlabel(lv_obj_t *p, const lv_font_t *f, uint32_t c, const char *t)
{
    lv_obj_t *l = label(p, f, c, t); lv_obj_set_width(l, LV_PCT(100)); lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    return l;
}
static uint32_t st_col(const char *s) { return !strcmp(s, "full") ? C_RED : !strcmp(s, "delayed") ? C_AMBER : C_GREEN; }
static const char *st_txt(const char *s) { return !strcmp(s, "full") ? "LLENO" : !strcmp(s, "delayed") ? "RETRASO" : "ABIERTO"; }

static char *room_name(const char *id)
{
    const char *st[16], *en[16]; int n = objs(s_json, "rooms", st, en, 16);
    for (int i = 0; i < n; i++) { char *rid = fld(st[i], en[i], "id"); bool m = !strcmp(rid, id); free(rid);
        if (m) return fld(st[i], en[i], "name"); }
    return strdup(id);
}

static void fill(void)                 // lock held; rebuild every pane from s_json
{
    for (int i = 0; i < 6; i++) if (s_pane[i] && i != 1) lv_obj_clean(s_pane[i]);
    char *ann = top("announcement");
    if (ann[0]) { lv_label_set_text(s_bannertxt, ann); lv_obj_remove_flag(s_banner, LV_OBJ_FLAG_HIDDEN); }
    else lv_obj_add_flag(s_banner, LV_OBJ_FLAG_HIDDEN);
    free(ann);
    time_t t = time(NULL); struct tm tm; localtime_r(&t, &tm);
    char now[6]; snprintf(now, sizeof now, "%02d:%02d", tm.tm_hour, tm.tm_min);
    bool clock_ok = tm.tm_year > 120;
    const char *rs[16], *re[16]; int rn = objs(s_json, "rooms", rs, re, 16);
    const char *ts[64], *te[64]; int tn = objs(s_json, "talks", ts, te, 64);
    // 0 Ahora: one card per room, now + next
    char b[320];
    snprintf(b, sizeof b, clock_ok ? "Ahora son las %s  ·  ¿a dónde voy?" : "Sin reloj todavía: se muestra lo primero de cada sala", now);
    label(s_pane[0], f24, C_DIM, b);
    for (int r = 0; r < rn; r++) {
        char *id = fld(rs[r], re[r], "id"), *nm = fld(rs[r], re[r], "name"), *wh = fld(rs[r], re[r], "where"), *st = fld(rs[r], re[r], "status");
        lv_obj_t *c = row(s_pane[0], C_PANEL);
        snprintf(b, sizeof b, "%s   ·   %s", nm, wh);
        lv_obj_t *h = wlabel(c, f24, C_TEXT, b); (void)h;
        lv_obj_t *chip = label(c, f18, st_col(st), st_txt(st)); (void)chip;
        char *cur = NULL, *nxt = NULL; char nxt_t[6] = "";
        for (int i = 0; i < tn; i++) {
            char *tr = fld(ts[i], te[i], "room"); bool m = !strcmp(tr, id); free(tr); if (!m) continue;
            char *s = fld(ts[i], te[i], "start"), *e = fld(ts[i], te[i], "end");
            if (clock_ok && strcmp(s, now) <= 0 && strcmp(now, e) < 0 && !cur) cur = fld(ts[i], te[i], "title");
            else if ((!clock_ok || strcmp(s, now) > 0) && (!nxt || strcmp(s, nxt_t) < 0)) { free(nxt); nxt = fld(ts[i], te[i], "title"); snprintf(nxt_t, sizeof nxt_t, "%s", s); }
            free(s); free(e);
        }
        snprintf(b, sizeof b, LV_SYMBOL_PLAY " Ahora: %s", cur ? cur : "—");
        wlabel(c, f24, cur ? C_GREEN : C_DIM, b);
        snprintf(b, sizeof b, LV_SYMBOL_NEXT " Siguiente: %s %s", nxt_t, nxt ? nxt : "—");
        wlabel(c, f18, C_DIM, b);
        free(cur); free(nxt); free(id); free(nm); free(wh); free(st);
    }
    // 1 Mapa: rebuild only the room buttons + "here"
    {
        lv_obj_t *bar = s_bar;
        lv_obj_clean(bar);
        static char rmap[16][16];
        for (int r = 0; r < rn && r < 16; r++) {
            char *nm = fld(rs[r], re[r], "name"), *mp = fld(rs[r], re[r], "map");
            snprintf(rmap[r], sizeof rmap[r], "%s", mp);
            lv_obj_t *p = pill(bar, nm, C_PANEL, f18);
            lv_obj_add_event_cb(p, on_room, LV_EVENT_CLICKED, rmap[r]);
            free(nm); free(mp);
        }
        char *here = top("here");
        for (int i = 0; i < BN; i++) if (!strcmp(here, B[i].id)) {
            lv_obj_remove_flag(s_here, LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_pos(s_here, B[i].x + B[i].w / 2 - 50, B[i].y + B[i].h - 4);
        }
        free(here);
        map_paint();
    }
    // 2 Agenda (in file order: already by time per room)
    for (int i = 0; i < tn; i++) {
        char *s = fld(ts[i], te[i], "start"), *ti = fld(ts[i], te[i], "title"), *sp = fld(ts[i], te[i], "speaker"), *rm = fld(ts[i], te[i], "room");
        char *rn2 = room_name(rm);
        lv_obj_t *c = row(s_pane[2], C_PANEL);
        snprintf(b, sizeof b, "%s   %s", s, ti); wlabel(c, f24, C_TEXT, b);
        snprintf(b, sizeof b, "%s%s%s", rn2, sp[0] ? "  ·  " : "", sp); wlabel(c, f18, C_DIM, b);
        free(s); free(ti); free(sp); free(rm); free(rn2);
    }
    // 3 FAQ
    const char *fs[24], *fe[24]; int fn = objs(s_json, "faq", fs, fe, 24);
    for (int i = 0; i < fn; i++) {
        char *q = fld(fs[i], fe[i], "q"), *a = fld(fs[i], fe[i], "a");
        lv_obj_t *c = row(s_pane[3], C_PANEL);
        wlabel(c, f24, C_AMBER, q); wlabel(c, f24, C_TEXT, a);
        free(q); free(a);
    }
    // 4 Llegada (checklist)
    label(s_pane[4], f24, C_DIM, "Antes de formarte:");
    const char *cs[16], *ce[16]; int cn = objs(s_json, "checklist", cs, ce, 16);
    for (int i = 0; i < cn; i++) {
        char *t2 = fld(cs[i], ce[i], "t");
        lv_obj_t *cb = lv_checkbox_create(s_pane[4]); lv_checkbox_set_text(cb, t2);
        lv_obj_set_style_text_font(cb, f30, 0); lv_obj_set_style_text_color(cb, lv_color_hex(C_TEXT), 0);
        lv_obj_set_style_pad_ver(cb, 8, 0);
        free(t2);
    }
    // 5 Staff: room status + who is where
    label(s_pane[5], f24, C_DIM, "Estado de salas  ·  edita data/event.json en GitHub para actualizar todas las pantallas");
    for (int r = 0; r < rn; r++) {
        char *nm = fld(rs[r], re[r], "name"), *st = fld(rs[r], re[r], "status");
        lv_obj_t *c = row(s_pane[5], C_PANEL);
        snprintf(b, sizeof b, "%s   " LV_SYMBOL_BULLET " %s", nm, st_txt(st));
        label(c, f24, st_col(st), b);
        free(nm); free(st);
    }
    const char *ss[16], *se[16]; int sn = objs(s_json, "staff", ss, se, 16);
    for (int i = 0; i < sn; i++) {
        char *a = fld(ss[i], se[i], "area"), *w = fld(ss[i], se[i], "who"), *k = fld(ss[i], se[i], "contact");
        lv_obj_t *c = row(s_pane[5], C_PANEL);
        snprintf(b, sizeof b, "%s  ·  %s  ·  %s", a, w, k); wlabel(c, f24, C_TEXT, b);
        free(a); free(w); free(k);
    }
    char *up = top("updated");
    snprintf(b, sizeof b, LV_SYMBOL_REFRESH " datos: %s  ·  actualizado %s  ·  %s", s_src, up, clock_ok ? now : "--:--");
    lv_label_set_text(s_status, b); free(up);
}


// 6 VIP: Tangem wallet as VIP pass (static concept screen, not data-driven)
static lv_obj_t *vbox(lv_obj_t *p, uint32_t border, int w, int h)
{
    lv_obj_t *b = lv_obj_create(p); plain(b, C_PANEL);
    lv_obj_set_size(b, w, h); lv_obj_set_style_radius(b, 12, 0);
    lv_obj_set_style_border_width(b, 2, 0); lv_obj_set_style_border_color(b, lv_color_hex(border), 0);
    lv_obj_set_style_pad_all(b, 12, 0); lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    return b;
}
static lv_obj_t *vrow(lv_obj_t *p, int gap)
{
    lv_obj_t *r = lv_obj_create(p); plain(r, C_BG);
    lv_obj_set_size(r, LV_PCT(100), LV_SIZE_CONTENT); lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(r, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(r, gap, 0); lv_obj_remove_flag(r, LV_OBJ_FLAG_SCROLLABLE);
    return r;
}
static void vip_build(lv_obj_t *p)
{
    lv_obj_remove_flag(p, LV_OBJ_FLAG_SCROLLABLE);
    label(p, f18, C_PINK, "RETO TANGEM  " LV_SYMBOL_BULLET "  ACCESO VIP");
    label(p, f40, C_TEXT, "Tu wallet Tangem es tu pase VIP");
    lv_obj_t *fl = vrow(p, 8);
    static const char *ST[3] = { "1  Acercas tu\ntarjeta Tangem", "2  La tarjeta firma\nun reto de OnStage",
                                 "3  OnStage verifica tu\ndirecci\xc3\xb3n p\xc3\xba" "blica" };
    for (int i = 0; i < 3; i++) {
        lv_obj_t *b = vbox(fl, C_LINE, 292, 86);
        lv_obj_t *l = label(b, f24, C_TEXT, ST[i]); lv_obj_align(l, LV_ALIGN_LEFT_MID, 0, 0);
        if (i < 2) label(fl, f24, C_PINK, LV_SYMBOL_RIGHT);
    }
    lv_obj_t *bt = vrow(p, 24);
    lv_obj_t *ps = vbox(bt, C_AMBER, 400, 214);
    lv_obj_set_style_bg_color(ps, lv_color_hex(0x1E1A0E), 0); lv_obj_set_style_border_width(ps, 4, 0);
    lv_obj_set_style_radius(ps, 20, 0); lv_obj_set_style_pad_all(ps, 18, 0);
    lv_obj_set_flex_flow(ps, LV_FLEX_FLOW_COLUMN); lv_obj_set_style_pad_row(ps, 8, 0);
    label(ps, f40, C_AMBER, "VIP");
    label(ps, f24, C_TEXT, "Direcci\xc3\xb3n verificada " LV_SYMBOL_OK);
    label(ps, f18, C_DIM, "Sin cuenta, sin contrase\xc3\xb1" "a,\nsin datos personales");
    lv_obj_t *pk = lv_obj_create(bt); plain(pk, C_BG);
    lv_obj_set_size(pk, 560, LV_SIZE_CONTENT); lv_obj_set_flex_flow(pk, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(pk, 12, 0); lv_obj_remove_flag(pk, LV_OBJ_FLAG_SCROLLABLE);
    static const char *PK[3] = { "Fila r\xc3\xa1pida en registro", "Lugar reservado en el taller",
                                 "Regalos de patrocinadores" };
    for (int i = 0; i < 3; i++) {
        lv_obj_t *c = vbox(pk, C_AMBER, LV_PCT(100), 58); lv_obj_set_style_radius(c, 29, 0);
        lv_obj_t *l = label(c, f24, C_AMBER, ""); lv_label_set_text_fmt(l, LV_SYMBOL_OK "  %s", PK[i]);
        lv_obj_align(l, LV_ALIGN_LEFT_MID, 8, 0);
    }
    label(p, f18, C_DIM, "Propuesta con Tangem, por validar: todav\xc3\xad" "a no est\xc3\xa1 construido.");
}


// ---------- building N1 floor plan (team design "Propuesta de mapa", DESIGN.md colours, dark scheme) ----------
#define M_CARD   0x1A1B21
#define M_ROOM   0x2E4480
#define M_ROOMBD 0xB4C5FF
#define M_ROOMTX 0xDBE1FF
#define M_SEL    0xFFB0CD
#define M_SELTX  0x640039
#define M_SELBD  0xFFD9E4
#define M_EVAC   0x95D5A0
#define M_EXT    0x93000A
#define M_EXTBD  0xFFB4AB
#define M_NEU    0x2A2B31
#define M_OUT    0x5A5C68
#define M_INV    0xE3E2E9
#define M_INVTX  0x2F3036
#define M_RING   0x8C0053
#define M_CHIP   0x2E4480
// plan drawn in the design's pixel coordinates, shifted into the card
#define OX 214
#define OY 8
#define PX(x) ((x) - 138 + OX)
#define PY(y) ((y) - 178 + OY)

typedef struct { char id; int x, y, w, h; int n; int pt[5][2]; const char *dir; } n1room_t;
static const n1room_t R1[8] = {
    { 'A', 141, 195, 38, 78, 4, {{235,396},{202,396},{202,268},{181,268}},
      "Sube por el pasillo central; antes de la escalera, el sal\xc3\xb3n A est\xc3\xa1 a la izquierda." },
    { 'B', 177, 183, 49, 44, 5, {{235,396},{202,396},{202,264},{221,264},{221,229}},
      "Sube por el pasillo central y rodea la escalera por la derecha: el sal\xc3\xb3n B est\xc3\xa1 al fondo." },
    { 'C', 227, 196, 36, 80, 4, {{235,396},{202,396},{202,268},{226,268}},
      "Sube por el pasillo central; antes de la escalera, el sal\xc3\xb3n C est\xc3\xa1 a la derecha." },
    { 'D', 141, 330, 38, 54, 4, {{235,396},{202,396},{202,357},{181,357}},
      "Sube unos pasos por el pasillo central; el sal\xc3\xb3n D es la primera puerta a la izquierda." },
    { 'E', 224, 357, 36, 26, 3, {{235,396},{242,396},{242,385}},
      "El sal\xc3\xb3n E est\xc3\xa1 junto al vest\xc3\xad" "bulo, a unos pasos a la derecha." },
    { 'F', 173, 406, 39, 51, 3, {{235,396},{235,432},{213,432}},
      "Baja por el pasillo; el sal\xc3\xb3n F es la primera puerta a la izquierda." },
    { 'G', 257, 406, 36, 53, 3, {{235,396},{235,432},{256,432}},
      "Baja por el pasillo; el sal\xc3\xb3n G es la primera puerta a la derecha." },
    { 'H', 172, 512, 121, 99, 2, {{235,396},{235,511}},
      "Cruza el vest\xc3\xad" "bulo a la derecha y baja todo el pasillo hasta el sal\xc3\xb3n del fondo." },
};
static const int WC[4][4] = { {141,277,39,41}, {224,289,36,53}, {173,460,39,40}, {257,472,36,40} };
static const int EXT[8][2] = { {183,237},{258,220},{258,272},{218,295},{184,328},{207,364},{253,439},{216,500} };
// evacuation: dashed segments (x1,y1,x2,y2) and exit arrows (x,y,dir: 1 right, -1 left)
static const int EV[7][4] = { {204,284,204,322}, {204,284,222,284}, {186,322,204,322}, {216,292,216,372},
                              {226,402,264,402}, {226,402,226,508}, {226,468,248,468} };
static const int EVA[4][3] = { {224,284,1}, {176,322,-1}, {266,402,1}, {250,468,1} };
static const lv_point_precise_t OUTLINE[8] = {
    {PX(140),PY(180)}, {PX(300),PY(190)}, {PX(301),PY(352)}, {PX(343),PY(380)},
    {PX(352),PY(548)}, {PX(330),PY(632)}, {PX(138),PY(632)}, {PX(140),PY(180)} };

static lv_obj_t *s_campus, *s_bldg, *s_seg[2], *s_chip[2], *s_evac, *s_ext, *s_route;
static lv_obj_t *s_rbox[8], *s_rbtn[8], *s_sh_badge, *s_sh_title, *s_sh_dir;
static lv_point_precise_t s_rpts[5];
static lv_point_precise_t s_evpts[7][2];
static int s_view = 1, s_n1 = 7;
static bool s_chip_on[2] = { true, true };

static lv_obj_t *mbox(lv_obj_t *p, int x, int y, int w, int h, uint32_t bg, uint32_t bd, int rad)
{
    lv_obj_t *o = lv_obj_create(p); plain(o, bg);
    lv_obj_set_pos(o, x, y); lv_obj_set_size(o, w, h); lv_obj_set_style_radius(o, rad, 0);
    lv_obj_set_style_border_width(o, bd ? 2 : 0, 0); if (bd) lv_obj_set_style_border_color(o, lv_color_hex(bd), 0);
    lv_obj_set_style_pad_all(o, 0, 0); lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}
static lv_obj_t *layer(lv_obj_t *p)          // transparent, click-through overlay the size of the card
{
    lv_obj_t *o = lv_obj_create(p); lv_obj_remove_style_all(o);
    lv_obj_set_size(o, LV_PCT(100), LV_PCT(100)); lv_obj_set_pos(o, 0, 0);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE); lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}
static lv_obj_t *mline(lv_obj_t *p, const lv_point_precise_t *pts, int n, uint32_t col, int w, bool dash)
{
    lv_obj_t *l = lv_line_create(p); lv_line_set_points(l, pts, n);
    lv_obj_set_style_line_color(l, lv_color_hex(col), 0); lv_obj_set_style_line_width(l, w, 0);
    lv_obj_set_style_line_rounded(l, !dash, 0);
    if (dash) { lv_obj_set_style_line_dash_width(l, 6, 0); lv_obj_set_style_line_dash_gap(l, 4, 0); }
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    return l;
}
static void chip_paint(int k)
{
    lv_obj_set_style_bg_color(s_chip[k], lv_color_hex(s_chip_on[k] ? M_CHIP : C_BG), 0);
    lv_obj_set_style_radius(s_chip[k], s_chip_on[k] ? 12 : 22, 0);
    lv_obj_t *l = lv_obj_get_child(s_chip[k], 0);
    lv_label_set_text_fmt(l, "%s%s", s_chip_on[k] ? LV_SYMBOL_OK " " : "",
                          k ? "Extintores" : "Rutas de evacuaci\xc3\xb3n");
}
static void n1_select(int i)
{
    s_n1 = i;
    for (int k = 0; k < 8; k++) {
        bool on = k == i;
        lv_obj_set_style_bg_color(s_rbox[k], lv_color_hex(on ? M_SEL : M_ROOM), 0);
        lv_obj_set_style_border_color(s_rbox[k], lv_color_hex(on ? M_SELBD : M_ROOMBD), 0);
        lv_obj_set_style_text_color(lv_obj_get_child(s_rbox[k], 0), lv_color_hex(on ? M_SELTX : M_ROOMTX), 0);
        lv_obj_set_style_bg_color(s_rbtn[k], lv_color_hex(on ? M_SEL : C_PANEL), 0);
        lv_obj_set_style_radius(s_rbtn[k], on ? 12 : 26, 0);
        lv_obj_set_style_text_color(lv_obj_get_child(s_rbtn[k], 0), lv_color_hex(on ? M_SELTX : C_TEXT), 0);
    }
    const n1room_t *r = &R1[i];
    for (int k = 0; k < r->n; k++) { s_rpts[k].x = PX(r->pt[k][0]); s_rpts[k].y = PY(r->pt[k][1]); }
    lv_line_set_points(s_route, s_rpts, r->n);
    lv_label_set_text_fmt(lv_obj_get_child(s_sh_badge, 0), "%c", r->id);
    lv_label_set_text_fmt(s_sh_title, "Sal\xc3\xb3n %c", r->id);
    lv_label_set_text(s_sh_dir, r->dir);
}
static void on_n1(lv_event_t *e) { n1_select((int)(intptr_t)lv_event_get_user_data(e)); }
static void set_view(int v)
{
    s_view = v;
    if (v) { lv_obj_add_flag(s_campus, LV_OBJ_FLAG_HIDDEN); lv_obj_remove_flag(s_bldg, LV_OBJ_FLAG_HIDDEN); }
    else   { lv_obj_remove_flag(s_campus, LV_OBJ_FLAG_HIDDEN); lv_obj_add_flag(s_bldg, LV_OBJ_FLAG_HIDDEN); }
    for (int k = 0; k < 2; k++) {
        lv_obj_set_style_bg_color(s_seg[k], lv_color_hex(k == v ? M_CHIP : C_BG), 0);
        lv_label_set_text_fmt(lv_obj_get_child(s_seg[k], 0), "%s%s", k == v ? LV_SYMBOL_OK " " : "",
                              k ? "Edificio \xc2\xb7 N1" : "Campus");
        if (v) lv_obj_remove_flag(s_chip[k], LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(s_chip[k], LV_OBJ_FLAG_HIDDEN);
    }
}
static void on_seg(lv_event_t *e) { set_view((int)(intptr_t)lv_event_get_user_data(e)); }
static void on_chip(lv_event_t *e)
{
    int k = (int)(intptr_t)lv_event_get_user_data(e);
    s_chip_on[k] = !s_chip_on[k]; chip_paint(k);
    lv_obj_t *g = k ? s_ext : s_evac;
    if (s_chip_on[k]) lv_obj_remove_flag(g, LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(g, LV_OBJ_FLAG_HIDDEN);
}
static lv_obj_t *mbtn(lv_obj_t *p, int w, int h, uint32_t bd)
{
    lv_obj_t *b = lv_obj_create(p); plain(b, C_BG);
    lv_obj_set_size(b, w, h); lv_obj_set_style_radius(b, 22, 0);
    lv_obj_set_style_border_width(b, 2, 0); lv_obj_set_style_border_color(b, lv_color_hex(bd), 0);
    lv_obj_set_style_pad_all(b, 0, 0); lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_t *l = label(b, f18, C_TEXT, ""); lv_obj_center(l);
    return b;
}
static void map_controls(lv_obj_t *p)
{
    lv_obj_t *r = lv_obj_create(p); plain(r, C_BG);
    lv_obj_set_size(r, LV_PCT(100), 48); lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(r, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(r, 10, 0); lv_obj_remove_flag(r, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *seg = lv_obj_create(r); plain(seg, C_BG);
    lv_obj_set_size(seg, 370, 46); lv_obj_set_style_radius(seg, 23, 0);
    lv_obj_set_style_border_width(seg, 2, 0); lv_obj_set_style_border_color(seg, lv_color_hex(M_OUT), 0);
    lv_obj_set_style_pad_all(seg, 0, 0); lv_obj_set_style_clip_corner(seg, true, 0);
    lv_obj_set_flex_flow(seg, LV_FLEX_FLOW_ROW); lv_obj_remove_flag(seg, LV_OBJ_FLAG_SCROLLABLE);
    for (int k = 0; k < 2; k++) {
        s_seg[k] = mbtn(seg, 183, 42, C_BG); lv_obj_set_style_radius(s_seg[k], 0, 0); lv_obj_set_style_border_width(s_seg[k], 0, 0);
        lv_obj_add_event_cb(s_seg[k], on_seg, LV_EVENT_CLICKED, (void *)(intptr_t)k);
    }
    static const int CW[2] = { 280, 190 };
    for (int k = 0; k < 2; k++) {
        s_chip[k] = mbtn(r, CW[k], 44, M_OUT);
        lv_obj_add_event_cb(s_chip[k], on_chip, LV_EVENT_CLICKED, (void *)(intptr_t)k);
        chip_paint(k);
    }
}
static void bldg_build(lv_obj_t *p)
{
    s_bldg = lv_obj_create(p); plain(s_bldg, C_BG);
    lv_obj_set_size(s_bldg, LV_PCT(100), 476); lv_obj_set_style_pad_all(s_bldg, 0, 0);
    lv_obj_remove_flag(s_bldg, LV_OBJ_FLAG_SCROLLABLE);

    // plan card
    lv_obj_t *c = mbox(s_bldg, 0, 0, 444, 476, M_CARD, 0, 28);
    mline(c, OUTLINE, 8, M_OUT, 2, false);
    lv_obj_t *nv = mbox(c, 14, 14, 104, 32, M_INV, 0, 16);
    lv_obj_t *l = label(nv, f18, M_INVTX, "Nivel N1"); lv_obj_center(l);
    for (int i = 0; i < 4; i++) {
        lv_obj_t *w = mbox(c, PX(WC[i][0]), PY(WC[i][1]), WC[i][2], WC[i][3], M_NEU, M_OUT, 5);
        l = label(w, f18, 0xC4C6D3, "WC"); lv_obj_center(l);
    }
    lv_obj_t *st = mbox(c, PX(188), PY(237), 28, 21, M_NEU, M_OUT, 3);
    for (int k = 0; k < 4; k++) { lv_obj_t *h = mbox(st, 4 + k * 6, 2, 2, 15, 0xC4C6D3, 0, 0); (void)h; }
    for (int i = 0; i < 8; i++) {
        const n1room_t *r = &R1[i];
        s_rbox[i] = mbox(c, PX(r->x), PY(r->y), r->w, r->h, M_ROOM, M_ROOMBD, r->id == 'H' ? 16 : 10);
        lv_obj_add_flag(s_rbox[i], LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_ext_click_area(s_rbox[i], 6);
        char t[2] = { r->id, 0 };
        l = label(s_rbox[i], r->id == 'H' ? f40 : f24, M_ROOMTX, t); lv_obj_center(l);
        lv_obj_add_event_cb(s_rbox[i], on_n1, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    }
    s_evac = layer(c);
    for (int i = 0; i < 7; i++) {
        s_evpts[i][0].x = PX(EV[i][0]); s_evpts[i][0].y = PY(EV[i][1]);
        s_evpts[i][1].x = PX(EV[i][2]); s_evpts[i][1].y = PY(EV[i][3]);
        mline(s_evac, s_evpts[i], 2, M_EVAC, 3, true);
    }
    for (int i = 0; i < 4; i++) {
        l = label(s_evac, f18, M_EVAC, EVA[i][2] > 0 ? LV_SYMBOL_RIGHT : LV_SYMBOL_LEFT);
        lv_obj_set_pos(l, PX(EVA[i][0]) - (EVA[i][2] > 0 ? 4 : 12), PY(EVA[i][1]) - 11);
    }
    s_ext = layer(c);
    for (int i = 0; i < 8; i++) {
        lv_obj_t *x = mbox(s_ext, PX(EXT[i][0]) - 6, PY(EXT[i][1]) - 8, 12, 16, M_EXT, 0, 3);
        lv_obj_set_style_border_width(x, 1, 0); lv_obj_set_style_border_color(x, lv_color_hex(M_EXTBD), 0);
    }
    s_route = mline(c, s_rpts, 2, M_SEL, 6, false);
    lv_obj_t *aq = mbox(c, PX(166), PY(381), 70, 28, M_INV, M_RING, 14);
    lv_obj_set_style_border_width(aq, 3, 0);
    l = label(aq, f18, M_INVTX, "AQU\xc3\x8d"); lv_obj_center(l);
    // legend (bottom-left of the card)
    static const lv_point_precise_t LG[2] = { {0, 0}, {30, 0} };
    lv_obj_t *lg = mline(c, LG, 2, M_EVAC, 3, true); lv_obj_set_pos(lg, 16, 382);
    l = label(c, f18, C_DIM, "Evacuaci\xc3\xb3n"); lv_obj_set_pos(l, 54, 370);
    lg = mline(c, LG, 2, M_SEL, 6, false); lv_obj_set_pos(lg, 16, 412);
    l = label(c, f18, C_DIM, "Tu ruta"); lv_obj_set_pos(l, 54, 400);
    lv_obj_t *x = mbox(c, 24, 432, 12, 16, M_EXT, 0, 3);
    lv_obj_set_style_border_width(x, 1, 0); lv_obj_set_style_border_color(x, lv_color_hex(M_EXTBD), 0);
    l = label(c, f18, C_DIM, "Extintor"); lv_obj_set_pos(l, 54, 430);

    // right column: room buttons + bottom sheet
    lv_obj_t *rc = lv_obj_create(s_bldg); plain(rc, C_BG);
    lv_obj_set_pos(rc, 460, 0); lv_obj_set_size(rc, 550, 476); lv_obj_set_style_pad_all(rc, 0, 0);
    lv_obj_remove_flag(rc, LV_OBJ_FLAG_SCROLLABLE);
    l = label(rc, f18, C_DIM, "Salones del nivel N1"); lv_obj_set_pos(l, 4, 0);
    for (int i = 0; i < 8; i++) {
        s_rbtn[i] = mbtn(rc, 128, 52, M_OUT);
        lv_obj_set_pos(s_rbtn[i], (i % 4) * 138, 34 + (i / 4) * 62);
        lv_obj_t *bl = lv_obj_get_child(s_rbtn[i], 0); lv_obj_set_style_text_font(bl, f24, 0);
        lv_label_set_text_fmt(bl, "Sal\xc3\xb3n %c", R1[i].id);
        lv_obj_add_event_cb(s_rbtn[i], on_n1, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    }
    lv_obj_t *sh = mbox(rc, 0, 170, 540, 306, C_PANEL, 0, 28);
    lv_obj_set_style_pad_all(sh, 24, 0);
    lv_obj_t *grab = mbox(sh, 0, -12, 48, 5, M_OUT, 0, 3); lv_obj_align(grab, LV_ALIGN_TOP_MID, 0, -12);
    s_sh_badge = mbox(sh, 0, 6, 52, 52, M_SEL, 0, 14);
    l = label(s_sh_badge, f30, M_SELTX, "H"); lv_obj_center(l);
    s_sh_title = label(sh, f40, C_TEXT, ""); lv_obj_set_pos(s_sh_title, 70, 8);
    s_sh_dir = label(sh, f24, C_TEXT, ""); lv_obj_set_pos(s_sh_dir, 0, 80);
    lv_obj_set_width(s_sh_dir, 490); lv_label_set_long_mode(s_sh_dir, LV_LABEL_LONG_WRAP);
    l = label(sh, f18, C_DIM, "Sala del evento: por asignar en event.json"); lv_obj_align(l, LV_ALIGN_BOTTOM_LEFT, 0, 0);
    n1_select(s_n1);
}

static void show_tab(int i)
{
    s_tab = i;
    for (int k = 0; k < 7; k++) {
        if (k == i) lv_obj_remove_flag(s_pane[k], LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(s_pane[k], LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_style_bg_color(s_nav[k], lv_color_hex(k == i ? C_PINK : C_PANEL), 0);
    }
}
static void on_nav(lv_event_t *e) { show_tab((int)(intptr_t)lv_event_get_user_data(e)); }

static int fetch_url(const char *url, const char *key, char **out)
{
    esp_http_client_config_t c = { .url = url, .timeout_ms = 6000, .crt_bundle_attach = esp_crt_bundle_attach, .buffer_size = 4096 };
    esp_http_client_handle_t h = esp_http_client_init(&c); if (!h) return -1;
    esp_http_client_set_header(h, "Accept", "application/json");
    if (key && key[0]) {                       // header name not confirmed yet: send both forms
        char a[200]; snprintf(a, sizeof a, "Bearer %s", key);
        esp_http_client_set_header(h, "Authorization", a);
        esp_http_client_set_header(h, "X-API-Key", key);
    }
    int st = -1;
    if (esp_http_client_open(h, 0) == ESP_OK) {
        esp_http_client_fetch_headers(h);
        st = esp_http_client_get_status_code(h);
        size_t cap = 16384, n = 0; char *b = malloc(cap + 1);
        int k;
        while (b && (k = esp_http_client_read(h, b + n, cap - n)) > 0) { n += k; if (n >= cap) break; }
        if (b) { b[n] = 0; *out = b; }
    }
    esp_http_client_cleanup(h);
    return st;
}

// ---------- OnStage platform API (os_url / os_key / os_event in NVS; none set = GitHub JSON) ----------
static char s_os_url[160], s_os_key[160], s_os_event[64];

static void jesc(char *d, size_t dn, const char *v)             // JSON-escape v into d
{
    size_t n = 0;
    for (; *v && n + 3 < dn; v++) {
        if (*v == '"' || *v == '\\') { d[n++] = '\\'; d[n++] = *v; }
        else if ((unsigned char)*v >= 0x20) d[n++] = *v;
    }
    d[n] = 0;
}
// "2026-12-09T17:00:00+00:00" -> "11:00" in CDMX (UTC-6, no DST); "" if unparsable
static void iso_hm(const char *iso, char out[6])
{
    out[0] = 0;
    const char *t = strchr(iso, 'T'); if (!t || strlen(t) < 6) return;
    int hh = atoi(t + 1), mm = atoi(t + 4), off = 0;
    const char *z = t + 6; while (*z && *z != '+' && *z != '-' && *z != 'Z') z++;
    if (*z == '+' || *z == '-') { int oh = atoi(z + 1), om = strlen(z) >= 6 ? atoi(z + 4) : 0; off = (oh * 60 + om) * (*z == '-' ? -1 : 1); }
    int m = ((hh * 60 + mm - off - 360) % 1440 + 1440) % 1440;
    snprintf(out, 6, "%02d:%02d", m / 60, m % 60);
}
// replace the array value of "key" in j with arr; returns malloc'd json
static char *splice(const char *j, const char *key, const char *arr)
{
    char pat[32]; snprintf(pat, sizeof pat, "\"%s\"", key);
    const char *p = strstr(j, pat); if (!p) return NULL;
    const char *a = strchr(p, '['); if (!a) return NULL;
    int d = 0; bool str = false; const char *e = a;
    for (; *e; e++) {
        if (str) { if (*e == '\\' && e[1]) e++; else if (*e == '"') str = false; continue; }
        if (*e == '"') str = true; else if (*e == '[') d++; else if (*e == ']' && --d == 0) break;
    }
    if (!*e) return NULL;
    size_t n1 = a - j, n2 = strlen(arr), n3 = strlen(e + 1);
    char *o = malloc(n1 + n2 + n3 + 1); if (!o) return NULL;
    memcpy(o, j, n1); memcpy(o + n1, arr, n2); memcpy(o + n1 + n2, e + 1, n3 + 1);
    return o;
}
// GET schedule (+ availability per running session) and rebuild rooms/talks on top of the built-in JSON
static char *os_fetch(int *status)
{
    char url[300]; char *body = NULL;
    snprintf(url, sizeof url, "%s/events/%s/schedule", s_os_url, s_os_event);
    int st = fetch_url(url, s_os_key, &body); *status = st;
    ESP_LOGI(TAG, "GET schedule -> %d", st);
    if (st != 200 || !body || !strstr(body, "\"sessions\"")) { free(body); return NULL; }
    const char *ss[32], *se[32]; int n = objs(body, "sessions", ss, se, 32);
    if (n == 0) { free(body); return NULL; }
    time_t t = time(NULL); struct tm tm; localtime_r(&t, &tm);
    char now[6]; snprintf(now, sizeof now, "%02d:%02d", tm.tm_hour, tm.tm_min);
    bool clock_ok = tm.tm_year > 120;
    static char rid[16][48]; static bool rfull[16]; int rn = 0;
    size_t cap = 12288, tl = 1; char *talks = malloc(cap); if (!talks) { free(body); return NULL; }
    strcpy(talks, "[");
    for (int i = 0; i < n; i++) {
        char *id = fld(ss[i], se[i], "slug"), *ti = fld(ss[i], se[i], "title"), *rm = fld(ss[i], se[i], "room");
        if (!id[0]) { free(id); id = fld(ss[i], se[i], "id"); }   // routes take the slug; id as fallback
        char *sa = fld(ss[i], se[i], "starts_at"), *ea = fld(ss[i], se[i], "ends_at"), *sp = fld(ss[i], se[i], "speaker");
        char sh[6], eh[6]; iso_hm(sa, sh); iso_hm(ea, eh);
        if (!rm[0]) { free(rm); rm = strdup("Por asignar"); }
        int r = 0; for (; r < rn; r++) if (!strcmp(rid[r], rm)) break;
        if (r == rn && rn < 16) { snprintf(rid[rn], sizeof rid[rn], "%s", rm); rfull[rn] = false; rn++; }
        if (clock_ok && r < 16 && strcmp(sh, now) <= 0 && strcmp(now, eh) < 0 && id[0]) {   // running: is it full?
            char *ab = NULL; char u2[300];
            snprintf(u2, sizeof u2, "%s/events/%s/availability", s_os_url, id);
            if (fetch_url(u2, s_os_key, &ab) == 200 && ab) { char *av = json_str(ab, "available"); if (av && !strcmp(av, "0")) rfull[r] = true; free(av); }
            free(ab);
        }
        char et[200], er[96], es[96];
        jesc(et, sizeof et, ti); jesc(er, sizeof er, rm); jesc(es, sizeof es, sp);
        char item[640];
        int k = snprintf(item, sizeof item, "%s{\"start\":\"%s\",\"end\":\"%s\",\"room\":\"%s\",\"title\":\"%s\",\"speaker\":\"%s\"}",
                         tl > 1 ? "," : "", sh, eh, er, et, es);
        if (k > 0 && tl + k + 2 < cap) { memcpy(talks + tl, item, k); tl += k; talks[tl] = 0; }
        free(id); free(ti); free(rm); free(sa); free(ea); free(sp);
    }
    strcat(talks, "]");
    free(body);
    // rooms: one per API room; keep where/map from a built-in room with the same name
    const char *bs[16], *be[16]; int bn = objs(ev_json_start, "rooms", bs, be, 16);
    char *rooms = malloc(4096); size_t rl = 1; strcpy(rooms, "[");
    for (int r = 0; r < rn && rooms; r++) {
        char wh[96] = "", mp[32] = "";
        for (int b = 0; b < bn; b++) { char *nm = fld(bs[b], be[b], "name"); if (!strcasecmp(nm, rid[r])) {
            char *w = fld(bs[b], be[b], "where"), *m = fld(bs[b], be[b], "map"); jesc(wh, sizeof wh, w); jesc(mp, sizeof mp, m); free(w); free(m); }
            free(nm); }
        char er[96]; jesc(er, sizeof er, rid[r]);
        char item[320];
        int k = snprintf(item, sizeof item, "%s{\"id\":\"%s\",\"name\":\"%s\",\"where\":\"%s\",\"map\":\"%s\",\"status\":\"%s\"}",
                         rl > 1 ? "," : "", er, er, wh, mp, rfull[r] ? "full" : "open");
        if (k > 0 && rl + k + 2 < 4096) { memcpy(rooms + rl, item, k); rl += k; rooms[rl] = 0; }
    }
    if (rooms) strcat(rooms, "]");
    char *j1 = rooms ? splice(ev_json_start, "rooms", rooms) : NULL;
    char *j2 = j1 ? splice(j1, "talks", talks) : NULL;
    free(j1); free(rooms); free(talks);
    return j2;
}

static int fetch(char **out) { return fetch_url(EV_URL, NULL, out); }

static void poll_task(void *x)
{
    while (s_up) {
        char *body = NULL; int st = -1; bool api = false;
        if (s_os_url[0]) {
            body = os_fetch(&st); api = body != NULL;
            if (!api) ESP_LOGW(TAG, "OnStage API unavailable (%d): trying GitHub", st);
        }
        if (!api) { st = fetch(&body); ESP_LOGI(TAG, "GET event.json -> %d", st); }
        if ((api || st == 200) && body && strstr(body, "\"talks\"")) {
            lock(); free(s_json); s_json = body; body = NULL;
            time_t t = time(NULL); struct tm tm; localtime_r(&t, &tm);
            snprintf(s_src, sizeof s_src, "%s %02d:%02d", api ? "API OnStage" : "GitHub", tm.tm_hour, tm.tm_min);
            fill(); show_tab(s_tab); unlock();
        }
        free(body);
        for (int i = 0; i < 600 && s_up; i++) vTaskDelay(pdMS_TO_TICKS(100));
    }
    s_task = NULL; vTaskDelete(NULL);
}
void event_leave(void) { s_up = false; }

void event_app_open(void)
{
    if (!s_os_url[0]) {
        settings_get_str("os_url", s_os_url, sizeof s_os_url);
        settings_get_str("os_key", s_os_key, sizeof s_os_key);
        if (!settings_get_str("os_event", s_os_event, sizeof s_os_event)) snprintf(s_os_event, sizeof s_os_event, "devfest-cdmx-2026");
        size_t L = strlen(s_os_url); if (L && s_os_url[L - 1] == '/') s_os_url[L - 1] = 0;
        ESP_LOGI(TAG, "OnStage API: %s (key %s, event %s)", s_os_url[0] ? s_os_url : "off", s_os_key[0] ? "set" : "none", s_os_event);
    }
    if (!s_scr) {
        s_json = strdup(ev_json_start);
        lv_obj_t *body = app_frame(&s_scr, "OnStage  ·  DevFest CDMX", C_PINK);
        lv_obj_remove_flag(body, LV_OBJ_FLAG_SCROLLABLE);
        s_banner = lv_obj_create(body); plain(s_banner, C_AMBER);
        lv_obj_set_size(s_banner, LV_PCT(100), 46); lv_obj_set_style_radius(s_banner, 10, 0);
        lv_obj_remove_flag(s_banner, LV_OBJ_FLAG_SCROLLABLE); lv_obj_align(s_banner, LV_ALIGN_TOP_LEFT, 0, 0);
        s_bannertxt = label(s_banner, f24, C_BG, ""); lv_obj_align(s_bannertxt, LV_ALIGN_LEFT_MID, 8, 0);
        lv_label_set_long_mode(s_bannertxt, LV_LABEL_LONG_SCROLL_CIRCULAR); lv_obj_set_width(s_bannertxt, 1200);
        static const char *NAV[7] = { LV_SYMBOL_PLAY " Ahora", LV_SYMBOL_GPS " Mapa", LV_SYMBOL_LIST " Agenda",
                                      LV_SYMBOL_FILE " FAQ", LV_SYMBOL_OK " Llegada", LV_SYMBOL_SETTINGS " Staff",
                                      LV_SYMBOL_CHARGE " VIP" };
        lv_obj_t *nav = lv_obj_create(body); plain(nav, C_BG);
        lv_obj_set_size(nav, 200, 540); lv_obj_align(nav, LV_ALIGN_TOP_LEFT, 0, 54);
        lv_obj_set_flex_flow(nav, LV_FLEX_FLOW_COLUMN); lv_obj_set_style_pad_row(nav, 10, 0);
        lv_obj_remove_flag(nav, LV_OBJ_FLAG_SCROLLABLE);
        for (int i = 0; i < 7; i++) {
            s_nav[i] = pill(nav, NAV[i], C_PANEL, f24); lv_obj_set_size(s_nav[i], LV_PCT(100), 66);
            lv_obj_add_event_cb(s_nav[i], on_nav, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        }
        for (int i = 0; i < 7; i++) s_pane[i] = pane(body);
        vip_build(s_pane[6]);
        // map pane: fixed canvas + room bar
        lv_obj_set_flex_flow(s_pane[1], LV_FLEX_FLOW_COLUMN);
        lv_obj_remove_flag(s_pane[1], LV_OBJ_FLAG_SCROLLABLE);
        map_controls(s_pane[1]);
        s_campus = lv_obj_create(s_pane[1]); plain(s_campus, C_BG);
        lv_obj_set_size(s_campus, LV_PCT(100), LV_SIZE_CONTENT); lv_obj_set_flex_flow(s_campus, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(s_campus, 8, 0); lv_obj_remove_flag(s_campus, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_t *mp = lv_obj_create(s_campus); plain(mp, 0x0F2A1E);
        lv_obj_set_size(mp, 1000, 400); lv_obj_set_style_radius(mp, 12, 0); lv_obj_remove_flag(mp, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_pad_all(mp, 0, 0);
        lv_obj_t *rt = lv_obj_create(mp); plain(rt, C_LINE); lv_obj_set_size(rt, 1000, 26); lv_obj_set_pos(rt, 0, 0);
        lv_obj_t *l = label(rt, f18, C_DIM, "Prolongación Canal de Miramontes"); lv_obj_center(l);
        lv_obj_t *rb = lv_obj_create(mp); plain(rb, C_LINE); lv_obj_set_size(rb, 1000, 26); lv_obj_set_pos(rb, 0, 374);
        l = label(rb, f18, C_DIM, "Anillo Periférico"); lv_obj_center(l);
        lv_obj_t *rl = lv_obj_create(mp); plain(rl, C_LINE); lv_obj_set_size(rl, 22, 348); lv_obj_set_pos(rl, 76, 26);
        for (int i = 0; i < BN; i++) {
            lv_obj_t *o = lv_obj_create(mp); plain(o, C_PANEL);
            lv_obj_set_size(o, B[i].w, B[i].h); lv_obj_set_pos(o, B[i].x + 10, B[i].y);
            lv_obj_set_style_radius(o, 8, 0); lv_obj_set_style_border_width(o, 2, 0); lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_set_style_pad_all(o, 2, 0);
            lv_obj_t *t = label(o, f18, C_TEXT, B[i].name); lv_obj_center(t);
            s_bld_box[i] = o;
        }
        s_here = label(mp, f18, C_AMBER, LV_SYMBOL_GPS " AQUÍ"); lv_obj_add_flag(s_here, LV_OBJ_FLAG_HIDDEN);
        lv_obj_t *bar = lv_obj_create(s_campus); plain(bar, C_BG); s_bar = bar;
        lv_obj_set_size(bar, LV_PCT(100), LV_SIZE_CONTENT); lv_obj_set_flex_flow(bar, LV_FLEX_FLOW_ROW_WRAP);
        lv_obj_set_style_pad_column(bar, 10, 0); lv_obj_set_style_pad_row(bar, 8, 0); lv_obj_remove_flag(bar, LV_OBJ_FLAG_SCROLLABLE);
        bldg_build(s_pane[1]);
        set_view(1);
        s_status = label(body, f18, C_DIM, ""); lv_obj_align(s_status, LV_ALIGN_BOTTOM_LEFT, 0, 4);
        fill();
        show_tab(0);
    } else { fill(); show_tab(s_tab); }
    open_scr(s_scr);
    if (!s_task) { s_up = true; xTaskCreatePinnedToCore(poll_task, "event", 8192, NULL, 3, &s_task, 0); }
    else s_up = true;
}

void event_show_tab(int i)            // serial "evtab <n>": switch OnStage tab (demos, screenshots)
{
    if (!s_scr || i < 0 || i > 6) return;
    lock(); show_tab(i); unlock();
}

void event_n1_room(char id)           // serial "evroom <A-H>": select a room on the N1 plan (demos, screenshots)
{
    if (!s_scr || id < 'A' || id > 'H') return;
    lock(); show_tab(1); set_view(1); n1_select(id - 'A'); unlock();
}
