#pragma once

#include <RendererShaders/RadiaWorldProbeShaderParameters.h>
#include <RendererShaders/RadiaWorldProbeShaderParameters.shaderparams.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <ShaderCore/ShaderParameterLayout.h>
#include <ShaderCore/ShaderType.h>

#include "RadiaShaderTypeDescs.h"

// Radia world probe 캐시의 엔진 셰이더 타입 desc다(Docs/Design/Renderer 37.5n절).
// RendererShaderTypes.cpp만 include해 타입 목록에 넣는다.
namespace rocks::render::radia {

inline constexpr shader::ShaderParameterLayout WorldProbeLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<SkyLightConstants>(),
    shader::ShaderParameterLayoutOf<RadiaWorldProbeParameters>(),
    shader::ShaderParameterLayoutOf<RadiaWorldProbeConstants>()};

constexpr shader::ShaderTypeDesc MakeWorldProbeType(const shader::ShaderTypeName& type,
                                                    const char* path) noexcept {
    return MakeType(type, path, shader::ShaderStageCompute, WorldProbeLayouts);
}

inline constexpr shader::ShaderTypeDesc WorldProbeMarkComputeDesc = MakeWorldProbeType(
    RadiaWorldProbeMarkComputeType, "/Engine/Private/Radia/RadiaWorldProbeMark.rsf");
inline constexpr shader::ShaderTypeDesc WorldProbeReuseComputeDesc = MakeWorldProbeType(
    RadiaWorldProbeReuseComputeType, "/Engine/Private/Radia/RadiaWorldProbeReuse.rsf");
inline constexpr shader::ShaderTypeDesc WorldProbeAllocateComputeDesc = MakeWorldProbeType(
    RadiaWorldProbeAllocateComputeType, "/Engine/Private/Radia/RadiaWorldProbeAllocate.rsf");
inline constexpr shader::ShaderTypeDesc WorldProbeSettleComputeDesc = MakeWorldProbeType(
    RadiaWorldProbeSettleComputeType, "/Engine/Private/Radia/RadiaWorldProbeSettle.rsf");
inline constexpr shader::ShaderTypeDesc WorldProbeRankComputeDesc = MakeWorldProbeType(
    RadiaWorldProbeRankComputeType, "/Engine/Private/Radia/RadiaWorldProbeRank.rsf");
inline constexpr shader::ShaderTypeDesc WorldProbeBudgetComputeDesc = MakeWorldProbeType(
    RadiaWorldProbeBudgetComputeType, "/Engine/Private/Radia/RadiaWorldProbeBudget.rsf");
inline constexpr shader::ShaderTypeDesc WorldProbeSelectComputeDesc = MakeWorldProbeType(
    RadiaWorldProbeSelectComputeType, "/Engine/Private/Radia/RadiaWorldProbeSelect.rsf");
inline constexpr shader::ShaderTypeDesc WorldProbeTraceComputeDesc = MakeWorldProbeType(
    RadiaWorldProbeTraceComputeType, "/Engine/Private/Radia/RadiaWorldProbeTrace.rsf");
inline constexpr shader::ShaderTypeDesc WorldProbeRayTraceComputeDesc =
    MakeStagedRayType(RadiaWorldProbeRayTraceComputeType,
                      "/Engine/Private/Radia/RadiaWorldProbeRayTrace.rsf", WorldProbeLayouts);
inline constexpr shader::ShaderTypeDesc WorldProbeFilterComputeDesc = MakeWorldProbeType(
    RadiaWorldProbeFilterComputeType, "/Engine/Private/Radia/RadiaWorldProbeFilter.rsf");

} // namespace rocks::render::radia
