FLAGS += -DEIGEN_MPL2_ONLY=1
FLAGS += -isystem dep/flucoma/include -isystem dep/eigen
FLAGS += -isystem dep/hisstools/include -isystem dep/foonathan-memory/include/foonathan
FLAGS += -isystem build/foonathan-memory/src
OBJECTS += build/foonathan-memory/src/libfoonathan_memory-0.7.4.a

TC_MEMORY_FILES := $(wildcard dep/foonathan-memory/CMakeLists.txt dep/foonathan-memory/cmake/* dep/foonathan-memory/src/* dep/foonathan-memory/src/detail/* dep/foonathan-memory/include/foonathan/memory/* dep/foonathan-memory/include/foonathan/memory/detail/*)

$(patsubst %,build/%.o,$(SOURCES)): | build/foonathan-memory/src/config_impl.hpp

build/foonathan-memory/src/config_impl.hpp: $(TC_MEMORY_FILES) dep/flucoma.mk
	$(CMAKE) $(if $(MSYSTEM),,-G "Unix Makefiles") -S dep/foonathan-memory -B build/foonathan-memory \
		-DCMAKE_C_COMPILER="$(CC)" -DCMAKE_CXX_COMPILER="$(CXX)" \
		-DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=OFF \
		-DCMAKE_CXX_STANDARD=17 -DCMAKE_CXX_STANDARD_REQUIRED=ON \
		-DCMAKE_CXX_VISIBILITY_PRESET=hidden -DCMAKE_VISIBILITY_INLINES_HIDDEN=ON \
		-DCMAKE_CXX_FLAGS="$(filter -march=% --target=%,$(FLAGS))" \
		$(if $(ARCH_MAC),-DCMAKE_OSX_ARCHITECTURES=$(if $(ARCH_ARM64),arm64,x86_64) -DCMAKE_OSX_DEPLOYMENT_TARGET=$(patsubst -mmacosx-version-min=%,%,$(MAC_SDK_FLAGS))) \
		-DFOONATHAN_MEMORY_BUILD_EXAMPLES=OFF \
		-DFOONATHAN_MEMORY_BUILD_TESTS=OFF -DFOONATHAN_MEMORY_BUILD_TOOLS=OFF
	@touch $@

build/foonathan-memory/src/libfoonathan_memory-0.7.4.a: build/foonathan-memory/src/config_impl.hpp $(TC_MEMORY_FILES)
	+$(MAKE) -C build/foonathan-memory foonathan_memory
