#include "RelatedAssetSlotView.h"

#include <Core/Math/Vector2.h>
#include <Core/Math/Vector4.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Localization/Loc.h>
#include <Localization/Text.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/StyleMetrics.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/CheckState.h>
#include <UiFramework/Controls/ComboButton.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Layout/Separator.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace related_asset_slot_view_file {

namespace {

constexpr TextLiteral SkeletonText = Loc("RelatedAssets.Skeleton", "Skeleton");
constexpr TextLiteral SkeletalMeshText = Loc("RelatedAssets.SkeletalMesh", "Skeletal Mesh");
constexpr TextLiteral AnimationText = Loc("RelatedAssets.Animation", "Animation");
constexpr TextLiteral AnimationGraphText = Loc("RelatedAssets.AnimationGraph", "Animation Graph");
constexpr TextLiteral PhysicsText = Loc("RelatedAssets.Physics", "Physics");
constexpr TextLiteral SlotNameText = Loc("RelatedAssets.SlotName", "{Kind}: {Asset}");
constexpr TextLiteral MenuToolTipText = Loc(
    "RelatedAssets.Menu.ToolTip", "Find other assets of this type and perform asset operations.");

// 아이콘 양옆의 여백이다. 메뉴 단추가 있으면 폭의 합이 비슷하게 좁아진다(UE SAssetShortcut 28·16).
constexpr float SoloSideSpace = 28.0f;

TextLiteral KindText(RelatedAssetKind kind) noexcept {
    switch (kind) {
    case RelatedAssetKind::Skeleton:
        return SkeletonText;
    case RelatedAssetKind::SkeletalMesh:
        return SkeletalMeshText;
    case RelatedAssetKind::Animation:
        return AnimationText;
    case RelatedAssetKind::AnimationGraph:
        return AnimationGraphText;
    case RelatedAssetKind::PhysicsAsset:
        return PhysicsText;
    }

    return SkeletonText;
}

template <class T, class... Args>
Result<void> MakeElement(Allocator& allocator, SharedPtr<T>& out, Args... args) noexcept {
    auto made = SharedPtr<T>::TryMake(allocator, allocator, args...);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    out = Move(made.Value());
    return Result<void>::Success();
}

// 바탕을 칠하지 않는 그릇이다.
Result<void> MakeBox(Allocator& allocator, SharedPtr<ui::Frame>& out) noexcept {
    auto made = MakeElement(allocator, out);
    if (made) {
        out->SetVisibility(ui::Visibility::HitTestInvisible);
        made = out->SetStyleBrush(ui::StyleBrush::None());
    }

    return made;
}

} // namespace

} // namespace related_asset_slot_view_file

using namespace related_asset_slot_view_file;

RelatedAssetSlotView::RelatedAssetSlotView(Allocator& allocator, RelatedAssetKind kind) noexcept
    : allocator_(allocator), kind_(kind) {
}

RelatedAssetSlotView::~RelatedAssetSlotView() noexcept {
    // 이벤트를 전하는 중이면 단추가 칸보다 오래 산다.
    if (open_) {
        open_->BindState({});
        open_->SetOnChanged({});
    }
}

Result<void> RelatedAssetSlotView::Build(const SharedPtr<ui::TextShaper>& shaper,
                                         Delegate<void()>&& open,
                                         ui::MenuAnchor::MenuFactory&& makeMenu) noexcept {
    shaper_ = shaper;
    Result<void> built = MakeElement(allocator_, root_);
    if (built) {
        built = BuildOpenButton(Move(open));
    }

    if (built) {
        built = MakeElement(allocator_, line_, ui::Orientation::Vertical);
    }

    if (built) {
        built = line_->SetThickness(1.0f);
    }

    if (built) {
        built = BuildMenuButton(Move(makeMenu));
    }

    if (built) {
        built = root_->TryAddSlot(open_, {.alignment = ui::StackAlignment::Center});
    }

    if (built) {
        // 단추의 높이를 다 쓴다.
        built = root_->TryAddSlot(line_, {});
    }

    if (built) {
        built = root_->TryAddSlot(menu_, {.alignment = ui::StackAlignment::Center});
    }

    if (built) {
        Hide();
    }

    return built;
}

Result<void> RelatedAssetSlotView::BuildOpenButton(Delegate<void()>&& open) noexcept {
    const ui::StyleMetrics& metrics = ui::DefaultStyleMetrics();
    Result<void> built = MakeElement(allocator_, open_);
    if (built) {
        built = MakeBox(allocator_, iconSpace_);
    }

    if (built) {
        built = MakeBox(allocator_, icon_);
    }

    SharedPtr<ui::Frame> badgeSpace;
    if (built) {
        built = MakeBox(allocator_, badgeSpace);
    }

    if (built) {
        built = MakeBox(allocator_, badge_);
    }

    SharedPtr<ui::Overlay> layers;
    if (built) {
        built = MakeElement(allocator_, layers);
    }

    if (!built) {
        return built;
    }

    icon_->SetDesiredSize(ui::icons::Icon16);
    iconSpace_->SetContentAlignment(ui::StackAlignment::Center, ui::StackAlignment::Center);
    built = iconSpace_->TryAddChild(icon_);
    if (built) {
        badge_->SetDesiredSize(ui::icons::Icon12);
        badge_->SetVisibility(ui::Visibility::Collapsed);
        badgeSpace->SetContentAlignment(ui::StackAlignment::End, ui::StackAlignment::End);
        built = badge_->SetStyleBrush(
            ui::StyleBrush::SvgForeground(ui::icons::UnsavedBadge, ui::icons::Icon12));
    }

    if (built) {
        const float inset = metrics.spacing.xxSmall;
        built = badgeSpace->SetPadding({inset, inset, inset, inset});
    }

    if (built) {
        built = badgeSpace->TryAddChild(badge_);
    }

    if (built) {
        layers->SetVisibility(ui::Visibility::HitTestInvisible);
        built = layers->TryAddChild(iconSpace_);
    }

    if (built) {
        built = layers->TryAddChild(badgeSpace);
    }

    if (built) {
        built = open_->TryAddChild(layers);
    }

    if (built) {
        // 상태는 칸이 정한다. 눌러도 바뀌지 않는다.
        open_->BindState(Delegate<ui::CheckState()>::CreateLambda([this]() noexcept {
            return isOwn_ ? ui::CheckState::Checked : ui::CheckState::Unchecked;
        }));
        run_ = Move(open);
        open_->SetOnChanged(Delegate<void(ui::CheckState)>::CreateLambda(
            [this](ui::CheckState) noexcept { run_.ExecuteIfBound(); }));
    }

    return built;
}

Result<void>
RelatedAssetSlotView::BuildMenuButton(ui::MenuAnchor::MenuFactory&& makeMenu) noexcept {
    Result<void> built = MakeElement(allocator_, menu_);
    SharedPtr<ui::Frame> empty;
    if (built) {
        built = MakeBox(allocator_, empty);
    }

    if (built) {
        // 고르는 목록의 검색 상자에 바로 칠 수 있다.
        built = menu_->Construct(
            {.content = empty, .makeMenu = Move(makeMenu), .focusMenuOnOpen = true});
    }

    if (built) {
        built = menu_->SetThemeComboStyle(ui::SegmentedComboRightStyleName,
                                          ui::DefaultSegmentedComboRightStyle);
    }

    if (built) {
        built = ui::SetTextToolTip(*menu_, allocator_, shaper_, Text(MenuToolTipText));
    }

    return built;
}

Result<void> RelatedAssetSlotView::Show(const RelatedAssetSlotContent& content) noexcept {
    const ui::StyleMetrics& metrics = ui::DefaultStyleMetrics();
    const float side = content.hasMenu ? metrics.spacing.xLarge : SoloSideSpace;
    const float edge = metrics.spacing.small;
    Result<void> shown = iconSpace_->SetPadding({side, edge, side, edge});
    if (shown) {
        shown = content.hasMenu ? open_->SetThemeCheckBoxStyle(ui::SegmentedComboLeftStyleName,
                                                               ui::DefaultSegmentedComboLeftStyle)
                                : open_->SetThemeCheckBoxStyle(ui::SegmentedComboSoloStyleName,
                                                               ui::DefaultSegmentedComboSoloStyle);
    }

    if (shown) {
        // 눌린 칸은 바탕이 강조색이라 종류의 색이 보이지 않는다.
        const ui::StyleBrush brush =
            content.icon.IsNull() ? ui::StyleBrush::None()
            : content.isOwn       ? ui::StyleBrush::SvgForeground(content.icon, ui::icons::Icon16)
                            : ui::StyleBrush::Svg(content.icon, ui::icons::Icon16, content.tint);
        shown = icon_->SetStyleBrush(brush);
    }

    String toolTip(allocator_);
    if (shown) {
        shown = toolTip.TryAssign(content.name);
    }

    if (shown) {
        shown = toolTip.TryAppend("\n");
    }

    if (shown) {
        shown = toolTip.TryAppend(content.path);
    }

    if (shown) {
        shown = ui::SetTextToolTip(*open_, allocator_, shaper_, Text::FromValue(toolTip.View()));
    }

    if (shown) {
        const Text name = Text::Format(SlotNameText, {{"Kind", Text(KindText(kind_))},
                                                      {"Asset", Text::FromValue(content.name)}});
        shown = open_->SetAccessibility(name, {}, ui::AccessibleBehavior::Custom,
                                        ui::AccessibleBehavior::Auto, false);
    }

    if (!shown) {
        return shown;
    }

    isOwn_ = content.isOwn;
    hasMenu_ = content.hasMenu;
    isShown_ = true;
    const ui::Visibility menu = hasMenu_ ? ui::Visibility::Visible : ui::Visibility::Collapsed;
    line_->SetVisibility(menu);
    menu_->SetVisibility(menu);
    root_->SetVisibility(ui::Visibility::Visible);
    return Result<void>::Success();
}

void RelatedAssetSlotView::Hide() noexcept {
    isShown_ = false;
    hasMenu_ = false;
    root_->SetVisibility(ui::Visibility::Collapsed);
}

void RelatedAssetSlotView::SetUnsaved(bool unsaved) noexcept {
    if (isUnsaved_ != unsaved) {
        isUnsaved_ = unsaved;
        badge_->SetVisibility(unsaved ? ui::Visibility::HitTestInvisible
                                      : ui::Visibility::Collapsed);
    }
}

} // namespace rocks::editor
