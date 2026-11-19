#include "ms2_diagnostics.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <inttypes.h>
#include <math.h>

static int problem(char *error, size_t size, const char *message) {
    if (error && size) snprintf(error,size,"%s",message);
    return -1;
}
static FILE *open_output(const char *folder,const char *stem,const char *suffix,char *error,size_t es) {
    size_t a,b,c; char *path; FILE *f;
    if (!folder || !stem || !suffix) { problem(error,es,"Missing diagnostic path"); return NULL; }
    /* Names are basenames, never path expressions. */
    if (!*stem || strchr(stem,'/') || strchr(stem,'\\') || !strcmp(stem,".") || !strcmp(stem,"..")) {
        problem(error,es,"Invalid diagnostic stem"); return NULL;
    }
    a=strlen(folder); b=strlen(stem); c=strlen(suffix);
    if (a>SIZE_MAX-2 || b>SIZE_MAX-a-2 || c>SIZE_MAX-a-b-2) { problem(error,es,"Diagnostic path overflow"); return NULL; }
    path=malloc(a+b+c+2);
    if (!path) { problem(error,es,"Out of memory for diagnostic path"); return NULL; }
    memcpy(path,folder,a); path[a]='/'; memcpy(path+a+1,stem,b); memcpy(path+a+b+1,suffix,c+1);
    f=fopen(path,"wb");
    if (!f && error && es) snprintf(error,es,"Cannot create diagnostic: %s",path);
    free(path); return f;
}
static int close_output(FILE *f,char *error,size_t es) {
    int failed=ferror(f); if (fclose(f)) failed=1;
    return failed ? problem(error,es,"Cannot finish writing diagnostic") : 0;
}
static void json_string(FILE *f,const char *s) {
    const unsigned char *p=(const unsigned char *)(s ? s : ""); fputc('"',f);
    while (*p) {
        unsigned c=*p++;
        if (c=='"' || c=='\\') { fputc('\\',f); fputc((int)c,f); }
        else if (c<32 || c>=127) fprintf(f,"\\u%04x",c);
        else fputc((int)c,f);
    }
    fputc('"',f);
}
static void csv_string(FILE *f,const char *s) {
    fputc('"',f); if (s) for (;*s;++s) { if (*s=='"') fputc('"',f); fputc(*s,f); } fputc('"',f);
}
static void maybe_sample(FILE *f,uint64_t sample,int json) {
    if (sample==NM_UNKNOWN_SAMPLE) fputs(json ? "null" : "unknown",f); else fprintf(f,"%" PRIu64,sample);
}
static const char *family(unsigned f) { static const char *names[]={"BD","SD","TOM","CYM","HH"}; return f<5 ? names[f] : "unknown"; }
static size_t drum_id(const nm_performance *p,size_t index) {
    size_t i,n=0; for (i=0;i<index && i<p->percussion_count;++i) if (p->percussion[i].instance==p->percussion[index].instance) ++n; return n;
}
int mc_dump_native(const nm_performance *p,const char *folder,const char *stem,char *error,size_t es) {
    FILE *f; size_t i,j;
    if (!p) return problem(error,es,"Missing native performance");
#define OPEN(suffix) do { f=open_output(folder,stem,suffix,error,es); if (!f) return -1; } while (0)
#define CLOSE() do { if (close_output(f,error,es)) return -1; } while (0)
    OPEN(".native.writes.csv"); fputs("sample,order,address,instance,reg,value\n",f);
    for(i=0;i<p->write_count;++i) {
        const nm_write *w=&p->writes[i]; fprintf(f,"%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%u,%u,%u\n",w->sample,w->order,w->address,w->instance,w->reg,w->value);
    } CLOSE();
    OPEN(".native.units.csv"); fputs("source_index,instance,channel,start_sample,end_sample,gate_index,sample,order,pitch_hz,volume,voice_index\n",f);
    for(i=0;i<p->unit_count;++i) {
        const nm_unit *u=&p->units[i];
        for(j=0;j<u->point_count;++j) {
            const nm_point *v=&u->points[j];
            fprintf(f,"%zu,%u,%u,%" PRIu64 ",%" PRIu64 ",%u,%" PRIu64 ",%" PRIu64 ",",i,u->instance,u->channel,u->start,u->end,u->gate_index,v->sample,v->order);
            if (isnan(v->pitch_hz)) fputs("unknown",f); else fprintf(f,"%.17g",v->pitch_hz);
            fprintf(f,",%d,%zu\n",v->volume,v->voice);
        }
    } CLOSE();
    OPEN(".native.voices.csv"); fputs("voice_index,instrument,patch0,patch1,patch2,patch3,patch4,patch5,patch6,patch7\n",f);
    for(i=0;i<p->voice_count;++i) { fprintf(f,"%zu,%d",i,p->voices[i].instrument); for(j=0;j<8;++j) fprintf(f,",%d",p->voices[i].patch[j]); fputc('\n',f); } CLOSE();
    OPEN(".native.percussion.csv"); fputs("source_index,event_id,instance,family,start_sample,stop_sample,sample,order,volume\n",f);
    for(i=0;i<p->percussion_count;++i) {
        const nm_percussion *d=&p->percussion[i];
        for(j=0;j<d->point_count;++j) {
            fprintf(f,"%zu,opll:%u:rhythm:%zu,%u,%s,%" PRIu64 ",",i,d->instance,drum_id(p,i),d->instance,family(d->family),d->start); maybe_sample(f,d->stop,0);
            fprintf(f,",%" PRIu64 ",%" PRIu64 ",%d\n",d->points[j].sample,d->points[j].order,d->points[j].volume);
        }
    } CLOSE();
    OPEN(".native_music.json");
    fprintf(f,"{\n  \"format\": \"native-opll-c-v1\",\n  \"sample_rate\": 44100,\n  \"end_sample\": %" PRIu64 ",\n  \"loop_sample\": ",p->end_sample); maybe_sample(f,p->loop_sample,1);
    fputs(",\n  \"loop_order\": ",f); maybe_sample(f,p->loop_order,1);
    fprintf(f,",\n  \"vgm_version\": %" PRIu32 ",\n  \"write_count\": %zu,\n  \"unit_count\": %zu,\n  \"voice_count\": %zu,\n  \"percussion_count\": %zu,\n  \"devices\": [",p->version,p->write_count,p->unit_count,p->voice_count,p->percussion_count);
    for(i=0;i<2;++i) fprintf(f,"%s{\"device_id\":\"opll:%zu\",\"present\":%s,\"clock_hz\":%" PRIu32 ",\"clock_raw\":%" PRIu32 "}",i ? "," : "",i,p->devices[i].present ? "true" : "false",p->devices[i].clock_hz,p->devices[i].clock_raw);
    fputs("],\n  \"unsupported_commands\": [",f);
    for(i=0;i<p->unsupported_count;++i) fprintf(f,"%s{\"opcode\":%u,\"count\":%" PRIu64 ",\"first_address\":%" PRIu64 "}",i ? "," : "",p->unsupported[i].opcode,p->unsupported[i].count,p->unsupported[i].first_address);
    fputs("],\n  \"declared_other_devices\": [",f);
    for(i=0;i<p->unsupported_device_count;++i) fprintf(f,"%s{\"header_offset\":%u,\"clock_raw\":%" PRIu32 "}",i ? "," : "",p->unsupported_devices[i].header_offset,p->unsupported_devices[i].clock_raw);
    fputs("]\n}\n",f); CLOSE();
    return 0;
#undef OPEN
#undef CLOSE
}
static void source_id(FILE *f,const nm_performance *p,const mc_event *e) {
    if (e->percussion && e->source_index<p->percussion_count) fprintf(f,"opll:%u:rhythm:%zu",e->instance,drum_id(p,e->source_index));
    else if (!e->percussion && e->source_index<p->unit_count) {
        const nm_unit *u=&p->units[e->source_index]; fprintf(f,"opll:%u:fm:%u:gate:%u",u->instance,u->channel,u->gate_index);
    }
}
int mc_dump_projection(const mc_projection *q,const nm_performance *p,const char *folder,const char *stem,char *error,size_t es) {
    FILE *f; size_t i; unsigned instance,lane;
    if (!q || !p) return problem(error,es,"Missing projection or native performance");
#define OPEN(suffix) do { f=open_output(folder,stem,suffix,error,es); if (!f) return -1; } while (0)
#define CLOSE() do { if (close_output(f,error,es)) return -1; } while (0)
    OPEN(".ms2.events.csv"); fputs("source_id,device_id,source_channel,source_sample,target_channel,target_step,opcode,value,shift_samples,reason\n",f);
    for(i=0;i<q->event_count;++i) {
        const mc_event *e=&q->diagnostics[i];
        long double shift=q->samples_den ? (long double)e->event.step*(long double)q->samples_num/q->samples_den-(long double)e->source_sample : 0;
        source_id(f,p,e);
        fprintf(f,",opll:%u,%d,%" PRIu64 ",%u,%" PRIu32 ",%u,",e->instance,e->source_channel,e->source_sample,e->event.channel,e->event.step,e->event.opcode);
        if(e->event.opcode!=1) fprintf(f,"%u",e->event.value);
        fprintf(f,",%.9Lf,",shift);
        csv_string(f,e->reason); fputc('\n',f);
    } CLOSE();
    OPEN(".ms2.lanes.csv"); fputs("device_id,section,source_channel,instrument_family,target_channel\n",f);
    for(instance=0;instance<2;++instance) for(lane=0;lane<14;++lane) if(q->lanes[instance][lane]>=0) {
        fprintf(f,"opll:%u,%s,%u,%s,%d\n",instance,lane<9 ? "fm" : "rhythm",lane<9 ? lane : lane-9,lane<9 ? "" : family(lane-9),q->lanes[instance][lane]);
    } CLOSE();
    OPEN(".ms2.projection.json");
    fprintf(f,"{\n  \"format\":\"ms2-c-projection-v1\",\n  \"sample_rate\":44100,\n  \"target_step_samples\":{\"numerator\":%" PRIu64 ",\"denominator\":%" PRIu64 "},\n  \"patterns\":%u,\n  \"channels\":%u,\n  \"timer\":%u,\n  \"divider\":%u,\n  \"event_count\":%zu,\n  \"instrument_count\":%u,\n  \"tuning_count\":%u,\n  \"source_end_sample\":%" PRIu64 ",\n  \"source_loop_sample\":",q->samples_num,q->samples_den,q->song.patterns,q->song.channels,q->song.timer,q->song.divider,q->event_count,q->instrument_count,q->tuning_count,p->end_sample);
    maybe_sample(f,p->loop_sample,1); fputs(",\n  \"losses\":[",f);
    for(i=0;i<q->loss_count;++i) {
        const mc_loss *loss=&q->losses[i]; fprintf(f,"%s{\"kind\":",i ? "," : ""); json_string(f,loss->kind);
        fprintf(f,",\"source_index\":%zu,\"source_sample\":%" PRIu64 ",\"target_step\":%" PRIu32 "}",loss->source_index,loss->sample,loss->step);
    }
    fputs("],\n  \"omitted_commands\":[",f);
    for(i=0;i<p->unsupported_count;++i) fprintf(f,"%s{\"opcode\":%u,\"count\":%" PRIu64 ",\"first_address\":%" PRIu64 "}",i ? "," : "",p->unsupported[i].opcode,p->unsupported[i].count,p->unsupported[i].first_address);
    fputs("],\n  \"independent_products\":{\"blueprint\":\"not_ported\",\"midi\":\"not_ported\",\"reference_vgm\":\"not_ported\"},\n  \"validation_boundary\":\"Structural conversion only; editor, emulator and hardware playback unverified\"\n}\n",f); CLOSE();
    return 0;
#undef OPEN
#undef CLOSE
}

/* SHA-256, FIPS 180-4. State is bounded independently of file size. */
typedef struct { uint32_t h[8]; uint64_t bytes; unsigned char block[64]; size_t used; } sha_state;
static uint32_t rotate(uint32_t x,unsigned n) { return (x>>n)|(x<<(32-n)); }
static void sha_block(sha_state *s,const unsigned char b[64]) {
    static const uint32_t k[64]={
        0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
        0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
        0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
        0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
        0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
        0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
        0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
        0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2};
    uint32_t w[64],a,c,d,e,f,g,h,z,t1,t2; unsigned i;
    for(i=0;i<16;++i) w[i]=(uint32_t)b[i*4]<<24|(uint32_t)b[i*4+1]<<16|(uint32_t)b[i*4+2]<<8|b[i*4+3];
    for(i=16;i<64;++i) { uint32_t x=w[i-15],y=w[i-2]; w[i]=(rotate(x,7)^rotate(x,18)^(x>>3))+w[i-16]+(rotate(y,17)^rotate(y,19)^(y>>10))+w[i-7]; }
    a=s->h[0];z=s->h[1];c=s->h[2];d=s->h[3];e=s->h[4];f=s->h[5];g=s->h[6];h=s->h[7];
    for(i=0;i<64;++i) {
        t1=h+(rotate(e,6)^rotate(e,11)^rotate(e,25))+((e&f)^(~e&g))+k[i]+w[i];
        t2=(rotate(a,2)^rotate(a,13)^rotate(a,22))+((a&z)^(a&c)^(z&c));
        h=g;g=f;f=e;e=d+t1;d=c;c=z;z=a;a=t1+t2;
    }
    s->h[0]+=a;s->h[1]+=z;s->h[2]+=c;s->h[3]+=d;s->h[4]+=e;s->h[5]+=f;s->h[6]+=g;s->h[7]+=h;
}
static int sha_add(sha_state *s,const unsigned char *b,size_t count) {
    size_t n;
    if (count>UINT64_MAX/8-s->bytes) return -1;
    s->bytes+=count;
    while(count) {
        n=64-s->used; if(n>count)n=count; memcpy(s->block+s->used,b,n);s->used+=n;b+=n;count-=n;
        if(s->used==64) {sha_block(s,s->block);s->used=0;}
    }
    return 0;
}
int mc_sha256_file(const char *path,char hex[65]) {
    sha_state s={{0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19},0,{0},0};
    FILE *f; unsigned char buffer[8192];size_t got;uint64_t bits;unsigned i;int failed=0;
    static const char digits[]="0123456789abcdef";
    if(!path || !hex)return -1;
    hex[0]=0;f=fopen(path,"rb");if(!f)return -1;
    while((got=fread(buffer,1,sizeof(buffer),f))!=0) if(sha_add(&s,buffer,got)) {failed=1;break;}
    if(ferror(f))failed=1;
    if(fclose(f))failed=1;
    if(failed)return -1;
    bits=s.bytes*8;s.block[s.used++]=0x80;
    if(s.used>56) {memset(s.block+s.used,0,64-s.used);sha_block(&s,s.block);s.used=0;}
    memset(s.block+s.used,0,56-s.used);
    for(i=0;i<8;++i)s.block[63-i]=(unsigned char)(bits>>(i*8));
    sha_block(&s,s.block);
    for(i=0;i<32;++i) {unsigned byte=(s.h[i/4]>>(24-(i%4)*8))&255;hex[i*2]=digits[byte>>4];hex[i*2+1]=digits[byte&15];}
    hex[64]=0;return 0;
}
