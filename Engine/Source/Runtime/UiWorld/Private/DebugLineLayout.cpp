#include "DebugLineLayout.h"

#include <Core/Math/MathUtility.h>
#include <UiWorld/DebugTextView.h>

// 화면 줄의 자리다(Docs/Design/GameplayDebugger 2.2절).
namespace rocks::ui {

namespace {

// 화면 줄이 시작하는 픽셀이다(UE FNavMeshDebugDrawDelegateHelper::DrawDebugLabels).
constexpr Vec2 DebugLineOrigin{10.0f, 70.0f};
// 넘친 단이 옮겨 가는 거리다. 화면 폭에 곱한다(UE FGameplayDebuggerCanvasContext::PrintAt).
constexpr float OverflowShift = 0.5f;

} // namespace

DebugLineLayout::DebugLineLayout(const DebugTextView& view, const DebugTextBatch& batch) noexcept
    : view_(view), batch_(batch), y_(view.rectMin.y + DebugLineOrigin.y * view.textScale) {
}

DebugLineLayout::Place DebugLineLayout::Next(const DebugTextLine& line) noexcept {
    if (line.column != column_) {
        Enter(line.column);
    }

    const float bottom = view_.rectMin.y + view_.rectSize.y;
    const float right = view_.rectMin.x + view_.rectSize.x;
    if (column_ != DebugTextNoColumn && y_ >= bottom && groupTop_ < bottom) {
        overflow_ += view_.rectSize.x * OverflowShift;
        y_ = groupTop_;
    }

    Place place;
    place.position = Vec2(ColumnLeft() + overflow_, y_);
    const float end =
        overflow_ > 0.0f ? place.position.x + view_.rectSize.x * OverflowShift : ColumnRight();
    place.width = math::Max(math::Min(end, right) - place.position.x, 0.0f);
    place.visible = y_ < bottom && place.position.x < right;
    return place;
}

void DebugLineLayout::Advance(float height) noexcept {
    y_ += height;
    groupBottom_ = math::Max(groupBottom_, y_);
}

void DebugLineLayout::Enter(usize column) noexcept {
    const bool wasInColumn = column_ != DebugTextNoColumn;
    column_ = column;
    overflow_ = 0.0f;
    if (column == DebugTextNoColumn) {
        y_ = groupBottom_;
        return;
    }

    const usize group = batch_.Columns()[column].group;
    if (!wasInColumn || group != group_) {
        groupTop_ = wasInColumn ? groupBottom_ : y_;
        groupBottom_ = groupTop_;
        group_ = group;
    }

    y_ = groupTop_;
}

float DebugLineLayout::ColumnLeft() const noexcept {
    const float inset = column_ == DebugTextNoColumn ? 0.0f : batch_.Columns()[column_].x;
    return view_.rectMin.x + (DebugLineOrigin.x + inset) * view_.textScale;
}

float DebugLineLayout::ColumnRight() const noexcept {
    const Span<const DebugTextColumn> columns = batch_.Columns();
    const usize next = column_ == DebugTextNoColumn ? columns.Size() : column_ + 1;
    // 오른쪽에 있는 다음 단까지다. 없으면 화면 끝이다.
    if (next < columns.Size() && columns[next].group == columns[column_].group &&
        columns[next].x > columns[column_].x) {
        return view_.rectMin.x + (DebugLineOrigin.x + columns[next].x) * view_.textScale;
    }

    return view_.rectMin.x + view_.rectSize.x;
}

} // namespace rocks::ui
