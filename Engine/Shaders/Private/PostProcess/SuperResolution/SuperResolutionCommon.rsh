// temporal super resolution pass가 함께 쓰는 상수와 화면·깊이 함수다(Docs/Design/Renderer 54.2절). 안쪽 텍스처의
// 사각형은 (0, 0)에서 시작한다. 장면 텍스처만 view 사각형 min(tsrInputRect.xy)을 더해 읽는다.
#pragma once

#include "/Engine/Private/PostProcess/SuperResolution/SuperResolutionEncoding.rsh"
#include "/Engine/Shared/VelocityLayout.h"
#include "/Engine/Generated/RendererShaders/SuperResolutionConstants.rsh"

bool SuperResolutionHas(uint flag) {
    return (tsrFlags.x & flag) != 0u;
}

bool SuperResolutionInside(int2 pixel, int2 size) {
    return all(pixel >= int2(0, 0)) && all(pixel < size);
}

int2 SuperResolutionClamp(int2 pixel) {
    return clamp(pixel, int2(0, 0), tsrInputRect.zw - 1);
}

float2 SuperResolutionScreen(float2 viewportUv) {
    return float2(viewportUv.x * 2.0 - 1.0, 1.0 - viewportUv.y * 2.0);
}

// 장면 색 위에 별도 반투명(rgb 색, a 투과)을 합성한다(54.3절, UE ComposeTranslucency).
float4 SuperResolutionCompose(float4 opaque, float4 translucency) {
    const float alpha =
        SuperResolutionHas(SUPER_RESOLUTION_FLAG_PASSTHROUGH_ALPHA) ? opaque.a : opaque.a * translucency.a;
    return float4(opaque.rgb * translucency.a + translucency.rgb, alpha);
}

// 비교 공간(SMCS)에서 채널 셋의 평균이다. 깜박임과 밝기 선을 이 값으로 본다.
float SuperResolutionMeasureLuma(float3 color) {
    const float3 bounded = min(TemporalPositive(color), SuperResolutionMaxInput);
    return dot(SuperResolutionToMeasure(bounded * tsrJitterScale.w), float3(1.0, 1.0, 1.0) / 3.0);
}

// ---- 깊이 ----

float SuperResolutionViewDepth(float deviceZ) {
    return (tsrDepth.y - deviceZ * tsrDepth.w) / max(deviceZ * tsrDepth.z - tsrDepth.x, 1.0e-10);
}

float SuperResolutionDeviceZ(float depth) {
    return (tsrDepth.x * depth + tsrDepth.y) / (tsrDepth.z * depth + tsrDepth.w);
}

// 그 깊이에서 화소 반지름(cm)이다.
float SuperResolutionPixelRadius(float depth) {
    return tsrViewPlane.z * (tsrViewPlane.w != 0.0 ? 1.0 : depth);
}

// 화면 위치와 깊이의 view 공간 위치다.
float3 SuperResolutionViewPosition(float2 screen, float depth) {
    return float3(screen * tsrViewPlane.xy * (tsrViewPlane.w != 0.0 ? 1.0 : depth), depth);
}

// 화소 지름만큼 멀어질 때의 device Z 변화다. 이보다 작은 차이는 한 표면으로 본다.
float SuperResolutionDepthError(float deviceZ) {
    const float depth = SuperResolutionViewDepth(deviceZ);
    return max(abs(SuperResolutionDeviceZ(depth + 2.0 * SuperResolutionPixelRadius(depth)) - deviceZ), 1.0e-30);
}

// ---- 되살린 이력 ----

// 멈춘 표면이 되살릴 프레임에 있던 view UV다(54.4절 4항). 카메라 뒤였으면 화면 밖 값이다.
float2 SuperResolutionResurrectedUv(float2 uv, float deviceZ) {
    const float4 clip = mul(float4(SuperResolutionScreen(uv), deviceZ, 1.0), tsrClipToResurrectedClip);
    const float2 projected = clip.xy / max(clip.w, 1.0e-6);
    return clip.w > 1.0e-6 ? float2(projected.x * 0.5 + 0.5, 0.5 - projected.y * 0.5) : float2(-1.0, -1.0);
}

// ---- bilinear ----

// 텍스처 좌표(화소, 중심이 .5)의 bilinear 네 texel이다.
struct SuperResolutionBilinear {
    int2 corner;
    float2 fraction;
};

SuperResolutionBilinear SuperResolutionBilinearAt(float2 position) {
    SuperResolutionBilinear result;
    const float2 shifted = position - 0.5;
    result.corner = int2(floor(shifted));
    result.fraction = shifted - floor(shifted);
    return result;
}

int2 SuperResolutionBilinearPixel(SuperResolutionBilinear at, uint index) {
    return at.corner + int2(int(index & 1u), int(index >> 1u));
}

float SuperResolutionBilinearWeight(SuperResolutionBilinear at, uint index) {
    const float x = (index & 1u) != 0u ? at.fraction.x : 1.0 - at.fraction.x;
    const float y = (index >> 1u) != 0u ? at.fraction.y : 1.0 - at.fraction.y;
    return x * y;
}

// 이력 하나의 유효도([0, 1])를 bilinear로 읽는다. size는 크기와 역수다.
float SuperResolutionSampleValidity(Texture2D<float> source, float4 size, float2 uv) {
    const float2 position = clamp(uv * size.xy, float2(0.5, 0.5), size.xy - 0.5);
    const SuperResolutionBilinear at = SuperResolutionBilinearAt(position);
    const int2 limit = int2(size.xy) - 1;
    float validity = 0.0;
    [unroll] for (uint index = 0u; index < 4u; ++index) {
        const int2 texel = clamp(SuperResolutionBilinearPixel(at, index), int2(0, 0), limit);
        validity += source.Load(int3(texel, 0)) * SuperResolutionBilinearWeight(at, index);
    }

    return validity;
}

// 이력 양자화에 쓰는 화소·프레임 난수([0, 1))다.
float2 SuperResolutionRandom(int2 pixel) {
    return float2(TemporalRand3DPCG16(int3(pixel, int(tsrFlags.y))).xy) * TemporalRand16Scale;
}

// 프레임 번호를 줄이지 않은 난수다. 확률로 잊는 이력에 쓴다(여덟 값만 돌면 잊지 않는 화소가 남는다).
float2 SuperResolutionFrameRandom(int2 pixel) {
    return float2(TemporalRand3DPCG16(int3(pixel, int(tsrFlags.w))).xy) * TemporalRand16Scale;
}

// 형식의 상대 오차 안에서 흔든다(누적한 색이 한쪽으로 밀리지 않게). error는 채널마다의 상대 오차다.
float3 SuperResolutionDither(float3 color, float3 error, float random) {
    const float3 span = asfloat(asuint(color * error) & ~TemporalMantissaMask);
    return color + span * random;
}
