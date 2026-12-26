#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector3.h>
#include <RenderData/PostSettings.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/ViewDesc.h>

// 동적 GI·반사 방식 선택과 간접광 배율이다(Docs/Design/Renderer 35.2절 RS11a — UE
// CommitIndirectLightingState(R/IndirectLightRendering.cpp:570–655), View
// IndirectLightingColorScale· PrecomputedIndirect*ColorScale(R/SceneRendering.cpp:2047–2067)).
// 후처리 요청을 view마다 실제 방식으로 정하고, 쓸 수 없는 방식은 profile 순서로 낮춰 사유를
// 남긴다(렌더러가 조합마다 Warning을 한 번 남긴다 — UE는 조용히 내린다).
//
// 사용 예:
//   const render::IndirectLightingResolution resolved =
//       render::ResolveIndirectLightingMethods(view.post, view.renderPath, caps);
//   const render::IndirectLightingScales scales =
//       render::ComputeIndirectLightingScales(view.post, resolved);
namespace rocks::render {

struct ViewConstants;

// 낮춘 사유다.
enum class IndirectLightingLowering : uint8 {
    // 요청 그대로다.
    None = 0,
    // 방식이 아직 구현되지 않았다(VoxelConeTracing·Radia — 방식 스펙 단계 전).
    NotImplemented = 1,
    // ray tracing 장면(RayScene — 계획 14.4절)이 없다(RayTraced).
    NoRayScene = 2,
    // 장치가 방식의 요구 능력을 갖추지 못했다(VoxelConeTracing — compute·RGBA8 3D storage 텍스처).
    NoDeviceSupport = 3,
    // 메시 거리장이 없다(Radia — 37.5a절 RDD8). 프로젝트가 쿠킹하지 않았거나 거리장 설정이 꺼져
    // 있다.
    NoMeshDistanceFields = 4,
    // 간접광이 Radia가 아니다(Radia 반사 — 37.5o절 RDD131). 반사가 읽는 surface cache를 그쪽이
    // 비춘다.
    NeedsRadiaGlobalIllumination = 5,
    // GBuffer가 없는 렌더 경로다(Forward+의 추적하는 반사 — 37.5o절 RDD120).
    NeedsDeferredPath = 6,
    // 설정이 꺼져 있다(render.radia.enabled, render.radia.reflection.enabled,
    // render.ray_traced_gi.enabled).
    TurnedOff = 7,
    // 광선이 맞은 자리를 비출 머티리얼 셰이더를 쿠킹하지 않았다(RayTraced — RayScene 9.2.1절).
    NoHitMaterials = 8
};

// 장치·렌더러 능력이다. rayScene은 광선 추적 장면을 만들 수 있는가, hitMaterials는 히트의
// 머티리얼을 쿠킹했는가다(RayScene 9.2.1절).
// voxelConeTracingImplemented는 VoxelConeTracing 추적이 들어오는 단계(36.3절 VC3)부터 참이고,
// voxelConeTracingDevice는 장치가 compute·3D storage 텍스처(RGBA8 typed store)를 갖췄는가다(36.2절
// — voxel화는 compute). radiaImplemented와 radiaReflectionsImplemented는 Radia가 확산
// 간접광(37장 RD6)과 반사(RD8)를 내는 단계부터 참이고, radiaDevice는 장치가 요구 능력을 갖췄는가,
// meshDistanceFields는 쿠킹한 메시 거리장이 있고 켜져 있는가다. rayTracedGiImplemented는 광선 추적
// GI(RayScene 9.3절 RT9b)를 내는 단계부터 참이다.
struct IndirectLightingCaps {
    bool rayScene = false;
    bool hitMaterials = false;
    bool voxelConeTracingImplemented = false;
    bool voxelConeTracingDevice = false;
    bool radiaImplemented = false;
    bool radiaDevice = false;
    bool meshDistanceFields = false;
    bool radiaReflectionsImplemented = false;
    bool rayTracedGiImplemented = false;
    // render.radia.enabled와 render.radia.reflection.enabled다.
    bool radiaEnabled = true;
    bool radiaReflectionsEnabled = true;
    // render.ray_traced_gi.enabled다.
    bool rayTracedGiEnabled = true;
};

// view 하나의 결정이다(요청·결정·낮춘 사유 — GI와 반사 축마다).
struct IndirectLightingResolution {
    DynamicGiMethod requestedGi = DynamicGiMethod::None;
    DynamicGiMethod gi = DynamicGiMethod::None;
    IndirectLightingLowering giLowering = IndirectLightingLowering::None;
    ReflectionMethod requestedReflection = ReflectionMethod::ScreenSpace;
    ReflectionMethod reflection = ReflectionMethod::ScreenSpace;
    IndirectLightingLowering reflectionLowering = IndirectLightingLowering::None;
};

// 요청을 정한다: GI는 계획 14.3절 순서(RayTraced → Radia → VoxelConeTracing → None)에서 요청 다음의
// 쓸 수 있는 첫 방식으로, 반사는 RayTraced → Radia → ScreenSpace로 낮춘다(None 요청은 그대로). 낮춘
// 사유는 요청 방식의 사유다. 설정으로 끈 방식(TurnedOff)을 만나면 GI는 None이다 — 품질을 낮춘
// 것이라 다른 방식으로 바꾸지 않는다(37.5q절 RDD145). Radia 반사는 결정된 GI가 Radia이고 path가
// Deferred일 때만, RayTraced 반사는 path가 Deferred일 때만 쓴다.
ROCKS_RENDERER_API IndirectLightingResolution ResolveIndirectLightingMethods(
    const PostSettings& post, RenderPath path, const IndirectLightingCaps& caps) noexcept;

// 픽셀마다 광선을 추적하는 반사인가다(Radia와 RayTraced — 같은 pass가 그린다).
constexpr bool TracesReflections(ReflectionMethod method) noexcept {
    return method == ReflectionMethod::Radia || method == ReflectionMethod::RayTraced;
}

// 화면의 확산 간접광을 픽셀마다 구해 조명 pass에 넘기는 방식인가다(Radia와 RayTraced —
// RayScene 9.3.1절). 하늘의 확산과 화면 AO도 그 안에 있다.
constexpr bool GathersIndirectDiffuse(DynamicGiMethod method) noexcept {
    return method == DynamicGiMethod::Radia || method == DynamicGiMethod::RayTraced;
}

// 결정한 방식만으로 동적 GI가 구운 확산(라이트맵)을 대신하는가다(위의 둘). VoxelConeTracing은 그
// view에서 실제로 그리는지를 GPU 준비가 끝나야 알므로 TurnOffBakedDiffuse로 따로 끈다.
ROCKS_RENDERER_API bool
DynamicGiReplacesBakedDiffuse(const IndirectLightingResolution& resolution) noexcept;

// 동적 확산 GI를 그리는 view의 상수에서 라이트맵 배율을 0으로 바꾼다(30.6.5절). w(피사계 심도의
// 흐림 원 반지름)는 그대로다.
ROCKS_RENDERER_API void TurnOffBakedDiffuse(ViewConstants& constants) noexcept;

// 동적 확산 GI를 그리는 view가 sky light 확산을 더하는 방식이다. 라이트맵을 끄면 거기 구운
// 하늘빛도 사라지므로 모든 화소에 더한다. lightmapKeepsBaked(라이트맵 화소가 구운 간접광을
// 유지하는 GLES Forward+)면 라이트맵 화소에는 더하지 않는다.
ROCKS_RENDERER_API RenderSkyLightDiffuse
SkyLightDiffuseWithDynamicGi(RenderSkyLightDiffuse baked, bool lightmapKeepsBaked) noexcept;

// View 간접광 배율 셋이다(선형 RGB): 후처리 색 × 세기, 동적 GI가 대신하면 정적 diffuse 0이다. 정적
// 반사(반사 capture)는 방식과 상관없이 간접광과 같다(37.5o절 RDD134 — Deferred의 불투명 표면은 읽지
// 않고, 반투명과 Forward+는 여전히 capture로 그린다).
struct IndirectLightingScales {
    Vec3 indirect{1.0f, 1.0f, 1.0f};
    Vec3 precomputedDiffuse{1.0f, 1.0f, 1.0f};
    Vec3 precomputedSpecular{1.0f, 1.0f, 1.0f};
};

ROCKS_RENDERER_API IndirectLightingScales ComputeIndirectLightingScales(
    const PostSettings& post, const IndirectLightingResolution& resolution) noexcept;

// 낮춘 사유의 영어 설명이다(경고 문구).
ROCKS_RENDERER_API const char*
IndirectLightingLoweringText(IndirectLightingLowering reason) noexcept;

} // namespace rocks::render
