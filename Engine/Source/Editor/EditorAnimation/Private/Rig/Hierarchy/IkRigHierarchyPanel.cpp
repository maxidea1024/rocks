#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "IkRigHierarchyPanel.h"

#include "../../EditorAnimationLog.h"
#include "../IkRigState.h"
#include "IkRigHierarchyCommands.h"
#include "IkRigMeshButton.h"

#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <ToolElements/Controls/ActionButton.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Controls/ComboButton.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace ik_rig_hierarchy_panel {

constexpr TextLiteral SearchHint = Loc("IkRigEditor.Hierarchy.Search", "Filter Hierarchy Tree...");
constexpr TextLiteral FilterToolTip =
    Loc("IkRigEditor.Hierarchy.FilterToolTip", "Filter hierarchy tree options.");
constexpr TextLiteral FilterHeading = Loc("IkRigEditor.Hierarchy.Filters", "Hierarchy Filters");
constexpr TextLiteral HideUnaffectedText =
    Loc("IkRigEditor.Hierarchy.HideUnaffected", "Hide Unaffected Bones");
constexpr TextLiteral HideUnaffectedToolTip =
    Loc("IkRigEditor.Hierarchy.HideUnaffectedToolTip",
        "Hide all bones that are unaffected by any solvers.");
constexpr TextLiteral ClearHeading = Loc("IkRigEditor.Hierarchy.Clear", "Clear");
constexpr TextLiteral ClearText = Loc("IkRigEditor.Hierarchy.ClearFilters", "Clear Filters");
constexpr TextLiteral ClearToolTip = Loc("IkRigEditor.Hierarchy.ClearFiltersToolTip",
                                         "Clear all filters to show all hierarchy elements.");

struct KindRow {
    TextLiteral text;
    TextLiteral toolTip;
    IkRigTreeKinds kinds;
};

constexpr KindRow KindRows[] = {
    {Loc("IkRigEditor.Hierarchy.ShowAll", "Show All Types"),
     Loc("IkRigEditor.Hierarchy.ShowAllToolTip", "Show all object types in the hierarchy."),
     IkRigTreeKinds::All},
    {Loc("IkRigEditor.Hierarchy.ShowBones", "Show Only Bones"),
     Loc("IkRigEditor.Hierarchy.ShowBonesToolTip", "Hide everything except bones."),
     IkRigTreeKinds::Bones},
    {Loc("IkRigEditor.Hierarchy.ShowGoals", "Show Only Goals"),
     Loc("IkRigEditor.Hierarchy.ShowGoalsToolTip", "Hide everything except IK goals."),
     IkRigTreeKinds::Goals},
    {Loc("IkRigEditor.Hierarchy.ShowBoneSettings", "Show Only Bone Settings"),
     Loc("IkRigEditor.Hierarchy.ShowBoneSettingsToolTip", "Hide everything except bone settings."),
     IkRigTreeKinds::BoneSettings}};

// UE SIKRigHierarchy의 여백이다.
constexpr float BarPadding = 2.0f;
constexpr float ButtonPadding = 6.0f;
constexpr float MinimumSearchWidth = 60.0f;
constexpr float MeshButtonWidth = 180.0f;
constexpr float MeshButtonSide = 3.0f;
constexpr float MeshButtonTop = 1.0f;
constexpr float TreePadding = 2.0f;

} // namespace ik_rig_hierarchy_panel

IkRigHierarchyPanel::IkRigHierarchyPanel(Allocator& allocator) noexcept
    : ui::Element(allocator), allocator_(allocator) {
}

IkRigHierarchyPanel::~IkRigHierarchyPanel() noexcept = default;

// ---- 짓기 ----

Result<void> IkRigHierarchyPanel::Initialize(Args&& args) noexcept {
    if (tree_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!args.tree.commands || args.tree.state == nullptr || args.tree.edits == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto tree = SharedPtr<IkRigTree>::TryMake(allocator_, allocator_);
    auto mesh = SharedPtr<IkRigMeshButton>::TryMake(allocator_, allocator_);
    if (!tree || !mesh) {
        return Result<void>::Failure(!tree ? tree.Error() : mesh.Error());
    }

    commands_ = args.tree.commands;
    shaper_ = args.tree.shaper;
    platform_ = args.tree.platform;
    tree_ = Move(tree.Value());
    mesh_ = Move(mesh.Value());
    Result<void> ready = mesh_->Initialize({.state = args.tree.state,
                                            .edits = args.tree.edits,
                                            .browsing = args.browsing,
                                            .shaper = shaper_});
    args.tree.clearSearch = Delegate<void()>::CreateLambda([this]() noexcept {
        if (auto cleared = search_->SetText({}); !cleared) {
            Log::Warning(LogEditorAnimation, "The IK rig search box was not cleared ({Error})",
                         ErrorCodeName(cleared.Error()));
        }
    });
    ready = ready ? tree_->Start(Move(args.tree)) : Move(ready);
    ready = ready ? BuildAddButton() : Move(ready);
    ready = ready ? BuildSearch() : Move(ready);
    ready = ready ? BuildFilterButton() : Move(ready);
    ready = ready ? BuildBar() : Move(ready);
    ready = ready ? BuildMeshLine() : Move(ready);
    ready = ready ? BuildColumn() : Move(ready);
    if (ready) {
        ShowParts();
    }

    return ready;
}

Result<void> IkRigHierarchyPanel::BuildAddButton() noexcept {
    auto button = SharedPtr<ui::ActionButton>::TryMake(allocator_, allocator_, shaper_);
    if (!button) {
        return Result<void>::Failure(button.Error());
    }

    add_ = Move(button.Value());
    return add_->Initialize({.kind = ui::ActionButtonKind::Positive,
                             .icon = ui::icons::Plus,
                             .makeMenu = ui::MenuAnchor::MenuFactory::CreateRaw(
                                 this, &IkRigHierarchyPanel::MakeAddMenu)});
}

Result<void> IkRigHierarchyPanel::BuildSearch() noexcept {
    auto search = SharedPtr<ui::SearchBox>::TryMake(allocator_, allocator_, shaper_, platform_);
    if (!search) {
        return Result<void>::Failure(search.Error());
    }

    search_ = Move(search.Value());
    return search_->Initialize(
        {.hint = Text(ik_rig_hierarchy_panel::SearchHint),
         .onTextChanged =
             Delegate<void(StringView)>::CreateLambda([this](StringView text) noexcept {
                 if (auto found = tree_->SetSearchText(text); !found) {
                     Log::Warning(LogEditorAnimation,
                                  "The IK rig hierarchy could not be searched ({Error})",
                                  ErrorCodeName(found.Error()));
                 }
             })});
}

Result<void> IkRigHierarchyPanel::BuildFilterButton() noexcept {
    using namespace ik_rig_hierarchy_panel;
    auto button = SharedPtr<ui::ComboButton>::TryMake(allocator_, allocator_);
    auto icon = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    if (!button || !icon) {
        return Result<void>::Failure(!button ? button.Error() : icon.Error());
    }

    icon.Value()->SetDesiredSize(ui::icons::Icon16);
    icon.Value()->SetVisibility(ui::Visibility::HitTestInvisible);
    filter_ = Move(button.Value());
    Result<void> ready = icon.Value()->SetStyleBrush(
        ui::StyleBrush::Svg(ui::icons::Settings, ui::icons::Icon16, ui::ThemeSlot::Foreground));
    ready = ready ? filter_->Construct({.content = icon.Value(),
                                        .makeMenu = ui::MenuAnchor::MenuFactory::CreateRaw(
                                            this, &IkRigHierarchyPanel::MakeFilterMenu)})
                  : Move(ready);
    ready = ready ? filter_->SetThemeComboStyle(ui::SimpleComboBoxStyleName,
                                                ui::DefaultSimpleComboBoxStyle)
                  : Move(ready);
    return ready ? ui::SetTextToolTip(*filter_, allocator_, shaper_, Text(FilterToolTip))
                 : Move(ready);
}

Result<void> IkRigHierarchyPanel::BuildBar() noexcept {
    using namespace ik_rig_hierarchy_panel;
    auto bar =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Horizontal);
    if (!bar) {
        return Result<void>::Failure(bar.Error());
    }

    bar_ = Move(bar.Value());
    const ui::StackSlot button{
        .before = ButtonPadding, .after = ButtonPadding, .alignment = ui::StackAlignment::Center};
    Result<void> ready = bar_->TryAddSlot(add_, button);
    ready = ready ? bar_->TryAddSlot(search_, {.rule = ui::StackSizeRule::Fill,
                                               .minSize = MinimumSearchWidth,
                                               .alignment = ui::StackAlignment::Center})
                  : Move(ready);
    return ready ? bar_->TryAddSlot(filter_, button) : Move(ready);
}

Result<void> IkRigHierarchyPanel::BuildMeshLine() noexcept {
    using namespace ik_rig_hierarchy_panel;
    auto line =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Horizontal);
    if (!line) {
        return Result<void>::Failure(line.Error());
    }

    meshLine_ = Move(line.Value());
    return meshLine_->TryAddSlot(mesh_, {.rule = ui::StackSizeRule::Fill,
                                         .maxSize = MeshButtonWidth,
                                         .before = MeshButtonSide,
                                         .after = MeshButtonSide,
                                         .crossBefore = MeshButtonTop,
                                         .crossAfter = MeshButtonTop,
                                         .alignment = ui::StackAlignment::Center});
}

Result<void> IkRigHierarchyPanel::BuildColumn() noexcept {
    using namespace ik_rig_hierarchy_panel;
    auto column =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Vertical);
    if (!column) {
        return Result<void>::Failure(column.Error());
    }

    Result<void> ready = column.Value()->TryAddSlot(bar_, {.before = BarPadding,
                                                           .after = BarPadding,
                                                           .crossBefore = BarPadding,
                                                           .crossAfter = BarPadding});
    ready = ready ? column.Value()->TryAddSlot(meshLine_, {}) : Move(ready);
    ready = ready ? column.Value()->TryAddSlot(tree_, {.rule = ui::StackSizeRule::Fill,
                                                       .before = TreePadding,
                                                       .after = TreePadding,
                                                       .crossBefore = TreePadding,
                                                       .crossAfter = TreePadding})
                  : Move(ready);
    ready = ready ? TryAddChild(column.Value()) : Move(ready);
    if (ready) {
        column_ = Move(column.Value());
    }

    return ready;
}

void IkRigHierarchyPanel::Release() noexcept {
    if (!tree_) {
        return;
    }

    if (search_) {
        search_->ResetCallbacks();
    }

    if (add_) {
        add_->DisconnectMenu();
    }

    if (filter_) {
        filter_->DisconnectMenu();
    }

    mesh_->Release();
    tree_->Release();
}

// ---- 맞추기 ----

bool IkRigHierarchyPanel::IsTreeShown() const noexcept {
    return bar_ && bar_->GetVisibility() != ui::Visibility::Collapsed;
}

void IkRigHierarchyPanel::ShowParts() noexcept {
    const bool hasMesh = static_cast<bool>(tree_->State()->Mesh());
    const ui::Visibility shown = hasMesh ? ui::Visibility::Visible : ui::Visibility::Collapsed;
    const ui::Visibility asked = hasMesh ? ui::Visibility::Collapsed : ui::Visibility::Visible;
    bar_->SetVisibility(shown);
    tree_->SetVisibility(shown);
    meshLine_->SetVisibility(asked);
}

void IkRigHierarchyPanel::Update() noexcept {
    if (!column_ || tree_->State() == nullptr) {
        return;
    }

    ShowParts();
    tree_->Update();
}

// ---- 메뉴 ----

Result<SharedPtr<ui::Element>> IkRigHierarchyPanel::MakeAddMenu() noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    auto context = ui::MenuContext::ForElement(allocator_, *add_, shaper_, *add_);
    if (!context) {
        return Made::Failure(context.Error());
    }

    ui::MenuBuilder menu(context.Value(), add_.Get());
    commands_->FillMenu(menu);
    auto panel = menu.MakePanel();
    return panel ? Made::Success(SharedPtr<ui::Element>(panel.Value()))
                 : Made::Failure(panel.Error());
}

Result<SharedPtr<ui::Element>> IkRigHierarchyPanel::MakeFilterMenu() noexcept {
    using namespace ik_rig_hierarchy_panel;
    using Made = Result<SharedPtr<ui::Element>>;
    auto context = ui::MenuContext::ForElement(allocator_, *filter_, shaper_, *filter_);
    if (!context) {
        return Made::Failure(context.Error());
    }

    ui::MenuBuilder menu(context.Value(), filter_.Get());
    menu.BeginSection(Text(FilterHeading));
    for (const KindRow& row : KindRows) {
        menu.AddEntry(
            Text(row.text),
            {.execute = Delegate<void()>::CreateLambda([this, kinds = row.kinds]() noexcept {
                 IkRigTreeFilter filter = tree_->TreeFilter();
                 filter.kinds = kinds;
                 tree_->SetTreeFilter(filter);
             }),
             .isChecked = Delegate<bool()>::CreateLambda([this, kinds = row.kinds]() noexcept {
                 return tree_->TreeFilter().kinds == kinds;
             }),
             .check = ui::MenuCheckKind::Radio,
             .toolTip = Text(row.toolTip)});
    }

    menu.AddEntry(Text(HideUnaffectedText),
                  {.execute = Delegate<void()>::CreateLambda([this]() noexcept {
                       IkRigTreeFilter filter = tree_->TreeFilter();
                       filter.hidesUnaffectedBones = !filter.hidesUnaffectedBones;
                       tree_->SetTreeFilter(filter);
                   }),
                   .isChecked = Delegate<bool()>::CreateLambda(
                       [this]() noexcept { return tree_->TreeFilter().hidesUnaffectedBones; }),
                   .check = ui::MenuCheckKind::Check,
                   .toolTip = Text(HideUnaffectedToolTip)});
    menu.BeginSection(Text(ClearHeading));
    menu.AddEntry(Text(ClearText), {.execute = Delegate<void()>::CreateLambda(
                                        [this]() noexcept { tree_->SetTreeFilter({}); }),
                                    .toolTip = Text(ClearToolTip)});
    auto panel = menu.MakePanel();
    return panel ? Made::Success(SharedPtr<ui::Element>(panel.Value()))
                 : Made::Failure(panel.Error());
}

// ---- 부품과 배치 ----

IkRigTree* IkRigHierarchyPanel::Tree() const noexcept {
    return tree_.Get();
}

ui::ActionButton* IkRigHierarchyPanel::AddButton() const noexcept {
    return add_.Get();
}

ui::SearchBox* IkRigHierarchyPanel::Search() const noexcept {
    return search_.Get();
}

ui::ComboButton* IkRigHierarchyPanel::FilterButton() const noexcept {
    return filter_.Get();
}

IkRigMeshButton* IkRigHierarchyPanel::MeshButton() const noexcept {
    return mesh_.Get();
}

Vec2 IkRigHierarchyPanel::ComputeDesiredSize(float) const noexcept {
    return column_ ? column_->GetDesiredSize() : Vec2{};
}

Result<void> IkRigHierarchyPanel::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    return column_ ? column_->ArrangeIfNeeded(
                         geometry.MakeChild(geometry.size, {1, 0, 0, 1, 0, 0}, {}, {}))
                   : Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
