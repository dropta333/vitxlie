/* SPDX-License-Identifier: MPL-2.0
 * VITXLIE: twelve dark machines and four drums, four tracks for each, a sequencer of up to 128 steps, eight projects. Prototype.
 * Every machine has the same four knobs: TONE, SHAPE, MOVE, DIRT. A track's pages carry its machine's colour; the
 * sequencer and the global page are purple; whatever is being turned is red. */
#include "fastmath.h"

enum { M_REESE, M_ACID, M_PSY, M_EBM, M_PUNK, M_RUMBLE, M_HYPER, M_STAB, M_HOOVER, M_COLD, M_METAL, M_ZAP, M_KICK, M_SNARE, M_CLAP, M_HAT, M_TOM, M_PERC, NMACH };
#define NMEM 16                              /* the machines a project had when its shape was settled; the later ones are kept at its end */
#define NT 12                                /* tracks: 1 to 4 and 9 to 12 take any machine, 5 to 8 a drum */
#define NSY 4
#define ANY(t) ((t) < 4u || (t) >= 8u)
#define SB(t) ((t) < 4u ? (t) : (t) - 4u)     /* and those have a string and an ensemble of their own: which */
#define PGT 8u                               /* a page of tracks on the mixer and on SEQ: 1 to 8, 9 to 12 */
#define TP0 (g.trk / PGT * PGT)              /* the first one of the page being shown, and how many */
#define TPN (NT - TP0 < PGT ? NT - TP0 : PGT)
enum { PG_SOUND, PG_EDIT, PG_ENV, PG_LFO, PG_FX, PG_ARP, NPP, PG_STEP = NPP, PG_LOCK, PG_TRACK, PG_GLO, PG_SCALE, PG_MIX, PG_ARP2, PG_MORE, PG_MORE2, PG_GLO2, PG_GLO3, PG_FILT, PG_SAVE, NPG };
#define IS_GLO(p) ((p) == PG_GLO || (p) == PG_GLO2 || (p) == PG_GLO3)
#define GLO_K(p, k) (((p) == PG_GLO ? 0u : (p) == PG_GLO2 ? 4u : 8u) + (k))
#define IS_MORE(p) ((p) == PG_MORE || (p) == PG_MORE2)
#define IS_SEQ(p) ((p) >= PG_STEP && (p) <= PG_TRACK)
#define NV 4
#define NS 128                               /* steps, at most */
#define PG16 16                              /* and a page of them, on the white keys */
#define NPAT 4
#define SR 44100.0f
#define CHUNK 32u

/* a step: its notes (-1 none), velocity, length in steps, slide into it, chance, repeats, and two knobs of its own
 * (0: the track's) */
typedef struct { int8_t note[4]; uint8_t on, vel, len, slide, chance, rep, tone, move; } step_t;
typedef struct {
    uint32_t magic;
    uint8_t p[NT][NPP][4];
    uint8_t preset[NT], level[NT], mute[NT], vary[NT];
    uint8_t len[NPAT][NT];
    uint8_t mach[NT], mem[NMEM][NPP][4], have[NMEM];   /* each track's machine; each machine as it was left */
    uint8_t root, scale, chord, snap;
    char name[9];
    uint8_t trk, bpm, swing, chan, pat;   /* chan 0: every channel plays the machine shown; n: n .. n+7 the eight */
    int8_t shift;
    uint8_t rsv[2];
} song_t;
static song_t g;
static step_t sq[NPAT][NT][NS] PLAT_POOL;
static uint8_t pan[NT];                      /* 0 left, 64 the middle, 127 right (stored after the list's bits: the projects saved before it have none) */
/* the sound's second and third pages: TUNE (64: as played, a semitone each), PUNCH, LOWCUT, DRIFT; then DRIVE, DECAY (64: as the envelope says), CRUSH, WIDTH; and each machine's as it was left. Kept after the arpeggiator's in a project */
static uint32_t txt_n(const char *s) { uint32_t n = 0; while (s[n]) n++; return n; }
static void txt_to(char *d, const char *s, uint32_t n) { while (n && *s) { *d++ = *s++; n--; } while (n--) *d++ = 0; }
static void txt(char *d, const char *s) { while ((*d++ = *s++)) ; }      /* (the chip's library has no string functions) */
enum { MO_TUNE, MO_PUNCH, MO_CUT, MO_DRIFT };
enum { M2_DRIVE, M2_DECAY, M2_CRUSH, M2_WIDTH };
static uint8_t mem2[NMACH - NMEM][NPP][4], have2[NMACH - NMEM];
static uint8_t (*mem_of(uint32_t m))[4] { return m < NMEM ? g.mem[m] : mem2[m - NMEM]; }
static uint8_t *have_of(uint32_t m) { return m < NMEM ? &g.have[m] : &have2[m - NMEM]; }
static uint8_t more[NT][4], morem[NMACH][4], more2[NT][4], morem2[NMACH][4];
/* a filter after the machine, on every track, moved by its envelope: FREQ, RESO, TYPE, ENV (64: not at all). As it starts it is
 * wide open and costs nothing. Kept last in a project */
enum { FL_LP, FL_LP4, FL_BP, FL_HP, NFL };
static const char *const FL_NAME[NFL] = {"LP", "LP4", "BP", "HP"};
static uint8_t flt[NT][4], fltm[NMACH][4];
static void flt_init(uint8_t *q) { q[0] = 127; q[1] = 0; q[2] = FL_LP; q[3] = 64; }
static void flt_from(uint8_t *q, const uint8_t *h) { if (h[0] < 128u && h[1] < 128u && h[2] < NFL && h[3] < 128u) memcpy(q, h, 4u); else flt_init(q); }
static void more2_init(uint8_t *q) { q[0] = q[2] = q[3] = 0; q[1] = 64; }
static void more2_from(uint8_t *q, const uint8_t *h) { if ((h[0] | h[1] | h[2] | h[3]) < 128u) memcpy(q, h, 4u); else more2_init(q); }
static uint8_t *mo(uint32_t t, uint32_t pg, uint32_t k) { return pg == PG_MORE ? (k ? &more2[t][k - 1u] : &more[t][MO_PUNCH]) : k == 3u ? &more2[t][M2_WIDTH] : &more[t][k == 0 ? MO_TUNE : k == 1u ? MO_CUT : MO_DRIFT]; }
static void more_init(uint8_t *q) { q[0] = 64; q[1] = q[2] = q[3] = 0; }
static void more_from(uint8_t *q, const uint8_t *h) { if (h[0] >= 40u && h[0] <= 88u && h[1] < 128u && h[2] < 128u && h[3] < 128u) memcpy(q, h, 4u); else more_init(q); }
/* the whole song's: HUMAN (time and touch a little loose), FILTER (64 open, down it darkens, up it thins), GLUE, ECHO's
 * time, ROOM's length, CLICK. Kept after the sound's pages in a project. GLOW and START are the FM-1's own (settings) */
enum { GX_HUMAN, GX_FILTER, GX_GLUE, GX_ECHO, GX_ROOM, GX_CLICK, NGX = 8 };
static uint8_t gx[NGX], cfg_glow = 1, cfg_start, cfg_dirty;
#define NECHO 6
static const float E_STEPS[NECHO] = {1.0f, 1.3333333f, 2.0f, 2.6666667f, 3.0f, 4.0f};
static const char *const ECHO_N[NECHO] = {"/16", "8T", "1/8", "4T", "8D", "1/4"}, *const START_N[3] = {"RND", "NEW", "LAST"};
static void gx_init(void) { uint32_t i; for (i = 0; i < NGX; i++) gx[i] = 0; gx[GX_FILTER] = gx[GX_ROOM] = 64; gx[GX_ECHO] = 4; }
static uint8_t unsaved;                      /* changed since the project was saved or loaded */
#define MAGIC 0x56545835u
#define MAGIC8 0x56545834u                   /* a project of eight tracks; and the settings' own, as ever */
#define MACH(t) ((uint32_t)g.mach[t])

static const char *const M_NAME[NMACH] = {"REESE", "ACID", "PSY", "EBM", "PUNK", "RUMBLE", "HYPER", "STAB", "HOOVER", "COLD", "METAL", "ZAP", "KICK", "SNARE", "CLAP", "HAT", "TOM", "PERC"};
static const char *const P_NAME[NMACH][12] = {
    {"TUNEL", "NEURO", "SUELO", "OXIDO", "NIEBLA", "VAPOR", "SIERRA", "MAREA", "TALADRO", "SUSURRO", "COLMENA", "PLANO"},
    {"SOTANO", "NERVIO", "LIJA", "GOTA", "CLASICO", "CHICLE", "RABIA", "SUBTE", "PAJARO", "LENTO", "PULSO", "GRANITO"},
    {"GOA", "BOSQUE", "NOCHE", "SOL", "RAIZ", "HONGO", "MANDALA", "FULLON", "SELVA", "OSCURO", "GOTEO", "RODAR"},
    {"CUERPO", "MARCHA", "CUERO", "FABRICA", "BOTA", "SUDOR", "CADETE", "VIDRIO", "ORDEN", "MOTOR", "HUESO", "BRUMA"},
    {"PASILLO", "PLAZA", "CENIZA", "PUA", "LLUVIA", "GARAJE", "TERCIO", "SORDO", "VIERNES", "ALAMBRE", "SEPIA", "TENSO"},
    {"METRO", "CAVERNA", "TURBINA", "LODO", "ANDEN", "SISMO", "GRIETA", "PRENSA", "FONDO", "VIENTO", "OLA", "CICLON"},
    {"AURORA", "PUNZON", "MURO", "FILO", "ALBA", "CIMA", "LUCES", "ORBITA", "CUCHILLA", "PUERTA", "SEDA", "ESTADIO"},
    {"DUB", "BODEGA", "HUMO", "RAVE", "KINGSTON", "OFICINA", "VAGON", "PORTAL", "SIRENAS", "PAPEL", "CARBON", "ECO"},
    {"ALARMA", "AVISPA", "SOMBRA", "MOTOR", "MENTASM", "TURBO", "LAMENTO", "ENJAMBRE", "CORTE", "ABISMAL", "RONDA", "METEORO"},
    {"INVIERNO", "CATEDRAL", "BERLIN", "CRISTAL", "LITURGIA", "HIELO", "MURMULLO", "CORO", "VENTANA", "SALMO", "ESTATUA", "AURA"},
    {"YUNQUE", "CADENA", "CAMPANA", "CHISPA", "RIEL", "GAMELAN", "SOLDAR", "VITRAL", "TUBERIA", "RELOJ", "CROMO", "ESCOMBRO"},
    {"LASER", "GRITO", "INSECTO", "SIRENA", "COMETA", "VIRUS", "PLASMA", "ANTENA", "TEREMIN", "LATIDO", "PORTAZO", "HILO"},
    {"GOLPE", "TUNEL", "PLOMO", "SECO", "CORAZON", "HANGAR", "CHAPA", "GABBER", "PIEDRA", "MADERA", "LARGO", "PIXEL"},
    {"CAJA", "LATIGO", "PAPEL", "BOMBA", "BUNKER", "AMEN", "VARA", "GOLPE80", "LATA", "SOPLO", "DISPARO", "CUERO"},
    {"PALMA", "SALA", "CORTO", "RUIDO", "GRUPO", "SECO80", "TEMPLO", "CHASQUI", "LATEX", "BARRIO", "OSCURO", "CRISTAL"},
    {"CERRADO", "ABIERTO", "AGUJA", "CHAPA", "ARENA", "PLATILLO", "MOTOR", "INSECTO", "LLUVIA", "MONEDA", "DIGITAL", "SUAVE"},
    {"HONDO", "CONGA", "TRIBAL", "BIDON", "TIMBAL", "ABISMO", "GOMA", "CUEVA", "ACERO", "LASER", "BONGO", "SISMO"},
    {"CLAVE", "CENCERRO", "ARO", "BLOQUE", "TUBO", "CADENA", "GOTA", "BOTELLA", "YUNQUE", "RELOJ", "CHISPA", "HUESO"}};
static const char *const K_NAME[NPG][4] = {
    {"TONE", "SHAPE", "MOVE", "DIRT"}, {"RESO", "SUB", "GLIDE", "NOISE"},
    {"ATTACK", "DECAY", "SUSTAIN", "RELEASE"}, {"RATE", "DEPTH", "WAVE", "TARGET"},
    {"ECHO", "DELAY", "REVERB", "PUMP"}, {"MODE", "RATE", "LENGTH", "GATE"}, {"NOTE", "VEL", "LENGTH", "GATE"}, {"SLIDE", "CHANCE", "ROLL", "ROTATE"},
    {"TONE", "MOVE", "VARY", "LEVEL"}, {"TEMPO", "SWING", "HUMAN", "PITCH"},
    {"ROOT", "SCALE", "CHORD", "SNAP"}, {"TRACK", "LEVEL", "PAN", "ACTIVE"}, {"OCTAVE", "HOLD", "SWING", "ACCENT"}, {"PUNCH", "DRIVE", "DECAY", "CRUSH"}, {"TUNE", "LOWCUT", "DRIFT", "WIDTH"}, {"FILTER", "GLUE", "DELAY", "REVERB"}, {"CLICK", "CHANNEL", "GLOW", "START"}, {"FREQ", "RESO", "TYPE", "ENV"}, {"SLOT", "CURSOR", "LETTER", "NAME"}};
/* the highest value of each knob (small ones are lists: a detent each) */
#define NAMODE 24
#define NARATE 7
enum { LT_TONE, LT_SHAPE, LT_PITCH, LT_LEVEL, LT_MOVE, LT_DIRT, LT_RESO, LT_SUB, LT_NOISE, LT_PUNCH, LT_DRIVE, LT_DECAY, LT_CRUSH, LT_CUT, LT_WIDTH, LT_PAN, LT_ECHO, LT_SPACE, LT_FREQ, NLT };
#define KP(pg, k) ((pg) == PG_FX && (k) < 2u ? 1u - (k) : (k))      /* knob to parameter: on FX the first two are kept the other way round */
static const uint8_t PMAX[NPP][4] = {{127, 127, 127, 127}, {127, 127, 127, 127}, {127, 127, 127, 127}, {7, 127, 3, NLT - 1}, {127, 127, 127, 127}, {NAMODE - 1, NARATE - 1, 3, 127}};
static const char *const L_RATE[8] = {"4B", "2B", "1B", "1/2", "1/4", "1/8", "/16", "/32"}, *const L_WAVE[4] = {"SIN", "SAW", "SQR", "RND"},
    *const L_DEST[NLT] = {"TON", "SHA", "PIT", "LEV", "MOV", "DRT", "RES", "SUB", "NOI", "PUN", "DRV", "DEC", "CRU", "LOW", "WID", "PAN", "DLY", "REV", "FRQ"},
    *const L_FULL[NLT] = {"TONE", "SHAPE", "PITCH", "LEVEL", "MOVE", "DIRT", "RESO", "SUB", "NOISE", "PUNCH", "DRIVE", "DECAY", "CRUSH", "LOWCUT", "WIDTH", "PAN", "DELAY", "REVERB", "FREQ"}, *const A_MODE[NAMODE] = {"OFF", "UP", "DWN", "U-D", "RND", "D-U", "CON", "DIV", "PED", "PIN", "2X", "SKP", "PLY", "WLK", "CHD", "LOK", "GOA", "TRN", "ACD", "GLP", "DRK", "EBM", "DNB", "HYP"},
    *const A_NAME[NAMODE] = {"OFF", "UP", "DOWN", "UP DOWN", "RANDOM", "DOWN UP", "CONVERGE", "DIVERGE", "PEDAL LOW", "PEDAL HIGH", "TWICE", "SKIP", "AS PLAYED", "WALK", "CHORDS", "LOCKED RND", "GOA", "TRANCE", "ACID", "GALLOP", "DARK", "EBM", "DRUM N BASS", "HYPER"},
    *const A_RATE[NARATE] = {"1/4", "1/8", "/16", "/32", "8T", "16T", "8D"};
static const float LFO_BEATS[8] = {16.0f, 8.0f, 4.0f, 2.0f, 1.0f, 0.5f, 0.25f, 0.125f};
/* sound, envelope, effects, edit, LFO (the arpeggiator is left as it is) */
#define NPRE 12
static const uint8_t PRESET[NMACH][NPRE][5][4] = {
    {{{68, 54, 40, 70}, {2, 70, 110, 24}, {0, 40, 14, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{72, 84, 92, 96}, {0, 60, 120, 18}, {0, 40, 10, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{30, 26, 10, 30}, {4, 80, 120, 34}, {0, 30, 8, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{82, 104, 46, 122}, {0, 50, 100, 14}, {18, 50, 22, 40}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{60, 70, 60, 40}, {10, 80, 120, 60}, {20, 50, 60, 0}, {0, 30, 60, 10}, {4, 0, 0, 0}},
     {{90, 40, 70, 24}, {0, 70, 90, 40}, {40, 66, 50, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{104, 120, 20, 90}, {0, 60, 110, 16}, {10, 40, 16, 0}, {30, 0, 42, 0}, {4, 0, 0, 0}},
     {{48, 60, 110, 60}, {6, 90, 120, 40}, {0, 40, 30, 60}, {0, 20, 42, 0}, {2, 60, 0, 0}},
     {{70, 76, 30, 116}, {0, 54, 100, 12}, {0, 40, 10, 0}, {40, 0, 20, 0}, {6, 70, 2, 0}},
     {{40, 34, 50, 10}, {20, 90, 110, 70}, {30, 60, 80, 0}, {0, 40, 80, 20}, {4, 0, 0, 0}},
     {{88, 127, 80, 60}, {0, 70, 120, 20}, {14, 40, 26, 0}, {0, 0, 42, 0}, {5, 44, 1, 0}},
     {{58, 0, 0, 40}, {0, 80, 120, 14}, {0, 30, 0, 0}, {0, 60, 30, 0}, {4, 0, 0, 0}}},
    {{{50, 92, 76, 56}, {0, 46, 0, 12}, {30, 52, 18, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{58, 108, 88, 74}, {0, 34, 0, 10}, {40, 64, 22, 40}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{36, 74, 60, 124}, {0, 52, 30, 14}, {18, 44, 10, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{50, 118, 56, 22}, {0, 24, 0, 20}, {62, 82, 40, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{46, 80, 84, 40}, {0, 40, 0, 10}, {20, 50, 10, 0}, {0, 0, 50, 0}, {4, 0, 0, 0}},
     {{40, 104, 100, 20}, {0, 56, 0, 20}, {50, 70, 30, 0}, {0, 0, 90, 0}, {4, 0, 0, 0}},
     {{54, 100, 90, 127}, {0, 38, 20, 8}, {10, 40, 8, 0}, {10, 0, 42, 0}, {4, 0, 0, 0}},
     {{24, 90, 70, 60}, {0, 50, 20, 14}, {0, 40, 20, 0}, {0, 50, 42, 0}, {4, 0, 0, 0}},
     {{80, 124, 110, 10}, {0, 30, 0, 16}, {70, 86, 50, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{34, 96, 40, 50}, {0, 90, 40, 40}, {40, 66, 40, 0}, {0, 0, 80, 0}, {2, 70, 0, 0}},
     {{60, 70, 60, 80}, {0, 44, 60, 10}, {0, 40, 10, 0}, {0, 20, 30, 0}, {6, 80, 2, 3}},
     {{30, 60, 80, 110}, {0, 36, 10, 8}, {20, 50, 16, 0}, {0, 30, 20, 16}, {4, 0, 0, 0}}},
    {{{34, 44, 84, 40}, {0, 40, 0, 8}, {0, 30, 6, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{26, 70, 96, 64}, {0, 34, 0, 6}, {6, 40, 10, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{20, 30, 70, 86}, {0, 46, 20, 10}, {0, 30, 8, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{44, 96, 90, 24}, {0, 36, 0, 12}, {20, 56, 16, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{30, 40, 76, 30}, {0, 38, 0, 8}, {0, 30, 4, 0}, {0, 30, 20, 0}, {4, 0, 0, 0}},
     {{40, 90, 100, 50}, {0, 32, 0, 8}, {10, 50, 14, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{50, 60, 60, 20}, {0, 50, 20, 14}, {40, 66, 30, 0}, {0, 0, 42, 0}, {4, 50, 0, 0}},
     {{38, 30, 90, 74}, {0, 36, 0, 6}, {0, 30, 4, 0}, {0, 20, 10, 0}, {4, 0, 0, 0}},
     {{24, 110, 80, 60}, {0, 42, 0, 10}, {20, 60, 24, 0}, {10, 0, 30, 14}, {4, 0, 0, 0}},
     {{14, 50, 60, 100}, {0, 44, 30, 8}, {0, 30, 10, 0}, {0, 50, 20, 0}, {4, 0, 0, 0}},
     {{64, 120, 110, 6}, {0, 24, 0, 14}, {66, 80, 44, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{46, 20, 50, 40}, {0, 46, 10, 10}, {0, 40, 6, 40}, {0, 0, 10, 0}, {4, 0, 0, 0}}},
    {{{72, 60, 62, 40}, {0, 42, 14, 12}, {0, 30, 10, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{64, 96, 80, 80}, {0, 34, 0, 10}, {10, 36, 12, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{80, 24, 50, 30}, {0, 48, 30, 16}, {0, 30, 16, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{70, 110, 70, 124}, {0, 44, 30, 12}, {24, 50, 26, 30}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{60, 40, 70, 60}, {0, 38, 0, 10}, {0, 30, 8, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{84, 70, 60, 90}, {0, 44, 30, 12}, {14, 44, 18, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{72, 20, 90, 20}, {0, 34, 0, 14}, {20, 50, 20, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{110, 100, 70, 10}, {0, 40, 0, 20}, {44, 66, 40, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{66, 60, 40, 127}, {0, 50, 40, 8}, {0, 30, 6, 0}, {24, 0, 20, 0}, {4, 0, 0, 0}},
     {{58, 84, 50, 70}, {0, 60, 80, 10}, {0, 30, 10, 0}, {0, 30, 20, 0}, {6, 60, 1, 3}},
     {{90, 30, 100, 40}, {0, 26, 0, 8}, {30, 56, 14, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{50, 50, 30, 30}, {10, 70, 70, 50}, {30, 60, 70, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}}},
    {{{76, 60, 50, 20}, {0, 90, 90, 30}, {12, 40, 34, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{92, 90, 80, 34}, {0, 80, 80, 26}, {24, 50, 44, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{58, 36, 30, 56}, {0, 96, 100, 34}, {8, 40, 30, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{108, 112, 20, 80}, {0, 70, 60, 20}, {18, 46, 24, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{84, 70, 70, 16}, {0, 100, 110, 50}, {30, 56, 60, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{70, 100, 10, 110}, {0, 80, 100, 20}, {6, 30, 20, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{100, 80, 100, 6}, {0, 90, 90, 40}, {40, 60, 50, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{40, 20, 20, 30}, {0, 60, 40, 16}, {0, 30, 14, 0}, {0, 40, 42, 0}, {4, 0, 0, 0}},
     {{90, 60, 127, 10}, {0, 100, 120, 44}, {30, 60, 66, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{120, 127, 40, 40}, {0, 50, 10, 20}, {34, 56, 36, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{60, 44, 60, 70}, {0, 90, 110, 30}, {20, 50, 44, 0}, {0, 20, 60, 6}, {4, 0, 0, 0}},
     {{80, 90, 30, 60}, {0, 40, 0, 12}, {0, 40, 16, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}}},
    {{{48, 60, 60, 54}, {0, 80, 110, 40}, {0, 30, 20, 110}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{40, 90, 40, 40}, {8, 90, 120, 60}, {0, 30, 60, 120}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{66, 80, 100, 90}, {0, 80, 110, 30}, {0, 30, 24, 90}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{28, 40, 30, 30}, {4, 90, 120, 50}, {0, 30, 14, 100}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{44, 70, 70, 50}, {0, 90, 120, 40}, {0, 30, 40, 115}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{34, 110, 60, 80}, {0, 90, 120, 50}, {0, 40, 50, 120}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{60, 127, 90, 70}, {0, 80, 110, 30}, {10, 40, 40, 100}, {20, 0, 42, 0}, {4, 0, 0, 0}},
     {{54, 50, 40, 120}, {0, 70, 110, 20}, {0, 30, 14, 105}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{26, 20, 20, 20}, {10, 100, 120, 70}, {0, 30, 30, 90}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{78, 120, 110, 20}, {20, 90, 110, 70}, {20, 50, 90, 80}, {0, 0, 60, 30}, {4, 0, 0, 0}},
     {{50, 80, 60, 40}, {0, 80, 120, 40}, {0, 30, 40, 60}, {0, 0, 42, 0}, {2, 70, 0, 0}},
     {{70, 90, 127, 100}, {0, 80, 120, 24}, {0, 40, 24, 110}, {0, 0, 42, 0}, {5, 60, 0, 1}}},
    {{{84, 62, 40, 14}, {4, 66, 70, 58}, {48, 66, 60, 84}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{58, 48, 96, 24}, {0, 40, 0, 34}, {64, 76, 52, 40}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{100, 92, 20, 60}, {6, 80, 120, 40}, {22, 50, 44, 100}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{66, 24, 78, 80}, {0, 44, 30, 26}, {46, 66, 34, 60}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{74, 70, 50, 6}, {20, 80, 100, 80}, {40, 66, 80, 60}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{108, 80, 30, 30}, {2, 70, 110, 50}, {40, 60, 60, 100}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{60, 60, 110, 10}, {0, 34, 0, 40}, {76, 80, 64, 40}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{70, 54, 60, 20}, {0, 60, 60, 60}, {60, 74, 70, 60}, {0, 0, 42, 0}, {3, 50, 0, 0}},
     {{116, 30, 40, 100}, {0, 60, 90, 24}, {20, 50, 36, 80}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{90, 76, 20, 20}, {0, 70, 120, 30}, {40, 66, 50, 60}, {0, 0, 42, 0}, {6, 110, 2, 3}},
     {{50, 40, 20, 0}, {50, 90, 110, 100}, {30, 60, 110, 40}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{120, 110, 10, 40}, {0, 70, 120, 50}, {30, 56, 80, 110}, {0, 0, 42, 0}, {4, 0, 0, 0}}},
    {{{38, 40, 60, 24}, {0, 46, 0, 40}, {80, 88, 60, 30}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{46, 80, 70, 60}, {0, 42, 0, 24}, {60, 74, 44, 40}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{42, 110, 40, 16}, {4, 60, 20, 60}, {90, 96, 80, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{90, 20, 50, 70}, {0, 56, 30, 24}, {40, 60, 34, 50}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{34, 40, 70, 20}, {0, 50, 0, 50}, {100, 100, 90, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{58, 10, 60, 40}, {0, 38, 0, 20}, {50, 66, 40, 40}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{48, 70, 90, 90}, {0, 44, 0, 24}, {60, 70, 40, 60}, {10, 0, 42, 0}, {4, 0, 0, 0}},
     {{30, 100, 50, 10}, {6, 70, 40, 70}, {80, 90, 100, 0}, {0, 0, 42, 0}, {3, 60, 0, 0}},
     {{100, 40, 20, 60}, {0, 60, 60, 30}, {30, 56, 50, 50}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{70, 110, 100, 0}, {0, 24, 0, 16}, {70, 80, 30, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{26, 50, 80, 110}, {0, 46, 0, 30}, {70, 84, 60, 20}, {20, 0, 42, 10}, {4, 0, 0, 0}},
     {{44, 20, 60, 14}, {0, 34, 0, 30}, {120, 110, 60, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}}},
    {{{86, 64, 60, 40}, {4, 70, 110, 40}, {30, 56, 40, 40}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{98, 96, 90, 76}, {0, 60, 100, 24}, {24, 50, 30, 30}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{56, 50, 40, 30}, {10, 80, 120, 56}, {40, 64, 60, 40}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{74, 110, 20, 110}, {0, 70, 110, 20}, {16, 44, 24, 60}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{90, 90, 100, 50}, {0, 70, 110, 40}, {24, 50, 40, 40}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{104, 60, 120, 90}, {0, 60, 100, 20}, {20, 44, 30, 60}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{60, 70, 90, 20}, {14, 90, 120, 80}, {50, 70, 80, 40}, {0, 0, 80, 0}, {4, 0, 0, 0}},
     {{80, 127, 60, 60}, {0, 70, 120, 30}, {20, 50, 40, 40}, {0, 0, 42, 0}, {5, 40, 1, 1}},
     {{96, 50, 40, 80}, {0, 34, 0, 16}, {40, 60, 24, 40}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{44, 80, 30, 60}, {10, 90, 120, 50}, {20, 50, 60, 60}, {0, 60, 60, 0}, {4, 0, 0, 0}},
     {{76, 60, 10, 30}, {0, 70, 110, 40}, {50, 70, 50, 60}, {0, 0, 42, 0}, {4, 60, 0, 0}},
     {{110, 100, 127, 30}, {0, 80, 90, 60}, {60, 76, 80, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}}},
    {{{74, 60, 70, 4}, {44, 80, 100, 80}, {24, 56, 70, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{62, 90, 90, 10}, {70, 90, 110, 100}, {30, 64, 110, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{90, 40, 60, 30}, {16, 70, 90, 56}, {40, 70, 50, 40}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{110, 110, 50, 0}, {4, 60, 40, 70}, {56, 76, 70, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{60, 20, 60, 6}, {60, 90, 120, 110}, {20, 60, 124, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{100, 70, 80, 0}, {10, 60, 60, 70}, {60, 76, 90, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{40, 100, 100, 20}, {30, 80, 100, 80}, {40, 66, 80, 0}, {0, 0, 42, 20}, {4, 0, 0, 0}},
     {{80, 6, 50, 0}, {30, 80, 110, 70}, {20, 50, 80, 40}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{90, 90, 40, 40}, {0, 50, 20, 40}, {64, 78, 60, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{70, 40, 110, 10}, {50, 90, 120, 100}, {30, 60, 110, 0}, {0, 0, 42, 0}, {2, 60, 0, 1}},
     {{54, 60, 20, 60}, {4, 80, 110, 40}, {10, 40, 50, 60}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{110, 126, 90, 0}, {40, 80, 90, 100}, {50, 76, 120, 0}, {0, 0, 42, 0}, {3, 40, 0, 0}}},
    {{{96, 60, 70, 20}, {0, 48, 0, 40}, {40, 60, 50, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{84, 100, 90, 70}, {0, 36, 0, 24}, {54, 70, 40, 30}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{110, 24, 50, 0}, {0, 70, 0, 80}, {50, 74, 84, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{120, 120, 110, 50}, {0, 24, 0, 16}, {70, 84, 40, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{88, 80, 80, 40}, {0, 40, 0, 24}, {40, 60, 40, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{110, 44, 60, 0}, {0, 60, 0, 70}, {50, 70, 70, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{100, 110, 127, 100}, {0, 34, 0, 20}, {30, 50, 30, 0}, {30, 0, 42, 10}, {4, 0, 0, 0}},
     {{120, 10, 40, 0}, {0, 80, 20, 100}, {60, 80, 110, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{66, 70, 90, 50}, {0, 50, 10, 30}, {30, 56, 60, 0}, {0, 30, 42, 0}, {4, 0, 0, 0}},
     {{104, 90, 40, 6}, {0, 20, 0, 12}, {70, 86, 40, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{92, 30, 100, 30}, {2, 70, 70, 50}, {40, 66, 60, 40}, {0, 0, 42, 0}, {4, 50, 0, 1}},
     {{70, 127, 110, 127}, {0, 44, 0, 20}, {20, 50, 50, 0}, {40, 0, 42, 30}, {4, 0, 0, 0}}},
    {{{92, 60, 90, 40}, {0, 50, 20, 20}, {56, 72, 34, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{104, 96, 70, 76}, {2, 70, 90, 34}, {48, 66, 44, 40}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{80, 40, 110, 30}, {0, 34, 0, 14}, {70, 84, 30, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{74, 80, 40, 20}, {8, 80, 110, 60}, {50, 70, 70, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{100, 40, 120, 10}, {0, 60, 20, 50}, {60, 78, 60, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{84, 110, 60, 60}, {0, 30, 0, 10}, {50, 80, 30, 0}, {0, 0, 42, 0}, {6, 60, 3, 0}},
     {{90, 80, 30, 40}, {0, 70, 100, 40}, {40, 66, 50, 40}, {0, 0, 42, 0}, {5, 50, 0, 1}},
     {{110, 20, 80, 0}, {0, 40, 0, 30}, {80, 90, 50, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{70, 14, 10, 0}, {20, 70, 120, 60}, {40, 66, 80, 0}, {0, 0, 100, 0}, {5, 16, 0, 2}},
     {{60, 70, 60, 90}, {0, 36, 0, 10}, {20, 50, 20, 0}, {0, 40, 30, 0}, {4, 0, 0, 0}},
     {{96, 126, 127, 90}, {0, 50, 10, 24}, {40, 70, 60, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{120, 50, 40, 20}, {0, 60, 80, 50}, {50, 74, 60, 0}, {20, 0, 70, 0}, {7, 30, 0, 0}}},
    {{{58, 40, 60, 40}, {0, 62, 20, 0}, {0, 30, 0, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{40, 20, 80, 60}, {0, 84, 30, 0}, {0, 30, 30, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{30, 70, 50, 104}, {0, 70, 60, 0}, {0, 30, 6, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{84, 90, 40, 24}, {0, 36, 0, 0}, {0, 30, 0, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{46, 20, 40, 10}, {0, 66, 30, 0}, {0, 30, 10, 0}, {0, 40, 42, 0}, {4, 0, 0, 0}},
     {{54, 50, 70, 50}, {0, 80, 40, 0}, {10, 40, 60, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{100, 80, 90, 90}, {0, 46, 0, 0}, {0, 30, 10, 0}, {20, 0, 42, 0}, {4, 0, 0, 0}},
     {{60, 60, 70, 127}, {0, 72, 80, 0}, {0, 30, 8, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{24, 30, 60, 60}, {0, 74, 30, 0}, {0, 30, 4, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{90, 110, 20, 0}, {0, 34, 0, 0}, {10, 40, 24, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{34, 24, 50, 40}, {0, 104, 40, 0}, {0, 30, 10, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{70, 60, 80, 30}, {0, 50, 10, 0}, {0, 30, 0, 0}, {90, 0, 42, 0}, {4, 0, 0, 0}}},
    {{{60, 64, 50, 30}, {0, 56, 10, 0}, {0, 40, 16, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{100, 90, 80, 50}, {0, 40, 0, 0}, {20, 50, 30, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{80, 118, 20, 10}, {0, 44, 0, 0}, {0, 40, 40, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{30, 40, 60, 90}, {0, 74, 30, 0}, {0, 40, 54, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{50, 80, 50, 40}, {0, 66, 10, 0}, {10, 40, 90, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{84, 70, 70, 40}, {0, 46, 0, 0}, {0, 40, 20, 0}, {24, 0, 42, 0}, {4, 0, 0, 0}},
     {{120, 40, 90, 0}, {0, 30, 0, 0}, {10, 40, 20, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{40, 90, 30, 10}, {0, 80, 20, 0}, {0, 40, 40, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{90, 50, 110, 80}, {0, 44, 0, 0}, {20, 50, 30, 0}, {50, 0, 42, 0}, {4, 0, 0, 0}},
     {{100, 127, 10, 0}, {0, 60, 0, 0}, {0, 40, 60, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{60, 90, 127, 100}, {0, 60, 10, 0}, {40, 60, 50, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{24, 20, 40, 30}, {0, 50, 20, 0}, {0, 40, 20, 0}, {0, 60, 42, 0}, {4, 0, 0, 0}}},
    {{{56, 60, 50, 20}, {0, 52, 0, 0}, {0, 40, 24, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{44, 80, 80, 10}, {0, 70, 0, 0}, {16, 50, 80, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{84, 24, 20, 40}, {0, 28, 0, 0}, {0, 40, 8, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{100, 110, 60, 100}, {0, 60, 0, 0}, {30, 60, 40, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{60, 90, 70, 10}, {0, 60, 0, 0}, {0, 40, 50, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{70, 50, 20, 0}, {0, 36, 0, 0}, {0, 40, 14, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{50, 70, 100, 0}, {0, 80, 0, 0}, {30, 60, 120, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{116, 10, 10, 20}, {0, 20, 0, 0}, {10, 40, 20, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{36, 40, 30, 60}, {0, 46, 0, 0}, {0, 40, 20, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{80, 120, 50, 50}, {0, 56, 0, 0}, {20, 50, 30, 0}, {40, 0, 42, 0}, {4, 0, 0, 0}},
     {{20, 80, 80, 40}, {0, 70, 0, 0}, {0, 40, 60, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{127, 60, 60, 0}, {0, 50, 0, 0}, {50, 70, 60, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}}},
    {{{74, 60, 30, 0}, {0, 26, 0, 0}, {0, 40, 4, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{66, 50, 60, 10}, {0, 72, 10, 0}, {0, 40, 14, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{116, 110, 10, 0}, {0, 16, 0, 0}, {14, 50, 10, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{40, 10, 50, 60}, {0, 46, 0, 0}, {0, 40, 20, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{60, 120, 20, 0}, {0, 30, 0, 0}, {0, 40, 8, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{80, 30, 90, 0}, {0, 90, 20, 0}, {0, 40, 40, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{50, 20, 40, 90}, {0, 40, 0, 0}, {0, 40, 10, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{120, 60, 60, 20}, {0, 22, 0, 0}, {40, 66, 10, 0}, {0, 0, 42, 0}, {6, 60, 3, 0}},
     {{100, 127, 80, 0}, {0, 50, 0, 0}, {10, 40, 50, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{90, 0, 30, 0}, {0, 44, 0, 0}, {20, 50, 24, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{70, 50, 30, 30}, {0, 34, 0, 0}, {0, 40, 6, 0}, {100, 0, 42, 0}, {4, 0, 0, 0}},
     {{40, 90, 40, 0}, {10, 44, 0, 0}, {0, 40, 30, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}}},
    {{{44, 20, 50, 20}, {0, 60, 0, 0}, {0, 40, 18, 0}, {0, 40, 42, 0}, {4, 0, 0, 0}},
     {{92, 30, 24, 0}, {0, 34, 0, 0}, {0, 40, 14, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{62, 60, 70, 40}, {0, 56, 0, 0}, {24, 60, 40, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{40, 110, 40, 60}, {0, 70, 0, 0}, {0, 40, 30, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{80, 44, 90, 10}, {0, 72, 0, 0}, {0, 40, 50, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{10, 10, 80, 30}, {0, 100, 10, 0}, {0, 40, 60, 0}, {0, 70, 42, 0}, {4, 0, 0, 0}},
     {{54, 0, 127, 0}, {0, 44, 0, 0}, {20, 50, 10, 0}, {0, 30, 42, 0}, {4, 0, 0, 0}},
     {{36, 50, 40, 20}, {0, 66, 0, 0}, {40, 70, 100, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{70, 127, 20, 80}, {0, 60, 0, 0}, {0, 40, 24, 0}, {30, 0, 42, 0}, {4, 0, 0, 0}},
     {{110, 20, 120, 10}, {0, 50, 0, 0}, {50, 70, 30, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{116, 14, 30, 0}, {0, 24, 0, 0}, {0, 40, 16, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{20, 70, 60, 120}, {0, 84, 20, 0}, {0, 40, 20, 0}, {0, 60, 42, 0}, {4, 0, 0, 0}}},
    {{{104, 0, 0, 0}, {0, 20, 0, 0}, {0, 40, 14, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{40, 100, 20, 30}, {0, 50, 0, 0}, {0, 40, 10, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{70, 40, 50, 40}, {0, 12, 0, 0}, {0, 40, 20, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{60, 0, 10, 20}, {0, 16, 0, 0}, {10, 50, 24, 0}, {0, 30, 42, 0}, {4, 0, 0, 0}},
     {{20, 20, 40, 0}, {0, 60, 0, 0}, {30, 64, 60, 0}, {0, 50, 42, 0}, {4, 0, 0, 0}},
     {{120, 120, 110, 40}, {0, 40, 0, 0}, {0, 40, 30, 0}, {20, 0, 42, 0}, {4, 0, 0, 0}},
     {{90, 0, 90, 0}, {0, 34, 0, 0}, {60, 80, 60, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{80, 24, 16, 0}, {0, 56, 0, 0}, {16, 60, 70, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{56, 80, 127, 70}, {0, 70, 0, 0}, {0, 40, 50, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{127, 60, 30, 0}, {0, 8, 0, 0}, {24, 50, 10, 0}, {0, 0, 42, 0}, {4, 0, 0, 0}},
     {{110, 50, 127, 100}, {0, 18, 0, 0}, {30, 60, 20, 0}, {50, 0, 42, 0}, {4, 0, 0, 0}},
     {{30, 10, 60, 60}, {0, 14, 0, 0}, {0, 40, 30, 0}, {0, 60, 42, 0}, {4, 0, 0, 0}}}};
/* each sound's own level, so that going through them does not jump (64: as it is) */
static const uint8_t PTRIM[NMACH][NPRE] = {{64, 64, 64, 64, 58, 87, 66, 68, 70, 73, 66, 119}, {64, 64, 64, 64, 77, 85, 54, 52, 154, 44, 60, 55}, {64, 64, 64, 64, 83, 77, 74, 52, 50, 39, 154, 60}, {64, 64, 64, 64, 84, 56, 130, 98, 61, 60, 128, 50}, {64, 64, 64, 64, 77, 64, 80, 126, 71, 72, 60, 85}, {64, 64, 64, 64, 65, 61, 68, 70, 84, 70, 69, 65}, {64, 64, 64, 64, 73, 61, 153, 71, 47, 98, 112, 54}, {64, 64, 64, 64, 77, 89, 49, 78, 51, 154, 41, 132}, {64, 64, 64, 64, 59, 63, 72, 59, 86, 59, 70, 62}, {64, 64, 64, 64, 97, 60, 49, 83, 50, 57, 28, 40}, {64, 64, 64, 64, 69, 58, 55, 42, 72, 154, 40, 65}, {64, 64, 64, 64, 84, 94, 55, 135, 78, 74, 54, 85}, {64, 64, 64, 64, 66, 59, 72, 60, 62, 98, 53, 71}, {64, 64, 64, 64, 47, 68, 92, 51, 52, 61, 36, 54}, {64, 64, 64, 64, 63, 94, 48, 88, 59, 47, 51, 59}, {64, 64, 64, 64, 71, 50, 41, 154, 54, 120, 90, 49}, {55, 71, 51, 47, 48, 54, 52, 62, 43, 49, 74, 60}, {57, 33, 55, 60, 36, 41, 47, 34, 26, 61, 46, 50}};
/* how a machine is played: one note at a time or chords, and whether it lives low */
static const struct { uint8_t mono, bass; } CFG[NMACH] = {{1, 1}, {1, 1}, {1, 1}, {1, 1}, {1, 1}, {1, 1}, {0, 0}, {1, 0}, {1, 0}, {0, 0}, {0, 0}, {1, 0}, {1, 1}, {1, 1}, {1, 1}, {1, 1}, {1, 1}, {1, 1}};
static int drum(uint32_t t) { return MACH(t) >= M_KICK; }
/* what the drums call their knobs where they differ ("": not used) */
static const char *const D_EDIT[4] = {"LOFI", "BODY", "", "NOISE"}, *const D_ENV[4] = {"ATTACK", "DECAY", "HOLD", ""};


/* ------------------------------------------------------------- voices --- */
typedef struct { int32_t note; float f, ft, amp, vel, ph[7]; uint8_t gate, stage; uint32_t age; } voice_t;
typedef struct {                             /* a track: its voices, its filter, and where its sequence is */
    voice_t v[NV];
    float fenv, acc, lfo, lfo2, lrnd, lp[2][4], drift, duck, gate_left, roll_left, roll_int, amp, tone, move;
    int8_t snote[4], roll_n;
    volatile int8_t pos;
    volatile float level, cut, beat;
    float str_lp, vib;                       /* the string, the ensemble */
    uint32_t str_at, str_len, ens_at;
    volatile uint8_t pluck;
    float dt, denv, nenv, s1, s2, hold; uint8_t burst; uint32_t hh[6], rn; float fs[2][4]; volatile float fq; float md, pl, pr, pun, hc[3][2], cn, cv[2]; uint32_t wat;       /* a drum: time since its hit, and its envelopes */
} track_t;
static track_t tk[NT];
static uint32_t v_age, rnd = 0x1234567u;
static float hp[2], master_now;

static volatile uint8_t hush;                /* the song is being written: the render waits, silent */
static volatile uint8_t playing, start_req, stop_req, recording, ext_clock;
static int32_t ext_ticks;
static volatile uint32_t tick;               /* steps since the start */
static float step_left;
static uint32_t beat_samples;
static float ext_step;                       /* a step's length as the clock coming in gives it, samples; 0 not known */
static uint32_t ext_gap;
static struct { int8_t n[10]; volatile uint8_t count; uint8_t m, down, ln; int8_t o[10], walk; int32_t i, last[4]; float left, gate; } arp;

static float rand01(void) { rnd ^= rnd << 13; rnd ^= rnd >> 17; rnd ^= rnd << 5; return (float)(rnd >> 8) / 16777216.0f; }
static int mono(uint32_t t) { return CFG[MACH(t)].mono; }
static int bass(uint32_t t) { return CFG[MACH(t)].bass; }
static step_t *stp(uint32_t m, uint32_t i) { return &sq[g.pat][m][i]; }

static void note_on(uint32_t m, int32_t n, float vel, int slide)
{
    track_t *t = &tk[m];
    voice_t *v = t->v;
    uint32_t i, k = 0;
    float at = (float)n;
    if (more[m][MO_DRIFT]) at += (rand01() - 0.5f) * 1.2f * (float)more[m][MO_DRIFT] / 127.0f;       /* DRIFT: no two notes quite in tune */
    if (mono(m)) {
        int legato = v->gate && slide;
        if (!slide || v->amp <= 0.0f) v->f = at;
        v->note = n; v->ft = at; v->gate = 1; v->vel = vel;
        if (!legato) { v->stage = 0; t->fenv = 1.0f; t->acc = vel; t->pluck = 1; t->pun = 1.0f; }
        return;
    }
    for (i = 1; i < NV; i++)
        if (v[i].gate < v[k].gate || (v[i].gate == v[k].gate && v[i].age < v[k].age)) k = i;
    v[k].note = n; v[k].f = v[k].ft = at; v[k].gate = 1; v[k].stage = 0; v[k].vel = vel; v[k].age = ++v_age;
    t->fenv = 1.0f; t->acc = vel; t->pun = 1.0f;
}
static void note_off(uint32_t m, int32_t n)
{
    uint32_t i;
    for (i = 0; i < NV; i++) if (tk[m].v[i].note == n) tk[m].v[i].gate = 0;
}
static void seq_release(uint32_t m)
{
    uint32_t i;
    for (i = 0; i < 4u; i++) { if (tk[m].snote[i] >= 0) note_off(m, tk[m].snote[i]); tk[m].snote[i] = -1; }
}
static float step_samples(void) { return ext_clock && ext_step > 0.0f ? ext_step : SR * 15.0f / (float)g.bpm; }

/* the scale: degrees from the root; the keys land on it, one key can give a chord of it, the sequence too with SNAP */
#define NSCALE 10
static const uint8_t SC_N[NSCALE] = {0, 7, 7, 7, 7, 7, 7, 5, 6, 7};
static const uint8_t SC[NSCALE][7] = {{0}, {0, 2, 3, 5, 7, 8, 10}, {0, 1, 3, 5, 7, 8, 10}, {0, 2, 3, 5, 7, 9, 10}, {0, 2, 3, 5, 7, 8, 11}, {0, 1, 4, 5, 7, 8, 10}, {0, 1, 3, 5, 6, 8, 10}, {0, 3, 5, 7, 10}, {0, 3, 5, 6, 7, 10}, {0, 2, 4, 5, 7, 9, 11}};
static const char *const SC_NAME[NSCALE] = {"CHROMATIC", "MINOR", "PHRYGIAN", "DORIAN", "HARMONIC", "PHRYG DOM", "LOCRIAN", "PENTA", "BLUES", "MAJOR"},
    *const SC_SHORT[NSCALE] = {"OFF", "MIN", "PHR", "DOR", "HAR", "DOM", "LOC", "PEN", "BLU", "MAJ"}, *const CH_NAME[5] = {"OFF", "OCT", "5TH", "TRI", "7TH"};
static int32_t degree(int32_t n, int32_t *o)      /* the degree at or under n, and its octave's root */
{
    int32_t r = n - (int32_t)g.root + 120, i = SC_N[g.scale] - 1;
    *o = r / 12 * 12 - 120 + g.root; r %= 12;
    while (i > 0 && SC[g.scale][i] > r) i--;
    return i;
}
static int32_t snap(int32_t n) { int32_t o, i; if (!g.scale) return n; i = degree(n, &o); return clamp(o + SC[g.scale][i], 0, 127); }
static uint32_t expand(uint32_t t, int32_t n, int32_t *out)
{
    static const uint8_t D[5][4] = {{0}, {0, 7}, {0, 4}, {0, 2, 4}, {0, 2, 4, 6}}, C[5][4] = {{0}, {0, 12}, {0, 7}, {0, 3, 7}, {0, 3, 7, 10}}, N[5] = {1, 2, 2, 3, 4};
    uint32_t i, c = g.chord; int32_t o, d;
    if (drum(t)) { out[0] = n; return 1; }
    if (mono(t)) c = 0;
    if (!g.scale) { for (i = 0; i < N[c]; i++) out[i] = clamp(n + C[c][i], 0, 127); return N[c]; }
    d = degree(n, &o);
    for (i = 0; i < N[c]; i++) { int32_t q = d + (c == 1u && i ? SC_N[g.scale] : D[c][i]); out[i] = clamp(o + SC[g.scale][q % SC_N[g.scale]] + q / SC_N[g.scale] * 12, 0, 127); }
    return N[c];
}

/* keys and MIDI notes: straight to the voices, or to the arpeggiator when the track has one */
/* The arpeggiator. MODE is either an order to go through the notes held, or a phrase: sixteen steps with their own octaves,
 * accents and rests, which changes at the end of every second and every fourth bar. LENGTH is how many steps go by before it
 * starts again (AUT: as long as the notes make it); HOLD keeps it going with the keys let go. */
enum { AX_LEN, AX_HOLD, AX_SWING, AX_ACC };
#define NLEN 15
static const uint8_t LENS[NLEN] = {0, 3, 4, 5, 6, 7, 8, 12, 16, 24, 32, 48, 64, 96, 128};
static const float A_LEN[NARATE] = {4.0f, 2.0f, 1.0f, 0.5f, 1.3333333f, 0.6666667f, 3.0f};      /* RATE, in steps */
#define __ 255
static const uint8_t PHR[NAMODE - 16][16] = {     /* a note's place among those held, + 16 for each octave up, + 128: accent */
    {128, 16, 1, 0, 144, 1, 2, 0, 129, 16, 0, 18, 130, 1, 16, 2},          /* GOA */
    {128, __, 1, 2, 144, __, 2, 1, 128, __, 1, 2, 145, 18, 17, 2},         /* TRN */
    {128, 0, 16, 0, __, 0, 129, 0, 0, 144, __, 0, 2, 0, 145, __},          /* ACD */
    {128, __, 0, 0, 129, __, 1, 1, 130, __, 2, 2, 129, __, 1, 1},          /* GLP */
    {128, __, __, 1, __, __, 128, __, __, 2, __, __, 129, __, __, 0},      /* DRK */
    {128, 0, __, 0, 144, 0, __, 0, 128, 0, __, 1, 144, __, 0, 0},          /* EBM */
    {128, __, __, 144, __, 1, __, __, 130, __, 0, __, __, 145, __, 16},    /* DNB */
    {128, 1, 2, 16, 129, 2, 16, 17, 130, 16, 17, 18, 144, 2, 1, 0}};       /* HYP */
#undef __
static uint8_t arpx[NT][4];                  /* the four of the second page (kept after the panorama in a project) */
static void arpx_init(uint32_t t) { arpx[t][AX_LEN] = 0; arpx[t][AX_HOLD] = 0; arpx[t][AX_SWING] = 0; arpx[t][AX_ACC] = 64; }
static uint32_t rnd_at(uint32_t i) { i = i * 2654435761u + 12345u; i ^= i >> 15; i *= 2246822519u; return i ^ i >> 13; }
/* step i of the phrase over c notes and oc octaves: the note's place (c to an octave), -1 a rest; acc: an accent */
static int32_t arp_pick(uint32_t mode, uint32_t i, int32_t c, int32_t oc, int32_t *acc)
{
    int32_t N = c * oc, q = (int32_t)(i % (uint32_t)N), k;
    *acc = !(i & 3u);
    if (N == 1 && mode < 16u) return 0;
    switch (mode) {
    case 2: return N - 1 - q;
    case 3: case 5: k = (int32_t)(i % (uint32_t)(2 * N - 2)); if (k >= N) k = 2 * N - 2 - k; return mode == 3u ? k : N - 1 - k;
    case 4: case 13: case 15: return (int32_t)(rnd_at(i * 7u + (uint32_t)c) % (uint32_t)N);
    case 6: return q & 1 ? N - 1 - q / 2 : q / 2;
    case 7: q = N - 1 - q; return q & 1 ? N - 1 - q / 2 : q / 2;
    case 8: return i & 1u ? 1 + (int32_t)((i / 2u) % (uint32_t)(N - 1)) : 0;
    case 9: return i & 1u ? N - 1 : (int32_t)((i / 2u) % (uint32_t)(N - 1));
    case 10: return (int32_t)((i / 2u) % (uint32_t)N);
    case 11: return (int32_t)((i / 2u + (i & 1u) * 2u) % (uint32_t)N);
    default: break;
    }
    if (mode >= 16u) {                       /* a phrase: its last four steps turn at the second bar, and rise at the fourth */
        uint32_t s = i & 15u, bar = i / 16u & 3u, b = PHR[(mode - 16u) % (NAMODE - 16u)][s]; int32_t o, id;
        if (b == 255u) return -1;
        *acc = (int32_t)(b >> 7); o = (int32_t)(b >> 4 & 7u); id = (int32_t)(b & 15u);
        if (s >= 12u && bar == 1u) id++;
        if (s >= 12u && bar == 3u) o++;
        o += id / c; id %= c;
        return id + c * (oc > 1 ? (o * (oc - 1)) % (oc + 1) : o ? 1 : 0);
    }
    return q;
}
static uint32_t arp_wrap(uint32_t m) { uint32_t l = LENS[arpx[m][AX_LEN] % NLEN]; return l ? l : g.p[m][PG_ARP][0] >= 16u ? 16u : 0u; }
static void arp_quiet(void) { uint32_t i; for (i = 0; i < arp.ln; i++) note_off(arp.m, arp.last[i]); arp.ln = 0; arp.gate = 0.0f; }
static void arp_stop(void) { arp.count = 0; arp.down = 0; arp_quiet(); }
static void live1_on(uint32_t m, int32_t n, float vel, int slide)
{
    uint32_t i;
    if (!g.p[m][PG_ARP][0]) { note_on(m, n, vel, slide); return; }
    if (arp.m != m || (arpx[m][AX_HOLD] && !arp.down)) { arp_quiet(); arp.count = 0; arp.down = 0; }       /* (held: a new chord replaces the last) */
    arp.m = (uint8_t)m; arp.down++;
    if (!arp.count) { arp.i = -1; arp.left = playing && !ext_clock ? step_left : 0.0f; }
    for (i = 0; i < arp.count; i++) if (arp.n[i] == n) return;
    if (arp.count >= 10u) return;
    for (i = arp.count; i && arp.n[i - 1u] > n; i--) arp.n[i] = arp.n[i - 1u];
    arp.n[i] = (int8_t)n; arp.o[arp.count] = (int8_t)n; arp.count++;
}
static void live1_off(uint32_t m, int32_t n)
{
    uint32_t i, k;
    if (g.p[m][PG_ARP][0] && arp.m == m) {
        if (arp.down) arp.down--;
        if (arpx[m][AX_HOLD]) return;
        for (i = 0; i < arp.count; i++) if (arp.n[i] == n) {
            for (k = i; k + 1u < arp.count; k++) arp.n[k] = arp.n[k + 1u];
            for (k = 0; k < arp.count && arp.o[k] != n; k++) ;
            for (; k + 1u < arp.count; k++) arp.o[k] = arp.o[k + 1u];
            arp.count--; break;
        }
    }
    note_off(m, n);
}
static void live_on(uint32_t m, int32_t n, float vel, int slide) { int32_t o[4]; uint32_t i, c = expand(m, n, o); for (i = 0; i < c; i++) live1_on(m, o[i], vel, slide); }
static void live_off(uint32_t m, int32_t n) { int32_t o[4]; uint32_t i, c = expand(m, n, o); for (i = 0; i < c; i++) live1_off(m, o[i]); }
static void arp_run(float n)
{
    const uint8_t *p = g.p[arp.m][PG_ARP], *x = arpx[arp.m];
    int32_t c = arp.count, oc = p[2] + 1, k, acc = 0, w; float len, vel, sw;
    if (arp.gate > 0.0f && (arp.gate -= n) <= 0.0f) arp_quiet();
    if (!c || !p[0]) return;
    arp.left -= n;
    if (arp.left > 0.0f) return;
    w = (int32_t)arp_wrap(arp.m); arp.i++;
    if (arp.i >= (w ? w : 1 << 20)) arp.i = 0;
    len = step_samples() * A_LEN[p[1] % NARATE]; sw = (float)x[AX_SWING] / 127.0f * 0.4f; sw = arp.i & 1 ? 1.0f - sw : 1.0f + sw;
    arp.left += len * sw; if (arp.left < 0.0f) arp.left = len;
    k = arp_pick(p[0], (uint32_t)arp.i, c, oc, &acc);
    if (p[0] == 4u) k = (int32_t)(rand01() * (float)(c * oc)) % (c * oc);
    else if (p[0] == 13u) k = arp.walk = (int8_t)clamp(arp.walk + (int32_t)(rand01() * 5.0f) - 2, 0, c * oc - 1);
    arp_quiet();
    if (k < 0) return;
    vel = 0.8f + (float)x[AX_ACC] / 127.0f * (acc ? 0.2f : -0.45f);
    if (p[0] == 14u) {                       /* CHD: all of them; an octave more each time round */
        int32_t up = 12 * (arp.i % oc);
        for (k = 0; k < c && arp.ln < 4u; k++) { arp.last[arp.ln++] = clamp(arp.n[k] + up, 0, 127); note_on(arp.m, arp.last[k], vel, 0); }
    } else {
        arp.last[0] = clamp((p[0] == 12u ? arp.o : arp.n)[k % c] + 12 * (k / c), 0, 127); arp.ln = 1;
        note_on(arp.m, arp.last[0], vel, 0);
    }
    arp.gate = len * (0.1f + 0.88f * (float)p[3] / 127.0f);
}

static void step_fire(uint32_t m, const step_t *s)
{
    uint32_t i;
    if (!s->slide || !mono(m)) seq_release(m);
    for (i = 0; i < 4u; i++) {
        int32_t n = s->note[i];
        if (n < 0) { tk[m].snote[i] = -1; continue; }
                if (g.snap && !drum(m)) n = snap(n);
        note_on(m, n, (float)s->vel / 127.0f * (1.0f - (float)gx[GX_HUMAN] * 0.0036f * rand01()), s->slide);
        tk[m].snote[i] = (int8_t)n;
        if (mono(m)) break;
    }
}
static void step_play(uint32_t m)
{
    track_t *t = &tk[m];
    uint32_t len = g.len[g.pat][m];
    const step_t *s, *nx;
    float ss = step_samples();
    t->pos = (int8_t)(tick % len);
    s = stp(m, (uint32_t)t->pos); nx = stp(m, ((uint32_t)t->pos + 1u) % len);
    if (!s->on || g.mute[m] || (s->chance < 127u && rand01() * 127.0f > (float)s->chance)) return;
    t->tone = s->tone ? s->tone / 127.0f : -1.0f;
    t->move = s->move ? s->move / 127.0f : -1.0f;
    step_fire(m, s);
    t->roll_n = (int8_t)(s->rep - 1);
    t->roll_int = t->roll_left = ss / (float)s->rep;
    t->gate_left = s->rep > 1 ? t->roll_int * 0.6f : s->len > 1 ? ss * ((float)s->len - 0.08f) : ss * (nx->on && nx->slide ? 1.2f : 0.55f);
}
static float clk_a, clk_f, clk_p, late;     /* the metronome's blip; and how late HUMAN has this step */
static void step_advance(void)
{
    uint32_t m;
    tick++;
    if (!(tick & 3u)) { beat_samples = 0; if (gx[GX_CLICK]) { clk_a = 1.0f; clk_f = tick & 15u ? 1000.0f / SR : 1600.0f / SR; clk_p = 0.0f; } }
    for (m = 0; m < NT; m++) step_play(m);
}

static void clock_run(float n)
{
    uint32_t m;
    if (stop_req) { stop_req = 0; playing = 0; if (!arp.down) arp_stop(); for (m = 0; m < NT; m++) { seq_release(m); tk[m].pos = -1; tk[m].roll_n = 0; } }
    if (start_req) { start_req = 0; playing = 1; tick = 0xFFFFFFFFu; step_left = late = 0.0f; ext_ticks = 0; for (m = 0; m < NT; m++) tk[m].lfo2 = 0.0f; }
    for (m = 0; m < NT; m++) {
        track_t *t = &tk[m];
        if (t->gate_left > 0.0f && (t->gate_left -= n) <= 0.0f) seq_release(m);
        if (t->roll_n > 0 && (t->roll_left -= n) <= 0.0f && t->pos >= 0) { t->roll_n--; t->roll_left += t->roll_int; step_fire(m, stp(m, (uint32_t)t->pos)); t->gate_left = t->roll_int * 0.6f; }
    }
    arp_run(n);
    if (!playing || ext_clock) return;
    step_left -= n;
    if (step_left <= 0.0f) {
        float sw = (float)g.swing / 127.0f * 0.33f;
        step_advance();
        step_left += step_samples() * ((tick & 1u) ? 1.0f - sw : 1.0f + sw);
        if (gx[GX_HUMAN] || late != 0.0f) { float q = (float)gx[GX_HUMAN] / 127.0f * 0.16f * (rand01() - 0.5f); step_left += step_samples() * (q - late); late = q; }
    }
}

static void midi_in(void)
{
    uint32_t pkt;
    int port;
    while (plat_midi_in(&pkt, &port)) {
        uint32_t st = (pkt >> 8) & 0xFFu, d1 = (pkt >> 16) & 0x7Fu, d2 = (pkt >> 24) & 0x7Fu, hi = st & 0xF0u, m = g.trk;
        if (st == 0xF8u) { float w = (float)ext_gap * 6.0f; ext_gap = 0; if (w > 2000.0f && w < 14000.0f) ext_step = ext_step > 0.0f ? ext_step + (w - ext_step) * 0.08f : w; if (ext_clock && playing && ext_ticks++ % 6 == 0) step_advance(); continue; }
        if (st == 0xFAu || st == 0xFBu) { ext_clock = 1; start_req = 1; clock_run(0.0f); continue; }
        if (st == 0xFCu) { stop_req = 1; ext_clock = 0; continue; }
        if (st >= 0xF0u) continue;
        if (g.chan) { m = (st & 15u) + 1u - g.chan; if (m >= NT) continue; }
        if (hi == 0x90u && d2) live_on(m, (int32_t)d1, (float)d2 / 127.0f, 0);
        else if (hi == 0x80u || hi == 0x90u) live_off(m, (int32_t)d1);
        else if (hi == 0xB0u && d1 >= 20u && d1 < 32u) { static const uint8_t PG[3] = {PG_SOUND, PG_ENV, PG_FX}; uint32_t q = PG[(d1 - 20u) / 4u], k = (d1 - 20u) & 3u; g.p[m][q][KP(q, k)] = (uint8_t)d2; }
        else if (hi == 0xB0u && (d1 == 118u || d1 == 119u)) more2[m][d1 - 118u] = (uint8_t)d2;
        else if (hi == 0xB0u && d1 >= 114u && d1 < 118u) { uint32_t q = d1 - 114u; more[m][q] = (uint8_t)(q ? d2 : 40u + d2 * 49u / 128u); }
        else if (hi == 0xB0u && d1 >= 102u && d1 < 114u) { static const uint8_t PG[3] = {PG_EDIT, PG_LFO, PG_ARP}; uint32_t q = PG[(d1 - 102u) / 4u], k = (d1 - 102u) & 3u; g.p[m][q][k] = (uint8_t)(d2 * (PMAX[q][k] + 1u) / 128u); }
        else if (hi == 0xB0u && d1 >= 85u && d1 < 89u) flt[m][d1 - 85u] = (uint8_t)(d1 == 87u ? d2 / 32u : d2);
        else if (hi == 0xB0u && d1 == 74u) gx[GX_FILTER] = (uint8_t)d2;
        else if (hi == 0xB0u && d1 == 123u) app_panic();
    }
}

/* ------------------------------------------------------------- effects --- */
#define DL 32768u
static int16_t dly[2][DL] PLAT_POOL;
static uint32_t dw;
static float dlp[2];
static const uint16_t RL[4] = {2777, 3251, 3739, 4211};
static int16_t rv[4][4224] PLAT_POOL;
#define RVS 12000.0f
static int16_t q16(float x) { return (int16_t)(x > 32700.0f ? 32700 : x < -32700.0f ? -32700 : (int32_t)x); }      /* (towards nothing, so that a tail does end) */
static uint32_t rp[4];
static float rlp[4];

#define HOT static inline __attribute__((always_inline))
#define COLDF static __attribute__((noinline))
/* The FM-1 has 8163 clocks for each sample (360 MHz), and no spare ones: so nothing here divides, or takes an exponential,
 * per sample. Envelopes are multiplied along, the sine is a table, the saturation a polynomial, and each oscillator runs
 * its whole block by itself, in a loop small enough to stay in the registers. */
static float sint[1026];
static float envc[3][128];        /* attack, decay, release: each knob's coefficient, worked out once */
HOT float sn(float p)                        /* sine of p turns, p >= 0 */
{
    float x = p * 1024.0f, f; uint32_t i = (uint32_t)x; const float *q = sint + (i & 1023u);
    f = x - (float)i;
    return q[0] + (q[1] - q[0]) * f;
}
HOT float sat(float x)                       /* x (27 + x x) / (27 + 9 x x), fitted: no divide */
{
    float z; x = x < -3.0f ? -3.0f : x > 3.0f ? 3.0f : x; z = x * x;
    return x * (0.98216547f + z * (-0.24020407f + z * (0.043623382f + z * (-0.0042147342f + z * 0.00016055830f))));
}
HOT float noise(uint32_t *r) { *r = *r * 1664525u + 1013904223u; return (float)(int32_t)*r * 4.6566129e-10f; }      /* -1 .. 1 */
HOT float wrap(float p) { return p >= 1.0f ? p - 1.0f : p; }
static float secs(uint8_t p) { float x = (float)p / 127.0f; return 0.002f + 6.0f * x * x * x; }
static float coef(float s) { return 1.0f - fm_expf(-1.0f / (s * SR)); }
static void tables(void)
{
    uint32_t i;
    for (i = 0; i < 1026u; i++) sint[i] = fm_sin_turns((float)i / 1024.0f);
    for (i = 0; i < 128u; i++) { float s = secs((uint8_t)i); envc[0][i] = coef(s); envc[1][i] = coef(s * 0.45f); envc[2][i] = coef(s * 0.4f); }
}

/* a string of its own for each track (PUNK) and a short line for the ensemble (PUNK, HOOVER, COLD) */
#define STR 2048u
#define ENS 1024u
static int16_t strl[NT - 4][STR] PLAT_POOL, ens[NT - 4][ENS] PLAT_POOL;
#define STS 15000.0f
#define ENL 8000.0f
static float kick_t = 1e9f;                  /* samples since the last kick: PUMP follows it, or the beat when there is none */
HOT float tap(const int16_t *l, uint32_t at, float d)
{
    uint32_t i = (uint32_t)d; float f = d - (float)i, a = l[(at - i) & (ENS - 1u)], b = l[(at - i - 1u) & (ENS - 1u)];
    return a + (b - a) * f;
}

/* what a core works in: one each */
typedef struct { float L[CHUNK], R[CHUNK], S[CHUNK], E[CHUNK], A[CHUNK], B[CHUNK], C[CHUNK], bus[CHUNK][2], es[CHUNK], rs[CHUNK]; } work_t;
static work_t wk[2];
static volatile uint8_t lod;                 /* 0 all there is; 1 .. 3: the processor is short, fewer saws and voices */

COLDF void saws(float *o, uint32_t n, float *ph, float inc, float g)       /* a saw, band-limited, added to o. The phase is a whole word: it wraps by itself, and read as signed it is the saw */
{
    uint32_t P = (uint32_t)(*ph * 4294967040.0f), I = (uint32_t)(inc * 4294967040.0f), I2 = 2u * I; float k = g * (1.0f / 2147483648.0f), inv = 1.0f / (float)I;
    float *e = o + n;
    for (; o < e; o++) {
        float y;
        P += I;
        y = (float)(int32_t)(P ^ 0x80000000u) * k;
        if (P + I < I2) {                    /* a sample to either side of the jump: round it */
            if (P < I) { float t = (float)P * inv; y -= g * (t + t - t * t - 1.0f); }
            else { float t = (float)(int32_t)P * inv; y -= g * (t * t + t + t + 1.0f); }
        }
        *o += y;
    }
    *ph = (float)(P >> 8) * (1.0f / 16777216.0f);
}
static void pulses(float *o, uint32_t n, float *ph, float inc, float w, float g)      /* two saws apart: a pulse, without the clicks */
{
    float b = wrap(*ph + w); saws(o, n, ph, inc, g); saws(o, n, &b, inc, -g);
}
COLDF int env_run(voice_t *q, uint32_t n, float *E, float ca, float cd, float cr, float sus)      /* 0: silent */
{
    float a = q->amp, v = 0.35f + 0.65f * q->vel; uint32_t j = 0;
    if (!q->gate) {
        if (a < 0.0003f) { q->amp = 0.0f; return 0; }
        cr = 1.0f - cr;
        for (; j < n; j++) { a *= cr; E[j] = a * v; }
    } else {
        if (!q->stage) for (; j < n; j++) { a += (1.25f - a) * ca; if (a >= 1.0f) { a = 1.0f; q->stage = 1; E[j++] = v; break; } E[j] = a * v; }
        else if (a < 0.0003f && sus < 0.0003f) { q->amp = 0.0f; return 0; }
        for (; j < n; j++) { a += (sus - a) * cd; E[j] = a * v; }
    }
    q->amp = a;
    return 1;
}
COLDF void ladder(float *s, float *x, uint32_t n, float pre, float G, float k, float r)      /* four poles, and the drive before them */
{
    float D = 1.0f / (1.0f + k * G * G * G * G), kr = k * r * D, d0 = kr * G * G * G, d1 = kr * G * G, d2 = kr * G, d3 = kr, s0 = s[0], s1 = s[1], s2 = s[2], s3 = s[3], u, t;
    uint32_t j;
    D *= 1.1f;
    for (j = 0; j < n; j++) {
        u = sat(sat(x[j] * pre) * D - (d0 * s0 + d1 * s1 + d2 * s2 + d3 * s3));
        t = (u - s0) * G; u = t + s0; s0 = u + t;
        t = (u - s1) * G; u = t + s1; s1 = u + t;
        t = (u - s2) * G; u = t + s2; s2 = u + t;
        t = (u - s3) * G; u = t + s3; s3 = u + t;
        x[j] = u;
    }
    s[0] = fm_flush(s0); s[1] = fm_flush(s1); s[2] = fm_flush(s2); s[3] = fm_flush(s3);
}

COLDF void lowcut(float *x, uint32_t n, float *s, float c)        /* two gentle high-passes, one after the other */
{
    float a = s[0], b = s[1]; uint32_t j;
    for (j = 0; j < n; j++) { float y = x[j]; a += (y - a) * c; y -= a; b += (y - b) * c; x[j] = y - b; }
    s[0] = fm_flush(a); s[1] = fm_flush(b);
}
/* a knob's value, 0..127, with the LFO on it when it is the LFO's target */
static float lfo_on(const track_t *t, uint32_t m, uint32_t id, float v) { return g.p[m][PG_LFO][3] == id ? fm_clampf(v + t->md * 64.0f, 0.0f, 127.0f) : v; }
static float cut_c(float v) { float f = 20.0f * fm_exp2f(v * (5.7f / 127.0f)) * (6.2831853f / SR); return f / (1.0f + f); }      /* 20 Hz .. 1 kHz */
static float punch(track_t *t, uint32_t m, uint32_t n)      /* PUNCH: the start of each note forward, what follows a little back */
{
    float p = lfo_on(t, m, LT_PUNCH, (float)more[m][MO_PUNCH]) / 127.0f, y = 1.0f + p * (1.8f * t->pun - 0.3f);
    t->pun *= fm_expf(-(float)n / (0.022f * SR));
    return y;
}

/* DRIVE: a valve pushed off its centre, after everything else (DIRT goes before the filter). The level comes back down by as much as it can */
COLDF void overdrive(float *x, uint32_t n, float d)
{
    float a = 1.0f + 4.0f * d + 22.0f * d * d, b = 0.45f * d, o = sat(b), g = 1.0f / (1.0f + 1.5f * d); uint32_t j;
    for (j = 0; j < n; j++) x[j] = (sat(x[j] * a + b) - o) * g;
}
/* CRUSH on a synth: fewer samples, fewer levels */
COLDF void crusher(float *L, float *R, uint32_t n, track_t *t, float c)
{
    float cs = fm_exp2f(9.0f - c * 6.5f), ci = 1.0f / cs, len = 1.0f + c * c * 24.0f, cn = t->cn, a = t->cv[0], b = t->cv[1]; uint32_t j;
    for (j = 0; j < n; j++) { cn += 1.0f; if (cn >= len) { cn -= len; if (cn >= len) cn = 0.0f; a = fm_floorf(L[j] * cs + 0.5f) * ci; if (R) b = fm_floorf(R[j] * cs + 0.5f) * ci; } L[j] = a; if (R) R[j] = b; }
    t->cn = cn; t->cv[0] = a; t->cv[1] = b;
}
/* WIDTH: a copy five milliseconds late, added on one side and taken from the other; in mono it goes away whole */
#define WID 256u
static int16_t widl[NT][WID] PLAT_POOL;
COLDF void widen(const float *L, const float *R, float *side, uint32_t n, uint32_t m, track_t *t, float k)
{
    int16_t *l = widl[m]; uint32_t at = t->wat, j; k *= 0.45f / 6000.0f;
    for (j = 0; j < n; j++) { at = (at + 1u) & (WID - 1u); side[j] = (float)l[(at - 231u) & (WID - 1u)] * k; l[at] = q16((L[j] + R[j]) * 6000.0f); }
    t->wat = at;
}
static float dec_k(float v) { return fm_exp2f((v - 64.0f) * (1.0f / 21.0f)); }      /* 1/8 .. 8 times */

static float flt_hz(float v) { return 22.0f * fm_exp2f(v * (9.6f / 127.0f)); }
static float flt_kk(uint32_t reso) { return 1.9f - 1.8f * (float)reso / 127.0f; }
static int flt_on(uint32_t m)                /* 0: it would change nothing */
{
    const uint8_t *q = flt[m]; if (g.p[m][PG_LFO][3] == LT_FREQ && g.p[m][PG_LFO][1]) return 1;
    return q[2] == FL_BP || (q[2] == FL_HP ? q[0] || q[3] > 64u : q[0] < 127u || q[3] < 64u || q[1]);
}
COLDF void flt_run(track_t *t, uint32_t m, float *L, float *R, uint32_t n, float env)      /* env: the note's envelope, 0..1 */
{
    const uint8_t *q = flt[m]; uint32_t c, j, ty = q[2];
    float v = fm_clampf(lfo_on(t, m, LT_FREQ, (float)q[0]) + ((float)q[3] - 64.0f) * 2.0f * env, 0.0f, 127.0f), G, kk = flt_kk(q[1]), a1, a2, a3, b1, b2, b3, r = (float)q[1] / 127.0f, gn = 1.0f / (1.0f + 0.8f * r * r), soft = 0.4f * r, bp = 0.5f + 0.5f * kk;
    v = t->fq + (v - t->fq) * 0.6f; t->fq = v;
    G = fm_tanf(3.14159265f * flt_hz(v) / SR); a1 = 1.0f / (1.0f + G * (G + kk)); a2 = G * a1; a3 = G * a2; b1 = 1.0f / (1.0f + G * (G + 1.4f)); b2 = G * b1; b3 = G * b2;
    for (c = 0; c < (R ? 2u : 1u); c++) {
        float *x = c ? R : L, s0 = t->fs[c][0], s1 = t->fs[c][1], s2 = t->fs[c][2], s3 = t->fs[c][3], y;
        for (j = 0; j < n; j++) {
            float i = x[j], w = i - s1, u = a1 * s0 + a2 * w, l = s1 + a2 * s0 + a3 * w; s0 = 2.0f * u - s0; s1 = 2.0f * l - s1;
            y = ty <= FL_LP4 ? l : ty == FL_BP ? u * bp : i - kk * u - l;
            if (ty == FL_LP4) { w = y - s3; u = b1 * s2 + b2 * w; l = s3 + b2 * s2 + b3 * w; s2 = 2.0f * u - s2; s3 = 2.0f * l - s3; y = l; }
            y *= gn; x[j] = y / (1.0f + soft * fm_fabsf(y));
        }
        t->fs[c][0] = fm_flush(s0); t->fs[c][1] = fm_flush(s1); t->fs[c][2] = fm_flush(s2); t->fs[c][3] = fm_flush(s3);
    }
}
/* one track's n frames, added to its core's dry bus and to its two sends */
static float pan_l(float v) { return v <= 64.0f ? 1.0f : (127.0f - v) / 63.0f; }
static float pan_r(float v) { return v >= 64.0f ? 1.0f : v / 64.0f; }
static void pan_to(track_t *t, uint32_t m, uint32_t n, float *pl, float *pr, float *dl, float *dr)      /* the pan slides over a block, so the LFO on it has no steps */
{
    float v = lfo_on(t, m, LT_PAN, (float)pan[m]), l = pan_l(v), r = pan_r(v);
    if (t->pl + t->pr <= 0.0f) { t->pl = l; t->pr = r; }
    *pl = t->pl; *pr = t->pr; *dl = (l - t->pl) / (float)n; *dr = (r - t->pr) / (float)n; t->pl = l; t->pr = r;
}
/* the targets that both a synth and a drum have as a plain 0..1 */
static void lfo_to(uint32_t tgt, float d, float *move, float *dirt, float *reso, float *sub, float *nz, float *echo, float *space)
{
    float *q = tgt == LT_MOVE ? move : tgt == LT_DIRT ? dirt : tgt == LT_RESO ? reso : tgt == LT_SUB ? sub : tgt == LT_NOISE ? nz : tgt == LT_ECHO ? echo : tgt == LT_SPACE ? space : 0;
    if (q) *q = fm_clampf(*q + d * 0.5f, 0.0f, 1.0f);
}
static void track_run(uint32_t m, uint32_t n, work_t *w)
{
    track_t *t = &tk[m];
    voice_t *v = t->v;
    const uint8_t (*p)[4] = (const uint8_t (*)[4])g.p[m];
    const uint32_t mc = MACH(m), one = CFG[mc].mono;
    static const float MG[NMACH] = {0.85f, 1.05f, 1.35f, 0.85f, 1.5f, 0.75f, 1.45f, 1.3f, 0.9f, 3.1f, 2.0f, 1.1f, 0.0f, 0.0f, 0.0f, 0.0f};
    uint32_t i, j, k, any = 0, tgt = p[PG_LFO][3], nv = one ? 1u : NV, wide = mc == M_REESE || mc == M_HYPER || mc == M_METAL, rn = t->rn;
    float *L = w->L, *R = w->R, *S = w->S, *E = w->E, *A = w->A, *B = w->B, *C = w->C;
    float ld = p[PG_LFO][1] / 127.0f, lw, trem = 1.0f, bend = (float)((int32_t)more[m][MO_TUNE] - 64 + g.shift), reso = p[PG_EDIT][0] / 127.0f, subv = p[PG_EDIT][1] / 127.0f, nz = p[PG_EDIT][3] / 127.0f;
    float tone = t->tone >= 0.0f ? t->tone : p[0][0] / 127.0f, shape = p[0][1] / 127.0f, move = t->move >= 0.0f ? t->move : p[0][2] / 127.0f, dirt = p[0][3] / 127.0f;
    float ca = envc[0][p[PG_ENV][0]], cd = envc[1][p[PG_ENV][1]], sus = p[PG_ENV][2] / 127.0f, cr = envc[2][p[PG_ENV][3]];
    float echo = p[PG_FX][0] / 127.0f, space = p[PG_FX][2] / 127.0f, pump = p[PG_FX][3] / 127.0f, lv = g.mute[m] ? 0.0f : g.level[m] / 100.0f * PTRIM[mc][g.preset[m]] / 64.0f;
    float G, r, kq, lfo, inc[NV], det, oct, cut, gd, beat = step_samples() * 4.0f, sum = 0.0f, bs, ftime, ratio = 1.0f, wid = 0.5f, c3 = 1.0f, c5 = 1.0f, c7 = 1.0f, dk = 0.0f, edep = 0.0f, edk = 1.0f, x;
    t->lfo += (float)n / beat;
    if (t->lfo >= 1.0f) t->lfo -= 1.0f;
    t->lfo2 += (float)n / (beat * LFO_BEATS[p[PG_LFO][0] & 7u]);
    if (t->lfo2 >= 1.0f) { t->lfo2 -= fm_floorf(t->lfo2); t->lrnd = noise(&rn); t->rn = rn; }
    for (i = k = 0; i < NV; i++) { if (i >= nv) v[i].gate = 0, v[i].amp = 0.0f; k |= v[i].gate || v[i].amp > 0.0f; }
    if (lv <= 0.0f && t->amp < 0.0005f) { for (i = 0; i < nv; i++) if (!v[i].gate) v[i].amp = 0.0f; k = 0; }       /* muted, and faded out */
    if (!k) { t->level *= 0.95f; t->amp = 0.0f; return; }       /* silent: nothing to compute */
    lfo = sn(t->lfo);
    lw = p[PG_LFO][2] == 0u ? sn(t->lfo2) : p[PG_LFO][2] == 1u ? 1.0f - 2.0f * t->lfo2 : p[PG_LFO][2] == 2u ? (t->lfo2 < 0.5f ? 1.0f : -1.0f) : t->lrnd;
    if (tgt == 1u) shape = fm_clampf(shape + lw * ld * 0.5f, 0.0f, 1.0f); else if (tgt == 2u) bend += lw * ld * 12.0f; else if (tgt == 3u) trem = 1.0f - ld * (0.5f - 0.5f * lw);
    t->md += (lw * ld - t->md) * 0.45f; lfo_to(tgt, t->md, &move, &dirt, &reso, &subv, &nz, &echo, &space);
    gd = lfo_on(t, m, LT_DECAY, (float)more2[m][M2_DECAY]);
    if (gd != 64.0f) {         /* DECAY: the whole note shorter or longer, with its filter; short also lets go of the sustain */
        x = dec_k(gd); cd = fm_minf(0.5f, cd / x); cr = fm_minf(0.5f, cr / x); if (x < 1.0f) sus *= gd / 64.0f; edk = x;
    }
    ftime = secs(p[PG_ENV][1]);
    ftime = mc == M_ACID ? 0.06f + ftime * 0.35f : mc == M_PSY ? 0.022f + ftime * 0.18f : mc == M_EBM ? 0.05f + ftime * 0.25f : mc == M_ZAP ? 0.05f + ftime * 0.4f : mc == M_HOOVER ? 0.07f : 0.1f + ftime * 0.3f;
    t->fenv *= fm_expf(-(float)n / (fm_maxf(0.006f, ftime * edk) * SR));
    oct = 1.2f + 8.3f * tone; kq = 0.5f;
    switch (mc) {                            /* the filter's movement, and what each machine makes of SHAPE */
    case M_REESE: oct += lfo * move * 2.0f + t->fenv * 0.6f; kq = 0.7f + move * 0.9f; break;
    case M_ACID: oct += t->fenv * move * 5.0f * (0.5f + 0.7f * t->acc); kq = 0.4f + 3.55f * shape; break;
    case M_PSY: oct += t->fenv * (1.0f + move * 5.0f); bend += t->fenv * t->fenv * t->fenv * t->fenv * 19.0f; kq = 0.6f + 1.9f * shape; break;
    case M_EBM: oct += 2.2f; kq = 0.2f; ratio = shape < 0.33f ? 1.0f : shape < 0.66f ? 2.0f : 3.0f; dk = 0.17f + shape * 0.2f + t->fenv * (0.2f + move * 0.8f); break;
    case M_PUNK: oct += 1.0f + t->fenv * 0.8f; edep = 0.15f + move * 0.85f; break;
    case M_RUMBLE: oct += lfo * move * 0.8f; kq = 0.8f; break;
    case M_HYPER: oct += t->fenv * move * 5.0f + (v[0].f - 60.0f) / 40.0f; break;
    case M_STAB: oct += 0.7f; { static const float CH[4][3] = {{1.189207f, 1.498307f, 2.0f}, {1.189207f, 1.498307f, 1.781797f}, {1.334840f, 1.498307f, 1.781797f}, {1.189207f, 1.781797f, 2.244924f}}; const float *c = CH[(uint32_t)(shape * 3.99f)];
        oct += t->fenv * move * 4.5f; kq = 2.6f; c3 = c[0]; c5 = c[1]; c7 = c[2]; break; }
    case M_HOOVER: oct += 0.6f; wid = 0.5f + 0.4f * lfo * (0.3f + 0.7f * shape); bend -= t->fenv * (3.0f + move * 16.0f); edep = 0.7f; break;
    case M_COLD: oct += 1.4f + lfo * 0.15f; { static const float V1[4] = {620.0f, 400.0f, 300.0f, 330.0f}, V2[4] = {1080.0f, 760.0f, 2150.0f, 1500.0f}; float q = fm_clampf(shape + lfo * 0.12f * move, 0.0f, 0.999f) * 3.0f; uint32_t a = (uint32_t)q; q -= (float)a; c3 = 2.0f * sn((V1[a] + (V1[a + 1u] - V1[a]) * q) * (0.5f / SR)); c5 = 2.0f * sn((V2[a] + (V2[a + 1u] - V2[a]) * q) * (0.5f / SR)); } edep = 0.25f + 0.75f * move; kq = 0.3f; break;
    case M_METAL: { static const float Q[6] = {1.41f, 2.76f, 3.53f, 5.43f, 7.13f, 9.21f}; ratio = Q[(uint32_t)(shape * 5.99f)]; dk = (0.12f + move * 1.5f) * t->fenv + 0.03f; oct += 0.8f; break; }
    default: ratio = 1.0f + shape * 5.0f; bend += t->fenv * t->fenv * move * 40.0f; oct += 1.5f; kq = 0.3f; break;
    }
    if (!tgt) oct += lw * ld * 4.0f;
    cut = fm_clampf(20.0f * fm_exp2f(oct), 25.0f, 15000.0f);
    t->cut = oct;
    G = fm_tanf(3.14159265f * cut / SR); r = 1.0f / (1.0f + G); G *= r;
    kq = fm_minf(3.95f, kq + reso * 3.4f);
    x = p[PG_EDIT][2] / 127.0f; gd = 1.0f - fm_expf(-(float)n / ((0.004f + 0.4f * x * x) * SR));
    for (i = 0; i < nv; i++) if (v[i].gate || v[i].amp > 0.0f) { v[i].f += (v[i].ft - v[i].f) * gd; inc[i] = fm_minf(0.45f, (440.0f / SR) * fm_exp2f((v[i].f + bend - 69.0f) * (1.0f / 12.0f))); }
    det = mc == M_HYPER ? 0.0015f + shape * shape * 0.03f : mc == M_HOOVER ? 0.004f + shape * 0.012f : 0.0008f + shape * shape * 0.022f;
    if (mc == M_PUNK) {                      /* the pick: a burst as long as the string, softer as SHAPE closes */
        t->str_len = (uint32_t)clamp((int32_t)(1.0f / inc[0] - 0.5f), 16, (int32_t)STR - 2);
        if (t->pluck) { float y = 0.0f, a = 0.12f + 0.85f * shape, lo = (0.5f + 0.6f * t->acc) / (0.35f + 0.65f * a); uint32_t pk = t->str_len / 5u + 1u; for (i = 0; i <= t->str_len; i++) { y += (noise(&rn) - y) * a; strl[SB(m)][(t->str_at - i) & (STR - 1u)] = q16(y * lo * (i < pk ? 1.3f : 0.75f) * STS); } }
    }
    t->pluck = 0;
    bs = kick_t < 4.0f * beat ? kick_t / beat : playing ? (float)beat_samples / beat : 1.0f;            /* the pump: down on the beat, back by the third step */
    bs = bs >= 0.75f ? 1.0f : bs / 0.75f; bs = 1.0f - pump * (1.0f - bs) * (1.0f - bs) * 0.96f; bs *= punch(t, m, n);

    for (j = 0; j < n; j++) L[j] = R[j] = S[j] = 0.0f;
    for (i = 0; i < nv; i++) {               /* the oscillators: a voice at a time, a whole block of each */
        voice_t *q = &v[i]; float f = inc[i], a, b, c, y;
        if (!(q->gate || q->amp > 0.0f) || !env_run(q, n, E, ca, cd, cr, sus)) continue;
        any = 1;
        if (mc == M_HYPER) { if (subv > 0.0f) { a = q->ph[0]; y = subv * 0.22f; for (j = 0; j < n; j++) { a = wrap(a + f); S[j] += sn(a) * E[j] * y; } } }
        else if (subv > 0.0f || mc == M_REESE) {
            a = q->ph[6]; b = f * (CFG[mc].bass && q->f <= 40.0f ? 1.0f : 0.5f); y = mc == M_REESE ? 0.30f + 0.5f * subv : subv * (one ? 0.5f : 0.22f);
            for (j = 0; j < n; j++) { a = wrap(a + b); S[j] += sn(a) * E[j] * y; }
            q->ph[6] = a;
        }
        if (nz > 0.0f) for (j = 0; j < n; j++) { y = noise(&rn) * E[j] * nz * 0.4f; L[j] += y; R[j] += y; }
        for (j = 0; j < n; j++) A[j] = 0.0f;
        switch (mc) {
        case M_REESE:
            for (j = 0; j < n; j++) B[j] = C[j] = 0.0f;
            saws(A, n, &q->ph[0], f * (1.0f + det), 0.55f); saws(B, n, &q->ph[1], f * (1.0f - det), 0.55f); saws(C, n, &q->ph[2], f * (1.0f + det * 0.37f), 0.275f);
            for (j = 0; j < n; j++) { L[j] += (A[j] + 0.35f * B[j] + C[j]) * E[j]; R[j] += (B[j] + 0.35f * A[j] + C[j]) * E[j]; }
            break;
        case M_ACID:
            a = q->ph[0]; saws(A, n, &q->ph[0], f, 0.8f);
            for (j = 0; j < n; j++) { a = wrap(a + f); L[j] += (A[j] + (a < 0.5f ? 0.25f : -0.25f)) * E[j]; }
            break;
        case M_PSY:
            a = q->ph[0]; saws(A, n, &q->ph[0], f, 0.75f);
            for (j = 0; j < n; j++) { a = wrap(a + f); L[j] += (A[j] + sn(a) * 0.45f) * E[j]; }
            break;
        case M_EBM:                          /* two operators, the second feeding itself: a digital slap */
            a = q->ph[0]; b = q->ph[1]; c = t->s1; y = f * ratio; if (y >= 1.0f) y = 0.99f; x = 0.12f * shape;
            for (j = 0; j < n; j++) { a = wrap(a + f); b = wrap(b + y); c = 0.5f * (c + sn(b + c * x + 2.0f)); L[j] += sn(a + c * dk + 4.0f) * E[j] * 0.8f; }
            q->ph[0] = a; q->ph[1] = b; t->s1 = c;
            break;
        case M_PUNK: { int16_t *s = strl[SB(m)]; uint32_t at = t->str_at, len = t->str_len; float k0, k1, prev; y = 0.9965f - (q->gate ? 0.0f : 0.02f);
            k0 = (0.5f + 0.35f * tone) * y; k1 = (0.5f - 0.35f * tone) * y; prev = (float)s[(at - len - 1u) & (STR - 1u)];
            for (j = 0; j < n; j++) { a = (float)s[(at - len) & (STR - 1u)]; y = k0 * a + k1 * prev; prev = a; at = (at + 1u) & (STR - 1u); s[at] = q16(y); L[j] += y * E[j] * (1.1f / STS); }
            t->str_at = at; break; }
        case M_RUMBLE:
            a = q->ph[0]; b = q->ph[1]; c = t->drift; x = f * 1.013f; y = shape * 1.3f * (0.6f + 0.4f * lfo * move);
            for (j = 0; j < n; j++) { a = wrap(a + f); b = wrap(b + x); c += (noise(&rn) - c) * 0.05f; L[j] += (sat(sn(a) * 1.7f) * 0.7f + sn(b) * shape * 0.35f + c * y) * E[j]; }
            q->ph[0] = a; q->ph[1] = b; t->drift = c;
            break;
        case M_HYPER: { static const float D[7] = {0.0f, 1.0f, -1.0f, 0.63f, -0.59f, 0.29f, -0.31f}; uint32_t ns = lod ? 5u : 7u;
            for (j = 0; j < n; j++) B[j] = C[j] = 0.0f;
            for (k = 0; k < ns; k++) saws(!k ? C : k & 1u ? A : B, n, &q->ph[k], f * (1.0f + det * D[k]), 0.17f);
            for (j = 0; j < n; j++) { L[j] += (C[j] + 1.25f * A[j] + 0.3f * B[j]) * E[j]; R[j] += (C[j] + 1.25f * B[j] + 0.3f * A[j]) * E[j]; }
            break; }
        case M_STAB:
            saws(A, n, &q->ph[0], f, 0.27f); saws(A, n, &q->ph[1], f * c3, 0.27f); saws(A, n, &q->ph[2], f * c5, 0.27f); saws(A, n, &q->ph[3], f * c7, 0.27f); saws(A, n, &q->ph[4], f * 1.004f, 0.27f);
            for (j = 0; j < n; j++) L[j] += A[j] * E[j];
            break;
        case M_HOOVER:
            pulses(A, n, &q->ph[0], f, wid, 0.3f); pulses(A, n, &q->ph[1], f * (1.0f + det), 1.0f - wid, 0.3f); pulses(A, n, &q->ph[2], f * 0.5f * (1.0f - det), 0.5f, 0.27f); saws(A, n, &q->ph[3], fm_minf(0.45f, f * 2.0f), 0.105f);
            for (j = 0; j < n; j++) L[j] += A[j] * E[j];
            break;
        case M_COLD:
            saws(A, n, &q->ph[0], f, 0.26f * (1.0f - 0.5f * shape)); saws(A, n, &q->ph[1], fm_minf(0.45f, f * 2.0f), 0.26f * (0.2f + 0.7f * shape));
            for (j = 0; j < n; j++) L[j] += A[j] * E[j];
            break;
        case M_METAL:
            a = q->ph[0]; b = q->ph[1]; c = q->ph[2]; y = f * ratio; y -= fm_floorf(y); x = f * 1.003f;
            for (j = 0; j < n; j++) { float mo; a = wrap(a + f); b = wrap(b + y); c = wrap(c + x); mo = sn(b) * dk; L[j] += sn(a + mo + 4.0f) * E[j] * 0.4f; R[j] += sn(c - mo + 4.0f) * E[j] * 0.4f; }
            q->ph[0] = a; q->ph[1] = b; q->ph[2] = c;
            break;
        default:                             /* ZAP: a sine folded over and over, falling onto its note */
            a = q->ph[0]; b = q->ph[1]; y = ratio * 0.25f * (0.35f + 0.65f * q->amp); x = f * 0.5f;
            for (j = 0; j < n; j++) { a = wrap(a + f); b = wrap(b + x); L[j] += sn((sn(a) + 0.35f * sn(b)) * y + 8.0f) * E[j] * 0.55f; }
            q->ph[0] = a; q->ph[1] = b;
            break;
        }
    }
    t->rn = rn;
    if (!any && t->level < 0.0005f && edep <= 0.0f) { t->level *= 0.95f; for (i = 0; i < 4u; i++) t->lp[0][i] = t->lp[1][i] = 0.0f; return; }

    x = 1.0f + dirt * dirt * 14.0f;
    ladder(t->lp[0], L, n, x, G, kq, r);
    if (wide) ladder(t->lp[1], R, n, x, G, kq, r);
    x = 1.0f + dirt * 2.0f;
    if (mc == M_ACID) { x = (1.0f + 0.3f * kq) * (1.6f + dirt * 5.0f); for (j = 0; j < n; j++) L[j] = sat(L[j] * x); }       /* (what the resonance takes from the low end) */
    else if (mc == M_PSY) { x *= 1.0f + 0.3f * kq; if (dirt > 0.0f) for (j = 0; j < n; j++) L[j] = sat(L[j] * x); else for (j = 0; j < n; j++) L[j] *= x; }
    else if (dirt > 0.0f) { for (j = 0; j < n; j++) L[j] = sat(L[j] * x); if (wide) for (j = 0; j < n; j++) R[j] = sat(R[j] * x); }
    if (mc == M_STAB) { float s = t->s1; for (j = 0; j < n; j++) { s += (L[j] - s) * 0.045f; L[j] = (L[j] - s) * 1.5f; } t->s1 = fm_flush(s); }          /* thin: nothing under the chord */
    else if (mc == M_EBM) { float s = t->s2; for (j = 0; j < n; j++) { s += (L[j] - s) * 0.013f; L[j] = (L[j] - s * 0.75f) * 1.25f; } t->s2 = fm_flush(s); }     /* lean: the kick has the bottom */
    else if (mc == M_COLD) {                 /* two formants: a choir, more than strings */
        float s1 = t->s1, b1 = t->nenv, s2 = t->s2, b2 = t->denv;
        for (j = 0; j < n; j++) { float y = L[j]; s1 += c3 * b1; b1 += c3 * (y - s1 - 0.16f * b1); s2 += c5 * b2; b2 += c5 * (y - s2 - 0.13f * b2); L[j] = b1 * 0.42f + b2 * 0.34f + y * 0.05f; }
        t->s1 = fm_flush(s1); t->nenv = fm_flush(b1); t->s2 = fm_flush(s2); t->denv = fm_flush(b2);
    }
    if (edep > 0.0f) {                       /* the ensemble: one line, read twice as it sways (the sway goes straight across a block) */
        int16_t *l = ens[SB(m)]; float a0 = 330.0f + 210.0f * edep * sn(t->vib), b0 = 430.0f + 230.0f * edep * sn(t->vib + 0.37f), da, db, wt = 0.75f * edep; uint32_t at = t->ens_at;
        t->vib = wrap(t->vib + 0.62f * (float)n / SR); x = 1.0f / (float)n;
        da = (330.0f + 210.0f * edep * sn(t->vib) - a0) * x; db = (430.0f + 230.0f * edep * sn(t->vib + 0.37f) - b0) * x;
        for (j = 0; j < n; j++) { float y = L[j]; at = (at + 1u) & (ENS - 1u); l[at] = q16(y * ENL); a0 += da; b0 += db; L[j] = y * 0.62f + tap(l, at, a0) * (wt / ENL); R[j] = y * 0.62f + tap(l, at, b0) * (wt / ENL); }
        t->ens_at = at; wide = 1;
    }
    if (more2[m][M2_DRIVE] || tgt == LT_DRIVE) { x = lfo_on(t, m, LT_DRIVE, (float)more2[m][M2_DRIVE]) / 127.0f; overdrive(L, n, x); if (wide) overdrive(R, n, x); }
    if (more2[m][M2_CRUSH] || tgt == LT_CRUSH) crusher(L, wide ? R : 0, n, t, lfo_on(t, m, LT_CRUSH, (float)more2[m][M2_CRUSH]) / 127.0f);
    if (flt_on(m)) {
        for (x = 0.0f, i = 0; i < nv; i++) if (v[i].amp > x) x = v[i].amp;
        { float up = 1.0f + dirt * 0.9f; for (j = 0; j < n; j++) { float q = S[j] * up; L[j] += q; if (wide) R[j] += q; S[j] = 0.0f; } }       /* (the sub goes through it too) */
        flt_run(t, m, L, wide ? R : 0, n, x);
    } else t->fq = (float)flt[m][0];
    if (more[m][MO_CUT] || tgt == LT_CUT) { x = cut_c(lfo_on(t, m, LT_CUT, (float)more[m][MO_CUT])); lowcut(L, n, t->hc[0], x); if (wide) lowcut(R, n, t->hc[1], x); if (subv > 0.0f || mc == M_REESE) lowcut(S, n, t->hc[2], x); }
    if (more2[m][M2_WIDTH] || tgt == LT_WIDTH) {
        if (!wide) { for (j = 0; j < n; j++) R[j] = L[j]; wide = 1; }
        widen(L, R, A, n, m, t, lfo_on(t, m, LT_WIDTH, (float)more2[m][M2_WIDTH]) / 127.0f); for (j = 0; j < n; j++) { L[j] += A[j]; R[j] -= A[j]; }
    }
    {
        float am = t->amp, du = t->duck, pl, pr, dpl, dpr, post = MG[mc] / (1.0f + dirt * 0.9f), sg = MG[mc], sends = echo + space, e;
        const float *Q = wide ? R : L;
        pan_to(t, m, n, &pl, &pr, &dpl, &dpr);
        for (j = 0; j < n; j++) {
            float l = L[j] * post, q = Q[j] * post, s = S[j] * sg;
            am += (lv - am) * 0.005f; du += (bs - du) * 0.01f; e = am * du * trem;
            if (sends > 0.0f) { x = (l + q) * 0.5f * e; w->es[j] += x * echo; w->rs[j] += x * space; }
            l = (l + s) * e; q = (q + s) * e;
            pl += dpl; pr += dpr; w->bus[j][0] += l * pl; w->bus[j][1] += q * pr;
            l = l < 0.0f ? -l : l; if (l > sum) sum = l;
        }
        t->amp = am; t->duck = du;
    }
    t->level += (sum - t->level) * (sum > t->level ? 0.5f : 0.012f);
    { float b = t->beat + det * inc[0] * (float)n; t->beat = b - fm_floorf(b); }
}

/* a drum's n frames: struck by note_on, it dies on its own */
static void drum_run(uint32_t m, uint32_t n, work_t *wk_)
{
    static const float DG[NMACH - M_KICK] = {1.0f, 1.2f, 1.45f, 2.3f, 1.1f, 1.3f}, HF[6] = {205.3f, 304.4f, 369.6f, 522.7f, 540.0f, 800.0f};
    track_t *t = &tk[m];
    float *ph = t->v[0].ph, *X = wk_->L;
    const uint8_t (*p)[4] = (const uint8_t (*)[4])g.p[m];
    uint32_t j, k, mc = MACH(m), tgt = p[PG_LFO][3], rn = t->rn;
    float tone = t->tone >= 0.0f ? t->tone : p[0][0] / 127.0f, shape = p[0][1] / 127.0f, move = t->move >= 0.0f ? t->move : p[0][2] / 127.0f, dirt = p[0][3] / 127.0f, dec = secs(p[PG_ENV][1]);
    float echo = p[PG_FX][0] / 127.0f, space = p[PG_FX][2] / 127.0f, lv = g.mute[m] ? 0.0f : g.level[m] / 100.0f * PTRIM[mc][g.preset[m]] / 64.0f, ld = p[PG_LFO][1] / 127.0f, lw, bend = (float)((int32_t)more[m][MO_TUNE] - 64) + t->v[0].ft - (float)t->v[0].note, trem = 1.0f;
    float nz = p[PG_EDIT][3] / 127.0f, body = p[PG_EDIT][1] / 127.0f, f, td, tn, ka, kn, sum = 0.0f, crush = p[PG_EDIT][0] / 127.0f, de, ne, dr, a, b, y, w, x, k1, k2;
    t->lfo2 += (float)n / (step_samples() * 4.0f * LFO_BEATS[p[PG_LFO][0] & 7u]);
    if (t->lfo2 >= 1.0f) { t->lfo2 -= fm_floorf(t->lfo2); t->lrnd = noise(&rn); t->rn = rn; }
    if (t->pluck) { t->pluck = 0; t->dt = 0.0f; t->denv = t->nenv = 1.0f; t->drift = 0.0f; t->burst = 0; for (k = 0; k < 2u; k++) ph[k] = 0.0f; t->hold = 0.003f * SR + p[PG_ENV][2] / 127.0f * 0.09f * SR; }
    if (lv <= 0.0f && t->amp < 0.0005f) t->dt = -1.0f;
    if (t->dt < 0.0f || (t->denv < 0.0003f && t->nenv < 0.0003f)) { t->level *= 0.9f; return; }
    lw = p[PG_LFO][2] == 0u ? sn(t->lfo2) : p[PG_LFO][2] == 1u ? 1.0f - 2.0f * t->lfo2 : p[PG_LFO][2] == 2u ? (t->lfo2 < 0.5f ? 1.0f : -1.0f) : t->lrnd;
    if (!tgt) tone = fm_clampf(tone + lw * ld * 0.5f, 0.0f, 1.0f); else if (tgt == 1u) shape = fm_clampf(shape + lw * ld * 0.5f, 0.0f, 1.0f); else if (tgt == 2u) bend += lw * ld * 12.0f; else if (tgt == 3u) trem = 1.0f - ld * (0.5f - 0.5f * lw);
    t->md += (lw * ld - t->md) * 0.45f; lfo_to(tgt, t->md, &move, &dirt, &crush, &body, &nz, &echo, &space);
    f = fm_exp2f(((float)t->v[0].note - 36.0f + bend) * (1.0f / 12.0f));
    td = mc == M_KICK ? 0.05f + dec * 0.22f : mc == M_TOM ? 0.04f + dec * 0.4f : mc == M_PERC ? 0.012f + dec * 0.16f : mc == M_SNARE ? 0.045f + dec * 0.08f : 0.02f;
    tn = mc == M_TOM ? 0.02f + dec * 0.14f : mc == M_PERC ? 0.004f : mc == M_SNARE ? 0.03f + dec * 0.2f : mc == M_CLAP ? 0.025f + dec * 0.22f * (0.4f + move) : (0.008f + dec * 0.18f) * (1.0f + move * 4.0f * (t->acc > 0.8f ? t->acc : 0.0f));
    x = lfo_on(t, m, LT_DECAY, (float)more2[m][M2_DECAY]); if (x != 64.0f) { x = dec_k(x); td *= x; tn *= x; }
    crush = fm_maxf(crush, lfo_on(t, m, LT_CRUSH, (float)more2[m][M2_CRUSH]) / 127.0f);
    ka = fm_expf(-1.0f / (td * SR)); kn = fm_expf(-1.0f / (tn * SR));
    if (t->dt + (float)n <= t->hold) ka = kn = 1.0f;       /* (HOLD goes by whole blocks: under a millisecond) */
    de = t->denv; ne = t->nenv; dr = 1.0f + dirt * dirt * 8.0f;
    if (mc == M_KICK) {
        float ts = -1.0f / ((0.008f + 0.03f * move) * SR), sw = fm_expf(t->dt * ts), cl = shape * 0.55f * fm_expf(t->dt * (-1.0f / (0.0025f * SR))), hz = 50.0f / SR * f * (0.72f + 0.7f * tone), hm = hz * (2.0f + 9.0f * move), n3 = nz * 0.3f;
        k1 = fm_expf(ts); k1 *= k1; sw *= sw; k2 = 0.99097f; a = ph[0]; b = 1.0f + body * 0.5f; b *= 1.15f + dirt * dirt * 9.0f;
        for (j = 0; j < n; j++) { de *= ka; w = noise(&rn); a = wrap(a + hz + hm * sw); X[j] = (sat(sn(a) * b) + w * n3) * de + w * cl; sw *= k1; cl *= k2; }
        ph[0] = a; ne = 0.0f;
    } else if (mc == M_SNARE) {
        float sw = (0.3f + 1.2f * move) * fm_expf(t->dt * (-1.0f / (0.012f * SR))), ha = 178.0f / SR * f, hb = 331.0f / SR * f, s = t->s1, c = 0.03f + 0.25f * tone, m1 = (0.75f - 0.6f * shape + body * 0.5f) * dr, m2 = (0.2f + 0.7f * shape + nz * 0.4f) * dr;
        k1 = 0.998112f; a = ph[0]; b = ph[1];
        for (j = 0; j < n; j++) { de *= ka; ne *= kn; w = noise(&rn); a = wrap(a + ha * (1.0f + sw)); b = wrap(b + hb * (1.0f + sw)); sw *= k1; s += (w - s) * c; X[j] = sat((sn(a) + 0.6f * sn(b)) * de * m1 + (w - s) * ne * m2); }
        ph[0] = a; ph[1] = b; t->s1 = s;
    } else if (mc == M_TOM) {                /* a skin: a sine that falls onto its note, and a second mode which SHAPE takes from wood to metal */
        float sw = (0.15f + 2.2f * move * move) * fm_expf(t->dt * (-1.0f / ((0.014f + 0.03f * move) * SR))), ha = 62.0f / SR * f * fm_exp2f(1.9f * tone), hb = ha * (1.5f + 1.27f * shape), m1 = 1.0f + body * 0.8f, m2 = 0.12f + 0.75f * shape, n3 = 0.10f + nz * 0.5f, s = t->s1;
        k1 = fm_expf(-1.0f / ((0.014f + 0.03f * move) * SR)); a = ph[0]; b = ph[1]; x = 1.1f + dirt * dirt * 7.0f;
        for (j = 0; j < n; j++) { de *= ka; ne *= kn; w = noise(&rn); s += (w - s) * 0.2f; a = wrap(a + ha * (1.0f + sw)); b = wrap(b + hb * (1.0f + sw * 0.4f)); sw *= k1; X[j] = sat((sn(a) * m1 * de + (sn(b) * m2 + s * n3) * ne * (1.0f + 0.6f * shape)) * x); }
        ph[0] = a; ph[1] = b; t->s1 = s;
    } else if (mc == M_PERC) {               /* two partials that do not agree. SHAPE: a clave, a bell, a sheet; MOVE: one bends the other */
        float ha = 330.0f / SR * f * fm_exp2f(2.6f * tone), hb = ha * (1.48f + 0.9f * shape * shape), fmx = move * move * 0.9f, sq = fm_minf(1.0f, shape * 1.6f) * 0.5f, si = 1.0f - 0.75f * fm_minf(1.0f, shape * 1.6f), n3 = nz * 0.6f, lo = body * 0.8f, s = t->s1;
        a = ph[0]; b = ph[1]; y = ph[2]; x = 1.2f * dr;
        for (j = 0; j < n; j++) {
            float q; de *= ka; ne *= kn; a = wrap(a + ha); b = wrap(b + hb); y = wrap(y + ha * 0.5f); w = noise(&rn);
            q = sn(a + sn(b) * fmx + 1.0f) * si + ((a < 0.5f ? sq : -sq) + (b < 0.5f ? sq : -sq)) + sn(y) * lo; q = q * de + w * (ne * 0.5f + de * n3);
            s += (q - s) * 0.03f; X[j] = sat((q - s) * x);
        }
        ph[0] = a; ph[1] = b; ph[2] = y; t->s1 = fm_flush(s);
    } else if (mc == M_CLAP) {               /* three hands, not quite together, and the room */
        float gap = (0.006f + 0.012f * shape) * SR, dt = t->dt, s1 = t->s1, s2 = t->s2, kf = 2.0f * sn((700.0f + 2300.0f * tone) * (0.5f / SR)), n3 = nz * 0.3f;
        k1 = 0.994347f; y = t->burst < 3u ? fm_expf((dt - gap * (float)t->burst) * (-1.0f / (0.004f * SR))) : ne;
        for (j = 0; j < n; j++) {
            if (t->burst < 3u && dt >= gap * (float)(t->burst + 1u)) { t->burst++; y = 1.0f; }
            w = noise(&rn); s1 += kf * s2; s2 += kf * (w - s1 - 0.55f * s2); X[j] = sat((s2 * 1.1f + w * n3) * y * dr); y *= t->burst < 3u ? k1 : kn; dt += 1.0f;
        }
        t->s1 = s1; t->s2 = s2; ne = t->burst < 3u ? 1.0f : y; de = 0.0f;
    } else {                                 /* six squares that agree on nothing, and noise: high-passed twice */
        float hz = f * (1.2f + 1.9f * tone) * (4294967296.0f / SR), s1 = t->s1, s2 = t->s2, c1 = 0.35f + 0.45f * tone, c2 = 0.35f + 0.35f * tone, m1 = 0.17f * 1.6f * (1.0f - 0.8f * shape), m2 = 0.15f + 0.75f * shape + nz * 0.3f, gn = 2.2f * dr;
        uint32_t h[6], q0 = t->hh[0], q1 = t->hh[1], q2 = t->hh[2], q3 = t->hh[3], q4 = t->hh[4], q5 = t->hh[5];
        for (k = 0; k < 6u; k++) h[k] = (uint32_t)fm_minf(HF[k] * hz, 2.1e9f);
        for (j = 0; j < n; j++) {
            q0 += h[0]; q1 += h[1]; q2 += h[2]; q3 += h[3]; q4 += h[4]; q5 += h[5];
            x = (float)(6 - 2 * (int32_t)((q0 >> 31) + (q1 >> 31) + (q2 >> 31) + (q3 >> 31) + (q4 >> 31) + (q5 >> 31))) * m1 + noise(&rn) * m2;
            s1 += (x - s1) * c1; x -= s1; s2 += (x - s2) * c2; x -= s2; ne *= kn; X[j] = sat(x * ne * gn);
        }
        t->hh[0] = q0; t->hh[1] = q1; t->hh[2] = q2; t->hh[3] = q3; t->hh[4] = q4; t->hh[5] = q5; t->s1 = s1; t->s2 = s2; de = 0.0f;
    }
    t->denv = de; t->nenv = ne; t->rn = rn;
    if (crush > 0.0f) { float cs = fm_exp2f(12.0f - crush * 9.0f), ci = 1.0f / cs, len = 1.0f + crush * 14.0f; for (j = 0; j < n; j++) { t->drift += 1.0f; if (t->drift >= len) { t->drift = 0.0f; t->str_lp = fm_floorf(X[j] * cs + 0.5f) * ci; } X[j] = t->str_lp; } }
    a = 1.0f / (1.0f + secs(p[PG_ENV][0]) * 0.2f * SR);
    if (p[PG_ENV][0] && t->dt * a < 1.0f) { y = t->dt * a; for (j = 0; j < n; j++) { y += a; if (y < 1.0f) X[j] *= y; } }
    t->dt += (float)n;
    if (more2[m][M2_DRIVE] || tgt == LT_DRIVE) overdrive(X, n, lfo_on(t, m, LT_DRIVE, (float)more2[m][M2_DRIVE]) / 127.0f);
    if (flt_on(m)) { x = fm_maxf(de, ne) * (p[PG_ENV][0] ? fm_minf(1.0f, t->dt * a) : 1.0f); flt_run(t, m, X, 0, n, x); } else t->fq = (float)flt[m][0];
    if (more[m][MO_CUT] || tgt == LT_CUT) lowcut(X, n, t->hc[0], cut_c(lfo_on(t, m, LT_CUT, (float)more[m][MO_CUT])));
    lv *= punch(t, m, n);
    {
        float am = t->amp, gn = trem * (0.25f + 0.75f * t->acc) * DG[mc - M_KICK] / (1.0f + dirt * 0.7f), pl, pr, dpl, dpr, sends = echo + space;
        pan_to(t, m, n, &pl, &pr, &dpl, &dpr);
        if (sends > 0.0f) for (j = 0; j < n; j++) {
            am += (lv - am) * 0.02f; x = X[j] * am * gn;
            pl += dpl; pr += dpr; wk_->bus[j][0] += x * pl; wk_->bus[j][1] += x * pr; wk_->es[j] += x * echo; wk_->rs[j] += x * space;
            x = x < 0.0f ? -x : x; if (x > sum) sum = x;
        }
        else for (j = 0; j < n; j++) {
            am += (lv - am) * 0.02f; x = X[j] * am * gn;
            pl += dpl; pr += dpr; wk_->bus[j][0] += x * pl; wk_->bus[j][1] += x * pr;
            x = x < 0.0f ? -x : x; if (x > sum) sum = x;
        }
        t->amp = am;
        if (more2[m][M2_WIDTH] || tgt == LT_WIDTH) { am *= gn; widen(X, X, wk_->A, n, m, t, lfo_on(t, m, LT_WIDTH, (float)more2[m][M2_WIDTH]) / 127.0f); for (j = 0; j < n; j++) { x = wk_->A[j] * am; wk_->bus[j][0] += x * pl; wk_->bus[j][1] -= x * pr; } }
    }
    t->level += (sum - t->level) * (sum > t->level ? 0.7f : 0.03f);
}

/* the tracks are shared between the FM-1's two cores, the dearest first, each to the core with less to do. Each core has a
 * work_t of its own and a track is on one core only; one core does it all when the second is not there */
static struct { uint8_t t[2][NT], n[2]; uint32_t frames; } plan;
static uint32_t cost(uint32_t m)
{
    static const uint8_t K[NMACH] = {30, 24, 25, 24, 26, 28, 0, 34, 44, 0, 0, 24, 18, 20, 16, 20, 18, 18};       /* about: the host's count of each, over ten */
    uint32_t i, a = 0, mc = MACH(m);
    if (drum(m)) return tk[m].pluck || (tk[m].dt >= 0.0f && (tk[m].denv >= 0.0003f || tk[m].nenv >= 0.0003f)) ? K[mc] : 1u;
    for (i = 0; i < NV; i++) a += tk[m].v[i].gate || tk[m].v[i].amp > 0.0f;
    if (!a || (g.mute[m] && tk[m].amp < 0.0005f)) return 1u;
    return K[mc] ? K[mc] : mc == M_HYPER ? 22u + a * 15u : mc == M_COLD ? 24u + a * 6u : 22u + a * 7u;
}
static void share(uint32_t cores)
{
    uint32_t c[NT], m, k, load[2] = {cores > 1u ? 22u : 0u, 0u};            /* (the first core has the echo and the room too) */
    plan.n[0] = plan.n[1] = 0;
    for (m = 0; m < NT; m++) c[m] = cost(m);
    for (k = 0; k < NT; k++) {
        uint32_t b = 0, to; for (m = 1; m < NT; m++) if (c[m] > c[b]) b = m;
        to = cores > 1u && load[1] < load[0]; plan.t[to][plan.n[to]++] = (uint8_t)b; load[to] += c[b]; c[b] = 0;
    }
}
static void job(uint32_t core)               /* one core's share of a block */
{
    work_t *w = &wk[core]; uint32_t i, j, n = plan.frames;
    for (j = 0; j < n; j++) w->bus[j][0] = w->bus[j][1] = w->es[j] = w->rs[j] = 0.0f;
    for (i = 0; i < plan.n[core]; i++) { uint32_t m = plan.t[core][i]; if (drum(m)) drum_run(m, n, w); else track_run(m, n, w); }
}

/* GLUE levels the mix (what is loud comes down, what is soft comes up), FILTER is one for all of it */
static float gl_env, gl_g = 1.0f, fl_v, fl_s[2][2];
static void mix_master(float (*bus)[2], uint32_t n)
{
    uint32_t j; float a = (float)gx[GX_GLUE] / 127.0f, v = (float)gx[GX_FILTER] - 64.0f, pk = 0.0f;
    if (a > 0.0f || gl_g != 1.0f) {
        float g1, d, q = gl_g;
        for (j = 0; j < n; j++) { float x = fm_fabsf(bus[j][0]) + fm_fabsf(bus[j][1]); if (x > pk) pk = x; }
        gl_env += (pk * 0.5f - gl_env) * (pk * 0.5f > gl_env ? 0.25f : 0.006f);
        g1 = a > 0.0f ? (1.0f + 3.0f * a) / (1.0f + 2.6f * a * gl_env) : 1.0f; d = (g1 - q) / (float)n;
        for (j = 0; j < n; j++) { q += d; bus[j][0] *= q; bus[j][1] *= q; }
        gl_g = g1;
    }
    fl_v += (v - fl_v) * 0.06f; if (v == 0.0f && fm_fabsf(fl_v) < 0.4f) fl_v = 0.0f;
    if (fl_v != 0.0f) {
        float hz = fl_v < 0.0f ? 18000.0f * fm_exp2f(fl_v * (7.6f / 64.0f)) : 20.0f * fm_exp2f(fl_v * (8.4f / 63.0f)), G = fm_tanf(3.14159265f * fm_minf(hz, 18000.0f) / SR), kk = 0.95f, a1 = 1.0f / (1.0f + G * (G + kk)), a2 = G * a1, a3 = G * a2; uint32_t c, hi = fl_v > 0.0f;
        for (c = 0; c < 2u; c++) {
            float s0 = fl_s[c][0], s1 = fl_s[c][1];
            for (j = 0; j < n; j++) { float x = bus[j][c], v3 = x - s1, v1 = a1 * s0 + a2 * v3, v2 = s1 + a2 * s0 + a3 * v3; s0 = 2.0f * v1 - s0; s1 = 2.0f * v2 - s1; bus[j][c] = hi ? x - kk * v1 - v2 : v2; }
            fl_s[c][0] = fm_flush(s0); fl_s[c][1] = fm_flush(s1);
        }
    } else fl_s[0][0] = fl_s[0][1] = fl_s[1][0] = fl_s[1][1] = 0.0f;
}

static uint32_t fx_quiet = DL + 8192u;       /* samples since anything was in the echo or the room */
static void chunk(int32_t *lr, uint32_t n, float gain)
{
    float fb = 0.0f, w = 0.001f, pk = 0.0f, h0, h1, mn = master_now;
    uint32_t m, j, k, two = plat_cpu2_on() != 0, dt = (uint32_t)clamp((int32_t)(step_samples() * E_STEPS[gx[GX_ECHO] % NECHO]), 64, (int32_t)DL - 2);
    float (*bus)[2] = wk[0].bus; float *es = wk[0].es, *rs = wk[0].rs;
    clock_run((float)n);
    for (m = 0; m < NT; m++) { if (MACH(m) == M_KICK && tk[m].pluck && !g.mute[m]) kick_t = 0.0f; fb += g.p[m][PG_FX][0] * g.p[m][PG_FX][1] / 127.0f * 0.88f; w += g.p[m][PG_FX][0]; }
    fb /= w;                                 /* one echo for all: its repeats as the tracks that feed it ask */
    plan.frames = n; { static uint32_t left, had = 9u; if (!left || had != two) { share(two ? 2u : 1u); left = 8u; had = two; } left--; }
    if (two && plan.n[1]) {
        int on2; plat_cpu2_sync(); on2 = plat_cpu2_run(job, 1u);
        job(0);
        if (!on2 || plat_cpu2_wait() != 0) job(1u);
        plat_cpu2_sync();
        for (j = 0; j < n; j++) { bus[j][0] += wk[1].bus[j][0]; bus[j][1] += wk[1].bus[j][1]; es[j] += wk[1].es[j]; rs[j] += wk[1].rs[j]; }
    } else job(0);
    for (j = 0; j < n; j++) pk += fm_fabsf(es[j]) + fm_fabsf(rs[j]);
    if (pk > 1e-5f) fx_quiet = 0;
    if (fx_quiet < DL + 8192u) {
        float d0 = dlp[0], d1 = dlp[1], l0 = rlp[0], l1 = rlp[1], l2 = rlp[2], l3 = rlp[3], fb2 = 0.25f + fb, rg = gx[GX_ROOM] <= 64u ? 0.70f + 0.21f * (float)gx[GX_ROOM] / 64.0f : 0.91f + 0.065f * (float)(gx[GX_ROOM] - 64u) / 63.0f; uint32_t at = dw, rd = (dw - dt) & (DL - 1u), r0 = rp[0], r1 = rp[1], r2 = rp[2], r3 = rp[3];
        pk = 0.0f;
        for (j = 0; j < n; j++) {
            float a0, a1, a2, a3, h, wl = (float)dly[0][rd] * (1.0f / 24000.0f), wr = (float)dly[1][rd] * (1.0f / 24000.0f), in;
            d0 += (wl - d0) * 0.28f; d1 += (wr - d1) * 0.28f;
            dly[0][at] = (int16_t)(sat(es[j] + d1 * fb) * 23000.0f); dly[1][at] = (int16_t)(sat(d0 * fb2) * 23000.0f);
            at = (at + 1u) & (DL - 1u); rd = (rd + 1u) & (DL - 1u);
            in = (rs[j] + 0.25f * (wl + wr)) * 0.5f;
            a0 = (float)rv[0][r0] * (1.0f / RVS); a1 = (float)rv[1][r1] * (1.0f / RVS); a2 = (float)rv[2][r2] * (1.0f / RVS); a3 = (float)rv[3][r3] * (1.0f / RVS);
            l0 += (a0 - l0) * 0.34f; l1 += (a1 - l1) * 0.34f; l2 += (a2 - l2) * 0.34f; l3 += (a3 - l3) * 0.34f;
            h = 0.5f * (l0 + l1 + l2 + l3);
            rv[0][r0] = q16((in + (l0 - h) * rg) * RVS); rv[1][r1] = q16(((l1 - h) * rg - in) * RVS); rv[2][r2] = q16((in + (l2 - h) * rg) * RVS); rv[3][r3] = q16(((l3 - h) * rg - in) * RVS);
            if (++r0 >= RL[0]) r0 = 0;
            if (++r1 >= RL[1]) r1 = 0;
            if (++r2 >= RL[2]) r2 = 0;
            if (++r3 >= RL[3]) r3 = 0;
            bus[j][0] += (wl + (a0 + a2) * 0.8f) * 0.8f; bus[j][1] += (wr + (a1 + a3) * 0.8f) * 0.8f;
            h = a0 * a0 + a1 * a1 + wl * wl + wr * wr; if (h > pk) pk = h;
        }
        dlp[0] = d0; dlp[1] = d1; rlp[0] = l0; rlp[1] = l1; rlp[2] = l2; rlp[3] = l3; dw = at; rp[0] = r0; rp[1] = r1; rp[2] = r2; rp[3] = r3;
        fx_quiet = pk > 1e-9f ? 0u : fx_quiet + n;
        if (fx_quiet >= DL + 8192u) for (k = 0; k < 4u; k++) { rlp[k] = 0.0f; memset(rv[k], 0, sizeof rv[k]); }      /* both lines gone round with nothing in them: they rest */
    }
    mix_master(bus, n);
    h0 = hp[0]; h1 = hp[1];
    for (j = 0; j < n; j++) {
        float L = bus[j][0], R = bus[j][1];
        h0 += (L - h0) * 0.0025f; h1 += (R - h1) * 0.0025f;      /* 18 Hz */
        mn += (gain - mn) * 0.004f;
        if (clk_a > 0.001f) { float q = sn(clk_p) * clk_a * 0.5f; clk_p = wrap(clk_p + clk_f); clk_a *= 0.9965f; L += q; R += q; }
        lr[2 * j] = (int32_t)(sat((L - h0) * 0.52f) * mn); lr[2 * j + 1] = (int32_t)(sat((R - h1) * 0.52f) * mn);
    }
    hp[0] = fm_flush(h0); hp[1] = fm_flush(h1); master_now = mn;
    beat_samples += n; if (kick_t < 1e8f) kick_t += (float)n;
}

/* the guard: when the render nears the time it has, the sound gets lighter rather than break up. One step at a time, and
 * back once there is room for it */
static void guard(uint32_t n)
{
    static uint32_t hold; uint32_t c = plat_cpu_pct(), m, i, cap;
    hold += n;
    if (c > 88u && hold > 1024u) { hold = 0; if (lod < 3u) lod++; }
    else if (c < 60u && hold > 88200u) { hold = 0; if (lod) lod--; }
    if (!lod) return;
    cap = NV + 1u - lod;                     /* 1: five saws in HYPER; 2, 3: three voices a track, then two */
    for (m = 0; m < NT; m++) if (!mono(m)) for (i = cap; i < NV; i++) if (tk[m].v[i].gate) { tk[m].v[i].gate = 0; tk[m].v[i].amp *= 0.7f; }
}

void app_render(int32_t *lr, uint32_t n, uint32_t master_q12)
{
    float gain = (float)master_q12 / 4096.0f * 8000000.0f;
    uint32_t i;
    if (hush) { memset(lr, 0, n * 2u * sizeof *lr); return; }
    ext_gap += n;
    guard(n);
    midi_in();
    for (i = 0; i < n; i += CHUNK) chunk(lr + 2u * i, n - i < CHUNK ? n - i : CHUNK, gain);
}
void app_panic(void) { uint32_t i, m; arp_stop(); for (m = 0; m < NT; m++) for (i = 0; i < NV; i++) { tk[m].v[i].gate = 0; tk[m].v[i].amp = 0.0f; } }

/* ------------------------------------------------------------- the song --- */
static step_t base[NT][NS];                  /* what the variations are made from: the pattern as it was last written by hand */
static step_t undo[NS]; static int8_t undo_m = -1; static uint8_t undo_p, blen[NT], bswing, grooved;       /* what CLEAR took away, until something else is written there */
static void base_take(uint32_t m) { unsaved = 1; if (undo_m == (int32_t)m) undo_m = -1; grooved = 0; blen[m] = g.len[g.pat][m]; memcpy(base[m], sq[g.pat][m], sizeof base[m]); }
static void base_all(void) { uint32_t m; for (m = 0; m < NT; m++) base_take(m); bswing = g.swing; }

/* a new sequence of the same family: steps come and go, notes trade places, octaves, velocities, slides, rolls. The first
 * step stays; VARY says how far it may go */
static void vary(uint32_t m);
static void seq_clear(uint32_t m)            /* every step of the track, in the pattern shown; its length stays */
{
    uint32_t i;
    memcpy(undo, sq[g.pat][m], sizeof undo); seq_release(m);
    for (i = 0; i < NS; i++) { step_t *q = stp(m, i); *q = (step_t){{(int8_t)(drum(m) ? 36 : bass(m) ? 33 : 57), -1, -1, -1}, 0, 100, 1, 0, 127, 1, 0, 0}; }
    base_take(m); undo_m = (int8_t)m; undo_p = g.pat;
}
static void vary(uint32_t m)
{
    static const int8_t PENTA[5] = {0, 3, 5, 7, 10};
    static const uint16_t GROOVE[NMACH - M_KICK] = {0x1111u, 0x1010u, 0x1010u, 0x4444u, 0xC480u, 0x2449u};      /* the drums' first idea: bit k, step k */
    uint32_t i, k, n = 0, len = g.len[g.pat][m];
    uint8_t at[NS];
    unsaved = 1;
    float a = 0.15f + (float)g.vary[m] / 127.0f * 0.85f;
    for (i = 0; i < len; i++) if (base[m][i].on) at[n++] = (uint8_t)i;
    for (i = 0; i < len; i++) {
        step_t s = base[m][i];
        const step_t *o = n ? &base[m][at[(uint32_t)(rand01() * (float)n) % n]] : 0;
        if (!n) {                            /* an empty track: a first idea, in A minor */
            s.on = i == 0 || rand01() < 0.45f;
            s.note[0] = (int8_t)((bass(m) ? 24 : 48) + (g.root < 5u ? 12 : 0) + g.root + (g.scale ? SC[g.scale][(uint32_t)(rand01() * 7.0f) % SC_N[g.scale]] : PENTA[(uint32_t)(rand01() * 5.0f) % 5u]));
            if (drum(m)) { s.on = (GROOVE[MACH(m) - M_KICK] >> (i & 15u) & 1u) || rand01() < a * 0.2f; s.note[0] = 36; }
            s.vel = (uint8_t)(70 + (int32_t)(rand01() * 57.0f)); s.slide = mono(m) && !drum(m) && rand01() < 0.2f;
        } else if (s.on && i && !(drum(m) && GROOVE[MACH(m) - M_KICK] >> (i & 15u) & 1u && rand01() > a * 0.6f)) {
            if (rand01() < a * 0.3f) s.on = 0;
            else if (rand01() < a * 0.65f) for (k = 0; k < 4u; k++) s.note[k] = o->note[k];
        } else if (!s.on && rand01() < a * 0.35f) { uint8_t c = s.chance; s = *o; s.len = 1; s.chance = c; }
        if (s.on && n) {
            if (i && mono(m) && !drum(m) && rand01() < a * 0.28f) s.note[0] = (int8_t)(s.note[0] + (s.note[0] < (bass(m) ? 40 : 64) ? 12 : -12));
            if (rand01() < a * 0.7f) s.vel = (uint8_t)(64 + (int32_t)(rand01() * 63.0f));
            if (mono(m) && !drum(m) && rand01() < a * 0.5f) s.slide = rand01() < 0.35f;
            if (rand01() < a * 0.16f) s.rep = (uint8_t)(2 + (rand01() < 0.4f)); else if (rand01() < a) s.rep = 1;
        }
        *stp(m, i) = s;
    }
}

static void preset_load(uint32_t t, uint32_t n)
{
    uint32_t m = MACH(t);
    g.preset[t] = (uint8_t)n; memcpy(g.p[t][PG_SOUND], PRESET[m][n][0], 4u); memcpy(g.p[t][PG_ENV], PRESET[m][n][1], 4u); memcpy(g.p[t][PG_FX], PRESET[m][n][2], 4u);
    memcpy(g.p[t][PG_EDIT], PRESET[m][n][3], 4u); memcpy(g.p[t][PG_LFO], PRESET[m][n][4], 4u); more_init(more[t]); more2_init(more2[t]); flt_init(flt[t]);
}
static void flat(uint32_t t)
{
    static const uint8_t E[4] = {0, 0, 42, 0}, L[4] = {4, 0, 0, 0}, A[4] = {0, 2, 0, 64};
    memcpy(g.p[t][PG_EDIT], E, 4u); memcpy(g.p[t][PG_LFO], L, 4u); memcpy(g.p[t][PG_ARP], A, 4u);
}
/* another machine on a track: the one leaving is remembered as it was, and the notes follow it down or up two octaves */
static void mach_set(uint32_t t, uint32_t m)
{
    uint32_t o = MACH(t), i, k, pt;
    int32_t d = (CFG[o].bass - CFG[m].bass) * 24;
    if (o == m) return;
    unsaved = 1;
    memcpy(mem_of(o), g.p[t], sizeof g.mem[0]); *have_of(o) = (uint8_t)(g.preset[t] + 1u); memcpy(morem[o], more[t], 4u); memcpy(morem2[o], more2[t], 4u); memcpy(fltm[o], flt[t], 4u);
    seq_release(t);
    g.mach[t] = (uint8_t)m;
    if (*have_of(m)) { memcpy(g.p[t], mem_of(m), sizeof g.mem[0]); g.preset[t] = (uint8_t)(*have_of(m) - 1u); memcpy(more[t], morem[m], 4u); memcpy(more2[t], morem2[m], 4u); memcpy(flt[t], fltm[m], 4u); }
    else { flat(t); preset_load(t, 0); }
    if (d) { for (pt = 0; pt < NPAT; pt++) for (i = 0; i < NS; i++) for (k = 0; k < 4u; k++) if (sq[pt][t][i].note[k] >= 0) sq[pt][t][i].note[k] = (int8_t)clamp(sq[pt][t][i].note[k] + d, 0, 120);
        for (i = 0; i < NS; i++) for (k = 0; k < 4u; k++) if (base[t][i].note[k] >= 0) base[t][i].note[k] = (int8_t)clamp(base[t][i].note[k] + d, 0, 120); }
}
/* LENGTH: the same list as the arpeggiator's, 3 to 128. A longer pattern repeats what it had */
static uint32_t len_next(uint32_t l, int up)
{
    uint32_t i;
    if (up) { for (i = 1; i < NLEN; i++) if (LENS[i] > l) return LENS[i]; return NS; }
    for (i = NLEN - 1u; i > 1u; i--) if (LENS[i] < l) break;
    return LENS[i];
}
static void len_set(uint32_t t, uint32_t l)
{
    uint32_t o = g.len[g.pat][t], i, any = 0;
    for (i = o; i < l; i++) any |= stp(t, i)->on;
    if (!any) for (i = o; i < l; i++) *stp(t, i) = *stp(t, i % o);
    g.len[g.pat][t] = (uint8_t)l;
}
static void st(uint32_t pt, uint32_t m, uint32_t s, int a, int b, int c, int d, int vel, int len, int slide)
{
    step_t x = {{(int8_t)a, (int8_t)b, (int8_t)c, (int8_t)d}, 1, (uint8_t)vel, (uint8_t)len, (uint8_t)slide, 127, 1, 0, 0};
    sq[pt][m][s] = x;
}
static void song_defaults(void)
{
    static const uint8_t LV[NT] = {84, 62, 76, 74, 104, 74, 74, 62, 66, 58, 46, 44}, MM[NT] = {M_REESE, M_ACID, M_HYPER, M_COLD, M_KICK, M_SNARE, M_CLAP, M_HAT, M_TOM, M_PERC, M_METAL, M_ZAP}, H[6] = {0, 3, 6, 8, 11, 14};
    static const int8_t AC[16] = {45, 0, 57, 45, 0, 48, 45, 0, 45, 52, 0, 45, 55, 0, 43, 57}, AB[16] = {33, 33, 45, 33, 36, 0, 33, 45, 33, 40, 33, 0, 43, 33, 32, 45};
    uint32_t t, m, s;
    memset(&g, 0, sizeof g); memset(have2, 0, sizeof have2); memset(pan, 64, sizeof pan); for (t = 0; t < NT; t++) arpx_init(t);
    t = gx[GX_CLICK]; gx_init(); gx[GX_CLICK] = (uint8_t)t;
    for (t = 0; t < NMACH; t++) { more_init(morem[t]); more2_init(morem2[t]); flt_init(fltm[t]); }
    g.magic = MAGIC; g.bpm = 140; g.root = 9; txt(g.name, "VITXLIE");
    for (m = 0; m < NT; m++) {
        g.mach[m] = MM[m]; preset_load(m, 0); flat(m); g.level[m] = LV[m]; g.vary[m] = 64;
        for (t = 0; t < NPAT; t++) { g.len[t][m] = PG16; for (s = 0; s < NS; s++) { step_t x = {{(int8_t)(drum(m) ? 36 : bass(m) ? 33 : 57), -1, -1, -1}, 0, 96, 1, 0, 127, 1, 0, 0}; sq[t][m][s] = x; } }
    }
    /* A: the four together, in A minor */
    st(0, 0, 0, 33, -1, -1, -1, 120, 2, 0); st(0, 0, 3, 33, -1, -1, -1, 80, 1, 0); st(0, 0, 6, 36, -1, -1, -1, 110, 1, 0); st(0, 0, 7, 33, -1, -1, -1, 90, 1, 1);
    st(0, 0, 8, 29, -1, -1, -1, 120, 2, 0); st(0, 0, 11, 29, -1, -1, -1, 80, 1, 0); st(0, 0, 14, 31, -1, -1, -1, 100, 2, 1);
    for (s = 0; s < PG16; s++) if (AC[s]) st(0, 1, s, AC[s], -1, -1, -1, s % 3 == 2 ? 120 : 78, 1, s == 3 || s == 15);
    for (s = 0; s < 6u; s++) if (H[s] < 8) st(0, 2, H[s], 57, 60, 64, 69, s & 1u ? 78 : 112, 1, 0); else st(0, 2, H[s], 53, 57, 60, 65, s & 1u ? 112 : 78, 1, 0);
    st(0, 3, 0, 57, 64, 69, 72, 104, 8, 0); st(0, 3, 8, 53, 60, 65, 69, 96, 8, 0);
    /* B: acid and strings */
    for (s = 0; s < PG16; s++) if (AB[s]) st(1, 1, s, AB[s], -1, -1, -1, s % 3 == 2 ? 124 : 84, 1, s == 3 || s == 8 || s == 15);
    st(1, 3, 0, 57, 60, 64, 69, 100, 16, 0);
    /* C: drum and bass; D: empty */
    st(2, 0, 0, 29, -1, -1, -1, 127, 3, 0); st(2, 0, 3, 29, -1, -1, -1, 86, 1, 0); st(2, 0, 6, 32, -1, -1, -1, 118, 1, 0); st(2, 0, 7, 29, -1, -1, -1, 90, 1, 1);
    st(2, 0, 10, 27, -1, -1, -1, 120, 1, 0); st(2, 0, 11, 27, -1, -1, -1, 90, 2, 1); st(2, 0, 14, 34, -1, -1, -1, 96, 1, 0); sq[2][0][14].rep = 2;
    st(2, 3, 0, 53, 56, 60, 65, 96, 16, 0);
    for (t = 0; t < 2u; t++) for (s = 0; s < PG16; s++) {    /* the drums: straight for A and B, broken for C */
        if (s % 4u == 0) st(t, 4, s, 36, -1, -1, -1, 120, 1, 0);
        if (s % 8u == 4u) st(t, 6, s, 36, -1, -1, -1, 108, 1, 0);
        if (s % 4u == 2u) st(t, 7, s, 36, -1, -1, -1, 116, 1, 0); else if (t && s % 2u) st(t, 7, s, 36, -1, -1, -1, 54, 1, 0);
    }
    st(0, 5, 15, 36, -1, -1, -1, 60, 1, 0); st(1, 5, 11, 36, -1, -1, -1, 70, 1, 0); st(1, 5, 14, 36, -1, -1, -1, 56, 1, 0);
    st(2, 4, 0, 36, -1, -1, -1, 124, 1, 0); st(2, 4, 10, 36, -1, -1, -1, 116, 1, 0); st(2, 5, 4, 36, -1, -1, -1, 120, 1, 0); st(2, 5, 12, 36, -1, -1, -1, 120, 1, 0); st(2, 5, 7, 36, -1, -1, -1, 48, 1, 0); st(2, 5, 9, 36, -1, -1, -1, 44, 1, 0);
    for (s = 0; s < PG16; s += 2u) st(2, 7, s, 36, -1, -1, -1, s % 4u ? 104 : 70, 1, 0);
}
/* ---------------------------------------------------------- the projects --- */
/* eight slots of 32 KiB in the data area: the steps packed from 0x800 on, then the head, written last, so a save cut short
 * leaves an empty slot and never a broken project */
#define NPROJ 8
#define SLOT0 0x9A000u
#define SLOTB 0x8000u
typedef struct { song_t g; uint16_t on[NT]; uint8_t pan[NT], arpx[NT][4], more[NT][4], morem[NMEM][4], more2[NT][4], morem2[NMEM][4], gx[NGX], mem2[NMACH - NMEM][NPP][4], have2[NMACH - NMEM], morex[NMACH - NMEM][4], morex2[NMACH - NMEM][4], flt[NT][4], fltm[NMACH][4]; } head_t;         /* on: pattern shown's first 16 steps, a bit each, for the list */
_Static_assert(sizeof(head_t) <= 0x800, "a project's head");
#define ROOM_STEPS (SLOTB - 0x800u)
/* the shape of a project while there were eight tracks */
typedef struct { uint32_t magic; uint8_t p[8][NPP][4], preset[8], level[8], mute[8], vary[8], len[NPAT][8], mach[8], mem[NMEM][NPP][4], have[NMEM], root, scale, chord, snap; char name[9]; uint8_t trk, bpm, swing, chan, pat; int8_t shift; uint8_t rsv[2]; } song8_t;
typedef struct { song8_t g; uint16_t on[8]; uint8_t pan[8], arpx[8][4], more[8][4], morem[NMEM][4], more2[8][4], morem2[NMEM][4], gx[NGX], mem2[NMACH - NMEM][NPP][4], have2[NMACH - NMEM], morex[NMACH - NMEM][4], morex2[NMACH - NMEM][4], flt[8][4], fltm[NMACH][4]; } head8_t;
static head_t head_buf;
static int8_t slot = -1;                     /* the project being played, -1 a new one */
static const uint8_t XMACH[4] = {M_TOM, M_PERC, M_METAL, M_ZAP}, XLV[4] = {66, 58, 46, 44};      /* the four that go with the rest: what they start as */
static const head_t *head_from8(const head8_t *o)       /* brought to today's: the four tracks it did not have are there, with nothing written */
{
    static const uint8_t A[4] = {0, 2, 0, 64}; head_t *h = &head_buf; uint32_t t, k;
    memset(h, 255, sizeof *h); memset(&h->g, 0, sizeof h->g); h->g.magic = MAGIC;
    for (t = 0; t < 8u; t++) {
        memcpy(h->g.p[t], o->g.p[t], sizeof h->g.p[0]); h->g.preset[t] = o->g.preset[t]; h->g.level[t] = o->g.level[t]; h->g.mute[t] = o->g.mute[t]; h->g.vary[t] = o->g.vary[t]; h->g.mach[t] = o->g.mach[t]; h->on[t] = o->on[t]; h->pan[t] = o->pan[t];
        for (k = 0; k < NPAT; k++) h->g.len[k][t] = o->g.len[k][t];
        memcpy(h->arpx[t], o->arpx[t], 4u); memcpy(h->more[t], o->more[t], 4u); memcpy(h->more2[t], o->more2[t], 4u); memcpy(h->flt[t], o->flt[t], 4u);
    }
    for (; t < NT; t++) {
        uint32_t m = XMACH[t - 8u]; h->g.mach[t] = (uint8_t)m; h->g.level[t] = XLV[t - 8u]; h->g.vary[t] = 64; h->on[t] = 0; for (k = 0; k < NPAT; k++) h->g.len[k][t] = PG16;
        memcpy(h->g.p[t][PG_SOUND], PRESET[m][0][0], 4u); memcpy(h->g.p[t][PG_ENV], PRESET[m][0][1], 4u); memcpy(h->g.p[t][PG_FX], PRESET[m][0][2], 4u); memcpy(h->g.p[t][PG_EDIT], PRESET[m][0][3], 4u); memcpy(h->g.p[t][PG_LFO], PRESET[m][0][4], 4u); memcpy(h->g.p[t][PG_ARP], A, 4u);
    }
    memcpy(h->g.mem, o->g.mem, sizeof h->g.mem); memcpy(h->g.have, o->g.have, sizeof h->g.have); h->g.root = o->g.root; h->g.scale = o->g.scale; h->g.chord = o->g.chord; h->g.snap = o->g.snap; memcpy(h->g.name, o->g.name, 9u);
    h->g.trk = o->g.trk; h->g.bpm = o->g.bpm; h->g.swing = o->g.swing; h->g.chan = o->g.chan; h->g.pat = o->g.pat; h->g.shift = o->g.shift;
    memcpy(h->morem, o->morem, sizeof h->morem); memcpy(h->morem2, o->morem2, sizeof h->morem2); memcpy(h->gx, o->gx, sizeof h->gx); memcpy(h->mem2, o->mem2, sizeof h->mem2); memcpy(h->have2, o->have2, sizeof h->have2); memcpy(h->morex, o->morex, sizeof h->morex); memcpy(h->morex2, o->morex2, sizeof h->morex2); memcpy(h->fltm, o->fltm, sizeof h->fltm);
    return h;
}
/* a project's head, or 0: an empty slot. One of eight tracks is read through head_buf, so what comes back lasts until the next call */
static const head_t *proj(uint32_t i) { const head_t *h = (const head_t *)plat_data(SLOT0 + i * SLOTB); return !h ? 0 : h->g.magic == MAGIC ? h : h->g.magic == MAGIC8 ? head_from8((const head8_t *)(const void *)h) : 0; }
/* the steps, small: two bits for each (0 nothing, 1 as written, 2 as sixteen steps before, 3 as in the first pattern), four
 * steps to a byte, and after that byte those that are written: 6 bytes, or 9 when it has more than one note */
static step_t step_none(uint32_t m) { step_t x = {{(int8_t)(m >= M_KICK ? 36 : CFG[m].bass ? 33 : 57), -1, -1, -1}, 0, 100, 1, 0, 127, 1, 0, 0}; return x; }
static int step_same(const step_t *a, const step_t *b) { const uint8_t *p = (const uint8_t *)a, *q = (const uint8_t *)b; uint32_t i; for (i = 0; i < sizeof *a; i++) if (p[i] != q[i]) return 0; return 1; }
static uint32_t step_put(const step_t *s, uint8_t *b)
{
    uint32_t n = 0, k, one = s->note[1] < 0 && s->note[2] < 0 && s->note[3] < 0;
    b[n++] = (uint8_t)((s->note[0] < 0 ? 36 : s->note[0]) | (one ? 128 : 0)); if (!one) for (k = 1; k < 4u; k++) b[n++] = (uint8_t)s->note[k];
    b[n++] = (uint8_t)((s->on != 0) | (s->slide != 0) << 1 | ((s->rep - 1) & 3) << 2 | ((s->len - 1) & 15) << 4);
    b[n++] = s->vel; b[n++] = s->chance; b[n++] = s->tone; b[n++] = s->move;
    return n;
}
static uint32_t step_get(step_t *s, const uint8_t *b)
{
    uint32_t n = 0, k, one = b[0] >> 7;
    s->note[0] = (int8_t)(b[n++] & 127u); for (k = 1; k < 4u; k++) s->note[k] = one ? -1 : (int8_t)b[n++];
    s->on = b[n] & 1u; s->slide = b[n] >> 1 & 1u; s->rep = (uint8_t)((b[n] >> 2 & 3u) + 1u); s->len = (uint8_t)((b[n] >> 4) + 1u); n++;
    s->vel = b[n++]; s->chance = b[n++]; s->tone = b[n++]; s->move = b[n++];
    return n;
}
/* at 0: only counts. lean: what a step that is off remembers is let go. Returns the bytes, or 0 when the memory would not take them */
static uint32_t steps_put(uint32_t at, int lean)
{
    uint8_t b[252 + 40]; uint32_t n = 0, all = 0, pt, t, i, k;
    for (pt = 0; pt < NPAT; pt++) for (t = 0; t < NT; t++) {
        const step_t none = step_none(MACH(t)), *q = sq[pt][t], *f = sq[0][t];
        for (i = 0; i < NS; i += 4u) {
            uint32_t h = n++; b[h] = 0;
            for (k = 0; k < 4u; k++) {
                const step_t *s = &q[i + k]; uint32_t c = step_same(s, &none) || (lean && !s->on) ? 0u : i >= PG16 && step_same(s, s - PG16) ? 2u : pt && step_same(s, &f[i + k]) ? 3u : 1u;
                if (lean && c == 2u && !(s - PG16)->on) c = 1u;
                b[h] |= (uint8_t)(c << 2u * k); if (c == 1u) n += step_put(s, b + n);
            }
            if (n >= 252u) { if (at && plat_data_write(at + all, b, 252u)) return 0; all += 252u; n -= 252u; memcpy(b, b + 252, n); }
        }
    }
    if (n && at && plat_data_write(at + all, b, n)) return 0;
    return all + n;
}
static void steps_get(const uint8_t *b)
{
    uint32_t pt, t, i, k;
    for (pt = 0; pt < NPAT; pt++) for (t = 0; t < NT; t++) {
        const step_t none = step_none(MACH(t)); step_t *q = sq[pt][t];
        for (i = 0; i < NS; i += 4u) { uint32_t h = *b++; for (k = 0; k < 4u; k++) { uint32_t c = h >> 2u * k & 3u; step_t *s = &q[i + k]; if (!c) *s = none; else if (c == 2u) *s = *(s - PG16); else if (c == 3u) *s = sq[0][t][i + k]; else b += step_get(s, b); } }
    }
}
static uint32_t unpack(step_t *s, const uint8_t *b, int d)      /* (a project of eight tracks) */
{
    uint32_t n = 0, k;
    for (k = 0; k < 4u; k++) s->note[k] = d && k ? -1 : (int8_t)b[n++];
    s->on = b[n] & 1u; s->slide = b[n] >> 1 & 1u; s->rep = (uint8_t)((b[n] >> 2 & 3u) + 1u); s->len = (uint8_t)((b[n] >> 4) + 1u); n++;
    s->vel = b[n++]; s->chance = b[n++]; s->tone = b[n++]; s->move = b[n++];
    return n;
}
static int proj_erase(uint32_t i) { uint32_t o; for (o = 0; o < SLOTB; o += 0x1000u) if (plat_data_erase(SLOT0 + i * SLOTB + o)) return -1; return 0; }
static void song_blank(void)                /* every step of every machine, in the four patterns: a new project with the machines and sounds that are on */
{
    uint32_t pt, t, s;
    hush = 1; arp_stop();
    for (t = 0; t < NT; t++) seq_release(t);
    for (pt = 0; pt < NPAT; pt++) for (t = 0; t < NT; t++) { g.len[pt][t] = PG16; for (s = 0; s < NS; s++) { step_t x = {{(int8_t)(drum(t) ? 36 : bass(t) ? 33 : 57), -1, -1, -1}, 0, 100, 1, 0, 127, 1, 0, 0}; sq[pt][t][s] = x; } }
    for (t = 0; t < NT; t++) { g.mute[t] = 0; tk[t].roll_n = 0; }
    g.pat = 0; txt(g.name, "NEW"); slot = -1; base_all(); undo_m = -1; unsaved = 0; hush = 0;
}
static uint32_t boots;                       /* how many times it has been turned on: each start its own song */
static int8_t last = -1;                     /* the project that START: LAST opens */
static void slot_keep(void) { uint32_t w[4] = {MAGIC8, 0, boots, 0}; if (slot >= 0) last = slot; w[1] = (uint32_t)(last + 1); w[3] = 0x5A00u | cfg_start | (uint32_t)cfg_glow << 4; cfg_dirty = 0; (void)plat_store_save(OBJ_SETTINGS, w, sizeof w); }
static int proj_save(uint32_t i)
{
    uint32_t t, s, lean = 0, at = SLOT0 + i * SLOTB + 0x800u;
    if (steps_put(0, 0) > ROOM_STEPS) { lean = 1; if (steps_put(0, 1) > ROOM_STEPS) return -2; }      /* (known before anything is erased) */
    if (proj_erase(i) || !steps_put(at, (int)lean)) return -1;
    head_buf.g = g;
    for (t = 0; t < NT; t++) { head_buf.on[t] = 0; for (s = 0; s < 16u; s++) if (s < g.len[g.pat][t] && stp(t, s)->on) head_buf.on[t] |= (uint16_t)(1u << s); }
    memcpy(head_buf.gx, gx, sizeof gx); memcpy(head_buf.flt, flt, sizeof flt); memcpy(head_buf.fltm, fltm, sizeof fltm); memcpy(head_buf.pan, pan, sizeof pan); memcpy(head_buf.arpx, arpx, sizeof arpx); memcpy(head_buf.more, more, sizeof more); memcpy(head_buf.morem, morem, sizeof head_buf.morem); memcpy(head_buf.more2, more2, sizeof more2); memcpy(head_buf.morem2, morem2, sizeof head_buf.morem2); memcpy(head_buf.mem2, mem2, sizeof mem2); memcpy(head_buf.have2, have2, sizeof have2); memcpy(head_buf.morex, morem[NMEM], sizeof head_buf.morex); memcpy(head_buf.morex2, morem2[NMEM], sizeof head_buf.morex2);
    if (plat_data_write(SLOT0 + i * SLOTB, &head_buf, sizeof head_buf)) return -1;
    slot = (int8_t)i; unsaved = 0; slot_keep();
    return 0;
}
static int proj_load(uint32_t i)
{
    const head_t *h = proj(i); const uint8_t *b = (const uint8_t *)plat_data(SLOT0 + i * SLOTB); uint32_t t, s, pt, old;
    if (!h) return -1;
    old = *(const uint32_t *)(const void *)b == MAGIC8; b += 0x800;
    hush = 1; app_panic();
    g = h->g;
    for (t = 0; t < NT; t++) { pan[t] = h->pan[t] > 127u ? 64u : h->pan[t]; if (g.preset[t] >= NPRE) g.preset[t] = 0; if (h->arpx[t][0] < NLEN) memcpy(arpx[t], h->arpx[t], 4u); else arpx_init(t); more_from(more[t], h->more[t]); more2_from(more2[t], h->more2[t]); }
    gx_init(); if (h->gx[GX_FILTER] < 128u && h->gx[GX_ECHO] < NECHO) memcpy(gx, h->gx, sizeof gx);
    for (t = 0; t < NT; t++) flt_from(flt[t], h->flt[t]);
    for (t = 0; t < NMACH; t++) flt_from(fltm[t], h->fltm[t]);
    for (t = 0; t < NMEM; t++) { more_from(morem[t], h->morem[t]); more2_from(morem2[t], h->morem2[t]); }
    for (t = NMEM; t < NMACH; t++) { uint32_t q = t - NMEM; have2[q] = h->have2[q] <= NPRE ? h->have2[q] : 0; if (have2[q]) memcpy(mem2[q], h->mem2[q], sizeof mem2[0]); more_from(morem[t], h->morex[q]); more2_from(morem2[t], h->morex2[q]); }
    for (pt = 0; pt < NPAT; pt++) for (t = 0; t < NT; t++) for (s = 0; old && s < NS; s++) if (t < 8u) b += unpack(&sq[pt][t][s], b, t >= NSY); else sq[pt][t][s] = step_none(MACH(t));
    if (!old) steps_get(b);
    slot = (int8_t)i; base_all(); unsaved = 0; hush = 0; slot_keep();
    return 0;
}
static void proj_new(void)                   /* the machines as they start, and nothing written */
{
    uint32_t t, s, pt;
    hush = 1; app_panic(); song_defaults();
    for (pt = 0; pt < NPAT; pt++) for (t = 0; t < NT; t++) for (s = 0; s < NS; s++) sq[pt][t][s].on = 0;
    txt(g.name, "NEW"); slot = -1; base_all(); unsaved = 0; hush = 0;
}

/* A new song: a style, its tempo and scale, a machine and a sound for each part, and what they play. There is one at every
 * start, and one whenever GLO is held. The parts agree: the same few chords under the bass, the stabs and the pad, and a
 * lead that says something, says it again, changes and comes back */
#define NSTYLE 7
enum { K_FOUR, K_BROKEN, K_ROCK };
static const struct { char name[12]; uint8_t lo, hi, kind, scale[2], bass[3], lead[3], chord[3], pad[3]; } STYLE[NSTYLE] = {
    {"TECHNO", 128, 138, K_FOUR, {1, 2}, {M_RUMBLE, M_REESE, M_PSY}, {M_ACID, M_METAL, M_ZAP}, {M_STAB, M_STAB, M_HYPER}, {M_COLD, M_METAL, M_HOOVER}},
    {"TRANCE", 134, 142, K_FOUR, {1, 1}, {M_PSY, M_REESE, M_EBM}, {M_ACID, M_ZAP, M_METAL}, {M_HYPER, M_HYPER, M_STAB}, {M_COLD, M_COLD, M_HOOVER}},
    {"PSYTRANCE", 142, 150, K_FOUR, {5, 2}, {M_PSY, M_PSY, M_PSY}, {M_ACID, M_ZAP, M_ACID}, {M_METAL, M_HYPER, M_STAB}, {M_COLD, M_ZAP, M_HOOVER}},
    {"DRUM N BASS", 170, 176, K_BROKEN, {1, 3}, {M_REESE, M_REESE, M_RUMBLE}, {M_METAL, M_HOOVER, M_ZAP}, {M_STAB, M_HYPER, M_STAB}, {M_COLD, M_COLD, M_HYPER}},
    {"EBM", 118, 128, K_FOUR, {1, 2}, {M_EBM, M_EBM, M_PSY}, {M_ACID, M_METAL, M_ZAP}, {M_STAB, M_HYPER, M_STAB}, {M_HOOVER, M_COLD, M_COLD}},
    {"POST PUNK", 138, 158, K_ROCK, {1, 3}, {M_PUNK, M_PUNK, M_EBM}, {M_METAL, M_PUNK, M_ZAP}, {M_STAB, M_HYPER, M_COLD}, {M_COLD, M_COLD, M_HOOVER}},
    {"DARK ACID", 130, 142, K_FOUR, {2, 4}, {M_ACID, M_RUMBLE, M_REESE}, {M_ACID, M_HOOVER, M_ZAP}, {M_STAB, M_METAL, M_STAB}, {M_COLD, M_METAL, M_RUMBLE}}};
static const char *const SONGS[16] = {"NOCHE", "RITUAL", "CEMENTO", "SOMBRA", "BUNKER", "NIEBLA", "VERTIGO", "CENIZA", "TUNEL", "FIEBRE", "ECLIPSE", "ABISMO", "NEON", "ACERO", "SUBSUELO", "TRANCE"};
static uint8_t style_now = 255;
static uint32_t ri(uint32_t n) { return (uint32_t)(rand01() * (float)n) % n; }
static int maybe(float p) { return rand01() < p; }
static int32_t deg(int32_t d, int32_t base)  /* the d-th note of the scale, from the root at or above base */
{
    int32_t o = 0, r = base + ((int32_t)g.root - base % 12 + 12) % 12;
    uint32_t sc = g.scale ? g.scale : 1u; int32_t n = SC_N[sc];      /* (no scale: as if it were minor) */
    while (d < 0) { d += n; o--; }
    return clamp(r + 12 * (o + d / n) + SC[sc][d % n], 12, 108);
}
static void drum_mask(uint32_t pt, uint32_t t, uint32_t mask, uint32_t v0, uint32_t v1)      /* v0 on the steps that fall with the beat, v1 off it */
{
    uint32_t s; for (s = 0; s < PG16; s++) if (mask >> s & 1u) st(pt, t, s, 36, -1, -1, -1, (int)(s & 3u ? v1 : v0) + (int)ri(9) - 4, 1, 0);
}
static void song_bass(uint32_t pt, uint32_t kind, const uint8_t *ch)      /* 32 steps, a chord every 8 */
{
    static const uint16_t EV[3] = {0x5555u, 0xDDDDu, 0x7575u};
    uint32_t s, m = MACH(0), how = m == M_PSY || m == M_RUMBLE ? 0u : m == M_REESE ? 1u : m == M_ACID ? 2u : 3u, gap = maybe(0.35f) ? 1u : 0u, mask = kind == K_ROCK && maybe(0.6f) ? EV[0] : EV[ri(3)];
    uint32_t long_[2]; float den = 0.6f + 0.25f * rand01();
    long_[0] = ri(3); long_[1] = ri(3);
    for (s = 0; s < 32u; s++) {
        int32_t d = ch[s / 8u]; uint32_t q = s & 7u, b = s & 3u;
        if (how == 0) { if (b && !(gap && b == 1u)) st(pt, 0, s, deg(d, 28) + (maybe(0.06f) ? 12 : 0), -1, -1, -1, b == 2u ? 112 : 92, 1, 0); }           /* rolling between the kicks */
        else if (how == 1u) {                                                                                                                    /* long, then an answer */
            uint32_t w = long_[s / 8u & 1u];
            if (!q) st(pt, 0, s, deg(d, 28), -1, -1, -1, 120, w == 2u ? 5 : 3, 0);
            else if ((w == 0 && (q == 3u || q == 6u)) || (w == 1u && q == 6u) || (w == 2u && (q == 5u || q == 7u))) st(pt, 0, s, deg(maybe(0.3f) ? d + (maybe(0.5f) ? 2 : 4) : d, 28), -1, -1, -1, 96, q == 6u ? 2 : 1, q != 3u);
        } else if (how == 2u) { if (!q || maybe(den)) st(pt, 0, s, deg(d + (maybe(0.2f) ? 2 : 0), 28) + (q && maybe(0.25f) ? 12 : 0), -1, -1, -1, b == 2u ? 118 : 86, 1, q && maybe(0.25f)); }
        else if (mask >> (s & 15u) & 1u) st(pt, 0, s, deg(d, 28) + (kind == K_FOUR && b == 2u && gap ? 12 : 0), -1, -1, -1, b ? 96 : 118, kind == K_ROCK ? 2 : 1, 0);
    }
    if (how > 1u || maybe(0.5f)) { step_t *x = &sq[pt][0][31]; if (x->on) x->note[0] = (int8_t)deg(ch[0] + 1, 28); }      /* back to the top */
}
static void song_lead(uint32_t pt)           /* a motif of eight steps: a, a, b, a with a tail */
{
    int8_t mo_[2][8]; uint32_t i, k, half = maybe(0.3f); int32_t d = (int32_t)(ri(3) * 2u); float den = 0.42f + 0.36f * rand01();
    for (k = 0; k < 2u; k++) for (i = 0; i < 8u; i++) {
        if ((i || k) && (!maybe(den) || (half && i & 1u))) { mo_[k][i] = -1; continue; }
        mo_[k][i] = (int8_t)d; d += maybe(0.25f) ? 0 : (int32_t)ri(5) - 2; if (d < 0) d = 1; if (d > 9) d = 7; if (maybe(0.12f)) d = d > 4 ? d - 4 : d + 3;
    }
    for (i = 0; i < 32u; i++) {
        uint32_t bar = i / 8u; int32_t n = mo_[bar == 2u ? 1 : 0][i & 7u];
        if (bar == 3u && i >= 28u && maybe(0.5f)) n = (int32_t)ri(8);
        if (n >= 0) st(pt, 1, i, deg(n, 45), -1, -1, -1, i % 3u == 2u ? 118 : 82, 1 + (int)(half && maybe(0.5f)), i && maybe(0.18f));
    }
}
static void song_chords(uint32_t pt, uint32_t t, const uint8_t *ch, uint32_t mask, uint32_t len)
{
    uint32_t s, one = mono(t);
    for (s = 0; s < 32u; s++) if (mask >> (s & 15u) & 1u) {
        int32_t d = ch[s / 8u], lo = one ? 45 : 50;
        if (one) st(pt, t, s, deg(d, lo), -1, -1, -1, s & 3u ? 84 : 108, (int)len, 0);
        else st(pt, t, s, deg(d, lo), deg(d + 2, lo), deg(d + 4, lo), t == 3u ? deg(d + 7, lo) : -1, s & 3u ? 84 : 106, (int)len, 0);
    }
}
static uint32_t choose(const uint8_t *from, uint32_t used)      /* one of three, not one already playing if it can be helped */
{
    uint32_t i, m = from[ri(3)]; for (i = 0; i < 6u && used >> m & 1u; i++) m = from[ri(3)]; return m;
}
static const uint8_t PROG[10][4] = {{0, 0, 0, 0}, {0, 0, 5, 6}, {0, 5, 3, 6}, {0, 0, 5, 5}, {0, 3, 5, 6}, {0, 0, 3, 4}, {0, 6, 5, 6}, {0, 0, 1, 0}, {0, 2, 5, 6}, {0, 0, 0, 5}};
static const uint16_t STABS[7] = {0x4444u, 0x9249u, 0x4924u, 0x0410u, 0x2448u, 0x1111u << 2, 0x0808u}, HATS[5] = {0x4444u, 0xFFFFu, 0x5555u, 0xEEEEu, 0x4644u};
static const uint16_t KB[4] = {0x0401u, 0x0481u, 0x0405u, 0x0C01u}, KR[4] = {0x0501u, 0x0141u, 0x0541u, 0x0101u}, GH[5] = {0x0000u, 0x8000u, 0x4800u, 0x0280u, 0x8080u};
/* one drum's part. The masks are the beat's, so that the drums agree whichever track each is on */
typedef struct { uint32_t kind, kick, hat, ghost, tom, perc, clap; } beat_t;
static void beat_make(beat_t *b, uint32_t kind)
{
    static const uint16_t TM[6] = {0xC000u, 0xC480u, 0xE000u, 0x4800u, 0xD008u, 0x2480u}, PC[7] = {0x2449u, 0x9248u, 0x4924u, 0x0A44u, 0x4448u, 0x2412u, 0x8808u};
    uint32_t t;
    b->kind = kind;
    b->kick = kind == K_FOUR ? 0x1111u | (maybe(0.2f) ? 0x8000u : 0u) : kind == K_BROKEN ? KB[ri(4)] : KR[ri(4)];
    b->hat = kind == K_FOUR ? HATS[ri(5)] : kind == K_BROKEN ? (maybe(0.5f) ? 0x5555u : 0xFFFFu) : (maybe(0.7f) ? 0x5555u : 0x1111u);
    b->ghost = GH[ri(5)]; b->tom = TM[ri(6)]; b->perc = PC[ri(7)]; b->clap = 0;
    for (t = 0; t < NT; t++) if (MACH(t) == M_CLAP) b->clap = 1;
}
static void drum_part(uint32_t pt, uint32_t t, const beat_t *b, int busy)
{
    static const int8_t TN[5] = {40, 38, 36, 33, 31};
    uint32_t s, k = 0, m = MACH(t), four = b->kind == K_FOUR;
    if (m == M_KICK) drum_mask(pt, t, b->kick, 120, 104);
    else if (m == M_SNARE) {
        if (four && b->clap) drum_mask(pt, t, b->ghost, 60, 58);
        else { drum_mask(pt, t, 0x1010u, 120, 100); for (s = 0; s < PG16; s++) if (b->ghost >> s & 1u && !sq[pt][t][s].on) st(pt, t, s, 36, -1, -1, -1, 46, 1, 0); }
    } else if (m == M_CLAP) { if (four) drum_mask(pt, t, 0x1010u, 108, 90); else if (b->kind == K_BROKEN && maybe(0.4f)) drum_mask(pt, t, 0x1000u, 84, 84); }
    else if (m == M_HAT) { drum_mask(pt, t, busy ? b->hat | 0x4444u | (maybe(0.5f) ? 0xAAAAu : 0u) : b->hat, 74, 96); if (maybe(0.3f)) sq[pt][t][PG16 - 2u].rep = 2; }
    else if (m == M_TOM) { k = ri(2); for (s = 0; s < PG16; s++) if (b->tom >> s & 1u) st(pt, t, s, TN[k++ % 5u], -1, -1, -1, 84 + (int)ri(24), 1, 0); }
    else for (s = 0; s < PG16; s++) if (b->perc >> s & 1u) st(pt, t, s, maybe(0.25f) ? 41 : 36, -1, -1, -1, s & 3u ? 70 + (int)ri(14) : 100, 1, 0);
}
/* a track of the last four with a synth on it. A machine that holds chords is a cloud behind the rest; one that does not
 * answers the lead, higher, where the lead leaves room */
static void song_extra(uint32_t pt, uint32_t t, const uint8_t *ch)
{
    static const uint16_t FAR[5] = {0x0100u, 0x0001u, 0x1000u, 0x0410u, 0x0040u}; uint32_t i;
    if (!mono(t)) { song_chords(pt, t, ch, FAR[ri(5)], 4u + ri(5)); return; }
    for (i = 0; i < 16u; i++) if (!sq[pt][1][i].on && (i & 3u) && maybe(0.3f)) { int d = 7 + (int)ri(6); st(pt, t, i, deg(d, bass(t) ? 28 : 45), -1, -1, -1, 58 + (int)ri(34), 1, 0); if (maybe(0.12f)) sq[pt][t][i].rep = 2; if (maybe(0.75f)) sq[pt][t][i + 16u] = sq[pt][t][i]; }
}
static void step_blank(uint32_t pt, uint32_t t) { uint32_t s; for (s = 0; s < NS; s++) { step_t *q = &sq[pt][t][s]; q->on = q->slide = q->tone = q->move = 0; q->rep = 1; q->chance = 127; } }
/* GLO and SEQ: the pattern being heard, written again for every machine. The sounds, the tempo and the scale stay */
static void song_beat(void)
{
    uint32_t t, s, pt = g.pat, kind = g.bpm >= 160u ? (maybe(0.85f) ? K_BROKEN : K_ROCK) : maybe(0.55f) ? K_FOUR : maybe(0.55f) ? K_BROKEN : K_ROCK; const uint8_t *ch = PROG[ri(10)]; beat_t b;
    base_all();                              /* what GLO and SEL bring back */
    beat_make(&b, kind);
    for (t = 0; t < NT; t++) {
        seq_release(t); step_blank(pt, t); g.len[pt][t] = 32;
        if (drum(t)) {
            drum_part(pt, t, &b, maybe(0.4f));
            for (s = 0; s < PG16; s++) sq[pt][t][s + PG16] = sq[pt][t][s];
            if (MACH(t) != M_KICK && maybe(0.6f)) for (s = 28; s < 32u; s++) if (maybe(0.45f)) { st(pt, t, s, sq[pt][t][s].on ? sq[pt][t][s].note[0] : 36, -1, -1, -1, 60 + (int)(s - 28u) * 16, 1, 0); if (maybe(0.2f)) sq[pt][t][s].rep = 2; }      /* the second bar ends in a fill */
        } else if (t == 0) song_bass(pt, kind, ch);
        else if (t == 1u) song_lead(pt);
        else if (t == 2u) song_chords(pt, 2, ch, STABS[ri(7)], maybe(0.25f) ? 3 : 1);
        else if (t >= 8u) song_extra(pt, t, ch);
        else song_chords(pt, 3, ch, maybe(0.5f) ? 0x0101u : maybe(0.5f) ? 0x0001u : 0x0091u, 8);
    }
    unsaved = 1;
}
/* GLO and ARP: the same notes, played with more of a groove: accents, notes that come early, ghosts, rolls, and swing. Again:
 * another groove of the same pattern, never one on top of the other */
static void song_groove(void)
{
    static const uint8_t AC[4][16] = {{127, 54, 84, 66, 104, 50, 98, 74, 118, 54, 84, 90, 104, 62, 112, 70}, {118, 60, 104, 72, 92, 66, 127, 58, 100, 78, 108, 60, 90, 72, 122, 84},
                                      {127, 72, 58, 112, 66, 60, 118, 70, 88, 104, 60, 74, 120, 58, 96, 82}, {112, 48, 120, 64, 108, 52, 124, 60, 112, 50, 118, 80, 104, 66, 127, 90}};
    uint32_t t, i, pt = g.pat, len, w = ri(4);
    if (!grooved) base_all();
    g.swing = (uint8_t)(10u + ri(38));
    for (t = 0; t < NT; t++) {
        uint32_t m = MACH(t), last = 0, any = 0, pick = maybe(0.7f) ? w : ri(4); float gh = m == M_HAT ? 0.30f : m == M_KICK ? 0.0f : m == M_CLAP ? 0.05f : 0.15f;
        step_t *q = sq[pt][t];
        memcpy(q, base[t], sizeof base[t]); len = g.len[pt][t] = blen[t];
        for (i = 0; i < len; i++) if (q[i].on) { last = i; any = 1; }
        if (!any) continue;
        for (i = 0; i < len; i++) {
            uint32_t a = AC[pick][i & 15u];
            if (q[i].on) {
                last = i; if (m == M_KICK) continue;
                q[i].vel = (uint8_t)clamp(((int32_t)q[i].vel + 2 * (int32_t)a) / 3 + (int32_t)ri(11) - 5, 30, 127);
                if (drum(t)) { if ((i & 15u) > 9u && maybe(0.12f)) q[i].rep = (uint8_t)(2u + ri(2)); }
                else if (i && (i & 7u) && !(i & 1u) && !q[i - 1u].on && maybe(0.3f)) { q[i - 1u] = q[i]; q[i].on = 0; }       /* early, across the beat */
                else if (mono(t)) { if (maybe(0.18f)) q[i].slide = 1; if (maybe(0.1f)) q[i].rep = 2; }
            } else if (drum(t)) {
                if (i & 1u ? maybe(gh) : maybe(gh * 0.4f)) { q[i] = q[last]; q[i].on = 1; q[i].rep = 1; q[i].len = 1; q[i].vel = (uint8_t)(34u + ri(26)); q[i].chance = (uint8_t)(80u + ri(48)); }
                else if (m == M_KICK && (i & 15u) == 14u && maybe(0.25f)) { q[i] = q[last]; q[i].vel = 84; }
            } else if (mono(t) && (i & 1u) && maybe(0.12f)) { q[i] = q[last]; q[i].len = 1; q[i].rep = 1; q[i].slide = 0; q[i].vel = (uint8_t)(52u + ri(24)); }
        }
    }
    grooved = 1; unsaved = 1;
}
static void song_undo(void)                  /* GLO and SEL: as it was before the last of those; again, back to it */
{
    uint32_t t, i; uint8_t w;
    for (t = 0; t < NT; t++) { seq_release(t); for (i = 0; i < NS; i++) { step_t x = sq[g.pat][t][i]; sq[g.pat][t][i] = base[t][i]; base[t][i] = x; } w = g.len[g.pat][t]; g.len[g.pat][t] = blen[t]; blen[t] = w; }
    w = g.swing; g.swing = bswing; bswing = w; grooved = 0; unsaved = 1;
}
static void song_random(void)
{
    static const uint8_t LV[NT] = {84, 60, 70, 64, 104, 74, 74, 62, 66, 58, 44, 42};
    const uint8_t *ch; uint32_t t, k, s, sty, used = 0, kind, stab, was = playing; beat_t b;
    hush = 1; playing = 0; app_panic();
    song_defaults();                         /* the machines clean, every step as it starts */
    for (k = 0; k < NPAT; k++) for (t = 0; t < NT; t++) for (s = 0; s < NS; s++) { sq[k][t][s].on = 0; sq[k][t][s].rep = 1; }
    sty = ri(NSTYLE); if (sty == style_now) sty = (sty + 1u + ri(NSTYLE - 1u)) % NSTYLE;      /* never the same style twice running */
    style_now = (uint8_t)sty; kind = STYLE[sty].kind;
    g.bpm = (uint8_t)(STYLE[sty].lo + ri((uint32_t)(STYLE[sty].hi - STYLE[sty].lo) + 1u)); g.scale = STYLE[sty].scale[ri(2)]; g.root = (uint8_t)ri(12); g.swing = maybe(0.25f) ? (uint8_t)(8u + ri(24)) : 0;
    txt(g.name, SONGS[ri(16)]);
    for (t = 0; t < NT; t++) {
        k = t == 0 ? choose(STYLE[sty].bass, used) : t == 1u ? choose(STYLE[sty].lead, used) : t == 2u ? choose(STYLE[sty].chord, used) : t == 3u ? choose(STYLE[sty].pad, used) : t < 8u ? M_KICK + t - 4u : t == 8u ? M_TOM : t == 9u ? M_PERC : t == 10u ? choose(STYLE[sty].lead, used) : choose(STYLE[sty].pad, used);
        used |= 1u << k; g.mach[t] = (uint8_t)k; flat(t); preset_load(t, ri(NPRE)); g.level[t] = LV[t];
        if (!drum(t) && kind == K_FOUR && t != 1u && g.p[t][PG_FX][3] < 50u) g.p[t][PG_FX][3] = (uint8_t)(50u + ri(50));       /* they breathe with the kick */
        if (t < 3u || t > 9u) for (k = 0; k < NPAT; k++) g.len[k][t] = 32;
    }
    for (k = 0; k < NPAT; k++) g.len[k][3] = 32;
    if (!mono(3) && g.p[3][PG_ENV][2] < 60u) g.p[3][PG_ENV][2] = 90;       /* a pad holds */
    ch = PROG[ri(10)];
    beat_make(&b, kind);
    stab = STABS[ri(7)];
    /* A: all of it. B: the same ground, another lead, busier hats. C: without the kick, to come back from. D stays empty */
    song_bass(0, kind, ch); memcpy(sq[1][0], sq[0][0], sizeof sq[0][0]);
    song_lead(0); song_lead(1); memcpy(sq[2][1], sq[0][1], sizeof sq[0][1]);
    song_chords(0, 2, ch, stab, stab == 0x0808u ? 3 : 1); song_chords(1, 2, ch, STABS[ri(7)], 1);
    for (k = 0; k < 3u; k++) song_chords(k, 3, ch, k == 2u || maybe(0.5f) ? 0x0101u : 0x0001u, 8);
    for (k = 0; k < 3u; k++) for (t = NSY; t < NT; t++) {      /* the last four come in with B; A has only the light ones, C all but the kick */
        if (!drum(t)) { if (k || t == 11u) song_extra(k, t, ch); }
        else if ((k < 2u || MACH(t) != M_KICK) && (k || t != 8u)) drum_part(k, t, &b, k == 1u);
    }
    for (t = 0; t < NT; t++) { track_t *q = &tk[t]; for (s = 0; s < 4u; s++) q->snote[s] = -1; q->pos = -1; q->roll_n = 0; q->dt = -1.0f; q->tone = q->move = -1.0f; }
    slot = -1; base_all(); undo_m = -1; unsaved = 0;
    if (was && !ext_clock) start_req = 1; else playing = (uint8_t)was;
    hush = 0;
}
void app_init(void)
{
    uint32_t m, i, w[4] = {0, 0, 0, 0};
    memset(sq, 0, sizeof sq); memset(dly, 0, sizeof dly); memset(rv, 0, sizeof rv); memset(strl, 0, sizeof strl); memset(ens, 0, sizeof ens); memset(widl, 0, sizeof widl);      /* the pool comes as the last firmware left it: anything at all */
    tables();
    (void)plat_cpu2_set(1);                  /* the second core, if this FM-1 lends it: every path works without */
    for (m = 0; m < NT; m++) { tk[m].rn = 77777u * (m + 1u); tk[m].pos = -1; tk[m].dt = -1.0f; tk[m].tone = tk[m].move = -1.0f; for (i = 0; i < 4u; i++) tk[m].snote[i] = -1; }
    if (plat_store_load(OBJ_SETTINGS, w, sizeof w) < 8 || w[0] != MAGIC8) w[1] = w[2] = 0;
    last = (int8_t)(w[1] <= NPROJ ? (int32_t)w[1] - 1 : -1); if ((w[3] & 0xFF00u) == 0x5A00u) { cfg_start = (uint8_t)((w[3] & 15u) % 3u); cfg_glow = w[3] >> 4 & 1u; }
    boots = w[2] + 1u; rnd = rnd_at(boots ^ rnd) | 1u; for (i = 0; i < 8u; i++) (void)rand01();
    song_random();                           /* a new one, unless START says otherwise */
    if (cfg_start == 1u) song_blank(); else if (cfg_start == 2u && last >= 0 && proj((uint32_t)last)) (void)proj_load((uint32_t)last);
    base_all(); unsaved = 0;
}

/* --------------------------------------------------------------- screen --- */
#define INTRO_MS 4500u
#define GLO_MS 1300u                         /* GLO held for another song; until then its page of gestures shows */
#define C_UI RGB(158, 157, 163)               /* the interface: white at 62 %, so that the values (pure white) stand out */
#define C_INK RGB(8, 8, 8)                    /* on white: not quite black, which the glow would tint */
#define C_NAME RGB(168, 85, 255)              /* the name, in the intro only */
#define C_HOT RGB(255, 44, 44)                /* recording, silenced, and what cannot be undone */
static struct {
    uint32_t keys, btn, last, seq_t, hot_t[4], bpm_t, ask_t, name_t, msg_t, vary_t, intro_t, sel_t, rec_t, hint_t, glo_t, glo_ask, blank_ask, hint_h, busy_t;
    uint8_t page, seq_page, pslot, cursor, ask;
    uint8_t boot_kept, glo_long, rec_long, held_used, seq_long, sel_long, back, intro, rec_n;
    int8_t sel, oct, rec_step;
    int32_t held, rec_key;                   /* the step held on SEQ, -1 none; the key being recorded live */
    uint32_t rec_tick;
    float t, lev, lv, cut, beat, hot[4], lane[NT], k[8], x[4], y[4], ph, roll, fl;
    char msg[16]; uint32_t odd; } ui;

/* neon on black: saturated and bright, a hue for each machine */
static uint16_t MCM(uint32_t m)
{
    static const uint16_t C[NMACH] = {RGB(255, 80, 16), RGB(120, 255, 30), RGB(255, 150, 0), RGB(255, 24, 104), RGB(255, 60, 220), RGB(124, 104, 255), RGB(20, 140, 255), RGB(0, 255, 112), RGB(190, 50, 255), RGB(0, 228, 255), RGB(168, 204, 255), RGB(255, 232, 0), RGB(255, 246, 226), RGB(0, 255, 214), RGB(255, 120, 255), RGB(204, 255, 0), RGB(255, 112, 0), RGB(80, 120, 255)};
    return C[m];
}
static uint16_t MC(uint32_t t) { return MCM(MACH(t)); }
static uint16_t shade(uint16_t c, float k)           /* c towards black */
{
    int32_t a = clamp((int32_t)(k * 32.0f), 0, 32);
    return (uint16_t)((((c >> 11) * a / 32) << 11) | ((((c >> 5) & 63) * a / 32) << 5) | ((c & 31) * a / 32));
}
/* the display face: capitals of 3 x 5 blocks */
static uint32_t block(char c)
{
    static const uint16_t D[10] = {075557, 022222, 071747, 071717, 055711, 074717, 074757, 071111, 075757, 075717};
    static const uint16_t A[26] = {075755, 065656, 074447, 065556, 074647, 074644, 074557, 055755, 072227, 011157, 055655, 044447, 057755,
                                   075555, 075557, 075744, 075571, 075655, 074717, 072222, 055557, 055552, 055775, 055255, 055722, 071247};
    return c >= '0' && c <= '9' ? D[c - '0'] : c >= 'A' && c <= 'Z' ? A[c - 'A'] : c == '/' ? 011244 : c == '<' ? 012421 : c == '>' ? 042124 : c == '-' ? 000700 : c == '#' ? 057575 : c == '+' ? 002720 : 0;
}
static int32_t big_w(const char *s, int32_t u) { int32_t w = 0; for (; *s; s++) w += u * 4; return w - u; }
static void big(int32_t x, int32_t y, const char *s, int32_t u, uint16_t c)
{
    int32_t i;
    for (; *s; s++, x += u * 4) {
        uint32_t b = block(*s);
        for (i = 0; i < 15; i++) if (b >> (14 - i) & 1u) cv_rect(x + i % 3 * u, y + i / 3 * u, u, u, c);
    }
}
static void num(int32_t n, char *b)
{
    char t[8]; int k = 0;
    if (n < 0) { *b++ = '-'; n = -n; }
    do t[k++] = (char)('0' + n % 10); while (n /= 10);
    while (k) *b++ = t[--k];
    *b = 0;
}
/* The machines' pictures. Each is moved by its own four knobs, as well as by its sound: KT, KS, KM and KD are TONE, SHAPE,
 * MOVE and DIRT, on their way to where they were turned; ui.lv is how loud it is (and lifts a little while a knob turns, so
 * that the change shows with nothing playing); ui.ph runs faster as MOVE opens. DIRT breaks every one of them up. */
#define KT ui.k[0]
#define KS ui.k[1]
#define KM ui.k[2]
#define KD ui.k[3]
static float hash1(int32_t n);
static float jit(int32_t n) { return hash1(n) - 0.5f; }
static void seg(int32_t x, int32_t y, int32_t w, int32_t h, uint16_t c, int32_t seed)      /* a column, whole or in pieces */
{
    int32_t s, k, a = 0, hh;
    if (KD < 0.05f) { cv_rect(x, y, w, h, c); return; }
    s = 22 - (int32_t)(15.0f * KD);
    for (k = 0; a < h; a += s, k++) { hh = s - 1 - (int32_t)(3.0f * KD); if (hh > h - a) hh = h - a; cv_rect(x + (int32_t)(jit(seed * 17 + k) * KD * 12.0f), y + a, w, hh, c); }
}
static void slab(int32_t x, int32_t y, int32_t w, int32_t h, uint16_t c, int32_t seed)     /* the same, lying down */
{
    int32_t s, k, a = 0, ww;
    if (KD < 0.05f) { cv_rect(x, y, w, h, c); return; }
    s = 34 - (int32_t)(22.0f * KD);
    for (k = 0; a < w; a += s, k++) { ww = s - 1 - (int32_t)(4.0f * KD); if (ww > w - a) ww = w - a; cv_rect(x + a, y + (int32_t)(jit(seed * 13 + k) * KD * 12.0f), ww, h, c); }
}
static void pic_reese(uint16_t c)            /* bars beating as the two saws do. SHAPE: how many beats; TONE: their size; MOVE: they snake */
{
    int32_t i;
    for (i = 0; i < 40; i++) {
        float x = (float)i / 39.0f, a = fm_fabsf(fm_sin_turns(x * (0.5f + KS * 3.6f) + ui.beat)), b = fm_sin_turns(x * 1.5f + ui.t * 0.05f);
        int32_t hh = (int32_t)((0.14f + 0.86f * ui.lv) * (0.3f + 0.7f * a) * (0.6f + 0.4f * b * b) * (34.0f + 40.0f * KT)) + 1, w = 1 + (int32_t)(4.4f * a * (0.3f + 0.7f * KT));
        int32_t y = 119 + (int32_t)(KM * (70.0f - (float)hh) * 0.7f * fm_sin_turns(x * 1.1f + ui.ph * 0.25f));
        seg(i * 6 + 3 - w / 2, y - hh, w, 2 * hh, shade(c, 0.35f + 0.65f * a), i);
    }
}
static void pic_acid(uint16_t c)             /* the filter itself. TONE: where it is; SHAPE: its peak; MOVE: how far it is thrown; DIRT: clipped */
{
    float fc = fm_clampf((ui.cut - 0.5f) / 9.5f, 0.05f, 0.95f), am = 146.0f * (0.35f + 0.65f * fm_minf(1.0f, ui.lv * 1.3f)), top = 0.97f - 0.4f * KD;
    int32_t i, j, h; uint32_t f = (uint32_t)(ui.t * 20.0f);
    for (i = 0; i < 48; i++) for (j = KM > 0.05f ? 3 : 0; j >= 0; j--) {
        float x = (float)i / 47.0f, d = (x - fc - (float)j * 0.1f * KM) * 11.0f, y = (d < 0.0f ? 0.42f : 0.42f / (1.0f + d * d * 1.6f)) + KS * 0.52f / (1.0f + d * d * 9.0f);
        if (KD > 0.05f) { y *= 1.0f + 0.5f * KD; y += jit(i * 7 + (int32_t)f * 3) * KD * 0.07f; }
        h = 2 + (int32_t)(fm_clampf(y, 0.0f, top) * am);
        if (j) { cv_rect(i * 5 + 1, 191 - h, 2, 2, shade(c, 0.5f - 0.11f * (float)j)); continue; }
        cv_rect(i * 5, 190 - h, 4, h, shade(c, 0.16f)); cv_rect(i * 5, 190 - h, 4, 4, c);
    }
}
static void pic_hyper(uint16_t c)            /* seven saws leaving one point. SHAPE: opens the fan; TONE: how far they shine; MOVE: they wave, faster */
{
    static const float D[7] = {-1.0f, -0.6f, -0.3f, 0.0f, 0.3f, 0.6f, 1.0f};
    float sp = 5.0f + KS * 63.0f, far = 0.4f + 0.7f * KT;
    int32_t j, i;
    for (j = 0; j < 7; j++)
        for (i = 2; i < 30; i++) {
            float x = (float)i / 30.0f, w = fm_sin_turns(x * 1.6f - ui.ph * (0.4f + 0.07f * (float)j) + (float)j * 0.21f + 900.0f), k = 0.24f + (0.25f + 0.7f * ui.lv) * (w > 0.0f ? w : 0.0f);
            float yy = D[j] * sp * x * (0.55f + 0.6f * x) + KM * 13.0f * x * fm_sin_turns(x * 0.9f - ui.ph * 0.2f + (float)j * 0.09f + 900.0f);
            int32_t y, s;
            if (x > far) k *= fm_maxf(0.0f, 1.0f - (x - far) * 4.0f);
            if (k < 0.05f) continue;
            y = 118 + (int32_t)(yy + (KD > 0.05f ? jit(j * 41 + i) * KD * 14.0f : 0.0f)); s = 2 + (int32_t)(k * (3.0f + 3.0f * KD));
            y = clamp(y, 50, 190);
            cv_rect(120 + i * 4 - s / 2, y - s / 2, 4, s, shade(c, k)); cv_rect(120 - i * 4 - s / 2, y - s / 2, 4, s, shade(c, k));
        }
}
static void pic_void(uint16_t c)             /* a field pushed away from a hole. TONE: its size; SHAPE: from round to square; MOVE: the wave across it */
{
    float R = 8.0f + 20.0f * KT + (20.0f + 26.0f * KT) * ui.lv;
    int32_t i, j;
    for (j = 0; j < 12; j++)
        for (i = 0; i < 19; i++) {
            float x = (float)(i * 13 + 3) - 120.0f, y = (float)(j * 13 + 3) - 74.0f, d = fm_sqrtf(x * x + y * y), q = fm_maxf(fm_fabsf(x), fm_fabsf(y) * 1.15f), e, w, k;
            int32_t s, dx = 0, dy = 0;
            d += (q - d) * KS; e = (d - R) / 30.0f;
            if (e < 0.0f) continue;
            w = fm_sin_turns(d * 0.012f - ui.ph * 0.2f + x * 0.004f * KM + 900.0f) * 0.5f + 0.5f;
            k = 1.0f / (1.0f + e * e) + w * (0.1f + 0.45f * KM) * (0.4f + ui.lv);
            if (KD > 0.05f) { dx = (int32_t)(jit(i * 31 + j) * KD * 14.0f); dy = (int32_t)(jit(i + j * 57) * KD * 14.0f); k *= 1.0f - KD * 0.8f * hash1(i * 5 + j * 11); }
            s = clamp(1 + (int32_t)(k * 9.0f), 1, 12);
            cv_rect(i * 13 + 4 - s / 2 + dx, clamp(118 + (int32_t)y - s / 2 + dy, 47, 188), s, s, shade(c, 0.22f + 0.78f * k));
        }
}
static void pic_psy(uint16_t c)              /* a tunnel. TONE: how deep; SHAPE: from flat to square; MOVE: it bends; DIRT: only the corners stay */
{
    float a = ui.roll - fm_floorf(ui.roll), rt = 0.3f + 0.7f * KS, k, kk; int32_t i, r, rh, w, x, y, l; uint16_t q;
    for (i = 0; i < 8; i++) {
        k = ((float)i + a) / 8.0f; kk = k * k; kk = kk + (k - kk) * KT * 0.8f;
        r = (int32_t)(kk * 122.0f) + 3; rh = clamp((int32_t)((float)r * rt), 2, 70); w = 1 + (int32_t)(k * 5.0f * (0.4f + ui.lv)); q = shade(c, 0.2f + 0.8f * k);
        x = 120 + (int32_t)(KM * (1.0f - k) * 58.0f * fm_sin_turns(ui.ph * 0.12f)); y = 119 + (int32_t)(KM * (1.0f - k) * 34.0f * fm_sin_turns(ui.ph * 0.17f + 0.2f));
        l = KD < 0.05f ? r : (int32_t)((float)r * (1.0f - 0.75f * KD));
        cv_rect(x - r, y - rh, l, w, q); cv_rect(x + r - l, y - rh, l, w, q); cv_rect(x - r, y + rh - w, l, w, q); cv_rect(x + r - l, y + rh - w, l, w, q);
        l = l * rh / r;
        cv_rect(x - r, y - rh, w, l, q); cv_rect(x - r, y + rh - l, w, l, q); cv_rect(x + r - w, y - rh, w, l, q); cv_rect(x + r - w, y + rh - l, w, l, q);
    }
}
static void pic_ebm(uint16_t c)              /* pistons. TONE: their stroke; SHAPE: from blocks to rods; MOVE: they stop agreeing */
{
    int32_t i, h, w = 25 - (int32_t)(KS * 19.0f);
    for (i = 0; i < 8; i++) {
        float o = 0.5f + 0.5f * fm_sin_turns((float)i * 0.29f + ui.ph * 0.3f), up = i & 1 ? 1.0f - ui.lv : ui.lv; up += (o - up) * KM * 0.75f;
        h = 12 + (int32_t)(up * (46.0f + 78.0f * KT));
        cv_rect(i * 30 + 3, 50, 24, 138, shade(c, 0.12f)); seg(i * 30 + 3 + (24 - w) / 2, i & 1 ? 50 : 188 - h, w, h, shade(c, i & 1 ? 0.5f : 1.0f), i);
    }
}
static void pic_punk(uint16_t c)             /* four strings. TONE: how they bend; SHAPE: how thick; MOVE: the chorus, twice more beside each */
{
    int32_t s, i, g_, on = tk[g.trk].v[0].note & 3, th = 1 + (int32_t)(KS * 6.0f), n = KM > 0.05f ? 3 : 1;
    for (s = 0; s < 4; s++) for (i = 0; i < 80; i++) {
        float x = (float)i / 79.0f, e = fm_sin_turns(x * 0.5f), a = (e + (fm_sin_turns(x * 1.5f) * 1.2f - e) * KT) * fm_sin_turns(ui.t * 7.0f + x + (float)s * 0.3f) * ui.lv * (s == on ? 25.0f : 4.0f);
        if (KD > 0.05f) a += jit(i + s * 97 + (int32_t)(ui.t * 15.0f) * 7) * KD * 12.0f * (0.3f + ui.lv);
        for (g_ = n - 1; g_ >= 0; g_--) {
            float o = g_ ? (g_ == 1 ? 1.0f : -1.0f) * KM * 11.0f * e * (0.6f + 0.4f * fm_sin_turns(ui.ph * 0.4f + (float)g_ * 0.3f)) : 0.0f;
            cv_rect(i * 3, 66 + s * 34 + (int32_t)(a + o), 3, g_ ? 1 : s == on ? th + 1 : 1 + th / 3, g_ ? shade(c, 0.32f) : s == on ? c : shade(c, 0.45f));
        }
    }
}
static void pic_stab(uint16_t c)             /* the chord, a slab a note. SHAPE: which chord; TONE: how wide; MOVE: they slide apart */
{
    static const uint8_t C[4][4] = {{0, 3, 7, 12}, {0, 3, 7, 10}, {0, 5, 7, 10}, {0, 3, 10, 14}}; const uint8_t *k = C[clamp(g.p[g.trk][0][1] * 4 / 128, 0, 3)]; int32_t i, w = 24 + (int32_t)(ui.lv * (70.0f + 130.0f * KT) + 20.0f * KT), x;
    for (i = 0; i < 4; i++) { x = 120 - w / 2 + (int32_t)(KM * 48.0f * fm_sin_turns((float)i * 0.27f + ui.ph * 0.22f)); cv_rect(8, 176 - k[i] * 8, 224, 1, shade(c, 0.3f)); slab(x, 170 - k[i] * 8, w, 12, shade(c, 1.0f - 0.18f * (float)i), i); }
}
static void pic_hoover(uint16_t c)           /* a vortex. SHAPE: how tightly it winds; TONE: how far it reaches; MOVE: how fast it turns */
{
    int32_t a, i, x, y, z; float sp = 0.15f + 2.0f * KS, sz = 0.55f + 0.5f * KT;
    for (a = 0; a < 3; a++) for (i = 2; i < 34; i++) {
        float r = (float)i * 3.3f, th = (float)a / 3.0f + r * 0.0085f * sp - ui.ph * 0.4f + 900.0f, k = (float)i / 34.0f; r *= sz;
        if (KD > 0.05f) { r += jit(a * 40 + i) * KD * 26.0f; th += jit(a * 71 + i) * KD * 0.05f; }
        x = 120 + (int32_t)(r * 1.05f * fm_sin_turns(th + 0.25f)); y = 118 + (int32_t)(r * 0.62f * fm_sin_turns(th)); z = 2 + (int32_t)(k * 9.0f * (0.35f + 0.65f * ui.lv)); cv_rect(x - z / 2, clamp(y - z / 2, 47, 186), z, z, shade(c, 1.0f - 0.7f * k * (1.0f - ui.lv)));
    }
}
static void pic_cold(uint16_t c)             /* curtains of light. TONE: how low they hang; SHAPE: how many folds (the vowel); MOVE: how they sway */
{
    int32_t i, h; float fr = 0.6f + 3.4f * KS, sw = 0.25f + 0.95f * KM;
    for (i = 0; i < 60; i++) {
        float x = (float)i / 60.0f, w = (fm_sin_turns(x * fr + ui.ph * 0.09f) * 0.55f + fm_sin_turns(x * fr * 2.3f - ui.ph * 0.13f + 900.0f) * 0.3f) * sw + 0.2f * hash1(i);
        h = 8 + (int32_t)(fm_clampf(0.55f + 0.45f * w, 0.05f, 1.1f) * (14.0f + 34.0f * KT + (44.0f + 34.0f * KT) * ui.lv)); seg(i * 4 + 1, 52, 2, h, shade(c, fm_clampf(0.25f + 0.35f * (w + 0.6f), 0.15f, 0.9f)), i); cv_rect(i * 4 + 1, 52 + h, 2, 5, c);
    }
}
static void pic_metal(uint16_t c)            /* the two operators, one against the other. SHAPE: their ratio; MOVE: how hard; TONE: how large */
{
    static const float Q[6] = {1.5f, 2.75f, 3.5f, 5.5f, 7.25f, 9.25f}; float q = Q[clamp(g.p[g.trk][0][1] * 6 / 128, 0, 5)], d = 0.02f + KM * 0.32f + ui.lv * 0.14f, sz = 0.5f + 0.5f * KT; int32_t i;
    int32_t px = 0, py = 0, x, y, o = 1 + (int32_t)(KD * 7.0f);
    for (i = 0; i <= 220; i++) { float a = (float)i / 110.0f, mo = fm_sin_turns(a * q + ui.t * 0.2f) * d, jx = KD > 0.05f ? jit(i) * KD * 12.0f : 0.0f; x = 120 + (int32_t)(fm_sin_turns(a + mo + 4.0f) * 104.0f * sz + jx); y = 118 + (int32_t)(fm_sin_turns(a * 1.5f + 4.25f - mo + ui.t * 0.04f) * 62.0f * sz - jx * 0.5f);
        if (i) { cv_line(px, py, x, y, shade(c, 0.75f)); cv_line(px + o, py, x + o, y, shade(c, o > 1 ? 0.45f : 0.75f)); } if (i % 10 == 0) cv_rect(x - 1, y - 1, 4, 4, C_WHITE); px = x; py = y; }
}
static void pic_zap(uint16_t c)              /* the sine, folded. SHAPE: how many times; TONE: how many cycles; MOVE: it falls across the screen; DIRT: in steps */
{
    float rt = 1.0f + KS * 5.0f, cy = (0.35f + 1.3f * KT) / 40.0f; int32_t i, y, last = 118, st = 1 + (int32_t)(KD * 17.0f), th = 3; float amp = 14.0f + ui.lv * 50.0f;
    for (i = 0; i < 80; i++) { float n = 80.0f - (float)i, x = (float)i * cy + KM * n * n * 0.00042f - ui.t * 0.2f + 300.0f; y = 118 - (int32_t)(fm_sin_turns(fm_sin_turns(x) * rt * 0.25f + 8.0f) * amp) / st * st;
        if (i) cv_rect(i * 3, y < last ? y : last, 3, (y < last ? last - y : y - last) + th, c);
        last = y; }
}
static void ring(float r, uint16_t c, int32_t full, int32_t seed)
{
    int32_t y, w, j;
    for (y = -68; y <= 68; y += 4) { float q = r * r - (float)(y * y); if (q <= 0.0f) continue; w = (int32_t)(fm_sqrtf(q) * 1.5f) / 4 * 4; j = KD > 0.05f ? (int32_t)(jit(seed + y) * KD * 44.0f) : 0;
        if (full) cv_rect(120 - w + j, 118 + y, 2 * w, 3, c); else { cv_rect(120 - w + j, 118 + y, 4, 3, c); cv_rect(116 + w + j, 118 + y, 4, 3, c); } }
}
static void pic_kick(uint16_t c)             /* one disc, hit. TONE: its size; MOVE: the rings it sends out; SHAPE: the beater's spark */
{
    int32_t i, n = 1 + (int32_t)(KM * 4.9f), s = (int32_t)(KS * (24.0f + 84.0f * ui.lv));
    for (i = 0; i < n; i++) ring(72.0f - (float)i * 9.0f, shade(c, 0.36f - 0.05f * (float)i), 0, i * 300);
    ring(8.0f + 16.0f * KT + (26.0f + 26.0f * KT) * ui.lv, shade(c, 0.45f + 0.55f * ui.lv), 1, 7);
    if (s > 3) { cv_rect(120 - s, 117, 2 * s, 3, C_WHITE); cv_rect(119, 118 - s * 6 / 10, 3, s * 12 / 10, C_WHITE); }
}
static void pic_snare(uint16_t c)            /* the wires under the skin. SHAPE: how loose; TONE: how fine; MOVE: the skin gives; DIRT: some break */
{
    int32_t i, k, f = (int32_t)(ui.t * 24.0f), n = 6 + (int32_t)(KT * 7.0f), dy = 132 / n;
    for (i = 0; i < n; i++) for (k = 0; k < 15; k++) {
        float h = hash1(i * 31 + k + f * 7), x = (float)k / 14.0f; int32_t y = 56 + i * dy + (int32_t)((h - 0.5f) * 46.0f * ui.lv * (0.1f + 0.9f * KS) + KM * 30.0f * ui.lv * 4.0f * x * (1.0f - x) * ((float)i / (float)n - 0.4f));
        if (KD > 0.05f && hash1(i * 13 + k * 3) < KD * 0.6f) continue;
        cv_rect(k * 16, clamp(y, 48, 186), 15, 2 + (int32_t)(h * 6.0f * ui.lv), shade(c, 0.3f + 0.7f * (h > 0.5f ? ui.lv : 0.1f)));
    }
}
static void pic_clap(uint16_t c)             /* three hands and the room. SHAPE: how far apart; TONE: how tall; MOVE: how long the room */
{
    float gap = 6.0f + KS * 30.0f, ln = 2.0f + KM * 13.0f + (float)g.p[g.trk][PG_ENV][1] / 18.0f; int32_t i, x = 24, h;
    for (i = 0; i < 3; i++) { h = 22 + (int32_t)(20.0f * KT + ui.lv * (50.0f + 44.0f * KT)); seg(x, 118 - h / 2, 10, h, c, i); x += (int32_t)gap + 8; }
    for (i = 0; x < 236; i++, x += 7) { h = (int32_t)((8.0f + ui.lv * (60.0f + 60.0f * KT)) * fm_expf(-(float)i / ln)); if (h > 0) seg(x, 118 - h / 2, 4, h, shade(c, 0.6f), i + 9); }
}
static void pic_hat(uint16_t c)              /* two plates. MOVE: how far they open; TONE: how many lines; SHAPE: from metal to grains */
{
    int32_t i, k, o = 3 + (int32_t)(ui.lv * (12.0f + 32.0f * KM)), n = 5 + (int32_t)(KT * 9.0f), w, f = (int32_t)(ui.t * 12.0f);
    for (i = 0; i < n; i++) {
        uint16_t q = shade(c, 1.0f - (float)i * 0.06f); int32_t j = KD > 0.05f ? (int32_t)(jit(i) * KD * 50.0f) : 0; w = 108 - i * 7;
        if (KS < 0.05f) { cv_rect(120 - w + j, 118 - o - i * 3, 2 * w, 1, q); cv_rect(120 - w - j, 118 + o + i * 3, 2 * w, 1, q); }
        else for (k = -w; k < w; k += 9) { int32_t l = 9 - (int32_t)(KS * 9.0f * hash1(k + i * 77 + f)); cv_rect(120 + k + j, 118 - o - i * 3, l, 1, q); cv_rect(120 + k - j, 118 + o + i * 3, l, 1, q); }
    }
    cv_rect(118, 52, 4, 134, shade(c, 0.35f));
}
static void pic_tom(uint16_t c)              /* a skin from the side, and its echoes below. TONE: how tight; SHAPE: its second mode; MOVE: how deep it gives */
{
    int32_t i, k; float am = (0.06f + ui.lv) * (22.0f + 44.0f * KM), w = fm_sin_turns(ui.t * (3.0f + 3.0f * KT) + 0.25f);
    for (k = 3; k >= 0; k--) for (i = 0; i < 30; i++) {
        float x = (float)i / 29.0f, y = am * (1.0f - 0.2f * (float)k) * (w * fm_sin_turns(x * 0.5f) * (1.0f - 0.5f * KS) + KS * 0.8f * fm_sin_turns(x) * fm_sin_turns(ui.t * 4.7f));
        int32_t j = KD > 0.05f ? (int32_t)(jit(i * 7 + k * 31) * KD * 26.0f) : 0, h = k ? 3 : 5 + (int32_t)(12.0f * ui.lv);
        cv_rect(i * 8, 96 + k * (18 + (int32_t)(10.0f * (1.0f - KT))) + (int32_t)y + j, 7, h, shade(c, k ? 0.42f - 0.1f * (float)k : 0.55f + 0.45f * ui.lv));
    }
}
static void pic_perc(uint16_t c)             /* plates struck one inside another. SHAPE: they part; TONE: how many; MOVE: they lean */
{
    int32_t i, n = 3 + (int32_t)(KT * 4.9f);
    for (i = n; i >= 0; i--) {
        float r = 10.0f + (float)i * (62.0f / (float)n) + ui.lv * (16.0f - (float)i * 1.4f); int32_t a = (int32_t)(r * 1.45f), b = (int32_t)r, x = 120 + (int32_t)((i & 1 ? 1.0f : -1.0f) * KS * 26.0f + jit(i * 5) * KD * 30.0f), y = 119 + (int32_t)(KM * 26.0f * fm_sin_turns(ui.ph * 0.2f + (float)i * 0.13f)); uint16_t q = shade(c, i ? 0.7f - 0.5f * (float)i / (float)n + 0.3f * ui.lv : 1.0f);
        if (!i) { cv_rect(x - a, y - b, 2 * a, 2 * b, shade(c, 0.35f + 0.65f * ui.lv)); continue; }
        cv_rect(x - a, y - b, 2 * a, 2, q); cv_rect(x - a, y + b, 2 * a, 2, q); cv_rect(x - a, y - b, 2, 2 * b, q); cv_rect(x + a - 2, y - b, 2, 2 * b + 2, q);
    }
}
/* behind each machine: a few points of its own, slow and dim. way 0 drifts (vx, vy), 1 comes out from the middle, 2 turns
 * around it, 3 stays and glimmers; quick: how much the sound stirs them */
static void pic_back(uint16_t c)
{
    static const struct { uint8_t way, n; int8_t vx, vy; uint8_t w, h, quick; } B[NMACH] = {
        {0, 26, 2, -9, 2, 2, 40}, {0, 22, 0, 13, 1, 4, 20}, {2, 34, 6, 0, 2, 2, 30}, {0, 18, 26, 0, 6, 1, 60}, {0, 34, -7, 30, 1, 5, 0}, {3, 40, 0, 0, 2, 2, 90},
        {1, 38, 16, 0, 2, 2, 50}, {0, 26, 5, 0, 3, 1, 10}, {2, 34, -10, 0, 2, 2, 60}, {0, 36, 3, 8, 2, 2, 0}, {3, 34, 0, 0, 2, 2, 70}, {0, 20, -60, 6, 8, 1, 40},
        {1, 26, 10, 0, 2, 2, 120}, {3, 44, 0, 0, 1, 1, 120}, {0, 24, 4, -14, 2, 2, 90}, {3, 40, 0, 0, 1, 2, 110}, {1, 30, 6, 0, 3, 2, 120}, {0, 30, 22, 0, 3, 1, 110}};
    uint32_t m = MACH(g.trk), i; float t = ui.t;
    for (i = 0; i < B[m].n; i++) {
        float a = hash1((int32_t)(i * 3u + m * 97u)), b = hash1((int32_t)(i * 3u + 1u + m * 97u)), d = 0.4f + 0.6f * hash1((int32_t)(i * 3u + 2u)), x, y, k, tw = 0.55f + 0.45f * fm_sin_turns(t * (0.08f + 0.12f * a) + b + 1.0f);
        if (B[m].way == 0) { x = a * 260.0f + t * B[m].vx * d; y = b * 150.0f + t * B[m].vy * d; x -= 260.0f * fm_floorf(x / 260.0f) + 10.0f; y = 46.0f + y - 150.0f * fm_floorf(y / 150.0f); k = 1.0f; }
        else if (B[m].way == 1) { k = b + t * B[m].vx * 0.006f * d; k -= fm_floorf(k); x = 120.0f + fm_sin_turns(a + 1.0f) * k * 150.0f; y = 120.0f + fm_sin_turns(a + 1.25f) * k * 100.0f; k *= 1.4f; }
        else if (B[m].way == 2) { float r = 20.0f + 110.0f * b, th = a + t * B[m].vx * 0.0011f * (1.6f - b) + 50.0f; x = 120.0f + fm_sin_turns(th) * r * 1.1f; y = 120.0f + fm_sin_turns(th + 0.25f) * r * 0.68f; k = 1.0f; }
        else { x = a * 236.0f; y = 48.0f + b * 146.0f; k = 1.0f; tw = tw * tw; }
        if (y < 45.0f || y > 196.0f) continue;
        k *= (0.24f + 0.3f * d) * tw * (1.0f + ui.lev * B[m].quick / 60.0f);
        cv_rect((int32_t)x, (int32_t)y, B[m].w, B[m].h, shade(c, k > 0.7f ? 0.7f : k));
    }
}

/* a soft light around what is lit: each frame leaves a small picture of itself (a point for 4 x 4), blurred and laid under
 * the next one, so it also lingers a moment */
#define GW 60
static uint8_t gl_now[GW * GW], gl_new[GW * GW];
static uint16_t gl_lut[24], gl_iri[15][24]; static uint8_t gl_many;      /* gl_many: a light for each sixteen points across (the intro) */
static uint8_t gl_x0, gl_x1, gl_y0;          /* the box being turned: it gives no light */
static void glow_take(uint32_t y0, uint32_t rows)
{
    uint32_t x, y, i;
    for (y = 0; y < rows; y += 4) for (x = 0; x < GW; x++) {
        uint32_t q = 0;
        const uint16_t *s = cv_px + y * 240u + x * 4u;
        if (y0 + y < gl_y0 || x < gl_x0 || x >= gl_x1) for (i = 0; i < 4u; i++) {
            uint32_t p = s[(i & 2u) * 240u + (i & 1u) * 2u], r, gg, b;
            if (!p) continue;
            p = swap16(p); r = p >> 11 << 1; gg = p >> 5 & 63u; b = (p & 31u) << 1; if (p != 0xFFFFu) q += r > gg ? (r > b ? r : b) : gg > b ? gg : b;
        }
        gl_new[(y0 + y) / 4u * GW + x] = (uint8_t)q;
    }
}
static void glow_blur(void)                  /* wide: five points across, five down, twice */
{
    uint32_t pass, a, i, o, hold = (uint32_t)clamp(4 + (int32_t)(ui.k[6] * 3.4f + ui.y[1] * 3.4f), 1, 7);
    for (pass = 0; pass < 4u; pass++) {
        uint32_t st1 = pass & 1u ? GW : 1u, st2 = pass & 1u ? 1u : GW;
        for (a = 0; a < GW; a++) {           /* (a running window: 1 2 2 2 1 over 8) */
            uint8_t *p = gl_new + a * st2; uint32_t v0 = 0, v1 = 0, v2 = p[0], v3 = p[st1], v4;
            for (i = 0; i < GW; i++, p += st1) { v4 = i + 2u < GW ? p[2u * st1] : 0u; *p = (uint8_t)((v0 + v4 + 2u * (v1 + v2 + v3)) >> 3); v0 = v1; v1 = v2; v2 = v3; v3 = v4; }
        }
    }
    for (o = 0; o < GW * GW; o++) if (gl_now[o] | gl_new[o]) gl_now[o] = (uint8_t)((gl_now[o] * hold + gl_new[o] * (8u - hold)) >> 3);
}
static uint32_t gl_lift(uint32_t v) { v = v * 5u / 2u; return v > 1500u ? 1500u + (v - 1500u) / 3u : v; }      /* thin lines shine too, large shapes do not flood */
static void glow_lay(uint32_t y0, uint32_t rows)      /* only where nothing is drawn, in steps too fine to see (dithered) */
{
    static const uint8_t BAY[16] = {0, 128, 32, 160, 192, 64, 224, 96, 48, 176, 16, 144, 240, 112, 208, 80};
    uint32_t x, y;
    for (y = 0; y < rows; y++) {
        uint32_t yy = y0 + y, g0 = yy / 4u, f = yy & 3u, g1 = g0 + 1u < GW ? g0 + 1u : g0, c0, c1; uint16_t *p = cv_px + y * 240u;
        const uint8_t *a = gl_now + g0 * GW, *b = gl_now + g1 * GW, *d = BAY + f * 4u;
        if (yy < 44u || yy > 200u) continue;
        const uint16_t *lt = gl_lut;
        c1 = gl_lift((a[0] * (4u - f) + b[0] * f) * 4u);
        for (x = 0; x < GW; x++, p += 4) {   /* four points at a time; where there is no light, none */
            int32_t v, dv;
            if (gl_many) lt = gl_iri[x >> 2];
            c0 = c1; if (x + 1u < GW) c1 = (a[x + 1u] | b[x + 1u]) ? gl_lift((a[x + 1u] * (4u - f) + b[x + 1u] * f) * 4u) : 0u;
            if (!(c0 | c1)) continue;
            v = (int32_t)c0; dv = ((int32_t)c1 - v) >> 2;
            if (!p[0]) p[0] = lt[(uint32_t)(v + d[0]) >> 8];
            v += dv; if (!p[1]) p[1] = lt[(uint32_t)(v + d[1]) >> 8];
            v += dv; if (!p[2]) p[2] = lt[(uint32_t)(v + d[2]) >> 8];
            v += dv; if (!p[3]) p[3] = lt[(uint32_t)(v + d[3]) >> 8];
        }
    }
}

static void pic_machine(uint16_t c)
{
    static void (*const P[NMACH])(uint16_t) = {pic_reese, pic_acid, pic_psy, pic_ebm, pic_punk, pic_void, pic_hyper, pic_stab, pic_hoover, pic_cold, pic_metal, pic_zap, pic_kick, pic_snare, pic_clap, pic_hat, pic_tom, pic_perc};
    int32_t oy = cv_oy, i; float pw = ui.x[1] * fm_maxf(tk[g.trk].pun, ui.page == PG_MORE ? ui.hot[0] : 0.0f);
    pic_back(c);
    /* the second page: TUNE lifts the picture or lets it down, DRIFT leaves it unsteady, PUNCH hits it from the sides, LOWCUT takes the light from below */
    cv_oy += (int32_t)(-9.0f * ui.x[0] + ui.x[3] * (3.5f * fm_sin_turns(ui.t * 1.7f) + 2.5f * fm_sin_turns(ui.t * 4.3f)));
    P[MACH(g.trk)](c);
    cv_oy = oy;
    if (pw > 0.03f) { i = 1 + (int32_t)(pw * 6.0f); cv_rect(0, 119 - i * 7, i, i * 14, c); cv_rect(240 - i, 119 - i * 7, i, i * 14, c); }
    if (ui.x[2] > 0.02f) { int32_t h = (int32_t)(ui.x[2] * 120.0f); for (i = 0; i < h; i += 4) cv_rect(0, 198 - i, 240, i < h / 2 ? 3 : 2, C_BLACK); }
    /* the third: CRUSH shows it in larger points, WIDTH draws the odd lines to one side and the even ones to the other, DRIVE burns (in the light), DECAY in how long that stays */
    {
        static const uint8_t BL[6] = {1, 2, 4, 5, 8, 10}; int32_t b = BL[clamp((int32_t)(ui.y[2] * 5.0f + 0.7f), 0, 5)], y0 = -cv_oy, y, x, xx, yy, w = (int32_t)(ui.y[3] * 12.0f + 0.5f), rows = 240 - y0 < 80 ? 240 - y0 : 80;
        if (b > 1) for (y = 0; y < rows; y += b) { if (y + y0 < 45 || y + y0 > 194) continue; for (x = 0; x < 240; x += b) {
            uint16_t *p = cv_px + y * 240 + x, v = p[0]; if (!v) v = p[(b / 2) * 241]; if (!v) v = p[(b / 2) * 240]; if (!v) v = p[b / 2];
            for (yy = 0; yy < b; yy++) for (xx = 0; xx < b; xx++) p[yy * 240 + xx] = v; } }
        if (w) for (y = 0; y < rows; y++) { uint16_t *p = cv_px + y * 240; if (y + y0 < 45 || y + y0 > 198) continue;
            if ((y + y0) / 2 & 1) { for (x = 239; x >= w; x--) p[x] = p[x - w]; for (; x >= 0; x--) p[x] = 0; } else { for (x = 0; x < 240 - w; x++) p[x] = p[x + w]; for (; x < 240; x++) p[x] = 0; } }
    }
    /* EDIT, on all of them: SUB a floor that swells, NOISE a grain over it all (RESO is in the light, GLIDE in how long it stays) */
    if (ui.k[5] > 0.04f) { int32_t i, h = 1 + (int32_t)(ui.k[5] * (3.0f + 9.0f * ui.lv)); for (i = 0; i < 40; i++) { int32_t q = (int32_t)((float)h * (0.6f + 0.4f * fm_sin_turns((float)i / 40.0f - ui.t * 0.5f + 600.0f))) + 1; cv_rect(i * 6, 197 - q, 5, q, shade(c, 0.5f)); } }
    if (ui.k[7] > 0.04f) { int32_t i, n = (int32_t)(ui.k[7] * 150.0f), f = (int32_t)(ui.t * 15.0f); for (i = 0; i < n; i++) cv_rect((int32_t)(hash1(i * 3 + f * 101) * 238.0f), 48 + (int32_t)(hash1(i * 5 + f * 37) * 146.0f), 2, 2, shade(c, 0.25f + 0.4f * hash1(i))); }
}
static void dots(int32_t x0, int32_t y0, int32_t x1, int32_t y1, uint16_t c)      /* a line, in squares of three */
{
    int32_t dx = x1 - x0, dy = y1 - y0, n = (dx < 0 ? -dx : dx) > (dy < 0 ? -dy : dy) ? (dx < 0 ? -dx : dx) : (dy < 0 ? -dy : dy), i;
    n = n / 2 + 1; for (i = 0; i <= n; i++) cv_rect(x0 + dx * i / n - 1, y0 + dy * i / n - 1, 3, 3, c);
}
static void frame(int32_t x, int32_t y, int32_t w, int32_t h, uint16_t c) { cv_rect(x + 2, y, w - 4, 2, c); cv_rect(x + 2, y + h - 2, w - 4, 2, c); cv_rect(x, y + 2, 2, h - 4, c); cv_rect(x + w - 2, y + 2, 2, h - 4, c); }
static float flt_mag(uint32_t ty, float kk, float d)      /* what the filter lets through d octaves from its frequency */
{
    float r = fm_exp2f(d), q = r * r, a = 1.0f - q, m = 1.0f / fm_sqrtf(a * a + kk * kk * q);
    if (ty == FL_LP4) m /= fm_sqrtf(a * a + 1.96f * q);
    return ty <= FL_LP4 ? m : ty == FL_BP ? m * r * (0.5f + 0.5f * kk) * 1.3f : m * q;
}
static void flt_curve(int32_t x, int32_t w, int32_t y, int32_t h, float v, uint32_t ty, float kk, uint16_t c, uint16_t fill)     /* y: its foot */
{
    int32_t i, a, last = -1;
    for (i = 0; i < w; i += 3) {
        a = (int32_t)(flt_mag(ty, kk, ((float)i / (float)(w - 1) * 127.0f - v) * (9.6f / 127.0f)) * (float)h * 0.5f); if (a > h) a = h;
        if (fill && a > 0) cv_rect(x + i, y - a, 2, a, fill);
        if (c) { int32_t lo = last < 0 || last > a ? a : last, hi = last < 0 || last < a ? a : last; if (hi > 1 || last > 1) cv_rect(x + i, y - hi - 1, 3, hi - lo + 3, c); }
        last = a;
    }
}
/* the envelope over the filter it moves: the row the knobs are on is large and lit, the other small and dim, with its names */
static void pic_env(uint16_t c)
{
    static const char *const EN[4] = {"ATK", "DEC", "SUS", "REL"}, *const DN[4] = {"ATK", "DEC", "HLD", ""}, *const FN[4] = {"FREQ", "RESO", "TYPE", "ENV"};
    const uint8_t *p = g.p[g.trk][PG_ENV], *q = flt[g.trk]; float f = ui.fl; int32_t i, k, d = drum(g.trk), fil = ui.page == PG_FILT;
    int32_t y0 = 50, eh = 92 - (int32_t)(52.0f * f), y1 = y0 + eh, f0 = 152 - (int32_t)(38.0f * f), fh = 28 + (int32_t)(50.0f * f), X[5], Y[5];
    uint16_t ce = shade(c, 1.0f - 0.5f * f), cf = shade(c, 0.5f + 0.5f * f);
    /* the envelope: its corners, joined */
    X[0] = 13; Y[0] = y1; X[1] = X[0] + p[0] * 46 / 127; Y[1] = y0 + 3;
    if (d) { X[2] = X[1] + p[2] * 50 / 127; Y[2] = Y[1]; X[3] = X[2] + 10 + p[1] * 96 / 127; Y[3] = y1; X[4] = 227; Y[4] = y1; }
    else { X[2] = X[1] + 8 + p[1] * 52 / 127; Y[2] = y1 - p[2] * (eh - 3) / 127; X[3] = 227 - 8 - p[3] * 54 / 127; Y[3] = Y[2]; X[4] = 227; Y[4] = y1; }
    for (k = 0; k < 4; k++) for (i = (X[k] + 3) / 4 * 4; i < X[k + 1]; i += 4) { int32_t y = Y[k] + (Y[k + 1] - Y[k]) * (i - X[k]) / (X[k + 1] - X[k]); if (y < y1) cv_rect(i, y, 2, y1 - y, shade(c, 0.16f)); }
    for (k = 2; k < 4; k++) if (Y[k] > y0 + 8 || d) for (i = y0; i < Y[k] - 4; i += 6) cv_rect(X[k] - 1, i, 2, 2, shade(c, 0.4f));
    cv_rect(13, y1, 216, 2, shade(c, 0.35f));
    for (k = 0; k < 4; k++) dots(X[k], Y[k], X[k + 1], Y[k + 1], ce);
    for (k = 1; k < 5; k++) { int32_t hot = !fil && ui.hot[d ? (k == 1 ? 0 : k == 2 ? 2 : k == 3 ? 1 : 3) : k == 4 ? 3 : k - 1] > 0.1f; if (d && k == 4) continue; cv_rect(X[k] - 4, Y[k] - 4, 9, 9, hot ? C_WHITE : ce); cv_rect(X[k] - 1, Y[k] - 1, 3, 3, C_BLACK); }
    if (f > 0.6f) for (k = 0; k < 4; k++) big(6 + k * 58, y1 + 7, (d ? DN : EN)[k], 2, shade(c, 0.6f));
    /* the filter: what goes through, moving as the envelope moves it; its type; how much envelope */
    frame(5, f0, 112, fh, fil && (ui.hot[0] > 0.1f || ui.hot[1] > 0.1f) ? C_WHITE : cf); frame(121, f0, 52, fh, fil && ui.hot[2] > 0.1f ? C_WHITE : cf);
    if (tk[g.trk].level > 0.004f && flt_on(g.trk)) flt_curve(10, 102, f0 + fh - 4, fh - 9, tk[g.trk].fq, q[2], flt_kk(q[1]), 0, shade(c, 0.34f));
    flt_curve(10, 102, f0 + fh - 4, fh - 9, (float)q[0], q[2], flt_kk(q[1]), cf, 0);
    if (fh > 60) { flt_curve(127, 40, f0 + fh - 24, fh - 34, 64.0f, q[2], 1.0f, shade(c, 0.6f), 0); big(147 - big_w(FL_NAME[q[2]], 2) / 2, f0 + fh - 16, FL_NAME[q[2]], 2, C_WHITE); }
    else big(147 - big_w(FL_NAME[q[2]], 2) / 2, f0 + fh / 2 - 5, FL_NAME[q[2]], 2, cf);
    { int32_t r = 13 + (int32_t)(10.0f * f), x = 205, y = f0 + fh / 2 - (int32_t)(3.0f * f); float a = ((float)q[3] - 64.0f) / 127.0f * 0.75f; uint16_t w = fil && ui.hot[3] > 0.1f ? C_WHITE : cf;
      for (i = -24; i <= 24; i++) { float u = (float)i / 64.0f; int32_t in = a >= 0.0f ? u >= 0.0f && u <= a : u <= 0.0f && u >= a; cv_rect(x + (int32_t)(fm_sin_turns(u + 1.0f) * (float)r) - 1, y - (int32_t)(fm_sin_turns(u + 1.25f) * (float)r) - 1, 3, 3, in ? w : shade(c, 0.3f)); }
      dots(x, y, x + (int32_t)(fm_sin_turns(a + 1.0f) * (float)r * 0.62f), y - (int32_t)(fm_sin_turns(a + 1.25f) * (float)r * 0.62f), w);
      if (fh > 60) { cv_rect(181, y + r + 3, 8, 2, shade(c, 0.6f)); cv_rect(221, y + r + 3, 8, 2, shade(c, 0.6f)); cv_rect(224, y + r, 2, 8, shade(c, 0.6f)); } }
    if (f < 0.4f) for (k = 0; k < 4; k++) big(6 + k * 58, 184, FN[k], 2, shade(c, 0.6f));
}
static void pic_fx(uint16_t c)               /* the note, its echoes, the space under them, the pump over them */
{
    const uint8_t *p = g.p[g.trk][PG_FX];
    float e = 1.0f;
    int32_t i, h, pd;
    for (i = 0; i < 60; i++) { h = (int32_t)((float)p[2] / 127.0f * 70.0f * fm_expf(-(float)i / 26.0f)); cv_rect(i * 4, 190 - h, 3, h, shade(c, 0.2f)); }
    for (i = 0; i < 8; i++) { h = 4 + (int32_t)(e * 132.0f); pd = (int32_t)(p[3] / 127.0f * (float)(i & 1 ? 10 : 70) * e); cv_rect(4 + i * 30, 190 - h + pd, 14, h - pd, i ? shade(c, 0.25f + 0.6f * e) : c); e = i ? e * (0.1f + p[1] / 127.0f * 0.85f) : p[0] / 127.0f; }
}
static step_t *cur(void) { return stp(g.trk, (uint32_t)ui.sel); }
static int32_t value(uint32_t k)                      /* what knob k holds on this page, 0..127 for its bar */
{
    const step_t *s = cur();
    uint32_t m = g.trk;
    if (ui.page == PG_SCALE) return k == 0 ? g.root * 127 / 11 : k == 1 ? g.scale * 127 / (NSCALE - 1) : k == 2 ? g.chord * 127 / 4 : g.snap * 127;
    if (ui.page == PG_MIX) return k == 0 ? (int32_t)m * 127 / (NT - 1) : k == 1 ? g.level[m] : k == 2 ? pan[m] : !g.mute[m] * 127;
    if (ui.page == PG_SAVE) return k == 0 ? ui.pslot * 127 / 7 : k == 1 ? ui.cursor * 127 / 7 : 64;
    if (ui.page == PG_FILT) return k == 2u ? flt[m][2] * 127 / (NFL - 1) : flt[m][k];
    if (IS_MORE(ui.page)) return ui.page == PG_MORE2 && !k ? (more[m][MO_TUNE] - 40) * 127 / 48 : *mo(m, ui.page, k);
    if (ui.page == PG_ARP2) return !k ? g.p[m][PG_ARP][2] * 127 / 3 : k == 1u ? arpx[m][1] * 127 : arpx[m][k];
    if (ui.page == PG_ARP && k == 2u) return arpx[m][AX_LEN] * 127 / (NLEN - 1);
    if (ui.page < NPP) return g.p[m][ui.page][KP(ui.page, k)] * 127 / PMAX[ui.page][k];
    if (IS_SEQ(ui.page)) switch ((ui.page - PG_STEP) * 4u + k) {
        case 0: return s->note[0]; case 1: return s->vel; case 2: return g.len[g.pat][m] * 127 / NS; case 3: return s->len * 127 / 16;
        case 4: return s->slide * 127; case 5: return s->chance; case 6: return s->rep * 127 / 4; case 7: return ui.sel * 127 / (NS - 1);
        case 8: return s->tone; case 9: return s->move; case 10: return g.vary[m]; default: return g.level[m]; }


    switch (GLO_K(ui.page, k)) {
    case 0: return (g.bpm - 60) * 127 / 140; case 1: return g.swing; case 2: return gx[GX_HUMAN]; case 3: return (g.shift + 24) * 127 / 48;
    case 4: return gx[GX_FILTER]; case 5: return gx[GX_GLUE]; case 6: return gx[GX_ECHO] * 127 / (NECHO - 1); case 7: return gx[GX_ROOM];
    case 8: return gx[GX_CLICK] * 127; case 9: return g.chan * 127 / 9; case 10: return cfg_glow * 127; default: return cfg_start * 127 / 2; }
}
static void note_text(int32_t n, char *b)
{
    static const char *const N[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    const char *s = N[n % 12];
    while (*s) *b++ = *s++;
    num(n / 12 - 1, b);
}
static const char *lfo_name(uint32_t m, int brief)      /* (a drum has LOFI and BODY where a synth has RESO and SUB) */
{
    uint32_t v = g.p[m][PG_LFO][3] % NLT;
    if (drum(m) && (v == LT_RESO || v == LT_SUB)) return v == LT_RESO ? brief ? "LOF" : "LOFI" : brief ? "BOD" : "BODY";
    return brief ? L_DEST[v] : L_FULL[v];
}
static void value_text(uint32_t k, char *b)
{
    const step_t *s = cur();
    uint32_t v = ui.page < NPP ? g.p[g.trk][ui.page][k] : 0;
    if (ui.page == PG_SCALE) { if (k == 0) { note_text(g.root + 12, b); b[txt_n(b) - 1u] = 0; } else txt(b, k == 1u ? SC_SHORT[g.scale] : k == 2u ? CH_NAME[g.chord] : g.snap ? "ON" : "OFF"); }
    else if (ui.page == PG_MIX) {
        int32_t q = (int32_t)pan[g.trk] - 64;
        if (k == 0) num((int32_t)g.trk + 1, b); else if (k == 1u) num(g.level[g.trk], b); else if (k == 3u) txt(b, g.mute[g.trk] ? "OFF" : "ON");
        else if (!q) txt(b, "MID"); else { b[0] = q < 0 ? 'L' : 'R'; num(q < 0 ? -q : q, b + 1); }
    } else if (ui.page == PG_SAVE) { if (k == 0) num(ui.pslot + 1, b); else if (k == 1u) num(ui.cursor + 1, b); else if (k == 2u) { b[0] = g.name[ui.cursor] > ' ' ? g.name[ui.cursor] : '-'; b[1] = 0; } else txt(b, "RND"); }
    else if (ui.page == PG_LFO && k != 1u) txt(b, k == 0 ? L_RATE[v & 7u] : k == 2 ? L_WAVE[v & 3u] : lfo_name(g.trk, ui.hot[3] > 0.0f));
    else if (ui.page == PG_FILT && k == 2u) txt(b, FL_NAME[flt[g.trk][2] % NFL]);
    else if (ui.page == PG_FILT && k == 3u) { int32_t q = (int32_t)flt[g.trk][3] - 64; if (q > 0) *b++ = '+'; num(q, b); }
    else if (ui.page == PG_ARP && k < 2u) txt(b, k ? A_RATE[v % NARATE] : A_MODE[v % NAMODE]);
    else if (ui.page == PG_ARP && k == 2u) { v = LENS[arpx[g.trk][AX_LEN]]; if (v) num((int32_t)v, b); else txt(b, "AUT"); }
    else if (ui.page == PG_MORE ? k == 2u : ui.page == PG_MORE2 && k == 0) { int32_t q = (int32_t)*mo(g.trk, ui.page, k) - 64; if (q > 0) *b++ = '+'; num(q, b); }
    else if (ui.page == PG_ARP2 && k == 0) num(g.p[g.trk][PG_ARP][2] + 1, b);
    else if (ui.page == PG_ARP2 && k == 1u) txt(b, arpx[g.trk][AX_HOLD] ? "ON" : "OFF");
    else if (IS_SEQ(ui.page)) {
        uint32_t q = (ui.page - PG_STEP) * 4u + k;
        if (q == 0) note_text(s->note[0], b); else if (q == 2u) num(g.len[g.pat][g.trk], b); else if (q == 3u) num(s->len, b); else if (q == 4u) txt(b, s->slide ? "ON" : "OFF");
        else if (q == 6u) num(s->rep, b); else if (q == 7u) txt(b, "<>"); else if ((q == 8u || q == 9u) && !value(k)) txt(b, "OFF"); else num(value(k), b);
    } else if (IS_GLO(ui.page)) switch (GLO_K(ui.page, k)) {
        case 0: num(g.bpm, b); break;
        case 3: if (g.shift > 0) *b++ = '+'; num(g.shift, b); break;
        case 4: { int32_t q = (int32_t)gx[GX_FILTER] - 64; if (!q) txt(b, "OFF"); else { b[0] = q < 0 ? 'L' : 'H'; num(q < 0 ? -q : q, b + 1); } break; }
        case 6: txt(b, ECHO_N[gx[GX_ECHO] % NECHO]); break;
        case 8: txt(b, gx[GX_CLICK] ? "ON" : "OFF"); break;
        case 9: if (g.chan) num(g.chan, b); else txt(b, "ALL"); break;
        case 10: txt(b, cfg_glow ? "ON" : "OFF"); break;
        case 11: txt(b, START_N[cfg_start % 3u]); break;
        default: num(value(k), b); }
    else num(value(k), b);
}

static float hash1(int32_t n) { uint32_t h = (uint32_t)n * 2654435761u; h ^= h >> 15; h *= 2246822519u; h ^= h >> 13; return (float)(h & 0xFFFFu) / 65535.0f; }
static void pic_lfo(uint16_t c)              /* two turns of the wave, and where it is */
{
    const uint8_t *p = g.p[g.trk][PG_LFO];
    float d = 10.0f + p[1] / 127.0f * 58.0f, ph = tk[g.trk].lfo2;
    int32_t i, y, last = 118;
    cv_rect(0, 118, 240, 1, shade(C_UI, 0.4f));
    for (i = 0; i < 60; i++) {
        float x = (float)i / 30.0f, f = x - fm_floorf(x), w = p[2] == 0u ? fm_sin_turns(f) : p[2] == 1u ? 1.0f - 2.0f * f : p[2] == 2u ? (f < 0.5f ? 1.0f : -1.0f) : hash1((int32_t)(x * 4.0f) + 5) * 2.0f - 1.0f;
        int32_t on = (int32_t)(ph * 30.0f) == i % 30;
        y = 118 - (int32_t)(w * d);
        cv_rect(i * 4, y < last && i ? y : last < y && i ? last : y, 4, (y > last ? y - last : last - y) * (i ? 1 : 0) + 4, shade(c, 0.5f));
        cv_rect(i * 4, y, 4, 4, c);
        if (on) { cv_rect(i * 4, 50, 4, 138, shade(C_UI, 0.5f)); cv_rect(i * 4 - 3, y - 3, 10, 10, C_WHITE); }
        last = y;
    }
}
static void pic_arp(uint16_t c)              /* the phrase as it will be played: a column a step (32 at most, the page it is on), the accents taller, the rests a dot */
{
    const uint8_t *p = g.p[g.trk][PG_ARP]; uint32_t len = arp_wrap(g.trk), i, off = 0, live = arp.count && arp.m == g.trk; float w;
    int32_t cn = live ? arp.count : 3, oc = p[2] + 1, n = cn * oc, k, acc, now = live ? arp.i : -1, cols, x, x1;
    if (p[0] >= 16u) n = cn * (oc > 1 ? oc + 1 : 2);
    cols = len ? (int32_t)len : 16; if (cols > 32) { cols = 32; if (now >= 0) off = (uint32_t)now / 32u * 32u; } else if (!len && now >= 0) off = (uint32_t)now / 16u * 16u;
    w = 240.0f / (float)cols;
    for (i = 0; (int32_t)i < cols; i++) {
        int32_t at = (int32_t)(i + off), h, y; if (len && at >= (int32_t)len) break;
        x = (int32_t)((float)i * w); x1 = (int32_t)((float)(i + 1u) * w) - 1;
        cv_rect(x, 50, x1 - x, 128, shade(c, at == now ? 0.42f : i & 3u ? 0.09f : 0.16f));
        k = p[0] ? arp_pick(p[0], (uint32_t)at, cn, oc, &acc) : 0; if (!p[0]) acc = 0;
        if (k < 0) { cv_rect((x + x1) / 2 - 1, 172, 2, 2, shade(c, 0.4f)); continue; }
        h = 4 + (acc ? arpx[g.trk][AX_ACC] / 14 : 0); y = 168 - k * 106 / (n > 1 ? n - 1 : 1); if (y < 52 + h) y = 52 + h;
        k = (x1 - x) * (30 + p[3]) / 157; if (k < 2) k = 2;
        cv_rect(x + (i & 1u ? arpx[g.trk][AX_SWING] * (x1 - x - k) / 127 : 0), y - h + 4, k, h, !p[0] ? shade(c, 0.3f) : at == now ? C_WHITE : c);
    }
    if (len > 32u) for (i = 0; i * 32u < len; i++) cv_rect(4 + (int32_t)i * 12, 183, 10, 4, i == off / 32u ? C_WHITE : shade(c, 0.35f));      /* the pages of a long one */
    if (arpx[g.trk][AX_HOLD]) big(236 - big_w("HOLD", 2), 182, "HOLD", 2, live ? C_WHITE : shade(c, 0.6f));
}

/* the four tracks as lanes: the one shown is open, its notes at their pitch; the others stay in sight, thin */
static void pic_seq(uint32_t now)
{
    int32_t y = 48, pg = ui.sel / PG16 * PG16;
    uint32_t m, i, k;
    float jit = now - ui.vary_t < 260u ? 1.0f - (float)(now - ui.vary_t) / 260.0f : 0.0f;
    for (m = TP0; m < TP0 + TPN; m++) {
        int32_t h = (TPN < PGT ? 18 : 8) + (int32_t)(ui.lane[m] * (TPN < PGT ? 60.0f : 66.0f)), lo = 127, hi = 0, len = g.len[g.pat][m], me = m == g.trk, off = len > pg ? pg : 0, pos = tk[m].pos - off, nh = (h < 12 ? 2 : 3) + (int32_t)(ui.lane[m] * 4.0f);
        uint16_t c = g.mute[m] ? RGB(56, 56, 58) : me ? MC(m) : RGB(132, 131, 136);
        for (i = 0; i < (uint32_t)len; i++) { const step_t *s = stp(m, i); if (s->on) for (k = 0; k < 4u; k++) if (s->note[k] >= 0) { lo = lo < s->note[k] ? lo : s->note[k]; hi = hi > s->note[k] ? hi : s->note[k]; } }
        if (hi < lo) lo = hi = 60;
        if (hi - lo < 7) { lo -= drum(m) ? 4 : 2; hi = lo + 9; }
        for (i = 0; i < PG16; i++) {
            int32_t x = (int32_t)i * 15 + 1;
            if ((int32_t)i + off >= len) { cv_rect(x + 6, y + h / 2, 2, 2, shade(C_UI, 0.3f)); continue; }
            cv_rect(x, y, 13, h, (int32_t)i == pos ? shade(C_UI, 0.55f) : shade(C_UI, i % 4u ? 0.10f : 0.17f));
        }
        for (i = 0; i < PG16 && (int32_t)i + off < len; i++) {
            const step_t *s = stp(m, i + (uint32_t)off);
            int32_t x = (int32_t)i * 15 + 1, w, r;
            uint16_t cc;
            if (!s->on) continue;
            w = s->len > 1 ? (s->len + (int32_t)i > PG16 ? PG16 - (int32_t)i : s->len) * 15 - 2 : 13;
            cc = (int32_t)i == pos ? C_WHITE : shade(c, (0.35f + 0.65f * s->vel / 127.0f) * (s->chance < 127u ? 0.6f : 1.0f));
            for (k = 0; k < (mono(m) ? 1u : 4u); k++) {
                int32_t yy;
                if (s->note[k] < 0) continue;
                yy = y + 1 + (h - 2 - nh) * (hi - s->note[k]) / (hi - lo);
                if (me && jit > 0.0f) yy = clamp(yy + (int32_t)((rand01() - 0.5f) * 60.0f * jit), y, y + h - nh);
                if (s->rep > 1) for (r = 0; r < s->rep; r++) cv_rect(x + r * 13 / s->rep, yy, 13 / s->rep - 1, nh, cc);
                else cv_rect(s->slide ? x - 7 : x, yy, s->slide ? w + 7 : w, nh, cc);
            }
            if (me && (s->tone || s->move)) cv_rect(x + 5, y + h - 3, 3, 3, C_WHITE);
        }
        if (me) {                            /* the step under the knobs */
            int32_t x = ui.sel % PG16 * 15 + 1; uint16_t sc = recording ? C_HOT : C_WHITE;
            cv_rect(x - 1, y - 1, 15, 1, sc); cv_rect(x - 1, y + h, 15, 1, sc); cv_rect(x - 1, y, 1, h, sc); cv_rect(x + 13, y, 1, h, sc);
        }
        y += h + 2;
    }
}

/* the intro: a line opens the dark, blocks fall out of it into the name, the four machines wipe it away */
static float ease(float x) { x = fm_clampf(x, 0.0f, 1.0f); x = 1.0f - x; return 1.0f - x * x * x; }
#define C_INT RGB(236, 234, 240)
/* the name in one flat colour, and another machine's washing over it at a slant, one after the other: it ends where it began */
#define NWASH 6
static const uint8_t WASH[NWASH + 1] = {M_HOOVER, M_HYPER, M_COLD, M_STAB, M_PSY, M_PUNK, M_HOOVER};
static uint16_t wash(float t, int32_t x, int32_t y, int32_t *edge)      /* the colour at a point; edge: how far behind the wave's front it is */
{
    float w = (t - 1.45f) / 0.42f; int32_t i = w < 0.0f ? 0 : (int32_t)w, at;
    if (i >= NWASH) { *edge = 999; return MCM(M_HOOVER); }
    at = w < 0.0f ? -999 : (int32_t)((w - (float)i) * 340.0f) - 45; *edge = at - x - (y - 124) / 2;
    return MCM(WASH[*edge >= 0 ? i + 1 : i]);
}
static void intro_light(uint32_t ms)
{
    float t = (float)ms * 0.001f, b = 0.034f * fm_clampf((t - 1.1f) * 2.5f, 0.0f, 1.0f) * fm_clampf((4.3f - t) * 4.0f, 0.0f, 1.0f); uint32_t x, k; int32_t e;
    for (x = 0; x < 15u; x++) { uint16_t c = wash(t, (int32_t)x * 16 + 8, 124, &e); for (k = 0; k < 24u; k++) gl_iri[x][k] = swap16(shade(c, (float)k * b)); }
}
static void intro_draw(uint32_t ms)
{
    static const char *const W = "VITXLIE";
    float t = (float)ms * 0.001f, k, out = ease((t - 4.15f) / 0.5f);
    int32_t i, j, x, y, e, u = 8, x0 = 12, y0 = 104;
    if (t < 0.9f) { i = (int32_t)(120.0f * ease(t / 0.55f)); cv_rect(120 - i, 123, 2 * i, 2, C_WHITE); }       /* a line */
    if (t > 0.45f) for (j = 0; j < 16; j++) for (i = 0; i < 16; i++) {      /* a field of points; the wave lights those it passes */
        float dx = (float)(i * 16 + 8 - 120), dy = (float)(j * 16 + 8 - 124), w = (t - 0.45f) * 170.0f - fm_sqrtf(dx * dx + dy * dy), b; uint16_t c;
        if (w < 0.0f || (j > 3 && j < 11)) continue;
        c = wash(t, i * 16 + 8, j * 16 + 8, &e); b = 0.13f + 0.5f * fm_expf(-w * 0.03f);
        if (e >= 0 && e < 60 && t > 1.45f) cv_rect(i * 16 + 7, j * 16 + 7, 2, 2, shade(c, 0.95f - (float)e * 0.012f)); else cv_rect(i * 16 + 7, j * 16 + 7, 2, 2, shade(C_WHITE, b));
    }
    for (i = 0; W[i]; i++) for (j = 0; j < 15; j++) {      /* the name: each block comes in on its own, white, and takes the colour */
        float d = 0.5f + 0.045f * (float)i + 0.4f * hash1(i * 15 + j), a = ease((t - d) / 0.45f), from = hash1(i * 15 + j + 77) < 0.5f ? -150.0f : 150.0f;
        if (!(block(W[i]) >> (14 - j) & 1u) || t < d) continue;
        x = x0 + i * 32 + j % 3 * u; y = y0 + j / 3 * u + (int32_t)(from * (1.0f - a));
        if (a < 0.98f) { int32_t tail = (int32_t)(60.0f * (1.0f - a)); cv_rect(x + 3, from < 0.0f ? y - tail : y + u, 2, tail, shade(C_WHITE, 0.4f)); cv_rect(x, y, u, u, C_WHITE); }
        else cv_rect(x, y, u, u, wash(t, x, y, &e));
    }
    if (t > 1.3f) {                          /* what goes with it: white, still */
        k = ease((t - 1.3f) / 0.45f); cv_rect(84, 92, (int32_t)(144.0f * k), 2, C_WHITE); cv_rect(12, 152, (int32_t)(216.0f * k), 2, shade(C_WHITE, 0.45f));
        cv_rect(12, 66, (int32_t)(68.0f * k), 28, C_WHITE); if (k > 0.9f) big(16, 70, "DARK", 4, C_BLACK);
        k = ease((t - 1.6f) / 0.4f); if (t > 1.6f) big(228 - big_w("BY DROPTA", 3), 162 + (int32_t)(8.0f * (1.0f - k)), "BY DROPTA", 3, k > 0.97f ? C_WHITE : shade(C_WHITE, k));
    }
    if (t > 4.15f) {                         /* and one last wave takes it all away */
        for (j = 0; j < 30; j++) { x = (int32_t)(out * 380.0f) - j * 4; if (x <= 0) continue; cv_rect(0, j * 8, x > 240 ? 240 : x, 8, C_BLACK); if (x < 240) cv_rect(x, j * 8, 6, 8, MCM(M_HOOVER)); }
    }
}

static void strip(uint16_t c)                      /* the four knobs, along the foot; the one being turned rises in its machine's colour */
{
    uint32_t k;
    char b[12];
    for (k = 0; k < 4u; k++) {
        int32_t x = 5 + (int32_t)k * 58, f = clamp(value(k), 0, 127) * 50 / 127, up = (int32_t)(ui.hot[k] * 30.0f);
        const char *n = drum(g.trk) && ui.page == PG_EDIT ? D_EDIT[k] : drum(g.trk) && ui.page == PG_ENV ? D_ENV[k] : K_NAME[ui.page][k];
        if (!n[0]) continue;
        if (up > 0) {
            cv_rect(x, 200 - up, 56, 40 + up, MC(g.trk));
            value_text(k, b);
            if (up > 18) big(x + (56 - big_w(b, 4)) / 2, 178, b, 4, C_INK);
        }
        big(x + 1, 207, n, 2, up ? C_INK : c);
        if ((IS_SEQ(ui.page) || ui.page == PG_LFO || ui.page == PG_ARP || ui.page >= PG_SCALE) && !up) { value_text(k, b); big(x + 1, 223, b, 2, C_WHITE); }
        else { cv_rect(x + 2, 224, 50, 5, up ? shade(MC(g.trk), 0.62f) : shade(c, 0.22f)); cv_rect(x + 2, 224, f, 5, up ? C_INK : c); }
    }
}

static void pic_scale(void)                  /* a piano's octave, C to C. In the scale: lit; the root: in the machine's colour; the chord's notes: marked; what sounds: white */
{
    static const char *const N[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    static const uint8_t W[8] = {0, 2, 4, 5, 7, 9, 11, 0};
    enum { X0 = 10, PX = 28, KW = 25, Y0 = 80, MID = 142, END = 192, CUT = 8 };      /* a white key every PX; CUT: what a black one takes of each neighbour */
    uint16_t me = MC(g.trk), lit = RGB(176, 175, 182), dim = RGB(44, 43, 50);
    int32_t i, o[4], x, y, a, w, in = 0, held = 0, ch = 0; uint32_t k, c = expand(g.trk, 60 + g.root, o); char b[8];
    for (k = 0; k < NV; k++) if (tk[g.trk].v[k].gate) held |= 1 << ((tk[g.trk].v[k].note + 120) % 12);
    if (!g.scale) in = 0xFFF; else for (k = 0; k < SC_N[g.scale]; k++) in |= 1 << ((SC[g.scale][k] + g.root) % 12);
    if (drum(g.trk)) { c = 0; held = 0; }
    for (k = 0; k < c; k++) ch |= 1 << (o[k] % 12);
    /* over it: the chord's notes, or the scale's; and the octave at the right */
    x = 10; a = 0;
    for (i = 0; i < 12; i++) {
        int32_t n = (i + g.root) % 12, m = c > 1u ? ch : in;
        if (!(m >> n & 1) || !g.scale && c < 2u) continue;
        big(x, 57, N[n], 2, i ? held >> n & 1 ? C_WHITE : C_UI : me); x += big_w(N[n], 2) + 8; a = 1;
    }
    if (!a) big(10, 57, "ALL NOTES", 2, C_UI);
    txt(b, "OCT "); if (g.chord && mono(g.trk) && !drum(g.trk)) txt(b, "MONO"); else if (ui.oct > 0) { b[4] = '+'; num(ui.oct, b + 5); } else num(ui.oct, b + 4);
    if (x < 190) big(229 - big_w(b, 2), 57, b, 2, C_WHITE);
#define KEYC(n) (held >> (n) & 1 ? C_WHITE : (n) == g.root ? me : in >> (n) & 1 ? lit : dim)
    for (i = 0; i < 8; i++) {
        int32_t n = W[i], l = i && i != 3 && i != 7, r = i != 2 && i < 6; uint16_t q = KEYC(n);        /* a black key at its left, at its right */
        x = X0 + i * PX; y = held >> n & 1 ? 3 : 0;
        cv_rect(x + (l ? CUT : 0), Y0 + y, KW - (l ? CUT : 0) - (r ? CUT : 0), MID - Y0 - y, q); cv_rect(x, MID, KW, END - MID, q);
        if (!i) { cv_rect(x, Y0 + y, 3, 3, C_BLACK); cv_rect(x, END - 3, 3, 3, C_BLACK); }
        if (i == 7) { cv_rect(x + KW - 3, Y0 + y, 3, 3, C_BLACK); cv_rect(x + KW - 3, END - 3, 3, 3, C_BLACK); }
        if (c > 1u && ch >> n & 1) cv_rect(x + 9, 152, 7, 7, C_BLACK);
        big(x + 8, 170, N[n], 3, in >> n & 1 ? C_BLACK : RGB(104, 103, 112));
        if (r) {                             /* the black one: a gap, with a key in it only when it is in the scale */
            n = (n + 1) % 12; a = x + KW - CUT + 3; w = 2 * CUT + PX - KW - 6;
            if ((in | held) >> n & 1) { cv_rect(a, Y0 + (held >> n & 1 ? 3 : 0), w, MID - Y0 - 3 - (held >> n & 1 ? 3 : 0), held >> n & 1 ? C_WHITE : n == g.root ? me : shade(C_UI, 0.62f)); if (c > 1u && ch >> n & 1) cv_rect(a + w / 2 - 3, MID - 14, 7, 7, C_BLACK); }
        }
    }
#undef KEYC
}
static void pic_mix(void)                    /* eight faders, each with its sound moving inside; its name, and ON or OFF under it. OFF has no colour left */
{
    static const char *const N[NMACH] = {"REE", "ACD", "PSY", "EBM", "PNK", "RMB", "HYP", "STB", "HVR", "CLD", "MTL", "ZAP", "KCK", "SNR", "CLP", "HAT", "TOM", "PRC"};
    uint32_t t, i, few = TPN < PGT; int32_t x, h, l, w = few ? 58 : 30, d = few ? 18 : 10, o = few ? 20 : 9;      /* (four of them: each over its knob, with the whole of its name) */
    for (t = TP0; t < TP0 + TPN; t++) {
        uint32_t off = g.mute[t]; uint16_t c = off ? RGB(70, 68, 78) : MC(t), q = off ? RGB(112, 110, 120) : c; const char *nm = few ? M_NAME[MACH(t)] : N[MACH(t)];
        x = (int32_t)(t - TP0) * w + (few ? 4 : 1); h = g.level[t] * 90 / 127; l = off ? 0 : (int32_t)(fm_minf(1.0f, tk[t].level * g.level[t] / 80.0f) * (float)h);
        if (t == g.trk) cv_rect(x, 47, w - 2, 150, shade(C_UI, 0.22f));
        cv_rect(x + o, 52, d, 90, shade(c, 0.14f)); cv_rect(x + o, 142 - h, d, h, shade(c, 0.4f));
        for (i = 0; (int32_t)i < l; i += 4) cv_rect(x + o, 139 - (int32_t)i, d, 3, c);
        cv_rect(x + o - 5, 140 - h, d + 10, 4, off ? c : C_WHITE);
        cv_rect(x + 3, 151, w - 8, 2, shade(c, 0.35f)); cv_rect(x + 3 + pan[t] * (w - 11) / 127, 149, 3, 6, off ? c : C_WHITE);
        big(few ? x + (w - 2 - big_w(nm, 2)) / 2 : x + 3, 163, nm, 2, q); l = few ? x + 15 : x;
        if (off) big(l + 3, 182, "OFF", 2, q); else { cv_rect(l + 2, 179, 24, 16, c); big(l + 7, 182, "ON", 2, C_INK); }
    }
}
static void plate(int32_t *x, const char *btn, const char *what)      /* a button's name in its plate, and what it does */
{
    int32_t w = big_w(btn, 2);
    cv_rect(*x, 183, w + 6, 14, C_UI); big(*x + 3, 185, btn, 2, C_BLACK); *x += w + 10; big(*x, 185, what, 2, C_WHITE); *x += big_w(what, 2) + 9;
}
static void pic_save(uint32_t now)           /* the eight projects, each with its steps in its machines' colours, and the one chosen in full */
{
    static const char *const ASK[4] = {"", "SAVE AGAIN TO REPLACE", "SEL AGAIN  NOT SAVED YET", "REC AGAIN TO ERASE"};
    uint32_t i, t, k; int32_t x, y; const head_t *h; const song_t *q; char b[12];
    big(10, 6, "PROJECTS", 3, C_UI);
    if (now - ui.msg_t < 900u && ui.msg[0]) big(230 - big_w(ui.msg, 3), 6, ui.msg, 3, C_HOT);
    else if (unsaved) big(230 - big_w("NOT SAVED", 2), 9, "NOT SAVED", 2, shade(C_UI, 0.7f));
    for (i = 0; i < NPROJ; i++) {
        x = 6 + (int32_t)(i % 4u) * 58; y = 28 + (int32_t)(i / 4u) * 46; h = proj(i);
        cv_rect(x, y, 54, 42, i == ui.pslot ? C_WHITE : shade(C_UI, 0.22f)); cv_rect(x + 2, y + 2, 50, 38, C_BLACK);
        num((int32_t)i + 1, b);
        if ((int32_t)i == slot) { cv_rect(x + 2, y + 2, 12, 14, C_UI); big(x + 5, y + 4, b, 2, C_BLACK); } else big(x + 5, y + 4, b, 2, h ? C_WHITE : shade(C_UI, 0.5f));
        if (!h) { cv_rect(x + 22, y + 22, 10, 2, shade(C_UI, 0.4f)); continue; }
        num(h->g.bpm, b); big(x + 50 - big_w(b, 2), y + 4, b, 2, shade(C_UI, 0.8f));
        for (t = 0; t < NT; t++) for (k = 0; k < 16u; k++) if (h->on[t] >> k & 1u) cv_rect(x + 3 + (int32_t)k * 3, y + 16 + (int32_t)t * 2, 2, 1, MCM(h->g.mach[t]));
    }
    h = proj(ui.pslot); q = (int32_t)ui.pslot == slot || !h ? &g : &h->g;          /* an empty slot: what would be saved there */
    big(10, 124, q->name, 4, h ? C_WHITE : shade(C_UI, 0.8f));
    if (q == &g && now - ui.hot_t[1] < 2500u && ui.hot_t[1] | ui.hot_t[2]) cv_rect(10 + ui.cursor * 16, 146, 12, 2, C_HOT);
    if (!h) big(230 - big_w("EMPTY", 2), 124, "EMPTY", 2, shade(C_UI, 0.7f)); else { num(q->bpm, b); big(204 - big_w(b, 3), 124, b, 3, C_WHITE); big(208, 129, "BPM", 2, shade(C_UI, 0.8f)); }
    for (t = 0; t < NT; t++) big(10 + (int32_t)(t % 4u) * 57, 148 + (int32_t)(t / 4u) * 11, M_NAME[q->mach[t]], 2, shade(MCM(q->mach[t]), h ? 1.0f : 0.45f));
    x = 8;
    if (ui.ask && now - ui.ask_t < 3000u) big(10, 185, ASK[ui.ask], 2, C_HOT);
    else { plate(&x, "SAVE", "SAVE"); plate(&x, "SEL", h ? "LOAD" : "NEW"); if (h) plate(&x, "REC", "ERASE"); }
}

/* what is left, about, from the cell's reading: the FM-1's own marks are 531 (empty), 561 (low) and 591 */
static uint32_t bat_pct(int32_t r)
{
    static const int16_t A[5] = {531, 561, 576, 591, 620}; static const uint8_t P[5] = {4, 20, 42, 66, 100}; uint32_t i;
    if (r <= A[0]) return P[0];
    for (i = 1; i < 5u; i++) if (r < A[i]) return P[i - 1u] + (uint32_t)((r - A[i - 1u]) * (P[i] - P[i - 1u]) / (A[i] - A[i - 1u]));
    return 100u;
}
static void battery(uint32_t now)            /* standing under BPM. A bolt with USB in */
{
    static uint8_t low; static const uint8_t BOLT[7] = {0x02, 0x04, 0x0C, 0x1F, 0x06, 0x04, 0x08};
    int32_t v = plat_battery(), r = plat_battery_raw(), i, j; uint32_t q; uint16_t c;
    if (v < 0 || r <= 0) return;
    q = bat_pct(r);
    if (v > 3) low = 0; else if (q < 20u) low = 1; else if (q > 25u) low = 0;       /* (once low, a small rise does not take the warning away) */
    c = !low ? C_UI : now / 450u & 1u ? shade(C_HOT, 0.25f) : C_HOT;
    cv_rect(222, 27, 4, 2, c); cv_rect(219, 29, 10, 15, c); cv_rect(220, 30, 8, 13, C_BLACK);
    if (v > 3) { for (j = 0; j < 7; j++) for (i = 0; i < 5; i++) if (BOLT[j] >> (4 - i) & 1) cv_rect(222 + i, 33 + j, 1, 1, C_WHITE); return; }
    i = ((int32_t)q * 11 + 50) / 100; if (i < 2) i = 2; cv_rect(221, 42 - i, 6, i, low ? c : C_WHITE);
}
static int warns(const char *m)              /* red is for what is lost or did not work */
{
    static const char *const W[8] = {"AGAIN", "HOLD AGAIN", "CLEAR", "ALL CLEAR", "ERROR", "ERASED", "LOAD IT", "TOO LONG"}; uint32_t i, k;
    for (i = 0; i < 8u; i++) { for (k = 0; m[k] && m[k] == W[i][k]; k++) ; if (m[k] == W[i][k]) return 1; }
    return 0;
}
static void pic_glo(uint32_t now)            /* GLO is down: what each button does with it, and how long until another song */
{
    static const char *const B[4] = {"SEQ", "ARP", "SEL", "REC"}, *const W[4] = {"NEW BEAT", "GROOVE", "UNDO", "CLEAR ALL"};
    int32_t i, w = (int32_t)((now - ui.glo_t) * 218u / GLO_MS);
    for (i = 0; i < 4; i++) { cv_rect(11, 14 + i * 41, 58, 27, i == 3 ? shade(C_HOT, 0.8f) : C_UI); big(18, 20 + i * 41, B[i], 3, C_BLACK); big(84, 20 + i * 41, W[i], 3, C_WHITE); }
    cv_rect(11, 184, 218, 1, shade(C_UI, 0.4f));
    big(11, 196, "HOLD", 2, C_UI); big(229 - big_w("NEW SONG", 2), 196, "NEW SONG", 2, C_WHITE);
    cv_rect(11, 216, 218, 10, shade(C_UI, 0.22f)); cv_rect(11, 216, w > 218 ? 218 : w, 10, C_WHITE);
}
static void draw_all(uint32_t now)
{
    uint16_t c = MC(g.trk);
    uint32_t k, on = now - ui.name_t < 700u;
    int32_t w;
    char b[12];
    if (ui.intro) { intro_draw(now - ui.intro_t); return; }
    if (ui.btn >> B_GLO & 1u && !ui.glo_long && now - ui.glo_t > 220u) { pic_glo(now); return; }
    if (ui.page == PG_SAVE) { pic_save(now); strip(C_UI); return; }
    if (IS_GLO(ui.page)) {
        for (k = 0; k < 3u; k++) cv_rect(234, 100 + (int32_t)k * 14, 3, 11, k == GLO_K(ui.page, 0) / 4u ? C_WHITE : shade(C_UI, 0.35f));      /* which of the three */
        for (k = 0; k < 4u; k++) {
            int32_t y = (int32_t)k * 60, hot = ui.hot[k] > 0.05f;
            if (hot) { cv_rect(0, y, 240, 60, MC(g.trk)); cv_rect(0, y + 54, 240 * clamp(value(k), 0, 127) / 127, 6, C_BLACK); }
            else if (k < 3u) cv_rect(12, y + 59, 216, 1, shade(C_UI, 0.3f));
            big(12, y + 19, K_NAME[ui.page][k], 4, hot ? C_BLACK : C_UI); value_text(k, b);
            big(228 - big_w(b, 7), y + 12, b, 7, hot ? C_BLACK : C_WHITE);
        }
        return;
    }
    if (ui.page <= PG_EDIT || IS_MORE(ui.page)) pic_machine(c);
    else if (ui.page == PG_ENV) pic_env(c);
    else if (ui.page == PG_FX) pic_fx(c);
    else if (ui.page == PG_FILT) pic_env(c);
    else if (ui.page == PG_LFO) pic_lfo(c);
    else if (ui.page == PG_ARP || ui.page == PG_ARP2) pic_arp(c);
    else if (ui.page == PG_SCALE) pic_scale();
    else if (ui.page == PG_MIX) pic_mix();
    else pic_seq(now);
    {                                        /* the head: machine and tempo, then what this page adds */
        const char *nm = M_NAME[MACH(g.trk)];
        uint16_t u = IS_SEQ(ui.page) || (ui.page == PG_SCALE || ui.page == PG_MIX) ? C_UI : c;
        int32_t hotb = now - ui.bpm_t < 900u && ui.bpm_t, bw, x;      /* (its right edge is as far in as the name's left one) */
        w = big_w(nm, 4);
        if (on) cv_rect(4, 4, w + 14, 28, c);
        big(11, 8, nm, 4, on ? C_BLACK : c);
        num(ext_clock && ext_step > 0.0f ? (int32_t)(SR * 15.0f / ext_step + 0.5f) : g.bpm, b);
        bw = big_w(b, 3);
        if (hotb) cv_rect(192 - bw, 2, 44 + bw, 23, MC(g.trk));
        big(200 - bw, 6, b, 3, hotb ? C_BLACK : C_WHITE);
        big(207, 11, "BPM", 2, hotb ? C_BLACK : playing && !(tick & 3u) ? C_WHITE : shade(u, 0.8f));
        if (now - ui.msg_t < 1400u && ui.msg[0]) big(212 - big_w(ui.msg, 2), 31, ui.msg, 2, warns(ui.msg) ? C_HOT : C_WHITE);
        else if (IS_SEQ(ui.page)) {          /* pages of 16, the pattern and the step, which set of knobs */
            int32_t len = g.len[g.pat][g.trk], np = (len + PG16 - 1) / PG16, at = tk[g.trk].pos >= 0 ? tk[g.trk].pos / PG16 : -1;
            for (x = 0; x < np; x++) cv_rect(11 + x * 11, 37, 9, 5, x == ui.sel / PG16 ? C_WHITE : x == at ? C_UI : shade(C_UI, 0.35f));
            num(ui.sel + 1, b); { char t[10]; uint32_t q = txt_n(b); txt(t, b); t[q] = '/'; num(len, t + q + 1u); big(212 - big_w(t, 2), 31, t, 2, C_WHITE); x = 212 - big_w(t, 2) - 20; }
            b[0] = (char)('A' + g.pat); b[1] = 0;
            cv_rect(x - 2, 29, 12, 14, now - ui.vary_t < 260u ? C_WHITE : C_UI); big(x + 1, 31, b, 2, C_BLACK);
            for (k = 0; k < 3u; k++) cv_rect(105 + (int32_t)k * 7, 37, 5, 5, k == (uint32_t)(ui.page - PG_STEP) ? C_WHITE : shade(C_UI, 0.45f));
            if (now - ui.hint_t < 3600u && ui.hint_t) {       /* on the way in: what holding its buttons does */
                const char *h = now - ui.hint_t < 1800u ? "HOLD SEQ RANDOM" : "HOLD REC CLEAR";
                cv_rect(104, 27, 136, 17, C_BLACK); big(229 - big_w(h, 2), 31, h, 2, C_UI);
            }
        } else {
            static const char *const T[NPP] = {0, "HOME 3", "ENVELOPE", "LFO", "FX", "ARP"};
            const char *s = ui.page == PG_ARP ? A_NAME[g.p[g.trk][PG_ARP][0] % NAMODE] : ui.page == PG_ARP2 ? "ARP 2" : ui.page == PG_FILT ? "FILTER" : ui.page == PG_MORE ? "HOME 2" : ui.page == PG_MORE2 ? "HOME 4" : ui.page == PG_MIX ? "MIXER" : ui.page == PG_SCALE ? SC_NAME[g.scale] : T[ui.page] ? T[ui.page] : P_NAME[MACH(g.trk)][g.preset[g.trk]];
            if (ui.page == PG_LFO) {
                if (!g.p[g.trk][PG_LFO][1] && (now / 700u & 1u)) s = "TURN DEPTH";       /* at nothing it moves nothing */
                else { txt(b, "LFO "); txt(b + 4, lfo_name(g.trk, 0)); s = b; }
            }
            if (ui.page == PG_SOUND && ui.hint_h && now - ui.hint_h < 5000u) s = "HOLD GLO";       /* just after the start */
            big(212 - big_w(s, 2), 31, s, 2, shade(u, 0.85f));
            if (ui.page == PG_SOUND && s[0] == 'H' && s[4] == ' ') ; else if (ui.page == PG_SOUND) { num(g.preset[g.trk] + 1, b); big(206 - big_w(s, 2) - big_w(b, 2), 31, b, 2, shade(c, 0.4f)); }
            for (k = 0; k < NT; k++) cv_rect(11 + (int32_t)k * 7 + (int32_t)(k / 4u) * 4, 37, 5, 5, k == g.trk ? C_WHITE : shade(c, 0.3f));
            if (recording) cv_rect(106, 35, 8, 8, C_HOT);
        }
    }
    if (!(ui.page != PG_SAVE && IS_SEQ(ui.page) && ui.hint_t && now - ui.hint_t < 3600u)) battery(now);
    strip(IS_SEQ(ui.page) || (ui.page == PG_SCALE || ui.page == PG_MIX) ? C_UI : c);
}

static void hot(uint32_t k) { ui.hot_t[k] = plat_ms(); }
void app_say(const char *a, const char *b) { (void)b; txt_to(ui.msg, a, sizeof ui.msg - 1u); ui.msg[sizeof ui.msg - 1u] = 0; ui.msg_t = plat_ms(); }
static void all_off(void) { uint32_t i; if (arp.count && arpx[arp.m][AX_HOLD]) { arp.down = 0; if (arp.m == g.trk) return; } else arp_stop(); for (i = 0; i < NV; i++) tk[g.trk].v[i].gate = 0; }      /* (an arpeggio on HOLD goes on) */
static void trk_to(int32_t t)                /* past the eighth, the next page */
{
    uint32_t o = TP0; g.trk = (uint8_t)clamp(t, 0, NT - 1); if (TP0 != o) app_say(TP0 ? "TRACK 9-12" : "TRACK 1-8", "");
}
static void go(uint32_t page);
static void intro_start(void) { ui.intro = 1; ui.intro_t = plat_ms(); }

static void turn(uint32_t k, int32_t d)
{
    uint32_t m = g.trk, i;
    step_t *s = cur();
    int32_t up = d > 0;
    if (ui.page != PG_SAVE) unsaved = 1;
    if (ui.page == PG_SCALE) {
        all_off();
        if (k == 0) g.root = (uint8_t)((g.root + (up ? 1 : 11)) % 12); else if (k == 1) g.scale = (uint8_t)clamp(g.scale + (up ? 1 : -1), 0, NSCALE - 1);
        else if (k == 2) g.chord = (uint8_t)clamp(g.chord + (up ? 1 : -1), 0, 4); else g.snap = (uint8_t)up;
    } else if (ui.page == PG_MIX) {
        if (k == 0) { all_off(); trk_to((int32_t)g.trk + (up ? 1 : -1)); ui.sel = 0; }
        else if (k == 1) g.level[m] = (uint8_t)clamp(g.level[m] + d * 2, 0, 127);
        else if (k == 2) { int32_t o = pan[m], q = clamp(o + d * 3, 0, 127); if ((o < 64 && q > 64) || (o > 64 && q < 64)) q = 64; pan[m] = (uint8_t)q; }
        else g.mute[m] = (uint8_t)!up;
    } else if (ui.page == PG_SAVE) {
        ui.ask = 0;
        if (k == 0) ui.pslot = (uint8_t)clamp(ui.pslot + (up ? 1 : -1), 0, NPROJ - 1);
        else if (proj(ui.pslot) && (int32_t)ui.pslot != slot) { app_say("LOAD IT", ""); return; }      /* only the project being played takes a name */
        else if (k == 1) ui.cursor = (uint8_t)clamp(ui.cursor + (up ? 1 : -1), 0, 7);
        else if (k == 2) {
            static const char AB[] = " ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-"; int32_t j = 0, L = (int32_t)sizeof AB - 1;
            for (i = (uint32_t)txt_n(g.name); i <= ui.cursor; i++) g.name[i] = ' ';
            if (i > txt_n(g.name)) g.name[i] = 0;
            g.name[8] = 0;
            while (j < L && AB[j] != g.name[ui.cursor]) j++;
            g.name[ui.cursor] = AB[(j + (up ? 1 : L - 1)) % L]; unsaved = 1;
        } else { txt(g.name, SONGS[(uint32_t)(rand01() * 16.0f) & 15u]); unsaved = 1; }
    } else if (ui.page == PG_ARP && k == 2u) arpx[m][AX_LEN] = (uint8_t)clamp(arpx[m][AX_LEN] + (up ? 1 : -1), 0, NLEN - 1);
    else if (ui.page == PG_FILT) {
        uint8_t *q = flt[m]; int32_t o = q[k];
        if (k == 2u) { q[2] = (uint8_t)clamp(o + (up ? 1 : -1), 0, NFL - 1);      /* what was open stays open: a high-pass is, at the other end */
            if (q[2] == FL_HP && o != FL_HP && q[0] == 127u) q[0] = 0; else if (q[2] != FL_HP && o == FL_HP && !q[0]) q[0] = 127; if (q[2] == FL_BP && (q[0] == 127u || !q[0])) q[0] = 72;
        } else { q[k] = (uint8_t)clamp(o + d * 2, 0, 127); if (k == 3u && ((o < 64 && q[3] > 64) || (o > 64 && q[3] < 64))) q[3] = 64; }
    }
    else if (IS_MORE(ui.page)) { uint8_t *q = mo(m, ui.page, k); int32_t o = *q; *q = (uint8_t)(ui.page == PG_MORE2 && !k ? clamp(o + (up ? 1 : -1), 40, 88) : clamp(o + d * 2, 0, 127)); if (ui.page == PG_MORE && k == 2u && ((o < 64 && *q > 64) || (o > 64 && *q < 64))) *q = 64; }
    else if (ui.page == PG_ARP2) {
        if (!k) g.p[m][PG_ARP][2] = (uint8_t)clamp(g.p[m][PG_ARP][2] + (up ? 1 : -1), 0, 3);
        else if (k == 1u) { arpx[m][AX_HOLD] = (uint8_t)up; if (!up && !arp.down && arp.m == m) arp_stop(); }
        else arpx[m][k] = (uint8_t)clamp(arpx[m][k] + d * 2, 0, 127);
    } else if (ui.page == PG_LFO && k == 3u) {       /* (a clap has no pitch, a clap and a hat no body: gone past) */
        int32_t v = g.p[m][PG_LFO][3], q = up ? 1 : -1; v += q; if ((MACH(m) == M_CLAP && v == LT_PITCH) || ((MACH(m) == M_CLAP || MACH(m) == M_HAT) && v == LT_SUB)) v += q;
        g.p[m][PG_LFO][3] = (uint8_t)clamp(v, 0, NLT - 1);
    } else if (ui.page < NPP) g.p[m][ui.page][KP(ui.page, k)] = (uint8_t)clamp(g.p[m][ui.page][KP(ui.page, k)] + (PMAX[ui.page][k] < 30u ? (up ? 1 : -1) : d * 2), 0, PMAX[ui.page][k]);
    else if (IS_SEQ(ui.page)) {
        uint32_t q = (ui.page - PG_STEP) * 4u + k;
        if (q != 2u && q != 7u && q < 10u) { ui.held_used = 1; s->on = 1; }          /* the step under the cursor */
        switch (q) {
        case 0: { int32_t dd = clamp(s->note[0] + d, 12, 108) - s->note[0]; for (i = 0; i < 4u; i++) if (s->note[i] >= 0) s->note[i] = (int8_t)clamp(s->note[i] + dd, 0, 120); break; }
        case 1: s->vel = (uint8_t)clamp(s->vel + d * 2, 1, 127); break;
        case 2: len_set(m, len_next(g.len[g.pat][m], up)); if (ui.sel >= (int32_t)g.len[g.pat][m]) ui.sel = (int8_t)(g.len[g.pat][m] - 1); break;
        case 3: s->len = (uint8_t)clamp(s->len + d, 1, 16); break;
        case 4: s->slide = (uint8_t)up; break;
        case 5: s->chance = (uint8_t)clamp(s->chance + d * 2, 0, 127); break;
        case 6: s->rep = (uint8_t)clamp(s->rep + (up ? 1 : -1), 1, 4); break;
        case 7: { uint32_t len = g.len[g.pat][m]; step_t t; if (up) { t = *stp(m, len - 1u); for (i = len - 1u; i; i--) *stp(m, i) = *stp(m, i - 1u); *stp(m, 0) = t; } else { t = *stp(m, 0); for (i = 0; i + 1u < len; i++) *stp(m, i) = *stp(m, i + 1u); *stp(m, len - 1u) = t; } break; }
        case 8: case 9: { uint8_t *w = q == 8u ? &s->tone : &s->move; if (!*w && up) *w = g.p[m][0][q == 8u ? 0 : 2]; *w = (uint8_t)clamp(*w + d * 2, 0, 127); break; }
        case 10: g.vary[m] = (uint8_t)clamp(g.vary[m] + d * 2, 0, 127); break;
        default: g.level[m] = (uint8_t)clamp(g.level[m] + d * 2, 0, 127); }
    } else switch (GLO_K(ui.page, k)) {
        case 0: g.bpm = (uint8_t)clamp(g.bpm + d, 60, 200); break;
        case 1: g.swing = (uint8_t)clamp(g.swing + d * 2, 0, 127); break;
        case 2: gx[GX_HUMAN] = (uint8_t)clamp(gx[GX_HUMAN] + d * 2, 0, 127); break;
        case 3: g.shift = (int8_t)clamp(g.shift + (up ? 1 : -1), -24, 24); break;
        case 4: { int32_t o = gx[GX_FILTER], w = clamp(o + d * 2, 0, 127); if ((o < 64 && w > 64) || (o > 64 && w < 64)) w = 64; gx[GX_FILTER] = (uint8_t)w; break; }
        case 5: gx[GX_GLUE] = (uint8_t)clamp(gx[GX_GLUE] + d * 2, 0, 127); break;
        case 6: gx[GX_ECHO] = (uint8_t)clamp(gx[GX_ECHO] + (up ? 1 : -1), 0, NECHO - 1); break;
        case 7: gx[GX_ROOM] = (uint8_t)clamp(gx[GX_ROOM] + d * 2, 0, 127); break;
        case 8: gx[GX_CLICK] = (uint8_t)up; break;
        case 9: g.chan = (uint8_t)clamp(g.chan + (up ? 1 : -1), 0, 9); break;
        case 10: cfg_glow = (uint8_t)up; cfg_dirty = 1; break;
        default: cfg_start = (uint8_t)clamp(cfg_start + (up ? 1 : -1), 0, 2); cfg_dirty = 1; }
    if (IS_SEQ(ui.page)) base_take(m);
    if (ui.page == PG_ARP && !k && !g.p[m][PG_ARP][0] && arp.m == m) arp_stop();
    hot(k);
}

/* a note into the sequence: while it plays, on the step nearest to it; stopped, on the step shown, and on to the next */
static void rec1(int32_t n, uint32_t vel)
{
    uint32_t m = g.trk, len = g.len[g.pat][m], j = 0;
    int32_t at = playing ? (int32_t)((tick + (!ext_clock && step_left < step_samples() * 0.4f)) % len) : ui.sel;
    step_t *q = stp(m, (uint32_t)at);
    if (at == ui.rec_step && ui.rec_n && q->on && !mono(m)) while (j < 3u && q->note[j] >= 0) j++;
    else { q->note[1] = q->note[2] = q->note[3] = -1; q->len = 1; q->slide = 0; q->rep = 1; q->chance = 127; q->tone = q->move = 0; }
    q->note[j] = (int8_t)n; q->on = 1; q->vel = (uint8_t)vel;
    ui.rec_step = (int8_t)at; ui.rec_n++; ui.sel = (int8_t)at; ui.rec_key = n; ui.rec_tick = tick;
    base_take(m);
}
static void rec_note(int32_t n, uint32_t vel) { int32_t o[4]; uint32_t i, c = expand(g.trk, n, o); for (i = 0; i < c; i++) rec1(o[i], vel); ui.rec_key = n; }
static void rec_release(int32_t n, uint32_t keys)
{
    uint32_t m = g.trk, len = g.len[g.pat][m];
    if (playing) { if (n == ui.rec_key && ui.rec_step >= 0) { stp(m, (uint32_t)ui.rec_step)->len = (uint8_t)clamp((int32_t)(tick - ui.rec_tick) + 1, 1, 16); base_take(m); } }
    else if (!keys && ui.rec_n) ui.sel = (int8_t)((uint32_t)(ui.sel + 1) % len);
    if (!keys) ui.rec_n = 0;
}

static void go(uint32_t page)
{
     ui.page = (uint8_t)page; memset(ui.hot_t, 0, sizeof ui.hot_t); ui.held = -1; all_off(); }

static void solo(uint32_t t)
{
    uint32_t q, alone = !g.mute[t];
    for (q = 0; q < NT; q++) if (q != t && !g.mute[q]) alone = 0;
    for (q = 0; q < NT; q++) g.mute[q] = (uint8_t)(!alone && q != t);
}
static void input(void)
{
    static const uint8_t WK[16] = PLAT_WHITE_KEYS, BK[11] = PLAT_BLACK_KEYS;
    uint32_t keys = plat_keys(), btn = plat_buttons(), dn = btn & ~ui.btn, up = ui.btn & ~btn, now = plat_ms(), k, i, lit = 0, m, was_seq;
    int32_t e;
    if (ui.intro) {                          /* anything pressed goes straight in */
        if (dn || (keys & ~ui.keys)) ui.intro = 0;
        for (k = 0; k < NE; k++) (void)plat_enc((int)k);
        ui.keys = keys; ui.btn = btn; plat_leds(0, 0);
        return;
    }
    for (k = 0; k < NKEYS; k++) {
        uint32_t bit = 1u << k, is = keys & bit, was = ui.keys & bit;
        int32_t n = 53 + (int32_t)k + 12 * ui.oct - (bass(g.trk) ? 24 : 0), s = -1;
        if (!is == !was) continue;
        if (ui.page == PG_MIX) { for (i = 0; i < 16u; i++) if (WK[i] == k && is && i % PGT < TPN) { if (i < PGT) g.mute[TP0 + i] ^= 1u; else solo(TP0 + i - PGT); } continue; }      /* white keys: 1 to 8 mute, 9 to 16 alone; of the page shown */
        if (ui.page == PG_SAVE) { for (i = 0; i < NPROJ; i++) if (WK[i] == k && is) { ui.pslot = (uint8_t)i; ui.ask = 0; } continue; }
        if (IS_SEQ(ui.page) && !recording) { /* the 16 white keys are the steps, the first eight black ones mute the tracks */
            for (i = 0; i < TPN; i++) if (BK[i] == k && is) g.mute[TP0 + i] ^= 1u;
            if (BK[PGT] == k && is) solo(g.trk);              /* the ninth: the track shown alone, or all again */
            for (i = 0; i < 16u; i++) if (WK[i] == k) s = (int32_t)i + ui.sel / PG16 * PG16;
            if (s < 0 || s >= g.len[g.pat][g.trk]) continue;
            if (is) { ui.sel = (int8_t)s; ui.held = s; ui.held_used = !cur()->on; cur()->on = 1; }
            else { if (!ui.held_used && ui.held == s) stp(g.trk, (uint32_t)s)->on = 0; ui.held = -1; }
            base_take(g.trk);
        } else if (is) {
            live_on(g.trk, n, 0.85f, mono(g.trk) && tk[g.trk].v[0].gate);
            if (recording) rec_note(n, 108);
        } else { live_off(g.trk, n); if (recording) rec_release(n, keys); }
    }
    if (ui.page == PG_SAVE && (dn & (1u << B_SAVE | 1u << B_SEL | 1u << B_REC))) {    /* anything that would lose work asks once more */
        uint32_t what = dn >> B_SAVE & 1u ? 1u : dn >> B_SEL & 1u ? 2u : 3u, sure = ui.ask == what && now - ui.ask_t < 3000u;
        int used = proj(ui.pslot) != 0;
        ui.ask = 0; ui.msg_t = 0;
        if (what == 1u) { if (used && (int32_t)ui.pslot != slot && !sure) ui.ask = 1; else { { int e = proj_save(ui.pslot); app_say(!e ? "SAVED" : e == -2 ? "TOO LONG" : "ERROR", ""); } } }
        else if (what == 2u) { if (unsaved && !sure) ui.ask = 2; else if (used) { app_say(proj_load(ui.pslot) == 0 ? "LOADED" : "ERROR", ""); ui.sel = 0; } else { proj_new(); ui.sel = 0; app_say("NEW", ""); } }
        else if (used) { if (!sure) ui.ask = 3; else { app_say(proj_erase(ui.pslot) == 0 ? "ERASED" : "ERROR", ""); if (slot == (int32_t)ui.pslot) { slot = -1; unsaved = 1; slot_keep(); } } }
        ui.ask_t = now; dn &= ~(1u << B_SAVE | 1u << B_SEL | 1u << B_REC);
    }
    if (btn >> B_GLO & 1u && !(dn >> B_GLO & 1u) && ui.glo_long < 2u && dn & (1u << B_SEQ | 1u << B_ARP | 1u << B_SEL)) {     /* with GLO down: SEQ another beat, ARP a groove, SEL takes it back; all the machines, the pattern being heard */
        uint32_t what = dn >> B_SEQ & 1u ? 0u : dn >> B_ARP & 1u ? 1u : 2u;
        dn &= ~(1u << B_SEQ | 1u << B_ARP | 1u << B_SEL); ui.glo_long = 1; ui.seq_long = 2; ui.sel_long = 1; ui.hint_h = 0; recording = 0;
        rnd = (rnd ^ now * 2654435761u) | 1u;
        if (what == 0) song_beat(); else if (what == 1u) song_groove(); else song_undo();
        ui.back = PG_SOUND; ui.seq_page = 0; if (!IS_SEQ(ui.page)) go(PG_STEP); ui.hint_t = 0; ui.sel = 0; ui.vary_t = now; app_say(what == 0 ? "NEW BEAT" : what == 1u ? "GROOVE" : "UNDO", "");
    }
    if (dn >> B_HOME & 1u) go(ui.page == PG_SOUND ? PG_MORE : ui.page == PG_MORE ? PG_EDIT : ui.page == PG_EDIT ? PG_MORE2 : PG_SOUND);         /* the machine being played: all its knobs, four at a time */
    if (dn >> B_SAVE & 1u) {                 /* the projects, on the one being played or the first free */
        uint32_t q = 0;
        if (slot < 0) while (q < NPROJ - 1u && proj(q)) q++;
        ui.pslot = (uint8_t)(slot >= 0 ? (uint32_t)slot : q); ui.ask = 0; go(PG_SAVE);
    }
    { static const uint8_t PB[6][2] = {{B_EDIT, PG_MIX}, {B_ENV, PG_ENV}, {B_LFO, PG_LFO}, {B_FX, PG_FX}, {B_ARP, PG_ARP}, {B_GLO, PG_GLO}};
      for (i = 0; i < 6u; i++) if (dn >> PB[i][0] & 1u) { go(PB[i][1] == PG_ENV ? (ui.page == PG_ENV ? PG_FILT : ui.page == PG_FILT ? PG_SOUND : PG_ENV) : PB[i][1] == PG_GLO ? (ui.page == PG_GLO ? PG_GLO2 : ui.page == PG_GLO2 ? PG_GLO3 : ui.page == PG_GLO3 ? PG_SOUND : PG_GLO) : ui.page == PB[i][1] ? (PB[i][1] == PG_ARP ? PG_ARP2 : PG_SOUND) : ui.page == PG_ARP2 && PB[i][1] == PG_ARP ? PG_SOUND : PB[i][1]); break; } }      /* (ARP has two pages, GLO three) */
    if (dn >> B_GLO & 1u) { ui.glo_t = now; ui.glo_long = 0; }
    if (btn >> B_GLO & 1u && !ui.glo_long && dn >> B_REC & 1u) {           /* GLO and REC: all of it blank */
        ui.glo_long = 1; ui.rec_long = 1; dn &= ~(1u << B_REC); recording = 0; ui.hint_h = 0; ui.back = PG_SOUND; go(PG_STEP); ui.seq_page = 0; ui.hint_t = 0;
        if (unsaved && !(ui.blank_ask && now - ui.blank_ask < 5000u)) { ui.blank_ask = now; app_say("AGAIN", ""); }
        else { song_blank(); ui.blank_ask = 0; ui.sel = 0; app_say("ALL CLEAR", ""); }
    }
    if (btn >> B_GLO & 1u && !ui.glo_long && now - ui.glo_t > GLO_MS) {      /* GLO held: another song, on every machine. What was not saved is asked about once */
        ui.glo_long = 2; go(PG_SOUND); ui.hint_h = 0;
        if (unsaved && !(ui.glo_ask && now - ui.glo_ask < 5000u)) { ui.glo_ask = now; app_say("HOLD AGAIN", ""); }
        else { rnd = (rnd ^ now * 2654435761u) | 1u; song_random(); ui.glo_ask = 0; ui.sel = 0; app_say(STYLE[style_now].name, ""); ui.vary_t = now; }
    }
    if (dn >> B_SEQ & 1u) {                  /* SEQ goes in, and comes back out to where it was */
        ui.seq_t = now; ui.seq_long = 0;
        if (!IS_SEQ(ui.page)) { ui.back = ui.page == PG_SAVE ? (uint8_t)PG_SOUND : ui.page; go(PG_STEP + ui.seq_page); ui.seq_long = 2; ui.hint_t = now; }
    }
    if (btn >> B_SEQ & 1u && IS_SEQ(ui.page) && ui.seq_long != 2u && now - ui.seq_t > (ui.seq_long ? 900u : 450u)) {      /* held: a variation, and another for as long as it stays down */
        ui.seq_long = 1; ui.seq_t = now; vary(g.trk); ui.vary_t = now; app_say("RANDOM", "");
    }
    if (up >> B_SEQ & 1u && !ui.seq_long && IS_SEQ(ui.page)) go(ui.back);
    was_seq = IS_SEQ(ui.page);
    if (dn >> B_SEL & 1u && !was_seq) go(ui.page == PG_SCALE ? PG_SOUND : PG_SCALE);
    if (dn >> B_SEL & 1u) { ui.sel_t = now; ui.sel_long = was_seq ? 0 : 1; }
    if (btn >> B_SEL & 1u && !ui.sel_long && IS_SEQ(ui.page) && now - ui.sel_t > 500u) {       /* on SEQ, held: back to the sequence as written */
        ui.sel_long = 1; if (undo_m == (int32_t)g.trk && undo_p == g.pat) { memcpy(sq[g.pat][g.trk], undo, sizeof undo); base_take(g.trk); } else { memcpy(sq[g.pat][g.trk], base[g.trk], sizeof base[0]); g.len[g.pat][g.trk] = blen[g.trk]; ui.sel = 0; } ui.vary_t = now; app_say("ORIGINAL", "");
    }
    if (up >> B_SEL & 1u && !ui.sel_long && IS_SEQ(ui.page)) { ui.sel_long = 1; ui.seq_page = (uint8_t)((ui.seq_page + 1u) % 3u); ui.page = (uint8_t)(PG_STEP + ui.seq_page); memset(ui.hot_t, 0, sizeof ui.hot_t); }      /* its next four knobs */
    if (dn >> B_PLAY & 1u) { ext_clock = 0; if (playing) stop_req = 1; else start_req = 1; }
    if (dn >> B_REC & 1u) { recording = !recording; ui.rec_n = 0; ui.rec_step = -1; all_off(); ui.rec_t = now; ui.rec_long = IS_SEQ(ui.page) ? 0 : 1; }
    if (btn >> B_REC & 1u && !ui.rec_long && IS_SEQ(ui.page) && !keys && now - ui.rec_t > 700u) {       /* on SEQ, held: this machine's sequence is wiped (SEL held brings it back) */
        ui.rec_long = 1; recording = 0; seq_clear(g.trk); ui.sel = 0; ui.vary_t = now; app_say("CLEAR", "");
    }
    if (IS_SEQ(ui.page) && !recording && (dn & (1u << B_OCTDN | 1u << B_OCTUP))) {   /* on SEQ, the page of 16 */
        int32_t len = g.len[g.pat][g.trk], q = ui.sel + (dn >> B_OCTUP & 1u ? PG16 : -PG16);
        if (q >= 0 && q / PG16 <= (len - 1) / PG16) ui.sel = (int8_t)clamp(q, 0, len - 1);
        dn &= ~(1u << B_OCTDN | 1u << B_OCTUP);
    }
    if (dn >> B_OCTDN & 1u) { ui.oct = (int8_t)clamp(ui.oct - 1, -2, 2); all_off(); }
    if (dn >> B_OCTUP & 1u) { ui.oct = (int8_t)clamp(ui.oct + 1, -2, 2); all_off(); }
    if ((e = plat_enc(EN_ALGO))) { all_off();   /* the machine; on SEQ the track */
        if (IS_SEQ(ui.page) || ui.page == PG_MIX) trk_to((int32_t)g.trk + (e > 0 ? 1 : -1)); else if (ANY(g.trk)) mach_set(g.trk, (uint32_t)((int32_t)MACH(g.trk) + (e > 0 ? 1 : NMACH - 1)) % NMACH);
        else mach_set(g.trk, M_KICK + (MACH(g.trk) - M_KICK + (e > 0 ? 1u : NMACH - M_KICK - 1u)) % (NMACH - M_KICK)); ui.sel = (int8_t)clamp(ui.sel, 0, g.len[g.pat][g.trk] - 1); ui.name_t = now; }
    if ((e = plat_enc(EN_PRESET))) {         /* on SEQ the pattern, else the sound */
        if (IS_SEQ(ui.page)) { g.pat = (uint8_t)clamp(g.pat + (e > 0 ? 1 : -1), 0, NPAT - 1); base_all(); ui.sel = 0; }
        else { unsaved = 1; preset_load(g.trk, (uint32_t)clamp(g.preset[g.trk] + (e > 0 ? 1 : -1), 0, NPRE - 1)); ui.name_t = now; }
    }
    if ((e = plat_enc(EN_SELECT)) && !IS_SEQ(ui.page)) { g.bpm = (uint8_t)clamp(g.bpm + e, 60, 200); ui.bpm_t = now; unsaved = 1; }
    else if (e) { int32_t len = g.len[g.pat][g.trk]; ui.sel = (int8_t)(((ui.sel + e) % len + len) % len); }
    for (k = 0; k < 4u; k++) if ((e = plat_enc((int)(EN_K1 + k)))) turn(k, e);
    ui.keys = keys; ui.btn = btn;
    if (IS_SEQ(ui.page) && !recording) {
        for (k = 0; k < 16u; k++) { uint32_t q = k + (uint32_t)(ui.sel / PG16 * PG16); if (q < g.len[g.pat][g.trk] && ((uint32_t)(stp(g.trk, q)->on != 0) ^ (uint32_t)(tk[g.trk].pos == (int32_t)q))) lit |= 1u << WK[k]; }
        for (m = 0; m < TPN; m++) if (!g.mute[TP0 + m]) lit |= 1u << BK[m];
    } else if (ui.page == PG_MIX) { for (m = 0; m < TPN; m++) if (!g.mute[TP0 + m]) lit |= 1u << WK[m]; }
    else lit = keys;
    { static const uint8_t PB[NPG] = {B_HOME, B_HOME, B_ENV, B_LFO, B_FX, B_ARP, B_SEQ, B_SEQ, B_SEQ, B_GLO, B_SEL, B_EDIT, B_ARP, B_HOME, B_HOME, B_GLO, B_GLO, B_ENV, B_SAVE}; plat_glow(1); plat_play_red(recording); plat_leds(1u << PB[ui.page] | (g.p[g.trk][PG_ARP][0] ? 1u << B_ARP : 0u) | (playing ? 1u << B_PLAY : 0u) | (recording ? 1u << B_REC : 0u), lit); }
}
void app_input_only(void) { input(); }
void app_splash(void) { lcd_fill(0, 0, 240, 240, C_BLACK); }
void app_ui_init(void) { ui.held = -1; ui.rec_step = -1; ui.lane[g.trk] = 1.0f; intro_start(); }

void app_frame(void)
{
    uint32_t glow, was, now = plat_ms(), s, k, rows = CV_MAX / 240u;
    input();
    if (ui.keys || ui.btn || playing || ui.intro) ui.busy_t = now;
    for (k = 0; k < 4u; k++) if (ui.hot[k] > 0.0f) ui.busy_t = now;
    if (now - ui.last < (now - ui.busy_t > 20000u ? 50u : 33u)) return;
    ui.t += (float)(now - ui.last) * 0.001f; if (ui.t > 1000.0f) ui.t = 0.0f;
    was = ui.last; ui.last = now;
    if (ui.intro && now - ui.intro_t >= INTRO_MS) ui.intro = 0;
    if (ui.intro) ui.hint_h = now;
    if (cfg_dirty && !IS_GLO(ui.page)) slot_keep();
    if (ui.intro) ; else if (ui.boot_kept < 2u && ++ui.boot_kept == 2u) slot_keep();       /* the count of starts, once the intro is over (never while starting) */
    ui.lev += (fm_minf(1.0f, tk[g.trk].level * 1.7f) - ui.lev) * 0.5f; ui.beat = tk[g.trk].beat;
    for (k = 0; k < 4u; k++) { float to = ui.hot_t[k] && now - ui.hot_t[k] < 900u ? 1.0f : 0.0f; ui.hot[k] += (to - ui.hot[k]) * (to > 0.5f ? 0.6f : 0.4f); if (ui.hot[k] < 0.03f) ui.hot[k] = 0.0f; }
    {                                        /* what the pictures follow */
        float dt = fm_minf(0.1f, (float)(now - was) * 0.001f), h = 0.0f;
        for (k = 0; k < 8u; k++) ui.k[k] += ((float)g.p[g.trk][k / 4u][k & 3u] / 127.0f - ui.k[k]) * 0.3f;
        for (k = 0; k < 4u; k++) ui.x[k] += ((k ? (float)more[g.trk][k] / 127.0f : ((float)more[g.trk][0] - 64.0f) / 24.0f) - ui.x[k]) * 0.3f;
        for (k = 0; k < 4u; k++) ui.y[k] += ((k == M2_DECAY ? ((float)more2[g.trk][k] - 64.0f) / 64.0f : (float)more2[g.trk][k] / 127.0f) - ui.y[k]) * 0.3f;
        if (drum(g.trk)) ui.k[3] = fm_maxf(ui.k[3], ui.k[4]);           /* (a drum's CRUSH breaks it up too) */
        if (ui.page <= PG_EDIT || IS_MORE(ui.page)) for (k = 0; k < 4u; k++) h = fm_maxf(h, ui.hot[k]);
        ui.lv = fm_maxf(fm_minf(1.0f, ui.lev * (1.0f + ui.x[1] * (1.2f * tk[g.trk].pun - 0.3f))), 0.45f * h);
        ui.cut += ((ui.lev > 0.03f ? tk[g.trk].cut : 1.2f + 8.3f * ui.k[0]) - ui.cut) * 0.5f;
        ui.ph += dt * (0.4f + 2.2f * ui.k[2]); if (ui.ph > 600.0f) ui.ph -= 600.0f;
        ui.roll += dt * (0.45f + 0.9f * ui.lv); if (ui.roll > 100.0f) ui.roll -= 100.0f;
    }
    ui.fl += ((ui.page == PG_FILT ? 1.0f : 0.0f) - ui.fl) * (ui.page == PG_FILT || ui.page == PG_ENV ? 0.38f : 1.0f);
    for (k = 0; k < NT; k++) ui.lane[k] += ((k == g.trk ? 1.0f : 0.0f) - ui.lane[k]) * 0.4f;
    if (rows > 80u) rows = 80u;
    gl_many = ui.intro; glow = ui.intro || cfg_glow && (ui.page < NPP || ui.page == PG_FILT || ui.page == PG_ARP2 || IS_MORE(ui.page)) && !lod && !(ui.btn >> B_GLO & 1u && !ui.glo_long);          /* (the light goes first when the processor is short) */
    ui.odd ^= 1u; gl_x0 = GW; gl_x1 = 0; gl_y0 = 168u;
    for (k = 0; k < 4u; k++) if (ui.hot[k] > 0.0f) { if (gl_x0 == GW) gl_x0 = (uint8_t)((4u + k * 58u) / 4u); gl_x1 = (uint8_t)((61u + k * 58u) / 4u + 1u); }
    if (ui.intro) intro_light(now - ui.intro_t);
    else if (glow) for (k = 0; k < 24u; k++) gl_lut[k] = swap16(shade(MC(g.trk), (float)k * (0.03f + 0.03f * ui.k[4] * (float)!drum(g.trk) + 0.045f * ui.y[0])));
    for (s = 0; s < 240u; s += rows) {
        cv_begin(240, 240u - s < rows ? 240u - s : rows, C_BLACK);
        cv_oy = -(int32_t)s;
        draw_all(now);
        if (glow) { cv_oy = 0; if (ui.odd) glow_take(s, rows); glow_lay(s, rows); }
        cv_blit(0, s);
    }
    if (glow) { if (ui.odd) glow_blur(); } else memset(gl_now, 0, sizeof gl_now);
}
