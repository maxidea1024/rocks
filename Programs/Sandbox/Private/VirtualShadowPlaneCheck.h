#pragma once

#include "VirtualShadowPageCheck.h"

#include <Base/Types.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>

namespace sandbox {

// 가상 그림자에 그린 기운 평면이다. 위에서 보면 x축과 y축에 나란한 정사각형 칸으로 나뉜다.
struct VirtualShadowTestPlane {
    static constexpr rocks::uint32 SideTiles = 2;

    // x와 y가 가장 작은 모서리(cm)다.
    rocks::Vec3d corner;
    double tileSize = 1.0;
    // x와 y로 1 cm 갈 때 오르는 높이(cm)다.
    rocks::Vec2d slope;
    // 정적 층에도 그리는 칸이다(칸의 번호 y × SideTiles + x의 bit).
    rocks::uint32 stillTiles = 0;
    // 그려진 깊이가 표면보다 이만큼(cm) 광원에서 멀다.
    double push = 0.0;
};

// 견준 texel의 수다.
struct VirtualShadowPlaneTally {
    rocks::uint32 texels = 0;
    // 평면이 꼭 덮어야 하는 texel과, 그 가운데 정적 층의 것, 원근 맵의 것이다.
    rocks::uint32 covered = 0;
    rocks::uint32 coveredStatic = 0;
    rocks::uint32 coveredLocal = 0;
    rocks::uint32 wrong = 0;
};

// 페이지에 있어야 할 깊이를 평면의 식으로 구해 견준다. 광선은 texel의 가운데를 지난다. 칸의 둘레
// texel은 비어도, 덮여도 맞다.
//
// 사용 예:
//   VirtualShadowPlaneTally tally;
//   VirtualShadowPlaneCheck check(plane, tally);
//   (void)stage.VisitPages(check);
class VirtualShadowPlaneCheck final : public VirtualShadowPageCheck {
public:
    VirtualShadowPlaneCheck(const VirtualShadowTestPlane& plane,
                            VirtualShadowPlaneTally& tally) noexcept
        : plane_(plane), tally_(tally) {
    }

    void Check(const VirtualShadowTestPage& page) noexcept override;

private:
    // 광선이 평면에 닿는 자리다.
    struct Hit {
        // 광선이 평면에 닿으며, 너무 비스듬하지 않은가다.
        bool valid = false;
        // 꼭 덮어야 하는가와, 덮일 수도 있는가다.
        bool inside = false;
        bool possible = false;
        // 맵의 축으로 잰 깊이와 그 오차(cm)다.
        double depth = 0.0;
        double error = 0.0;
    };

    Hit Trace(const VirtualShadowTestPage& page, const rocks::Vec2d& ndc) const noexcept;

    const VirtualShadowTestPlane& plane_;
    VirtualShadowPlaneTally& tally_;
};

} // namespace sandbox
