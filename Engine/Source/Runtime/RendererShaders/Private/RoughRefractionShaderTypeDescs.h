#pragma once

#include <RenderBase/UtilityShaderTypes.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <RendererShaders/RoughRefractionShaderParameters.h>
#include <RendererShaders/RoughRefractionShaderParameters.shaderparams.h>
#include <RendererShaders/RoughRefractionShaderTypes.h>
#include <ShaderCore/ShaderFormatTypes.h>
#include <ShaderCore/ShaderParameterLayout.h>
#include <ShaderCore/ShaderType.h>

// 거친 굴절 엔진 셰이더 타입 desc다(Docs/Design/Renderer 53.10절 FU10). RendererShaderTypes.cpp만
// include해 타입 목록에 넣는다(desc는 공개 헤더에 두지 않는다 — 셰이더 시스템 SSD2).
namespace rocks::render::rough_refraction {

inline constexpr char CopySource[] = "/Engine/Private/Distortion/RoughRefractionCopy.rsf";
inline constexpr char FilterSource[] = "/Engine/Private/Distortion/RoughRefractionFilter.rsf";
inline constexpr char ApplySource[] = "/Engine/Private/Distortion/RoughRefractionApply.rsf";
inline constexpr char ApplyCompositeSource[] =
    "/Engine/Private/Distortion/RoughRefractionApplyComposite.rsf";

inline constexpr shader::ShaderParameterLayout CopyLayouts[] = {
    shader::ShaderParameterLayoutOf<RoughRefractionCopyParameters>(),
    shader::ShaderParameterLayoutOf<RoughRefractionCopyConstants>()};
inline constexpr shader::ShaderParameterLayout FilterLayouts[] = {
    shader::ShaderParameterLayoutOf<RoughRefractionFilterParameters>(),
    shader::ShaderParameterLayoutOf<RoughRefractionFilterConstants>()};
inline constexpr shader::ShaderParameterLayout ApplyLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<RoughRefractionApplyParameters>(),
    shader::ShaderParameterLayoutOf<RoughRefractionApplyConstants>()};
inline constexpr shader::ShaderParameterLayout ApplyCompositeLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<RoughRefractionApplyCompositeParameters>(),
    shader::ShaderParameterLayoutOf<RoughRefractionApplyConstants>()};
inline constexpr shader::ShaderParameterLayout ApplyMsaaLayouts[] = {
    shader::ShaderParameterLayoutOf<ViewConstants>(),
    shader::ShaderParameterLayoutOf<RoughRefractionApplyMsaaParameters>(),
    shader::ShaderParameterLayoutOf<RoughRefractionApplyConstants>()};
inline constexpr shader::ShaderPermutationDimension SampleCountDimensions[] = {
    shader::ShaderPermutationDimension::SparseInt("MSAA_SAMPLE_COUNT", MsaaShaderSampleCounts)};

constexpr shader::ShaderTypeDesc
MakeType(shader::ShaderTypeName name, StringView source, uint32 stage,
         Span<const shader::ShaderParameterLayout> layouts) noexcept {
    shader::ShaderTypeDesc desc =
        shader::MakeShaderTypeDesc(name, source, name.name, stage, shader::ShaderTypeOwner::Engine);
    desc.parameterLayouts = layouts;
    return desc;
}

// 표본별 판은 28.4절 DistortionApplyMsaaPixel처럼 Forward+에서만 쓴다.
constexpr shader::ShaderTypeDesc MakeMsaaType() noexcept {
    shader::ShaderTypeDesc desc = MakeType(RoughRefractionApplyMsaaPixelType, ApplySource,
                                           shader::ShaderStagePixel, ApplyMsaaLayouts);
    desc.permutation.dimensions = SampleCountDimensions;
    desc.requiredFeatures = shader::ShaderFeatureSampleRateShading;
    desc.renderPaths = shader::ShaderRenderPathForwardPlus;
    return desc;
}

inline constexpr shader::ShaderTypeDesc CopyComputeDesc =
    MakeType(RoughRefractionCopyComputeType, CopySource, shader::ShaderStageCompute, CopyLayouts);
inline constexpr shader::ShaderTypeDesc FilterComputeDesc = MakeType(
    RoughRefractionFilterComputeType, FilterSource, shader::ShaderStageCompute, FilterLayouts);
inline constexpr shader::ShaderTypeDesc ApplyPixelDesc =
    MakeType(RoughRefractionApplyPixelType, ApplySource, shader::ShaderStagePixel, ApplyLayouts);
inline constexpr shader::ShaderTypeDesc ApplyCompositePixelDesc =
    MakeType(RoughRefractionApplyCompositePixelType, ApplyCompositeSource, shader::ShaderStagePixel,
             ApplyCompositeLayouts);
inline constexpr shader::ShaderTypeDesc ApplyMsaaPixelDesc = MakeMsaaType();

} // namespace rocks::render::rough_refraction
