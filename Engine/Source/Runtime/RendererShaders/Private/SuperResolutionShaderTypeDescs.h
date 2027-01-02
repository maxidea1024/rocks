#pragma once

#include <RendererShaders/SuperResolutionShaderParameters.h>
#include <RendererShaders/SuperResolutionShaderParameters.shaderparams.h>
#include <RendererShaders/SuperResolutionShaderTypes.h>
#include <ShaderCore/ShaderFormatFacts.h>
#include <ShaderCore/ShaderFormatTypes.h>
#include <ShaderCore/ShaderParameterLayout.h>
#include <ShaderCore/ShaderPermutation.h>
#include <ShaderCore/ShaderType.h>

// temporal super resolution 엔진 CS 타입 desc다(Docs/Design/Renderer 54.2절 TS2).
// RendererShaderTypes.cpp만 include해 타입 목록에 넣는다.
namespace rocks::render::super_resolution {

inline constexpr char DilateVelocitySource[] =
    "/Engine/Private/PostProcess/SuperResolution/SuperResolutionDilateVelocity.rsf";
inline constexpr char DecimateHistorySource[] =
    "/Engine/Private/PostProcess/SuperResolution/SuperResolutionDecimateHistory.rsf";
inline constexpr char DetectThinGeometrySource[] =
    "/Engine/Private/PostProcess/SuperResolution/SuperResolutionDetectThinGeometry.rsf";
inline constexpr char MeasureFlickerSource[] =
    "/Engine/Private/PostProcess/SuperResolution/SuperResolutionMeasureFlicker.rsf";
inline constexpr char RejectShadingSource[] =
    "/Engine/Private/PostProcess/SuperResolution/SuperResolutionRejectShading.rsf";
inline constexpr char SpatialAntiAliasingSource[] =
    "/Engine/Private/PostProcess/SuperResolution/SuperResolutionSpatialAntiAliasing.rsf";
inline constexpr char UpdateHistorySource[] =
    "/Engine/Private/PostProcess/SuperResolution/SuperResolutionUpdateHistory.rsf";
inline constexpr char ResolveHistorySource[] =
    "/Engine/Private/PostProcess/SuperResolution/SuperResolutionResolveHistory.rsf";
inline constexpr char VisualizeSource[] =
    "/Engine/Private/PostProcess/SuperResolution/SuperResolutionVisualize.rsf";

// GLES는 storage image 네 개와 묶음 thread 128개가 한도라 컴파일하지 않는다. 엔진 집합에 항목이
// 없으면 어댑터가 지원 안 함으로 등록된다(54.0절 TSD4).
inline bool ShouldCompile(shader::VertexInputTypeId, uint32,
                          const shader::ShaderFormatFacts& format) noexcept {
    return format.backend != shader::ShaderBackend::OpenGL;
}

inline constexpr shader::ShaderParameterLayout DilateVelocityLayouts[] = {
    shader::ShaderParameterLayoutOf<SuperResolutionConstants>(),
    shader::ShaderParameterLayoutOf<SuperResolutionDilateVelocityParameters>()};
inline constexpr shader::ShaderParameterLayout DecimateHistoryLayouts[] = {
    shader::ShaderParameterLayoutOf<SuperResolutionConstants>(),
    shader::ShaderParameterLayoutOf<SuperResolutionDecimateHistoryParameters>()};
inline constexpr shader::ShaderParameterLayout DetectThinGeometryLayouts[] = {
    shader::ShaderParameterLayoutOf<SuperResolutionConstants>(),
    shader::ShaderParameterLayoutOf<SuperResolutionDetectThinGeometryParameters>()};
inline constexpr shader::ShaderParameterLayout MeasureFlickerLayouts[] = {
    shader::ShaderParameterLayoutOf<SuperResolutionConstants>(),
    shader::ShaderParameterLayoutOf<SuperResolutionMeasureFlickerParameters>()};
inline constexpr shader::ShaderParameterLayout RejectShadingLayouts[] = {
    shader::ShaderParameterLayoutOf<SuperResolutionConstants>(),
    shader::ShaderParameterLayoutOf<SuperResolutionRejectShadingParameters>()};
inline constexpr shader::ShaderParameterLayout SpatialAntiAliasingLayouts[] = {
    shader::ShaderParameterLayoutOf<SuperResolutionConstants>(),
    shader::ShaderParameterLayoutOf<SuperResolutionSpatialAntiAliasingParameters>()};
inline constexpr shader::ShaderParameterLayout UpdateHistoryLayouts[] = {
    shader::ShaderParameterLayoutOf<SuperResolutionConstants>(),
    shader::ShaderParameterLayoutOf<SuperResolutionUpdateHistoryParameters>()};
inline constexpr shader::ShaderParameterLayout ResolveHistoryLayouts[] = {
    shader::ShaderParameterLayoutOf<SuperResolutionConstants>(),
    shader::ShaderParameterLayoutOf<SuperResolutionResolveHistoryParameters>()};
inline constexpr shader::ShaderParameterLayout VisualizeLayouts[] = {
    shader::ShaderParameterLayoutOf<SuperResolutionConstants>(),
    shader::ShaderParameterLayoutOf<SuperResolutionVisualizeConstants>(),
    shader::ShaderParameterLayoutOf<SuperResolutionVisualizeParameters>()};

inline constexpr shader::ShaderPermutationDimension DilateVelocityDimensions[] = {
    shader::ShaderPermutationDimension::Bool(SuperResolutionFieldDimension)};
inline constexpr shader::ShaderPermutationDimension GuideDimensions[] = {
    shader::ShaderPermutationDimension::Bool(SuperResolutionAlphaDimension),
    shader::ShaderPermutationDimension::Bool(SuperResolutionFlickerDimension),
    shader::ShaderPermutationDimension::Bool(SuperResolutionResurrectionDimension)};
inline constexpr shader::ShaderPermutationDimension MeasureFlickerDimensions[] = {
    shader::ShaderPermutationDimension::Bool(SuperResolutionThinDimension)};
inline constexpr shader::ShaderPermutationDimension RejectShadingDimensions[] = {
    shader::ShaderPermutationDimension::Bool(SuperResolutionAlphaDimension),
    shader::ShaderPermutationDimension::Bool(SuperResolutionFlickerDimension),
    shader::ShaderPermutationDimension::Bool(SuperResolutionResurrectionDimension),
    shader::ShaderPermutationDimension::Bool(SuperResolutionThinDimension)};
inline constexpr shader::ShaderPermutationDimension UpdateHistoryDimensions[] = {
    shader::ShaderPermutationDimension::Bool(SuperResolutionAlphaDimension),
    shader::ShaderPermutationDimension::Bool(SuperResolutionWriteOutputDimension)};
inline constexpr shader::ShaderPermutationDimension VisualizeDimensions[] = {
    shader::ShaderPermutationDimension::Bool(SuperResolutionFlickerDimension)};

constexpr shader::ShaderTypeDesc
MakeCompute(shader::ShaderTypeName name, StringView source,
            Span<const shader::ShaderParameterLayout> layouts,
            Span<const shader::ShaderPermutationDimension> dimensions = {}) noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        name, source, name.name, shader::ShaderStageCompute, shader::ShaderTypeOwner::Engine);
    desc.requiredFeatures = shader::ShaderFeatureCompute;
    desc.shouldCompile = &ShouldCompile;
    desc.parameterLayouts = layouts;
    desc.permutation.dimensions = dimensions;
    return desc;
}

inline constexpr shader::ShaderTypeDesc DilateVelocityComputeDesc =
    MakeCompute(SuperResolutionDilateVelocityComputeType, DilateVelocitySource,
                DilateVelocityLayouts, DilateVelocityDimensions);
inline constexpr shader::ShaderTypeDesc DecimateHistoryComputeDesc =
    MakeCompute(SuperResolutionDecimateHistoryComputeType, DecimateHistorySource,
                DecimateHistoryLayouts, GuideDimensions);
inline constexpr shader::ShaderTypeDesc DetectThinGeometryComputeDesc =
    MakeCompute(SuperResolutionDetectThinGeometryComputeType, DetectThinGeometrySource,
                DetectThinGeometryLayouts);
inline constexpr shader::ShaderTypeDesc MeasureFlickerComputeDesc =
    MakeCompute(SuperResolutionMeasureFlickerComputeType, MeasureFlickerSource,
                MeasureFlickerLayouts, MeasureFlickerDimensions);
inline constexpr shader::ShaderTypeDesc RejectShadingComputeDesc =
    MakeCompute(SuperResolutionRejectShadingComputeType, RejectShadingSource, RejectShadingLayouts,
                RejectShadingDimensions);
inline constexpr shader::ShaderTypeDesc SpatialAntiAliasingComputeDesc =
    MakeCompute(SuperResolutionSpatialAntiAliasingComputeType, SpatialAntiAliasingSource,
                SpatialAntiAliasingLayouts);
inline constexpr shader::ShaderTypeDesc UpdateHistoryComputeDesc =
    MakeCompute(SuperResolutionUpdateHistoryComputeType, UpdateHistorySource, UpdateHistoryLayouts,
                UpdateHistoryDimensions);
inline constexpr shader::ShaderTypeDesc ResolveHistoryComputeDesc = MakeCompute(
    SuperResolutionResolveHistoryComputeType, ResolveHistorySource, ResolveHistoryLayouts);
inline constexpr shader::ShaderTypeDesc VisualizeComputeDesc = shader::CreatedOnUse(MakeCompute(
    SuperResolutionVisualizeComputeType, VisualizeSource, VisualizeLayouts, VisualizeDimensions));

} // namespace rocks::render::super_resolution
