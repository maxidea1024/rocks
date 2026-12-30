#include <LevelAssets/LevelComponentTable.h>

#include <Core/Diagnostics/Log.h>
#include <LevelAssets/LevelBody.h>

// componentData 행 표 규칙이다(Docs/Design/LevelPackage/07-ComponentData.ko.md 7.2절).
namespace rocks {

namespace {

constexpr LogCategory LogLevelComponentTable{"LevelAssets"};

// 행 하나의 형식 위반을 알린다(CorruptData).
Result<void> LevelComponentTableCorrupt(AssetId level, usize index, const LevelComponentData& row,
                                        StringView reason) noexcept {
    Log::Error(LogLevelComponentTable,
               "Level {Level} component data row {Index} (entity {Entity}, path '{Path}') is "
               "corrupt: {Reason}",
               level.value, index, row.entity, row.subPath.View(), reason);
    return Result<void>::Failure(ErrorCode::CorruptData);
}

} // namespace

int CompareLevelComponentKey(const Guid& leftEntity, StringView leftPath, const Guid& rightEntity,
                             StringView rightPath) noexcept {
    if (leftEntity != rightEntity) {
        return GuidLess(leftEntity, rightEntity) ? -1 : 1;
    }

    return StringView::CompareBytes(leftPath, rightPath);
}

bool LevelComponentDataLess(const LevelComponentData& left,
                            const LevelComponentData& right) noexcept {
    return CompareLevelComponentKey(left.entity, left.subPath.View(), right.entity,
                                    right.subPath.View()) < 0;
}

const LevelComponentData* FindLevelComponentData(Span<const LevelComponentData> rows,
                                                 const Guid& entity, StringView subPath) noexcept {
    usize low = 0;
    usize high = rows.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (CompareLevelComponentKey(rows[middle].entity, rows[middle].subPath.View(), entity,
                                     subPath) < 0) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    if (low < rows.Size() && CompareLevelComponentKey(rows[low].entity, rows[low].subPath.View(),
                                                      entity, subPath) == 0) {
        return &rows[low];
    }

    return nullptr;
}

Result<void> CheckLevelComponentDataTable(Span<const LevelComponentData> rows,
                                          AssetId level) noexcept {
    if (rows.Size() > MaxLevelObjects) {
        Log::Error(LogLevelComponentTable,
                   "Level {Level} has {Count} component data rows; at most {Max} are allowed",
                   level.value, rows.Size(), MaxLevelObjects);
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    for (usize index = 0; index < rows.Size(); ++index) {
        const LevelComponentData& row = rows[index];
        if (index != 0 && !LevelComponentDataLess(rows[index - 1], row)) {
            return LevelComponentTableCorrupt(
                level, index, row, "its key repeats or is out of order with the previous row");
        }

        if (row.codec != WorldBodyCodec::None && row.codec != WorldBodyCodec::Zstd) {
            return LevelComponentTableCorrupt(level, index, row, "its codec value is unknown");
        }

        if (row.codec == WorldBodyCodec::None && row.rawBytes != 0) {
            return LevelComponentTableCorrupt(level, index, row,
                                              "an uncompressed row records a raw size");
        }

        if (row.data.IsEmpty() && (row.rawBytes != 0 || row.data.rawBytes != 0)) {
            return LevelComponentTableCorrupt(level, index, row, "an empty row records a size");
        }

        const uint64 raw = row.codec == WorldBodyCodec::None ? row.data.rawBytes : row.rawBytes;
        if (raw > MaxLevelBodyBytes) {
            return LevelComponentTableCorrupt(level, index, row,
                                              "its data is larger than a level row may be");
        }

        if (row.head.Size() > LevelComponentData::MaxHeadBytes || row.head.Size() > raw) {
            return LevelComponentTableCorrupt(
                level, index, row, "its copy of the first data bytes is longer than allowed");
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
