#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/Allocator.h>
#include <HlodBuild/HlodPublishRecord.h>
#include <HlodBuildInterface/HlodOutputComponent.h>
#include <Object/AssetId.h>

namespace rocks {

// 새로 구운 대신(HlodActor) 하나의 결과다. HLOD 레벨에 Actor를 만드는 데 드는 값이 모두 있다.
struct HlodStandInResult {
    explicit HlodStandInResult(Allocator& allocator) noexcept
        : assets(allocator), components(allocator) {
    }

    // 대신하는 셀과 만든 층이다. 둘이 대신 하나를 정한다.
    Guid sourceCell;
    AssetId layer;
    ContentHash key;
    ContentHash content;
    // 이 대신을 위해 새로 만든 에셋이다.
    Array<HlodPublishedAsset> assets;
    Array<HlodOutputComponent> components;
};

} // namespace rocks
