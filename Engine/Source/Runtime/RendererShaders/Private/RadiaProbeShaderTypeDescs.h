#pragma once

#include <RendererShaders/RadiaProbeShaderParameters.h>
#include <RendererShaders/RadiaProbeShaderParameters.shaderparams.h>
#include <RendererShaders/RadiaRayTraceShaderParameters.h>
#include <RendererShaders/RadiaRayTraceShaderParameters.shaderparams.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <ShaderCore/ShaderFormatTypes.h>
#include <ShaderCore/ShaderParameterLayout.h>
#include <ShaderCore/ShaderPermutation.h>
#include <ShaderCore/ShaderType.h>

#include "RadiaShaderTypeDescs.h"

// Radia 화면 probe의 엔진 셰이더 타입 desc다(Docs/Design/Renderer 37.5m절).
// RendererShaderTypes.cpp만 include해 타입 목록에 넣는다.
namespace rocks::render::radia {

inline constexpr shader::ShaderParameterLayout ProbeLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<RadiaProbeParameters>(),
    shader::ShaderParameterLayoutOf<RadiaProbeConstants>()};
// 광선을 추적하는 둘은 하늘도 읽는다.
inline constexpr shader::ShaderParameterLayout ProbeTraceLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<SkyLightConstants>(),
    shader::ShaderParameterLayoutOf<RadiaProbeParameters>(),
    shader::ShaderParameterLayoutOf<RadiaProbeConstants>()};
// 거리장 대신 광선 추적 장면을 읽는 둘이다.
inline constexpr shader::ShaderParameterLayout RayTraceLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<SkyLightConstants>(),
    shader::ShaderParameterLayoutOf<RadiaRayTraceParameters>(),
    shader::ShaderParameterLayoutOf<RadiaProbeConstants>()};
inline constexpr shader::ShaderPermutationDimension ProbePlaceDimensions[] = {
    shader::ShaderPermutationDimension::Bool(RadiaProbeExtraDimension)};

constexpr shader::ShaderTypeDesc MakeProbePlaceType() noexcept {
    shader::ShaderTypeDesc desc =
        MakeType(RadiaProbePlaceComputeType, "/Engine/Private/Radia/RadiaProbePlace.rsf",
                 shader::ShaderStageCompute, ProbeLayouts);
    desc.permutation.dimensions = ProbePlaceDimensions;
    return desc;
}

inline constexpr shader::ShaderTypeDesc ProbePlaceComputeDesc = MakeProbePlaceType();
inline constexpr shader::ShaderTypeDesc ProbeAdaptiveComputeDesc =
    MakeType(RadiaProbeAdaptiveComputeType, "/Engine/Private/Radia/RadiaProbeAdaptive.rsf",
             shader::ShaderStageCompute, ProbeLayouts);
inline constexpr shader::ShaderTypeDesc ProbeArgumentsComputeDesc =
    MakeType(RadiaProbeArgumentsComputeType, "/Engine/Private/Radia/RadiaProbeArguments.rsf",
             shader::ShaderStageCompute, ProbeLayouts);
inline constexpr shader::ShaderTypeDesc ProbeRaysComputeDesc =
    MakeType(RadiaProbeRaysComputeType, "/Engine/Private/Radia/RadiaProbeRays.rsf",
             shader::ShaderStageCompute, ProbeLayouts);
inline constexpr shader::ShaderTypeDesc ProbeScreenTraceComputeDesc =
    MakeType(RadiaProbeScreenTraceComputeType, "/Engine/Private/Radia/RadiaProbeScreenTrace.rsf",
             shader::ShaderStageCompute, ProbeTraceLayouts);
inline constexpr shader::ShaderTypeDesc ProbeCompactComputeDesc =
    MakeType(RadiaProbeCompactComputeType, "/Engine/Private/Radia/RadiaProbeCompact.rsf",
             shader::ShaderStageCompute, ProbeLayouts);
inline constexpr shader::ShaderTypeDesc ProbeFieldTraceComputeDesc =
    MakeType(RadiaProbeFieldTraceComputeType, "/Engine/Private/Radia/RadiaProbeFieldTrace.rsf",
             shader::ShaderStageCompute, ProbeTraceLayouts);

constexpr shader::ShaderTypeDesc MakeRayTraceType(shader::ShaderTypeName name,
                                                  StringView source) noexcept {
    shader::ShaderTypeDesc desc =
        MakeType(name, source, shader::ShaderStageCompute, RayTraceLayouts);
    desc.requiredFeatures |= shader::ShaderFeatureRayQuery;
    return desc;
}

inline constexpr shader::ShaderTypeDesc ProbeRayTraceComputeDesc =
    MakeRayTraceType(RadiaProbeRayTraceComputeType, "/Engine/Private/Radia/RadiaProbeRayTrace.rsf");
inline constexpr shader::ShaderTypeDesc ReflectionRayTraceComputeDesc = MakeRayTraceType(
    RadiaReflectionRayTraceComputeType, "/Engine/Private/Radia/RadiaReflectionRayTrace.rsf");

inline constexpr shader::ShaderTypeDesc ProbeCompositeComputeDesc =
    MakeType(RadiaProbeCompositeComputeType, "/Engine/Private/Radia/RadiaProbeComposite.rsf",
             shader::ShaderStageCompute, ProbeLayouts);
inline constexpr shader::ShaderTypeDesc ProbeFilterComputeDesc =
    MakeType(RadiaProbeFilterComputeType, "/Engine/Private/Radia/RadiaProbeFilter.rsf",
             shader::ShaderStageCompute, ProbeLayouts);
inline constexpr shader::ShaderTypeDesc ProbeIrradianceComputeDesc =
    MakeType(RadiaProbeIrradianceComputeType, "/Engine/Private/Radia/RadiaProbeIrradiance.rsf",
             shader::ShaderStageCompute, ProbeLayouts);

inline constexpr shader::ShaderTypeDesc ProbeRoughComputeDesc =
    MakeType(RadiaProbeRoughComputeType, "/Engine/Private/Radia/RadiaProbeRough.rsf",
             shader::ShaderStageCompute, ProbeLayouts);

inline constexpr shader::ShaderTypeDesc ProbeIntegrateComputeDesc =
    MakeType(RadiaProbeIntegrateComputeType, "/Engine/Private/Radia/RadiaProbeIntegrate.rsf",
             shader::ShaderStageCompute, ProbeLayouts);
inline constexpr shader::ShaderTypeDesc GatherTemporalComputeDesc =
    MakeType(RadiaGatherTemporalComputeType, "/Engine/Private/Radia/RadiaGatherTemporal.rsf",
             shader::ShaderStageCompute, ProbeLayouts);
inline constexpr shader::ShaderTypeDesc ShortRangeOcclusionComputeDesc = MakeType(
    RadiaShortRangeOcclusionComputeType, "/Engine/Private/Radia/RadiaShortRangeOcclusion.rsf",
    shader::ShaderStageCompute, ProbeLayouts);

inline constexpr shader::ShaderTypeDesc ReflectionTilesComputeDesc =
    MakeType(RadiaReflectionTilesComputeType, "/Engine/Private/Radia/RadiaReflectionTiles.rsf",
             shader::ShaderStageCompute, ProbeLayouts);
inline constexpr shader::ShaderTypeDesc ReflectionRaysComputeDesc =
    MakeType(RadiaReflectionRaysComputeType, "/Engine/Private/Radia/RadiaReflectionRays.rsf",
             shader::ShaderStageCompute, ProbeLayouts);
inline constexpr shader::ShaderTypeDesc ReflectionScreenTraceComputeDesc = MakeType(
    RadiaReflectionScreenTraceComputeType, "/Engine/Private/Radia/RadiaReflectionScreenTrace.rsf",
    shader::ShaderStageCompute, ProbeTraceLayouts);
inline constexpr shader::ShaderTypeDesc ReflectionCompactComputeDesc =
    MakeType(RadiaReflectionCompactComputeType, "/Engine/Private/Radia/RadiaReflectionCompact.rsf",
             shader::ShaderStageCompute, ProbeLayouts);
inline constexpr shader::ShaderTypeDesc ReflectionFieldTraceComputeDesc = MakeType(
    RadiaReflectionFieldTraceComputeType, "/Engine/Private/Radia/RadiaReflectionFieldTrace.rsf",
    shader::ShaderStageCompute, ProbeTraceLayouts);
inline constexpr shader::ShaderTypeDesc ReflectionResolveComputeDesc =
    MakeType(RadiaReflectionResolveComputeType, "/Engine/Private/Radia/RadiaReflectionResolve.rsf",
             shader::ShaderStageCompute, ProbeLayouts);
inline constexpr shader::ShaderTypeDesc ReflectionTemporalComputeDesc = MakeType(
    RadiaReflectionTemporalComputeType, "/Engine/Private/Radia/RadiaReflectionTemporal.rsf",
    shader::ShaderStageCompute, ProbeLayouts);
inline constexpr shader::ShaderTypeDesc ReflectionSpatialComputeDesc =
    MakeType(RadiaReflectionSpatialComputeType, "/Engine/Private/Radia/RadiaReflectionSpatial.rsf",
             shader::ShaderStageCompute, ProbeLayouts);

} // namespace rocks::render::radia
