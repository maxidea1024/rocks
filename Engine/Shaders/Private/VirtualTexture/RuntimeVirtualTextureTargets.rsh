// 그린 페이지의 target을 읽어 layer의 값으로 모은다(Docs/Design/VirtualTexture 2.4절, 6.5절). 압축 CS와 정리 CS가 함께
// 쓴다. target의 채널은 6.3절의 표다.
#pragma once

#include "/Engine/Private/Color/TransferFunctions.rsh"
#include "/Engine/Generated/RendererShaders/RuntimeVirtualTextureTargetParameters.rsh"
#include "/Engine/Shared/RuntimeVirtualTexturePass.h"

#if VIRTUAL_TEXTURE_CONTENT == VIRTUAL_TEXTURE_CONTENT_BASE_COLOR_NORMAL_SPECULAR ||        \
    VIRTUAL_TEXTURE_CONTENT == VIRTUAL_TEXTURE_CONTENT_BASE_COLOR_NORMAL_SPECULAR_YCOCG || \
    VIRTUAL_TEXTURE_CONTENT == VIRTUAL_TEXTURE_CONTENT_BASE_COLOR_NORMAL_SPECULAR_MASK_YCOCG
#define VIRTUAL_TEXTURE_CONTENT_HAS_SPECULAR 1
#else
#define VIRTUAL_TEXTURE_CONTENT_HAS_SPECULAR 0
#endif

// 법선 z의 부호를 0이나 1로 만든다. 읽는 쪽은 b × 2 − 1을 부호로 쓴다. z가 0인 값은 127이다.
float RuntimeVirtualTextureNormalSign(float packedZ) {
    return packedZ * 255.0 > 126.5 ? 1.0 : 0.0;
}

float4 LoadRuntimeVirtualTextureTarget0(int2 texel) {
    return runtimeVirtualTextureTarget0.Load(int3(texel, 0));
}

float4 LoadRuntimeVirtualTextureTarget1(int2 texel) {
    return runtimeVirtualTextureTarget1.Load(int3(texel, 0));
}

float4 LoadRuntimeVirtualTextureTarget2(int2 texel) {
    return runtimeVirtualTextureTarget2.Load(int3(texel, 0));
}

// layer 0의 값이다. sRGB 형식인 layer의 색은 여기서 sRGB로 바꾼다. YCoCg 종류는 linear 색이고 a가 없다.
float4 LoadRuntimeVirtualTextureLayer0(int2 texel) {
    const float4 target0 = LoadRuntimeVirtualTextureTarget0(texel);
#if VIRTUAL_TEXTURE_CONTENT == VIRTUAL_TEXTURE_CONTENT_BASE_COLOR
    return float4(LinearToSrgb(target0.rgb), 1.0);
#elif VIRTUAL_TEXTURE_CONTENT == VIRTUAL_TEXTURE_CONTENT_MASK4
    return float4(target0.rgb, LoadRuntimeVirtualTextureTarget1(texel).r);
#elif VIRTUAL_TEXTURE_CONTENT == VIRTUAL_TEXTURE_CONTENT_BASE_COLOR_NORMAL_SPECULAR
    return float4(LinearToSrgb(target0.rgb), LoadRuntimeVirtualTextureTarget1(texel).r);
#elif VIRTUAL_TEXTURE_CONTENT == VIRTUAL_TEXTURE_CONTENT_DISPLACEMENT
    return float4(target0.r, 0.0, 0.0, 1.0);
#else
    return float4(target0.rgb, 1.0);
#endif
}

// layer 1의 값이다.
float4 LoadRuntimeVirtualTextureLayer1(int2 texel) {
#if VIRTUAL_TEXTURE_CONTENT == VIRTUAL_TEXTURE_CONTENT_BASE_COLOR_NORMAL_ROUGHNESS
    return float4(LoadRuntimeVirtualTextureTarget1(texel).rgb, 1.0);
#elif VIRTUAL_TEXTURE_CONTENT == VIRTUAL_TEXTURE_CONTENT_BASE_COLOR_NORMAL_SPECULAR
    const float3 target2 = LoadRuntimeVirtualTextureTarget2(texel).rgb;
    return float4(target2.rg, RuntimeVirtualTextureNormalSign(target2.b),
                  LoadRuntimeVirtualTextureTarget1(texel).g);
#elif VIRTUAL_TEXTURE_CONTENT_HAS_SPECULAR
    return float4(LoadRuntimeVirtualTextureTarget1(texel).rg, 0.0, 1.0);
#else
    return float4(0.0, 0.0, 0.0, 1.0);
#endif
}

// layer 2의 값이다. YCoCg 종류에만 있다.
float4 LoadRuntimeVirtualTextureLayer2(int2 texel) {
#if VIRTUAL_TEXTURE_CONTENT_HAS_SPECULAR
    const float3 target2 = LoadRuntimeVirtualTextureTarget2(texel).rgb;
    const float4 value = float4(target2.rg, RuntimeVirtualTextureNormalSign(target2.b), 1.0);
#if VIRTUAL_TEXTURE_CONTENT == VIRTUAL_TEXTURE_CONTENT_BASE_COLOR_NORMAL_SPECULAR_MASK_YCOCG
    return float4(value.rgb, LoadRuntimeVirtualTextureTarget1(texel).b);
#else
    return value;
#endif
#else
    return float4(0.0, 0.0, 0.0, 1.0);
#endif
}
