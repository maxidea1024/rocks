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
// 조리개 모양 LUT, 흐린 층 모으기, 모은 결과의 잡음 지우기 CS다.
ROCKS_SHADER_TYPE_NAME(DepthOfFieldBokehLutComputeType, "DepthOfFieldBokehLutCompute");
ROCKS_SHADER_TYPE_NAME(DepthOfFieldGatherComputeType, "DepthOfFieldGatherCompute");
ROCKS_SHADER_TYPE_NAME(DepthOfFieldPostfilterComputeType, "DepthOfFieldPostfilterCompute");
// 흩뿌릴 밝은 점을 고르는 CS, 간접 그리기 인자로 묶는 CS, 조리개 모양으로 그리는 VS·PS다.
ROCKS_SHADER_TYPE_NAME(DepthOfFieldScatterSelectComputeType, "DepthOfFieldScatterSelectCompute");
ROCKS_SHADER_TYPE_NAME(DepthOfFieldScatterPackComputeType, "DepthOfFieldScatterPackCompute");
ROCKS_SHADER_TYPE_NAME(DepthOfFieldScatterVertexType, "DepthOfFieldScatterVertex");
ROCKS_SHADER_TYPE_NAME(DepthOfFieldScatterPixelType, "DepthOfFieldScatterPixel");
// 흐린 층을 전체 해상도 장면 색에 얹는 CS다.
ROCKS_SHADER_TYPE_NAME(DepthOfFieldRecombineComputeType, "DepthOfFieldRecombineCompute");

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

// 조리개 모양 LUT의 형식(DepthOfFieldBokehLutConstants::lutOptions.x)과 한 변이다.
enum class DepthOfFieldBokehLutFormat : uint8 {
    // 방향 → CoC 반경 1이 닿는 거리다. 중심이 UV (0, 0)이다.
    EdgeFactor = 0,
    // 전체 해상도 픽셀 offset → 그 자리에 닿는 데 드는 CoC 반경이다. 중심이 texel (16, 16)이다.
    PixelToCoc = 1,
    // 정사각 고리의 자리 → gather 표본 위치(고리 간격 1)다. 중심이 texel (16, 16)이다.
    GatherOffset = 2,
};
inline constexpr uint32 DepthOfFieldBokehLutSize = 32;

// gather 차원이다: 층과 품질, 조리개 모양이 원이 아닌가, 알파다.
inline constexpr char DepthOfFieldGatherKindDimension[] = "DEPTH_OF_FIELD_GATHER_KIND";
inline constexpr char DepthOfFieldGatherBokehDimension[] = "DEPTH_OF_FIELD_GATHER_BOKEH";
enum class DepthOfFieldGatherKind : uint8 {
    ForegroundLow = 0,
    Foreground = 1,
    // 전경 뒤에 가려진 자리를 채울 색이다. 조리개 모양은 쓰지 않는다.
    ForegroundHoleFilling = 2,
    SlightOutOfFocus = 3,
    BackgroundLow = 4,
    // 밝은 점 흩뿌리기가 비교할 가림도 쓴다.
    Background = 5,
    BackgroundCinematic = 6,
};
inline constexpr uint32 DepthOfFieldGatherKindCount = 7;
inline constexpr uint32 DepthOfFieldGatherPermutationCount = DepthOfFieldGatherKindCount * 4;

// gather 퍼뮤테이션 번호다(차원 순서 KIND, BOKEH, ALPHA).
constexpr uint32 DepthOfFieldGatherPermutation(DepthOfFieldGatherKind kind, bool bokeh,
                                               bool alpha) noexcept {
    return static_cast<uint32>(kind) +
           DepthOfFieldGatherKindCount * ((bokeh ? 1u : 0u) | (alpha ? 2u : 0u));
}

// 컴파일하는 gather 퍼뮤테이션인가다(구멍 메움 × 조리개 모양은 없다 — 스물여섯 개다).
constexpr bool DepthOfFieldGatherPermutationCompiled(uint32 permutation) noexcept {
    const uint32 kind = permutation % DepthOfFieldGatherKindCount;
    const bool bokeh = (permutation / DepthOfFieldGatherKindCount & 1u) != 0;
    return permutation < DepthOfFieldGatherPermutationCount &&
           !(bokeh && kind == static_cast<uint32>(DepthOfFieldGatherKind::ForegroundHoleFilling));
}

// postfilter 차원이다: 최댓값인가(거짓이면 중앙값). 둘째는 알파다.
inline constexpr char DepthOfFieldPostfilterMaxDimension[] = "DEPTH_OF_FIELD_POSTFILTER_MAX";
inline constexpr uint32 DepthOfFieldPostfilterPermutationCount = 4;

// postfilter 퍼뮤테이션 번호다(차원 순서 POSTFILTER_MAX, ALPHA).
constexpr uint32 DepthOfFieldPostfilterPermutation(bool maximum, bool alpha) noexcept {
    return (maximum ? 1u : 0u) | (alpha ? 2u : 0u);
}

// 흩뿌리기 PS 차원이다: 렌즈 효과(Petzval 변환·렌즈 통·가림판)를 거는가, 조리개 모양 LUT를
// 따르는가, 배경 가림을 비교하는가다. VS의 차원은 첫째뿐이다(번호 = 거는가).
inline constexpr char DepthOfFieldScatterLensDimension[] = "DEPTH_OF_FIELD_SCATTER_LENS";
inline constexpr char DepthOfFieldScatterBokehDimension[] = "DEPTH_OF_FIELD_SCATTER_BOKEH";
inline constexpr char DepthOfFieldScatterOcclusionDimension[] = "DEPTH_OF_FIELD_SCATTER_OCCLUSION";
inline constexpr uint32 DepthOfFieldScatterVertexPermutationCount = 2;
inline constexpr uint32 DepthOfFieldScatterPermutationCount = 8;

// 흩뿌리기 PS 퍼뮤테이션 번호다(차원 순서 SCATTER_LENS, SCATTER_BOKEH, SCATTER_OCCLUSION).
constexpr uint32 DepthOfFieldScatterPermutation(bool lens, bool bokeh, bool occlusion) noexcept {
    return (lens ? 1u : 0u) | (bokeh ? 2u : 0u) | (occlusion ? 4u : 0u);
}

// PS 퍼뮤테이션과 같이 쓰는 VS 퍼뮤테이션 번호다.
constexpr uint32 DepthOfFieldScatterVertexPermutation(uint32 pixelPermutation) noexcept {
    return pixelPermutation % DepthOfFieldScatterVertexPermutationCount;
}

// 합치기 차원이다: 품질(0 전체 해상도 모으기 없음, 1·2 표본 쌍 12·16개), 전경 층·배경 층이 있는가,
// 조리개 모양이 원이 아닌가, 알파다.
inline constexpr char DepthOfFieldRecombineQualityDimension[] = "DEPTH_OF_FIELD_RECOMBINE_QUALITY";
inline constexpr char DepthOfFieldRecombineForegroundDimension[] =
    "DEPTH_OF_FIELD_RECOMBINE_FOREGROUND";
inline constexpr char DepthOfFieldRecombineBackgroundDimension[] =
    "DEPTH_OF_FIELD_RECOMBINE_BACKGROUND";
inline constexpr char DepthOfFieldRecombineBokehDimension[] = "DEPTH_OF_FIELD_RECOMBINE_BOKEH";
inline constexpr uint32 DepthOfFieldRecombineQualityCount = 3;
inline constexpr uint32 DepthOfFieldRecombinePermutationCount =
    DepthOfFieldRecombineQualityCount * 16;

// 합치기 퍼뮤테이션 번호다(차원 순서 QUALITY, FOREGROUND, BACKGROUND, BOKEH, ALPHA).
constexpr uint32 DepthOfFieldRecombinePermutation(uint32 quality, bool foreground, bool background,
                                                  bool bokeh, bool alpha) noexcept {
    return quality + DepthOfFieldRecombineQualityCount * ((foreground ? 1u : 0u) |
                                                          (background ? 2u : 0u) |
                                                          (bokeh ? 4u : 0u) | (alpha ? 8u : 0u));
}

// 컴파일하는 합치기 퍼뮤테이션인가다(품질 0은 조리개 모양이 없고 층이 하나는 있다 — 서른여덟 개다).
constexpr bool DepthOfFieldRecombinePermutationCompiled(uint32 permutation) noexcept {
    const uint32 flags = permutation / DepthOfFieldRecombineQualityCount;
    return permutation < DepthOfFieldRecombinePermutationCount &&
           (permutation % DepthOfFieldRecombineQualityCount != 0 ||
            ((flags & 3u) != 0 && (flags & 4u) == 0));
}

// 모든 DOF CS의 thread group 한 변이다.
inline constexpr uint32 DepthOfFieldGroupSide = 8;

} // namespace rocks::render
