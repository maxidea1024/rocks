// 지형 텍스처의 CPU 사슬(또는 압축한 사슬), 렌더 텍스처 수명(Docs/Design/Terrain 3.10.2절)과 바뀐
// 사각형 올리기(14.7.3절).
#include <Terrain/Render/TerrainRenderTexture.h>
#include <Terrain/Render/TerrainTextureCodec.h>
#include <Terrain/TerrainAllocator.h>

#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Platform/Memory.h>
#include <RenderData/RenderTerrainDesc.h>
#include <World/Terrain/RenderTerrainScene.h>

namespace rocks {

namespace {

// 두 줄에서 다른 texel의 첫 번호와 마지막 번호다. 모두 같으면 false다.
bool RenderTextureRowDifference(const uint8* left, const uint8* right, int32 texels, int32& first,
                                int32& last) noexcept {
    constexpr usize texelBytes = TerrainRenderTexture::BytesPerTexel;
    if (platform::MemoryEquals(left, right, static_cast<usize>(texels) * texelBytes)) {
        return false;
    }

    const auto differs = [&](int32 texel) noexcept {
        const usize offset = static_cast<usize>(texel) * texelBytes;
        return !platform::MemoryEquals(left + offset, right + offset, texelBytes);
    };
    first = 0;
    while (!differs(first)) {
        ++first;
    }

    last = texels - 1;
    while (!differs(last)) {
        --last;
    }

    return true;
}

} // namespace

TerrainRenderTexture::TerrainRenderTexture(IntVec2 size, int32 mipCount, Array<uint8>&& bytes,
                                           bool isPacked) noexcept
    : size_(size), mipCount_(mipCount), bytes_(Move(bytes)), isPacked_(isPacked) {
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
    if (size.x < 1 || size.y < 1 || mipCount < 1 || mipCount > MaxMips ||
        (size.x >> (mipCount - 1)) < 1 || (size.y >> (mipCount - 1)) < 1 ||
        mipChain.Size() != MipChainByteSize(size, mipCount)) {
        return CreateResult::Failure(ErrorCode::InvalidArgument);
    }

    return SharedPtr<TerrainRenderTexture>::TryMake(TerrainAllocator(), size, mipCount,
                                                    Move(mipChain), false);
}

Result<SharedPtr<TerrainRenderTexture>>
TerrainRenderTexture::CreatePacked(Array<uint8>&& packed) noexcept {
    auto info = TerrainTextureCodec::ReadInfo(packed.View());
    if (!info) {
        return Result<SharedPtr<TerrainRenderTexture>>::Failure(info.Error());
    }

    return SharedPtr<TerrainRenderTexture>::TryMake(TerrainAllocator(), info.Value().size,
                                                    info.Value().mipCount, Move(packed), true);
}

Result<void> TerrainRenderTexture::CopyMipChain(Array<uint8>& out) const noexcept {
    if (isPacked_) {
        return TerrainTextureCodec::TryUnpack(bytes_.View(), out);
    }

    out.Clear();
    return out.TryAppend(bytes_.View());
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
    // 압축한 사슬은 올리는 동안만 푼다(AddTexture가 복사한다).
    Array<uint8> unpacked(TerrainAllocator());
    if (isPacked_) {
        if (auto copied = CopyMipChain(unpacked); !copied) {
            return copied;
        }
    }

    auto added = scene.AddTexture(desc, isPacked_ ? unpacked.View() : bytes_.View());
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    if (added.Value().IsNull()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    texture_ = added.Value();
    serial_ = serial;
    users_ = 1;
    // 새 렌더 텍스처는 지금 사슬 전체로 만들었다.
    for (PendingRegion& region : pending_) {
        region = PendingRegion{};
    }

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
    if (isPacked_) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    // 마지막 mip에서도 오프셋과 크기가 온전한 texel이어야 한다(component 영역은 늘 그렇다).
    const int32 lastMipMask = (1 << (mipCount_ - 1)) - 1;
    if (texels < 1 || (texels & lastMipMask) != 0 || texelOffset.x < 0 || texelOffset.y < 0 ||
        (texelOffset.x & lastMipMask) != 0 || (texelOffset.y & lastMipMask) != 0 ||
        texels > size_.x || texels > size_.y || texelOffset.x > size_.x - texels ||
        texelOffset.y > size_.y - texels ||
        mips.Size() != MipChainByteSize(IntVec2(texels, texels), mipCount_)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const bool live =
        scene != nullptr && !texture_.IsNull() && scene->ConnectionSerial() == serial_;
    usize regionStart = 0;
    usize mipStart = 0;
    for (int32 mip = 0; mip < mipCount_; ++mip) {
        const int32 side = texels >> mip;
        ReplaceMip(mip, IntVec2(texelOffset.x >> mip, texelOffset.y >> mip), side,
                   mips.Data() + regionStart, mipStart, live);
        regionStart += static_cast<usize>(side) * static_cast<usize>(side) * BytesPerTexel;
        mipStart +=
            static_cast<usize>(size_.x >> mip) * static_cast<usize>(size_.y >> mip) * BytesPerTexel;
    }

    return live ? UploadPending(*scene) : Result<void>::Success();
}

void TerrainRenderTexture::ReplaceMip(int32 mip, IntVec2 offset, int32 side, const uint8* pixels,
                                      usize mipStart, bool track) noexcept {
    PendingRegion& pending = pending_[mip];
    const usize rowBytes = static_cast<usize>(side) * BytesPerTexel;
    const usize textureRowBytes = static_cast<usize>(size_.x >> mip) * BytesPerTexel;
    for (int32 row = 0; row < side; ++row) {
        const uint8* source = pixels + static_cast<usize>(row) * rowBytes;
        uint8* target = bytes_.Data() + mipStart +
                        static_cast<usize>(offset.y + row) * textureRowBytes +
                        static_cast<usize>(offset.x) * BytesPerTexel;
        int32 first = 0;
        int32 last = 0;
        if (!RenderTextureRowDifference(source, target, side, first, last)) {
            continue;
        }

        platform::MemoryCopy(target, source, rowBytes);
        if (!track) {
            continue;
        }

        const IntVec2 changedMin(offset.x + first, offset.y + row);
        const IntVec2 changedMax(offset.x + last + 1, offset.y + row + 1);
        if (pending.min.x == pending.max.x) {
            pending.min = changedMin;
            pending.max = changedMax;
            continue;
        }

        pending.min.x = math::Min(pending.min.x, changedMin.x);
        pending.min.y = math::Min(pending.min.y, changedMin.y);
        pending.max.x = math::Max(pending.max.x, changedMax.x);
        pending.max.y = math::Max(pending.max.y, changedMax.y);
    }
}

Result<void> TerrainRenderTexture::UploadPending(RenderTerrainScene& scene) noexcept {
    Array<uint8> packed(TerrainAllocator());
    usize mipStart = 0;
    for (int32 mip = 0; mip < mipCount_; ++mip) {
        PendingRegion& pending = pending_[mip];
        const int32 width = pending.max.x - pending.min.x;
        const int32 height = pending.max.y - pending.min.y;
        const usize textureRowBytes = static_cast<usize>(size_.x >> mip) * BytesPerTexel;
        const usize start = mipStart + static_cast<usize>(pending.min.y) * textureRowBytes +
                            static_cast<usize>(pending.min.x) * BytesPerTexel;
        mipStart += static_cast<usize>(size_.y >> mip) * textureRowBytes;
        if (width == 0) {
            continue;
        }

        // 텍스처 폭 전체면 사슬의 행이 이미 이어져 있다.
        const usize rowBytes = static_cast<usize>(width) * BytesPerTexel;
        const usize bytes = rowBytes * static_cast<usize>(height);
        Span<const uint8> pixels(bytes_.Data() + start, bytes);
        if (rowBytes != textureRowBytes) {
            if (auto resized = packed.TryResize(bytes); !resized) {
                return resized;
            }

            for (usize row = 0; row < static_cast<usize>(height); ++row) {
                platform::MemoryCopy(packed.Data() + row * rowBytes,
                                     bytes_.Data() + start + row * textureRowBytes, rowBytes);
            }

            pixels = packed.View();
        }

        if (auto updated = scene.UpdateTextureRegion(
                texture_, static_cast<uint32>(mip), static_cast<uint32>(pending.min.x),
                static_cast<uint32>(pending.min.y), static_cast<uint32>(width),
                static_cast<uint32>(height), pixels);
            !updated) {
            return updated;
        }

        pending = PendingRegion{};
    }

    return Result<void>::Success();
}

} // namespace rocks
