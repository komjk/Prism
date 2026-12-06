# Prism: arm64 macOS port plan (draft, from a read-only survey)

Goal: a native Apple silicon build that keeps the fork's priorities: FPS, frame consistency, visual quality.

## Hard constraint
macOS OpenGL is capped at 4.1 (Apple deprecated it) and has no compute shaders, no `glBufferStorage`, no `glMultiDrawElementsIndirect`.
Prism's headline features (MDI batching, persistent-mapped ring buffers, GPU BC7 compute) are 4.3-4.5 features.
On Mac they cannot run as written, so the port is a *fallback-path* port, not a 1:1 feature port.

## What the survey found (good news first)
- The GL loader (`indra/llrender/llgl.cpp`) only resolves 4.2/4.3/4.4/4.5 entry points when `mGLVersion` is high enough, so missing functions stay `nullptr`.
- MDI draw paths (`lldrawpool.cpp`, `lldrawpoolmaterials.cpp`) test `glMultiDrawElementsIndirect` and `glBufferStorage` for null and have an `else` path. Verify the fallback is the original draw path and has no perf regressions.
- `llvertexbuffer.cpp` uses `ARB_vertex_attrib_binding` only when all pointers are non-null (`sUseAttribBinding`). Verify the legacy path still works.
- GPU BC7 (`llbc7compressor.cpp`) self-disables if the compute program or `GL_ARB_texture_compression_bptc` is missing. No crash expected, but no BC7 gain on Mac either.
- Shaders: the `#version` header is injected at runtime by `llshadermgr.cpp` (up to 420 today, so check what is chosen on a 4.1 context; 410 is the max). Only 4 shaders use `#extension` lines: `exoVignetteF`, `fxaaF`, `SMAA`, `CASF`. `CASF.glsl` requires int64 / subgroup extensions that Apple GL does not expose, so it needs a Mac path or has to be disabled.
- Build system already knows arm64: `Variables.cmake` sets `CMAKE_OSX_ARCHITECTURES "arm64;x86_64"`, `newview/CMakeLists.txt` has arm64 physics-stub flags (`llphysicsextensionsos`), and a Mac CI workflow exists (`build_sl_mac_only.yml`).

## Risks / unknowns to resolve
1. **Prebuilt deps**: `autobuild.xml` has ~122 `darwin64` references (3p libs from secondlife/3p-* and 3p.firestormviewer.org). Check each archive is universal or arm64. Any x86_64-only lib needs a rebuild or replacement.
2. **Closed-source/licensed libs**: FMOD Studio and KDU (JPEG2000) are used by CI with signing secrets. A local build needs either those licensed packages or `-DUSE_FMODSTUDIO=OFF -DUSE_KDU=OFF` (OpenJPEG).
3. **SIMD**: ~19 files use x86 intrinsics (`llmath/llvector4a.h`, `llsimdmath.h`, `llvolume.cpp`, `pipeline.cpp`, `llface.cpp`, `lldrawpool.cpp`, ...). Needs an ARM NEON/`sse2neon` shim or a scalar fallback. Check that these are guarded and do not use AVX only.
4. **Windows-only CPU optimisations** from the README (threading/affinity, allocator) need a check for `_WIN32` assumptions.
5. **GL 4.1 core only**: features lost on Mac (BC7 GPU compress, MDI, persistent mapping) mean the FPS gains will be smaller; frame consistency work (staggered shadows, probe management) should carry over.
6. **Long term**: a Metal path (e.g. MoltenGL/ANGLE or native) would be the real route to Prism-class performance on Mac. It is out of scope here but worth raising with the developer.

## Proposed steps
1. Toolchain: install full Xcode, `cmake`, `ninja`, `autobuild` (`pip install -r requirements.txt`).
2. First configure for arm64 only with FMOD/KDU off; list which `darwin64` packages fail or are x86_64.
3. Replace/rebuild missing arm64 deps.
4. Guard/port SIMD to NEON.
5. Compile and fix errors; then launch with GL 4.1 core context and fix shader compile failures (CASF first).
6. Verify fallbacks (draw pools, vertex buffers) and measure FPS on a crowded sim vs. stock Firestorm.
7. Package (.app/.dmg), then signing and notarization (needs Apple Developer ID; developer's call).

## Notes from AGENTS.md (repo invariants to respect during the port)
- MDI already falls back to `glMultiDrawElements` when the indirect path is unavailable, which is the path Mac will use. Its `_mm_prefetch` calls need a NEON / `__builtin_prefetch` equivalent.
- The README says the code is Windows-specific in places: `_BitScanForward` in `llvertexbuffer.cpp` needs `__builtin_ctz`. Also check the `llappviewerwin32.cpp` crash handler, `%APPDATA%` settings paths (Mac needs `~/Library/Application Support`), and the `BellaFirestorm_x64` profile name.
- Any `.glsl` change must bump the salt in `LLGLSLShader::hash()` (the shader cache does not hash source).
- Keep SMAA target clears, FBO 0 restore in `LLRenderTarget::flush()`, and the octree traversal check unchanged.
- The VRAM query is NVIDIA-only; Apple silicon uses unified memory, so VRAM detection needs a Mac path (otherwise it may fall back to the 1 GB default).
- The repo's own Git config names the author as `bella-by-design`; use your own identity on your fork.
