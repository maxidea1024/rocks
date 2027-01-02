#pragma once

#include <RenderBase/UtilityShaderTypes.h>
#include <RendererShaders/DistanceFieldTraceShaderParameters.h>
#include <RendererShaders/DistanceFieldTraceShaderParameters.shaderparams.h>
#include <RendererShaders/DistanceFieldTraceShaderTypes.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <ShaderCore/ShaderFormatTypes.h>
#include <ShaderCore/ShaderParameterLayout.h>
#include <ShaderCore/ShaderType.h>

// 거리장 추적 엔진 셰이더 타입 desc다(Docs/Design/Renderer 37.5d절 RD2c). RendererShaderTypes.cpp만
// include해 타입 목록에 넣는다(desc는 공개 헤더에 두지 않는다 — 셰이더 시스템 SSD2).
namespace rocks::render::distance_field_trace {

inline constexpr char TraceSampleSource[] =
    "/Engine/Private/DistanceField/DistanceFieldTraceSample.rsf";
inline constexpr char GlobalTraceSampleSource[] =
    "/Engine/Private/DistanceField/GlobalDistanceFieldTraceSample.rsf";
inline constexpr char VisualizeGlobalSource[] =
    "/Engine/Private/DistanceField/DistanceFieldVisualizeGlobal.rsf";
inline constexpr char VisualizeMeshSource[] =
    "/Engine/Private/DistanceField/DistanceFieldVisualizeMesh.rsf";
inline constexpr char VisualizeApplySource[] =
    "/Engine/Private/DistanceField/DistanceFieldVisualizeApply.rsf";

inline constexpr shader::ShaderParameterLayout TraceSampleLayouts[] = {
    shader::ShaderParameterLayoutOf<DistanceFieldTraceSampleParameters>(),
    shader::ShaderParameterLayoutOf<DistanceFieldSampleConstants>()};
inline constexpr shader::ShaderParameterLayout GlobalTraceSampleLayouts[] = {
    shader::ShaderParameterLayoutOf<GlobalDistanceFieldTraceSampleParameters>(),
    shader::ShaderParameterLayoutOf<GlobalDistanceFieldSampleConstants>()};
inline constexpr shader::ShaderParameterLayout VisualizeGlobalLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<SceneConstants>(),
    shader::ShaderParameterLayoutOf<SkyLightConstants>(),
    shader::ShaderParameterLayoutOf<DistanceFieldVisualizeGlobalParameters>(),
    shader::ShaderParameterLayoutOf<DistanceFieldVisualizeConstants>()};
inline constexpr shader::ShaderParameterLayout VisualizeMeshLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<SceneConstants>(),
    shader::ShaderParameterLayoutOf<SkyLightConstants>(),
    shader::ShaderParameterLayoutOf<DistanceFieldVisualizeMeshParameters>(),
    shader::ShaderParameterLayoutOf<DistanceFieldVisualizeConstants>()};
inline constexpr shader::ShaderParameterLayout VisualizeApplyLayouts[] = {
    shader::ShaderParameterLayoutOf<DistanceFieldVisualizeApplyParameters>(),
    shader::ShaderParameterLayoutOf<DistanceFieldVisualizeApplyConstants>()};

// OpenGL에는 거리장이 없다(RDD16).
inline bool ShouldCompile(shader::VertexInputTypeId, uint32,
                          const shader::ShaderFormatFacts& format) noexcept {
    return format.backend != shader::ShaderBackend::OpenGL;
}

constexpr shader::ShaderTypeDesc
MakeType(shader::ShaderTypeName name, StringView source, uint32 stage,
         Span<const shader::ShaderParameterLayout> layouts) noexcept {
    shader::ShaderTypeDesc desc =
        shader::MakeShaderTypeDesc(name, source, name.name, stage, shader::ShaderTypeOwner::Engine);
    desc.parameterLayouts = layouts;
    desc.shouldCompile = &ShouldCompile;
    if (stage == shader::ShaderStageCompute) {
        desc.requiredFeatures = shader::ShaderFeatureCompute;
    }

    return desc;
}

inline constexpr shader::ShaderTypeDesc TraceSampleComputeDesc =
    shader::CreatedOnUse(MakeType(DistanceFieldTraceSampleComputeType, TraceSampleSource,
                                  shader::ShaderStageCompute, TraceSampleLayouts));
inline constexpr shader::ShaderTypeDesc GlobalTraceSampleComputeDesc = shader::CreatedOnUse(
    MakeType(GlobalDistanceFieldTraceSampleComputeType, GlobalTraceSampleSource,
             shader::ShaderStageCompute, GlobalTraceSampleLayouts));
inline constexpr shader::ShaderTypeDesc VisualizeGlobalComputeDesc =
    shader::CreatedOnUse(MakeType(DistanceFieldVisualizeGlobalComputeType, VisualizeGlobalSource,
                                  shader::ShaderStageCompute, VisualizeGlobalLayouts));
inline constexpr shader::ShaderTypeDesc VisualizeMeshComputeDesc =
    shader::CreatedOnUse(MakeType(DistanceFieldVisualizeMeshComputeType, VisualizeMeshSource,
                                  shader::ShaderStageCompute, VisualizeMeshLayouts));
inline constexpr shader::ShaderTypeDesc VisualizeApplyPixelDesc =
    MakeType(DistanceFieldVisualizeApplyPixelType, VisualizeApplySource, shader::ShaderStagePixel,
             VisualizeApplyLayouts);

} // namespace rocks::render::distance_field_trace
