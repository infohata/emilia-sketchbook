.PHONY: web native run clean

# Native desktop build, for debugging. Needs SDL3 (libsdl3-dev or a local install).
native:
	@cmake -S . -B build/native -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=g++
	@cmake --build build/native -j $$(nproc)

run: native
	@build/native/sketchbook

# Web page in build/web. Needs Emscripten; EMSDK says where it is.
EMSDK ?= $(HOME)/.local/share/emsdk
WEB = PATH="$(EMSDK)/upstream/emscripten:$$PATH" EM_CONFIG="$(EMSDK)/.emscripten"
web:
	@mkdir -p build
	@$(WEB) emcmake cmake -S . -B build/web -DCMAKE_BUILD_TYPE=Release
	@$(WEB) cmake --build build/web -j $$(nproc)
	@python3 -I tools/pack_web.py build/web build/web/site
	@echo "To try it: python3 -m http.server 8377 --bind 127.0.0.1 --directory build/web/site"

clean:
	rm -rf build
