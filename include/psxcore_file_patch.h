/* Original guarded direct-file storage adaptations for the pinned runtime. */
#ifndef PSXCORE_FILE_PATCH_H
#define PSXCORE_FILE_PATCH_H
#include "psxcore_patch.h"
const char *np_file_storage_plan(uint32_t runtime,NpPatchSet *set);
/* Requires an SDK SIO2MAN loaded by the MMCE storage startup before transfer. */
const char *np_file_mmce_sio2_plan(uint32_t runtime,NpPatchSet *set);
#endif
