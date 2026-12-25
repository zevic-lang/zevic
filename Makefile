CC      ?= clang
# The compiler is written in Zevic (tools/zevicc). A seed compiler is built from the committed
# LLVM IR (bootstrap/zevic.ll) with clang alone; the seed builds the compiler from its sources, and
# `make bootstrap` checks that the result writes the very same IR. The C implementation that came
# before lives in zevic-lang/zevic-c.
VERSION := $(shell cat VERSION)
Z1SRC   := $(sort $(wildcard tools/zevicc/src/*.zev))
# SEED: the first compiler, built from bootstrap/zevic.ll by clang alone. It only builds build/zevicc
# and is not a deliverable; keep it under build/bootstrap/.
SEED    := build/bootstrap/zevicc
BIN     := build/zevicc
export ZEVIC_HOME := $(CURDIR)

# The other tools (tools/<name>/src/*.zev) share tools/common; each is built by zevic into build/<name>.
EXTRA   := $(patsubst tools/%/src,%,$(wildcard tools/zevup/src tools/zevimg/src tools/zevdoc/src tools/zevpkg/src tools/zevls/src))
EXTRABIN := $(addprefix build/,$(EXTRA))

all: build/zevicc build/zevpm build/zevfmt $(EXTRABIN)

.PHONY: test-gc test-interop all test clean install zevpm zevfmt fmt fmt-check bootstrap bootstrap-update

$(SEED): bootstrap/zevic.ll runtime/zevic_rt.c
	./tools/bootstrap-build.sh $@

tools/zevicc/src/Version.zev: VERSION
	@printf 'module Zevicc.Version\n\n// Generated from the file VERSION by `make` (do not edit).\nlet Current: String = "%s"\n' "$(VERSION)" > $@

$(BIN): $(SEED) $(Z1SRC) tools/zevicc/src/Version.zev $(wildcard stdlib/Zevic/*/*.zev) runtime/zevic_rt.c
	./$(SEED) $(Z1SRC) -o $@

# zevpm written in Zevic (tools/zevpm), built by zevic
PM2     := build/zevpm
tools/zevpm/src/Version.zev: VERSION
	@printf 'module Zevpm.Version\n\n// Generated from the file VERSION by `make` (do not edit).\nlet Current: String = "%s"\n' "$(VERSION)" > $@

$(PM2): $(BIN) $(wildcard tools/zevpm/src/*.zev) tools/zevpm/src/Version.zev $(wildcard stdlib/Zevic/*/*.zev) runtime/zevic_rt.c
	./$(BIN) tools/zevpm/src/*.zev -o $@

zevpm: $(PM2)

# the formatter, written in Zevic (tools/zevfmt)
FMT     := build/zevfmt
$(FMT): $(BIN) $(wildcard tools/zevfmt/src/*.zev) $(wildcard stdlib/Zevic/*/*.zev) runtime/zevic_rt.c
	./$(BIN) tools/zevfmt/src/*.zev -o $@

zevfmt: $(FMT)

define EXTRA_RULE
tools/$(1)/src/Version.zev: VERSION
	@printf 'module $(2).Version\n\n// Generated from the file VERSION by `make` (do not edit).\nlet Current: String = "%s"\n' "$$(VERSION)" > $$@

build/$(1): $$(BIN) $$(wildcard tools/$(1)/src/*.zev) tools/$(1)/src/Version.zev $$(wildcard tools/common/src/*.zev) $$(wildcard stdlib/Zevic/*/*.zev) runtime/zevic_rt.c
	./$$(BIN) tools/$(1)/src/*.zev tools/common/src/*.zev -o $$@

$(1): build/$(1)
.PHONY: $(1)
endef
$(eval $(call EXTRA_RULE,zevup,Zevup))
$(eval $(call EXTRA_RULE,zevimg,Zevimg))
$(eval $(call EXTRA_RULE,zevdoc,Zevdoc))
$(eval $(call EXTRA_RULE,zevpkg,Zevpkg))
$(eval $(call EXTRA_RULE,zevls,Zevls))

FMT_DIRS := stdlib examples tools

fmt: $(FMT)
	./$(FMT) -w $(FMT_DIRS)

test-interop: $(BIN)
	sh examples/interop/run.sh $(BIN)

fmt-check: $(FMT)
	./$(FMT) -check $(FMT_DIRS)

# the test runner (tests/zevtest.c) is C too
TESTER  := build/zevtest
$(TESTER): tests/zevtest.c
	@mkdir -p build
	$(CC) -std=c11 -O1 -Wall -Wextra -Wno-unused-parameter -Wno-unused-function -pthread $< -o $@

# The collector of `--target wasm32` and the number routines (printf, strtod) of its runtime, on this machine: the
# numbers are checked against the C library.
test-gc:
	@mkdir -p build
	$(CC) -std=c11 -O1 -Wall -DZEVIC_GC_OWN -DZEVIC_GC_HOSTED -Iruntime tests/gc/gc_own_test.c -o build/gc_own_test
	./build/gc_own_test
	$(CC) -std=c11 -O1 -Wall -Iruntime tests/gc/num_test.c -o build/num_test -lm
	./build/num_test
	@if [ "$$(uname -s)" = Linux ]; then \
	  $(CC) -std=gnu11 -O1 -Wall -DZEVIC_GC_OWN -Iruntime tests/gc/gc_native_test.c runtime/gc_own.c -pthread -o build/gc_native_test && \
	  ./build/gc_native_test; fi

# The tests on the Boehm collector (--gc boehm) instead of our own, which is the default
test-boehm: $(BIN) $(PM2) $(FMT) $(TESTER)
	ZEVIC_GC=boehm ZEVIC=$(BIN) ZEVPM=$(PM2) ZEVFMT=$(FMT) $(TESTER) golden
	ZEVIC_GC=boehm ZEVIC=$(BIN) ZEVPM=$(PM2) ZEVFMT=$(FMT) $(TESTER) examples
	ZEVIC_GC=boehm ZEVIC=$(BIN) ZEVPM=$(PM2) ZEVFMT=$(FMT) $(TESTER) zevpm

test: $(BIN) $(PM2) $(FMT) $(TESTER) test-gc
	ZEVIC=$(BIN) ZEVPM=$(PM2) ZEVFMT=$(FMT) $(TESTER) golden
	ZEVIC=$(BIN) ZEVPM=$(PM2) ZEVFMT=$(FMT) $(TESTER) zevpm
	ZEVIC=$(BIN) ZEVPM=$(PM2) ZEVFMT=$(FMT) $(TESTER) examples
	ZEVIC=$(BIN) ZEVPM=$(PM2) ZEVFMT=$(FMT) $(TESTER) zevfmt
	ZEVIC=$(BIN) ZEVPM=$(PM2) ZEVFMT=$(FMT) $(TESTER) install
	ZEVIC=$(BIN) ZEVPM=$(PM2) ZEVFMT=$(FMT) $(TESTER) tools

clean:
	rm -rf build

# ---- the fixed point ----
# The compiler built by the seed writes the IR the seed was made from. `make bootstrap` checks it (stage 2 too).
Z2      := build/zevicc2

$(Z2): $(BIN)
	./$(BIN) $(Z1SRC) -o $@

bootstrap: $(Z2)
	./$(BIN) --emit-ll $(Z1SRC) -o build/stage1.ll
	./$(Z2) --emit-ll $(Z1SRC) -o build/zevicc2.ll
	cmp build/stage1.ll build/zevicc2.ll
	cmp build/zevicc2.ll bootstrap/zevic.ll
	@echo "bootstrap: stage 1 and stage 2 write identical LLVM IR, equal to bootstrap/zevic.ll"

# refresh bootstrap/zevic.ll after the compiler changed (then run `make bootstrap`)
bootstrap-update: $(Z2)
	./$(Z2) --emit-ll $(Z1SRC) -o bootstrap/zevic.ll

# The Raicho toolchain for `zevicc --backend raicho`: rcc (a C compiler and linker) and raicho, from the submodule.
.PHONY: raicho-toolchain
raicho-toolchain:
	git submodule update --init --recursive third_party/rcc
	$(MAKE) -C third_party/rcc
	$(MAKE) -C third_party/rcc/third_party/raicho

# ---- the fixed point with the Raicho backend ----
# bootstrap/rch/ holds the compiler as Raicho IR (in parts); the seed built from it needs only raicho and rcc.
SEED_RCH := build/bootstrap/zevicc-rch

.PHONY: bootstrap-rch bootstrap-rch-update
$(SEED_RCH): $(wildcard bootstrap/rch/zevic.rcht.*) runtime/zevic_rt.c
	./tools/bootstrap-build-raicho.sh $@

bootstrap-rch: $(SEED_RCH)
	rm -rf build/rch2 && mkdir -p build/rch2
	./$(SEED_RCH) --emit-rch --rch-parts 150 $(Z1SRC) -o build/rch2/zevic.rcht
	for f in bootstrap/rch/zevic.rcht.*; do cmp $$f build/rch2/$$(basename $$f); done
	test $$(ls bootstrap/rch | wc -l) = $$(ls build/rch2 | wc -l)
	@echo "bootstrap-rch: the compiler built from bootstrap/rch writes the very same Raicho IR"

# refresh bootstrap/rch after the compiler changed (then run `make bootstrap-rch`)
bootstrap-rch-update: $(Z2)
	rm -rf bootstrap/rch && mkdir -p bootstrap/rch
	./$(Z2) --emit-rch --rch-parts 150 $(Z1SRC) -o bootstrap/rch/zevic.rcht
