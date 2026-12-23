#pragma once

#include "PostTestImages.h"
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <RenderData/PostDepthOfFieldSettings.h>
#include <RenderData/ViewDepthOfFieldSettings.h>
#include <Renderer/PostDepthOfField.h>

// 피사계 심도(DOF) 밝은 점 고르기·흩뿌리기(DepthOfFieldScatterSelect.rsf·DepthOfFieldScatter.rsf)의
// CPU 참조다(Docs/Design/Renderer 51.5.8절 PP2c). 셰이더 식을 바꾸면 여기도 바꾼다. 목록에 자리가
// 늘 있다고 본다(한도를 넘는 판은 self-test가 따로 센다).
namespace sandbox::dof_test {

using post_test::Image;

// 고르기의 입력이다. 색·CoC는 preprocess, neighbors는 GPU가 줄인 이웃 비교용 색이다.
struct ScatterSource {
    const Image* color = nullptr;
    // 알파 view가 아니면 null이고 색의 알파가 CoC다.
    const Image* coc = nullptr;
    const Image* neighbors = nullptr;
    const rocks::render::DepthOfFieldPlan* plan = nullptr;
    const rocks::render::ViewDepthOfFieldSettings* settings = nullptr;
    const rocks::render::DepthOfFieldBokehModel* bokeh = nullptr;
    // 렌즈 효과(plan->scatterLens)를 잴 렌즈다.
    const rocks::render::DepthOfFieldCocModel* model = nullptr;
    const rocks::render::PostDepthOfFieldSettings* lens = nullptr;
    // 노출 텍스처 값(없으면 1)과 preExposure다.
    double exposure = 1.0;
    double preExposure = 1.0;
};

// gather 입력 밉 0의 픽셀 하나다.
struct ScatterPixel {
    double color[4] = {};
    double coc = 0.0;
    // 흩뿌리는 몫이다. 같은 묶음·같은 층에 0.01을 넘는 픽셀이 없으면 0이다.
    double factor = 0.0;
    // 몫이 0.5 문턱이나 0.01 문턱에 아주 가까워 장치마다 갈릴 수 있다.
    bool ambiguous = false;
};

// 흩뿌리는 점 하나다. 자리와 반경은 gather 픽셀 기준이다.
struct ScatterPoint {
    double x = 0.0;
    double y = 0.0;
    double light[3] = {};
    double radius = 0.0;
    bool foreground = false;
};

// 밉 0의 pixel(입력 밖이면 가장자리 값)이다.
ScatterPixel ScatterSelectReference(const ScatterSource& source, rocks::IntVec2 pixel) noexcept;

// 입력 전체에서 흩뿌리는 점을 모은다. 자리가 없으면 거짓이다.
bool ScatterPoints(const ScatterSource& source, rocks::Array<ScatterPoint>& out) noexcept;

// 점 하나가 gather 픽셀 pixel에 더하는 정도(0–1, 색에 곱한다)다. edgeFactor가 null이면 원이고,
// occlusion은 배경 가림(null이면 가리지 않는다)이다. 렌즈 통과 가림판의 가림은 셰이더 식이 아니라
// 점과 조리개 위의 자리를 잇는 빛을 렌즈 앞에 직접 놓아 잰다.
double ScatterCoverage(const ScatterSource& source, const ScatterPoint& point, rocks::IntVec2 pixel,
                       const Image* edgeFactor, const Image* occlusion) noexcept;

// 같은 정도를 LUT 없이 조리개 도형에서 직접 잰다(원이 아닌 모양만). turned가 참이면 조리개를
// 점대칭으로 뒤집은 도형이다.
double ScatterShapeCoverage(const ScatterSource& source, const ScatterPoint& point,
                            rocks::IntVec2 pixel, bool turned) noexcept;

} // namespace sandbox::dof_test
