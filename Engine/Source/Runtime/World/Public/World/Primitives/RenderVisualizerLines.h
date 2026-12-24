#pragma once

#include <Core/Math/Color.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>

namespace rocks {

// 컴포넌트가 자기 시각화 선과 점을 담는 곳이다(Docs/Design/Renderer 39.5e절 RS13d2d). 렌더 장면이
// 프레임마다 PrimitiveComponent::CollectVisualizerLines에 넘기고, 담은 것을 그 컴포넌트의 단순
// 요소로 그린다(편집 화면에서 누르면 그 컴포넌트의 Actor가 골라진다). 좌표는 월드 cm, 색은 sRGB
// 그대로다.
//
// 사용 예:
//   Result<void> PathComponent::CollectVisualizerLines(RenderVisualizerLines& out) const noexcept {
//       return out.AddLine(start, end, Color(0, 192, 48));
//   }
//
// 스레드: World의 게임 스레드 전용이다. 받은 참조를 들고 있지 않는다.
class RenderVisualizerLines {
public:
    virtual ~RenderVisualizerLines() = default;

    // 선 하나다. thickness는 화면 픽셀(0이면 1픽셀)이고, depthBias는 깊이(0–1)를 그만큼 카메라
    // 쪽으로 당긴다(UE FPrimitiveDrawInterface::DrawLine의 DepthBias — 면 위에 꼭 붙은 선이
    // 가려지지 않게 한다). 오류: 할당 실패.
    virtual Result<void> AddLine(const Vec3d& start, const Vec3d& end, Color color,
                                 float thickness = 0.0f, float depthBias = 0.0f) noexcept = 0;

    // 점 하나다. size는 화면 픽셀 정사각형의 한 변이고 1 이상이다. 오류: 할당 실패.
    virtual Result<void> AddPoint(const Vec3d& position, Color color, float size) noexcept = 0;
};

} // namespace rocks
