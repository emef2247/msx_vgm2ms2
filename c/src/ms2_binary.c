#include "ms2_binary.h"

#include <stdio.h>
#include <string.h>

#define CHUNK_MAX 16384u
#define PATTERN_MAX (18u * (16u * (5u * 3u + 1u) + 1u))

static void put16(uint8_t *p, unsigned value)
{
    p[0] = (uint8_t)value;
    p[1] = (uint8_t)(value >> 8);
}

static void ascii_field(uint8_t *out, size_t count, const char *text)
{
    size_t i = 0;
    const unsigned char *p = (const unsigned char *)(text ? text : "");
    memset(out, ' ', count);
    while (*p && i < count) {
        unsigned char c = *p++;
        out[i++] = c < 128 ? c : '?';
        if (c >= 192) {
            unsigned remaining = c < 224 ? 1u : c < 240 ? 2u : 3u;
            while (remaining && (*p & 192) == 128) {
                ++p;
                --remaining;
            }
        }
    }
}

void ms2_equal_tuning(uint8_t out[208])
{
    unsigned i;
    for (i = 0; i < 96; ++i) put16(out + 2 * i, i * 128);
    ascii_field(out + 192, 16, "Equal Temp.");
}

void ms2_pack_opll(const uint8_t p[8], const char *name, uint8_t out[30])
{
    memset(out, 0, 30);
    out[3] = p[0]; out[4] = p[1]; out[5] = p[2]; out[6] = p[3] & 192;
    out[7] = p[4]; out[8] = p[5]; out[9] = p[6]; out[10] = p[7];
    out[11] = (p[3] >> 3) & 1; out[12] = (p[3] >> 4) & 1;
    out[13] = (p[3] & 7) << 1;
    ascii_field(out + 14, 16, name);
}

int ms2_volume(unsigned attenuation, int db_mode, int note)
{
    int volume;
    if (attenuation > 15 || note < -1 || note > 95) return -1;
    if (!db_mode) return (int)attenuation * 4;
    if (attenuation == 15) return 63;
    volume = (int)attenuation * 2;
    if (note >= 0) volume -= note < 36 ? 2 : note >= 72 ? 3 : 0;
    return volume < 0 ? 0 : volume;
}

static int fail(char *error, size_t size, const char *message)
{
    if (error && size) (void)snprintf(error, size, "%s", message);
    return -1;
}

static int arg_length(unsigned opcode)
{
    if (opcode == 1 || opcode == 24) return 0;
    if (opcode == 9) return 2;
    return opcode <= 12 ? 1 : -1;
}

static int validate(const ms2_song *s, char *error, size_t size)
{
    size_t i;
    unsigned commands = 0;
    if (!s) return fail(error, size, "Missing song");
    if (!s->patterns || s->patterns > 255 || !s->channels || s->channels > 18)
        return fail(error, size, "MS2 pattern/channel capacity exceeded");
    if (s->timer > 255 || s->divider > 65535)
        return fail(error, size, "Timer fields exceed encoded widths");
    if (!s->tunings || !s->tuning_count || s->tuning_count > (CHUNK_MAX - 2) / 208)
        return fail(error, size, "Invalid tuning library or chunk capacity exceeded");
    if (!s->instruments || !s->instrument_count || s->instrument_count > 256)
        return fail(error, size, "Invalid instrument library or index capacity exceeded");
    for (i = 0; i < s->instrument_count; ++i)
        if (s->instruments[i * 30] >= s->tuning_count)
            return fail(error, size, "Instrument references missing tuning");
    for (i = 0; i < s->channels; ++i)
        if (s->initial_instruments && s->initial_instruments[i] >= s->instrument_count)
            return fail(error, size, "Initial instrument index out of bounds");
    if (s->event_count && !s->events) return fail(error, size, "Missing events");
    for (i = 0; i < s->event_count; ++i) {
        const ms2_event *e = s->events + i;
        int n = arg_length(e->opcode);
        if (e->step >= s->patterns * 16 || e->channel >= s->channels)
            return fail(error, size, "Event outside song pattern/channel bounds");
        if (i && (e->step < s->events[i-1].step ||
                  (e->step == s->events[i-1].step && e->channel < s->events[i-1].channel)))
            return fail(error, size, "Events must be sorted by step then channel");
        if (i && e->step == s->events[i-1].step && e->channel == s->events[i-1].channel)
            ++commands;
        else commands = 1;
        if (commands > 5) return fail(error, size, "More than five commands in one step");
        if (n < 0 || (n == 0 && e->value) || (n == 1 && e->value > 255))
            return fail(error, size, "Malformed event opcode or value width");
        if (((e->opcode == 0 || e->opcode == 2) && e->value > 95) ||
            (e->opcode == 4 && e->value >= s->instrument_count) ||
            (e->opcode == 5 && e->value > 63) ||
            (e->opcode == 6 && e->value > 7 && e->value < 249) ||
            (e->opcode == 7 && e->value != 0) ||
            (e->opcode == 12 && e->value >= s->tuning_count))
            return fail(error, size, "Event value outside target resource/domain bounds");
    }
    return 0;
}

static int chunk(int (*sink)(void *, const uint8_t *, size_t), void *ctx,
                 unsigned type, const uint8_t *data, size_t size)
{
    uint8_t header[4] = {0, 0, 0, 0};
    header[0] = (uint8_t)type;
    put16(header + 2, (unsigned)size);
    return sink(ctx, header, 4) || (size && sink(ctx, data, size));
}

static size_t pattern(const ms2_song *s, size_t first, size_t end, uint8_t *out)
{
    unsigned ch;
    size_t pos = 0;
    for (ch = 0; ch < s->channels; ++ch) {
        unsigned cursor = 0;
        size_t i;
        for (i = first; i < end; ++i) {
            const ms2_event *e = s->events + i;
            unsigned step = e->step % 16;
            int n;
            if (e->channel != ch) continue;
            if (step > cursor) out[pos++] = (uint8_t)(128 | (step - cursor));
            out[pos++] = e->opcode;
            n = arg_length(e->opcode);
            if (n) out[pos++] = (uint8_t)e->value;
            if (n == 2) out[pos++] = (uint8_t)(e->value >> 8);
            cursor = step;
        }
        out[pos++] = (uint8_t)(128 | (16 - cursor));
    }
    return pos;
}

int ms2_write_song(const ms2_song *s,
                   int (*sink)(void *, const uint8_t *, size_t), void *ctx,
                   char *error, size_t error_size)
{
    static const uint8_t signature[8] = {0x4d,0x53,0xc2,0xb2,13,10,0,26};
    uint8_t buf[CHUNK_MAX], block[PATTERN_MAX];
    size_t i, first = 0, end, used;
    unsigned p, count = 0;
    if (error && error_size) error[0] = 0;
    if (!sink) return fail(error, error_size, "Missing output sink");
    if (validate(s, error, error_size)) return -1;
    if (sink(ctx, signature, 8)) goto io_error;
    memset(buf, 0, 291);
    ascii_field(buf, 65, s->description);
    buf[65] = (uint8_t)s->patterns; buf[66] = 255; buf[67] = (uint8_t)s->timer;
    put16(buf + 68, s->divider);
    buf[71] = buf[72] = (uint8_t)s->channels;
    for (i = 0; i < s->channels; ++i) {
        int pan = s->pan ? s->pan[i] : 0;
        buf[75 + i] = 1;
        buf[117 + i] = s->initial_instruments ? s->initial_instruments[i] : 0;
        buf[159 + i] = (uint8_t)(pan < -7 ? -7 : pan > 7 ? 7 : pan);
    }
    put16(buf + 243, s->tuning_count); put16(buf + 248, s->instrument_count);
    put16(buf + 253, 1); put16(buf + 258, 1);
    put16(buf + 263, s->patterns); put16(buf + 268, 1);
    if (chunk(sink, ctx, 1, buf, 291)) goto io_error;
    put16(buf, s->tuning_count);
    used = s->tuning_count * 208u;
    memcpy(buf + 2, s->tunings, used);
    if (chunk(sink, ctx, 2, buf, used + 2)) goto io_error;
    put16(buf, s->instrument_count);
    used = s->instrument_count * 30u;
    memcpy(buf + 2, s->instruments, used);
    if (chunk(sink, ctx, 3, buf, used + 2)) goto io_error;
    memset(buf, 0, 43); put16(buf, 1);
    memcpy(buf + 27, "Empty Instrument", 16);
    if (chunk(sink, ctx, 4, buf, 43)) goto io_error;
    memset(buf, 0, 38); put16(buf, 1);
    buf[2] = 1; buf[4] = 0x60; buf[5] = buf[6] = 255;
    memcpy(buf + 22, "Empty Instrument", 16);
    if (chunk(sink, ctx, 5, buf, 38)) goto io_error;
    used = 2;
    for (p = 0; p < s->patterns; ++p) {
        size_t length;
        end = first;
        while (end < s->event_count && s->events[end].step / 16 == p) ++end;
        length = pattern(s, first, end, block);
        first = end;
        if (used + length > CHUNK_MAX) {
            put16(buf, count);
            if (chunk(sink, ctx, 6, buf, used)) goto io_error;
            used = 2; count = 0;
        }
        memcpy(buf + used, block, length); used += length; ++count;
    }
    put16(buf, count);
    if (chunk(sink, ctx, 6, buf, used)) goto io_error;
    put16(buf, 1); buf[2] = 0; buf[3] = 10; buf[4] = 2;
    if (chunk(sink, ctx, 8, buf, 5) || chunk(sink, ctx, 0, buf, 0)) goto io_error;
    return 0;
io_error:
    return fail(error, error_size, "Output sink failed");
}
