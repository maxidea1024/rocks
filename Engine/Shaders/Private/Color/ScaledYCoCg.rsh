// 블록 압축용 YCoCg 색이다(Docs/Design/VirtualTexture 2.4절). 밝기는 알파에, 두 색차는 r·g에, 블록마다
// 고른 색차의 배율은 b에 넣는다. 색차가 작은 블록은 배율로 키워 5·6 bit 끝점의 정밀도를 다 쓴다.
//
// 근거: van Waveren, Castaño, "Real-Time YCoCg-DXT Compression", 2007. 식과 배치는 UE
// VirtualTextureUnpackBaseColorYCoCg와 같다.
#pragma once

// 색차 0의 자리다. 128/255는 8 bit 값으로 정확히 나타난다.
static const float YCoCgChromaCenter = 128.0 / 255.0;
// b에 (배율 − 1)을 적는 단위다. 5 bit 끝점의 한 눈금이고 배율 1·2·4가 모두 정확히 들어간다.
static const float YCoCgScaleStep = 8.0 / 255.0;

// 색 → (Y, Co + 가운데, Cg + 가운데)다. [0, 1]인 색의 결과는 모두 [0, 1]이다.
float3 EncodeYCoCg(float3 color) {
    return float3(dot(color, float3(0.25, 0.5, 0.25)),
                  dot(color, float3(0.5, 0.0, -0.5)) + YCoCgChromaCenter,
                  dot(color, float3(-0.25, 0.5, -0.25)) + YCoCgChromaCenter);
}

// 가운데에서 가장 먼 색차의 거리로 고르는 배율(1·2·4)이다. 키운 색차가 [0, 1]을 넘지 않는다.
float ChooseYCoCgScale(float largestChroma) {
    if (largestChroma <= 31.75 / 255.0) {
        return 4.0;
    }

    return largestChroma <= 63.5 / 255.0 ? 2.0 : 1.0;
}

// 텍스처에서 읽은 (Co, Cg, 배율, Y)를 색으로 되돌린다. b가 0이면 배율 1이라, 압축하지 않은 텍스처는 b에
// 0을 적으면 된다.
float3 DecodeScaledYCoCg(float4 packed) {
    float2 chroma = (packed.rg - YCoCgChromaCenter) / (packed.b / YCoCgScaleStep + 1.0);
    return float3(packed.a + chroma.x - chroma.y, packed.a + chroma.y,
                  packed.a - chroma.x - chroma.y);
}
