#include "FoliagePaletteTile.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FoliagePaletteText.h"
#include "FoliagePaletteViews.h"

#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector4.h>
#include <Core/Move.h>
#include <EditorFramework/Thumbnails/AssetThumbnail.h>
#include <UiCore/PaintList.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks {

namespace {

constexpr float TileCornerRadius = 4.0f;
constexpr float OverlayInset = 3.0f;
constexpr float InactiveOpacity = 0.5f;
// 썸네일이 밝아도 글이 보이게 하는 바탕이다.
constexpr float BadgeOpacity = 0.75f;
constexpr float BadgeRadius = 3.0f;
constexpr Vec4 BadgePadding{4.0f, 1.0f, 4.0f, 1.0f};

} // namespace

Result<void> FoliagePaletteTile::BuildParts() noexcept {
    auto thumbnail = SharedPtr<editor::AssetThumbnail>::TryMake(allocator_, allocator_,
                                                                views_.Services().thumbnails);
    auto badge = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto count = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    if (!thumbnail || !badge || !count) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    thumbnail_ = Move(thumbnail.Value());
    badge_ = Move(badge.Value());
    count_ = Move(count.Value());
    ui::StyleBrush back = ui::StyleBrush::RoundedBox(ui::ThemeSlot::Recessed, BadgeRadius);
    back.opacity = BadgeOpacity;
    auto built = badge_->SetStyleBrush(back);
    built = built ? badge_->SetPadding(BadgePadding) : Move(built);
    built = built ? badge_->TryAddChild(count_) : Move(built);
    built = built ? TryAddChild(thumbnail_) : Move(built);
    return built ? TryAddChild(badge_) : Move(built);
}

Result<void> FoliagePaletteTile::ShowItem(const FoliagePaletteItem& item) noexcept {
    const float side = views_.Look().ThumbnailSide();
    const FoliageItemPicture picture = views_.PictureOf(item);
    auto shown =
        thumbnail_->Show({.asset = item.type,
                          .icon = ui::StyleBrush::Svg(picture.icon, {side, side}, picture.tint),
                          .tint = picture.tint,
                          .hasStrip = true});
    if (shown) {
        shown = thumbnail_->SetRenderOpacity(item.isEnabled ? 1.0f : InactiveOpacity);
    }

    if (shown) {
        shown = ui::BindPlainLabel(*count_, views_.Shaper(), FoliageShortCount(item.placed),
                                   ui::NormalFontSize);
    }

    const bool hasOverlays = views_.Look().HasOverlays();
    badge_->SetVisibility(hasOverlays ? ui::Visibility::HitTestInvisible
                                      : ui::Visibility::Collapsed);
    if (!hasOverlays) {
        save_->SetVisibility(ui::Visibility::Collapsed);
    }

    SyncHover();
    return shown;
}

void FoliagePaletteTile::Release() noexcept {
    thumbnail_->Clear();
    isHovered_ = false;
    views_.SetHovered(Item().key, false);
}

void FoliagePaletteTile::SetSelected(bool isSelected) noexcept {
    isSelected_ = isSelected;
    SyncHover();
    InvalidatePaint();
}

void FoliagePaletteTile::SyncHover() noexcept {
    // 접으면 자리가 없어 다시 보일 때 배치를 기다린다. 숨기기만 한다.
    check_->SetVisibility(!views_.Look().HasOverlays()        ? ui::Visibility::Collapsed
                          : views_.ShowsTileCheck(Item().key) ? ui::Visibility::Visible
                                                              : ui::Visibility::Hidden);
}

void FoliagePaletteTile::OnMouseEnter(uint32 user) noexcept {
    (void)user;
    isHovered_ = true;
    views_.SetHovered(Item().key, true);
    InvalidatePaint();
}

void FoliagePaletteTile::OnMouseLeave(uint32 user) noexcept {
    (void)user;
    isHovered_ = false;
    views_.SetHovered(Item().key, false);
    InvalidatePaint();
}

Result<void> FoliagePaletteTile::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!save_) {
        return Result<void>::Success();
    }

    const Vec2 inner{math::Max(0.0f, geometry.size.x - Padding * 2.0f),
                     math::Max(0.0f, geometry.size.y - Padding * 2.0f)};
    const float left = Padding + OverlayInset;
    const float right = geometry.size.x - left;
    const float bottom = geometry.size.y - left;
    const Vec2 save = save_->GetDesiredSize();
    const Vec2 warning = warning_->GetDesiredSize();
    const Vec2 badge = badge_->GetDesiredSize();
    const float badgeWidth = math::Min(badge.x, right - left);
    auto placed = Place(*thumbnail_, {Padding, Padding}, inner);
    placed = placed ? Place(*check_, {left, left}, check_->GetDesiredSize()) : Move(placed);
    placed = placed ? Place(*save_, {right - save.x, left}, save) : Move(placed);
    placed = placed ? Place(*warning_, {left, bottom - warning.y}, warning) : Move(placed);
    return placed ? Place(*badge_, {right - badgeWidth, bottom - badge.y}, {badgeWidth, badge.y})
                  : Move(placed);
}

Result<void> FoliagePaletteTile::OnPaint(ui::PaintList& list, int32 layer) const noexcept {
    const ui::ThemeSlot fill = isSelected_  ? ui::ThemeSlot::Select
                               : isHovered_ ? ui::ThemeSlot::Hover
                                            : ui::ThemeSlot::Dropdown;
    const ui::StyleBrush card = ui::StyleBrush::RoundedBox(fill, TileCornerRadius);
    return list.TryAddBrush(GetGeometry(), card.Resolve(list.Theme(), list.ColorContext()),
                            LinearColor{1, 1, 1, 1}, layer);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
