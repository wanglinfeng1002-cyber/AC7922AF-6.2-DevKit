/* Exercise the production two-rename sequence with simulated power cuts.
 * VFS calls below model a single directory with durable close/rename/delete. */
#include <stdint.h>
#include <stdbool.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint8_t data[96]; size_t n; } node_t;
enum { LIVE, STAGE, OLD, JOURNAL };
static node_t files[4];
static int cut,step,fail_rename;
static jmp_buf restart;
static void check(bool ok) { if(!ok) abort(); }
static void changed(void) { if(++step==cut) longjmp(restart,1); }
static node_t *node(const char *path)
{
    const char *p=strrchr(path,'/');
    p=p ? p+1 : path;
    if(!strcmp(p,"bg.bin")) return &files[LIVE];
    if(!strcmp(p,"PVZSYNC.TMP")) return &files[STAGE];
    if(!strcmp(p,"PVZSYNC.BAK")) return &files[OLD];
    check(!strcmp(p,"PVZSYNC.JRN"));
    return &files[JOURNAL];
}
static node_t *open_node(const char *path,const char *mode)
{
    node_t *n=node(path);
    if(*mode=='w') { n->n=0; return n; }
    return n->n ? n : NULL;
}
static size_t write_node(const void *src,size_t n,node_t *f)
{
    check(n<=sizeof(f->data));
    memcpy(f->data,src,n); f->n=n; changed(); return n;
}
static int frename(node_t *src,const char *name)
{
    node_t *dst=node(name);
    if(fail_rename && dst==&files[LIVE]) { fail_rename=0; return -1; }
    check(!dst->n); *dst=*src; src->n=0; changed(); return 0;
}
static int fdelete(node_t *n) { n->n=0; changed(); return 0; }
static bool file_sha256(const char *path,uint32_t *sz,uint8_t *hash)
{
    node_t *n=node(path);
    if(!n->n) return false;
    *sz=n->n; memset(hash,n->data[0],32); return true;
}
static bool name_allowed(const char *p) { return !strcmp(p,"bg.bin"); }
#define FILE node_t
#define fopen open_node
#define flen(f) ((f)->n)
#define fread(p,s,n,f) (memcpy(p,(f)->data,n),(n))
#define fwrite(p,s,n,f) write_node(p,n,f)
static int close_node(node_t *f) { (void)f; return 0; }
#define fclose(f) close_node(f)
#define f_flush_wbuf(root) ((void)(root))
#define f_free_cache(root) ((void)(root))
#include "pvz_install.inc"
int main(void)
{
    for(volatile int i=0;i<=6;i++) {
        memset(files,0,sizeof(files));
        files[STAGE]=(node_t){{2},4};
        files[LIVE]=(node_t){{1},4};
        uint8_t hash[32]; memset(hash,2,sizeof(hash));
        step=0; cut=i; fail_rename=i==6;
        if(!setjmp(restart)) {
            bool ok=commit_install("","bg.bin","PVZSYNC.TMP","bg.bin",4,hash);
            check(ok==(i==0));
        }
        cut=0;
        check(recover_install("") && recover_install(""));
        check(files[LIVE].n==4 && files[LIVE].data[0]==((i==1 || i==2 || i==6) ? 1 : 2));
        check(!files[OLD].n && !files[JOURNAL].n);
    }
    /* Do not accept a different payload under the final name (both replace & fresh install). */
    memset(files,0,sizeof(files));
    files[LIVE]=(node_t){{1},4};
    files[STAGE]=(node_t){{2},4};
    uint8_t wrong[32]={0};
    check(!commit_install("","bg.bin","PVZSYNC.TMP","bg.bin",4,wrong));
    check(recover_install("") && files[LIVE].data[0]==1);
    check(!files[OLD].n && !files[JOURNAL].n);

    memset(files,0,sizeof(files));
    files[STAGE]=(node_t){{2},4};
    check(!commit_install("","bg.bin","PVZSYNC.TMP","bg.bin",4,wrong));
    check(recover_install("") && !files[LIVE].n && !files[OLD].n && !files[JOURNAL].n);
    puts("PASS: TF replacement, fresh corrupt rollback, five power cuts, failed rename and idempotent recovery");
}
