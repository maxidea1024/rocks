#pragma once

#include <RendererShaders/FsrShaderParameters.h>
#include <RendererShaders/FsrShaderParameters.shaderparams.h>
#include <RendererShaders/FsrShaderTypes.h>
#include <ShaderCore/ShaderFormatFacts.h>
#include <ShaderCore/ShaderFormatTypes.h>
#include <ShaderCore/ShaderParameterLayout.h>
#include <ShaderCore/ShaderPermutation.h>
#include <ShaderCore/ShaderType.h>

// FSR 3.1 업스케일러 엔진 CS 타입 desc다(Docs/Design/Renderer 50.6절 UP2b).
// RendererShaderTypes.cpp만 include해 타입 목록에 넣는다(desc는 공개 헤더에 두지 않는다 — 셰이더
// 시스템 SSD2).
namespace rocks::render::fsr {

inline constexpr char PrepareMotionSource[] =
    "/Engine/Private/PostProcess/Fsr/FsrPrepareMotion.rsf";
inline constexpr char PrepareInputsSource[] =
    "/Engine/Private/PostProcess/Fsr/FsrPrepareInputs.rsf";
inline constexpr char LumaPyramidSource[] = "/Engine/Private/PostProcess/Fsr/FsrLumaPyramid.rsf";
inline constexpr char ShadingChangePyramidSource[] =
    "/Engine/Private/PostProcess/Fsr/FsrShadingChangePyramid.rsf";
inline constexpr char ShadingChangeSource[] =
    "/Engine/Private/PostProcess/Fsr/FsrShadingChange.rsf";
inline constexpr char PrepareReactivitySource[] =
    "/Engine/Private/PostProcess/Fsr/FsrPrepareReactivity.rsf";
inline constexpr char LumaInstabilitySource[] =
    "/Engine/Private/PostProcess/Fsr/FsrLumaInstability.rsf";
inline constexpr char AccumulateSource[] = "/Engine/Private/PostProcess/Fsr/FsrAccumulate.rsf";
inline constexpr char RcasSource[] = "/Engine/Private/PostProcess/Fsr/FsrRcas.rsf";
inline constexpr char GenerateReactiveSource[] =
    "/Engine/Private/PostProcess/Fsr/FsrGenerateReactive.rsf";

// GLES는 FSR 내부 storage image 형식(R16Float·RG16Float·R8Unorm)이 ES image 형식에 없고, D3D11은
// FXC가 FFX 원문을 컴파일하지 못해(지역 배열 l-value X3550·out 인자 X3508 — 개정 514) 컴파일하지
// 않는다(50.6절 2 — 엔진 집합에 항목이 없어 QueryCaps 거짓).
inline bool ShouldCompile(shader::VertexInputTypeId, uint32,
                          const shader::ShaderFormatFacts& format) noexcept {
    return format.backend != shader::ShaderBackend::OpenGL &&
           format.backend != shader::ShaderBackend::D3D11;
}

inline constexpr shader::ShaderParameterLayout PrepareMotionLayouts[] = {
    shader::ShaderParameterLayoutOf<FsrPrepareMotionConstants>(),
    shader::ShaderParameterLayoutOf<FsrPrepareMotionParameters>()};
inline constexpr shader::ShaderParameterLayout PrepareInputsLayouts[] = {
    shader::ShaderParameterLayoutOf<FsrUpscalerConstants>(),
    shader::ShaderParameterLayoutOf<FsrPrepareInputsParameters>()};
inline constexpr shader::ShaderParameterLayout LumaPyramidLayouts[] = {
    shader::ShaderParameterLayoutOf<FsrUpscalerConstants>(),
    shader::ShaderParameterLayoutOf<FsrSpdConstants>(),
    shader::ShaderParameterLayoutOf<FsrLumaPyramidParameters>()};
inline constexpr shader::ShaderParameterLayout ShadingChangePyramidLayouts[] = {
    shader::ShaderParameterLayoutOf<FsrUpscalerConstants>(),
    shader::ShaderParameterLayoutOf<FsrSpdConstants>(),
    shader::ShaderParameterLayoutOf<FsrShadingChangePyramidParameters>()};
inline constexpr shader::ShaderParameterLayout ShadingChangeLayouts[] = {
    shader::ShaderParameterLayoutOf<FsrUpscalerConstants>(),
    shader::ShaderParameterLayoutOf<FsrShadingChangeParameters>()};
inline constexpr shader::ShaderParameterLayout PrepareReactivityLayouts[] = {
    shader::ShaderParameterLayoutOf<FsrUpscalerConstants>(),
    shader::ShaderParameterLayoutOf<FsrPrepareReactivityParameters>()};
inline constexpr shader::ShaderParameterLayout LumaInstabilityLayouts[] = {
    shader::ShaderParameterLayoutOf<FsrUpscalerConstants>(),
    shader::ShaderParameterLayoutOf<FsrLumaInstabilityParameters>()};
inline constexpr shader::ShaderParameterLayout AccumulateLayouts[] = {
    shader::ShaderParameterLayoutOf<FsrUpscalerConstants>(),
    shader::ShaderParameterLayoutOf<FsrAccumulateParameters>()};
inline constexpr shader::ShaderParameterLayout RcasLayouts[] = {
    shader::ShaderParameterLayoutOf<FsrUpscalerConstants>(),
    shader::ShaderParameterLayoutOf<FsrRcasConstants>(),
    shader::ShaderParameterLayoutOf<FsrRcasParameters>()};
inline constexpr shader::ShaderParameterLayout GenerateReactiveLayouts[] = {
    shader::ShaderParameterLayoutOf<FsrUpscalerConstants>(),
    shader::ShaderParameterLayoutOf<FsrGenerateReactiveConstants>(),
    shader::ShaderParameterLayoutOf<FsrGenerateReactiveParameters>()};

inline constexpr shader::ShaderPermutationDimension AccumulateDimensions[] = {
    shader::ShaderPermutationDimension::Bool(FsrApplySharpeningDimension)};

constexpr shader::ShaderTypeDesc
MakeCompute(shader::ShaderTypeName name, StringView source,
            Span<const shader::ShaderParameterLayout> layouts) noexcept {
    shader::ShaderTypeDesc desc = shader::MakeShaderTypeDesc(
        name, source, name.name, shader::ShaderStageCompute, shader::ShaderTypeOwner::Engine);
    desc.requiredFeatures = shader::ShaderFeatureCompute;
    desc.shouldCompile = &ShouldCompile;
    desc.parameterLayouts = layouts;
    return desc;
}

constexpr shader::ShaderTypeDesc MakeAccumulateCompute() noexcept {
    shader::ShaderTypeDesc desc =
        MakeCompute(FsrAccumulateComputeType, AccumulateSource, AccumulateLayouts);
    desc.permutation.dimensions = AccumulateDimensions;
    return desc;
}

inline constexpr shader::ShaderTypeDesc PrepareMotionComputeDesc =
    MakeCompute(FsrPrepareMotionComputeType, PrepareMotionSource, PrepareMotionLayouts);
inline constexpr shader::ShaderTypeDesc PrepareInputsComputeDesc =
    MakeCompute(FsrPrepareInputsComputeType, PrepareInputsSource, PrepareInputsLayouts);
inline constexpr shader::ShaderTypeDesc LumaPyramidComputeDesc =
    MakeCompute(FsrLumaPyramidComputeType, LumaPyramidSource, LumaPyramidLayouts);
inline constexpr shader::ShaderTypeDesc ShadingChangePyramidComputeDesc = MakeCompute(
    FsrShadingChangePyramidComputeType, ShadingChangePyramidSource, ShadingChangePyramidLayouts);
inline constexpr shader::ShaderTypeDesc ShadingChangeComputeDesc =
    MakeCompute(FsrShadingChangeComputeType, ShadingChangeSource, ShadingChangeLayouts);
inline constexpr shader::ShaderTypeDesc PrepareReactivityComputeDesc =
    MakeCompute(FsrPrepareReactivityComputeType, PrepareReactivitySource, PrepareReactivityLayouts);
inline constexpr shader::ShaderTypeDesc LumaInstabilityComputeDesc =
    MakeCompute(FsrLumaInstabilityComputeType, LumaInstabilitySource, LumaInstabilityLayouts);
inline constexpr shader::ShaderTypeDesc AccumulateComputeDesc = MakeAccumulateCompute();
inline constexpr shader::ShaderTypeDesc RcasComputeDesc =
    MakeCompute(FsrRcasComputeType, RcasSource, RcasLayouts);
inline constexpr shader::ShaderTypeDesc GenerateReactiveComputeDesc =
    MakeCompute(FsrGenerateReactiveComputeType, GenerateReactiveSource, GenerateReactiveLayouts);

} // namespace rocks::render::fsr
