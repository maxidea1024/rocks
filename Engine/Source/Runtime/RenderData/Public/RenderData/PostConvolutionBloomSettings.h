#pragma once

#include <Base/Types.h>
#include <RenderData/RenderIds.h>

// convolution bloom의 view 설정이다(Docs/Design/Renderer 51.8.11절 PP5c — UE FPostProcessSettings
// BloomConvolution*, 기본값은 Engine/Private/Scene.cpp). 전체 세기는
// PostSettings::bloomIntensity다.
//
// 사용 예(화면 절반 크기의 별 모양으로 번지게 한다):
//   render::PostSettings post;
//   post.bloomMethod = render::BloomMethod::Convolution;
//   post.convolutionBloom.kernel = starTexture;
//   post.convolutionBloom.size = 0.5f;
//   desc.post = post;
namespace rocks::render {

// bloom 방식이다(UE EBloomMethod).
enum class BloomMethod : uint8 {
    // 크기가 다른 Gaussian 여섯을 더한다. 빠르다.
    Standard = 0,
    // 커널 그림을 장면의 픽셀마다 찍은 것과 같은 결과를 FFT로 구한다. 에너지가 보존된다.
    Convolution = 1
};

inline constexpr BloomMethod LastBloomMethod = BloomMethod::Convolution;

struct PostConvolutionBloomSettings {
    // 밝은 점 하나가 번지는 모양(2D 색 텍스처의 밉 0)이다. 가장 밝은 texel이 가운데이고, 가운데에
    // 모인 에너지는 번지지 않고 장면에 남는다. 빈 ref나 쓸 수 없는 텍스처면 내장 모양이다.
    RenderTextureRef kernel;
    // bloomIntensity에 곱하는 세기(0 이상)와 번지는 에너지의 배율(0 이상)이다.
    float intensity = 1.0f;
    float scatterDispersion = 1.0f;
    // 커널 한 변 ÷ 화면의 긴 변([0, 1])이다.
    float size = 1.0f;
    // 휘도가 min을 넘는 픽셀을 min(multiplier × (휘도 − min) + min, max)로 키운 뒤 번지게 한다(0
    // 이상, 노출 전 배율이 걸린 값 기준).
    float preFilterMin = 7.0f;
    float preFilterMax = 15000.0f;
    float preFilterMultiplier = 15.0f;
    // 화면 밖에 두는 여백 ÷ (긴 변 ÷ 2)의 상한([0, 1])이다. 작으면 메모리가 줄지만 커널이 이보다
    // 크면 반대쪽 가장자리로 번질 수 있다. 0이면 size만 쓴다.
    float bufferScale = 0.133f;
};

} // namespace rocks::render
