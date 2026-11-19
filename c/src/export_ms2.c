#ifndef _WIN32
#define _XOPEN_SOURCE 700
#endif
#include "native_music.h"
#include "ms2_project.h"
#include "ms2_binary.h"
#include "ms2_diagnostics.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <ctype.h>
#include <fcntl.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <windows.h>
#include <direct.h>
#include <io.h>
#include <process.h>
#define close_fd _close
#define fd_stream _fdopen
#define remove_dir _rmdir
#else
#include <unistd.h>
#include <dirent.h>
#define close_fd close
#define fd_stream fdopen
#define remove_dir rmdir
#endif

typedef struct { char *source,*stem,*relative_stem,*package; } job;
typedef struct { job *rows; size_t count; } jobs;
typedef struct { char *relative; char current[65],previous[65]; } owned_file;
typedef struct { owned_file *rows; size_t count; int exists; } ownership;
typedef struct { char *stage,*relative; char hash[65],old[65]; } artifact;
typedef struct { artifact *rows; size_t count; } artifacts;
static unsigned long temporary_counter;
static const char *native_suffixes[]={".native.writes.csv",".native.units.csv",".native.voices.csv",".native.percussion.csv",".native_music.json"};
static const char *target_suffixes[]={".ms2.events.csv",".ms2.lanes.csv",".ms2.projection.json"};
static void set_error(char *e,size_t n,const char *s) { if(e && n)snprintf(e,n,"%s",s); }
static char *copy_text(const char *s) {size_t n=strlen(s);char *p;if(n==SIZE_MAX)return NULL;p=malloc(n+1);if(p)memcpy(p,s,n+1);return p;}
static char *join(const char *a,const char *b) {size_t n=strlen(a),m=strlen(b);char*p;if(n>SIZE_MAX-2 || m>SIZE_MAX-n-2)return NULL;p=malloc(n+m+2);if(p){memcpy(p,a,n);p[n]='/';memcpy(p+n+1,b,m+1);}return p;}
static char *concat(const char *a,const char *b) {size_t n=strlen(a),m=strlen(b);char*p;if(m>SIZE_MAX-n-1)return NULL;p=malloc(n+m+1);if(p){memcpy(p,a,n);memcpy(p+n,b,m+1);}return p;}
static int fold_compare(const char *a,const char *b) {while(*a && *b){unsigned x=(unsigned char)*a++,y=(unsigned char)*b++;int d=tolower((int)x)-tolower((int)y);if(d)return d;}return (unsigned char)*a-(unsigned char)*b;}
static int same_path(const char *a,const char *b) {
#ifdef _WIN32
    return !fold_compare(a,b);
#else
    return !strcmp(a,b);
#endif
}
/* 0 missing, 1 regular file, 2 directory, 3 link/reparse/other, -1 error. */
static int path_kind(const char *p) {
#ifdef _WIN32
    DWORD a=GetFileAttributesA(p);
    if(a==INVALID_FILE_ATTRIBUTES){DWORD e=GetLastError();return e==ERROR_FILE_NOT_FOUND || e==ERROR_PATH_NOT_FOUND ? 0 : -1;}
    if(a&FILE_ATTRIBUTE_REPARSE_POINT)return 3;
    return (a&FILE_ATTRIBUTE_DIRECTORY) ? 2 : (a&FILE_ATTRIBUTE_DEVICE) ? 3 : 1;
#else
    struct stat s;if(lstat(p,&s))return errno==ENOENT ? 0 : -1;
    return S_ISLNK(s.st_mode) ? 3 : S_ISDIR(s.st_mode) ? 2 : S_ISREG(s.st_mode) ? 1 : 3;
#endif
}
static int make_dir(const char *p) {
#ifdef _WIN32
    return _mkdir(p);
#else
    return mkdir(p,0777);
#endif
}
static unsigned long process_id(void) {
#ifdef _WIN32
    return (unsigned long)_getpid();
#else
    return (unsigned long)getpid();
#endif
}
static int replace_file(const char *from,const char *to) {
#ifdef _WIN32
    return MoveFileExA(from,to,MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH) ? 0 : -1;
#else
    return rename(from,to);
#endif
}
static FILE *exclusive_file(const char *p) {
    int fd;FILE*f;
#ifdef _WIN32
    fd=_open(p,_O_CREAT|_O_EXCL|_O_WRONLY|_O_BINARY,_S_IREAD|_S_IWRITE);
#else
    fd=open(p,O_CREAT|O_EXCL|O_WRONLY,0666);
#endif
    if(fd<0)return NULL;
    f=fd_stream(fd,"wb");if(!f){close_fd(fd);remove(p);}return f;
}
static int finish_file(FILE*f) {int bad=ferror(f);if(fclose(f))bad=1;return bad ? -1 : 0;}
static int reserve_file(const char*p) {FILE*f=exclusive_file(p);if(!f)return -1;if(finish_file(f)){remove(p);return -1;}return 0;}
/* Lexical absolute output paths are inspected component by component before use. */
static char *absolute_path(const char *input) {
#ifdef _WIN32
    char*p=_fullpath(NULL,input,0);size_t i;if(p)for(i=0;p[i];++i)if(p[i]=='\\')p[i]='/';return p;
#else
    char *raw,*out,*cwd;size_t n,i=0,used=1;
    if(input[0]=='/')raw=copy_text(input);
    else {size_t cap=256;cwd=NULL;for(;;){char*next=realloc(cwd,cap);if(!next){free(cwd);return NULL;}cwd=next;if(getcwd(cwd,cap))break;if(errno!=ERANGE || cap>SIZE_MAX/2){free(cwd);return NULL;}cap*=2;}raw=join(cwd,input);free(cwd);}
    if(!raw)return NULL;
    n=strlen(raw);if(n>SIZE_MAX-2){free(raw);return NULL;}out=malloc(n+2);if(!out){free(raw);return NULL;}out[0]='/';
    while(i<n){size_t start,len;while(raw[i]=='/')++i;start=i;while(raw[i] && raw[i]!='/')++i;len=i-start;
        if(!len || (len==1 && raw[start]=='.'))continue;
        if(len==2 && raw[start]=='.' && raw[start+1]=='.'){while(used>1 && out[used-1]!='/')--used;if(used>1)--used;continue;}
        if(used>1)out[used++]='/';
        memcpy(out+used,raw+start,len);used+=len;
    }
    out[used]=0;free(raw);return out;
#endif
}
static char *canonical_source(const char *path) {
#ifdef _WIN32
    return absolute_path(path);
#else
    return realpath(path,NULL);
#endif
}
static int directories(const char *path,char*error,size_t es) {
    char *p=copy_text(path);size_t i,start=1;int kind;
    if(!p){set_error(error,es,"Out of memory for directory path");return -1;}
#ifdef _WIN32
    if(strlen(p)>2 && p[1]==':')start=3;
    else if(p[0]=='/' && p[1]=='/'){free(p);set_error(error,es,"UNC output paths are not supported by this CLI");return -1;}
#endif
    for(i=start;;++i)if(p[i]=='/' || !p[i]) {
        char saved=p[i];p[i]=0;kind=path_kind(p);
        if(kind==0){if(make_dir(p)){set_error(error,es,"Cannot create output directory");free(p);return -1;}}
        else if(kind!=2){set_error(error,es,"Output directory component is a link, reparse point, or non-directory");free(p);return -1;}
        p[i]=saved;if(!saved)break;
    }
    free(p);return 0;
}
static char *parent_path(const char*path) {
    char*p=copy_text(path),*slash;if(!p)return NULL;slash=strrchr(p,'/');
    if(!slash){free(p);return NULL;}
    if(slash==p || (slash==p+2 && p[1]==':'))slash[1]=0;else *slash=0;
    return p;
}
static int extension(const char *p) {const char *dot=strrchr(p,'.');return dot && (!fold_compare(dot,".vgm") || !fold_compare(dot,".vgz"));}
static int add_job(jobs *all,const char *path,char*error,size_t es) {
    char *source=canonical_source(path),*stem;const char *base,*dot;job*rows;size_t n;
    if(!source){set_error(error,es,"Cannot resolve source path");return -1;}
    base=strrchr(source,'/');base=base ? base+1 : source;
#ifdef _WIN32
    {const char *back=strrchr(base,'\\');if(back)base=back+1;}
#endif
    dot=strrchr(base,'.');n=dot ? (size_t)(dot-base) : strlen(base);
    stem=malloc(n+1);if(!stem){free(source);return -1;}memcpy(stem,base,n);stem[n]=0;
    if(!n || strpbrk(stem,"<>:\"/\\|?*\t\r\n") || stem[n-1]=='.' || stem[n-1]==' '){free(source);free(stem);set_error(error,es,"Source basename cannot be used safely as an output stem");return -1;}
    if(all->count>=SIZE_MAX/sizeof(*rows)){free(source);free(stem);return -1;}
    rows=realloc(all->rows,(all->count+1)*sizeof(*rows));if(!rows){free(source);free(stem);return -1;}
    all->rows=rows;rows[all->count].source=source;rows[all->count].stem=stem;rows[all->count].relative_stem=NULL;rows[all->count].package=NULL;++all->count;return 0;
}
static int c_ownership_marker(const char*path,const char*section) {
    static const char signature[]="MS2_C_OWNERSHIP_V1\n";
    char buffer[sizeof(signature)-1],prefix[64];FILE*f;int recognized;size_t at=0,length;int c;
    if(path_kind(path)!=1)return 0;
    f=fopen(path,"rb");if(!f)return 0;
    recognized=fread(buffer,1,sizeof(buffer),f)==sizeof(buffer) && !memcmp(buffer,signature,sizeof(buffer));
    if(recognized){
        snprintf(prefix,sizeof(prefix),"file\t%s/",section);length=strlen(prefix);recognized=0;
        while((c=fgetc(f))!=EOF){
            if(c=='\n'){at=0;continue;}
            if(at<length && c==(unsigned char)prefix[at]){if(++at==length){recognized=1;break;}}
            else at=length+1;
        }
    }
    if(ferror(f))recognized=0;
    if(fclose(f))recognized=0;
    return recognized;
}
static int song_ownership_marker(const char*diag,const char*name,const char*section) {
    char*folder,*manifest;int recognized=0;
    if(!strcmp(name,".") || !strcmp(name,".."))return 0;
    folder=join(diag,name);if(!folder)return 0;
    manifest=path_kind(folder)==2 ? join(folder,"ownership.tsv") : NULL;
    if(manifest)recognized=c_ownership_marker(manifest,section);
    free(manifest);free(folder);return recognized;
}
static int package_has_c_ownership(const char*diag,const char*section) {
    char*results;int recognized;
    if(path_kind(diag)!=2)return 0;
    results=join(diag,"results.ownership.tsv");if(!results)return 0;
    recognized=c_ownership_marker(results,section);free(results);if(recognized)return 1;
#ifdef _WIN32
    {
        WIN32_FIND_DATAA data;char*pattern=join(diag,"*");HANDLE handle;
        if(!pattern)return 0;
        handle=FindFirstFileA(pattern,&data);free(pattern);
        if(handle==INVALID_HANDLE_VALUE)return 0;
        do {if(song_ownership_marker(diag,data.cFileName,section)){recognized=1;break;}}
        while(FindNextFileA(handle,&data));
        FindClose(handle);
    }
#else
    {
        DIR*d=opendir(diag);struct dirent*entry;if(!d)return 0;
        while((entry=readdir(d))!=NULL)if(song_ownership_marker(diag,entry->d_name,section)){recognized=1;break;}
        if(closedir(d))recognized=0;
    }
#endif
    return recognized;
}
/* Folder names alone are insufficient evidence that source material is generated. */
static int generated_directory(const char*path) {
    const char*base=strrchr(path,'/'),*section;char*parent,*listening,*diag;int generated=0;
    base=base ? base+1 : path;
    section=!fold_compare(base,"tracks") ? "tracks" : !fold_compare(base,"blueprint") ? "blueprint" :
            !fold_compare(base,"_diagnostics") ? "_diagnostics" : !fold_compare(base,"_diagnostics_c") ? "_diagnostics_c" : NULL;
    if(!section)return 0;
    parent=parent_path(path);if(!parent)return 0;
    listening=join(parent,"listening_manifest.json");diag=join(parent,"_diagnostics_c");
    if(listening && path_kind(listening)==1)generated=1;
    if(!generated && diag)generated=package_has_c_ownership(diag,section);
    free(listening);free(diag);free(parent);return generated;
}
static int gather(jobs*all,const char *path,const char*out,int skip_out,size_t depth,char*error,size_t es) {
    int kind=path_kind(path),result=0;
    if(skip_out && same_path(path,out))return 0;
    if(depth && kind==2 && generated_directory(path))return 0;
    if(kind==1)return extension(path) ? add_job(all,path,error,es) : 0;
    if(kind==3){fprintf(stderr,"Skipping link/reparse/special path: %s\n",path);return 0;}
    if(kind!=2){set_error(error,es,"Cannot inspect input path");return -1;}
#ifdef _WIN32
    {
        WIN32_FIND_DATAA data;char*pattern=join(path,"*");HANDLE handle;
        if(!pattern)return -1;
        handle=FindFirstFileA(pattern,&data);free(pattern);
        if(handle==INVALID_HANDLE_VALUE){set_error(error,es,"Cannot enumerate input directory");return -1;}
        do {char*child;if(!strcmp(data.cFileName,".") || !strcmp(data.cFileName,".."))continue;
            child=join(path,data.cFileName);if(!child){result=-1;break;}
            result=gather(all,child,out,skip_out,depth+1,error,es);free(child);if(result)break;
        } while(FindNextFileA(handle,&data));
        if(!result && GetLastError()!=ERROR_NO_MORE_FILES){set_error(error,es,"Cannot finish enumerating input directory");result=-1;}
        FindClose(handle);
    }
#else
    {
        DIR*d=opendir(path);struct dirent*entry;
        if(!d){set_error(error,es,"Cannot enumerate input directory");return -1;}
        for(;;){char*child;errno=0;entry=readdir(d);if(!entry){if(errno){set_error(error,es,"Cannot finish enumerating input directory");result=-1;}break;}
            if(!strcmp(entry->d_name,".") || !strcmp(entry->d_name,".."))continue;
            child=join(path,entry->d_name);if(!child){result=-1;break;}
            result=gather(all,child,out,skip_out,depth+1,error,es);free(child);if(result)break;
        }
        if(closedir(d)){set_error(error,es,"Cannot close input directory");result=-1;}
    }
#endif
    return result;
}
static int job_compare(const void*a,const void*b){const job*x=a,*y=b;return strcmp(x->source,y->source);}
static char *hex_text(const char*s) {static const char digits[]="0123456789abcdef";size_t n=strlen(s),i;char*p;if(n>(SIZE_MAX-1)/2)return NULL;p=malloc(n*2+1);if(p){for(i=0;i<n;++i){unsigned c=(unsigned char)s[i];p[i*2]=digits[c>>4];p[i*2+1]=digits[c&15];}p[n*2]=0;}return p;}
static int hash_valid(const char*s) {size_t i;if(strlen(s)!=64)return 0;for(i=0;i<64;++i)if(!((s[i]>='0' && s[i]<='9') || (s[i]>='a' && s[i]<='f')))return 0;return 1;}
static void free_ownership(ownership*o){size_t i;for(i=0;i<o->count;++i)free(o->rows[i].relative);free(o->rows);memset(o,0,sizeof(*o));}
static owned_file *owned(ownership*o,const char*relative) {size_t i;for(i=0;i<o->count;++i)if(!strcmp(o->rows[i].relative,relative))return &o->rows[i];return NULL;}
static char *read_line(FILE*f,int*status) {char*p=NULL;size_t used=0,cap=0;int c;*status=0;
    while((c=fgetc(f))!=EOF && c!='\n'){if(c==0 || used==SIZE_MAX-1){free(p);*status=-1;return NULL;}if(used+1>=cap){char*q;if(cap>SIZE_MAX/2){free(p);*status=-1;return NULL;}cap=cap ? cap*2 : 256;q=realloc(p,cap);if(!q){free(p);*status=-1;return NULL;}p=q;}p[used++]=(char)c;}
    if(c==EOF && ferror(f)){free(p);*status=-1;return NULL;}
    if(c==EOF && !used){free(p);return NULL;}
    if(!p){p=malloc(1);if(!p){*status=-1;return NULL;}}p[used]=0;*status=1;return p;
}
static int read_ownership(const char*path,const char*source,ownership*o,char*error,size_t es) {
    FILE*f;char*line=NULL,*hex=hex_text(source);int status,kind=path_kind(path),bad=0;
    if(!hex){set_error(error,es,"Out of memory for ownership source");return -1;}
    if(!kind){free(hex);return 0;}
    if(kind!=1){free(hex);set_error(error,es,"Ownership manifest is not a regular file");return -1;}
    f=fopen(path,"rb");if(!f){free(hex);set_error(error,es,"Cannot open ownership manifest");return -1;}
    line=read_line(f,&status);if(!line || strcmp(line,"MS2_C_OWNERSHIP_V1"))bad=1;free(line);
    if(!bad){line=read_line(f,&status);if(!line || strncmp(line,"source_hex\t",11) || strcmp(line+11,hex)) {set_error(error,es,"Output belongs to another source or an invalid ownership manifest");bad=1;}free(line);}
    while(!bad && (line=read_line(f,&status))!=NULL) {
        char*relative,*current,*previous,*tab;owned_file*row,*rows;
        if(strncmp(line,"file\t",5)){bad=1;free(line);break;}
        relative=line+5;tab=strchr(relative,'\t');if(!tab){bad=1;free(line);break;}*tab=0;current=tab+1;
        tab=strchr(current,'\t');if(!tab){bad=1;free(line);break;}*tab=0;previous=tab+1;
        if(!*relative || relative[0]=='/' || strchr(relative,'\\') || strchr(relative,'\t') || strstr(relative,"../") || !hash_valid(current) || (strcmp(previous,"-") && !hash_valid(previous)) || owned(o,relative)){bad=1;free(line);break;}
        if(o->count>=SIZE_MAX/sizeof(*rows)){bad=1;free(line);break;}rows=realloc(o->rows,(o->count+1)*sizeof(*rows));if(!rows){bad=1;free(line);break;}o->rows=rows;row=&rows[o->count];memset(row,0,sizeof(*row));row->relative=copy_text(relative);
        if(!row->relative){bad=1;free(line);break;}strcpy(row->current,current);strcpy(row->previous,previous);++o->count;free(line);
    }
    if(status<0)bad=1;
    if(fclose(f))bad=1;
    free(hex);
    if(bad){if(!error[0])set_error(error,es,"Invalid or unreadable ownership manifest");free_ownership(o);return -1;}o->exists=1;return 0;
}
static int write_ownership(const char*path,const char*source,const ownership*o,char*error,size_t es) {
    FILE*f;char*hex=hex_text(source);size_t i;
    if(!hex)return -1;
    f=exclusive_file(path);if(!f){free(hex);set_error(error,es,"Cannot create staged ownership manifest");return -1;}
    fprintf(f,"MS2_C_OWNERSHIP_V1\nsource_hex\t%s\n",hex);free(hex);
    for(i=0;i<o->count;++i)fprintf(f,"file\t%s\t%s\t%s\n",o->rows[i].relative,o->rows[i].current,o->rows[i].previous);
    if(finish_file(f)){set_error(error,es,"Cannot finish ownership manifest");return -1;}return 0;
}
static char *unique_path(const char *folder,const char*tag,int directory) {
    unsigned tries;for(tries=0;tries<100;++tries){char name[128];char*p;if(temporary_counter==~0ul)return NULL;
        snprintf(name,sizeof(name),".%s-%lu-%lu.tmp",tag,process_id(),++temporary_counter);p=join(folder,name);if(!p)return NULL;
        if(directory){if(!make_dir(p))return p;}else{FILE*f=exclusive_file(p);if(f){if(finish_file(f)){remove(p);free(p);return NULL;}return p;}}
        free(p);if(errno!=EEXIST)return NULL;
    }return NULL;
}
static void free_artifacts(artifacts*a,int remove_staged) {size_t i;for(i=0;i<a->count;++i){if(remove_staged)remove(a->rows[i].stage);free(a->rows[i].stage);free(a->rows[i].relative);}free(a->rows);memset(a,0,sizeof(*a));}
static int add_artifact(artifacts*a,char*stage,char*relative,char*error,size_t es) {
    artifact*rows,*row;if(!stage || !relative || a->count>=SIZE_MAX/sizeof(*rows)){if(stage)remove(stage);free(stage);free(relative);set_error(error,es,"Out of memory listing artifacts");return -1;}
    rows=realloc(a->rows,(a->count+1)*sizeof(*rows));if(!rows){remove(stage);free(stage);free(relative);return -1;}a->rows=rows;row=&rows[a->count++];memset(row,0,sizeof(*row));row->stage=stage;row->relative=relative;strcpy(row->old,"-");return 0;
}
static int verify_existing(const char*root,artifact*a,ownership*o,int force,char*error,size_t es) {
    char*dest=join(root,a->relative);int kind;owned_file*row=owned(o,a->relative);char actual[65];
    if(!dest)return -1;
    kind=path_kind(dest);
    if(kind==0){strcpy(a->old,"-");free(dest);return 0;}
    if(kind!=1){set_error(error,es,"Artifact destination is a link, reparse point, or non-file");free(dest);return -1;}
    if(!row || mc_sha256_file(dest,actual) || (strcmp(actual,row->current) && strcmp(actual,row->previous))) {
        if(error && es)snprintf(error,es,"Preserved unowned or user-edited artifact: %s",dest);
        free(dest);return -1;
    }
    if(!force){set_error(error,es,"Owned artifact already exists; use --force to replace unchanged owned files");free(dest);return -1;}
    strcpy(a->old,actual);free(dest);return 0;
}
/* A pending manifest owns both the old and new bytes across interrupted renames. */
static int publish(const char*root,const char*manifest,const char*source,const char*stage_dir,artifacts*a,ownership*o,int force,char*error,size_t es) {
    char*pending=join(stage_dir,"ownership.pending.tmp"),*final=join(stage_dir,"ownership.final.tmp");size_t i;int result=-1;
    if(!pending || !final)goto done;
    for(i=0;i<a->count;++i)if(verify_existing(root,&a->rows[i],o,force,error,es) || mc_sha256_file(a->rows[i].stage,a->rows[i].hash))goto done;
    for(i=0;i<a->count;++i) {
        artifact*v=&a->rows[i];owned_file*row=owned(o,v->relative);
        if(!row){owned_file*rows;if(o->count>=SIZE_MAX/sizeof(*rows))goto done;rows=realloc(o->rows,(o->count+1)*sizeof(*rows));if(!rows)goto done;o->rows=rows;row=&rows[o->count++];memset(row,0,sizeof(*row));row->relative=copy_text(v->relative);if(!row->relative){--o->count;goto done;}}
        strcpy(row->current,v->hash);strcpy(row->previous,v->old);
    }
    if(write_ownership(pending,source,o,error,es))goto done;
    if(replace_file(pending,manifest)){set_error(error,es,"Cannot publish pending ownership manifest");goto done;}
    for(i=0;i<a->count;++i){artifact*v=&a->rows[i];char*dest=join(root,v->relative);char actual[65];int kind;
        if(!dest)goto done;
        kind=path_kind(dest);
        if((!strcmp(v->old,"-") && kind!=0) || (strcmp(v->old,"-") && (kind!=1 || mc_sha256_file(dest,actual) || strcmp(actual,v->old)))) {
            set_error(error,es,"Destination changed during publication; preserved current contents");free(dest);goto done;
        }
        if(replace_file(v->stage,dest)){set_error(error,es,"Cannot publish staged artifact; pending ownership retained");free(dest);goto done;}free(dest);
    }
    for(i=0;i<a->count;++i)strcpy(owned(o,a->rows[i].relative)->previous,"-");
    if(write_ownership(final,source,o,error,es) || replace_file(final,manifest)){set_error(error,es,"Cannot finalize ownership; pending ownership retained");goto done;}
    result=0;
done:
    if(pending)remove(pending);
    if(final)remove(final);
    free(pending);free(final);return result;
}
static int binary_sink(void*context,const uint8_t*bytes,size_t count) {return fwrite(bytes,1,count,(FILE*)context)==count ? 0 : -1;}
static int prepare_dump(artifacts*a,const char*stage,const char*diagrelative,const char*stem,const char*suffix,char*error,size_t es) {
    char*name=concat(stem,suffix),*p=NULL,*r=NULL;int result;
    if(name){p=join(stage,name);r=join(diagrelative,name);}free(name);
    if(!p || !r){free(p);free(r);return -1;}
    if(reserve_file(p)){free(p);free(r);set_error(error,es,"Cannot exclusively create staged diagnostic");return -1;}
    result=add_artifact(a,p,r,error,es);return result;
}
static int convert(const job*j,const char*root,const mc_options*options,char*error,size_t es) {
    nm_performance native={0};mc_projection projection={0};ownership own={0};artifacts files={0};
    char *diagrelative=NULL,*diag=NULL,*manifest=NULL,*stage=NULL,*trackname=NULL,*trackrelative=NULL,*trackpath=NULL;int result=-1,projected=0;size_t i;char project_error[256]={0};
    error[0]=0;diagrelative=join("_diagnostics_c",j->relative_stem);if(diagrelative)diag=join(root,diagrelative);if(diag)manifest=join(diag,"ownership.tsv");
    if(!diag || !manifest)goto done;
    if(directories(diag,error,es) || read_ownership(manifest,j->source,&own,error,es))goto done;
    if(!nm_read_vgm(j->source,&native,error,es))goto done;
    stage=unique_path(diag,"stage",1);if(!stage){set_error(error,es,"Cannot create exclusive staging directory");goto done;}
    for(i=0;i<sizeof(native_suffixes)/sizeof(native_suffixes[0]);++i)if(prepare_dump(&files,stage,diagrelative,j->stem,native_suffixes[i],error,es))goto done;
    if(mc_dump_native(&native,stage,j->stem,error,es))goto done;
    if(mc_project(&native,options,j->stem,&projection))snprintf(project_error,sizeof(project_error),"%s",projection.error);
    else {
        FILE*f;int write_result;
        for(i=0;i<sizeof(target_suffixes)/sizeof(target_suffixes[0]);++i)if(prepare_dump(&files,stage,diagrelative,j->stem,target_suffixes[i],error,es))goto done;
        if(mc_dump_projection(&projection,&native,stage,j->stem,error,es))goto done;
        trackname=concat(j->stem,".MS2");
        {char*relative_name=concat(j->relative_stem,".MS2");if(relative_name)trackrelative=join("tracks",relative_name);free(relative_name);}if(trackrelative)trackpath=join(root,trackrelative);
        if(!trackname || !trackrelative || !trackpath)goto done;
        {char*parent=copy_text(trackpath);char*slash;if(!parent)goto done;slash=strrchr(parent,'/');if(slash)*slash=0;
            if(directories(parent,error,es)){free(parent);goto done;}free(parent);}
        if(same_path(j->source,trackpath)){set_error(error,es,"Output resolves to the source input");goto done;}
        {char*p=join(stage,trackname),*r=copy_text(trackrelative);if(!p || !r){free(p);free(r);goto done;}
            f=exclusive_file(p);if(!f){free(p);free(r);set_error(error,es,"Cannot exclusively create staged MS2");goto done;}
            write_result=ms2_write_song(&projection.song,binary_sink,f,error,es);if(finish_file(f))write_result=-1;
            if(write_result){remove(p);free(p);free(r);if(!error[0])set_error(error,es,"Cannot write staged MS2");goto done;}
            if(add_artifact(&files,p,r,error,es))goto done;
        }
        projected=1;
    }
    if(publish(root,manifest,j->source,stage,&files,&own,options->force,error,es))goto done;
    if(projected)result=0;else set_error(error,es,project_error);
done:
    if(result && !error[0])set_error(error,es,"Conversion failed (allocation or filesystem error)");
    free_artifacts(&files,1);if(stage)remove_dir(stage);free(stage);free(diagrelative);free(diag);free(manifest);free(trackname);free(trackrelative);free(trackpath);
    free_ownership(&own);mc_free(&projection);nm_free(&native);return result;
}
static void csv_field(FILE*f,const char*s){fputc('"',f);for(;*s;++s){if(*s=='"')fputc('"',f);fputc(*s,f);}fputc('"',f);}
static void usage(FILE*f) {
    fputs("Usage: export_ms2_c INPUT [--outdir DIR] [options]\n"
          "  INPUT                    VGM/VGZ file or recursively searched directory\n"
          "  --outdir DIR             Mirror relative folders into DIR (default beside each source)\n"
          "  --bpm TEXT               Target tempo (default 120)\n"
          "  --timer 0|1              MS2 timer selection (default 0)\n"
          "  --video ntsc|pal         Target interrupt calibration (default ntsc)\n"
          "  --ticks-per-step TEXT    Explicit target grid\n"
          "  --base-ms2 PATH          Explicit ordered preset instrument library\n"
          "  --vol-map db|legacy      Volume projection (default db)\n"
          "  --force-stereo           Pan target parts across stereo\n"
          "  --force                  Replace unchanged C-owned output; permit reported chip omissions\n"
          "  --debug, --dump-passes   Accepted; source/target diagnostics are always emitted\n"
          "  --help                   Show this help\n"
          "Standalone C milestone: MS2 only; Blueprint/MIDI/reference VGM are not generated.\n",f);
}
int main(int argc,char**argv) {
    mc_options options={"120",NULL,NULL,0,0,0,0,1};const char *input_arg=NULL,*out_arg=NULL;char *input=NULL,*out=NULL,*tracks=NULL,*diag=NULL,*results_stage=NULL,*results_manifest=NULL,*results_dir=NULL;
    jobs all={0};ownership result_own={0};artifacts result_files={0};FILE*results=NULL;char error[512]={0};int i,exit_code=1,failures=0;size_t k,j;
    for(i=1;i<argc;++i){const char*a=argv[i];
        if(!strcmp(a,"--help") || !strcmp(a,"-h")){usage(stdout);return 0;}
        if(!strcmp(a,"--force")){options.force=1;continue;}
        if(!strcmp(a,"--force-stereo") || !strcmp(a,"--force_stereo")){options.stereo=1;continue;}
        if(!strcmp(a,"--debug") || !strcmp(a,"--dump-passes"))continue;
        if(!strcmp(a,"--outdir") || !strcmp(a,"--bpm") || !strcmp(a,"--timer") || !strcmp(a,"--video") || !strcmp(a,"--ticks-per-step") || !strcmp(a,"--base-ms2") || !strcmp(a,"--vol-map")) {
            const char*v;if(++i>=argc){fprintf(stderr,"Missing value for %s\n",a);return 2;}v=argv[i];
            if(!strcmp(a,"--outdir"))out_arg=v;
            else if(!strcmp(a,"--bpm"))options.bpm=v;
            else if(!strcmp(a,"--ticks-per-step"))options.ticks_per_step=v;
            else if(!strcmp(a,"--base-ms2"))options.base_ms2=v;
            else if(!strcmp(a,"--timer")){if(strcmp(v,"0") && strcmp(v,"1")){fputs("--timer must be 0 or 1\n",stderr);return 2;}options.timer=(unsigned)(v[0]-'0');}
            else if(!strcmp(a,"--video")){if(strcmp(v,"ntsc") && strcmp(v,"pal")){fputs("--video must be ntsc or pal\n",stderr);return 2;}options.pal=!strcmp(v,"pal");}
            else {if(strcmp(v,"db") && strcmp(v,"legacy")){fputs("--vol-map must be db or legacy\n",stderr);return 2;}options.db_volume=!strcmp(v,"db");}
            continue;
        }
        if(a[0]=='-' || input_arg){fprintf(stderr,"Unexpected argument: %s\n",a);return 2;}input_arg=a;
    }
    if(!input_arg){usage(stderr);return 2;}
    input=absolute_path(input_arg);
    if(input){if(out_arg)out=absolute_path(out_arg);else if(path_kind(input)==2)out=canonical_source(input);else {char*source=canonical_source(input);if(source)out=parent_path(source);free(source);}}
    if(!input || !out){set_error(error,sizeof(error),"Cannot resolve input/output paths");goto done;}
    if(path_kind(input)==3){set_error(error,sizeof(error),"Explicit input is a link/reparse/special path");goto done;}
    if(gather(&all,input,out,out_arg && !same_path(input,out),0,error,sizeof(error)))goto done;
    if(!all.count){set_error(error,sizeof(error),"No VGM/VGZ inputs found outside output directory");goto done;}
    {
        char*base=path_kind(input)==2 ? canonical_source(input) : NULL;
        size_t base_length=base ? strlen(base) : 0;
        if(path_kind(input)==2 && !base)goto done;
        for(k=0;k<all.count;++k){const char*relative=all.rows[k].stem;size_t length;char*dot;
            if(base && !strncmp(all.rows[k].source,base,base_length) && (all.rows[k].source[base_length]=='/' || (base_length==1 && base[0]=='/')))
                relative=all.rows[k].source+base_length+(all.rows[k].source[base_length]=='/');
            all.rows[k].relative_stem=copy_text(relative);if(!all.rows[k].relative_stem){free(base);goto done;}
            if(base){dot=strrchr(all.rows[k].relative_stem,'.');if(dot)*dot=0;}
            length=strlen(all.rows[k].relative_stem);
            if(!length || strpbrk(all.rows[k].relative_stem,"<>:\"\\|?*\t\r\n")){free(base);set_error(error,sizeof(error),"Input folder name cannot be used safely in output paths");goto done;}
            if(out_arg){
                char*slash=strrchr(all.rows[k].relative_stem,'/');
                if(slash){*slash=0;all.rows[k].package=join(out,all.rows[k].relative_stem);}
                else all.rows[k].package=copy_text(out);
            }else all.rows[k].package=parent_path(all.rows[k].source);
            if(!all.rows[k].package){free(base);goto done;}
            free(all.rows[k].relative_stem);all.rows[k].relative_stem=copy_text(all.rows[k].stem);
            if(!all.rows[k].relative_stem){free(base);goto done;}
        }free(base);
    }
    qsort(all.rows,all.count,sizeof(*all.rows),job_compare);
    for(k=0;k<all.count;++k)for(j=0;j<k;++j)if(!fold_compare(all.rows[k].package,all.rows[j].package) && !fold_compare(all.rows[k].relative_stem,all.rows[j].relative_stem)){snprintf(error,sizeof(error),"Case-insensitive output stem collision: %s and %s",all.rows[j].source,all.rows[k].source);goto done;}
    tracks=join(out,"tracks");diag=join(out,"_diagnostics_c");if(!tracks || !diag)goto done;
    if(directories(diag,error,sizeof(error)))goto done;
    results_manifest=join(diag,"results.ownership.tsv");if(!results_manifest)goto done;
    if(read_ownership(results_manifest,out,&result_own,error,sizeof(error)))goto done;
    results_dir=unique_path(diag,"results-stage",1);if(!results_dir)goto done;
    results_stage=join(results_dir,"results.csv");if(!results_stage)goto done;
    results=exclusive_file(results_stage);if(!results)goto done;
    fputs("source,status,ms2_path,error\n",results);
    for(k=0;k<all.count;++k){int status;char*name,*relative;
        error[0]=0;status=convert(&all.rows[k],all.rows[k].package,&options,error,sizeof(error));if(status)++failures;
        printf("%s: %s",status ? "FAILED" : "OK",all.rows[k].source);if(status)printf(": %s",error);putchar('\n');
        csv_field(results,all.rows[k].source);fputc(',',results);fputs(status ? "failed," : "ok,",results);
        name=concat(all.rows[k].relative_stem,".MS2");relative=name ? join("tracks",name) : NULL;
        {char*full=relative ? join(all.rows[k].package,relative) : NULL;const char*display=full;
            if(full && !strncmp(full,out,strlen(out)) && full[strlen(out)]=='/')display=full+strlen(out)+1;
            csv_field(results,!status && display ? display : "");free(full);}fputc(',',results);csv_field(results,status ? error : "");fputc('\n',results);free(name);free(relative);
    }
    if(finish_file(results)){results=NULL;set_error(error,sizeof(error),"Cannot finish results CSV");goto done;}results=NULL;
    if(add_artifact(&result_files,copy_text(results_stage),copy_text("_diagnostics_c/results.csv"),error,sizeof(error)))goto done;
    if(publish(out,results_manifest,out,results_dir,&result_files,&result_own,options.force,error,sizeof(error)))goto done;
    exit_code=failures ? 1 : 0;error[0]=0;
done:
    if(results && finish_file(results))set_error(error,sizeof(error),"Cannot close results CSV");
    if(exit_code && !failures && !error[0])set_error(error,sizeof(error),"CLI failed (allocation or filesystem error)");
    if(error[0])fprintf(stderr,"%s\n",error);
    free_artifacts(&result_files,1);if(results_stage)remove(results_stage);if(results_dir){char*p=join(results_dir,"ownership.pending.tmp"),*q=join(results_dir,"ownership.final.tmp");if(p)remove(p);if(q)remove(q);free(p);free(q);remove_dir(results_dir);}
    for(k=0;k<all.count;++k){free(all.rows[k].source);free(all.rows[k].stem);free(all.rows[k].relative_stem);free(all.rows[k].package);}free(all.rows);free_ownership(&result_own);
    free(input);free(out);free(tracks);free(diag);free(results_stage);free(results_manifest);free(results_dir);return exit_code;
}
