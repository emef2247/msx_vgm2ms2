#include "ms2_binary.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static uint8_t output[1024 * 1024];
static size_t output_size;
static int sink(void *ctx, const uint8_t *data, size_t size)
{
    (void)ctx;
    assert(size <= sizeof(output) - output_size);
    memcpy(output + output_size, data, size);
    output_size += size;
    return 0;
}
static int broken_sink(void *ctx, const uint8_t *data, size_t size)
{
    (void)ctx; (void)data; (void)size;
    return 1;
}
static unsigned word(const uint8_t *p) { return p[0] + 256u * p[1]; }
static uint8_t tuning[208], instrument[30];
static const uint8_t patch[8] = {0x71,0x61,0x1e,0x1f,0xd3,1,0x99,0};
static ms2_song base_song(void)
{
    ms2_song s;
    memset(&s, 0, sizeof(s));
    s.description = "Synthetic C99 MS2";
    s.patterns = 2; s.channels = 1; s.divider = 0x0c00;
    s.tunings = tuning; s.tuning_count = 1;
    s.instruments = instrument; s.instrument_count = 1;
    return s;
}
static void expect_bad(ms2_song *s)
{
    char error[128];
    output_size = 0;
    assert(ms2_write_song(s, sink, NULL, error, sizeof(error)) == -1);
    assert(error[0] && !output_size);
}
static void test_small(const char *path)
{
    ms2_event events[] = {{0,0,4,0}, {0,0,5,12}, {0,0,0,48}, {16,0,1,0}};
    const uint8_t expected[] = {2,0,4,0,5,12,0,48,144,1,144};
    ms2_song s = base_song();
    size_t pos = 8;
    unsigned kinds[] = {1,2,3,4,5,6,8,0}, index = 0;
    char error[128];
    s.events = events; s.event_count = 4;
    output_size = 0;
    assert(ms2_write_song(&s, sink, NULL, error, sizeof(error)) == 0 && !error[0]);
    assert(!memcmp(output, "MS\xc2\xb2\r\n\0\x1a", 8));
    while (pos < output_size) {
        unsigned kind = output[pos], size = word(output + pos + 2);
        assert(index < 8 && kind == kinds[index++] && !output[pos+1]);
        pos += 4;
        assert(pos + size <= output_size);
        if (kind == 1) {
            assert(size == 291 && output[pos+65] == 2 && output[pos+66] == 255);
            assert(word(output+pos+243) == 1 && word(output+pos+263) == 2);
        }
        if (kind == 6) assert(size == sizeof(expected) && !memcmp(output+pos, expected, size));
        pos += size;
    }
    assert(index == 8 && pos == output_size);
    if (path) {
        FILE *f = fopen(path, "wb");
        assert(f && fwrite(output, 1, output_size, f) == output_size);
        assert(!fclose(f));
    }
    assert(ms2_write_song(&s, broken_sink, NULL, error, sizeof(error)) == -1);
    assert(strstr(error, "sink"));
}
static void test_rejections(void)
{
    ms2_song s = base_song();
    ms2_event events[6] = {{0,0,5,1}, {0,0,5,2}, {0,0,5,3},
                           {0,0,5,4}, {0,0,5,5}, {0,0,5,6}};
    s.patterns = 256; expect_bad(&s); s.patterns = 2;
    s.channels = 19; expect_bad(&s); s.channels = 1;
    s.tuning_count = 79; expect_bad(&s); s.tuning_count = 1;
    s.instrument_count = 257; expect_bad(&s); s.instrument_count = 1;
    s.timer = 256; expect_bad(&s); s.timer = 0;
    s.events = events; s.event_count = 6; expect_bad(&s);
    s.event_count = 2; events[0].step = 1; expect_bad(&s); events[0].step = 0;
    events[1].step = 32; expect_bad(&s); events[1].step = 0;
    events[1].channel = 1; expect_bad(&s); events[1].channel = 0;
    events[1].opcode = 13; expect_bad(&s);
    events[1].opcode = 0; events[1].value = 96; expect_bad(&s);
    events[1].opcode = 4; events[1].value = 1; expect_bad(&s);
    events[1].opcode = 1; events[1].value = 1; expect_bad(&s);
    events[1].opcode = 3; events[1].value = 256; expect_bad(&s);
    events[1].opcode = 5; events[1].value = 64; expect_bad(&s);
    s.events = NULL; expect_bad(&s);
}
static void test_dense(const char *path)
{
    static ms2_event events[64 * 16 * 18 * 5];
    ms2_song s = base_song();
    size_t n = 0, pos, decoded = 0;
    unsigned step, ch, k, chunks = 0, patterns = 0;
    char error[128];
    for (step = 0; step < 64 * 16; ++step)
        for (ch = 0; ch < 18; ++ch)
            for (k = 0; k < 5; ++k) {
                events[n].step = step; events[n].channel = (uint8_t)ch;
                events[n].opcode = 5; events[n++].value = (uint16_t)k;
            }
    s.patterns = 64; s.channels = 18; s.events = events; s.event_count = n;
    output_size = 0;
    assert(!ms2_write_song(&s, sink, NULL, error, sizeof(error)));
    pos = 8;
    while (pos < output_size) {
        unsigned kind = output[pos], size = word(output + pos + 2);
        size_t end = pos + 4 + size;
        assert(size <= 16384 && end <= output_size);
        pos += 4;
        if (kind == 6) {
            unsigned p, count = word(output + pos);
            ++chunks; patterns += count; pos += 2;
            for (p = 0; p < count; ++p)
                for (ch = 0; ch < 18; ++ch)
                    for (step = 0; step < 16; ++step) {
                        for (k = 0; k < 5; ++k) {
                            assert(pos + 2 <= end);
                            assert(output[pos++] == 5 && output[pos++] == k);
                            ++decoded;
                        }
                        assert(pos < end && output[pos++] == 129);
                    }
            assert(pos == end);
        }
        pos = end;
    }
    assert(chunks > 1 && patterns == 64 && decoded == n);
    if (path) {
        FILE *f = fopen(path, "wb");
        assert(f && fwrite(output, 1, output_size, f) == output_size);
        assert(!fclose(f));
    }
}
int main(int argc, char **argv)
{
    unsigned bit;
    ms2_equal_tuning(tuning);
    assert(word(tuning+190) == 95*128 && !memcmp(tuning+192, "Equal Temp.     ", 16));
    for (bit = 0; bit < 5; ++bit) {
        uint8_t p[8] = {0}, out[30];
        p[3] = (uint8_t)(1u << bit); ms2_pack_opll(p, "Bit", out);
        assert(out[11] == (bit == 3) && out[12] == (bit == 4));
        assert(out[13] == (bit < 3 ? 2u << bit : 0));
    }
    ms2_pack_opll(patch, "Test patch", instrument);
    assert(ms2_volume(15,0,-1) == 60 && ms2_volume(15,1,0) == 63);
    assert(ms2_volume(5,1,24) == 8 && ms2_volume(5,1,48) == 10);
    assert(ms2_volume(5,1,84) == 7 && ms2_volume(0,1,84) == 0);
    assert(ms2_volume(16,1,48) == -1 && ms2_volume(1,1,96) == -1);
    test_small(argc > 1 ? argv[1] : NULL);
    test_rejections();
    test_dense(argc > 2 ? argv[2] : NULL);
    puts("MS2 binary tests passed");
    return 0;
}
