# Every version is built with exactly these flags, so speed differences come from the
# code. No -ffast-math (changes results) and no LTO (could remove the timed work).
CC     := gcc
CFLAGS := -O3 -march=native -std=gnu11 -ffp-contract=fast -Wall -Wextra
LDLIBS := -lm

ASAN_FLAGS := -g -fno-omit-frame-pointer -fsanitize=address,undefined -fno-sanitize-recover=all

BUILD   := build
SRCS    := $(wildcard src/*.c)
KERNELS := $(wildcard src/stage*.c)
HEADERS := $(wildcard src/*.h)
OBJS    := $(SRCS:%.c=$(BUILD)/obj/%.o)
ASAN_OBJS := $(SRCS:%.c=$(BUILD)/asan-obj/%.o)

# Results are tied to a commit. Untracked files do not count as dirty.
GIT_COMMIT = $(shell git rev-parse --short HEAD 2>/dev/null || echo none)
GIT_DIRTY  = $(shell test -z "$$(git status --porcelain --untracked-files=no 2>/dev/null)" && echo no || echo yes)

.PHONY: all test asan bench vec-report clean FORCE
.SECONDARY:

all: $(BUILD)/test_matmul $(BUILD)/bench

test: $(BUILD)/test_matmul
	./$<

asan: $(BUILD)/test_matmul_asan
	./$<

bench: $(BUILD)/bench
	@mkdir -p results
	MATMUL_COMMIT=$(GIT_COMMIT) MATMUL_DIRTY=$(GIT_DIRTY) ./$< $(BENCH_ARGS)

vec-report:
	@for f in $(KERNELS); do \
	  echo "== $$f"; \
	  $(CC) $(CFLAGS) -Isrc -fopt-info-loop-vec-optimized -c $$f -o /dev/null 2>&1 \
	    | grep . || echo "no loops vectorized, interchanged or otherwise transformed"; \
	done

clean:
	rm -rf $(BUILD)

$(BUILD)/test_matmul: $(OBJS) $(BUILD)/obj/tests/test_matmul.o
	$(CC) $(CFLAGS) $^ -o $@ $(LDLIBS)

$(BUILD)/bench: $(OBJS) $(BUILD)/obj/bench/bench.o
	$(CC) $(CFLAGS) $^ -o $@ $(LDLIBS)

$(BUILD)/test_matmul_asan: $(ASAN_OBJS) $(BUILD)/asan-obj/tests/test_matmul.o
	$(CC) $(CFLAGS) $(ASAN_FLAGS) $^ -o $@ $(LDLIBS)

# The benchmark records the flags it was built with.
$(BUILD)/obj/bench/bench.o: CPPFLAGS += -DBUILD_FLAGS='"$(CFLAGS)"'

# The tests fail if a stage file is missing from the registry in src/versions.c.
$(BUILD)/obj/tests/test_matmul.o $(BUILD)/asan-obj/tests/test_matmul.o: \
	CPPFLAGS += -DSTAGE_FILES=$(words $(KERNELS))

# Rewritten only when the compiler or flags change, including flags given on the command
# line. Everything depends on it, so no result can come from a mix of flags.
BUILD_ID := $(CC) $(shell $(CC) -dumpfullversion) $(CFLAGS)
$(BUILD)/flags: FORCE
	@mkdir -p $(@D)
	@echo '$(BUILD_ID)' | cmp -s - $@ || echo '$(BUILD_ID)' > $@

$(BUILD)/asan-obj/%.o: %.c $(HEADERS) Makefile $(BUILD)/flags
	@mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(ASAN_FLAGS) -Isrc -c $< -o $@

$(BUILD)/obj/%.o: %.c $(HEADERS) Makefile $(BUILD)/flags
	@mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Isrc -c $< -o $@
