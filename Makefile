CC      ?= gcc
CFLAGS  ?= -O2 -march=native
CFLAGS  += -std=c11 -Wall -Wextra -Werror -Wformat=2 \
           -fstack-protector-strong -fstack-clash-protection \
           -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=3 -fPIE
LDFLAGS += -pie -Wl,-z,relro,-z,now

BUILD := build
# -Isrc: so src/cli/*.c and tools/*.c find the headers in src/
CFLAGS += -Isrc

# Code shared by more than one program.
COMMON := src/util.c src/collect.c src/procs.c src/attribution.c src/record.c
HDR    := $(wildcard src/*.h src/cli/*.h)

DAEMON := src/vigiad.c src/baseline.c src/storage.c $(COMMON)
CLI    := $(wildcard src/cli/*.c) $(COMMON)
REPLAY := src/replay.c src/baseline.c src/collect.c src/util.c
LOADGEN := tools/loadgen.c src/util.c

.PHONY: all debug demo plot graph clean check-deps

all: $(BUILD)/vigiad $(BUILD)/vigia $(BUILD)/vigia-replay $(BUILD)/loadgen

# vigiad and vigia need the libsodium headers. Without them gcc only says
# "sodium.h: No such file or directory", so say which package to install.
check-deps:
	@echo '#include <sodium.h>' | $(CC) -E -x c - >/dev/null 2>&1 || { \
	  echo; \
	  echo "Missing libsodium development files (sodium.h). Install them:"; \
	  echo "  Fedora/RHEL:   sudo dnf install libsodium-devel"; \
	  echo "  Debian/Ubuntu: sudo apt install libsodium-dev"; \
	  echo "  Arch:          sudo pacman -S libsodium"; \
	  echo "  openSUSE:      sudo zypper install libsodium-devel"; \
	  echo; exit 1; }

$(BUILD)/vigiad: $(DAEMON) $(HDR) | $(BUILD) check-deps
	$(CC) $(CFLAGS) $(DAEMON) -o $@ $(LDFLAGS) -lm -lsodium

$(BUILD)/vigia: $(CLI) $(HDR) | $(BUILD) check-deps
	$(CC) $(CFLAGS) $(CLI) -o $@ $(LDFLAGS) -lm -lsodium

# Runs the daemon's model (baseline.c) again over a recorded CSV.
$(BUILD)/vigia-replay: $(REPLAY) $(HDR) | $(BUILD)
	$(CC) $(CFLAGS) $(REPLAY) -o $@ $(LDFLAGS) -lm

$(BUILD)/loadgen: $(LOADGEN) $(HDR) | $(BUILD)
	$(CC) $(CFLAGS) $(LOADGEN) -o $@ $(LDFLAGS) -pthread

$(BUILD):
	mkdir -p $(BUILD)

# Build with sanitizers to catch memory errors during development.
# AddressSanitizer does not start on linux-hardened kernels; there use
#   make debug SANITIZE=-fsanitize=undefined
SANITIZE ?= -fsanitize=address,undefined
debug: CFLAGS := -O1 -g $(SANITIZE) -fno-omit-frame-pointer \
                 -std=c11 -Wall -Wextra -Werror -Isrc
debug: LDFLAGS :=
debug: clean all

# Run the controlled experiment and draw the graph.
demo: all
	./scripts/demo.sh

PYTHON := $(if $(wildcard .venv/bin/python),.venv/bin/python,python3)

plot:
	$(PYTHON) scripts/plot.py data/demo.csv data/demo-events.csv docs/demo-completa.png
	$(PYTHON) scripts/plot_simple.py data/demo.csv data/demo-events.csv docs/demo.png

# Graph of the installed service: decrypt its history (asks for the Vigia
# password) and draw it. The files stay in build/, outside the repository.
graph: all
	./build/vigia export build/real.csv
	$(PYTHON) scripts/plot.py build/real.csv build/real.png

clean:
	rm -rf $(BUILD)
