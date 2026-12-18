"""Exercise production TF protocol logic with a host filesystem and SHA-256."""
import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))


FIXTURE = r'''
#pragma once
#include <stdlib.h>
#ifdef _WIN32
#include <direct.h>
#else
#include <sys/stat.h>
#define _mkdir(path) mkdir(path,0755)
#endif
#include "sha256.h"
#define sha256Init Sha256Initialise
#define sha256Update Sha256Update
#define sha256Final(ctx,out) Sha256Finalise(ctx,(SHA256_HASH *)(out))
long flen(FILE *);
int frename(FILE *,const char *);

int fixture_close(FILE *);
#define fclose fixture_close
int fixture_delete(const char *);
#define fdelete_by_name fixture_delete
#define fget_free_space(root,kib) ((void)(root),*(kib)=65536,0)
#define f_free_cache(root) ((void)(root),0)
'''
HARNESS = r'''
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "workspace_tf_sync.h"
#include "tf_sync_fixture.h"
static uint32_t generation=1;
static char response[128];
static unsigned replies;
static int fail_promotion;
static FILE *pending;
static const char *rename_from;
static char rename_to[96];
static const char *dest="chipmoe/OFL.txt";
static const char *tmp="chipmoe/CD_SYNC.TMP";
static char bak[96], txn[96];
static int fail_cleanup;
static enum { TXN_OK, TXN_SHORT_WRITE, TXN_BAD_READBACK } txn_fault;
static FILE *txn_writer;
int fixture_delete(const char *path){
    if(fail_cleanup && strstr(path, ".BAK")) return -1;
    return remove(path);
}
uint32_t codex_sd0_generation(void){return generation;}
bool codex_sd0_font_lock(uint32_t n){return n && n==generation;}
void codex_sd0_font_unlock(void){}
const char *codex_sd_root_path(void){return "./";}
void codex_sd0_bump_generation(void){generation++;}
void chipmoe_web_reply(const char *line,unsigned size){assert(size<sizeof(response));memcpy(response,line,size);response[size]=0;++replies;}
static int formats;
static bool fat32;
bool workspace_sd0_fat32_locked(void){return fat32;}
void workspace_sd0_card_job(char *result,unsigned n,uint32_t key){
    if(key){assert(key==0x12345678);formats++;fat32=true;snprintf(result,n,"TF FAT32 OK\n");}
    else snprintf(result,n,"TF CARD FAT16 960 12345678\n");
}
long flen(FILE *f){long pos=ftell(f);fseek(f,0,SEEK_END);long size=ftell(f);fseek(f,pos,SEEK_SET);return size;}
int frename(FILE *f,const char *name){
    if(fail_promotion==3) return -1;
    rename_from = fail_promotion==2 ? bak : tmp;
    if(rename_from==tmp && fail_promotion==1){fail_promotion=2;return -1;}
    assert(!pending);pending=f;
    int prefix=(int)(strrchr(tmp,'/')-tmp+1);
    snprintf(rename_to,sizeof(rename_to),"%.*s%s",prefix,tmp,name);return 0;
}
#undef fclose
int fixture_close(FILE *f){
    bool move=(f==pending);
    if(f==txn_writer)txn_writer=NULL;
    int rc=fclose(f);
    if(move){pending=NULL;if(!rc)rc=rename(rename_from,rename_to);}
    return rc;
}
#define fclose fixture_close
static FILE *fixture_fopen(const char *path,const char *mode)
{
    const char *bin_mode = !strcmp(mode, "r") ? "rb" : !strcmp(mode, "w+") ? "wb+" : !strcmp(mode, "r+") ? "rb+" : mode;
    /* Emulate the SDK's full-path creation, including missing parents. */
    if (!strcmp(mode,"w+") && !strncmp(path,"./chipmoe/",10)) {
        char parent[96]; snprintf(parent,sizeof(parent),"%s",path);
        *strrchr(parent,'/')=0;
        _mkdir("chipmoe"); _mkdir(parent);
    }
    if (strlen(path) >= 4 && !strcmp(path + strlen(path) - 4, ".TXN")) {
        if (!strcmp(mode, "w+")) {
            FILE *f = fopen(path, bin_mode);
            if (txn_fault == TXN_SHORT_WRITE) txn_writer = f;
            return f;
        }
        if (txn_fault == TXN_BAD_READBACK && !strcmp(mode, "r")) {
            FILE *f = fopen(path, bin_mode);
            if (f) {
                assert(!fclose(f));
                f = fopen(path, "wb");
                assert(f && fputc('x', f) == 'x' && !fclose(f));
                txn_fault = TXN_OK;
            }
            return fopen(path, bin_mode);
        }
    }
    return fopen(path, bin_mode);
}

static size_t fixture_fwrite(const void *data,size_t size,size_t count,FILE *f)
{
    if (f == txn_writer) {
        assert(size == 1 && count > 1);
        return fwrite(data, size, count - 1, f);
    }
    return fwrite(data, size, count, f);
}

/* Include the protocol so the fixture can pause the worker before CDC poll. */
#define fopen fixture_fopen
#define fwrite fixture_fwrite
#include "workspace_tf_sync.c"
#undef fwrite
#undef fopen

static void check(const char *value){if(strcmp(response,value))fprintf(stderr,"got: %s want: %s",response,value);assert(!strcmp(response,value));}
static void cmd(const char *s,const char *expected){uint32_t crc;assert(!workspace_tf_sync_command(s,3,&crc));check(expected);}
static void submit(const char *s, uint32_t crc) {
    uint8_t *data=malloc(3);assert(data);memcpy(data,s,3);
    workspace_tf_sync_submit_chunk(data,3,crc);
}
static void send_upload(const char *sha){
    char line[160];snprintf(line,sizeof(line),"TF BEGIN %s 3 %s",dest,sha);cmd(line,"TF BEGIN OK\n");
    uint32_t crc;assert(workspace_tf_sync_command("TF CHUNK 0 3 352441c2",3,&crc)==3);
    submit("xxx",crc);check("ERR checksum\n");
    assert(workspace_tf_sync_command("TF CHUNK 0 3 352441c2",3,&crc)==3);
    submit("abc",crc);check("TF OK 3\n");
}
int main(void){
    const char *sha="ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";
    unsigned key=workspace_cdc_crc32("OFL.txt",7);
    snprintf(bak,sizeof(bak),"chipmoe/%08x.BAK",key);
    snprintf(txn,sizeof(txn),"chipmoe/%08x.TXN",key);
    assert(workspace_tf_sync_valid_path(dest));assert(workspace_tf_sync_valid_path("chipmoe/gemini/idle_calm.mjpg"));
    assert(!workspace_tf_sync_valid_path("chipmoe/gpt/../x.jpg"));assert(!workspace_tf_sync_valid_path("chipmoe/gpt/n.JPG"));
    assert(!workspace_tf_sync_valid_path("chipmoe\\fonts\\other.ttf"));
    workspace_tf_sync_start();cmd("TF INFO","TF INFO 1 16384 1\n");
    cmd("TF STAT chipmoe/OFL.txt","ERR not_fat32\n");
    cmd("TF CARD","TF CARD FAT16 960 12345678\n");
    assert(!workspace_tf_format_allowed(0,3) && !workspace_tf_format_allowed(0x12345678,4));
    assert(!workspace_tf_format_allowed(0x12345679,3) && !formats);
    workspace_tf_confirm_format(0x12345678,3);check("TF FAT32 OK\n");
    assert(formats==1 && !workspace_tf_format_allowed(0x12345678,3));
    cmd("TF STAT chipmoe/OFL.txt","TF STAT MISSING\n");
    cmd("TF STAT ../x","ERR path\n");
    cmd("TF SPACE","TF SPACE 65536\n");
    cmd("TF PART ../x","ERR path\n");
    cmd("TF PART FW","TF STAT MISSING\n");
    char start[160];snprintf(start,sizeof(start),"TF START %s 3 %s ",dest,sha);
    char line2[180];
    snprintf(line2,sizeof(line2),"%s4",start);cmd(line2,"ERR parameter\n");
    snprintf(line2,sizeof(line2),"%s0",start);cmd(line2,"TF BEGIN OK\n");
    uint32_t crc2;
    assert(workspace_tf_sync_command("TF CHUNK 0 1 e8b7be43",3,&crc2)==1);
    uint8_t *one=malloc(1);*one='a';workspace_tf_sync_submit_chunk(one,1,crc2);check("TF OK 1\n");
    snprintf(line2,sizeof(line2),"%s1",start);cmd(line2,"TF BEGIN OK\n");
    workspace_tf_sync_disconnect();
    cmd("TF PART chipmoe/OFL.txt","TF STAT OK 1 ca978112ca1bbdcafac231b39a23dc4da786eff8147c4e72b9807785afee48bb\n");
    snprintf(line2,sizeof(line2),"%s2",start);cmd(line2,"ERR offset\n");
    snprintf(line2,sizeof(line2),"%s1",start);cmd(line2,"TF BEGIN OK\n");
    cmd("TF CHUNK 0 1 0","ERR chunk\n");
    assert(workspace_tf_sync_command("TF CHUNK 1 2 c2a92b38",3,&crc2)==2);
    uint8_t *rest=malloc(2);memcpy(rest,"bc",2);workspace_tf_sync_submit_chunk(rest,2,crc2);check("TF OK 3\n");
    workspace_tf_sync_disconnect();
    snprintf(line2,sizeof(line2),"%s3",start);cmd(line2,"TF BEGIN OK\n");
    cmd("TF ABORT","TF ABORTED\n");
    cmd("TF PART chipmoe/OFL.txt","TF STAT MISSING\n");
    send_upload(sha);cmd("TF COMMIT","TF COMMITTED\n");assert(generation==2);
    cmd("TF STAT chipmoe/OFL.txt","TF STAT OK 3 ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad\n");
    FILE *old=fopen(dest,"wb");assert(old);assert(fwrite("old",1,3,old)==3);assert(!fclose(old));
    send_upload("0000000000000000000000000000000000000000000000000000000000000000");cmd("TF COMMIT","ERR checksum\n");
    send_upload(sha);fail_promotion=1;cmd("TF COMMIT","ERR rename OFL.txt -1 0 0\n");assert(generation==2);
    old=fopen(dest,"rb");assert(old);char data[4]={0};assert(fread(data,1,3,old)==3);assert(!strcmp(data,"old"));fclose(old);
    assert(!fopen(bak,"rb"));fail_promotion=0;
    send_upload(sha);cmd("TF COMMIT","TF COMMITTED\n");assert(generation==3);
    cmd("TF STAT chipmoe/OFL.txt","TF STAT OK 3 ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad\n");
    assert(!fopen(bak,"rb"));
    send_upload(sha);cmd("TF ABORT","TF ABORTED\n");assert(!fopen(tmp,"rb"));
    /* Split transfer. Stale session and duplicate offset never arm reception. */
    cmd("TF BEGIN chipmoe/OFL.txt 3 ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad","TF BEGIN OK\n");
    uint32_t crc;
    assert(!workspace_tf_sync_command("TF CHUNK 0 1 e8b7be43",5,&crc));check("ERR chunk\n");
    assert(workspace_tf_sync_command("TF CHUNK 0 1 e8b7be43",3,&crc)==1);
    uint8_t *part=malloc(1);assert(part);*part='a';
    workspace_tf_sync_submit_chunk(part,1,crc);check("TF OK 1\n");
    cmd("TF CHUNK 0 1 e8b7be43","ERR chunk\n");
    assert(workspace_tf_sync_command("TF CHUNK 1 2 c2a92b38",3,&crc)==2);
    part=malloc(2);assert(part);memcpy(part,"bc",2);
    workspace_tf_sync_submit_chunk(part,2,crc);check("TF OK 3\n");
    cmd("TF COMMIT","TF COMMITTED\n");
    send_upload(sha);workspace_tf_sync_on_unmount();generation=0;cmd("TF COMMIT","ERR no_sd\n");
    generation=4;
    const char *stat="TF STAT chipmoe/OFL.txt";
    const char *valid="TF STAT OK 3 ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad\n";

    for (int fault = TXN_SHORT_WRITE; fault <= TXN_BAD_READBACK; ++fault) {
        send_upload(sha);
        txn_fault = fault;
        cmd("TF COMMIT", "ERR journal\n");
        txn_fault = TXN_OK;
        assert(!fopen(txn, "rb") && !fopen(bak, "rb"));
        cmd(stat, valid);
        send_upload(sha);
        cmd("TF COMMIT", "TF COMMITTED\n");
    }

    for (int late = 0; late < 2; ++late) {
        snprintf(line2, sizeof(line2), "%s0", start);
        cmd(line2, "TF BEGIN OK\n");
        assert(!workspace_tf_sync_busy());
        assert(workspace_tf_sync_command("TF CHUNK 0 3 352441c2", 3, &crc) == 3);
        job.next_offset = 0;
        job.changed = false;
        job.session = 3;
        job.generation = generation;
        job.chunk = malloc(3);
        assert(job.chunk);
        memcpy(job.chunk, "abc", 3);
        job.length = 3;
        job.crc = crc;
        atomic_set(&cancelled, 0);
        atomic_set(&state, WRITE_CHUNK);
        run_job(WRITE_CHUNK);
        assert(!strcmp(result, "TF OK 3\n"));
        unsigned before = replies;
        if (late) {
            assert(!workspace_tf_sync_command("TF ABORT", 3, &crc));
            assert(replies == before);
        }
        atomic_set(&state, DONE);
        assert(workspace_tf_sync_busy());
        if (!late) cmd("TF ABORT", "TF ABORTED\n");
        workspace_tf_sync_poll(3);
        check("TF ABORTED\n");
        assert(replies == before + 1);
        assert(!workspace_tf_sync_busy() && !job.chunk && !upload.generation);
        assert(!fopen(tmp, "rb"));
    }

    /* Missing destination after both promotion and immediate rollback fail. */
    send_upload(sha);fail_promotion=3;cmd("TF COMMIT","ERR backup_exists\n");
    assert(!fopen(dest,"rb"));fail_promotion=2;
    cmd(stat,valid);assert(!fopen(bak,"rb")&&!fopen(txn,"rb"));fail_promotion=0;
    /* Cleanup errors are visible. A verified published file can finish cleanup. */
    send_upload(sha);fail_cleanup=1;cmd("TF COMMIT","ERR cleanup\n");fail_cleanup=0;
    old=fopen(bak,"wb");assert(old);fputc('x',old);fclose(old);
    cmd(stat,valid);assert(!fopen(bak,"rb")&&!fopen(txn,"rb"));
    /* Orphans and corrupt records are preserved, never assigned by directory. */
    old=fopen("chipmoe/CD_SYNC.BAK","wb");assert(old);fputc('z',old);fclose(old);
    send_upload(sha);cmd("TF COMMIT","TF COMMITTED\n");
    old=fopen(bak,"wb");assert(old);fputc('b',old);fclose(old);
    cmd(stat,"ERR backup_exists\n");
    old=fopen(txn,"wb");assert(old);fputc('x',old);fclose(old);
    cmd(stat,"ERR backup_exists\n");
    assert(workspace_tf_sync_valid_path("chipmoe/font.otf"));
    assert(workspace_tf_sync_valid_path("chipmoe/OFL.txt"));
    assert(workspace_tf_sync_valid_path("chipmoe/gpt/idle_calm.mjpg"));
    assert(workspace_tf_sync_valid_path("chipmoe/gemini/wake.mjpg"));
    assert(workspace_tf_sync_valid_path("chipmoe/deepseek/sleep_in.mjpg"));
    assert(workspace_tf_sync_valid_path("chipmoe/glm/sleep_out.mjpg"));
    assert(workspace_tf_sync_valid_path("chipmoe/kimi/idle_stretch.mjpg"));
    assert(workspace_tf_sync_valid_path("chipmoe/minimax/think.mjpg"));
    assert(workspace_tf_sync_valid_path("chipmoe/hunyuan/celebrate.mjpg"));
    assert(!workspace_tf_sync_valid_path("chipmoe/unknown/wake.mjpg"));
    assert(!workspace_tf_sync_valid_path("chipmoe/gpt/../wake.mjpg"));
    assert(!workspace_tf_sync_valid_path("chipmoe/gpt/WAKE.mjpg"));
    assert(!workspace_tf_sync_valid_path("chipmoe/gpt/wake.mp4"));
    /* Verify long-filename direct write, bad-checksum cleanup, overwrite, and TF DEL. */
    dest="chipmoe/gpt/await_user.mjpg";
    tmp="chipmoe/gpt/CD_SYNC.TMP";
    send_upload("0000000000000000000000000000000000000000000000000000000000000000");
    cmd("TF COMMIT","ERR checksum\n");
    assert(!fopen(dest,"rb") && !fopen(tmp,"rb"));
    send_upload(sha);cmd("TF COMMIT","TF COMMITTED\n");
    cmd("TF STAT chipmoe/gpt/await_user.mjpg","TF STAT OK 3 ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad\n");
    assert(!fopen(tmp,"rb"));
    send_upload(sha);cmd("TF COMMIT","TF COMMITTED\n");
    cmd("TF STAT chipmoe/gpt/await_user.mjpg","TF STAT OK 3 ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad\n");
    cmd("TF DEL ../evil","ERR path\n");
    cmd("TF DEL chipmoe/gpt/await_user.mjpg","TF DELETED\n");
    cmd("TF STAT chipmoe/gpt/await_user.mjpg","TF STAT MISSING\n");
    cmd("TF DEL chipmoe/gpt/await_user.mjpg","TF DELETED\n");
    tmp="chipmoe/gpt/CD_SYNC.TMP";
    old=fopen("chipmoe/CD_SYNC.BAK","rb");assert(old&&fgetc(old)=='z');fclose(old);
    old=fopen(bak,"rb");assert(old&&fgetc(old)=='b');fclose(old);
    old=fopen(txn,"rb");assert(old&&fgetc(old)=='x');fclose(old);
    assert(!workspace_tf_sync_valid_path("chipmoe/extra/idle.mjpg"));
    assert(workspace_tf_sync_valid_path("chipmoe/OFL.txt"));
    assert(workspace_tf_sync_valid_path("chipmoe/font.otf"));
    return 0;
}
'''


class TfSyncTests(unittest.TestCase):
    def test_protocol(self):
        cc = os.environ.get('CC') or shutil.which('cc')
        self.assertIsNotNone(cc, 'Add w64devkit to PATH or set CC')
        with tempfile.TemporaryDirectory() as folder:
            work = Path(folder)
            (work / 'tf_sync_fixture.h').write_text(FIXTURE, encoding='ascii')
            (work / 'test.c').write_text(HARNESS, encoding='ascii')
            desk = ROOT / 'firmware/codex_pet/workspace'
            sha = ROOT / 'sdk/apps/common/LLM/onesdk/src/util'
            exe = work / 'test.exe'
            subprocess.run([cc, '-std=c11', '-I', str(work), '-I', str(desk), '-I', str(sha),
                            str(work / 'test.c'), str(sha / 'sha256.c'),
                            '-o', str(exe)], check=True)
            subprocess.run([str(exe)], cwd=work, check=True)
