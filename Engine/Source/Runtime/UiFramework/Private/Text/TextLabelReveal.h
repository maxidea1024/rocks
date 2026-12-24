#pragma once

#include <UiFramework/Text/TextLabel.h>

// TextLabel::VisitRevealed의 정의다(TextLabel.cpp와 TextLabelReveal.cpp가 함께 쓴다).
namespace rocks::ui {

template <typename Visit>
Result<void> TextLabel::VisitRevealed(const text::TextLine& line, usize first, usize count,
                                      Visit&& visit) const noexcept {
    if (count == 0) {
        return Result<void>::Success();
    }

    if (!IsPartlyRevealed()) {
        return visit(first, count);
    }

    // 시각 순서로 이웃한 드러난 클러스터를 한 조각으로 묶는다(RTL·섞인 방향이면 여러 조각이다).
    const auto visual = layout_.VisualClusters();
    const usize end = first + count;
    for (usize begin = first; begin < end;) {
        if (!IsClusterRevealed(visual[line.firstVisual + begin].logicalIndex)) {
            ++begin;
            continue;
        }

        usize stop = begin + 1;
        while (stop < end && IsClusterRevealed(visual[line.firstVisual + stop].logicalIndex)) {
            ++stop;
        }

        if (auto visited = visit(begin, stop - begin); !visited) {
            return visited;
        }

        begin = stop;
    }

    return Result<void>::Success();
}

} // namespace rocks::ui
