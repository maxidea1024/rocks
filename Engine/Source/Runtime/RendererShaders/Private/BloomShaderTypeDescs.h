#pragma once

#include <RendererShaders/BloomShaderParameters.h>
#include <RendererShaders/BloomShaderParameters.shaderparams.h>
#include <RendererShaders/BloomShaderTypes.h>
#include <ShaderCore/ShaderParameterLayout.h>
#include <ShaderCore/ShaderPermutation.h>
#include <ShaderCore/ShaderType.h>

// convolution bloom 엔진 셰이더 타입 desc다(Docs/Design/Renderer 51.8.11절 PP5c).
// RendererShaderTypes.cpp만 include해 타입 목록에 넣는다(desc는 공개 헤더에 두지 않는다 — 셰이더
// 시스템 SSD2).
namespace rocks::render::bloom {

inline constexpr char KernelReduceSource[] =
    "/Engine/Private/PostProcess/Bloom/BloomKernelReduce.rsf";
inline constexpr char KernelFilterSource[] =
    "/Engine/Private/PostProcess/Bloom/BloomKernelFilter.rsf";
inline constexpr char KernelResizeSource[] =
    "/Engine/Private/PostProcess/Bloom/BloomKernelResize.rsf";
inline constexpr char ApplySource[] = "/Engine/Private/PostProcess/Bloom/BloomConvolutionApply.rsf";
inline constexpr char FftSource[] = "/Engine/Private/PostProcess/Bloom/BloomFft.rsf";

inline constexpr shader::ShaderParameterLayout KernelReduceLayouts[] = {
    shader::ShaderParameterLayoutOf<BloomKernelReduceParameters>(),
    shader::ShaderParameterLayoutOf<BloomKernelReduceConstants>()};
inline constexpr shader::ShaderParameterLayout KernelFilterLayouts[] = {
    shader::ShaderParameterLayoutOf<BloomKernelFilterParameters>(),
    shader::ShaderParameterLayoutOf<BloomKernelFilterConstants>()};
inline constexpr shader::ShaderParameterLayout KernelResizeLayouts[] = {
    shader::ShaderParameterLayoutOf<BloomKernelResizeParameters>(),
    shader::ShaderParameterLayoutOf<BloomKernelResizeConstants>()};
inline constexpr shader::ShaderParameterLayout ApplyLayouts[] = {
    shader::ShaderParameterLayoutOf<BloomConvolutionApplyParameters>(),
    shader::ShaderParameterLayoutOf<BloomConvolutionApplyConstants>()};
inline constexpr shader::ShaderParameterLayout FftLayouts[] = {
    shader::ShaderParameterLayoutOf<BloomFftParameters>(),
    shader::ShaderParameterLayoutOf<BloomFftConstants>()};

inline constexpr shader::ShaderPermutationDimension KernelReduceDimensions[] = {
    shader::ShaderPermutationDimension::IntRange(BloomKernelReduceDimension, 0,
                                                 BloomKernelReduceStepCount)};
inline constexpr shader::ShaderPermutationDimension KernelFilterDimensions[] = {
    shader::ShaderPermutationDimension::Bool(BloomKernelDownsampleDimension)};
// 목록의 뒤쪽 값이 0번이다.
inline constexpr int32 FftMaxLengths[] = {BloomFftLongLength, BloomFftShortLength};
inline constexpr shader::ShaderPermutationDimension FftDimensions[] = {
    shader::ShaderPermutationDimension::IntRange(BloomFftStageDimension, 0, BloomFftStageCount),
    shader::ShaderPermutationDimension::SparseInt(BloomFftMaxLengthDimension, FftMaxLengths)};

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

inline constexpr shader::ShaderTypeDesc KernelReduceComputeDesc = MakeCompute(
    BloomKernelReduceComputeType, KernelReduceSource, KernelReduceLayouts, KernelReduceDimensions);
inline constexpr shader::ShaderTypeDesc KernelFilterComputeDesc = MakeCompute(
    BloomKernelFilterComputeType, KernelFilterSource, KernelFilterLayouts, KernelFilterDimensions);
inline constexpr shader::ShaderTypeDesc KernelResizeComputeDesc =
    MakeCompute(BloomKernelResizeComputeType, KernelResizeSource, KernelResizeLayouts,
                Span<const shader::ShaderPermutationDimension>());
inline constexpr shader::ShaderTypeDesc ApplyComputeDesc =
    MakeCompute(BloomConvolutionApplyComputeType, ApplySource, ApplyLayouts,
                Span<const shader::ShaderPermutationDimension>());
inline constexpr shader::ShaderTypeDesc FftComputeDesc =
    MakeCompute(BloomFftComputeType, FftSource, FftLayouts, FftDimensions);

} // namespace rocks::render::bloom
