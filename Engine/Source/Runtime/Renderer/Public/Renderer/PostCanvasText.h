#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Core/Text/StringView.h>

// 후처리 가시화의 canvas 글자 목록이다(Docs/Design/Renderer 51.4.5절 PP1e1 — UE
// FCanvas::DrawShadowedString). 줄마다 출력 사각형 기준 픽셀 위치·ASCII 문자열·선형 색을 쌓고,
// 사슬의 canvas 글자 pass(PostCanvasTextPixel — mini font 8 × 8, 그림자 (1, 1) 검정)가 그린다.
// 용량은 고정(줄 PostCanvasMaxLines·문자 PostCanvasMaxChars)이고 넘는 줄은 버린다(Dropped — 목록마다
// 처음 넘칠 때 Warning 한 번).
//
// 사용 예:
//   render::PostCanvasText canvas;
//   canvas.AddShadowedString(8, 20, "HDR Histogram", LinearColor(1, 1, 1));
//   render::AddPostCanvasTextPass(graph, cache, post, passInputs, canvas);
namespace rocks::render {

inline constexpr usize PostCanvasMaxLines = 64;
inline constexpr usize PostCanvasMaxChars = 4096;
// 문자 표 텍스처 폭이다(GLES 3.0 최소 텍스처 크기 2048 안 — 행 우선).
inline constexpr uint32 PostCanvasCharsWidth = 64;
// mini font가 그리는 byte 범위(인쇄 가능 ASCII)와 그 밖 byte(UTF-8 다중 byte·제어 문자)를 바꿔
// 그리는 문자다(UE canvas는 Unicode를 그린다 — 이름 있는 규칙, 목록마다 처음 한 번 Warning).
inline constexpr uint8 PostCanvasFirstPrintable = 32;
inline constexpr uint8 PostCanvasLastPrintable = 126;
inline constexpr uint8 PostCanvasReplacementChar = '?';

struct PostCanvasLine {
    int32 x = 0;
    int32 y = 0;
    uint32 first = 0;
    uint32 count = 0;
    LinearColor color;
};

class PostCanvasText {
public:
    // 줄 하나를 더한다. 줄·문자 용량을 넘거나 빈 문자열이면 더하지 않고 거짓이다(넘친 경우만
    // Dropped가 참이 된다). 인쇄 가능 ASCII 밖 byte는 '?'로 바꿔 넣는다.
    ROCKS_RENDERER_API bool AddShadowedString(int32 x, int32 y, StringView text,
                                              LinearColor color) noexcept;

    void Clear() noexcept {
        lineCount_ = 0;
        charCount_ = 0;
        dropped_ = false;
        replaced_ = false;
    }

    Span<const PostCanvasLine> Lines() const noexcept {
        return Span<const PostCanvasLine>(lines_, lineCount_);
    }

    Span<const uint8> Chars() const noexcept {
        return Span<const uint8>(chars_, charCount_);
    }

    bool Dropped() const noexcept {
        return dropped_;
    }

private:
    PostCanvasLine lines_[PostCanvasMaxLines];
    uint8 chars_[PostCanvasMaxChars] = {};
    usize lineCount_ = 0;
    usize charCount_ = 0;
    bool dropped_ = false;
    bool replaced_ = false;
};

} // namespace rocks::render
