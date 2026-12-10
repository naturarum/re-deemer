# RE-DEEMER for VCV Rack. The DSP is the same te2-dsp engine as the DAW
# plugin, bridged through the te2-capi static library (built by cargo).
#
#   make RACK_DIR=Rack-SDK -j8      # build plugin.dylib
#   make dist                        # package the .vcvplugin
#   make install                     # copy into the local Rack user folder

RACK_DIR ?= Rack-SDK

CARGO ?= $(shell command -v cargo 2>/dev/null || echo $(HOME)/.cargo/bin/cargo)

# Optional explicit Rust target. Windows needs x86_64-pc-windows-gnu (the host
# default toolchain is MSVC, but the Rack SDK links with MinGW); mac/linux leave
# this empty and build the native host target.
CARGO_TARGET ?=
ifeq ($(strip $(CARGO_TARGET)),)
TE2_LIB := $(abspath ..)/target/release/libte2_capi.a
CARGO_TARGET_FLAG :=
else
TE2_LIB := $(abspath ..)/target/$(CARGO_TARGET)/release/libte2_capi.a
CARGO_TARGET_FLAG := --target $(CARGO_TARGET)
endif

FLAGS += -I$(abspath ../crates/te2-capi/include)

SOURCES += $(wildcard src/*.cpp)

DISTRIBUTABLES += res

include $(RACK_DIR)/plugin.mk

# Windows: we link the Rust staticlib (te2-capi) with MinGW g++ ourselves, so we
# must add the Win32 system libraries Rust's std references (winsock, ntdll, ...).
# rustc would add these automatically only if IT performed the final link;
# mac/linux resolve their std deps without help.
ifeq ($(ARCH_OS),win)
WIN_STD_LIBS := -lkernel32 -ladvapi32 -lntdll -luserenv -lws2_32 -ldbghelp -lbcrypt -lsynchronization
LDFLAGS += $(WIN_STD_LIBS)
endif

# The Rust engine builds first; the phony target keeps it fresh on rebuilds
# (cargo itself is the change detector).
$(TARGET): $(TE2_LIB)

$(TE2_LIB): cargo-build

.PHONY: cargo-build
cargo-build:
	cd .. && $(CARGO) build -p te2-capi --release $(CARGO_TARGET_FLAG)

# Offline smoke test: replicates the module's default parameter assembly
# against the real engine, no Rack needed. `make smoke`
.PHONY: smoke
smoke: $(TE2_LIB)
	$(CXX) -std=c++11 -I$(abspath ../crates/te2-capi/include) \
		test/smoke.cpp $(TE2_LIB) $(WIN_STD_LIBS) -o build/smoke && ./build/smoke
