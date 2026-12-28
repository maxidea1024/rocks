// GPU 블록 압축이 함께 쓰는 값이다(Docs/Design/VirtualTexture 4.1절). 블록은 텍스처의 4 × 4 texel이고
// 배열의 y × 4 + x번이 texel (x, y)다. 결과는 메모리에 놓이는 차례의 32 bit word다: 8 byte 블록은
// uint2, 16 byte 블록은 uint4다. 16 byte 블록은 RGBA32Uint 텍스처에 그대로, 8 byte 블록은
// SplitBlockWords로 나눠 RGBA16Uint 텍스처에 적는다. 그 텍스처의 texel 하나를 압축 텍스처의 블록 하나로
// 복사한다(CommandContext::CopyTextureRegion).
#pragma once

#include "/Engine/Private/Color/ScaledYCoCg.rsh"

static const uint BlockSide = 4u;
static const uint BlockTexels = 16u;

// 8 byte 블록을 RGBA16Uint texel로 나눈다. OpenGL ES는 RG32Uint 저장 이미지가 없다.
uint4 SplitBlockWords(uint2 block) {
    return uint4(block.x & 0xffffu, block.x >> 16u, block.y & 0xffffu, block.y >> 16u);
}

// 블록의 색을 YCoCg로 바꾼다. chroma는 (Co, Cg, 배율 칸), luma는 Y이고, 색차는 블록에서 가장 큰
// 색차에 맞춘 배율로 키운다. DecodeScaledYCoCg가 되돌린다.
void ScaleYCoCgBlock(float3 colors[16], out float3 chroma[16], out float luma[16]) {
    float largest = 0.0;
    uint texel;
    for (texel = 0u; texel < BlockTexels; ++texel) {
        float3 encoded = EncodeYCoCg(saturate(colors[texel]));
        float2 centered = encoded.yz - YCoCgChromaCenter;
        luma[texel] = encoded.x;
        chroma[texel] = float3(centered, 0.0);
        largest = max(largest, max(abs(centered.x), abs(centered.y)));
    }

    float scale = ChooseYCoCgScale(largest);
    for (texel = 0u; texel < BlockTexels; ++texel) {
        chroma[texel] = float3(chroma[texel].xy * scale + YCoCgChromaCenter,
                               (scale - 1.0) * YCoCgScaleStep);
    }
}
