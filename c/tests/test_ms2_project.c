#include "ms2_project.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static void test_ratios(void)
{
    uint64_t value, seed=1234567;
    unsigned i, mode;
    assert(!mc_ratio(UINT64_MAX,UINT64_MAX,UINT64_MAX,1,&value) && value==UINT64_MAX);
    assert(!mc_ratio(UINT64_MAX,UINT64_MAX-1,UINT64_MAX,1,&value) && value==UINT64_MAX-1);
    assert(!mc_ratio(UINT64_MAX,2,2,0,&value) && value==UINT64_MAX);
    assert(mc_ratio(UINT64_MAX,UINT64_MAX,UINT64_MAX-1,0,&value)==-1);
    assert(mc_ratio(UINT64_MAX,2,1,0,&value)==-1);
    assert(mc_ratio(1,1,0,0,&value)==-1);
    assert(mc_ratio(1,1,1,3,&value)==-1);
    assert(mc_ratio(1,1,1,0,NULL)==-1);
    assert(!mc_ratio(5,1,2,1,&value) && value==2);
    assert(!mc_ratio(7,1,2,1,&value) && value==4);
    assert(!mc_ratio(5,1,2,0,&value) && value==2);
    assert(!mc_ratio(5,1,2,2,&value) && value==3);
    for(i=0;i<10000;++i) {
        uint64_t a,b,d,product,q,r;
        seed=seed*UINT64_C(6364136223846793005)+1; a=seed>>32;
        seed=seed*UINT64_C(6364136223846793005)+1; b=seed>>32;
        seed=seed*UINT64_C(6364136223846793005)+1; d=(seed>>32)+1;
        product=a*b; q=product/d; r=product%d;
        for(mode=0;mode<3;++mode) {
            uint64_t expected=q;
            if((mode==2&&r)||(mode==1&&(r>d-r||(r==d-r&&(q&1)))))++expected;
            assert(!mc_ratio(a,b,d,(int)mode,&value) && value==expected);
        }
    }
}

static nm_point point(uint64_t sample,double hz,size_t voice)
{
    nm_point p;
    memset(&p,0,sizeof p); p.sample=sample; p.pitch_hz=hz; p.voice=voice; p.volume=5;
    return p;
}

static nm_performance performance(nm_unit *units,size_t count,nm_voice *voices,size_t voice_count,uint64_t end)
{
    nm_performance n;
    memset(&n,0,sizeof n); n.units=units; n.unit_count=count;
    n.voices=voices; n.voice_count=voice_count; n.end_sample=end; n.loop_sample=NM_UNKNOWN_SAMPLE;
    return n;
}

static mc_options options(void)
{
    mc_options o;
    memset(&o,0,sizeof o); o.bpm="120"; o.ticks_per_step="1"; o.db_volume=1;
    return o;
}

static void test_terminal_and_capacity(void)
{
    nm_voice voice={1,{0}};
    nm_point v=point(0,440,0);
    nm_unit u={0,0,0,0,11762,&v,1};
    nm_performance n=performance(&u,1,&voice,1,u.end);
    mc_options o=options();
    mc_projection p;
    assert(!mc_project(&n,&o,"terminal",&p));
    assert(p.song.patterns==2 && p.event_count==4);
    assert(p.events[p.event_count-1].opcode==1 && p.events[p.event_count-1].step==16);
    assert(u.end==11762 && v.sample==0 && v.pitch_hz==440);
    mc_free(&p);
    n.end_sample=UINT64_C(44100)*3600; u.end=n.end_sample;
    assert(mc_project(&n,&o,"capacity",&p)==-1);
    assert(strstr(p.error,"capacity")); mc_free(&p);
    u.end=n.end_sample=11762; o.ticks_per_step=NULL;
    assert(!mc_project(&n,&o,"auto",&p));
    assert(p.song.divider>0); mc_free(&p);
}

static void test_settling_and_identity(void)
{
    nm_voice voices[2]={{0,{0}},{0,{0}}};
    nm_point curve[3]={point(0,440,0),point(1,660,0),point(2,880,0)};
    nm_unit units[2]={{0,0,2,0,1470,curve,3},{0,0,10,0,1470,NULL,1}};
    nm_point second=point(0,220,1);
    nm_performance n=performance(units,1,voices,2,1470);
    mc_options o=options();
    mc_projection p;
    size_t i;
    assert(!mc_project(&n,&o,"settling",&p));
    assert(p.event_count==4 && p.loss_count==2);
    for(i=0;i<p.event_count;++i)if(p.events[i].opcode==0) {
        assert(p.events[i].value==69 && p.diagnostics[i].source_sample==2);
    }
    mc_free(&p);
    voices[1].patch[3]=32; /* Ignored by packed OPL4 registers; retained source identity differs. */
    units[0].point_count=1; units[1].points=&second; n.unit_count=2;
    assert(!mc_project(&n,&o,"custom",&p));
    assert(p.instrument_count==17 && p.custom_count==2);
    assert(p.custom_patches[0][3]==32 && p.custom_patches[1][3]==0);
    assert(!memcmp(p.instruments+15*30+3,p.instruments+16*30+3,11));
    assert(p.diagnostics[0].source_index==1); /* "10" sorts before "2". */
    mc_free(&p);
    voices[1].patch[3]=0;
    assert(!mc_project(&n,&o,"dedup",&p));
    assert(p.instrument_count==16 && p.custom_count==1); mc_free(&p);
}

static void expect_bad(nm_performance *n,mc_options *o)
{
    mc_projection p;
    assert(mc_project(n,o,"bad",&p)==-1 && p.error[0]); mc_free(&p);
}

static void test_lane_and_api_bounds(void)
{
    nm_voice voice={1,{0}};
    nm_point v=point(0,440,0);
    nm_unit units[18];
    nm_percussion drum={0,0,0,1,NULL,0};
    nm_performance n=performance(units,18,&voice,1,1);
    mc_options o=options();
    mc_projection p;
    unsigned i;
    for(i=0;i<18;++i)units[i]=(nm_unit){i/9,i%9,0,0,1,&v,1};
    assert(!mc_project(&n,&o,"18lanes",&p)); assert(p.song.channels==18); mc_free(&p);
    n.percussion=&drum; n.percussion_count=1; expect_bad(&n,&o);
    n.percussion_count=0; units[0].instance=2; expect_bad(&n,&o); units[0].instance=0;
    units[0].channel=9; expect_bad(&n,&o); units[0].channel=0;
    units[0].points=NULL; expect_bad(&n,&o); units[0].points=&v;
    units[0].point_count=SIZE_MAX; expect_bad(&n,&o); units[0].point_count=1;
    v.voice=1; expect_bad(&n,&o); v.voice=0;
    v.volume=16; expect_bad(&n,&o); v.volume=5;
    units[0].start=2; expect_bad(&n,&o); units[0].start=0;
    voice.patch[0]=256; expect_bad(&n,&o); voice.patch[0]=0;
    drum.family=5; n.percussion_count=1; expect_bad(&n,&o);
    n.percussion_count=0; n.units=NULL; expect_bad(&n,&o);
    assert(mc_project(NULL,&o,"null",&p)==-1); mc_free(&p);
}

static void test_rhythm_overflow(void)
{
    nm_percussion drum={0,0,0,NM_UNKNOWN_SAMPLE,NULL,0};
    nm_performance n=performance(NULL,0,NULL,0,0);
    mc_options o=options();
    mc_projection p;
    uint64_t sample;
    n.percussion=&drum; n.percussion_count=1;
    assert(!mc_project(&n,&o,"rhythm",&p));
    assert(p.event_count==4 && p.events[3].opcode==1 && p.events[3].step==1);
    assert(!mc_ratio(UINT32_MAX,p.samples_num,p.samples_den,1,&sample));
    mc_free(&p);
    n.end_sample=drum.start=sample;
    assert(mc_project(&n,&o,"overflow",&p)==-1);
    assert(strstr(p.error,"overflow")); mc_free(&p);
}

int main(void)
{
    test_ratios(); test_terminal_and_capacity(); test_settling_and_identity();
    test_lane_and_api_bounds(); test_rhythm_overflow();
    puts("MS2 projection tests passed");
    return 0;
}
