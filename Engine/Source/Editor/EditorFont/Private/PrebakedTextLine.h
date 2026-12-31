#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Rect.h>
#include <Core/Math/Vector2.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks {

struct PrebakedFontData;

} // namespace rocks

namespace rocks::editor {

// 페이지에서 떼어 그릴 문자 칸 하나다.
struct PrebakedTextQuad {
    uint32 page = 0;
    // 줄의 왼쪽 위에서 잰 자리와 크기다(페이지의 화소).
    Vec2 position{};
    Vec2 size{};
    // 페이지 안의 자리다(0–1).
    Box2<float> uv{};
};

// 미리 구운 글꼴의 문자 표로 놓은 한 줄이다(Docs/Design/Font 16.3·17.8절). 커닝과 셰이핑은 없다:
// 미리 구운 글꼴이 게임에서 그려지는 모양 그대로다.
//
// 사용 예:
//   PrebakedTextLine line(allocator);
//   if (auto laid = LayPrebakedText(font.prebaked, "Score 10", line); !laid) { return laid; }
//   for (const PrebakedTextQuad& quad : line.quads) { ... }
struct PrebakedTextLine {
    explicit PrebakedTextLine(Allocator& allocator) noexcept : quads(allocator) {
    }

    Array<PrebakedTextQuad> quads;
    // 펜이 나아간 폭과 줄의 높이다(화소).
    Vec2 size{};
};

// 구운 글자의 em 크기(화소)다. 표의 metric이 잘못이면 0이다.
float PrebakedEmSize(const PrebakedFontData& data) noexcept;

// text를 data의 문자 표로 놓는다. 표에 없는 문자는 U+007F의 칸이고, 그것도 없거나 제어·서식
// 문자면 건너뛴다. 글꼴의 kerning은 뒤에 공백이 아닌 문자가 있을 때만 더한다. 잘못된 칸(페이지나
// 크기가 틀림)은 자리만 나아가고 그리지 않는다. 오류: UTF-8이 아님 InvalidArgument, 할당 실패.
Result<void> LayPrebakedText(const PrebakedFontData& data, StringView text,
                             PrebakedTextLine& out) noexcept;

} // namespace rocks::editor
