#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector3.h>

namespace rocks::render {

struct RenderView;
struct VirtualShadowSettings;

// 가상 그림자를 읽는 화면 하나의 값이다. 맵 자료에 함께 실어(Docs/Design/VirtualShadows 2.4절) 읽는
// 셰이더가 화면의 상수를 따로 받지 않게 한다.
struct VirtualShadowScreen {
    // 맵의 원점을 재는 곳이고, 셰이더의 위치가 이 점에서 잰 값이다.
    Vec3d camera;
    // 화소 하나의 폭(cm)이다. 원근 화면은 화면 깊이 1 cm마다의 값이다.
    double pixelSize = 0.0;
    // 읽는 점을 법선 쪽으로 미는 거리(cm)다(6.3절). 원근 화면은 카메라 거리 1 cm마다의 값이다.
    double normalBias = 0.0;
    // 광선이 떠나기 전에 화면의 깊이를 따라 건너뛰는 가장 먼 거리(cm)다(6.2절). 원근 화면은 화면
    // 깊이 1 cm마다의 값이다.
    double screenReach = 0.0;
    bool orthographic = false;
};

// 화면에서 값을 구한다. settings의 normalBias와 screenRayLength를 쓴다.
//
// 사용 예:
//   auto buffers = pages.BeginView(frame, number, VirtualShadowScreenOf(view, settings));
ROCKS_RENDERER_API VirtualShadowScreen
VirtualShadowScreenOf(const RenderView& view, const VirtualShadowSettings& settings) noexcept;

} // namespace rocks::render
