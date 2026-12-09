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

static const char *TAG = "event";
#define EV_URL "https://raw.githubusercontent.com/zenilify/GDG_CDMX/main/data/event.json"
extern const char ev_json_start[] asm("_binary_event_json_start");

static lv_obj_t *s_scr, *s_banner, *s_bannertxt, *s_status, *s_pane[7], *s_nav[7], *s_bld_box[16], *s_here;
static char *s_json;                 // current data (malloc'd)
static char s_src[48] = "integrado";
static char s_sel[16] = "";          // map building highlighted
static int s_tab;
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
        lv_obj_t *bar = lv_obj_get_child(s_pane[1], 1);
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

static void show_tab(int i)
{
    s_tab = i;
    for (int k = 0; k < 7; k++) {
        if (k == i) lv_obj_remove_flag(s_pane[k], LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(s_pane[k], LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_style_bg_color(s_nav[k], lv_color_hex(k == i ? C_PINK : C_PANEL), 0);
    }
}
static void on_nav(lv_event_t *e) { show_tab((int)(intptr_t)lv_event_get_user_data(e)); }

static int fetch(char **out)
{
    esp_http_client_config_t c = { .url = EV_URL, .timeout_ms = 6000, .crt_bundle_attach = esp_crt_bundle_attach, .buffer_size = 4096 };
    esp_http_client_handle_t h = esp_http_client_init(&c); if (!h) return -1;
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
static void poll_task(void *x)
{
    while (s_up) {
        char *body = NULL; int st = fetch(&body);
        ESP_LOGI(TAG, "GET event.json -> %d", st);
        if (st == 200 && body && strstr(body, "\"talks\"")) {
            lock(); free(s_json); s_json = body; body = NULL;
            time_t t = time(NULL); struct tm tm; localtime_r(&t, &tm);
            snprintf(s_src, sizeof s_src, "GitHub %02d:%02d", tm.tm_hour, tm.tm_min);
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
        lv_obj_t *mp = lv_obj_create(s_pane[1]); plain(mp, 0x0F2A1E);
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
        lv_obj_t *bar = lv_obj_create(s_pane[1]); plain(bar, C_BG);
        lv_obj_set_size(bar, LV_PCT(100), LV_SIZE_CONTENT); lv_obj_set_flex_flow(bar, LV_FLEX_FLOW_ROW_WRAP);
        lv_obj_set_style_pad_column(bar, 10, 0); lv_obj_set_style_pad_row(bar, 8, 0); lv_obj_remove_flag(bar, LV_OBJ_FLAG_SCROLLABLE);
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
