#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>

// 머티리얼 장면 self-test의 반투명 scene 공급 몫이다(Docs/Design/Renderer 28.7절 RS5f1 장면 S).
// 장면 E의 불투명 면 위에 M_SceneDepthFade plane(벽 바로 앞에서 yaw로 기울어 깊이 차이가 페이드
// 거리 안에서 바뀐다)과 M_SceneColorTint plane(offset으로 cube 가장자리를 읽는다)을 더해, 렌더러
// 표본 수 1과 4로 그린 실행을 단계별로 대조한다.
// - 색 복사 readback(rgb·a) = 판 없는 프레임 장면 색의 CPU 부호화(byte ±1, view 사각형 안).
// - SceneColorTint 결과 = 복사본 bilinear 표본의 CPU 해독 × 색 × preExposure, DepthFade 결과 =
//   깊이 readback과 plane 깊이로 낸 opacity의 섞음(4/255 + 3%). plane 윤곽·view 가장자리·bilinear
//   경계는 모호로 빼고 수를 출력한다.
// - preExposure ≠ 1, 원점이 아닌 view 사각형, Deferred view, MSAA view(복사 PS의 표본 resolve)를
//   덮는다. 복사본은 픽셀 Scene 투명 머티리얼을 그리는 view에만 있다.
namespace sandbox {

// 장면 S view 순서다: Forward+ 원점 사각형, 같은 카메라 Deferred, 원점이 아닌 사각형의 Forward+
// (대조하는 셋), 반대쪽을 보는 Forward+(투명 plane이 보이지 않는다 — 복사본이 없어야 한다)다.
inline constexpr rocks::uint32 SceneSupplyForwardView = 0;
inline constexpr rocks::uint32 SceneSupplyDeferredView = 1;
inline constexpr rocks::uint32 SceneSupplyOffsetView = 2;
inline constexpr rocks::uint32 SceneSupplyAwayView = 3;
inline constexpr rocks::uint32 SceneSupplyViewCount = 4;
inline constexpr rocks::uint32 SceneSupplyCheckedViewCount = 3;

// 픽셀의 plane 표지다(픽셀 중심 광선 — 윤곽은 이웃과 표지가 다른 픽셀).
inline constexpr rocks::uint8 SceneSupplyNoPlane = 0;
inline constexpr rocks::uint8 SceneSupplyDepthFadePlane = 1;
inline constexpr rocks::uint8 SceneSupplyColorTintPlane = 2;
inline constexpr rocks::uint8 SceneSupplySilhouette = 0xFF;

// 머티리얼 원본 값이다(M_SceneDepthFade·M_SceneColorTint.rmaterial).
inline constexpr float SceneSupplyDepthFadeEmissive[3] = {0.2f, 0.6f, 0.9f};
inline constexpr double SceneSupplyFadeDistance = 60.0;
inline constexpr double SceneSupplyOffsetFraction[2] = {0.05, -0.04};
inline constexpr float SceneSupplyTint[3] = {0.8f, 1.0f, 0.6f};
// 대조 view의 preExposure다(1이 아니어야 해독의 oneOverPreExposure 누락이 드러난다).
inline constexpr float SceneSupplyPreExposure = 0.5f;

// 대조 view 하나의 readback이다. 텍스처는 view bufferSize이고 view 사각형만 대조한다.
struct SceneSupplyViewReadback {
    explicit SceneSupplyViewReadback(rocks::Allocator& allocator) noexcept
        : baseline(allocator), result(allocator), copy(allocator), depth(allocator),
          planes(allocator), pixelDepth(allocator) {
    }

    bool present = false;
    rocks::IntVec2 bufferSize;
    rocks::IntVec2 viewRectMin;
    rocks::IntVec2 renderSize;
    // 렌더러 view 값이다(preExposure, 표본 수, ConvertFromDeviceZ 변환).
    float preExposure = 1.0f;
    rocks::uint32 sampleCount = 1;
    float invDeviceZToWorldZ[4] = {};
    // 판 없는 프레임·판 있는 프레임에 복사본 출력이 있었는가다.
    bool copyWithoutPlanes = false;
    bool copyWithPlanes = false;
    // 판 없는 프레임 장면 색과 판 있는 프레임 장면 색(RGBA16Float), 복사본(RGBA8Unorm), 깊이(float
    // — 깊이 plane)다.
    rocks::Array<rocks::uint8> baseline;
    rocks::Array<rocks::uint8> result;
    rocks::Array<rocks::uint8> copy;
    rocks::Array<rocks::uint8> depth;
    // 픽셀의 plane 표지와 DepthFade plane 픽셀의 view 깊이(cm — PixelDepth)다.
    rocks::Array<rocks::uint8> planes;
    rocks::Array<float> pixelDepth;
};

// 실행 하나(렌더러 표본 수 1 또는 4)의 readback이다.
struct SceneSupplyReadback {
    explicit SceneSupplyReadback(rocks::Allocator& allocator) noexcept
        : views{SceneSupplyViewReadback(allocator), SceneSupplyViewReadback(allocator),
                SceneSupplyViewReadback(allocator)} {
    }

    rocks::uint32 requestedSamples = 1;
    // 장치가 받는 표본 수다(SelectMsaaSampleCount — Forward+ view가 이 수와 달라야 할 이유가 없다).
    rocks::uint32 deviceSamples = 1;
    // 반대쪽 view가 판 있는 프레임에 그려졌는가와 그 view의 복사본 출력이 있었는가다.
    bool awayPresent = false;
    bool awayCopy = false;
    SceneSupplyViewReadback views[SceneSupplyCheckedViewCount];
};

using SceneSupplyCheck = void (*)(bool condition, const char* what) noexcept;

// 실행 하나를 대조한다(28.7절 RS5f1). label은 장치 이름이다.
void CheckSceneSupplyScene(const char* label, const SceneSupplyReadback& run,
                           SceneSupplyCheck check) noexcept;

} // namespace sandbox
