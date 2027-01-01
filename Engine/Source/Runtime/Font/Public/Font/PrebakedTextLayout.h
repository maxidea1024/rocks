#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Rect.h>
#include <Core/Math/Vector2.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks {

class PrebakedFontMetrics;

enum class PrebakedTextAlignment : uint8 {
    // 줄의 왼쪽 끝, 가운데, 오른쪽 끝이 x = 0에 온다.
    Left,
    Center,
    Right,
};

enum class PrebakedLineBreaks : uint8 {
    // 줄을 나누지 않는다. 줄바꿈 문자는 표에 없으면 건너뛰고, 빈 글도 한 줄이다.
    None,
    // "\n", "\r\n", "\r"에서 나눈다. 글 끝의 줄바꿈은 줄을 더하지 않고, 빈 글은 줄이 없다.
    NewLines,
    // 거기에 "<br>"(소문자)에서도 나눈다.
    NewLinesAndBreakTag,
};

struct PrebakedTextOptions {
    // 화소에 곱하는 배율이다. 둘 다 0보다 커야 한다(뒤집기는 부르는 쪽이 한다).
    Vec2 scale{1.0f, 1.0f};
    // 글꼴의 kerning에 더하는 간격이다(배율을 곱하기 전의 화소, 음수도 된다).
    float horizontalSpacing = 0.0f;
    // 줄 높이에 더하는 간격이다(배율을 곱하기 전의 화소). 줄 높이는 0보다 작아지지 않는다.
    float verticalSpacing = 0.0f;
    PrebakedTextAlignment alignment = PrebakedTextAlignment::Left;
    PrebakedLineBreaks lineBreaks = PrebakedLineBreaks::NewLines;
};

// 페이지에서 떼어 그릴 문자 칸 하나다.
struct PrebakedTextQuad {
    uint32 page = 0;
    // 첫 줄의 위쪽과 정렬 기준에서 잰 칸의 왼쪽 위와 크기다(배율을 곱한 값, 아래가 양수).
    Vec2 position{};
    Vec2 size{};
    // 페이지 안의 자리다(0–1).
    Box2<float> uv{};
};

// 미리 구운 글꼴로 놓은 글이다. quads는 글자의 차례다. 칸은 서로 겹치거나 size를 넘을 수 있다.
struct PrebakedTextLayout {
    explicit PrebakedTextLayout(Allocator& allocator) noexcept : quads(allocator) {
    }

    Array<PrebakedTextQuad> quads;
    // 가장 넓은 줄의 폭과 모든 줄의 높이의 합이다.
    Vec2 size{};
    float lineHeight = 0.0f;
    usize lineCount = 0;
};

// text를 font의 문자 표로 놓는다(Docs/Design/Font 16.3·18.4절). 셰이핑은 없다. 표에 없는 문자는
// U+007F의 칸이고, 그것도 없거나 표에 없는 제어 문자면 건너뛴다. 간격(kerning과
// horizontalSpacing)은 같은 줄에 앞 글자가 있고 공백이 아닌 글자의 앞에 더한다. 잘못된 칸은 자리만
// 나아가고 그리지 않는다. 줄 높이는 글의 내용과 상관없이 모두 같다.
//
// 사용 예:
//   PrebakedTextLayout layout(allocator);
//   if (auto laid = LayPrebakedText(metrics, "Score\n10",
//                                   {.alignment = PrebakedTextAlignment::Center}, layout);
//       !laid) { return laid; }
//   for (const PrebakedTextQuad& quad : layout.quads) { ... }
//
// 오류: UTF-8이 아닌 글이나 0 이하·유한하지 않은 배율, 유한하지 않은 간격 InvalidArgument, 자리가
// float을 넘침 Overflow, 할당 실패. 실패하면 out은 비어 있다. font의 Height가 0이면 성공이고 out은
// 비어 있다.
ROCKS_FONT_API Result<void> LayPrebakedText(const PrebakedFontMetrics& font, StringView text,
                                            const PrebakedTextOptions& options,
                                            PrebakedTextLayout& out) noexcept;

} // namespace rocks
