#pragma once

#include "PostTestImages.h"
#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Renderer/PostDepthOfField.h>

// 피사계 심도(DOF) gather CS(DepthOfFieldGather.rsf)와 조리개 모양 LUT의 CPU
// 참조다(Docs/Design/Renderer 51.5.7절 PP2b). 셰이더 식을 바꾸면 여기도 바꾼다. LUT 참조는 셰이더
// 식이 아니라 도형(날 반평면이나 날 원의 교집합)에서 직접 잰다.
namespace sandbox::dof_test {

using post_test::Image;

// 조리개 모양(bokeh)의 중심에서 방향(라디안)으로 모서리까지의 거리다. CoC 반경 1 기준이다.
double BokehEdgeDistance(const rocks::render::DepthOfFieldBokehModel& bokeh, double angle) noexcept;

// 화면 자리 (x, y)(가운데가 0, 끝이 ±1)의 Petzval 변환이다(51.5.10절 PP2e). 대칭 행렬이다.
struct PetzvalMatrix {
    double xx = 1.0;
    double xy = 0.0;
    double yy = 1.0;
};

// inverse면 역행렬이다. 화면 가운데에서 본 방향과 그 수직 방향으로 나눠 늘린 뒤 되돌려 구한다.
PetzvalMatrix PetzvalReference(const rocks::render::DepthOfFieldPetzvalModel& model, double x,
                               double y, bool inverse) noexcept;

// gather 픽셀 하나가 읽는 것들이다. 앞 단계 GPU 출력을 그대로 넣어 오차가 쌓이지 않는다.
struct GatherSource {
    // 입력 밉(알파 view가 아니면 색의 알파가 CoC라 coc는 null)이다.
    const Image* color[rocks::render::MaxDepthOfFieldMipCount] = {};
    const Image* coc[rocks::render::MaxDepthOfFieldMipCount] = {};
    const Image* tileForeground = nullptr;
    const Image* tileBackground = nullptr;
    // 약한 흐림은 EdgeFactor, 나머지는 GatherOffset LUT다. 원 모양이면 null이다.
    const Image* bokehLut = nullptr;
    const rocks::render::DepthOfFieldPlan* plan = nullptr;
    float squeeze = 1.0f;
    rocks::render::DepthOfFieldGatherKind kind = rocks::render::DepthOfFieldGatherKind::Foreground;
};

enum class GatherPath : rocks::uint8 {
    // 모을 것이 없는 타일이다.
    Skipped,
    // CoC가 고른 타일의 색 평균이다.
    Fast,
    Full,
};

struct GatherPixel {
    double color[4] = {};
    // 층 알파다(알파 view가 아니면 색 텍스처의 알파에 들어간다).
    double alpha = 0.0;
    // 배경 가림: 평균 CoC와 max(분산, 1)이다.
    double occlusion[2] = {};
    GatherPath path = GatherPath::Skipped;
    // 배경 커널을 줄인 횟수다.
    rocks::uint32 densityChanges = 0;
    // 표본 자리가 texel 경계에 걸리는 등 장치의 반올림이 다른 표본을 고를 수 있는 픽셀이다.
    bool ambiguous = false;
    // 약한 흐림에서 모서리 배율 LUT의 표본 오차가 색을 움직일 수 있는 몫이다(진단).
    double uncertainty = 0.0;
};

GatherPixel GatherReference(const GatherSource& source, rocks::IntVec2 pixel) noexcept;

} // namespace sandbox::dof_test
