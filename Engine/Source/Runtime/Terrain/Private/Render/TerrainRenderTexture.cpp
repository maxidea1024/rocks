// 지형 heightmap 텍스처의 CPU 사슬과 렌더 텍스처 수명(Docs/Design/Terrain 3.10.2절).
#include <Terrain/Render/TerrainRenderTexture.h>
#include <Terrain/TerrainAllocator.h>

#include <Core/Error.h>
#include <Core/Move.h>
#include <Platform/Memory.h>
#include <RenderData/RenderTerrainDesc.h>
#include <World/Terrain/RenderTerrainScene.h>

namespace rocks {

TerrainRenderTexture::TerrainRenderTexture(IntVec2 size, int32 mipCount,
                                           Array<uint8>&& mipChain) noexcept
    : size_(size), mipCount_(mipCount), mipChain_(Move(mipChain)) {
}

usize TerrainRenderTexture::MipChainByteSize(IntVec2 size, int32 mipCount) noexcept {
    usize bytes = 0;
    for (int32 mip = 0; mip < mipCount; ++mip) {
        bytes +=
            static_cast<usize>(size.x >> mip) * static_cast<usize>(size.y >> mip) * BytesPerTexel;
    }

    return bytes;
}

Result<SharedPtr<TerrainRenderTexture>>
TerrainRenderTexture::Create(IntVec2 size, int32 mipCount, Array<uint8>&& mipChain) noexcept {
    using CreateResult = Result<SharedPtr<TerrainRenderTexture>>;
    // int32 양수의 최상위 bit 자리가 mip 수의 상한이다(아래 shift가 정의된 범위에 머문다).
    constexpr int32 maxMips = 31;
    if (size.x < 1 || size.y < 1 || mipCount < 1 || mipCount > maxMips ||
        (size.x >> (mipCount - 1)) < 1 || (size.y >> (mipCount - 1)) < 1 ||
        mipChain.Size() != MipChainByteSize(size, mipCount)) {
        return CreateResult::Failure(ErrorCode::InvalidArgument);
    }

    return SharedPtr<TerrainRenderTexture>::TryMake(TerrainAllocator(), size, mipCount,
                                                    Move(mipChain));
}

Result<void> TerrainRenderTexture::Acquire(RenderTerrainScene& scene) noexcept {
    const uint64 serial = scene.ConnectionSerial();
    if (serial == 0) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (!texture_.IsNull() && serial_ == serial) {
        ++users_;
        return Result<void>::Success();
    }

    render::TerrainTextureDesc desc;
    desc.width = static_cast<uint32>(size_.x);
    desc.height = static_cast<uint32>(size_.y);
    desc.mipCount = static_cast<uint32>(mipCount_);
    auto added = scene.AddTexture(desc, mipChain_.View());
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    if (added.Value().IsNull()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    texture_ = added.Value();
    serial_ = serial;
    users_ = 1;
    return Result<void>::Success();
}

void TerrainRenderTexture::Release(RenderTerrainScene* scene, uint64 serial) noexcept {
    if (texture_.IsNull() || serial_ != serial || users_ == 0) {
        return;
    }

    --users_;
    if (users_ != 0) {
        return;
    }

    if (scene != nullptr && scene->ConnectionSerial() == serial_) {
        scene->RemoveTexture(texture_);
    }

    texture_ = SlotHandle{};
    serial_ = 0;
}

Result<void> TerrainRenderTexture::UpdateRegion(RenderTerrainScene* scene, IntVec2 texelOffset,
                                                int32 texels, Span<const uint8> mips) noexcept {
    // 마지막 mip에서도 오프셋과 크기가 온전한 texel이어야 한다(component 영역은 늘 그렇다).
    const int32 lastMipMask = (1 << (mipCount_ - 1)) - 1;
    if (texels < 1 || (texels & lastMipMask) != 0 || texelOffset.x < 0 || texelOffset.y < 0 ||
        (texelOffset.x & lastMipMask) != 0 || (texelOffset.y & lastMipMask) != 0 ||
        texels > size_.x || texels > size_.y || texelOffset.x > size_.x - texels ||
        texelOffset.y > size_.y - texels ||
        mips.Size() != MipChainByteSize(IntVec2(texels, texels), mipCount_)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    usize regionStart = 0;
    usize textureStart = 0;
    for (int32 mip = 0; mip < mipCount_; ++mip) {
        const usize side = static_cast<usize>(texels >> mip);
        const usize rowBytes = side * BytesPerTexel;
        const usize textureRowBytes = static_cast<usize>(size_.x >> mip) * BytesPerTexel;
        const usize left = static_cast<usize>(texelOffset.x >> mip) * BytesPerTexel;
        const usize top = static_cast<usize>(texelOffset.y >> mip);
        for (usize row = 0; row < side; ++row) {
            platform::MemoryCopy(mipChain_.Data() + textureStart + (top + row) * textureRowBytes +
                                     left,
                                 mips.Data() + regionStart + row * rowBytes, rowBytes);
        }

        regionStart += side * rowBytes;
        textureStart += static_cast<usize>(size_.y >> mip) * textureRowBytes;
    }

    if (scene == nullptr || texture_.IsNull() || scene->ConnectionSerial() != serial_) {
        return Result<void>::Success();
    }

    regionStart = 0;
    for (int32 mip = 0; mip < mipCount_; ++mip) {
        const uint32 side = static_cast<uint32>(texels >> mip);
        const usize bytes = static_cast<usize>(side) * side * BytesPerTexel;
        if (auto updated = scene->UpdateTextureRegion(
                texture_, static_cast<uint32>(mip), static_cast<uint32>(texelOffset.x >> mip),
                static_cast<uint32>(texelOffset.y >> mip), side, side,
                Span<const uint8>(mips.Data() + regionStart, bytes));
            !updated) {
            return updated;
        }

        regionStart += bytes;
    }

    return Result<void>::Success();
}

} // namespace rocks
