#pragma once
#include <stddef.h>
#include <stdint.h>

#define MIDI_MAXGROUPS 64

typedef struct { int group; uint32_t start, len; uint8_t key, vel; } MidiNote;
typedef struct { int track, chan, program; char name[32]; int count; } MidiGroup;

typedef struct {
    int ppq;
    double bpm;
    int ngroups;
    MidiGroup groups[MIDI_MAXGROUPS];
    int nnotes;
    MidiNote *notes;
    uint32_t endTick;
} MidiResult;

int midi_parse(const unsigned char *b, size_t len, MidiResult *r);
void midi_free(MidiResult *r);
int musicxml_parse(const unsigned char *b, size_t len, MidiResult *r);
