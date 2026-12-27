#pragma once

#include <RendererShaders/RadiaTranslucencyShaderParameters.h>
#include <RendererShaders/RadiaTranslucencyShaderParameters.shaderparams.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <ShaderCore/ShaderParameterLayout.h>
#include <ShaderCore/ShaderType.h>

#include "RadiaShaderTypeDescs.h"

// 반투명 간접광 볼륨의 엔진 셰이더 타입 desc다(Docs/Design/Renderer 37.5p절).
// RendererShaderTypes.cpp만 include해 타입 목록에 넣는다.
namespace rocks::render::radia {

inline constexpr shader::ShaderParameterLayout TranslucencyLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<SkyLightConstants>(),
    shader::ShaderParameterLayoutOf<RadiaTranslucencyParameters>(),
    shader::ShaderParameterLayoutOf<RadiaTranslucencyConstants>()};

constexpr shader::ShaderTypeDesc MakeTranslucencyType(const shader::ShaderTypeName& type,
                                                      const char* path) noexcept {
    return MakeType(type, path, shader::ShaderStageCompute, TranslucencyLayouts);
}

inline constexpr shader::ShaderTypeDesc TranslucencyMarkComputeDesc = MakeTranslucencyType(
    RadiaTranslucencyMarkComputeType, "/Engine/Private/Radia/RadiaTranslucencyMark.rsf");
inline constexpr shader::ShaderTypeDesc TranslucencyTraceComputeDesc = MakeTranslucencyType(
    RadiaTranslucencyTraceComputeType, "/Engine/Private/Radia/RadiaTranslucencyTrace.rsf");
inline constexpr shader::ShaderTypeDesc TranslucencyRayTraceComputeDesc =
    MakeRayType(RadiaTranslucencyRayTraceComputeType,
                "/Engine/Private/Radia/RadiaTranslucencyRayTrace.rsf", TranslucencyLayouts);
inline constexpr shader::ShaderTypeDesc TranslucencyFilterComputeDesc = MakeTranslucencyType(
    RadiaTranslucencyFilterComputeType, "/Engine/Private/Radia/RadiaTranslucencyFilter.rsf");
inline constexpr shader::ShaderTypeDesc TranslucencyTemporalComputeDesc = MakeTranslucencyType(
    RadiaTranslucencyTemporalComputeType, "/Engine/Private/Radia/RadiaTranslucencyTemporal.rsf");
inline constexpr shader::ShaderTypeDesc TranslucencyPackComputeDesc = MakeTranslucencyType(
    RadiaTranslucencyPackComputeType, "/Engine/Private/Radia/RadiaTranslucencyPack.rsf");

} // namespace rocks::render::radia
