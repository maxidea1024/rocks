#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector2.h>
#include <Core/Result.h>
#include <ToolElements/Code/CodeChange.h>
#include <ToolElements/Code/CodeDiagnostic.h>

namespace rocks::ui {

class CodeDocument;

// 줄 번호 칸의 표지 크기다.
inline constexpr Vec2 CodeMarkerSize{12.0f, 12.0f};

// 문서에 달린 진단이다(Docs/Design/UiToolkit 53.13.7절). 문서 순서로 들고, 편집하면 고친 줄의 것을
// 지우고 나머지를 옮긴다.
class ROCKS_TOOLELEMENTS_API CodeDiagnostics {
public:
    CodeDiagnostics(Allocator& allocator, const CodeDocument& document) noexcept;

    // 할당에 실패하면 전과 같다.
    Result<void> Set(Span<const CodeDiagnostic> diagnostics) noexcept;
    void OnChanged(const CodeChange& change) noexcept;

    // 조합이 [firstLine, firstLine + lines)를 잠시 한 줄로 이었다(CodeDocument::HoldDelete).
    // Release까지 그 줄들의 진단을 가리고, 아래 줄은 당겨진 자리로 답한다. 목록의 자리는 치우기 전
    // 그대로이고, Set도 치우기 전 문서의 자리를 받는다.
    void Hold(usize firstLine, usize lines) noexcept;
    void Release() noexcept;
    // 화면에 보이는 문서의 줄을 목록의 줄로 바꾼다. 조합이 가린 줄이면 IndexNone이다.
    usize ListedLine(usize shown) const noexcept;
    Span<const CodeDiagnostic> Items() const noexcept;

    // 화면에 보이는 문서의 shown번째 줄에 걸친 진단마다 visit(번호, 진단)을 부른다.
    template <typename Visit>
    void VisitLine(usize shown, Visit&& visit) const noexcept {
        const usize line = ListedLine(shown);
        if (line == IndexNone) {
            return;
        }

        for (usize i = 0; i < items_.Size() && items_[i].range.begin.line <= line; ++i) {
            if (line <= items_[i].range.end.line) {
                visit(i, items_[i]);
            }
        }
    }

private:
    CodePosition ClampPosition(CodePosition at) const noexcept;

    Allocator& allocator_;
    const CodeDocument& document_;
    Array<CodeDiagnostic> items_;
    // 조합이 치운 줄이다. 0줄이면 없다.
    usize heldFirst_ = 0;
    usize heldLines_ = 0;
};

} // namespace rocks::ui
