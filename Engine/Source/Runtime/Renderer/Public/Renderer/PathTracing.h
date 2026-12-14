#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector3.h>
#include <RenderData/PostSettings.h>

// PathTracing 렌더 모드의 누적 상태와 리셋 규칙이다(Docs/Design/Renderer 35.2절 RS11b — UE
// FSceneViewState::PathTracingInvalidate(R/PathTracing.cpp:3960–3985), 대화형 리셋
// (R/SceneVisibility.cpp:5505–5535), FPathTracingConfig::IsDifferent(R/PathTracing.cpp:808–848)). path tracer(하드웨어 RT 또는 compute
// fallback — 계획 14.3절)가 생기기 전까지 렌더러는 PathTracing view를 그리지 않지만(Unsupported),
// 누적·리셋 규칙은 그 tracer가 그대로 쓴다.
//
// 사용 예(view마다 프레임 하나):
//   render::PathTracingFrame frame = ...;  // 장면 무효화 값·카메라·투영·사각형·설정
//   const uint32 sample = render::AdvancePathTracingAccumulation(accumulation, frame);
//   if (sample < frame.settings.samplesPerPixel) { /* 표본 sample을 누적한다 */ }
namespace rocks::render {

// 대화형 리셋의 카메라 문턱(UE IsLargeCameraMovement 0.18° — 수치 정밀도로 늘 리셋되지 않는 최소
// 각, 0.001 cm — 카메라 감속 꼬리를 무시)이다.
inline constexpr double PathTracingCameraRotationDegrees = 0.18;
inline constexpr double PathTracingCameraTranslation = 0.001;

// 누적을 다시 시작하게 하는 설정이다(UE FPathTracingConfig의 Rocks 부분 — 표본 수·bounce).
struct PathTracingSettings {
    uint32 samplesPerPixel = PostSettings::DefaultPathTracingSamplesPerPixel;
    uint32 maxBounces = PostSettings::DefaultPathTracingMaxBounces;
};

ROCKS_RENDERER_API PathTracingSettings PathTracingSettingsOf(const PostSettings& post) noexcept;

// 한 프레임의 입력이다: 장면 무효화 값(Renderer::PathTracingInvalidation), 카메라
// 위치·회전(translated world → view — 이동 없는 회전 행렬), jitter 없는 투영, view 사각형, 설정,
// cut·강제 리셋.
struct PathTracingFrame {
    uint64 sceneInvalidation = 0;
    Vec3d cameraLocation;
    Mat4d translatedWorldToView = Mat4d::Identity();
    Mat4d viewToClipNoJitter = Mat4d::Identity();
    IntVec2 viewRectMin;
    IntVec2 renderSize;
    PathTracingSettings settings;
    bool cut = false;
    bool forceReset = false;
};

// view 하나의 누적 상태(표본 수와 마지막 프레임 입력)다. valid가 거짓이면 처음이다.
struct PathTracingAccumulation {
    bool valid = false;
    uint32 sampleIndex = 0;
    PathTracingFrame last;
};

// 누적을 버려야 하는가다: 처음, 장면 무효화 값이 다름, 큰 카메라 이동(각 0.18° 또는 0.001 cm 넘음),
// 투영 다름, view 사각형 다름, 설정 다름, cut, 강제 리셋.
ROCKS_RENDERER_API bool PathTracingShouldReset(const PathTracingAccumulation& accumulation,
                                               const PathTracingFrame& frame) noexcept;

// 프레임 하나를 진행한다: 리셋이면 표본 수를 0으로 두고, 이번 프레임이 누적할 표본 번호를 돌려준 뒤
// 표본 수를 하나 올린다(표본 수 상한이면 상한을 돌려주고 더 올리지 않는다 — 누적 끝).
ROCKS_RENDERER_API uint32 AdvancePathTracingAccumulation(PathTracingAccumulation& accumulation,
                                                         const PathTracingFrame& frame) noexcept;

} // namespace rocks::render
