#pragma once

#include <RendererShaders/PathTracingShaderParameters.h>
#include <RendererShaders/PathTracingShaderParameters.shaderparams.h>
#include <RendererShaders/PathTracingShaderTypes.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <ShaderCore/ShaderFormatTypes.h>
#include <ShaderCore/ShaderParameterLayout.h>
#include <ShaderCore/ShaderType.h>

// 경로 추적의 엔진 셰이더 타입 desc다(Docs/Design/RayScene 10장). RendererShaderTypes.cpp만
// include해 타입 목록에 넣는다(desc는 공개 헤더에 두지 않는다 — 셰이더 시스템 SSD2).
namespace rocks::render::path_tracing {

inline constexpr shader::ShaderParameterLayout SampleLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<PathTracingParameters>(),
    shader::ShaderParameterLayoutOf<PathTracingConstants>()};
// 빗나간 광선이 하늘을 읽는다.
inline constexpr shader::ShaderParameterLayout TraceLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<SkyLightConstants>(),
    shader::ShaderParameterLayoutOf<PathTracingParameters>(),
    shader::ShaderParameterLayoutOf<PathTracingConstants>()};
inline constexpr shader::ShaderParameterLayout ShadeLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<SkyLightConstants>(),
    shader::ShaderParameterLayoutOf<CloudShadowSamplingConstants>(),
    shader::ShaderParameterLayoutOf<PathTracingParameters>(),
    shader::ShaderParameterLayoutOf<PathTracingConstants>()};
// 광원에 드리운 구름의 그림자를 읽는다.
inline constexpr shader::ShaderParameterLayout SegmentLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<CloudShadowSamplingConstants>(),
    shader::ShaderParameterLayoutOf<PathTracingParameters>(),
    shader::ShaderParameterLayoutOf<PathTracingConstants>()};
inline constexpr shader::ShaderParameterLayout SkyTableLayouts[] = {
    shader::ShaderParameterLayoutOf<SkyLightConstants>(),
    shader::ShaderParameterLayoutOf<PathTracingParameters>(),
    shader::ShaderParameterLayoutOf<PathTracingConstants>()};
inline constexpr shader::ShaderParameterLayout StatsReduceLayouts[] = {
    shader::ShaderParameterLayoutOf<PathTracingParameters>(),
    shader::ShaderParameterLayoutOf<PathTracingConstants>()};
inline constexpr shader::ShaderParameterLayout CompositeLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<SkyAtmosphereConstants>(),
    shader::ShaderParameterLayoutOf<PathTracingCompositeParameters>()};

constexpr shader::ShaderTypeDesc
MakeType(shader::ShaderTypeName name, StringView source, uint32 stage,
         Span<const shader::ShaderParameterLayout> layouts) noexcept {
    shader::ShaderTypeDesc desc =
        shader::MakeShaderTypeDesc(name, source, name.name, stage, shader::ShaderTypeOwner::Engine);
    desc.parameterLayouts = layouts;
    // 광선을 쏘지 않는 것도 경로 추적을 할 수 있는 형식에만 있으면 된다.
    desc.requiredFeatures = shader::ShaderFeatureCompute | shader::ShaderFeatureRayQuery;
    return desc;
}

inline constexpr shader::ShaderTypeDesc CameraRaysComputeDesc = MakeType(
    PathTracingCameraRaysComputeType, "/Engine/Private/PathTracing/PathTracingCameraRays.rsf",
    shader::ShaderStageCompute, SampleLayouts);
inline constexpr shader::ShaderTypeDesc TraceComputeDesc =
    MakeType(PathTracingTraceComputeType, "/Engine/Private/PathTracing/PathTracingTrace.rsf",
             shader::ShaderStageCompute, TraceLayouts);
inline constexpr shader::ShaderTypeDesc ShadeComputeDesc =
    MakeType(PathTracingShadeComputeType, "/Engine/Private/PathTracing/PathTracingShade.rsf",
             shader::ShaderStageCompute, ShadeLayouts);
inline constexpr shader::ShaderTypeDesc SegmentLightsComputeDesc = MakeType(
    PathTracingSegmentLightsComputeType, "/Engine/Private/PathTracing/PathTracingSegmentLights.rsf",
    shader::ShaderStageCompute, SegmentLayouts);
inline constexpr shader::ShaderTypeDesc SubsurfaceComputeDesc = MakeType(
    PathTracingSubsurfaceComputeType, "/Engine/Private/PathTracing/PathTracingSubsurface.rsf",
    shader::ShaderStageCompute, SampleLayouts);
inline constexpr shader::ShaderTypeDesc AccumulateComputeDesc = MakeType(
    PathTracingAccumulateComputeType, "/Engine/Private/PathTracing/PathTracingAccumulate.rsf",
    shader::ShaderStageCompute, SampleLayouts);
inline constexpr char StartMediumSource[] =
    "/Engine/Private/PathTracing/PathTracingStartMedium.rsf";
inline constexpr shader::ShaderTypeDesc StartMediumTraceComputeDesc =
    MakeType(PathTracingStartMediumTraceComputeType, StartMediumSource, shader::ShaderStageCompute,
             SampleLayouts);
inline constexpr shader::ShaderTypeDesc StartMediumGatherComputeDesc =
    MakeType(PathTracingStartMediumGatherComputeType, StartMediumSource, shader::ShaderStageCompute,
             SampleLayouts);
inline constexpr shader::ShaderTypeDesc SkyTableComputeDesc =
    MakeType(PathTracingSkyTableComputeType, "/Engine/Private/PathTracing/PathTracingSkyTable.rsf",
             shader::ShaderStageCompute, SkyTableLayouts);
inline constexpr shader::ShaderTypeDesc StatsReduceComputeDesc = MakeType(
    PathTracingStatsReduceComputeType, "/Engine/Private/PathTracing/PathTracingStatsReduce.rsf",
    shader::ShaderStageCompute, StatsReduceLayouts);
inline constexpr shader::ShaderTypeDesc CompositePixelDesc =
    MakeType(PathTracingCompositePixelType, "/Engine/Private/PathTracing/PathTracingComposite.rsf",
             shader::ShaderStagePixel, CompositeLayouts);

} // namespace rocks::render::path_tracing
