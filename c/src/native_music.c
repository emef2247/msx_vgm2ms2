#include "native_music.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <math.h>
#ifdef MS2_HAVE_ZLIB
#include <zlib.h>
#endif

static int fail(char *error, size_t size, const char *format, ...) {
    va_list args;
    if (error && size) { va_start(args, format); vsnprintf(error, size, format, args); va_end(args); }
    return 0;
}
static uint32_t le32(const unsigned char *b) {
    return (uint32_t)b[0] | (uint32_t)b[1]<<8 | (uint32_t)b[2]<<16 | (uint32_t)b[3]<<24;
}
static unsigned le16(const unsigned char *b) { return b[0] | (unsigned)b[1]<<8; }
static void *append(void **array, size_t *count, size_t item_size) {
    void *next;
    if (*count >= SIZE_MAX/item_size) return NULL;
    next = realloc(*array, (*count+1)*item_size);
    if (!next) return NULL;
    *array = next;
    next = (unsigned char *)next + *count*item_size;
    memset(next, 0, item_size); ++*count;
    return next;
}
void nm_free(nm_performance *p) {
    size_t i;
    if (!p) return;
    for (i=0;i<p->unit_count;++i) free(p->units[i].points);
    for (i=0;i<p->percussion_count;++i) free(p->percussion[i].points);
    free(p->units); free(p->percussion); free(p->voices); free(p->writes);
    free(p->unsupported); free(p->unsupported_devices);
    memset(p,0,sizeof(*p));
}
static int unsupported(nm_performance *p, unsigned op, size_t at) {
    size_t i; nm_unsupported *u;
    for (i=0;i<p->unsupported_count;++i) if (p->unsupported[i].opcode==op) {
        if (p->unsupported[i].count==UINT64_MAX) return 0;
        ++p->unsupported[i].count; return 1;
    }
    u=append((void **)&p->unsupported,&p->unsupported_count,sizeof(*u));
    if (!u) return 0;
    u->opcode=op; u->count=1; u->first_address=at; return 1;
}
typedef struct { unsigned char reg[64], known[64]; size_t active[9], drums[5]; unsigned gate_count[9]; } chip_state;
static int same_pitch(double a, double b) { return (isnan(a)&&isnan(b)) || a==b; }
static int apply(nm_performance *p, chip_state *s, unsigned instance, unsigned reg, unsigned value,
                 uint64_t sample, uint64_t order, size_t address) {
    nm_write *write; unsigned old_rhythm, rhythm, ch, i;
    static const unsigned bits[5]={16,8,4,2,1};
    write=append((void **)&p->writes,&p->write_count,sizeof(*write));
    if (!write) return 0;
    write->sample=sample; write->order=order; write->address=address;
    write->instance=instance; write->reg=reg; write->value=value;
    p->devices[instance].present=1;
    /* The inherited native decoder retains the actual register byte, including reserved addresses. */
    if (reg>=64) return 1;
    old_rhythm=s->reg[14]; s->reg[reg]=(unsigned char)value; s->known[reg]=1; rhythm=s->reg[14];
    for (ch=0;ch<9;++ch) {
        nm_unit *u; nm_point point, *last; nm_voice voice, *v; size_t vi;
        int enabled=(s->reg[0x20+ch]&16) && !(ch>=6 && (rhythm&32));
        if (!enabled) {
            if (s->active[ch]!=NM_NO_INDEX) { p->units[s->active[ch]].end=sample; s->active[ch]=NM_NO_INDEX; }
            continue;
        }
        if (s->active[ch]==NM_NO_INDEX) {
            u=append((void **)&p->units,&p->unit_count,sizeof(*u)); if (!u) return 0;
            u->instance=instance; u->channel=ch; u->gate_index=s->gate_count[ch]++; u->start=sample; u->end=sample;
            s->active[ch]=p->unit_count-1;
        }
        u=&p->units[s->active[ch]];
        voice.instrument=s->known[0x30+ch] ? s->reg[0x30+ch]>>4 : -1;
        for (i=0;i<8;++i) voice.patch[i]=(voice.instrument<=0 && s->known[i]) ? s->reg[i] : -1;
        for (vi=0;vi<p->voice_count;++vi) {
            if (p->voices[vi].instrument==voice.instrument && !memcmp(p->voices[vi].patch,voice.patch,sizeof(voice.patch))) break;
        }
        if (vi==p->voice_count) {
            v=append((void **)&p->voices,&p->voice_count,sizeof(*v)); if (!v) return 0; *v=voice;
        }
        point.sample=sample; point.order=order; point.voice=vi;
        point.volume=s->known[0x30+ch] ? s->reg[0x30+ch]&15 : -1;
        point.pitch_hz=NAN;
        if (s->known[0x10+ch] && s->known[0x20+ch] && p->devices[instance].clock_hz) {
            unsigned high=s->reg[0x20+ch], fnum=s->reg[0x10+ch]|((high&1)<<8), block=(high>>1)&7;
            point.pitch_hz=(double)p->devices[instance].clock_hz/72.0*fnum*(1u<<block)/524288.0;
        }
        last=u->point_count ? &u->points[u->point_count-1] : NULL;
        if (!last || last->voice!=point.voice || last->volume!=point.volume || !same_pitch(last->pitch_hz,point.pitch_hz)) {
            last=append((void **)&u->points,&u->point_count,sizeof(*last)); if (!last) return 0; *last=point;
        }
    }
    if (reg==14) for (i=0;i<5;++i) {
        unsigned old=(old_rhythm&32) ? old_rhythm&31 : 0, next=(rhythm&32) ? rhythm&31 : 0;
        if ((old&bits[i]) && !(next&bits[i]) && s->drums[i]!=NM_NO_INDEX) {
            p->percussion[s->drums[i]].stop=sample; s->drums[i]=NM_NO_INDEX;
        }
        if ((next&bits[i]) && !(old&bits[i])) {
            nm_percussion *d=append((void **)&p->percussion,&p->percussion_count,sizeof(*d)); if (!d) return 0;
            d->instance=instance; d->family=i; d->start=sample; d->stop=NM_UNKNOWN_SAMPLE; s->drums[i]=p->percussion_count-1;
        }
    }
    for (i=0;i<5;++i) if (s->drums[i]!=NM_NO_INDEX) {
        static const unsigned regs[5]={0x36,0x37,0x38,0x38,0x37};
        nm_percussion *d=&p->percussion[s->drums[i]]; nm_volume_point *v;
        int volume=s->known[regs[i]] ? ((i==2 || i==4) ? s->reg[regs[i]]>>4 : s->reg[regs[i]]&15) : -1;
        if (!d->point_count || d->points[d->point_count-1].volume!=volume) {
            v=append((void **)&d->points,&d->point_count,sizeof(*v)); if (!v) return 0;
            v->sample=sample; v->order=order; v->volume=volume;
        }
    }
    return 1;
}
static int load(const char *path, unsigned char **bytes, size_t *length, char *error, size_t es) {
    FILE *f=fopen(path,"rb"); unsigned char head[2], *data=NULL; size_t count=0, cap=65536;
    if (!f) return fail(error,es,"Cannot open input: %s",path);
    if (fread(head,1,2,f)!=2) { fclose(f); return fail(error,es,"Input is truncated"); }
    rewind(f);
    if (head[0]==0x1f && head[1]==0x8b) {
#ifdef MS2_HAVE_ZLIB
        gzFile gz; int got;
        fclose(f); gz=gzopen(path,"rb"); if (!gz) return fail(error,es,"Cannot open compressed input");
        data=malloc(cap); if (!data) { gzclose(gz); return fail(error,es,"Out of memory"); }
        for (;;) {
            if (count==cap) {
                unsigned char *next;
                if (cap>SIZE_MAX/2) { free(data); gzclose(gz); return fail(error,es,"Input size overflow"); }
                cap*=2; next=realloc(data,cap); if (!next) { free(data); gzclose(gz); return fail(error,es,"Out of memory"); } data=next;
            }
            got=gzread(gz,data+count,(unsigned)((cap-count)>65536 ? 65536 : cap-count));
            if (got<0) { free(data); gzclose(gz); return fail(error,es,"Malformed compressed input"); }
            if (!got) break;
            count+=(size_t)got;
        }
        if (gzclose(gz)!=Z_OK) { free(data); return fail(error,es,"Malformed compressed input trailer"); }
#else
        fclose(f); return fail(error,es,"Compressed VGZ input requires zlib support (MS2_HAVE_ZLIB)");
#endif
    } else {
        size_t got;
        data=malloc(cap); if (!data) { fclose(f); return fail(error,es,"Out of memory"); }
        for (;;) {
            if (count==cap) {
                unsigned char *next;
                if (cap>SIZE_MAX/2) { free(data); fclose(f); return fail(error,es,"Input size overflow"); }
                cap*=2; next=realloc(data,cap); if (!next) { free(data); fclose(f); return fail(error,es,"Out of memory"); } data=next;
            }
            got=fread(data+count,1,cap-count,f); count+=got;
            if (!got) break;
        }
        if (ferror(f)) { free(data); fclose(f); return fail(error,es,"Cannot read input"); }
        fclose(f);
    }
    *bytes=data; *length=count; return 1;
}
int nm_read_vgm(const char *path, nm_performance *p, char *error, size_t es) {
    unsigned char *b=NULL; size_t n=0, end, pos, data_start, i; uint64_t samples=0, order=0, loop=0;
    unsigned waits[2]={735,882}; chip_state states[2]; int ended=0;
    /* Clock fields only; interface fields must never be mistaken for additional chips. */
    static const unsigned clock_offsets[]={0x0c,0x2c,0x30,0x38,0x40,0x44,0x48,0x4c,0x50,0x54,0x58,0x5c,0x60,0x64,0x68,0x6c,0x70,0x74,0x80,0x84,0x88,0x8c,0x90,0x98,0x9c,0xa0,0xa4,0xa8,0xac,0xb0,0xb4,0xb8,0xc0,0xc4,0xc8,0xcc,0xd0,0xd8,0xdc,0xe0,0xe4};
    if (!p) return fail(error,es,"Missing performance output");
    memset(p,0,sizeof(*p)); p->loop_sample=NM_UNKNOWN_SAMPLE; p->loop_order=NM_UNKNOWN_SAMPLE;
    if (error && es) error[0]=0;
    if (!load(path,&b,&n,error,es)) return 0;
#define BAD(...) do { fail(error,es,__VA_ARGS__); goto bad; } while (0)
#define NEED(k) do { if ((k)>end-pos) BAD("Truncated VGM command at 0x%llx",(unsigned long long)pos); } while (0)
    if (n<0x40 || memcmp(b,"Vgm ",4)) BAD("Invalid or truncated VGM header");
    p->version=le32(b+8); end=n;
    if (le32(b+4)) { uint64_t e=(uint64_t)le32(b+4)+4; if (e>n || e<0x40) BAD("Invalid VGM EOF offset"); end=(size_t)e; }
    data_start=0x40;
    if (p->version>=0x150 && le32(b+0x34)) {
        uint64_t start=(uint64_t)le32(b+0x34)+0x34;
        if (start>SIZE_MAX) BAD("VGM data offset overflow");
        data_start=(size_t)start;
    }
    if (data_start<0x40 || data_start>=end) BAD("VGM data offset outside file");
    if (le32(b+0x1c)) loop=(uint64_t)le32(b+0x1c)+0x1c;
    for (i=0;i<2;++i) {
        size_t j; p->devices[i].clock_raw=le32(b+0x10); p->devices[i].clock_hz=le32(b+0x10)&0x3fffffff;
        memset(&states[i],0,sizeof(states[i]));
        for (j=0;j<9;++j) states[i].active[j]=NM_NO_INDEX;
        for (j=0;j<5;++j) states[i].drums[j]=NM_NO_INDEX;
    }
    for (i=0;i<sizeof(clock_offsets)/sizeof(clock_offsets[0]);++i) {
        unsigned at=clock_offsets[i]; uint32_t raw;
        if (at+4>data_start) continue;
        raw=le32(b+at);
        if (raw&0x3fffffff) {
            nm_unsupported_device *d=append((void **)&p->unsupported_devices,&p->unsupported_device_count,sizeof(*d));
            if (!d) BAD("Out of memory");
            d->header_offset=at; d->clock_raw=raw;
        }
    }
    for (pos=data_start;pos<end;) {
        unsigned cmd=b[pos]; size_t size=1; uint64_t wait=0; int omitted=0;
        if (loop==pos) { p->loop_sample=samples; p->loop_order=order; }
        if (cmd==0x61) { size=3; NEED(size); wait=le16(b+pos+1); }
        else if (cmd==0x62 || cmd==0x63) wait=waits[cmd-0x62];
        else if (cmd>=0x70 && cmd<=0x7f) wait=(cmd&15)+1;
        else if (cmd>=0x80 && cmd<=0x8f) { wait=cmd&15; omitted=1; }
        else if (cmd==0x64) {
            size=4; NEED(size); if (b[pos+1]!=0x62 && b[pos+1]!=0x63) BAD("Invalid wait override at 0x%llx",(unsigned long long)pos);
            waits[b[pos+1]-0x62]=le16(b+pos+2);
        } else if (cmd==0x66) { ended=1; break; }
        else if (cmd==0x67) {
            uint32_t length; size=7; NEED(size);
            if (b[pos+1]!=0x66) BAD("Invalid data block at 0x%llx",(unsigned long long)pos);
            length=le32(b+pos+3)&0x7fffffff;
            if (length>end-pos-7) BAD("Truncated data block at 0x%llx",(unsigned long long)pos);
            size+=length; omitted=1;
        } else if (cmd==0x68) { size=12; NEED(size); if (b[pos+1]!=0x66) BAD("Invalid PCM RAM command at 0x%llx",(unsigned long long)pos); omitted=1; }
        else if (cmd==0x51 || cmd==0xa1) {
            size=3; NEED(size);
            if (!apply(p,&states[cmd==0xa1],cmd==0xa1,b[pos+1],b[pos+2],samples,order,pos)) BAD("Out of memory");
        } else if (cmd==0x30 || cmd==0x31 || cmd==0x3f || cmd==0x4f || cmd==0x50) { size=2; omitted=1; }
        else if (cmd==0x40 || (cmd>=0x52 && cmd<=0x5f) || (cmd>=0xa0 && cmd<=0xbf)) { size=3; omitted=1; }
        else if ((cmd>=0xc0 && cmd<=0xc8) || (cmd>=0xd0 && cmd<=0xd6)) { size=4; omitted=1; }
        else if (cmd==0xe0 || cmd==0xe1) { size=5; omitted=1; }
        else if (cmd>=0x90 && cmd<=0x95) { static const unsigned sizes[]={5,5,6,11,2,5}; size=sizes[cmd-0x90]; omitted=1; }
        else BAD("Unknown VGM opcode 0x%02x at 0x%llx",cmd,(unsigned long long)pos);
        NEED(size);
        if (omitted && !unsupported(p,cmd,pos)) BAD("Out of memory");
        if (wait>UINT64_MAX-samples || order==UINT64_MAX) BAD("VGM time/order overflow at 0x%llx",(unsigned long long)pos);
        samples+=wait; ++order; pos+=size;
    }
    if (!ended) BAD("VGM stream has no end command");
    p->end_sample=samples;
    for (i=0;i<2;++i) { unsigned ch; for (ch=0;ch<9;++ch) if (states[i].active[ch]!=NM_NO_INDEX) p->units[states[i].active[ch]].end=samples; }
    free(b); return 1;
bad:
    free(b); nm_free(p); return 0;
#undef NEED
#undef BAD
}
