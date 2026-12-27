/* SPDX-License-Identifier: MPL-2.0
 * VITXLIE: a dark synth for the FM-1. App settings and contract with fm1-base (from its template). */
#pragma once
#include <stdint.h>
#include "plat.h"
#define APP_NAME "VITXLIE"
#define APP_SPLASH_RGB RGB(168, 85, 255)
#define APP_BLOCK 256u
enum { OBJ_SETTINGS, OBJ_PANEL, OBJ_NOBJ };             /* settings: which project was played last (the projects: app.c) */
#define APP_STORE_MAP {0xFC000u, 0xDC000u}
void app_init(void);
void app_render(int32_t *lr, uint32_t n, uint32_t master_q12);
void app_panic(void);
void app_ui_init(void);
void app_frame(void);
void app_input_only(void);
void app_say(const char *a, const char *b);
#define APP_SPLASH                       /* the app has its own intro (app.c): the platform's splash is a black screen */
void app_splash(void);
#define APP_BATTERY_RAW                  /* plat_battery_raw: the cell's reading, for the battery's level */
#define APP_SYS_TEXT                     /* the platform's screens in our own letters: its typefaces stay out of the image (app.c) */
#define APP_CANVAS_PX (240u * 80u)         /* the screen goes out in strips of 80 rows */
