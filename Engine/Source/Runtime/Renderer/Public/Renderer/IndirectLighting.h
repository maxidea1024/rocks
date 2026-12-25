#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector3.h>
#include <RenderData/PostSettings.h>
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
    // GBuffer가 없는 렌더 경로다(Forward+의 Radia 반사 — 37.5o절 RDD120).
    NeedsDeferredPath = 6,
    // 설정이 꺼져 있다(render.radia.enabled, render.radia.reflection.enabled).
    TurnedOff = 7
};

// 장치·렌더러 능력이다. rayScene은 RHI ray tracing API와 RayScene이 생길 때까지 거짓이다.
// voxelConeTracingImplemented는 VoxelConeTracing 추적이 들어오는 단계(36.3절 VC3)부터 참이고,
// voxelConeTracingDevice는 장치가 compute·3D storage 텍스처(RGBA8 typed store)를 갖췄는가다(36.2절
// — voxel화는 compute). radiaImplemented와 radiaReflectionsImplemented는 Radia가 확산
// 간접광(37장 RD6)과 반사(RD8)를 내는 단계부터 참이고, radiaDevice는 장치가 요구 능력을 갖췄는가,
// meshDistanceFields는 쿠킹한 메시 거리장이 있고 켜져 있는가다.
struct IndirectLightingCaps {
    bool rayScene = false;
    bool voxelConeTracingImplemented = false;
    bool voxelConeTracingDevice = false;
    bool radiaImplemented = false;
    bool radiaDevice = false;
    bool meshDistanceFields = false;
    bool radiaReflectionsImplemented = false;
    // render.radia.enabled와 render.radia.reflection.enabled다.
    bool radiaEnabled = true;
    bool radiaReflectionsEnabled = true;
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
// 쓸 수 있는 첫 방식으로, 반사는 요청 → ScreenSpace로 낮춘다(None 요청은 그대로). 낮춘 사유는 요청
// 방식의 사유다. 설정으로 끈 방식(TurnedOff)을 만나면 GI는 None이다 — 품질을 낮춘 것이라 다른
// 방식으로 바꾸지 않는다(37.5q절 RDD145). Radia 반사는 결정된 GI가 Radia이고 path가 Deferred일 때만
// 쓴다.
ROCKS_RENDERER_API IndirectLightingResolution ResolveIndirectLightingMethods(
    const PostSettings& post, RenderPath path, const IndirectLightingCaps& caps) noexcept;

// View 간접광 배율 셋이다(선형 RGB): 후처리 색 × 세기, 결정 GI가 Radia면 정적 diffuse 0이다. 정적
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
