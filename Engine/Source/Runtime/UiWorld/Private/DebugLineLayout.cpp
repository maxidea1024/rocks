#include "DebugLineLayout.h"

#include <Core/Math/MathUtility.h>
#include <UiWorld/DebugTextView.h>

// 화면 줄의 자리다(Docs/Design/GameplayDebugger 2.2절).
namespace rocks::ui {

namespace {

// 화면 줄이 시작하는 픽셀이다(UE FNavMeshDebugDrawDelegateHelper::DrawDebugLabels).
constexpr Vec2 DebugLineOrigin{10.0f, 70.0f};
// 쪽의 폭은 화면 폭에 이 값을 곱한 것의 배수다(UE FGameplayDebuggerCanvasContext::Print의 옮기는
// 거리).
constexpr float PageFraction = 0.5f;

} // namespace

DebugLineLayout::DebugLineLayout(const DebugTextView& view, const DebugTextBatch& batch,
                                 float lineHeight) noexcept
    : view_(view), batch_(batch), lineHeight_(lineHeight),
      top_(view.rectMin.y + DebugLineOrigin.y * view.textScale), cursor_{0.0f, top_},
      groupEnd_{0.0f, top_} {
    MeasureColumn();
}

DebugLineLayout::Place DebugLineLayout::Next(const DebugTextLine& line) noexcept {
    if (line.column != column_) {
        Enter(line.column);
    }

    // 쪽의 첫 줄은 옮겨도 자리가 나지 않으므로 그대로 둔다.
    if (column_ != DebugTextNoColumn && Overflows(cursor_.y) && cursor_.y > pageTop_) {
        cursor_.shift += pageWidth_;
        cursor_.y = pageTop_;
    }

    const Vec2 rectMax = view_.rectMin + view_.rectSize;
    Place place;
    place.position = Vec2(left_ + cursor_.shift, cursor_.y);
    place.width = math::Max(math::Min(right_ + cursor_.shift, rectMax.x) - place.position.x, 0.0f);
    place.visible = cursor_.y < rectMax.y && place.position.x < rectMax.x;
    return place;
}

void DebugLineLayout::Advance(float height) noexcept {
    cursor_.y += height;
    const bool isFurther = cursor_.shift > groupEnd_.shift ||
                           (cursor_.shift == groupEnd_.shift && cursor_.y > groupEnd_.y);
    groupEnd_ = isFurther ? cursor_ : groupEnd_;
}

void DebugLineLayout::Enter(usize column) noexcept {
    const bool wasInColumn = column_ != DebugTextNoColumn;
    column_ = column;
    MeasureColumn();
    if (column == DebugTextNoColumn) {
        cursor_ = groupEnd_;
        return;
    }

    const usize group = batch_.Columns()[column].group;
    if (!wasInColumn || group != group_) {
        groupStart_ = groupEnd_;
        group_ = group;
    }

    cursor_ = groupStart_;
    if (!hasPage_) {
        // 화면 아래에서 처음 시작하는 단은 다음 쪽의 맨 위로 간다.
        pageTop_ = Overflows(cursor_.y) ? top_ : cursor_.y;
        hasPage_ = true;
    }
}

void DebugLineLayout::MeasureColumn() noexcept {
    const float origin = view_.rectMin.x + DebugLineOrigin.x * view_.textScale;
    if (column_ == DebugTextNoColumn) {
        left_ = origin;
        right_ = view_.rectMin.x + view_.rectSize.x;
        return;
    }

    // 묶음의 단은 이어져 있다.
    const Span<const DebugTextColumn> columns = batch_.Columns();
    const DebugTextColumn& column = columns[column_];
    usize first = column_;
    while (first > 0 && columns[first - 1].group == column.group) {
        --first;
    }

    float last = column.x;
    float next = 0.0f;
    bool hasNext = false;
    for (usize index = first; index < columns.Size() && columns[index].group == column.group;
         ++index) {
        const float x = columns[index].x;
        last = math::Max(last, x);
        if (x > column.x && (!hasNext || x < next)) {
            next = x;
            hasNext = true;
        }
    }

    const float step = view_.rectSize.x * PageFraction;
    pageWidth_ = step * (math::Floor(last * view_.textScale / step) + 1.0f);
    left_ = origin + column.x * view_.textScale;
    right_ = origin + (hasNext ? next * view_.textScale : pageWidth_);
}

bool DebugLineLayout::Overflows(float y) const noexcept {
    return y + lineHeight_ > view_.rectMin.y + view_.rectSize.y;
}

} // namespace rocks::ui
