RACK_DIR ?= ../..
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

.PHONY: check-dist-size
dist: check-dist-size
check-dist-size: all
	@TC_DIST_SIZE=$$(du -sk $(DISTRIBUTABLES) $(TARGET)) || exit 1; \
	printf '%s\n' "$$TC_DIST_SIZE" | awk '{ size += $$1 } END { if (size > 4096) { print "Distribution exceeds 4 MiB unpacked; review its contents before shipping."; exit 1 } }'
