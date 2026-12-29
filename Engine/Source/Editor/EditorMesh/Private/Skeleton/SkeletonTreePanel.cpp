#include "SkeletonTreePanel.h"

#include "SkeletonCommands.h"
#include "SkeletonTree.h"

#include <Core/Move.h>
#include <EditorMesh/MeshEditorIds.h>
#include <Localization/Loc.h>
#include <SkeletonView/SkeletonTreeBar.h>
#include <ToolElements/Controls/ActionButton.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace skeleton_tree_panel_file {

namespace {

constexpr TextLiteral RetargetingOptionText =
    Loc("SkeletonTree.Option.Retargeting", "Show Retargeting Options");
constexpr TextLiteral RetargetingOptionToolTip =
    Loc("SkeletonTree.Option.RetargetingToolTip", "Show retargeting options for each bone.");
constexpr TextLiteral CreateHeading = Loc("SkeletonTree.New.Create", "Create");
constexpr TextLiteral BlendHeading = Loc("SkeletonTree.New.Blend", "Blend");
constexpr TextLiteral BlendProfilesText =
    Loc("SkeletonTree.Filter.BlendProfiles", "Blend Profiles");
constexpr TextLiteral BlendProfilesToolTip =
    Loc("SkeletonTree.Filter.BlendProfilesToolTip", "Edit Blend Profiles in this Skeleton");

constexpr float TopGap = 4.0f;

} // namespace

} // namespace skeleton_tree_panel_file

using namespace skeleton_tree_panel_file;

SkeletonTreePanel::SkeletonTreePanel(Allocator& allocator) noexcept
    : Element(allocator), allocator_(allocator) {
}

SkeletonTreePanel::~SkeletonTreePanel() noexcept {
    if (new_) {
        new_->DisconnectMenu();
    }
}

void SkeletonTreePanel::Disconnect() noexcept {
    if (tree_) {
        tree_->Disconnect();
    }
}

Result<void> SkeletonTreePanel::Initialize(Args&& args) noexcept {
    if (column_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!args.state || !args.options || !args.editing || !args.commands || !args.shaper) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    shaper_ = args.shaper;
    platform_ = args.platform;
    commands_ = args.commands;
    auto tree = SharedPtr<SkeletonTree>::TryMake(
        allocator_, allocator_,
        SkeletonTree::Args{.state = Move(args.state),
                           .options = Move(args.options),
                           .editing = Move(args.editing),
                           .commands = Move(args.commands),
                           .reduction = Move(args.reduction),
                           .shaper = Move(args.shaper),
                           .platform = args.platform,
                           .clearSearch = Delegate<void()>::CreateLambda([this]() noexcept {
                               if (bar_) {
                                   bar_->ClearSearch();
                               }
                           })});
    if (!tree) {
        return Result<void>::Failure(tree.Error());
    }

    tree_ = Move(tree.Value());
    auto ready = tree_->Initialize();
    ready = ready ? BuildNewButton() : Move(ready);
    ready = ready ? BuildBar() : Move(ready);
    return ready ? BuildColumn() : Move(ready);
}

Result<void> SkeletonTreePanel::BuildBar() noexcept {
    auto bar = SharedPtr<SkeletonTreeBar>::TryMake(allocator_, allocator_);
    if (!bar) {
        return Result<void>::Failure(bar.Error());
    }

    bar_ = Move(bar.Value());
    return bar_->Initialize(
        {.tree = tree_,
         .shaper = shaper_,
         .platform = platform_,
         .fillFirst = ui::MenuFill::CreateRaw(this, &SkeletonTreePanel::FillBlendProfiles),
         .fillOptions = ui::MenuFill::CreateRaw(this, &SkeletonTreePanel::FillRetargetingOption)});
}

Result<void> SkeletonTreePanel::BuildColumn() noexcept {
    auto column =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Vertical);
    auto top =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Horizontal);
    if (!column || !top) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    Result<void> ready =
        top.Value()->TryAddSlot(new_, {.before = TopGap, .alignment = ui::StackAlignment::Center});
    ready = ready ? top.Value()->TryAddSlot(bar_, {.rule = ui::StackSizeRule::Fill}) : Move(ready);
    ready = ready ? column.Value()->TryAddSlot(top.Value(), {.before = TopGap, .after = TopGap})
                  : Move(ready);
    ready =
        ready ? column.Value()->TryAddSlot(tree_, {.rule = ui::StackSizeRule::Fill}) : Move(ready);
    ready = ready ? TryAddChild(column.Value()) : Move(ready);
    if (ready) {
        column_ = Move(column.Value());
    }

    return ready;
}

Result<void> SkeletonTreePanel::BuildNewButton() noexcept {
    auto button = SharedPtr<ui::ActionButton>::TryMake(allocator_, allocator_, shaper_);
    if (!button) {
        return Result<void>::Failure(button.Error());
    }

    new_ = Move(button.Value());
    return new_->Initialize({.kind = ui::ActionButtonKind::Positive,
                             .icon = ui::icons::Plus,
                             .makeMenu = ui::MenuAnchor::MenuFactory::CreateRaw(
                                 this, &SkeletonTreePanel::MakeNewMenu)});
}

// ---- 더하기 메뉴 ----

Result<SharedPtr<ui::Element>> SkeletonTreePanel::MakeNewMenu() noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    auto context = ui::MenuContext::ForElement(allocator_, *new_, shaper_, *new_);
    if (!context) {
        return ElementResult::Failure(context.Error());
    }

    ui::MenuBuilder menu(context.Value(), new_.Get());
    menu.BeginSection(Text(CreateHeading));
    commands_->AddTo(menu, SkeletalMeshAddSocketCommand);
    tree_->AddVirtualBoneMenu(menu, new_);
    menu.BeginSection(Text(BlendHeading));
    tree_->AddNewBlendProfiles(menu);
    auto panel = menu.MakePanel();
    return panel ? ElementResult::Success(panel.Value()) : ElementResult::Failure(panel.Error());
}

// ---- 거르기 메뉴 ----

Result<void> SkeletonTreePanel::FillBlendProfiles(ui::MenuBuilder& menu) noexcept {
    menu.BeginSection(Text(BlendProfilesText));
    menu.AddSubMenu(Text(BlendProfilesText),
                    ui::MenuFill::CreateLambda([this](ui::MenuBuilder& sub) noexcept {
                        return tree_->FillBlendMenu(sub);
                    }),
                    {.toolTip = Text(BlendProfilesToolTip)});
    return Result<void>::Success();
}

Result<void> SkeletonTreePanel::FillRetargetingOption(ui::MenuBuilder& menu) noexcept {
    menu.AddEntry(Text(RetargetingOptionText),
                  {.execute = Delegate<void()>::CreateLambda([this]() noexcept {
                       tree_->SetRetargetingShown(!tree_->IsRetargetingShown());
                   }),
                   .isChecked = Delegate<bool()>::CreateLambda(
                       [this]() noexcept { return tree_->IsRetargetingShown(); }),
                   .check = ui::MenuCheckKind::Check,
                   .toolTip = Text(RetargetingOptionToolTip)});
    return Result<void>::Success();
}

Result<SharedPtr<ui::Element>> SkeletonTreePanel::MakeFilterMenu() noexcept {
    return bar_->MakeFilterMenu();
}

// ---- 배치 ----

SkeletonTree* SkeletonTreePanel::Tree() const noexcept {
    return tree_.Get();
}

ui::SearchBox* SkeletonTreePanel::Search() const noexcept {
    return bar_->Search();
}

ui::ActionButton* SkeletonTreePanel::FilterButton() const noexcept {
    return bar_->FilterButton();
}

ui::ActionButton* SkeletonTreePanel::NewButton() const noexcept {
    return new_.Get();
}

Vec2 SkeletonTreePanel::ComputeDesiredSize(float scale) const noexcept {
    return column_ ? column_->ComputeDesiredSize(scale) : Vec2{};
}

Result<void> SkeletonTreePanel::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    return column_ ? column_->ArrangeIfNeeded(
                         geometry.MakeChild(geometry.size, {1, 0, 0, 1, 0, 0}, {}, {}))
                   : Result<void>::Success();
}

} // namespace rocks::editor
