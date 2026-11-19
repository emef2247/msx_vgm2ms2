#ifndef NATIVE_MUSIC_H
#define NATIVE_MUSIC_H
#include <stddef.h>
#include <stdint.h>
#define NM_UNKNOWN_SAMPLE UINT64_MAX
#define NM_NO_INDEX SIZE_MAX
/* Unknown pitch is NAN; unknown source fields are -1. Drum family: BD SD TOM CYM HH. */
typedef struct { int present; uint32_t clock_hz, clock_raw; } nm_device;
typedef struct { int instrument; int patch[8]; } nm_voice;
typedef struct { uint64_t sample, order; double pitch_hz; int volume; size_t voice; } nm_point;
typedef struct { unsigned instance, channel, gate_index; uint64_t start, end; nm_point *points; size_t point_count; } nm_unit;
typedef struct { uint64_t sample, order; int volume; } nm_volume_point;
typedef struct { unsigned instance, family; uint64_t start, stop; nm_volume_point *points; size_t point_count; } nm_percussion;
typedef struct { uint64_t sample, order, address; unsigned instance, reg, value; } nm_write;
typedef struct { unsigned opcode; uint64_t count, first_address; } nm_unsupported;
typedef struct { unsigned header_offset; uint32_t clock_raw; } nm_unsupported_device;
typedef struct {
    nm_device devices[2];
    nm_voice *voices; size_t voice_count;
    nm_unit *units; size_t unit_count;
    nm_percussion *percussion; size_t percussion_count;
    nm_write *writes; size_t write_count;
    nm_unsupported *unsupported; size_t unsupported_count;
    nm_unsupported_device *unsupported_devices; size_t unsupported_device_count;
    uint64_t end_sample, loop_sample, loop_order;
    uint32_t version;
} nm_performance;
/* Output must be zero initialized or freed. Failure frees partial output. */
int nm_read_vgm(const char *path, nm_performance *out, char *error, size_t error_size);
void nm_free(nm_performance *performance);
#endif
