/* SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0
 * Host-only, with an ephemeral Ed25519 test key and synthetic app partition.
 * Invoked from test_ota_pair.py. No server, network, mounts or vehicle access. */
#define TOUAREG_NETD_NO_MAIN
#define _GNU_SOURCE
#include <assert.h>
#include "src/touareg_netd/touareg_netd.c"

int main(int argc, char **argv) {
    assert(argc==4);
    const char *root="app";
    ota_pubkey_slot_t key;
    memset(&key,0,sizeof(key));
    key.active=1;
    FILE *fp=fopen("public.bin","rb");
    assert(fp && fread(key.pubkey,1,32,fp)==32);
    fclose(fp);
    char msg[256];
    ota_verified_meta_t meta;
    const char *version=argv[1], *kind=argv[2], *test=argv[3];
    int rc=ota_verify_tar_internal(root,"pkg.tar",&key,1,&meta,msg,sizeof(msg));
    if (!strcmp(test,"tamper")) { assert(rc==-18); return 0; }
    assert(!rc && meta.signed_ok);
    assert(ota_verify_tar_with_keys(root,"pkg.tar",OTA_TRUSTED_PUBKEYS,
                                   OTA_PUBKEY_SLOT_COUNT,msg,sizeof(msg))==-23);
    rc=ota_match_request(root,&meta,version,kind,msg,sizeof(msg));
    if (!strcmp(test,"reject")) { assert(rc); return 0; }
    assert(!rc);
    if (!strcmp(test,"rollback")) {
        assert(!ota_rollback_backup(root,msg,sizeof(msg)));
        return 0;
    }
    assert(!ota_apply_tar_with_keys(root,"pkg.tar",&key,1,msg,sizeof(msg)));
    assert(!ota_pending(root));
    return 0;
}
