#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AudioInspectorTableRow.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <EditorFramework/Style/ListRowColors.h>
#include <UiCore/ColorRef.h>
#include <UiCore/PaintList.h>
#include <UiCore/Style.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

// 칸 안 좌우 여백이다(헤더 글자와 맞춘다).
constexpr float CellPadding = 6.0f;
constexpr Vec2 CellIconSize{16.0f, 16.0f};
constexpr float HoveredRowOpacity = 0.45f;
constexpr float AlternateRowOpacity = 0.65f;
constexpr float FadedRowOpacity = 0.45f;

} // namespace

AudioInspectorTableRow::AudioInspectorTableRow(Allocator& allocator,
                                               SharedPtr<ui::TextShaper> shaper,
                                               SharedPtr<ui::HeaderRow> header) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), header_(Move(header)),
      cells_(allocator) {
}

AudioInspectorTableRow::~AudioInspectorTableRow() noexcept = default;

Result<void> AudioInspectorTableRow::Initialize(IconHandler&& onIcon) noexcept {
    if (!cells_.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    const usize count = header_->ColumnCount();
    if (auto reserved = cells_.TryReserve(count); !reserved) {
        return reserved;
    }

    // 좁은 칸에서 잘린 값이 온전한 값으로 읽히지 않게 한다.
    auto marker = ui::MakeEllipsisMarker(allocator_, shaper_, ui::NormalFontSize);
    if (!marker) {
        return Result<void>::Failure(marker.Error());
    }

    for (usize column = 0; column < count; ++column) {
        auto label = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
        if (!label) {
            return Result<void>::Failure(label.Error());
        }

        // 누르기는 행이 받는다.
        label.Value()->SetVisibility(ui::Visibility::HitTestInvisible);
        label.Value()->SetClipToBounds(true);
        label.Value()->SetEllipsisMarker(marker.Value());
        label.Value()->SetOverflow(ui::TextOverflow::End);
        label.Value()->SetColor(ListRowTextColor(selected_));
        if (auto added = TryAddChild(label.Value()); !added) {
            return added;
        }

        Cell cell(allocator_);
        cell.label = label.Value();
        if (auto added = cells_.TryPushBack(Move(cell)); !added) {
            return added;
        }
    }

    onIcon_ = Move(onIcon);
    return Result<void>::Success();
}

void AudioInspectorTableRow::SetItem(ui::TableItem item) noexcept {
    if (item_ != item) {
        item_ = item;
        InvalidatePaint();
    }
}

Result<void> AudioInspectorTableRow::Show(Cell& cell, const Text& text) noexcept {
    auto bound = ui::BindPlainLabel(*cell.label, shaper_, text, ui::NormalFontSize);
    InvalidateArrangement();
    return bound;
}

Result<void> AudioInspectorTableRow::SetText(usize column, StringView text) noexcept {
    Cell& cell = cells_[column];
    if (!cell.stamp && cell.text.View() == text) {
        return Result<void>::Success();
    }

    if (auto assigned = cell.text.TryAssign(text); !assigned) {
        return assigned;
    }

    cell.stamp = {};

    return Show(cell, Text::FromValue(text));
}

bool AudioInspectorTableRow::Shows(usize column, Optional<int64> stamp) const noexcept {
    return cells_[column].stamp == stamp;
}

Result<void> AudioInspectorTableRow::SetValue(usize column, int64 stamp,
                                              const Text& text) noexcept {
    cells_[column].stamp = stamp;
    cells_[column].text.Clear();
    return Show(cells_[column], text);
}

Result<void> AudioInspectorTableRow::ClearValue(usize column) noexcept {
    cells_[column].stamp = {};
    cells_[column].text.Clear();
    return Show(cells_[column], Text::FromValue(StringView()));
}

void AudioInspectorTableRow::SetIcon(usize column, ui::VectorImageKey icon, bool on) noexcept {
    Cell& cell = cells_[column];
    if (cell.icon != icon || cell.on != on) {
        cell.icon = icon;
        cell.on = on;
        InvalidatePaint();
    }
}

void AudioInspectorTableRow::SetFaded(bool faded) noexcept {
    if (faded_ != faded) {
        faded_ = faded;
        (void)SetRenderOpacity(faded ? FadedRowOpacity : 1.0f);
    }
}

void AudioInspectorTableRow::SetSelected(bool selected) noexcept {
    if (selected_ != selected) {
        selected_ = selected;
        for (const Cell& cell : cells_) {
            if (cell.label) {
                cell.label->SetColor(ListRowTextColor(selected_));
            }
        }

        InvalidatePaint();
    }
}

StringView AudioInspectorTableRow::CellText(usize column) const noexcept {
    return cells_[column].label->GetText();
}

bool AudioInspectorTableRow::IsIconOn(usize column) const noexcept {
    return cells_[column].on;
}

Vec2 AudioInspectorTableRow::ComputeDesiredSize(float) const noexcept {
    return {0, AudioInspectorRowHeight};
}

Result<void> AudioInspectorTableRow::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    for (usize column = 0; column < cells_.Size(); ++column) {
        const ui::HeaderColumnLayout place = header_->ColumnLayout(column);
        ui::TextLabel& label = *cells_[column].label;
        const float height = label.GetDesiredSize().y;
        const float width =
            place.visible ? math::Max(place.width - CellPadding * 2.0f, 0.0f) : 0.0f;
        const float top = (geometry.size.y - height) * 0.5f;
        auto arranged = label.ArrangeIfNeeded(
            geometry.MakeChild({width, height}, {1, 0, 0, 1, place.x + CellPadding, top}, {}, {}));
        if (!arranged) {
            return arranged;
        }
    }

    return Result<void>::Success();
}

ui::Geometry AudioInspectorTableRow::IconGeometry(usize column) const noexcept {
    const ui::Geometry& row = GetGeometry();
    const ui::HeaderColumnLayout place = header_->ColumnLayout(column);
    const float left = place.x + (place.width - CellIconSize.x) * 0.5f;
    const float top = (row.size.y - CellIconSize.y) * 0.5f;
    return row.MakeChild(CellIconSize, {1, 0, 0, 1, left, top}, {}, {});
}

Result<void> AudioInspectorTableRow::OnPaint(ui::PaintList& list, int32 layer) const noexcept {
    ui::StyleBrush background;
    bool hasBackground = true;
    if (selected_) {
        background = ui::StyleBrush::Color(ui::ThemeSlot::Select);
    } else if (hoverCount_ != 0) {
        background = ui::StyleBrush::Color(ui::ThemeSlot::Hover);
        background.opacity = HoveredRowOpacity;
    } else if (item_.listIndex % 2 != 0) {
        background = ui::StyleBrush::Color(ui::ThemeSlot::Header);
        background.opacity = AlternateRowOpacity;
    } else {
        hasBackground = false;
    }

    if (hasBackground) {
        auto painted =
            list.TryAddBrush(GetGeometry(), background.Resolve(list.Theme(), list.ColorContext()),
                             LinearColor{1, 1, 1, 1}, layer);
        if (!painted) {
            return painted;
        }
    }

    for (usize column = 0; column < cells_.Size(); ++column) {
        const Cell& cell = cells_[column];
        if (cell.icon.IsNull() || !header_->ColumnLayout(column).visible) {
            continue;
        }

        const ui::StyleBrush icon = ui::StyleBrush::Svg(
            cell.icon, CellIconSize,
            cell.on ? (selected_ ? ui::ThemeSlot::White : ui::ThemeSlot::Primary)
                    : ui::ThemeSlot::White25);
        auto painted =
            list.TryAddBrush(IconGeometry(column), icon.Resolve(list.Theme(), list.ColorContext()),
                             LinearColor{1, 1, 1, 1}, layer);
        if (!painted) {
            return painted;
        }
    }

    return Result<void>::Success();
}

Optional<usize> AudioInspectorTableRow::IconAt(Vec2 position) const noexcept {
    for (usize column = 0; column < cells_.Size(); ++column) {
        if (!cells_[column].icon.IsNull() && header_->ColumnLayout(column).visible &&
            IconGeometry(column).Contains(position)) {
            return column;
        }
    }

    return {};
}

ui::PointerReply AudioInspectorTableRow::OnPointerEvent(const ui::PointerEvent& event) noexcept {
    // 아이콘은 단추다. 누르기가 행 고르기나 두 번 누르기로 가지 않게 여기서 끝낸다. 도는 테이블은
    // 놓기 전에 줄이 자리를 바꿀 수 있어 누를 때 바로 한다.
    const bool press = event.type == ui::PointerEventType::Down;
    const bool release = event.type == ui::PointerEventType::Up;
    if (event.button == input::MouseButton::Left && (press || release)) {
        if (const Optional<usize> column = IconAt(event.position)) {
            if (press) {
                onIcon_.ExecuteIfBound(item_.key, *column);
            }

            return {.handled = true};
        }
    }

    return Element::OnPointerEvent(event);
}

input::MouseCursor AudioInspectorTableRow::QueryMouseCursor(Vec2 position) const noexcept {
    return IconAt(position) ? input::MouseCursor::Hand : Element::QueryMouseCursor(position);
}

void AudioInspectorTableRow::OnMouseEnter(uint32) noexcept {
    if (++hoverCount_ == 1) {
        InvalidatePaint();
    }
}

void AudioInspectorTableRow::OnMouseLeave(uint32) noexcept {
    if (hoverCount_ != 0 && --hoverCount_ == 0) {
        InvalidatePaint();
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
