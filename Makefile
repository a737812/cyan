# Cyan — build system
# Requires only a C compiler (gcc/clang) and python3 (for the runtime embed step).

CC      ?= cc
PYTHON  ?= python3
CFLAGS  ?= -O2 -g
WARN    ?= -Wall -Wextra -Wno-unused-parameter
ALL_CFLAGS = $(WARN) -Iinclude -I$(BUILD) $(CFLAGS)
LDFLAGS ?=

BUILD   ?= build
BIN      = $(BUILD)

CYANC    = $(BIN)/cyanc
CYANVM   = $(BIN)/cyanvm
CYANAOT  = $(BIN)/cyanaot
CYANAS   = $(BIN)/cyanas
CVM      = $(BIN)/cvm
CYPM     = $(BIN)/cypm
CYANFMT  = $(BIN)/cyanfmt
CYANLINT = $(BIN)/cyanlint
CYANREPL = $(BIN)/cyanrepl
CYANLSP  = $(BIN)/cyanlsp

VM_SRCS  = src/cyanvm.c src/bytecode.c src/cyanrt.c src/cyanjit_x64.c src/cyanjit_arm64.c

.PHONY: all clean test install

all: $(CYANC) $(CYANVM) $(CYANAOT) $(CYANAS) $(CVM) $(CYPM) $(CYANFMT) $(CYANLINT) $(CYANREPL) $(CYANLSP)

$(CVM): $(CYANVM)
	ln -sf cyanvm $@

$(CYPM): tools/cypm.py | $(BUILD)
	cp tools/cypm.py $@ && chmod +x $@

$(CYANFMT): tools/cyanfmt.py | $(BUILD)
	cp tools/cyanfmt.py $@ && chmod +x $@

$(CYANLINT): tools/cyanlint.py | $(BUILD)
	cp tools/cyanlint.py $@ && chmod +x $@

$(CYANREPL): tools/cyanrepl.py | $(BUILD)
	cp tools/cyanrepl.py $@ && chmod +x $@

$(CYANLSP): tools/cyan_lsp.py | $(BUILD)
	cp tools/cyan_lsp.py $@ && chmod +x $@

$(BUILD):
	mkdir -p $(BUILD)

$(CYANC): src/cyanc.c src/bytecode.c include/cyan.h include/cyanrt.h | $(BUILD)
	$(CC) $(ALL_CFLAGS) -o $@ src/cyanc.c src/bytecode.c $(LDFLAGS)

$(CYANVM): $(VM_SRCS) include/cyan.h include/cyanrt.h include/cyanjit.h include/cyan_libc.h | $(BUILD)
	$(CC) $(ALL_CFLAGS) -o $@ $(VM_SRCS) $(LDFLAGS)

$(CYANAS): src/cyanas.c src/bytecode.c include/cyan.h include/cyanrt.h | $(BUILD)
	$(CC) $(ALL_CFLAGS) -o $@ src/cyanas.c src/bytecode.c $(LDFLAGS)

$(BUILD)/cyanrt_embed.h: tools/gen_embed.py include/cyanrt.h include/cyan_libc.h src/cyanrt.c
	$(PYTHON) tools/gen_embed.py $@

$(CYANAOT): src/cyanaot.c src/bytecode.c include/cyan.h include/cyanrt.h $(BUILD)/cyanrt_embed.h | $(BUILD)
	$(CC) $(ALL_CFLAGS) -o $@ src/cyanaot.c src/bytecode.c src/cyanrt.c $(LDFLAGS)

test: all
	bash tests/run_tests.sh

install: all
	install -d $(DESTDIR)/usr/bin
	install -m 755 $(CYANC) $(CYANVM) $(CYANAOT) $(CYANAS) $(CYPM) $(CYANFMT) $(CYANLINT) $(CYANREPL) $(CYANLSP) $(DESTDIR)/usr/bin/
	install -d $(DESTDIR)/usr/share/cyan/std && install -m 644 lib/std/*.cy $(DESTDIR)/usr/share/cyan/std/
	ln -sf cyanvm $(DESTDIR)/usr/bin/cvm

clean:
	rm -rf $(BUILD)
