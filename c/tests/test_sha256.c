#include "ms2_diagnostics.h"
#include <stdio.h>
#include <string.h>
static int check(const char *path,const char *text,size_t repeats,const char *expected) {
    FILE *f=fopen(path,"wb");char hash[65];size_t i,n=strlen(text);int failed=0;
    if(!f)return 1;
    for(i=0;i<repeats;++i)if(fwrite(text,1,n,f)!=n){failed=1;break;}
    if(fclose(f))failed=1;
    if(failed || mc_sha256_file(path,hash) || strcmp(hash,expected)) {
        fprintf(stderr,"SHA-256 vector failed: %s\n",expected);remove(path);return 1;
    }
    if(remove(path))return 1;
    return 0;
}
int main(void) {
    const char *path="test_sha256_input.tmp";
    if(check(path,"",1,"e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"))return 1;
    if(check(path,"abc",1,"ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"))return 1;
    if(check(path,"abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq",1,"248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"))return 1;
    if(check(path,"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa",15625,"cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0"))return 1;
    return 0;
}
