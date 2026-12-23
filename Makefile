# OmniScient build system
#
#   make                      native build with the embedded network -> bin/omniscient
#   make pgo                  profile-guided native build (fastest)
#   make ARCH=x86-64-v2|x86-64-v3|x86-64-v4|x86-64-vnni512
#   make tools                trainer, self-play, match runner, SPSA, book builder
#   make tune                 engine with tunable parameters as UCI options -> bin/omniscient-tune
#   make test                 unit, search and UCI tests
#
# Network experiments: make HIDDEN=384 KING_BUCKETS=4 EVALFILE=nets/x.nnue OUT=bin/omniscient-x

CXX      ?= g++
CC       ?= gcc
ARCH     ?= native
VERSION  ?= 1.0
HIDDEN   ?= 256
KING_BUCKETS ?= 1
EVALFILE ?= nets/omniscient.nnue
OUT      ?= bin/omniscient
SHELL    := /bin/bash

ARCHFLAGS_x86-64-v2 = -march=x86-64-v2
ARCHFLAGS_x86-64-v3 = -march=x86-64-v3
ARCHFLAGS_x86-64-v4 = -march=x86-64-v4 -mbmi2 -mprefer-vector-width=512
ARCHFLAGS_x86-64-vnni512 = -march=x86-64-v4 -mbmi2 -mavx512vnni -mprefer-vector-width=512
ARCHFLAGS_native = -march=native -mprefer-vector-width=512
ARCHFLAGS := $(ARCHFLAGS_$(ARCH))
ifeq ($(ARCHFLAGS),)
$(error Unknown ARCH '$(ARCH)')
endif

COMMON    = -O3 $(ARCHFLAGS) -Wall -Wextra -Wno-restrict -Wno-maybe-uninitialized -fno-strict-aliasing -DNDEBUG -Ithird_party/fathom $(EXTRA)
CXXFLAGS  = -std=c++20 $(COMMON) -DOMNI_VERSION='"$(VERSION)"' -DOMNI_HIDDEN=$(HIDDEN) -DOMNI_KING_BUCKETS=$(KING_BUCKETS)
LDFLAGS  := -pthread
ifeq ($(STATIC),1)
LDFLAGS  += -static
endif
ifneq ($(wildcard $(EVALFILE)),)
NETFLAG  := -DOMNI_EVALFILE='"$(EVALFILE)"'
endif

CORE   := src/bitboard.cpp src/position.cpp src/evaluate.cpp src/search.cpp src/syzygy.cpp nnue/nnue.cpp opening/book.cpp
HDRS   := $(wildcard src/*.h nnue/*.h opening/*.h benchmark/*.h training/*.h)
TB     := third_party/fathom/tbprobe.c
FLTO   := -flto=auto

.PHONY: all engine tune tools pgo test clean
all: engine
engine: $(OUT)

$(OUT): $(CORE) src/main.cpp $(HDRS) $(TB) $(wildcard $(EVALFILE)) Makefile
	@mkdir -p $(dir $@) build
	$(CC) -std=gnu11 -O2 $(ARCHFLAGS) -Ithird_party/fathom -w -c $(TB) -o build/tb-$(notdir $@).o
	$(CXX) $(CXXFLAGS) $(NETFLAG) $(FLTO) $(PGOFLAGS) $(CORE) src/main.cpp build/tb-$(notdir $@).o -o $@ $(LDFLAGS)

tune:
	$(MAKE) --no-print-directory OUT=bin/omniscient-tune EXTRA="$(EXTRA) -DOMNI_TUNE" engine

pgo:
	@rm -rf build/pgo && mkdir -p build/pgo
	$(MAKE) --no-print-directory -B OUT=build/pgo/omniscient PGOFLAGS="-fprofile-generate -fprofile-update=atomic -fprofile-dir=$(CURDIR)/build/pgo" FLTO= engine
	./build/pgo/omniscient bench 14 >/dev/null
	$(MAKE) --no-print-directory -B PGOFLAGS="-fprofile-use=$(CURDIR)/build/pgo -fprofile-correction -Wno-missing-profile -Wno-coverage-mismatch" FLTO= PGO_TMP=1 engine-pgo-use
engine-pgo-use:
	@mkdir -p $(dir $(OUT)) build
	$(CC) -std=gnu11 -O2 $(ARCHFLAGS) -Ithird_party/fathom -w -c $(TB) -o build/tb-pgo.o
	$(CXX) $(CXXFLAGS) $(NETFLAG) $(PGOFLAGS) $(CORE) src/main.cpp build/tb-pgo.o -o $(OUT) $(LDFLAGS)

LIBSRC := $(CORE)
build/tb-tools.o: $(TB)
	@mkdir -p build
	$(CC) -std=gnu11 -O2 $(ARCHFLAGS) -Ithird_party/fathom -w -c $(TB) -o $@
define TOOL
bin/$(1): $(2) $(CORE) $(HDRS) build/tb-tools.o $(wildcard $(EVALFILE)) Makefile
	@mkdir -p bin
	$(CXX) $(CXXFLAGS) $(NETFLAG) $(FLTO) $(2) $(CORE) build/tb-tools.o -o $$@ $(LDFLAGS)
tools: bin/$(1)
endef
$(eval $(call TOOL,selfplay,selfplay/selfplay.cpp))
$(eval $(call TOOL,train,training/train.cpp))
bin/train: EXTRA += -ffast-math
$(eval $(call TOOL,match,benchmark/match.cpp))
$(eval $(call TOOL,spsa,tuning/spsa.cpp))
$(eval $(call TOOL,makebook,opening/makebook.cpp))
$(eval $(call TOOL,test-core,tests/test_core.cpp))
$(eval $(call TOOL,test-nnue,tests/test_nnue.cpp))

test: engine bin/test-core bin/test-nnue
	./bin/test-core
	./bin/test-nnue
	python3 tests/test_uci.py $(OUT)

clean:
	rm -rf bin build
