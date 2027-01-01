#include "FoliagePaletteRow.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FoliagePaletteText.h"
#include "FoliagePaletteViews.h"

#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Foliage/FoliageAllocator.h>
#include <ToolElements/Filtering/WordHighlight.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks {

namespace {

constexpr float CellGap = 4.0f;

} // namespace

Result<void> FoliagePaletteRow::BuildParts() noexcept {
    auto icon = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto name = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    auto count = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    if (!icon || !name || !count) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    icon_ = Move(icon.Value());
    name_ = Move(name.Value());
    count_ = Move(count.Value());
    icon_->SetDesiredSize({FoliagePaletteIconSize, FoliagePaletteIconSize});
    icon_->SetVisibility(ui::Visibility::HitTestInvisible);
    count_->SetVisibility(ui::Visibility::HitTestInvisible);
    auto built = TryAddChild(icon_);
    built = built ? TryAddChild(name_) : Move(built);
    built = built ? TryAddChild(count_) : Move(built);
    if (built) {
        built = ui::EnableEllipsis(*name_, allocator_, views_.Shaper(), ui::NormalFontSize);
    }

    // 줄인 이름의 툴팁이 줄의 툴팁을 가리지 않는다. 줄의 툴팁에 이름이 있다.
    name_->SetVisibility(ui::Visibility::HitTestInvisible);
    return built;
}

Result<void> FoliagePaletteRow::ShowItem(const FoliagePaletteItem& item) noexcept {
    constexpr Vec2 IconSize{FoliagePaletteIconSize, FoliagePaletteIconSize};
    const FoliageItemPicture picture = views_.PictureOf(item);
    auto shown = icon_->SetStyleBrush(ui::StyleBrush::Svg(picture.icon, IconSize, picture.tint));
    if (shown) {
        shown =
            ui::BindPlainLabel(*name_, views_.Shaper(), FoliageItemName(item), ui::NormalFontSize);
    }

    if (shown) {
        String word(FoliageAllocator());
        shown = word.TryAssign(views_.Items().Search());
        if (shown) {
            shown = ui::HighlightWords(*name_, allocator_, Span<const String>(&word, 1));
        }
    }

    if (shown) {
        shown =
            ui::BindPlainLabel(*count_, views_.Shaper(),
                               Text::Integer(static_cast<int64>(item.placed)), ui::NormalFontSize);
    }

    return shown;
}

Result<void> FoliagePaletteRow::PlaceMiddle(ui::Element& child, float x, Vec2 size) noexcept {
    return Place(child, {x, (GetGeometry().size.y - size.y) * 0.5f}, size);
}

Result<void> FoliagePaletteRow::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    const ui::HeaderRow* const header = views_.Header();
    if (!save_ || header == nullptr) {
        return Result<void>::Success();
    }

    const ui::HeaderColumnLayout check = header->ColumnLayout(FoliagePaletteViews::CheckColumn);
    auto placed = PlaceMiddle(*check_, check.x + CellGap, check_->GetDesiredSize());
    placed = placed ? ArrangeName() : Move(placed);
    if (placed) {
        const ui::HeaderColumnLayout column =
            header->ColumnLayout(FoliagePaletteViews::CountColumn);
        const Vec2 size = count_->GetDesiredSize();
        const float width = math::Min(size.x, math::Max(0.0f, column.width - CellGap * 2.0f));
        placed = PlaceMiddle(*count_, column.x + CellGap, {width, size.y});
    }

    if (placed) {
        const ui::HeaderColumnLayout column = header->ColumnLayout(FoliagePaletteViews::SaveColumn);
        const Vec2 size = save_->GetDesiredSize();
        placed = PlaceMiddle(*save_, column.x + (column.width - size.x) * 0.5f, size);
    }

    return placed;
}

Result<void> FoliagePaletteRow::ArrangeName() noexcept {
    const ui::HeaderColumnLayout column =
        views_.Header()->ColumnLayout(FoliagePaletteViews::NameColumn);
    constexpr Vec2 IconSize{FoliagePaletteIconSize, FoliagePaletteIconSize};
    float x = column.x + CellGap;
    float end = column.x + column.width - CellGap;
    auto placed = PlaceMiddle(*icon_, x, IconSize);
    x += IconSize.x + CellGap;
    if (placed && warning_->GetVisibility() != ui::Visibility::Collapsed) {
        end -= IconSize.x;
        placed = PlaceMiddle(*warning_, math::Max(x, end), IconSize);
        end -= CellGap;
    }

    const Vec2 size = name_->GetDesiredSize();
    return placed ? PlaceMiddle(*name_, x, {math::Min(size.x, math::Max(0.0f, end - x)), size.y})
                  : Move(placed);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
