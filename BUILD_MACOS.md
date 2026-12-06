# Building Prism on macOS (Apple silicon / arm64)

Status: **experimental**. This branch builds and launches natively on an M-series Mac
(tested on an M4, macOS with Xcode 27.2). It reaches the login screen, loads shaders and
renders through Apple's OpenGL 4.1 (Metal-backed) driver. In-world behaviour and performance
are not yet validated.

## What differs from the Windows build
- macOS OpenGL is capped at **4.1**. GL 4.2+ entry points (compute, `glBufferStorage`,
  multi-draw indirect, ...) do not exist, so the loader leaves them `nullptr` and the existing
  fallback paths are used. GPU BC7 compression is therefore off on Mac.
  See `ARM64_MAC_PORT_PLAN.md` for the risks and for the planned CPU DXT1/DXT5 replacement.
- Build is arm64 only.
- Not available in this build: FMOD audio, KDU (OpenJPEG is used), the licensed physics
  library, Discord SDK, Vivox voice.
- `indra/newview/llprismautohide.h` is a **temporary stub** (the real files are not in the repo).

## Requirements
- Apple silicon Mac, full **Xcode** (not just Command Line Tools). Run once:
  `sudo xcode-select -s /Applications/Xcode.app/Contents/Developer`,
  `sudo xcodebuild -license accept`, `sudo xcodebuild -runFirstLaunch`
- Homebrew packages: `brew install cmake ninja`
- Python 3 with autobuild: `python3 -m venv ~/.prism-venv && ~/.prism-venv/bin/pip install -r requirements.txt`
- **Clone to a path without spaces** (some third-party CMake steps break otherwise).

## Build
Run everything from the repo root.

```bash
# 1. Environment (the platform defines normally come from autobuild's variables file)
export LL_BUILD_RELEASE="-O3 -gdwarf-2 -fno-omit-frame-pointer -stdlib=libc++ -mmacosx-version-min=11.0 -fPIC -DPIC -DLL_RELEASE=1 -DLL_RELEASE_FOR_DOWNLOAD=1 -DNDEBUG -DLL_DARWIN=1 -DLL_OS_DRAGDROP_ENABLED=1 -DLIB_NDOF=1 -Wno-deprecated-declarations"
export LL_BUILD_RELWITHDEBINFO="$LL_BUILD_RELEASE"
export AUTOBUILD_ADDRSIZE=64 AUTOBUILD_PLATFORM=darwin64
export AUTOBUILD_INSTALL_DIR="$PWD/build-darwin-universal/packages"
export PATH="$HOME/.prism-venv/bin:$PATH"

# 2. Third-party packages. Install one by one; these cannot be downloaded
#    anonymously and must be skipped: fmodstudio, kdu, llphysicsextensions_tpv,
#    discord_sdk, havok-source, llphysicsextensions_source
for p in SDL3 apr_suite boost breakpad bugsplat colladadom cubemaptoequirectangular curl \
  dictionaries discord-rpc dullahan emoji_shortcodes expat freetype glext glib glm glod \
  gntp-growl google-fonts gstreamer10 jemalloc jpegencoderbasic libhunspell libjpeg-turbo \
  libndofdev libpng libxml2 llca lsl_definitions meshoptimizer mikktspace minizip-ng nanosvg \
  nghttp2 nvapi ogg_vorbis open-libndofdev openal openjpeg openssl openxr pcre slvoice \
  sse2neon threejs tinyexr tinygltf tracy tut velopack vhacd viewer-fonts viewer-manager \
  vlc-bin vulkan_gltf webrtc websocketpp xxhash zlib-ng; do
  autobuild install -c ReleaseFS_open -A 64 "$p" || echo "FAILED: $p"
done

# 3. Configure and build
cmake -G Ninja -S indra -B build-darwin-universal -DCMAKE_BUILD_TYPE=Release \
  -DVIEWER_CHANNEL=Prism -DOPENSIM:BOOL=OFF -DUSE_FMODSTUDIO=OFF -DUSE_KDU=OFF \
  -DHAVOK_TPV=OFF -DLL_TESTS=OFF -DUSE_OPENAL=ON -DADDRESS_SIZE=64
ln -sfn . build-darwin-universal/sharedlibs/Release   # packaging script expects an Xcode-style path
ninja -C build-darwin-universal firestorm-bin         # roughly 10-15 minutes on a 10-core Mac

# 4. Compile the main-menu nib (the Ninja build does not) and sign for local use
APP=build-darwin-universal/newview/Firestorm.app
ibtool --compile "$APP/Contents/Resources/Firestorm.nib" indra/newview/Firestorm.xib
codesign --force --deep --sign - "$APP"
open "$APP"
```

If `ninja` fails at the end with "patterns could not be found", re-check the `Release` link in step 3.
Logs and settings: `~/Library/Application Support/Firestorm/logs/Firestorm.log`
(profile naming is still the stock Firestorm one on Mac).

## Known issues / next steps
- Replace the `llprismautohide.h` stub with the real implementation.
- CPU DXT1/DXT5 compression is implemented (see below) but has only been smoke-tested: verify in-world for GL errors, visual quality and VRAM numbers.
- Audit remaining Windows-only code (SSE intrinsics, `_BitScanForward`, `%APPDATA%` paths, NVIDIA-only VRAM query).
- Proper `Prism` app naming/icon, Developer ID signing and notarization.

## Async CPU DXT1/DXT5 texture compression (Mac / any GPU without BC7)
- Active when `RenderCompressTexturesDXT` is TRUE (default), the driver exposes `GL_EXT_texture_compression_s3tc`,
  and GPU BC7 is not usable. The log line `Texture compression mode: ...` at startup shows `GPU BC7`,
  `Async CPU DXT1/DXT5` or `OFF`. On Windows with BC7 active the CPU path stays dormant.
- Encoder: vendored `indra/llimage/rgbcx.h` (MIT/public domain, richgel999/bc7enc v1.12), quality level 1,
  wrapped by `LLDXTCompressor` (`lldxtcompressor.{h,cpp}`).
- Compression runs on the existing ImageDecode worker threads (`llimageworker.cpp`); the mip chain rides on
  `LLImageRaw` as a sidecar and is dropped by any call that modifies the pixels.
- `LLImageGL::setImage` uploads the chain with `glCompressedTexImage2D`; `getMipBytes()` and `scaleDown()` are
  compressed-format aware. Normal maps, sculpts, UI/icon/thumbnail/bump textures stay uncompressed.
- Eligible: RGB/RGBA, power-of-two, both edges >= 128. RGB -> DXT1, RGBA -> DXT5.
