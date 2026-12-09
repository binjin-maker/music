#include "engine.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

const PresetInfo PRESETS[] = {
    {"Kick", IT_KICK}, {"Snare", IT_SNARE}, {"Clap", IT_CLAP}, {"Hat", IT_HAT},
    {"Open Hat", IT_OHAT}, {"Tom", IT_TOM}, {"808", IT_808}, {"Bass", IT_SYNTH},
    {"Lead", IT_SYNTH}, {"Pad", IT_SYNTH}, {"Pluck", IT_SYNTH}, {"Keys", IT_SYNTH},
    {"Supersaw", IT_SYNTH}, {"Sub", IT_SYNTH}, {"Goat Pluck", IT_SYNTH},
};
const int NPRESETS = sizeof(PRESETS) / sizeof(PRESETS[0]);

static float clampf(float v, float a, float b) { return v < a ? a : v > b ? b : v; }

void notes_reindex(Project *p) {
    int o = 0;
    for (int k = 0; k < MAXPAT; k++)
        for (int c = 0; c < MAXCH; c++) { p->noff[k][c] = o; o += p->ncount[k][c]; }
    p->npool = o;
}

int note_insert(Project *p, int k, int c, uint32_t start, uint32_t len, int key, int vel) {
    if (p->npool >= MAXPOOL) return -1;
    int pos = p->noff[k][c] + p->ncount[k][c];
    memmove(&p->pool[pos + 1], &p->pool[pos], (p->npool - pos) * sizeof(Note));
    Note *n = &p->pool[pos];
    memset(n, 0, sizeof(*n));
    n->start = start; n->len = len < 1 ? 1 : len; n->key = key; n->vel = vel;
    p->ncount[k][c]++;
    notes_reindex(p);
    return p->ncount[k][c] - 1;
}

void note_remove(Project *p, int k, int c, int i) {
    if (i < 0 || i >= p->ncount[k][c]) return;
    int pos = p->noff[k][c] + i;
    memmove(&p->pool[pos], &p->pool[pos + 1], (p->npool - pos - 1) * sizeof(Note));
    p->ncount[k][c]--;
    notes_reindex(p);
}

void notes_clear(Project *p, int k, int c) {
    int n = p->ncount[k][c];
    if (!n) return;
    int pos = p->noff[k][c];
    memmove(&p->pool[pos], &p->pool[pos + n], (p->npool - pos - n) * sizeof(Note));
    p->ncount[k][c] = 0;
    notes_reindex(p);
}

int notes_copy(Project *p, int dk, int dc, int sk, int sc) {
    int n = p->ncount[sk][sc];
    Note *tmp = malloc(sizeof(Note) * (n + 1));
    memcpy(tmp, pnotes(p, sk, sc), sizeof(Note) * n);
    notes_clear(p, dk, dc);
    int ok = 1;
    for (int i = 0; i < n; i++)
        if (note_insert(p, dk, dc, tmp[i].start, tmp[i].len, tmp[i].key, tmp[i].vel) < 0) { ok = 0; break; }
    free(tmp);
    return ok;
}

void chan_preset(Channel *c, int pr) {
    int col = c->color, mix = c->mix;
    char nm[24]; strcpy(nm, c->name);
    memset(c, 0, sizeof(*c));
    c->color = col; c->mix = mix;
    strcpy(c->name, nm[0] ? nm : PRESETS[pr].name);
    c->type = PRESETS[pr].type;
    c->vol = 0.8f; c->pan = 0; c->wave = W_SAW; c->oct = 0; c->detune = 0.1f; c->unison = 1; c->sub = 0;
    c->a = 0.002f; c->d = 0.3f; c->s = 0.7f; c->r = 0.15f;
    c->cutoff = 0.75f; c->reso = 0.2f; c->envamt = 0.3f; c->fdecay = 0.3f;
    c->tune = 0.5f; c->decay = 0.5f; c->tone = 0.5f;
    switch (pr) {
    case 0: c->tune = 0.45f; c->decay = 0.4f; c->tone = 0.4f; break;
    case 1: c->tune = 0.5f; c->decay = 0.35f; c->tone = 0.45f; c->vol = 0.7f; break;
    case 2: c->decay = 0.45f; c->vol = 0.7f; break;
    case 3: c->decay = 0.25f; c->tone = 0.6f; c->vol = 0.45f; break;
    case 4: c->decay = 0.55f; c->tone = 0.6f; c->vol = 0.4f; break;
    case 5: c->tune = 0.5f; c->decay = 0.45f; break;
    case 6: c->tune = 0.5f; c->decay = 0.7f; c->tone = 0.3f; c->vol = 0.85f; break;
    case 7: c->wave = W_SAW; c->oct = -1; c->cutoff = 0.45f; c->reso = 0.35f; c->envamt = 0.45f; c->fdecay = 0.2f;
            c->s = 0.8f; c->r = 0.08f; c->sub = 0.6f; break;
    case 8: c->wave = W_SQUARE; c->unison = 2; c->detune = 0.15f; c->cutoff = 0.7f; c->reso = 0.25f; c->envamt = 0.2f; c->r = 0.2f; c->vol = 0.55f; break;
    case 9: c->wave = W_SAW; c->unison = 3; c->detune = 0.25f; c->a = 0.6f; c->d = 1.0f; c->s = 0.8f; c->r = 1.2f;
            c->cutoff = 0.55f; c->reso = 0.1f; c->envamt = 0.1f; c->fdecay = 1.0f; c->vol = 0.45f; break;
    case 10: c->wave = W_SAW; c->a = 0.001f; c->d = 0.25f; c->s = 0.0f; c->r = 0.2f; c->cutoff = 0.4f; c->envamt = 0.7f;
             c->fdecay = 0.15f; c->reso = 0.3f; c->vol = 0.6f; break;
    case 11: c->wave = W_TRI; c->sub = 0.3f; c->a = 0.003f; c->d = 0.8f; c->s = 0.3f; c->r = 0.3f; c->cutoff = 0.8f; c->envamt = 0.2f; c->vol = 0.6f; break;
    case 12: c->wave = W_SAW; c->unison = 3; c->detune = 0.45f; c->cutoff = 0.85f; c->reso = 0.1f; c->envamt = 0.1f; c->s = 0.85f; c->r = 0.3f; c->vol = 0.45f; break;
    case 13: c->wave = W_SINE; c->oct = -1; c->a = 0.003f; c->s = 1.0f; c->r = 0.1f; c->cutoff = 1.0f; c->envamt = 0; c->vol = 0.8f; break;
    case 14: c->wave = W_SQUARE; c->oct = 1; c->unison = 2; c->detune = 0.12f; c->sub = 0.25f;
             c->a = 0.001f; c->d = 0.16f; c->s = 0.0f; c->r = 0.09f;
             c->cutoff = 0.42f; c->reso = 0.5f; c->envamt = 0.85f; c->fdecay = 0.07f;
             c->spare[6] = 0.5f; c->vol = 0.6f; break;
    }
}

static const int PALETTE[] = {
    0x4FC3F7, 0xFF8A65, 0xBA68C8, 0x81C784, 0xFFD54F, 0xF06292, 0x4DB6AC, 0x9575CD,
    0xE57373, 0xAED581, 0x64B5F6, 0xFFB74D,
};

int channel_add(Project *p, int preset) {
    if (p->nch >= MAXCH) return -1;
    int i = p->nch++;
    Channel *c = &p->ch[i];
    memset(c, 0, sizeof(*c));
    c->color = PALETTE[i % 12];
    c->mix = (i % 8) + 1;
    chan_preset(c, preset);
    for (int k = 0; k < MAXPAT; k++) notes_clear(p, k, i);
    return i;
}

void channel_delete(Project *p, int idx) {
    if (idx < 0 || idx >= p->nch) return;
    for (int k = 0; k < MAXPAT; k++) notes_clear(p, k, idx);
    for (int i = idx; i < MAXCH - 1; i++) {
        if (i < p->nch - 1) p->ch[i] = p->ch[i + 1];
        for (int k = 0; k < MAXPAT; k++) p->ncount[k][i] = p->ncount[k][i + 1];
    }
    for (int k = 0; k < MAXPAT; k++) p->ncount[k][MAXCH - 1] = 0;
    p->nch--;
    notes_reindex(p);
}

int pattern_new(Project *p) {
    if (p->npat >= MAXPAT) return -1;
    int i = p->npat++;
    memset(&p->pat[i], 0, sizeof(Pattern));
    for (int c = 0; c < MAXCH; c++) notes_clear(p, i, c);
    snprintf(p->pat[i].name, 24, "Pattern %d", i + 1);
    p->pat[i].bars = 1;
    return i;
}

void pattern_delete(Project *p, int k) {
    if (k < 0 || k >= p->npat) return;
    for (int c = 0; c < MAXCH; c++) notes_clear(p, k, c);
    for (int i = k; i < MAXPAT - 1; i++) {
        p->pat[i] = p->pat[i + 1];
        memcpy(p->ncount[i], p->ncount[i + 1], sizeof(p->ncount[i]));
    }
    memset(&p->pat[MAXPAT - 1], 0, sizeof(Pattern));
    memset(p->ncount[MAXPAT - 1], 0, sizeof(p->ncount[0]));
    p->npat--;
    for (int i = 0; i < p->nclips; i++) {
        if (p->clips[i].pat == k) { p->clips[i--] = p->clips[--p->nclips]; continue; }
        if (p->clips[i].pat > k) p->clips[i].pat--;
    }
    notes_reindex(p);
    if (p->npat == 0) pattern_new(p);
}

void project_empty(Project *p) {
    memset(p, 0, sizeof(*p));
    p->magic = PROJ_MAGIC; p->version = PROJ_VERSION;
    p->bpm = 128; p->swing = 0; p->revsize = 0.6f;
    for (int i = 0; i < NMIX; i++) {
        Insert *m = &p->mix[i];
        if (i == 0) strcpy(m->name, "Master"); else snprintf(m->name, 16, "Insert %d", i);
        m->vol = 0.8f; m->pan = 0; m->lp = 1; m->delay = 0; m->reverb = 0;
    }
    for (int t = 0; t < PLTRACKS; t++) snprintf(p->trackname[t], 16, "Track %d", t + 1);
    pattern_new(p);
}

static Project *dp;
static int dk;
static void addn(Pattern *pt, int ch, int start, int len, int key, int vel) {
    (void)pt;
    note_insert(dp, dk, ch, start, len, key, vel);
}

void project_default(Project *p) {
    project_empty(p);
    int kick = channel_add(p, 0), clap = channel_add(p, 2), hat = channel_add(p, 3),
        ohat = channel_add(p, 4), bass = channel_add(p, 7), pad = channel_add(p, 9), lead = channel_add(p, 10);
    p->mix[p->ch[pad].mix].reverb = 0.5f;
    p->mix[p->ch[lead].mix].delay = 0.3f;
    p->mix[p->ch[lead].mix].reverb = 0.3f;
    p->mix[p->ch[clap].mix].reverb = 0.2f;

    dp = p; dk = 0;
    Pattern *a = &p->pat[0];
    strcpy(a->name, "Beat");
    for (int s = 0; s < 16; s += 4) addn(a, kick, s * TPS, TPS, 60, 110);
    addn(a, clap, 4 * TPS, TPS, 60, 100); addn(a, clap, 12 * TPS, TPS, 60, 100);
    for (int s = 0; s < 16; s++) if (s % 4 != 2) addn(a, hat, s * TPS, TPS, 60, s % 2 ? 70 : 95);
    for (int s = 2; s < 16; s += 4) addn(a, ohat, s * TPS, TPS, 60, 85);

    int pb = pattern_new(p);
    dk = pb;
    Pattern *b = &p->pat[pb];
    strcpy(b->name, "Bassline"); b->bars = 2;
    int bl[] = {45, 45, 57, 45, 48, 48, 60, 48, 43, 43, 55, 43, 41, 41, 53, 43};
    for (int i = 0; i < 16; i++) addn(b, bass, i * 2 * TPS + TPS, TPS * 2 - 1, bl[i], i % 4 == 2 ? 120 : 95);

    int pc = pattern_new(p);
    dk = pc;
    Pattern *c = &p->pat[pc];
    strcpy(c->name, "Chords"); c->bars = 2;
    int ch1[4][3] = {{57, 60, 64}, {60, 64, 67}, {55, 59, 62}, {53, 57, 60}};
    for (int i = 0; i < 4; i++) for (int k = 0; k < 3; k++) addn(c, pad, i * 32, 30, ch1[i][k], 80);
    int mel[] = {76, 74, 72, 74, 79, 76, 74, 72};
    for (int i = 0; i < 8; i++) addn(c, lead, i * 16 + (i % 2 ? 8 : 0), 6, mel[i], 90);

    int x = 0;
    p->clips[x++] = (Clip){0, 0, 0, 0}; p->clips[x++] = (Clip){0, 0, 1, 0};
    for (int bar = 2; bar < 10; bar++) p->clips[x++] = (Clip){0, 0, bar, 0};
    for (int bar = 2; bar < 10; bar += 2) p->clips[x++] = (Clip){1, 1, bar, 0};
    for (int bar = 4; bar < 10; bar += 2) p->clips[x++] = (Clip){2, 2, bar, 0};
    p->clips[x++] = (Clip){2, 2, 0, 0};
    p->nclips = x;
}

void project_sanitize(Project *p) {
    if (p->nch < 0 || p->nch > MAXCH) p->nch = 0;
    if (p->npat < 1 || p->npat > MAXPAT) { p->npat = 1; p->pat[0].bars = 1; }
    if (p->nclips < 0 || p->nclips > MAXCLIPS) p->nclips = 0;
    if (p->bpm < 20 || p->bpm > 400) p->bpm = 128;
    for (int k = 0; k < MAXPAT; k++) {
        Pattern *pt = &p->pat[k];
        pt->name[23] = 0;
        if (pt->bars < 1 || pt->bars > MAXBARS) pt->bars = 1;
    }
    long tot = 0;
    for (int k = 0; k < MAXPAT; k++)
        for (int c = 0; c < MAXCH; c++) {
            if (p->ncount[k][c] < 0 || p->ncount[k][c] > MAXPOOL) p->ncount[k][c] = 0;
            tot += p->ncount[k][c];
        }
    if (tot > MAXPOOL) memset(p->ncount, 0, sizeof(p->ncount));
    notes_reindex(p);
    for (int i = 0; i < p->npool; i++) { if (p->pool[i].key > 127) p->pool[i].key = 60; if (p->pool[i].len < 1) p->pool[i].len = 1; }
    for (int c = 0; c < MAXCH; c++) {
        p->ch[c].name[23] = 0;
        if (p->ch[c].mix < 0 || p->ch[c].mix >= NMIX) p->ch[c].mix = 0;
        if (p->ch[c].unison < 1 || p->ch[c].unison > 3) p->ch[c].unison = 1;
    }
    for (int i = 0; i < p->nclips; i++) {
        Clip *cl = &p->clips[i];
        if (cl->pat < 0 || cl->pat >= p->npat || cl->track < 0 || cl->track >= PLTRACKS || cl->bar < 0) { p->clips[i--] = p->clips[--p->nclips]; }
    }
    for (int i = 0; i < NMIX; i++) p->mix[i].name[15] = 0;
    for (int i = 0; i < MAXSMP; i++) { p->smp[i].file[47] = 0; p->smp[i].name[39] = 0; if (p->smp[i].frames < 0) p->smp[i].frames = 0; }
    if (p->naclips < 0 || p->naclips > MAXACLIPS) p->naclips = 0;
    for (int i = 0; i < p->naclips; i++) {
        AudioClip *a = &p->aclips[i];
        if (a->smp < 0 || a->smp >= MAXSMP || a->track < 0 || a->track >= PLTRACKS || a->len <= 0 || a->srcOff < 0 || a->start < 0 || !p->smp[a->smp].file[0]) {
            p->aclips[i--] = p->aclips[--p->naclips]; continue;
        }
        if (a->pitch < -24 || a->pitch > 24) a->pitch = 0;
    }
    for (int t = 0; t < PLTRACKS; t++) p->trackname[t][15] = 0;
}

int song_len_ticks(const Project *p) {
    int end = 0;
    for (int i = 0; i < p->naclips; i++) {
        int e = (int)ceil(p->aclips[i].start + aclip_ticks(p, &p->aclips[i]));
        if (e > end) end = e;
    }
    for (int i = 0; i < p->nclips; i++) {
        const Clip *c = &p->clips[i];
        int e = (c->bar + p->pat[c->pat].bars) * TPB;
        if (e > end) end = e;
    }
    return end;
}

Engine *engine_create(Project *p) {
    Engine *e = calloc(1, sizeof(Engine));
    e->p = p;
    e->dlen = SR * 2;
    for (int i = 0; i < NMIX; i++) {
        e->dl[i] = calloc(e->dlen, sizeof(float));
        e->dr[i] = calloc(e->dlen, sizeof(float));
    }
    static const int cl[4] = {1116, 1188, 1277, 1356};
    for (int i = 0; i < 8; i++) e->combLen[i] = cl[i % 4] + (i >= 4 ? 23 : 0);
    static const int al[2] = {556, 441};
    for (int i = 0; i < 4; i++) e->apLen[i] = al[i % 2] + (i >= 2 ? 23 : 0);
    e->rng = 0x12345678;
    return e;
}

void engine_free(Engine *e) {
    if (!e) return;
    for (int i = 0; i < NMIX; i++) { free(e->dl[i]); free(e->dr[i]); }
    free(e);
}

static inline float frand(uint32_t *s) {
    *s ^= *s << 13; *s ^= *s >> 17; *s ^= *s << 5;
    return (float)(*s & 0xFFFFFF) / 8388608.0f - 1.0f;
}

static double spt(const Project *p) { return SR * 60.0 / (p->bpm * 16.0); }
double samples_per_tick(const Project *p) { return spt(p); }
double aclip_ticks(const Project *p, const AudioClip *a) {
    double rate = pow(2.0, a->pitch / 12.0);
    return a->len / rate / spt(p);
}

static Voice *alloc_voice(Engine *e) {
    Voice *best = NULL;
    for (int i = 0; i < MAXVOICES; i++) if (!e->v[i].active) return &e->v[i];
    for (int i = 0; i < MAXVOICES; i++) if (!best || e->v[i].order < best->order) best = &e->v[i];
    return best;
}

void engine_noteon(Engine *e, int ch, int key, int vel, int64_t lenSamples) {
    if (ch < 0 || ch >= e->p->nch) return;
    Channel *c = &e->p->ch[ch];
    if (c->type != IT_SYNTH) {
        for (int i = 0; i < MAXVOICES; i++) {
            Voice *o = &e->v[i];
            if (o->active && o->ch == ch && (c->type == IT_808 || c->type == IT_KICK)) { o->released = 1; o->stage = 9; }
            if (o->active && o->ch == ch && c->type == IT_OHAT) { o->released = 1; o->stage = 9; }
        }
        for (int i = 0; i < e->p->nch; i++)
            if (c->type == IT_HAT && e->p->ch[i].type == IT_OHAT)
                for (int k = 0; k < MAXVOICES; k++) if (e->v[k].active && e->v[k].ch == i) { e->v[k].released = 1; e->v[k].stage = 9; }
    }
    Voice *v = alloc_voice(e);
    memset(v, 0, sizeof(*v));
    v->active = 1; v->ch = ch; v->key = key;
    v->vel = vel / 127.0f;
    v->len = lenSamples < 1 ? 1 : lenSamples;
    v->order = ++e->vorder;
    v->seed = 0x9E3779B9u * (uint32_t)(e->vorder + 1);
    v->freq = 440.0f * powf(2.0f, (key - 69 + c->oct * 12) / 12.0f);
    for (int i = 0; i < 4; i++) v->ph[i] = (c->type == IT_SYNTH) ? (frand(&v->seed) * 0.5f + 0.5f) : 0;
    v->env = 0;
}

void engine_noteoff(Engine *e, int ch, int key) {
    for (int i = 0; i < MAXVOICES; i++) {
        Voice *v = &e->v[i];
        if (v->active && v->ch == ch && v->key == key && v->len > v->age) v->len = v->age;
    }
}

void engine_allstop(Engine *e) {
    for (int i = 0; i < MAXVOICES; i++) e->v[i].active = 0;
}

double engine_loop_len(Engine *e) {
    Project *p = e->p;
    if (e->songmode) {
        int l = song_len_ticks(p);
        return l > 0 ? l : TPB;
    }
    int cp = e->curpat < p->npat ? e->curpat : 0;
    return p->pat[cp].bars * TPB;
}

static double swung(const Project *p, uint32_t start) {
    double s = start;
    if (p->swing > 0 && (start % (2 * TPS)) == TPS) s += p->swing * TPS * 0.66;
    return s;
}

static void trig_pattern(Engine *e, int pat, double base, double a, double b, double sp) {
    Project *p = e->p;
    Pattern *pt = &p->pat[pat];
    int plen = pt->bars * TPB;
    for (int c = 0; c < p->nch; c++) {
        if (p->ch[c].mute) continue;
        Note *ns = pnotes(p, pat, c);
        for (int i = 0; i < p->ncount[pat][c]; i++) {
            Note *n = &ns[i];
            if (n->start >= plen) continue;
            double s = base + swung(p, n->start);
            if (s >= a && s < b) engine_noteon(e, c, n->key, n->vel, (int64_t)(n->len * sp));
        }
    }
}

static void scan(Engine *e, double a, double b, double sp) {
    Project *p = e->p;
    if (e->songmode) {
        for (int i = 0; i < p->nclips; i++) {
            Clip *cl = &p->clips[i];
            if (p->trackmute[cl->track]) continue;
            double base = cl->bar * TPB, end = base + p->pat[cl->pat].bars * TPB + TPS;
            if (end <= a || base >= b) continue;
            trig_pattern(e, cl->pat, base, a, b, sp);
        }
    } else {
        trig_pattern(e, e->curpat, 0, a, b, sp);
    }
    if (p->metronome) {
        int beatA = (int)ceil(a / 16.0), beatB = (int)ceil(b / 16.0);
        if (beatB > beatA) {
            e->metroEnv = 0.5f;
            e->metroF = ((beatA * 16) % TPB == 0) ? 1760.0f : 1320.0f;
        }
    }
}

static inline float blep(float t, float dt) {
    if (t < dt) { t /= dt; return t + t - t * t - 1.0f; }
    if (t > 1.0f - dt) { t = (t - 1.0f) / dt; return t * t + t + t + 1.0f; }
    return 0;
}

static inline float osc(int wave, float ph, float dt, uint32_t *seed) {
    switch (wave) {
    case W_SAW: return 2.0f * ph - 1.0f - blep(ph, dt);
    case W_SQUARE: {
        float v = ph < 0.5f ? 1.0f : -1.0f;
        float p2 = ph + 0.5f; if (p2 >= 1) p2 -= 1;
        return v + blep(ph, dt) - blep(p2, dt);
    }
    case W_TRI: return 4.0f * fabsf(ph - 0.5f) - 1.0f;
    case W_SINE: return sinf(2.0f * (float)M_PI * ph);
    default: return frand(seed);
    }
}

static inline float svf(float x, float fc, float reso, float *ic1, float *ic2) {
    if (fc > 18000) fc = 18000;
    if (fc < 20) fc = 20;
    float g = tanf((float)M_PI * fc / SR);
    float k = 2.0f - 1.95f * reso;
    float a1 = 1.0f / (1.0f + g * (g + k)), a2 = g * a1, a3 = g * a2;
    float v3 = x - *ic2;
    float v1 = a1 * *ic1 + a2 * v3;
    float v2 = *ic2 + a2 * *ic1 + a3 * v3;
    *ic1 = 2 * v1 - *ic1; *ic2 = 2 * v2 - *ic2;
    return v2;
}

static inline float svf_bp(float x, float fc, float reso, float *ic1, float *ic2) {
    float g = tanf((float)M_PI * fc / SR);
    float k = 2.0f - 1.95f * reso;
    float a1 = 1.0f / (1.0f + g * (g + k)), a2 = g * a1, a3 = g * a2;
    float v3 = x - *ic2;
    float v1 = a1 * *ic1 + a2 * v3;
    float v2 = *ic2 + a2 * *ic1 + a3 * v3;
    *ic1 = 2 * v1 - *ic1; *ic2 = 2 * v2 - *ic2;
    return v1;
}

static float env_coef(float secs) { return expf(-1.0f / (secs * SR * 0.25f + 1.0f)); }

static float render_voice(Voice *v, Channel *c) {
    float t = (float)v->age / SR;
    float out = 0;
    float ratio = powf(2.0f, (v->key - 60) / 12.0f);
    int released = v->age >= v->len || v->stage == 9;
    if (v->stage == 9) {
        v->env *= 0.995f;
        if (v->env < 0.001f) { v->active = 0; return 0; }
    }
    switch (c->type) {
    case IT_SYNTH: {
        if (released && v->stage < 3) v->stage = 3;
        if (v->stage == 0) { v->env += 1.0f / (c->a * SR + 1.0f); if (v->env >= 1) { v->env = 1; v->stage = 1; } }
        else if (v->stage == 1) { float k = env_coef(c->d + 0.005f); v->env = c->s + (v->env - c->s) * k; }
        else if (v->stage == 3) { v->env *= env_coef(c->r + 0.005f); if (v->env < 0.0003f) { v->active = 0; return 0; } }
        int n = c->unison;
        float s = 0;
        float blip = c->spare[6] > 0.001f ? powf(2.0f, c->spare[6] * 24.0f * expf(-t / 0.012f) / 12.0f) : 1.0f;
        for (int u = 0; u < n; u++) {
            float det = n == 1 ? 0 : (u - (n - 1) * 0.5f) * c->detune * 0.06f;
            float f = v->freq * (1.0f + det) * blip;
            float dt = f / SR;
            s += osc(c->wave, v->ph[u], dt, &v->seed);
            v->ph[u] += dt; if (v->ph[u] >= 1) v->ph[u] -= 1;
        }
        s /= sqrtf((float)n);
        if (c->sub > 0) {
            s += c->sub * sinf(2.0f * (float)M_PI * v->ph[3]);
            v->ph[3] += v->freq * blip * 0.5f / SR; if (v->ph[3] >= 1) v->ph[3] -= 1;
        }
        float fenv = expf(-t / (c->fdecay * 1.5f + 0.01f));
        float fc = 20.0f * powf(900.0f, c->cutoff) * powf(2.0f, c->envamt * fenv * 6.0f);
        s = svf(s, fc, c->reso, &v->ic1, &v->ic2);
        out = s * v->env * 0.5f;
        break;
    }
    case IT_KICK: case IT_808: {
        float base = (c->type == IT_KICK ? 35.0f + c->tune * 40.0f : 30.0f + c->tune * 50.0f) * ratio;
        float pe = expf(-t / 0.035f);
        float f = base * (1.0f + (c->type == IT_KICK ? 3.5f : 2.0f) * pe);
        v->ph[0] += f / SR; if (v->ph[0] >= 1) v->ph[0] -= 1;
        float dec = c->type == IT_KICK ? 0.08f + c->decay * 0.6f : 0.2f + c->decay * 2.5f;
        float amp = expf(-t / dec);
        float s = sinf(2.0f * (float)M_PI * v->ph[0]);
        float click = frand(&v->seed) * expf(-t / 0.0015f) * c->tone * 0.6f;
        s = s * amp + click;
        float drive = 1.0f + c->tone * (c->type == IT_808 ? 4.0f : 1.5f);
        s = tanhf(s * drive) / tanhf(drive) * 0.95f;
        if (v->stage != 9) v->env = 1;
        out = s * v->env;
        if (amp < 0.0005f) v->active = 0;
        break;
    }
    case IT_SNARE: {
        float f = (150.0f + c->tune * 120.0f) * ratio;
        v->ph[0] += f / SR; if (v->ph[0] >= 1) v->ph[0] -= 1;
        float tone = sinf(2.0f * (float)M_PI * v->ph[0]) * expf(-t / 0.035f);
        float nz = frand(&v->seed);
        v->hp += 0.25f * (nz - v->hp);
        float n2 = nz - v->hp;
        float dec = 0.05f + c->decay * 0.3f;
        float namp = expf(-t / dec);
        float s = tone * (1.0f - c->tone) * 0.9f + n2 * namp * (0.3f + c->tone) * 0.9f;
        if (v->stage != 9) v->env = 1;
        out = s * v->env;
        if (namp < 0.0005f && t > 0.2f) v->active = 0;
        break;
    }
    case IT_HAT: case IT_OHAT: {
        static const float hr[6] = {205.3f, 304.4f, 369.6f, 522.7f, 540.0f, 800.0f};
        float m = 0;
        float tr = (0.7f + c->tune * 0.6f) * ratio;
        for (int i = 0; i < 4; i++) {
            v->ph[i] += hr[i] * tr * 1.7f / SR; if (v->ph[i] >= 1) v->ph[i] -= 1;
            m += v->ph[i] < 0.5f ? 1.0f : -1.0f;
        }
        float nz = frand(&v->seed);
        float x = m * 0.15f * (1.0f - c->tone) + nz * (0.3f + c->tone * 0.5f);
        float h = svf_bp(x, 8000.0f + c->tone * 3000.0f, 0.4f, &v->ic1, &v->ic2);
        float dec = c->type == IT_HAT ? 0.015f + c->decay * 0.08f : 0.08f + c->decay * 0.6f;
        float amp = expf(-t / dec);
        if (v->stage != 9) v->env = 1;
        out = h * amp * v->env * 1.4f;
        if (amp < 0.0005f) v->active = 0;
        break;
    }
    case IT_CLAP: {
        float nz = frand(&v->seed);
        float bp = svf_bp(nz, 1100.0f + c->tune * 1200.0f, 0.5f, &v->ic1, &v->ic2);
        float e1 = 0;
        for (int i = 0; i < 3; i++) { float tt = t - i * 0.011f; if (tt >= 0) e1 += expf(-tt / 0.005f) * (tt < 0.011f ? 1 : 0); }
        float tail = t > 0.022f ? expf(-(t - 0.022f) / (0.05f + c->decay * 0.3f)) : 0;
        float amp = e1 + tail * 0.8f;
        if (v->stage != 9) v->env = 1;
        out = bp * amp * v->env * 1.6f;
        if (t > 0.05f && tail < 0.0005f) v->active = 0;
        break;
    }
    case IT_TOM: {
        float f = (80.0f + c->tune * 160.0f) * ratio * (1.0f + 0.6f * expf(-t / 0.06f));
        v->ph[0] += f / SR; if (v->ph[0] >= 1) v->ph[0] -= 1;
        float amp = expf(-t / (0.08f + c->decay * 0.6f));
        float s = sinf(2.0f * (float)M_PI * v->ph[0]) * amp + frand(&v->seed) * expf(-t / 0.004f) * c->tone * 0.3f;
        if (v->stage != 9) v->env = 1;
        out = s * v->env;
        if (amp < 0.0005f) v->active = 0;
        break;
    }
    }
    v->age++;
    return out * v->vel;
}

#define BLK 64

void engine_render(Engine *e, float *out, int frames) {
    Project *p = e->p;
    static float bufL[NMIX][BLK], bufR[NMIX][BLK];
    int done = 0;
    while (done < frames) {
        int n = frames - done; if (n > BLK) n = BLK;
        double sp = spt(p);
        double tb = e->tick;
        if (e->playing) {
            double L = engine_loop_len(e);
            if (e->tick >= L) e->tick = fmod(e->tick, L);
            double a = e->tick, b = a + n / sp;
            if (b > L) { scan(e, a, L, sp); scan(e, 0, b - L, sp); b -= L; }
            else scan(e, a, b, sp);
            e->tick = b;
        }
        memset(bufL, 0, sizeof(bufL)); memset(bufR, 0, sizeof(bufR));
        for (int vi = 0; vi < MAXVOICES; vi++) {
            Voice *v = &e->v[vi];
            if (!v->active) continue;
            if (v->ch >= p->nch) { v->active = 0; continue; }
            Channel *c = &p->ch[v->ch];
            int m = c->mix;
            float gl = c->vol * (c->pan > 0 ? 1.0f - c->pan : 1.0f);
            float gr = c->vol * (c->pan < 0 ? 1.0f + c->pan : 1.0f);
            if (c->type == IT_SAMPLE) {
                int slot = (int)c->spare[3] - 1;
                const short *d = (slot >= 0 && slot < MAXSMP) ? e->sdata[slot] : NULL;
                int N = d ? e->sframes[slot] : 0;
                if (!d || N < 2) { v->active = 0; continue; }
                float rate = powf(2.0f, (v->key - 60 + (c->tune - 0.5f) * 48.0f) / 12.0f);
                int hold = c->spare[4] > 0.5f;
                for (int i = 0; i < n; i++) {
                    int rel = v->stage == 9 || (hold && v->age >= v->len);
                    if (rel) { v->env *= 0.9985f; if (v->env < 0.001f) { v->active = 0; break; } }
                    else { v->env += 0.02f; if (v->env > 1) v->env = 1; }
                    int j = (int)v->spos;
                    if (j + 1 >= N) { v->active = 0; break; }
                    float f = (float)(v->spos - j);
                    float l = (d[2 * j] * (1 - f) + d[2 * j + 2] * f) / 32768.0f;
                    float r = (d[2 * j + 1] * (1 - f) + d[2 * j + 3] * f) / 32768.0f;
                    float g = v->env * v->vel;
                    bufL[m][i] += l * g * gl; bufR[m][i] += r * g * gr;
                    v->spos += rate;
                    v->age++;
                }
                continue;
            }
            for (int i = 0; i < n && v->active; i++) {
                float s = render_voice(v, c);
                bufL[m][i] += s * gl; bufR[m][i] += s * gr;
            }
        }
        if (e->playing && e->songmode) {
            for (int ai = 0; ai < p->naclips; ai++) {
                AudioClip *a = &p->aclips[ai];
                if (p->trackmute[a->track]) continue;
                const short *d = e->sdata[a->smp];
                int N = e->sframes[a->smp];
                if (!d || N < 2) continue;
                double rate = pow(2.0, a->pitch / 12.0);
                double outLen = a->len / rate;
                double p0 = (tb - a->start) * sp;
                if (p0 + n <= 0 || p0 >= outLen) continue;
                double fi = a->fadeIn * SR, fo = a->fadeOut * SR;
                for (int i = 0; i < n; i++) {
                    double pp = p0 + i;
                    if (pp < 0 || pp >= outLen) continue;
                    double src = a->reverse ? a->srcOff + a->len - 1 - pp * rate : a->srcOff + pp * rate;
                    int j = (int)src;
                    if (j < 0 || j + 1 >= N) continue;
                    float f = (float)(src - j);
                    float g = a->gain;
                    if (fi > 1 && pp < fi) g *= (float)(pp / fi);
                    if (fo > 1 && outLen - pp < fo) g *= (float)((outLen - pp) / fo);
                    bufL[0][i] += (d[2 * j] * (1 - f) + d[2 * j + 2] * f) / 32768.0f * g;
                    bufR[0][i] += (d[2 * j + 1] * (1 - f) + d[2 * j + 3] * f) / 32768.0f * g;
                }
            }
        }
        if (e->pvOn && e->pvData) {
            for (int i = 0; i < n; i++) {
                int j = (int)e->pvPos;
                if (j >= e->pvEnd || j >= e->pvFrames) { e->pvOn = 0; break; }
                bufL[0][i] += e->pvData[2 * j] / 32768.0f;
                bufR[0][i] += e->pvData[2 * j + 1] / 32768.0f;
                e->pvPos += 1;
            }
        }
        int anySolo = 0;
        for (int m = 1; m < NMIX; m++) if (p->mix[m].solo) anySolo = 1;
        float revIn[BLK] = {0};
        float mL[BLK] = {0}, mR[BLK] = {0};
        int dtime = (int)(3 * TPS * sp); if (dtime >= e->dlen) dtime = e->dlen - 1; if (dtime < 1) dtime = 1;
        for (int m = 1; m < NMIX; m++) {
            Insert *ins = &p->mix[m];
            float pk = 0, pkr = 0;
            int muted = ins->mute || (anySolo && !ins->solo);
            float fa = ins->lp < 0.999f ? expf(-2.0f * (float)M_PI * (20.0f * powf(900.0f, ins->lp)) / SR) : 0;
            float gl = ins->vol * (ins->pan > 0 ? 1.0f - ins->pan : 1.0f);
            float gr = ins->vol * (ins->pan < 0 ? 1.0f + ins->pan : 1.0f);
            for (int i = 0; i < n; i++) {
                float l = bufL[m][i], r = bufR[m][i];
                if (fa > 0) { e->lpL[m] = l + fa * (e->lpL[m] - l); e->lpR[m] = r + fa * (e->lpR[m] - r); l = e->lpL[m]; r = e->lpR[m]; }
                int pos = (e->dpos + i) % e->dlen;
                if (ins->delay > 0.001f) {
                    int rp = (pos - dtime + e->dlen) % e->dlen;
                    float dlv = e->dl[m][rp], drv = e->dr[m][rp];
                    e->dl[m][pos] = r * 0.5f + drv * 0.45f;
                    e->dr[m][pos] = l * 0.5f + dlv * 0.45f;
                    l += dlv * ins->delay * 1.4f; r += drv * ins->delay * 1.4f;
                } else { e->dl[m][pos] = 0; e->dr[m][pos] = 0; }
                l *= gl; r *= gr;
                if (muted) { l = 0; r = 0; }
                if (fabsf(l) > pk) pk = fabsf(l);
                if (fabsf(r) > pkr) pkr = fabsf(r);
                mL[i] += l; mR[i] += r;
                revIn[i] += (l + r) * ins->reverb;
            }
            e->peakL[m] = fmaxf(e->peakL[m] * 0.993f, pk);
            e->peakR[m] = fmaxf(e->peakR[m] * 0.993f, pkr);
        }
        {
            Insert *ins = &p->mix[0];
            float fb = 0.70f + 0.27f * p->revsize, damp = 0.3f;
            float gl = ins->vol * (ins->pan > 0 ? 1.0f - ins->pan : 1.0f);
            float gr = ins->vol * (ins->pan < 0 ? 1.0f + ins->pan : 1.0f);
            float fa = ins->lp < 0.999f ? expf(-2.0f * (float)M_PI * (20.0f * powf(900.0f, ins->lp)) / SR) : 0;
            float pk = 0, pkr = 0;
            for (int i = 0; i < n; i++) {
                float in = revIn[i] * 0.03f;
                float rl = 0, rr = 0;
                for (int k = 0; k < 8; k++) {
                    float y = e->comb[k][e->combPos[k]];
                    e->combF[k] = y * (1 - damp) + e->combF[k] * damp;
                    e->comb[k][e->combPos[k]] = in + e->combF[k] * fb;
                    if (++e->combPos[k] >= e->combLen[k]) e->combPos[k] = 0;
                    if (k < 4) rl += y; else rr += y;
                }
                for (int k = 0; k < 4; k++) {
                    float *x = k < 2 ? &rl : &rr;
                    float b = e->ap[k][e->apPos[k]];
                    e->ap[k][e->apPos[k]] = *x + b * 0.5f;
                    *x = -*x + b;
                    if (++e->apPos[k] >= e->apLen[k]) e->apPos[k] = 0;
                }
                float l = bufL[0][i] + mL[i] + rl * 0.9f;
                float r = bufR[0][i] + mR[i] + rr * 0.9f;
                if (fa > 0) { e->lpL[0] = l + fa * (e->lpL[0] - l); e->lpR[0] = r + fa * (e->lpR[0] - r); l = e->lpL[0]; r = e->lpR[0]; }
                if (e->metroEnv > 0.0005f) {
                    float mc = sinf(2.0f * (float)M_PI * (float)e->metroPh) * e->metroEnv;
                    e->metroPh += e->metroF / SR; if (e->metroPh >= 1) e->metroPh -= 1;
                    e->metroEnv *= 0.9985f;
                    l += mc; r += mc;
                }
                l *= gl; r *= gr;
                if (ins->mute) { l = r = 0; }
                l = clampf(l, -1.5f, 1.5f); r = clampf(r, -1.5f, 1.5f);
                l = l - (4.0f / 27.0f) * l * l * l;
                r = r - (4.0f / 27.0f) * r * r * r;
                if (fabsf(l) > pk) pk = fabsf(l);
                if (fabsf(r) > pkr) pkr = fabsf(r);
                out[(done + i) * 2] = l; out[(done + i) * 2 + 1] = r;
            }
            e->peakL[0] = fmaxf(e->peakL[0] * 0.993f, pk);
            e->peakR[0] = fmaxf(e->peakR[0] * 0.993f, pkr);
        }
        e->dpos = (e->dpos + n) % e->dlen;
        done += n;
    }
}

float *engine_bounce(Project *p, int songmode, int curpat, const short *const *sdata, const int *sframes, int *frames) {
    Engine *e = engine_create(p);
    for (int i = 0; i < MAXSMP; i++) { e->sdata[i] = sdata ? sdata[i] : NULL; e->sframes[i] = sframes ? sframes[i] : 0; }
    e->songmode = songmode; e->curpat = curpat; e->playing = 1; e->tick = 0;
    double L = engine_loop_len(e);
    int body = (int)(L * spt(p));
    int tail = SR * 3;
    int total = body + tail;
    float *out = malloc(sizeof(float) * 2 * total);
    int pos = 0;
    while (pos < total) {
        int n = total - pos; if (n > 1024) n = 1024;
        if (pos >= body) e->playing = 0;
        else if (pos + n > body) n = body - pos;
        engine_render(e, out + pos * 2, n);
        pos += n;
    }
    engine_free(e);
    *frames = total;
    return out;
}

typedef struct { uint16_t start, len; uint8_t key, vel; } NoteV1;
typedef struct { char name[24]; int bars; int count[MAXCH]; NoteV1 notes[MAXCH][256]; } PatternV1;
typedef struct {
    uint32_t magic, version;
    float bpm, swing, revsize, spare0;
    int nch, npat, nclips, metronome;
    Channel ch[MAXCH];
    PatternV1 pat[MAXPAT];
    Clip clips[MAXCLIPS];
    Insert mix[NMIX];
    char trackname[PLTRACKS][16];
    int trackmute[PLTRACKS];
} ProjectV1;

typedef struct {
    uint32_t magic, version;
    float bpm, swing, revsize, spare0;
    int nch, npat, nclips, metronome;
    Channel ch[MAXCH];
    Pattern pat[MAXPAT];
    int ncount[MAXPAT][MAXCH];
    int noff[MAXPAT][MAXCH];
    int npool;
    Note pool[MAXPOOL_V3];
    Clip clips[MAXCLIPS];
    Insert mix[NMIX];
    char trackname[PLTRACKS][16];
    int trackmute[PLTRACKS];
    SampleSlot smp[MAXSMP];
    int naclips;
    AudioClip aclips[MAXACLIPS];
} ProjectV3;
#define PROJ_V2_SIZE offsetof(ProjectV3, smp)

static void from_v3(Project *out, const ProjectV3 *o) {
    memset(out, 0, sizeof(Project));
    memcpy(out, o, offsetof(ProjectV3, pool));
    memcpy(out->pool, o->pool, sizeof(o->pool));
    memcpy(out->clips, o->clips, sizeof(o->clips));
    memcpy(out->mix, o->mix, sizeof(o->mix));
    memcpy(out->trackname, o->trackname, sizeof(o->trackname));
    memcpy(out->trackmute, o->trackmute, sizeof(o->trackmute));
    memcpy(out->smp, o->smp, sizeof(o->smp));
    out->naclips = o->naclips;
    memcpy(out->aclips, o->aclips, sizeof(o->aclips));
    out->version = PROJ_VERSION;
}

int project_load_blob(Project *out, const void *data, size_t len) {
    if (len < 8) return 0;
    const uint32_t *hd = data;
    if (hd[0] != PROJ_MAGIC) return 0;
    if ((hd[1] == 2 && len == PROJ_V2_SIZE) || (hd[1] == 3 && len >= sizeof(ProjectV3))) {
        ProjectV3 *o = calloc(1, sizeof(ProjectV3));
        memcpy(o, data, hd[1] == 2 ? PROJ_V2_SIZE : sizeof(ProjectV3));
        from_v3(out, o);
        free(o);
        project_sanitize(out);
        return 1;
    }
    if (hd[1] == PROJ_VERSION && len >= sizeof(Project)) {
        memcpy(out, data, sizeof(Project));
        project_sanitize(out);
        return 1;
    }
    if (hd[1] == 1 && len == sizeof(ProjectV1)) {
        const ProjectV1 *o = data;
        memset(out, 0, sizeof(Project));
        out->magic = PROJ_MAGIC; out->version = PROJ_VERSION;
        out->bpm = o->bpm; out->swing = o->swing; out->revsize = o->revsize;
        out->nch = o->nch; out->npat = o->npat; out->nclips = o->nclips; out->metronome = o->metronome;
        memcpy(out->ch, o->ch, sizeof(out->ch));
        memcpy(out->clips, o->clips, sizeof(out->clips));
        memcpy(out->mix, o->mix, sizeof(out->mix));
        memcpy(out->trackname, o->trackname, sizeof(out->trackname));
        memcpy(out->trackmute, o->trackmute, sizeof(out->trackmute));
        notes_reindex(out);
        for (int k = 0; k < MAXPAT; k++) {
            memcpy(out->pat[k].name, o->pat[k].name, 24);
            out->pat[k].bars = o->pat[k].bars;
            for (int c = 0; c < MAXCH; c++) {
                int n = o->pat[k].count[c];
                if (n < 0 || n > 256) n = 0;
                for (int i = 0; i < n; i++) {
                    const NoteV1 *v = &o->pat[k].notes[c][i];
                    note_insert(out, k, c, v->start, v->len, v->key, v->vel);
                }
            }
        }
        project_sanitize(out);
        return 1;
    }
    return 0;
}
