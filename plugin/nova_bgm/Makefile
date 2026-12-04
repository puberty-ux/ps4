# Nova Vault BGM - GoldHEN plugin (prx). Needs OO_PS4_TOOLCHAIN and GOLDHEN_SDK.
TOOLCHAIN := $(OO_PS4_TOOLCHAIN)
GH_SDK    := $(GOLDHEN_SDK)
OUT       := build/nova_bgm
LIBS      := -lSceLibcInternal -lGoldHEN_Hook -lkernel -lSceSysmodule -lSceAudioOut -lScePad -lSceUserService

CC := clang
LD := ld.lld

CFLAGS  := --target=x86_64-pc-freebsd12-elf -fPIC -funwind-tables -O2 -DNDEBUG -c -Wall -Wno-unused-function -Wno-unused-variable \
           -Wno-unused-but-set-variable -isysroot $(TOOLCHAIN) -isystem $(TOOLCHAIN)/include -I$(GH_SDK)/include -Iinclude
LDFLAGS := -m elf_x86_64 -pie --script $(TOOLCHAIN)/link.x -e _init --eh-frame-hdr -L$(TOOLCHAIN)/lib -L$(GH_SDK) $(LIBS)

SRCS := $(wildcard source/*.c)
OBJS := $(patsubst source/%.c, build/%.o, $(SRCS))

all: $(OUT).prx

build/%.o: source/%.c
	@mkdir -p build
	$(CC) $(CFLAGS) -o $@ $<

$(OUT).prx: $(OBJS)
	$(LD) $(GH_SDK)/build/crtprx.o $(OBJS) -o $(OUT).elf $(LDFLAGS)
	$(TOOLCHAIN)/bin/linux/create-fself -in=$(OUT).elf -out=$(OUT).oelf --lib=$(OUT).prx --paid 0x3800000000000011

clean:
	rm -rf build
