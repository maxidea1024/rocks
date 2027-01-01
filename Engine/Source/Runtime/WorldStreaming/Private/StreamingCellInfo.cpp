#include <WorldStreaming/StreamingCellInfo.h>

namespace rocks {

namespace {

// StreamingCellRecord와 StreamingCellRow는 여기서 읽는 숫자 칸의 이름이 같다.
template <class Cell>
Result<StreamingCellInfo> MakeInfo(Allocator& allocator, StringView name, Span<const uint16> layers,
                                   const Cell& record) noexcept {
    StreamingCellInfo info(allocator);
    if (auto named = info.name.TryAssign(name); !named) {
        return Result<StreamingCellInfo>::Failure(named.Error());
    }

    if (auto copied = info.layers.TryAppend(layers); !copied) {
        return Result<StreamingCellInfo>::Failure(copied.Error());
    }

    info.grid = record.grid;
    info.spatial = record.spatial;
    info.hierarchyLevel = record.hierarchyLevel;
    info.cellBounds = Box<double>(record.cellMin, record.cellMax);
    info.contentBounds = Box<double>(record.contentMin, record.contentMax);
    info.priority = record.priority;
    info.blockOnSlowStreaming = record.blockOnSlowStreaming;
    info.clientOnlyVisible = record.clientOnlyVisible;
    info.hlod = record.hlod;
    return Result<StreamingCellInfo>::Success(Move(info));
}

} // namespace

Result<StreamingCellInfo> MakeStreamingCellInfo(Allocator& allocator,
                                                const StreamingCellRecord& record) noexcept {
    auto info = MakeInfo(allocator, record.name.View(), record.layers.View(), record);
    if (info) {
        if (auto copied = info.Value().hlodSources.TryAppend(record.hlodSources.View()); !copied) {
            return Result<StreamingCellInfo>::Failure(copied.Error());
        }
    }

    return info;
}

Result<StreamingCellInfo>
MakeStreamingCellInfo(Allocator& allocator, const StreamingCellTable& table, usize index) noexcept {
    if (index >= table.cells.Size() || index >= table.names.Size()) {
        return Result<StreamingCellInfo>::Failure(ErrorCode::CorruptData);
    }

    const StreamingCellRow& row = table.cells[index];
    if (row.layers.first > table.layers.Size() ||
        row.layers.count > table.layers.Size() - row.layers.first) {
        return Result<StreamingCellInfo>::Failure(ErrorCode::CorruptData);
    }

    auto info = MakeInfo(allocator, table.names[index].View(),
                         table.layers.View().Slice(row.layers.first, row.layers.count), row);
    if (info) {
        if (auto read = ReadStreamingCellSources(table, index, info.Value().hlodSources); !read) {
            return Result<StreamingCellInfo>::Failure(read.Error());
        }
    }

    return info;
}

} // namespace rocks
