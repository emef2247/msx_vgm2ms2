#include "ms2_project.h"
#include "ms2_presets.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint64_t gcd64(uint64_t a,uint64_t b) { while(b) {uint64_t c=a%b;a=b;b=c;} return a; }
static int multiply(uint64_t a,uint64_t b,uint64_t *v) { if(b && a>UINT64_MAX/b)return -1;*v=a*b;return 0; }
int mc_ratio(uint64_t a,uint64_t b,uint64_t d,int rounding,uint64_t *out) {
    uint64_t q=0,r=0,whole,base; int bit;
    if(!out || !d || rounding<0 || rounding>2)return -1;
    whole=b/d;b%=d;if(multiply(a,whole,&base))return -1;
    for(bit=63;bit>=0;--bit) {
        if(q>UINT64_MAX/2)return -1;
        q*=2;
        if(r>=d-r) {r-=d-r;if(q==UINT64_MAX)return -1;++q;} else r*=2;
        if((a>>bit)&1) {
            if(r>=d-b) {r-=d-b;if(q==UINT64_MAX)return -1;++q;} else r+=b;
        }
    }
    if(base>UINT64_MAX-q)return -1;
    q+=base;
    if((rounding==2 && r) || (rounding==1 && (r>d-r || (r==d-r && (q&1))))) {
        if(q==UINT64_MAX)return -1;
        ++q;
    }
    *out=q;return 0;
}
static int fail(mc_projection *p,const char *text) {snprintf(p->error,sizeof p->error,"%s",text);return -1;}
static void *grow(void *old,size_t n,size_t width) {if(n && width>SIZE_MAX/n)return NULL;return realloc(old,n*width);}
static int loss(mc_projection *p,const char *kind,size_t index,uint64_t sample,uint32_t step) {
    mc_loss *a=grow(p->losses,p->loss_count+1,sizeof *a);if(!a)return fail(p,"Out of memory recording loss");
    p->losses=a;a[p->loss_count++]=(mc_loss){kind,index,sample,step};return 0;
}
static int emit(mc_projection *p,size_t index,unsigned instance,int ch,int drum,uint64_t sample,
                unsigned lane,uint32_t step,unsigned op,unsigned val,const char *reason) {
    mc_event *a=grow(p->diagnostics,p->event_count+1,sizeof *a);size_t n=p->event_count;
    if(!a)return fail(p,"Out of memory recording projected event");
    p->diagnostics=a;
    a[n]=(mc_event){{step,(uint8_t)lane,(uint8_t)op,(uint16_t)val},sample,index,n,instance,ch,drum,reason};
    ++p->event_count;return 0;
}
static int decimal(const char *text,uint64_t *num,uint64_t *den) {
    uint64_t n=0,d=1,g;int after=0,digits=0,exp=0,negative=0;const char *s=text;
    if(!s || !*s)return -1;
    if(*s=='+')++s;
    while(*s && *s!='e' && *s!='E') {
        if(*s=='.' && !after) {after=1;++s;continue;}
        if(*s<'0'||*s>'9'||n>(UINT64_MAX-9)/10)return -1;
        n=n*10+(unsigned)(*s-'0');++digits;if(after && multiply(d,10,&d))return -1;++s;
    }
    if(!digits || !n)return -1;
    if(*s) {++s;if(*s=='-'||*s=='+') {negative=*s=='-';++s;}if(!*s)return -1;
        while(*s) {if(*s<'0'||*s>'9'||exp>18)return -1;exp=exp*10+(*s++-'0');}
        if(exp>18)return -1;
        while(exp--) {if(negative) {if(multiply(d,10,&d))return -1;}else if(multiply(n,10,&n))return -1;}
    }
    g=gcd64(n,d);*num=n/g;*den=d/g;return 0;
}
static int step_at(mc_projection *p,uint64_t sample,uint32_t *step) {
    uint64_t v;if(mc_ratio(sample,p->samples_den,p->samples_num,1,&v)||v>UINT32_MAX)return fail(p,"Target step exceeds integer capacity");
    *step=(uint32_t)v;return 0;
}
static int compare64(const void *a,const void *b) {uint64_t x=*(const uint64_t*)a,y=*(const uint64_t*)b;return (x>y)-(x<y);}
static int unit_compare(const void *a,const void *b) {
    const nm_unit *x=*(const nm_unit*const*)a,*y=*(const nm_unit*const*)b;
    char xgate[32], ygate[32];
    if(x->instance!=y->instance)return (x->instance>y->instance)-(x->instance<y->instance);
    if(x->channel!=y->channel)return (x->channel>y->channel)-(x->channel<y->channel);
    if(x->start!=y->start)return (x->start>y->start)-(x->start<y->start);
    snprintf(xgate,sizeof xgate,"%u",x->gate_index);
    snprintf(ygate,sizeof ygate,"%u",y->gate_index);
    return strcmp(xgate,ygate);
}
static int drum_compare(const void *a,const void *b) {
    static const int rank[]={0,3,4,1,2};
    const nm_percussion *x=*(const nm_percussion*const*)a,*y=*(const nm_percussion*const*)b;
    if(x->instance!=y->instance)return (x->instance>y->instance)-(x->instance<y->instance);
    if(x->family!=y->family)return rank[x->family]-rank[y->family];
    return (x->start>y->start)-(x->start<y->start);
}
static unsigned priority(unsigned op) {return op==1?0:op==4?1:op==5?3:2;}
static int event_compare(const void *a,const void *b) {
    const mc_event *x=a,*y=b;
    if(x->event.step!=y->event.step)return (x->event.step>y->event.step)-(x->event.step<y->event.step);
    if(x->event.channel!=y->event.channel)return (int)x->event.channel-y->event.channel;
    if(priority(x->event.opcode)!=priority(y->event.opcode))return (int)priority(x->event.opcode)-(int)priority(y->event.opcode);
    if(x->source_sample!=y->source_sample)return (x->source_sample>y->source_sample)-(x->source_sample<y->source_sample);
    return (x->sequence>y->sequence)-(x->sequence<y->sequence);
}
static const nm_point *point_at(const nm_unit *u,uint64_t sample) {
    const nm_point *v=NULL;size_t i;for(i=0;i<u->point_count;++i)if(u->points[i].sample<=sample)v=&u->points[i];return v;
}
static int pitch(double hz) {
    double x,lo,f;if(!isfinite(hz)||hz<=0)return -1;
    x=69+12*log2(hz/440);lo=floor(x);f=x-lo;if(f>0.5 || (f==0.5 && fmod(lo,2)!=0))++lo;
    lo-=12;return lo>=0 && lo<=95?(int)lo:-1;
}
static int instrument(mc_projection *p,const nm_performance *n,size_t voice,size_t index,uint64_t sample) {
    const nm_voice *v;uint8_t patch[8];size_t i;char name[32];
    if(voice>=n->voice_count)return fail(p,"Invalid native voice reference");
    v=&n->voices[voice];
    if(v->instrument>0) {if(v->instrument>15)return fail(p,"Invalid OPLL preset");return v->instrument-1;}
    if(v->instrument<0 && loss(p,"unwritten_instrument_assumed_custom",index,sample,0))return -1;
    for(i=0;i<8;++i)patch[i]=(uint8_t)(v->patch[i]<0?0:v->patch[i]);
    for(i=0;i<8;++i)if(v->patch[i]<0) {if(loss(p,"unwritten_custom_patch_fields_assumed_reset_zero",index,sample,0))return -1;break;}
    for(i=0;i<p->custom_count;++i)
        if(!memcmp(p->custom_patches[i],patch,8))return (int)p->custom_indices[i];
    if(p->instrument_count>=256)return fail(p,"MS2 instrument event index capacity exceeded");
    memcpy(p->custom_patches[p->custom_count],patch,8);
    p->custom_indices[p->custom_count++]=p->instrument_count;
    snprintf(name,sizeof name,"User %u",p->custom_count);
    ms2_pack_opll(patch,name,p->instruments+p->instrument_count*30);return (int)p->instrument_count++;
}
static int load_library(mc_projection *p,const char *path) {
    FILE *f=fopen(path,"rb");uint8_t *data=NULL;long size;size_t pos=8,instrument_pos=0;unsigned instrument_count=0;int found2=0,found3=0,sentinel=0;
    if(!f)return fail(p,"Cannot open base MS2 library");
    if(fseek(f,0,SEEK_END)|| (size=ftell(f))<8 || fseek(f,0,SEEK_SET)) {fclose(f);return fail(p,"Cannot size MS2 library");}
    data=malloc((size_t)size);if(!data){fclose(f);return fail(p,"Out of memory reading MS2 library");}
    if(fread(data,1,(size_t)size,f)!=(size_t)size) {fclose(f);free(data);return fail(p,"Cannot read MS2 library");}fclose(f);
    if(memcmp(data,"MS\302\262\r\n\0\032",8))goto malformed;
    while(pos+4<=(size_t)size) {
        unsigned kind=data[pos],ver=data[pos+1],length=data[pos+2]|(unsigned)data[pos+3]<<8;pos+=4;
        if(!kind) {if(ver||length||pos!=(size_t)size)goto malformed;sentinel=1;break;}
        if(ver||kind>8||length>16384||length>(size_t)size-pos)goto malformed;
        if(kind==2 || kind==3) {
            unsigned count;if(length<2)goto malformed;count=data[pos]|(unsigned)data[pos+1]<<8;
            if(kind==2) {if(found2++||!count||length!=2+count*208)goto malformed;
                p->tunings=malloc((size_t)count*208);if(!p->tunings){free(data);return fail(p,"Out of memory reading tuning");}
                memcpy(p->tunings,data+pos+2,(size_t)count*208);p->tuning_count=count;
            }else {if(found3++||count<15||length!=2+count*30)goto malformed;
                instrument_pos=pos+2;instrument_count=count;
                memcpy(p->instruments,data+pos+2,15*30);
            }
        }
        pos+=length;
    }
    if(!sentinel||!found2||!found3){free(data);return fail(p,"Incomplete base MS2 library");}
    {size_t i;for(i=0;i<instrument_count;++i)if(data[instrument_pos+i*30]>=p->tuning_count){free(data);return fail(p,"Invalid instrument tuning reference");}}
    free(data);
    return 0;
malformed:free(data);return fail(p,"Malformed or split base MS2 library");
}
static int clock_grid(mc_projection *p,const nm_performance *n,const mc_options *o) {
    uint64_t hz=(o->timer || o->pal)?UINT64_C(50214039335288):UINT64_C(59988527908187);
    uint64_t divider=0,bn,bd,a,b,c,d,g,requested,capacity,mode=0,modecount=0;unsigned lane;
    if(decimal(o->bpm?o->bpm:"120",&bn,&bd))return fail(p,"BPM must be a positive representable decimal");
    if(o->ticks_per_step) {
        if(decimal(o->ticks_per_step,&a,&b)||mc_ratio(a,256,b,1,&divider))return fail(p,"Invalid ticks per step");
    }else {
        a=hz;b=3840;c=bd;d=UINT64_C(1000000000000);
        g=gcd64(a,bn);a/=g;bn/=g;g=gcd64(b,bn);b/=g;bn/=g;g=gcd64(c,bn);c/=g;bn/=g;
        g=gcd64(a,d);a/=g;d/=g;g=gcd64(b,d);b/=g;d/=g;g=gcd64(c,d);c/=g;d/=g;
        if(multiply(d,bn,&d)||multiply(b,c,&b)||mc_ratio(a,b,d,1,&requested))return fail(p,"BPM target ratio exceeds integer capacity");
        if(requested<256)requested=256;
        {uint64_t *values=NULL;size_t value_count=0,i,j;
            for(lane=0;lane<p->song.channels;++lane) {
                uint64_t *starts=NULL;size_t count=0;
                for(i=0;i<n->unit_count;++i)if(p->lanes[n->units[i].instance][n->units[i].channel]==(int)lane){
                    uint64_t *tmp=grow(starts,count+1,sizeof *tmp);if(!tmp){free(starts);free(values);return fail(p,"Out of memory choosing grid");}starts=tmp;starts[count++]=n->units[i].start;}
                for(i=0;i<n->percussion_count;++i)if(p->lanes[n->percussion[i].instance][9+n->percussion[i].family]==(int)lane){
                    uint64_t *tmp=grow(starts,count+1,sizeof *tmp);if(!tmp){free(starts);free(values);return fail(p,"Out of memory choosing grid");}starts=tmp;starts[count++]=n->percussion[i].start;}
                if(count)qsort(starts,count,sizeof *starts,compare64);
                for(i=1;i<count;++i)if(starts[i]!=starts[i-1]) {uint64_t value;
                    if(mc_ratio(starts[i]-starts[i-1],hz,UINT64_C(44100000000000000),1,&value)){free(starts);free(values);return fail(p,"Onset interval ratio overflow");}
                    if(value) {uint64_t *tmp=grow(values,value_count+1,sizeof *tmp);if(!tmp){free(starts);free(values);return fail(p,"Out of memory choosing grid");}values=tmp;values[value_count++]=value;}}
                free(starts);
            }
            if(value_count)qsort(values,value_count,sizeof *values,compare64);
            for(i=0;i<value_count;i=j) {for(j=i+1;j<value_count && values[j]==values[i];++j){}if(j-i>modecount){modecount=j-i;mode=values[i];}}
            free(values);
        }
        if(mode) {uint64_t ticks=mode/2;if(ticks<1)ticks=1;if(ticks<=UINT64_MAX/256 && ticks*256<requested)requested=ticks*256;}
        if(mc_ratio(n->end_sample,hz,UINT64_C(172265625000000)*254*16,2,&capacity))return fail(p,"Song duration exceeds target capacity");
        divider=requested>capacity?requested:capacity;
    }
    if(divider<1||divider>65535)return fail(p,"MS2 timer divider is outside 16-bit 8.8 range");
    p->song.divider=(unsigned)divider;p->samples_num=UINT64_C(172265625000000)*divider;p->samples_den=hz;
    g=gcd64(p->samples_num,p->samples_den);p->samples_num/=g;p->samples_den/=g;return 0;
}
static int validate_native(const nm_performance *n,mc_projection *p) {
    size_t i,j;
    if((n->unit_count&&!n->units)||(n->percussion_count&&!n->percussion)||
       (n->voice_count&&!n->voices))return fail(p,"Missing native arrays");
    for(i=0;i<n->voice_count;++i) {
        const nm_voice *v=n->voices+i;
        if(v->instrument < -1 || v->instrument>15)return fail(p,"Invalid native instrument");
        for(j=0;j<8;++j)if(v->patch[j] < -1 || v->patch[j]>255)return fail(p,"Invalid native patch byte");
    }
    for(i=0;i<n->unit_count;++i) {
        const nm_unit *u=n->units+i;
        if(u->instance>=2 || u->channel>=9 || u->start>u->end || u->end>n->end_sample)
            return fail(p,"Invalid native unit bounds");
        if(u->point_count==SIZE_MAX || (u->point_count&&!u->points))return fail(p,"Invalid native unit curve");
        for(j=0;j<u->point_count;++j) {
            const nm_point *v=u->points+j;
            if((j && v->sample<u->points[j-1].sample)||v->sample>n->end_sample||
               v->volume < -1 || v->volume>15 || (v->voice!=NM_NO_INDEX && v->voice>=n->voice_count))
                return fail(p,"Invalid native unit control");
        }
    }
    for(i=0;i<n->percussion_count;++i) {
        const nm_percussion *e=n->percussion+i;
        if(e->instance>=2 || e->family>=5 || e->start>n->end_sample ||
           (e->stop!=NM_UNKNOWN_SAMPLE && (e->stop<e->start || e->stop>n->end_sample)))
            return fail(p,"Invalid native percussion bounds");
        if(e->point_count&&!e->points)return fail(p,"Missing percussion curve");
        for(j=0;j<e->point_count;++j)
            if((j&&e->points[j].sample<e->points[j-1].sample)||e->points[j].sample>n->end_sample||
               e->points[j].volume < -1 || e->points[j].volume>15)
                return fail(p,"Invalid native percussion control");
    }
    return 0;
}
int mc_project(const nm_performance *n,const mc_options *o,const char *stem,mc_projection *p) {
    unsigned instance,ch,lane=0,druminst[5]={0},cursor[18]={0},last=0;size_t i,j,k;
    const nm_unit **units=NULL;const nm_percussion **drums=NULL;int present[2][14]={{0}};
    if(!p)return -1;
    memset(p,0,sizeof *p);
    if(!n || !o)return fail(p,"Missing native performance or projection options");
    p->song.description=stem;p->song.timer=o->timer;
    if(validate_native(n,p))return -1;
    if(o->timer>1)return fail(p,"Invalid timer selection");
    if(n->unsupported_count && !o->force)return fail(p,"Other source writes need --force for explicit OPLL-only projection");
    if(!n->unit_count && !n->percussion_count)return fail(p,"No OPLL melody or percussion available for MS2");
    for(i=0;i<n->unit_count;++i)present[n->units[i].instance][n->units[i].channel]=1;
    for(i=0;i<n->percussion_count;++i)present[n->percussion[i].instance][9+n->percussion[i].family]=1;
    for(instance=0;instance<2;++instance)for(ch=0;ch<14;++ch)p->lanes[instance][ch]=-1;
    for(instance=0;instance<2;++instance) {static const unsigned order[]={0,1,2,3,4,5,6,7,8,9,12,13,10,11};
        for(j=0;j<14;++j)if(present[instance][order[j]]) {if(lane==18)return fail(p,"MS2 channel capacity exceeds 18");p->lanes[instance][order[j]]=(int)lane++;}}
    p->song.channels=lane;if(clock_grid(p,n,o))return -1;
    p->instruments=malloc(256*30);if(!p->instruments)return fail(p,"Out of memory allocating instruments");
    p->instrument_count=15;
    if(o->base_ms2) {if(load_library(p,o->base_ms2))return -1;}else {
        p->tunings=malloc(208);if(!p->tunings)return fail(p,"Out of memory allocating tuning");p->tuning_count=1;ms2_equal_tuning(p->tunings);memcpy(p->instruments,mc_presets,15*30);}
    {static const unsigned order[]={0,3,4,1,2};for(j=0;j<5;++j) {int used=0;ch=order[j];for(i=0;i<n->percussion_count;++i)if(n->percussion[i].family==ch)used=1;
        if(used){druminst[ch]=p->instrument_count;memcpy(p->instruments+p->instrument_count++*30,mc_drums[ch],30);}}}
    units=grow(NULL,n->unit_count,sizeof *units);drums=grow(NULL,n->percussion_count,sizeof *drums);
    if((n->unit_count&&!units)||(n->percussion_count&&!drums)){free(units);free(drums);return fail(p,"Out of memory ordering units");}
    for(i=0;i<n->unit_count;++i)units[i]=n->units+i;
    for(i=0;i<n->percussion_count;++i)drums[i]=n->percussion+i;
    if(n->unit_count)qsort(units,n->unit_count,sizeof *units,unit_compare);
    if(n->percussion_count)qsort(drums,n->percussion_count,sizeof *drums,drum_compare);
    for(i=0;i<n->unit_count;++i) {
        const nm_unit *u=units[i];size_t index=(size_t)(u-n->units);uint32_t start,stop,*steps=NULL;uint64_t *samples=NULL;size_t count=0;int prevnote=-1,prevvoice=-1,prevvolume=-1;
        lane=(unsigned)p->lanes[u->instance][u->channel];
        if(u->start==u->end) {if(loss(p,"zero_duration_source_gate_not_sounded",index,u->start,0))goto failed;continue;}
        if(step_at(p,u->start,&start)||step_at(p,u->end,&stop))goto failed;
        if(start<cursor[lane])start=cursor[lane];
        if(stop<=start){if(start==UINT32_MAX){fail(p,"Target gate step overflow");goto failed;}stop=start+1;}
        steps=grow(NULL,u->point_count+1,sizeof *steps);samples=grow(NULL,u->point_count+1,sizeof *samples);
        if(!steps||!samples){free(steps);free(samples);fail(p,"Out of memory projecting controls");goto failed;}
        for(j=0;j<=u->point_count;++j) {
            uint64_t sample=j?u->points[j-1].sample:u->start;uint32_t at;
            if(j && (sample<=u->start||sample>=u->end))continue;
            if(j>1 && sample==u->points[j-2].sample)continue;
            if(step_at(p,sample,&at)){free(steps);free(samples);goto failed;}if(at<start)at=start;if(at>=stop)at=stop-1;
            if(count && steps[count-1]==at) {if(loss(p,"same_step_internal_controls_settle_to_last",index,sample,at)){free(steps);free(samples);goto failed;}samples[count-1]=sample;}
            else {steps[count]=at;samples[count++]=sample;}
        }
        for(j=0;j<count;++j) {
            const nm_point *v=point_at(u,samples[j]);int note,voice,volume,level;
            if(!v || (note=pitch(v->pitch_hz))<0){free(steps);free(samples);fail(p,"Sounding native pitch missing or outside MS2 range");goto failed;}
            voice=instrument(p,n,v->voice,index,samples[j]);if(voice<0){free(steps);free(samples);goto failed;}
            level=v->volume;if(level<0) {if(loss(p,"unwritten_volume_assumed_zero_attenuation",index,samples[j],steps[j])){free(steps);free(samples);goto failed;}level=0;}
            volume=ms2_volume((unsigned)level,o->db_volume,note);if(volume<0){free(steps);free(samples);fail(p,"Invalid native volume");goto failed;}
            if((voice!=prevvoice && emit(p,index,u->instance,(int)u->channel,0,samples[j],lane,steps[j],4,(unsigned)voice,"")) ||
               (note!=prevnote && emit(p,index,u->instance,(int)u->channel,0,samples[j],lane,steps[j],prevnote<0?0:2,(unsigned)note,prevnote<0?"gate_on":"held_pitch_change")) ||
               (volume!=prevvolume && emit(p,index,u->instance,(int)u->channel,0,samples[j],lane,steps[j],5,(unsigned)volume,""))) {free(steps);free(samples);goto failed;}
            prevnote=note;prevvoice=voice;prevvolume=volume;
        }
        free(steps);free(samples);if(emit(p,index,u->instance,(int)u->channel,0,u->end,lane,stop,1,0,"gate_off"))goto failed;cursor[lane]=stop;
    }
    for(i=0;i<n->percussion_count;++i) {
        const nm_percussion *e=drums[i];size_t index=(size_t)(e-n->percussion);uint32_t start,stop;int level=-1,volume;
        lane=(unsigned)p->lanes[e->instance][9+e->family];if(step_at(p,e->start,&start))goto failed;if(start<cursor[lane])start=cursor[lane];
        if(e->stop==NM_UNKNOWN_SAMPLE) {
            if(start==UINT32_MAX){fail(p,"Target rhythm step overflow");goto failed;}
            stop=start+1;if(loss(p,"unobserved_rhythm_stop_uses_one_target_step",index,e->start,start))goto failed;
        }else {
            if(step_at(p,e->stop,&stop))goto failed;
            if(stop<=start){if(start==UINT32_MAX){fail(p,"Target rhythm step overflow");goto failed;}stop=start+1;}
        }
        for(j=0;j<e->point_count;++j)if(e->points[j].sample<=e->start)level=e->points[j].volume;
        if(level<0){if(loss(p,"unwritten_rhythm_volume_assumed_zero_attenuation",index,e->start,start))goto failed;level=0;}
        volume=ms2_volume((unsigned)level,o->db_volume,36);if(volume<0){fail(p,"Invalid rhythm volume");goto failed;}
        if(emit(p,index,e->instance,-1,1,e->start,lane,start,4,druminst[e->family],"") || emit(p,index,e->instance,-1,1,e->start,lane,start,0,36,"approximated_2op_drum") || emit(p,index,e->instance,-1,1,e->start,lane,start,5,(unsigned)volume,""))goto failed;
        for(j=0;j<e->point_count;++j)if(e->points[j].sample>e->start && (e->stop==NM_UNKNOWN_SAMPLE||e->points[j].sample<e->stop) && e->points[j].volume>=0) {
            uint32_t at;if(step_at(p,e->points[j].sample,&at))goto failed;if(at<start)at=start;if(at>=stop)at=stop-1;
            volume=ms2_volume((unsigned)e->points[j].volume,o->db_volume,36);if(volume<0 || emit(p,index,e->instance,-1,1,e->points[j].sample,lane,at,5,(unsigned)volume,""))goto failed;
        }
        if(emit(p,index,e->instance,-1,1,e->stop==NM_UNKNOWN_SAMPLE?e->start:e->stop,lane,stop,1,0,e->stop==NM_UNKNOWN_SAMPLE?"target_audition_gate_off":"rhythm_gate_off"))goto failed;
        cursor[lane]=stop;
    }
    free(units);free(drums);units=NULL;drums=NULL;
    if(p->event_count)qsort(p->diagnostics,p->event_count,sizeof *p->diagnostics,event_compare);
    for(i=0,k=0;i<p->event_count;++i) {
        if(k && p->diagnostics[k-1].event.step==p->diagnostics[i].event.step && p->diagnostics[k-1].event.channel==p->diagnostics[i].event.channel && p->diagnostics[k-1].event.opcode==p->diagnostics[i].event.opcode) {
            if(loss(p,"same_step_control_replaced",p->diagnostics[i].source_index,p->diagnostics[i].source_sample,p->diagnostics[i].event.step))return -1;
            p->diagnostics[k-1]=p->diagnostics[i];
        }else p->diagnostics[k++]=p->diagnostics[i];
    }
    p->event_count=k;if(step_at(p,n->end_sample,&last))return -1;
    p->events=grow(NULL,k,sizeof *p->events);if(k&&!p->events)return fail(p,"Out of memory finalizing events");
    for(i=0;i<k;++i){p->events[i]=p->diagnostics[i].event;if(p->events[i].step>last)last=p->events[i].step;}
    p->song.patterns=last/16+1;if(p->song.patterns>255)return fail(p,"MS2 pattern capacity exceeded; increase ticks per step");
    for(lane=0;lane<p->song.channels;++lane) {p->pan[lane]=o->stereo?(lane%2?7:-7):0;
        for(i=0;i<k;++i)if(p->events[i].channel==lane && p->events[i].opcode==4) {p->initial[lane]=(uint8_t)p->events[i].value;break;}}
    if(n->loop_sample!=NM_UNKNOWN_SAMPLE && loss(p,"source_song_loop_not_encoded",0,n->loop_sample,0))return -1;
    p->song.tunings=p->tunings;p->song.tuning_count=p->tuning_count;p->song.instruments=p->instruments;p->song.instrument_count=p->instrument_count;
    p->song.initial_instruments=p->initial;p->song.pan=p->pan;p->song.events=p->events;p->song.event_count=k;return 0;
failed:free(units);free(drums);return -1;
}
void mc_free(mc_projection *p) {
    if(!p)return;
    free(p->events);free(p->diagnostics);free(p->losses);free(p->tunings);free(p->instruments);memset(p,0,sizeof *p);
}
