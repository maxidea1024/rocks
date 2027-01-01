#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Math/Vector3.h>

namespace rocks::render {

// 가상 그림자의 풀에 그려 둔 것을 다시 그려야 하는 월드 상자 하나다(Docs/Design/VirtualShadows
// 9.1절). VirtualShadowSceneState가 만들고, 무효화 pass가 상자가 덮는 페이지를 버린다.
struct VirtualShadowChange {
    // 중심과 반폭(cm)이다. 반폭은 바깥쪽으로 반올림했다.
    Vec3d center;
    Vec3 extent;
    // 방향광은 여기에 bit가 있는 화면 칸(VirtualShadowSceneState::SlotOf)의 것만 버린다.
    uint32 views = NumericLimits<uint32>::Max();
    // 지역 광원의 페이지도 버리는가다.
    bool localLights = true;
    // 참이면 정적 층과 동적 층을 모두, 거짓이면 동적 층만 버린다.
    bool touchesStatic = false;
    // 물체가 상자 밖에도 그려질 수 있다. 맵 전체를 버린다.
    bool unbounded = false;
    // 그리지 못했던 물체를 이제 그릴 수 있다. 그려 둔 페이지에 물체가 빠져 있을 수 있으므로 변화를
    // 미루는 광원(VirtualShadowMapList::IsFrozen)도 바로 버린다.
    bool fillsHole = false;
};

} // namespace rocks::render
