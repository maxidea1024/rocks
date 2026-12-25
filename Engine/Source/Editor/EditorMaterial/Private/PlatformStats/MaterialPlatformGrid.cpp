#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialPlatformGrid.h"

#include "MaterialPlatformScrollArea.h"
#include "MaterialPlatformTable.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Localization/Text.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/FontStyle.h>
#include <UiCore/ThemeColors.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Scrolling/ScrollView.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace {

// 이름 열의 폭이다(UE SMaterialEditorStatsWidget과 같다).
constexpr float PlatformNameColumnWidths[MaterialPlatformNameColumns] = {150.0f, 200.0f, 150.0f};
constexpr float PlatformValueColumnMinimum = 100.0f;
constexpr float PlatformValueColumnMaximum = 400.0f;
// 칸의 안쪽 여백이다(왼쪽, 위, 오른쪽, 아래).
constexpr Vec4 PlatformCellPadding{4.0f, 2.0f, 4.0f, 2.0f};
constexpr float PlatformRowHeight = 24.0f;
constexpr float PlatformCellIconGap = 4.0f;
// 한 줄 걸러 깔아 넓은 표에서 줄을 따라 읽게 한다(Message Log와 같은 모양).
constexpr float PlatformAlternateRowOpacity = 0.65f;

float CellLabelWidth(float column, bool hasIcon) noexcept {
    const float icon = hasIcon ? ui::icons::Icon16.x + PlatformCellIconGap : 0.0f;
    return column - PlatformCellPadding.x - PlatformCellPadding.z - icon;
}

} // namespace

MaterialPlatformGrid::MaterialPlatformGrid(Allocator& allocator) noexcept
    : allocator_(allocator), widths_(allocator), labels_(allocator) {
}

MaterialPlatformGrid::~MaterialPlatformGrid() noexcept = default;

Result<void> MaterialPlatformGrid::Initialize(const SharedPtr<ui::TextShaper>& shaper) noexcept {
    if (area_ || !shaper) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto area = SharedPtr<MaterialPlatformScrollArea>::TryMake(allocator_, allocator_);
    auto body = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto header = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto scroll = SharedPtr<ui::ScrollView>::TryMake(allocator_, allocator_);
    auto rows = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    if (!area || !body || !header || !scroll || !rows) {
        return Result<void>::Failure(!area     ? area.Error()
                                     : !body   ? body.Error()
                                     : !header ? header.Error()
                                     : !scroll ? scroll.Error()
                                               : rows.Error());
    }

    Result<void> built = scroll.Value()->TryAddChild(rows.Value());
    if (built) {
        built = body.Value()->TryAddSlot(header.Value(), {});
    }

    if (built) {
        built = body.Value()->TryAddSlot(scroll.Value(), ui::Fill(1));
    }

    if (built) {
        built = area.Value()->Initialize(body.Value(), scroll.Value());
    }

    if (!built) {
        return built;
    }

    shaper_ = shaper;
    area_ = Move(area.Value());
    headerPlace_ = Move(header.Value());
    rowScroll_ = Move(scroll.Value());
    rowPlace_ = Move(rows.Value());
    return Result<void>::Success();
}

SharedPtr<ui::Element> MaterialPlatformGrid::Content() const noexcept {
    return area_;
}

ui::TextLabel* MaterialPlatformGrid::HeaderLabel(usize column) const noexcept {
    return column < widths_.Size() ? labels_[column].Get() : nullptr;
}

ui::TextLabel* MaterialPlatformGrid::Label(usize row, usize column) const noexcept {
    const usize index = (row + 1) * widths_.Size() + column;
    return column < widths_.Size() && index < labels_.Size() ? labels_[index].Get() : nullptr;
}

Result<SharedPtr<ui::TextLabel>>
MaterialPlatformGrid::MakeLabel(const MaterialPlatformCell& cell) const noexcept {
    using Made = Result<SharedPtr<ui::TextLabel>>;
    if (cell.text.IsEmpty()) {
        return Made::Success(SharedPtr<ui::TextLabel>{});
    }

    const ui::FontStyle font{cell.isBold ? ui::Typeface::Bold : ui::Typeface::Regular,
                             ui::NormalFontSize};
    auto label = ui::MakeStyledLabel(allocator_, shaper_, cell.text, font);
    if (!label) {
        return label;
    }

    label.Value()->SetColor(cell.color);
    if (auto told = ui::SetTextToolTip(*label.Value(), allocator_, shaper_, cell.toolTip); !told) {
        return Made::Failure(told.Error());
    }

    return label;
}

Result<void> MaterialPlatformGrid::MakeLabels(Span<const MaterialPlatformCell> cells,
                                              usize columns, Labels& out,
                                              Array<float>& widths) const noexcept {
    for (usize column = 0; column < columns; ++column) {
        SharedPtr<ui::TextLabel> shown;
        if (column < cells.Size()) {
            auto label = MakeLabel(cells[column]);
            if (!label) {
                return Result<void>::Failure(label.Error());
            }

            shown = Move(label.Value());
        }

        if (shown && column >= MaterialPlatformNameColumns) {
            // 재는 폭에 칸의 여백과 아이콘을 더한다.
            const float extra = -CellLabelWidth(0.0f, cells[column].hasError);
            const float wanted = math::Ceil(shown->ComputeDesiredSize(1.0f).x + extra);
            widths[column] =
                math::Clamp(wanted, widths[column], PlatformValueColumnMaximum);
        }

        if (auto added = out.TryPushBack(Move(shown)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<SharedPtr<ui::HorizontalStack>>
MaterialPlatformGrid::MakeRow(Span<const MaterialPlatformCell> cells,
                              Span<const SharedPtr<ui::TextLabel>> labels,
                              Span<const float> widths, bool isHeader) const noexcept {
    using Made = Result<SharedPtr<ui::HorizontalStack>>;
    auto row = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    if (!row) {
        return Made::Failure(row.Error());
    }

    for (usize column = 0; column < widths.Size(); ++column) {
        auto cell = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
        auto line = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
        if (!cell || !line) {
            return Made::Failure(!cell ? cell.Error() : line.Error());
        }

        ui::Frame& frame = *cell.Value();
        Result<void> ready = frame.SetStyleBrush(ui::StyleBrush::None());
        if (ready) {
            ready = frame.SetPadding(PlatformCellPadding);
        }

        const bool hasError = column < cells.Size() && cells[column].hasError;
        if (ready && hasError) {
            auto icon = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
            if (!icon) {
                return Made::Failure(icon.Error());
            }

            icon.Value()->SetDesiredSize(ui::icons::Icon16);
            ready = icon.Value()->SetStyleBrush(ui::StyleBrush::Svg(
                ui::icons::Error, ui::icons::Icon16, ui::ThemeSlot::Error));
            if (ready) {
                ready = line.Value()->TryAddSlot(icon.Value(),
                                                 {.after = PlatformCellIconGap,
                                                  .alignment = ui::StackAlignment::Center});
            }
        }

        const SharedPtr<ui::TextLabel>& label = labels[column];
        if (ready && label) {
            // 폭을 정해 두어야 줄 수를 배치 전에 안다. 넘지 않는 글은 제 폭 그대로다.
            const float width = CellLabelWidth(widths[column], hasError);
            if (label->ComputeDesiredSize(1.0f).x > width) {
                ready = label->SetLayoutOptions(width, text::TextAlignment::Left, true);
            }

            if (ready) {
                ready = line.Value()->TryAddSlot(label,
                                                 {.alignment = ui::StackAlignment::Center});
            }
        }

        if (ready) {
            ready = frame.TryAddChild(line.Value());
        }

        if (ready) {
            const bool isName = column < MaterialPlatformNameColumns;
            frame.SetDesiredSize({widths[column], PlatformRowHeight});
            frame.SetContentAlignment(isName && !isHeader ? ui::StackAlignment::Start
                                                          : ui::StackAlignment::Center,
                                      ui::StackAlignment::Center);
            ready = row.Value()->TryAddSlot(
                cell.Value(), {.minSize = widths[column], .maxSize = widths[column]});
        }

        if (!ready) {
            return Made::Failure(ready.Error());
        }
    }

    return row;
}

Result<void> MaterialPlatformGrid::Show(const MaterialPlatformTable& table) noexcept {
    if (!area_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const usize columns = table.header.Size();
    Array<float> widths(allocator_);
    for (usize column = 0; column < columns; ++column) {
        const float width = column < MaterialPlatformNameColumns ? PlatformNameColumnWidths[column]
                                                                 : PlatformValueColumnMinimum;
        if (auto added = widths.TryPushBack(width); !added) {
            return added;
        }
    }

    // 폭은 모든 칸의 글을 재어야 안다.
    Labels labels(allocator_);
    Result<void> made = MakeLabels(table.header.View(), columns, labels, widths);
    for (const MaterialPlatformRow& row : table.rows) {
        if (made) {
            made = MakeLabels(row.cells.View(), columns, labels, widths);
        }
    }

    if (!made) {
        return made;
    }

    auto header = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto rows = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto names = MakeRow(table.header.View(), labels.View().Left(columns), widths.View(), true);
    if (!header || !rows || !names) {
        return Result<void>::Failure(!header ? header.Error()
                                     : !rows ? rows.Error()
                                             : names.Error());
    }

    made = header.Value()->SetStyleBrush(ui::DefaultHeaderRowStyle().background);
    if (made) {
        made = header.Value()->TryAddChild(names.Value());
    }

    for (usize index = 0; made && index < table.rows.Size(); ++index) {
        auto frame = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
        auto cells = MakeRow(table.rows[index].cells.View(),
                             labels.View().Slice((index + 1) * columns, columns), widths.View(),
                             false);
        if (!frame || !cells) {
            return Result<void>::Failure(!frame ? frame.Error() : cells.Error());
        }

        ui::StyleBrush background = ui::DefaultTableRowStyle().evenRow;
        if (index % 2 != 0) {
            background = ui::StyleBrush::Color(ui::ThemeSlot::Header);
            background.opacity = PlatformAlternateRowOpacity;
        }

        made = frame.Value()->SetStyleBrush(background);
        if (made) {
            made = frame.Value()->TryAddChild(cells.Value());
        }

        if (made) {
            made = rows.Value()->TryAddSlot(frame.Value(), {});
        }
    }

    if (made) {
        made = headerPlace_->TryAddSlot(header.Value(), {});
    }

    if (made) {
        made = rowPlace_->TryAddSlot(rows.Value(), {});
    }

    if (!made) {
        (void)headerPlace_->RemoveChild(*header.Value());
        (void)rowPlace_->RemoveChild(*rows.Value());
        return made;
    }

    // 배치하기 전에 앞의 것을 빼므로 보던 자리가 흔들리지 않는다.
    if (header_) {
        (void)headerPlace_->RemoveChild(*header_);
        (void)rowPlace_->RemoveChild(*rows_);
    }

    header_ = Move(header.Value());
    rows_ = Move(rows.Value());
    widths_ = Move(widths);
    labels_ = Move(labels);
    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
