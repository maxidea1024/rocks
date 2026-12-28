#include "LevelVolumeCook.h"

#include <Core/Algorithms.h>
#include <Core/Math/Color.h>
#include <Core/Move.h>
#include <GraphicsTypes/PixelFormat.h>
#include <StaticLighting/Volume/VolumeBrickAtlas.h>
#include <string.h>

namespace rocks::level_detail {

namespace level_volume_cook {

// 이은 차례에서 하늘과 directional 가림의 자리다. 그 앞은 ambient와 SH다.
constexpr usize AmbientLayer = 0;
constexpr usize FirstShLayer = 1;
constexpr usize SkyLayer = FirstShLayer + VolumeLightmapShLayerCount;
constexpr usize ShadowingLayer = SkyLayer + 1;
constexpr usize ColorBytes = 4;
// 하늘 층이 없는 항목의 값이다(가림 없는 위쪽 — 렌더러와 같다).
constexpr Color OpenSky(128, 128, 255, 255);

usize CountOf(const IntVec3& size) noexcept {
    return static_cast<usize>(size.x) * static_cast<usize>(size.y) * static_cast<usize>(size.z);
}

usize IndexOf(const IntVec3& position, const IntVec3& size) noexcept {
    return (static_cast<usize>(position.z) * static_cast<usize>(size.y) +
            static_cast<usize>(position.y)) *
               static_cast<usize>(size.x) +
           static_cast<usize>(position.x);
}

void SwapRedBlue(uint8* texels, usize count) noexcept {
    for (usize index = 0; index < count; ++index, texels += ColorBytes) {
        const uint8 first = texels[0];
        texels[0] = texels[2];
        texels[2] = first;
    }
}

Span<const uint8> LayerBytes(const Array<uint8>& bytes, const usize* offsets,
                             usize layer) noexcept {
    const usize end = layer + 1 < PackedVolumeLayerCount ? offsets[layer + 1] : bytes.Size();
    return bytes.View().Slice(offsets[layer], end - offsets[layer]);
}

} // namespace level_volume_cook

LevelVolumeCook::LevelVolumeCook(Allocator& allocator, const LevelStreamingSplitState& state,
                                 PackageBulkSource& source, Array<Array<uint8>>& kept) noexcept
    : allocator_(allocator), state_(state),
      base_(state.volumes.Entries()[LevelVolumeSplit::BaseEntry].data), source_(source),
      kept_(kept), main_(allocator), targets_(allocator), moves_(allocator) {
    using namespace level_volume_cook;
    for (usize layer = 0; layer < PackedVolumeLayerCount; ++layer) {
        const VolumeLightmapLayer& own = PackedVolumeLayer(base_, layer);
        formats_[layer] =
            own.IsEmpty() ? PackedVolumeLayer(base_, FirstShLayer).Format() : own.Format();
    }
}

Result<void> LevelVolumeCook::Read() noexcept {
    if (auto planned = PlanTargets(); !planned) {
        return planned;
    }

    usize first = 0;
    const usize entries = state_.volumes.Entries().Size();
    for (uint32 entry = LevelVolumeSplit::BaseEntry; entry < entries; ++entry) {
        usize end = first;
        while (end < moves_.Size() && moves_[end].entry == entry) {
            ++end;
        }

        const Span<const BrickMove> moves = moves_.View().Slice(first, end - first);
        first = end;
        if (moves.IsEmpty() && entry != LevelVolumeSplit::BaseEntry) {
            continue;
        }

        for (usize layer = 0; layer < PackedVolumeLayerCount; ++layer) {
            if (auto read = ReadLayer(layer, entry, moves); !read) {
                return read;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> LevelVolumeCook::PlanTargets() noexcept {
    using namespace level_volume_cook;
    const LevelVolumeSplit& volumes = state_.volumes;
    for (usize layer = 0; layer < PackedVolumeLayerCount; ++layer) {
        main_.hasLayer[layer] = !PackedVolumeLayer(base_, layer).IsEmpty();
    }

    if (auto sized = SizeTarget(main_, volumes.Coarse().coarseCount); !sized) {
        return sized;
    }

    const usize cells = state_.partition.cells.Size();
    if (!targets_.TryReserve(cells) || !moves_.TryReserve(volumes.Bricks().Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize cell = 0; cell < cells; ++cell) {
        Target target(allocator_);
        const Span<const uint32> regions = state_.VolumeRegions(cell);
        for (usize layer = 0; layer < PackedVolumeLayerCount; ++layer) {
            target.hasLayer[layer] = layer != SkyLayer;
        }

        for (uint32 number = 0; number < regions.Size(); ++number) {
            const LevelVolumeBrick& brick =
                volumes.Bricks()[regions[number] - state_.FirstVolumeRegion()];
            target.hasLayer[SkyLayer] =
                target.hasLayer[SkyLayer] ||
                !volumes.Entries()[brick.entry].data.skyBentNormal.IsEmpty();
            (void)moves_.TryPushBack(
                BrickMove{brick.entry, brick.number, static_cast<uint32>(cell), number});
        }

        if (auto sized = SizeTarget(target, static_cast<uint32>(regions.Size())); !sized) {
            return sized;
        }

        (void)targets_.TryPushBack(Move(target));
    }

    algo::Sort(moves_.View(), [](const BrickMove& left, const BrickMove& right) noexcept {
        if (left.entry != right.entry) {
            return left.entry < right.entry;
        }

        return left.cell != right.cell ? left.cell < right.cell : left.to < right.to;
    });
    return Result<void>::Success();
}

Result<void> LevelVolumeCook::SizeTarget(Target& target, uint32 bricks) const noexcept {
    if (bricks == 0) {
        return Result<void>::Success();
    }

    target.atlas = VolumeBrickAtlasSize(bricks);
    const usize texels = level_volume_cook::CountOf(target.atlas * (base_.brickSize + 1));
    usize bytes = 0;
    for (usize layer = 0; layer < PackedVolumeLayerCount; ++layer) {
        target.offsets[layer] = bytes;
        bytes += target.hasLayer[layer]
                     ? texels * graphics::GetPixelFormatInfo(formats_[layer]).blockBytes
                     : 0;
    }

    return target.bytes.TryResize(bytes);
}

Result<void> LevelVolumeCook::ReadLayer(usize layer, uint32 entry,
                                        Span<const BrickMove> moves) noexcept {
    const VolumeLightmapLayer& from =
        PackedVolumeLayer(state_.volumes.Entries()[entry].data, layer);
    Array<uint8> scratch(allocator_);
    Span<const uint8> texels;
    if (!from.IsEmpty()) {
        auto read = source_.ReadTransientBulk(from.data, scratch);
        if (!read) {
            return Result<void>::Failure(read.Error());
        }

        texels = read.Value();
        if (texels.Size() != from.data.rawBytes) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }
    }

    if (entry == LevelVolumeSplit::BaseEntry && main_.hasLayer[layer]) {
        for (uint32 brick = 0; brick < state_.volumes.Coarse().coarseCount; ++brick) {
            CopyBrick(layer, entry, texels, brick, main_, brick);
        }
    }

    for (const BrickMove& move : moves) {
        if (targets_[move.cell].hasLayer[layer]) {
            CopyBrick(layer, entry, texels, move.from, targets_[move.cell], move.to);
        }
    }

    return Result<void>::Success();
}

// texels가 비면 없는 하늘 층이다.
void LevelVolumeCook::CopyBrick(usize layer, uint32 entry, Span<const uint8> texels, uint32 from,
                                Target& target, uint32 to) const noexcept {
    using namespace level_volume_cook;
    const VolumeLightmapData& data = state_.volumes.Entries()[entry].data;
    const int32 size = base_.brickSize + 1;
    const usize texelBytes = graphics::GetPixelFormatInfo(formats_[layer]).blockBytes;
    const usize rowTexels = static_cast<usize>(size);
    const IntVec3 fromAtlas = data.brickDataDimensions;
    const IntVec3 toAtlas = target.atlas * size;
    const IntVec3 fromLow = VolumeBrickAtlasSlot(fromAtlas / size, from) * size;
    const IntVec3 toLow = VolumeBrickAtlasSlot(target.atlas, to) * size;
    const bool isColor = layer != AmbientLayer && layer != ShadowingLayer;
    const graphics::PixelFormat format = texels.IsEmpty() ? graphics::PixelFormat::RGBA8Unorm
                                                          : PackedVolumeLayer(data, layer).Format();
    for (int32 z = 0; z < size; ++z) {
        for (int32 y = 0; y < size; ++y) {
            uint8* row = target.bytes.Data() + target.offsets[layer] +
                         IndexOf(toLow + IntVec3(0, y, z), toAtlas) * texelBytes;
            if (texels.IsEmpty()) {
                const uint8 sky[ColorBytes] = {OpenSky.r, OpenSky.g, OpenSky.b, OpenSky.a};
                for (usize x = 0; x < rowTexels; ++x) {
                    memcpy(row + x * ColorBytes, sky, ColorBytes);
                }
            } else {
                memcpy(row,
                       texels.Data() + IndexOf(fromLow + IntVec3(0, y, z), fromAtlas) * texelBytes,
                       rowTexels * texelBytes);
            }

            if (isColor && format != formats_[layer]) {
                SwapRedBlue(row, rowTexels);
            }
        }
    }
}

Result<void> LevelVolumeCook::PlaceMain(CookChainedBulkSource& bulk, Array<BulkDataRef>& refs,
                                        VolumeLightmapEntry& entry) noexcept {
    using namespace level_volume_cook;
    const Array<uint32>& coarse = state_.volumes.Coarse().coarseIndirection;
    Array<uint8> indirection(allocator_);
    if (auto sized = indirection.TryResize(coarse.Size() * ColorBytes); !sized) {
        return sized;
    }

    uint8* texel = indirection.Data();
    for (const uint32 value : coarse) {
        const IntVec3 slot =
            VolumeBrickAtlasSlot(main_.atlas, value & VolumeLightmapBricks::NumberMask);
        texel[0] = static_cast<uint8>(slot.x);
        texel[1] = static_cast<uint8>(slot.y);
        texel[2] = static_cast<uint8>(slot.z);
        texel[3] = static_cast<uint8>(value >> VolumeLightmapBricks::CellsShift);
        texel += ColorBytes;
    }

    if (!kept_.TryPushBack(Move(indirection)) || !kept_.TryPushBack(Move(main_.bytes))) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    const auto place = [&](Span<const uint8> bytes, VolumeLightmapLayer& layer) noexcept {
        auto added = bulk.Add(bytes, PackageBulkPlacement::Sidecar);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        layer.data = added.Value();
        return refs.TryPushBack(layer.data);
    };
    VolumeLightmapData& data = entry.data;
    data.bounds = base_.bounds;
    data.indirectionDimensions = base_.indirectionDimensions;
    data.brickSize = base_.brickSize;
    data.brickDataDimensions = main_.atlas * (base_.brickSize + 1);
    data.indirection.pixelFormat = base_.indirection.pixelFormat;
    if (auto placed = place(kept_[kept_.Size() - 2].View(), data.indirection); !placed) {
        return placed;
    }

    const Array<uint8>& bytes = kept_[kept_.Size() - 1];
    for (usize layer = 0; layer < PackedVolumeLayerCount; ++layer) {
        VolumeLightmapLayer& target = PackedVolumeLayer(data, layer);
        target.pixelFormat = PackedVolumeLayer(base_, layer).pixelFormat;
        if (!main_.hasLayer[layer]) {
            continue;
        }

        if (auto placed = place(LayerBytes(bytes, main_.offsets, layer), target); !placed) {
            return placed;
        }
    }

    return data.indirectionOriginalValues.TryAppend(base_.indirectionOriginalValues.View());
}

Result<void> LevelVolumeCook::PlaceCells(CookChainedBulkSource& bulk, Array<LightingPart>& parts,
                                         Array<StreamingCellRecord>& cells) noexcept {
    using namespace level_volume_cook;
    for (usize cell = 0; cell < targets_.Size(); ++cell) {
        Target& target = targets_[cell];
        if (target.bytes.IsEmpty()) {
            continue;
        }

        if (auto pushed = kept_.TryPushBack(Move(target.bytes)); !pushed) {
            return pushed;
        }

        const Array<uint8>& bytes = kept_[kept_.Size() - 1];
        auto added = bulk.Add(bytes.View(), PackageBulkPlacement::Sidecar);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        VolumeLightmapEntry entry(allocator_);
        VolumeLightmapData& data = entry.data;
        data.bounds = base_.bounds;
        data.indirectionDimensions = base_.indirectionDimensions;
        data.brickSize = base_.brickSize;
        data.brickDataDimensions = target.atlas * (base_.brickSize + 1);
        for (usize layer = 0; layer < PackedVolumeLayerCount; ++layer) {
            if (!target.hasLayer[layer]) {
                continue;
            }

            VolumeLightmapLayer& own = PackedVolumeLayer(data, layer);
            own.pixelFormat = static_cast<uint8>(formats_[layer]);
            own.data.bulkId = added.Value().bulkId;
            own.data.rawBytes = LayerBytes(bytes, target.offsets, layer).Size();
        }

        const Span<const uint32> regions = state_.VolumeRegions(cell);
        if (auto reserved = data.subLevelBrickPositions.TryReserve(regions.Size()); !reserved) {
            return reserved;
        }

        for (const uint32 region : regions) {
            (void)data.subLevelBrickPositions.TryPushBack(
                state_.volumes.Bricks()[region - state_.FirstVolumeRegion()].cell);
        }

        LightingPart& part = parts[cell];
        part.packedVolume = added.Value();
        if (auto pushed = part.volumes.TryPushBack(Move(entry)); !pushed) {
            return pushed;
        }

        cells[cell].lightingVolume = added.Value();
    }

    return Result<void>::Success();
}

} // namespace rocks::level_detail
