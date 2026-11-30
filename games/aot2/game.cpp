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

// What the game hands GLSLC (x0 = the compile object): its first 0x180 bytes, to learn the object's layout and what the
// game compiles at startup. Only the bytes: the pointers inside are not followed.
void dump_object(const char* what, uint64_t p) {
    if (p < 0x10000 || (p & 7)) return;
    for (uint64_t k = 0; k < 0x180; k += 0x20)
        log("aot2: %s [%llx+%03llx] %016llx %016llx %016llx %016llx", what, (unsigned long long)p, (unsigned long long)k,
            (unsigned long long)ld<uint64_t>(p + k), (unsigned long long)ld<uint64_t>(p + k + 8),
            (unsigned long long)ld<uint64_t>(p + k + 16), (unsigned long long)ld<uint64_t>(p + k + 24));
}

// The game compiles one shader with GLSLC while it starts, and cleans up and exits when that fails. We cannot compile
// GLSL (only the precompiled Maxwell shaders are translated), so say it worked and leave the result empty: draws with
// a program we know nothing about are skipped. If the game reads the result, the crash that follows shows how.
void glslc_compile(CPU& c) {
    log("aot2: %s called: run-time shader compilation is not supported, reporting success with no result",
        hle_current_name());
    dump_object("glslcCompile object", c.x[0]);
    // GLSLCcompileObject: options (0xa8 bytes), input {sources, stages, count} at +0xa8, then lastCompiledResults at +0xc0
    // (seen in the dump: sources/stages are stack pointers at +0xa8/+0xb0, the count 1 at +0xb8, and a null at +0xc0). The
    // game reads *lastCompiledResults right after a successful compile (it crashed reading address 0), so hand it an
    // all-zero GLSLCoutput: size 0, no sections.
    static const uint64_t empty = [] {
        uint64_t a = kernel_alloc(0x1000);
        std::memset(reinterpret_cast<void*>(a), 0, 0x1000);
        return a;
    }();
    if (c.x[0] >= 0x10000) st<uint64_t>(c.x[0] + 0xc0, empty);
    c.x[0] = 1;
}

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
NX_HLE("glslcCompile", glslc_compile);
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
