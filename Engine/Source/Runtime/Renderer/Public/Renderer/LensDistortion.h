#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <RenderData/ViewLensSettings.h>

// 렌즈 왜곡(Panini 투영)의 규칙과 식이다(Docs/Design/Renderer 51.7.5절 PP4c — UE
// PostProcess/LensDistortion.cpp·PaniniProjection.usf). 넓은 화각의 원근 화면을 원통에 비춘 것처럼
// 펴서 가장자리가 늘어나 보이지 않게 한다. GPU pass는 LensDistortionGpu.h다.
//
// 사용 예(호스트가 왜곡이 확대하는 만큼 render 해상도를 올린다):
//   fraction *= render::LensDistortionResolutionScale(settings, tanX, tanY, outputSize);
namespace rocks::render {

struct RenderView;

// 이보다 작은 paniniDistance는 끔이다(UE).
inline constexpr float MinPaniniDistance = 0.01f;

// 투영 면의 자리다. 원근 투영 면에서는 화면 좌표 × 반화각의 tan이다.
struct PaniniPoint {
    double x = 0.0;
    double y = 0.0;
};

// 원근 투영 면의 자리를 Panini 투영 면으로 옮긴다. distance는 투영 중심의 거리(0이면 그대로, 1이면
// 원통 투영), vertical은 세로선을 펴는 세기다.
ROCKS_RENDERER_API PaniniPoint PaniniProject(PaniniPoint direction, double distance,
                                             double vertical) noexcept;

// PaniniProject의 역이다. 투영이 닿지 않는 자리는 유한하지 않은 값일 수 있다.
ROCKS_RENDERER_API PaniniPoint PaniniUnproject(PaniniPoint position, double distance,
                                               double vertical) noexcept;

// view 하나의 왜곡이다. enabled가 거짓이면 왜곡하지 않는다.
struct LensDistortionPlan {
    bool enabled = false;
    // 켰지만 할 수 없는 이유(영어, 정적 문자열)다. 끈 것이거나 하는 것이면 null이다.
    const char* problem = nullptr;
    double tanHalfFov[2] = {1.0, 1.0};
    double paniniDistance = 0.0;
    double paniniVerticalCompression = 0.0;
    // 화면 좌우 끝을 맞추려고 투영한 자리에 곱하는 배율이다.
    double screenScale = 1.0;
    // 화면 가운데가 커지는 배율(1 초과 2 미만)이다. 하지 않으면 1이다.
    double centerMagnification = 1.0;
    IntVec2 lutSize;
};

// tanHalfFovX·Y는 원근 view 반화각의 tan이다. 화각이 너무 넓어 투영할 수 없거나 가운데 확대가 2배
// 이상이면 하지 않는다.
ROCKS_RENDERER_API LensDistortionPlan MakeLensDistortionPlan(const ViewLensSettings& settings,
                                                             double tanHalfFovX, double tanHalfFovY,
                                                             IntVec2 outputSize) noexcept;

// show flag(lensDistortion)가 켜지고 후처리를 하는 원근 view만 왜곡한다. 반사 capture 같은 view를
// 빼는 것은 호출자 몫이다.
ROCKS_RENDERER_API LensDistortionPlan MakeLensDistortionPlan(const RenderView& view) noexcept;

// 두 계획이 같은 자리로 옮기는가다. LUT 크기는 비교하지 않는다. 둘 다 하지 않으면 같다.
ROCKS_RENDERER_API bool SameLensDistortion(const LensDistortionPlan& left,
                                           const LensDistortionPlan& right) noexcept;

// 왜곡하는 자리를 정하는 사실들이다(54.8절 TS5c).
struct LensDistortionUses {
    // 이번 프레임의 시간 업스케일러가 스스로 왜곡할 수 있는가(UpscalerCaps::distortsLens)와 그
    // 설정(PostSuperResolutionSettings::lensDistortion)이다.
    bool upscalerDistorts = false;
    bool setting = true;
    // 톤 매핑 뒤에 곧은 화면 좌표로 그리는 것이 있는가다: 선택 외곽선, 편집·디버그 단순 요소, DOF·
    // 움직임 가시화, 장면 텍스처를 읽는 후처리 머티리얼.
    bool selectionOutline = false;
    bool simpleElements = false;
    bool sceneVisualization = false;
    bool sceneMaterials = false;
};

// 참이면 시간 업스케일러가 왜곡하고, 거짓이면 다 그린 화면을 마지막에 왜곡한다.
ROCKS_RENDERER_API bool DistortsLensInUpscaler(const LensDistortionUses& uses) noexcept;

// 왜곡이 가운데를 확대하는 만큼 render 해상도에 곱할 배율이다(설정
// render.lens_distortion.affect_screen_percentage가 0이면 1).
ROCKS_RENDERER_API float LensDistortionResolutionScale(const ViewLensSettings& settings,
                                                       double tanHalfFovX, double tanHalfFovY,
                                                       IntVec2 outputSize) noexcept;

// 곧은 화면의 UV가 왜곡한 화면에서 보이는 UV와 그 역이다. plan은 enabled여야 한다.
ROCKS_RENDERER_API PaniniPoint DistortScreenUv(const LensDistortionPlan& plan,
                                               PaniniPoint uv) noexcept;
ROCKS_RENDERER_API PaniniPoint UndistortScreenUv(const LensDistortionPlan& plan,
                                                 PaniniPoint uv) noexcept;

} // namespace rocks::render
