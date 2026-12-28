#pragma once

#include <RendererShaders/GlobalDistanceFieldTerrainShaderParameters.h>
#include <RendererShaders/GlobalDistanceFieldTerrainShaderParameters.shaderparams.h>
#include <RendererShaders/GlobalDistanceFieldTerrainShaderTypes.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <ShaderCore/ShaderFormatTypes.h>
#include <ShaderCore/ShaderParameterLayout.h>
#include <ShaderCore/ShaderType.h>

// 지형을 전역 거리장에 합치는 엔진 셰이더 타입 desc다(Docs/Design/Renderer 37.5s절 3.2).
// RendererShaderTypes.cpp만 include해 타입 목록에 넣는다(desc는 공개 헤더에 두지 않는다 — 셰이더
// 시스템 SSD2).
namespace rocks::render::global_field_terrain {

inline constexpr char PagesSource[] =
    "/Engine/Private/DistanceField/GlobalDistanceFieldTerrainPages.rsf";
inline constexpr char CompositeSource[] =
    "/Engine/Private/DistanceField/GlobalDistanceFieldTerrainComposite.rsf";
inline constexpr char ObjectsSource[] =
    "/Engine/Private/DistanceField/GlobalDistanceFieldTerrainObjects.rsf";

inline constexpr shader::ShaderParameterLayout PagesLayouts[] = {
    shader::ShaderParameterLayoutOf<GlobalDistanceFieldTerrainPagesParameters>(),
    shader::ShaderParameterLayoutOf<GlobalDistanceFieldUpdateConstants>()};
inline constexpr shader::ShaderParameterLayout CompositeLayouts[] = {
    shader::ShaderParameterLayoutOf<GlobalDistanceFieldTerrainCompositeParameters>(),
    shader::ShaderParameterLayoutOf<GlobalDistanceFieldUpdateConstants>()};
inline constexpr shader::ShaderParameterLayout ObjectsLayouts[] = {
    shader::ShaderParameterLayoutOf<GlobalDistanceFieldTerrainObjectsParameters>(),
    shader::ShaderParameterLayoutOf<GlobalDistanceFieldUpdateConstants>()};

// OpenGL에는 거리장이 없다(RDD16).
inline bool ShouldCompile(shader::VertexInputTypeId, uint32,
                          const shader::ShaderFormatFacts& format) noexcept {
    return format.backend != shader::ShaderBackend::OpenGL;
}

constexpr shader::ShaderTypeDesc
MakeType(shader::ShaderTypeName name, StringView source,
         Span<const shader::ShaderParameterLayout> layouts) noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        name, source, name.name, shader::ShaderStageCompute, shader::ShaderTypeOwner::Engine);
    desc.parameterLayouts = layouts;
    desc.shouldCompile = &ShouldCompile;
    desc.requiredFeatures = shader::ShaderFeatureCompute;
    return desc;
}

inline constexpr shader::ShaderTypeDesc PagesComputeDesc =
    MakeType(GlobalDistanceFieldTerrainPagesComputeType, PagesSource, PagesLayouts);
inline constexpr shader::ShaderTypeDesc CompositeComputeDesc =
    MakeType(GlobalDistanceFieldTerrainCompositeComputeType, CompositeSource, CompositeLayouts);
inline constexpr shader::ShaderTypeDesc ObjectsComputeDesc =
    MakeType(GlobalDistanceFieldTerrainObjectsComputeType, ObjectsSource, ObjectsLayouts);

} // namespace rocks::render::global_field_terrain
