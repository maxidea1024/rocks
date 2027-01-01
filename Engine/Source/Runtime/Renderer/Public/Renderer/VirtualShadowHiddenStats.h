#pragma once

#include <Base/Types.h>

namespace rocks::render {

// 막는 물체에 온전히 가려져 그림자에 그리지 않은 수다(Docs/Design/VirtualShadows 11장). GPU가 센
// 수라 몇 프레임 전의 값이다. 버린 것의 아래(인스턴스의 노드, 노드의 cluster)는 세지 않는다.
struct VirtualShadowHiddenStats {
    // Polyte의 (인스턴스, 맵, mip), 노드, cluster다. 그 프레임에 처음 고른 광원 묶음의 것이고,
    // 렌더러가 장면을 여럿 그리면 어느 장면의 것인지 가르지 않는다.
    uint32 polyteInstances = 0;
    uint32 polyteNodes = 0;
    uint32 polyteClusters = 0;
    // 보통 메시의 (인스턴스, 맵, mip)다. 그 장면의 화면을 모두 더한 것이다.
    uint32 meshes = 0;
};

} // namespace rocks::render
