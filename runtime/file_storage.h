/* Standalone backend entry points, separate from any frontend. */
#ifndef PSXCORE_FILE_STORAGE_H
#define PSXCORE_FILE_STORAGE_H
#include "psxcore_file.h"
int np_file_storage_init(int reset);
int np_file_storage_init_pops(void);
/* True only for an explicit, validated-path disc-set launch request. */
int np_file_disc_set_selected(void);
#if NP_STATE_MENU
#include "state_probe.h"
int np_file_state_menu_identity(const NpFileLaunchRequest *request,NpStateMenuIdentity *identity);
int np_file_state_menu_bind(NpStateMenuIdentity *identity);
#endif
const char *np_file_prepare(int argc,char **argv,NpFileLaunchRequest *out);
const char *np_file_reopen(NpFileLaunchRequest *request);
const char *np_file_bridge_start(const NpFileLaunchRequest *request);
#if NP_MMCE_READONLY
const char *np_file_capture_card(const NpFileLaunchRequest *request);
#endif
const char *np_file_runtime_path(const NpFileLaunchRequest *request,const char *name,char *out,size_t size);
void np_file_storage_exit(void);
int np_file_read_asset(const NpFileLaunchRequest *request,const char *name,void *target,
    unsigned bytes,const unsigned char hash[32]);
#if NP_IGR_DISPLAY_MENU
#include "psxcore_display.h"
int np_file_load_display(NpDisplayProfile *profile);
#endif
extern int np_file_probe_only;
#endif
