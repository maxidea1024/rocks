// 셰이더 print 항목 버퍼의 자리·묶기 함수다(Docs/Design/Renderer 52.12절 TLV7b1, UE ShaderPrintCommon.ush). 배치 번호는
// Shared/DebugPrintLayout.h다. 쓰는 셰이더는 Debug/ShaderDebugPrint.rsh를 include한다.
#pragma once

#include "/Engine/Shared/DebugPrintLayout.h"

// 항목 자리(uint 번호)다. 최대 수는 머리 칸 값이다.
uint DebugPrintCharacterBase() {
    return DebugPrintHeaderWords;
}

uint DebugPrintLineBase(uint maxCharacters) {
    return DebugPrintCharacterBase() + maxCharacters * DebugPrintCharacterWords;
}

uint DebugPrintTriangleBase(uint maxCharacters, uint maxLines) {
    return DebugPrintLineBase(maxCharacters) + maxLines * DebugPrintLineWords;
}

uint DebugPrintGlyphBase(uint maxCharacters, uint maxLines, uint maxTriangles) {
    return DebugPrintTriangleBase(maxCharacters, maxLines) + maxTriangles * DebugPrintTriangleWords;
}

// 출력 사각형 정규 좌표(왼쪽 위 원점) 둘을 half 둘로 묶는다.
uint DebugPrintPackPosition(float2 position) {
    return f32tof16(position.x) | (f32tof16(position.y) << 16u);
}

float2 DebugPrintUnpackPosition(uint packed) {
    return float2(f16tof32(packed & 0xFFFFu), f16tof32(packed >> 16u));
}

// 종류(아래 8 bit)와 RGB8이다(UE TypeAndColor).
uint DebugPrintPackTypeColor(uint type, float3 color) {
    const uint3 bytes = uint3(saturate(color) * 255.0);
    return (type & 0xFFu) | (bytes.x << 8u) | (bytes.y << 16u) | (bytes.z << 24u);
}

float3 DebugPrintUnpackTypeColor(uint packed) {
    return float3((packed >> 8u) & 0xFFu, (packed >> 16u) & 0xFFu, (packed >> 24u) & 0xFFu) / 255.0;
}

// 도형 색 RGBA8이다(r이 위 byte — UE).
uint DebugPrintPackColor(float4 color) {
    const uint4 bytes = uint4(saturate(color) * 255.0);
    return (bytes.x << 24u) | (bytes.y << 16u) | (bytes.z << 8u) | bytes.w;
}

float4 DebugPrintUnpackColor(uint packed) {
    return float4((packed >> 24u) & 0xFFu, (packed >> 16u) & 0xFFu, (packed >> 8u) & 0xFFu, packed & 0xFFu) / 255.0;
}
