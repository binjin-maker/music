#include "midi.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <math.h>

// ---------- inflate (raw deflate) ----------
typedef struct {
    const unsigned char *src; size_t slen, sp;
    unsigned bitbuf; int bitcnt;
    unsigned char *out; size_t olen, ocap;
    int err;
} Inf;
typedef struct { short count[16]; short symbol[320]; } Huff;

static int getbits(Inf *s, int n) {
    while (s->bitcnt < n) {
        if (s->sp >= s->slen) { s->err = 1; return 0; }
        s->bitbuf |= (unsigned)s->src[s->sp++] << s->bitcnt;
        s->bitcnt += 8;
    }
    int v = s->bitbuf & ((1u << n) - 1);
    s->bitbuf >>= n; s->bitcnt -= n;
    return v;
}
static void put(Inf *s, unsigned char c) {
    if (s->olen >= s->ocap) { s->ocap = s->ocap ? s->ocap * 2 : 65536; s->out = realloc(s->out, s->ocap); }
    s->out[s->olen++] = c;
}
static void build(Huff *h, const short *len, int n) {
    short offs[16];
    memset(h->count, 0, sizeof(h->count));
    for (int i = 0; i < n; i++) h->count[len[i]]++;
    h->count[0] = 0;
    offs[1] = 0;
    for (int i = 1; i < 15; i++) offs[i + 1] = offs[i] + h->count[i];
    for (int i = 0; i < n; i++) if (len[i]) h->symbol[offs[len[i]]++] = i;
}
static int decode(Inf *s, const Huff *h) {
    int code = 0, first = 0, index = 0;
    for (int len = 1; len < 16; len++) {
        code |= getbits(s, 1);
        if (s->err) return -1;
        int count = h->count[len];
        if (code - count < first) return h->symbol[index + (code - first)];
        index += count; first += count;
        first <<= 1; code <<= 1;
    }
    s->err = 1;
    return -1;
}
static const short LBASE[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
static const short LEXT[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
static const short DBASE[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
static const short DEXT[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};

static void codes(Inf *s, const Huff *lc, const Huff *dc) {
    for (;;) {
        int sym = decode(s, lc);
        if (s->err || sym < 0) { s->err = 1; return; }
        if (sym < 256) put(s, (unsigned char)sym);
        else if (sym == 256) return;
        else {
            sym -= 257;
            if (sym >= 29) { s->err = 1; return; }
            int len = LBASE[sym] + getbits(s, LEXT[sym]);
            int ds = decode(s, dc);
            if (ds < 0 || ds >= 30) { s->err = 1; return; }
            size_t dist = DBASE[ds] + getbits(s, DEXT[ds]);
            if (s->err || dist > s->olen) { s->err = 1; return; }
            while (len--) put(s, s->out[s->olen - dist]);
        }
    }
}
static unsigned char *inflate_raw(const unsigned char *src, size_t slen, size_t hint, size_t *outLen) {
    Inf s = {0};
    s.src = src; s.slen = slen;
    s.ocap = hint ? hint + 16 : 65536;
    s.out = malloc(s.ocap);
    int last;
    do {
        last = getbits(&s, 1);
        int type = getbits(&s, 2);
        if (s.err) break;
        if (type == 0) {
            s.bitbuf = 0; s.bitcnt = 0;
            if (s.sp + 4 > s.slen) { s.err = 1; break; }
            unsigned len = s.src[s.sp] | s.src[s.sp + 1] << 8;
            s.sp += 4;
            if (s.sp + len > s.slen) { s.err = 1; break; }
            for (unsigned i = 0; i < len; i++) put(&s, s.src[s.sp++]);
        } else if (type == 1) {
            static Huff lc, dc;
            static int done = 0;
            if (!done) {
                short l[288];
                int i = 0;
                for (; i < 144; i++) l[i] = 8;
                for (; i < 256; i++) l[i] = 9;
                for (; i < 280; i++) l[i] = 7;
                for (; i < 288; i++) l[i] = 8;
                build(&lc, l, 288);
                short d[30];
                for (i = 0; i < 30; i++) d[i] = 5;
                build(&dc, d, 30);
                done = 1;
            }
            codes(&s, &lc, &dc);
        } else if (type == 2) {
            static const short ord[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
            int nlen = getbits(&s, 5) + 257, ndist = getbits(&s, 5) + 1, ncode = getbits(&s, 4) + 4;
            short lens[320] = {0};
            for (int i = 0; i < ncode; i++) lens[ord[i]] = getbits(&s, 3);
            Huff cl, lc, dc;
            build(&cl, lens, 19);
            int idx = 0;
            memset(lens, 0, sizeof(lens));
            while (idx < nlen + ndist && !s.err) {
                int sym = decode(&s, &cl);
                if (sym < 0) break;
                if (sym < 16) lens[idx++] = sym;
                else {
                    int rep, val = 0;
                    if (sym == 16) { if (!idx) { s.err = 1; break; } val = lens[idx - 1]; rep = 3 + getbits(&s, 2); }
                    else if (sym == 17) rep = 3 + getbits(&s, 3);
                    else rep = 11 + getbits(&s, 7);
                    if (idx + rep > nlen + ndist) { s.err = 1; break; }
                    while (rep--) lens[idx++] = val;
                }
            }
            if (s.err) break;
            build(&lc, lens, nlen);
            build(&dc, lens + nlen, ndist);
            codes(&s, &lc, &dc);
        } else s.err = 1;
    } while (!last && !s.err);
    if (s.err) { free(s.out); return NULL; }
    *outLen = s.olen;
    return s.out;
}

// ---------- zip ----------
static uint32_t le32(const unsigned char *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static int le16(const unsigned char *p) { return p[0] | p[1] << 8; }

static unsigned char *zip_extract(const unsigned char *b, size_t len, const char *want, size_t *outLen, char *foundName) {
    if (len < 22) return NULL;
    size_t eocd = 0;
    for (size_t i = len - 22 + 1; i-- > 0 && len - i < 70000;) if (le32(b + i) == 0x06054b50) { eocd = i; break; }
    if (!eocd && le32(b) != 0x06054b50) return NULL;
    int n = le16(b + eocd + 10);
    size_t cd = le32(b + eocd + 16);
    for (int e = 0; e < n && cd + 46 <= len; e++) {
        if (le32(b + cd) != 0x02014b50) break;
        int method = le16(b + cd + 10);
        uint32_t csize = le32(b + cd + 20), usize = le32(b + cd + 24);
        int nl = le16(b + cd + 28), xl = le16(b + cd + 30), cl = le16(b + cd + 32);
        uint32_t off = le32(b + cd + 42);
        char name[260];
        int k = nl < 259 ? nl : 259;
        memcpy(name, b + cd + 46, k); name[k] = 0;
        cd += 46 + nl + xl + cl;
        int match;
        if (want) match = !strcmp(name, want);
        else {
            const char *ext = strrchr(name, '.');
            match = strncmp(name, "META-INF", 8) && ext && (!strcmp(ext, ".xml") || !strcmp(ext, ".musicxml"));
        }
        if (!match) continue;
        if (off + 30 > len || le32(b + off) != 0x04034b50) return NULL;
        size_t data = off + 30 + le16(b + off + 26) + le16(b + off + 28);
        if (data + csize > len) return NULL;
        if (foundName) snprintf(foundName, 260, "%s", name);
        if (method == 0) {
            unsigned char *o = malloc(csize + 1);
            memcpy(o, b + data, csize); o[csize] = 0;
            *outLen = csize;
            return o;
        }
        if (method == 8) {
            size_t ol;
            unsigned char *o = inflate_raw(b + data, csize, usize, &ol);
            if (!o) return NULL;
            o = realloc(o, ol + 1); o[ol] = 0;
            *outLen = ol;
            return o;
        }
        return NULL;
    }
    return NULL;
}

// ---------- MusicXML ----------
typedef struct { char id[32]; char name[32]; int program; } XPart;

static int tag_attr(const char *a, const char *ae, const char *key, char *out, int cap) {
    size_t kl = strlen(key);
    for (const char *p = a; p + kl < ae; p++) {
        if (strncmp(p, key, kl) || (p > a && p[-1] != ' ' && p[-1] != '\t' && p[-1] != '\n' && p[-1] != '\r')) continue;
        const char *q = p + kl;
        while (q < ae && (*q == ' ')) q++;
        if (q >= ae || *q != '=') continue;
        q++;
        while (q < ae && *q == ' ') q++;
        if (q >= ae || (*q != '"' && *q != '\'')) continue;
        char quote = *q++;
        int n = 0;
        while (q < ae && *q != quote && n < cap - 1) out[n++] = *q++;
        out[n] = 0;
        return 1;
    }
    return 0;
}

static int xml_group(MidiResult *r, int part, int staff, const char *name, int program) {
    for (int i = 0; i < r->ngroups; i++) if (r->groups[i].track == part && r->groups[i].chan == staff) return i;
    if (r->ngroups >= MIDI_MAXGROUPS) return -1;
    MidiGroup *g = &r->groups[r->ngroups];
    memset(g, 0, sizeof(*g));
    g->track = part; g->chan = staff; g->program = program;
    snprintf(g->name, sizeof(g->name), "%s", name);
    return r->ngroups++;
}

static int parse_xml(const char *x, size_t len, MidiResult *r) {
    static XPart parts[MIDI_MAXGROUPS];
    int nparts = 0, cur = -1, curSP = -1;
    double divisions = 1, pos = 0, lastStart = 0;
    int cap = 0;
    int inNote = 0, inBackup = 0, inForward = 0, inPitch = 0;
    int isRest = 0, isChord = 0, isGrace = 0, tieStart = 0, tieStop = 0, staff = 1, octave = 4, step = 0;
    double alter = 0, dur = 0;
    const char *textStart = NULL;
    char lastTag[32] = "";
    r->ppq = 16;
    r->bpm = 0;
    size_t p = 0;
    while (p < len) {
        if (x[p] != '<') { p++; continue; }
        if (!strncmp(x + p, "<!--", 4)) { const char *e = strstr(x + p + 4, "-->"); if (!e) break; p = e - x + 3; continue; }
        if (x[p + 1] == '?' || x[p + 1] == '!') { while (p < len && x[p] != '>') p++; p++; continue; }
        int closing = x[p + 1] == '/';
        size_t q = p + 1 + closing;
        char name[32]; int nl = 0;
        while (q < len && x[q] != ' ' && x[q] != '>' && x[q] != '/' && x[q] != '\t' && x[q] != '\n' && x[q] != '\r') { if (nl < 31) name[nl++] = x[q]; q++; }
        name[nl] = 0;
        const char *as = x + q;
        char quote = 0;
        while (q < len && (x[q] != '>' || quote)) { if (x[q] == '"' || x[q] == '\'') quote = quote == x[q] ? 0 : (quote ? quote : x[q]); q++; }
        const char *ae = x + q;
        int self = q > 0 && x[q - 1] == '/';
        size_t tagStart = p;
        p = q + 1;
        if (!closing) {
            textStart = x + p;
            snprintf(lastTag, sizeof(lastTag), "%s", name);
            if (!strcmp(name, "score-part")) {
                if (nparts < MIDI_MAXGROUPS) {
                    XPart *xp = &parts[nparts];
                    memset(xp, 0, sizeof(*xp));
                    xp->program = -1;
                    tag_attr(as, ae, "id", xp->id, sizeof(xp->id));
                    snprintf(xp->name, sizeof(xp->name), "Part %d", nparts + 1);
                    curSP = nparts++;
                }
            } else if (!strcmp(name, "part")) {
                char id[32] = "";
                tag_attr(as, ae, "id", id, sizeof(id));
                cur = -1;
                for (int i = 0; i < nparts; i++) if (!strcmp(parts[i].id, id)) cur = i;
                if (cur < 0 && nparts < MIDI_MAXGROUPS) {
                    cur = nparts++;
                    memset(&parts[cur], 0, sizeof(XPart));
                    parts[cur].program = -1;
                    snprintf(parts[cur].name, 32, "Part %d", cur + 1);
                }
                pos = 0; lastStart = 0; divisions = 1;
            } else if (!strcmp(name, "note")) {
                inNote = 1; isRest = isChord = isGrace = tieStart = tieStop = 0; staff = 1; octave = 4; step = 0; alter = 0; dur = 0;
            } else if (!strcmp(name, "backup")) { inBackup = 1; dur = 0; }
            else if (!strcmp(name, "forward")) { inForward = 1; dur = 0; }
            else if (!strcmp(name, "pitch") || !strcmp(name, "unpitched")) inPitch = 1;
            else if (inNote && !strcmp(name, "rest")) isRest = 1;
            else if (inNote && !strcmp(name, "chord")) isChord = 1;
            else if (inNote && !strcmp(name, "grace")) isGrace = 1;
            else if (inNote && !strcmp(name, "tie")) {
                char t[16] = "";
                tag_attr(as, ae, "type", t, sizeof(t));
                if (!strcmp(t, "start")) tieStart = 1;
                if (!strcmp(t, "stop")) tieStop = 1;
            } else if (!strcmp(name, "sound")) {
                char t[32] = "";
                if (r->bpm == 0 && tag_attr(as, ae, "tempo", t, sizeof(t))) r->bpm = atof(t);
            }
            if (self) closing = 1;
            else continue;
        }
        (void)tagStart;
        char txt[64] = "";
        if (textStart && !self) {
            const char *te = x + (closing && !self ? (size_t)(as - x) - nl - 2 : 0);
            (void)te;
        }
        if (textStart && !strcmp(name, lastTag) && !self) {
            const char *e = textStart;
            while (e < x + len && *e != '<') e++;
            int n = (int)(e - textStart); if (n > 63) n = 63;
            memcpy(txt, textStart, n); txt[n] = 0;
        }
        if (!strcmp(name, "part-name") && curSP >= 0 && txt[0]) {
            char *s = txt; while (*s == ' ' || *s == '\n' || *s == '\r' || *s == '\t') s++;
            if (*s) snprintf(parts[curSP].name, 32, "%.31s", s);
        } else if (!strcmp(name, "midi-program") && curSP >= 0) parts[curSP].program = atoi(txt) - 1;
        else if (!strcmp(name, "score-part")) curSP = -1;
        else if (!strcmp(name, "divisions")) { double d = atof(txt); if (d > 0) divisions = d; }
        else if (!strcmp(name, "per-minute") && r->bpm == 0) r->bpm = atof(txt);
        else if (!strcmp(name, "duration")) dur = atof(txt);
        else if (inPitch && (!strcmp(name, "step") || !strcmp(name, "display-step"))) {
            static const int sv[7] = {9, 11, 0, 2, 4, 5, 7};
            int c = txt[0];
            if (c >= 'A' && c <= 'G') step = sv[c - 'A'];
        } else if (inPitch && !strcmp(name, "alter")) alter = atof(txt);
        else if (inPitch && (!strcmp(name, "octave") || !strcmp(name, "display-octave"))) octave = atoi(txt);
        else if (!strcmp(name, "pitch") || !strcmp(name, "unpitched")) inPitch = 0;
        else if (inNote && !strcmp(name, "staff")) { staff = atoi(txt); if (staff < 1) staff = 1; if (staff > 8) staff = 8; }
        else if (!strcmp(name, "backup")) { inBackup = 0; pos -= dur * 16.0 / divisions; if (pos < 0) pos = 0; }
        else if (!strcmp(name, "forward")) { inForward = 0; pos += dur * 16.0 / divisions; }
        else if (!strcmp(name, "note") && inNote) {
            inNote = 0;
            if (isGrace || cur < 0) continue;
            double d = dur * 16.0 / divisions;
            double start = isChord ? lastStart : pos;
            if (!isRest) {
                int key = (octave + 1) * 12 + step + (int)lround(alter);
                if (key >= 0 && key < 128) {
                    int g = xml_group(r, cur, staff - 1, parts[cur].name, parts[cur].program);
                    int merged = 0;
                    if (tieStop && g >= 0) {
                        uint32_t st = (uint32_t)lround(start);
                        for (int i = r->nnotes - 1; i >= 0 && i >= r->nnotes - 64; i--) {
                            MidiNote *m = &r->notes[i];
                            if (m->group == g && m->key == key && labs((long)(m->start + m->len) - (long)st) <= 1) { m->len += (uint32_t)lround(d); merged = 1; if (m->start + m->len > r->endTick) r->endTick = m->start + m->len; break; }
                        }
                    }
                    if (!merged && g >= 0) {
                        if (r->nnotes >= cap) { cap = cap ? cap * 2 : 1024; r->notes = realloc(r->notes, sizeof(MidiNote) * cap); }
                        MidiNote *m = &r->notes[r->nnotes++];
                        m->group = g; m->start = (uint32_t)lround(start); m->len = (uint32_t)lround(d); if (m->len < 1) m->len = 1;
                        m->key = key; m->vel = 100;
                        r->groups[g].count++;
                        if (m->start + m->len > r->endTick) r->endTick = m->start + m->len;
                    }
                }
            }
            if (!isChord) { lastStart = pos; pos += d; }
        }
        (void)inBackup; (void)inForward; (void)tieStart;
    }
    for (int pi = 0; pi < nparts; pi++) {
        int cnt = 0;
        for (int i = 0; i < r->ngroups; i++) if (r->groups[i].track == pi) cnt++;
        if (cnt < 2) continue;
        for (int i = 0; i < r->ngroups; i++) {
            MidiGroup *g = &r->groups[i];
            if (g->track != pi) continue;
            char nm[32];
            const char *suf = cnt == 2 ? (g->chan == 0 ? " (upper)" : " (lower)") : "";
            if (cnt == 2) snprintf(nm, sizeof(nm), "%.23s%s", parts[pi].name, suf);
            else snprintf(nm, sizeof(nm), "%.20s %d", parts[pi].name, (g->chan + 1) % 100);
            snprintf(g->name, sizeof(g->name), "%s", nm);
        }
    }
    for (int i = 0; i < r->ngroups; i++) if (r->groups[i].chan >= 9) r->groups[i].chan++;
    if (r->bpm <= 0) r->bpm = 120;
    return r->nnotes > 0;
}

int musicxml_parse(const unsigned char *b, size_t len, MidiResult *r) {
    memset(r, 0, sizeof(*r));
    if (len >= 4 && b[0] == 'P' && b[1] == 'K') {
        size_t cl = 0, xl = 0;
        char root[260] = "";
        unsigned char *c = zip_extract(b, len, "META-INF/container.xml", &cl, NULL);
        if (c) {
            char *fp = strstr((char *)c, "full-path=\"");
            if (fp) { fp += 11; int n = 0; while (fp[n] && fp[n] != '"' && n < 259) { root[n] = fp[n]; n++; } root[n] = 0; }
            free(c);
        }
        unsigned char *x = zip_extract(b, len, root[0] ? root : NULL, &xl, NULL);
        if (!x) x = zip_extract(b, len, NULL, &xl, NULL);
        if (!x) return 0;
        int ok = parse_xml((const char *)x, xl, r);
        free(x);
        return ok;
    }
    return parse_xml((const char *)b, len, r);
}
