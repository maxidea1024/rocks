#include <WorldStreaming/StreamingCellInfo.h>

namespace rocks {

Result<StreamingCellInfo> MakeStreamingCellInfo(Allocator& allocator,
                                                const StreamingCellRecord& record) noexcept {
    StreamingCellInfo info(allocator);
    if (auto named = info.name.TryAssign(record.name.View()); !named) {
        return Result<StreamingCellInfo>::Failure(named.Error());
    }

    if (auto copied = info.layers.TryAppend(record.layers.View()); !copied) {
        return Result<StreamingCellInfo>::Failure(copied.Error());
    }

    if (auto copied = info.hlodSources.TryAppend(record.hlodSources.View()); !copied) {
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

} // namespace rocks
