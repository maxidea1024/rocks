#include "SkeletonTreePanel.h"

#include "../EditorMeshLog.h"
#include "SkeletonCommands.h"
#include "SkeletonState.h"
#include "SkeletonTree.h"
#include "SkeletonViewTexts.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorMesh/MeshEditorIds.h>
#include <ToolElements/Controls/ActionButton.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace skeleton_tree_panel_file {

namespace {

constexpr TextLiteral SearchHint = Loc("SkeletonTree.SearchHint", "Search Skeleton Tree...");
constexpr TextLiteral ShowingBothToolTip =
    Loc("SkeletonTree.Filter.ShowingBoth", "Showing: {Bones}, {Sockets}");
constexpr TextLiteral ShowingOneToolTip = Loc("SkeletonTree.Filter.ShowingOne", "Showing: {Items}");
constexpr TextLiteral ShowingNoneToolTip = Loc("SkeletonTree.Filter.ShowingNone", "Filters.");
constexpr TextLiteral OptionsHeading = Loc("SkeletonTree.Filter.Options", "Options");
constexpr TextLiteral RetargetingOptionText =
    Loc("SkeletonTree.Option.Retargeting", "Show Retargeting Options");
constexpr TextLiteral RetargetingOptionToolTip =
    Loc("SkeletonTree.Option.RetargetingToolTip", "Show retargeting options for each bone.");
constexpr TextLiteral BonesHeading = Loc("SkeletonTree.Filter.Bones", "Bones");
constexpr TextLiteral CreateHeading = Loc("SkeletonTree.New.Create", "Create");
constexpr TextLiteral BlendHeading = Loc("SkeletonTree.New.Blend", "Blend");
constexpr TextLiteral BlendProfilesText =
    Loc("SkeletonTree.Filter.BlendProfiles", "Blend Profiles");
constexpr TextLiteral BlendProfilesToolTip =
    Loc("SkeletonTree.Filter.BlendProfilesToolTip", "Edit Blend Profiles in this Skeleton");
constexpr TextLiteral SocketsHeading = Loc("SkeletonTree.Filter.Sockets", "Sockets");

constexpr float SearchGap = 4.0f;

// 메뉴 항목 하나의 글이다. shown은 단추의 도움말에 드는 이름이다(없으면 비어 있다).
struct EntryText {
    TextLiteral label;
    TextLiteral toolTip;
    Text shown;
};

EntryText TextOf(SkeletonViewFlag flag) noexcept {
    switch (flag) {
    case SkeletonViewFlag::FlattenWhenFiltering:
        return {.label = Loc("SkeletonTree.Option.Flatten", "Filtering Flattens Hierarchy"),
                .toolTip = Loc("SkeletonTree.Option.FlattenToolTip",
                               "Whether to keep the hierarchy or flatten it when searching for "
                               "tree items"),
                .shown = {}};
    case SkeletonViewFlag::HideParentsWhenFiltering:
        return {.label = Loc("SkeletonTree.Option.HideParents", "Hide Parents When Filtering"),
                .toolTip = Loc("SkeletonTree.Option.HideParentsToolTip",
                               "Whether to show parent items grayed out, or hide them entirely "
                               "when filtering"),
                .shown = {}};
    case SkeletonViewFlag::MultiColorBones:
        return {.label = MultiColorBonesText, .toolTip = MultiColorBonesToolTip, .shown = {}};
    case SkeletonViewFlag::ShowBoneIndex:
        break;
    }

    return {.label = Loc("SkeletonTree.Option.ShowBoneIndex", "Show Bone Index"),
            .toolTip = Loc("SkeletonTree.Option.ShowBoneIndexToolTip",
                           "Show the index of the bone as stored in the reference skeleton"),
            .shown = {}};
}

EntryText TextOf(SkeletonBoneFilter filter) noexcept {
    switch (filter) {
    case SkeletonBoneFilter::All:
        return {.label = Loc("SkeletonTree.Bones.All", "Show All Bones"),
                .toolTip = Loc("SkeletonTree.Bones.AllToolTip", "Show every bone in the skeleton"),
                .shown = Text(Loc("SkeletonTree.Bones.AllShown", "Bones"))};
    case SkeletonBoneFilter::Mesh:
        return {.label = Loc("SkeletonTree.Bones.Mesh", "Show Mesh Bones"),
                .toolTip =
                    Loc("SkeletonTree.Bones.MeshToolTip", "Show bones that are used in the mesh"),
                .shown = Text(Loc("SkeletonTree.Bones.MeshShown", "Mesh Bones"))};
    case SkeletonBoneFilter::Lod:
        return {.label = Loc("SkeletonTree.Bones.Lod", "Show LOD Bones"),
                .toolTip = Loc("SkeletonTree.Bones.LodToolTip",
                               "Show bones that are used in the LOD displayed"),
                .shown = Text(Loc("SkeletonTree.Bones.LodShown", "LOD Bones"))};
    case SkeletonBoneFilter::Weighted:
        return {.label = Loc("SkeletonTree.Bones.Weighted", "Show Weighted Bones"),
                .toolTip = Loc("SkeletonTree.Bones.WeightedToolTip",
                               "Show bones that have vertices weighted to them"),
                .shown = Text(Loc("SkeletonTree.Bones.WeightedShown", "Weighted Bones"))};
    case SkeletonBoneFilter::None:
        break;
    }

    return {.label = Loc("SkeletonTree.Bones.None", "Hide Bones"),
            .toolTip = Loc("SkeletonTree.Bones.NoneToolTip", "Hides all bones"),
            .shown = {}};
}

EntryText TextOf(SkeletonSocketFilter filter) noexcept {
    switch (filter) {
    case SkeletonSocketFilter::Active:
        return {.label = Loc("SkeletonTree.Sockets.Active", "Show Active Sockets"),
                .toolTip = Loc("SkeletonTree.Sockets.ActiveToolTip",
                               "Show mesh and skeleton sockets, hiding the skeleton sockets that "
                               "have a customized mesh socket"),
                .shown = Text(Loc("SkeletonTree.Sockets.ActiveShown", "Active Sockets"))};
    case SkeletonSocketFilter::Mesh:
        return {.label = Loc("SkeletonTree.Sockets.Mesh", "Show Mesh Sockets"),
                .toolTip = Loc("SkeletonTree.Sockets.MeshToolTip", "Show only the mesh sockets"),
                .shown = Text(Loc("SkeletonTree.Sockets.MeshShown", "Mesh Sockets"))};
    case SkeletonSocketFilter::Skeleton:
        return {.label = Loc("SkeletonTree.Sockets.Skeleton", "Show Skeleton Sockets"),
                .toolTip =
                    Loc("SkeletonTree.Sockets.SkeletonToolTip", "Show only the skeleton sockets"),
                .shown = Text(Loc("SkeletonTree.Sockets.SkeletonShown", "Skeleton Sockets"))};
    case SkeletonSocketFilter::All:
        return {.label = Loc("SkeletonTree.Sockets.All", "Show All Sockets"),
                .toolTip = Loc("SkeletonTree.Sockets.AllToolTip",
                               "Show every socket of the mesh and the skeleton"),
                .shown = Text(Loc("SkeletonTree.Sockets.AllShown", "All Sockets"))};
    case SkeletonSocketFilter::None:
        break;
    }

    return {.label = Loc("SkeletonTree.Sockets.None", "Hide Sockets"),
            .toolTip = Loc("SkeletonTree.Sockets.NoneToolTip", "Show no sockets"),
            .shown = {}};
}

} // namespace

} // namespace skeleton_tree_panel_file

using namespace skeleton_tree_panel_file;

SkeletonTreePanel::SkeletonTreePanel(Allocator& allocator) noexcept
    : Element(allocator), allocator_(allocator) {
}

SkeletonTreePanel::~SkeletonTreePanel() noexcept {
    if (button_) {
        button_->DisconnectMenu();
    }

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
                           .clearSearch =
                               Delegate<void()>::CreateRaw(this, &SkeletonTreePanel::ClearSearch)});
    auto column =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Vertical);
    auto top =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Horizontal);
    if (!tree || !column || !top) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    tree_ = Move(tree.Value());
    auto ready = tree_->Initialize();
    if (ready) {
        ready = BuildTop(*top.Value());
    }

    if (ready) {
        ready = column.Value()->TryAddSlot(top.Value(), {.before = SearchGap, .after = SearchGap});
    }

    if (ready) {
        ready = column.Value()->TryAddSlot(tree_, {.rule = ui::StackSizeRule::Fill});
    }

    if (ready) {
        ready = TryAddChild(column.Value());
    }

    if (ready) {
        column_ = Move(column.Value());
    }

    return ready;
}

Result<void> SkeletonTreePanel::BuildTop(ui::StackPanel& top) noexcept {
    auto ready = BuildNewButton();
    if (ready) {
        ready = BuildSearch();
    }

    if (ready) {
        ready = BuildFilterButton();
    }

    if (ready) {
        ready =
            top.TryAddSlot(new_, {.before = SearchGap, .alignment = ui::StackAlignment::Center});
    }

    if (ready) {
        ready = top.TryAddSlot(search_, {.rule = ui::StackSizeRule::Fill,
                                         .before = SearchGap,
                                         .after = SearchGap,
                                         .alignment = ui::StackAlignment::Center});
    }

    if (ready) {
        ready = top.TryAddSlot(button_, {.alignment = ui::StackAlignment::Center});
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

void SkeletonTreePanel::ClearSearch() noexcept {
    auto cleared = search_->SetText({});
    if (cleared) {
        cleared = tree_->SetSearchText({});
    }

    if (!cleared) {
        Log::Warning(LogEditorMesh, "The skeleton tree search could not be cleared: {Error}",
                     ErrorCodeName(cleared.Error()));
    }
}

Result<void> SkeletonTreePanel::BuildSearch() noexcept {
    auto search = SharedPtr<ui::SearchBox>::TryMake(allocator_, allocator_, shaper_, platform_);
    if (!search) {
        return Result<void>::Failure(search.Error());
    }

    search_ = Move(search.Value());
    return search_->Initialize(
        {.hint = Text(SearchHint),
         .onTextChanged =
             Delegate<void(StringView)>::CreateLambda([this](StringView text) noexcept {
                 if (auto set = tree_->SetSearchText(text); !set) {
                     Log::Warning(LogEditorMesh,
                                  "The skeleton tree search could not be applied: {Error}",
                                  ErrorCodeName(set.Error()));
                 }
             })});
}

Result<void> SkeletonTreePanel::BuildFilterButton() noexcept {
    auto button = SharedPtr<ui::ActionButton>::TryMake(allocator_, allocator_, shaper_);
    if (!button) {
        return Result<void>::Failure(button.Error());
    }

    button_ = Move(button.Value());
    if (auto ready = button_->Initialize({.kind = ui::ActionButtonKind::Simple,
                                          .icon = ui::icons::Settings,
                                          .makeMenu = ui::MenuAnchor::MenuFactory::CreateRaw(
                                              this, &SkeletonTreePanel::MakeFilterMenu)});
        !ready) {
        return ready;
    }

    return SyncToolTip();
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

Result<void> SkeletonTreePanel::SyncToolTip() noexcept {
    const Text bones = TextOf(tree_->BoneFilter()).shown;
    const Text sockets = TextOf(tree_->State().SocketFilter()).shown;
    Text shown(ShowingNoneToolTip);
    if (!bones.IsEmpty() && !sockets.IsEmpty()) {
        shown = ShowingBothToolTip.Format({{"Bones", bones}, {"Sockets", sockets}});
    } else if (!bones.IsEmpty() || !sockets.IsEmpty()) {
        shown = ShowingOneToolTip.Format({{"Items", bones.IsEmpty() ? sockets : bones}});
    }

    return ui::SetTextToolTip(*button_, allocator_, shaper_, shown);
}

void SkeletonTreePanel::HandleFilterChanged() noexcept {
    if (auto shown = SyncToolTip(); !shown) {
        Log::Warning(LogEditorMesh, "The skeleton tree filter tip could not be shown: {Error}",
                     ErrorCodeName(shown.Error()));
    }
}

void SkeletonTreePanel::AddOption(ui::MenuBuilder& menu, SkeletonViewFlag flag) noexcept {
    const EntryText text = TextOf(flag);
    menu.AddEntry(Text(text.label),
                  {.execute = Delegate<void()>::CreateLambda(
                       [this, flag]() noexcept { tree_->ToggleOption(flag); }),
                   .canExecute = Delegate<bool()>::CreateLambda(
                       [this]() noexcept { return tree_->Options().CanEdit(); }),
                   .isChecked = Delegate<bool()>::CreateLambda(
                       [this, flag]() noexcept { return tree_->Options().IsSet(flag); }),
                   .check = ui::MenuCheckKind::Check,
                   .toolTip = Text(text.toolTip)});
}

void SkeletonTreePanel::AddBoneFilter(ui::MenuBuilder& menu, SkeletonBoneFilter filter) noexcept {
    const EntryText text = TextOf(filter);
    menu.AddEntry(Text(text.label),
                  {.execute = Delegate<void()>::CreateLambda([this, filter]() noexcept {
                       tree_->SetBoneFilter(filter);
                       HandleFilterChanged();
                   }),
                   .isChecked = Delegate<bool()>::CreateLambda(
                       [this, filter]() noexcept { return tree_->BoneFilter() == filter; }),
                   .check = ui::MenuCheckKind::Radio,
                   .toolTip = Text(text.toolTip)});
}

void SkeletonTreePanel::AddSocketFilter(ui::MenuBuilder& menu,
                                        SkeletonSocketFilter filter) noexcept {
    const EntryText text = TextOf(filter);
    menu.AddEntry(Text(text.label),
                  {.execute = Delegate<void()>::CreateLambda([this, filter]() noexcept {
                       tree_->State().SetSocketFilter(filter);
                       HandleFilterChanged();
                   }),
                   .isChecked = Delegate<bool()>::CreateLambda([this, filter]() noexcept {
                       return tree_->State().SocketFilter() == filter;
                   }),
                   .check = ui::MenuCheckKind::Radio,
                   .toolTip = Text(text.toolTip)});
}

Result<SharedPtr<ui::Element>> SkeletonTreePanel::MakeFilterMenu() noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    auto context = ui::MenuContext::ForElement(allocator_, *button_, shaper_, *button_);
    if (!context) {
        return ElementResult::Failure(context.Error());
    }

    ui::MenuBuilder menu(context.Value(), button_.Get());
    menu.BeginSection(Text(BlendProfilesText));
    menu.AddSubMenu(Text(BlendProfilesText),
                    ui::MenuFill::CreateLambda([this](ui::MenuBuilder& sub) noexcept {
                        return tree_->FillBlendMenu(sub);
                    }),
                    {.toolTip = Text(BlendProfilesToolTip)});
    menu.BeginSection(Text(OptionsHeading));
    menu.AddEntry(Text(RetargetingOptionText),
                  {.execute = Delegate<void()>::CreateLambda([this]() noexcept {
                       tree_->SetRetargetingShown(!tree_->IsRetargetingShown());
                   }),
                   .isChecked = Delegate<bool()>::CreateLambda(
                       [this]() noexcept { return tree_->IsRetargetingShown(); }),
                   .check = ui::MenuCheckKind::Check,
                   .toolTip = Text(RetargetingOptionToolTip)});
    for (const SkeletonViewFlag flag :
         {SkeletonViewFlag::FlattenWhenFiltering, SkeletonViewFlag::HideParentsWhenFiltering,
          SkeletonViewFlag::ShowBoneIndex}) {
        AddOption(menu, flag);
    }

    menu.BeginSection(Text(BonesHeading));
    for (const SkeletonBoneFilter filter :
         {SkeletonBoneFilter::All, SkeletonBoneFilter::Mesh, SkeletonBoneFilter::Lod,
          SkeletonBoneFilter::Weighted, SkeletonBoneFilter::None}) {
        AddBoneFilter(menu, filter);
    }

    menu.BeginSection(Text(SocketsHeading));
    for (const SkeletonSocketFilter filter :
         {SkeletonSocketFilter::Active, SkeletonSocketFilter::Mesh, SkeletonSocketFilter::Skeleton,
          SkeletonSocketFilter::All, SkeletonSocketFilter::None}) {
        AddSocketFilter(menu, filter);
    }

    auto panel = menu.MakePanel();
    return panel ? ElementResult::Success(panel.Value()) : ElementResult::Failure(panel.Error());
}

// ---- 배치 ----

SkeletonTree* SkeletonTreePanel::Tree() const noexcept {
    return tree_.Get();
}

ui::SearchBox* SkeletonTreePanel::Search() const noexcept {
    return search_.Get();
}

ui::ActionButton* SkeletonTreePanel::FilterButton() const noexcept {
    return button_.Get();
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
