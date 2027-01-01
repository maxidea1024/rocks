#include "FoliagePaletteEntry.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FoliagePaletteText.h"
#include "FoliagePaletteViews.h"

#include <Core/Delegate.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <ToolElements/Controls/IconButton.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Popups/TextToolTip.h>

namespace rocks {

namespace {

constexpr TextLiteral CheckToolTip =
    Loc("Foliage.Palette.Item.CheckToolTip",
        "Whether the brush uses this foliage type. Changes all selected types when this one is "
        "selected.");
constexpr TextLiteral SaveToolTip =
    Loc("Foliage.Palette.Item.SaveToolTip",
        "Save this foliage type. Saves all selected types when this one is selected.");

} // namespace

FoliagePaletteEntry::FoliagePaletteEntry(Allocator& allocator, FoliagePaletteViews& views) noexcept
    : ui::Element(allocator), allocator_(allocator), views_(views) {
}

FoliagePaletteEntry::~FoliagePaletteEntry() noexcept {
    if (check_) {
        check_->BindState({});
        check_->SetOnChanged({});
    }

    if (save_) {
        save_->SetOnClicked({});
    }
}

Result<void> FoliagePaletteEntry::Initialize() noexcept {
    if (check_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto built = BuildParts();
    built = built ? BuildWarning() : Move(built);
    built = built ? BuildCheck() : Move(built);
    return built ? BuildSave() : Move(built);
}

Result<void> FoliagePaletteEntry::BuildCheck() noexcept {
    auto check = SharedPtr<ui::CheckBox>::TryMake(allocator_, allocator_);
    if (!check) {
        return Result<void>::Failure(check.Error());
    }

    ui::CheckBox& box = *check.Value();
    // 누르면 모드의 값이 바뀌고, 다음 맞춤이 그 값을 보인다.
    box.BindState(Delegate<ui::CheckState()>::CreateLambda(
        [this]() noexcept { return ui::ToCheckState(isEnabled_); }));
    box.SetOnChanged(Delegate<void(ui::CheckState)>::CreateLambda(
        [this](ui::CheckState) noexcept { views_.SetEnabled(item_.key, !isEnabled_); }));
    auto built = ui::SetTextToolTip(box, allocator_, views_.Shaper(), Text(CheckToolTip));
    built = built ? TryAddChild(check.Value()) : Move(built);
    if (built) {
        check_ = Move(check.Value());
    }

    return built;
}

Result<void> FoliagePaletteEntry::BuildSave() noexcept {
    auto save = ui::MakeIconButton(
        allocator_, views_.Shaper(), ui::icons::Save, Text(SaveToolTip),
        Delegate<void()>::CreateLambda([this]() noexcept { views_.Save(item_.key); }));
    if (!save) {
        return Result<void>::Failure(save.Error());
    }

    auto built = TryAddChild(save.Value());
    if (built) {
        save_ = Move(save.Value());
    }

    return built;
}

Result<void> FoliagePaletteEntry::BuildWarning() noexcept {
    auto warning = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    if (!warning) {
        return Result<void>::Failure(warning.Error());
    }

    constexpr Vec2 IconSize{FoliagePaletteIconSize, FoliagePaletteIconSize};
    warning.Value()->SetDesiredSize(IconSize);
    auto built = warning.Value()->SetStyleBrush(
        ui::StyleBrush::Svg(ui::icons::Warning, IconSize, ui::ThemeSlot::Warning));
    built = built ? TryAddChild(warning.Value()) : Move(built);
    if (built) {
        warning_ = Move(warning.Value());
    }

    return built;
}

Result<void> FoliagePaletteEntry::Bind(ui::TableItem item) noexcept {
    const FoliagePaletteItem* const shown = views_.Items().Find(item.key);
    if (!save_ || shown == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    item_ = item;
    isEnabled_ = shown->isEnabled;
    save_->SetVisibility(shown->isDirty ? ui::Visibility::Visible : ui::Visibility::Collapsed);
    const Text problem = FoliageItemProblem(*shown);
    warning_->SetVisibility(problem.IsEmpty() ? ui::Visibility::Collapsed
                                              : ui::Visibility::Visible);
    auto bound = ui::SetTextToolTip(*warning_, allocator_, views_.Shaper(), problem);
    if (bound) {
        bound = ui::SetTextToolTip(*this, allocator_, views_.Shaper(),
                                   views_.Look().showsToolTips
                                       ? FoliageItemToolTip(*shown, views_.Services().kinds)
                                       : Text());
    }

    bound = bound ? ShowItem(*shown) : Move(bound);
    InvalidateLayout();
    return bound;
}

Text FoliagePaletteEntry::DefaultAccessibleText() const noexcept {
    const FoliagePaletteItem* const shown = views_.Items().Find(item_.key);
    return shown != nullptr ? FoliageItemName(*shown) : Text();
}

Vec2 FoliagePaletteEntry::ComputeDesiredSize(float scale) const noexcept {
    (void)scale;
    // 보기가 줄과 타일의 크기를 정한다.
    return {};
}

Result<void> FoliagePaletteEntry::Place(ui::Element& child, Vec2 position, Vec2 size) noexcept {
    return child.ArrangeIfNeeded(
        GetGeometry().MakeChild(size, {1, 0, 0, 1, position.x, position.y}, {}, {}));
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
