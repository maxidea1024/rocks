// 셰이더 print 항목 버퍼 배치다(Docs/Design/Renderer 52.12절 TLV7b1 — UE ShaderPrintCommon.ush의
// 카운터·항목 배치에 glyph 칸과 설정 칸을 합쳤다). HLSL(Debug/DebugPrintCommon.rsh)과
// C++(Renderer/DebugPrint.h)이 같은 번호를 쓴다. 단위는 uint(4 byte)다. 순서는 머리 → 문자 → 선 →
// 삼각형 → glyph다.
#pragma once

#if defined(ROCKS_SHADER_MODEL_MAJOR)
#define ROCKS_DEBUG_PRINT_CONSTANT static const uint
#else
#include <Base/Types.h>
namespace rocks::render {
#define ROCKS_DEBUG_PRINT_CONSTANT inline constexpr rocks::uint32
#endif

// 머리 칸 번호다. 앞 넷은 원자로 올리는 수(최대를 넘을 수 있어 읽는 쪽이 자른다)다.
ROCKS_DEBUG_PRINT_CONSTANT DebugPrintLineCountWord = 0;
ROCKS_DEBUG_PRINT_CONSTANT DebugPrintTriangleCountWord = 1;
ROCKS_DEBUG_PRINT_CONSTANT DebugPrintCharacterCountWord = 2;
ROCKS_DEBUG_PRINT_CONSTANT DebugPrintGlyphCountWord = 3;
// 출력 해상도(uint 둘), 글자 크기·간격(float bit 넷 — 해상도로 나눈 값)이다.
ROCKS_DEBUG_PRINT_CONSTANT DebugPrintResolutionWord = 4;
ROCKS_DEBUG_PRINT_CONSTANT DebugPrintFontSizeWord = 6;
ROCKS_DEBUG_PRINT_CONSTANT DebugPrintFontSpacingWord = 8;
// 최대 문자·선·삼각형·glyph 수다.
ROCKS_DEBUG_PRINT_CONSTANT DebugPrintMaxCharactersWord = 10;
ROCKS_DEBUG_PRINT_CONSTANT DebugPrintMaxLinesWord = 11;
ROCKS_DEBUG_PRINT_CONSTANT DebugPrintMaxTrianglesWord = 12;
ROCKS_DEBUG_PRINT_CONSTANT DebugPrintMaxGlyphsWord = 13;
ROCKS_DEBUG_PRINT_CONSTANT DebugPrintHeaderWords = 16;

// 항목 하나의 uint 수다(문자·glyph는 같은 배치).
ROCKS_DEBUG_PRINT_CONSTANT DebugPrintCharacterWords = 4;
ROCKS_DEBUG_PRINT_CONSTANT DebugPrintLineWords = 8;
ROCKS_DEBUG_PRINT_CONSTANT DebugPrintTriangleWords = 12;
// 문자 하나가 펼쳐지는 glyph 수 상한이다(UE 12).
ROCKS_DEBUG_PRINT_CONSTANT DebugPrintGlyphsPerCharacter = 12;

// 문자 항목 종류다(UE SHADER_PRINT_TYPE_*).
ROCKS_DEBUG_PRINT_CONSTANT DebugPrintTypeSymbol = 0;
ROCKS_DEBUG_PRINT_CONSTANT DebugPrintTypeFloat = 1;
ROCKS_DEBUG_PRINT_CONSTANT DebugPrintTypeInt = 2;
ROCKS_DEBUG_PRINT_CONSTANT DebugPrintTypeUint = 3;
ROCKS_DEBUG_PRINT_CONSTANT DebugPrintTypeHex = 4;

// 값 하나의 기본 폭(칸)과 소수 자리 상한이다(UE MAX_DIGIT_COUNT·MAX_DECIMAL_COUNT).
ROCKS_DEBUG_PRINT_CONSTANT DebugPrintDefaultDigits = 12;
ROCKS_DEBUG_PRINT_CONSTANT DebugPrintMaxDecimals = 5;
// 펼치기 CS의 스레드 수다.
ROCKS_DEBUG_PRINT_CONSTANT DebugPrintExpandGroupSize = 64;
// 도형 그리기 종류(root 상수 printDraw.z)다.
ROCKS_DEBUG_PRINT_CONSTANT DebugPrintPrimitiveLine = 0;
ROCKS_DEBUG_PRINT_CONSTANT DebugPrintPrimitiveTriangle = 1;

#undef ROCKS_DEBUG_PRINT_CONSTANT
#if !defined(ROCKS_SHADER_MODEL_MAJOR)
} // namespace rocks::render
#endif
