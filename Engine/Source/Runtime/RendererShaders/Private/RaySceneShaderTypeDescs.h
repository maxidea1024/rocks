#pragma once

#include <RendererShaders/RaySceneShaderParameters.h>
#include <RendererShaders/RaySceneShaderParameters.shaderparams.h>
#include <RendererShaders/RaySceneShaderTypes.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <ShaderCore/ShaderFormatTypes.h>
#include <ShaderCore/ShaderParameterLayout.h>
#include <ShaderCore/ShaderType.h>

#include "PolyteShaderTypeDescs.h"

// 광선 추적 장면의 엔진 셰이더 타입 desc다(Docs/Design/RayScene 4장). RendererShaderTypes.cpp만
// include해 타입 목록에 넣는다(desc는 공개 헤더에 두지 않는다 — 셰이더 시스템 SSD2).
namespace rocks::render::ray_scene {

inline constexpr char TriangleBuildSource[] = "/Engine/Private/RayTracing/RayTriangleBuild.rsf";
inline constexpr char InstanceFillSource[] = "/Engine/Private/RayTracing/RayInstanceFill.rsf";
inline constexpr char TraceSampleSource[] = "/Engine/Private/RayTracing/RaySceneTraceSample.rsf";
inline constexpr char VisualizeSource[] = "/Engine/Private/RayTracing/RaySceneVisualize.rsf";
inline constexpr char HitGatherSource[] = "/Engine/Private/RayTracing/RayHitGather.rsf";
inline constexpr char DecalPrepareSource[] = "/Engine/Private/RayTracing/RayDecalPrepare.rsf";
inline constexpr char SurfaceVisualizeSource[] =
    "/Engine/Private/RayTracing/RaySurfaceVisualize.rsf";
inline constexpr char ShadowTraceSource[] = "/Engine/Private/RayTracing/RayShadowTrace.rsf";
inline constexpr char ShadowSurfaceErrorSource[] =
    "/Engine/Private/RayTracing/RayShadowSurfaceError.rsf";
inline constexpr char ShadowSurfaceSource[] = "/Engine/Private/RayTracing/RayShadowSurface.rsf";
inline constexpr char ShadowPrepareSource[] = "/Engine/Private/RayTracing/RayShadowPrepare.rsf";
inline constexpr char ShadowFilterSource[] = "/Engine/Private/RayTracing/RayShadowFilter.rsf";
inline constexpr char ShadowTemporalSource[] = "/Engine/Private/RayTracing/RayShadowTemporal.rsf";
inline constexpr char ShadowResolveSource[] = "/Engine/Private/RayTracing/RayShadowResolve.rsf";

inline constexpr shader::ShaderParameterLayout TriangleBuildLayouts[] = {
    shader::ShaderParameterLayoutOf<RayTriangleBuildParameters>(),
    shader::ShaderParameterLayoutOf<RayTriangleBuildConstants>()};
inline constexpr shader::ShaderParameterLayout InstanceFillLayouts[] = {
    shader::ShaderParameterLayoutOf<RayInstanceFillParameters>(),
    shader::ShaderParameterLayoutOf<RayInstanceFillConstants>()};
inline constexpr shader::ShaderParameterLayout TraceSampleLayouts[] = {
    shader::ShaderParameterLayoutOf<RaySceneTraceSampleParameters>(),
    shader::ShaderParameterLayoutOf<RaySceneTraceSampleConstants>()};
inline constexpr shader::ShaderParameterLayout VisualizeLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<RaySceneVisualizeParameters>(),
    shader::ShaderParameterLayoutOf<RaySceneVisualizeConstants>()};
inline constexpr shader::ShaderParameterLayout HitGatherLayouts[] = {
    shader::ShaderParameterLayoutOf<RayHitGatherParameters>(),
    shader::ShaderParameterLayoutOf<RayHitGatherConstants>()};
inline constexpr shader::ShaderParameterLayout DecalPrepareLayouts[] = {
    shader::ShaderParameterLayoutOf<RayDecalPrepareParameters>(),
    shader::ShaderParameterLayoutOf<RayDecalPrepareConstants>()};
inline constexpr shader::ShaderParameterLayout SurfaceVisualizeLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<RaySurfaceVisualizeParameters>(),
    shader::ShaderParameterLayoutOf<RaySceneVisualizeConstants>()};
inline constexpr shader::ShaderParameterLayout ShadowTraceLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<RayShadowTraceParameters>(),
    shader::ShaderParameterLayoutOf<RayShadowTraceConstants>()};
inline constexpr shader::ShaderParameterLayout ShadowSurfaceErrorLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<RayShadowSurfaceErrorParameters>()};
inline constexpr shader::ShaderParameterLayout ShadowSurfaceLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<RayShadowSurfaceParameters>()};
inline constexpr shader::ShaderParameterLayout ShadowPrepareLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<RayShadowPrepareParameters>(),
    shader::ShaderParameterLayoutOf<RayShadowDenoiseConstants>()};
inline constexpr shader::ShaderParameterLayout ShadowFilterLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<RayShadowFilterParameters>(),
    shader::ShaderParameterLayoutOf<RayShadowDenoiseConstants>()};
inline constexpr shader::ShaderParameterLayout ShadowTemporalLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<RayShadowTemporalParameters>(),
    shader::ShaderParameterLayoutOf<RayShadowDenoiseConstants>()};
inline constexpr shader::ShaderParameterLayout ShadowResolveLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<RayShadowResolveParameters>(),
    shader::ShaderParameterLayoutOf<RayShadowDenoiseConstants>()};

constexpr shader::ShaderTypeDesc
MakeType(shader::ShaderTypeName name, StringView source,
         Span<const shader::ShaderParameterLayout> layouts) noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        name, source, name.name, shader::ShaderStageCompute, shader::ShaderTypeOwner::Engine);
    desc.parameterLayouts = layouts;
    // 장면을 만드는 CS, 히트를 모으는 CS, 그림자의 잡음을 없애는 CS는 광선을 쏘지 않지만, 장면을
    // 읽을 수 있는 형식에만 있으면 된다.
    desc.requiredFeatures = shader::ShaderFeatureCompute | shader::ShaderFeatureRayQuery;
    return desc;
}

// Polyte의 자원을 읽는 CS다. Polyte를 쿠킹하는 backend에만 넣는다.
constexpr shader::ShaderTypeDesc
MakePolyteType(shader::ShaderTypeName name, StringView source,
               Span<const shader::ShaderParameterLayout> layouts) noexcept {
    shader::ShaderTypeDesc desc = MakeType(name, source, layouts);
    desc.shouldCompile = &polyte::ShouldCompile;
    return desc;
}

inline constexpr shader::ShaderTypeDesc TriangleBuildComputeDesc =
    MakeType(RayTriangleBuildComputeType, TriangleBuildSource, TriangleBuildLayouts);
inline constexpr shader::ShaderTypeDesc InstanceFillComputeDesc =
    MakeType(RayInstanceFillComputeType, InstanceFillSource, InstanceFillLayouts);
inline constexpr shader::ShaderTypeDesc TraceSampleComputeDesc = shader::CreatedOnUse(
    MakeType(RaySceneTraceSampleComputeType, TraceSampleSource, TraceSampleLayouts));
inline constexpr shader::ShaderTypeDesc VisualizeComputeDesc =
    shader::CreatedOnUse(MakeType(RaySceneVisualizeComputeType, VisualizeSource, VisualizeLayouts));
inline constexpr shader::ShaderTypeDesc HitCountComputeDesc =
    MakeType(RayHitCountComputeType, HitGatherSource, HitGatherLayouts);
inline constexpr shader::ShaderTypeDesc HitPlaceComputeDesc =
    MakeType(RayHitPlaceComputeType, HitGatherSource, HitGatherLayouts);
inline constexpr shader::ShaderTypeDesc HitListComputeDesc =
    MakeType(RayHitListComputeType, HitGatherSource, HitGatherLayouts);
inline constexpr shader::ShaderTypeDesc DecalPrepareComputeDesc =
    MakeType(RayDecalPrepareComputeType, DecalPrepareSource, DecalPrepareLayouts);
inline constexpr shader::ShaderTypeDesc HitTraceViewComputeDesc =
    MakeType(RayHitTraceViewComputeType, SurfaceVisualizeSource, SurfaceVisualizeLayouts);
inline constexpr shader::ShaderTypeDesc SurfaceVisualizeComputeDesc = shader::CreatedOnUse(
    MakeType(RaySurfaceVisualizeComputeType, SurfaceVisualizeSource, SurfaceVisualizeLayouts));
inline constexpr shader::ShaderTypeDesc ShadowTraceComputeDesc =
    MakeType(RayShadowTraceComputeType, ShadowTraceSource, ShadowTraceLayouts);
inline constexpr shader::ShaderTypeDesc ShadowSurfaceErrorComputeDesc =
    shader::CreatedOnUse(MakePolyteType(RayShadowSurfaceErrorComputeType, ShadowSurfaceErrorSource,
                                        ShadowSurfaceErrorLayouts));
inline constexpr shader::ShaderTypeDesc ShadowSurfaceComputeDesc =
    MakeType(RayShadowSurfaceComputeType, ShadowSurfaceSource, ShadowSurfaceLayouts);
inline constexpr shader::ShaderTypeDesc ShadowPrepareComputeDesc =
    MakeType(RayShadowPrepareComputeType, ShadowPrepareSource, ShadowPrepareLayouts);
inline constexpr shader::ShaderTypeDesc ShadowFilterComputeDesc =
    MakeType(RayShadowFilterComputeType, ShadowFilterSource, ShadowFilterLayouts);
inline constexpr shader::ShaderTypeDesc ShadowTemporalComputeDesc =
    MakeType(RayShadowTemporalComputeType, ShadowTemporalSource, ShadowTemporalLayouts);
inline constexpr shader::ShaderTypeDesc ShadowResolveComputeDesc =
    MakeType(RayShadowResolveComputeType, ShadowResolveSource, ShadowResolveLayouts);

} // namespace rocks::render::ray_scene
