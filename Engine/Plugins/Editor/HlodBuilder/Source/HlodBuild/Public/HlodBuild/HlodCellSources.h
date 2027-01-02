#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <HlodBuildInterface/HlodSource.h>
#include <Object/AssetId.h>

namespace rocks {

// 셀 하나와 층 하나의 소스다. 이것 하나가 HlodActor 하나가 된다.
struct HlodCellSources {
    explicit HlodCellSources(Allocator& allocator) noexcept : sources(allocator) {
    }

    // LevelStreamingOwners::cells의 번호다.
    uint32 cell = 0;
    AssetId layer;
    // Actor의 Entity Guid, Component 이름 순이다.
    Array<HlodSource> sources;
};

} // namespace rocks
