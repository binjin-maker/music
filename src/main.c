#define WIN32_LEAN_AND_MEAN
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#include <windows.h>
#include <windowsx.h>
#include <mmsystem.h>
#include <wininet.h>
#include <commdlg.h>
#include <shlobj.h>
#include <shellapi.h>
#define COBJMACROS
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include <stdarg.h>
#include "engine.h"
#include "build.h"
#include "midi.h"
static void act_log(const char *fmt, ...);

#define REPO "binjin-maker/music"
#define BRANCH "main"
#define POLL_MS 20000

// ---------- theme ----------
#define C_BG RGB(20, 23, 29)
#define C_PANEL RGB(30, 34, 42)
#define C_PANEL2 RGB(38, 43, 53)
#define C_PANEL3 RGB(48, 54, 66)
#define C_LINE RGB(58, 65, 79)
#define C_TEXT RGB(222, 228, 238)
#define C_DIM RGB(128, 138, 155)
#define C_ACC RGB(56, 189, 248)
#define C_ACCD RGB(18, 86, 120)
#define C_HOT RGB(244, 114, 182)
#define C_OK RGB(110, 231, 140)
#define C_WARN RGB(250, 204, 21)
#define C_WHITE RGB(255, 255, 255)

static COLORREF CC(int hex) { return RGB((hex >> 16) & 255, (hex >> 8) & 255, hex & 255); }
static COLORREF mixc(COLORREF a, COLORREF b, float t) {
    return RGB((int)(GetRValue(a) + (GetRValue(b) - GetRValue(a)) * t),
               (int)(GetGValue(a) + (GetGValue(b) - GetGValue(a)) * t),
               (int)(GetBValue(a) + (GetBValue(b) - GetBValue(a)) * t));
}
static const int PATCOL[] = {0x38BDF8, 0xF472B6, 0xA78BFA, 0x4ADE80, 0xFACC15, 0xFB923C, 0x2DD4BF, 0xF87171,
                             0x818CF8, 0xA3E635, 0x60A5FA, 0xE879F9};
static COLORREF patColor(int i) { return CC(PATCOL[i % 12]); }

// ---------- globals ----------
static HWND hwnd;
static HDC dc;
static HBITMAP bmp, oldbmp;
static int W = 1440, H = 880;
static HFONT fSmall, fNorm, fBold, fBig, fMono, fLogo;
static HPEN penThick;
static volatile int running = 1;
static CRITICAL_SECTION cs;

static Project P;
static Project *EP;
static Engine *eng;
static int view = 0, curpat = 0, selch = 0, songmode = 0;
typedef struct { int view, pat, ch; } Loc;
static Loc hist[64];
static int nhist = 0, goBack = 0;
static Loc lastLoc = {-1, 0, 0};
static int playing = 0;
static double uiTick = 0;
static float peaks[NMIX][2];
static int cmdPlay = 0;
static double cmdSeek = -1;
static int audioFail = 0;

typedef struct { int on, ch, key, vel, hold; } PrevEv;
static PrevEv pq[64];
static int npq = 0;

static wchar_t curFile[MAX_PATH] = L"";
static int dirty = 0, userEdited = 0, autosaveDirty = 0, backupDirty = 0;
static wchar_t dataDir[MAX_PATH], sessionPath[MAX_PATH], sessionPathTxt[MAX_PATH];
static wchar_t exePath[MAX_PATH], newPath[MAX_PATH], oldPath[MAX_PATH];
static DWORD startTime;
static char status[200];
static char toast[160];
static DWORD toastTime;

// updater
static volatile int updState = 0; // 0 checking 1 latest 2 downloading 3 ready 4 offline
static volatile int updLatest = 0;
static int noFinalSave = 0;

// ---------- input ----------
typedef struct {
    int mx, my, l, lp, lr, r, rp, rr, dbl, m, mp;
    float wheel, hwheel;
    int key[256], kp[256];
    char typed[64];
    int ntyped;
} Input;
static Input in;
static int active = 0;
static int dragY0;
static float dragV0;
static int gestureUndo = 0;
static int consumed = 0;

static char *editBuf = NULL;
static int editCap = 0, editId = 0;

static int hit(int x, int y, int w, int h) { return in.mx >= x && in.mx < x + w && in.my >= y && in.my < y + h; }
static int ctrl(void) { return GetKeyState(VK_CONTROL) < 0; }
static int shift(void) { return GetKeyState(VK_SHIFT) < 0; }

static void setToast(const char *s) { snprintf(toast, sizeof(toast), "%s", s); toastTime = GetTickCount(); }

// ---------- undo ----------
#define NUNDO 30
static Project *ustack[NUNDO], *rstack[NUNDO];
static int uTop = 0, uCount = 0, rCount = 0;

static void push_undo(void) {
    if (!ustack[uTop]) ustack[uTop] = malloc(sizeof(Project));
    memcpy(ustack[uTop], &P, sizeof(Project));
    uTop = (uTop + 1) % NUNDO;
    if (uCount < NUNDO) uCount++;
    rCount = 0;
    dirty = 1; userEdited = 1; autosaveDirty = 1; backupDirty = 1;
}
static void begin_edit(void) { if (!gestureUndo) { push_undo(); gestureUndo = 1; } }
static void do_undo(void) {
    if (!uCount) { setToast("Nothing to undo"); return; }
    if (!rstack[rCount]) rstack[rCount] = malloc(sizeof(Project));
    memcpy(rstack[rCount++], &P, sizeof(Project));
    uTop = (uTop - 1 + NUNDO) % NUNDO; uCount--;
    memcpy(&P, ustack[uTop], sizeof(Project));
    dirty = 1; autosaveDirty = 1;
    act_log("undo -> %d notes", P.npool);
    setToast("Undo");
}
static void do_redo(void) {
    if (!rCount) { setToast("Nothing to redo"); return; }
    if (!ustack[uTop]) ustack[uTop] = malloc(sizeof(Project));
    memcpy(ustack[uTop], &P, sizeof(Project));
    uTop = (uTop + 1) % NUNDO; if (uCount < NUNDO) uCount++;
    memcpy(&P, rstack[--rCount], sizeof(Project));
    dirty = 1; autosaveDirty = 1;
    setToast("Redo");
}

// ---------- drawing ----------
static void fill(int x, int y, int w, int h, COLORREF c) {
    if (w <= 0 || h <= 0) return;
    RECT r = {x, y, x + w, y + h};
    SetDCBrushColor(dc, c);
    FillRect(dc, &r, (HBRUSH)GetStockObject(DC_BRUSH));
}
static void rrect(int x, int y, int w, int h, int rad, COLORREF f, COLORREF b) {
    SelectObject(dc, GetStockObject(DC_BRUSH));
    SelectObject(dc, GetStockObject(DC_PEN));
    SetDCBrushColor(dc, f); SetDCPenColor(dc, b);
    RoundRect(dc, x, y, x + w, y + h, rad, rad);
}
static void circle(int cx, int cy, int r, COLORREF f, COLORREF b) {
    SelectObject(dc, GetStockObject(DC_BRUSH));
    SelectObject(dc, GetStockObject(DC_PEN));
    SetDCBrushColor(dc, f); SetDCPenColor(dc, b);
    Ellipse(dc, cx - r, cy - r, cx + r + 1, cy + r + 1);
}
static void line(int x1, int y1, int x2, int y2, COLORREF c) {
    SelectObject(dc, GetStockObject(DC_PEN));
    SetDCPenColor(dc, c);
    MoveToEx(dc, x1, y1, NULL); LineTo(dc, x2, y2);
}
static void tri(int x1, int y1, int x2, int y2, int x3, int y3, COLORREF c) {
    POINT pt[3] = {{x1, y1}, {x2, y2}, {x3, y3}};
    SelectObject(dc, GetStockObject(DC_BRUSH));
    SelectObject(dc, GetStockObject(DC_PEN));
    SetDCBrushColor(dc, c); SetDCPenColor(dc, c);
    Polygon(dc, pt, 3);
}
static void text(int x, int y, const char *s, COLORREF c, HFONT f) {
    SelectObject(dc, f); SetTextColor(dc, c); SetBkMode(dc, TRANSPARENT);
    TextOutA(dc, x, y, s, (int)strlen(s));
}
static int textw(const char *s, HFONT f) {
    SIZE sz; SelectObject(dc, f);
    GetTextExtentPoint32A(dc, s, (int)strlen(s), &sz);
    return sz.cx;
}
static void textc(int x, int y, int w, int h, const char *s, COLORREF c, HFONT f) {
    RECT r = {x, y, x + w, y + h};
    SelectObject(dc, f); SetTextColor(dc, c); SetBkMode(dc, TRANSPARENT);
    DrawTextA(dc, s, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
}
static void textl(int x, int y, int w, int h, const char *s, COLORREF c, HFONT f) {
    RECT r = {x, y, x + w, y + h};
    SelectObject(dc, f); SetTextColor(dc, c); SetBkMode(dc, TRANSPARENT);
    DrawTextA(dc, s, -1, &r, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
}
static void clip(int x, int y, int w, int h) {
    SelectClipRgn(dc, NULL);
    IntersectClipRect(dc, x, y, x + w, y + h);
}
static void unclip(void) { SelectClipRgn(dc, NULL); }

static void hint(int x, int y, int w, int h, const char *s) {
    if (hit(x, y, w, h)) snprintf(status, sizeof(status), "%s", s);
}

// ---------- widgets ----------
static int button(int x, int y, int w, int h, const char *lbl, int on) {
    int hv = hit(x, y, w, h);
    COLORREF f = on ? C_ACCD : hv ? C_PANEL3 : C_PANEL2;
    rrect(x, y, w, h, 8, f, on ? C_ACC : (hv ? mixc(C_LINE, C_ACC, 0.4f) : C_LINE));
    textc(x, y, w, h, lbl, on ? C_WHITE : C_TEXT, fNorm);
    if (hv && in.lp && !consumed) { consumed = 1; return 1; }
    return 0;
}

static int knob(int id, int cx, int cy, int r, float *v, float mn, float mx, float def, const char *label, const char *tip) {
    int hv = hit(cx - r - 2, cy - r - 2, 2 * r + 4, 2 * r + 4);
    int changed = 0;
    if (hv && in.lp && !consumed) { consumed = 1; active = id; dragY0 = in.my; dragV0 = *v; begin_edit(); }
    if (hv && in.rp && !consumed) { consumed = 1; begin_edit(); *v = def; changed = 1; }
    if (hv && in.wheel != 0 && active == 0) { begin_edit(); *v += in.wheel * (mx - mn) * 0.03f; changed = 1; gestureUndo = 0; }
    if (active == id && in.l) {
        float sens = shift() ? 600.0f : 160.0f;
        *v = dragV0 + (dragY0 - in.my) / sens * (mx - mn);
        changed = 1;
    }
    if (*v < mn) *v = mn;
    if (*v > mx) *v = mx;
    float t = (*v - mn) / (mx - mn);
    circle(cx, cy, r, hv || active == id ? C_PANEL3 : C_PANEL2, C_LINE);
    float a0 = 0.75f * 3.14159f + 0.0f, span = 1.5f * 3.14159f;
    POINT pts[40];
    int npts = 0;
    int segs = (int)(t * 32) + 1;
    for (int i = 0; i <= segs && npts < 40; i++) {
        float a = a0 + span * t * i / segs;
        pts[npts++] = (POINT){(LONG)(cx + cosf(a) * (r - 2)), (LONG)(cy + sinf(a) * (r - 2))};
    }
    SelectObject(dc, penThick);
    if (t > 0.005f) Polyline(dc, pts, npts);
    float a = a0 + span * t;
    line(cx, cy, (int)(cx + cosf(a) * (r - 4)), (int)(cy + sinf(a) * (r - 4)), C_WHITE);
    if (label) textc(cx - 34, cy + r + 1, 68, 14, label, C_DIM, fSmall);
    if (hv || active == id) {
        char b[96];
        snprintf(b, sizeof(b), "%s: %.2f   (drag up/down, shift = fine, right-click = reset)", tip ? tip : (label ? label : ""), *v);
        snprintf(status, sizeof(status), "%s", b);
    }
    return changed;
}

static int vfader(int id, int x, int y, int w, int h, float *v, float mx, float def) {
    int hv = hit(x - 4, y - 6, w + 8, h + 12);
    if (hv && in.lp && !consumed) { consumed = 1; active = id; dragY0 = in.my; dragV0 = *v; begin_edit(); }
    if (hv && in.rp && !consumed) { consumed = 1; begin_edit(); *v = def; }
    if (hv && in.wheel != 0 && active == 0) { begin_edit(); *v += in.wheel * 0.02f; gestureUndo = 0; }
    if (active == id && in.l) *v = dragV0 + (dragY0 - in.my) / (float)h * mx * (shift() ? 0.25f : 1.0f);
    if (*v < 0) *v = 0;
    if (*v > mx) *v = mx;
    rrect(x + w / 2 - 3, y, 6, h, 4, RGB(14, 16, 20), C_LINE);
    int ky = y + h - (int)(*v / mx * h);
    float unity = 1.0f / mx;
    line(x, y + h - (int)(unity * h), x + w, y + h - (int)(unity * h), C_DIM);
    rrect(x, ky - 8, w, 16, 6, hv || active == id ? C_TEXT : RGB(190, 198, 210), C_LINE);
    line(x + 3, ky, x + w - 3, ky, C_BG);
    if (hv || active == id) {
        float db = *v > 0.0001f ? 20.0f * log10f(*v) : -99;
        snprintf(status, sizeof(status), "Volume %.1f dB   (drag, right-click = reset)", db);
    }
    return 0;
}

static void textfield(int id, int x, int y, int w, int h, char *buf, int cap, HFONT f, COLORREF col) {
    int hv = hit(x, y, w, h);
    int editing = editId == id && editBuf == buf;
    if (hv && in.lp && !consumed && !editing) {
        consumed = 1;
        begin_edit();
        editBuf = buf; editCap = cap; editId = id; editing = 1;
    }
    rrect(x, y, w, h, 6, editing ? RGB(12, 14, 18) : (hv ? C_PANEL3 : C_PANEL2), editing ? C_ACC : C_LINE);
    textl(x + 7, y, w - 12, h, buf, col, f);
    if (editing && (GetTickCount() / 500) % 2) {
        int tw = textw(buf, f);
        if (tw > w - 14) tw = w - 14;
        fill(x + 8 + tw, y + 5, 2, h - 10, C_ACC);
    }
    if (hv && !editing) snprintf(status, sizeof(status), "Click to rename");
}

static void meter(int x, int y, int w, int h, float pk) {
    fill(x, y, w, h, RGB(10, 12, 15));
    float db = pk > 0.00001f ? 20.0f * log10f(pk) : -96;
    float t = (db + 48.0f) / 51.0f;
    if (t < 0) t = 0;
    if (t > 1) t = 1;
    int mh = (int)(t * h);
    for (int i = 0; i < mh; i += 3) {
        float u = (float)i / h;
        COLORREF c = u > 0.92f ? RGB(248, 80, 80) : u > 0.75f ? C_WARN : C_OK;
        fill(x, y + h - i - 2, w, 2, c);
    }
}

static void playIcon(int x, int y, int w, int h, int isPlaying) {
    int cx = x + w / 2, cy = y + h / 2;
    if (isPlaying) { fill(cx - 7, cy - 7, 5, 14, C_OK); fill(cx + 2, cy - 7, 5, 14, C_OK); }
    else tri(cx - 6, cy - 8, cx - 6, cy + 8, cx + 8, cy, C_OK);
}

static double sbS0;
static int sbX0;
static void hscrollD(int id, int x, int y, int w, int h, double *scroll, double total, double visible) {
    if (total <= visible + 0.5 || w < 40) return;
    double maxS = total - visible;
    int tw = (int)(w * visible / total); if (tw < 36) tw = 36;
    if (*scroll < 0) *scroll = 0;
    if (*scroll > maxS) *scroll = maxS;
    int tx = x + (int)(*scroll / maxS * (w - tw));
    int hv = hit(x, y - 3, w, h + 6);
    if (hv && in.lp && !consumed) {
        consumed = 1;
        if (in.mx < tx) *scroll -= visible * 0.9;
        else if (in.mx >= tx + tw) *scroll += visible * 0.9;
        if (*scroll < 0) *scroll = 0;
        if (*scroll > maxS) *scroll = maxS;
        active = id; sbX0 = in.mx; sbS0 = *scroll;
    }
    if (active == id && in.l) {
        *scroll = sbS0 + (in.mx - sbX0) * maxS / (double)(w - tw);
        if (*scroll < 0) *scroll = 0;
        if (*scroll > maxS) *scroll = maxS;
    }
    tx = x + (int)(*scroll / maxS * (w - tw));
    rrect(x, y, w, h, h, RGB(12, 14, 18), C_LINE);
    rrect(tx, y + 1, tw, h - 2, h, (hv || active == id) ? C_ACC : RGB(96, 106, 124), (hv || active == id) ? C_ACC : RGB(96, 106, 124));
    if (hv || active == id) snprintf(status, sizeof(status), "Drag to scroll sideways - click either side to jump a page (also Shift+wheel / middle-drag)");
}
static void hscroll(int id, int x, int y, int w, int h, int *scroll, int total) {
    double d = *scroll;
    hscrollD(id, x, y, w, h, &d, total, w);
    *scroll = (int)d;
}

// ---------- pattern helpers ----------
#define PC(k, c) (P.ncount[k][c])
#define PN(k, c) pnotes(&P, k, c)

static int note_add(int k, int c, int start, int len, int key, int vel) {
    int i = note_insert(&P, k, c, start, len, key, vel);
    if (i < 0) setToast("Note limit reached (131072 notes in this project)");
    return i;
}
static int step_cover(int k, int c, int s) {
    Note *ns = PN(k, c);
    uint32_t t = s * TPS;
    for (int i = 0; i < PC(k, c); i++) if (ns[i].start <= t && t < ns[i].start + ns[i].len) return i;
    return -1;
}
static int step_on(int k, int c, int s) {
    Note *ns = PN(k, c);
    for (int i = 0; i < PC(k, c); i++) if (ns[i].start == (uint32_t)(s * TPS)) return 1;
    return 0;
}
static void step_set(int k, int c, int s, int on) {
    int has = step_on(k, c, s);
    if (on && !has) note_add(k, c, s * TPS, TPS, 60, 100);
    if (!on) { int i = step_cover(k, c, s); if (i >= 0) note_remove(&P, k, c, i); }
}
static int is_complex(int k, int c) {
    if (P.pat[k].bars > 4) return 1;
    Note *ns = PN(k, c);
    for (int i = 0; i < PC(k, c); i++) {
        Note *n = &ns[i];
        if (n->key != 60 || n->start % TPS || n->len % TPS) return 1;
    }
    return 0;
}
static void draw_mini(int k, int ch, int x, int y, int w, int h, COLORREF col) {
    int lo = 127, hi = 0;
    for (int c = 0; c < P.nch; c++) {
        if (ch >= 0 && c != ch) continue;
        Note *ns = PN(k, c);
        for (int i = 0; i < PC(k, c); i++) { int kk = ns[i].key; if (kk < lo) lo = kk; if (kk > hi) hi = kk; }
    }
    if (lo > hi) return;
    if (hi - lo < 8) { int m = (hi + lo) / 2; lo = m - 4; hi = m + 4; }
    double plen = P.pat[k].bars * TPB;
    RECT cr; GetClipBox(dc, &cr);
    for (int c = 0; c < P.nch; c++) {
        if (ch >= 0 && c != ch) continue;
        Note *ns = PN(k, c);
        for (int i = 0; i < PC(k, c); i++) {
            Note *n = &ns[i];
            int nx = x + (int)(n->start / plen * w);
            int nw = (int)(n->len / plen * w); if (nw < 2) nw = 2;
            if (nx > cr.right || nx + nw < cr.left) continue;
            if (nx + nw > x + w) nw = x + w - nx;
            int ny = y + h - 3 - (n->key - lo) * (h - 6) / (hi - lo);
            fill(nx, ny - 1, nw, 2, col);
        }
    }
}

static char barsBuf[12];
static void bars_hidden_warn(int k) {
    uint32_t plen = P.pat[k].bars * TPB;
    int hidden = 0;
    for (int c = 0; c < P.nch; c++) for (int i = 0; i < PC(k, c); i++) if (PN(k, c)[i].start >= plen) hidden++;
    if (hidden) { char b[96]; snprintf(b, sizeof(b), "%d notes are past the new end - still saved, make it longer to get them back", hidden); setToast(b); }
}
static void bars_picker(int x, int y, int k) {
    Pattern *pt = &P.pat[k];
    int before = pt->bars;
    text(x, y + 4, "Bars", C_DIM, fNorm);
    static const int opt[] = {1, 2, 4, 8};
    for (int i = 0; i < 4; i++) {
        char b[8]; snprintf(b, sizeof(b), "%d", opt[i]);
        if (button(x + 38 + i * 30, y, 26, 24, b, pt->bars == opt[i])) { begin_edit(); pt->bars = opt[i]; }
    }
    if (editBuf == barsBuf) {
        int b = atoi(barsBuf);
        if (b > MAXBARS) { b = MAXBARS; snprintf(barsBuf, sizeof(barsBuf), "%d", b); }
        if (b >= 1) pt->bars = b;
    } else snprintf(barsBuf, sizeof(barsBuf), "%d", pt->bars);
    int custom = pt->bars != 1 && pt->bars != 2 && pt->bars != 4 && pt->bars != 8;
    textfield(900, x + 160, y, 60, 24, barsBuf, 5, fBold, custom ? C_ACC : C_TEXT);
    if (pt->bars < before && editBuf != barsBuf) bars_hidden_warn(k);
    hint(x + 160, y, 60, 24, "Custom length - click and type any number of bars (up to 9999), Enter to finish");
}

static void preview(int ch, int key, int vel) { if (npq < 64) pq[npq++] = (PrevEv){1, ch, key, vel, 0}; }
static void preview_hold(int ch, int key, int vel) { if (npq < 64) pq[npq++] = (PrevEv){1, ch, key, vel, 1}; }
static void preview_off(int ch, int key) { if (npq < 64) pq[npq++] = (PrevEv){0, ch, key, 0, 0}; }

static void new_project(void) {
    push_undo();
    project_empty(&P);
    channel_add(&P, 0); channel_add(&P, 2); channel_add(&P, 3); channel_add(&P, 1);
    curpat = 0; selch = 0; curFile[0] = 0; songmode = 0; cmdPlay = 2;
    setToast("New project");
}

static void ne_open(int slot, int a, int b);
static int keepSel = 0, restoreOpen = 0;
static int lastCopyKind = 0;
static void lane_fit(int c);
static void import_midi(const wchar_t *path);
typedef struct PatClipS PatClip;
static PatClip *pclip;
static void pat_copy(void);
static int pat_paste_clip(PatClip *pc, int intoCurrent);
static void pat_to_library(void);
// ---------- file io ----------
typedef struct { char file[48]; short *data; int frames; float *pmin, *pmax; int npk; } SCache;
static SCache scache[MAXSMP];
#define PKB 256
static int save_pcm(const char *file, const short *d, int frames);
static short *load_pcm(const char *file, int *frames);
static int save_to(const wchar_t *path, Project *p, int embed) {
    FILE *f = _wfopen(path, L"wb");
    if (!f) return 0;
    p->magic = PROJ_MAGIC; p->version = PROJ_VERSION;
    size_t n = fwrite(p, sizeof(Project), 1, f);
    if (embed) {
        for (int s = 0; s < MAXSMP; s++) {
            if (!p->smp[s].file[0] || !scache[s].data || strcmp(scache[s].file, p->smp[s].file)) continue;
            fwrite("SMPL", 1, 4, f);
            fwrite(&s, 4, 1, f);
            fwrite(&scache[s].frames, 4, 1, f);
            fwrite(scache[s].data, 4, scache[s].frames, f);
        }
    }
    fclose(f);
    return n == 1;
}
static int load_from(const wchar_t *path, Project *p) {
    FILE *f = _wfopen(path, L"rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (len <= 0 || len > 64 * 1024 * 1024) { fclose(f); return 0; }
    void *buf = malloc(len);
    size_t n = fread(buf, 1, len, f);
    fclose(f);
    static Project tmp;
    int ok = n == (size_t)len && project_load_blob(&tmp, buf, len);
    if (ok && tmp.version == PROJ_VERSION && (size_t)len > sizeof(Project)) {
        size_t q = sizeof(Project);
        unsigned char *b = buf;
        while (q + 12 <= (size_t)len && !memcmp(b + q, "SMPL", 4)) {
            int s = *(int *)(b + q + 4), fr = *(int *)(b + q + 8);
            if (s < 0 || s >= MAXSMP || fr <= 0 || q + 12 + (size_t)fr * 4 > (size_t)len) break;
            int ex = 0;
            short *have = load_pcm(tmp.smp[s].file, &ex);
            if (!have || ex != fr) save_pcm(tmp.smp[s].file, (short *)(b + q + 12), fr);
            free(have);
            q += 12 + (size_t)fr * 4;
        }
    }
    free(buf);
    if (ok) memcpy(p, &tmp, sizeof(Project));
    return ok;
}
static void autosave(void) {
    wchar_t tmp[MAX_PATH], bak[MAX_PATH];
    swprintf(tmp, MAX_PATH, L"%ls.tmp", sessionPath);
    swprintf(bak, MAX_PATH, L"%ls.bak", sessionPath);
    if (save_to(tmp, &P, 0)) {
        CopyFileW(sessionPath, bak, FALSE);
        MoveFileExW(tmp, sessionPath, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    }
    FILE *f = _wfopen(sessionPathTxt, L"wb");
    if (f) { fwrite(curFile, sizeof(wchar_t), wcslen(curFile), f); fclose(f); }
    autosaveDirty = 0;
}
static int file_dialog(int save, wchar_t *out, const wchar_t *filter, const wchar_t *ext) {
    OPENFILENAMEW of = {0};
    of.lStructSize = sizeof(of);
    of.hwndOwner = hwnd;
    of.lpstrFilter = filter;
    of.lpstrFile = out;
    of.nMaxFile = MAX_PATH;
    of.lpstrDefExt = ext;
    of.Flags = OFN_EXPLORER | (save ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);
    memset(&in, 0, sizeof(in));
    return save ? GetSaveFileNameW(&of) : GetOpenFileNameW(&of);
}
static void do_save(int as) {
    wchar_t path[MAX_PATH];
    if (as || !curFile[0]) {
        wcscpy(path, curFile[0] ? curFile : L"My Song.pulse");
        if (!file_dialog(1, path, L"Pulse Project (*.pulse)\0*.pulse\0All Files\0*.*\0", L"pulse")) return;
        wcscpy(curFile, path);
    }
    if (save_to(curFile, &P, 1)) { dirty = 0; setToast("Saved"); }
    else setToast("Save failed!");
}
static void do_open(void) {
    wchar_t path[MAX_PATH] = L"";
    if (!file_dialog(0, path, L"Pulse Project (*.pulse)\0*.pulse\0All Files\0*.*\0", L"pulse")) return;
    static Project tmp;
    if (load_from(path, &tmp)) {
        push_undo();
        memcpy(&P, &tmp, sizeof(Project));
        wcscpy(curFile, path);
        dirty = 0; curpat = 0; selch = 0; cmdPlay = 2;
        setToast("Project loaded");
    } else setToast("Couldn't open that file");
}
static void do_export(void) {
    wchar_t path[MAX_PATH] = L"Pulse export.wav";
    if (!file_dialog(1, path, L"WAV Audio (*.wav)\0*.wav\0", L"wav")) return;
    int sm = songmode && song_len_ticks(&P) > 0;
    static Project copy;
    memcpy(&copy, &P, sizeof(Project));
    int frames;
    SetCursor(LoadCursor(NULL, IDC_WAIT));
    const short *sd[MAXSMP]; int sf[MAXSMP];
    for (int i = 0; i < MAXSMP; i++) { sd[i] = scache[i].data; sf[i] = scache[i].frames; }
    float *buf = engine_bounce(&copy, sm, curpat, sd, sf, &frames);
    FILE *f = _wfopen(path, L"wb");
    if (!f) { free(buf); setToast("Export failed"); return; }
    int last = frames;
    while (last > SR && fabsf(buf[(last - 1) * 2]) < 0.0001f && fabsf(buf[(last - 1) * 2 + 1]) < 0.0001f) last--;
    frames = last;
    int dataBytes = frames * 4;
    unsigned char h[44] = "RIFF....WAVEfmt ";
    *(int *)(h + 4) = 36 + dataBytes;
    *(int *)(h + 16) = 16; *(short *)(h + 20) = 1; *(short *)(h + 22) = 2;
    *(int *)(h + 24) = SR; *(int *)(h + 28) = SR * 4; *(short *)(h + 32) = 4; *(short *)(h + 34) = 16;
    memcpy(h + 36, "data", 4); *(int *)(h + 40) = dataBytes;
    fwrite(h, 1, 44, f);
    short *pcm = malloc(frames * 4);
    for (int i = 0; i < frames * 2; i++) {
        float v = buf[i]; if (v > 1) v = 1; if (v < -1) v = -1;
        pcm[i] = (short)(v * 32767);
    }
    fwrite(pcm, 4, frames, f);
    fclose(f); free(pcm); free(buf);
    char msg[96]; snprintf(msg, sizeof(msg), "Exported %s (%.1fs)", sm ? "song" : "pattern", frames / (double)SR);
    setToast(msg);
}



// ---------- library (persists across projects) ----------
typedef struct { int type; char name[40]; char file[48]; int frames; int nnotes; int spare[4]; } LibEntry;
#define MAXLIB 512
static LibEntry lib[MAXLIB];
static int nlib = 0, libLoaded = 0, libDirty = 0;
static void lib_save(void) {
    wchar_t p[MAX_PATH]; swprintf(p, MAX_PATH, L"%ls\\library.idx", dataDir);
    FILE *f = _wfopen(p, L"wb");
    if (!f) return;
    fwrite("PLIB", 1, 4, f); fwrite(&nlib, 4, 1, f); fwrite(lib, sizeof(LibEntry), nlib, f);
    fclose(f);
}
static void lib_load(void) {
    libLoaded = 1;
    wchar_t p[MAX_PATH]; swprintf(p, MAX_PATH, L"%ls\\library.idx", dataDir);
    FILE *f = _wfopen(p, L"rb");
    if (!f) return;
    char mg[4]; int n = 0;
    if (fread(mg, 1, 4, f) == 4 && !memcmp(mg, "PLIB", 4) && fread(&n, 4, 1, f) == 1 && n >= 0 && n <= MAXLIB)
        nlib = (int)fread(lib, sizeof(LibEntry), n, f);
    fclose(f);
    for (int i = 0; i < nlib; i++) { lib[i].name[39] = 0; lib[i].file[47] = 0; }
}
static void lib_add_audio(const char *name, const char *file, int frames) {
    if (!libLoaded) lib_load();
    for (int i = 0; i < nlib; i++) if (lib[i].type == 0 && !strcmp(lib[i].file, file)) return;
    if (nlib >= MAXLIB) return;
    LibEntry *e = &lib[nlib++];
    memset(e, 0, sizeof(*e));
    e->type = 0; snprintf(e->name, 40, "%s", name); snprintf(e->file, 48, "%s", file); e->frames = frames;
    lib_save();
}

// ---------- samples: cache, decode, import ----------
static void sample_path(const char *file, wchar_t *out) {
    wchar_t wf[64];
    MultiByteToWideChar(CP_UTF8, 0, file, -1, wf, 64);
    swprintf(out, MAX_PATH, L"%ls\\samples\\%ls", dataDir, wf);
}
static int save_pcm(const char *file, const short *d, int frames) {
    wchar_t p[MAX_PATH];
    swprintf(p, MAX_PATH, L"%ls\\samples", dataDir);
    CreateDirectoryW(p, NULL);
    sample_path(file, p);
    FILE *f = _wfopen(p, L"wb");
    if (!f) return 0;
    fwrite("PSMP", 1, 4, f);
    fwrite(&frames, 4, 1, f);
    size_t n = fwrite(d, 4, frames, f);
    fclose(f);
    return n == (size_t)frames;
}
static short *load_pcm(const char *file, int *frames) {
    wchar_t p[MAX_PATH];
    sample_path(file, p);
    FILE *f = _wfopen(p, L"rb");
    if (!f) return NULL;
    char mg[4]; int fr = 0;
    if (fread(mg, 1, 4, f) != 4 || memcmp(mg, "PSMP", 4) || fread(&fr, 4, 1, f) != 1 || fr <= 0 || fr > 200000000) { fclose(f); return NULL; }
    short *d = malloc((size_t)fr * 4);
    if (!d || fread(d, 4, fr, f) != (size_t)fr) { free(d); fclose(f); return NULL; }
    fclose(f);
    *frames = fr;
    return d;
}
static void cache_put(int s, const char *file, short *d, int frames) {
    short *old = scache[s].data; float *o1 = scache[s].pmin, *o2 = scache[s].pmax;
    SCache nc = {{0}};
    snprintf(nc.file, sizeof(nc.file), "%s", file);
    nc.data = d; nc.frames = frames;
    if (d) {
        nc.npk = (frames + PKB - 1) / PKB;
        nc.pmin = malloc(sizeof(float) * nc.npk); nc.pmax = malloc(sizeof(float) * nc.npk);
        for (int b = 0; b < nc.npk; b++) {
            float mn = 0, mx = 0;
            int e = (b + 1) * PKB; if (e > frames) e = frames;
            for (int i = b * PKB; i < e; i++) {
                float v = (d[2 * i] + d[2 * i + 1]) / 65536.0f;
                if (v < mn) mn = v;
                if (v > mx) mx = v;
            }
            nc.pmin[b] = mn; nc.pmax[b] = mx;
        }
    }
    EnterCriticalSection(&cs);
    if (eng->pvData == old && old) { eng->pvOn = 0; eng->pvData = NULL; }
    scache[s] = nc;
    eng->sdata[s] = d; eng->sframes[s] = d ? frames : 0;
    LeaveCriticalSection(&cs);
    if (old && old != d) free(old);
    free(o1); free(o2);
}
static void sync_samples(void) {
    for (int s = 0; s < MAXSMP; s++) {
        const char *want = P.smp[s].file;
        if (!strcmp(scache[s].file, want) && (scache[s].data || !want[0])) continue;
        if (!strcmp(scache[s].file, want) && !scache[s].data && want[0]) continue;
        if (!want[0]) { cache_put(s, "", NULL, 0); continue; }
        int fr = 0;
        short *d = load_pcm(want, &fr);
        cache_put(s, want, d, d ? fr : 0);
    }
}

static float *resample_to_sr(const float *in, int frames, int ch, int rate, int *outFrames) {
    double ratio = (double)rate / SR;
    int of = (int)(frames / ratio);
    float *o = malloc(sizeof(float) * 2 * (of + 1));
    for (int i = 0; i < of; i++) {
        double sp = i * ratio;
        int j = (int)sp; float f = (float)(sp - j);
        int j2 = j + 1 < frames ? j + 1 : j;
        for (int c = 0; c < 2; c++) {
            int cc = c < ch ? c : 0;
            o[2 * i + c] = in[j * ch + cc] * (1 - f) + in[j2 * ch + cc] * f;
        }
    }
    *outFrames = of;
    return o;
}
static short *to_pcm16(const float *st, int frames) {
    short *d = malloc((size_t)frames * 4);
    for (int i = 0; i < frames * 2; i++) {
        float v = st[i]; if (v > 1) v = 1; if (v < -1) v = -1;
        d[i] = (short)(v * 32767);
    }
    return d;
}

static float *decode_wav(const unsigned char *b, size_t len, int *frames, int *ch, int *rate) {
    if (len < 44 || memcmp(b, "RIFF", 4) || memcmp(b + 8, "WAVE", 4)) return NULL;
    int fmt = 0, bits = 0; const unsigned char *data = NULL; size_t dlen = 0;
    size_t p = 12;
    while (p + 8 <= len) {
        uint32_t sz = *(const uint32_t *)(b + p + 4);
        if (!memcmp(b + p, "fmt ", 4) && sz >= 16) {
            fmt = *(const uint16_t *)(b + p + 8); *ch = *(const uint16_t *)(b + p + 10);
            *rate = *(const int *)(b + p + 12); bits = *(const uint16_t *)(b + p + 22);
            if (fmt == 0xFFFE && sz >= 26) fmt = *(const uint16_t *)(b + p + 32);
        } else if (!memcmp(b + p, "data", 4)) {
            data = b + p + 8; dlen = sz;
            if (data + dlen > b + len) dlen = len - (data - b);
        }
        p += 8 + sz + (sz & 1);
    }
    if (!data || *ch < 1 || *rate < 1000 || (fmt != 1 && fmt != 3)) return NULL;
    int bps = bits / 8; if (bps < 1) return NULL;
    int fr = (int)(dlen / (bps * *ch));
    float *o = malloc(sizeof(float) * (size_t)fr * *ch + 16);
    for (int i = 0; i < fr * *ch; i++) {
        const unsigned char *q = data + (size_t)i * bps;
        float v = 0;
        if (fmt == 3 && bits == 32) v = *(const float *)q;
        else if (fmt == 3 && bits == 64) v = (float)*(const double *)q;
        else if (bits == 8) v = (q[0] - 128) / 128.0f;
        else if (bits == 16) v = *(const int16_t *)q / 32768.0f;
        else if (bits == 24) v = ((int32_t)((q[0] << 8) | (q[1] << 16) | (q[2] << 24)) >> 8) / 8388608.0f;
        else if (bits == 32) v = *(const int32_t *)q / 2147483648.0f;
        o[i] = v;
    }
    *frames = fr;
    return o;
}

typedef HRESULT(WINAPI *PMFStartup)(ULONG, DWORD);
typedef HRESULT(WINAPI *PMFCreateMediaType)(IMFMediaType **);
typedef HRESULT(WINAPI *PMFCreateSourceReaderFromURL)(LPCWSTR, IMFAttributes *, IMFSourceReader **);
static float *decode_mf(const wchar_t *path, int *frames, int *ch, int *rate) {
    static int inited = 0;
    static PMFCreateMediaType pCreateMT;
    static PMFCreateSourceReaderFromURL pCreateSR;
    if (!inited) {
        inited = -1;
        HMODULE a = LoadLibraryW(L"mfplat.dll"), b = LoadLibraryW(L"mfreadwrite.dll");
        if (a && b) {
            PMFStartup st = (PMFStartup)GetProcAddress(a, "MFStartup");
            pCreateMT = (PMFCreateMediaType)GetProcAddress(a, "MFCreateMediaType");
            pCreateSR = (PMFCreateSourceReaderFromURL)GetProcAddress(b, "MFCreateSourceReaderFromURL");
            CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
            if (st && pCreateMT && pCreateSR && SUCCEEDED(st(MF_VERSION, MFSTARTUP_LITE))) inited = 1;
        }
    }
    if (inited != 1) return NULL;
    IMFSourceReader *rd = NULL;
    if (FAILED(pCreateSR(path, NULL, &rd))) return NULL;
    IMFSourceReader_SetStreamSelection(rd, (DWORD)MF_SOURCE_READER_ALL_STREAMS, FALSE);
    IMFSourceReader_SetStreamSelection(rd, (DWORD)MF_SOURCE_READER_FIRST_AUDIO_STREAM, TRUE);
    IMFMediaType *mt = NULL;
    pCreateMT(&mt);
    IMFMediaType_SetGUID(mt, &MF_MT_MAJOR_TYPE, &MFMediaType_Audio);
    IMFMediaType_SetGUID(mt, &MF_MT_SUBTYPE, &MFAudioFormat_Float);
    HRESULT hr = IMFSourceReader_SetCurrentMediaType(rd, (DWORD)MF_SOURCE_READER_FIRST_AUDIO_STREAM, NULL, mt);
    IMFMediaType_Release(mt);
    if (FAILED(hr)) { IMFSourceReader_Release(rd); return NULL; }
    IMFMediaType *outT = NULL;
    IMFSourceReader_GetCurrentMediaType(rd, (DWORD)MF_SOURCE_READER_FIRST_AUDIO_STREAM, &outT);
    UINT32 c = 2, r = 44100;
    IMFMediaType_GetUINT32(outT, &MF_MT_AUDIO_NUM_CHANNELS, &c);
    IMFMediaType_GetUINT32(outT, &MF_MT_AUDIO_SAMPLES_PER_SECOND, &r);
    IMFMediaType_Release(outT);
    size_t cap = 1 << 20, n = 0;
    float *buf = malloc(cap * sizeof(float));
    for (;;) {
        DWORD flags = 0; IMFSample *smp = NULL;
        hr = IMFSourceReader_ReadSample(rd, (DWORD)MF_SOURCE_READER_FIRST_AUDIO_STREAM, 0, NULL, &flags, NULL, &smp);
        if (FAILED(hr)) break;
        if (smp) {
            IMFMediaBuffer *mb = NULL;
            if (SUCCEEDED(IMFSample_ConvertToContiguousBuffer(smp, &mb))) {
                BYTE *data; DWORD len;
                if (SUCCEEDED(IMFMediaBuffer_Lock(mb, &data, NULL, &len))) {
                    size_t cnt = len / sizeof(float);
                    if (n + cnt > cap) { while (n + cnt > cap) cap *= 2; buf = realloc(buf, cap * sizeof(float)); }
                    memcpy(buf + n, data, cnt * sizeof(float));
                    n += cnt;
                    IMFMediaBuffer_Unlock(mb);
                }
                IMFMediaBuffer_Release(mb);
            }
            IMFSample_Release(smp);
        }
        if (flags & MF_SOURCE_READERF_ENDOFSTREAM) break;
    }
    IMFSourceReader_Release(rd);
    if (!n || !c) { free(buf); return NULL; }
    *ch = c; *rate = r; *frames = (int)(n / c);
    return buf;
}

static short *decode_audio(const wchar_t *path, int *outFrames) {
    int fr = 0, ch = 0, rate = 0;
    float *raw = NULL;
    FILE *f = _wfopen(path, L"rb");
    if (f) {
        fseek(f, 0, SEEK_END); long len = ftell(f); fseek(f, 0, SEEK_SET);
        if (len > 44 && len < 1500L * 1024 * 1024) {
            unsigned char *b = malloc(len);
            if (b && fread(b, 1, len, f) == (size_t)len) raw = decode_wav(b, len, &fr, &ch, &rate);
            free(b);
        }
        fclose(f);
    }
    if (!raw) raw = decode_mf(path, &fr, &ch, &rate);
    if (!raw || fr <= 0) { free(raw); return NULL; }
    int of;
    float *st = resample_to_sr(raw, fr, ch, rate, &of);
    free(raw);
    short *d = to_pcm16(st, of);
    free(st);
    *outFrames = of;
    return d;
}

static int slot_used(int s) {
    for (int c = 0; c < P.nch; c++) if (P.ch[c].type == IT_SAMPLE && (int)P.ch[c].spare[3] - 1 == s) return 1;
    for (int i = 0; i < P.naclips; i++) if (P.aclips[i].smp == s) return 1;
    for (int u = 0; u < uCount; u++) {
        Project *up = ustack[(uTop - 1 - u + NUNDO * 2) % NUNDO];
        if (up && !strcmp(up->smp[s].file, P.smp[s].file)) {
            for (int c = 0; c < up->nch; c++) if (up->ch[c].type == IT_SAMPLE && (int)up->ch[c].spare[3] - 1 == s) return 1;
            for (int i = 0; i < up->naclips; i++) if (up->aclips[i].smp == s) return 1;
        }
    }
    return 0;
}
static int new_slot(const char *name, short *d, int frames) {
    int s = -1;
    for (int i = 0; i < MAXSMP; i++) if (!P.smp[i].file[0]) { s = i; break; }
    if (s < 0) for (int i = 0; i < MAXSMP; i++) if (!slot_used(i)) { s = i; break; }
    if (s < 0) { setToast("Sample limit reached (64)"); free(d); return -1; }
    char file[48];
    snprintf(file, sizeof(file), "s%08lx%04x%02d.pcm", (unsigned long)GetTickCount(), (unsigned)(rand() & 0xFFFF), s);
    if (!save_pcm(file, d, frames)) { setToast("Couldn't write sample to disk"); free(d); return -1; }
    snprintf(P.smp[s].file, 48, "%s", file);
    snprintf(P.smp[s].name, 40, "%s", name);
    P.smp[s].frames = frames;
    cache_put(s, file, d, frames);
    lib_add_audio(name, file, frames);
    return s;
}
static int slot_from_file(const char *file, const char *name, int frames) {
    for (int i = 0; i < MAXSMP; i++) if (!strcmp(P.smp[i].file, file)) return i;
    int s = -1;
    for (int i = 0; i < MAXSMP; i++) if (!P.smp[i].file[0]) { s = i; break; }
    if (s < 0) for (int i = 0; i < MAXSMP; i++) if (!slot_used(i)) { s = i; break; }
    if (s < 0) { setToast("Sample limit reached (64)"); return -1; }
    snprintf(P.smp[s].file, 48, "%s", file);
    snprintf(P.smp[s].name, 40, "%s", name);
    P.smp[s].frames = frames;
    return s;
}

static int impOpen = 0, impFrames = 0;
static short *impData = NULL;
static char impName[40];
static wchar_t dropPath[MAX_PATH];
static int dropPending = 0;
static int aSel = -1;

static void import_file(const wchar_t *path) {
    const wchar_t *ext = wcsrchr(path, L'.');
    if (ext && (!_wcsicmp(ext, L".mid") || !_wcsicmp(ext, L".midi") || !_wcsicmp(ext, L".musicxml") || !_wcsicmp(ext, L".xml") || !_wcsicmp(ext, L".mxl"))) { import_midi(path); return; }
    SetCursor(LoadCursor(NULL, IDC_WAIT));
    int fr = 0;
    short *d = decode_audio(path, &fr);
    if (!d) { setToast("Couldn't read that audio file"); return; }
    free(impData);
    impData = d; impFrames = fr;
    const wchar_t *base = wcsrchr(path, L'\\');
    base = base ? base + 1 : path;
    WideCharToMultiByte(CP_UTF8, 0, base, -1, impName, sizeof(impName), NULL, NULL);
    impName[sizeof(impName) - 1] = 0;
    char *dot = strrchr(impName, '.'); if (dot) *dot = 0;
    impOpen = 1;
}
static void do_import(void) {
    wchar_t path[MAX_PATH] = L"";
    if (!file_dialog(0, path, L"Audio, MIDI or sheet music\0*.wav;*.mp3;*.m4a;*.aac;*.flac;*.wma;*.mid;*.midi;*.mxl;*.musicxml;*.xml\0All Files\0*.*\0", NULL)) return;
    import_file(path);
}
static int add_sampler(int slot, const char *name) {
    int n = channel_add(&P, 0);
    if (n < 0) { setToast("Channel limit reached"); return -1; }
    Channel *c = &P.ch[n];
    c->type = IT_SAMPLE;
    snprintf(c->name, 24, "%s", name);
    c->spare[3] = (float)(slot + 1);
    c->spare[4] = P.smp[slot].frames > 2 * SR ? 1.0f : 0.0f;
    c->spare[5] = 1;
    c->tune = 0.5f; c->vol = 0.8f;
    return n;
}
static void place_slot(int slot, const char *impName, int impFrames, int asTrack) {
    if (!asTrack) {
        int n = add_sampler(slot, impName);
        if (n < 0) return;
        note_add(curpat, n, 0, TPS, 60, 100);
        selch = n; view = 0;
        preview(n, 60, 100);
        setToast("Added as a sound - place it with steps or the piano roll");
    } else {
        if (P.naclips >= MAXACLIPS) { setToast("Track clip limit reached"); return; }
        int tr = 0;
        for (int t = 0; t < PLTRACKS; t++) {
            int used = 0;
            for (int i = 0; i < P.nclips; i++) if (P.clips[i].track == t) used = 1;
            for (int i = 0; i < P.naclips; i++) if (P.aclips[i].track == t) used = 1;
            if (!used) { tr = t; break; }
        }
        AudioClip *a = &P.aclips[P.naclips];
        memset(a, 0, sizeof(*a));
        a->track = tr; a->smp = slot; a->start = 0; a->srcOff = 0; a->len = impFrames; a->gain = 1;
        aSel = P.naclips++;
        snprintf(P.trackname[tr], 16, "%.15s", impName);
        songmode = 1; view = 2; cmdSeek = 0;
        setToast("Added as a track in the Playlist (plays in SONG mode)");
    }
}
static void import_as(int asTrack) {
    if (!impData) return;
    push_undo();
    short *d = impData; impData = NULL;
    int slot = new_slot(impName, d, impFrames);
    impOpen = 0;
    if (slot < 0) return;
    place_slot(slot, impName, impFrames, asTrack);
}
static void import_overlay(void) {
    if (!impOpen) return;
    fill(0, 0, W, H, RGB(8, 9, 12));
    int bw = 520, bh = 190, bx = W / 2 - bw / 2, by = H / 2 - bh / 2;
    rrect(bx, by, bw, bh, 14, C_PANEL, C_ACC);
    text(bx + 20, by + 16, "IMPORT AUDIO", C_DIM, fSmall);
    textl(bx + 20, by + 34, bw - 40, 26, impName, C_TEXT, fBig);
    char info[64]; snprintf(info, sizeof(info), "%.1f seconds", impFrames / (double)SR);
    text(bx + 20, by + 64, info, C_DIM, fNorm);
    int w = (bw - 60) / 2;
    if (button(bx + 20, by + 96, w, 50, "As Sound", 0)) import_as(0);
    hint(bx + 20, by + 96, w, 50, "A sampler instrument - play it with steps / piano roll, pitch follows the keys");
    if (button(bx + 40 + w, by + 96, w, 50, "As Track", 0)) import_as(1);
    hint(bx + 40 + w, by + 96, w, 50, "Full audio in the Playlist, plays along with your song - cut, trim, fade, pitch, reverse");
    textc(bx, by + 152, bw, 20, "Sound = play it with notes      Track = soundtrack in the playlist", C_DIM, fSmall);
    if (button(bx + bw - 80, by + 12, 64, 24, "Cancel", 0)) { impOpen = 0; free(impData); impData = NULL; }
}

// audio clip helpers
static double spt_ui(void) { return samples_per_tick(&P); }
static void aclip_split(int i, double T) {
    if (P.naclips >= MAXACLIPS) { setToast("Track clip limit reached"); return; }
    AudioClip *a = &P.aclips[i];
    double rate = pow(2.0, a->pitch / 12.0);
    int k = (int)((T - a->start) * spt_ui() * rate);
    if (k <= 64 || k >= a->len - 64) return;
    AudioClip b = *a;
    int L = a->len;
    if (!a->reverse) { b.srcOff = a->srcOff + k; b.len = L - k; a->len = k; }
    else { b.srcOff = a->srcOff; b.len = L - k; a->srcOff = a->srcOff + L - k; a->len = k; }
    b.start = (int32_t)T;
    a->fadeOut = 0; b.fadeIn = 0;
    P.aclips[P.naclips++] = b;
}
static void aclip_to_sound(int i) {
    AudioClip *a = &P.aclips[i];
    SCache *sc = &scache[a->smp];
    if (!sc->data) { setToast("Sample data missing"); return; }
    int len = a->len;
    if (a->srcOff + len > sc->frames) len = sc->frames - a->srcOff;
    if (len < 2) return;
    short *d = malloc((size_t)len * 4);
    for (int j = 0; j < len; j++) {
        int src = a->reverse ? a->srcOff + len - 1 - j : a->srcOff + j;
        for (int c = 0; c < 2; c++) {
            float v = sc->data[2 * src + c] * a->gain;
            if (v > 32767) v = 32767;
            if (v < -32768) v = -32768;
            d[2 * j + c] = (short)v;
        }
    }
    char nm[40]; snprintf(nm, sizeof(nm), "%.30s slice", P.smp[a->smp].name);
    int slot = new_slot(nm, d, len);
    if (slot < 0) return;
    int n = add_sampler(slot, nm);
    if (n < 0) return;
    P.ch[n].tune = 0.5f + a->pitch / 48.0f;
    note_add(curpat, n, 0, TPS, 60, 100);
    selch = n;
    setToast("Slice is now a sound in the Channel Rack");
}
static void draw_wave(int s, int x, int y, int w, int h, int srcOff, int len, int reverse, COLORREF col) {
    SCache *sc = &scache[s];
    if (!sc->data || len <= 0 || w <= 0) return;
    RECT cr; GetClipBox(dc, &cr);
    int mid = y + h / 2;
    for (int px = 0; px < w; px++) {
        if (x + px < cr.left || x + px > cr.right) continue;
        double a0 = (double)px / w * len, a1 = (double)(px + 1) / w * len;
        int s0, s1;
        if (!reverse) { s0 = srcOff + (int)a0; s1 = srcOff + (int)a1; }
        else { s0 = srcOff + len - 1 - (int)a1; s1 = srcOff + len - 1 - (int)a0; }
        int b0 = s0 / PKB, b1 = s1 / PKB;
        if (b0 < 0) b0 = 0;
        if (b1 >= sc->npk) b1 = sc->npk - 1;
        float mn = 0, mx = 0;
        for (int b = b0; b <= b1; b++) { if (sc->pmin[b] < mn) mn = sc->pmin[b]; if (sc->pmax[b] > mx) mx = sc->pmax[b]; }
        int y0 = mid - (int)(mx * h / 2), y1 = mid - (int)(mn * h / 2);
        if (y1 <= y0) y1 = y0 + 1;
        fill(x + px, y0, 1, y1 - y0, col);
    }
}


// ---------- rolling backups ----------
#define MAXBK 30
static wchar_t bkNames[64][64];
static int nbk = 0;
static void bk_dir(wchar_t *out) { swprintf(out, MAX_PATH, L"%ls\\history", dataDir); }
static int bk_cmp(const void *a, const void *b) { return wcscmp((const wchar_t *)b, (const wchar_t *)a); }
static void bk_list(void) {
    wchar_t d[MAX_PATH], pat[MAX_PATH];
    bk_dir(d);
    swprintf(pat, MAX_PATH, L"%ls\\b*.pulse", d);
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(pat, &fd);
    nbk = 0;
    if (h != INVALID_HANDLE_VALUE) {
        do { if (nbk < 64) { wcsncpy(bkNames[nbk], fd.cFileName, 63); bkNames[nbk][63] = 0; nbk++; } } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    qsort(bkNames, nbk, sizeof(bkNames[0]), bk_cmp);
}
static void backup_now(void) {
    wchar_t d[MAX_PATH], p[MAX_PATH];
    bk_dir(d);
    CreateDirectoryW(d, NULL);
    swprintf(p, MAX_PATH, L"%ls\\b%010lu.pulse", d, (unsigned long)time(NULL));
    if (!save_to(p, &P, 0)) return;
    backupDirty = 0;
    bk_list();
    for (int i = MAXBK; i < nbk; i++) { swprintf(p, MAX_PATH, L"%ls\\%ls", d, bkNames[i]); DeleteFileW(p); }
    if (nbk > MAXBK) nbk = MAXBK;
}
static int bkScroll = 0;
static void restore_overlay(void) {
    if (!restoreOpen) return;
    fill(0, 0, W, H, RGB(8, 9, 12));
    int bw = 560, bh = H - 160, bx = W / 2 - bw / 2, by = 80;
    rrect(bx, by, bw, bh, 14, C_PANEL, C_ACC);
    text(bx + 20, by + 14, "RESTORE A BACKUP", C_DIM, fSmall);
    textl(bx + 20, by + 30, bw - 120, 22, "Saved automatically every minute while you work (last 30). Ctrl+Z undoes a restore.", C_DIM, fSmall);
    if (button(bx + bw - 84, by + 12, 70, 26, "Close", 0)) { restoreOpen = 0; return; }
    int ly = by + 60, lh = bh - 70;
    if (!nbk) textc(bx, ly + 20, bw, 30, "No backups yet - they start once you've edited for a minute", C_DIM, fNorm);
    if (hit(bx, ly, bw, lh) && in.wheel) bkScroll -= (int)(in.wheel * 40);
    int mx = nbk * 40 - lh; if (mx < 0) mx = 0;
    if (bkScroll > mx) bkScroll = mx;
    if (bkScroll < 0) bkScroll = 0;
    clip(bx + 1, ly, bw - 2, lh);
    for (int i = 0; i < nbk; i++) {
        int y = ly + i * 40 - bkScroll;
        if (y + 36 < ly || y > ly + lh) continue;
        unsigned long t = wcstoul(bkNames[i] + 1, NULL, 10);
        time_t tt = (time_t)t;
        struct tm *lt = localtime(&tt);
        char when[64];
        if (lt) strftime(when, sizeof(when), "%a %b %d   %I:%M:%S %p", lt); else snprintf(when, sizeof(when), "%lu", t);
        long ago = (long)(time(NULL) - tt);
        char ag[32];
        if (ago < 60) snprintf(ag, sizeof(ag), "just now"); else if (ago < 3600) snprintf(ag, sizeof(ag), "%ld min ago", ago / 60); else snprintf(ag, sizeof(ag), "%ld h ago", ago / 3600);
        rrect(bx + 12, y, bw - 24, 36, 8, C_PANEL2, C_LINE);
        text(bx + 24, y + 9, when, C_TEXT, fBold);
        text(bx + 300, y + 10, ag, C_DIM, fNorm);
        if (y >= ly && y + 36 <= ly + lh && button(bx + bw - 110, y + 5, 86, 26, "Restore", 0)) {
            wchar_t d[MAX_PATH], p[MAX_PATH];
            bk_dir(d);
            swprintf(p, MAX_PATH, L"%ls\\%ls", d, bkNames[i]);
            static Project tmp;
            if (load_from(p, &tmp)) {
                push_undo();
                memcpy(&P, &tmp, sizeof(Project));
                restoreOpen = 0;
                setToast("Backup restored (Ctrl+Z to undo)");
            } else setToast("That backup couldn't be read");
        }
    }
    unclip();
}

// ---------- updater ----------
static int http_get(const char *host, const char *path, const char *hdrs, char **out, int *outLen, int *status, char *etag, int etagCap) {
    *out = NULL; *outLen = 0; *status = 0;
    HINTERNET hi = InternetOpenA("Pulse-Updater", INTERNET_OPEN_TYPE_PRECONFIG, NULL, NULL, 0);
    if (!hi) return 0;
    DWORD to = 10000;
    InternetSetOptionA(hi, INTERNET_OPTION_CONNECT_TIMEOUT, &to, sizeof(to));
    InternetSetOptionA(hi, INTERNET_OPTION_RECEIVE_TIMEOUT, &to, sizeof(to));
    HINTERNET hc = InternetConnectA(hi, host, INTERNET_DEFAULT_HTTPS_PORT, NULL, NULL, INTERNET_SERVICE_HTTP, 0, 0);
    if (!hc) { InternetCloseHandle(hi); return 0; }
    DWORD flags = INTERNET_FLAG_SECURE | INTERNET_FLAG_RELOAD | INTERNET_FLAG_NO_CACHE_WRITE | INTERNET_FLAG_PRAGMA_NOCACHE |
                  INTERNET_FLAG_NO_COOKIES | INTERNET_FLAG_NO_UI | INTERNET_FLAG_KEEP_CONNECTION;
    HINTERNET hr = HttpOpenRequestA(hc, "GET", path, NULL, NULL, NULL, flags, 0);
    int ok = 0;
    if (hr && HttpSendRequestA(hr, hdrs, hdrs ? (DWORD)-1 : 0, NULL, 0)) {
        DWORD st = 0, sl = sizeof(st);
        HttpQueryInfoA(hr, HTTP_QUERY_STATUS_CODE | HTTP_QUERY_FLAG_NUMBER, &st, &sl, NULL);
        *status = (int)st;
        if (etag) {
            DWORD el = etagCap - 1;
            if (!HttpQueryInfoA(hr, HTTP_QUERY_ETAG, etag, &el, NULL)) el = 0;
            etag[el] = 0;
        }
        int cap = 65536, len = 0;
        char *buf = malloc(cap);
        DWORD got;
        while (InternetReadFile(hr, buf + len, cap - len - 1, &got) && got > 0) {
            len += got;
            if (cap - len < 32768) { cap *= 2; buf = realloc(buf, cap); }
        }
        buf[len] = 0;
        *out = buf; *outLen = len;
        ok = 1;
    }
    if (hr) InternetCloseHandle(hr);
    InternetCloseHandle(hc);
    InternetCloseHandle(hi);
    return ok;
}

static int try_build_at(const char *ref) {
    char path[256], *buf; int len, st;
    snprintf(path, sizeof(path), "/%s/%s/release/build.txt", REPO, ref);
    if (!http_get("raw.githubusercontent.com", path, "User-Agent: Pulse-Updater\r\n", &buf, &len, &st, NULL, 0)) return -1;
    int b = st == 200 ? atoi(buf) : -1;
    free(buf);
    return b;
}

static int download_build(const char *ref) {
    char path[256], *buf; int len, st;
    updState = 2;
    snprintf(path, sizeof(path), "/%s/%s/release/Pulse.ex_", REPO, ref);
    if (!http_get("raw.githubusercontent.com", path, "User-Agent: Pulse-Updater\r\n", &buf, &len, &st, NULL, 0)) { updState = 4; return 0; }
    int ok = 0;
    if (st == 200 && len > 50000 && buf[0] == 'M' && buf[1] == 'Z') {
        FILE *f = _wfopen(newPath, L"wb");
        if (f) { ok = fwrite(buf, 1, len, f) == (size_t)len; fclose(f); }
    }
    free(buf);
    updState = ok ? 3 : 4;
    return ok;
}

static void upd_log(const char *fmt, ...) {
    wchar_t p[MAX_PATH];
    swprintf(p, MAX_PATH, L"%ls\\update.log", dataDir);
    FILE *f = _wfopen(p, L"ab");
    if (!f) return;
    SYSTEMTIME t; GetLocalTime(&t);
    fprintf(f, "%04d-%02d-%02d %02d:%02d:%02d [build %d] ", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, BUILD_ID);
    va_list ap; va_start(ap, fmt); vfprintf(f, fmt, ap); va_end(ap);
    fputc('\n', f);
    fclose(f);
}
static volatile int readyBuild = 0;
static void act_log(const char *fmt, ...) {
    wchar_t p[MAX_PATH];
    swprintf(p, MAX_PATH, L"%ls\\activity.log", dataDir);
    FILE *f = _wfopen(p, L"ab");
    if (!f) return;
    fseek(f, 0, SEEK_END);
    if (ftell(f) > 2 * 1024 * 1024) { fclose(f); f = _wfopen(p, L"wb"); if (!f) return; }
    SYSTEMTIME t; GetLocalTime(&t);
    fprintf(f, "%02d:%02d:%02d.%03d [b%d] ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds, BUILD_ID);
    va_list ap; va_start(ap, fmt); vfprintf(f, fmt, ap); va_end(ap);
    fputc('\n', f);
    fclose(f);
}

static DWORD WINAPI upd_thread(LPVOID arg) {
    (void)arg;
    char etag[160] = "";
    while (running) {
        char hdrs[400], *buf; int len, st;
        snprintf(hdrs, sizeof(hdrs), "Accept: application/vnd.github.sha\r\nUser-Agent: Pulse-Updater\r\n%s%s%s",
                 etag[0] ? "If-None-Match: " : "", etag, etag[0] ? "\r\n" : "");
        char newTag[160] = "";
        int want = readyBuild > BUILD_ID ? readyBuild : BUILD_ID;
        if (http_get("api.github.com", "/repos/" REPO "/commits/" BRANCH, hdrs, &buf, &len, &st, newTag, sizeof(newTag))) {
            if (st == 200 && len >= 40) {
                char sha[41]; memcpy(sha, buf, 40); sha[40] = 0;
                if (newTag[0]) strcpy(etag, newTag);
                int b = try_build_at(sha);
                if (b > 0) updLatest = b;
                if (b > want) {
                    upd_log("found build %d at %s, downloading", b, sha);
                    if (download_build(sha)) { readyBuild = b; upd_log("build %d downloaded", b); }
                    else { upd_log("download of build %d failed", b); if (readyBuild) updState = 3; }
                } else if (b > 0 && !readyBuild) updState = 1;
            } else if (st == 304) {
                if (!readyBuild && (updState == 0 || updState == 4)) updState = 1;
            } else {
                upd_log("api status %d, falling back to raw", st);
                int b = try_build_at(BRANCH);
                if (b > 0) updLatest = b;
                if (b > want) { if (download_build(BRANCH)) readyBuild = b; else if (readyBuild) updState = 3; }
                else if (b > 0 && !readyBuild) updState = 1;
                else if (b <= 0 && !readyBuild) updState = 4;
            }
            free(buf);
        } else if (!readyBuild) updState = 4;
        for (int i = 0; i < POLL_MS / 100 && running; i++) Sleep(100);
    }
    return 0;
}

static int launch_helper(int relaunch) {
    wchar_t tmpDir[MAX_PATH], helper[MAX_PATH], cmd[MAX_PATH * 3 + 64];
    GetTempPathW(MAX_PATH, tmpDir);
    swprintf(helper, MAX_PATH, L"%lsPulseUpdater_%lu.exe", tmpDir, (unsigned long)GetCurrentProcessId());
    if (!CopyFileW(newPath, helper, FALSE)) { upd_log("copy helper failed err %lu", GetLastError()); return 0; }
    swprintf(cmd, MAX_PATH * 3 + 64, L"\"%ls\" --apply-update %lu \"%ls\" \"%ls\" %d", helper, (unsigned long)GetCurrentProcessId(), exePath, newPath, relaunch);
    STARTUPINFOW si = {sizeof(si)};
    PROCESS_INFORMATION pi;
    if (!CreateProcessW(helper, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) { upd_log("start helper failed err %lu", GetLastError()); return 0; }
    CloseHandle(pi.hProcess); CloseHandle(pi.hThread);
    upd_log("helper started (relaunch=%d)", relaunch);
    return 1;
}

static int swap_in_update(void) {
    DeleteFileW(oldPath);
    if (!MoveFileExW(exePath, oldPath, MOVEFILE_REPLACE_EXISTING)) { upd_log("rename running exe failed err %lu", GetLastError()); return 0; }
    if (!MoveFileExW(newPath, exePath, MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED)) { upd_log("move new exe failed err %lu", GetLastError()); MoveFileExW(oldPath, exePath, 0); return 0; }
    return 1;
}

static void apply_update_and_restart(void) {
    autosave();
    if (launch_helper(1)) { running = 0; noFinalSave = 1; updState = 5; return; }
    if (!swap_in_update()) { setToast("Update couldn't install - details in %APPDATA%\\Pulse\\update.log"); return; }
    STARTUPINFOW si = {sizeof(si)};
    PROCESS_INFORMATION pi;
    wchar_t cmd[MAX_PATH + 16];
    swprintf(cmd, MAX_PATH + 16, L"\"%ls\"", exePath);
    if (CreateProcessW(exePath, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
        CloseHandle(pi.hProcess); CloseHandle(pi.hThread);
    }
    running = 0;
    noFinalSave = 1;
    updState = 5;
}

static int run_apply_helper(void) {
    int argc = 0;
    LPWSTR *argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv || argc < 6 || wcscmp(argv[1], L"--apply-update")) return 0;
    DWORD pid = (DWORD)wcstoul(argv[2], NULL, 10);
    const wchar_t *target = argv[3], *src = argv[4];
    int relaunch = _wtoi(argv[5]);
    HANDLE ph = OpenProcess(SYNCHRONIZE, FALSE, pid);
    if (ph) { WaitForSingleObject(ph, 20000); CloseHandle(ph); }
    int ok = 0;
    for (int i = 0; i < 60 && !ok; i++) {
        if (MoveFileExW(src, target, MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED | MOVEFILE_WRITE_THROUGH)) ok = 1;
        else if (CopyFileW(src, target, FALSE)) { ok = 1; DeleteFileW(src); }
        else Sleep(500);
    }
    if (relaunch) {
        STARTUPINFOW si = {sizeof(si)};
        PROCESS_INFORMATION pi;
        wchar_t cmd[MAX_PATH + 16];
        swprintf(cmd, MAX_PATH + 16, L"\"%ls\"", target);
        if (CreateProcessW(target, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) { CloseHandle(pi.hProcess); CloseHandle(pi.hThread); }
    }
    wchar_t self[MAX_PATH];
    GetModuleFileNameW(NULL, self, MAX_PATH);
    MoveFileExW(self, NULL, MOVEFILE_DELAY_UNTIL_REBOOT);
    LocalFree(argv);
    ExitProcess(ok ? 0 : 1);
    return 1;
}

// ---------- audio ----------
#define NBUF 4
#define ABLK 384
static HWAVEOUT hwo;
static WAVEHDR whdr[NBUF];
static short abuf[NBUF][ABLK * 2];
static HANDLE audioThread;

static void fill_buf(int i) {
    static float tmp[ABLK * 2];
    EnterCriticalSection(&cs);
    engine_render(eng, tmp, ABLK);
    LeaveCriticalSection(&cs);
    for (int k = 0; k < ABLK * 2; k++) {
        float v = tmp[k]; if (v > 1) v = 1; if (v < -1) v = -1;
        abuf[i][k] = (short)(v * 32767);
    }
}

static DWORD WINAPI audio_thread(LPVOID arg) {
    (void)arg;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
    HANDLE ev = CreateEventW(NULL, FALSE, FALSE, NULL);
    WAVEFORMATEX wf = {WAVE_FORMAT_PCM, 2, SR, SR * 4, 4, 16, 0};
    if (waveOutOpen(&hwo, WAVE_MAPPER, &wf, (DWORD_PTR)ev, 0, CALLBACK_EVENT) != MMSYSERR_NOERROR) { audioFail = 1; return 0; }
    for (int i = 0; i < NBUF; i++) {
        whdr[i].lpData = (LPSTR)abuf[i];
        whdr[i].dwBufferLength = ABLK * 4;
        waveOutPrepareHeader(hwo, &whdr[i], sizeof(WAVEHDR));
        fill_buf(i);
        waveOutWrite(hwo, &whdr[i], sizeof(WAVEHDR));
    }
    while (running) {
        WaitForSingleObject(ev, 20);
        for (int i = 0; i < NBUF; i++) {
            if (whdr[i].dwFlags & WHDR_DONE) {
                whdr[i].dwFlags &= ~WHDR_DONE;
                fill_buf(i);
                waveOutWrite(hwo, &whdr[i], sizeof(WAVEHDR));
            }
        }
    }
    waveOutReset(hwo);
    for (int i = 0; i < NBUF; i++) waveOutUnprepareHeader(hwo, &whdr[i], sizeof(WAVEHDR));
    waveOutClose(hwo);
    return 0;
}

// ---------- QWERTY piano ----------
static int kbOct = 0;
static int heldKey[256];
static int qwerty_note(int vk) {
    static const char lo[] = "ZSXDCVGBHNJM";
    static const char hi[] = "Q2W3ER5T6Y7UI9O0P";
    for (int i = 0; lo[i]; i++) if (vk == lo[i]) return 48 + kbOct * 12 + i;
    for (int i = 0; hi[i]; i++) if (vk == hi[i]) return 60 + kbOct * 12 + i;
    return -1;
}

// ---------- views ----------
static int rackScroll = 0;
static int paintOn = 0;
static int stretchCh = -1;
static uint32_t stretchStart = 0;

static const char *TYPE_NAMES[] = {"Synth", "Kick", "Snare", "Hat", "Open Hat", "Clap", "Tom", "808", "Sample"};
static const char *WAVE_NAMES[] = {"Saw", "Square", "Tri", "Sine", "Noise"};


static int is_preset_name(const char *n) {
    for (int i = 0; i < NPRESETS; i++) if (!strcmp(n, PRESETS[i].name)) return 1;
    return n[0] == 0;
}
static void apply_sound(int ci, int preset) {
    Channel *c = &P.ch[ci];
    float keep[3] = {c->spare[0], c->spare[1], c->spare[2]};
    char nm[24]; snprintf(nm, 24, "%s", c->name);
    int rename = is_preset_name(nm);
    c->name[0] = 0;
    chan_preset(c, preset);
    if (!rename) snprintf(c->name, 24, "%s", nm);
    c->spare[0] = keep[0]; c->spare[1] = keep[1]; c->spare[2] = keep[2];
}
static void apply_sample_sound(int ci, int slot) {
    Channel *c = &P.ch[ci];
    float keep[3] = {c->spare[0], c->spare[1], c->spare[2]};
    char nm[24]; snprintf(nm, 24, "%s", c->name);
    int rename = is_preset_name(nm);
    c->type = IT_SAMPLE;
    c->spare[3] = (float)(slot + 1);
    c->spare[4] = P.smp[slot].frames > 2 * SR ? 1.0f : 0.0f;
    c->spare[5] = 1;
    c->tune = 0.5f;
    if (rename) snprintf(c->name, 24, "%.23s", P.smp[slot].name);
    else snprintf(c->name, 24, "%s", nm);
    c->spare[0] = keep[0]; c->spare[1] = keep[1]; c->spare[2] = keep[2];
}
static void sound_menu(int ci) {
    if (ci < 0 || ci >= P.nch) return;
    HMENU m = CreatePopupMenu();
    char title[64]; snprintf(title, sizeof(title), "Change sound of \"%s\" (keeps notes)", P.ch[ci].name);
    AppendMenuA(m, MF_STRING | MF_GRAYED, 0, title);
    AppendMenuA(m, MF_SEPARATOR, 0, NULL);
    for (int i = 0; i < NPRESETS; i++) AppendMenuA(m, MF_STRING, 1 + i, PRESETS[i].name);
    int anyS = 0;
    for (int s2 = 0; s2 < MAXSMP; s2++) {
        if (!P.smp[s2].file[0] || !scache[s2].data) continue;
        if (!anyS) { AppendMenuA(m, MF_SEPARATOR, 0, NULL); anyS = 1; }
        char b[64]; snprintf(b, sizeof(b), "Sample: %.40s", P.smp[s2].name);
        AppendMenuA(m, MF_STRING, 1000 + s2, b);
    }
    POINT pt; GetCursorPos(&pt);
    int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd, NULL);
    DestroyMenu(m);
    memset(&in, 0, sizeof(in));
    if (cmd >= 1 && cmd <= NPRESETS) { push_undo(); apply_sound(ci, cmd - 1); preview(ci, 60, 100); setToast("Sound changed - notes kept"); }
    else if (cmd >= 1000 && cmd < 1000 + MAXSMP) { push_undo(); apply_sample_sound(ci, cmd - 1000); preview(ci, 60, 100); setToast("Sound changed - notes kept"); }
}

static void inst_panel(int X, int Y, int Wd, int Hd) {
    rrect(X, Y, Wd, Hd, 10, C_PANEL, C_LINE);
    if (P.nch == 0) { textc(X, Y, Wd, 40, "No channels", C_DIM, fNorm); return; }
    Channel *c = &P.ch[selch];
    fill(X + 1, Y + 1, Wd - 2, 4, CC(c->color));
    text(X + 14, Y + 12, "INSTRUMENT", C_DIM, fSmall);
    char tb[40]; snprintf(tb, sizeof(tb), "%s", TYPE_NAMES[c->type]);
    text(X + Wd - 14 - textw(tb, fSmall), Y + 12, tb, CC(c->color), fSmall);
    textfield(100 + selch, X + 12, Y + 30, Wd - 24, 28, c->name, 24, fBold, C_TEXT);

    int y = Y + 68;
    text(X + 14, y, "PRESETS", C_DIM, fSmall);
    y += 18;
    int bw = (Wd - 24 - 8) / 3;
    for (int i = 0; i < NPRESETS; i++) {
        int bx = X + 12 + (i % 3) * (bw + 4), by = y + (i / 3) * 26;
        if (button(bx, by, bw, 22, PRESETS[i].name, 0)) {
            begin_edit();
            apply_sound(selch, i);
            preview(selch, 60, 100);
        }
    }
    y += ((NPRESETS + 2) / 3) * 26 + 8;
    line(X + 12, y, X + Wd - 12, y, C_LINE);
    y += 10;

    if (c->type == IT_SYNTH) {
        text(X + 14, y, "OSCILLATOR", C_DIM, fSmall);
        y += 18;
        int ww = (Wd - 24 - 16) / 5;
        for (int i = 0; i < W_COUNT; i++)
            if (button(X + 12 + i * (ww + 4), y, ww, 24, WAVE_NAMES[i], c->wave == i)) { begin_edit(); c->wave = i; preview(selch, 60, 100); }
        y += 32;
        text(X + 14, y + 5, "Octave", C_DIM, fNorm);
        if (button(X + 70, y, 26, 24, "-", 0)) { begin_edit(); if (c->oct > -3) c->oct--; preview(selch, 60, 100); }
        char ob[8]; snprintf(ob, sizeof(ob), "%+d", c->oct);
        textc(X + 98, y, 30, 24, ob, C_TEXT, fBold);
        if (button(X + 130, y, 26, 24, "+", 0)) { begin_edit(); if (c->oct < 3) c->oct++; preview(selch, 60, 100); }
        text(X + 172, y + 5, "Voices", C_DIM, fNorm);
        for (int u = 1; u <= 3; u++) {
            char ub[4]; snprintf(ub, sizeof(ub), "%d", u);
            if (button(X + 222 + (u - 1) * 30, y, 26, 24, ub, c->unison == u)) { begin_edit(); c->unison = u; }
        }
        y += 34;
        int kx = X + 30, sp = (Wd - 44) / 7;
        knob(2001, kx, y + 18, 15, &c->detune, 0, 1, 0.1f, "Detune", "Unison detune");
        knob(2002, kx + sp, y + 18, 15, &c->sub, 0, 1, 0, "Sub", "Sub oscillator (one octave down)");
        knob(2003, kx + sp * 2, y + 18, 15, &c->cutoff, 0, 1, 0.75f, "Cutoff", "Filter cutoff");
        knob(2004, kx + sp * 3, y + 18, 15, &c->reso, 0, 0.98f, 0.2f, "Reso", "Filter resonance");
        knob(2005, kx + sp * 4, y + 18, 15, &c->envamt, 0, 1, 0.3f, "Env", "Filter envelope amount");
        knob(2006, kx + sp * 5, y + 18, 15, &c->fdecay, 0.01f, 2, 0.3f, "F.Dec", "Filter envelope decay");
        knob(2015, kx + sp * 6, y + 18, 15, &c->spare[6], 0, 1, 0, "Blip", "Pitch blip - quick pitch drop at the start of each note (the pluck 'boing')");
        y += 58;
        text(X + 14, y, "ENVELOPE", C_DIM, fSmall);
        y += 16;
        knob(2007, kx, y + 18, 16, &c->a, 0.001f, 2, 0.002f, "Attack", "Attack (s)");
        knob(2008, kx + sp, y + 18, 16, &c->d, 0.01f, 2, 0.3f, "Decay", "Decay (s)");
        knob(2009, kx + sp * 2, y + 18, 16, &c->s, 0, 1, 0.7f, "Sustain", "Sustain level");
        knob(2010, kx + sp * 3, y + 18, 16, &c->r, 0.005f, 3, 0.15f, "Release", "Release (s)");
        y += 58;
    } else if (c->type == IT_SAMPLE) {
        int slot = (int)c->spare[3] - 1;
        text(X + 14, y, "SAMPLE", C_DIM, fSmall);
        if (slot >= 0 && slot < MAXSMP) {
            textl(X + 80, y - 3, Wd - 94, 18, P.smp[slot].name, CC(c->color), fNorm);
            y += 18;
            rrect(X + 12, y, Wd - 24, 54, 6, RGB(16, 18, 22), C_LINE);
            if (scache[slot].data) draw_wave(slot, X + 14, y + 2, Wd - 28, 50, 0, scache[slot].frames, 0, CC(c->color));
            else textc(X + 12, y, Wd - 24, 54, "Sample file missing", C_HOT, fNorm);
            y += 60;
        }
        int kx = X + 40;
        float before = c->tune;
        knob(2014, kx, y + 18, 18, &c->tune, 0, 1, 0.5f, "Pitch", "Pitch");
        if (c->tune != before) c->tune = 0.5f + roundf((c->tune - 0.5f) * 48) / 48.0f;
        char pb[24]; snprintf(pb, sizeof(pb), "%+d st", (int)roundf((c->tune - 0.5f) * 48));
        textc(kx - 30, y + 52, 60, 14, pb, C_ACC, fSmall);
        if (button(X + 90, y + 6, 76, 26, "One-shot", c->spare[4] < 0.5f)) { begin_edit(); c->spare[4] = 0; c->spare[5] = 1; }
        hint(X + 90, y + 6, 76, 26, "Plays the whole sample every hit (good for drum hits)");
        if (button(X + 170, y + 6, 60, 26, "Hold", c->spare[4] >= 0.5f)) { begin_edit(); c->spare[4] = 1; c->spare[5] = 1; }
        hint(X + 170, y + 6, 60, 26, "Stops when the note ends - stretch the note to play more (good for long sounds)");
        if (button(X + Wd - 90, y + 6, 76, 26, "Audition", 0)) preview(selch, 60, 110);
        if (slot >= 0 && slot < MAXSMP && button(X + Wd - 90, y + 36, 76, 26, "Edit", 0)) ne_open(slot, -1, -1);
        hint(X + Wd - 90, y + 36, 76, 26, "Open this sound in the Note Editor");
        y += 70;
    } else {
        text(X + 14, y, "DRUM", C_DIM, fSmall);
        y += 18;
        int kx = X + 40, sp = 70;
        knob(2011, kx, y + 18, 18, &c->tune, 0, 1, 0.5f, "Tune", "Pitch");
        knob(2012, kx + sp, y + 18, 18, &c->decay, 0, 1, 0.5f, "Decay", "Decay length");
        knob(2013, kx + sp * 2, y + 18, 18, &c->tone, 0, 1, 0.5f, "Tone", "Tone / punch / noise");
        if (button(X + Wd - 90, y + 6, 76, 26, "Audition", 0)) preview(selch, 60, 110);
        y += 62;
    }
    line(X + 12, y, X + Wd - 12, y, C_LINE);
    y += 10;
    text(X + 14, y, "CHANNEL", C_DIM, fSmall);
    y += 16;
    knob(2020, X + 36, y + 18, 16, &c->vol, 0, 1.25f, 0.8f, "Volume", "Channel volume");
    knob(2021, X + 96, y + 18, 16, &c->pan, -1, 1, 0, "Pan", "Channel pan");
    text(X + 140, y + 10, "Mixer", C_DIM, fNorm);
    if (button(X + 186, y + 6, 26, 24, "-", 0)) { begin_edit(); if (c->mix > 0) c->mix--; }
    char mb[16]; if (c->mix == 0) strcpy(mb, "M"); else snprintf(mb, sizeof(mb), "%d", c->mix);
    textc(X + 212, y + 6, 32, 24, mb, C_ACC, fBold);
    if (button(X + 244, y + 6, 26, 24, "+", 0)) { begin_edit(); if (c->mix < NMIX - 1) c->mix++; }
    hint(X + 140, y + 6, 130, 24, "Which mixer insert this channel goes to (M = straight to master)");
    y += 58;
    int b3 = (Wd - 24 - 8) / 3;
    if (button(X + 12, y, b3, 26, "Piano Roll", 0)) view = 1;
    if (button(X + 16 + b3, y, b3, 26, "Clone", 0)) {
        if (P.nch < MAXCH) {
            begin_edit();
            int n = P.nch++;
            P.ch[n] = *c;
            snprintf(P.ch[n].name, 24, "%.19s 2", c->name);
            P.ch[n].color = c->color ^ 0x204060;
            for (int k = 0; k < MAXPAT; k++) notes_copy(&P, k, n, k, selch);
            selch = n;
        }
    }
    if (button(X + 20 + b3 * 2, y, b3, 26, "Delete", 0)) {
        begin_edit();
        channel_delete(&P, selch);
        if (selch >= P.nch) selch = P.nch - 1;
        if (selch < 0) selch = 0;
        return;
    }
    y += 36;
    char kb[96]; snprintf(kb, sizeof(kb), "Play: Z-M and Q-P keys   Octave [ ]: %+d", kbOct);
    text(X + 14, y, kb, C_DIM, fSmall);
}

static void view_rack(int X, int Y, int Wd, int Hd) {
    Pattern *pt = &P.pat[curpat];
    int K = curpat;
    int panelW = 340;
    int gw = Wd - panelW - 10;
    rrect(X, Y, gw, Hd, 10, C_PANEL, C_LINE);
    text(X + 14, Y + 10, "CHANNEL RACK", C_DIM, fSmall);
    char pn[64]; snprintf(pn, sizeof(pn), "%s", pt->name);
    textl(X + 120, Y + 5, gw - 418 - 300 - 130, 24, pn, patColor(curpat), fBold);
    bars_picker(X + gw - 418, Y + 5, K);
    {
        int bx2 = X + gw - 418 - 300;
        if (button(bx2, Y + 5, 72, 24, "Copy pat", 0)) pat_copy();
        hint(bx2, Y + 5, 72, 24, "Copy this whole pattern (Ctrl+C) - paste it into any pattern or project");
        if (button(bx2 + 76, Y + 5, 74, 24, "Paste pat", 0)) {
            if (lastCopyKind == 2) pat_paste_clip(pclip, 0);
            else setToast("Use Copy pat first");
        }
        hint(bx2 + 76, Y + 5, 74, 24, "Paste the copied pattern as a new pattern (Ctrl+V)");
        if (button(bx2 + 154, Y + 5, 78, 24, "Paste here", 0)) {
            if (lastCopyKind == 2) pat_paste_clip(pclip, 1);
            else setToast("Use Copy pat first - Paste here replaces this pattern with a copied pattern");
        }
        hint(bx2 + 154, Y + 5, 78, 24, "Replace this pattern with the copied one");
        if (button(bx2 + 236, Y + 5, 56, 24, "Save", 0)) pat_to_library();
        hint(bx2 + 236, Y + 5, 56, 24, "Save this pattern to the Library - use it in any project later");
        pt = &P.pat[curpat]; K = curpat;
    }
    if (button(X + gw - 180, Y + 5, 80, 24, "Clone pat", 0)) {
        begin_edit();
        int n = pattern_new(&P);
        if (n >= 0) {
            P.pat[n] = *pt;
            snprintf(P.pat[n].name, 24, "%.18s copy", pt->name);
            for (int c = 0; c < MAXCH; c++) if (!notes_copy(&P, n, c, K, c)) { setToast("Note limit reached"); break; }
            curpat = K = n; pt = &P.pat[n];
        }
    }
    if (button(X + gw - 94, Y + 5, 80, 24, "Clear", 0)) { begin_edit(); for (int c = 0; c < MAXCH; c++) notes_clear(&P, K, c); }

    int top = Y + 38, avail = Hd - 42;
    int rowH = 30, gap = 4;
    int steps = pt->bars * 16;
    int sx = X + 268, sw = gw - 268 - 14;
    float cw = (float)sw / steps; if (cw > 34) cw = 34;
    if (pt->bars > 4) { steps = 1; cw = (float)sw; }
    int content = P.nch * (rowH + gap) + 120;
    if (hit(X, top, gw, avail) && in.wheel != 0 && !ctrl()) rackScroll -= (int)(in.wheel * 40);
    if (rackScroll > content - avail) rackScroll = content - avail;
    if (rackScroll < 0) rackScroll = 0;
    clip(X + 1, top, gw - 2, avail);
    int playStep = -1;
    if (!songmode && (playing || uiTick > 0)) playStep = (int)(uiTick / TPS);
    for (int c = 0; c < P.nch; c++) {
        Channel *ch = &P.ch[c];
        int y = top + c * (rowH + gap) - rackScroll;
        if (y + rowH < top || y > top + avail) continue;
        int x = X + 12;
        int mhv = hit(x, y + 8, 14, 14);
        circle(x + 7, y + 15, 6, ch->mute ? RGB(60, 64, 72) : C_OK, mhv ? C_TEXT : C_LINE);
        if (mhv && in.lp && !consumed) { consumed = 1; begin_edit(); ch->mute = !ch->mute; }
        hint(x, y + 8, 14, 14, "Mute channel");
        x += 22;
        knob(1000 + c * 10 + 1, x + 12, y + 15, 11, &ch->vol, 0, 1.25f, 0.8f, NULL, "Volume");
        knob(1000 + c * 10 + 2, x + 40, y + 15, 11, &ch->pan, -1, 1, 0, NULL, "Pan");
        x += 58;
        int nhv = hit(x, y, 140, rowH);
        int sel = c == selch;
        rrect(x, y, 140, rowH, 8, sel ? C_PANEL3 : (nhv ? C_PANEL3 : C_PANEL2), sel ? CC(ch->color) : C_LINE);
        fill(x + 4, y + 6, 4, rowH - 12, CC(ch->color));
        textl(x + 14, y, 100, rowH, ch->name, sel ? C_WHITE : C_TEXT, fNorm);
        char mb[8]; if (ch->mix) snprintf(mb, sizeof(mb), "%d", ch->mix); else strcpy(mb, "M");
        textc(x + 112, y, 24, rowH, mb, C_DIM, fSmall);
        if (nhv && in.lp && !consumed) {
            consumed = 1; selch = c;
            if (in.dbl) view = 1;
            else preview(c, 60, 100);
        }
        if (nhv && in.rp && !consumed) { consumed = 1; selch = c; sound_menu(c); }
        hint(x, y, 140, rowH, "Click: select + audition   Double-click: piano roll   Right-click: change sound (keeps notes)");
        if (is_complex(K, c)) {
            int ww = (int)(cw * steps);
            int hv = hit(sx, y, ww, rowH);
            rrect(sx, y, ww, rowH, 6, hv ? C_PANEL3 : RGB(26, 30, 37), mixc(CC(ch->color), C_BG, 0.5f));
            draw_mini(K, c, sx + 4, y + 2, ww - 8, rowH - 4, CC(ch->color));
            if (hv && in.lp && !consumed) { consumed = 1; selch = c; view = 1; }
            hint(sx, y, ww, rowH, "Piano roll pattern - click to edit");
        } else {
            for (int s = 0; s < steps; s++) {
                int cx = sx + (int)(s * cw), cww = (int)((s + 1) * cw) - (int)(s * cw) - 3;
                int ci = step_cover(K, c, s);
                int on = ci >= 0;
                int hv = hit(cx, y, cww + 3, rowH);
                if (on) {
                    Note *n = &PN(K, c)[ci];
                    int s0 = n->start / TPS, span = n->len / TPS;
                    if (s0 + span > steps) span = steps - s0;
                    if (s == s0) {
                        int ex = sx + (int)((s0 + span) * cw) - 3;
                        int playIn = playStep >= s0 && playStep < s0 + span;
                        COLORREF col = hit(cx, y, ex - cx, rowH) ? mixc(CC(ch->color), C_WHITE, 0.15f) : CC(ch->color);
                        rrect(cx, y + 2, ex - cx, rowH - 4, 5, col, playIn ? C_WHITE : mixc(col, C_BG, 0.3f));
                        if (span > 1) fill(ex - 8, y + 9, 3, rowH - 18, mixc(col, C_BG, 0.45f));
                    }
                } else {
                    COLORREF off = ((s / 4) % 2) ? RGB(44, 50, 62) : RGB(56, 63, 78);
                    COLORREF col = hv ? mixc(off, C_TEXT, 0.15f) : off;
                    rrect(cx, y + 2, cww, rowH - 4, 5, col, s == playStep ? C_WHITE : mixc(col, C_BG, 0.3f));
                }
                if (hv && !consumed) {
                    if (in.lp && in.dbl) {
                        consumed = 1; begin_edit();
                        int i = step_cover(K, c, s);
                        if (i < 0) i = note_add(K, c, s * TPS, TPS, 60, 100);
                        if (i >= 0) { stretchCh = c; stretchStart = PN(K, c)[i].start; active = 52; }
                    } else if (in.lp) { consumed = 1; begin_edit(); paintOn = !on; active = 50; step_set(K, c, s, paintOn); if (paintOn) preview(c, 60, 100); }
                    else if (active == 50 && in.l && on != paintOn) { step_set(K, c, s, paintOn); }
                    if (in.rp) { begin_edit(); active = 51; }
                    if (active == 51 && in.r) step_set(K, c, s, 0);
                }
            }
            if (active == 52 && stretchCh == c) {
                int ms = (int)((in.mx - sx) / cw);
                if (ms >= steps) ms = steps - 1;
                Note *ns = PN(K, c);
                int idx = -1;
                for (int i = 0; i < PC(K, c); i++) if (ns[i].start == stretchStart) { idx = i; break; }
                if (idx >= 0) {
                    int st0 = stretchStart / TPS;
                    int span = ms - st0 + 1; if (span < 1) span = 1;
                    ns[idx].len = span * TPS;
                    if (!in.l) {
                        uint32_t e0 = ns[idx].start, e1 = e0 + ns[idx].len;
                        for (int i = PC(K, c) - 1; i >= 0; i--)
                            if (PN(K, c)[i].start > e0 && PN(K, c)[i].start < e1) note_remove(&P, K, c, i);
                    }
                }
                snprintf(status, sizeof(status), "Drag right to stretch into one long note");
            }
            hint(sx, y, (int)(cw * steps), rowH, "Left: toggle steps (drag to paint)   Double-click + drag: stretch into a long note   Right: erase");
        }
    }
    int y = top + P.nch * (rowH + gap) - rackScroll + 8;
    text(X + 14, y + 5, "+ Add", C_DIM, fNorm);
    int ax = X + 70;
    for (int i = 0; i < NPRESETS; i++) {
        int w = textw(PRESETS[i].name, fNorm) + 18;
        if (ax + w > X + gw - 12) { ax = X + 70; y += 30; }
        if (button(ax, y, w, 26, PRESETS[i].name, 0)) {
            begin_edit();
            int n = channel_add(&P, i);
            if (n >= 0) { selch = n; preview(n, 60, 100); }
            else setToast("Channel limit reached");
        }
        ax += w + 6;
    }
    unclip();
    inst_panel(X + gw + 10, Y, panelW, Hd);
}


static int snapT = TPS;
static int lastLen = TPS;

// ---------- selection / groups (Note.pad0 = selected) ----------
static void lane_range(Channel *c, int *lo, int *hi);
#define MAXGRP 8192
static int gN;
static short gCh[MAXGRP];
static int gIdx[MAXGRP];
static uint32_t gStart[MAXGRP], gLen[MAXGRP];
static uint8_t gKey[MAXGRP];
static double gGrabT;
static int gGrabK, gMode, gPrevCh = -1, gPrevKey = -1, gAnchor = -1;

static int in_scope(int c) {
    if (c < 0 || c >= P.nch) return 0;
    if (view == 1) return c == selch;
    if (view == 4) return P.ch[c].spare[0] > 0.5f;
    return 0;
}
static void sel_clear(void) { for (int i = 0; i < P.npool; i++) P.pool[i].pad0 = 0; }
static int sel_count(void) {
    int n = 0;
    for (int c = 0; c < P.nch; c++) if (in_scope(c)) for (int i = 0; i < PC(curpat, c); i++) n += PN(curpat, c)[i].pad0 != 0;
    return n;
}
static void sel_all(void) {
    sel_clear();
    for (int c = 0; c < P.nch; c++) if (in_scope(c)) for (int i = 0; i < PC(curpat, c); i++) PN(curpat, c)[i].pad0 = 1;
}
static void grp_capture(int anchorCh, int anchorIdx) {
    gN = 0; gAnchor = -1;
    for (int c = 0; c < P.nch; c++) {
        if (!in_scope(c)) continue;
        Note *ns = PN(curpat, c);
        for (int i = 0; i < PC(curpat, c) && gN < MAXGRP; i++) {
            if (!ns[i].pad0) continue;
            if (c == anchorCh && i == anchorIdx) gAnchor = gN;
            gCh[gN] = c; gIdx[gN] = i; gStart[gN] = ns[i].start; gLen[gN] = ns[i].len; gKey[gN] = ns[i].key;
            gN++;
        }
    }
}
static void key_bounds(int c, int *lo, int *hi) {
    if (view == 4) lane_range(&P.ch[c], lo, hi);
    else { *lo = 0; *hi = 127; }
}
static void grp_move(double mt, int mk, int plen) {
    int dt = (int)(floor((mt - gGrabT) / snapT + 0.5) * snapT);
    int dk = mk - gGrabK;
    for (int g = 0; g < gN; g++) {
        int lo, hi; key_bounds(gCh[g], &lo, &hi);
        if ((int)gStart[g] + dt < 0) dt = -(int)gStart[g];
        if ((int)gStart[g] + dt > plen - 1) dt = plen - 1 - (int)gStart[g];
        if (gKey[g] + dk < lo) dk = lo - gKey[g];
        if (gKey[g] + dk > hi) dk = hi - gKey[g];
    }
    for (int g = 0; g < gN; g++) {
        Note *n = &PN(curpat, gCh[g])[gIdx[g]];
        n->start = gStart[g] + dt;
        n->key = gKey[g] + dk;
    }
    if (gAnchor >= 0) {
        int c = gCh[gAnchor], k = gKey[gAnchor] + dk;
        if (k != gPrevKey) { if (gPrevKey >= 0) preview_off(gPrevCh, gPrevKey); preview_hold(c, k, 100); gPrevCh = c; gPrevKey = k; }
    }
}
static void grp_scale(double mt) {
    int dl = (int)(floor((mt - gGrabT) / snapT + 0.5) * snapT);
    for (int g = 0; g < gN; g++) {
        int nl = (int)gLen[g] + dl;
        int mn = snapT < (int)gLen[g] ? snapT : (int)gLen[g];
        if (nl < mn) nl = mn;
        if (nl < 1) nl = 1;
        PN(curpat, gCh[g])[gIdx[g]].len = nl;
    }
    if (gAnchor >= 0) lastLen = PN(curpat, gCh[gAnchor])[gIdx[gAnchor]].len;
}
static void grp_end(void) {
    if (gPrevKey >= 0) preview_off(gPrevCh, gPrevKey);
    gPrevKey = -1; gMode = 0; gN = 0;
}

typedef struct { short ch; uint32_t start, len; uint8_t key, vel; } ClipNote;
static ClipNote cbuf[MAXGRP];
static int cbN = 0, cbPat = -1;
static uint32_t cbMin = 0, cbSpan = 0;

static void sel_copy(int cut) {
    cbN = 0;
    uint32_t mn = 0xFFFFFFFFu, mx = 0;
    for (int c = 0; c < P.nch; c++) {
        if (!in_scope(c)) continue;
        Note *ns = PN(curpat, c);
        for (int i = 0; i < PC(curpat, c) && cbN < MAXGRP; i++) {
            if (!ns[i].pad0) continue;
            cbuf[cbN++] = (ClipNote){(short)c, ns[i].start, ns[i].len, ns[i].key, ns[i].vel};
            if (ns[i].start < mn) mn = ns[i].start;
            if (ns[i].start + ns[i].len > mx) mx = ns[i].start + ns[i].len;
        }
    }
    if (!cbN) { setToast("Nothing selected - hold Shift and drag to select"); return; }
    for (int i = 0; i < cbN; i++) cbuf[i].start -= mn;
    cbMin = mn; cbSpan = mx - mn; cbPat = curpat;
    if (cut) {
        push_undo();
        for (int c = 0; c < P.nch; c++) if (in_scope(c)) for (int i = PC(curpat, c) - 1; i >= 0; i--) if (PN(curpat, c)[i].pad0) note_remove(&P, curpat, c, i);
    }
    lastCopyKind = 1;
    char b[64]; snprintf(b, sizeof(b), "%s %d note%s", cut ? "Cut" : "Copied", cbN, cbN == 1 ? "" : "s"); setToast(b);
}
static int pcSet = 0, pcCh = -1, pcPat = -1;
static uint32_t pcTick = 0;
static int boxCh = -1, boxSX = 0, boxSY = 0;

static void sel_paste(void) {
    if (!cbN) { setToast("Clipboard is empty"); return; }
    if (view != 1 && view != 4) { setToast("Paste in the Piano Roll or Pixie"); return; }
    push_undo();
    sel_clear();
    int single = 1;
    for (int i = 1; i < cbN; i++) if (cbuf[i].ch != cbuf[0].ch) single = 0;
    int useSpot = pcSet && pcPat == curpat && pcCh >= 0 && pcCh < P.nch;
    uint32_t off = cbMin;
    if (useSpot) off = pcTick;
    else if (cbPat == curpat) { uint32_t span = cbSpan < 1 ? 1 : cbSpan; off = cbMin + ((span + 15) / 16) * 16; }
    uint32_t maxEnd = 0;
    for (int i = 0; i < cbN; i++) { uint32_t e = off + cbuf[i].start + cbuf[i].len; if (e > maxEnd) maxEnd = e; }
    int needBars = (int)((maxEnd + TPB - 1) / TPB);
    if (needBars > P.pat[curpat].bars) P.pat[curpat].bars = needBars > MAXBARS ? MAXBARS : needBars;
    int plen = P.pat[curpat].bars * TPB;
    int placed = 0, skipped = 0;
    for (int i = 0; i < cbN; i++) {
        int c;
        if (view == 1) c = selch;
        else if (useSpot && single) c = pcCh;
        else c = cbuf[i].ch < P.nch ? cbuf[i].ch : (useSpot ? pcCh : selch);
        uint32_t st = off + cbuf[i].start;
        if (st >= (uint32_t)plen) { skipped++; continue; }
        int idx = note_insert(&P, curpat, c, st, cbuf[i].len, cbuf[i].key, cbuf[i].vel);
        if (idx < 0) { skipped++; continue; }
        PN(curpat, c)[idx].pad0 = 1;
        if (view == 4) { P.ch[c].spare[0] = 1; lane_fit(c); }
        placed++;
    }
    cbMin = off; cbPat = curpat;
    keepSel = 1;
    if (useSpot) { uint32_t span = cbSpan < 1 ? 1 : cbSpan; pcTick = off + ((span + 15) / 16) * 16; }
    char b[96];
    if (skipped) snprintf(b, sizeof(b), "Pasted %d (%d didn't fit)", placed, skipped);
    else snprintf(b, sizeof(b), useSpot ? "Pasted %d note%s at the paste spot" : "Pasted %d note%s", placed, placed == 1 ? "" : "s");
    setToast(b);
}
static void sel_delete(void) {
    if (!sel_count()) return;
    push_undo();
    for (int c = 0; c < P.nch; c++) if (in_scope(c)) for (int i = PC(curpat, c) - 1; i >= 0; i--) if (PN(curpat, c)[i].pad0) note_remove(&P, curpat, c, i);
}
static void draw_box(int x0, int y0, int x1, int y1) {
    if (x1 < x0) { int t = x0; x0 = x1; x1 = t; }
    if (y1 < y0) { int t = y0; y0 = y1; y1 = t; }
    line(x0, y0, x1, y0, C_ACC); line(x1, y0, x1, y1, C_ACC);
    line(x1, y1, x0, y1, C_ACC); line(x0, y1, x0, y0, C_ACC);
}
static int box_hit(int bx0, int by0, int bx1, int by1, int x, int y, int w, int h) {
    if (bx1 < bx0) { int t = bx0; bx0 = bx1; bx1 = t; }
    if (by1 < by0) { int t = by0; by0 = by1; by1 = t; }
    return x < bx1 && x + w > bx0 && y < by1 && y + h > by0;
}



// ---------- pattern clipboard (works across patterns and projects) ----------
struct PatClipS {
    uint32_t magic;
    int bars, nch, n;
    char name[24];
    Channel ch[MAXCH];
    char smpFile[MAXCH][48], smpName[MAXCH][40];
    int smpFrames[MAXCH];
    ClipNote notes[MAXGRP];
};
static PatClip *pclip = NULL;

static void pat_capture(int k, PatClip *pc) {
    memset(pc, 0, sizeof(*pc));
    pc->magic = 0x50415443;
    pc->bars = P.pat[k].bars;
    snprintf(pc->name, 24, "%s", P.pat[k].name);
    for (int c = 0; c < P.nch; c++) {
        if (!PC(k, c)) continue;
        int i = pc->nch++;
        pc->ch[i] = P.ch[c];
        if (P.ch[c].type == IT_SAMPLE) {
            int sl = (int)P.ch[c].spare[3] - 1;
            if (sl >= 0 && sl < MAXSMP) {
                snprintf(pc->smpFile[i], 48, "%s", P.smp[sl].file);
                snprintf(pc->smpName[i], 40, "%s", P.smp[sl].name);
                pc->smpFrames[i] = P.smp[sl].frames;
            }
        }
        Note *ns = PN(k, c);
        for (int j = 0; j < PC(k, c) && pc->n < MAXGRP; j++)
            pc->notes[pc->n++] = (ClipNote){(short)i, ns[j].start, ns[j].len, ns[j].key, ns[j].vel};
    }
}
static void pat_copy(void) {
    if (!pclip) pclip = malloc(sizeof(PatClip));
    pat_capture(curpat, pclip);
    if (!pclip->n) { setToast("This pattern is empty"); return; }
    lastCopyKind = 2;
    char b[80]; snprintf(b, sizeof(b), "Copied pattern \"%s\" (%d notes) - paste it in any pattern or project", pclip->name, pclip->n); setToast(b);
}
static int pat_paste_clip(PatClip *pc, int intoCurrent) {
    if (!pc || !pc->n) { setToast("Nothing copied - use Copy pat first"); return 0; }
    push_undo();
    int k = curpat, origPat = curpat;
    if (!intoCurrent) {
        k = pattern_new(&P);
        if (k < 0) { setToast("Pattern limit reached"); return 0; }
        snprintf(P.pat[k].name, 24, "%.18s copy", pc->name);
    } else for (int c = 0; c < MAXCH; c++) notes_clear(&P, k, c);
    P.pat[k].bars = pc->bars;
    int map[MAXCH];
    for (int i = 0; i < pc->nch; i++) {
        Channel *src = &pc->ch[i];
        int found = -1;
        for (int c = 0; c < P.nch; c++) {
            if (strcmp(P.ch[c].name, src->name) || P.ch[c].type != src->type) continue;
            if (src->type == IT_SAMPLE) {
                int sl = (int)P.ch[c].spare[3] - 1;
                if (sl < 0 || sl >= MAXSMP || strcmp(P.smp[sl].file, pc->smpFile[i])) continue;
            }
            found = c; break;
        }
        if (found < 0) {
            int n = channel_add(&P, 0);
            if (n < 0) { setToast("Channel limit reached - some sounds skipped"); map[i] = -1; continue; }
            int col = P.ch[n].color, mix = P.ch[n].mix;
            P.ch[n] = *src;
            P.ch[n].color = col; P.ch[n].mix = mix;
            if (src->type == IT_SAMPLE) {
                int sl = pc->smpFile[i][0] ? slot_from_file(pc->smpFile[i], pc->smpName[i], pc->smpFrames[i]) : -1;
                P.ch[n].spare[3] = (float)(sl + 1);
            }
            found = n;
        }
        map[i] = found;
    }
    int skipped = 0;
    for (int j = 0; j < pc->n; j++) {
        ClipNote *cn = &pc->notes[j];
        if (cn->ch < 0 || cn->ch >= pc->nch || map[cn->ch] < 0) { skipped++; continue; }
        if (note_insert(&P, k, map[cn->ch], cn->start, cn->len, cn->key, cn->vel) < 0) { skipped++; }
    }
    curpat = k;
    char b[96];
    if (skipped) snprintf(b, sizeof(b), "Pasted pattern (%d notes skipped)", skipped);
    else if (intoCurrent) snprintf(b, sizeof(b), "Pasted into this pattern (Ctrl+Z to undo)");
    else snprintf(b, sizeof(b), "Made NEW pattern \"%.20s\" - \"%.20s\" is untouched (use < > to switch back)", P.pat[k].name, P.pat[origPat].name);
    setToast(b);
    return 1;
}
static void pat_to_library(void) {
    if (!libLoaded) lib_load();
    PatClip *pc = malloc(sizeof(PatClip));
    pat_capture(curpat, pc);
    if (!pc->n) { free(pc); setToast("This pattern is empty"); return; }
    if (nlib >= MAXLIB) { free(pc); setToast("Library is full"); return; }
    char file[48]; snprintf(file, sizeof(file), "p%08lx%04x.pattern", (unsigned long)GetTickCount(), (unsigned)(rand() & 0xFFFF));
    wchar_t p[MAX_PATH];
    swprintf(p, MAX_PATH, L"%ls\\samples", dataDir); CreateDirectoryW(p, NULL);
    sample_path(file, p);
    FILE *f = _wfopen(p, L"wb");
    if (!f) { free(pc); setToast("Couldn't write to the Library"); return; }
    fwrite(pc, sizeof(PatClip), 1, f);
    fclose(f);
    LibEntry *e = &lib[nlib++];
    memset(e, 0, sizeof(*e));
    e->type = 2; e->nnotes = pc->n; snprintf(e->file, 48, "%s", file);
    snprintf(e->name, 40, "%s", pc->name);
    lib_save();
    free(pc);
    setToast("Pattern saved to the Library");
}
static void lib_use_pattern(LibEntry *e) {
    wchar_t p[MAX_PATH]; sample_path(e->file, p);
    FILE *f = _wfopen(p, L"rb");
    if (!f) { setToast("Pattern file missing"); return; }
    PatClip *pc = malloc(sizeof(PatClip));
    int ok = fread(pc, sizeof(PatClip), 1, f) == 1 && pc->magic == 0x50415443 && pc->nch >= 0 && pc->nch <= MAXCH && pc->n >= 0 && pc->n <= MAXGRP;
    fclose(f);
    if (ok) {
        for (int i = 0; i < pc->nch; i++) { pc->ch[i].name[23] = 0; pc->smpFile[i][47] = 0; pc->smpName[i][39] = 0; }
        if (pat_paste_clip(pc, 0)) view = 0;
    } else setToast("Pattern file is from an incompatible version");
    free(pc);
}

static void lib_save_notes(void) {
    if (!libLoaded) lib_load();
    int saveView = view;
    if (view != 1 && view != 4) view = 1;
    int n = 0;
    uint32_t mn = 0xFFFFFFFFu;
    static ClipNote tmp[MAXGRP];
    for (int c = 0; c < P.nch; c++) {
        if (!in_scope(c)) continue;
        Note *ns = PN(curpat, c);
        for (int i = 0; i < PC(curpat, c) && n < MAXGRP; i++) {
            if (!ns[i].pad0) continue;
            tmp[n++] = (ClipNote){(short)c, ns[i].start, ns[i].len, ns[i].key, ns[i].vel};
            if (ns[i].start < mn) mn = ns[i].start;
        }
    }
    view = saveView;
    if (!n) { setToast("Select notes first (Shift+drag), then save them to the Library"); return; }
    if (nlib >= MAXLIB) { setToast("Library is full"); return; }
    for (int i = 0; i < n; i++) tmp[i].start -= mn;
    char file[48]; snprintf(file, sizeof(file), "n%08lx%04x.notes", (unsigned long)GetTickCount(), (unsigned)(rand() & 0xFFFF));
    wchar_t p[MAX_PATH];
    swprintf(p, MAX_PATH, L"%ls\\samples", dataDir); CreateDirectoryW(p, NULL);
    sample_path(file, p);
    FILE *f = _wfopen(p, L"wb");
    if (!f) { setToast("Couldn't write to the Library"); return; }
    fwrite("PNOT", 1, 4, f); fwrite(&n, 4, 1, f); fwrite(tmp, sizeof(ClipNote), n, f);
    fclose(f);
    LibEntry *e = &lib[nlib++];
    memset(e, 0, sizeof(*e));
    e->type = 1; e->nnotes = n; snprintf(e->file, 48, "%s", file);
    snprintf(e->name, 40, "%.20s notes %d", P.ch[selch < P.nch ? selch : 0].name, nlib);
    lib_save();
    char b[64]; snprintf(b, sizeof(b), "Saved %d notes to the Library", n); setToast(b);
}
static void lib_use_notes(LibEntry *e) {
    if (!P.nch) { setToast("Add a sound first"); return; }
    wchar_t p[MAX_PATH]; sample_path(e->file, p);
    FILE *f = _wfopen(p, L"rb");
    if (!f) { setToast("Notes file missing"); return; }
    char mg[4]; int n = 0;
    if (fread(mg, 1, 4, f) == 4 && !memcmp(mg, "PNOT", 4) && fread(&n, 4, 1, f) == 1 && n > 0 && n <= MAXGRP) {
        cbN = (int)fread(cbuf, sizeof(ClipNote), n, f);
        cbPat = -1; cbMin = 0;
    }
    fclose(f);
    if (!cbN) { setToast("Notes file is empty"); return; }
    int single = 1;
    for (int i = 1; i < cbN; i++) if (cbuf[i].ch != cbuf[0].ch) single = 0;
    view = single ? 1 : 4;
    sel_paste();
}
static void lib_use_audio(LibEntry *e, int asTrack) {
    wchar_t p[MAX_PATH]; sample_path(e->file, p);
    if (GetFileAttributesW(p) == INVALID_FILE_ATTRIBUTES) { setToast("Audio file missing from the Library folder"); return; }
    push_undo();
    int slot = slot_from_file(e->file, e->name, e->frames);
    if (slot < 0) return;
    sync_samples();
    place_slot(slot, e->name, e->frames, asTrack);
}
static int libScroll[2];
static void view_library(int X, int Y, int Wd, int Hd) {
    if (!libLoaded) lib_load();
    if (libDirty && editBuf == NULL) { lib_save(); libDirty = 0; }
    int cw = (Wd - 10) / 2;
    for (int col = 0; col < 2; col++) {
        int x = X + col * (cw + 10);
        rrect(x, Y, cw, Hd, 10, C_PANEL, C_LINE);
        text(x + 14, Y + 10, col == 0 ? "LIBRARY - AUDIO" : "LIBRARY - NOTES & PATTERNS", col == 0 ? RGB(94, 234, 212) : C_HOT, fSmall);
        if (col == 0 && button(x + cw - 130, Y + 5, 118, 24, "Import Audio...", 0)) do_import();
        if (col == 1) {
            if (button(x + cw - 150, Y + 5, 138, 24, "Restore backup...", 0)) { bk_list(); bkScroll = 0; restoreOpen = 1; }
            if (button(x + cw - 254, Y + 5, 98, 24, "Open logs", 0)) ShellExecuteW(NULL, L"open", dataDir, NULL, NULL, SW_SHOWNORMAL);
            hint(x + cw - 254, Y + 5, 98, 24, "Opens the Pulse folder - send activity.log if notes go missing");
            hint(x + cw - 150, Y + 5, 138, 24, "Go back to an automatic backup from the last 30 minutes");
            textl(x + 220, Y + 4, cw - 484, 24, "Ctrl+L saves notes, Rack > Save saves a pattern", C_DIM, fSmall);
        }
        int ly = Y + 38, lh = Hd - 44;
        if (hit(x, ly, cw, lh) && in.wheel) libScroll[col] -= (int)(in.wheel * 40);
        int cnt = 0;
        for (int i = 0; i < nlib; i++) if ((lib[i].type ? 1 : 0) == col) cnt++;
        int mx = cnt * 46 - lh; if (mx < 0) mx = 0;
        if (libScroll[col] > mx) libScroll[col] = mx;
        if (libScroll[col] < 0) libScroll[col] = 0;
        if (!cnt) textc(x, ly + 20, cw, 30, col == 0 ? "Imported audio shows up here" : "Saved note clips show up here", C_DIM, fNorm);
        clip(x + 1, ly, cw - 2, lh);
        int k = 0;
        for (int i = 0; i < nlib; i++) {
            LibEntry *e = &lib[i];
            if ((e->type ? 1 : 0) != col) continue;
            int ry = ly + k * 46 - libScroll[col];
            k++;
            if (ry + 42 < ly || ry > ly + lh) continue;
            rrect(x + 8, ry, cw - 16, 42, 8, C_PANEL2, C_LINE);
            int vis = ry >= ly && ry + 42 <= ly + lh;
            if (vis) { if (editBuf != e->name && hit(x + 16, ry + 8, cw - 330, 26) && in.lp) libDirty = 1; textfield(1000 + i, x + 16, ry + 8, cw - 330, 26, e->name, 40, fBold, C_TEXT); }
            else textl(x + 22, ry + 8, cw - 330, 26, e->name, C_TEXT, fBold);
            char inf[32];
            if (col == 0) snprintf(inf, sizeof(inf), "%.1fs", e->frames / (double)SR);
            else snprintf(inf, sizeof(inf), e->type == 2 ? "pattern, %d notes" : "%d notes", e->nnotes);
            text(x + cw - 306, ry + 13, inf, C_DIM, fSmall);
            if (!vis) continue;
            int bx = x + cw - 240;
            if (col == 0) {
                if (button(bx, ry + 8, 70, 26, "Sound", 0)) lib_use_audio(e, 0);
                if (button(bx + 74, ry + 8, 70, 26, "Track", 0)) lib_use_audio(e, 1);
            } else {
                if (e->type == 2) { if (button(bx, ry + 8, 144, 26, "Add as new pattern", 0)) lib_use_pattern(e); }
                else if (button(bx, ry + 8, 144, 26, "Paste into pattern", 0)) lib_use_notes(e);
            }
            if (button(bx + 150, ry + 8, 74, 26, "Remove", 0)) {
                memmove(&lib[i], &lib[i + 1], sizeof(LibEntry) * (nlib - i - 1));
                nlib--; lib_save();
                break;
            }
        }
        unclip();
    }
}


// ---------- note editor (sample editor) ----------
static int neSlot = -1, selA = -1, selB = -1;
static double neFpp = 0, neScroll = 0;

static void ne_open(int slot, int a, int b) {
    neSlot = slot; selA = a; selB = b; neFpp = 0; neScroll = 0; view = 6;
}
static void ne_play(int a, int b) {
    if (neSlot < 0 || !scache[neSlot].data) return;
    EnterCriticalSection(&cs);
    eng->pvData = scache[neSlot].data; eng->pvFrames = scache[neSlot].frames;
    eng->pvPos = a; eng->pvEnd = b; eng->pvOn = 1;
    LeaveCriticalSection(&cs);
}
static void ne_stop(void) { EnterCriticalSection(&cs); eng->pvOn = 0; LeaveCriticalSection(&cs); }
static void ne_range(int *a, int *b) {
    int N = scache[neSlot].frames;
    if (selA >= 0 && selB >= 0 && selA != selB) { *a = selA < selB ? selA : selB; *b = selA < selB ? selB : selA; }
    else { *a = 0; *b = N; }
    if (*a < 0) *a = 0;
    if (*b > N) *b = N;
}
static void ne_commit(short *d, int n, int na, int nb) {
    int s = neSlot;
    if (n < 2) { free(d); setToast("That would leave the sound empty"); return; }
    push_undo();
    char file[48];
    snprintf(file, sizeof(file), "s%08lx%04x%02d.pcm", (unsigned long)GetTickCount(), (unsigned)(rand() & 0xFFFF), s);
    if (!save_pcm(file, d, n)) { free(d); setToast("Couldn't write sample"); return; }
    snprintf(P.smp[s].file, 48, "%s", file);
    P.smp[s].frames = n;
    cache_put(s, file, d, n);
    for (int i = 0; i < P.naclips; i++) {
        AudioClip *a = &P.aclips[i];
        if (a->smp != s) continue;
        if (a->srcOff >= n) { a->srcOff = 0; a->len = n; }
        if (a->srcOff + a->len > n) a->len = n - a->srcOff;
    }
    selA = na; selB = nb;
}
enum { NE_CUT, NE_CROP, NE_SILENCE, NE_REVERSE, NE_NORM, NE_FADEIN, NE_FADEOUT, NE_GAIN, NE_PITCH, NE_REPEAT };
static void ne_apply(int op, double arg) {
    if (neSlot < 0 || !scache[neSlot].data) return;
    ne_stop();
    SCache *sc = &scache[neSlot];
    int N = sc->frames, a, b;
    ne_range(&a, &b);
    int L = b - a;
    if (L < 1) return;
    const short *src = sc->data;
    short *d = NULL;
    int n = N, na = a, nb = b;
    switch (op) {
    case NE_CUT:
        n = N - L; d = malloc((size_t)(n > 0 ? n : 1) * 4);
        memcpy(d, src, (size_t)a * 4); memcpy(d + 2 * a, src + 2 * b, (size_t)(N - b) * 4);
        na = nb = -1;
        break;
    case NE_CROP:
        n = L; d = malloc((size_t)n * 4); memcpy(d, src + 2 * a, (size_t)n * 4);
        na = -1; nb = -1;
        break;
    case NE_REPEAT:
        n = N + L; d = malloc((size_t)n * 4);
        memcpy(d, src, (size_t)b * 4); memcpy(d + 2 * b, src + 2 * a, (size_t)L * 4); memcpy(d + 2 * (b + L), src + 2 * b, (size_t)(N - b) * 4);
        na = b; nb = b + L;
        break;
    case NE_PITCH: {
        double ratio = pow(2.0, arg / 12.0);
        int nl = (int)(L / ratio); if (nl < 1) nl = 1;
        n = N - L + nl; d = malloc((size_t)n * 4);
        memcpy(d, src, (size_t)a * 4);
        for (int i = 0; i < nl; i++) {
            double sp = a + i * ratio; int j = (int)sp; float f = (float)(sp - j);
            int j2 = j + 1 < b ? j + 1 : j;
            for (int c = 0; c < 2; c++) d[2 * (a + i) + c] = (short)(src[2 * j + c] * (1 - f) + src[2 * j2 + c] * f);
        }
        memcpy(d + 2 * (a + nl), src + 2 * b, (size_t)(N - b) * 4);
        nb = a + nl;
        break;
    }
    default: {
        d = malloc((size_t)N * 4); memcpy(d, src, (size_t)N * 4);
        float peak = 1;
        if (op == NE_NORM) { peak = 0; for (int i = 2 * a; i < 2 * b; i++) { float v = fabsf((float)d[i]); if (v > peak) peak = v; } if (peak < 1) peak = 1; }
        for (int i = a; i < b; i++) {
            float g = 1;
            float t = (float)(i - a) / L;
            switch (op) {
            case NE_SILENCE: g = 0; break;
            case NE_NORM: g = 32112.0f / peak; break;
            case NE_FADEIN: g = t; break;
            case NE_FADEOUT: g = 1 - t; break;
            case NE_GAIN: g = powf(10.0f, (float)arg / 20.0f); break;
            }
            if (op == NE_REVERSE) continue;
            for (int c = 0; c < 2; c++) {
                float v = d[2 * i + c] * g;
                if (v > 32767) v = 32767;
                if (v < -32768) v = -32768;
                d[2 * i + c] = (short)v;
            }
        }
        if (op == NE_REVERSE)
            for (int i = 0; i < L / 2; i++)
                for (int c = 0; c < 2; c++) { short t = d[2 * (a + i) + c]; d[2 * (a + i) + c] = d[2 * (b - 1 - i) + c]; d[2 * (b - 1 - i) + c] = t; }
        if (selA < 0 || selA == selB) { na = -1; nb = -1; }
        break;
    }
    }
    ne_commit(d, n, na, nb);
}
static short *ne_copy_sel(int *n) {
    int a, b; ne_range(&a, &b);
    *n = b - a;
    short *d = malloc((size_t)(*n > 0 ? *n : 1) * 4);
    memcpy(d, scache[neSlot].data + 2 * a, (size_t)*n * 4);
    return d;
}
static void ne_wave(int s, int x, int y, int w, int h, double start, double fpp, COLORREF col) {
    SCache *sc = &scache[s];
    int mid = y + h / 2;
    line(x, mid, x + w, mid, C_LINE);
    for (int px = 0; px < w; px++) {
        double f0 = start + px * fpp, f1 = f0 + fpp;
        if (f0 >= sc->frames) break;
        if (f1 > sc->frames) f1 = sc->frames;
        float mn = 0, mx = 0;
        if (fpp < PKB * 2) {
            for (int i = (int)f0; i < (int)ceil(f1) && i < sc->frames; i++) {
                float v = (sc->data[2 * i] + sc->data[2 * i + 1]) / 65536.0f;
                if (v < mn) mn = v;
                if (v > mx) mx = v;
            }
        } else {
            for (int bk = (int)(f0 / PKB); bk <= (int)(f1 / PKB) && bk < sc->npk; bk++) {
                if (sc->pmin[bk] < mn) mn = sc->pmin[bk];
                if (sc->pmax[bk] > mx) mx = sc->pmax[bk];
            }
        }
        int y0 = mid - (int)(mx * h / 2), y1 = mid - (int)(mn * h / 2);
        if (y1 <= y0) y1 = y0 + 1;
        fill(x + px, y0, 1, y1 - y0, col);
    }
}
static void view_noteed(int X, int Y, int Wd, int Hd) {
    rrect(X, Y, Wd, Hd, 10, C_PANEL, C_LINE);
    text(X + 14, Y + 10, "NOTE EDITOR", RGB(250, 204, 21), fSmall);
    int list[MAXSMP], nl = 0;
    for (int i = 0; i < MAXSMP; i++) if (P.smp[i].file[0] && scache[i].data && slot_used(i)) list[nl++] = i;
    if (neSlot >= 0 && (neSlot >= MAXSMP || !scache[neSlot].data)) neSlot = -1;
    if (neSlot < 0 && nl) neSlot = list[0];
    if (neSlot < 0) {
        textc(X, Y + 60, Wd, 30, "Import some audio first (Import Audio or drag a file in) - then edit it here", C_DIM, fBold);
        return;
    }
    int cur = 0;
    for (int i = 0; i < nl; i++) if (list[i] == neSlot) cur = i;
    SCache *sc = &scache[neSlot];
    int N = sc->frames;
    if (button(X + 110, Y + 5, 26, 24, "<", 0) && nl) { neSlot = list[(cur + nl - 1) % nl]; selA = selB = -1; neFpp = 0; }
    rrect(X + 140, Y + 5, 220, 24, 6, C_PANEL2, RGB(250, 204, 21));
    textc(X + 140, Y + 5, 220, 24, P.smp[neSlot].name, C_TEXT, fBold);
    if (button(X + 364, Y + 5, 26, 24, ">", 0) && nl) { neSlot = list[(cur + 1) % nl]; selA = selB = -1; neFpp = 0; }
    int a, b; ne_range(&a, &b);
    char inf[96];
    if (selA >= 0 && selA != selB) snprintf(inf, sizeof(inf), "%.2fs total   selection %.3fs - %.3fs (%.3fs)", N / (double)SR, a / (double)SR, b / (double)SR, (b - a) / (double)SR);
    else snprintf(inf, sizeof(inf), "%.2fs total   (no selection - edits apply to the whole sound)", N / (double)SR);
    text(X + 404, Y + 9, inf, C_DIM, fNorm);
    int x = X + 14, y = Y + 38;
    if (button(x, y, 86, 26, "Play sel", 0)) ne_play(a, b);
    if (button(x + 90, y, 76, 26, "Play all", 0)) ne_play(0, N);
    if (button(x + 170, y, 56, 26, "Stop", 0)) ne_stop();
    x += 244;
    struct { const char *n; int op; double arg; const char *tip; } ops[] = {
        {"Cut", NE_CUT, 0, "Delete the selection (Delete key)"}, {"Crop", NE_CROP, 0, "Keep only the selection"},
        {"Silence", NE_SILENCE, 0, "Make the selection silent"}, {"Reverse", NE_REVERSE, 0, "Play the selection backwards"},
        {"Normalize", NE_NORM, 0, "Make the selection as loud as possible without clipping"},
        {"Fade In", NE_FADEIN, 0, "Fade the selection in"}, {"Fade Out", NE_FADEOUT, 0, "Fade the selection out"},
        {"-3 dB", NE_GAIN, -3, "Quieter"}, {"+3 dB", NE_GAIN, 3, "Louder"},
        {"Pitch -1", NE_PITCH, -1, "Down a semitone (also slower)"}, {"Pitch +1", NE_PITCH, 1, "Up a semitone (also faster)"},
        {"-12", NE_PITCH, -12, "Down an octave"}, {"+12", NE_PITCH, 12, "Up an octave"},
        {"Repeat", NE_REPEAT, 0, "Duplicate the selection right after itself"},
    };
    for (int i = 0; i < (int)(sizeof(ops) / sizeof(ops[0])); i++) {
        int w = textw(ops[i].n, fNorm) + 18;
        if (x + w > X + Wd - 240) { x = X + 258; y += 30; }
        if (button(x, y, w, 26, ops[i].n, 0)) ne_apply(ops[i].op, ops[i].arg);
        hint(x, y, w, 26, ops[i].tip);
        x += w + 4;
    }
    int rx = X + Wd - 232;
    if (button(rx, Y + 38, 108, 26, "New Sound", 0)) {
        int n; short *d = ne_copy_sel(&n);
        if (n > 1) {
            push_undo();
            char nm[40]; snprintf(nm, sizeof(nm), "%.30s edit", P.smp[neSlot].name);
            int sl = new_slot(nm, d, n);
            if (sl >= 0) { int c = add_sampler(sl, nm); if (c >= 0) { note_add(curpat, c, 0, TPS, 60, 100); selch = c; setToast("Selection added as a new sound in the Channel Rack"); } }
        } else free(d);
    }
    hint(rx, Y + 38, 108, 26, "Turn the selection (or whole sound) into a new sampler sound");
    if (button(rx + 112, Y + 38, 108, 26, "To Library", 0)) {
        int n; short *d = ne_copy_sel(&n);
        if (n > 1) {
            char nm[40]; snprintf(nm, sizeof(nm), "%.30s edit", P.smp[neSlot].name);
            char file[48]; snprintf(file, sizeof(file), "s%08lx%04xL.pcm", (unsigned long)GetTickCount(), (unsigned)(rand() & 0xFFFF));
            if (save_pcm(file, d, n)) { lib_add_audio(nm, file, n); setToast("Saved to the Library"); }
        }
        free(d);
    }
    y += 34;

    int rulerH = 20;
    int gx = X + 14, gy = y + rulerH, gw = Wd - 28, gh = Y + Hd - 30 - gy;
    double fit = (double)N / gw;
    if (neFpp <= 0 || neFpp > fit) neFpp = fit;
    if (neFpp < 0.05) neFpp = 0.05;
    if (hit(gx, gy - rulerH, gw, gh + rulerH)) {
        if (in.wheel != 0) {
            if (ctrl()) {
                double mf = neScroll + (in.mx - gx) * neFpp;
                neFpp *= in.wheel > 0 ? 1 / 1.25 : 1.25;
                if (neFpp > fit) neFpp = fit;
                if (neFpp < 0.05) neFpp = 0.05;
                neScroll = mf - (in.mx - gx) * neFpp;
            } else neScroll -= in.wheel * gw / 5 * neFpp;
        }
        static int pmx;
        if (in.mp && !consumed) { consumed = 1; active = 92; pmx = in.mx; }
        if (active == 92 && in.m) { neScroll -= (in.mx - pmx) * neFpp; pmx = in.mx; SetCursor(LoadCursor(NULL, IDC_SIZEWE)); }
        snprintf(status, sizeof(status), "Drag: select   Ctrl+wheel: zoom   Wheel / middle-drag: scroll   Delete: cut   Ctrl+A: select all   Edits apply to every use of this sound");
    }
    double maxS = N - gw * neFpp; if (maxS < 0) maxS = 0;
    if (neScroll > maxS) neScroll = maxS;
    if (neScroll < 0) neScroll = 0;

    fill(gx, gy - rulerH, gw, rulerH, C_PANEL2);
    fill(gx, gy, gw, gh, RGB(16, 18, 22));
    clip(gx, gy - rulerH, gw, gh + rulerH);
    double secPx = SR / neFpp;
    double step = 0.001;
    static const double steps[] = {0.001, 0.005, 0.01, 0.05, 0.1, 0.25, 0.5, 1, 2, 5, 10, 30, 60};
    for (int i = 0; i < 13; i++) { step = steps[i]; if (step * secPx > 80) break; }
    double t0 = floor(neScroll / SR / step) * step;
    for (double t = t0; t * SR < neScroll + gw * neFpp; t += step) {
        int lx = gx + (int)((t * SR - neScroll) / neFpp);
        line(lx, gy - rulerH + 8, lx, gy + gh, RGB(44, 50, 60));
        char tb[24]; snprintf(tb, sizeof(tb), step < 0.01 ? "%.3fs" : step < 1 ? "%.2fs" : "%.0fs", t);
        text(lx + 3, gy - rulerH + 2, tb, C_DIM, fSmall);
    }
    if (selA >= 0 && selA != selB) {
        int sx0 = gx + (int)((a - neScroll) / neFpp), sx1 = gx + (int)((b - neScroll) / neFpp);
        fill(sx0, gy, sx1 - sx0 + 1, gh, RGB(52, 46, 20));
        line(sx0, gy, sx0, gy + gh, C_WARN); line(sx1, gy, sx1, gy + gh, C_WARN);
    }
    ne_wave(neSlot, gx, gy + 6, gw, gh - 12, neScroll, neFpp, RGB(250, 204, 21));
    if (selA >= 0 && selA == selB) { int cx = gx + (int)((selA - neScroll) / neFpp); line(cx, gy, cx, gy + gh, C_WHITE); }
    if (eng->pvOn && eng->pvData == sc->data) {
        int px = gx + (int)((eng->pvPos - neScroll) / neFpp);
        line(px, gy, px, gy + gh, C_OK);
    }
    unclip();
    if (hit(gx, gy - rulerH, gw, gh + rulerH)) neScroll += in.hwheel * gw / 6 * neFpp;
    if (eng->pvOn && eng->pvData == sc->data && active == 0) {
        double px = (eng->pvPos - neScroll) / neFpp;
        if (px > gw - 30 || px < 0) neScroll = eng->pvPos - 40 * neFpp;
    }
    hscrollD(101, gx + 4, gy + gh - 13, gw - 8, 10, &neScroll, N, gw * neFpp);
    int mf = (int)(neScroll + (in.mx - gx) * neFpp);
    if (mf < 0) mf = 0;
    if (mf > N) mf = N;
    if (hit(gx, gy - rulerH, gw, gh + rulerH) && in.lp && !consumed) { consumed = 1; active = 91; selA = selB = mf; }
    if (active == 91 && in.l) {
        selB = mf;
        if (in.mx > gx + gw - 10) neScroll += 20 * neFpp;
        if (in.mx < gx + 10) neScroll -= 20 * neFpp;
    }
    textl(X + 14, Y + Hd - 26, Wd - 28, 20, "Tip: open a sound from its instrument panel (Edit) or a track clip (Edit) to jump straight here", C_DIM, fSmall);
}

// piano roll
static float prZoom = 26;
static int prTop = 84;
static int prScrollX = 0;
static int prNote = -1, prMode = 0, prPrevKey = -1, prKeyPrev = -1;
static int boxX0, boxY0;
static double prGrab = 0;

static const char *NOTE_NAMES[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
static int is_black(int k) { int n = k % 12; return n == 1 || n == 3 || n == 6 || n == 8 || n == 10; }

static void view_piano(int X, int Y, int Wd, int Hd) {
    rrect(X, Y, Wd, Hd, 10, C_PANEL, C_LINE);
    if (P.nch == 0) { textc(X, Y, Wd, Hd, "Add a channel in the Channel Rack first", C_DIM, fNorm); return; }
    Channel *ch = &P.ch[selch];
    if (ch->spare[0] < 0.5f) ch->spare[0] = 1;
    Pattern *pt = &P.pat[curpat];
    int K = curpat;
    int plen = pt->bars * TPB;
    int NC = PC(K, selch);
    Note *NS = PN(K, selch);
    text(X + 14, Y + 10, "PIANO ROLL", C_DIM, fSmall);
    if (button(X + 100, Y + 5, 26, 24, "<", 0)) selch = (selch + P.nch - 1) % P.nch;
    rrect(X + 130, Y + 5, 160, 24, 6, C_PANEL2, CC(ch->color));
    textc(X + 130, Y + 5, 160, 24, ch->name, CC(ch->color), fBold);
    if (button(X + 294, Y + 5, 26, 24, ">", 0)) selch = (selch + 1) % P.nch;
    int x = X + 340;
    text(x, Y + 9, "Snap", C_DIM, fNorm);
    static const int snaps[] = {1, 2, 4, 16};
    static const char *snapN[] = {"1/4", "1/2", "Step", "Beat"};
    for (int i = 0; i < 4; i++) if (button(x + 40 + i * 48, Y + 5, 44, 24, snapN[i], snapT == snaps[i])) snapT = snaps[i];
    x += 40 + 4 * 48 + 16;
    if (button(x, Y + 5, 60, 24, "Oct -", 0)) { begin_edit(); for (int i = 0; i < NC; i++) if (NS[i].key >= 12) NS[i].key -= 12; }
    if (button(x + 64, Y + 5, 60, 24, "Oct +", 0)) { begin_edit(); for (int i = 0; i < NC; i++) if (NS[i].key <= 115) NS[i].key += 12; }
    if (button(x + 128, Y + 5, 76, 24, "Quantize", 0)) {
        begin_edit();
        for (int i = 0; i < NC; i++) { Note *n = &NS[i]; n->start = ((n->start + snapT / 2) / snapT) * snapT; if (n->start >= (uint32_t)plen) n->start = plen - snapT; }
    }
    if (button(x + 208, Y + 5, 60, 24, "Clear", 0)) { begin_edit(); notes_clear(&P, K, selch); NC = 0; }
    x += 290;
    bars_picker(x, Y + 5, K);
    plen = pt->bars * TPB;

    int keyW = 64, rulerH = 20, velH = 90;
    int gx = X + keyW + 2, gy = Y + 36 + rulerH, gw = Wd - keyW - 6, gh = Hd - 36 - rulerH - velH - 10;
    int keyH = 14;
    int rows = gh / keyH + 1;
    float ppt = prZoom / TPS;
    if (hit(X, gy, Wd, gh) && in.wheel != 0) {
        if (ctrl()) {
            float old = prZoom;
            prZoom *= in.wheel > 0 ? 1.15f : 1 / 1.15f;
            if (prZoom < 6) prZoom = 6;
            if (prZoom > 90) prZoom = 90;
            double t = (in.mx - gx + prScrollX) / (old / TPS);
            prScrollX = (int)(t * prZoom / TPS - (in.mx - gx));
        } else if (shift()) prScrollX -= (int)(in.wheel * gw / 5);
        else prTop += (int)(in.wheel * 3);
    }
    static int panX, panY, panAcc;
    if (hit(X, gy - rulerH, Wd, gh + rulerH + velH + 10) && in.mp && !consumed) { consumed = 1; active = 64; panX = in.mx; panY = in.my; panAcc = 0; }
    if (active == 64 && in.m) {
        prScrollX -= in.mx - panX;
        panAcc += in.my - panY;
        int rowsMoved = panAcc / keyH;
        prTop += rowsMoved;
        panAcc -= rowsMoved * keyH;
        panX = in.mx; panY = in.my;
        SetCursor(LoadCursor(NULL, IDC_SIZEALL));
        snprintf(status, sizeof(status), "Panning");
    }
    ppt = prZoom / TPS;
    if (hit(X, gy - rulerH, Wd, gh + rulerH)) prScrollX += (int)(in.hwheel * gw / 6);
    if (playing && !songmode && active == 0) {
        int phx = (int)(uiTick * ppt) - prScrollX;
        if (phx > gw - 30 || phx < 0) prScrollX = (int)(uiTick * ppt) - 40;
    }
    int maxScroll = (int)(plen * ppt) - gw + 40; if (maxScroll < 0) maxScroll = 0;
    if (prScrollX > maxScroll) prScrollX = maxScroll;
    if (prScrollX < 0) prScrollX = 0;
    if (prTop > 127) prTop = 127;
    if (prTop < rows) prTop = rows;

    clip(gx, gy, gw, gh);
    for (int r = 0; r < rows; r++) {
        int k = prTop - r;
        int y = gy + r * keyH;
        fill(gx, y, gw, keyH, is_black(k) ? RGB(28, 32, 39) : RGB(36, 41, 50));
        if (k % 12 == 0) line(gx, y + keyH - 1, gx + gw, y + keyH - 1, C_LINE);
    }
    int t0 = (int)(prScrollX / ppt) / TPS * TPS, t1 = (int)((prScrollX + gw) / ppt) + TPS;
    if (t1 > plen) t1 = plen;
    for (int t = t0; t <= t1; t += TPS) {
        int lx = gx + (int)(t * ppt) - prScrollX;
        if (lx < gx - 1 || lx > gx + gw) continue;
        COLORREF lc = t % TPB == 0 ? RGB(90, 100, 120) : t % 16 == 0 ? RGB(60, 68, 82) : RGB(44, 50, 60);
        if (t % 16 != 0 && prZoom < 12) continue;
        line(lx, gy, lx, gy + gh, lc);
    }
    int endx = gx + (int)(plen * ppt) - prScrollX;
    if (endx < gx + gw) fill(endx, gy, gx + gw - endx, gh, RGB(16, 18, 22));
    for (int i = 0; i < NC; i++) {
        Note *n = &NS[i];
        int nx = gx + (int)(n->start * ppt) - prScrollX, nw = (int)(n->len * ppt); if (nw < 4) nw = 4;
        if (nx > gx + gw || nx + nw < gx) continue;
        int ny = gy + (prTop - n->key) * keyH;
        COLORREF col = mixc(CC(ch->color), C_BG, 0.35f - n->vel / 127.0f * 0.35f);
        if (n->pad0) col = mixc(col, C_WHITE, 0.45f);
        rrect(nx, ny, nw, keyH, 4, col, (n->pad0 || (i == prNote && prMode)) ? C_WHITE : mixc(col, C_BG, 0.5f));
        if (nw > 30) {
            char nb[8]; snprintf(nb, sizeof(nb), "%s%d", NOTE_NAMES[n->key % 12], n->key / 12);
            text(nx + 4, ny, nb, RGB(15, 18, 22), fSmall);
        }
    }
    if (pcSet && pcPat == curpat && pcCh == selch) {
        int mx2 = gx + (int)(pcTick * ppt) - prScrollX;
        fill(mx2 - 1, gy, 3, gh, C_HOT);
        tri(mx2 - 6, gy, mx2 + 6, gy, mx2, gy + 8, C_HOT);
    }
    if (!songmode) {
        int px = gx + (int)(uiTick * ppt) - prScrollX;
        line(px, gy, px, gy + gh, C_WARN);
    }
    unclip();

    hscroll(98, gx + 4, gy + gh - 13, gw - 8, 10, &prScrollX, (int)(plen * ppt) + 40);

    // ruler
    fill(gx, gy - rulerH, gw, rulerH, C_PANEL2);
    clip(gx, gy - rulerH, gw, rulerH);
    int b0 = (int)(prScrollX / ppt / TPB), b1 = (int)((prScrollX + gw) / ppt / TPB) + 1;
    if (b1 > pt->bars) b1 = pt->bars;
    for (int b = b0; b < b1; b++) {
        int lx = gx + (int)((double)b * TPB * ppt) - prScrollX;
        char bb[8]; snprintf(bb, sizeof(bb), "%d", b + 1);
        line(lx, gy - rulerH, lx, gy, C_DIM);
        text(lx + 4, gy - rulerH + 2, bb, C_TEXT, fSmall);
    }
    if (!songmode) { int px = gx + (int)(uiTick * ppt) - prScrollX; tri(px - 5, gy - 8, px + 5, gy - 8, px, gy, C_WARN); }
    unclip();
    if (hit(gx, gy - rulerH, gw, rulerH)) {
        snprintf(status, sizeof(status), "Click / drag the ruler to move the playhead");
        if (in.lp && !consumed) { consumed = 1; active = 95; }
    }
    if (active == 95 && in.l) {
        double t = floor((in.mx - gx + prScrollX) / ppt / snapT + 0.5) * snapT;
        if (t < 0) t = 0;
        if (t > plen - 1) t = plen - 1;
        songmode = 0; cmdSeek = t; uiTick = t;
    }

    // keyboard
    clip(X + 2, gy, keyW, gh);
    for (int r = 0; r < rows; r++) {
        int k = prTop - r;
        int y = gy + r * keyH;
        int hv = hit(X + 2, y, keyW, keyH);
        COLORREF kc = is_black(k) ? RGB(30, 32, 36) : RGB(225, 228, 234);
        if (k == prKeyPrev) kc = CC(ch->color);
        else if (hv) kc = is_black(k) ? RGB(60, 64, 72) : RGB(200, 205, 215);
        fill(X + 4, y, keyW - 4, keyH - 1, kc);
        {
            char nb[8]; snprintf(nb, sizeof(nb), "%s%d", NOTE_NAMES[k % 12], k / 12);
            COLORREF tc = is_black(k) ? RGB(170, 176, 188) : (k % 12 == 0 ? RGB(20, 22, 28) : RGB(90, 96, 108));
            text(X + keyW - 6 - textw(nb, fSmall), y, nb, tc, k % 12 == 0 ? fBold : fSmall);
        }
        if (hv && in.lp && !consumed) { consumed = 1; prKeyPrev = k; preview_hold(selch, k, 100); active = 60; }
    }
    unclip();
    if (active == 60 && !in.l && prKeyPrev >= 0) { preview_off(selch, prKeyPrev); prKeyPrev = -1; }

    // grid interaction
    double mt = (in.mx - gx + prScrollX) / ppt;
    int mk = prTop - (in.my - gy) / keyH;
    if (mk < 0) mk = 0;
    if (mk > 127) mk = 127;
    if (hit(gx, gy, gw, gh) && !consumed) {
        int found = -1, edge = 0;
        for (int i = NC - 1; i >= 0; i--) {
            Note *n = &NS[i];
            int nx = gx + (int)(n->start * ppt) - prScrollX, nw = (int)(n->len * ppt); if (nw < 4) nw = 4;
            int ny = gy + (prTop - n->key) * keyH;
            if (in.mx >= nx && in.mx < nx + nw && in.my >= ny && in.my < ny + keyH) { found = i; edge = in.mx > nx + nw - 7; break; }
        }
        if (found >= 0) SetCursor(LoadCursor(NULL, edge ? IDC_SIZEWE : IDC_SIZEALL));
        snprintf(status, sizeof(status), "%s%d   Left: draw / move   Edge or double-click: stretch   Right: delete   Shift+drag: select   Shift+click: paste spot   Ctrl+C/V: copy/paste   Middle: pan",
                 NOTE_NAMES[mk % 12], mk / 12);
        if (in.lp && shift()) {
            consumed = 1;
            if (found >= 0) { begin_edit(); NS[found].pad0 ^= 1; active = 65; }
            else { active = 66; boxX0 = in.mx + prScrollX; boxY0 = in.my - gy + (127 - prTop) * keyH; boxSX = in.mx; boxSY = in.my; }
        } else if (in.lp && found >= 0 && NS[found].pad0 && sel_count() > 1) {
            consumed = 1;
            begin_edit();
            grp_capture(selch, found);
            gGrabT = mt; gGrabK = mk; gMode = (edge || in.dbl) ? 2 : 1;
            if (gMode == 1) { gPrevCh = selch; gPrevKey = NS[found].key; preview_hold(selch, NS[found].key, NS[found].vel); }
            active = 67;
        } else if (in.lp) {
            consumed = 1;
            begin_edit();
            if (found < 0 || !NS[found].pad0) sel_clear();
            if (found >= 0) {
                prNote = found;
                Note *n = &NS[found];
                if (edge || in.dbl) { prMode = 2; prPrevKey = -1; }
                else { prMode = 1; prGrab = mt - n->start; prPrevKey = n->key; preview_hold(selch, n->key, n->vel); }
            } else if (mt < plen) {
                int st = (int)(floor(mt / snapT) * snapT);
                int idx = note_add(K, selch, st, lastLen, mk, 100);
                NC = PC(K, selch); NS = PN(K, selch);
                if (idx >= 0) { prNote = idx; prMode = 1; prGrab = mt - st; prPrevKey = mk; preview_hold(selch, mk, 100); }
            }
            active = 61;
        }
        if (in.rp) { consumed = 1; begin_edit(); active = 62; }
        if (active == 62 && in.r && found >= 0) { note_remove(&P, K, selch, found); NC = PC(K, selch); }
    }
    if (active == 67) {
        if (in.l) { if (gMode == 1) grp_move(mt, mk, plen); else grp_scale(mt); }
        else grp_end();
    }
    if (active == 66) {
        int bx = boxX0 - prScrollX, by = boxY0 + gy - (127 - prTop) * keyH;
        clip(gx, gy, gw, gh);
        draw_box(bx, by, in.mx, in.my);
        unclip();
        if (!in.l && abs(in.mx - boxSX) < 5 && abs(in.my - boxSY) < 5) {
            double t = boxX0 / ppt;
            pcTick = (uint32_t)(floor(t / snapT) * snapT); pcCh = selch; pcPat = curpat; pcSet = 1;
            setToast("Paste spot set - Ctrl+V pastes here (Esc clears)");
        } else if (!in.l) {
            begin_edit();
            for (int i = 0; i < NC; i++) {
                Note *n = &NS[i];
                int nx = gx + (int)(n->start * ppt) - prScrollX, nw = (int)(n->len * ppt); if (nw < 4) nw = 4;
                int ny = gy + (prTop - n->key) * keyH;
                if (box_hit(bx, by, in.mx, in.my, nx, ny, nw, keyH)) n->pad0 = 1;
            }
        }
    }
    if (active == 61 && in.l && prNote >= 0 && prNote < NC) {
        Note *n = &NS[prNote];
        if (prMode == 1) {
            double ns = floor((mt - prGrab) / snapT + 0.5) * snapT;
            if (ns < 0) ns = 0;
            if (ns > plen - 1) ns = plen - 1;
            n->start = (uint32_t)ns;
            if (mk != n->key) { preview_off(selch, prPrevKey); n->key = mk; prPrevKey = mk; preview_hold(selch, mk, n->vel); }
        } else if (prMode == 2) {
            double ne = floor(mt / snapT + 0.5) * snapT;
            int nl = (int)(ne - n->start);
            if (nl < snapT) nl = snapT;
            n->len = nl;
            lastLen = nl;
        }
    }
    if (active == 61 && !in.l) {
        if (prMode == 1 && prNote >= 0 && prNote < NC) lastLen = NS[prNote].len;
        if (prPrevKey >= 0) preview_off(selch, prPrevKey);
        prMode = 0; prNote = -1; prPrevKey = -1;
    }

    // velocity lane
    int vy = gy + gh + 6, vh = velH;
    fill(gx, vy, gw, vh, RGB(22, 25, 31));
    text(X + 10, vy + 4, "Velocity", C_DIM, fSmall);
    if (button(X + 6, vy + 40, 58, 24, "Save sel", 0)) lib_save_notes();
    hint(X + 6, vy + 40, 58, 24, "Save the selected notes to the Library (Ctrl+L) - reuse them in any project");
    clip(gx, vy, gw, vh);
    for (int i = 0; i < NC; i++) {
        Note *n = &NS[i];
        int nx = gx + (int)(n->start * ppt) - prScrollX;
        if (nx < gx - 4 || nx > gx + gw) continue;
        int bh = (int)(n->vel / 127.0f * (vh - 8));
        fill(nx, vy + vh - bh, 3, bh, CC(ch->color));
        circle(nx + 1, vy + vh - bh, 3, CC(ch->color), C_WHITE);
    }
    unclip();
    if (hit(gx, vy, gw, vh)) {
        snprintf(status, sizeof(status), "Drag to set note velocity");
        if (in.lp && !consumed) { consumed = 1; begin_edit(); active = 63; }
    }
    if (active == 63 && in.l) {
        int v = (int)((vy + vh - in.my) / (float)(vh - 8) * 127);
        if (v < 1) v = 1;
        if (v > 127) v = 127;
        float tol = ppt * snapT * 0.5f; if (tol < 4) tol = 4;
        for (int i = 0; i < NC; i++) {
            Note *n = &NS[i];
            int nx = gx + (int)(n->start * ppt) - prScrollX;
            if (fabsf((float)(in.mx - nx)) <= tol) n->vel = v;
        }
    }
}


// pixie: stacked multi-sound piano roll, per-lane key range (stored in Channel.spare: 0=in pixie, 1=lo, 2=hi)
static int pxScrollY = 0;
static int pxCh = -1, pxNote = -1, pxMode = 0, pxPrevKey = -1;
static double pxGrab;
static int laneY[MAXCH], laneKH[MAXCH], laneLo[MAXCH], laneHi[MAXCH];

static void lane_range(Channel *c, int *lo, int *hi) {
    if (c->spare[2] <= 0) { *lo = c->type == IT_SYNTH ? 48 : 56; *hi = c->type == IT_SYNTH ? 72 : 64; }
    else { *lo = (int)c->spare[1]; *hi = (int)c->spare[2]; }
}
static void set_range(Channel *c, int lo, int hi) {
    if (lo < 0) lo = 0;
    if (hi > 127) hi = 127;
    if (lo > 127) lo = 127;
    if (hi < 0) hi = 0;
    if (hi < lo) hi = lo;
    c->spare[1] = (float)lo; c->spare[2] = (float)hi;
}
static void lane_fit(int c) {
    int lo, hi; lane_range(&P.ch[c], &lo, &hi);
    Note *ns = PN(curpat, c);
    for (int i = 0; i < PC(curpat, c); i++) { if (ns[i].key < lo) lo = ns[i].key; if (ns[i].key > hi) hi = ns[i].key; }
    set_range(&P.ch[c], lo, hi);
}
static void key_name(int k, char *out) { sprintf(out, "%s%d", NOTE_NAMES[k % 12], k / 12); }

static void view_pixie(int X, int Y, int Wd, int Hd) {
    rrect(X, Y, Wd, Hd, 10, C_PANEL, C_LINE);
    text(X + 14, Y + 10, "PIXIE", C_HOT, fSmall);
    int K = curpat;
    Pattern *pt = &P.pat[K];
    int x = X + 70;
    text(x, Y + 9, "Snap", C_DIM, fNorm);
    static const int snaps[] = {1, 2, 4, 16};
    static const char *snapN[] = {"1/4", "1/2", "Step", "Beat"};
    for (int i = 0; i < 4; i++) if (button(x + 40 + i * 48, Y + 5, 44, 24, snapN[i], snapT == snaps[i])) snapT = snaps[i];
    bars_picker(x + 250, Y + 5, K);
    int plen = pt->bars * TPB;
    if (button(X + Wd - 330, Y + 5, 132, 24, "Save sel to Library", 0)) lib_save_notes();
    if (button(X + Wd - 190, Y + 5, 84, 24, "Add all", 0)) { begin_edit(); for (int c = 0; c < P.nch; c++) P.ch[c].spare[0] = 1; }
    if (button(X + Wd - 100, Y + 5, 86, 24, "Remove all", 0)) { begin_edit(); for (int c = 0; c < P.nch; c++) P.ch[c].spare[0] = 0; }

    int cy = Y + 36;
    text(X + 14, cy + 4, "Sounds", C_DIM, fNorm);
    int ax = X + 70;
    for (int c = 0; c < P.nch; c++) {
        Channel *ch = &P.ch[c];
        int w = textw(ch->name, fNorm) + 26;
        if (ax + w > X + Wd - 12) break;
        int on = ch->spare[0] > 0.5f;
        int hv = hit(ax, cy, w, 24);
        rrect(ax, cy, w, 24, 8, on ? mixc(CC(ch->color), C_BG, 0.55f) : (hv ? C_PANEL3 : C_PANEL2), on ? CC(ch->color) : C_LINE);
        circle(ax + 10, cy + 12, 4, on ? CC(ch->color) : C_PANEL3, on ? CC(ch->color) : C_DIM);
        textl(ax + 19, cy, w - 20, 24, ch->name, on ? C_WHITE : C_DIM, fNorm);
        if (hv && in.lp && !consumed) { consumed = 1; begin_edit(); ch->spare[0] = on ? 0.0f : 1.0f; }
        hint(ax, cy, w, 24, "Toggle this sound's lane in Pixie");
        ax += w + 6;
    }

    int headW = 196, kbW = 38, rulerH = 20;
    int gx = X + headW + kbW + 6, gy = Y + 68 + rulerH, gw = X + Wd - 6 - gx, gh = Y + Hd - 6 - gy;
    float ppt = prZoom / TPS;

    int total = 0, nl = 0;
    for (int c = 0; c < P.nch; c++) {
        if (P.ch[c].spare[0] < 0.5f) continue;
        int lo, hi; lane_range(&P.ch[c], &lo, &hi);
        int rows = hi - lo + 1, kh = 13;
        if (kh < 13) kh = 13;
        if (rows * kh < 64) kh = (64 + rows - 1) / rows;
        total += rows * kh + 8; nl++;
    }
    if (!nl) { textc(X, gy, Wd, 60, "Click sounds above to give them a lane", C_DIM, fBold); return; }

    if (hit(X, gy - rulerH, Wd, gh + rulerH) && in.wheel != 0) {
        if (ctrl()) {
            float old = prZoom;
            prZoom *= in.wheel > 0 ? 1.15f : 1 / 1.15f;
            if (prZoom < 4) prZoom = 4;
            if (prZoom > 90) prZoom = 90;
            double t = (in.mx - gx + prScrollX) / (old / TPS);
            prScrollX = (int)(t * prZoom / TPS - (in.mx - gx));
        } else if (shift()) prScrollX -= (int)(in.wheel * gw / 5);
        else pxScrollY -= (int)(in.wheel * 50);
    }
    static int panX, panY;
    if (hit(X, gy - rulerH, Wd, gh + rulerH) && in.mp && !consumed) { consumed = 1; active = 80; panX = in.mx; panY = in.my; }
    if (active == 80 && in.m) {
        prScrollX -= in.mx - panX; pxScrollY -= in.my - panY;
        panX = in.mx; panY = in.my;
        SetCursor(LoadCursor(NULL, IDC_SIZEALL));
    }
    ppt = prZoom / TPS;
    if (hit(X, gy - rulerH, Wd, gh + rulerH)) prScrollX += (int)(in.hwheel * gw / 6);
    if (playing && !songmode && active == 0) {
        int phx = (int)(uiTick * ppt) - prScrollX;
        if (phx > gw - 30 || phx < 0) prScrollX = (int)(uiTick * ppt) - 40;
    }
    int maxSX = (int)(plen * ppt) - gw + 40; if (maxSX < 0) maxSX = 0;
    if (prScrollX > maxSX) prScrollX = maxSX;
    if (prScrollX < 0) prScrollX = 0;
    int maxSY = total - gh; if (maxSY < 0) maxSY = 0;
    if (pxScrollY > maxSY) pxScrollY = maxSY;
    if (pxScrollY < 0) pxScrollY = 0;

    int t0 = (int)(prScrollX / ppt) / TPS * TPS, t1 = (int)((prScrollX + gw) / ppt) + TPS;
    if (t1 > plen) t1 = plen;
    int endx = gx + (int)(plen * ppt) - prScrollX;

    for (int c = 0; c < MAXCH; c++) laneY[c] = -100000;
    clip(X + 1, gy, Wd - 2, gh);
    int acc = 0;
    for (int c = 0; c < P.nch; c++) {
        Channel *ch = &P.ch[c];
        if (ch->spare[0] < 0.5f) continue;
        int lo, hi; lane_range(ch, &lo, &hi);
        int rows = hi - lo + 1, kh = 13;
        if (kh < 13) kh = 13;
        if (rows * kh < 64) kh = (64 + rows - 1) / rows;
        int lh = rows * kh;
        int ly = gy + acc - pxScrollY;
        acc += lh + 8;
        laneY[c] = ly; laneKH[c] = kh; laneLo[c] = lo; laneHi[c] = hi;
        if (ly > gy + gh || ly + lh < gy) continue;
        COLORREF cc = CC(ch->color);

        rrect(X + 8, ly, headW - 4, lh, 8, C_PANEL2, c == selch ? cc : C_LINE);
        fill(X + 12, ly + 6, 4, lh - 12, cc);
        textl(X + 22, ly + 2, headW - 84, 20, ch->name, c == selch ? C_WHITE : C_TEXT, fBold);
#define VIS(yy) ((yy) >= gy && (yy) + 18 <= gy + gh)
        if (VIS(ly + 2) && hit(X + 22, ly + 2, headW - 50, 20) && in.lp && !consumed) { consumed = 1; selch = c; if (in.dbl) view = 1; else preview(c, (lo + hi) / 2, 100); }
        if (VIS(ly + 2) && hit(X + 8, ly, headW - 4, lh) && in.rp && !consumed) { consumed = 1; selch = c; sound_menu(c); }
        if (VIS(ly + 3) && button(X + headW - 26, ly + 3, 20, 18, "x", 0)) { begin_edit(); ch->spare[0] = 0; }
        if (VIS(ly + 3) && button(X + headW - 58, ly + 3, 30, 18, "Fit", 0)) { begin_edit(); lane_fit(c); }
        hint(X + headW - 58, ly + 3, 30, 18, "Fit the key range to this sound's notes");
        hint(X + 22, ly + 2, headW - 84, 20, "Click: select + audition   Double-click: Piano Roll   Right-click: change sound (keeps notes)");
        hint(X + headW - 26, ly + 3, 20, 18, "Remove lane");
        char kb[8];
        int ry = ly + 24;
        if (VIS(ry)) {
        text(X + 22, ry + 3, "Hi", C_DIM, fSmall);
        if (button(X + 42, ry, 20, 18, "-", 0)) { begin_edit(); set_range(ch, lo, hi - 1); }
        key_name(hi, kb); textc(X + 64, ry, 42, 18, kb, C_ACC, fBold);
        if (button(X + 108, ry, 20, 18, "+", 0)) { begin_edit(); set_range(ch, lo, hi + 1); }
        if (button(X + 132, ry, 36, 18, "+12", 0)) { begin_edit(); set_range(ch, lo, hi + 12); }
        hint(X + 22, ry, 150, 18, "Highest key shown in this lane (+12 = up an octave)");
        }
        ry += 20;
        if (ry + 18 <= ly + lh && VIS(ry)) {
            text(X + 22, ry + 3, "Lo", C_DIM, fSmall);
            if (button(X + 42, ry, 20, 18, "-", 0)) { begin_edit(); set_range(ch, lo - 1, hi); }
            key_name(lo, kb); textc(X + 64, ry, 42, 18, kb, C_ACC, fBold);
            if (button(X + 108, ry, 20, 18, "+", 0)) { begin_edit(); set_range(ch, lo + 1, hi); }
            if (button(X + 132, ry, 36, 18, "-12", 0)) { begin_edit(); set_range(ch, lo - 12, hi); }
            hint(X + 22, ry, 150, 18, "Lowest key shown in this lane (-12 = down an octave)");
        }

        int kx = X + headW + 6;
        for (int r = 0; r < rows; r++) {
            int k = hi - r, y = ly + r * kh;
            int hv = hit(kx, y, kbW, kh);
            COLORREF kc = is_black(k) ? RGB(30, 32, 36) : RGB(225, 228, 234);
            if (hv) kc = cc;
            fill(kx, y, kbW, kh - 1, kc);
            if (kh >= 11) {
                char nb[8]; snprintf(nb, sizeof(nb), "%s%d", NOTE_NAMES[k % 12], k / 12);
                COLORREF tc = hv ? C_WHITE : is_black(k) ? RGB(170, 176, 188) : RGB(60, 66, 78);
                text(kx + kbW - 3 - textw(nb, fSmall), y + (kh - 15) / 2, nb, tc, fSmall);
            }
            if (hv && in.lp && !consumed && y >= gy) { consumed = 1; preview(c, k, 100); }
        }

        clip(gx, (ly > gy ? ly : gy), gw, lh);
        for (int r = 0; r < rows; r++) {
            int k = hi - r, y = ly + r * kh;
            fill(gx, y, gw, kh, is_black(k) ? RGB(28, 32, 39) : RGB(36, 41, 50));
            if (k % 12 == 0) line(gx, y + kh - 1, gx + gw, y + kh - 1, C_LINE);
        }
        for (int t = t0; t <= t1; t += TPS) {
            if (t % 16 != 0 && prZoom < 12) continue;
            int lx = gx + (int)(t * ppt) - prScrollX;
            line(lx, ly, lx, ly + lh, t % TPB == 0 ? RGB(90, 100, 120) : t % 16 == 0 ? RGB(60, 68, 82) : RGB(44, 50, 60));
        }
        if (endx < gx + gw) fill(endx, ly, gx + gw - endx, lh, RGB(16, 18, 22));
        Note *ns = PN(K, c);
        int above = 0, below = 0;
        for (int i = 0; i < PC(K, c); i++) {
            Note *n = &ns[i];
            if (n->key > hi) { above++; continue; }
            if (n->key < lo) { below++; continue; }
            int nx = gx + (int)(n->start * ppt) - prScrollX, nw = (int)(n->len * ppt); if (nw < 4) nw = 4;
            if (nx > gx + gw || nx + nw < gx) continue;
            int ny = ly + (hi - n->key) * kh;
            COLORREF col = mixc(cc, C_BG, 0.35f - n->vel / 127.0f * 0.35f);
            if (n->pad0) col = mixc(col, C_WHITE, 0.45f);
            rrect(nx, ny, nw, kh, 3, col, (n->pad0 || (pxCh == c && pxNote == i && pxMode)) ? C_WHITE : mixc(col, C_BG, 0.5f));
        }
        if (pcSet && pcPat == curpat && pcCh == c) {
            int mx2 = gx + (int)(pcTick * ppt) - prScrollX;
            fill(mx2 - 1, ly, 3, lh, C_HOT);
            tri(mx2 - 6, ly, mx2 + 6, ly, mx2, ly + 8, C_HOT);
        }
        if (!songmode) { int phx = gx + (int)(uiTick * ppt) - prScrollX; line(phx, ly, phx, ly + lh, C_WARN); }
        clip(X + 1, gy, Wd - 2, gh);
        char mk[24];
        if (above || below) {
            if (above) { snprintf(mk, sizeof(mk), "%d above", above); text(gx + gw - textw(mk, fSmall) - 6, ly + 1, mk, C_WARN, fSmall); }
            if (below) { snprintf(mk, sizeof(mk), "%d below", below); text(gx + gw - textw(mk, fSmall) - 6, ly + lh - 14, mk, C_WARN, fSmall); }
            int tx = gx + gw - 70;
            if (hit(tx, ly, 70, lh) && ly >= gy) {
                snprintf(status, sizeof(status), "Some notes are outside this lane's key range - click the tag to fit");
                int ty = above ? ly : ly + lh - 15;
                if (in.lp && !consumed && hit(tx, ty, 70, 15)) { consumed = 1; begin_edit(); lane_fit(c); }
            }
        }
    }
    unclip();
    hscroll(99, gx + 4, gy + gh - 13, gw - 8, 10, &prScrollX, (int)(plen * ppt) + 40);

    fill(gx, gy - rulerH, gw, rulerH, C_PANEL2);
    clip(gx, gy - rulerH, gw, rulerH);
    int b0 = (int)(prScrollX / ppt / TPB), b1 = (int)((prScrollX + gw) / ppt / TPB) + 1;
    if (b1 > pt->bars) b1 = pt->bars;
    for (int b = b0; b < b1; b++) {
        int lx = gx + (int)((double)b * TPB * ppt) - prScrollX;
        char bb[8]; snprintf(bb, sizeof(bb), "%d", b + 1);
        line(lx, gy - rulerH, lx, gy, C_DIM);
        text(lx + 4, gy - rulerH + 2, bb, C_TEXT, fSmall);
    }
    if (!songmode) { int phx = gx + (int)(uiTick * ppt) - prScrollX; tri(phx - 5, gy - 8, phx + 5, gy - 8, phx, gy, C_WARN); }
    unclip();
    if (hit(gx, gy - rulerH, gw, rulerH)) {
        snprintf(status, sizeof(status), "Click / drag the ruler to move the playhead");
        if (in.lp && !consumed) { consumed = 1; active = 96; }
    }
    if (active == 96 && in.l) {
        double t = floor((in.mx - gx + prScrollX) / ppt / snapT + 0.5) * snapT;
        if (t < 0) t = 0;
        if (t > plen - 1) t = plen - 1;
        songmode = 0; cmdSeek = t; uiTick = t;
    }

    double mt = (in.mx - gx + prScrollX) / ppt;
    if (!consumed && hit(gx, gy, gw, gh) && active == 0) {
        for (int c = 0; c < P.nch; c++) {
            if (laneY[c] < -50000) continue;
            int lo = laneLo[c], hi = laneHi[c], kh = laneKH[c], ly = laneY[c];
            int lh = (hi - lo + 1) * kh;
            if (in.my < ly || in.my >= ly + lh) continue;
            int mk = hi - (in.my - ly) / kh;
            Note *ns = PN(K, c);
            int found = -1, edge = 0;
            for (int i = PC(K, c) - 1; i >= 0; i--) {
                Note *n = &ns[i];
                if (n->key != mk) continue;
                int nx = gx + (int)(n->start * ppt) - prScrollX, nw = (int)(n->len * ppt); if (nw < 4) nw = 4;
                if (in.mx >= nx && in.mx < nx + nw) { found = i; edge = in.mx > nx + nw - 7; break; }
            }
            if (found >= 0) SetCursor(LoadCursor(NULL, edge ? IDC_SIZEWE : IDC_SIZEALL));
            snprintf(status, sizeof(status), "%s  %s%d   Left: draw / move   Edge or double-click: stretch   Right: delete   Shift+drag: select   Shift+click: paste spot   Ctrl+C/V: copy/paste   Middle: pan",
                     P.ch[c].name, NOTE_NAMES[mk % 12], mk / 12);
            if (in.lp && shift()) {
                consumed = 1;
                if (found >= 0) { begin_edit(); ns[found].pad0 ^= 1; active = 85; }
                else { active = 83; boxX0 = in.mx + prScrollX; boxY0 = in.my + pxScrollY; boxCh = c; boxSX = in.mx; boxSY = in.my; }
            } else if (in.lp && found >= 0 && ns[found].pad0 && sel_count() > 1) {
                consumed = 1; begin_edit(); selch = c;
                grp_capture(c, found);
                gGrabT = mt; gGrabK = mk; gMode = (edge || in.dbl) ? 2 : 1;
                if (gMode == 1) { gPrevCh = c; gPrevKey = ns[found].key; preview_hold(c, ns[found].key, ns[found].vel); }
                pxCh = c; active = 84;
            } else if (in.lp) {
                consumed = 1; begin_edit(); selch = c; pxCh = c;
                if (found < 0 || !ns[found].pad0) sel_clear();
                if (found >= 0) {
                    pxNote = found;
                    if (edge || in.dbl) { pxMode = 2; pxPrevKey = -1; }
                    else { pxMode = 1; pxGrab = mt - ns[found].start; pxPrevKey = ns[found].key; preview_hold(c, ns[found].key, ns[found].vel); }
                } else if (mt >= 0 && mt < plen) {
                    int st = (int)(floor(mt / snapT) * snapT);
                    int idx = note_add(K, c, st, lastLen, mk, 100);
                    if (idx >= 0) { pxNote = idx; pxMode = 1; pxGrab = mt - st; pxPrevKey = mk; preview_hold(c, mk, 100); }
                }
                active = 81;
            }
            if (in.rp) { consumed = 1; begin_edit(); active = 82; pxCh = c; }
            break;
        }
    }
    if (active == 82 && in.r && pxCh >= 0 && laneY[pxCh] > -50000) {
        int c = pxCh, kh = laneKH[c], ly = laneY[c], hi = laneHi[c];
        int mk = hi - (in.my - ly) / kh;
        for (int i = PC(K, c) - 1; i >= 0; i--) {
            Note *n = &PN(K, c)[i];
            int nx = gx + (int)(n->start * ppt) - prScrollX, nw = (int)(n->len * ppt); if (nw < 4) nw = 4;
            if (n->key == mk && in.mx >= nx && in.mx < nx + nw) { note_remove(&P, K, c, i); break; }
        }
    }
    if (active == 84) {
        if (in.l && pxCh >= 0 && laneY[pxCh] > -50000) {
            int mk = laneHi[pxCh] - (int)floor((in.my - laneY[pxCh]) / (double)laneKH[pxCh]);
            if (gMode == 1) grp_move(mt, mk, plen); else grp_scale(mt);
        } else if (!in.l) grp_end();
    }
    if (active == 83) {
        int bx = boxX0 - prScrollX, by = boxY0 - pxScrollY;
        clip(gx, gy, gw, gh);
        draw_box(bx, by, in.mx, in.my);
        unclip();
        if (!in.l && abs(in.mx - boxSX) < 5 && abs(in.my - boxSY) < 5 && boxCh >= 0) {
            double t = boxX0 / ppt;
            pcTick = (uint32_t)(floor(t / snapT) * snapT); pcCh = boxCh; pcPat = curpat; pcSet = 1;
            setToast("Paste spot set - Ctrl+V pastes here (Esc clears)");
        } else if (!in.l) {
            begin_edit();
            for (int c = 0; c < P.nch; c++) {
                if (laneY[c] < -50000) continue;
                Note *ns = PN(K, c);
                for (int i = 0; i < PC(K, c); i++) {
                    Note *n = &ns[i];
                    if (n->key < laneLo[c] || n->key > laneHi[c]) continue;
                    int nx = gx + (int)(n->start * ppt) - prScrollX, nw = (int)(n->len * ppt); if (nw < 4) nw = 4;
                    int ny = laneY[c] + (laneHi[c] - n->key) * laneKH[c];
                    if (box_hit(bx, by, in.mx, in.my, nx, ny, nw, laneKH[c])) n->pad0 = 1;
                }
            }
        }
    }
    if (active == 81 && in.l && pxCh >= 0 && pxCh < P.nch && pxNote >= 0 && pxNote < PC(K, pxCh) && laneY[pxCh] > -50000) {
        int c = pxCh;
        Note *n = &PN(K, c)[pxNote];
        int lo = laneLo[c], hi = laneHi[c];
        int mk = hi - (int)floor((in.my - laneY[c]) / (double)laneKH[c]);
        if (mk < lo) mk = lo;
        if (mk > hi) mk = hi;
        if (pxMode == 1) {
            double ns = floor((mt - pxGrab) / snapT + 0.5) * snapT;
            if (ns < 0) ns = 0;
            if (ns > plen - 1) ns = plen - 1;
            n->start = (uint32_t)ns;
            if (mk != n->key) { preview_off(c, pxPrevKey); n->key = mk; pxPrevKey = mk; preview_hold(c, mk, n->vel); }
        } else if (pxMode == 2) {
            double ne = floor(mt / snapT + 0.5) * snapT;
            int nl = (int)(ne - n->start);
            if (nl < snapT) nl = snapT;
            n->len = nl;
            lastLen = nl;
        }
    }
    if (active == 81 && !in.l) {
        if (pxMode == 1 && pxCh >= 0 && pxNote >= 0 && pxNote < PC(K, pxCh)) lastLen = PN(K, pxCh)[pxNote].len;
        if (pxPrevKey >= 0 && pxCh >= 0) preview_off(pxCh, pxPrevKey);
        pxMode = 0; pxNote = -1; pxPrevKey = -1;
    }
}


// ---------- MIDI import ----------
static int gm_preset(int prog) {
    if (prog < 0 || prog < 16) return 11;
    if (prog < 24) return 9;
    if (prog < 32) return 10;
    if (prog < 40) return 7;
    if (prog < 56) return 9;
    if (prog < 88) return 8;
    if (prog < 96) return 9;
    return 11;
}
static int drum_preset(int key) {
    switch (key) {
    case 35: case 36: return 0;
    case 38: case 40: return 1;
    case 37: case 39: return 2;
    case 42: case 44: return 3;
    case 41: case 43: case 45: case 47: case 48: case 50: return 5;
    default: return key >= 46 ? 4 : 3;
    }
}
static MidiResult midiPend;
static int midiOpen = 0;
static char midiName[24];
static const char *midiWhat = "MIDI";

static void midi_place(int intoCurrent) {
    MidiResult r = midiPend;
    midiOpen = 0;
    memset(&midiPend, 0, sizeof(midiPend));
    push_undo();
    int k;
    uint32_t off = 0;
    if (intoCurrent) {
        k = curpat;
        if (pcSet && pcPat == curpat) off = pcTick;
    } else {
        k = pattern_new(&P);
        if (k < 0) { midi_free(&r); setToast("Pattern limit reached"); return; }
        snprintf(P.pat[k].name, 24, "%s", midiName[0] ? midiName : "MIDI");
    }
    if (r.bpm >= 40 && r.bpm <= 300 && !intoCurrent) P.bpm = (float)r.bpm;
    double sc = 16.0 / r.ppq;
    uint32_t endT = off + (uint32_t)(r.endTick * sc + 0.5);
    int bars = (int)((endT + TPB - 1) / TPB);
    if (bars < 1) bars = 1;
    if (bars > MAXBARS) bars = MAXBARS;
    if (!intoCurrent || bars > P.pat[k].bars) P.pat[k].bars = bars;
    bars = P.pat[k].bars;
    int gch[MIDI_MAXGROUPS], drumCh[8];
    for (int i = 0; i < 8; i++) drumCh[i] = -1;
    int chSkip = 0, noteSkip = 0, made = 0;
    for (int g = 0; g < r.ngroups; g++) {
        gch[g] = -1;
        if (!r.groups[g].count || r.groups[g].chan == 9) continue;
        int c = channel_add(&P, gm_preset(r.groups[g].program));
        if (c < 0) { chSkip++; continue; }
        snprintf(P.ch[c].name, 24, "%s", r.groups[g].name);
        P.ch[c].spare[0] = 1;
        gch[g] = c; made++;
    }
    for (int i = 0; i < r.nnotes; i++) {
        MidiNote *n = &r.notes[i];
        int c, key = n->key;
        if (r.groups[n->group].chan == 9) {
            int pr = drum_preset(n->key);
            if (drumCh[pr] == -1) {
                drumCh[pr] = channel_add(&P, pr);
                if (drumCh[pr] < 0) { drumCh[pr] = -2; chSkip++; }
                else { P.ch[drumCh[pr]].spare[0] = 1; made++; }
            }
            c = drumCh[pr];
            key = 60;
        } else c = gch[n->group];
        if (c < 0) { noteSkip++; continue; }
        uint32_t st = off + (uint32_t)(n->start * sc + 0.5), ln = (uint32_t)(n->len * sc + 0.5);
        if (ln < 1) ln = 1;
        if (st >= (uint32_t)bars * TPB) { noteSkip++; continue; }
        if (note_insert(&P, k, c, st, ln, key, n->vel) < 0) noteSkip++;
    }
    midi_free(&r);
    curpat = k;
    for (int c = 0; c < P.nch; c++) if (PC(k, c) && P.ch[c].type != IT_SAMPLE) lane_fit(c);
    if (!intoCurrent && P.nclips < MAXCLIPS) {
        int tr = 0;
        for (int t = 0; t < PLTRACKS; t++) {
            int used = 0;
            for (int i = 0; i < P.nclips; i++) if (P.clips[i].track == t) used = 1;
            for (int i = 0; i < P.naclips; i++) if (P.aclips[i].track == t) used = 1;
            if (!used) { tr = t; break; }
        }
        P.clips[P.nclips++] = (Clip){(int16_t)tr, (int16_t)k, 0, 0};
    }
    songmode = 0; cmdSeek = 0; cmdPlay = 3; view = 4;
    char msg[180];
    if (chSkip || noteSkip) snprintf(msg, sizeof(msg), "%s added to \"%s\": %d sounds (%d sounds / %d notes didn't fit)", midiWhat, P.pat[k].name, made, chSkip, noteSkip);
    else snprintf(msg, sizeof(msg), "%s added to pattern \"%s\": %d new sounds, %d bars", midiWhat, P.pat[k].name, made, bars);
    setToast(msg);
}

static void import_midi(const wchar_t *path) {
    const wchar_t *ext = wcsrchr(path, L'.');
    int isXml = ext && (!_wcsicmp(ext, L".musicxml") || !_wcsicmp(ext, L".xml") || !_wcsicmp(ext, L".mxl"));
    midiWhat = isXml ? "Sheet music" : "MIDI";
    FILE *f = _wfopen(path, L"rb");
    if (!f) { setToast("Couldn't open that file"); return; }
    fseek(f, 0, SEEK_END); long len = ftell(f); fseek(f, 0, SEEK_SET);
    if (len <= 14 || len > 64L * 1024 * 1024) { fclose(f); setToast("That file looks broken"); return; }
    unsigned char *b = malloc(len);
    size_t got = fread(b, 1, len, f);
    fclose(f);
    MidiResult r;
    SetCursor(LoadCursor(NULL, IDC_WAIT));
    int ok = got == (size_t)len && (isXml ? musicxml_parse(b, len, &r) : midi_parse(b, len, &r));
    free(b);
    if (!ok) { midi_free(&r); setToast(isXml ? "No notes found - is it an uncorrupted MusicXML file?" : "No notes found in that MIDI file"); return; }
    if (midiOpen) midi_free(&midiPend);
    midiPend = r;
    const wchar_t *base = wcsrchr(path, L'\\');
    base = base ? base + 1 : path;
    WideCharToMultiByte(CP_UTF8, 0, base, -1, midiName, sizeof(midiName), NULL, NULL);
    midiName[23] = 0;
    char *dot = strrchr(midiName, '.'); if (dot) *dot = 0;
    midiPend.bpm = midiPend.bpm;
    midi_place(1);
}

static void midi_overlay(void) {
    if (!midiOpen) return;
    fill(0, 0, W, H, RGB(8, 9, 12));
    int bw = 560, bh = 210, bx = W / 2 - bw / 2, by = H / 2 - bh / 2;
    rrect(bx, by, bw, bh, 14, C_PANEL, C_ACC);
    text(bx + 20, by + 16, strcmp(midiWhat, "MIDI") ? "IMPORT SHEET MUSIC" : "IMPORT MIDI", C_DIM, fSmall);
    textl(bx + 20, by + 34, bw - 40, 26, midiName, C_TEXT, fBig);
    char inf[120];
    snprintf(inf, sizeof(inf), "%d notes, %d parts, %.0f BPM", midiPend.nnotes, midiPend.ngroups, midiPend.bpm);
    text(bx + 20, by + 64, inf, C_DIM, fNorm);
    int w = (bw - 60) / 2;
    char into[64]; snprintf(into, sizeof(into), "Into \"%.18s\"", P.pat[curpat].name);
    if (button(bx + 20, by + 96, w, 50, into, 1)) midi_place(1);
    hint(bx + 20, by + 96, w, 50, (pcSet && pcPat == curpat) ? "Add the notes to the pattern you're on, starting at your paste spot" : "Add the notes to the pattern you're on, alongside your other sounds (starts at bar 1)");
    if (button(bx + 40 + w, by + 96, w, 50, "As new pattern", 0)) midi_place(0);
    hint(bx + 40 + w, by + 96, w, 50, "Put it in its own pattern (switch patterns with < > at the top)");
    textc(bx, by + 156, bw, 20, (pcSet && pcPat == curpat) ? "Into this pattern starts at your pink paste spot" : "Tip: Shift+click a spot in Pixie / Piano Roll first to choose where it starts", C_DIM, fSmall);
    if (button(bx + bw - 80, by + 12, 64, 24, "Cancel", 0)) { midiOpen = 0; midi_free(&midiPend); memset(&midiPend, 0, sizeof(midiPend)); }
}

static void del_pattern(int k) {
    pattern_delete(&P, k);
    if (curpat > k) curpat--;
    if (curpat >= P.npat) curpat = P.npat - 1;
    if (pcPat == k) pcSet = 0; else if (pcPat > k) pcPat--;
    if (cbPat == k) cbPat = -1; else if (cbPat > k) cbPat--;
}
static void pattern_menu(int k) {
    HMENU mn = CreatePopupMenu();
    char t[64]; snprintf(t, sizeof(t), "Pattern \"%s\"", P.pat[k].name);
    AppendMenuA(mn, MF_STRING | MF_GRAYED, 0, t);
    AppendMenuA(mn, MF_SEPARATOR, 0, NULL);
    AppendMenuA(mn, MF_STRING, 1, "Delete this pattern");
    AppendMenuA(mn, MF_STRING, 2, "Duplicate");
    AppendMenuA(mn, MF_SEPARATOR, 0, NULL);
    AppendMenuA(mn, MF_STRING, 3, "Delete all patterns not in the Playlist");
    AppendMenuA(mn, MF_STRING, 4, "Delete all empty patterns");
    POINT pt; GetCursorPos(&pt);
    int cmd = TrackPopupMenu(mn, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd, NULL);
    DestroyMenu(mn);
    memset(&in, 0, sizeof(in));
    if (!cmd) return;
    push_undo();
    int removed = 0;
    if (cmd == 1) { del_pattern(k); removed = 1; }
    else if (cmd == 2) {
        int n = pattern_new(&P);
        if (n >= 0) {
            P.pat[n] = P.pat[k];
            snprintf(P.pat[n].name, 24, "%.18s copy", P.pat[k].name);
            for (int c = 0; c < MAXCH; c++) notes_copy(&P, n, c, k, c);
            curpat = n;
        }
    } else {
        for (int i = P.npat - 1; i >= 0 && P.npat > 1; i--) {
            int drop = 0;
            if (cmd == 3) { drop = 1; for (int j = 0; j < P.nclips; j++) if (P.clips[j].pat == i) drop = 0; }
            else { drop = 1; for (int c = 0; c < MAXCH; c++) if (PC(i, c)) drop = 0; }
            if (drop) { del_pattern(i); removed++; }
        }
    }
    if (cmd != 2) { char b[64]; snprintf(b, sizeof(b), "Deleted %d pattern%s (Ctrl+Z to undo)", removed, removed == 1 ? "" : "s"); setToast(b); }
}

// playlist
static float plZoom = 70;
static int plScrollX = 0, plScrollY = 0;
static int plClip = -1;
static double plGrab = 0;
static int patScroll = 0;

static void view_playlist(int X, int Y, int Wd, int Hd) {
    int listW = 190;
    rrect(X, Y, listW, Hd, 10, C_PANEL, C_LINE);
    text(X + 14, Y + 10, "PATTERNS", C_DIM, fSmall);
    if (button(X + listW - 60, Y + 5, 48, 24, "+ New", 0)) {
        begin_edit();
        int n = pattern_new(&P);
        if (n >= 0) curpat = n; else setToast("Pattern limit reached");
    }
    int ly = Y + 38;
    if (hit(X, ly, listW, Hd - 40) && in.wheel) patScroll -= (int)(in.wheel * 30);
    int maxPs = P.npat * 30 - (Hd - 46); if (maxPs < 0) maxPs = 0;
    if (patScroll > maxPs) patScroll = maxPs;
    if (patScroll < 0) patScroll = 0;
    clip(X + 1, ly, listW - 2, Hd - 42);
    for (int i = 0; i < P.npat; i++) {
        int y = ly + i * 30 - patScroll;
        int hv = hit(X + 8, y, listW - 16, 26);
        int sel = i == curpat;
        rrect(X + 8, y, listW - 16, 26, 8, sel ? mixc(patColor(i), C_BG, 0.55f) : (hv ? C_PANEL3 : C_PANEL2), sel ? patColor(i) : C_LINE);
        fill(X + 14, y + 7, 12, 12, patColor(i));
        textl(X + 32, y, listW - (hv ? 74 : 50), 26, P.pat[i].name, C_TEXT, fNorm);
        if (hv) {
            int xx = X + listW - 34, xh = hit(xx, y + 4, 20, 18);
            rrect(xx, y + 4, 20, 18, 6, xh ? RGB(180, 50, 60) : C_PANEL3, xh ? C_HOT : C_LINE);
            textc(xx, y + 4, 20, 18, "x", C_WHITE, fBold);
            if (xh) snprintf(status, sizeof(status), "Delete this pattern (Ctrl+Z to undo)");
            if (xh && in.lp && !consumed) { consumed = 1; push_undo(); del_pattern(i); setToast("Pattern deleted (Ctrl+Z to undo)"); break; }
        }
        if (hv && in.rp && !consumed) { consumed = 1; pattern_menu(i); break; }
        if (hv && in.lp && !consumed) { consumed = 1; curpat = i; if (in.dbl) view = 0; }
        hint(X + 8, y, listW - 16, 26, "Click: choose pattern to paint   Double-click: edit in Rack   Right-click: delete / duplicate / clean up");
    }
    unclip();

    int px = X + listW + 10, pw = Wd - listW - 10;
    rrect(px, Y, pw, Hd, 10, C_PANEL, C_LINE);
    text(px + 14, Y + 10, "PLAYLIST", C_DIM, fSmall);
    char sl[64]; int slen = song_len_ticks(&P);
    snprintf(sl, sizeof(sl), "Song: %d bars   %s", slen / TPB, songmode ? "(SONG mode)" : "(switch to SONG to play this)");
    text(px + 100, Y + 9, sl, songmode ? C_ACC : C_DIM, fNorm);
    int headW = 130, rulerH = 22, rowH = 44;
    int gx = px + headW + 4, gy = Y + 36 + rulerH, gw = pw - headW - 10, gh = Hd - 36 - rulerH - 6;
    if (aSel >= P.naclips) aSel = -1;
    int propH = aSel >= 0 ? 76 : 0;
    gh -= propH;
    if (hit(px, gy - rulerH, pw, gh + rulerH) && in.wheel != 0) {
        if (ctrl()) {
            float old = plZoom;
            plZoom *= in.wheel > 0 ? 1.15f : 1 / 1.15f;
            if (plZoom < 16) plZoom = 16;
            if (plZoom > 400) plZoom = 400;
            double b = (in.mx - gx + plScrollX) / old;
            plScrollX = (int)(b * plZoom - (in.mx - gx));
        } else if (shift()) plScrollX -= (int)(in.wheel * gw / 5);
        else plScrollY -= (int)(in.wheel * 40);
    }
    static int ppx, ppy;
    if (hit(px, gy - rulerH, pw, gh + rulerH) && in.mp && !consumed) { consumed = 1; active = 72; ppx = in.mx; ppy = in.my; }
    if (active == 72 && in.m) {
        plScrollX -= in.mx - ppx; plScrollY -= in.my - ppy;
        ppx = in.mx; ppy = in.my;
        SetCursor(LoadCursor(NULL, IDC_SIZEALL));
    }
    if (hit(px, gy - rulerH, pw, gh + rulerH)) plScrollX += (int)(in.hwheel * gw / 6);
    if (playing && songmode && active == 0) {
        int phx = (int)(uiTick / TPB * plZoom) - plScrollX;
        if (phx > gw - 30 || phx < 0) plScrollX = (int)(uiTick / TPB * plZoom) - 40;
    }
    if (plScrollX < 0) plScrollX = 0;
    int maxY = PLTRACKS * rowH - gh; if (maxY < 0) maxY = 0;
    if (plScrollY > maxY) plScrollY = maxY;
    if (plScrollY < 0) plScrollY = 0;

    clip(px + 2, gy, headW + 2, gh);
    for (int t = 0; t < PLTRACKS; t++) {
        int y = gy + t * rowH - plScrollY;
        rrect(px + 8, y + 2, headW - 8, rowH - 4, 8, C_PANEL2, C_LINE);
        textfield(400 + t, px + 30, y + 9, headW - 30, 24, P.trackname[t], 16, fNorm, C_TEXT);
        int mh = hit(px + 12, y + 14, 14, 14);
        circle(px + 19, y + 21, 6, P.trackmute[t] ? RGB(60, 64, 72) : C_OK, mh ? C_TEXT : C_LINE);
        if (mh && in.lp && !consumed) { consumed = 1; begin_edit(); P.trackmute[t] = !P.trackmute[t]; }
    }
    unclip();

    int totalBars = slen / TPB + 64;
    if (plScrollX / plZoom + gw / plZoom + 2 > totalBars) totalBars = (int)(plScrollX / plZoom + gw / plZoom) + 2;
    clip(gx, gy, gw, gh);
    for (int t = 0; t < PLTRACKS; t++) {
        int y = gy + t * rowH - plScrollY;
        fill(gx, y, gw, rowH, t % 2 ? RGB(30, 34, 42) : RGB(34, 38, 47));
    }
    int vb0 = (int)(plScrollX / plZoom), vb1 = (int)((plScrollX + gw) / plZoom) + 1;
    if (vb1 > totalBars) vb1 = totalBars;
    for (int b = vb0; b < vb1; b++) {
        int lx = gx + (int)(b * plZoom) - plScrollX;
        line(lx, gy, lx, gy + gh, b % 4 == 0 ? RGB(78, 88, 106) : RGB(50, 56, 68));
        if (plZoom > 90) for (int q = 1; q < 4; q++) { int qx = lx + (int)(q * plZoom / 4); line(qx, gy, qx, gy + gh, RGB(40, 45, 55)); }
    }
    for (int i = 0; i < P.nclips; i++) {
        Clip *cl = &P.clips[i];
        Pattern *pt = &P.pat[cl->pat];
        int cx = gx + (int)(cl->bar * plZoom) - plScrollX, cw = (int)(pt->bars * plZoom) - 1;
        int cy = gy + cl->track * rowH - plScrollY + 2;
        COLORREF col = patColor(cl->pat);
        if (P.trackmute[cl->track]) col = mixc(col, C_BG, 0.6f);
        rrect(cx, cy, cw, rowH - 4, 8, mixc(col, C_BG, 0.55f), col);
        fill(cx + 1, cy + 1, cw - 2, 15, mixc(col, C_BG, 0.25f));
        textl(cx + 6, cy, cw - 8, 16, pt->name, RGB(15, 18, 22), fSmall);
        if (cx < gx + gw && cx + cw > gx) draw_mini(cl->pat, -1, cx + 3, cy + 17, cw - 6, rowH - 24, col);
    }
    for (int i = 0; i < P.naclips; i++) {
        AudioClip *a = &P.aclips[i];
        int cx = gx + (int)(a->start / (double)TPB * plZoom) - plScrollX;
        int cw = (int)(aclip_ticks(&P, a) / TPB * plZoom); if (cw < 3) cw = 3;
        if (cx > gx + gw || cx + cw < gx) continue;
        int cy = gy + a->track * rowH - plScrollY + 2, ch = rowH - 4;
        COLORREF col = RGB(94, 234, 212);
        if (P.trackmute[a->track]) col = mixc(col, C_BG, 0.6f);
        rrect(cx, cy, cw, ch, 8, mixc(col, C_BG, 0.72f), i == aSel ? C_WHITE : col);
        fill(cx + 1, cy + 1, cw - 2, 14, mixc(col, C_BG, 0.3f));
        char nm[72];
        snprintf(nm, sizeof(nm), "%s%s%s", P.smp[a->smp].name, a->reverse ? "  [rev]" : "", a->pitch != 0 ? "  [pitch]" : "");
        textl(cx + 6, cy, cw - 8, 15, nm, RGB(12, 20, 20), fSmall);
        draw_wave(a->smp, cx + 1, cy + 16, cw - 2, ch - 18, a->srcOff, a->len, a->reverse, mixc(col, C_WHITE, 0.1f));
        double fpx = SR * plZoom / TPB / spt_ui();
        if (a->fadeIn > 0) { int fw = (int)(a->fadeIn * fpx); if (fw > cw) fw = cw; line(cx, cy + ch, cx + fw, cy + 15, C_WARN); }
        if (a->fadeOut > 0) { int fw = (int)(a->fadeOut * fpx); if (fw > cw) fw = cw; line(cx + cw - fw, cy + 15, cx + cw, cy + ch, C_WARN); }
    }
    if (slen > 0) {
        int ex = gx + (int)(slen / (double)TPB * plZoom) - plScrollX;
        line(ex, gy, ex, gy + gh, C_HOT);
    }
    if (songmode) {
        int phx = gx + (int)(uiTick / TPB * plZoom) - plScrollX;
        line(phx, gy, phx, gy + gh, C_WARN);
    }
    unclip();
    hscroll(100, gx + 4, gy + gh - 13, gw - 8, 10, &plScrollX, (int)((slen / (double)TPB + 32) * plZoom) > plScrollX + gw ? (int)((slen / (double)TPB + 32) * plZoom) : plScrollX + gw + 1);
    fill(gx, gy - rulerH, gw, rulerH, C_PANEL2);
    clip(gx, gy - rulerH, gw, rulerH);
    for (int b = vb0 > 0 ? vb0 - 1 : 0; b < vb1; b++) {
        int lx = gx + (int)(b * plZoom) - plScrollX;
        if (plZoom < 30 && b % 4) continue;
        char bb[8]; snprintf(bb, sizeof(bb), "%d", b + 1);
        line(lx, gy - rulerH + 10, lx, gy, C_DIM);
        text(lx + 3, gy - rulerH + 2, bb, C_TEXT, fSmall);
    }
    if (songmode) { int phx = gx + (int)(uiTick / TPB * plZoom) - plScrollX; tri(phx - 6, gy - 10, phx + 6, gy - 10, phx, gy, C_WARN); }
    unclip();
    if (hit(gx, gy - rulerH, gw, rulerH)) {
        snprintf(status, sizeof(status), "Click / drag the timeline to move the playhead (snaps to beats, Shift = steps)");
        if (in.lp && !consumed) { consumed = 1; active = 97; }
    }
    if (active == 97 && in.l) {
        int sn = shift() ? TPS : 16;
        double t = floor((in.mx - gx + plScrollX) / plZoom * TPB / sn + 0.5) * sn;
        if (t < 0) t = 0;
        songmode = 1; cmdSeek = t; uiTick = t;
    }

    double mb = (in.mx - gx + plScrollX) / plZoom;
    int mtk = (in.my - gy + plScrollY) / rowH;
    if (mtk < 0) mtk = 0;
    if (mtk >= PLTRACKS) mtk = PLTRACKS - 1;
    double mtick = mb * TPB;
    static AudioClip aOrig;
    static double aGrab;
    static int aMode = 0;
    if (hit(gx, gy, gw, gh) && !consumed) {
        int af = -1, aedge = 0;
        for (int i = P.naclips - 1; i >= 0; i--) {
            AudioClip *a = &P.aclips[i];
            if (a->track != mtk) continue;
            int cx = gx + (int)(a->start / (double)TPB * plZoom) - plScrollX;
            int cw = (int)(aclip_ticks(&P, a) / TPB * plZoom); if (cw < 3) cw = 3;
            if (in.mx >= cx && in.mx < cx + cw) { af = i; aedge = in.mx < cx + 7 ? 1 : (in.mx > cx + cw - 7 ? 2 : 0); break; }
        }
        if (af >= 0) {
            SetCursor(LoadCursor(NULL, aedge ? IDC_SIZEWE : IDC_SIZEALL));
            snprintf(status, sizeof(status), "Track clip   Drag: move (Shift = fine)   Drag edges: trim   Alt+click: cut here   Right: delete");
            if (in.lp) {
                consumed = 1; begin_edit(); aSel = af;
                if (GetKeyState(VK_MENU) < 0) {
                    double T = floor(mtick / TPS + 0.5) * TPS;
                    aclip_split(af, T);
                } else {
                    aOrig = P.aclips[af]; aGrab = mtick - aOrig.start; aMode = aedge ? 1 + aedge : 1;
                    active = 73;
                }
            }
            if (in.rp) {
                consumed = 1; begin_edit();
                P.aclips[af] = P.aclips[--P.naclips];
                if (aSel == af) aSel = -1; else if (aSel == P.naclips) aSel = af;
            }
            goto plDone;
        }
        if (in.lp) aSel = -1;
        int found = -1;
        for (int i = P.nclips - 1; i >= 0; i--) {
            Clip *cl = &P.clips[i];
            if (cl->track == mtk && mb >= cl->bar && mb < cl->bar + P.pat[cl->pat].bars) { found = i; break; }
        }
        snprintf(status, sizeof(status), "Left: place \"%s\" / drag clips   Right: delete   Wheel: scroll   Shift+wheel: pan   Ctrl+wheel: zoom", P.pat[curpat].name);
        if (in.lp) {
            consumed = 1;
            begin_edit();
            if (found >= 0) { plClip = found; plGrab = mb - P.clips[found].bar; curpat = P.clips[found].pat; }
            else if (P.nclips < MAXCLIPS) {
                int b = (int)floor(mb);
                P.clips[P.nclips] = (Clip){(int16_t)mtk, (int16_t)curpat, (int16_t)b, 0};
                plClip = P.nclips++;
                plGrab = mb - b;
            }
            active = 70;
        }
        if (in.rp) { consumed = 1; begin_edit(); active = 71; }
        if (active == 71 && in.r && found >= 0) { P.clips[found] = P.clips[--P.nclips]; }
    }
plDone:
    if (active == 73 && in.l && aSel >= 0 && aSel < P.naclips) {
        AudioClip *a = &P.aclips[aSel];
        int snap = shift() ? 1 : TPS;
        double sp = spt_ui(), rate = pow(2.0, aOrig.pitch / 12.0);
        int N = scache[aOrig.smp].frames > 0 ? scache[aOrig.smp].frames : aOrig.srcOff + aOrig.len;
        if (aMode == 1) {
            double ns = floor((mtick - aGrab) / snap + 0.5) * snap;
            if (ns < 0) ns = 0;
            a->start = (int32_t)ns;
            a->track = mtk;
        } else if (aMode == 2) {
            double ns = floor(mtick / snap + 0.5) * snap;
            int d = (int)((ns - aOrig.start) * sp * rate);
            int minLen = SR / 50;
            if (d > aOrig.len - minLen) d = aOrig.len - minLen;
            if (!aOrig.reverse) { if (aOrig.srcOff + d < 0) d = -aOrig.srcOff; a->srcOff = aOrig.srcOff + d; }
            else { if (aOrig.srcOff + aOrig.len - d > N) d = aOrig.srcOff + aOrig.len - N; a->srcOff = aOrig.srcOff; }
            a->len = aOrig.len - d;
            a->start = aOrig.start + (int32_t)floor(d / sp / rate + 0.5);
            if (a->start < 0) a->start = 0;
        } else if (aMode == 3) {
            double ne = floor(mtick / snap + 0.5) * snap;
            int nl = (int)((ne - aOrig.start) * sp * rate);
            if (nl < SR / 50) nl = SR / 50;
            if (!aOrig.reverse) { if (aOrig.srcOff + nl > N) nl = N - aOrig.srcOff; a->len = nl; }
            else {
                int top = aOrig.srcOff + aOrig.len;
                if (nl > top) nl = top;
                a->srcOff = top - nl; a->len = nl;
            }
        }
    }
    if (active == 70 && in.l && plClip >= 0 && plClip < P.nclips) {
        int nb = (int)floor(mb - plGrab + 0.5);
        if (nb < 0) nb = 0;
        P.clips[plClip].bar = nb;
        P.clips[plClip].track = mtk;
    }
    if (active == 70 && !in.l) plClip = -1;

    if (aSel >= 0 && aSel < P.naclips) {
        AudioClip *a = &P.aclips[aSel];
        int by = Y + Hd - propH - 2, bx = px + 8;
        rrect(bx, by, pw - 16, propH - 4, 10, C_PANEL2, RGB(94, 234, 212));
        text(bx + 12, by + 8, "TRACK CLIP", C_DIM, fSmall);
        textl(bx + 12, by + 24, 170, 20, P.smp[a->smp].name, C_TEXT, fBold);
        char inf[64]; snprintf(inf, sizeof(inf), "%.2fs   bar %.2f", a->len / pow(2.0, a->pitch / 12.0) / SR, a->start / (double)TPB + 1);
        text(bx + 12, by + 46, inf, C_DIM, fSmall);
        int kx = bx + 220, ky = by + 28;
        knob(3500, kx, ky, 15, &a->gain, 0, 2, 1, "Gain", "Clip gain");
        knob(3501, kx + 60, ky, 15, &a->fadeIn, 0, 4, 0, "Fade In", "Fade in (seconds)");
        knob(3502, kx + 120, ky, 15, &a->fadeOut, 0, 4, 0, "Fade Out", "Fade out (seconds)");
        float pv = a->pitch;
        knob(3503, kx + 180, ky, 15, &a->pitch, -24, 24, 0, "Pitch", "Pitch / speed (semitones)");
        if (a->pitch != pv) a->pitch = roundf(a->pitch);
        int x = kx + 220;
        if (button(x, by + 14, 74, 26, "Reverse", a->reverse)) { begin_edit(); a->reverse = !a->reverse; }
        x += 80;
        if (button(x, by + 14, 120, 26, "Split at playhead", 0)) {
            begin_edit();
            double T = uiTick;
            if (T > a->start && T < a->start + aclip_ticks(&P, a)) aclip_split(aSel, T);
            else setToast("Move the playhead over this clip first (click the timeline)");
        }
        x += 126;
        if (button(x, by + 14, 96, 26, "Make Sound", 0)) { begin_edit(); aclip_to_sound(aSel); }
        hint(x, by + 14, 96, 26, "Turn this slice into a playable sampler sound in the Channel Rack");
        x += 102;
        if (button(x, by + 14, 84, 26, "Duplicate", 0) && P.naclips < MAXACLIPS) {
            begin_edit();
            AudioClip b = *a;
            b.start = a->start + (int32_t)ceil(aclip_ticks(&P, a));
            P.aclips[P.naclips] = b; aSel = P.naclips++;
        }
        x += 90;
        if (button(x, by + 14, 64, 26, "Delete", 0)) { begin_edit(); P.aclips[aSel] = P.aclips[--P.naclips]; aSel = -1; }
        else if (button(x + 70, by + 14, 54, 26, "Edit", 0)) ne_open(a->smp, a->srcOff, a->srcOff + a->len);
        textl(kx + 220, by + 44, pw - 16 - (kx + 220 - bx) - 10, 22, "Alt+click a clip to cut it   K: cut at playhead   Drag edges to trim   Shift while dragging = fine", C_DIM, fSmall);
    }
}

// mixer
static void view_mixer(int X, int Y, int Wd, int Hd) {
    rrect(X, Y, Wd, Hd, 10, C_PANEL, C_LINE);
    text(X + 14, Y + 10, "MIXER", C_DIM, fSmall);
    int sw = 128, gap = 8;
    int total = NMIX * (sw + gap);
    int sx0 = X + (Wd - total) / 2; if (sx0 < X + 10) sx0 = X + 10;
    int anySolo = 0;
    for (int m = 1; m < NMIX; m++) if (P.mix[m].solo) anySolo = 1;
    for (int m = 0; m < NMIX; m++) {
        Insert *ins = &P.mix[m];
        int x = sx0 + m * (sw + gap) + (m > 0 ? 16 : 0), y = Y + 36;
        int h = Hd - 46;
        int dim = ins->mute || (m > 0 && anySolo && !ins->solo);
        rrect(x, y, sw, h, 10, m == 0 ? RGB(36, 40, 52) : C_PANEL2, m == 0 ? C_ACC : C_LINE);
        textfield(500 + m, x + 8, y + 8, sw - 16, 24, ins->name, 16, fBold, dim ? C_DIM : C_TEXT);
        int fy = y + 44, fh = h - 330; if (fh < 80) fh = 80;
        meter(x + 14, fy, 8, fh, peaks[m][0]);
        meter(x + 24, fy, 8, fh, peaks[m][1]);
        vfader(3000 + m * 10, x + 56, fy, 30, fh, &ins->vol, 1.25f, 0.8f);
        float db = ins->vol > 0.0001f ? 20.0f * log10f(ins->vol) : -99;
        char dbb[16]; if (db < -60) strcpy(dbb, "-inf"); else snprintf(dbb, sizeof(dbb), "%.1f dB", db);
        textc(x, fy + fh + 6, sw, 16, dbb, C_DIM, fSmall);
        int ky = fy + fh + 44;
        knob(3000 + m * 10 + 1, x + 34, ky, 15, &ins->pan, -1, 1, 0, "Pan", "Pan");
        knob(3000 + m * 10 + 2, x + 94, ky, 15, &ins->lp, 0, 1, 1, "Filter", "Low-pass filter");
        ky += 58;
        knob(3000 + m * 10 + 3, x + 34, ky, 15, &ins->delay, 0, 1, 0, "Delay", "Ping-pong delay (dotted 1/8)");
        if (m == 0) knob(3000 + m * 10 + 4, x + 94, ky, 15, &P.revsize, 0, 1, 0.6f, "Rev Size", "Reverb room size");
        else knob(3000 + m * 10 + 4, x + 94, ky, 15, &ins->reverb, 0, 1, 0, "Reverb", "Reverb send");
        ky += 40;
        int bw = (sw - 24) / 2;
        if (button(x + 8, ky, bw, 24, "Mute", ins->mute)) { begin_edit(); ins->mute = !ins->mute; }
        if (m > 0 && button(x + 16 + bw, ky, bw, 24, "Solo", ins->solo)) { begin_edit(); ins->solo = !ins->solo; }
        ky += 32;
        int ny = ky;
        for (int c = 0; c < P.nch && ny < y + h - 16; c++) {
            if (P.ch[c].mix != m) continue;
            fill(x + 10, ny + 4, 6, 6, CC(P.ch[c].color));
            textl(x + 20, ny - 1, sw - 26, 15, P.ch[c].name, C_DIM, fSmall);
            ny += 15;
        }
    }
}

static void go_back(void) {
    keepSel = 0;
    if (!nhist) { setToast("Nothing to go back to"); return; }
    Loc l = hist[--nhist];
    act_log("go_back to view %d pat %d ch %d", l.view, l.pat, l.ch);
    view = l.view; curpat = l.pat; selch = l.ch;
    if (curpat >= P.npat) curpat = P.npat - 1;
    if (selch >= P.nch) selch = P.nch - 1;
    if (selch < 0) selch = 0;
    lastLoc = (Loc){view, curpat, selch};
}

static void track_history(void) {
    Loc cur = {view, curpat, selch};
    if (lastLoc.view < 0) { lastLoc = cur; return; }
    if (cur.view == lastLoc.view && cur.pat == lastLoc.pat && cur.ch == lastLoc.ch) return;
    if (keepSel) keepSel = 0;
    else for (int i = 0; i < P.npool; i++) P.pool[i].pad0 = 0;
    if (nhist == 64) { memmove(hist, hist + 1, sizeof(Loc) * 63); nhist--; }
    hist[nhist++] = lastLoc;
    lastLoc = cur;
}

// ---------- frame ----------
static int tabsX;

static void header(void) {
    fill(0, 0, W, 34, C_PANEL);
    line(0, 34, W, 34, C_LINE);
    text(14, 4, "PULSE", C_ACC, fLogo);
    int x = 100;
    struct { const char *n; int id; } fb[] = {{"New", 1}, {"Open", 2}, {"Save", 3}, {"Save As", 4}, {"Export WAV", 5}, {"Import Audio", 8}, {"Library", 9}, {"Note Editor", 10}, {"Undo", 6}, {"Redo", 7}};
    for (int i = 0; i < 10; i++) {
        int w = textw(fb[i].n, fNorm) + 20;
        if (fb[i].id == 8) hint(x, 5, w, 24, "Import a WAV / MP3 (sound or track), MIDI or MusicXML sheet music (notes) - or drag a file onto the window");
        if (i == 8) x += 14;
        if (button(x, 5, w, 24, fb[i].n, (fb[i].id == 9 && view == 5) || (fb[i].id == 10 && view == 6))) {
            switch (fb[i].id) {
            case 1: new_project(); break;
            case 2: do_open(); break;
            case 3: do_save(0); break;
            case 4: do_save(1); break;
            case 5: do_export(); break;
            case 6: do_undo(); break;
            case 7: do_redo(); break;
            case 8: do_import(); break;
            case 9: view = 5; break;
            case 10: view = 6; break;
            }
        }
        x += w + 6;
    }
    char fn[200];
    const wchar_t *base = curFile[0] ? wcsrchr(curFile, L'\\') : NULL;
    base = base ? base + 1 : (curFile[0] ? curFile : L"Untitled");
    WideCharToMultiByte(CP_UTF8, 0, base, -1, fn, sizeof(fn) - 4, NULL, NULL);
    if (dirty) strcat(fn, " *");
    text(x + 16, 8, fn, C_DIM, fNorm);

    char ub[96];
    COLORREF uc = C_DIM;
    switch (updState) {
    case 0: snprintf(ub, sizeof(ub), "Build %d - checking for updates...", BUILD_ID); break;
    case 1: snprintf(ub, sizeof(ub), "Build %d - up to date", BUILD_ID); uc = C_OK; break;
    case 2: snprintf(ub, sizeof(ub), "Downloading build %d...", updLatest); uc = C_WARN; break;
    case 3: snprintf(ub, sizeof(ub), "Build %d ready - click to restart", readyBuild ? readyBuild : updLatest); uc = C_WARN; break;
    default: snprintf(ub, sizeof(ub), "Build %d - offline", BUILD_ID); break;
    }
    int uw = textw(ub, fNorm) + 24;
    if (updState == 3) {
        if (button(W - uw - 12, 5, uw, 24, ub, 1)) apply_update_and_restart();
    } else text(W - uw, 8, ub, uc, fNorm);

    // transport row
    fill(0, 35, W, 50, RGB(26, 30, 37));
    line(0, 85, W, 85, C_LINE);
    int y = 42;
    int phv = hit(14, y, 46, 36);
    rrect(14, y, 46, 36, 10, phv ? C_PANEL3 : C_PANEL2, playing ? C_OK : C_LINE);
    playIcon(14, y, 46, 36, playing);
    if (phv && in.lp && !consumed) { consumed = 1; cmdPlay = playing ? 3 : 1; }
    hint(14, y, 46, 36, "Play / pause - keeps your position (Space)");
    int shv = hit(66, y, 40, 36);
    rrect(66, y, 40, 36, 10, shv ? C_PANEL3 : C_PANEL2, C_LINE);
    fill(80, y + 12, 12, 12, C_HOT);
    if (shv && in.lp && !consumed) { consumed = 1; cmdPlay = 2; }
    hint(66, y, 40, 36, "Stop and rewind to the start");
    if (button(118, y + 4, 54, 28, "PAT", !songmode)) { songmode = 0; cmdSeek = 0; }
    if (button(174, y + 4, 60, 28, "SONG", songmode)) { songmode = 1; cmdSeek = 0; }
    hint(118, y + 4, 116, 28, "PAT plays the current pattern on loop, SONG plays the playlist");

    int bhv = hit(248, y, 104, 36);
    rrect(248, y, 104, 36, 10, RGB(12, 14, 18), bhv || active == 10 ? C_ACC : C_LINE);
    char bpm[24]; snprintf(bpm, sizeof(bpm), "%.1f", P.bpm);
    text(258, y + 5, bpm, C_ACC, fMono);
    text(258 + textw(bpm, fMono) + 6, y + 13, "BPM", C_DIM, fSmall);
    if (bhv && in.lp && !consumed) { consumed = 1; active = 10; dragY0 = in.my; dragV0 = P.bpm; begin_edit(); }
    if (bhv && in.wheel && !active) { begin_edit(); P.bpm += in.wheel * (shift() ? 0.1f : 1.0f); gestureUndo = 0; }
    if (active == 10 && in.l) {
        P.bpm = dragV0 + (dragY0 - in.my) * (shift() ? 0.05f : 0.5f);
        if (!shift()) P.bpm = floorf(P.bpm + 0.5f);
    }
    if (P.bpm < 40) P.bpm = 40;
    if (P.bpm > 300) P.bpm = 300;
    hint(248, y, 104, 36, "Tempo - drag up/down or scroll (shift = fine)");
    knob(11, 378, y + 15, 14, &P.swing, 0, 1, 0, NULL, "Swing");
    textc(358, y + 30, 40, 12, "Swing", C_DIM, fSmall);

    rrect(410, y, 128, 36, 10, RGB(12, 14, 18), C_LINE);
    double t = uiTick;
    int bar = (int)(t / TPB), beat = (int)(fmod(t, TPB) / 16), stp = (int)(fmod(t, 16) / TPS);
    char pos[32]; snprintf(pos, sizeof(pos), "%03d:%d:%d", bar + 1, beat + 1, stp + 1);
    text(422, y + 5, pos, C_TEXT, fMono);
    hint(410, y, 128, 36, "Bar : beat : step");
    if (button(546, y + 4, 54, 28, "Metro", P.metronome)) { begin_edit(); P.metronome = !P.metronome; }

    x = 614;
    if (button(x, y + 4, 26, 28, "<", 0)) curpat = (curpat + P.npat - 1) % P.npat;
    hint(x, y + 4, 26, 28, "Previous pattern (Up arrow)");
    fill(x + 30, y + 4, 6, 28, patColor(curpat));
    textfield(300 + curpat, x + 38, y + 4, 124, 28, P.pat[curpat].name, 24, fBold, C_TEXT);
    if (button(x + 166, y + 4, 26, 28, ">", 0)) curpat = (curpat + 1) % P.npat;
    hint(x + 166, y + 4, 26, 28, "Next pattern (Down arrow)");
    x -= 26;
    if (button(x + 222, y + 4, 30, 28, "+", 0)) {
        begin_edit();
        int n = pattern_new(&P);
        if (n >= 0) curpat = n; else setToast("Pattern limit reached");
    }
    hint(x + 222, y + 4, 30, 28, "New pattern");

    tabsX = x + 262;
    {
        int bhv2 = hit(tabsX, y + 4, 58, 28);
        rrect(tabsX, y + 4, 58, 28, 8, bhv2 && nhist ? C_PANEL3 : C_PANEL2, nhist ? (bhv2 ? C_ACC : C_LINE) : RGB(44, 49, 59));
        COLORREF bc = nhist ? C_TEXT : RGB(80, 88, 100);
        tri(tabsX + 10, y + 18, tabsX + 18, y + 12, tabsX + 18, y + 24, bc);
        text(tabsX + 22, y + 10, "Back", bc, fNorm);
        if (bhv2 && in.lp && !consumed) { consumed = 1; go_back(); }
        hint(tabsX, y + 4, 58, 28, "Go back to where you just were (Backspace / mouse back button)");
        tabsX += 66;
    }
    static const char *tabs[] = {"Rack", "Piano Roll", "Pixie", "Playlist", "Mixer"};
    static const char *tabHints[] = {"Channel Rack (F6)", "Piano Roll (F7)", "Pixie - multi-sound piano roll (F8)", "Playlist (F5)", "Mixer (F9)"};
    static const int tabView[] = {0, 1, 4, 2, 3};
    int tx = tabsX;
    for (int i = 0; i < 5; i++) {
        int w = textw(tabs[i], fNorm) + 22;
        if (button(tx, y + 4, w, 28, tabs[i], view == tabView[i])) view = tabView[i];
        hint(tx, y + 4, w, 28, tabHints[i]);
        tx += w + 6;
    }
    int mx = W - 70;
    if (mx > tx + 10) {
        meter(mx, y + 2, 10, 32, peaks[0][0]);
        meter(mx + 13, y + 2, 10, 32, peaks[0][1]);
        text(mx + 28, y + 10, "OUT", C_DIM, fSmall);
    }
}

static void handle_keys(void) {
    if (impOpen) { if (in.kp[VK_ESCAPE]) { impOpen = 0; free(impData); impData = NULL; } return; }
    if (restoreOpen) { if (in.kp[VK_ESCAPE]) restoreOpen = 0; return; }
    if (midiOpen) { if (in.kp[VK_ESCAPE]) { midiOpen = 0; midi_free(&midiPend); memset(&midiPend, 0, sizeof(midiPend)); } if (in.kp[VK_RETURN]) midi_place(1); return; }
    if (editBuf) {
        for (int i = 0; i < in.ntyped; i++) {
            char ch = in.typed[i];
            int len = (int)strlen(editBuf);
            if (ch == 8) { if (len) editBuf[len - 1] = 0; }
            else if (ch == 13 || ch == 27) { editBuf = NULL; break; }
            else if (editBuf == barsBuf && (ch < '0' || ch > '9')) continue;
            else if (ch >= 32 && ch < 127 && len < editCap - 1) { editBuf[len] = ch; editBuf[len + 1] = 0; }
        }
        return;
    }
    if (in.kp[VK_SPACE]) cmdPlay = playing ? 3 : 1;
    if (in.kp[VK_BACK] && (view == 1 || view == 4)) { if (sel_count()) sel_delete(); else setToast("Select notes first (Shift+drag) - Backspace deletes the selection"); }
    else if (in.kp[VK_BACK] || goBack) go_back();
    if (in.kp[VK_F5]) view = 2;
    if (in.kp[VK_F6]) view = 0;
    if (in.kp[VK_F7]) view = 1;
    if (in.kp[VK_F9]) view = 3;
    if (in.kp[VK_F8]) view = 4;
    if (in.kp[VK_F4]) view = 5;
    if (in.kp[VK_F3]) view = 6;
    if (view == 6 && in.kp[VK_DELETE]) ne_apply(NE_CUT, 0);
    if (ctrl()) {
        if (in.kp['Z']) { if (shift()) do_redo(); else do_undo(); }
        if (in.kp['Y']) do_redo();
        if (in.kp['S']) do_save(shift());
        if (in.kp['O']) do_open();
        if (in.kp['N']) new_project();
        if (in.kp['E']) do_export();
        if (view == 1 || view == 4) {
            if (in.kp['C']) sel_copy(0);
            if (in.kp['X']) sel_copy(1);
            if (in.kp['V']) sel_paste();
            if (in.kp['A']) { begin_edit(); gestureUndo = 0; sel_all(); }
            if (in.kp['L']) lib_save_notes();
        }
        if (view == 0 || view == 2) {
            if (in.kp['C']) pat_copy();
            if (in.kp['V']) {
                if (lastCopyKind == 1) setToast("You copied notes - paste them in the Piano Roll or Pixie (Shift+click a spot, then Ctrl+V)");
                else if (lastCopyKind == 2) pat_paste_clip(pclip, 0);
                else setToast("Nothing copied yet - Copy pat copies the whole pattern");
            }
        }
        if (view == 6 && in.kp['A'] && neSlot >= 0) { selA = 0; selB = scache[neSlot].frames; }
        return;
    }
    if ((view == 1 || view == 4) && in.kp[VK_DELETE]) sel_delete();
    if ((view == 1 || view == 4) && in.kp[VK_ESCAPE]) { sel_clear(); pcSet = 0; }
    if (view == 2 && in.kp['K']) {
        int did = 0;
        push_undo();
        for (int i = P.naclips - 1; i >= 0; i--) {
            AudioClip *a = &P.aclips[i];
            if ((aSel < 0 || i == aSel) && uiTick > a->start && uiTick < a->start + aclip_ticks(&P, a)) { aclip_split(i, uiTick); did = 1; }
        }
        setToast(did ? "Cut at the playhead" : "Put the playhead over a track clip first");
    }
    if ((view == 0 || view == 2) && (in.kp[VK_UP] || in.kp[VK_DOWN])) {
        curpat = in.kp[VK_UP] ? (curpat + P.npat - 1) % P.npat : (curpat + 1) % P.npat;
        char b[64]; snprintf(b, sizeof(b), "Pattern: %s", P.pat[curpat].name); setToast(b);
    }
    if (in.kp[VK_OEM_4] && kbOct > -3) kbOct--;
    if (in.kp[VK_OEM_6] && kbOct < 3) kbOct++;
    if (P.nch > 0) {
        for (int vk = '0'; vk <= 'Z'; vk++) {
            int k = qwerty_note(vk);
            if (k < 0) continue;
            if (in.kp[vk]) { heldKey[vk] = k + 1; preview_hold(selch, k, 105); prKeyPrev = k; }
            if (!in.key[vk] && heldKey[vk]) { preview_off(selch, heldKey[vk] - 1); heldKey[vk] = 0; if (prKeyPrev == k) prKeyPrev = -1; }
        }
    }
}

static void frame(void) {
    consumed = 0;
    status[0] = 0;
    if (in.lp && editBuf) {
        editBuf = NULL;
    }
    if (curpat >= P.npat) curpat = P.npat - 1;
    if (curpat < 0) curpat = 0;
    if (selch >= P.nch) selch = P.nch - 1;
    if (selch < 0) selch = 0;

    if (dropPending) { dropPending = 0; import_file(dropPath); }
    sync_samples();
    for (int c = 0; c < P.nch; c++) {
        Channel *ch = &P.ch[c];
        if (ch->type == IT_SAMPLE && ch->spare[5] < 0.5f) {
            int sl = (int)ch->spare[3] - 1;
            ch->spare[4] = (sl >= 0 && sl < MAXSMP && P.smp[sl].frames > 2 * SR) ? 1.0f : 0.0f;
            ch->spare[5] = 1;
        }
    }
    handle_keys();
    goBack = 0;
    int svLp = in.lp, svRp = in.rp, svMp = in.mp; float svW = in.wheel;
    if (impOpen || restoreOpen || midiOpen) { in.lp = in.rp = in.mp = 0; in.wheel = 0; }

    fill(0, 0, W, H, C_BG);
    int top = 92, bottom = H - 26;
    int X = 8, Wd = W - 16, Hd = bottom - top;
    switch (view) {
    case 0: view_rack(X, top, Wd, Hd); break;
    case 1: view_piano(X, top, Wd, Hd); break;
    case 2: view_playlist(X, top, Wd, Hd); break;
    case 3: view_mixer(X, top, Wd, Hd); break;
    case 4: view_pixie(X, top, Wd, Hd); break;
    case 5: view_library(X, top, Wd, Hd); break;
    case 6: view_noteed(X, top, Wd, Hd); break;
    }
    header();
    if (impOpen) { in.lp = svLp; in.rp = svRp; in.mp = svMp; in.wheel = svW; consumed = 0; import_overlay(); }
    else if (restoreOpen) { in.lp = svLp; in.rp = svRp; in.mp = svMp; in.wheel = svW; consumed = 0; restore_overlay(); }
    else if (midiOpen) { in.lp = svLp; in.rp = svRp; in.mp = svMp; in.wheel = svW; consumed = 0; midi_overlay(); }

    fill(0, H - 24, W, 24, C_PANEL);
    line(0, H - 24, W, H - 24, C_LINE);
    if (audioFail) text(10, H - 21, "No audio device found!", C_HOT, fNorm);
    else text(10, H - 21, status[0] ? status : "Space: play   F5 Playlist   F6 Rack   F7 Piano roll   F9 Mixer   Ctrl+Z undo   Ctrl+S save   Z-M / Q-P: play notes", C_DIM, fNorm);
    if (toast[0] && GetTickCount() - toastTime < 2500) {
        int tw = textw(toast, fBold) + 30;
        rrect(W / 2 - tw / 2, H - 70, tw, 34, 12, C_PANEL3, C_ACC);
        textc(W / 2 - tw / 2, H - 70, tw, 34, toast, C_TEXT, fBold);
    }

    if (!in.l && !in.r && !in.m) { gestureUndo = 0; if (active != 60) active = 0; }
    if (active == 60 && !in.l) active = 0;

    {
        static int lastTotal = -1, lastPat = -1, lastCh = -1, lastView = -1, lastNpat = -1, lastNch = -1;
        static const char *VN[] = {"Rack", "PianoRoll", "Playlist", "Mixer", "Pixie", "Library", "NoteEditor"};
        char ctx[200];
        snprintf(ctx, sizeof(ctx), "view=%s pat=%d(%s) ch=%d(%s) active=%d lp=%d rp=%d dbl=%d keys[del=%d bksp=%d ctrl=%d shift=%d] mouse=%d,%d",
                 VN[view % 7], curpat, P.pat[curpat].name, selch, P.nch ? P.ch[selch].name : "-", active, in.lp, in.rp, in.dbl,
                 in.kp[VK_DELETE], in.kp[VK_BACK], ctrl(), shift(), in.mx, in.my);
        if (lastTotal >= 0 && P.npool < lastTotal) act_log("NOTES %d -> %d (lost %d)  %s", lastTotal, P.npool, lastTotal - P.npool, ctx);
        if (lastNpat >= 0 && P.npat != lastNpat) act_log("PATTERNS %d -> %d  %s", lastNpat, P.npat, ctx);
        if (lastNch >= 0 && P.nch != lastNch) act_log("SOUNDS %d -> %d  %s", lastNch, P.nch, ctx);
        if (lastPat >= 0 && curpat != lastPat) {
            act_log("switched pattern %d -> %d  %s", lastPat, curpat, ctx);
            if (view == 1 || view == 4) { char b[80]; snprintf(b, sizeof(b), "Now on pattern: %s", P.pat[curpat].name); setToast(b); }
        }
        if (lastCh >= 0 && selch != lastCh && view == 1) { char b[80]; snprintf(b, sizeof(b), "Piano Roll now showing: %s", P.nch ? P.ch[selch].name : "-"); setToast(b); }
        if (lastView >= 0 && view != lastView) act_log("view %s -> %s  %s", VN[lastView % 7], VN[view % 7], ctx);
        lastTotal = P.npool; lastPat = curpat; lastCh = selch; lastView = view; lastNpat = P.npat; lastNch = P.nch;
    }
    track_history();

    // sync with engine
    EnterCriticalSection(&cs);
    if (memcmp(EP, &P, sizeof(Project))) memcpy(EP, &P, sizeof(Project));
    if (eng->songmode != songmode || eng->curpat != curpat) {
        eng->songmode = songmode; eng->curpat = curpat;
    }
    if (cmdPlay == 1) { if (cmdSeek >= 0) eng->tick = cmdSeek; eng->playing = 1; }
    else if (cmdPlay == 3) {
        eng->playing = 0;
        for (int i = 0; i < MAXVOICES; i++) {
            Voice *v = &eng->v[i];
            if (!v->active) continue;
            if (v->len > v->age) v->len = v->age;
            if (v->ch < P.nch && P.ch[v->ch].type == IT_SAMPLE) v->stage = 9;
        }
    }
    else if (cmdPlay == 2) {
        eng->playing = 0; eng->tick = 0;
        for (int i = 0; i < MAXVOICES; i++) {
            Voice *v = &eng->v[i];
            if (!v->active) continue;
            if (v->len > v->age) v->len = v->age;
            if (v->ch < P.nch && P.ch[v->ch].type == IT_SAMPLE) v->stage = 9;
        }
    }
    if (cmdSeek >= 0 && cmdPlay != 2) eng->tick = cmdSeek;
    cmdPlay = 0; cmdSeek = -1;
    for (int i = 0; i < npq; i++) {
        if (pq[i].on) engine_noteon(eng, pq[i].ch, pq[i].key, pq[i].vel, pq[i].hold ? (int64_t)SR * 30 : SR / 3);
        else engine_noteoff(eng, pq[i].ch, pq[i].key);
    }
    npq = 0;
    playing = eng->playing;
    uiTick = eng->tick;
    for (int m = 0; m < NMIX; m++) { peaks[m][0] = eng->peakL[m]; peaks[m][1] = eng->peakR[m]; }
    LeaveCriticalSection(&cs);
}

// ---------- window ----------
static void make_backbuffer(void) {
    HDC wdc = GetDC(hwnd);
    if (!dc) dc = CreateCompatibleDC(wdc);
    if (bmp) { SelectObject(dc, oldbmp); DeleteObject(bmp); }
    bmp = CreateCompatibleBitmap(wdc, W, H);
    oldbmp = SelectObject(dc, bmp);
    ReleaseDC(hwnd, wdc);
}

static LRESULT CALLBACK wndproc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    if (!hwnd) hwnd = h;
    switch (msg) {
    case WM_SIZE:
        if (LOWORD(lp) > 0 && HIWORD(lp) > 0) { W = LOWORD(lp); H = HIWORD(lp); make_backbuffer(); }
        return 0;
    case WM_GETMINMAXINFO: ((MINMAXINFO *)lp)->ptMinTrackSize = (POINT){1100, 700}; return 0;
    case WM_MOUSEMOVE: in.mx = GET_X_LPARAM(lp); in.my = GET_Y_LPARAM(lp); return 0;
    case WM_LBUTTONDOWN: SetCapture(h); in.l = 1; in.lp = 1; return 0;
    case WM_LBUTTONDBLCLK: SetCapture(h); in.l = 1; in.lp = 1; in.dbl = 1; return 0;
    case WM_LBUTTONUP: ReleaseCapture(); in.l = 0; in.lr = 1; return 0;
    case WM_MBUTTONDOWN: SetCapture(h); in.m = 1; in.mp = 1; return 0;
    case WM_MBUTTONUP: ReleaseCapture(); in.m = 0; return 0;
    case WM_RBUTTONDOWN: SetCapture(h); in.r = 1; in.rp = 1; return 0;
    case WM_RBUTTONUP: ReleaseCapture(); in.r = 0; in.rr = 1; return 0;
    case WM_DROPFILES: {
        HDROP hd = (HDROP)wp;
        if (DragQueryFileW(hd, 0, dropPath, MAX_PATH)) dropPending = 1;
        DragFinish(hd);
        SetForegroundWindow(h);
        return 0;
    }
    case WM_XBUTTONDOWN:
        if (GET_XBUTTON_WPARAM(wp) == XBUTTON1) goBack = 1;
        return TRUE;
    case WM_MOUSEWHEEL: in.wheel += GET_WHEEL_DELTA_WPARAM(wp) / 120.0f; return 0;
    case WM_MOUSEHWHEEL: in.hwheel += GET_WHEEL_DELTA_WPARAM(wp) / 120.0f; return 0;
    case WM_KEYDOWN: case WM_SYSKEYDOWN:
        if (wp < 256) { if (!(lp & (1 << 30))) in.kp[wp] = 1; in.key[wp] = 1; }
        if (wp == VK_F10 || wp == VK_MENU) return 0;
        break;
    case WM_KEYUP: case WM_SYSKEYUP:
        if (wp < 256) in.key[wp] = 0;
        return 0;
    case WM_CHAR:
        if (in.ntyped < 63) in.typed[in.ntyped++] = (char)wp;
        return 0;
    case WM_KILLFOCUS:
        memset(in.key, 0, sizeof(in.key));
        in.l = in.r = in.m = 0;
        return 0;
    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT) { SetCursor(LoadCursor(NULL, IDC_ARROW)); return TRUE; }
        break;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC pdc = BeginPaint(h, &ps);
        BitBlt(pdc, 0, 0, W, H, dc, 0, 0, SRCCOPY);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_CLOSE: running = 0; return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

static HFONT mkfont(int h, int weight, const char *face) {
    return CreateFontA(-h, 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, face);
}

static void update_title(void) {
    static int lastDirty = -1;
    static wchar_t lastFile[MAX_PATH];
    if (lastDirty == dirty && !wcscmp(lastFile, curFile)) return;
    lastDirty = dirty; wcscpy(lastFile, curFile);
    wchar_t t[MAX_PATH + 40];
    const wchar_t *base = curFile[0] ? wcsrchr(curFile, L'\\') : NULL;
    base = base ? base + 1 : (curFile[0] ? curFile : L"Untitled");
    swprintf(t, MAX_PATH + 40, L"Pulse - %ls%ls", base, dirty ? L" *" : L"");
    SetWindowTextW(hwnd, t);
}

int WINAPI wWinMain(HINSTANCE hi, HINSTANCE prev, LPWSTR cmdline, int show) {
    (void)prev; (void)cmdline;
    if (wcsstr(GetCommandLineW(), L"--apply-update")) { run_apply_helper(); return 0; }
    startTime = GetTickCount();
    timeBeginPeriod(1);
    GetModuleFileNameW(NULL, exePath, MAX_PATH);
    swprintf(newPath, MAX_PATH, L"%ls.new", exePath);
    swprintf(oldPath, MAX_PATH, L"%ls.old", exePath);
    DeleteFileW(oldPath);
    DeleteFileW(newPath);

    wchar_t appdata[MAX_PATH];
    if (SHGetFolderPathW(NULL, CSIDL_APPDATA, NULL, 0, appdata) != S_OK) wcscpy(appdata, L".");
    swprintf(dataDir, MAX_PATH, L"%ls\\Pulse", appdata);
    CreateDirectoryW(dataDir, NULL);
    swprintf(sessionPath, MAX_PATH, L"%ls\\session.pulse", dataDir);
    swprintf(sessionPathTxt, MAX_PATH, L"%ls\\session.path", dataDir);

    InitializeCriticalSection(&cs);
    wchar_t bakPath[MAX_PATH];
    swprintf(bakPath, MAX_PATH, L"%ls.bak", sessionPath);
    if (load_from(sessionPath, &P)) act_log("START loaded session: %d notes, %d patterns", P.npool, P.npat);
    else if (load_from(bakPath, &P)) act_log("START session unreadable, loaded BACKUP: %d notes", P.npool);
    else { project_default(&P); act_log("START no session - demo project"); }
    {
        FILE *f = _wfopen(sessionPathTxt, L"rb");
        if (f) { size_t n = fread(curFile, sizeof(wchar_t), MAX_PATH - 1, f); curFile[n] = 0; fclose(f); }
    }
    EP = malloc(sizeof(Project));
    memcpy(EP, &P, sizeof(Project));
    eng = engine_create(EP);

    fSmall = mkfont(12, FW_NORMAL, "Segoe UI");
    fNorm = mkfont(14, FW_NORMAL, "Segoe UI");
    fBold = mkfont(14, FW_SEMIBOLD, "Segoe UI");
    fBig = mkfont(20, FW_BOLD, "Segoe UI");
    fMono = mkfont(22, FW_BOLD, "Consolas");
    fLogo = mkfont(24, FW_HEAVY, "Segoe UI");
    penThick = CreatePen(PS_SOLID, 3, C_ACC);

    WNDCLASSEXW wc = {sizeof(wc)};
    wc.style = CS_DBLCLKS | CS_OWNDC;
    wc.lpfnWndProc = wndproc;
    wc.hInstance = hi;
    wc.hIcon = LoadIconW(hi, MAKEINTRESOURCEW(1));
    wc.hIconSm = wc.hIcon;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.lpszClassName = L"PulseDAW";
    RegisterClassExW(&wc);
    RECT wr = {0, 0, W, H};
    AdjustWindowRect(&wr, WS_OVERLAPPEDWINDOW, FALSE);
    hwnd = CreateWindowExW(0, L"PulseDAW", L"Pulse", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
                           wr.right - wr.left, wr.bottom - wr.top, NULL, NULL, hi, NULL);
    make_backbuffer();
    DragAcceptFiles(hwnd, TRUE);
    ShowWindow(hwnd, (show == SW_SHOWMINIMIZED || show == SW_MINIMIZE || show == SW_SHOWMINNOACTIVE) ? show : SW_SHOWMAXIMIZED);

    audioThread = CreateThread(NULL, 0, audio_thread, NULL, 0, NULL);
    CreateThread(NULL, 0, upd_thread, NULL, 0, NULL);

    DWORD lastAuto = GetTickCount();
    while (running) {
        MSG m;
        while (PeekMessageW(&m, NULL, 0, 0, PM_REMOVE)) {
            if (m.message == WM_QUIT) running = 0;
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
        if (!running) break;
        DWORD t0 = GetTickCount();
        frame();
        HDC wdc = GetDC(hwnd);
        BitBlt(wdc, 0, 0, W, H, dc, 0, 0, SRCCOPY);
        ReleaseDC(hwnd, wdc);
        update_title();
        in.lp = in.lr = in.rp = in.rr = in.dbl = in.mp = 0;
        in.wheel = 0; in.hwheel = 0; in.ntyped = 0;
        memset(in.kp, 0, sizeof(in.kp));

        if (updState == 3 && !userEdited && GetTickCount() - startTime < 20000) apply_update_and_restart();
        if (autosaveDirty && GetTickCount() - lastAuto > 30000) { autosave(); lastAuto = GetTickCount(); }
        static DWORD lastBk = 0;
        if (!lastBk) lastBk = GetTickCount();
        if (backupDirty && GetTickCount() - lastBk > 60000) { backup_now(); lastBk = GetTickCount(); }

        DWORD el = GetTickCount() - t0;
        if (el < 15) Sleep(15 - el);
    }
    if (!noFinalSave) { autosave(); if (backupDirty) backup_now(); }
    if (updState == 3 && !launch_helper(0)) swap_in_update();
    WaitForSingleObject(audioThread, 500);
    DestroyWindow(hwnd);
    timeEndPeriod(1);
    return 0;
}
