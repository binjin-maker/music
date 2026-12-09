#include "midi.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

static uint32_t be32(const unsigned char *p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static int be16(const unsigned char *p) { return p[0] << 8 | p[1]; }

static uint32_t vlq(const unsigned char *b, size_t end, size_t *p) {
    uint32_t v = 0;
    for (int i = 0; i < 4 && *p < end; i++) {
        unsigned char c = b[(*p)++];
        v = (v << 7) | (c & 0x7F);
        if (!(c & 0x80)) break;
    }
    return v;
}

static int group_for(MidiResult *r, int track, int chan, const char *tname) {
    for (int i = 0; i < r->ngroups; i++)
        if (r->groups[i].track == track && r->groups[i].chan == chan) return i;
    if (r->ngroups >= MIDI_MAXGROUPS) return -1;
    MidiGroup *g = &r->groups[r->ngroups];
    memset(g, 0, sizeof(*g));
    g->track = track; g->chan = chan; g->program = -1;
    snprintf(g->name, sizeof(g->name), "%s", tname);
    return r->ngroups++;
}

static void add_note(MidiResult *r, int *cap, int g, uint32_t s, uint32_t e, int key, int vel) {
    if (g < 0) return;
    if (r->nnotes >= *cap) {
        *cap = *cap ? *cap * 2 : 1024;
        r->notes = realloc(r->notes, sizeof(MidiNote) * *cap);
    }
    MidiNote *n = &r->notes[r->nnotes++];
    n->group = g; n->start = s; n->len = e > s ? e - s : 1; n->key = key; n->vel = vel ? vel : 1;
    r->groups[g].count++;
    if (e > r->endTick) r->endTick = e;
}

int midi_parse(const unsigned char *b, size_t len, MidiResult *r) {
    memset(r, 0, sizeof(*r));
    if (len < 14 || memcmp(b, "MThd", 4)) return 0;
    uint32_t hl = be32(b + 4);
    int ntr = be16(b + 10), div = be16(b + 12);
    if (div & 0x8000 || div == 0) return 0;
    r->ppq = div;
    r->bpm = 0;
    int cap = 0;
    size_t p = 8 + hl;
    for (int t = 0; t < ntr && p + 8 <= len; t++) {
        if (memcmp(b + p, "MTrk", 4)) { p += 8 + be32(b + p + 4); t--; if (p >= len) break; continue; }
        size_t tl = be32(b + p + 4), q = p + 8, end = q + tl;
        if (end > len) end = len;
        char tname[32];
        snprintf(tname, sizeof(tname), "Track %d", t + 1);
        int haveName = 0;
        uint32_t openStart[16][128];
        uint8_t openVel[16][128];
        uint8_t isOpen[16][128];
        memset(isOpen, 0, sizeof(isOpen));
        int prog[16];
        for (int i = 0; i < 16; i++) prog[i] = -1;
        uint32_t tick = 0;
        unsigned char run = 0;
        while (q < end) {
            tick += vlq(b, end, &q);
            if (q >= end) break;
            unsigned char st = b[q];
            if (st == 0xFF) {
                if (q + 2 > end) break;
                unsigned char type = b[q + 1];
                q += 2;
                uint32_t ml = vlq(b, end, &q);
                if (q + ml > end) break;
                if (type == 0x51 && ml == 3 && r->bpm == 0) {
                    uint32_t us = b[q] << 16 | b[q + 1] << 8 | b[q + 2];
                    if (us) r->bpm = 60000000.0 / us;
                } else if ((type == 0x03 || type == 0x04) && !haveName && ml > 0) {
                    int n = ml < 31 ? ml : 31;
                    memcpy(tname, b + q, n); tname[n] = 0;
                    for (int i = 0; i < n; i++) if ((unsigned char)tname[i] < 32 || (unsigned char)tname[i] > 126) tname[i] = ' ';
                    haveName = 1;
                } else if (type == 0x2F) { q += ml; break; }
                q += ml;
                continue;
            }
            if (st == 0xF0 || st == 0xF7) {
                q++;
                uint32_t sl = vlq(b, end, &q);
                q += sl;
                continue;
            }
            if (st & 0x80) { run = st; q++; }
            else if (!run) { q++; continue; }
            int hi = run & 0xF0, ch = run & 0x0F;
            int nd = (hi == 0xC0 || hi == 0xD0) ? 1 : 2;
            if (q + nd > end) break;
            int d1 = b[q] & 0x7F, d2 = nd > 1 ? b[q + 1] & 0x7F : 0;
            q += nd;
            if (hi == 0x90 && d2 > 0) {
                if (isOpen[ch][d1]) add_note(r, &cap, group_for(r, t, ch, tname), openStart[ch][d1], tick, d1, openVel[ch][d1]);
                isOpen[ch][d1] = 1; openStart[ch][d1] = tick; openVel[ch][d1] = d2;
            } else if (hi == 0x80 || (hi == 0x90 && d2 == 0)) {
                if (isOpen[ch][d1]) {
                    int g = group_for(r, t, ch, tname);
                    if (g >= 0 && r->groups[g].program < 0) r->groups[g].program = prog[ch];
                    add_note(r, &cap, g, openStart[ch][d1], tick, d1, openVel[ch][d1]);
                    isOpen[ch][d1] = 0;
                }
            } else if (hi == 0xC0) {
                prog[ch] = d1;
                for (int i = 0; i < r->ngroups; i++) if (r->groups[i].track == t && r->groups[i].chan == ch && r->groups[i].program < 0) r->groups[i].program = d1;
            }
        }
        for (int c = 0; c < 16; c++)
            for (int k = 0; k < 128; k++)
                if (isOpen[c][k]) add_note(r, &cap, group_for(r, t, c, tname), openStart[c][k], tick, k, openVel[c][k]);
        for (int i = 0; i < r->ngroups; i++)
            if (r->groups[i].track == t) {
                if (r->groups[i].program < 0) r->groups[i].program = prog[r->groups[i].chan];
                snprintf(r->groups[i].name, sizeof(r->groups[i].name), "%s", tname);
            }
        p = p + 8 + tl;
    }
    if (r->bpm <= 0) r->bpm = 120;
    return r->nnotes > 0;
}

void midi_free(MidiResult *r) { free(r->notes); r->notes = NULL; }
