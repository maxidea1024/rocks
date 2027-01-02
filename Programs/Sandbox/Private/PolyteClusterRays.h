#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector3.h>

namespace rocks {
struct PolyteDag;
}

namespace sandbox {

// 그림자 맵 하나에서 본 Polyte 메시 하나다. 좌표는 맵의 축(cm)이고 z는 광원에서 멀어지는 쪽이다.
struct PolyteClusterView {
    // 메시 원점의 자리와, 메시의 x, y, z 축이 배율까지 담아 옮겨진 것이다. 배율은 세 축이 같다.
    rocks::Vec3d center;
    rocks::Vec3d axes[3];
    double scale = 1.0;
    bool orthographic = false;
    double nearZ = 0.0;
    // cluster를 고르는 오차(cm)다. 원근 맵은 깊이 1 cm에서의 값이다.
    double error = 1.0;
    // 그리지 않는 섹션의 bit다.
    rocks::uint32 hiddenSections = 0;
};

// 맵의 광선 하나다. 직교 맵은 (x, y)에서 z로 나란히 가고, 원근 맵은 원점에서 (x, y, 1)로 간다.
struct PolyteClusterRay {
    double x = 0.0;
    double y = 0.0;
};

// 꼭 그려지는 cluster가 깊이 farthest보다 앞에서 광선을 막는가다. GPU와 같은 식으로 단계를 고르고,
// 반올림에 따라 그려지지 않을 수도 있는 cluster는 없다고 본다. 그래서 참이면 그 광선의 텍셀은
// 비어 있을 수 없고, 거짓이면 어느 쪽인지 모른다. Polyte 빌더가 없는 빌드에서는 늘 거짓이다.
//
// 사용 예:
//   if (depth > thick && IsPolyteRayBlocked(mesh.Dag(), view, ray, thick)) { /* 래스터가 놓쳤다 */
//   }
bool IsPolyteRayBlocked(const rocks::PolyteDag& dag, const PolyteClusterView& view,
                        const PolyteClusterRay& ray, double farthest) noexcept;

} // namespace sandbox
