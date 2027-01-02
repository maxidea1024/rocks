#pragma once

#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/Memory/Allocator.h>
#include <Hlod/HlodLayerProblem.h>
#include <HlodBuild/HlodLayerParent.h>
#include <Object/AssetId.h>

namespace rocks {

// 굽기에 쓰이는 층과 그 위의 부모다(ReadHlodLayers).
struct HlodLayerSet {
    explicit HlodLayerSet(Allocator& allocator) noexcept : layers(allocator) {
    }

    // 겹치지 않는다.
    Array<HlodLayerParent> layers;
    // 처음 만난 잘못과 그 층이다. 값이나 부모 사슬이 어긋났으면 problem, 층을 열 수 없으면 error다.
    HlodLayerProblem problem = HlodLayerProblem::None;
    ErrorCode error = ErrorCode::None;
    AssetId problemLayer;
};

} // namespace rocks
