#pragma once

#include "PostTestImages.h"
#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector2.h>
#include <Renderer/PostDepthOfField.h>

// 피사계 심도(DOF) 합치기 CS(DepthOfFieldRecombine.rsf)의 CPU 참조다(Docs/Design/Renderer 51.5.9절
// PP2d). 셰이더 식을 바꾸면 여기도 바꾼다. 층과 LUT는 GPU에 준 값이나 GPU 출력을 그대로 읽는다.
namespace sandbox::dof_test {

using post_test::Image;

// 합치기가 읽는 것들이다. 계획이 쓰지 않는 층은 null이다.
struct RecombineSource {
    // 품질 > 0이고 알파 view가 아니면 원점이 (0, 0)이고 알파가 encoded CoC인 색, 아니면 장면
    // 색이다.
    const Image* color = nullptr;
    const Image* depth = nullptr;
    // 원 모양이면 null이다.
    const Image* pixelToCoc = nullptr;
    const Image* foreground = nullptr;
    const Image* foregroundAlpha = nullptr;
    const Image* holes = nullptr;
    const Image* holesAlpha = nullptr;
    const Image* slight = nullptr;
    const Image* background = nullptr;
    const Image* backgroundAlpha = nullptr;
    const rocks::render::DepthOfFieldPlan* plan = nullptr;
    // 거리 흐림이 없는 렌즈다.
    const rocks::render::DepthOfFieldCocModel* model = nullptr;
    rocks::IntVec2 rectMin;
    rocks::Vec2 jitter;
    float nearPlane = 10.0f;
    float squeeze = 1.0f;
    float rejectionBoost = 0.0f;
    rocks::uint32 frameIndex = 0;
};

struct RecombinePixel {
    float color[4] = {};
    // 전체 해상도에서 모았는가다.
    bool gathered = false;
    // 표본 자리가 texel 경계에 걸리거나 층 값이 급히 바뀌어 장치의 반올림이 결과를 바꿀 수 있는
    // 픽셀이다.
    bool ambiguous = false;
};

// 8 × 8 묶음에서 가장 큰 약한 흐림이다.
float RecombineTileCoc(const RecombineSource& source, rocks::IntVec2 group) noexcept;

// view 사각형 안 픽셀 하나의 결과다. tileCoc은 그 픽셀이 든 묶음의 값이다.
RecombinePixel RecombineReference(const RecombineSource& source, rocks::IntVec2 pixel,
                                  float tileCoc) noexcept;

} // namespace sandbox::dof_test
