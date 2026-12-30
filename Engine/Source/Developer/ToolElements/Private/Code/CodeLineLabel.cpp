#include "CodeLineLabel.h"

#include <Core/Math/MathUtility.h>
#include <UiFramework/Text/AccessibleTextWriter.h>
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

Result<void> CodeLineLabel::WriteTo(Allocator& allocator, StringView source, float left,
                                    AccessibleTextWriter& writer) const noexcept {
    Array<Interval<float>> spans(allocator);
    if (auto measured = AccessibleTextWriter::MeasureCharacters(*label, spans); !measured) {
        return measured;
    }

    const Span<const text::TextCluster> clusters = label->ShapedClusters();
    usize column = 0;
    usize first = 0;
    for (usize i = 0; i < clusters.Size(); ++i) {
        // 편 탭은 여러 묶음이 글자 하나다.
        const usize next = text.ToColumn(clusters[i].byteEnd);
        if (text.ToShown(next) != clusters[i].byteEnd || next <= column) {
            continue;
        }

        Interval<float> span = spans[first];
        for (usize part = first + 1; part <= i; ++part) {
            span = {math::Min(span.min, spans[part].min), math::Max(span.max, spans[part].max)};
        }

        if (auto added = writer.AddCharacter(source.SliceBytes(column, next - column),
                                             {left + span.min, left + span.max});
            !added) {
            return added;
        }

        column = next;
        first = i + 1;
    }

    return Result<void>::Success();
}

usize CodeLineLabel::SnapColumn(usize column) const noexcept {
    return column == 0 ? 0 : NextColumn(column - 1);
}

} // namespace rocks::ui
