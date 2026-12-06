/**
 * @file lldxtcompressor.cpp
 * @brief CPU DXT1 (BC1) / DXT5 (BC3) texture mip-chain compressor.
 */

#include "linden_common.h"

#include "lldxtcompressor.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <mutex>

#define RGBCX_IMPLEMENTATION
#define RGBCX_USE_SMALLER_TABLES 1
#include "rgbcx.h"

namespace
{
    std::once_flag          sInitFlag;
    std::atomic<bool>       sDecodeEnabled{ false };
    std::atomic<U32>        sCompressCount{ 0 };
    std::atomic<U32>        sDXT1Count{ 0 };
    std::atomic<U32>        sDXT5Count{ 0 };
    std::atomic<U64>        sCompressedBytes{ 0 };
    std::atomic<U64>        sSourceBytes{ 0 };

    // rgbcx quality level: 1 = ~1 ms per 1024x1024 on Apple silicon.
    constexpr U32 DXT_QUALITY_LEVEL = 1;

    inline bool is_pow2(S32 v) { return v > 0 && (v & (v - 1)) == 0; }

    inline S32 block_bytes(S8 components) { return components == 4 ? 16 : 8; }

    inline S32 level_byte_size(S32 w, S32 h, S8 components)
    {
        return ((w + 3) / 4) * ((h + 3) / 4) * block_bytes(components);
    }
}

void LLDXTCompressor::init()
{
    std::call_once(sInitFlag, []() { rgbcx::init(); });
}

void LLDXTCompressor::setDecodeCompressionEnabled(bool enabled)
{
    if (enabled)
    {
        init();
    }
    sDecodeEnabled.store(enabled, std::memory_order_relaxed);
}

bool LLDXTCompressor::isDecodeCompressionEnabled()
{
    return sDecodeEnabled.load(std::memory_order_relaxed);
}

bool LLDXTCompressor::isEligible(S32 width, S32 height, S8 components)
{
    return (components == 3 || components == 4)
        && width >= MIN_DIMENSION && height >= MIN_DIMENSION
        && is_pow2(width) && is_pow2(height);
}

S32 LLDXTCompressor::getNumMips(S32 width, S32 height)
{
    S32 n = 1;
    S32 m = std::max(width, height);
    while (m > 1)
    {
        m >>= 1;
        ++n;
    }
    return n;
}

std::shared_ptr<LLCompressedMipChain> LLDXTCompressor::compressMipChain(const U8* pixels, S32 width, S32 height,
                                                                        S8 components, bool generate_mips)
{
    if (!pixels || !isEligible(width, height, components))
    {
        return nullptr;
    }
    init();

    const S32 num_mips = generate_mips ? getNumMips(width, height) : 1;

    auto chain = std::make_shared<LLCompressedMipChain>();
    chain->gl_internal_format = (components == 4) ? LL_GL_COMPRESSED_RGBA_S3TC_DXT5_EXT
                                                  : LL_GL_COMPRESSED_RGB_S3TC_DXT1_EXT;
    chain->base_width = width;
    chain->base_height = height;
    chain->src_components = components;

    // Lay out all levels first so the data buffer is allocated once.
    S32 total = 0;
    {
        S32 w = width, h = height;
        for (S32 i = 0; i < num_mips; ++i)
        {
            LLCompressedMipLevel lvl;
            lvl.width = w;
            lvl.height = h;
            lvl.offset = total;
            lvl.byte_size = level_byte_size(w, h, components);
            total += lvl.byte_size;
            chain->levels.push_back(lvl);
            w = std::max(1, w >> 1);
            h = std::max(1, h >> 1);
        }
    }
    chain->data.resize(static_cast<size_t>(total));

    // Scratch for the current source level; the base level is read in place.
    std::vector<U8> cur_buf, next_buf;
    const U8* cur = pixels;
    const S32 comps = components;

    for (S32 i = 0; i < num_mips; ++i)
    {
        const LLCompressedMipLevel& lvl = chain->levels[i];
        U8* dst = chain->data.data() + lvl.offset;
        const S32 bw = (lvl.width + 3) / 4;
        const S32 bh = (lvl.height + 3) / 4;
        const S32 bbytes = block_bytes(components);

        for (S32 by = 0; by < bh; ++by)
        {
            for (S32 bx = 0; bx < bw; ++bx)
            {
                U8 block[64]; // 4x4 RGBA
                for (S32 y = 0; y < 4; ++y)
                {
                    const S32 sy = std::min(by * 4 + y, lvl.height - 1);
                    for (S32 x = 0; x < 4; ++x)
                    {
                        const S32 sx = std::min(bx * 4 + x, lvl.width - 1);
                        const U8* src = cur + (static_cast<size_t>(sy) * lvl.width + sx) * comps;
                        U8* d = block + (y * 4 + x) * 4;
                        d[0] = src[0];
                        d[1] = src[1];
                        d[2] = src[2];
                        d[3] = (comps == 4) ? src[3] : 255;
                    }
                }
                U8* out = dst + (static_cast<size_t>(by) * bw + bx) * bbytes;
                if (components == 4)
                {
                    rgbcx::encode_bc3(DXT_QUALITY_LEVEL, out, block);
                }
                else
                {
                    rgbcx::encode_bc1(DXT_QUALITY_LEVEL, out, block, /*allow_3color=*/false,
                                      /*use_transparent_texels_for_black=*/false);
                }
            }
        }

        // 2x2 box filter to produce the next level.
        if (i + 1 < num_mips)
        {
            const S32 nw = chain->levels[i + 1].width;
            const S32 nh = chain->levels[i + 1].height;
            next_buf.resize(static_cast<size_t>(nw) * nh * comps);
            for (S32 y = 0; y < nh; ++y)
            {
                const S32 y0 = std::min(y * 2, lvl.height - 1);
                const S32 y1 = std::min(y * 2 + 1, lvl.height - 1);
                for (S32 x = 0; x < nw; ++x)
                {
                    const S32 x0 = std::min(x * 2, lvl.width - 1);
                    const S32 x1 = std::min(x * 2 + 1, lvl.width - 1);
                    const U8* p00 = cur + (static_cast<size_t>(y0) * lvl.width + x0) * comps;
                    const U8* p01 = cur + (static_cast<size_t>(y0) * lvl.width + x1) * comps;
                    const U8* p10 = cur + (static_cast<size_t>(y1) * lvl.width + x0) * comps;
                    const U8* p11 = cur + (static_cast<size_t>(y1) * lvl.width + x1) * comps;
                    U8* o = next_buf.data() + (static_cast<size_t>(y) * nw + x) * comps;
                    for (S32 c = 0; c < comps; ++c)
                    {
                        o[c] = static_cast<U8>((p00[c] + p01[c] + p10[c] + p11[c] + 2) >> 2);
                    }
                }
            }
            cur_buf.swap(next_buf);
            cur = cur_buf.data();
        }
    }

    sCompressCount.fetch_add(1, std::memory_order_relaxed);
    (components == 4 ? sDXT5Count : sDXT1Count).fetch_add(1, std::memory_order_relaxed);
    sCompressedBytes.fetch_add(static_cast<U64>(total), std::memory_order_relaxed);
    sSourceBytes.fetch_add(static_cast<U64>(width) * height * components, std::memory_order_relaxed);
    return chain;
}

U32 LLDXTCompressor::getCompressCount()       { return sCompressCount.load(std::memory_order_relaxed); }
U32 LLDXTCompressor::getCompressDXT1Count()   { return sDXT1Count.load(std::memory_order_relaxed); }
U32 LLDXTCompressor::getCompressDXT5Count()   { return sDXT5Count.load(std::memory_order_relaxed); }
U64 LLDXTCompressor::getTotalCompressedBytes(){ return sCompressedBytes.load(std::memory_order_relaxed); }
U64 LLDXTCompressor::getTotalSourceBytes()    { return sSourceBytes.load(std::memory_order_relaxed); }
