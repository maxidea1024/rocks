#include "CheckVolumeParts.h"

#include "../Lightmap/FindPublishLevel.h"
#include "PublishTarget.h"
#include "VisitLightingData.h"

#include <AssetRuntime/FilePackageBulkStore.h>
#include <Core/Math/MathUtility.h>
#include <Ignis/BakeExtractResult.h>
#include <Ignis/BakedVolumeParts.h>
#include <IgnisCore/Backend/BakeWorkUnit.h>
#include <IgnisCore/Volume/BakeVolumeGrid.h>

namespace rocks::bake_publish {

namespace CheckVolumeParts_cpp {

namespace {

constexpr usize ColorBytes = 4;
// 색인 칸에서 벽돌이 덮는 칸 수의 자리다.
constexpr usize BrickCellsByte = 3;

// 런타임이 몫을 합치는 조건이다(Docs/Design/Renderer 30.6.10절). 범위는 bit까지 같아야 한다.
bool HasSameGrid(const VolumeLightmapData& data, const BakedVolumeParts& volume) noexcept {
    return data.brickSize == ignis::BakeVolumeBrickSize && data.bounds.min == volume.bounds.min &&
           data.bounds.max == volume.bounds.max && data.indirectionDimensions == volume.indexCells;
}

// 몫의 벽돌마다 그 칸과 둘레 26칸에서 주 Level의 벽돌 크기가 저장된 색인과 같은지다.
bool HasSameNeighbors(Span<const uint8> stored, const BakedVolumeParts& volume,
                      const BakedVolumePart& part) noexcept {
    const IntVec3 cells = volume.indexCells;
    for (const IntVec3& cell : part.brickCells) {
        for (int32 z = math::Max(cell.z - 1, 0); z <= math::Min(cell.z + 1, cells.z - 1); ++z) {
            for (int32 y = math::Max(cell.y - 1, 0); y <= math::Min(cell.y + 1, cells.y - 1); ++y) {
                for (int32 x = math::Max(cell.x - 1, 0); x <= math::Min(cell.x + 1, cells.x - 1);
                     ++x) {
                    const usize row =
                        static_cast<usize>(z) * static_cast<usize>(cells.y) + static_cast<usize>(y);
                    const usize at =
                        (row * static_cast<usize>(cells.x) + static_cast<usize>(x)) * ColorBytes +
                        BrickCellsByte;
                    if (stored[at] != volume.mainIndirection[at]) {
                        return false;
                    }
                }
            }
        }
    }

    return true;
}

// 주 Level의 저장된 색인이다. 이번 볼륨과 격자가 다르거나 읽을 수 없으면 비어 있다.
Result<Span<const uint8>> StoredIndirection(const LevelLightingData& data,
                                            const EditorPackageInfo& info,
                                            const BakedVolumeParts& volume) noexcept {
    using Bytes = Result<Span<const uint8>>;
    const VolumeLightmapEntry* entry = data.Validate() ? data.FindVolume(Guid{}) : nullptr;
    if (entry == nullptr || !HasSameGrid(entry->data, volume) ||
        entry->data.indirection.IsEmpty()) {
        return Bytes::Success({});
    }

    auto bytes = info.store->ReadBulk(entry->data.indirection.data);
    if (!bytes) {
        return bytes.Error() == ErrorCode::OutOfMemory ? Bytes::Failure(ErrorCode::OutOfMemory)
                                                       : Bytes::Success({});
    }

    const bool isWhole = bytes.Value().Size() == volume.mainIndirection.Size();
    return isWhole ? Move(bytes) : Bytes::Success({});
}

} // namespace

} // namespace CheckVolumeParts_cpp

Result<void> CheckVolumeParts(EditorPackageSet& packages, const BakeExtractResult& extracted,
                              const BakedVolumeParts& volume,
                              Array<BakeVolumeMismatch>& out) noexcept {
    using namespace CheckVolumeParts_cpp;
    out.Clear();
    if (!out.TryResize(volume.parts.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    const BakeTargetLevel main{extracted.mainLevel, Guid{}};
    if (volume.parts.IsEmpty() || FindPublishLevel(extracted, main) != ignis::BakeNoIndex) {
        return Result<void>::Success();
    }

    for (BakeVolumeMismatch& mismatch : out) {
        mismatch = BakeVolumeMismatch::Grid;
    }

    const AssetId data =
        extracted.mainLevel.IsNull() ? AssetId{} : FindLinkedData(packages, extracted.mainLevel);
    if (data.IsNull()) {
        return Result<void>::Success();
    }

    ErrorCode error = ErrorCode::None;
    auto visited = VisitLightingData(
        packages, data,
        [&](const LevelLightingData& lighting, const EditorPackageInfo& info) noexcept {
            auto stored = StoredIndirection(lighting, info, volume);
            if (!stored) {
                error = stored.Error();
                return;
            }

            for (usize part = 0; part < out.Size() && !stored.Value().IsEmpty(); ++part) {
                out[part] = HasSameNeighbors(stored.Value(), volume, volume.parts[part])
                                ? BakeVolumeMismatch::None
                                : BakeVolumeMismatch::NeighborBricks;
            }
        });
    return error == ErrorCode::None ? Move(visited) : Result<void>::Failure(error);
}

Result<void> ListStaleVolumeParts(EditorPackageSet& packages, const BakeExtractResult& extracted,
                                  const BakedVolumeParts& volume, Array<AssetId>& out) noexcept {
    using namespace CheckVolumeParts_cpp;
    for (const AssetId& level : extracted.bakedLevels) {
        if (level.IsNull() || extracted.publishLevels.Contains(level)) {
            continue;
        }

        const AssetId data = FindLinkedData(packages, level);
        if (data.IsNull()) {
            continue;
        }

        bool isStale = false;
        if (auto visited = VisitLightingData(
                packages, data,
                [&](const LevelLightingData& lighting, const EditorPackageInfo&) noexcept {
                    const VolumeLightmapEntry* entry = lighting.FindVolume(Guid{});
                    isStale = entry != nullptr && !HasSameGrid(entry->data, volume);
                });
            !visited) {
            return visited;
        }

        if (isStale) {
            if (auto pushed = out.TryPushBack(level); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::bake_publish
