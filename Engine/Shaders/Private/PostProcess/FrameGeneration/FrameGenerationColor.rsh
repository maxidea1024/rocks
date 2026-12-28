// 프레임 생성이 장면 층의 색을 읽고 쓰는 식이다(Docs/Design/Renderer 57.3절 D6, 57.5절). optical flow와 보간이
// 같은 값을 보도록 두 콜백이 함께 쓴다. 장면 층은 선형 sRGB 원색이고, SDR 창에서는 1.0이 paper white다.
#pragma once

#include "/Engine/Private/Color/TransferFunctions.rsh"

// 전달 함수 번호다(C++ OpticalFlowTransferSdr·OpticalFlowTransferScRgb).
static const uint FrameGenerationTransferSdr = 0u;
static const uint FrameGenerationTransferScRgb = 2u;
// 색을 자르는 위쪽 끝이다(half의 최댓값). 무한대가 뒤의 계산에 들어가지 않는다.
static const float FrameGenerationMaxColor = 65504.0;
// scRGB의 1.0에 해당하는 휘도(nit)다.
static const float FrameGenerationScRgbWhite = 80.0;

// 장면 층의 색을 FidelityFX가 다루는 값으로 바꾼다: SDR은 sRGB로 부호화하고 scRGB는 그대로 둔다. sRGB 밖의 색은
// scRGB에서 음수이므로 부호를 지킨다. NaN은 0이고 무한대는 half의 최댓값이다(clamp은 NaN의 결과가 정해지지
// 않는다. max와 min은 NaN이 아닌 쪽을 돌려준다).
float3 EncodeFrameGenerationColor(float3 color, uint transferFunction) {
    const float3 positive = min(max(color, 0.0), FrameGenerationMaxColor);
    if (transferFunction == FrameGenerationTransferSdr) {
        return LinearToSrgb(positive);
    }

    return positive - min(max(-color, 0.0), FrameGenerationMaxColor);
}

// 휘도를 구할 때만 쓰는 값이다. FidelityFX는 scRGB에서 최소 휘도를 빼므로 그보다 어두운 색이 음수가 되지 않게
// 자른다. 화면에 내는 색에는 쓰지 않는다(음수인 색을 잃는다).
float3 EncodeFrameGenerationLumaColor(float3 color, uint transferFunction, float minimumLuminance) {
    const float3 encoded = EncodeFrameGenerationColor(color, transferFunction);
    return transferFunction == FrameGenerationTransferScRgb
               ? max(encoded, max(minimumLuminance, 0.0) / FrameGenerationScRgbWhite)
               : encoded;
}

// EncodeFrameGenerationColor가 돌려준 값을 장면 층의 색으로 되돌린다.
float3 DecodeFrameGenerationColor(float3 encoded, uint transferFunction) {
    return transferFunction == FrameGenerationTransferSdr ? SrgbToLinear(encoded) : encoded;
}
