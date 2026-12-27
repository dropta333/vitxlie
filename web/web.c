/* SPDX-License-Identifier: MPL-2.0
 * VITXLIE in the browser: the same app.c over a small platform (buttons, keys, screen, sound). */
#include <string.h>
#define PLAT_HOST
#include "app.h"
#define X(n) __attribute__((export_name(n)))
static uint16_t fb[240 * 240];
static uint32_t ms, btn, keys, led_b, led_k, mq[64], mr, mw, saves;
static int32_t enc[NE], out[2048];
static float outf[2048];
static uint32_t vol = 3000;
static uint8_t store[OBJ_NOBJ][64];
static uint32_t store_n[OBJ_NOBJ];
static uint8_t flash[0x40000];               /* 0x9A000 .. 0xD9FFF: the eight projects */
#define FL0 0x9A000u
void *memcpy(void *d, const void *s, size_t n) { char *a = d; const char *b = s; while (n--) *a++ = *b++; return d; }
void *memset(void *d, int c, size_t n) { char *a = d; while (n--) *a++ = (char)c; return d; }
size_t strlen(const char *s) { size_t n = 0; while (s[n]) n++; return n; }
char *strcpy(char *d, const char *s) { char *r = d; while ((*d++ = *s++)) ; return r; }
char *strncpy(char *d, const char *s, size_t n) { size_t i = 0; for (; i < n && s[i]; i++) d[i] = s[i]; for (; i < n; i++) d[i] = 0; return d; }
static void lcd_sync(void) {}
static void lcd_blit(uint32_t x, uint32_t y, uint32_t w, uint32_t h, const uint16_t *p)
{ uint32_t i, j; for (j = 0; j < h; j++) for (i = 0; i < w; i++) { uint16_t v = p[j * w + i]; fb[(y + j) * 240 + x + i] = (uint16_t)(v >> 8 | v << 8); } }
static void lcd_fill(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint16_t c) { uint32_t i, j; for (j = 0; j < h; j++) for (i = 0; i < w; i++) fb[(y + j) * 240 + x + i] = c; }
#include "gfx.c"
uint32_t plat_ms(void) { return ms; }
uint32_t plat_buttons(void) { return btn; }
uint32_t plat_keys(void) { return keys; }
int32_t plat_enc(int r) { int32_t e = enc[r]; enc[r] = 0; return e; }
uint32_t plat_master(void) { return vol; }
void plat_leds(uint32_t b, uint32_t k) { led_b = b; led_k = k; }
void plat_glow(int on) { (void)on; }
void plat_play_red(int r) { (void)r; }
int plat_midi_in(uint32_t *p, int *port) { if (mr == mw) return 0; *p = mq[mr++ & 63]; if (port) *port = 0; return 1; }
int plat_store_load(uint32_t o, void *d, uint32_t n) { if (!store_n[o]) return -1; if (n > store_n[o]) n = store_n[o]; memcpy(d, store[o], n); return (int)n; }
int plat_store_save(uint32_t o, const void *s, uint32_t n) { if (n > sizeof store[0]) return -1; memcpy(store[o], s, n); store_n[o] = n; if (o == OBJ_SETTINGS) saves++; return 0; }
const uint8_t *plat_data(uint32_t o) { return o >= FL0 && o < FL0 + sizeof flash ? flash + (o - FL0) : 0; }
int plat_data_erase(uint32_t o) { if (!plat_data(o)) return -1; memset(flash + (o - FL0), 255, 4096); if (!(o & 0x7FFFu)) saves++; return 0; }
int plat_data_write(uint32_t o, const void *s, uint32_t n) { uint32_t i; if (!plat_data(o)) return -1; for (i = 0; i < n; i++) flash[o - FL0 + i] &= ((const uint8_t *)s)[i]; saves++; return 0; }
int strcmp(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return (uint8_t)*a - (uint8_t)*b; }
static int32_t bat = 610;                    /* the page's battery: its reading, or 0 for USB */
int plat_battery(void) { return !bat ? 4 : bat < 531 ? 0 : bat < 561 ? 1 : bat < 591 ? 2 : 3; }
int32_t plat_battery_raw(void) { return bat ? bat : 610; }
static uint32_t cpu_pct;
uint32_t plat_cpu_pct(void) { return cpu_pct; }
#ifndef OWN_CPU2
int plat_cpu2_set(int on) { (void)on; return -1; }
int plat_cpu2_on(void) { return 0; }
int plat_cpu2_run(void (*fn)(uint32_t), uint32_t a) { (void)fn; (void)a; return 0; }
int plat_cpu2_wait(void) { return 0; }
void plat_cpu2_sync(void) {}
#endif
#include "app.c"
X("w_init") void w_init(void) { palette_set(4u); app_init(); app_ui_init(); }
X("w_frame") void w_frame(uint32_t t) { ms = t; app_frame(); }
X("w_input") void w_input(void) { app_input_only(); }
X("w_render") const float *w_render(uint32_t n) { uint32_t i; app_render(out, n, vol * vol >> 12); for (i = 0; i < 2 * n; i++) outf[i] = (float)out[i] / 8388608.0f; return outf; }
X("w_key") void w_key(uint32_t k, uint32_t on) { if (on) keys |= 1u << k; else keys &= ~(1u << k); app_input_only(); }
X("w_btn") void w_btn(uint32_t k, uint32_t on) { if (on) btn |= 1u << k; else btn &= ~(1u << k); app_input_only(); }
X("w_enc") void w_enc(uint32_t k, int32_t d) { enc[k] += d; app_input_only(); }
X("w_vol") void w_vol(uint32_t v) { vol = v; }
X("w_fb") const uint16_t *w_fb(void) { return fb; }
X("w_ledb") uint32_t w_ledb(void) { return led_b; }
X("w_ledk") uint32_t w_ledk(void) { return led_k; }
X("w_color") uint32_t w_color(void) { uint32_t c = MC(g.trk); return (c >> 11) * 255 / 31 << 16 | (c >> 5 & 63) * 255 / 63 << 8 | (c & 31) * 255 / 31; }
X("w_saves") uint32_t w_saves(void) { return saves; }
X("w_flash") uint8_t *w_flash(void) { return flash; }
X("w_blank") void w_blank(void) { memset(flash, 255, sizeof flash); }
X("w_last") uint32_t w_last(uint32_t set, uint32_t v) { uint32_t *q = (uint32_t *)(void *)store[OBJ_SETTINGS]; if (set) { q[0] = MAGIC8; q[1] = v; store_n[OBJ_SETTINGS] = 8; } return store_n[OBJ_SETTINGS] ? q[1] : 0; }
/* what the version before this one kept (four tracks, one project): brought over as a project */
typedef struct { uint32_t magic; uint8_t p[4][NPP][4], preset[4], level[4], mute[4], vary[4], len[4][4], mach[4], mem[12][NPP][4], have[12], trk, bpm, swing, chan, pat; int8_t shift; uint8_t rsv[2]; } old_t;
static struct { uint8_t o[3840]; uint8_t s[8][3840]; } olds;
X("w_old") uint8_t *w_old(void) { return olds.o; }
X("w_import") uint32_t w_import(uint32_t n)
{
    const old_t *q = (const old_t *)(const void *)olds.o; uint32_t t, i, pt;
    if (n != sizeof *q || q->magic != 0x56545833u) return 0;
    proj_new();
    for (t = 0; t < 4u; t++) { memcpy(g.p[t], q->p[t], sizeof g.p[t]); g.preset[t] = q->preset[t]; g.level[t] = q->level[t]; g.mute[t] = q->mute[t]; g.vary[t] = q->vary[t]; g.mach[t] = q->mach[t];
        for (pt = 0; pt < 4u; pt++) { g.len[pt][t] = q->len[pt][t]; memcpy(sq[pt][t], olds.s[pt * 2u + t / 2u] + t % 2u * sizeof sq[0][0], sizeof sq[0][0]); } }
    g.bpm = q->bpm; g.swing = q->swing; g.pat = q->pat; g.shift = q->shift; strcpy(g.name, "ANTERIOR");
    i = proj_save(0) == 0; base_all();
    return i;
}
X("w_intro") void w_intro(void) { intro_start(); }
X("w_test") void w_test(uint32_t m, uint32_t pr) { uint32_t t; for (t = 0; t < NT; t++) g.mute[t] = t != 0; g.trk = 0; mach_set(0, m); preset_load(0, pr); if (drum(0)) for (t = 0; t < 16u; t++) { sq[0][0][t].on = t % 4u == 0 || t == 14u; sq[0][0][t].note[0] = 36; } g.level[0] = 100; g.root = 9; ui.intro = 0; ui.page = 0; }
X("w_bat") void w_bat(int32_t v) { bat = v; }
X("w_seed") void w_seed(uint32_t v) { rnd ^= v; }

/* what the manual beside the screen needs to know: the window, and the names of its knobs */
X("w_win") uint32_t w_win(void) { return ui.page | (uint32_t)(ui.ring != 0) << 8 | (uint32_t)drum(g.trk) << 9 | (uint32_t)g.trk << 12 | (uint32_t)g.mach[g.trk] << 16 | (uint32_t)(RSET != 0) << 24; }
X("w_lab") const char *w_lab(uint32_t k) { return knob_name(k & 3u); }
X("w_mach") const char *w_mach(void) { return M_NAME[MACH(g.trk)]; }
X("w_fam") const char *w_fam(void) { return family(MACH(g.trk)); }
X("w_look") void w_look(void) { all_off(); go(PG_GLO4); }
