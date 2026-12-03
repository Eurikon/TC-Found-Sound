RACK_DIR ?= ../..
DEP_LOCAL := build/dependencies
EXTRA_CXXFLAGS += -std=c++17

SOURCES += $(wildcard src/*.cpp) $(wildcard shared/engine/*.cpp)
FLAGS += -Ishared/include -iquote shared/engine
FLAGS += -Idep/beads
DISTRIBUTABLES += res
DISTRIBUTABLES += $(wildcard LICENSE*)

include dep/flucoma.mk
include $(RACK_DIR)/plugin.mk

ifdef ARCH_MAC
MAC_SDK_FLAGS := -mmacosx-version-min=10.15
LDFLAGS += -framework Accelerate
endif

CXXFLAGS += -fno-fast-math

.PHONY: dist
dist: all
	python3 .github/scripts/package_plugin.py --binary "$(TARGET)" --platform "$(ARCH_NAME)" --strip "$(STRIP)" --install-name-tool "$(INSTALL_NAME_TOOL)" --otool "$(OTOOL)"
