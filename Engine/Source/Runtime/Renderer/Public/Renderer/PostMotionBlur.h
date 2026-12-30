#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector2.h>
#include <RenderData/PostMotionBlurSettings.h>
#include <RenderData/ViewMotionBlurSettings.h>

// motion blur의 켜는 조건·시간 배율·pass 계획이다(Docs/Design/Renderer 51.6절 PP3 — UE
// PostProcessMotionBlur.cpp·SceneVisibility.cpp). GPU pass는 PostMotionBlurGpu.h다.
namespace rocks::render {

struct RenderView;

inline constexpr int32 MaxMotionBlurQuality = 4;
inline constexpr float MaxMotionBlurScale = 50.0f;
// 가장 긴 흐림(화면 폭의 %)의 상한이다.
inline constexpr float MaxMotionBlurPercent = 100.0f;
inline constexpr int32 MaxMotionBlurTargetFps = 120;
inline constexpr int32 MaxMotionBlurDirections = 2;
inline constexpr int32 MaxMotionBlurVisualizeMode = 2;
// velocity 타일과 필터 타일의 한 변(픽셀)이다.
inline constexpr int32 MotionBlurTileSize = 16;
// 타일 넓히기 CS가 보는 이웃 거리(타일)다. 흐림이 이보다 길면 그리기로 넓힌다.
inline constexpr int32 MotionBlurGatherTiles = 3;

// 설정이 범위 안인지 본다. 범위 밖이면 이유(영어, 정적 문자열)를, 맞으면 null을 준다.
ROCKS_RENDERER_API const char*
ValidateMotionBlurSettings(const ViewMotionBlurSettings& settings,
                           const PostMotionBlurSettings& blur) noexcept;

// view 설정의 배율과 덮어쓰기를 적용한 값이다(UE FSceneView::EndFinalPostprocessSettings).
// RenderView::post.motionBlur가 이 값이다.
ROCKS_RENDERER_API PostMotionBlurSettings ResolveMotionBlurSettings(
    const ViewMotionBlurSettings& settings, const PostMotionBlurSettings& blur) noexcept;

// view 설정이 motion blur를 켰는가다. 그리는가는 여기에 이력이 이어지는가(historyReset 아님)와
// capture view가 아닌가를 더한다.
ROCKS_RENDERER_API bool MotionBlurEnabled(const RenderView& view) noexcept;

// view마다 이력과 함께 갖는 시간 상태다. 흐림 길이를 실제 프레임 시간이 아니라 목표 프레임 시간에
// 맞춘다(프레임이 느려져도 흐림이 길어지지 않는다).
struct MotionBlurTimeState {
    float targetDeltaTime = 1.0f / 60.0f;
    // 프레임 하나의 움직임에 곱하는 값(목표 시간 ÷ 실제 시간)이다.
    float timeScale = 1.0f;

    bool operator==(const MotionBlurTimeState&) const noexcept = default;
};

// 이번 프레임의 시간 상태다. 멈춘 월드(오프라인 렌더 제외)와 realDeltaTime이 0인 프레임은 앞 상태
// 그대로다. targetFps가 0이면 최근 프레임 시간의 이동 평균에 맞춘다.
ROCKS_RENDERER_API MotionBlurTimeState NextMotionBlurTime(const MotionBlurTimeState& previous,
                                                          int32 targetFps, float realDeltaTime,
                                                          bool worldPaused,
                                                          bool offlineRender) noexcept;

// motion blur pass들의 크기와 값이다.
struct MotionBlurPlan {
    // velocity·깊이(render 해상도)와 장면 색(TAA 뒤 크기)의 사각형 크기다.
    IntVec2 velocitySize;
    IntVec2 colorSize;
    // velocity 타일 수다.
    IntVec2 tileCount;
    // 부호화 velocity(이전 − 현재 viewport UV) → 흐림 한쪽의 픽셀 벡터와 그 길이 상한(색 픽셀)이다.
    Vec2 velocityScale;
    float velocityMax = 0.0f;
    // 색 픽셀 길이 → velocity 타일 길이, 색 타일 번호 → velocity 타일 번호 배율이다.
    float tileVelocityScale = 0.0f;
    float colorTileToVelocityTile = 0.0f;
    int32 maxSampleCount = 0;
    int32 directions = 1;
    // 타일을 그리기로 넓히는가다.
    bool scatter = false;
    bool separable = false;
    bool halfResGather = true;
    bool cameraMotionBlur = true;
};

// view 하나의 계획이다. velocitySize·colorSize는 양수, timeScale은 MotionBlurTimeState 값이다.
ROCKS_RENDERER_API MotionBlurPlan PlanMotionBlur(const RenderView& view, IntVec2 velocitySize,
                                                 IntVec2 colorSize, float timeScale) noexcept;

} // namespace rocks::render
