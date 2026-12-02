/*
 * SPACBRACK brick race - SDL2 port (Android APK, also builds for PC).
 *
 * Same idea as test/frontend.c: the real src/main.c runs unchanged against
 * the stand-in Neo Geo headers in test/stubs.  Every VRAM and palette write
 * lands in a fake VRAM; once per frame (waitVBlank) this file draws that
 * VRAM with the real art, plays the sound commands the game sent, and reads
 * the pads, keyboard and touch screen back into the Neo Geo joypad bits.
 *
 * Music: the CD audio tracks, as Ogg files (assets/music/trackNN.ogg).
 * Effects: the same WAVs the Neo Geo build encodes (assets/sfx/NAME.wav).
 * Saves: the backup-memory blocks go to a file in the app's data folder.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "SDL.h"
#include "neocore.h"
#include "DATlib.h"

#define STB_VORBIS_NO_STDIO
#define STB_VORBIS_HEADER_ONLY
#include "stb_vorbis.c"     /* the decoder itself is built from port/vorbis.c */

/* the game itself, with its main() renamed */
#define main game_main
#include "main.c"
#undef main

static void port_snd(BYTE cmd);
static void port_cdda(int op, BYTE track);
#define SND_WRITE(cmd) port_snd(cmd)
#define CDDA_PLAY(t)   port_cdda(0, (t))
#define CDDA_PAUSE()   port_cdda(1, 0)
#define CDDA_RESUME()  port_cdda(2, 0)
#include "sound.c"

static BYTE port_card(BYTE cmd, BYTE sub, BYTE *buf);
#define SAVE_CARD(cmd, sub, buf) port_card((cmd), (sub), (buf))
#include "save.c"

#include "assets_gen.h"

unsigned char stub_in[8];
ushort LSPCmode;

/* ---- art the game expects (tile word = picture id << 10 | tile index) ---- */
static ushort bg_map[20 * 14 * 2], gl_map[38 * 2 * 2], cd_map[40 * 4 * 2];
paletteInfo tt_bg_Palettes = { 1, { 0 } };
paletteInfo tt_glyphs_Palettes = { 1, { 0 } };
paletteInfo tt_fix_Palettes = { 1, { 0 } };
paletteInfo tt_cards_Palettes = { 1, { 0 } };
const pictureInfo tt_bg = { 14 * 4, 20, 14, &tt_bg_Palettes, { bg_map, bg_map, bg_map, bg_map } };
const pictureInfo tt_glyphs = { 2 * 4, 38, 2, &tt_glyphs_Palettes, { gl_map, gl_map, gl_map, gl_map } };
const pictureInfo tt_cards = { 4 * 4, 40, 4, &tt_cards_Palettes, { cd_map, cd_map, cd_map, cd_map } };

static WORD ng(const unsigned char *c) { return ng5((WORD)(c[0] >> 3), (WORD)(c[1] >> 3), (WORD)(c[2] >> 3)); }

static void fake_palettes(void)
{
    paletteInfo *f = &tt_fix_Palettes, *b = &tt_bg_Palettes;
    int k;
    for (k = 1; k < 16; k++) f->data[k] = ng(ROLE_REF[k]);
    for (k = 0; k < BG_NPHASE; k++) b->data[1 + k] = ng(BG_PHASE_KEY[k]);
    b->data[7] = ng(BG_VLINE_KEY);
    b->data[8] = ng(BG_FLOOR_KEY);
}

/* ---- fake hardware ---- */
static WORD vram[0x10000];
static WORD pal_ram[256 * 16];
static WORD bgc;
static picture *pic;

void stub_bg(WORD c) { bgc = c; }
void stub_pal(int n, int c, const void *d) { if (n >= 0 && n + c <= 256) memcpy(&pal_ram[n * 16], d, (size_t)c * 32); }
void stub_vram(WORD a, WORD d) { vram[a] = d; }

void initGfx(void)
{
    int k;
    for (k = 0; k < 20 * 14; k++) { bg_map[k * 2] = (ushort)((1 << 10) | k); bg_map[k * 2 + 1] = 0; }
    for (k = 0; k < 38 * 2; k++) { gl_map[k * 2] = (ushort)((2 << 10) | k); gl_map[k * 2 + 1] = 0; }
    for (k = 0; k < 40 * 4; k++) { cd_map[k * 2] = (ushort)((3 << 10) | k); cd_map[k * 2 + 1] = 0; }
    fake_palettes();
}
void clearFixLayer(void) { int k; for (k = 0; k < 0x500; k++) vram[0x7000 + k] = 0x0020; }
void fixPrint(ushort x, ushort y, ushort pal, ushort bank, const char *buf) { (void)x; (void)y; (void)pal; (void)bank; (void)buf; }
void pictureInit(picture *p, const pictureInfo *pi, ushort bs, ushort bp, short x, short y, ushort f)
{
    p->baseSprite = bs; p->basePalette = bp; p->posX = x; p->posY = y; p->currentFlip = f;
    p->info = pi; p->shown = 1; pic = p;
}
void pictureHide(picture *p) { p->shown = 0; }
void pictureShow(picture *p) { p->shown = 1; }
void SCClose(void) {}

/* ---- video ---- */
#define SW 320
#define SH 224
static SDL_Window *win;
static SDL_Renderer *ren;
static SDL_Texture *tex;
static Uint32 fb[SW * SH];

static Uint32 ngc(WORD w)
{
    int r = ((w >> 7) & 0x1e) | ((w >> 14) & 1);
    int g = ((w >> 3) & 0x1e) | ((w >> 13) & 1);
    int b = ((w << 1) & 0x1e) | ((w >> 12) & 1);
    r = r << 3 | r >> 2; g = g << 3 | g >> 2; b = b << 3 | b >> 2;
    return 0xff000000u | (Uint32)r << 16 | (Uint32)g << 8 | (Uint32)b;
}

static void draw_frame(void)
{
    int x, y, s, t;
    Uint32 c = ngc(bgc);
    for (x = 0; x < SW * SH; x++) fb[x] = c;
    if (pic && pic->shown) {
        const WORD *pal = &pal_ram[pic->basePalette * 16];
        for (x = 0; x < SW * SH; x++) {
            Uint32 v = BG_PIX[x];
            if (!v) continue;
            fb[x] = (v >> 24) == 1 ? ngc(pal[v & 15]) : v;
        }
    }
    for (s = 1; s < 381; s++) {
        WORD yw = vram[0x8200 | s];
        int h = yw & 0x3f, cx = vram[0x8400 | s] >> 7, cy = YSHIFT - (yw >> 7);
        if (!h || (yw & 0x40)) continue;
        if (cx >= 400) cx -= 512;
        if (cy > 300) cy -= 512;
        if (h > 32) h = 32;
        for (t = 0; t < h; t++) {
            WORD tw = vram[(s << 6) + t * 2];
            int idx = tw & 0x3ff, cards = (tw >> 10) == 3, th = cards ? 4 : 2;
            const Uint32 *src = cards ? CARDS_PIX : GLY_PIX;
            int sw = cards ? CARDS_W : GLY_W, col = idx / th, row = idx % th, xx, yy;
            if ((col + 1) * 16 > sw) continue;
            for (yy = 0; yy < 16; yy++) {
                int py = cy + t * 16 + yy;
                if (py < 0 || py >= SH) continue;
                for (xx = 0; xx < 16; xx++) {
                    int px = cx + xx;
                    Uint32 v;
                    if (px < 0 || px >= SW) continue;
                    v = src[(row * 16 + yy) * sw + col * 16 + xx];
                    if (v) fb[py * SW + px] = v;
                }
            }
        }
    }
    for (y = 2; y < 30; y++) {
        for (x = 0; x < 40; x++) {
            WORD w = vram[0x7000 + x * 32 + y];
            const unsigned char *role;
            const WORD *pal;
            int xx, yy;
            if ((w & 0xf00) != 0x300) continue;
            role = &FIX_ROLE[(w & 0xff) * 64];
            pal = &pal_ram[(w >> 12) * 16];
            for (yy = 0; yy < 8; yy++)
                for (xx = 0; xx < 8; xx++) {
                    int r = role[yy * 8 + xx];
                    if (r == 255) continue;
                    fb[((y - 2) * 8 + yy) * SW + x * 8 + xx] = ngc(pal[r]);
                }
        }
    }
}

/* ---- touch controls (player 1) ---- */
enum { TB_UP, TB_DOWN, TB_LEFT, TB_RIGHT, TB_A, TB_B, TB_C, TB_D, TB_START, TB_SELECT, TB_N };
static int touch_on;
static float tR, dpx, dpy, bx[TB_N], by[TB_N];
static int win_w, win_h;
static SDL_Rect game_rect;

static void layout(void)
{
    int k, gw, gh;
    SDL_GetRendererOutputSize(ren, &win_w, &win_h);
    /* the Neo Geo picture is 4:3 on a TV */
    gh = win_h; gw = gh * 4 / 3;
    if (gw > win_w) { gw = win_w; gh = gw * 3 / 4; }
    game_rect.w = gw; game_rect.h = gh;
    game_rect.x = (win_w - gw) / 2;
    game_rect.y = win_w >= win_h ? (win_h - gh) / 2 : win_h / 12;
    tR = (float)(win_w < win_h ? win_w : win_h) * 0.085f;
    dpx = tR * 2.4f; dpy = win_h - tR * 2.6f;
    for (k = 0; k < 4; k++) {           /* A B C D in an arc, like the Neo Geo pad */
        bx[TB_A + k] = win_w - tR * (1.3f + 2.15f * (3 - k));
        by[TB_A + k] = win_h - tR * (1.4f + 0.55f * k + (k == 3 ? 0.1f : 0));
    }
    bx[TB_SELECT] = tR * 1.4f;          by[TB_SELECT] = tR * 0.9f;
    bx[TB_START] = win_w - tR * 1.4f;   by[TB_START] = tR * 0.9f;
}

static BYTE touch_bits, touch_sys;

static void touch_read(void)
{
    int n, k, d;
    touch_bits = touch_sys = 0;
    if (!touch_on) return;
    for (d = 0; d < SDL_GetNumTouchDevices(); d++) {
        SDL_TouchID id = SDL_GetTouchDevice(d);
        n = SDL_GetNumTouchFingers(id);
        for (k = 0; k < n; k++) {
            SDL_Finger *f = SDL_GetTouchFinger(id, k);
            float x, y, dx, dy;
            int b;
            if (!f) continue;
            x = f->x * win_w; y = f->y * win_h;
            dx = x - dpx; dy = y - dpy;
            if (dx * dx + dy * dy < tR * tR * 6.25f) {
                if (dx * dx + dy * dy > tR * tR * 0.09f) {
                    float a = atan2f(dy, dx);  /* 8 ways */
                    if (fabsf(a) < 1.18f) touch_bits |= JOY_RIGHT;
                    if (fabsf(a) > 1.96f) touch_bits |= JOY_LEFT;
                    if (a > 0.39f && a < 2.75f) touch_bits |= JOY_DOWN;
                    if (a < -0.39f && a > -2.75f) touch_bits |= JOY_UP;
                }
                continue;
            }
            for (b = TB_A; b < TB_N; b++) {
                float ex = x - bx[b], ey = y - by[b], rr = b >= TB_START ? tR * 0.9f : tR * 1.05f;
                if (ex * ex + ey * ey < rr * rr) {
                    if (b == TB_START) touch_sys |= P1_START;
                    else if (b == TB_SELECT) touch_sys |= P1_SELECT;
                    else touch_bits |= (BYTE)(JOY_A << (b - TB_A));
                }
            }
        }
    }
}

static void circle(float cx, float cy, float r, SDL_Color c)
{
    SDL_Vertex v[3 * 24];
    int k;
    for (k = 0; k < 24; k++) {
        float a0 = k * 6.2831853f / 24, a1 = (k + 1) * 6.2831853f / 24;
        v[k * 3].position.x = cx; v[k * 3].position.y = cy;
        v[k * 3 + 1].position.x = cx + cosf(a0) * r; v[k * 3 + 1].position.y = cy + sinf(a0) * r;
        v[k * 3 + 2].position.x = cx + cosf(a1) * r; v[k * 3 + 2].position.y = cy + sinf(a1) * r;
        v[k * 3].color = v[k * 3 + 1].color = v[k * 3 + 2].color = c;
        v[k * 3].tex_coord.x = v[k * 3].tex_coord.y = 0;
        v[k * 3 + 1].tex_coord = v[k * 3 + 2].tex_coord = v[k * 3].tex_coord;
    }
    SDL_RenderGeometry(ren, NULL, v, 3 * 24, NULL, 0);
}

static void draw_touch(void)
{
    static const SDL_Color BTN[4] = { { 230, 60, 60, 110 }, { 240, 200, 40, 110 }, { 60, 200, 90, 110 }, { 60, 130, 240, 110 } };
    SDL_Color ring = { 255, 255, 255, 40 }, pad = { 200, 200, 220, 70 }, on = { 255, 255, 255, 140 }, sys = { 180, 180, 190, 90 };
    SDL_FRect r;
    int k;
    if (!touch_on) return;
    SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
    circle(dpx, dpy, tR * 2.5f, ring);
    SDL_SetRenderDrawColor(ren, pad.r, pad.g, pad.b, pad.a);
    r.x = dpx - tR * 0.55f; r.y = dpy - tR * 1.9f; r.w = tR * 1.1f; r.h = tR * 3.8f; SDL_RenderFillRectF(ren, &r);
    r.x = dpx - tR * 1.9f; r.y = dpy - tR * 0.55f; r.w = tR * 3.8f; r.h = tR * 1.1f; SDL_RenderFillRectF(ren, &r);
    SDL_SetRenderDrawColor(ren, 255, 255, 255, 140);
    if (touch_bits & JOY_UP) { r.x = dpx - tR * 0.55f; r.y = dpy - tR * 1.9f; r.w = tR * 1.1f; r.h = tR * 1.2f; SDL_RenderFillRectF(ren, &r); }
    if (touch_bits & JOY_DOWN) { r.x = dpx - tR * 0.55f; r.y = dpy + tR * 0.7f; r.w = tR * 1.1f; r.h = tR * 1.2f; SDL_RenderFillRectF(ren, &r); }
    if (touch_bits & JOY_LEFT) { r.x = dpx - tR * 1.9f; r.y = dpy - tR * 0.55f; r.w = tR * 1.2f; r.h = tR * 1.1f; SDL_RenderFillRectF(ren, &r); }
    if (touch_bits & JOY_RIGHT) { r.x = dpx + tR * 0.7f; r.y = dpy - tR * 0.55f; r.w = tR * 1.2f; r.h = tR * 1.1f; SDL_RenderFillRectF(ren, &r); }
    for (k = 0; k < 4; k++) circle(bx[TB_A + k], by[TB_A + k], tR, (touch_bits & (JOY_A << k)) ? on : BTN[k]);
    circle(bx[TB_SELECT], by[TB_SELECT], tR * 0.6f, (touch_sys & P1_SELECT) ? on : sys);
    circle(bx[TB_START], by[TB_START], tR * 0.6f, (touch_sys & P1_START) ? on : sys);
}

/* ---- pads and keyboard ---- */
static SDL_GameController *pads[2];

static BYTE pad_bits(SDL_GameController *g, BYTE *sys, int pl)
{
    BYTE b = 0;
    Sint16 ax, ay;
    if (!g) return 0;
    ax = SDL_GameControllerGetAxis(g, SDL_CONTROLLER_AXIS_LEFTX);
    ay = SDL_GameControllerGetAxis(g, SDL_CONTROLLER_AXIS_LEFTY);
    if (SDL_GameControllerGetButton(g, SDL_CONTROLLER_BUTTON_DPAD_UP) || ay < -20000) b |= JOY_UP;
    if (SDL_GameControllerGetButton(g, SDL_CONTROLLER_BUTTON_DPAD_DOWN) || ay > 20000) b |= JOY_DOWN;
    if (SDL_GameControllerGetButton(g, SDL_CONTROLLER_BUTTON_DPAD_LEFT) || ax < -20000) b |= JOY_LEFT;
    if (SDL_GameControllerGetButton(g, SDL_CONTROLLER_BUTTON_DPAD_RIGHT) || ax > 20000) b |= JOY_RIGHT;
    /* Neo Geo A B C D on the face buttons (south, east, west, north) */
    if (SDL_GameControllerGetButton(g, SDL_CONTROLLER_BUTTON_A)) b |= JOY_A;
    if (SDL_GameControllerGetButton(g, SDL_CONTROLLER_BUTTON_B)) b |= JOY_B;
    if (SDL_GameControllerGetButton(g, SDL_CONTROLLER_BUTTON_X)) b |= JOY_C;
    if (SDL_GameControllerGetButton(g, SDL_CONTROLLER_BUTTON_Y)) b |= JOY_D;
    /* shoulders too: LB hold, RB card */
    if (SDL_GameControllerGetButton(g, SDL_CONTROLLER_BUTTON_LEFTSHOULDER)) b |= JOY_C;
    if (SDL_GameControllerGetButton(g, SDL_CONTROLLER_BUTTON_RIGHTSHOULDER)) b |= JOY_D;
    if (SDL_GameControllerGetButton(g, SDL_CONTROLLER_BUTTON_START)) *sys |= (BYTE)(pl ? P2_START : P1_START);
    if (SDL_GameControllerGetButton(g, SDL_CONTROLLER_BUTTON_BACK)) *sys |= (BYTE)(pl ? P2_SELECT : P1_SELECT);
    return b;
}

static void read_input(void)
{
    const Uint8 *k = SDL_GetKeyboardState(NULL);
    BYTE p1 = 0, p2 = 0, sys = 0;
    if (k[SDL_SCANCODE_UP]) p1 |= JOY_UP;
    if (k[SDL_SCANCODE_DOWN]) p1 |= JOY_DOWN;
    if (k[SDL_SCANCODE_LEFT]) p1 |= JOY_LEFT;
    if (k[SDL_SCANCODE_RIGHT]) p1 |= JOY_RIGHT;
    if (k[SDL_SCANCODE_Z]) p1 |= JOY_A;
    if (k[SDL_SCANCODE_X]) p1 |= JOY_B;
    if (k[SDL_SCANCODE_C]) p1 |= JOY_C;
    if (k[SDL_SCANCODE_V]) p1 |= JOY_D;
    if (k[SDL_SCANCODE_RETURN]) sys |= P1_START;
    if (k[SDL_SCANCODE_ESCAPE] || k[SDL_SCANCODE_BACKSPACE] || k[SDL_SCANCODE_AC_BACK]) sys |= P1_SELECT;
    if (k[SDL_SCANCODE_W]) p2 |= JOY_UP;
    if (k[SDL_SCANCODE_S]) p2 |= JOY_DOWN;
    if (k[SDL_SCANCODE_A]) p2 |= JOY_LEFT;
    if (k[SDL_SCANCODE_D]) p2 |= JOY_RIGHT;
    if (k[SDL_SCANCODE_1]) p2 |= JOY_A;
    if (k[SDL_SCANCODE_2]) p2 |= JOY_B;
    if (k[SDL_SCANCODE_3]) p2 |= JOY_C;
    if (k[SDL_SCANCODE_4]) p2 |= JOY_D;
    if (k[SDL_SCANCODE_TAB]) sys |= P2_START;
    if (k[SDL_SCANCODE_Q]) sys |= P2_SELECT;
    p1 |= pad_bits(pads[0], &sys, 0);
    p2 |= pad_bits(pads[1], &sys, 1);
    touch_read();
    p1 |= touch_bits; sys |= touch_sys;
    memset(stub_in, 0, sizeof stub_in);
    stub_in[0] = p1; stub_in[2] = p2; stub_in[4] = sys;
}

static void pads_refresh(void)
{
    int j, n = 0;
    for (j = 0; j < 2; j++) if (pads[j] && !SDL_GameControllerGetAttached(pads[j])) { SDL_GameControllerClose(pads[j]); pads[j] = NULL; }
    for (j = 0; j < SDL_NumJoysticks() && n < 2; j++) {
        SDL_GameController *g;
        int slot, used = 0;
        if (!SDL_IsGameController(j)) continue;
        g = SDL_GameControllerOpen(j);
        if (!g) continue;
        for (slot = 0; slot < 2; slot++) if (pads[slot] == g) used = 1;
        if (used) { n++; continue; }
        for (slot = 0; slot < 2 && pads[slot]; slot++) ;
        if (slot < 2) { pads[slot] = g; n++; }
    }
}

/* ---- audio ---- */
#define RATE 44100
typedef struct { Sint16 *d; int n; } Clip;
static Clip sfxc[SND_COUNT];
typedef struct { const Clip *c; int pos; float l, r; } Voice;
static Voice voices[12];
static SDL_AudioDeviceID adev;
static stb_vorbis *song;
static unsigned char *song_mem[8];
static int song_len[8];
static int song_track, song_paused;
static float song_buf[4096 * 2];
static int song_have, song_at, song_ch = 2;

static void *load_file(const char *path, int *len)
{
    SDL_RWops *f = SDL_RWFromFile(path, "rb");
    Sint64 n;
    unsigned char *m;
    if (!f) return NULL;
    n = SDL_RWsize(f);
    m = n > 0 ? (unsigned char *)malloc((size_t)n) : NULL;
    if (m && SDL_RWread(f, m, 1, (size_t)n) != (size_t)n) { free(m); m = NULL; }
    SDL_RWclose(f);
    if (len) *len = (int)n;
    return m;
}

static void load_sfx(void)
{
    static const char *names[SND_COUNT] = { SND_NAMES };
    int k;
    for (k = 0; k < SND_COUNT; k++) {
        char path[128];
        SDL_AudioSpec spec;
        Uint8 *buf;
        Uint32 len;
        SDL_AudioCVT cvt;
        sprintf(path, "sfx/%s.wav", names[k]);
        if (!SDL_LoadWAV_RW(SDL_RWFromFile(path, "rb"), 1, &spec, &buf, &len)) continue;
        if (SDL_BuildAudioCVT(&cvt, spec.format, spec.channels, spec.freq, AUDIO_S16SYS, 1, RATE) < 0) { SDL_FreeWAV(buf); continue; }
        cvt.len = (int)len;
        cvt.buf = (Uint8 *)malloc((size_t)len * (size_t)(cvt.len_mult > 0 ? cvt.len_mult : 1) + 16);
        memcpy(cvt.buf, buf, len);
        SDL_FreeWAV(buf);
        if (cvt.needed) SDL_ConvertAudio(&cvt); else cvt.len_cvt = cvt.len;
        sfxc[k].d = (Sint16 *)cvt.buf;
        sfxc[k].n = cvt.len_cvt / 2;
    }
}

static void song_start(int track)
{
    int err;
    if (song) { stb_vorbis_close(song); song = NULL; }
    song_track = track; song_have = song_at = 0; song_paused = 0;
    if (track < 2 || track > 7) return;
    if (!song_mem[track]) {
        char path[64];
        sprintf(path, "music/track%02d.ogg", track);
        song_mem[track] = (unsigned char *)load_file(path, &song_len[track]);
        if (!song_mem[track]) return;
    }
    song = stb_vorbis_open_memory(song_mem[track], song_len[track], &err, NULL);
    if (song) song_ch = stb_vorbis_get_info(song).channels;
}

static void audio_cb(void *ud, Uint8 *stream, int bytes)
{
    Sint16 *out = (Sint16 *)stream;
    int frames = bytes / 4, i, v;
    (void)ud;
    for (i = 0; i < frames; i++) {
        float l = 0, r = 0;
        if (song && !song_paused) {
            if (song_at >= song_have) {
                song_have = stb_vorbis_get_samples_float_interleaved(song, 2, song_buf, 4096 * 2);
                song_at = 0;
                if (song_have <= 0) {      /* loop, like the CD BIOS */
                    stb_vorbis_seek_start(song);
                    song_have = stb_vorbis_get_samples_float_interleaved(song, 2, song_buf, 4096 * 2);
                    if (song_have <= 0) { song_have = 0; }
                }
            }
            if (song_at < song_have) {
                l += song_buf[song_at * 2] * 0.8f;
                r += song_buf[song_at * 2 + 1] * 0.8f;
                song_at++;
            }
        }
        for (v = 0; v < 12; v++) {
            Voice *vo = &voices[v];
            float s;
            if (!vo->c) continue;
            s = vo->c->d[vo->pos++] / 32768.0f;
            l += s * vo->l; r += s * vo->r;
            if (vo->pos >= vo->c->n) vo->c = NULL;
        }
        if (l > 1) l = 1;
        if (l < -1) l = -1;
        if (r > 1) r = 1;
        if (r < -1) r = -1;
        out[i * 2] = (Sint16)(l * 32767);
        out[i * 2 + 1] = (Sint16)(r * 32767);
    }
}

static void port_snd(BYTE cmd)
{
    int id = (cmd - SND_CMD_BASE) / 3, pan = (cmd - SND_CMD_BASE) % 3, v, best = 0;
    if (cmd < SND_CMD_BASE || id >= SND_COUNT || !sfxc[id].d) return;
    SDL_LockAudioDevice(adev);
    for (v = 0; v < 12; v++) {
        if (!voices[v].c) { best = v; break; }
        if (voices[v].pos > voices[best].pos) best = v;
    }
    voices[best].c = &sfxc[id];
    voices[best].pos = 0;
    voices[best].l = pan == 2 ? 0.35f : 0.8f;
    voices[best].r = pan == 0 ? 0.35f : 0.8f;
    SDL_UnlockAudioDevice(adev);
}

static void port_cdda(int op, BYTE track)
{
    SDL_LockAudioDevice(adev);
    if (op == 0) song_start(track);
    else song_paused = op == 1;
    SDL_UnlockAudioDevice(adev);
}

/* ---- backup memory ---- */
static BYTE card_mem[8][64];
static BYTE card_has[8];
static char save_path[1024];

static void card_load(void)
{
    char *pref = SDL_GetPrefPath("Hatdagger", "SPACBRACK");
    FILE *f;
    if (!pref) return;
    SDL_snprintf(save_path, sizeof save_path, "%ssave.bin", pref);
    SDL_free(pref);
    f = fopen(save_path, "rb");
    if (!f) return;
    if (fread(card_has, 1, 8, f) != 8 || fread(card_mem, 1, sizeof card_mem, f) != sizeof card_mem) memset(card_has, 0, 8);
    fclose(f);
}

static BYTE port_card(BYTE cmd, BYTE sub, BYTE *buf)
{
    if (sub > 7) return 0x80;
    if (cmd == 2) {
        if (!card_has[sub]) return 0x82;
        memcpy(buf, card_mem[sub], 64);
        return 0;
    }
    if (cmd == 3) {
        FILE *f;
        memcpy(card_mem[sub], buf, 64);
        card_has[sub] = 1;
        if (save_path[0] && (f = fopen(save_path, "wb")) != NULL) {
            fwrite(card_has, 1, 8, f);
            fwrite(card_mem, 1, sizeof card_mem, f);
            fclose(f);
        }
        return 0;
    }
    return 0x80;
}

/* ---- one frame ---- */
static Uint64 next_t, per_frame;

static void pump(void)
{
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
        switch (e.type) {
        case SDL_QUIT: SDL_Quit(); exit(0);
        case SDL_CONTROLLERDEVICEADDED: case SDL_CONTROLLERDEVICEREMOVED: pads_refresh(); break;
        case SDL_CONTROLLERBUTTONDOWN: touch_on = 0; break;
        case SDL_FINGERDOWN: touch_on = 1; break;
        case SDL_WINDOWEVENT:
            if (e.window.event == SDL_WINDOWEVENT_SIZE_CHANGED) layout();
            break;
        case SDL_KEYDOWN:
            if (e.key.keysym.scancode == SDL_SCANCODE_F11 ||
                (e.key.keysym.scancode == SDL_SCANCODE_RETURN && (e.key.keysym.mod & KMOD_ALT))) {
                Uint32 fl = SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN_DESKTOP;
                SDL_SetWindowFullscreen(win, fl ? 0 : SDL_WINDOW_FULLSCREEN_DESKTOP);
            } else if (e.key.keysym.scancode != SDL_SCANCODE_AC_BACK) touch_on = 0;
            break;
        case SDL_APP_WILLENTERBACKGROUND: SDL_PauseAudioDevice(adev, 1); break;
        case SDL_APP_DIDENTERFOREGROUND: SDL_PauseAudioDevice(adev, 0); next_t = SDL_GetPerformanceCounter(); break;
        default: break;
        }
    }
}

void waitVBlank(void)
{
    Uint64 now;
    draw_frame();
    SDL_UpdateTexture(tex, NULL, fb, SW * 4);
    SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
    SDL_RenderClear(ren);
    SDL_RenderCopy(ren, tex, NULL, &game_rect);
    draw_touch();
    SDL_RenderPresent(ren);

    /* Neo Geo speed: 59.18 frames a second, whatever the screen's rate */
    now = SDL_GetPerformanceCounter();
    if (now < next_t) {
        Uint64 left = next_t - now;
        Uint32 ms = (Uint32)(left * 1000 / SDL_GetPerformanceFrequency());
        if (ms > 1) SDL_Delay(ms - 1);
        while (SDL_GetPerformanceCounter() < next_t) ;
    }
    now = SDL_GetPerformanceCounter();
    next_t += per_frame;
    if (next_t + per_frame * 4 < now) next_t = now + per_frame;   /* fell behind (paused app): catch up */

    pump();
    read_input();
#ifdef PORT_SELFTEST
    {   /* PORT_SELFTEST: tap Start now and then, A sometimes, save a BMP every 120 frames */
        static long f;
        f++;
        if (f % 90 == 30) stub_in[4] |= P1_START;
        if (f > 400 && f % 7 == 0) stub_in[0] |= (BYTE)(f % 3 ? JOY_LEFT : JOY_A);
        if (f > 400 && f % 40 == 0) stub_in[0] |= JOY_UP;
        if (f % 120 == 0) {
            char nm[64];
            SDL_Surface *s = SDL_CreateRGBSurfaceFrom(fb, SW, SH, 32, SW * 4, 0xff0000, 0xff00, 0xff, 0);
            sprintf(nm, "shot%04ld.bmp", f);
            SDL_SaveBMP(s, nm);
            SDL_FreeSurface(s);
        }
        if (f >= 1500) exit(0);
    }
#endif
}

int main(int argc, char **argv)
{
    SDL_AudioSpec want, have;
    (void)argc; (void)argv;
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "0");
    SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");
    SDL_SetHint(SDL_HINT_ANDROID_TRAP_BACK_BUTTON, "1");
    SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMECONTROLLER | SDL_INIT_EVENTS) < 0) {
        SDL_Log("SDL_Init: %s", SDL_GetError());
        return 1;
    }
#ifdef __ANDROID__
    win = SDL_CreateWindow("SPACBRACK", 0, 0, 0, 0, SDL_WINDOW_FULLSCREEN_DESKTOP);
    touch_on = SDL_NumJoysticks() == 0;
#else
    win = SDL_CreateWindow("SPACBRACK", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, SW * 3 * 4 / 3 + 4, SH * 3,
                           SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI);
#endif
    ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED);
    if (!ren) ren = SDL_CreateRenderer(win, -1, 0);
    tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, SW, SH);
    layout();
    pads_refresh();

    SDL_zero(want);
    want.freq = RATE; want.format = AUDIO_S16SYS; want.channels = 2; want.samples = 1024; want.callback = audio_cb;
    adev = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
    load_sfx();
    if (adev) SDL_PauseAudioDevice(adev, 0);

    card_load();
    per_frame = (Uint64)(SDL_GetPerformanceFrequency() / 59.185);
    next_t = SDL_GetPerformanceCounter() + per_frame;
    return game_main();
}
