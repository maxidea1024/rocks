#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector2.h>
#include <Renderer/PostCanvasText.h>

// 피사계 심도(DOF) 가시화(Docs/Design/Renderer 51.5.11절 PP2f — UE PostProcessBokehDOF.cpp
// AddVisualizeDOFPass)의 조건·값·글자다. 사슬(PostChainGpu)이 색 PS 뒤 canvas pass로 글자를 얹는다.
//
// 사용 예:
//   if (render::DepthOfFieldVisualized(view)) {
//       const auto visualization = render::MakeDepthOfFieldVisualization(view);
//       chainInputs.depthOfFieldVisualization = &visualization;
//       chainInputs.sceneDepth = depth;
//   }
namespace rocks::render {

struct RenderView;

// UE 람다의 자리다: 제목 x 20, 나머지 x 30, 첫 줄 y 18 + 14, 간격 14.
inline constexpr int32 VisualizeDepthOfFieldTitleX = 20;
inline constexpr int32 VisualizeDepthOfFieldLabelX = 30;
inline constexpr int32 VisualizeDepthOfFieldLabelY = 18;
inline constexpr int32 VisualizeDepthOfFieldLabelStep = 14;

// 가시화 view 하나의 값이다. 거리는 cm, 화각은 도, 렌즈 길이는 mm다.
struct DepthOfFieldVisualization {
    // 1 ÷ view 깊이 = device Z × x + y다.
    Vec2 inverseDepth;
    float focalDistance = 0.0f;
    // 초점 뒤로 선명한 길이와 앞·뒤 전이 거리(MinDepthOfFieldTransition 이상)다.
    float focalRegion = 0.0f;
    float nearTransition = 0.0f;
    float farTransition = 0.0f;
    float fstop = 0.0f;
    // 거리 흐림이 절반이 되는 거리(km)와 최대 반경(1920 폭 픽셀)이다.
    float depthBlurKilometers = 0.0f;
    float depthBlurRadius = 0.0f;
    Vec2 fieldOfView;
    float focalLength = 0.0f;
    float squeeze = 1.0f;
    Vec2 sensorSize;
};

// view의 렌즈와 투영으로 값을 만든다. DepthOfFieldVisualized(PostDepthOfField.h)가 참인 view만 뜻이
// 있다.
ROCKS_RENDERER_API DepthOfFieldVisualization
MakeDepthOfFieldVisualization(const RenderView& view) noexcept;

// 글자 줄을 넣고 넣은 줄 수를 돌려준다. 자리는 출력 사각형 왼쪽 위 기준이다.
ROCKS_RENDERER_API uint32 AddVisualizeDepthOfFieldLabels(
    PostCanvasText& canvas, const DepthOfFieldVisualization& visualization) noexcept;

} // namespace rocks::render
