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
inline constexpr char ScatterSelectSource[] =
    "/Engine/Private/PostProcess/DepthOfField/DepthOfFieldScatterSelect.rsf";
inline constexpr char ScatterPackSource[] =
    "/Engine/Private/PostProcess/DepthOfField/DepthOfFieldScatterPack.rsf";
inline constexpr char ScatterSource[] =
    "/Engine/Private/PostProcess/DepthOfField/DepthOfFieldScatter.rsf";
inline constexpr char RecombineSource[] =
    "/Engine/Private/PostProcess/DepthOfField/DepthOfFieldRecombine.rsf";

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
inline constexpr shader::ShaderParameterLayout ScatterSelectLayouts[] = {
    shader::ShaderParameterLayoutOf<DepthOfFieldScatterSelectParameters>(),
    shader::ShaderParameterLayoutOf<DepthOfFieldScatterSelectConstants>()};
inline constexpr shader::ShaderParameterLayout ScatterPackLayouts[] = {
    shader::ShaderParameterLayoutOf<DepthOfFieldScatterPackParameters>(),
    shader::ShaderParameterLayoutOf<DepthOfFieldScatterPackConstants>()};
inline constexpr shader::ShaderParameterLayout ScatterLayouts[] = {
    shader::ShaderParameterLayoutOf<DepthOfFieldScatterParameters>(),
    shader::ShaderParameterLayoutOf<DepthOfFieldScatterConstants>()};
inline constexpr shader::ShaderParameterLayout RecombineLayouts[] = {
    shader::ShaderParameterLayoutOf<DepthOfFieldRecombineParameters>(),
    shader::ShaderParameterLayoutOf<DepthOfFieldRecombineConstants>()};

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

inline constexpr shader::ShaderPermutationDimension ScatterSelectDimensions[] = {
    shader::ShaderPermutationDimension::Bool(DepthOfFieldAlphaDimension)};
inline constexpr shader::ShaderPermutationDimension ScatterVertexDimensions[] = {
    shader::ShaderPermutationDimension::Bool(DepthOfFieldScatterLensDimension)};
inline constexpr shader::ShaderPermutationDimension ScatterDimensions[] = {
    shader::ShaderPermutationDimension::Bool(DepthOfFieldScatterLensDimension),
    shader::ShaderPermutationDimension::Bool(DepthOfFieldScatterBokehDimension),
    shader::ShaderPermutationDimension::Bool(DepthOfFieldScatterOcclusionDimension)};
inline constexpr shader::ShaderPermutationDimension RecombineDimensions[] = {
    shader::ShaderPermutationDimension::IntRange(DepthOfFieldRecombineQualityDimension, 0,
                                                 DepthOfFieldRecombineQualityCount),
    shader::ShaderPermutationDimension::Bool(DepthOfFieldRecombineForegroundDimension),
    shader::ShaderPermutationDimension::Bool(DepthOfFieldRecombineBackgroundDimension),
    shader::ShaderPermutationDimension::Bool(DepthOfFieldRecombineBokehDimension),
    shader::ShaderPermutationDimension::Bool(DepthOfFieldAlphaDimension)};

constexpr bool GatherShouldCompile(shader::VertexInputTypeId, uint32 permutation,
                                   const shader::ShaderFormatFacts&) noexcept {
    return DepthOfFieldGatherPermutationCompiled(permutation);
}

constexpr bool RecombineShouldCompile(shader::VertexInputTypeId, uint32 permutation,
                                      const shader::ShaderFormatFacts&) noexcept {
    return DepthOfFieldRecombinePermutationCompiled(permutation);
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
inline constexpr shader::ShaderTypeDesc ScatterSelectComputeDesc =
    MakeCompute(DepthOfFieldScatterSelectComputeType, ScatterSelectSource, ScatterSelectLayouts,
                ScatterSelectDimensions);
inline constexpr shader::ShaderTypeDesc ScatterPackComputeDesc =
    MakeCompute(DepthOfFieldScatterPackComputeType, ScatterPackSource, ScatterPackLayouts,
                Span<const shader::ShaderPermutationDimension>());

// 그릴 목록은 CS가 만드므로 CS가 없는 형식에는 그리기 셰이더도 없다.
constexpr shader::ShaderTypeDesc
MakeScatter(shader::ShaderTypeName name, uint32 stage,
            Span<const shader::ShaderPermutationDimension> dimensions) noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(name, ScatterSource, name.name, stage,
                                                             shader::ShaderTypeOwner::Engine);
    desc.requiredFeatures = shader::ShaderFeatureCompute;
    desc.parameterLayouts = ScatterLayouts;
    desc.permutation.dimensions = dimensions;
    return desc;
}

inline constexpr shader::ShaderTypeDesc ScatterVertexDesc =
    MakeScatter(DepthOfFieldScatterVertexType, shader::ShaderStageVertex, ScatterVertexDimensions);
inline constexpr shader::ShaderTypeDesc ScatterPixelDesc =
    MakeScatter(DepthOfFieldScatterPixelType, shader::ShaderStagePixel, ScatterDimensions);

constexpr shader::ShaderTypeDesc MakeRecombineCompute() noexcept {
    shader::ShaderTypeDesc desc = MakeCompute(DepthOfFieldRecombineComputeType, RecombineSource,
                                              RecombineLayouts, RecombineDimensions);
    desc.shouldCompile = &RecombineShouldCompile;
    return desc;
}

inline constexpr shader::ShaderTypeDesc RecombineComputeDesc = MakeRecombineCompute();

} // namespace rocks::render::depth_of_field
