EE_BIN = igrloader.elf
EE_OBJS = entry.o main.o cleanexec.o igr.o menu.o
EE_INCS = -I../../include
EE_CFLAGS = -G0 -Os -Wall -Wextra -Werror -DNEWLIB_PORT_AWARE
NP_IGR_RETURN_PATH ?= mc0:/BOOT/BOOT.ELF
NP_IGR_RESET_DEBUG ?= 0
NP_IGR_DISC_MENU ?= 0
NP_IGR_DISPLAY_MENU ?= 0
NP_STATE_BENCH ?= 0
NP_STATE_MENU ?= 0
NP_STATE_MENU_TEST_INPUT ?= 0
NP_AUDIO_GAP_DECLICK ?= 1
IGR_STATE_MENU := $(if $(filter 1,$(NP_STATE_BENCH) $(NP_STATE_MENU)),1,0)
IGR_MENU_INPUT := $(if $(filter 1,$(NP_IGR_DISC_MENU) $(NP_IGR_DISPLAY_MENU) $(IGR_STATE_MENU)),1,0)
ifeq ($(IGR_MENU_INPUT),1)
EE_OBJS += menu_input.o
endif
ifeq ($(NP_IGR_DISPLAY_MENU),1)
EE_OBJS += display.o display_hook.o menu_position.o
endif
ifeq ($(NP_STATE_MENU),1)
EE_OBJS += state_probe.o state_hooks.o state_wait.o menu_preview.o
STATE_FLAGS = -DNP_STATE_MENU=1 -DNP_IGR_WAIT=1 -DNP_AUDIO_GAP_DECLICK=$(NP_AUDIO_GAP_DECLICK) -DNP_STATE_MENU_TEST_INPUT=$(NP_STATE_MENU_TEST_INPUT)
state_probe.o: ../state_probe.c ../state_probe.h igrloader_config.h
	$(EE_CC) $(EE_CFLAGS) $(EE_INCS) $(STATE_FLAGS) -Wno-unused-function -fno-jump-tables -fno-builtin -fno-tree-loop-distribute-patterns -c $< -o $@
state_hooks.o: ../igrobserve.S
	$(EE_CC) $(EE_CFLAGS) $(EE_INCS) $(STATE_FLAGS) -DNP_STATE_MENU_RESIDENT=1 -c $< -o $@
state_wait.o: ../igrwait.S
	$(EE_CC) $(EE_CFLAGS) $(EE_INCS) $(STATE_FLAGS) -c $< -o $@
endif
EE_LINKFILE = linkfile
EE_LDFLAGS = -Wl,-Map=igrloader.map
EE_LIBS = -lpatches
.DEFAULT_GOAL := all
all: igrloader.bin igrloader_symbols.h
$(EE_BIN): linkfile igrloader_config.h
.PHONY: FORCE
FORCE:
igrloader_config.h: FORCE
	printf '#define NP_IGR_RETURN_PATH "%s"\n' '$(NP_IGR_RETURN_PATH)' > igrloader_config.tmp
	printf '#define NP_IGR_RESET_DEBUG %s\n' '$(NP_IGR_RESET_DEBUG)' >> igrloader_config.tmp
	printf '#define NP_IGR_DISC_MENU %s\n' '$(NP_IGR_DISC_MENU)' >> igrloader_config.tmp
	printf '#define NP_IGR_DISPLAY_MENU %s\n' '$(NP_IGR_DISPLAY_MENU)' >> igrloader_config.tmp
	printf '#define NP_STATE_BENCH %s\n' '$(NP_STATE_BENCH)' >> igrloader_config.tmp
	printf '#define NP_STATE_MENU %s\n' '$(NP_STATE_MENU)' >> igrloader_config.tmp
	printf '#define NP_STATE_MENU_TEST_INPUT %s\n' '$(NP_STATE_MENU_TEST_INPUT)' >> igrloader_config.tmp
	printf '#define NP_AUDIO_GAP_DECLICK %s\n' '$(NP_AUDIO_GAP_DECLICK)' >> igrloader_config.tmp
	if ! cmp -s igrloader_config.tmp $@; then cp igrloader_config.tmp $@; fi
main.o: igrloader_config.h target.h
menu.o: menu.c menu_art.h menu_disc_art.h menu_gif.h ../cdswap.h igrloader_config.h
ifeq ($(NP_IGR_DISPLAY_MENU),1)
menu.o: menu_display_art.h menu_position_art.h display.h
menu_position.o: display.h menu_gif.h
endif
ifeq ($(IGR_STATE_MENU),1)
menu.o: menu_state_art.h ../state_probe.h
endif
ifeq ($(NP_STATE_MENU),1)
menu.o: menu_slots_art.h ../../include/psxcore_file.h
menu_preview.o: menu_gif.h ../state_probe.h ../../include/psxcore_file.h
endif
display.o menu.o: ../../include/psxcore_display.h
display.o: display.c display.h
igr.o: ../../src/igr.c
	$(EE_CC) $(EE_CFLAGS) $(EE_INCS) -c $< -o $@
linkfile: $(PS2SDK)/ee/startup/linkfile Makefile
	sed -e 's/ENTRY(__start);/ENTRY(np_igr_loader_entry);/' -e 's/\.text 0x00100000: {/\.text 0x00084000: { KEEP(*(.igr_entry)) KEEP(*(._psxcore_state*)) KEEP(*(._psxcore_igr_wait))/' -e 's/_end = \. ;/_end = . ; ASSERT(. <= 0x000e0000, "IGR loader overlaps private stack")/' -e 's/PROVIDE(_stack = -1);/PROVIDE(_stack = 0x000e0000);/' -e 's/PROVIDE(_stack_size = 128 \* 1024);/PROVIDE(_stack_size = 32 * 1024);/' -e 's/PROVIDE(_heap_size = -1);/PROVIDE(_heap_size = 0);/' $< > $@
igrloader.bin: $(EE_BIN)
	$(EE_OBJCOPY) -O binary $< $@
igrloader_symbols.h: $(EE_BIN)
	$(EE_TOOL_PREFIX)nm -n $< > igrloader.nm
	awk '$$3 == "_end" {print "#define NP_IGR_LOADER_END 0x" $$1 "u"; n++} $$3 == "np_igr_loader_entry" {print "#define NP_IGR_LOADER_ENTRY 0x" $$1 "u"; n++} $$3 == "np_igr_return_status" {print "#define NP_IGR_LOADER_STATUS 0x" $$1 "u"; n++} $$3 == "np_igr_menu_draw" {print "#define NP_IGR_MENU_DRAW 0x" $$1 "u"; n++} $$3 == "np_igr_menu_input" {print "#define NP_IGR_MENU_INPUT 0x" $$1 "u"; n++} $$3 == "np_igr_menu_discs" {print "#define NP_IGR_MENU_DISCS 0x" $$1 "u"; n++} $$3 == "np_display_mode_hook" {print "#define NP_DISPLAY_MODE_HOOK 0x" $$1 "u"; n++} $$3 == "np_display_buffer_hook" {print "#define NP_DISPLAY_BUFFER_HOOK 0x" $$1 "u"; n++} $$3 == "np_display_profile" {print "#define NP_DISPLAY_PROFILE 0x" $$1 "u"; n++} $$3 == "np_display_profile_state" {print "#define NP_DISPLAY_PROFILE_STATE 0x" $$1 "u"; n++} $$3 == "np_display_upload_pending" {print "#define NP_DISPLAY_UPLOAD_PENDING 0x" $$1 "u"; n++} $$3 == "np_display_prepare_hook" {print "#define NP_DISPLAY_PREPARE_HOOK 0x" $$1 "u"; n++} $$3 == "np_display_position_hook" {print "#define NP_DISPLAY_POSITION_HOOK 0x" $$1 "u"; n++} $$3 == "np_igr_menu_state_request" {print "#define NP_IGR_MENU_STATE_REQUEST 0x" $$1 "u"; n++} END {if (n != 4 + $(IGR_MENU_INPUT) + $(NP_IGR_DISC_MENU) + 7 * $(NP_IGR_DISPLAY_MENU) + $(IGR_STATE_MENU)) exit 1}' igrloader.nm > $@
ifeq ($(NP_STATE_MENU),1)
	awk '$$3 ~ /^np_state_(menu_event|menu_bind|menu_sample_pad|menu_disc_tick|bench_menu_request|probe_pad_entry|display_vblank|rayman_probe)$$/ || $$3 ~ /^np_igr_wait_(begin|end)$$/ {print "#define " toupper($$3) "_ADDR 0x" $$1 "u"; n++} END {if (n != 10) exit 1}' igrloader.nm >> $@
endif
include $(PS2SDK)/samples/Makefile.pref
include $(PS2SDK)/samples/Makefile.eeglobal
