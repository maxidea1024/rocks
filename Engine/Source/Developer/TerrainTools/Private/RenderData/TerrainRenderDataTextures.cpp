// 공유 heightmap 텍스처 조립(Docs/Design/Terrain 2.4절 렌더 데이터 규칙 4 — UE 병합 뒤 mip 복사,
// LandscapeEditLayers.cpp:4700–4728).
#include <Base/Checked.h>
#include <Core/Assert.h>
#include <Platform/Memory.h>
#include <TerrainTools/RenderData/TerrainRenderData.h>

namespace rocks {

namespace {

constexpr usize TextureBytesPerTexel = TerrainComponentTexels::BytesPerTexel;
// int32 크기를 오른쪽으로 미는 mip 수 상한이다(31을 넘으면 shift가 정의되지 않는다).
constexpr int32 TextureMaxMipCount = 31;

bool IsTexturePowerOfTwo(int32 value) noexcept {
    return value > 0 && IsPowerOfTwo(static_cast<usize>(value));
}

usize TextureMipBytes(IntVec2 textureSize, int32 mip) noexcept {
    return static_cast<usize>(textureSize.x >> mip) * static_cast<usize>(textureSize.y >> mip) *
           TextureBytesPerTexel;
}

} // namespace

usize TerrainRenderData::TextureMipChainByteSize(IntVec2 textureSize, int32 mipCount) noexcept {
    // 전제(헤더): 양의 2의 거듭제곱 크기, mip 수 0 이상, 마지막 mip도 1 texel 이상.
    ROCKS_ASSERT(IsTexturePowerOfTwo(textureSize.x) && IsTexturePowerOfTwo(textureSize.y));
    ROCKS_ASSERT(mipCount >= 0 && mipCount <= TextureMaxMipCount);
    usize size = 0;
    for (int32 mip = 0; mip < mipCount; ++mip) {
        ROCKS_ASSERT((textureSize.x >> mip) >= 1 && (textureSize.y >> mip) >= 1);
        size += TextureMipBytes(textureSize, mip);
    }

    return size;
}

usize TerrainRenderData::TextureMipByteOffset(IntVec2 textureSize, int32 mip) noexcept {
    return TextureMipChainByteSize(textureSize, mip);
}

Result<void> TerrainRenderData::CopyComponentMips(const TerrainComponentTexels& texels,
                                                  Span<const uint8> componentMipChain,
                                                  const TerrainHeightmapPlacement& placement,
                                                  IntVec2 textureSize,
                                                  Span<uint8> textureMipChain) noexcept {
    const int32 mipCount = texels.MipCount();
    if (mipCount < 1 || componentMipChain.Size() != texels.MipChainByteSize()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const int32 side = texels.ComponentTexels();
    const IntVec2 offset = placement.texelOffset;
    // 텍스처가 2의 거듭제곱이고 영역 한 변 T 이상이면 mip마다 textureSize >> mip이 정확하다.
    if (!IsTexturePowerOfTwo(textureSize.x) || !IsTexturePowerOfTwo(textureSize.y) ||
        offset.x < 0 || offset.y < 0 || offset.x % side != 0 || offset.y % side != 0 ||
        offset.x > textureSize.x - side || offset.y > textureSize.y - side) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (textureMipChain.Size() != TextureMipChainByteSize(textureSize, mipCount)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (int32 mip = 0; mip < mipCount; ++mip) {
        const int32 mipSide = texels.MipTexels(mip);
        const int32 textureWidth = textureSize.x >> mip;
        const usize rowBytes = static_cast<usize>(mipSide) * TextureBytesPerTexel;
        const uint8* source = componentMipChain.Data() + texels.MipByteOffset(mip);
        uint8* target = textureMipChain.Data() + TextureMipByteOffset(textureSize, mip);
        const int32 startX = offset.x >> mip;
        const int32 startY = offset.y >> mip;
        for (int32 row = 0; row < mipSide; ++row) {
            const usize targetTexel =
                static_cast<usize>(startY + row) * static_cast<usize>(textureWidth) +
                static_cast<usize>(startX);
            platform::MemoryCopy(target + targetTexel * TextureBytesPerTexel,
                                 source + static_cast<usize>(row) * rowBytes, rowBytes);
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
