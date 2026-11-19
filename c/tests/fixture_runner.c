/* Isolated integration probe: no directory traversal or Python runtime. */
#include "native_music.h"
#include "ms2_project.h"
#include "ms2_diagnostics.h"
#include <stdio.h>
#include <string.h>
static int sink(void *ctx,const uint8_t *data,size_t size) {
    return fwrite(data,1,size,(FILE*)ctx)!=size;
}
int main(int argc,char **argv) {
    nm_performance n={0};mc_projection p={0};mc_options o={0};FILE *f;char error[256];int result=1;
    if(argc<5)return 2;
    o.bpm="120";o.db_volume=1;o.force=1;if(argc>5 && strcmp(argv[5],"auto"))o.ticks_per_step=argv[5];
    if(argc>6)o.pal=strcmp(argv[6],"pal")==0;
    if(argc>7)o.base_ms2=argv[7];
    if(!nm_read_vgm(argv[1],&n,error,sizeof error)){fprintf(stderr,"%s\n",error);goto done;}
    if(mc_dump_native(&n,argv[3],argv[4],error,sizeof error)){fprintf(stderr,"%s\n",error);goto done;}
    if(mc_project(&n,&o,argv[4],&p)){fprintf(stderr,"%s\n",p.error);goto done;}
    if(mc_dump_projection(&p,&n,argv[3],argv[4],error,sizeof error)){fprintf(stderr,"%s\n",error);goto done;}
    f=fopen(argv[2],"wb");if(!f)goto done;
    result=ms2_write_song(&p.song,sink,f,error,sizeof error);
    if(fclose(f))result=1;
    if(result)fprintf(stderr,"%s\n",error);
done:mc_free(&p);nm_free(&n);return result?1:0;
}
