#include <Base/Compiler.h>
#include <Base/Guid.h>
#include <ContentHashing/DeriveGuid.h>
#include <Core/Math/MathUtility.h>
#include <LevelAssets/LevelHlodData.h>
#include <World/Streaming/HlodStages.h>

namespace rocks {

namespace level_hlod_data {

constexpr StringView LevelHlodDataDomain = "Rocks.Hlod.LevelData.v1";
constexpr StringView HlodActorDomain = "Rocks.Hlod.Actor.v1";

bool CellLess(const HlodCellRecord& left, const HlodCellRecord& right) noexcept {
    return left.stage != right.stage ? left.stage < right.stage : GuidLess(left.cell, right.cell);
}

bool ActorLess(const HlodActorRecord& left, const HlodActorRecord& right) noexcept {
    if (left.stage != right.stage) {
        return left.stage < right.stage;
    }

    if (left.sourceCell != right.sourceCell) {
        return GuidLess(left.sourceCell, right.sourceCell);
    }

    return GuidLess(left.layer.asset.value, right.layer.asset.value);
}

bool IsFinite(const Vec3d& value) noexcept {
    return math::IsFinite(value.x) && math::IsFinite(value.y) && math::IsFinite(value.z);
}

bool AreGridsValid(Span<const HlodGridRecord> grids) noexcept {
    for (usize index = 0; index < grids.Size(); ++index) {
        const HlodGridRecord& record = grids[index];
        if (record.stage >= MaxHlodStages || record.grid.cellSize <= 0 ||
            record.grid.loadingRange <= 0 || record.sourceLoadingRange <= 0 ||
            !IsFinite(record.grid.origin) || record.grid.name.IsNone() ||
            record.sourceGrid.IsNone()) {
            return false;
        }

        if (index != 0 && grids[index - 1].stage > record.stage) {
            return false;
        }

        // 격자 이름이 셀 이름의 앞부분이므로 겹치면 셀도 겹친다.
        for (usize earlier = 0; earlier < index; ++earlier) {
            if (grids[earlier].grid.name == record.grid.name) {
                return false;
            }
        }
    }

    return true;
}

bool AreCellsValid(Span<const HlodCellRecord> cells) noexcept {
    for (usize index = 0; index < cells.Size(); ++index) {
        const HlodCellRecord& record = cells[index];
        if (record.stage >= MaxHlodStages || record.cell == Guid{} ||
            (index != 0 && !CellLess(cells[index - 1], record))) {
            return false;
        }
    }

    return true;
}

// 정렬한 cells에 stage 단계의 셀 cell이 있는지다.
bool HasCell(Span<const HlodCellRecord> cells, uint8 stage, const Guid& cell) noexcept {
    usize low = 0;
    usize high = cells.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        const HlodCellRecord& record = cells[middle];
        const bool before =
            record.stage != stage ? record.stage < stage : GuidLess(record.cell, cell);
        if (before) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low < cells.Size() && cells[low].stage == stage && cells[low].cell == cell;
}

bool IsAxisValid(double low, double high) noexcept {
    return math::IsFinite(low) && math::IsFinite(high) && low <= high;
}

bool IsActorValid(const LevelHlodData& data, const HlodActorRecord& actor) noexcept {
    return !actor.layer.asset.IsNull() && actor.grid < data.grids.Size() &&
           data.grids[actor.grid].stage == actor.stage &&
           IsAxisValid(actor.boundsMin.x, actor.boundsMax.x) &&
           IsAxisValid(actor.boundsMin.y, actor.boundsMax.y) &&
           IsAxisValid(actor.boundsMin.z, actor.boundsMax.z) &&
           HasCell(data.cells.View(), actor.stage, actor.sourceCell) &&
           actor.entity == HlodActorEntityId(actor.layer.asset, actor.sourceCell);
}

bool IsDataValid(const LevelHlodData& data) noexcept {
    if (data.formatVersion != LevelHlodDataFormatVersion) {
        return false;
    }

    if (data.publishId == Guid{} &&
        (!data.grids.IsEmpty() || !data.cells.IsEmpty() || !data.actors.IsEmpty())) {
        return false;
    }

    // 대신이 있으면 그것을 담은 레벨도 있다.
    if (data.hlodLevel.IsNull() != data.actors.IsEmpty()) {
        return false;
    }

    if (!AreGridsValid(data.grids.View()) || !AreCellsValid(data.cells.View())) {
        return false;
    }

    for (usize index = 0; index < data.actors.Size(); ++index) {
        if (!IsActorValid(data, data.actors[index]) ||
            (index != 0 && !ActorLess(data.actors[index - 1], data.actors[index]))) {
            return false;
        }
    }

    return true;
}

} // namespace level_hlod_data

Result<void> LevelHlodData::Validate() const noexcept {
    return level_hlod_data::IsDataValid(*this) ? Result<void>::Success()
                                               : Result<void>::Failure(ErrorCode::CorruptData);
}

AssetId LevelHlodDataId(AssetId level) noexcept {
    const GuidByteArray bytes = GuidBytes(level.value);
    const Span<const uint8> parts[] = {bytes.View()};
    return AssetId{
        DeriveGuid(level_hlod_data::LevelHlodDataDomain, Span<const Span<const uint8>>(parts))};
}

Guid HlodActorEntityId(AssetId layer, const Guid& sourceCell) noexcept {
    return DeriveGuid(level_hlod_data::HlodActorDomain, layer.value, sourceCell);
}

} // namespace rocks
