#include <StaticLightingWorld/Preview/LightmapPreview.h>

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Algorithms.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Platform/Atomics.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>

namespace rocks {

namespace lightmap_preview_cpp {

// 계수 그림은 색과 방향의 두 절반이다.
inline constexpr usize Halves = LightmapPreviewDesc::CoefficientCount;
// 막대의 bit 하나가 texel 하나다.
static_assert(LightmapPreview::BlockSize == 64);

// 여러 World의 여러 스레드가 함께 센다.
platform::Atomic<uint64> nextSerial(1);

// (key, lod)의 차례다.
struct EntryKey {
    LightBakeKey key;
    uint32 lod = 0;
};

bool IsBefore(const LightmapPreviewEntry& left, const EntryKey& right) noexcept {
    return left.key == right.key ? left.lod < right.lod : LightBakeKeyLess(left.key, right.key);
}

uint32 BlocksAcross(uint32 texels) noexcept {
    return (texels - 1) / LightmapPreview::BlockSize + 1;
}

} // namespace lightmap_preview_cpp

LightmapPreview::LightmapPreview(LightmapPreviewDesc&& desc, Allocator& allocator,
                                 uint64 serial) noexcept
    : desc_(Move(desc)), levels_(allocator), changedMeshes_(allocator), images_(allocator),
      blocks_(allocator), bars_(allocator), serial_(serial) {
}

uint64 LightmapPreview::ImageBytes(const LightmapPreviewDesc& desc) noexcept {
    using namespace lightmap_preview_cpp;
    const uint64 texelBytes =
        CoefficientTexelBytes * Halves + (desc.hasSkyOcclusion ? sizeof(Color) : 0);
    uint64 bytes = 0;
    for (const LightmapPreviewDesc::AtlasSize& size : desc.atlases) {
        bytes += static_cast<uint64>(size.width) * size.height * texelBytes;
    }

    return bytes;
}

bool LightmapPreview::IsValid(const LightmapPreviewDesc& desc) noexcept {
    using namespace lightmap_preview_cpp;
    for (const LightmapPreviewDesc::AtlasSize& size : desc.atlases) {
        if (size.width == 0 || size.height == 0) {
            return false;
        }
    }

    for (usize index = 0; index < desc.entries.Size(); ++index) {
        const LightmapPreviewEntry& entry = desc.entries[index];
        if (entry.atlas >= desc.atlases.Size() ||
            (index != 0 && !IsBefore(desc.entries[index - 1], EntryKey{entry.key, entry.lod}))) {
            return false;
        }
    }

    for (usize index = 1; index < desc.staticLights.Size(); ++index) {
        if (!LightBakeKeyLess(desc.staticLights[index - 1], desc.staticLights[index])) {
            return false;
        }
    }

    return true;
}

Result<UniquePtr<LightmapPreview>> LightmapPreview::Create(Allocator& allocator,
                                                           LightmapPreviewDesc&& desc) noexcept {
    using Created = Result<UniquePtr<LightmapPreview>>;
    if (!IsValid(desc)) {
        return Created::Failure(ErrorCode::InvalidArgument);
    }

    if (desc.maximumBytes != 0 && ImageBytes(desc) > desc.maximumBytes) {
        return Created::Failure(ErrorCode::CapacityExceeded);
    }

    const uint64 serial =
        lightmap_preview_cpp::nextSerial.FetchAdd<platform::MemoryOrder::Relaxed>(1);
    auto preview = UniquePtr<LightmapPreview>::TryMake(allocator, Move(desc), allocator, serial);
    if (!preview) {
        return Created::Failure(preview.Error());
    }

    if (auto allocated = preview.Value()->AllocateImages(); !allocated) {
        return Created::Failure(allocated.Error());
    }

    return Created::Success(Move(preview.Value()));
}

Result<void> LightmapPreview::AllocateImages() noexcept {
    using namespace lightmap_preview_cpp;
    usize blockCount = 0;
    for (const LightmapPreviewDesc::AtlasSize& size : desc_.atlases) {
        auto added = images_.TryEmplaceBack(images_.GetAllocator());
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        Image& image = *added.Value();
        const usize texels = static_cast<usize>(size.width) * size.height;
        if (auto sized = image.coefficients.TryResize(texels * Halves * CoefficientChannels);
            !sized) {
            return sized;
        }

        if (desc_.hasSkyOcclusion) {
            if (auto sized = image.skyOcclusion.TryResize(texels); !sized) {
                return sized;
            }

            platform::MemoryZero(image.skyOcclusion.Data(), texels * sizeof(Color));
        }

        image.blockColumns = BlocksAcross(size.width);
        image.blockRows = BlocksAcross(size.height);
        image.firstBlock = blockCount;
        blockCount += static_cast<usize>(image.blockColumns) * image.blockRows;
    }

    if (auto sized = blocks_.TryResize(blockCount); !sized) {
        return sized;
    }

    return bars_.TryResize(blockCount * BlockSize);
}

bool LightmapPreview::IsInside(const LightmapPreviewRegion& region) const noexcept {
    if (region.atlas >= desc_.atlases.Size() || region.width == 0 || region.height == 0) {
        return false;
    }

    const LightmapPreviewDesc::AtlasSize& size = desc_.atlases[region.atlas];
    return region.x < size.width && region.y < size.height &&
           region.width <= size.width - region.x && region.height <= size.height - region.y;
}

Result<void> LightmapPreview::Write(const LightmapPreviewRegion& region, Span<const Float16> color,
                                    Span<const Float16> direction,
                                    Span<const Color> skyOcclusion) noexcept {
    const usize texels = region.TexelCount();
    if (!IsInside(region) || color.Size() != texels * CoefficientChannels ||
        direction.Size() != color.Size() ||
        skyOcclusion.Size() != (desc_.hasSkyOcclusion ? texels : 0)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const LightmapPreviewDesc::AtlasSize& size = desc_.atlases[region.atlas];
    Image& image = images_[region.atlas];
    for (uint32 row = 0; row < region.height; ++row) {
        const usize source = static_cast<usize>(row) * region.width;
        const usize target = static_cast<usize>(region.y + row) * size.width + region.x;
        const usize directionTarget = static_cast<usize>(size.height) * size.width + target;
        const usize rowBytes = region.width * CoefficientTexelBytes;
        platform::MemoryCopy(image.coefficients.Data() + target * CoefficientChannels,
                             color.Data() + source * CoefficientChannels, rowBytes);
        platform::MemoryCopy(image.coefficients.Data() + directionTarget * CoefficientChannels,
                             direction.Data() + source * CoefficientChannels, rowBytes);
        if (desc_.hasSkyOcclusion) {
            platform::MemoryCopy(image.skyOcclusion.Data() + target, skyOcclusion.Data() + source,
                                 region.width * sizeof(Color));
        }
    }

    MarkChanged(region);
    return Result<void>::Success();
}

Result<void> LightmapPreview::SetLevels(Span<const ObjectHandle> levels) noexcept {
    Array<ObjectHandle> copy(levels_.GetAllocator());
    if (auto copied = copy.TryAppend(levels); !copied) {
        return copied;
    }

    levels_ = Move(copy);
    return Result<void>::Success();
}

Result<void> LightmapPreview::SetChangedMeshes(Span<const AssetId> meshes) noexcept {
    bool isSame = meshes.Size() == changedMeshes_.Size();
    for (usize index = 0; index < meshes.Size(); ++index) {
        if (index != 0 && !GuidLess(meshes[index - 1].value, meshes[index].value)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        isSame = isSame && meshes[index] == changedMeshes_[index];
    }

    if (isSame) {
        return Result<void>::Success();
    }

    Array<AssetId> copy(changedMeshes_.GetAllocator());
    if (auto copied = copy.TryAppend(meshes); !copied) {
        return copied;
    }

    changedMeshes_ = Move(copy);
    ++changedMeshesRevision_;
    return Result<void>::Success();
}

bool LightmapPreview::IsChangedMesh(const AssetId& mesh) const noexcept {
    const Span<const AssetId> meshes = changedMeshes_.View();
    const auto isBefore = [](const AssetId& left, const AssetId& right) noexcept {
        return GuidLess(left.value, right.value);
    };
    const usize at = algo::LowerBound(meshes, mesh, isBefore);
    return at < meshes.Size() && meshes[at] == mesh;
}

void LightmapPreview::CompleteInitial(SharedPtr<const LightmapPreviewVolume> volume) noexcept {
    isInitialComplete_ = true;
    volume_ = Move(volume);
}

void LightmapPreview::SetVolume(SharedPtr<const LightmapPreviewVolume> volume) noexcept {
    volume_ = Move(volume);
}

usize LightmapPreview::FindEntry(const LightBakeKey& key, uint32 lod) const noexcept {
    using namespace lightmap_preview_cpp;
    const Span<const LightmapPreviewEntry> entries = desc_.entries.View();
    const usize at = algo::LowerBound(entries, EntryKey{key, lod}, &IsBefore);
    const bool isFound = at < entries.Size() && entries[at].key == key && entries[at].lod == lod;
    return isFound ? at : entries.Size();
}

bool LightmapPreview::HasStaticLight(const LightBakeKey& key) const noexcept {
    const Span<const LightBakeKey> lights = desc_.staticLights.View();
    const usize at = algo::LowerBound(lights, key, &LightBakeKeyLess);
    return at < lights.Size() && lights[at] == key;
}

void LightmapPreview::MarkChanged(const LightmapPreviewRegion& region) noexcept {
    const Image& image = images_[region.atlas];
    const uint32 right = region.x + region.width;
    const uint32 bottom = region.y + region.height;
    for (uint32 row = region.y / BlockSize; row * BlockSize < bottom; ++row) {
        for (uint32 column = region.x / BlockSize; column * BlockSize < right; ++column) {
            const uint32 originX = column * BlockSize;
            const uint32 originY = row * BlockSize;
            const auto left = static_cast<uint8>(math::Max(region.x, originX) - originX);
            const auto top = static_cast<uint8>(math::Max(region.y, originY) - originY);
            const auto blockRight = static_cast<uint8>(math::Min(right - originX, BlockSize));
            const auto blockBottom = static_cast<uint8>(math::Min(bottom - originY, BlockSize));
            MarkBlock(image.firstBlock + static_cast<usize>(row) * image.blockColumns + column,
                      Block{left, top, blockRight, blockBottom});
        }
    }
}

void LightmapPreview::MarkBlock(usize block, const Block& changed) noexcept {
    Block& marked = blocks_[block];
    if (marked.right == 0) {
        ++changedBlocks_;
        marked = changed;
        return;
    }

    marked.left = math::Min(marked.left, changed.left);
    marked.top = math::Min(marked.top, changed.top);
    marked.right = math::Max(marked.right, changed.right);
    marked.bottom = math::Max(marked.bottom, changed.bottom);
}

usize LightmapPreview::BlockAt(uint32 atlas, uint32 x, uint32 y) const noexcept {
    const Image& image = images_[atlas];
    return image.firstBlock + static_cast<usize>(y / BlockSize) * image.blockColumns +
           x / BlockSize;
}

Result<void> LightmapPreview::SetBar(const LightmapPreviewRegion& region, uint32 filled) noexcept {
    if (!IsInside(region) || filled > region.width) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    bool isChanged = false;
    for (uint32 y = region.y; y < region.y + region.height; ++y) {
        for (uint32 column = 0; column < region.width; ++column) {
            const uint32 x = region.x + column;
            uint64& row = bars_[BlockAt(region.atlas, x, y) * BlockSize + y % BlockSize];
            const uint64 bit = uint64{1} << (x % BlockSize);
            const uint64 next = column < filled ? row | bit : row & ~bit;
            isChanged = isChanged || next != row;
            row = next;
        }
    }

    if (isChanged && areBarsShown_) {
        MarkChanged(region);
    }

    return Result<void>::Success();
}

void LightmapPreview::ShowBars(bool isShown) noexcept {
    if (areBarsShown_ == isShown) {
        return;
    }

    areBarsShown_ = isShown;
    for (usize block = 0; block < blocks_.Size(); ++block) {
        for (uint32 row = 0; row < BlockSize; ++row) {
            const uint64 bits = bars_[block * BlockSize + row];
            if (bits != 0) {
                MarkBlock(
                    block,
                    Block{static_cast<uint8>(platform::PlatformMath::CountTrailingZeros64(bits)),
                          static_cast<uint8>(row),
                          static_cast<uint8>(BlockSize -
                                             platform::PlatformMath::CountLeadingZeros64(bits)),
                          static_cast<uint8>(row + 1)});
            }
        }
    }
}

void LightmapPreview::DrawBars(const LightmapPreviewRegion& region, uint32 half,
                               uint8* out) const noexcept {
    const uint64* rows = bars_.Data() + BlockAt(region.atlas, region.x, region.y) * BlockSize;
    const uint32 left = region.x % BlockSize;
    for (uint32 row = 0; row < region.height; ++row) {
        const uint64 bits = rows[region.y % BlockSize + row];
        for (uint32 column = 0; bits != 0 && column < region.width; ++column) {
            if ((bits >> (left + column) & 1) != 0) {
                const usize texel = static_cast<usize>(row) * region.width + column;
                platform::MemoryCopy(out + texel * CoefficientTexelBytes, desc_.barTexel[half],
                                     CoefficientTexelBytes);
            }
        }
    }
}

LightmapPreviewRegion LightmapPreview::RegionOf(usize block) const noexcept {
    uint32 atlas = 0;
    while (atlas + 1 < images_.Size() && images_[atlas + 1].firstBlock <= block) {
        ++atlas;
    }

    const Image& image = images_[atlas];
    const usize inside = block - image.firstBlock;
    const Block& changed = blocks_[block];
    LightmapPreviewRegion region;
    region.atlas = atlas;
    region.x = static_cast<uint32>(inside % image.blockColumns) * BlockSize + changed.left;
    region.y = static_cast<uint32>(inside / image.blockColumns) * BlockSize + changed.top;
    region.width = static_cast<uint32>(changed.right) - changed.left;
    region.height = static_cast<uint32>(changed.bottom) - changed.top;
    return region;
}

bool LightmapPreview::TakeChanged(LightmapPreviewRegion& out) noexcept {
    if (changedBlocks_ == 0) {
        return false;
    }

    // 바뀐 블록이 있으므로 한 바퀴 안에 끝난다.
    for (;;) {
        const usize block = cursor_;
        cursor_ = cursor_ + 1 < blocks_.Size() ? cursor_ + 1 : 0;
        ++passedBlocks_;
        if (blocks_[block].right != 0) {
            out = RegionOf(block);
            blocks_[block] = Block{};
            --changedBlocks_;
            return true;
        }
    }
}

void LightmapPreview::ReturnChanged(const LightmapPreviewRegion& region) noexcept {
    ROCKS_ASSERT(IsInside(region));
    MarkChanged(region);
}

void LightmapPreview::MarkAllChanged() noexcept {
    for (uint32 atlas = 0; atlas < desc_.atlases.Size(); ++atlas) {
        const LightmapPreviewDesc::AtlasSize& size = desc_.atlases[atlas];
        MarkChanged(LightmapPreviewRegion{atlas, 0, 0, size.width, size.height});
    }
}

void LightmapPreview::CopyCoefficients(const LightmapPreviewRegion& region, uint32 half,
                                       Span<uint8> out) const noexcept {
    using namespace lightmap_preview_cpp;
    const usize rowBytes = region.width * CoefficientTexelBytes;
    ROCKS_ASSERT(IsInside(region) && half < Halves && out.Size() == rowBytes * region.height);
    const LightmapPreviewDesc::AtlasSize& size = desc_.atlases[region.atlas];
    const Float16* image = images_[region.atlas].coefficients.Data();
    for (uint32 row = 0; row < region.height; ++row) {
        const usize line = static_cast<usize>(half) * size.height + region.y + row;
        const usize texel = line * size.width + region.x;
        platform::MemoryCopy(out.Data() + row * rowBytes, image + texel * CoefficientChannels,
                             rowBytes);
    }

    if (areBarsShown_) {
        DrawBars(region, half, out.Data());
    }
}

void LightmapPreview::CopySkyOcclusion(const LightmapPreviewRegion& region,
                                       Span<uint8> out) const noexcept {
    const usize rowBytes = region.width * sizeof(Color);
    ROCKS_ASSERT(IsInside(region) && desc_.hasSkyOcclusion &&
                 out.Size() == rowBytes * region.height);
    const LightmapPreviewDesc::AtlasSize& size = desc_.atlases[region.atlas];
    const Color* image = images_[region.atlas].skyOcclusion.Data();
    for (uint32 row = 0; row < region.height; ++row) {
        const usize texel = static_cast<usize>(region.y + row) * size.width + region.x;
        platform::MemoryCopy(out.Data() + row * rowBytes, image + texel, rowBytes);
    }
}

} // namespace rocks

#endif
