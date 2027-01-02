#pragma once

#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Math/Shapes.h>
#include <Core/Memory/Allocator.h>
#include <HlodBuild/HlodPreparedPart.h>

namespace rocks {

// 구울 준비가 된 대신 하나다(HlodStandInBaker::Prepare).
struct HlodPreparedStandIn {
    explicit HlodPreparedStandIn(Allocator& allocator) noexcept : parts(allocator) {
    }

    // 입력 전체의 해시다. 앞 결과의 것과 같으면 다시 굽지 않는다(Docs/Design/Hlod 3.5절).
    ContentHash key;
    // 층의 HlodLayerAsset::castShadow다.
    bool castShadow = true;
    double visibleDistance = 0.0;
    Box<double> bounds;
    // 빌더마다의 몫이다. 비었으면 결과도 비어 있다.
    Array<HlodPreparedPart> parts;
};

} // namespace rocks
