#include "FontPageTile.h"

#include "FontIssueMarker.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <UiCore/Checkerboard.h>
#include <UiCore/PaintList.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/StyleMetrics.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

// Docs/Design/Font 17.7절.
namespace rocks::editor {

namespace {

namespace font_page_tile_file {

constexpr TextLiteral PageNameText = Loc("FontEditor.Pages.PageName", "Page {Number}");
constexpr TextLiteral PageToolTipText =
    Loc("FontEditor.Pages.PageToolTip", "Page {Number}\n{Width} x {Height}");
// 고른 페이지를 덮는 강조색의 불투명도와 테두리의 두께다.
constexpr float SelectionOpacity = 0.15f;
constexpr float SelectionBorder = 2.0f;

ui::Geometry PlaceAt(const ui::Geometry& parent, Vec2 position, Vec2 size) noexcept {
    return parent.MakeChild(size, {1, 0, 0, 1, position.x, position.y}, {}, {});
}

} // namespace font_page_tile_file

} // namespace

using namespace font_page_tile_file;

FontPageTile::FontPageTile(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)) {
}

FontPageTile::~FontPageTile() noexcept = default;

Result<void> FontPageTile::Initialize() noexcept {
    if (marker_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto marker = SharedPtr<FontIssueMarker>::TryMake(allocator_, allocator_, shaper_);
    auto reason =
        ui::MakePlainLabel(allocator_, shaper_, ui::BlankIfEmpty(Text()), ui::NormalFontSize);
    if (!marker || !reason) {
        return Result<void>::Failure(!marker ? marker.Error() : reason.Error());
    }

    marker_ = Move(marker.Value());
    reason_ = Move(reason.Value());
    reason_->SetVisibility(ui::Visibility::Collapsed);
    auto added = TryAddChild(SharedPtr<ui::Element>(reason_));
    return added ? TryAddChild(SharedPtr<ui::Element>(marker_)) : Move(added);
}

Result<void> FontPageTile::Show(uint32 number, const FontPageShape& shape, ui::UiTextureId texture,
                                const Text& problem, const FontIssueNotes& notes) noexcept {
    number_ = number;
    problem_ = problem.Clone();
    const bool isShown = problem_.IsEmpty();
    pageSize_ =
        isShown ? Vec2(static_cast<float>(shape.width), static_cast<float>(shape.height)) : Vec2{};
    texture_ = isShown ? texture : ui::NoUiTexture;
    reason_->SetVisibility(isShown ? ui::Visibility::Collapsed : ui::Visibility::Visible);
    Result<void> shown =
        ui::BindPlainLabel(*reason_, shaper_, ui::BlankIfEmpty(problem_), ui::NormalFontSize);
    if (shown) {
        shown = marker_->Show(notes);
    }

    if (shown) {
        shown =
            ui::SetTextToolTip(*this, allocator_, shaper_,
                               isShown ? Text::Format(PageToolTipText, {{"Number", number},
                                                                        {"Width", shape.width},
                                                                        {"Height", shape.height}})
                                       : Text::Format(PageNameText, {{"Number", number}}));
    }

    InvalidateLayout();
    InvalidatePaint();
    return shown;
}

void FontPageTile::SetSelected(bool isSelected) noexcept {
    if (isSelected_ != isSelected) {
        isSelected_ = isSelected;
        InvalidatePaint();
    }
}

Vec2 FontPageTile::ContentSize() const noexcept {
    if (!reason_ || problem_.IsEmpty()) {
        return pageSize_;
    }

    const float inset = ui::DefaultStyleMetrics().spacing.small;
    const Vec2 text = reason_->GetDesiredSize();
    const float icon =
        marker_->GetVisibility() == ui::Visibility::Collapsed ? 0.0f : ui::icons::Icon16.x + inset;
    return {text.x + icon + inset * 2.0f,
            math::Max(text.y, icon > 0.0f ? ui::icons::Icon16.y : 0.0f) + inset * 2.0f};
}

Vec2 FontPageTile::ComputeDesiredSize(float) const noexcept {
    const Vec2 content = ContentSize();
    return {content.x, content.y + FontPageGap};
}

Result<void> FontPageTile::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!marker_) {
        return Result<void>::Success();
    }

    const float inset = ui::DefaultStyleMetrics().spacing.small;
    const float icon =
        marker_->GetVisibility() == ui::Visibility::Collapsed ? 0.0f : ui::icons::Icon16.x + inset;
    if (icon > 0.0f) {
        if (auto placed =
                marker_->ArrangeIfNeeded(PlaceAt(geometry, {inset, inset}, ui::icons::Icon16));
            !placed) {
            return placed;
        }
    }

    return problem_.IsEmpty() ? Result<void>::Success()
                              : reason_->ArrangeIfNeeded(PlaceAt(geometry, {inset + icon, inset},
                                                                 reason_->GetDesiredSize()));
}

Result<void> FontPageTile::OnPaint(ui::PaintList& list, int32 layer) const noexcept {
    if (!(pageSize_.x > 0.0f) || !(pageSize_.y > 0.0f)) {
        return Result<void>::Success();
    }

    const ui::Geometry page = PlaceAt(GetGeometry(), {}, pageSize_);
    auto painted = ui::PaintCheckerboard(list, page, {}, layer);
    if (!painted || texture_ == ui::NoUiTexture) {
        return painted;
    }

    ui::Brush brush;
    brush.mode = ui::BrushMode::Image;
    brush.resource = texture_;
    return list.TryAddBrush(page, brush, list.Theme().Get(ui::ThemeSlot::White), layer);
}

Result<void> FontPageTile::OnPaintOverlay(ui::PaintList& list, int32 layer) const noexcept {
    if (!isSelected_) {
        return Result<void>::Success();
    }

    const Vec2 size = ContentSize();
    const LinearColor accent = list.Theme().Get(ui::ThemeSlot::Primary);
    ui::PaintBox shade;
    shade.geometry = PlaceAt(GetGeometry(), {}, size);
    shade.layer = layer;
    shade.color = {accent.r, accent.g, accent.b, SelectionOpacity};
    if (auto painted = list.TryAddBox(shade); !painted) {
        return painted;
    }

    // 테두리는 칸의 안쪽에 있어 목록의 끝에서도 잘리지 않는다.
    const float inner = math::Max(0.0f, size.y - SelectionBorder * 2.0f);
    const Vec4 sides[] = {{0.0f, 0.0f, size.x, SelectionBorder},
                          {0.0f, size.y - SelectionBorder, size.x, SelectionBorder},
                          {0.0f, SelectionBorder, SelectionBorder, inner},
                          {size.x - SelectionBorder, SelectionBorder, SelectionBorder, inner}};
    for (const Vec4& side : sides) {
        ui::PaintBox edge;
        edge.geometry = PlaceAt(GetGeometry(), {side.x, side.y}, {side.z, side.w});
        edge.layer = layer;
        edge.color = accent;
        if (auto painted = list.TryAddBox(edge); !painted) {
            return painted;
        }
    }

    return Result<void>::Success();
}

Text FontPageTile::DefaultAccessibleText() const noexcept {
    return Text::Format(PageNameText, {{"Number", number_}});
}

} // namespace rocks::editor
