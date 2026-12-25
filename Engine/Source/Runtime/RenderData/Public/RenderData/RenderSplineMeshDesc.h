#pragma once

#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <RenderData/RenderSplineMeshAxis.h>

namespace rocks::render {

// 메시 하나를 Hermite 곡선 한 구간을 따라 휘는 값이다(Docs/Design/Renderer 56.2절 — UE
// FSplineMeshShaderParams). 뜻과 식은 Docs/Design/EngineRuntime 46.3절이다. 위치와 접선은 인스턴스
// local(cm)이고 roll은 라디안이다. 값은 모두 유한해야 한다.
//
// 사용 예(종류가 SplineMesh인 인스턴스의 desc):
//   RenderSplineMeshDesc spline;
//   spline.endPosition = Vec3(400.0f, 0.0f, 50.0f);
//   spline.startTangent = spline.endTangent = Vec3(400.0f, 0.0f, 0.0f);
//   spline.meshLow = -100.0f;   // 메시의 진행 축 값 −100이 곡선의 시작이다
//   spline.meshRange = 200.0f;  // −100 + 200이 곡선의 끝이다
struct RenderSplineMeshDesc {
    Vec3 startPosition{};
    Vec3 endPosition{};
    Vec3 startTangent{};
    Vec3 endTangent{};
    // 단면 두 축의 배율이다. 음수면 그 축이 뒤집힌다.
    Vec2 startScale{1.0f, 1.0f};
    Vec2 endScale{1.0f, 1.0f};
    Vec2 startOffset{};
    Vec2 endOffset{};
    float startRoll = 0.0f;
    float endRoll = 0.0f;
    // 단면의 위쪽을 정하는 단위 벡터다.
    Vec3 upDirection{0.0f, 0.0f, 1.0f};
    // 곡선의 시작에 놓이는 메시 진행 축 값과, 곡선의 끝까지의 길이(cm)다. 음수면 메시가 곡선을
    // 거꾸로 따라간다. 0이면 메시 전체가 시작 자리에 놓인다.
    float meshLow = 0.0f;
    float meshRange = 0.0f;
    // 곡선으로 휘는 자리의 범위다. 밖은 그 끝의 접선으로 곧게 잇는다.
    float minRatio = 0.0f;
    float maxRatio = 1.0f;
    // Polyte cluster 경계에 곱하는 값이다(UE NaniteClusterBoundsScale).
    float polyteClusterBoundsScale = 1.0f;
    // Polyte 메시의 culling이 쓰는 값이다(56.10.1절 — WorldIntegration SetSplineMeshPolyteValues가
    // 채운다). 메시 안의 두 점 사이 거리가 늘어나는 배율의 상한, 메시 오차의 배율, 자리를 곡선
    // 비율로 두 번 미분한 값의 상한(cm)이다. 기본값은 휘지 않은 메시의 것이다.
    float polyteMaxStretch = 1.0f;
    float polyteErrorScale = 1.0f;
    float polyteBulge = 0.0f;
    RenderSplineMeshAxis forwardAxis = RenderSplineMeshAxis::X;
    // roll, 배율, offset을 smoothstep으로 잇는다.
    bool smoothInterpolation = false;

    bool operator==(const RenderSplineMeshDesc&) const noexcept = default;
};

} // namespace rocks::render
