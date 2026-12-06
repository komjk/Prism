/**
 * @file lldxtcompressor.h
 * @brief CPU DXT1 (BC1) / DXT5 (BC3) texture mip-chain compressor.
 *
 * Used where GPU BC7 compute is unavailable (e.g. macOS, capped at OpenGL 4.1).
 * Has no OpenGL dependency so it can run on the image decode worker threads.
 * Encoding is done with rgbcx (see rgbcx_LICENSE.txt).
 */

#ifndef LL_LLDXTCOMPRESSOR_H
#define LL_LLDXTCOMPRESSOR_H

#include "stdtypes.h"
#include <memory>
#include <vector>

// OpenGL S3TC enums, defined here so llimage stays free of GL headers.
#define LL_GL_COMPRESSED_RGB_S3TC_DXT1_EXT  0x83F0
#define LL_GL_COMPRESSED_RGBA_S3TC_DXT5_EXT 0x83F3

struct LLCompressedMipLevel
{
    S32 width = 0;
    S32 height = 0;
    S32 offset = 0;     // byte offset into LLCompressedMipChain::data
    S32 byte_size = 0;
};

struct LLCompressedMipChain
{
    U32 gl_internal_format = 0; // LL_GL_COMPRESSED_RGB_S3TC_DXT1_EXT or ..._RGBA_S3TC_DXT5_EXT
    S32 base_width = 0;
    S32 base_height = 0;
    S8  src_components = 0;     // 3 or 4
    std::vector<LLCompressedMipLevel> levels;
    std::vector<U8> data;
};

class LLDXTCompressor
{
public:
    // Smallest edge (pixels) worth compressing.
    static constexpr S32 MIN_DIMENSION = 128;

    // Thread-safe one-time encoder initialisation.
    static void init();

    // Set once GL capabilities and settings are known: true only when S3TC is
    // available, the user setting is on and GPU BC7 is not in use.
    static void setDecodeCompressionEnabled(bool enabled);
    static bool isDecodeCompressionEnabled();

    // True if an image of this size/format can be compressed.
    static bool isEligible(S32 width, S32 height, S8 components);

    // Compress pixels (tightly packed RGB8 or RGBA8, top row first as stored in LLImageRaw)
    // into a block-compressed mip chain. Returns nullptr if ineligible or on failure.
    static std::shared_ptr<LLCompressedMipChain> compressMipChain(const U8* pixels, S32 width, S32 height,
                                                                  S8 components, bool generate_mips = true);

    // Number of mip levels for a full chain down to 1x1.
    static S32 getNumMips(S32 width, S32 height);

    // Diagnostics (lock free).
    static U32 getCompressCount();
    static U32 getCompressDXT1Count();
    static U32 getCompressDXT5Count();
    static U64 getTotalCompressedBytes();
    static U64 getTotalSourceBytes();
};

#endif // LL_LLDXTCOMPRESSOR_H
