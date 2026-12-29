// 다층 화소의 정적 조명 상태와 정적 그림자 채널이다(Docs/Design/Renderer 30.7.6절 RS7e5c). 머리에는 상태 두 bit를 두고,
// 채널 넷은 uint 하나로 묶어 화소 데이터 배열의 마지막 장에 둔다. 그 장은 GBuffer E를 쓰는 view에만 있다.
//
// 사용 예:
//   header.flags |= LayeredStaticLightingFlags(StaticLightingPolicyMarks(MaterialPassInstance.flags)); // base pass
//   data.staticLightingMarks = LayeredStaticLightingMarks(layered.header.flags);                       // 해독 pass
//   shadows = LoadLayeredStaticShadows(layeredSurface, marks, pixel);                                  // 해독·조명 pass
#pragma once

#include "/Engine/Private/Deferred/GBufferShadingModel.rsh"
#include "/Engine/Private/Math/BitPacking.rsh"
#include "/Engine/Shared/LayeredSurfaceLayout.h"

// GBuffer B 알파의 표지(GBufferStaticLightingMarksMask)를 머리 bit로 옮긴다.
uint LayeredStaticLightingFlags(uint marks) {
    uint state = LayeredStaticLightingNone;
    if ((marks & GBufferStaticLightingBit) != 0u) {
        state = LayeredStaticLightingLightmap;
    } else if ((marks & GBufferSingleSampleShadowBit) != 0u) {
        state = LayeredStaticLightingVolumeShadow;
    } else if ((marks & GBufferBaseSkyDiffuseBit) != 0u) {
        state = LayeredStaticLightingVolume;
    }

    return state << LayeredStaticLightingShift;
}

// LayeredStaticLightingFlags의 역이다.
uint LayeredStaticLightingMarks(uint flags) {
    const uint state = ExtractBits(flags, LayeredStaticLightingShift, LayeredStaticLightingBits);
    uint marks = 0u;
    if (state == LayeredStaticLightingLightmap) {
        marks = GBufferStaticLightingBit;
    } else if (state == LayeredStaticLightingVolume) {
        marks = GBufferBaseSkyDiffuseBit;
    } else if (state == LayeredStaticLightingVolumeShadow) {
        marks = GBufferBaseSkyDiffuseBit | GBufferSingleSampleShadowBit;
    }

    return marks;
}

// 화소의 정적 그림자 채널 넷이다(1 = 빛). 채널을 갖는 표지의 화소만 읽는다. 표지가 없는 화소의 값은 정해지지 않는다.
float4 LoadLayeredStaticShadows(Texture2DArray<uint> layeredWords, uint marks, uint2 pixel) {
    float4 shadows = float4(1.0, 1.0, 1.0, 1.0);
    [branch] if ((marks & (GBufferStaticLightingBit | GBufferSingleSampleShadowBit)) != 0u) {
        uint width = 0u;
        uint height = 0u;
        uint slices = 0u;
        layeredWords.GetDimensions(width, height, slices);
        shadows = UnpackRGBA8Unorm(layeredWords.Load(int4(int2(pixel), int(slices) - 1, 0)));
    }

    return shadows;
}
