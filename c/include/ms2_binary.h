#ifndef MS2_BINARY_H
#define MS2_BINARY_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint32_t step;
    uint8_t channel, opcode;
    uint16_t value;
} ms2_event;

typedef struct {
    const char *description; /* ASCII or UTF-8, replaced with ASCII '?'. */
    unsigned patterns, channels, timer, divider;
    const uint8_t *tunings; /* tuning_count concatenated 208-byte records */
    unsigned tuning_count;
    const uint8_t *instruments; /* instrument_count concatenated 30-byte records */
    unsigned instrument_count;
    const uint8_t *initial_instruments; /* channels entries, or NULL for zero */
    const int8_t *pan; /* channels entries, or NULL for center; clamped -7..7 */
    const ms2_event *events; /* sorted by step, then channel; ties retain order */
    size_t event_count;
} ms2_song;

/* Sink returns zero on success. Writer returns 0 on success, -1 on failure.
 * Invalid input is rejected before output; sink failures can leave partial output.
 * Records and events remain owned by the caller. No dynamic allocation is used. */
int ms2_write_song(const ms2_song *song,
                   int (*sink)(void *, const uint8_t *, size_t), void *context,
                   char *error, size_t error_size);
void ms2_equal_tuning(uint8_t out[208]);
void ms2_pack_opll(const uint8_t patch[8], const char *name, uint8_t out[30]);
/* note=-1 omits compensation. Invalid attenuation/note returns -1. */
int ms2_volume(unsigned attenuation, int db_mode, int note);

#endif
