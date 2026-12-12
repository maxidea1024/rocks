#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>

// 머티리얼 장면 self-test의 반투명 scene 공급 몫이다(Docs/Design/Renderer 28.7절 RS5f1 장면 S와 그
// 리뷰 반영 — 개정 226). 장면 E 불투명 면에 기운 불투명 면(깊이가 texel마다 바뀐다)과 반대쪽 view의
// 벽을 더하고, 그 위에 투명 plane 넷을 더해 렌더러 표본 수 1과 4로 그린 실행을 단계별로 대조한다.
// - M_SceneDepthFade: 기운 면 앞, opacity = saturate((장면 깊이 − 픽셀 깊이) ÷ 20).
// - M_SceneColorTint: offset으로 cube 가장자리를 읽는다.
// - M_SceneSupplyProbe: SceneTexture(SceneDepth·AmbientOcclusion·CustomDepth·SeparateTranslucency·
//   Size)와 ViewportUV SceneDepth를 깊이 창으로 낸다(공급 함수 실행).
// - M_SceneSupplyVertexProbe: 정점 문맥 SceneTexture(SceneDepth)를 VertexInterpolator로
// 넘긴다(반대쪽
//   view만 보이고, 그 view는 정점 Scene만이라 색 복사 없이 검정 복사를 묶는다). 반대쪽 벽은 두
//   축으로 기울어 네 정점이 서로 다른 깊이를 읽는다(28.7.1절 RS5f2a).
// - GBuffer probe 여섯(28.7.1절 RS5f2a): +Y를 보는 옆 view 셋 앞에서 GBuffer id·화면 AO를 낸다(식은
//   MaterialSceneSupplyGBuffer.h).
// 색 복사 readback(rgb·a) = 판 없는 프레임 장면 색의 CPU 부호화(byte ±1), 투명 결과 = readback으로
// 낸 CPU 머티리얼 식이다. 틀린 조회 판(±1 texel·y 뒤집기·viewRectMin 누락·clamp 누락·offset 부호·
// preExposure 누락)이 결과를 허용 오차보다 크게 바꾸는 픽셀이 판마다 ≥ 64여야 한다(비공허).
namespace sandbox {

// 장면 S view 순서다: Forward+·Deferred 원점 사각형, Forward+·Deferred 원점이 아닌 사각형, 반대쪽을
// 보는 Forward+(정점 probe만 보인다 — 복사본이 없어야 한다), +Y를 보는 옆 view 셋(GBuffer probe —
// Forward+ 원점·Deferred 원점은 화면 AO 켬, Deferred 원점이 아닌 사각형은 AO 끔)이다. 모두 읽어
// 대조한다.
inline constexpr rocks::uint32 SceneSupplyForwardView = 0;
inline constexpr rocks::uint32 SceneSupplyDeferredView = 1;
inline constexpr rocks::uint32 SceneSupplyOffsetForwardView = 2;
inline constexpr rocks::uint32 SceneSupplyOffsetDeferredView = 3;
inline constexpr rocks::uint32 SceneSupplyAwayView = 4;
inline constexpr rocks::uint32 SceneSupplySideForwardView = 5;
inline constexpr rocks::uint32 SceneSupplySideDeferredView = 6;
inline constexpr rocks::uint32 SceneSupplySideOffsetDeferredView = 7;
// −Y를 보는 DBuffer view 셋(28.7.2절 RS5f2b — Forward+ 원점·Deferred 원점·Forward+ 원점이 아닌
// 사각형)이다. 불투명 DBuffer 조회 probe 넷을 대조한다(MaterialSceneSupplyDBuffer.h).
inline constexpr rocks::uint32 SceneSupplyDBufferForwardView = 8;
inline constexpr rocks::uint32 SceneSupplyDBufferDeferredView = 9;
inline constexpr rocks::uint32 SceneSupplyDBufferOffsetForwardView = 10;
inline constexpr rocks::uint32 SceneSupplyViewCount = 11;
// 앞의 다섯(+X·−X를 보는 view)이 반투명 공급 plane 넷을 대조하고 나머지 옆 view가 GBuffer probe를
// 대조한다.
inline constexpr rocks::uint32 SceneSupplyMainViewCount = 5;

// 픽셀의 plane 표지다(픽셀 중심 광선 — 가장 가까운 투명 plane, 윤곽은 이웃과 표지가 다른 픽셀).
inline constexpr rocks::uint8 SceneSupplyNoPlane = 0;
inline constexpr rocks::uint8 SceneSupplyDepthFadePlane = 1;
inline constexpr rocks::uint8 SceneSupplyColorTintPlane = 2;
inline constexpr rocks::uint8 SceneSupplyProbePlane = 3;
inline constexpr rocks::uint8 SceneSupplyVertexProbePlane = 4;
// GBuffer probe 여섯이다(M_SceneSupplyGBufferNormal·Surface·Color·Misc·Derived·Custom 순).
inline constexpr rocks::uint8 SceneSupplyGBufferNormalPlane = 5;
inline constexpr rocks::uint8 SceneSupplyGBufferSurfacePlane = 6;
inline constexpr rocks::uint8 SceneSupplyGBufferColorPlane = 7;
inline constexpr rocks::uint8 SceneSupplyGBufferMiscPlane = 8;
inline constexpr rocks::uint8 SceneSupplyGBufferDerivedPlane = 9;
inline constexpr rocks::uint8 SceneSupplyGBufferCustomPlane = 10;
inline constexpr rocks::uint8 SceneSupplyPlaneMarkCount = 11;
inline constexpr rocks::uint8 SceneSupplySilhouette = 0xFF;

// 머티리얼 원본 값이다(TestContent Sources/Materials의 M_SceneDepthFade·M_SceneColorTint·
// M_SceneSupplyProbe·M_SceneSupplyVertexProbe).
inline constexpr float SceneSupplyDepthFadeEmissive[3] = {1.6f, 0.4f, 1.2f};
inline constexpr double SceneSupplyFadeDistance = 20.0;
inline constexpr double SceneSupplyOffsetFraction[2] = {0.05, -0.04};
inline constexpr float SceneSupplyTint[3] = {0.8f, 1.0f, 0.6f};
// probe R = saturate((깊이 × AO − 하한) ÷ 폭)이다.
inline constexpr double SceneSupplyProbeDepthLow = 400.0;
inline constexpr double SceneSupplyProbeDepthWidth = 150.0;
// probe G = saturate((깊이(A) + 깊이(B) + 깊이(C) − 하한) ÷ 폭)이다. A·B는 viewport uv(texel
// 가운데)다. C는 view 사각형 밖이라 BufferBilinearUVMinMax로 잘려 사각형 왼쪽 아래 모서리 texel
// 가운데를 읽는다(28.7.1절 RS5f2a — 그 texel은 모서리 plane이 덮는다).
inline constexpr double SceneSupplyProbePairLow = 1000.0;
inline constexpr double SceneSupplyProbePairWidth = 300.0;
inline constexpr double SceneSupplyProbeViewportA[2] = {158.5 / 256.0, 104.5 / 256.0};
inline constexpr double SceneSupplyProbeViewportB[2] = {181.5 / 256.0, 120.5 / 256.0};
inline constexpr double SceneSupplyProbeViewportC[2] = {-0.25, 1.25};
// probe B = saturate(CustomDepth × 배율) × 가중 + view 폭 × 크기 배율이다.
inline constexpr double SceneSupplyProbeCustomDepthScale = 1.0e-6;
inline constexpr double SceneSupplyProbeCustomDepthWeight = 0.25;
inline constexpr double SceneSupplyProbeSizeScale = 1.0 / 1024.0;
// 정점 probe = saturate((정점 깊이 − 하한) ÷ 폭)이다(세 채널).
inline constexpr double SceneSupplyVertexProbeDepthLow = 300.0;
inline constexpr double SceneSupplyVertexProbeDepthWidth = 200.0;
// 정점 probe plane의 정점 수다(내장 plane 메시).
inline constexpr rocks::uint32 SceneSupplyVertexProbeCorners = 4;
// view의 preExposure다(1이 아니어야 해독의 oneOverPreExposure 누락이 드러난다).
inline constexpr float SceneSupplyPreExposure = 0.5f;

// view 하나의 readback이다. 텍스처는 view bufferSize이고 view 사각형만 대조한다.
struct SceneSupplyViewReadback {
    explicit SceneSupplyViewReadback(rocks::Allocator& allocator) noexcept
        : baseline(allocator), result(allocator), copy(allocator), depth(allocator),
          gbufferA(allocator), gbufferB(allocator), gbufferC(allocator), gbufferD(allocator),
          ambientOcclusion(allocator), dbufferA(allocator), dbufferB(allocator),
          dbufferC(allocator), dbufferProbes(allocator), planes(allocator), pixelDepth(allocator),
          vertexProbeWeights(allocator) {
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
    // 판 없는 프레임 장면 색과 판 있는 프레임 장면 색(RGBA16Float), 복사본(RGBA8Unorm — 복사가 있을
    // 때만), 깊이(float — 깊이 plane)다.
    rocks::Array<rocks::uint8> baseline;
    rocks::Array<rocks::uint8> result;
    rocks::Array<rocks::uint8> copy;
    rocks::Array<rocks::uint8> depth;
    // Deferred view의 GBuffer A(RGB10A2Unorm)·B(RGBA8Unorm)·C(RGBA8UnormSrgb)·D(RGBA8Unorm — 그
    // 프레임에 D가 없으면 비어 있다)다. Forward+ view는 모두 비어 있다(검정 1×1을 묶는다).
    rocks::Array<rocks::uint8> gbufferA;
    rocks::Array<rocks::uint8> gbufferB;
    rocks::Array<rocks::uint8> gbufferC;
    rocks::Array<rocks::uint8> gbufferD;
    // 화면 AO(RGBA8Unorm — AO를 켠 view만, 아니면 비어 있어 흰 1×1 값 1)다.
    bool ambientOcclusionOn = false;
    rocks::Array<rocks::uint8> ambientOcclusion;
    // DBuffer view의 DBuffer A(RGBA8UnormSrgb)·B·C(RGBA8Unorm)다(28.7.2절 — Forward+ DBuffer
    // view만, Deferred view는 비어 있다).
    rocks::Array<rocks::uint8> dbufferA;
    rocks::Array<rocks::uint8> dbufferB;
    rocks::Array<rocks::uint8> dbufferC;
    // DBuffer view 픽셀의 probe 표지(MaterialSceneSupplyDBuffer.h — 픽셀 중심 광선, 윤곽은
    // SceneSupplySilhouette)다. DBuffer view만 채운다.
    rocks::Array<rocks::uint8> dbufferProbes;
    // 픽셀의 plane 표지와 그 plane의 픽셀 view 깊이(cm — PixelDepth)다.
    rocks::Array<rocks::uint8> planes;
    rocks::Array<float> pixelDepth;
    // 정점 probe 정점의 화면 정렬 uv가 가리키는 point texel이다(모든 정점이 카메라 앞이고 view
    // 사각형 안이면 projected).
    bool vertexProbeProjected = false;
    rocks::IntVec2 vertexProbeTexels[SceneSupplyVertexProbeCorners];
    // 정점 probe 픽셀의 정점 가중(픽셀마다 SceneSupplyVertexProbeCorners개 — 픽셀 중심 광선이 맞은
    // 삼각형의 무게중심 좌표, 다른 픽셀은 0)이다. plane이 카메라와 평행이라 원근 보정 보간과 같다.
    rocks::Array<float> vertexProbeWeights;
};

// 실행 하나(렌더러 표본 수 1 또는 4)의 readback이다.
struct SceneSupplyReadback {
    explicit SceneSupplyReadback(rocks::Allocator& allocator) noexcept
        : views{SceneSupplyViewReadback(allocator), SceneSupplyViewReadback(allocator),
                SceneSupplyViewReadback(allocator), SceneSupplyViewReadback(allocator),
                SceneSupplyViewReadback(allocator), SceneSupplyViewReadback(allocator),
                SceneSupplyViewReadback(allocator), SceneSupplyViewReadback(allocator),
                SceneSupplyViewReadback(allocator), SceneSupplyViewReadback(allocator),
                SceneSupplyViewReadback(allocator)} {
        static_assert(SceneSupplyViewCount == 11,
                      "the readback initializes one view per scene view");
    }

    rocks::uint32 requestedSamples = 1;
    // 실행 동안의 Forward+ GBuffer 읽기 Warning 수다(28.7.1절 — 옆 Forward+ view가 GBuffer probe를
    // 그리므로 정확히 1).
    rocks::uint32 forwardGBufferWarnings = 0;
    // 실행 동안의 Deferred DBuffer 조회 Warning 수다(28.7.2절 — Deferred DBuffer view가 probe를
    // 그리므로 정확히 1).
    rocks::uint32 deferredDBufferWarnings = 0;
    // 로그를 모았는가다(LogSystem 시작 실패면 거짓).
    bool warningsCaptured = false;
    // 판을 처음 더하는 프레임(옆 Forward+ view가 probe 반대쪽을 본다 — Deferred view만 GBuffer
    // probe를 그린다) 뒤의 Warning 수와 그 앞 로그 flush 성공이다(0이어야 한다).
    rocks::uint32 deferredOnlyWarnings = 0;
    bool deferredOnlyFlushed = false;
    // 형식이 GBuffer D를 받는가다(형식 성질 — renderTargets ≥ 5, GLES는 아니다, 결정 RN4).
    // Deferred view의 D 유무를 readback이 아니라 이 값으로 기대한다.
    bool expectsGBufferD = true;
    // 장치가 받는 표본 수다(SelectMsaaSampleCount — Forward+ view가 이 수와 달라야 할 이유가 없다).
    rocks::uint32 deviceSamples = 1;
    SceneSupplyViewReadback views[SceneSupplyViewCount];
};

using SceneSupplyCheck = void (*)(bool condition, const char* what) noexcept;

// 실행 하나를 대조한다(28.7절 RS5f1). label은 장치 이름이다.
void CheckSceneSupplyScene(const char* label, const SceneSupplyReadback& run,
                           SceneSupplyCheck check) noexcept;

} // namespace sandbox
