#pragma once

#include <Base/Types.h>
#include <ShaderCore/ShaderType.h>

// convolution bloom 엔진 셰이더 타입 이름이다(Docs/Design/Renderer 51.8.11절 PP5c). 원문은
// /Engine/Private/PostProcess/Bloom/, 파라미터 구조체는 RendererShaders/BloomShaderParameters.h다.
//
// 사용 예:
//   auto entry = set.FindEntry(render::BloomFftComputeType.hash, shader::NoVertexInputType,
//                              render::BloomFftPermutation(render::BloomFftStage::Convolve, true));
namespace rocks::render {

// 커널의 가운데와 에너지를 구하는 CS다. 8 × 8 texel을 하나로 줄인다.
ROCKS_SHADER_TYPE_NAME(BloomKernelReduceComputeType, "BloomKernelReduceCompute");
// 커널을 번짐 상한으로 자르거나 반으로 줄이는 CS다.
ROCKS_SHADER_TYPE_NAME(BloomKernelFilterComputeType, "BloomKernelFilterCompute");
// 커널의 가운데가 원점에 오게 옮기는 CS다.
ROCKS_SHADER_TYPE_NAME(BloomKernelResizeComputeType, "BloomKernelResizeCompute");
// 장면과 bloom에 곱할 배율을 구하는 CS다.
ROCKS_SHADER_TYPE_NAME(BloomConvolutionApplyComputeType, "BloomConvolutionApplyCompute");
// 한 줄을 공유 메모리에서 변환하는 CS다.
ROCKS_SHADER_TYPE_NAME(BloomFftComputeType, "BloomFftCompute");

// 커널 분석 단계(퍼뮤테이션 번호)다.
inline constexpr char BloomKernelReduceDimension[] = "BLOOM_KERNEL_REDUCE";
enum class BloomKernelReduceStep : uint32 {
    // 커널에서 가장 밝은 texel의 휘도와 자리를 찾는다.
    BrightestTexel = 0,
    // 앞 단에서 가장 밝은 것을 고른다.
    BrightestReduce = 1,
    // 가운데 둘레 고리의 가장 밝은 값이다.
    RingMaximum = 2,
    MaximumReduce = 3,
    // 가운데에 모인 에너지와 커널 전체에서 번지는 에너지다.
    CenterEnergy = 4,
    ScatterEnergy = 5,
    SumReduce = 6,
};
inline constexpr uint32 BloomKernelReduceStepCount = 7;

// 참이면 반으로 줄이고 거짓이면 번짐 상한으로 자른다.
inline constexpr char BloomKernelDownsampleDimension[] = "BLOOM_KERNEL_DOWNSAMPLE";

// FFT 단계다.
inline constexpr char BloomFftStageDimension[] = "BLOOM_FFT_STAGE";
enum class BloomFftStage : uint32 {
    // 그림의 첫 축을 변환해 스펙트럼 절반을 쓴다.
    ForwardReal = 0,
    // 스펙트럼 절반을 그림으로 되돌린다.
    InverseReal = 1,
    // 스펙트럼의 둘째 축을 변환한다.
    ForwardComplex = 2,
    // 둘째 축을 변환하고 커널 스펙트럼을 곱해 되돌린다.
    Convolve = 3,
};
inline constexpr uint32 BloomFftStageCount = 4;

// 공유 메모리에 담는 가장 긴 줄이다. 짧은 쪽은 16 KB, 긴 쪽은 32 KB를 쓴다.
inline constexpr char BloomFftMaxLengthDimension[] = "BLOOM_FFT_MAX_LENGTH";
inline constexpr int32 BloomFftShortLength = 2048;
inline constexpr int32 BloomFftLongLength = 4096;
inline constexpr uint32 BloomFftPermutationCount = 2 * BloomFftStageCount;

// longLine은 줄이 BloomFftShortLength보다 긴가다.
constexpr uint32 BloomFftPermutation(BloomFftStage stage, bool longLine) noexcept {
    return static_cast<uint32>(stage) + (longLine ? BloomFftStageCount : 0u);
}

} // namespace rocks::render
