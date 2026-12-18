/* Single USB writer, same-directory 8.3 renames. Publish the journal before
 * touching the live file. Never discard the backup until the final name has
 * been read back. All recovery operations are repeatable across power loss. */
typedef struct {
    char magic[4], name[24];
    uint32_t size;
    uint8_t sha[32];
} aq_install_t;

static void sync_directory(const char *root)
{
    f_flush_wbuf(root);
    f_free_cache(root);
}

static bool asset_exists(const char *path)
{
    FILE *fp=fopen(path,"r");
    if(!fp) return false;
    fclose(fp);
    return true;
}

static bool rename_asset(const char *root,const char *path,const char *name)
{
    FILE *fp=fopen(path,"r");
    if(!fp) return false;
    int rc=frename(fp,name);
    int end=fclose(fp);
    sync_directory(root);
    return !rc && !end;
}

static bool remove_asset(const char *root,const char *path)
{
    FILE *fp=fopen(path,"r");
    if(!fp) return false;
    if(fdelete(fp)!=0) { fclose(fp); return false; }
    sync_directory(root);
    return true;
}

static bool installed(const char *path,const aq_install_t *job)
{
    uint32_t size;
    uint8_t sha[32];
    return compute_file_sha256(path,&size,sha) && size==job->size && !memcmp(sha,job->sha,32);
}

static bool read_install(const char *journal,aq_install_t *job)
{
    FILE *fp=fopen(journal,"r");
    if(!fp) return false;
    bool ok=flen(fp)==sizeof(*job) && fread(job,1,sizeof(*job),fp)==sizeof(*job);
    fclose(fp);
    return ok && !memcmp(job->magic,"AQI1",4) && !job->name[sizeof(job->name)-1] &&
           name_allowed(job->name,false);
}

bool aquarium_recover_install(const char *root)
{
    char journal[96],backup[96],target[96],stage[96];
    snprintf(journal,sizeof(journal),"%saquarium/AQSYNC.JRN",root);
    snprintf(backup,sizeof(backup),"%saquarium/AQSYNC.BAK",root);
    if(!asset_exists(journal)) return !asset_exists(backup);
    aq_install_t job;
    if(!read_install(journal,&job)) {
        /* A torn journal write precedes the first rename. */
        return !asset_exists(backup) && remove_asset(root,journal);
    }
    snprintf(target,sizeof(target),"%saquarium/%s",root,job.name);
    snprintf(stage,sizeof(stage),"%saquarium/AQSYNC.TMP",root);
    if(asset_exists(backup)) {
        if(installed(target,&job)) {
            if(!remove_asset(root,backup)) return false;
        } else {
            if(asset_exists(target) && !remove_asset(root,target)) return false;
            if(!rename_asset(root,backup,job.name) || !asset_exists(target)) return false;
        }
    } else if(!asset_exists(target)) {
        if(!installed(stage,&job) || !rename_asset(root,stage,job.name) ||
           !installed(target,&job)) return false;
    }
    return remove_asset(root,journal);
}

static bool commit_install(const char *root,const char *target,const char *stage,
                           const char *name,uint32_t size,const uint8_t *sha)
{
    char journal[96],backup[96];
    snprintf(journal,sizeof(journal),"%saquarium/AQSYNC.JRN",root);
    snprintf(backup,sizeof(backup),"%saquarium/AQSYNC.BAK",root);
    if(asset_exists(backup) || asset_exists(journal)) return false;
    aq_install_t job={.magic={'A','Q','I','1'},.size=size},check;
    snprintf(job.name,sizeof(job.name),"%s",name);
    memcpy(job.sha,sha,32);
    FILE *fp=fopen(journal,"w+");
    if(!fp) return false;
    bool ok=fwrite(&job,1,sizeof(job),fp)==sizeof(job);
    if(fclose(fp)!=0) ok=false;
    sync_directory(root);
    if(!ok || !read_install(journal,&check) || memcmp(&check,&job,sizeof(job))) return false;
    bool old=asset_exists(target);
    if(old && !rename_asset(root,target,"AQSYNC.BAK")) return false;
    if(!rename_asset(root,stage,name) || !installed(target,&job)) return false;
    if(old && !remove_asset(root,backup)) return false;
    return remove_asset(root,journal);
}
