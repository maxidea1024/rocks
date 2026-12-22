// 셰이더 안 글자·숫자·선 출력이다(Docs/Design/Renderer 52.12절 TLV7b1, EngineShaders 4.20절 — UE ShaderPrint.ush). CS가
// 항목 버퍼에 쓰면 렌더러가 프레임 끝에 표시 대상 위에 그린다(C++ Renderer/DebugPrintGpu.h). include 전에 항목 버퍼
// (RWByteAddressBuffer — DebugPrintBuffers::write) 이름을 준다. 버퍼가 차면 넘친 항목은 빠진다.
//
// 사용 예(글자는 작은 끝 ASCII 네 글자씩 묶은 표다 — 아래 표는 "Count = "):
//   #define DEBUG_PRINT_ENTRIES myDebugPrintEntries
//   #include "/Engine/Private/Debug/ShaderDebugPrint.rsh"
//   static const uint CountText[2] = {0x6E756F43u, 0x203D2074u};
//   DebugPrintContext print = InitDebugPrint(all(threadId == 0u), uint2(50u, 50u)); // 픽셀 (50, 50)에서
//   DEBUG_PRINT_TEXT(print, CountText, 8u, DebugPrintWhite);
//   DebugPrintUint(print, count, DebugPrintYellow);
//   DebugPrintNewline(print);
//   DebugPrintBox(print, boxMin, boxMax, float4(0.0, 1.0, 0.0, 1.0)); // translated world(cm)
#pragma once

#if !defined(DEBUG_PRINT_ENTRIES)
#error "ShaderDebugPrint.rsh needs DEBUG_PRINT_ENTRIES (the RWByteAddressBuffer of the debug print entries)"
#endif
#if !defined(ROCKS_COMPUTE_SHADER)
#error "ShaderDebugPrint.rsh is a compute-only API (include it from a compute shader)"
#endif

#include "/Engine/Private/Debug/DebugPrintCommon.rsh"

// 자주 쓰는 글자색(표시 색 그대로 — sRGB 값)이다.
static const float3 DebugPrintWhite = float3(1.0, 1.0, 1.0);
static const float3 DebugPrintYellow = float3(1.0, 1.0, 0.0);
static const float3 DebugPrintRed = float3(1.0, 0.0, 0.0);
static const float3 DebugPrintGreen = float3(0.0, 1.0, 0.0);

// 커서와 머리 설정이다. position·rect는 출력 사각형 정규 좌표(왼쪽 위 원점, 글자 가운데)다.
struct DebugPrintContext {
    bool enabled;
    float2 start;
    float2 position;
    float2 rectMin;
    float2 rectMax;
    float2 resolution;
    float2 fontSize;
    float2 fontSpacing;
    uint maxCharacters;
    uint maxLines;
    uint maxTriangles;
};

// enabled가 거짓인 스레드의 호출은 아무것도 쓰지 않는다. startPixel은 출력 사각형 픽셀이다.
DebugPrintContext InitDebugPrint(bool enabled, uint2 startPixel) {
    const uint4 view = DEBUG_PRINT_ENTRIES.Load4(DebugPrintResolutionWord * 4u);
    const uint4 limits = DEBUG_PRINT_ENTRIES.Load4(DebugPrintFontSpacingWord * 4u);
    DebugPrintContext context;
    context.enabled = enabled;
    context.resolution = float2(view.xy);
    context.start = float2(startPixel) / context.resolution;
    context.position = context.start;
    context.rectMin = context.start;
    context.rectMax = context.start;
    context.fontSize = asfloat(view.zw);
    context.fontSpacing = asfloat(limits.xy);
    context.maxCharacters = limits.z;
    context.maxLines = limits.w;
    context.maxTriangles = DEBUG_PRINT_ENTRIES.Load(DebugPrintMaxTrianglesWord * 4u);
    return context;
}

// count개 자리를 확보한다. 시작 + 수 < 최대일 때만 참이다(UE). 넘친 확보는 자기 몫 중 최대 안쪽 칸을 0으로 지운다
// (그리는 범위에 묵은 값이 남지 않는다 — 이름 있는 차이).
bool DebugPrintAllocate(uint counterWord, uint base, uint words, uint maximum, uint count, out uint first) {
    first = 0u;
    bool allocated = false;
    if (maximum != 0u) {
        DEBUG_PRINT_ENTRIES.InterlockedAdd(counterWord * 4u, count, first);
        allocated = first + count < maximum;
        if (!allocated) {
            for (uint index = first; index < min(first + count, maximum); ++index) {
                for (uint word = 0u; word < words; ++word) {
                    DEBUG_PRINT_ENTRIES.Store((base + index * words + word) * 4u, 0u);
                }
            }
        }
    }

    return allocated;
}

void DebugPrintWriteCharacter(uint index, float2 position, uint value, uint type, float3 color, uint metadata) {
    DEBUG_PRINT_ENTRIES.Store4((DebugPrintCharacterBase() + index * DebugPrintCharacterWords) * 4u,
                               uint4(DebugPrintPackPosition(position), value, DebugPrintPackTypeColor(type, color),
                                     metadata));
}

// 글자 하나 자리에 숫자 하나를 기록하고 커서를 digits칸 옮긴다(펼치기는 DebugPrintExpand.rsf).
void DebugPrintValue(inout DebugPrintContext context, uint value, uint type, float3 color, uint digits,
                     uint decimals) {
    if (!context.enabled) {
        return;
    }

    if (context.maxCharacters != 0u) {
        uint index;
        DEBUG_PRINT_ENTRIES.InterlockedAdd(DebugPrintCharacterCountWord * 4u, 1u, index);
        if (index < context.maxCharacters) {
            DebugPrintWriteCharacter(index, context.position, value, type, color, decimals);
        }
    }

    context.position.x += context.fontSpacing.x * float(digits);
}

void DebugPrintUint(inout DebugPrintContext context, uint value, float3 color) {
    DebugPrintValue(context, value, DebugPrintTypeUint, color, DebugPrintDefaultDigits, 0u);
}

void DebugPrintInt(inout DebugPrintContext context, int value, float3 color) {
    DebugPrintValue(context, asuint(value), DebugPrintTypeInt, color, DebugPrintDefaultDigits, 0u);
}

void DebugPrintHex(inout DebugPrintContext context, uint value, float3 color) {
    DebugPrintValue(context, value, DebugPrintTypeHex, color, DebugPrintDefaultDigits, 0u);
}

// digits는 커서가 옮겨 가는 칸 수, decimals는 소수 자리 상한(DebugPrintMaxDecimals까지)이다.
void DebugPrintFloat(inout DebugPrintContext context, float value, float3 color, uint digits, uint decimals) {
    DebugPrintValue(context, asuint(value), DebugPrintTypeFloat, color, digits, decimals);
}

void DebugPrintFloat3(inout DebugPrintContext context, float3 value, float3 color) {
    DebugPrintFloat(context, value.x, color, DebugPrintDefaultDigits, DebugPrintMaxDecimals);
    DebugPrintFloat(context, value.y, color, DebugPrintDefaultDigits, DebugPrintMaxDecimals);
    DebugPrintFloat(context, value.z, color, DebugPrintDefaultDigits, DebugPrintMaxDecimals);
}

// 텍스트 자리를 확보한다(DEBUG_PRINT_TEXT가 쓴다). HLSL의 &&는 오른쪽을 늘 계산하므로(FXC — 카운터가 오른다)
// 끈 문맥은 if로 거른다(아래 도형도 같다).
bool DebugPrintAllocateText(DebugPrintContext context, uint count, out uint first) {
    first = 0u;
    bool allocated = false;
    if (context.enabled) {
        allocated = DebugPrintAllocate(DebugPrintCharacterCountWord, DebugPrintCharacterBase(),
                                       DebugPrintCharacterWords, context.maxCharacters, count, first);
    }

    return allocated;
}

// words(글자 넷씩 묶은 uint 배열)의 앞 count 글자를 쓴다. 버퍼가 차면 통째로 빠지고 커서도 그대로다(UE).
#define DEBUG_PRINT_TEXT(context, words, count, color)                                                                 \
    {                                                                                                                  \
        uint debugPrintFirst;                                                                                          \
        if (DebugPrintAllocateText(context, count, debugPrintFirst)) {                                                 \
            for (uint debugPrintIndex = 0u; debugPrintIndex < (count); ++debugPrintIndex) {                            \
                const uint debugPrintCode =                                                                            \
                    ((words)[debugPrintIndex >> 2u] >> (8u * (debugPrintIndex & 3u))) & 0xFFu;                         \
                DebugPrintWriteCharacter(debugPrintFirst + debugPrintIndex, context.position, debugPrintCode,          \
                                         DebugPrintTypeSymbol, color, 0u);                                             \
                context.position.x += context.fontSpacing.x;                                                           \
            }                                                                                                          \
        }                                                                                                              \
    }

void DebugPrintNewline(inout DebugPrintContext context) {
    if (context.enabled) {
        context.rectMax.x = max(context.rectMax.x, context.position.x);
        context.rectMax.y = context.position.y + context.fontSpacing.y;
        context.position.x = context.start.x;
        context.position.y += context.fontSpacing.y;
    }
}

// --- 도형 ---

void DebugPrintWriteLine(DebugPrintContext context, uint index, float3 from, float3 to, float4 color) {
    const uint at = (DebugPrintLineBase(context.maxCharacters) + index * DebugPrintLineWords) * 4u;
    const uint packed = DebugPrintPackColor(color);
    DEBUG_PRINT_ENTRIES.Store4(at, uint4(asuint(from), packed));
    // 끝 색 알파의 가장 낮은 bit는 화면 공간 표지다(UE). 여기 선은 모두 translated world다.
    DEBUG_PRINT_ENTRIES.Store4(at + 16u, uint4(asuint(to), packed & ~1u));
}

// 선 자리를 확보한다.
bool DebugPrintAllocateLines(DebugPrintContext context, uint count, out uint first) {
    first = 0u;
    bool allocated = false;
    if (context.enabled) {
        allocated = DebugPrintAllocate(DebugPrintLineCountWord, DebugPrintLineBase(context.maxCharacters),
                                       DebugPrintLineWords, context.maxLines, count, first);
    }

    return allocated;
}

// translated world(cm) 선분이다.
void DebugPrintLine(DebugPrintContext context, float3 from, float3 to, float4 color) {
    uint first;
    if (DebugPrintAllocateLines(context, 1u, first)) {
        DebugPrintWriteLine(context, first, from, to, color);
    }
}

// 상자 모서리 열둘(꼭짓점 bit 0·1·2 = x·y·z의 + 쪽)이다.
static const uint DebugPrintBoxEdges[24] = {0, 1, 2, 3, 4, 5, 6, 7, 0, 2, 1, 3, 4, 6, 5, 7, 0, 4, 1, 5, 2, 6, 3, 7};

// translated world(cm) 축 정렬 상자다. 선 열둘의 자리를 한 번에 확보한다.
void DebugPrintBox(DebugPrintContext context, float3 boxMin, float3 boxMax, float4 color) {
    uint first;
    if (DebugPrintAllocateLines(context, 12u, first)) {
        for (uint edge = 0u; edge < 12u; ++edge) {
            const uint a = DebugPrintBoxEdges[edge * 2u];
            const uint b = DebugPrintBoxEdges[edge * 2u + 1u];
            const float3 from = float3((a & 1u) != 0u ? boxMax.x : boxMin.x, (a & 2u) != 0u ? boxMax.y : boxMin.y,
                                       (a & 4u) != 0u ? boxMax.z : boxMin.z);
            const float3 to = float3((b & 1u) != 0u ? boxMax.x : boxMin.x, (b & 2u) != 0u ? boxMax.y : boxMin.y,
                                     (b & 4u) != 0u ? boxMax.z : boxMin.z);
            DebugPrintWriteLine(context, first + edge, from, to, color);
        }
    }
}

void DebugPrintWriteScreenTriangle(DebugPrintContext context, uint index, float2 a, float2 b, float2 c, float4 color) {
    // 화면 공간 도형의 z는 쓰지 않는다(그리기 VS가 깊이 1로 둔다 — UE 값 0.5를 남긴다).
    const float depth = 0.5;
    const uint base = DebugPrintTriangleBase(context.maxCharacters, context.maxLines);
    const uint at = (base + index * DebugPrintTriangleWords) * 4u;
    DEBUG_PRINT_ENTRIES.Store4(at, uint4(asuint(float3(a, depth)), DebugPrintPackColor(color)));
    DEBUG_PRINT_ENTRIES.Store4(at + 16u, uint4(asuint(float3(b, depth)), 1u));
    DEBUG_PRINT_ENTRIES.Store4(at + 32u, uint4(asuint(float3(c, depth)), 0u));
}

// 채운 화면 사각형(출력 사각형 정규 좌표)이다.
void DebugPrintFilledQuad(DebugPrintContext context, float2 rectMin, float2 rectMax, float4 color) {
    uint first = 0u;
    bool allocated = false;
    if (context.enabled) {
        allocated = DebugPrintAllocate(DebugPrintTriangleCountWord,
                                       DebugPrintTriangleBase(context.maxCharacters, context.maxLines),
                                       DebugPrintTriangleWords, context.maxTriangles, 2u, first);
    }

    if (allocated) {
        const float2 right = float2(rectMax.x, rectMin.y);
        const float2 left = float2(rectMin.x, rectMax.y);
        DebugPrintWriteScreenTriangle(context, first, rectMin, right, rectMax, color);
        DebugPrintWriteScreenTriangle(context, first + 1u, rectMin, rectMax, left, color);
    }
}

// 지금까지 DebugPrintNewline으로 끝낸 줄들의 배경이다(글자 크기만큼 넓힌다 — UE AddTextBackground).
void DebugPrintTextBackground(DebugPrintContext context, float4 color) {
    DebugPrintFilledQuad(context, context.rectMin - context.fontSize, context.rectMax + context.fontSize, color);
}
