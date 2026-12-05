IOP_BIN = ../../build/psxcore_cardread.irx
.DEFAULT_GOAL := all
IOP_OBJS = cardread.o imports.o
IOP_OBJS_DIR = ../../build/cardread/
IOP_INCS = -I../../include
IOP_CFLAGS = -O2 -Wall -Wextra -Werror -DIOMANX_OLD_NAME_ADDDELDRV=0
all: $(IOP_BIN)
include $(PS2SDK)/samples/Makefile.pref
include $(PS2SDK)/samples/Makefile.iopglobal
$(IOP_OBJS_DIR)cardread.o: irx_imports.h card_bus.h ../../include/psxcore_mmce.h
$(IOP_OBJS_DIR)imports.o: irx_imports.h
