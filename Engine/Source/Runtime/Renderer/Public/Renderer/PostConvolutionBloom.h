#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <RenderData/PostConvolutionBloomSettings.h>
#include <RenderData/RenderIds.h>
#include <RenderData/ViewBloomSettings.h>

// convolution bloom의 크기 계획과 커널 규칙이다(Docs/Design/Renderer 51.8.11절 PP5c — UE
// PostProcessFFTBloom.cpp). GPU pass는 Renderer/PostConvolutionBloomGpu.h다.
//
// 사용 예(view 하나):
//   render::ConvolutionBloomPlan plan;
//   if (render::PlanConvolutionBloom(renderSize, view.post, view.bloomSettings, 4096, plan)) {
//       // plan.imageSize 크기로 bloom을 만든다.
//   }
namespace rocks::render {

struct PostSettings;

inline constexpr float MinBloomScreenPercentage = 10.0f;
inline constexpr float MaxBloomScreenPercentage = 100.0f;
// 커널 분석 pass가 texel 하나로 줄이는 입력의 한 변이다.
inline constexpr int32 BloomReduceSide = 8;

// 설정이 범위 안인지 본다. 범위 밖이면 이유(영어, 정적 문자열)를, 맞으면 null을 준다.
ROCKS_RENDERER_API const char*
ValidateBloomSettings(const ViewBloomSettings& settings, BloomMethod method,
                      const PostConvolutionBloomSettings& bloom) noexcept;

// convolution bloom을 그리는 설정인가다: 방식이 Convolution이고 bloomIntensity와
// convolutionBloom.intensity가 0보다 크다.
ROCKS_RENDERER_API bool ConvolutionBloomEnabled(const PostSettings& settings) noexcept;

// view 하나의 크기 계획이다. 첫 축은 먼저 변환하는 축이다.
struct ConvolutionBloomPlan {
    // bloom을 만드는 그림의 크기다.
    IntVec2 imageSize;
    // 입력 장면 색을 줄이는 단(0 = render 크기, 1 = 1/2, 2 = 1/4, 3 = 1/8)이다.
    uint32 sourceExponent = 0;
    // 화면의 x·y축 변환 길이(2의 거듭제곱)다.
    IntVec2 frequencySize;
    // 첫 축이 화면의 y축인가다.
    bool verticalFirst = false;
    // 화면에서 커널 한 변의 픽셀 수(1 이상)다.
    float kernelPixels = 1.0f;

    int32 FirstLength() const noexcept {
        return verticalFirst ? frequencySize.y : frequencySize.x;
    }

    int32 SecondLength() const noexcept {
        return verticalFirst ? frequencySize.x : frequencySize.y;
    }

    int32 FirstImage() const noexcept {
        return verticalFirst ? imageSize.y : imageSize.x;
    }

    int32 SecondImage() const noexcept {
        return verticalFirst ? imageSize.x : imageSize.y;
    }

    bool operator==(const ConvolutionBloomPlan&) const noexcept = default;
};

// view의 계획이다. maxLength는 장치가 한 번에 변환하는 가장 긴 줄(2의 거듭제곱)이다. 그림이 그
// 길이에 들지 않으면 그림을 줄인다. 그리지 않는 설정이나 빈 크기면 거짓이다.
ROCKS_RENDERER_API bool PlanConvolutionBloom(IntVec2 renderSize, const PostSettings& settings,
                                             const ViewBloomSettings& view, int32 maxLength,
                                             ConvolutionBloomPlan& out) noexcept;

// 커널 그림을 살피는 값이다.
struct BloomKernelSurvey {
    // view 픽셀 하나가 커널에서 차지하는 지름(커널 texel, 1 이상)이다.
    float diameter = 1.0f;
    // 가운데 둘레를 살피는 정사각형의 한 변(출력 texel, 하나가 BloomReduceSide²)이다.
    int32 windowTiles = 2;
    // 음수 좌표를 없애려고 더하는 커널 크기의 배수다.
    IntVec2 wrap;
    // 커널을 반으로 줄이는 횟수다.
    uint32 halvings = 0;
};

ROCKS_RENDERER_API BloomKernelSurvey SurveyBloomKernel(IntVec2 kernelSize,
                                                       float kernelPixels) noexcept;

// 채널마다 장면과 bloom에 곱할 배율이다. 둘의 합은 커널의 색조(가장 센 채널이 1)다. intensity는
// scatterDispersion × bloomIntensity × convolutionBloom.intensity다. GPU는
// BloomConvolutionApply.rsf가 같은 식으로 계산한다.
struct ConvolutionBloomApply {
    float scene[3] = {1.0f, 1.0f, 1.0f};
    float bloom[3] = {0.0f, 0.0f, 0.0f};
};

ROCKS_RENDERER_API ConvolutionBloomApply ComputeConvolutionBloomApply(const float (&center)[3],
                                                                      const float (&scatter)[3],
                                                                      float intensity) noexcept;

ROCKS_RENDERER_API float ConvolutionBloomIntensity(const PostSettings& settings) noexcept;

// 저작한 커널이 없을 때 쓰는 내장 커널(RGBA16Float)이다.
inline constexpr int32 BuiltinBloomKernelSize = 256;
inline constexpr usize BuiltinBloomKernelValues =
    static_cast<usize>(BuiltinBloomKernelSize) * static_cast<usize>(BuiltinBloomKernelSize) * 4;

// out(BuiltinBloomKernelValues 이상)에 내장 커널을 half float로 쓴다. 늘 같은 그림이다. 작으면
// 거짓이다.
ROCKS_RENDERER_API bool MakeBuiltinBloomKernel(Span<uint16> out) noexcept;

// 커널 스펙트럼을 다시 쓸 수 있는지 정하는 값이다. 모두 같으면 같은 스펙트럼이다.
struct BloomKernelKey {
    // 커널 텍스처와 밉 0 크기, 밉 수다(streaming이 바꾼다). 내장 커널이면 빈 ref다.
    RenderTextureRef texture;
    IntVec2 textureSize;
    uint32 textureMips = 1;
    ConvolutionBloomPlan plan;

    bool operator==(const BloomKernelKey& other) const noexcept {
        return texture == other.texture && textureSize == other.textureSize &&
               textureMips == other.textureMips && plan == other.plan;
    }
};

} // namespace rocks::render
