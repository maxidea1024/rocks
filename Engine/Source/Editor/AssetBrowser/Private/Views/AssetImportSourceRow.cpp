#include "AssetImportSourceRow.h"

#include "AssetBrowserViewMetrics.h"

#include <UiCore/PaintList.h>
#include <UiCore/Style.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/MetricStyles.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

// 번갈이 행 바탕의 불투명도다(Outliner 행과 같다).
constexpr float ImportSourceAlternateOpacity = 0.65f;

} // namespace

AssetImportSourceRow::AssetImportSourceRow(Allocator& allocator, SharedPtr<ui::HeaderRow> header,
                                           bool alternate) noexcept
    : Element(allocator), allocator_(allocator), header_(Move(header)), cells_(allocator),
      alternate_(alternate) {
}

AssetImportSourceRow::~AssetImportSourceRow() noexcept = default;

Result<void> AssetImportSourceRow::Initialize(const SharedPtr<ui::TextShaper>& shaper,
                                              const SharedPtr<ui::TextLabel>& ellipsis,
                                              Span<const Text> cells) noexcept {
    if (!cells_.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    for (const Text& cell : cells) {
        auto label =
            ui::MakePlainLabel(allocator_, shaper, ui::BlankIfEmpty(cell), ui::NormalFontSize);
        if (!label) {
            return Result<void>::Failure(label.Error());
        }

        label.Value()->SetEllipsisMarker(ellipsis);
        label.Value()->SetOverflow(ui::TextOverflow::End);
        auto added = ui::SetTextToolTip(*label.Value(), allocator_, shaper, cell);
        if (added) {
            added = TryAddChild(label.Value());
        }

        if (added) {
            added = cells_.TryPushBack(label.Value());
        }

        if (!added) {
            return added;
        }
    }

    return Result<void>::Success();
}

StringView AssetImportSourceRow::CellShown(usize column) const noexcept {
    return column < cells_.Size() ? cells_[column]->GetText() : StringView{};
}

Vec2 AssetImportSourceRow::ComputeDesiredSize(float) const noexcept {
    return {0, AssetBrowserListRowHeight};
}

Result<void> AssetImportSourceRow::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    const float gap = FindMetric(ui::SpacingSmallMetric);
    for (usize at = 0; at < cells_.Size(); ++at) {
        const ui::HeaderColumnLayout column = header_->ColumnLayout(at);
        const float width = column.width > gap * 2 ? column.width - gap * 2 : 0.0f;
        const Vec2 size{width, cells_[at]->GetDesiredSize().y};
        if (auto arranged = cells_[at]->ArrangeIfNeeded(geometry.MakeChild(
                size, {1, 0, 0, 1, column.x + gap, (geometry.size.y - size.y) * 0.5f}, {}, {}));
            !arranged) {
            return arranged;
        }
    }

    return Result<void>::Success();
}

Result<void> AssetImportSourceRow::OnPaint(ui::PaintList& list, int32 layer) const noexcept {
    if (!alternate_) {
        return Result<void>::Success();
    }

    ui::StyleBrush background = ui::StyleBrush::Color(ui::ThemeSlot::Header);
    background.opacity = ImportSourceAlternateOpacity;
    return list.TryAddBrush(GetGeometry(), background.Resolve(list.Theme(), list.ColorContext()),
                            LinearColor{1, 1, 1, 1}, layer);
}

} // namespace rocks::editor
