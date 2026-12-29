// 가상 텍스처 layer의 값에서 속성을 푼다(Docs/Design/VirtualTexture 2.4절의 표 — UE VirtualTextureUnpack*). 쓰는 쪽은
// RuntimeVirtualTextureTargets.rsh와 압축 셰이더다. content는 VIRTUAL_TEXTURE_CONTENT_*이고, 어느 layer를 읽는지는
// 부르는 쪽이 정한다(C++ VirtualTextureLayersOf).
//
// 사용 예:
//   const float3 color = UnpackRuntimeVirtualTextureBaseColor(content, layer0Value);
#pragma once

#include "/Engine/Private/Color/ScaledYCoCg.rsh"
#include "/Engine/Private/Color/TransferFunctions.rsh"
#include "/Engine/Shared/RuntimeVirtualTexturePass.h"

// 0과 1로 적은 xy와 z의 부호에서 법선을 만든다. 127/255가 정확히 0이다.
float3 UnpackRuntimeVirtualTextureNormalParts(float2 packedXy, float packedSign) {
    const float2 xy = packedXy * (255.0 / 127.0) - 1.0;
    const float z = sqrt(saturate(1.0 - dot(xy, xy))) * (packedSign * 2.0 - 1.0);
    return float3(xy, z);
}

float3 UnpackRuntimeVirtualTextureBaseColor(uint content, float4 layer0) {
    if (content == VIRTUAL_TEXTURE_CONTENT_BASE_COLOR_NORMAL_SPECULAR_YCOCG ||
        content == VIRTUAL_TEXTURE_CONTENT_BASE_COLOR_NORMAL_SPECULAR_MASK_YCOCG) {
        return DecodeScaledYCoCg(layer0);
    }

    // sRGB 형식이 아닌 텍스처에 sRGB로 바꾼 값을 담는 종류다. 나머지 종류는 장치가 linear로 읽어 준다.
    if (content == VIRTUAL_TEXTURE_CONTENT_BASE_COLOR_NORMAL_ROUGHNESS) {
        return SrgbToLinear(layer0.rgb);
    }

    return layer0.rgb;
}

// first와 second는 C++ VirtualTextureLayersOf(content, Normal)가 정한 차례의 layer 값이다.
float3 UnpackRuntimeVirtualTextureNormal(uint content, float4 first, float4 second) {
    if (content == VIRTUAL_TEXTURE_CONTENT_BASE_COLOR_NORMAL_SPECULAR) {
        return UnpackRuntimeVirtualTextureNormalParts(float2(first.a, second.a), second.b);
    }

    if (content == VIRTUAL_TEXTURE_CONTENT_BASE_COLOR_NORMAL_ROUGHNESS) {
        // 부호를 담지 않는다. 늘 양수다.
        return UnpackRuntimeVirtualTextureNormalParts(first.rb, 1.0);
    }

    return UnpackRuntimeVirtualTextureNormalParts(first.rg, second.b);
}
