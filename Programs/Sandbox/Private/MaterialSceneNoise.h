#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>
#include <RenderBase/RenderHandle.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/RendererGpu.h>

// 머티리얼 장면 self-test의 noise LUT 몫이다(Docs/Design/MaterialSystem 6.13절 MS2f3 —
// MPQ-NoiseTexture 후속 b). 카메라를 마주 본 plane(M_NoiseLut — Emissive R·G·B = Noise
// SimplexTex·GradientTex·GradientTex3D, Position = (24u, 24v, 5.5), 결과 0.5 + 0.2·n)을
// Forward+·Deferred view로 그린 장면 색을 읽어, 같은 UV에서 RenderBase noise 표 byte로 계산한 UE 식
// 값과 채널마다 대조한다.
//
// 사용 예(장면 실행은 MaterialSceneSelfTest.cpp):
//   NoiseSceneReadback run(allocator);
//   // 픽셀마다 run.uv를 채우고, 마지막 프레임에 ExportNoiseSceneFrame, 실행 뒤
//   // ReadNoiseSceneFrame을 부른 다음
//   CheckNoiseScene(run, &Check);
namespace sandbox {

// 시험 머티리얼 M_NoiseLut의 값이다(TestContent 원천 M_NoiseLut.rmaterial과 같아야 한다).
// TextureCoordinate 배율(u·v 같음)과 Position z 상수다(z 소수부 0.5 — 2D 둘째 층·3D z 이웃이
// 절반씩 든다).
inline constexpr double NoiseSceneUvScale = 24.0;
inline constexpr float NoiseSceneDepth = 5.5f;
// SimplexTex의 Levels(레벨 루프 확인)와 모든 노드의 LevelScale(UE 기본 2)이다.
inline constexpr rocks::uint32 NoiseSceneSimplexLevels = 2;
inline constexpr float NoiseSceneLevelScale = 2.0f;
// GradientTex의 RepeatSize다(좌표 [0, 24]에서 wrap이 일어난다 — UE가 타일링을 늘 켠다).
inline constexpr float NoiseSceneGradientRepeatSize = 8.0f;
// Noise OutputMin·OutputMax다(색 = 가운데 + 반폭·n).
inline constexpr float NoiseSceneOutputMin = 0.3f;
inline constexpr float NoiseSceneOutputMax = 0.7f;

// 픽셀 중심 광선이 plane에 맞지 않았다는 UV 표지와 픽셀 하나의 UV 성분 수다.
inline constexpr double NoiseSceneMissUv = -1.0;
inline constexpr rocks::usize NoiseSceneUvComponents = 2;

// 채널 수다(R SimplexTex, G GradientTex, B GradientTex3D).
inline constexpr rocks::uint32 NoiseSceneChannels = 3;

// 실행 view 순서다(Forward+·Deferred — 같은 카메라).
inline constexpr rocks::uint32 NoiseSceneForwardView = 0;
inline constexpr rocks::uint32 NoiseSceneDeferredView = 1;
inline constexpr rocks::uint32 NoiseSceneViewCount = 2;

// 실행 하나의 readback이다. 크기는 view bufferSize다.
struct NoiseSceneReadback {
    explicit NoiseSceneReadback(rocks::Allocator& allocator) noexcept
        : uv(allocator), forwardColor(allocator), deferredColor(allocator) {
    }

    bool present = false;
    rocks::IntVec2 size;
    // 픽셀마다 (u, v)다(행 우선, 픽셀 하나에 둘 — 맞지 않으면 NoiseSceneMissUv 둘). CPU 광선 교차로
    // 호출자가 채운다.
    rocks::Array<double> uv;
    // view마다 장면 색(RGBA16Float)이다.
    rocks::Array<rocks::uint8> forwardColor;
    rocks::Array<rocks::uint8> deferredColor;
};

// 위치 (x, y, z)에서 M_NoiseLut 노드 셋의 noise 값 n(R·G·B 순 — SimplexNoise3D_TEX 두 레벨·
// GradientNoise3D_TEX(RepeatSize 8)·FastGradientPerlinNoise3D_TEX)이다. MaterialNoise.rsh와 같은
// float32 연산 순서로 RenderBase
// PerlinGradient2DTexels(point·wrap)·PerlinGradient3DTexels(trilinear·wrap)를 읽는다.
void EvaluateNoiseLut(float x, float y, float z, float (&out)[NoiseSceneChannels]) noexcept;

// 마지막 프레임의 두 view 장면 색을 export한다. 실패하면 false(이유를 출력한다).
bool ExportNoiseSceneFrame(rocks::render::RenderGraph& graph,
                           const rocks::render::RendererSceneOutput& forward,
                           const rocks::render::RendererSceneOutput& deferred,
                           rocks::render::RenderHandle (&exported)[NoiseSceneViewCount]) noexcept;

// export를 읽어 out의 색을 채운다(그래프 실행과 WaitIdle 뒤). 실패하면 present 거짓이고 이유를
// 출력한다. handle 회수는 호출자가 한다.
void ReadNoiseSceneFrame(rocks::graphics::Device& device, rocks::render::RenderHandleTable& handles,
                         const rocks::render::RenderHandle (&exported)[NoiseSceneViewCount],
                         NoiseSceneReadback& out) noexcept;

using NoiseSceneCheck = void (*)(bool condition, const char* what) noexcept;

// 두 view의 픽셀마다 채널 n을 CPU 기준과 대조한다(6.13절 — 2D 점 표본 0.02, 3D 0.05, NaN은
// 어긋남, 채널마다 표준편차 0.1 이상). 채널별 최대 오차를 출력한다.
void CheckNoiseScene(const NoiseSceneReadback& run, NoiseSceneCheck check) noexcept;

} // namespace sandbox
