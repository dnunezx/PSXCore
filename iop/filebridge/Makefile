IOP_BIN = ../../build/psxcore_filebridge.irx
.DEFAULT_GOAL := all
IOP_OBJS = bridge.o native.o worker.o file.o vcd.o cue.o sha1.o boot_sha256.o imports.o
IOP_OBJS_DIR = ../../build/filebridge/
IOP_INCS = -I../../include
IOP_CFLAGS = -O2 -Wall -Wextra -Werror -DNP_FILE_IO_ONLY -DIOMANX_OLD_NAME_ADDDELDRV=0
NP_MMCE_READONLY ?= 0
NP_MMCE_FILE ?= 0
IOP_CFLAGS += -DNP_MMCE_READONLY=$(NP_MMCE_READONLY) -DNP_MMCE_FILE=$(NP_MMCE_FILE)
ifeq ($(NP_MMCE_READONLY),1)
IOP_OBJS += card_commit.o
endif
NP_IGR_DISPLAY_MENU ?= 0
IOP_CFLAGS += -DNP_IGR_DISPLAY_MENU=$(NP_IGR_DISPLAY_MENU)
NP_CD_SWAP ?= 1
IOP_CFLAGS += -DNP_CD_SWAP=$(NP_CD_SWAP)
NP_STATE_MENU ?= 0
IOP_CFLAGS += -DNP_STATE_MENU=$(NP_STATE_MENU)
ifeq ($(NP_CD_SWAP),1)
IOP_OBJS += discset.o
endif
$(IOP_OBJS_DIR)discset.o: ../../src/discset.c ../../include/psxcore_discset.h ../../include/psxcore_cdtoc.h
	$(IOP_CC) $(IOP_CFLAGS) $(IOP_INCS) -c $< -o $@
all: $(IOP_BIN)
include $(PS2SDK)/samples/Makefile.pref
include $(PS2SDK)/samples/Makefile.iopglobal
$(IOP_OBJS_DIR)bridge.o $(IOP_OBJS_DIR)file.o: ../../include/psxcore_file.h ../../include/psxcore_launch.h ../../include/psxcore_vcd.h
$(IOP_OBJS_DIR)bridge.o $(IOP_OBJS_DIR)native.o $(IOP_OBJS_DIR)imports.o: native.h irx_imports.h ../../include/psxcore_nativegate.h
$(IOP_OBJS_DIR)bridge.o $(IOP_OBJS_DIR)native.o $(IOP_OBJS_DIR)worker.o: worker.h
$(IOP_OBJS_DIR)worker.o: irx_imports.h ../../include/psxcore_nativegate.h
$(IOP_OBJS_DIR)file.o: ../../src/file.c
	$(IOP_CC) $(IOP_CFLAGS) $(IOP_INCS) -c $< -o $@
$(IOP_OBJS_DIR)vcd.o: ../../src/vcd.c
	$(IOP_CC) $(IOP_CFLAGS) $(IOP_INCS) -c $< -o $@
$(IOP_OBJS_DIR)cue.o: ../../src/cue.c ../../include/psxcore_cue.h ../../include/psxcore_cdtoc.h
	$(IOP_CC) $(IOP_CFLAGS) $(IOP_INCS) -c $< -o $@
$(IOP_OBJS_DIR)sha1.o: ../../src/sha1.c ../../include/psxcore_hash.h
	$(IOP_CC) $(IOP_CFLAGS) $(IOP_INCS) -c $< -o $@
$(IOP_OBJS_DIR)boot_sha256.o: ../../src/boot_sha256.c ../../include/psxcore_boot.h ../../include/psxcore_hash.h
	$(IOP_CC) $(IOP_CFLAGS) $(IOP_INCS) -c $< -o $@

$(IOP_OBJS_DIR)bridge.o $(IOP_OBJS_DIR)file.o: ../../include/psxcore_cue.h
# Recompile this object when switching the optional bridge commands.
.PHONY: FORCE_BRIDGE
$(IOP_OBJS_DIR)bridge.o: disc_tail.h display_profile.h mmce_vmc.h ../../include/psxcore_display.h FORCE_BRIDGE
$(IOP_OBJS_DIR)bridge.o: ../../include/psxcore_mmce.h ../../include/psxcore_boot.h card_commit.h
$(IOP_OBJS_DIR)card_commit.o: card_commit.h irx_imports.h ../cardread/card_bus.h ../../include/psxcore_mmce.h
ifeq ($(NP_CD_SWAP),1)
$(IOP_OBJS_DIR)bridge.o: ../../include/psxcore_discset.h ../../include/psxcore_cdtoc.h
endif
