/* SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0
 * Protocol 2. The phone fetches public metadata. Only the authenticated local
 * console can decide applicability, and only a signed TAR can supply a version.
 */
#ifndef TOUAREG_OTA_PLAN_H
#define TOUAREG_OTA_PLAN_H

static int g_ota_restart_required;

static void ota_current_version(const char *root, char *out, size_t n) {
    char path[512];
    snprintf(path,sizeof(path),"%s/eso/bin/apps/wifi_dev/ota_version",root);
    read_small_text(path,out,n,NETD_VERSION);
}

static int ota_number(const char **s, int *value) {
    const char *p=*s;
    int n=0;
    while (*p>='0' && *p<='9') {
        if (p-*s>=6) return 0;
        n=n*10+(*p++-'0');
    }
    if (p==*s) return 0;
    *s=p;
    *value=n;
    return 1;
}

static int ota_version_parts(const char *v, int parts[5]) {
    memset(parts,0,5*sizeof(int));
    if (!v || strlen(v)>40 || *v++!='v' || !ota_number(&v,&parts[0]) || *v!='.') return 0;
    for (int i=1;i<3 && *v=='.';i++) {
        v++;
        if (!ota_number(&v,&parts[i])) return 0;
    }
    if (!*v) { parts[3]=4; return 1; }
    if (*v++!='-') return 0;
    if (!strncmp(v,"alpha",5)) { parts[3]=1; v+=5; }
    else if (!strncmp(v,"beta",4)) { parts[3]=2; v+=4; }
    else if (!strncmp(v,"rc",2)) { parts[3]=3; v+=2; }
    else return 0;
    if (!*v) return 1;
    if (*v=='.' || *v=='-') v++;
    return ota_number(&v,&parts[4]) && !*v;
}

/* Don't hash the two binaries on every status poll. Both are replaced via rename. */
typedef struct { ino_t ino; dev_t dev; off_t bytes; time_t mtime; int match; } ota_cache_t;
static int ota_digest_matches(const char *root,int idx,const char *expected,ota_cache_t *cache) {
    struct stat st;
    char path[512],digest[65];
    snprintf(path,sizeof(path),"%s/%s",root,OTA_ALLOWLIST[idx].rel_dst);
    if (lstat(path,&st) || !S_ISREG(st.st_mode) || st.st_size<=0) return 0;
    if (cache->ino!=st.st_ino || cache->dev!=st.st_dev || cache->bytes!=st.st_size ||
        cache->mtime!=st.st_mtime) {
        if (t_sha256_file(path,digest)) return 0;
        cache->match=!strcmp(expected,digest);
        cache->ino=st.st_ino; cache->dev=st.st_dev;
        cache->bytes=st.st_size; cache->mtime=st.st_mtime;
    }
    return cache->match;
}

static int ota_voice_current(const char *root) {
    static ota_cache_t jar,bridge;
    return ota_digest_matches(root,OTA_VOICE,OTA_VOICE_SHA,&jar) &&
           ota_digest_matches(root,OTA_HOME,OTA_HOME_SHA,&bridge);
}

static void ota_inventory(const char *root,char *list,size_t size) {
    size_t used=0;
    list[0]=0;
    for (int i=0; OTA_ALLOWLIST[i].name;i++) {
        if (!ota_installed(root,i)) continue;
        if (!strcmp(OTA_ALLOWLIST[i].name,"VWPopupFilter.jar") && !ota_installed(root,4)) continue;
        int n=snprintf(list+used,size-used,"%s\"%s\"",used?",":"",OTA_ALLOWLIST[i].name);
        if (n<=0 || (size_t)n>=size-used) { list[0]=0; return; }
        used+=(size_t)n;
    }
}

/* A legacy console can install the six-file base first. Offer the matching
 * same-version supplement once, and only when a previously installed pair differs. */
static const char *ota_plan(const char *root,const char *target,const char *offer,char *msg,size_t cap) {
    int a[5],b[5],order=0;
    char current[48];
    ota_current_version(root,current,sizeof(current));
    if (ota_pending(root)) { snprintf(msg,cap,"请先恢复未完成的更新"); return NULL; }
    if (g_ota_restart_required) { snprintf(msg,cap,"请先在停车后手动重启，让上次更新生效"); return NULL; }
    if ((strcmp(offer,"base") && strcmp(offer,"plus")) ||
        !ota_version_parts(current,a) || !ota_version_parts(target,b)) {
        snprintf(msg,cap,"版本或更新类型无法识别，请检查官方发布页"); return NULL;
    }
    for (int i=0;i<5;i++) if (a[i]!=b[i]) { order=b[i]-a[i]; break; }
    if (order<0) { snprintf(msg,cap,"车上版本更高，已阻止降级"); return NULL; }
    int voice=ota_installed(root,OTA_VOICE) || ota_installed(root,OTA_HOME);
    int plus=voice && !strcmp(offer,"plus");
    if (plus && !ota_pair_ready(root)) {
        snprintf(msg,cap,"控车组件不完整或注册有冲突，请先用完整 U 盘核对"); return NULL;
    }
    if (!order && (!plus || strcmp(target,current) || ota_voice_current(root))) {
        snprintf(msg,cap,"已是当前版本"); return NULL;
    }
    snprintf(msg,cap,"%s",plus ? "含已安装的 Siri 和家庭控车" :
             voice ? "兼容包不更新 Siri 和家庭控车" : "只更新已安装的组件");
    return plus ? "plus" : "base";
}

/* Require a signature even if the device has a legacy unsigned developer flag.
 * A signed manifest alone does not prove that every member made it into the TAR. */
static int ota_match_request(const char *root, const ota_verified_meta_t *meta,
                             const char *version,const char *package,char *msg,size_t cap) {
    if (!meta->signed_ok) { snprintf(msg,cap,"手机升级只接受官方签名包"); return -1; }
    if (ota_pair_check(root,meta->present,msg,cap)) return -1;
    if (!version[0] && !package[0]) {
        /* For renamed legacy files, use the authenticated version, never the filename. */
        char signed_version[64];
        size_t len=meta->ver_len;
        if (len && meta->ver_txt[len-1]=='\n') len--;
        if (!meta->has_ver || !len || len>=sizeof(signed_version) || memchr(meta->ver_txt,0,len)) {
            snprintf(msg,cap,"升级包没有有效版本，请改用新版官方包"); return -1;
        }
        memcpy(signed_version,meta->ver_txt,len);
        signed_version[len]=0;
        return ota_plan(root,signed_version,meta->present[OTA_VOICE]?"plus":"base",msg,cap) ? 0 : -1;
    }
    const char *chosen=ota_plan(root,version,package,msg,cap);
    if (!chosen) return -1;
    size_t n=strlen(version);
    if (strcmp(chosen,package) || !meta->has_ver || memcmp(meta->ver_txt,version,n) ||
        !(meta->ver_len==n || (meta->ver_len==n+1 && meta->ver_txt[n]=='\n'))) {
        snprintf(msg,cap,"签名包版本或类型与所选更新不一致，未安装"); return -1;
    }
    int plus=!strcmp(package,"plus");
    for (int i=0;OTA_ALLOWLIST[i].name;i++) {
        if (meta->present[i]!=(i<OTA_VOICE || plus)) {
            snprintf(msg,cap,"签名包组件与所选类型不匹配，未安装"); return -1;
        }
    }
    return 0;
}

static void handle_ota_plan(int fd,const char *req,const char *end) {
    char version[64],package[16],msg[200],json[320];
    header_get(req,end,"X-OTA-Version",version,sizeof(version));
    header_get(req,end,"X-OTA-Package",package,sizeof(package));
    const char *chosen=ota_plan(get_app_root(),version,package,msg,sizeof(msg));
    if (!chosen) { send_json(fd,200,0,msg); return; }
    snprintf(json,sizeof(json),"{\"ok\":true,\"package\":\"%s\",\"msg\":\"%s\"}",chosen,msg);
    send_resp(fd,200,"OK","application/json; charset=utf-8",json,strlen(json));
}
#endif
