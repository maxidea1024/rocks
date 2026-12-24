#include "LevelNavigationSplit.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <Navigation/NavLevelDataSplit.h>
#include <World/Streaming/WorldStreamingSettings.h>

namespace rocks::level_detail {

namespace level_navigation_split {

constexpr LogCategory LogLevelNavigationSplit{"LevelAssets"};

// 설정 검사와 나누기의 하한이 같아야 검사를 통과한 설정으로 나눌 수 있다.
static_assert(static_cast<double>(MinStreamingNavigationChunkSize) == NavMinTileChunkSize);

} // namespace level_navigation_split

void LevelNavigationSplit::SetSource(Span<const uint8> bytes) noexcept {
    source_ = bytes;
    data_ = NavLevelData();
    chunks_.Clear();
    regions_.Clear();
}

Result<void> LevelNavigationSplit::BuildRegions(AssetId level, double chunkSize) noexcept {
    SetSource(source_);
    if (source_.IsEmpty()) {
        return Result<void>::Success();
    }

    Result<NavLevelData> opened = NavLevelData::Open(source_);
    Result<void> built = opened ? BuildNavTileChunks(opened.Value(), chunkSize, chunks_)
                                : Result<void>::Failure(opened.Error());
    if (!built) {
        if (built.Error() == ErrorCode::OutOfMemory) {
            return built;
        }

        Log::Warning(level_navigation_split::LogLevelNavigationSplit,
                     "Level {Level} navigation data cannot be split into streaming cells "
                     "({Error}); the level has no navigation data (rebuild and save it)",
                     level.value, ErrorCodeName(built.Error()));
        SetSource({});
        return Result<void>::Success();
    }

    if (auto reserved = regions_.TryReserve(chunks_.Size()); !reserved) {
        return reserved;
    }

    for (const NavTileChunk& chunk : chunks_) {
        (void)regions_.TryPushBack(StreamingRegion{chunk.placement, chunk.content});
    }

    data_ = Move(opened.Value());
    return Result<void>::Success();
}

Result<Array<uint8>> LevelNavigationSplit::MainData() const noexcept {
    return WriteNavMainData(data_);
}

Result<Array<uint8>> LevelNavigationSplit::CellData(const StreamingCellPlan& cell) const noexcept {
    if (cell.regions.IsEmpty()) {
        return Result<Array<uint8>>::Success(Array<uint8>(NavigationAllocator()));
    }

    Array<const NavTileChunk*> placed(NavigationAllocator());
    if (auto reserved = placed.TryReserve(cell.regions.Size()); !reserved) {
        return Result<Array<uint8>>::Failure(reserved.Error());
    }

    for (const uint32 region : cell.regions) {
        (void)placed.TryPushBack(&chunks_[region]);
    }

    return WriteNavCellData(data_, placed.View());
}

} // namespace rocks::level_detail
