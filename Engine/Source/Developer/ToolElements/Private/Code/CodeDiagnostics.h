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
class CodeDiagnostics {
public:
    CodeDiagnostics(Allocator& allocator, const CodeDocument& document) noexcept;

    // 할당에 실패하면 전과 같다.
    Result<void> Set(Span<const CodeDiagnostic> diagnostics) noexcept;
    void OnChanged(const CodeChange& change) noexcept;
    Span<const CodeDiagnostic> Items() const noexcept;

    // line에 걸친 진단마다 visit(번호, 진단)을 부른다.
    template <typename Visit>
    void VisitLine(usize line, Visit&& visit) const noexcept {
        for (usize i = 0; i < items_.Size() && items_[i].range.begin.line <= line; ++i) {
            if (line <= items_[i].range.end.line) {
                visit(i, items_[i]);
            }
        }
    }

private:
    Allocator& allocator_;
    const CodeDocument& document_;
    Array<CodeDiagnostic> items_;
};

} // namespace rocks::ui
