#pragma once
#include <stdint.h>
#include <stddef.h>

#define SR 44100
#define MAXCH 24
#define MAXPAT 32
#define MAXPOOL 131072
#define MAXPOOL_V3 32768
#define MAXBARS 9999
#define NMIX 9
#define PLTRACKS 16
#define MAXCLIPS 512
#define TPS 4
#define TPB 64
#define MAXVOICES 64
#define PROJ_MAGIC 0x504C5345u
#define PROJ_VERSION 4
#define MAXSMP 64
#define MAXACLIPS 256

enum { IT_SYNTH, IT_KICK, IT_SNARE, IT_HAT, IT_OHAT, IT_CLAP, IT_TOM, IT_808, IT_SAMPLE, IT_COUNT };
enum { W_SAW, W_SQUARE, W_TRI, W_SINE, W_NOISE, W_COUNT };

typedef struct { uint32_t start, len; uint8_t key, vel, pad0, pad1; } Note;

typedef struct {
    char name[24];
    int type;
    float vol, pan;
    int mix;
    int mute;
    int wave;
    int oct;
    float detune;
    int unison;
    float sub;
    float a, d, s, r;
    float cutoff, reso, envamt, fdecay;
    float tune, decay, tone;
    int color;
    float spare[8];
} Channel;

typedef struct {
    char name[24];
    int bars;
    int spare[7];
} Pattern;

typedef struct { int16_t track, pat, bar, pad; } Clip;

typedef struct { char file[48]; char name[40]; int frames; int spare[3]; } SampleSlot;

typedef struct {
    int16_t track, smp;
    int32_t start;
    int32_t srcOff, len;
    float gain, fadeIn, fadeOut, pitch;
    int reverse;
    int spare[3];
} AudioClip;

typedef struct {
    char name[16];
    float vol, pan, lp, delay, reverb;
    int mute, solo;
} Insert;

typedef struct {
    uint32_t magic, version;
    float bpm, swing, revsize, spare0;
    int nch, npat, nclips, metronome;
    Channel ch[MAXCH];
    Pattern pat[MAXPAT];
    int ncount[MAXPAT][MAXCH];
    int noff[MAXPAT][MAXCH];
    int npool;
    Note pool[MAXPOOL];
    Clip clips[MAXCLIPS];
    Insert mix[NMIX];
    char trackname[PLTRACKS][16];
    int trackmute[PLTRACKS];
    SampleSlot smp[MAXSMP];
    int naclips;
    AudioClip aclips[MAXACLIPS];
} Project;


typedef struct {
    int active, ch, key, released;
    float freq, vel, env, ph[4], ic1, ic2, hp, lp2, ic1b, ic2b;
    int64_t age, len;
    double spos;
    int stage;
    uint32_t seed;
    int order;
} Voice;

typedef struct {
    Project *p;
    int playing, songmode, curpat;
    double tick;
    Voice v[MAXVOICES];
    int vorder;
    float *dl[NMIX], *dr[NMIX];
    int dpos, dlen;
    float lpL[NMIX], lpR[NMIX];
    float comb[8][1700]; int combLen[8], combPos[8]; float combF[8];
    float ap[4][700]; int apLen[4], apPos[4];
    float peakL[NMIX], peakR[NMIX];
    float metroEnv, metroF; double metroPh;
    const short *sdata[MAXSMP];
    int sframes[MAXSMP];
    const short *pvData;
    int pvFrames, pvEnd, pvOn;
    double pvPos;
    uint32_t rng;
} Engine;

typedef struct { const char *name; int type; } PresetInfo;
extern const PresetInfo PRESETS[];
extern const int NPRESETS;

static inline Note *pnotes(Project *p, int k, int c) { return &p->pool[p->noff[k][c]]; }
void notes_reindex(Project *p);
int note_insert(Project *p, int k, int c, uint32_t start, uint32_t len, int key, int vel);
void note_remove(Project *p, int k, int c, int i);
void notes_clear(Project *p, int k, int c);
int notes_copy(Project *p, int dk, int dc, int sk, int sc);
int project_load_blob(Project *out, const void *data, size_t len);
void project_default(Project *p);
void project_empty(Project *p);
void project_sanitize(Project *p);
void chan_preset(Channel *c, int preset);
int pattern_new(Project *p);
void pattern_delete(Project *p, int k);
int channel_add(Project *p, int preset);
void channel_delete(Project *p, int idx);
int song_len_ticks(const Project *p);

Engine *engine_create(Project *p);
void engine_free(Engine *e);
void engine_render(Engine *e, float *out, int frames);
void engine_noteon(Engine *e, int ch, int key, int vel, int64_t lenSamples);
void engine_noteoff(Engine *e, int ch, int key);
void engine_allstop(Engine *e);
double engine_loop_len(Engine *e);
float *engine_bounce(Project *p, int songmode, int curpat, const short *const *sdata, const int *sframes, int *frames);
double aclip_ticks(const Project *p, const AudioClip *a);
double samples_per_tick(const Project *p);
