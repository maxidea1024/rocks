#include "BakeTextureBatches.h"

#include <Core/Math/Color.h>

namespace rocks::bake_texture {

namespace {

namespace bake_texture_batches {

// 빌드 중에는 처리 Level, mip Level, 출력이 함께 산다.
constexpr uint64 BuildCopies = 3;

uint32 HalfSize(uint32 size) noexcept {
    return size > 1 ? size / 2 : 1;
}

} // namespace bake_texture_batches

} // namespace

BakeTextureCost BakeTextureCostOf(const BakeTextureSource& source) noexcept {
    BakeTextureCost cost;
    uint32 sizeX = source.sizeX;
    uint32 sizeY = source.sizeY;
    uint32 sizeZ = source.sizeZ;
    for (uint32 mip = 0;; ++mip) {
        cost.chainBytes +=
            static_cast<uint64>(sizeX) * sizeY * sizeZ * source.slices * sizeof(LinearColor);
        const bool smallest = sizeX <= 1 && sizeY <= 1 && sizeZ <= 1;
        if (smallest || (source.cooked && mip + 1 >= source.mips)) {
            break;
        }

        sizeX = bake_texture_batches::HalfSize(sizeX);
        sizeY = bake_texture_batches::HalfSize(sizeY);
        sizeZ = bake_texture_batches::HalfSize(sizeZ);
    }

    if (!source.cooked) {
        cost.inputBytes =
            source.sourceBulk.rawBytes + (source.composite ? source.compositeBulk.rawBytes : 0);
        return cost;
    }

    for (const TextureMipData& mip : source.platform.mips) {
        cost.inputBytes += mip.byteSize;
    }

    return cost;
}

BakeTextureBatchPlanner::BakeTextureBatchPlanner(Allocator& allocator, uint64 limitBytes) noexcept
    : lastUse_(allocator), limitBytes_(limitBytes) {
}

Result<void> BakeTextureBatchPlanner::Initialize(Span<const BakeTextureCost> costs) noexcept {
    costs_ = costs;
    usedBytes_ = 0;
    batch_ = 0;
    lastUse_.Clear();
    return lastUse_.TryResize(costs.Size());
}

uint64 BakeTextureBatchPlanner::AddedBytes(Span<const uint32> textures) const noexcept {
    uint64 bytes = 0;
    for (const uint32 texture : textures) {
        const BakeTextureCost& cost = costs_[texture];
        const uint32 last = lastUse_[texture];
        if (last == batch_ + 1) {
            continue;
        }

        const bool kept = batch_ > 0 && last == batch_;
        bytes += kept ? cost.chainBytes
                      : cost.chainBytes * bake_texture_batches::BuildCopies + cost.inputBytes;
    }

    return bytes;
}

uint32 BakeTextureBatchPlanner::Place(Span<const uint32> textures) noexcept {
    uint64 added = AddedBytes(textures);
    if (added > 0 && usedBytes_ > 0 && usedBytes_ + added > limitBytes_) {
        ++batch_;
        usedBytes_ = 0;
        added = AddedBytes(textures);
    }

    usedBytes_ += added;
    for (const uint32 texture : textures) {
        lastUse_[texture] = batch_ + 1;
    }

    return batch_;
}

} // namespace rocks::bake_texture
