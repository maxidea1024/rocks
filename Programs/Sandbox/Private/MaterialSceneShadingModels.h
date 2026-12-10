#pragma once

#include "ForwardLightingReference.h"

#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <GraphicsTypes/PixelFormat.h>
#include <RenderData/RenderLightDesc.h>
#include <Renderer/RenderView.h>

// 머티리얼 장면 self-test의 shading model 몫이다(Docs/Design/Renderer 32.3절 RS9a1 장면 G). GBuffer
// D 모델 넷(ClearCoat·Subsurface·TwoSidedFoliage·Cloth)과 DefaultLit 큐브를 Forward+·Deferred
// view로 그린 프레임을 CPU 참조(ForwardLightingReference — UE BxDF 식)와 대조한다.
// - (a) Deferred view의 GBuffer D가 CPU 인코딩(Renderer GBufferEncoding)과 같다(채널 ±1).
// DefaultLit
//   픽셀의 D는 지운 0 그대로다(D write mask 0).
// - (b) 두 경로 영상이 같다(채널 8/255 + 2%).
// - (c) 모델별 정면·스치는 각·뒷면 투과 픽셀이 CPU 참조와 같다(그림자 없는 광원 — SSS 항 1).
// - (d) DefaultLit만 보는 Deferred view는 D를 만들지 않고, D 모델을 보는 Deferred view는 만든다.
// - (e) 그림자 광원의 SSS 투과: 뒷면 밝기가 남고(> 0), 그림자 없는 프레임보다 밝지 않으며, 광원
//   쪽 두께가 두꺼운 픽셀이 얇은 픽셀보다 어둡다.
// - (f) 겹침(depth prepass 끔): D 모델 큐브 → DefaultLit 큐브 순서와 그 반대 순서로 그린 두 겹침
//   모두에서 DefaultLit이 이긴 픽셀이 D 모델 큐브를 뺀 프레임(D 없음)과 bit 단위로 같다.
// - (g)(간접광 단독 — 직접광을 끄고 sky light만)은 sky 참조와 함께 MaterialSceneSelfTest가 본다.
// - golden: CPU 참조가 UE 식을 손으로 옮긴 값(독립 계산)과 같다.
// GBuffer D를 받지 않는 형식(GLES — MRT 4, 결정 RN4)에서는 Deferred view의 D 모델 그리기가 빠지는지
// (음성 단언)와 DefaultLit이 정상인지만 본다.
namespace sandbox {

// 장면 G 큐브 순서다(시험 머티리얼 M_ClearCoat·M_Subsurface·M_TwoSidedFoliage·M_Cloth, 마지막은
// DefaultLit M_LitConstant).
inline constexpr rocks::uint32 ShadingModelCubeClearCoat = 0;
inline constexpr rocks::uint32 ShadingModelCubeSubsurface = 1;
inline constexpr rocks::uint32 ShadingModelCubeTwoSidedFoliage = 2;
inline constexpr rocks::uint32 ShadingModelCubeCloth = 3;
inline constexpr rocks::uint32 ShadingModelCubeDefaultLit = 4;
inline constexpr rocks::uint32 ShadingModelCubeCount = 5;
inline constexpr rocks::uint32 ShadingModelDModelCount = 4;

// 픽셀 중심 광선이 큐브에 맞지 않았다는 표지다.
inline constexpr rocks::uint32 ShadingModelSceneMiss = 0xFFFF'FFFFu;

// 장면 G 광원 순서다(directional은 큐브 뒤 위에서 와 카메라가 보는 면이 뒷면 투과를 받고, point는
// 카메라 쪽에서 정면을 비춘다).
inline constexpr rocks::uint32 ShadingModelLightDirectional = 0;
inline constexpr rocks::uint32 ShadingModelLightPoint = 1;
inline constexpr rocks::uint32 ShadingModelLightCount = 2;

// 장면 H(32.4절 RS9a2b2 — ClearCoat 아래 법선, 둘째 시험 프로젝트 TestContentClearCoatNormal) 큐브
// 순서다: 아래 법선 custom 출력이 있는 M_ClearCoatBottomNormal, 출력이 없는
// M_ClearCoatNoBottomNormal (아래 법선 = 픽셀 법선). 두 머티리얼의 나머지 값은 M_ClearCoat(장면 G
// 큐브 0)와 같다.
inline constexpr rocks::uint32 ClearCoatNormalCubeOutput = 0;
inline constexpr rocks::uint32 ClearCoatNormalCubeNoOutput = 1;
inline constexpr rocks::uint32 ClearCoatNormalCubeCount = 2;
// M_ClearCoatBottomNormal의 ClearCoatBottomNormal 출력(tangent 공간 상수 — 정규화 전)이다.
inline constexpr double ClearCoatNormalTangentBottom[3] = {0.35, -0.25, 0.9};

// 큐브의 표면 값이다(원본 .rmaterial 상수 — 셰이더 ApplyShadingModelSurfaceRules 뒤와 같다).
ReferenceSurface ShadingModelCubeSurface(rocks::uint32 cube) noexcept;

// 픽셀 하나의 CPU 기하다(카메라 상대가 아닌 world).
struct ShadingModelPixel {
    // 큐브 × 8 + 면 축 비트(경계 판정 — 맞지 않으면 ShadingModelSceneMiss)다.
    rocks::uint32 id = ShadingModelSceneMiss;
    rocks::Vec3d position;
    rocks::Vec3d normal;
    // 메시 tangent(world 단위 벡터 — 면마다 같다, Sandbox 머티리얼 메시 기저)다. 쌍법선은
    // cross(normal, tangent)다(부호 1 — 시험 큐브는 반사 변환이 없다).
    rocks::Vec3d tangent;
    rocks::Vec3d toCamera;
    // directional 쪽으로 큐브를 지나는 거리(cm — 뒷면 투과 두께, 앞면은 0)다.
    double thickness = 0.0;
};

// 장면 G 실행 하나(depth prepass 켬)의 readback이다. 색은 RGBA16Float, GBuffer B·D는
// RGBA8Unorm이다.
struct ShadingModelSceneReadback {
    explicit ShadingModelSceneReadback(rocks::Allocator& allocator) noexcept
        : pixels(allocator), directForward(allocator), directDeferred(allocator),
          gbufferD(allocator), shadowedForward(allocator), shadowedDeferred(allocator),
          indirectForward(allocator), indirectDeferred(allocator), indirectGbufferA(allocator),
          indirectGbufferB(allocator), indirectGbufferC(allocator), indirectGbufferD(allocator),
          skyCube(allocator), skyIrradiance(allocator) {
    }

    bool present = false;
    // 형식이 GBuffer D를 받는가(셰이더 형식 limits.renderTargets ≥ 5 — 아니면 Deferred view의 D
    // 모델 그리기가 빠진다)다.
    bool deferredCustomData = true;
    // 장면 H(ClearCoat 아래 법선 큐브 둘 — ClearCoatNormalCube*)인가다. 아니면 장면
    // G(ShadingModelCube*)다.
    bool clearCoatNormalScene = false;
    // 쿠킹의 셰이더 설정 ClearCoat 아래 법선(CookedManifest shaderSettings — 셰이더
    // CLEAR_COAT_BOTTOM_NORMAL)이다.
    bool clearCoatBottomNormal = false;
    rocks::IntVec2 size;
    // Forward+ view(Deferred view와 같은 카메라)다.
    rocks::render::RenderView view;
    rocks::Array<ShadingModelPixel> pixels;
    // 그림자 없는 광원(직접광 프레임)이다. 그림자 프레임은 같은 광원에 그림자만 켠다.
    rocks::render::RenderLightDesc lights[ShadingModelLightCount];
    // 직접광 프레임(그림자 없음)의 두 경로 장면 색과 Deferred GBuffer D다.
    rocks::Array<rocks::uint8> directForward;
    rocks::Array<rocks::uint8> directDeferred;
    rocks::Array<rocks::uint8> gbufferD;
    // 직접광 프레임 Deferred view들의 D 유무다(D 모델 view, DefaultLit만 보는 view).
    bool deferredHasCustomData = false;
    bool defaultLitViewHasCustomData = true;
    // 그림자 프레임(두 광원 그림자)의 두 경로 장면 색과 놓인 directional 그림자 view가 있는가다.
    rocks::Array<rocks::uint8> shadowedForward;
    rocks::Array<rocks::uint8> shadowedDeferred;
    bool directionalShadowPlaced = false;
    // 간접광 프레임(광원 없음, sky light)의 두 경로 장면 색, Deferred GBuffer A·B·C·D(양자화 표면 —
    // CPU 참조), sky capture(convolved cube mip마다 RGBA16Float, SH 8×1 RGBA32Float)다.
    rocks::Array<rocks::uint8> indirectForward;
    rocks::Array<rocks::uint8> indirectDeferred;
    rocks::Array<rocks::uint8> indirectGbufferA;
    rocks::Array<rocks::uint8> indirectGbufferB;
    rocks::Array<rocks::uint8> indirectGbufferC;
    rocks::Array<rocks::uint8> indirectGbufferD;
    rocks::Array<rocks::uint8> skyCube;
    rocks::Array<rocks::uint8> skyIrradiance;
    rocks::uint32 skyCubeSize = 0;
    // sky light 색과 Deferred EnvBRDF 표 형식(UE 규칙 — RG16Unorm을 거르지 못하면 RG8Unorm)이다.
    rocks::Vec3d skyColor;
    rocks::graphics::PixelFormat preintegratedGfFormat = rocks::graphics::PixelFormat::RG16Unorm;
};

// 겹침 실행(depth prepass 끔, Deferred view 하나)의 readback이다(32.3절 (f)).
struct ShadingModelOverlapReadback {
    explicit ShadingModelOverlapReadback(rocks::Allocator& allocator) noexcept
        : winners(allocator), withCustomData(allocator), withoutCustomData(allocator) {
    }

    bool present = false;
    bool deferredCustomData = true;
    // 겹친 프레임에 D가 있었는가와 D 모델 큐브를 뺀 프레임에 D가 없었는가다.
    bool overlapHasCustomData = false;
    bool removedHasCustomData = true;
    // 픽셀마다 DefaultLit이 이긴 겹침 번호(0 = D 모델 먼저, 1 = DefaultLit 먼저 — 아니면
    // ShadingModelSceneMiss)다(CPU — 경계 1 픽셀은 뺐다).
    rocks::Array<rocks::uint32> winners;
    rocks::Array<rocks::uint8> withCustomData;
    rocks::Array<rocks::uint8> withoutCustomData;
};

// 픽셀의 머티리얼 표면이다(Forward+가 보는 값 — GBuffer 양자화 전). 장면 G는
// ShadingModelCubeSurface, 장면 H는 M_ClearCoat 값이다. 아래 법선 설정이 켜진 ClearCoat는 아래
// 법선을 더한다: 출력 큐브는 ClearCoatNormalTangentBottom을 픽셀 기저(tangent, cross(normal,
// tangent), normal)로 옮겨 정규화한 값(셰이더 TransformTangentNormalToWorld), 출력이 없으면 픽셀
// 법선이다.
ReferenceSurface ShadingModelPixelSurface(const ShadingModelSceneReadback& run,
                                          const ShadingModelPixel& pixel) noexcept;

// 장면 큐브 수다(장면 G ShadingModelCubeCount, 장면 H ClearCoatNormalCubeCount).
rocks::uint32 ShadingModelSceneCubeCount(const ShadingModelSceneReadback& run) noexcept;

using ShadingModelSceneCheck = void (*)(bool condition, const char* what) noexcept;

// CPU 참조 golden(32.3절 — UE ShadingModels.ush 식을 독립으로 옮겨 계산한 값)을 확인한다.
void CheckShadingModelReferenceGolden(ShadingModelSceneCheck check) noexcept;

// 장면 G (a)–(e)를 대조한다.
void CheckShadingModelScene(const char* label, const ShadingModelSceneReadback& run,
                            rocks::Allocator& allocator, ShadingModelSceneCheck check) noexcept;

// 장면 H(32.4절 RS9a2b2) 직접광 프레임을 대조한다: GBuffer D(출력 없는 큐브 z·a = 128), 두 경로와
// CPU 참조(아래 법선 켬), 경로 사이, 출력 큐브에서 아래 법선이 결과를 바꾸는가, 출력 없는 큐브가
// 끔 갈래 CPU와 허용 안에서 같은가다.
void CheckClearCoatNormalScene(const char* label, const ShadingModelSceneReadback& run,
                               ShadingModelSceneCheck check) noexcept;

// 장면 G (f)를 대조한다.
void CheckShadingModelOverlap(const char* label, const ShadingModelOverlapReadback& run,
                              ShadingModelSceneCheck check) noexcept;

} // namespace sandbox
