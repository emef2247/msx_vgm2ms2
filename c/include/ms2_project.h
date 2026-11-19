#ifndef MS2_PROJECT_H
#define MS2_PROJECT_H
#include "native_music.h"
#include "ms2_binary.h"
typedef struct {
    const char *bpm, *ticks_per_step, *base_ms2;
    unsigned timer;
    int pal, force, stereo, db_volume;
} mc_options;
typedef struct {
    ms2_event event;
    uint64_t source_sample;
    size_t source_index, sequence;
    unsigned instance;
    int source_channel, percussion;
    const char *reason;
} mc_event;
typedef struct { const char *kind; size_t source_index; uint64_t sample; uint32_t step; } mc_loss;
typedef struct {
    ms2_song song;
    ms2_event *events;
    mc_event *diagnostics;
    mc_loss *losses;
    size_t event_count, loss_count;
    uint8_t *tunings, *instruments;
    unsigned instrument_count, tuning_count;
    uint8_t initial[18]; int8_t pan[18];
    uint8_t custom_patches[256][8];
    unsigned custom_indices[256], custom_count;
    uint64_t samples_num, samples_den;
    int lanes[2][14];
    char error[256];
} mc_projection;
/* Inputs remain immutable. Output must be zero initialized or previously freed.
 * Release output with mc_free after success or failure. */
int mc_project(const nm_performance *, const mc_options *, const char *, mc_projection *);
void mc_free(mc_projection *);
/* Exact checked (a*b)/d with 0=floor,1=ties-even,2=ceil; no __int128. */
int mc_ratio(uint64_t a, uint64_t b, uint64_t d, int rounding, uint64_t *out);
#endif
