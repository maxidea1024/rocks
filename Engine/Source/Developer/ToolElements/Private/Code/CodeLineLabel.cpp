#include "CodeLineLabel.h"

#include <UiFramework/Text/TextLabel.h>

namespace rocks::ui {

namespace {

// 클러스터 끝마다 문서의 글자 경계이기도 한 column으로 visit을 부른다. 편 탭의 가운데는 문서의
// 경계가 아니라 건너뛴다. visit이 거짓이면 멈춘다.
template <typename Visit>
void VisitEdges(const TextLabel& label, const CodeLineText& text, Visit&& visit) noexcept {
    for (const text::TextCluster& cluster : label.ShapedClusters()) {
        const usize column = text.ToColumn(cluster.byteEnd);
        if (text.ToShown(column) == cluster.byteEnd && !visit(column)) {
            return;
        }
    }
}

} // namespace

CodeLineLabel::CodeLineLabel(Allocator& allocator) noexcept : text(allocator) {
}

CodeLineLabel::~CodeLineLabel() noexcept = default;

float CodeLineLabel::Width() const noexcept {
    return label->Layout().DrawWidth();
}

float CodeLineLabel::XOf(usize column) const noexcept {
    const auto at = label->CaretPosition(text.ToShown(column), false);
    return at ? at.Value().x : 0.0f;
}

usize CodeLineLabel::ColumnAt(float x) const noexcept {
    return text.ToColumn(label->HitText({x, label->LineHeight() * 0.5f}));
}

usize CodeLineLabel::NextColumn(usize column) const noexcept {
    usize next = text.ColumnCount();
    VisitEdges(*label, text, [&](usize edge) noexcept {
        if (edge > column) {
            next = edge;
            return false;
        }

        return true;
    });
    return next;
}

usize CodeLineLabel::PreviousColumn(usize column) const noexcept {
    usize previous = 0;
    VisitEdges(*label, text, [&](usize edge) noexcept {
        if (edge >= column) {
            return false;
        }

        previous = edge;
        return true;
    });
    return previous;
}

usize CodeLineLabel::SnapColumn(usize column) const noexcept {
    return column == 0 ? 0 : NextColumn(column - 1);
}

} // namespace rocks::ui
