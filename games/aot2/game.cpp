#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include <nx/game.h>
#include <nx/runtime.h>

#include "platform.h"

namespace nx {

const game::Info game::kInfo = {"aot2", "Attack on Titan 2", 0x0100F6C00641C000ull, "io.github.aot2recomp",
                                "private/aot2", 0, "5B6EFBE4C4B7AB6C"};

namespace {

void glslc_fail(CPU& c) {
    log("aot2: %s called: run-time shader compilation is not supported", hle_current_name());
    c.x[0] = 0;
}

void glslc_nop(CPU& c) { c.x[0] = 0; }

// AoT2 initializes GLSLC at startup and gives up (cleans up and exits) when it reports failure. It ships precompiled
// shaders, so report success here and only fail the actual compiles (glslc_fail) if it ever asks for one.
void glslc_init(CPU& c) {
    log("aot2: %s called: reporting success (compiles still fail)", hle_current_name());
    c.x[0] = 1;
}

void fputs_logged(CPU& c) {
    static const uint64_t real = find_symbol("fputs");
    const char* s = reinterpret_cast<const char*>(c.x[0]);
    if (s) {
        std::string line(s, strnlen(s, 1024));
        while (!line.empty() && (line.back() == '\n' || line.back() == '\r')) line.pop_back();
        log("[guest fputs] %s", line.c_str());
    }
    if (real) call(c, real);
    else c.x[0] = 0;
}

}  // namespace

NX_HLE("fputs", fputs_logged);

NX_HLE("glslcInitialize", glslc_init);
NX_HLE("glslcCompile", glslc_fail);
NX_HLE("glslcCompilePreSpecialized", glslc_fail);
NX_HLE("glslcCompileSpecialized", glslc_fail);
NX_HLE("glslcFinalize", glslc_nop);
NX_HLE("glslcSetAllocator", glslc_nop);
NX_HLE("glslcGetDefaultOptions", glslc_nop);
NX_HLE("glslcGetVersion", glslc_nop);

void game::after_init() {
    game::renderer_start();
#if defined(_WIN32)
    if (!std::getenv("NX_IMAGE_STORAGE")) _putenv_s("NX_IMAGE_STORAGE", "0");
    if (!std::getenv("NX_HUD_1080")) _putenv_s("NX_HUD_1080", "0");
    if (!std::getenv("NX_GAME_LANGUAGES")) _putenv_s("NX_GAME_LANGUAGES", "ja en-us fr de it es ko zh-hans zh-hant");
#else
    setenv("NX_IMAGE_STORAGE", "0", 0);
    setenv("NX_HUD_1080", "0", 0);
    setenv("NX_GAME_LANGUAGES", "ja en-us fr de it es ko zh-hans zh-hant", 0);
    setenv("NX_ALLOW_ANY_BUILD", "1", 0);
#endif
}

void game::renderer_start() {
    static std::atomic<bool> started{false};
    if (started.exchange(true)) return;
#if defined(__ANDROID__)
    setenv("NX_CLEARS_V2", "1", 0);
    setenv("NX_EXP_NO_WB", "1", 0);
    setenv("NX_LOAD_CLEAR", "0", 0);
#endif
}

void game::first_frame() {}

}  // namespace nx
