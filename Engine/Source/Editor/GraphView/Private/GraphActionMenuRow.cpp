#include "GraphActionMenuRow.h"

#include "GraphViewLog.h"

#include <Core/Diagnostics/Log.h>
#include <GraphView/GraphActionMenu.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Lists/ExpanderArrow.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

Result<void> PlaceGraphActionMenuCell(ui::Element& child, const ui::Geometry& row, float x,
                                      Vec2 size) noexcept {
    return child.ArrangeIfNeeded(
        row.MakeChild(size, {1, 0, 0, 1, x, (row.size.y - size.y) * 0.5f}, {}, {}));
}

} // namespace

GraphActionMenuRow::GraphActionMenuRow(Allocator& allocator, GraphActionMenu& menu) noexcept
    : Element(allocator), allocator_(allocator), menu_(menu) {
}

GraphActionMenuRow::~GraphActionMenuRow() noexcept = default;

Result<void> GraphActionMenuRow::Initialize() noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto expander = SharedPtr<ui::ExpanderArrow>::TryMake(allocator_, allocator_);
    auto name = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    if (!expander || !name) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto ready = TryAddChild(expander.Value());
    if (ready) {
        ready = TryAddChild(name.Value());
    }

    if (!ready) {
        return ready;
    }

    expander_ = expander.Value();
    name_ = name.Value();
    name_->SetVisibility(ui::Visibility::HitTestInvisible);
    initialized_ = true;
    return Result<void>::Success();
}

Result<void> GraphActionMenuRow::Bind(ui::TableItem item) noexcept {
    if (!initialized_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    expander_->Bind(item);
    // 이름은 실행 중 값이다(등록 서술의 영어 원문 — 서술 문구 규칙 GD-V11).
    auto bound = ui::BindPlainLabel(*name_, menu_.Shaper(),
                                    Text::FromValue(menu_.KeyLabel(item.key)), ui::NormalFontSize);
    if (bound) {
        Array<ui::TextByteRange> ranges(allocator_);
        bound = menu_.KeyHighlights(item.key, ranges);
        if (bound) {
            bound = name_->SetHighlightRanges(ranges.View(),
                                              ui::ColorRef::FromTheme(ui::ThemeSlot::Highlight));
        }
    }

    if (bound) {
        // 재사용 행이라 tooltip은 매번 다시 단다(빈 문구는 뗀다).
        bound = ui::SetTextToolTip(*this, allocator_, menu_.Shaper(),
                                   Text::FromValue(menu_.KeyToolTip(item.key)));
    }

    if (!bound) {
        Log::Warning(LogGraphView, "A node creation menu row {Key} could not be bound ({Error})",
                     item.key, ErrorCodeName(bound.Error()));
    }

    InvalidateLayout();
    return bound;
}

Vec2 GraphActionMenuRow::ComputeDesiredSize(float) const noexcept {
    return {0, menu_.Style().rowHeight};
}

Result<void> GraphActionMenuRow::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!initialized_) {
        return Result<void>::Success();
    }

    const float gap = menu_.Style().rowGap;
    float x = gap;
    const Vec2 expanderSize = expander_->ComputeDesiredSize(1);
    auto arranged = PlaceGraphActionMenuCell(*expander_, geometry, x, expanderSize);
    x += expanderSize.x + gap;
    if (arranged) {
        const float width = geometry.size.x > x ? geometry.size.x - x : 0.0f;
        arranged =
            PlaceGraphActionMenuCell(*name_, geometry, x, {width, name_->GetDesiredSize().y});
    }

    return arranged;
}

} // namespace rocks::editor
