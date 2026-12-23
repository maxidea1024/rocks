// 셰이더 안 글자·숫자 찍기다(Docs/Design/Renderer 51.4.5절 PP1e1 — UE MiniFontCommon.ush를 옮긴 것).
// MiniFontTexture는 R8Unorm 768 × 8(ASCII 32–127, 글자마다 8 × 8 — Renderer/MiniFont.h 코드 표)이다.
// 파라미터 구조체로 텍스처를 선언한 셰이더는 include 전에 MINI_FONT_TEXTURE로 그 이름을 준다.
// UE와 다른 점 하나: 글자 칸 밖 표본(그림자 칸의 −1 열·행)은 장치마다 다른 범위 밖 Load 대신 0이다.
#pragma once

#if !defined(MINI_FONT_TEXTURE)
Texture2D<float4> MiniFontTexture;
#define MINI_FONT_TEXTURE MiniFontTexture
#endif

// 글자 한 변(픽셀 — UE NATIVE_CHARACTER_RES)과 글자 범위다.
static const int MiniFontCharacterRes = 8;
static const int MiniFontFirstCode = 32;
static const int MiniFontLastCode = 127;

// 셰이더가 찍는 ASCII 글자다(UE _0_ … 매크로).
static const int MiniFontChar0 = 48;
static const int MiniFontChar1 = 49;
static const int MiniFontChar2 = 50;
static const int MiniFontChar3 = 51;
static const int MiniFontChar4 = 52;
static const int MiniFontChar5 = 53;
static const int MiniFontChar6 = 54;
static const int MiniFontChar7 = 55;
static const int MiniFontChar8 = 56;
static const int MiniFontChar9 = 57;
static const int MiniFontCharA = 65;
static const int MiniFontCharB = 66;
static const int MiniFontCharC = 67;
static const int MiniFontCharD = 68;
static const int MiniFontCharE = 69;
static const int MiniFontCharF = 70;
static const int MiniFontCharG = 71;
static const int MiniFontCharH = 72;
static const int MiniFontCharI = 73;
static const int MiniFontCharJ = 74;
static const int MiniFontCharK = 75;
static const int MiniFontCharL = 76;
static const int MiniFontCharM = 77;
static const int MiniFontCharN = 78;
static const int MiniFontCharO = 79;
static const int MiniFontCharP = 80;
static const int MiniFontCharQ = 81;
static const int MiniFontCharR = 82;
static const int MiniFontCharS = 83;
static const int MiniFontCharT = 84;
static const int MiniFontCharU = 85;
static const int MiniFontCharV = 86;
static const int MiniFontCharW = 87;
static const int MiniFontCharX = 88;
static const int MiniFontCharY = 89;
static const int MiniFontCharZ = 90;
static const int MiniFontCharMinus = 45;
static const int MiniFontCharComma = 44;
static const int MiniFontCharDot = 46;
static const int MiniFontCharPlus = 43;
static const int MiniFontCharSpace = 32;
static const int MiniFontCharQuestionMark = 63;

// 글자 code의 position 칸 값(0·1)이다. code는 32–127로 자르고, 칸 밖은 0이다.
float SampleMiniFont(int asciiCode, int2 position) {
    if (any(position < 0) || any(position >= MiniFontCharacterRes)) {
        return 0.0;
    }

    const int textureCode = clamp(asciiCode, MiniFontFirstCode, MiniFontLastCode) - MiniFontFirstCode;
    return MINI_FONT_TEXTURE.Load(int3(textureCode * MiniFontCharacterRes + position.x, position.y, 0)).r;
}

// 글자 하나를 찍고 leftTop을 글자 폭만큼 옮긴다(UE PrintCharacter — 그림자(검정, (1, 1) 밀림) 다음
// 글자색).
void PrintCharacter(int2 pixelPos, inout float3 outColor, float3 fontColor, inout int2 leftTop,
                    int characterId) {
    const int2 rel = pixelPos - leftTop;
    if (all(rel >= 0) && all(rel < MiniFontCharacterRes + 1)) {
        outColor = lerp(outColor, float3(0.0, 0.0, 0.0), SampleMiniFont(characterId, rel - int2(1, 1)));
    }

    if (all(rel >= 0) && all(rel < MiniFontCharacterRes)) {
        outColor = lerp(outColor, fontColor, SampleMiniFont(characterId, rel));
    }

    leftTop.x += MiniFontCharacterRes;
}

// 양수 number의 digitValue 자리 숫자 글자다(UE ExtractDigitFromFloat — 1은 일의 자리, 0.1은 소수 첫째).
int ExtractDigitFromFloat(float number, float digitValue) {
    const uint temp = (uint)(number / digitValue);
    return int(temp % 10u) + MiniFontChar0;
}

// 양수를 xxx.yyy로 찍는다(UE PrintFloat).
void PrintFloat(int2 pixelPos, inout float3 outColor, float3 fontColor, int2 leftTop, float number) {
    int2 cursor = leftTop;
    PrintCharacter(pixelPos, outColor, fontColor, cursor, ExtractDigitFromFloat(number, 100.0));
    PrintCharacter(pixelPos, outColor, fontColor, cursor, ExtractDigitFromFloat(number, 10.0));
    PrintCharacter(pixelPos, outColor, fontColor, cursor, ExtractDigitFromFloat(number, 1.0));
    PrintCharacter(pixelPos, outColor, fontColor, cursor, MiniFontCharDot);
    PrintCharacter(pixelPos, outColor, fontColor, cursor, ExtractDigitFromFloat(number, 0.1));
    PrintCharacter(pixelPos, outColor, fontColor, cursor, ExtractDigitFromFloat(number, 0.01));
    PrintCharacter(pixelPos, outColor, fontColor, cursor, ExtractDigitFromFloat(number, 0.001));
}

// 양수의 정수부 다섯 자리를 찍는다(UE PrintFloatNoFraction).
void PrintFloatNoFraction(int2 pixelPos, inout float3 outColor, float3 fontColor, int2 leftTop, float number) {
    int2 cursor = leftTop;
    PrintCharacter(pixelPos, outColor, fontColor, cursor, ExtractDigitFromFloat(number, 10000.0));
    PrintCharacter(pixelPos, outColor, fontColor, cursor, ExtractDigitFromFloat(number, 1000.0));
    PrintCharacter(pixelPos, outColor, fontColor, cursor, ExtractDigitFromFloat(number, 100.0));
    PrintCharacter(pixelPos, outColor, fontColor, cursor, ExtractDigitFromFloat(number, 10.0));
    PrintCharacter(pixelPos, outColor, fontColor, cursor, ExtractDigitFromFloat(number, 1.0));
}

// 양수의 정수부 여섯 자리를 찍는다(UE PrintFloatNoFractionLarge).
void PrintFloatNoFractionLarge(int2 pixelPos, inout float3 outColor, float3 fontColor, int2 leftTop,
                               float number) {
    int2 cursor = leftTop;
    PrintCharacter(pixelPos, outColor, fontColor, cursor, ExtractDigitFromFloat(number, 100000.0));
    PrintCharacter(pixelPos, outColor, fontColor, cursor, ExtractDigitFromFloat(number, 10000.0));
    PrintCharacter(pixelPos, outColor, fontColor, cursor, ExtractDigitFromFloat(number, 1000.0));
    PrintCharacter(pixelPos, outColor, fontColor, cursor, ExtractDigitFromFloat(number, 100.0));
    PrintCharacter(pixelPos, outColor, fontColor, cursor, ExtractDigitFromFloat(number, 10.0));
    PrintCharacter(pixelPos, outColor, fontColor, cursor, ExtractDigitFromFloat(number, 1.0));
}

// 양수의 정수부 digitCount 자리를 찍는다(UE PrintFloatNoFraction의 자리 수 판).
void PrintFloatNoFractionDigits(int2 pixelPos, inout float3 outColor, float3 fontColor, int2 leftTop,
                                float number, uint digitCount) {
    int2 cursor = leftTop;
    uint digitValue = 1u;
    for (uint i = 0u; i + 1u < digitCount; ++i) {
        digitValue *= 10u;
    }

    for (uint j = 0u; j < digitCount; ++j) {
        PrintCharacter(pixelPos, outColor, fontColor, cursor, ExtractDigitFromFloat(number, float(digitValue)));
        digitValue /= 10u;
    }
}

// |number|를 xx.y로 찍는다(UE PrintSmallFloat — 첫 소수 자리 반올림 0.05, 10 미만이면 한 자리).
void PrintSmallFloat(int2 pixelPos, inout float3 outColor, float3 fontColor, int2 leftTop, float number) {
    number = abs(number) + 0.05;
    int2 cursor = leftTop;
    if (number >= 10.0) {
        PrintCharacter(pixelPos, outColor, fontColor, cursor, ExtractDigitFromFloat(number, 10.0));
    }

    PrintCharacter(pixelPos, outColor, fontColor, cursor, ExtractDigitFromFloat(number, 1.0));
    PrintCharacter(pixelPos, outColor, fontColor, cursor, MiniFontCharDot);
    PrintCharacter(pixelPos, outColor, fontColor, cursor, ExtractDigitFromFloat(number, 0.1));
}

// 정수를 한두 자리로 찍는다(UE PrintSmallUint).
void PrintSmallUint(int2 pixelPos, inout float3 outColor, float3 fontColor, int2 leftTop, uint number) {
    int2 cursor = leftTop;
    const float floatNumber = float(number) + 0.05;
    if (number >= 10u) {
        PrintCharacter(pixelPos, outColor, fontColor, cursor, ExtractDigitFromFloat(floatNumber, 10.0));
    }

    PrintCharacter(pixelPos, outColor, fontColor, cursor, ExtractDigitFromFloat(floatNumber, 1.0));
}
