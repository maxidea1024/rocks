#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>

// 장면 VM(편집 보기 모드 — Docs/Design/Renderer 42.5a절 RN6a)이다. 장면 Y의 directional 광원과
// 높이·볼륨 안개 아래 M_LitConstant 상자 하나를 view 셋으로 그린다: Lit(Forward+), Unlit(Forward+),
// Unlit(Deferred). 표시 텍스처는 RGBA8 sRGB다.
namespace sandbox {

// view 순서다.
inline constexpr rocks::uint32 ViewModeSceneLitForward = 0;
inline constexpr rocks::uint32 ViewModeSceneUnlitForward = 1;
inline constexpr rocks::uint32 ViewModeSceneUnlitDeferred = 2;
inline constexpr rocks::uint32 ViewModeSceneViewCount = 3;
// 상자 앞면 가운데에서 대조하는 정사각형의 반 변(픽셀)이다.
inline constexpr rocks::int32 ViewModeSceneProbeHalf = 16;

// run readback이다(view마다 빈틈 없는 RGBA8 sRGB 행). unlitLinear는 Unlit 보기 모드의 기대 선형 색
// (확산 + 0.45·F0 + 발광 — M_LitConstant 원본 값에서 계산)이다.
struct ViewModeSceneReadback {
    explicit ViewModeSceneReadback(rocks::Allocator& allocator) noexcept
        : images{rocks::Array<rocks::uint8>(allocator), rocks::Array<rocks::uint8>(allocator),
                 rocks::Array<rocks::uint8>(allocator)} {
    }

    bool present = false;
    rocks::IntVec2 size;
    double unlitLinear[3] = {};
    rocks::Array<rocks::uint8> images[ViewModeSceneViewCount];
};

using ViewModeSceneCheck = void (*)(bool, const char*) noexcept;

// (a) Unlit view 둘의 상자 앞면 가운데 정사각형이 모두 round(255·(기대 선형 색)^(1/2.2)) ±1이다
// (gamma만 tone map — UE bGammaOnly). (b) Lit view의 같은 픽셀은 그 값과 다르다(조명이 들어감).
void CheckViewModeScene(const ViewModeSceneReadback& run, ViewModeSceneCheck check) noexcept;

// 장면 VO(보기 모드 재정의 — 42.5b절 RN6b)다. 안개·sky·반사 capture 없이 directional 광원 하나 아래
// 상자 둘(0 M_LitConstant — 발광 있음, 1 M_LitOccluded — 발광 없는 DefaultLit)을 view 여섯으로
// 그린다(SSR·AO 끔, 수동 노출). 엔진 기본 머티리얼은 보기 모드와 무관한 발광 격자라 쓰지 않는다.
inline constexpr rocks::uint32 ViewOverrideSceneLitForward = 0;
inline constexpr rocks::uint32 ViewOverrideSceneDetailForward = 1;
inline constexpr rocks::uint32 ViewOverrideSceneDetailDeferred = 2;
inline constexpr rocks::uint32 ViewOverrideSceneLightingOnlyForward = 3;
inline constexpr rocks::uint32 ViewOverrideSceneReflectionsForward = 4;
inline constexpr rocks::uint32 ViewOverrideSceneReflectionsDeferred = 5;
inline constexpr rocks::uint32 ViewOverrideSceneViewCount = 6;
inline constexpr rocks::uint32 ViewOverrideSceneBoxCount = 2;
// 상자 앞면 가운데 평균을 내는 정사각형의 반 변(픽셀)이다.
inline constexpr rocks::int32 ViewOverrideSceneProbeHalf = 6;

// run readback이다: view마다 RGBA8 sRGB 행, 상자마다 앞면 가운데 픽셀(Lit view 투영 — view 여섯이
// 같은 카메라다).
struct ViewOverrideSceneReadback {
    explicit ViewOverrideSceneReadback(rocks::Allocator& allocator) noexcept
        : images{rocks::Array<rocks::uint8>(allocator), rocks::Array<rocks::uint8>(allocator),
                 rocks::Array<rocks::uint8>(allocator), rocks::Array<rocks::uint8>(allocator),
                 rocks::Array<rocks::uint8>(allocator), rocks::Array<rocks::uint8>(allocator)} {
    }

    bool present = false;
    rocks::IntVec2 size;
    rocks::IntVec2 probes[ViewOverrideSceneBoxCount];
    rocks::Array<rocks::uint8> images[ViewOverrideSceneViewCount];
};

// 장면 VO 대조다(상자 앞면 가운데 정사각형 평균, byte):
// (a) Lighting Only의 두 상자가 같다(±1 — 확산 0.3·반사 0·정점 법선이라 머티리얼과 무관).
// (b) Detail Lighting은 Forward+와 Deferred가 같고(±1), 상자마다 Lighting Only 이상이다(같은 확산
// 0.3에
//     F0 0.1 반사가 더해진다 — 거칠기는 재정의하지 않아 머티리얼마다 반사가 다르다).
// (c) Lit은 두 상자가 다르다(머티리얼이 보인다).
// (d) Reflections: 두 상자가 같고 두 경로가 같다(±1 — 직접광·확산이 빠지고 두 머티리얼의 같은 발광
// 0.01만
//     남는다, 반사 환경 없음), 상자마다 Lighting Only보다 4배 넘게 어둡다.
void CheckViewOverrideScene(const ViewOverrideSceneReadback& run,
                            ViewModeSceneCheck check) noexcept;

// 장면 VW(편집 Wireframe — 42.5c절 RN6c)다. 안개·sky 없이 directional 광원 하나 아래 상자 둘(0
// M_LitConstant — Wireframe 색 (0, 255, 255), 1 M_Wpo — 위로 20 cm WPO, 색 (255, 0, 255))을 view
// 셋으로 그린다: Lit(Forward+), Wireframe(Forward+), Wireframe(Deferred). 배경은 기본 검정이다.
inline constexpr rocks::uint32 WireframeSceneLitForward = 0;
inline constexpr rocks::uint32 WireframeSceneWireForward = 1;
inline constexpr rocks::uint32 WireframeSceneWireDeferred = 2;
inline constexpr rocks::uint32 WireframeSceneViewCount = 3;
inline constexpr rocks::uint32 WireframeSceneBoxCount = 2;

// run readback이다: view마다 RGBA8 sRGB 행, 상자마다 기대 Wireframe byte와 CPU 투영 화면
// 경계(꼭짓점 여덟 — 상자 1은 WPO 위치, 경계는 포함 픽셀), 상자 1의 WPO가 위쪽 경계를 옮기는 픽셀
// 수다. wireframeFill이 거짓이면(장치 능력 없음) Wireframe view는 Lit으로 그려진다.
struct WireframeSceneReadback {
    explicit WireframeSceneReadback(rocks::Allocator& allocator) noexcept
        : images{rocks::Array<rocks::uint8>(allocator), rocks::Array<rocks::uint8>(allocator),
                 rocks::Array<rocks::uint8>(allocator)} {
    }

    bool present = false;
    bool wireframeFill = false;
    rocks::IntVec2 size;
    rocks::int32 expectedColor[WireframeSceneBoxCount][3] = {};
    rocks::IntVec2 boundsMin[WireframeSceneBoxCount];
    rocks::IntVec2 boundsMax[WireframeSceneBoxCount];
    rocks::int32 wpoShiftPixels = 0;
    rocks::Array<rocks::uint8> images[WireframeSceneViewCount];
};

// sRGB 8bit Wireframe 색 성분의 기대 표시 byte다: round(255·(sRGB 해독 × 0.5^2.2)^(1/2.2)) — UE
// ApplySelectionIntensity 기본 세기와 gamma만 tone map.
rocks::int32 WireframeSceneExpectedByte(rocks::uint8 srgb) noexcept;

// 장면 VW 대조다:
// (a) 두 Wireframe view(Forward+·Deferred)가 byte 같다.
// (b) Wireframe view의 모든 픽셀이 배경(0)이거나 두 상자 색 중 하나다(±1).
// (c) 상자마다 색 픽셀이 문턱보다 많고 화면 경계 넓이의 60% 미만이다(면을 채우지 않는다).
// (d) 상자마다 색 픽셀의 화면 경계가 CPU 투영 경계와 ±2 픽셀이다(상자 1은 WPO 위치 — 머티리얼
//     Wireframe 경로), 그 WPO 이동은 4 픽셀 이상이다(시험이 경로를 가린다).
// 장치에 wireframe 채우기가 없으면 Wireframe Forward+ view가 Lit view와 byte 같은지만 본다.
void CheckWireframeScene(const WireframeSceneReadback& run, ViewModeSceneCheck check) noexcept;

// 장면 IM(illuminance 계 stamp — Docs/Design/Renderer 51.4.5절 PP1e4)이다. directional 광원 하나
// 아래 상자 하나를 320 × 240 view 넷으로 그린다: Deferred + HDR 가시화(stamp), Deferred 기준(가시화
// 끔), Forward+ + HDR 가시화(계 없음), Deferred + HDR 가시화 + TAA upsampling(render 160 × 120 →
// 출력 320 × 240 — 계 자리에 해상도 비 0.5). run은 둘이다: depth prepass 켬 + M_LitConstant(GBuffer
// D 없음 — stamp PS 넷 대상), prepass 끔 + M_ClearCoat(GBuffer D — 다섯 대상). 둘째 프레임 표시와
// Deferred view의 GBuffer를 읽는다.
inline constexpr rocks::uint32 IlluminanceMeterSceneStampDeferred = 0;
inline constexpr rocks::uint32 IlluminanceMeterSceneBaseDeferred = 1;
inline constexpr rocks::uint32 IlluminanceMeterSceneHdrForward = 2;
inline constexpr rocks::uint32 IlluminanceMeterSceneTemporal = 3;
inline constexpr rocks::uint32 IlluminanceMeterSceneViewCount = 4;
inline constexpr rocks::uint32 IlluminanceMeterSceneDeferredViews = 2;
inline constexpr rocks::int32 IlluminanceMeterSceneWidth = 320;
inline constexpr rocks::int32 IlluminanceMeterSceneHeight = 240;
inline constexpr rocks::int32 IlluminanceMeterSceneTemporalWidth = 160;
inline constexpr rocks::int32 IlluminanceMeterSceneTemporalHeight = 120;

// run readback이다: view마다 표시(출력 크기 RGBA8 sRGB 행), Deferred view 둘(stamp 0·기준 1)의
// GBuffer A·B·C·D(픽셀마다 4 byte — A RGB10A2, B RGBA8, C RGBA8 sRGB, D RGBA8 — D는 gbufferD
// run만), TAA view의 GBuffer B(render 크기)다.
struct IlluminanceMeterSceneReadback {
    explicit IlluminanceMeterSceneReadback(rocks::Allocator& allocator) noexcept
        : displays{rocks::Array<rocks::uint8>(allocator), rocks::Array<rocks::uint8>(allocator),
                   rocks::Array<rocks::uint8>(allocator), rocks::Array<rocks::uint8>(allocator)},
          gbufferA{rocks::Array<rocks::uint8>(allocator), rocks::Array<rocks::uint8>(allocator)},
          gbufferB{rocks::Array<rocks::uint8>(allocator), rocks::Array<rocks::uint8>(allocator)},
          gbufferC{rocks::Array<rocks::uint8>(allocator), rocks::Array<rocks::uint8>(allocator)},
          gbufferD{rocks::Array<rocks::uint8>(allocator), rocks::Array<rocks::uint8>(allocator)},
          temporalGBufferB(allocator) {
    }

    bool present = false;
    // prepass를 켰는가, GBuffer D를 쓰는 머티리얼인가다(출력 이름).
    bool prepass = true;
    bool gbufferDPresent = false;
    rocks::IntVec2 size;
    rocks::Array<rocks::uint8> displays[IlluminanceMeterSceneViewCount];
    rocks::Array<rocks::uint8> gbufferA[IlluminanceMeterSceneDeferredViews];
    rocks::Array<rocks::uint8> gbufferB[IlluminanceMeterSceneDeferredViews];
    rocks::Array<rocks::uint8> gbufferC[IlluminanceMeterSceneDeferredViews];
    rocks::Array<rocks::uint8> gbufferD[IlluminanceMeterSceneDeferredViews];
    rocks::Array<rocks::uint8> temporalGBufferB;
};

// 장면 IM 대조다:
// (a) stamp view의 GBuffer B·C(·D)는 계 사각형 안(Renderer IlluminanceMeterStampCovers) =
//     (0, 0, 255, 1)·(255, 255, 255, 0)(·(0, 0, 0, 0)) 정확, 밖 = 기준 view byte 동일. A(법선)는
//     전체가 기준 view와 byte 같다.
// (b) stamp view 표시의 계 테두리 픽셀(계 가운데 ± (9, 0))이 흰(255)이다(PostChainInputs::
//     illuminanceMeter = Deferred). Forward+ 가시화 view의 같은 픽셀은 흰이 아니다(계 꺼짐).
// (c) TAA view: GBuffer B가 해상도 비 0.5의 계 사각형(가운데 (80, 10), 반변 5) 안 = stamp 값, 그
//     사각형 밖 바로 옆 줄은 stamp 값이 아니다. 출력 표시의 계 테두리(출력 좌표 가운데 ± (9, 0))가
//     흰이다(stamp와 가시화 계가 같은 자리).
void CheckIlluminanceMeterScene(const IlluminanceMeterSceneReadback& run,
                                ViewModeSceneCheck check) noexcept;

} // namespace sandbox
