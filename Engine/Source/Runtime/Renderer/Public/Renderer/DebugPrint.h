#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector2.h>

// 셰이더 print 설정·항목 버퍼 크기·숫자 펼치기 CPU 참조다(Docs/Design/Renderer 52.12절 TLV7b1 — UE
// ShaderPrint). pass는 Renderer/DebugPrintGpu.h, 셰이더 API는 Debug/ShaderDebugPrint.rsh다.
//
// 사용 예(한 view에서 쓸 셰이더마다 요청을 모은다):
//   DebugPrintRequest request;
//   request.Add(128, 24, 2);
//   const DebugPrintLayout layout = MakeDebugPrintLayout(settings, request, texelBufferElements);
namespace rocks::render {

// 요청과 CVar 값을 더한 뒤의 상한이다(이름 있는 차이 — UE는 자르지 않는다).
inline constexpr uint32 DebugPrintCharacterLimit = 65536;
inline constexpr uint32 DebugPrintPrimitiveLimit = 1u << 20;
// 글자 크기·간격의 상한(출력 픽셀)이다.
inline constexpr int32 DebugPrintFontLimit = 64;

// CVar render.debug_print.*다(DebugPrintSettingsFromCVars). 글자 크기·간격은 출력 픽셀이다(간격은
// 글자 크기에 더하는 값). 최대 수에는 셰이더마다의 요청이 더해진다.
struct DebugPrintSettings {
    int32 fontSize = 8;
    int32 fontSpacingX = 0;
    int32 fontSpacingY = 8;
    int32 maxCharacters = 2048;
    int32 maxLines = 1024;
    int32 maxTriangles = 1024;
    // 장면에 가려진 선·삼각형을 어둡게라도 그린다(거짓이면 버린다).
    bool drawOccludedLines = true;
};

// 설정을 CVar 범위(글자 크기 [1, 64], 간격 [0, 64], 최대 수 [0, 상한])로 자른다. 바꾼 값이 있으면
// 참이다.
ROCKS_RENDERER_API bool ClampDebugPrintSettings(DebugPrintSettings& settings) noexcept;

// 이번 view에서 print를 쓰는 셰이더들의 합이다. Add를 한 번이라도 부르면 켜진다.
struct DebugPrintRequest {
    uint64 characters = 0;
    uint64 lines = 0;
    uint64 triangles = 0;
    bool enabled = false;

    void Add(uint64 characterCount, uint64 lineCount, uint64 triangleCount) noexcept {
        characters += characterCount;
        lines += lineCount;
        triangles += triangleCount;
        enabled = true;
    }
};

// 항목 버퍼를 읽는 C++ 쪽(시험·도구)이 쓰는 자리 값이다. 셰이더 공용
// Shared/DebugPrintLayout.h와 같음을 DebugPrint.cpp가 static_assert로 묶는다.
// 헤더에서 선·삼각형·문자·glyph 수가 있는 word다.
inline constexpr uint32 DebugPrintBufferLineCount = 0;
inline constexpr uint32 DebugPrintBufferTriangleCount = 1;
inline constexpr uint32 DebugPrintBufferCharacterCount = 2;
inline constexpr uint32 DebugPrintBufferGlyphCount = 3;
// 헤더와 항목 하나의 word 수다.
inline constexpr uint32 DebugPrintBufferHeaderSize = 16;
inline constexpr uint32 DebugPrintBufferCharacterSize = 4;
inline constexpr uint32 DebugPrintBufferLineSize = 8;
inline constexpr uint32 DebugPrintBufferTriangleSize = 12;
// 문자 항목 하나가 펼쳐지는 glyph의 상한과, 소수 자리의 상한이다.
inline constexpr uint32 DebugPrintGlyphLimit = 12;
inline constexpr uint32 DebugPrintDecimalLimit = 5;

// 항목 버퍼 크기다. 자리는 Shared/DebugPrintLayout.h 순서(머리 → 문자 → 선 → 삼각형 → glyph)다.
struct DebugPrintLayout {
    uint32 maxCharacters = 0;
    uint32 maxLines = 0;
    uint32 maxTriangles = 0;

    uint32 MaxGlyphs() const noexcept {
        return maxCharacters * DebugPrintGlyphLimit;
    }

    uint32 LineBase() const noexcept {
        return DebugPrintBufferHeaderSize + maxCharacters * DebugPrintBufferCharacterSize;
    }

    uint32 TriangleBase() const noexcept {
        return LineBase() + maxLines * DebugPrintBufferLineSize;
    }

    uint32 GlyphBase() const noexcept {
        return TriangleBase() + maxTriangles * DebugPrintBufferTriangleSize;
    }

    // 버퍼 전체 uint 수다.
    uint32 WordCount() const noexcept {
        return GlyphBase() + MaxGlyphs() * DebugPrintBufferCharacterSize;
    }
};

// 설정 + 요청을 상한과 maxWords(장치 typed 버퍼 원소 한도, 0이면 한도 없음)로 자른다. 한도를 넘으면
// 선, 삼각형, 문자 순으로 줄인다.
ROCKS_RENDERER_API DebugPrintLayout MakeDebugPrintLayout(const DebugPrintSettings& settings,
                                                         const DebugPrintRequest& request,
                                                         uint32 maxWords) noexcept;

// 출력 크기로 나눈 글자 크기·간격(간격 = 글자 크기 + 설정 간격)이다. outputSize는 양수다.
ROCKS_RENDERER_API Vec2 DebugPrintFontSize(const DebugPrintSettings& settings,
                                           const IntVec2& outputSize) noexcept;
ROCKS_RENDERER_API Vec2 DebugPrintFontSpacing(const DebugPrintSettings& settings,
                                              const IntVec2& outputSize) noexcept;

// 숫자 하나가 펼쳐지는 글자다(DebugPrintExpand.rsf와 같은 식). out이 모자라면 앞만 쓰고, 반환은
// 셰이더가 만드는 글자 수다.
ROCKS_RENDERER_API uint32 DebugPrintFormatUint(uint32 value, Span<char> out) noexcept;
ROCKS_RENDERER_API uint32 DebugPrintFormatFloat(float value, uint32 decimals,
                                                Span<char> out) noexcept;

} // namespace rocks::render
