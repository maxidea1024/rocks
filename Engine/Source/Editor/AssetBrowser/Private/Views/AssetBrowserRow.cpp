#include "AssetBrowserRow.h"

#include "../AssetBrowserLog.h"

#include <Core/Diagnostics/Log.h>
#include <UiCore/PaintList.h>
#include <UiCore/Style.h>
#include <UiCore/Styles/FontStyle.h>

namespace rocks::editor {

namespace {

// 행 왼쪽 여백과 부품 사이 간격이다(견본 Content Browser 폴더 행과 같다).
constexpr float RowGap = 4.0f;

Result<void> PlaceCell(ui::Element& child, const ui::Geometry& row, float x, Vec2 size) noexcept {
    return child.ArrangeIfNeeded(
        row.MakeChild(size, {1, 0, 0, 1, x, (row.size.y - size.y) * 0.5f}, {}, {}));
}

} // namespace

AssetBrowserRow::AssetBrowserRow(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                                 bool tree) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), tree_(tree) {
}

Result<void> AssetBrowserRow::Initialize() noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto name = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    if (tree_) {
        auto expander = SharedPtr<ui::ExpanderArrow>::TryMake(allocator_, allocator_);
        if (!expander) {
            return Result<void>::Failure(expander.Error());
        }

        if (auto added = TryAddChild(expander.Value()); !added) {
            return added;
        }

        expander_ = expander.Value();
    }

    if (auto added = TryAddChild(name.Value()); !added) {
        return added;
    }

    name_ = name.Value();
    name_->SetVisibility(ui::Visibility::HitTestInvisible);
    initialized_ = true;
    return Result<void>::Success();
}

Result<void> AssetBrowserRow::Bind(const ui::TableItem& item, StringView name) noexcept {
    if (!initialized_ || !shaper_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (expander_) {
        expander_->Bind(item);
    }

    auto shaped = shaper_->ShapeStyled(*name_, name, ui::FontStyle{});
    if (!shaped) {
        Log::Warning(LogAssetBrowser, "Asset Browser row '{Name}' could not be shaped ({Error})",
                     name, ErrorCodeName(shaped.Error()));
    }

    InvalidateLayout();
    return shaped;
}

void AssetBrowserRow::SetSelected(bool selected) noexcept {
    if (selected_ != selected) {
        selected_ = selected;
        InvalidatePaint();
    }
}

Vec2 AssetBrowserRow::ComputeDesiredSize(float) const noexcept {
    return {0, AssetBrowserRowHeight};
}

Result<void> AssetBrowserRow::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!initialized_) {
        return Result<void>::Success();
    }

    float x = RowGap;
    if (expander_) {
        const Vec2 size = expander_->ComputeDesiredSize(1);
        if (auto placed = PlaceCell(*expander_, geometry, x, size); !placed) {
            return placed;
        }

        x += size.x + RowGap;
    }

    const float width = geometry.size.x > x ? geometry.size.x - x : 0.0f;
    return PlaceCell(*name_, geometry, x, {width, name_->GetDesiredSize().y});
}

Result<void> AssetBrowserRow::OnPaint(ui::PaintList& list, int32 layer) const noexcept {
    if (!selected_) {
        return Result<void>::Success();
    }

    const ui::StyleBrush brush = ui::StyleBrush::Color(ui::ThemeSlot::Select);
    return list.TryAddBrush(GetGeometry(), brush.Resolve(list.Theme(), list.ColorContext()),
                            LinearColor{1, 1, 1, 1}, layer);
}

} // namespace rocks::editor
