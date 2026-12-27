TITLE       := USB-Formatter Phase 2 Diagnostics
# Native diagnostic PKG build; sector writes remain disabled in the backend.
VERSION     := 0.1
TITLE_ID    := UFRM00001
CONTENT_ID  := IV0000-UFRM00001_00-USBFORMATDIAG000

TOOLCHAIN   := $(OO_PS4_TOOLCHAIN)
CDIR        := linux
BUILD       := build/ps4
LIBS        := -lc -lkernel -lc++ -lSceUsbd -lSceSysmodule -lSceMsgDialog -lSceCommonDialog
# Runtime files every PKG needs, copied from the SDK at build time.
RUNTIME     := sce_sys/about/right.sprx sce_module/libc.prx sce_module/libSceFios2.prx
CXXFLAGS    := --target=x86_64-pc-freebsd12-elf -fPIC -funwind-tables -nostdinc++ \
-isysroot $(TOOLCHAIN) \
-isystem $(TOOLCHAIN)/include/c++/v1 \
-isystem $(TOOLCHAIN)/include \
-idirafter $(TOOLCHAIN)/include/orbis/_types \
-I src \
-include stdlib.h \
-std=c++17 \
-D_GNU_SOURCE \
-U__FreeBSD__ \
-Wall -Wextra
LDFLAGS     := -m elf_x86_64 -pie --script $(TOOLCHAIN)/link.x --eh-frame-hdr -L$(TOOLCHAIN)/lib $(LIBS) $(TOOLCHAIN)/lib/crt1.o

.PHONY: all clean
all: $(CONTENT_ID).pkg

$(BUILD):
	mkdir -p $(BUILD) sce_sys

$(BUILD)/main.o: app/main.cpp | $(BUILD)
	clang++-18 $(CXXFLAGS) -c $< -o $@

$(BUILD)/msc_transport.o: src/usb/msc_transport.cpp | $(BUILD)
	clang++-18 $(CXXFLAGS) -c $< -o $@

eboot.bin: $(BUILD)/main.o $(BUILD)/msc_transport.o
	ld.lld $(LDFLAGS) $^ -o $(BUILD)/usbformatter-diagnostics.elf
	$(TOOLCHAIN)/bin/$(CDIR)/create-fself -in=$(BUILD)/usbformatter-diagnostics.elf -out=$(BUILD)/usbformatter-diagnostics.oelf --eboot "eboot.bin" --paid 0x3800000000000011

sce_sys/param.sfo: Makefile
	$(TOOLCHAIN)/bin/$(CDIR)/PkgTool.Core sfo_new $@
	$(TOOLCHAIN)/bin/$(CDIR)/PkgTool.Core sfo_setentry $@ APP_TYPE --type Integer --maxsize 4 --value 1
	$(TOOLCHAIN)/bin/$(CDIR)/PkgTool.Core sfo_setentry $@ APP_VER --type Utf8 --maxsize 8 --value '$(VERSION)'
	$(TOOLCHAIN)/bin/$(CDIR)/PkgTool.Core sfo_setentry $@ ATTRIBUTE --type Integer --maxsize 4 --value 0
	$(TOOLCHAIN)/bin/$(CDIR)/PkgTool.Core sfo_setentry $@ CATEGORY --type Utf8 --maxsize 4 --value 'gd'
	$(TOOLCHAIN)/bin/$(CDIR)/PkgTool.Core sfo_setentry $@ CONTENT_ID --type Utf8 --maxsize 48 --value '$(CONTENT_ID)'
	$(TOOLCHAIN)/bin/$(CDIR)/PkgTool.Core sfo_setentry $@ DOWNLOAD_DATA_SIZE --type Integer --maxsize 4 --value 0
	$(TOOLCHAIN)/bin/$(CDIR)/PkgTool.Core sfo_setentry $@ SYSTEM_VER --type Integer --maxsize 4 --value 0
	$(TOOLCHAIN)/bin/$(CDIR)/PkgTool.Core sfo_setentry $@ TITLE --type Utf8 --maxsize 128 --value '$(TITLE)'
	$(TOOLCHAIN)/bin/$(CDIR)/PkgTool.Core sfo_setentry $@ TITLE_ID --type Utf8 --maxsize 12 --value '$(TITLE_ID)'
	$(TOOLCHAIN)/bin/$(CDIR)/PkgTool.Core sfo_setentry $@ VERSION --type Utf8 --maxsize 8 --value '$(VERSION)'

sce_sys/icon0.png:
	python3 tools/make_icon.py $@

$(RUNTIME):
	mkdir -p $(@D)
	cp "$$(find $(TOOLCHAIN) -name $(@F) -print -quit)" $@

pkg.gp4: eboot.bin sce_sys/param.sfo sce_sys/icon0.png $(RUNTIME)
	$(TOOLCHAIN)/bin/$(CDIR)/create-gp4 -out $@ --content-id=$(CONTENT_ID) --files "$^"

$(CONTENT_ID).pkg: pkg.gp4
	$(TOOLCHAIN)/bin/$(CDIR)/PkgTool.Core pkg_build $< .

clean:
	rm -rf $(BUILD) eboot.bin pkg.gp4 $(CONTENT_ID).pkg sce_sys/param.sfo sce_sys/icon0.png $(RUNTIME)
