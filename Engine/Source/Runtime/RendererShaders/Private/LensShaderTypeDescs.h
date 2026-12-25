#pragma once

#include <RendererShaders/LensShaderParameters.h>
#include <RendererShaders/LensShaderParameters.shaderparams.h>
#include <RendererShaders/LensShaderTypes.h>
#include <ShaderCore/ShaderFormatTypes.h>
#include <ShaderCore/ShaderParameterLayout.h>
#include <ShaderCore/ShaderType.h>

// 렌즈·필름 엔진 셰이더 타입 desc다(Docs/Design/Renderer 51.7절 PP4). RendererShaderTypes.cpp만
// include해 타입 목록에 넣는다(desc는 공개 헤더에 두지 않는다 — 셰이더 시스템 SSD2).
namespace rocks::render::lens {

inline constexpr char FilmGrainReduceSource[] =
    "/Engine/Private/PostProcess/Lens/FilmGrainReduce.rsf";
inline constexpr char LensFlareBlurSource[] = "/Engine/Private/PostProcess/Lens/LensFlareBlur.rsf";
inline constexpr char LensFlareCompositeSource[] =
    "/Engine/Private/PostProcess/Lens/LensFlareComposite.rsf";
inline constexpr char LensDistortionLutSource[] =
    "/Engine/Private/PostProcess/Lens/LensDistortionLut.rsf";
inline constexpr char LensDistortionSource[] =
    "/Engine/Private/PostProcess/Lens/LensDistortion.rsf";
inline constexpr char HitProxyDistortSource[] =
    "/Engine/Private/PostProcess/Lens/HitProxyDistort.rsf";
inline constexpr char LensWarpSource[] = "/Engine/Private/PostProcess/Lens/LensWarp.rsf";

inline constexpr shader::ShaderParameterLayout FilmGrainReduceLayouts[] = {
    shader::ShaderParameterLayoutOf<FilmGrainReduceParameters>(),
    shader::ShaderParameterLayoutOf<FilmGrainReduceConstants>()};
inline constexpr shader::ShaderParameterLayout LensFlareBlurLayouts[] = {
    shader::ShaderParameterLayoutOf<LensFlareBlurParameters>(),
    shader::ShaderParameterLayoutOf<LensFlareBlurConstants>()};
inline constexpr shader::ShaderParameterLayout LensFlareCompositeLayouts[] = {
    shader::ShaderParameterLayoutOf<LensFlareCompositeParameters>(),
    shader::ShaderParameterLayoutOf<LensFlareCompositeConstants>()};
inline constexpr shader::ShaderParameterLayout LensDistortionLutLayouts[] = {
    shader::ShaderParameterLayoutOf<LensDistortionLutParameters>(),
    shader::ShaderParameterLayoutOf<LensDistortionLutConstants>()};
inline constexpr shader::ShaderParameterLayout LensDistortionLayouts[] = {
    shader::ShaderParameterLayoutOf<LensDistortionParameters>(),
    shader::ShaderParameterLayoutOf<LensDistortionConstants>()};
inline constexpr shader::ShaderParameterLayout HitProxyDistortLayouts[] = {
    shader::ShaderParameterLayoutOf<HitProxyDistortParameters>(),
    shader::ShaderParameterLayoutOf<HitProxyDistortConstants>()};
inline constexpr shader::ShaderParameterLayout LensWarpLayouts[] = {
    shader::ShaderParameterLayoutOf<LensWarpParameters>(),
    shader::ShaderParameterLayoutOf<LensWarpConstants>()};

constexpr shader::ShaderTypeDesc
MakeType(shader::ShaderTypeName name, StringView source, uint32 stage,
         Span<const shader::ShaderParameterLayout> layouts) noexcept {
    shader::ShaderTypeDesc desc =
        shader::MakeShaderTypeDesc(name, source, name.name, stage, shader::ShaderTypeOwner::Engine);
    // 앞뒤 pass가 CS이므로 CS가 없는 형식에는 lens flare를 그리거나 화면을 왜곡하는 셰이더도 없다.
    desc.requiredFeatures = shader::ShaderFeatureCompute;
    desc.parameterLayouts = layouts;
    return desc;
}

inline constexpr shader::ShaderTypeDesc FilmGrainReduceComputeDesc =
    MakeType(FilmGrainReduceComputeType, FilmGrainReduceSource, shader::ShaderStageCompute,
             FilmGrainReduceLayouts);
inline constexpr shader::ShaderTypeDesc LensFlareBlurVertexDesc = MakeType(
    LensFlareBlurVertexType, LensFlareBlurSource, shader::ShaderStageVertex, LensFlareBlurLayouts);
inline constexpr shader::ShaderTypeDesc LensFlareBlurPixelDesc = MakeType(
    LensFlareBlurPixelType, LensFlareBlurSource, shader::ShaderStagePixel, LensFlareBlurLayouts);
inline constexpr shader::ShaderTypeDesc LensFlareCompositeComputeDesc =
    MakeType(LensFlareCompositeComputeType, LensFlareCompositeSource, shader::ShaderStageCompute,
             LensFlareCompositeLayouts);
inline constexpr shader::ShaderTypeDesc LensDistortionLutComputeDesc =
    MakeType(LensDistortionLutComputeType, LensDistortionLutSource, shader::ShaderStageCompute,
             LensDistortionLutLayouts);
inline constexpr shader::ShaderTypeDesc LensDistortionPixelDesc = MakeType(
    LensDistortionPixelType, LensDistortionSource, shader::ShaderStagePixel, LensDistortionLayouts);
inline constexpr shader::ShaderTypeDesc HitProxyDistortComputeDesc =
    MakeType(HitProxyDistortComputeType, HitProxyDistortSource, shader::ShaderStageCompute,
             HitProxyDistortLayouts);
inline constexpr shader::ShaderTypeDesc LensWarpComputeDesc =
    MakeType(LensWarpComputeType, LensWarpSource, shader::ShaderStageCompute, LensWarpLayouts);

} // namespace rocks::render::lens
