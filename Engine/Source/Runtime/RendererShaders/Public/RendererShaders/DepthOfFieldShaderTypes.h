#pragma once

#include <Base/Types.h>
#include <ShaderCore/ShaderType.h>

// 피사계 심도(DOF) 엔진 셰이더 타입 이름과 퍼뮤테이션이다(Docs/Design/Renderer 51.5절 PP2). 원문은
// /Engine/Private/PostProcess/DepthOfField/, 파라미터 구조체는
// RendererShaders/DepthOfFieldShaderParameters.h다. 모든 형식에서 컴파일한다.
//
// 사용 예:
//   auto entry = set.FindEntry(render::DepthOfFieldSetupComputeType.hash,
//   shader::NoVertexInputType,
//                              render::DepthOfFieldSetupPermutation(false, true, false));
namespace rocks::render {

// 전체·half 해상도 입력(색 + CoC) CS다.
ROCKS_SHADER_TYPE_NAME(DepthOfFieldSetupComputeType, "DepthOfFieldSetupCompute");
// half 입력을 이전 프레임과 섞는(시간 필터) CS다.
ROCKS_SHADER_TYPE_NAME(DepthOfFieldTemporalComputeType, "DepthOfFieldTemporalCompute");
// CoC 타일을 만들고(8 × 8 gather 픽셀마다) 넓히는 CS 둘이다.
ROCKS_SHADER_TYPE_NAME(DepthOfFieldCocFlattenComputeType, "DepthOfFieldCocFlattenCompute");
ROCKS_SHADER_TYPE_NAME(DepthOfFieldCocDilateComputeType, "DepthOfFieldCocDilateCompute");
// 이웃 비교용 축소 CS와 gather 입력 밉 CS다.
ROCKS_SHADER_TYPE_NAME(DepthOfFieldDownsampleComputeType, "DepthOfFieldDownsampleCompute");
ROCKS_SHADER_TYPE_NAME(DepthOfFieldReduceComputeType, "DepthOfFieldReduceCompute");

// 알파 view(색 rgba와 CoC가 다른 텍스처) 차원이다(Bool — setup은 출력 조합에 들어 있다).
inline constexpr char DepthOfFieldAlphaDimension[] = "DEPTH_OF_FIELD_ALPHA";

// setup 출력 조합 차원(0–4)이다: 전체 + half, 전체, half, 알파 전체, 알파 half.
inline constexpr char DepthOfFieldSetupOutputDimension[] = "DEPTH_OF_FIELD_SETUP_OUTPUT";
inline constexpr uint32 DepthOfFieldSetupOutputCount = 5;

// setup 퍼뮤테이션 번호다. full·half 가운데 하나는 참이고, 둘 다 쓰는 판은 알파 view에 없다(half만
// 쓰고 전체 해상도 CoC는 recombine이 깊이에서 다시 구한다).
constexpr uint32 DepthOfFieldSetupPermutation(bool full, bool half, bool alpha) noexcept {
    if (alpha) {
        return half ? 4u : 3u;
    }

    if (full && half) {
        return 0u;
    }

    return half ? 2u : 1u;
}

// setup TAA 차원이다: 출력 크기로 키우는가, 높은 품질(YCoCg·Catmull-Rom)인가. 셋째는 알파다.
inline constexpr char DepthOfFieldTemporalUpsampleDimension[] = "DEPTH_OF_FIELD_TEMPORAL_UPSAMPLE";
inline constexpr char DepthOfFieldTemporalQualityDimension[] = "DEPTH_OF_FIELD_TEMPORAL_QUALITY";
inline constexpr uint32 DepthOfFieldTemporalPermutationCount = 8;

// setup TAA 퍼뮤테이션 번호다(차원 순서 UPSAMPLE, QUALITY, ALPHA).
constexpr uint32 DepthOfFieldTemporalPermutation(bool upsampling, bool highQuality,
                                                 bool alpha) noexcept {
    return (upsampling ? 1u : 0u) | (highQuality ? 2u : 0u) | (alpha ? 4u : 0u);
}

// dilate 방식 차원이다.
inline constexpr char DepthOfFieldDilateModeDimension[] = "DEPTH_OF_FIELD_DILATE_MODE";
enum class DepthOfFieldDilateMode : uint8 {
    // 한 pass가 모든 값을 정한다.
    StandAlone = 0,
    // 전경 최소·배경 최대만 넓힌다.
    MinMax = 1,
    // MinMax의 마지막 결과로 나머지 값을 넓힌다.
    MinAbs = 2,
};
inline constexpr uint32 DepthOfFieldDilateModeCount = 3;

// reduce 차원이다: 밉 0(입력 복사)인가 × 알파 view인가.
inline constexpr char DepthOfFieldReduceFirstDimension[] = "DEPTH_OF_FIELD_REDUCE_FIRST";

// reduce 퍼뮤테이션 번호다(차원 순서 REDUCE_FIRST, ALPHA).
constexpr uint32 DepthOfFieldReducePermutation(bool firstMip, bool alpha) noexcept {
    return (firstMip ? 1u : 0u) | (alpha ? 2u : 0u);
}

// 모든 DOF CS의 thread group 한 변이다.
inline constexpr uint32 DepthOfFieldGroupSide = 8;

} // namespace rocks::render
