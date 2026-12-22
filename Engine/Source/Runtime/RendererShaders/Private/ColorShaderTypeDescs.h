#pragma once

#include <RendererShaders/ColorShaderParameters.h>
#include <RendererShaders/ColorShaderParameters.shaderparams.h>
#include <RendererShaders/ColorShaderTypes.h>
#include <ShaderCore/ShaderFormatTypes.h>
#include <ShaderCore/ShaderParameterLayout.h>
#include <ShaderCore/ShaderType.h>

// 톤 매핑 LUT 엔진 셰이더 타입 desc다(Docs/Design/Renderer 51.8절 PP5). RendererShaderTypes.cpp만
// include해 타입 목록에 넣는다(desc는 공개 헤더에 두지 않는다 — 셰이더 시스템 SSD2).
namespace rocks::render::color {

inline constexpr char CombineLutSource[] = "/Engine/Private/PostProcess/Color/CombineLut.rsf";
inline constexpr char AcesOutputLut1Source[] =
    "/Engine/Private/PostProcess/Color/AcesOutputLut1.rsf";
inline constexpr char AcesOutputLut2Source[] =
    "/Engine/Private/PostProcess/Color/AcesOutputLut2.rsf";

inline constexpr shader::ShaderParameterLayout CombineLutLayouts[] = {
    shader::ShaderParameterLayoutOf<CombineLutParameters>(),
    shader::ShaderParameterLayoutOf<CombineLutConstants>()};
inline constexpr shader::ShaderParameterLayout AcesOutputLutLayouts[] = {
    shader::ShaderParameterLayoutOf<AcesOutputLutParameters>(),
    shader::ShaderParameterLayoutOf<AcesOutputLutConstants>()};

constexpr shader::ShaderTypeDesc
MakeType(shader::ShaderTypeName name, StringView source,
         Span<const shader::ShaderParameterLayout> layouts) noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        name, source, name.name, shader::ShaderStageCompute, shader::ShaderTypeOwner::Engine);
    desc.requiredFeatures = shader::ShaderFeatureCompute;
    desc.parameterLayouts = layouts;
    return desc;
}

inline constexpr shader::ShaderTypeDesc CombineLutComputeDesc =
    MakeType(CombineLutComputeType, CombineLutSource, CombineLutLayouts);
inline constexpr shader::ShaderTypeDesc AcesOutputLut1ComputeDesc =
    MakeType(AcesOutputLut1ComputeType, AcesOutputLut1Source, AcesOutputLutLayouts);
inline constexpr shader::ShaderTypeDesc AcesOutputLut2ComputeDesc =
    MakeType(AcesOutputLut2ComputeType, AcesOutputLut2Source, AcesOutputLutLayouts);

} // namespace rocks::render::color
