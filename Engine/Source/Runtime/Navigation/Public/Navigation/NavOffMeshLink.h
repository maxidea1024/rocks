#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Math/Vector3.h>
#include <Navigation/NavAreaTable.h>

namespace rocks {

// 모든 지원 agent에 드는 link 마스크다(bit i = 설정 agent i).
inline constexpr uint32 NavAllAgentsMask = NumericLimits<uint32>::Max();

// 빌드 입력 off-mesh link 하나다(Docs/Design/Navigation 6.3.1절 NV6a1 — UE FNavigationLink를 처리한
// 뒤의 값, Detour off-mesh 연결). start·end는 Rocks 월드 좌표(cm)이고 떨어짐 투영과 방향 교환이
// 끝난 점이다. 한 방향 link는 start → end로만 지난다. radius는 두 끝점을 navmesh 다각형에 붙이는
// 수평 반경(cm — UE SnapRadius, 높이는 agent maxStepHeight)이다. area는 link 다각형의 area
// 번호(area 표에 있어야 한다), agentMask는 이 link를 짓는 설정 agent bit, owner는 부른 쪽
// 표지(빌드가 저장하지 못한 link 보고 NavDroppedLink::owner로 돌려준다)다. userId는 smart link
// id(NavLinkId 값 — Detour 연결 userId, 0이면 일반 link)다(6.11절).
//
// 사용 예(두 층 사이 계단 대신 link):
//   NavOffMeshLink link;
//   link.start = {0, 0, 0};
//   link.end = {0, 300, 200};
//   (void)geometry.AddLink(link);
struct NavOffMeshLink {
    Vec3d start{};
    Vec3d end{};
    double radius = 30.0;
    uint8 area = NavAreaDefault;
    bool bidirectional = true;
    uint32 agentMask = NavAllAgentsMask;
    uint32 owner = 0;
    uint32 userId = 0;
};

} // namespace rocks
