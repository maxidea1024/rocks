// 붓 그림의 렌더 텍스처(Docs/Design/Terrain 8.9.4절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainDisplayBrushTexture.h"

#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Terrain/Render/TerrainRenderTexture.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Brush/TerrainBrushImage.h>

namespace rocks::terrain {

namespace {

constexpr uint8 BrushTextureOpaque = 255;

// 채널 하나짜리 그림의 mip 하나다.
struct BrushTextureLevel {
    IntVec2 size{};
    Array<uint8> values{TerrainAllocator()};
};

uint32 BrushTextureTexel(const BrushTextureLevel& level, int32 x, int32 y) noexcept {
    return level
        .values[static_cast<usize>(y) * static_cast<usize>(level.size.x) + static_cast<usize>(x)];
}

// 네 texel의 평균으로 절반 크기를 만든다. 홀수 변의 마지막 줄은 빠진다(변이 1이면 그대로다).
Result<void> BrushTextureHalve(BrushTextureLevel& level) noexcept {
    BrushTextureLevel half;
    half.size = IntVec2(math::Max(level.size.x / 2, 1), math::Max(level.size.y / 2, 1));
    if (auto resized = half.values.TryResize(static_cast<usize>(half.size.x) *
                                             static_cast<usize>(half.size.y));
        !resized) {
        return resized;
    }

    uint8* out = half.values.Data();
    for (int32 y = 0; y < half.size.y; ++y) {
        const int32 lowY = y * 2;
        const int32 highY = math::Min(lowY + 1, level.size.y - 1);
        for (int32 x = 0; x < half.size.x; ++x, ++out) {
            const int32 lowX = x * 2;
            const int32 highX = math::Min(lowX + 1, level.size.x - 1);
            const uint32 sum =
                BrushTextureTexel(level, lowX, lowY) + BrushTextureTexel(level, highX, lowY) +
                BrushTextureTexel(level, lowX, highY) + BrushTextureTexel(level, highX, highY);
            *out = static_cast<uint8>((sum + 2) / 4);
        }
    }

    level = Move(half);
    return Result<void>::Success();
}

} // namespace

Result<SharedPtr<TerrainRenderTexture>>
MakeTerrainBrushTexture(const TerrainBrushImage& image) noexcept {
    using MakeResult = Result<SharedPtr<TerrainRenderTexture>>;
    BrushTextureLevel level;
    level.size = image.Size();
    if (auto copied = level.values.TryAppend(image.Values()); !copied) {
        return MakeResult::Failure(copied.Error());
    }

    while (math::Max(level.size.x, level.size.y) > TerrainDisplayBrushTextureSide) {
        if (auto halved = BrushTextureHalve(level); !halved) {
            return MakeResult::Failure(halved.Error());
        }
    }

    const IntVec2 size = level.size;
    int32 mipCount = 1;
    while ((math::Min(size.x, size.y) >> mipCount) > 0) {
        ++mipCount;
    }

    Array<uint8> chain(TerrainAllocator());
    if (auto resized = chain.TryResize(TerrainRenderTexture::MipChainByteSize(size, mipCount));
        !resized) {
        return MakeResult::Failure(resized.Error());
    }

    uint8* texel = chain.Data();
    for (int32 mip = 0; mip < mipCount; ++mip) {
        if (mip > 0) {
            if (auto halved = BrushTextureHalve(level); !halved) {
                return MakeResult::Failure(halved.Error());
            }
        }

        for (const uint8 value : level.values) {
            texel[0] = value;
            texel[1] = value;
            texel[2] = value;
            texel[3] = BrushTextureOpaque;
            texel += TerrainRenderTexture::BytesPerTexel;
        }
    }

    return TerrainRenderTexture::Create(size, mipCount, Move(chain));
}

} // namespace rocks::terrain

#endif // ROCKS_WITH_EDITOR_DATA
