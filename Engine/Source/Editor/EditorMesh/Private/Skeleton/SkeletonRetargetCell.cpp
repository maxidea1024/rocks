#include "SkeletonRetargetCell.h"

#include "SkeletonRetargetTexts.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/ComboButton.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace skeleton_retarget_cell_file {

namespace {

constexpr TextLiteral CellToolTip =
    Loc("SkeletonTree.Retarget.CellToolTip", "Set bone translation retargeting mode");
constexpr TextLiteral MenuHeading =
    Loc("SkeletonTree.Retarget.MenuHeading", "Bone Translation Retargeting Mode");

} // namespace

} // namespace skeleton_retarget_cell_file

using namespace skeleton_retarget_cell_file;

SkeletonRetargetCell::SkeletonRetargetCell(Allocator& allocator) noexcept
    : Element(allocator), allocator_(allocator) {
}

SkeletonRetargetCell::~SkeletonRetargetCell() noexcept {
    if (combo_) {
        combo_->DisconnectMenu();
    }
}

Result<void> SkeletonRetargetCell::Initialize(Args&& args) noexcept {
    if (combo_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!args.shaper || !args.onPicked.IsBound()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    args_ = Move(args);
    auto label = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    auto combo = SharedPtr<ui::ComboButton>::TryMake(allocator_, allocator_);
    if (!label || !combo) {
        return Result<void>::Failure(!label ? label.Error() : combo.Error());
    }

    // 좁은 열에서 긴 이름이 화살표와 단추 밖으로 나가지 않는다.
    label.Value()->SetClipping(ui::ElementClipping::OnDemand);
    auto ready = combo.Value()->Construct({.content = label.Value(),
                                           .makeMenu = ui::MenuAnchor::MenuFactory::CreateRaw(
                                               this, &SkeletonRetargetCell::MakeMenu)});
    if (ready) {
        ready = combo.Value()->SetThemeComboStyle(ui::SimpleComboBoxStyleName,
                                                  ui::DefaultSimpleComboBoxStyle);
    }

    if (ready) {
        ready = ui::SetTextToolTip(*combo.Value(), allocator_, args_.shaper, Text(CellToolTip));
    }

    if (ready) {
        ready = TryAddChild(combo.Value());
    }

    if (!ready) {
        combo.Value()->DisconnectMenu();
        return ready;
    }

    label_ = Move(label.Value());
    combo_ = Move(combo.Value());
    return Result<void>::Success();
}

Result<void> SkeletonRetargetCell::Bind(const Shown& shown) noexcept {
    if (!combo_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (shown_.bone != shown.bone) {
        combo_->Close();
    }

    shown_ = shown;
    combo_->SetEnabled(shown.enabled);
    label_->SetColor(shown.color);
    InvalidateLayout();
    const auto name = RetargetModeName(shown.mode);
    return name ? ui::BindPlainLabel(*label_, args_.shaper, name.Value(), ui::NormalFontSize)
                : Result<void>::Failure(name.Error());
}

void SkeletonRetargetCell::Reset() noexcept {
    shown_ = {};
    if (combo_) {
        combo_->Close();
    }
}

Result<SharedPtr<ui::Element>> SkeletonRetargetCell::MakeMenu() noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    auto context = ui::MenuContext::ForElement(allocator_, *combo_, args_.shaper, *combo_);
    if (!context) {
        return ElementResult::Failure(context.Error());
    }

    ui::MenuBuilder menu(context.Value(), combo_.Get());
    menu.BeginSection(Text(MenuHeading));
    for (const BoneTranslationRetarget mode :
         {BoneTranslationRetarget::Animation, BoneTranslationRetarget::Skeleton,
          BoneTranslationRetarget::AnimationScaled, BoneTranslationRetarget::AnimationRelative,
          BoneTranslationRetarget::OrientAndScale}) {
        const auto name = RetargetModeName(mode);
        if (!name) {
            return ElementResult::Failure(name.Error());
        }

        menu.AddEntry(name.Value(), {.execute = Delegate<void()>::CreateLambda(
                                         [this, mode]() noexcept { Pick(mode); }),
                                     .isChecked = Delegate<bool()>::CreateLambda(
                                         [this, mode]() noexcept { return shown_.mode == mode; }),
                                     .check = ui::MenuCheckKind::Radio,
                                     .toolTip = Text(RetargetModeToolTip(mode))});
    }

    auto panel = menu.MakePanel();
    return panel ? ElementResult::Success(panel.Value()) : ElementResult::Failure(panel.Error());
}

void SkeletonRetargetCell::Pick(BoneTranslationRetarget mode) noexcept {
    // 받는 쪽이 이 칸을 없앨 수 있다. 부른 뒤에는 아무것도 만지지 않는다.
    const Name bone = shown_.bone;
    args_.onPicked.ExecuteIfBound(bone, mode);
}

ui::ComboButton* SkeletonRetargetCell::Combo() const noexcept {
    return combo_.Get();
}

ui::TextLabel* SkeletonRetargetCell::Label() const noexcept {
    return label_.Get();
}

Vec2 SkeletonRetargetCell::ComputeDesiredSize(float) const noexcept {
    return combo_ ? combo_->GetDesiredSize() : Vec2{};
}

Result<void> SkeletonRetargetCell::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!combo_) {
        return Result<void>::Success();
    }

    // 단추는 왼쪽에 제 크기로 놓이고(UE HAlign_Left), 열이 좁으면 열의 폭이다.
    const Vec2 wanted = combo_->GetDesiredSize();
    const Vec2 size{math::Min(wanted.x, geometry.size.x), math::Min(wanted.y, geometry.size.y)};
    return combo_->ArrangeIfNeeded(
        geometry.MakeChild(size, {1, 0, 0, 1, 0, (geometry.size.y - size.y) * 0.5f}, {}, {}));
}

} // namespace rocks::editor
