#pragma once

#include <RendererShaders/RadiaShaderParameters.h>
#include <RendererShaders/RadiaShaderParameters.shaderparams.h>
#include <RendererShaders/RadiaShaderTypes.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <ShaderCore/ShaderFormatTypes.h>
#include <ShaderCore/ShaderParameterLayout.h>
#include <ShaderCore/ShaderPermutation.h>
#include <ShaderCore/ShaderType.h>

// Radia 엔진 셰이더 타입 desc다(Docs/Design/Renderer 37장). RendererShaderTypes.cpp만 include해
// 타입 목록에 넣는다(desc는 공개 헤더에 두지 않는다 — 셰이더 시스템 SSD2).
namespace rocks::render::radia {

inline constexpr char SceneSampleSource[] = "/Engine/Private/Radia/RadiaSceneSample.rsf";
inline constexpr char CardPlacementSource[] = "/Engine/Private/Radia/RadiaCardPlacement.rsf";
inline constexpr char SurfaceUpdateSource[] = "/Engine/Private/Radia/RadiaSurfaceUpdate.rsf";
inline constexpr char VisualizeSceneSource[] = "/Engine/Private/Radia/RadiaVisualizeScene.rsf";

inline constexpr shader::ShaderParameterLayout SceneSampleLayouts[] = {
    shader::ShaderParameterLayoutOf<RadiaSceneSampleParameters>(),
    shader::ShaderParameterLayoutOf<RadiaSceneSampleConstants>()};
inline constexpr shader::ShaderParameterLayout CardPlacementLayouts[] = {
    shader::ShaderParameterLayoutOf<RadiaCardPlacementParameters>(),
    shader::ShaderParameterLayoutOf<RadiaCardPlacementConstants>()};

inline constexpr shader::ShaderParameterLayout SurfaceUpdateLayouts[] = {
    shader::ShaderParameterLayoutOf<RadiaSurfaceUpdateParameters>(),
    shader::ShaderParameterLayoutOf<RadiaSurfaceUpdateConstants>()};

inline constexpr shader::ShaderParameterLayout VisualizeSceneLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<SceneConstants>(),
    shader::ShaderParameterLayoutOf<SkyLightConstants>(),
    shader::ShaderParameterLayoutOf<RadiaVisualizeSceneParameters>(),
    shader::ShaderParameterLayoutOf<RadiaVisualizeSceneConstants>()};

// OpenGL에는 Radia가 없다(전역 거리장이 없다 — RDD16).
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

// 하드웨어 광선 추적을 쓰는 CS다(Docs/Design/RayScene 5장). 받지 못하는 형식에는 쿠킹하지 않는다.
constexpr shader::ShaderTypeDesc
MakeRayType(shader::ShaderTypeName name, StringView source,
            Span<const shader::ShaderParameterLayout> layouts) noexcept {
    shader::ShaderTypeDesc desc = MakeType(name, source, shader::ShaderStageCompute, layouts);
    desc.requiredFeatures |= shader::ShaderFeatureRayQuery;
    return desc;
}

// 히트를 그 자리에서 비추려고 단계로 나뉘는 광선 CS다(Docs/Design/RayScene 8.4.2절).
inline constexpr shader::ShaderPermutationDimension RayStageDimensions[] = {
    shader::ShaderPermutationDimension::IntRange(RadiaRayStageDimension, 0, RadiaRayStageCount)};

constexpr shader::ShaderTypeDesc
MakeStagedRayType(shader::ShaderTypeName name, StringView source,
                  Span<const shader::ShaderParameterLayout> layouts) noexcept {
    shader::ShaderTypeDesc desc = MakeRayType(name, source, layouts);
    desc.permutation.dimensions = RayStageDimensions;
    return desc;
}

inline constexpr shader::ShaderTypeDesc SceneSampleComputeDesc =
    shader::CreatedOnUse(MakeType(RadiaSceneSampleComputeType, SceneSampleSource,
                                  shader::ShaderStageCompute, SceneSampleLayouts));
inline constexpr shader::ShaderTypeDesc CardPlacementVertexDesc =
    MakeType(RadiaCardPlacementVertexType, CardPlacementSource, shader::ShaderStageVertex,
             CardPlacementLayouts);
inline constexpr shader::ShaderTypeDesc CardPlacementPixelDesc =
    MakeType(RadiaCardPlacementPixelType, CardPlacementSource, shader::ShaderStagePixel,
             CardPlacementLayouts);
inline constexpr shader::ShaderTypeDesc VisualizeSceneComputeDesc =
    shader::CreatedOnUse(MakeType(RadiaVisualizeSceneComputeType, VisualizeSceneSource,
                                  shader::ShaderStageCompute, VisualizeSceneLayouts));
inline constexpr shader::ShaderTypeDesc SurfaceUpdateVertexDesc =
    MakeType(RadiaSurfaceUpdateVertexType, SurfaceUpdateSource, shader::ShaderStageVertex,
             SurfaceUpdateLayouts);
inline constexpr shader::ShaderTypeDesc SurfaceUpdatePixelDesc =
    MakeType(RadiaSurfaceUpdatePixelType, SurfaceUpdateSource, shader::ShaderStagePixel,
             SurfaceUpdateLayouts);

} // namespace rocks::render::radia
