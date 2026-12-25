#include "GraphActionTreeRow.h"

#include "GraphActionTree.h"
#include "GraphViewLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Lists/ExpanderArrow.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

Result<void> PlaceGraphActionCell(ui::Element& child, const ui::Geometry& row, float x,
                                  Vec2 size) noexcept {
    return child.ArrangeIfNeeded(
        row.MakeChild(size, {1, 0, 0, 1, x, (row.size.y - size.y) * 0.5f}, {}, {}));
}

} // namespace

GraphActionTreeRow::GraphActionTreeRow(Allocator& allocator, GraphActionTree& actions) noexcept
    : Element(allocator), allocator_(allocator), actions_(actions) {
}

GraphActionTreeRow::~GraphActionTreeRow() noexcept = default;

Result<void> GraphActionTreeRow::Initialize() noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto expander = SharedPtr<ui::ExpanderArrow>::TryMake(allocator_, allocator_);
    auto name = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    auto shortcut = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    if (!expander || !name || !shortcut) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto ready =
        ui::EnableEllipsis(*name.Value(), allocator_, actions_.Shaper(), ui::NormalFontSize);
    if (ready) {
        ready = TryAddChild(expander.Value());
    }

    if (ready) {
        ready = TryAddChild(name.Value());
    }

    if (ready) {
        ready = TryAddChild(shortcut.Value());
    }

    if (!ready) {
        return ready;
    }

    expander_ = expander.Value();
    name_ = name.Value();
    shortcut_ = shortcut.Value();
    shortcut_->SetVisibility(ui::Visibility::Collapsed);
    // 툴팁은 행이 단다.
    name_->SetVisibility(ui::Visibility::HitTestInvisible);
    initialized_ = true;
    return Result<void>::Success();
}

Result<void> GraphActionTreeRow::Bind(ui::TableItem item) noexcept {
    if (!initialized_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    key_ = item.key;
    expander_->Bind(item);
    // 이름은 실행 중 값이다(등록 서술의 영어 원문 — 서술 문구 규칙 GD-V11).
    const ui::Typeface typeface =
        actions_.IsCategoryKey(item.key) ? ui::Typeface::Bold : ui::Typeface::Regular;
    auto bound = name_->BindText(Text::FromValue(actions_.KeyLabel(item.key)), actions_.Shaper(),
                                 ui::FontStyle{.typeface = typeface, .size = ui::NormalFontSize});
    if (bound) {
        Array<ui::TextByteRange> ranges(allocator_);
        bound = actions_.KeyHighlights(item.key, ranges);
        if (bound) {
            bound = name_->SetHighlightRanges(ranges.View(),
                                              ui::ColorRef::FromTheme(ui::ThemeSlot::Highlight));
        }
    }

    if (bound) {
        const Text shortcut = actions_.KeyShortcut(item.key);
        shortcut_->SetVisibility(shortcut.IsEmpty() ? ui::Visibility::Collapsed
                                                    : ui::Visibility::HitTestInvisible);
        if (!shortcut.IsEmpty()) {
            bound = shortcut_->BindText(shortcut, actions_.Shaper(),
                                        ui::FontStyle{.size = ui::NormalFontSize});
        }
    }

    if (bound) {
        // 줄었는지는 배치가 정한다.
        bound = UpdateToolTip(false);
    }

    if (!bound) {
        Log::Warning(LogGraphView, "A graph node list row {Key} could not be bound ({Error})",
                     item.key, ErrorCodeName(bound.Error()));
    }

    InvalidateLayout();
    return bound;
}

Result<void> GraphActionTreeRow::UpdateToolTip(bool shortened) noexcept {
    shortened_ = shortened;
    const StringView description = actions_.KeyToolTip(key_);
    if (!shortened) {
        return ui::SetTextToolTip(*this, allocator_, actions_.Shaper(),
                                  Text::FromValue(description));
    }

    String text(allocator_);
    auto built = text.TryAppend(actions_.KeyLabel(key_));
    if (built && !description.IsEmpty()) {
        built = text.TryAppend("\n");
        if (built) {
            built = text.TryAppend(description);
        }
    }

    if (!built) {
        return built;
    }

    return ui::SetTextToolTip(*this, allocator_, actions_.Shaper(), Text::FromValue(text.View()));
}

Vec2 GraphActionTreeRow::ComputeDesiredSize(float) const noexcept {
    return {0, actions_.RowHeight()};
}

Result<void> GraphActionTreeRow::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!initialized_) {
        return Result<void>::Success();
    }

    const float gap = actions_.RowGap();
    const Vec2 expanderSize = expander_->ComputeDesiredSize(1);
    if (auto placed = PlaceGraphActionCell(*expander_, geometry, gap, expanderSize); !placed) {
        return placed;
    }

    const float x = gap + expanderSize.x + gap;
    float right = geometry.size.x - gap;
    if (shortcut_->GetVisibility() != ui::Visibility::Collapsed) {
        const Vec2 size = shortcut_->GetDesiredSize();
        const float left = math::Max(x, right - size.x);
        if (auto placed = PlaceGraphActionCell(*shortcut_, geometry, left, size); !placed) {
            return placed;
        }

        right = left - gap;
    }

    const float width = math::Max(0.0f, right - x);
    if (auto placed = PlaceGraphActionCell(*name_, geometry, x, {width, name_->GetDesiredSize().y});
        !placed) {
        return placed;
    }

    if (name_->IsTruncated() == shortened_) {
        return Result<void>::Success();
    }

    return UpdateToolTip(!shortened_);
}

} // namespace rocks::editor
