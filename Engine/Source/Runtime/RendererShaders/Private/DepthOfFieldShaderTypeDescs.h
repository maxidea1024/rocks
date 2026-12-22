#pragma once

#include <RendererShaders/DepthOfFieldShaderParameters.h>
#include <RendererShaders/DepthOfFieldShaderParameters.shaderparams.h>
#include <RendererShaders/DepthOfFieldShaderTypes.h>
#include <ShaderCore/ShaderFormatTypes.h>
#include <ShaderCore/ShaderParameterLayout.h>
#include <ShaderCore/ShaderPermutation.h>
#include <ShaderCore/ShaderType.h>

// 피사계 심도(DOF) 엔진 셰이더 타입 desc다(Docs/Design/Renderer 51.5절 PP2).
// RendererShaderTypes.cpp만 include해 타입 목록에 넣는다(desc는 공개 헤더에 두지 않는다 — 셰이더
// 시스템 SSD2).
namespace rocks::render::depth_of_field {

inline constexpr char SetupSource[] =
    "/Engine/Private/PostProcess/DepthOfField/DepthOfFieldSetup.rsf";
inline constexpr char TemporalSource[] =
    "/Engine/Private/PostProcess/DepthOfField/DepthOfFieldTemporal.rsf";
inline constexpr char CocFlattenSource[] =
    "/Engine/Private/PostProcess/DepthOfField/DepthOfFieldCocFlatten.rsf";
inline constexpr char CocDilateSource[] =
    "/Engine/Private/PostProcess/DepthOfField/DepthOfFieldCocDilate.rsf";
inline constexpr char DownsampleSource[] =
    "/Engine/Private/PostProcess/DepthOfField/DepthOfFieldDownsample.rsf";
inline constexpr char ReduceSource[] =
    "/Engine/Private/PostProcess/DepthOfField/DepthOfFieldReduce.rsf";
inline constexpr char BokehLutSource[] =
    "/Engine/Private/PostProcess/DepthOfField/DepthOfFieldBokehLut.rsf";
inline constexpr char GatherSource[] =
    "/Engine/Private/PostProcess/DepthOfField/DepthOfFieldGather.rsf";
inline constexpr char PostfilterSource[] =
    "/Engine/Private/PostProcess/DepthOfField/DepthOfFieldPostfilter.rsf";

inline constexpr shader::ShaderParameterLayout SetupLayouts[] = {
    shader::ShaderParameterLayoutOf<DepthOfFieldSetupParameters>(),
    shader::ShaderParameterLayoutOf<DepthOfFieldSetupConstants>()};
inline constexpr shader::ShaderParameterLayout TemporalLayouts[] = {
    shader::ShaderParameterLayoutOf<DepthOfFieldTemporalParameters>(),
    shader::ShaderParameterLayoutOf<DepthOfFieldTemporalConstants>()};
inline constexpr shader::ShaderParameterLayout CocFlattenLayouts[] = {
    shader::ShaderParameterLayoutOf<DepthOfFieldCocFlattenParameters>(),
    shader::ShaderParameterLayoutOf<DepthOfFieldCocFlattenConstants>()};
inline constexpr shader::ShaderParameterLayout CocDilateLayouts[] = {
    shader::ShaderParameterLayoutOf<DepthOfFieldCocDilateParameters>(),
    shader::ShaderParameterLayoutOf<DepthOfFieldCocDilateConstants>()};
inline constexpr shader::ShaderParameterLayout DownsampleLayouts[] = {
    shader::ShaderParameterLayoutOf<DepthOfFieldDownsampleParameters>(),
    shader::ShaderParameterLayoutOf<DepthOfFieldDownsampleConstants>()};
inline constexpr shader::ShaderParameterLayout ReduceLayouts[] = {
    shader::ShaderParameterLayoutOf<DepthOfFieldReduceParameters>(),
    shader::ShaderParameterLayoutOf<DepthOfFieldReduceConstants>()};
inline constexpr shader::ShaderParameterLayout BokehLutLayouts[] = {
    shader::ShaderParameterLayoutOf<DepthOfFieldBokehLutParameters>(),
    shader::ShaderParameterLayoutOf<DepthOfFieldBokehLutConstants>()};
inline constexpr shader::ShaderParameterLayout GatherLayouts[] = {
    shader::ShaderParameterLayoutOf<DepthOfFieldGatherParameters>(),
    shader::ShaderParameterLayoutOf<DepthOfFieldGatherConstants>()};
inline constexpr shader::ShaderParameterLayout PostfilterLayouts[] = {
    shader::ShaderParameterLayoutOf<DepthOfFieldPostfilterParameters>(),
    shader::ShaderParameterLayoutOf<DepthOfFieldPostfilterConstants>()};

inline constexpr shader::ShaderPermutationDimension SetupDimensions[] = {
    shader::ShaderPermutationDimension::IntRange(DepthOfFieldSetupOutputDimension, 0,
                                                 DepthOfFieldSetupOutputCount)};
inline constexpr shader::ShaderPermutationDimension TemporalDimensions[] = {
    shader::ShaderPermutationDimension::Bool(DepthOfFieldTemporalUpsampleDimension),
    shader::ShaderPermutationDimension::Bool(DepthOfFieldTemporalQualityDimension),
    shader::ShaderPermutationDimension::Bool(DepthOfFieldAlphaDimension)};
inline constexpr shader::ShaderPermutationDimension CocDilateDimensions[] = {
    shader::ShaderPermutationDimension::IntRange(DepthOfFieldDilateModeDimension, 0,
                                                 DepthOfFieldDilateModeCount)};
inline constexpr shader::ShaderPermutationDimension DownsampleDimensions[] = {
    shader::ShaderPermutationDimension::Bool(DepthOfFieldAlphaDimension)};
inline constexpr shader::ShaderPermutationDimension ReduceDimensions[] = {
    shader::ShaderPermutationDimension::Bool(DepthOfFieldReduceFirstDimension),
    shader::ShaderPermutationDimension::Bool(DepthOfFieldAlphaDimension)};
inline constexpr shader::ShaderPermutationDimension GatherDimensions[] = {
    shader::ShaderPermutationDimension::IntRange(DepthOfFieldGatherKindDimension, 0,
                                                 DepthOfFieldGatherKindCount),
    shader::ShaderPermutationDimension::Bool(DepthOfFieldGatherBokehDimension),
    shader::ShaderPermutationDimension::Bool(DepthOfFieldAlphaDimension)};
inline constexpr shader::ShaderPermutationDimension PostfilterDimensions[] = {
    shader::ShaderPermutationDimension::Bool(DepthOfFieldPostfilterMaxDimension),
    shader::ShaderPermutationDimension::Bool(DepthOfFieldAlphaDimension)};

constexpr bool GatherShouldCompile(shader::VertexInputTypeId, uint32 permutation,
                                   const shader::ShaderFormatFacts&) noexcept {
    return DepthOfFieldGatherPermutationCompiled(permutation);
}

constexpr shader::ShaderTypeDesc
MakeCompute(shader::ShaderTypeName name, StringView source,
            Span<const shader::ShaderParameterLayout> layouts,
            Span<const shader::ShaderPermutationDimension> dimensions) noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        name, source, name.name, shader::ShaderStageCompute, shader::ShaderTypeOwner::Engine);
    desc.parameterLayouts = layouts;
    desc.permutation.dimensions = dimensions;
    return desc;
}

inline constexpr shader::ShaderTypeDesc SetupComputeDesc =
    MakeCompute(DepthOfFieldSetupComputeType, SetupSource, SetupLayouts, SetupDimensions);
inline constexpr shader::ShaderTypeDesc TemporalComputeDesc = MakeCompute(
    DepthOfFieldTemporalComputeType, TemporalSource, TemporalLayouts, TemporalDimensions);
inline constexpr shader::ShaderTypeDesc CocFlattenComputeDesc =
    MakeCompute(DepthOfFieldCocFlattenComputeType, CocFlattenSource, CocFlattenLayouts,
                Span<const shader::ShaderPermutationDimension>());
inline constexpr shader::ShaderTypeDesc CocDilateComputeDesc = MakeCompute(
    DepthOfFieldCocDilateComputeType, CocDilateSource, CocDilateLayouts, CocDilateDimensions);
inline constexpr shader::ShaderTypeDesc DownsampleComputeDesc = MakeCompute(
    DepthOfFieldDownsampleComputeType, DownsampleSource, DownsampleLayouts, DownsampleDimensions);
inline constexpr shader::ShaderTypeDesc ReduceComputeDesc =
    MakeCompute(DepthOfFieldReduceComputeType, ReduceSource, ReduceLayouts, ReduceDimensions);
inline constexpr shader::ShaderTypeDesc BokehLutComputeDesc =
    MakeCompute(DepthOfFieldBokehLutComputeType, BokehLutSource, BokehLutLayouts,
                Span<const shader::ShaderPermutationDimension>());

constexpr shader::ShaderTypeDesc MakeGatherCompute() noexcept {
    shader::ShaderTypeDesc desc =
        MakeCompute(DepthOfFieldGatherComputeType, GatherSource, GatherLayouts, GatherDimensions);
    desc.shouldCompile = &GatherShouldCompile;
    return desc;
}

inline constexpr shader::ShaderTypeDesc GatherComputeDesc = MakeGatherCompute();
inline constexpr shader::ShaderTypeDesc PostfilterComputeDesc = MakeCompute(
    DepthOfFieldPostfilterComputeType, PostfilterSource, PostfilterLayouts, PostfilterDimensions);

} // namespace rocks::render::depth_of_field
