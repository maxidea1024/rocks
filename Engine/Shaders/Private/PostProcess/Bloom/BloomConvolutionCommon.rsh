// convolution bloom 셰이더들이 같이 쓰는 식이다(Docs/Design/Renderer 51.8.11절 PP5c).
#pragma once

// 휘도 가중(UE FFT bloom의 BT.709 값)이다.
static const float3 BloomLuminanceWeights = float3(0.2126, 0.7152, 0.0722);
// RGBA16Float이 담는 가장 큰 값이다.
static const float BloomMaxValue = 65504.0;

// 음수와 NaN은 0, 무한대는 가장 큰 값이 된다.
float BloomNonNegative(float value) {
    return value > 0.0 ? min(value, BloomMaxValue) : 0.0;
}

float3 BloomNonNegative(float3 value) {
    return float3(BloomNonNegative(value.r), BloomNonNegative(value.g), BloomNonNegative(value.b));
}
