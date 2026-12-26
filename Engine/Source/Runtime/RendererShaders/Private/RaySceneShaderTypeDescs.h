#pragma once

#include <RendererShaders/RaySceneShaderParameters.h>
#include <RendererShaders/RaySceneShaderParameters.shaderparams.h>
#include <RendererShaders/RaySceneShaderTypes.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <ShaderCore/ShaderFormatTypes.h>
#include <ShaderCore/ShaderParameterLayout.h>
#include <ShaderCore/ShaderType.h>

// 광선 추적 장면의 엔진 셰이더 타입 desc다(Docs/Design/RayScene 4장). RendererShaderTypes.cpp만
// include해 타입 목록에 넣는다(desc는 공개 헤더에 두지 않는다 — 셰이더 시스템 SSD2).
namespace rocks::render::ray_scene {

inline constexpr char TriangleBuildSource[] = "/Engine/Private/RayTracing/RayTriangleBuild.rsf";
inline constexpr char InstanceFillSource[] = "/Engine/Private/RayTracing/RayInstanceFill.rsf";
inline constexpr char TraceSampleSource[] = "/Engine/Private/RayTracing/RaySceneTraceSample.rsf";
inline constexpr char VisualizeSource[] = "/Engine/Private/RayTracing/RaySceneVisualize.rsf";
inline constexpr char ShadowTraceSource[] = "/Engine/Private/RayTracing/RayShadowTrace.rsf";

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
inline constexpr shader::ShaderParameterLayout ShadowTraceLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<RayShadowTraceParameters>(),
    shader::ShaderParameterLayoutOf<RayShadowTraceConstants>()};

constexpr shader::ShaderTypeDesc
MakeType(shader::ShaderTypeName name, StringView source,
         Span<const shader::ShaderParameterLayout> layouts) noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        name, source, name.name, shader::ShaderStageCompute, shader::ShaderTypeOwner::Engine);
    desc.parameterLayouts = layouts;
    // 만드는 CS는 광선을 쏘지 않지만 장면을 읽을 수 있는 형식에만 있으면 된다.
    desc.requiredFeatures = shader::ShaderFeatureCompute | shader::ShaderFeatureRayQuery;
    return desc;
}

inline constexpr shader::ShaderTypeDesc TriangleBuildComputeDesc =
    MakeType(RayTriangleBuildComputeType, TriangleBuildSource, TriangleBuildLayouts);
inline constexpr shader::ShaderTypeDesc InstanceFillComputeDesc =
    MakeType(RayInstanceFillComputeType, InstanceFillSource, InstanceFillLayouts);
inline constexpr shader::ShaderTypeDesc TraceSampleComputeDesc =
    MakeType(RaySceneTraceSampleComputeType, TraceSampleSource, TraceSampleLayouts);
inline constexpr shader::ShaderTypeDesc VisualizeComputeDesc =
    MakeType(RaySceneVisualizeComputeType, VisualizeSource, VisualizeLayouts);
inline constexpr shader::ShaderTypeDesc ShadowTraceComputeDesc =
    MakeType(RayShadowTraceComputeType, ShadowTraceSource, ShadowTraceLayouts);

} // namespace rocks::render::ray_scene
