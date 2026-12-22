#pragma once

#include <Core/Hash/ContentHash.h>

namespace rocks::bake_extract {

// 표면 너겟 읽기 결과다(ReadSurfaceNugget). 둘 다 거짓이면 미적중이다.
struct SurfaceNuggetRead {
    // 채널을 채웠다.
    bool hit = false;
    // 있었지만 해석할 수 없거나 모양이 다르다. 부르는 쪽이 digest로 NuggetCache::Reject한다.
    bool broken = false;
    ContentHash digest{};
};

} // namespace rocks::bake_extract
