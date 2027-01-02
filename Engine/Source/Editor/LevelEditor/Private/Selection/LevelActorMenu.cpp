#include "LevelActorMenu.h"

#include "../LevelEditorLog.h"
#include "../Outliner/OutlinerActorPicker.h"
#include "../Outliner/OutlinerLevelTarget.h"
#include "../Outliner/OutlinerRow.h"
#include "../Outliner/OutlinerView.h"
#include "LevelEditorCommands.h"

#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorFramework/Commands/CommandMenuItems.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/Menus/LevelEditorMenuContext.h>
#include <LevelEditor/LevelEditorIds.h>
#include <Localization/Loc.h>
#include <ToolElements/Dialogs/MessageDialog.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <World/World.h>

// 고른 Actor의 Actor Options 묶음이다(Docs/Design/RocksStrata 36.3절 19 — UE
// LevelEditorContextMenu.cpp ActorOptions·FillActorMenu·AddSelectChildrenEntry). Select Immediate
// Children(붙은 자식이 있을 때만), Edit·Visibility(44.4.2절 5)·Attach To 하위 메뉴, Detach다.
namespace rocks::editor {

namespace level_actor_menu_file {

namespace {

// Visibility 하위 메뉴의 글이다(UE LevelEditorContextMenu.cpp VisibilitySubMenu — 툴팁 포함).
constexpr TextLiteral OutlinerVisibilityMenuText =
    Loc("LevelEditor.Outliner.VisibilityMenu", "Visibility");
constexpr TextLiteral OutlinerVisibilityMenuToolTipText =
    Loc("LevelEditor.Outliner.VisibilityMenu.ToolTip", "Selected actor visibility options");
constexpr TextLiteral OutlinerVisibilitySelectionHeading =
    Loc("LevelEditor.Outliner.VisibilityMenu.Selection", "Selection");
constexpr TextLiteral OutlinerVisibilityWorldHeading =
    Loc("LevelEditor.Outliner.VisibilityMenu.World", "World");
constexpr TextLiteral OutlinerAttachToText = Loc("LevelEditor.Outliner.AttachTo", "Attach To");
constexpr TextLiteral OutlinerAttachToToolTipText =
    Loc("LevelEditor.Outliner.AttachTo.ToolTip", "Attach Actor as child");
constexpr ui::VectorImageKey OutlinerAttachIcon = ui::VectorImageKey::FromPath("Actors/Attach");
// 고른 것을 고치는 명령의 하위 메뉴다(UE FillEditMenu). Cut·Copy·Paste는 Actor 클립보드가 생길 때
// 더한다.
constexpr TextLiteral OutlinerEditMenuText = Loc("LevelEditor.Outliner.EditMenu", "Edit");
// Attach To의 떼기 행이다(UE FillActorMenu — DetachFromParent 명령을 "None" 글로).
constexpr TextLiteral OutlinerAttachNoneText = Loc("LevelEditor.Outliner.AttachToNone", "None");
// Detach 행 아이콘이다(Engine/Content/Editor/Icons/Actors/Detach.svg — UE Actors.Detach).
constexpr ui::VectorImageKey OutlinerDetachIcon = ui::VectorImageKey::FromPath("Actors/Detach");

// Level 하위 메뉴의 글이다(UE LevelEditorContextMenu.cpp LevelSubMenu와 LevelInstanceEditorModule의
// Actor Selection 절).
constexpr TextLiteral LevelMenuText = Loc("LevelEditor.ActorMenu.Level", "Level");
constexpr TextLiteral LevelMenuToolTipText =
    Loc("LevelEditor.ActorMenu.Level.ToolTip", "Options for interacting with this actor's level");
constexpr TextLiteral ActorSelectionHeading =
    Loc("LevelEditor.ActorMenu.ActorSelection", "Actor Selection");
constexpr TextLiteral CreatePrefabText =
    Loc("LevelEditor.ActorMenu.CreatePrefab", "Create Prefab...");
constexpr TextLiteral CreatePrefabToolTipText =
    Loc("LevelEditor.ActorMenu.CreatePrefab.ToolTip",
        "Create a prefab from the selected actors and replace them with an instance of it.");
constexpr ui::VectorImageKey LevelMenuIcon = ui::VectorImageKey::FromPath("AssetBrowser/Level");
constexpr ui::VectorImageKey CreatePrefabIcon = ui::VectorImageKey::FromPath("AssetBrowser/Prefab");

// 실패한 명령을 상태·이유·오류와 함께 경고한다.
void WarnActorMenuCommand(const CommandResult& result, StringView action) noexcept {
    if (result.status != CommandStatus::Success) {
        Log::Warning(LogLevelEditor,
                     "The actor menu could not {Action} ({Status}, {Issue}, {Error})", action,
                     CommandStatusName(result.status), CommandIssueName(result.issue),
                     ErrorCodeName(result.error));
    }
}

// selected 가운데 아래에 Actor가 있는 것이 있는지다(UE AddSelectChildrenEntry — 레벨 Actor를 한
// 번 훑는다).
bool OutlinerHasAttachedChildren(World& world, ObjectHandle level,
                                 Span<const ObjectHandle> selected) noexcept {
    bool found = false;
    world.ForEachActor([&](ObjectHandle actor) noexcept {
        if (found || !OutlinerActions::IsLevelActor(world, level, actor)) {
            return;
        }

        const ObjectHandle parent = OutlinerActions::ParentActor(world, actor);
        if (parent.IsNull()) {
            return;
        }

        for (const ObjectHandle chosen : selected) {
            if (parent == chosen) {
                found = true;
                return;
            }
        }
    });
    return found;
}

} // namespace

} // namespace level_actor_menu_file

using namespace level_actor_menu_file;

LevelActorMenu::LevelActorMenu(Allocator& allocator) noexcept
    : allocator_(allocator), makePrefab_(allocator) {
}

LevelActorMenu::~LevelActorMenu() noexcept {
    CloseEditConfirm();
}

void LevelActorMenu::Initialize(Args&& args) noexcept {
    ROCKS_ASSERT(args.owner != nullptr && args.source != nullptr && args.context != nullptr);
    args_ = Move(args);
}

Result<void> LevelActorMenu::Map(ui::CommandList& list) noexcept {
    LevelActorMenu* self = this;
    const auto canEdit = [self]() noexcept {
        return Delegate<bool()>::CreateLambda([self]() noexcept { return self->CanEditAssets(); });
    };
    struct Mapping {
        Guid id;
        ui::CommandAction action;
    };
    // Detach(36.3절 19), Browse to Asset(s), Edit Asset(여럿이면 묻는다), Edit Multiple Assets(묻지
    // 않는다 — 36.3절 20)다.
    Mapping mappings[] = {
        {.id = LevelEditorDetachCommand,
         .action = {.execute = Delegate<void()>::CreateLambda(
                        [self]() noexcept { self->DetachSelection(); }),
                    .canExecute = Delegate<bool()>::CreateLambda(
                        [self]() noexcept { return self->CanDetach(); })}},
        {.id = LevelEditorBrowseToAssetCommand,
         .action = {.execute = Delegate<void()>::CreateLambda(
                        [self]() noexcept { self->BrowseToAssets(); }),
                    .canExecute = Delegate<bool()>::CreateLambda(
                        [self]() noexcept { return self->CanBrowseToAssets(); })}},
        {.id = LevelEditorEditAssetCommand,
         .action = {.execute = Delegate<void()>::CreateLambda(
                        [self]() noexcept { self->EditAssets(true); }),
                    .canExecute = canEdit()}},
        {.id = LevelEditorEditAssetsCommand,
         .action = {.execute = Delegate<void()>::CreateLambda(
                        [self]() noexcept { self->EditAssets(false); }),
                    .canExecute = canEdit()}}};
    for (Mapping& mapping : mappings) {
        if (auto mapped = list.Map(mapping.id, Move(mapping.action)); !mapped) {
            return mapped;
        }
    }

    return Result<void>::Success();
}

bool LevelActorMenu::SelectedActors(Array<ObjectHandle>& out) const noexcept {
    out.Clear();
    const WorldDocument* document = args_.source->Document();
    World* world = args_.source->GetWorld();
    if (document == nullptr || world == nullptr) {
        return true;
    }

    for (const ObjectHandle actor : document->Selection().Elements()) {
        if (OutlinerActions::IsLevelActor(*world, args_.source->Level(), actor) &&
            !out.TryPushBack(actor)) {
            Log::Warning(LogLevelEditor, "The actor menu level selection could not be listed");
            out.Clear();
            return false;
        }
    }

    return true;
}

void LevelActorMenu::FillActorOptions(ui::MenuBuilder& menu) noexcept {
    Array<ObjectHandle> selected(allocator_);
    World* world = args_.source->GetWorld();
    // 빈 자리 메뉴(고른 레벨 Actor 없음)에는 묶음이 없다(STD188).
    if (world == nullptr || !SelectedActors(selected) || selected.IsEmpty()) {
        return;
    }

    if (commands_ && OutlinerHasAttachedChildren(*world, args_.source->Level(), selected.View())) {
        menu.AddCommand(LevelEditorSelectImmediateChildrenCommand, *commands_);
    }

    AddEditMenu(menu);
    LevelActorMenu* self = this;
    if (commands_) {
        menu.AddSubMenu(Text(OutlinerVisibilityMenuText),
                        ui::MenuFill::CreateLambda([self](ui::MenuBuilder& sub) noexcept {
                            return self->FillVisibility(sub);
                        }),
                        ui::MenuAction{.icon = OutlinerVisibleIcon,
                                       .toolTip = Text(OutlinerVisibilityMenuToolTipText)});
    }

    menu.AddSubMenu(Text(OutlinerAttachToText),
                    ui::MenuFill::CreateLambda(
                        [self](ui::MenuBuilder& sub) noexcept { return self->FillAttachTo(sub); }),
                    {.canExecute = Delegate<bool()>::CreateLambda(
                         [self]() noexcept { return self->AllowsStructure(); }),
                     .icon = OutlinerAttachIcon,
                     .toolTip = Text(OutlinerAttachToToolTipText)});
    if (commands_) {
        menu.AddCommand(LevelEditorDetachCommand, *commands_, ui::MenuCheckKind::None,
                        OutlinerDetachIcon);
    }

    // UE의 이름 없는 ActorTypeTools 절이다.
    menu.BeginSection();
    menu.AddSubMenu(Text(LevelMenuText),
                    ui::MenuFill::CreateLambda(
                        [self](ui::MenuBuilder& sub) noexcept { return self->FillLevel(sub); }),
                    {.icon = LevelMenuIcon, .toolTip = Text(LevelMenuToolTipText)});
}

Result<void> LevelActorMenu::FillLevel(ui::MenuBuilder& menu) noexcept {
    LevelActorMenu* self = this;
    menu.BeginSection(Text(ActorSelectionHeading));
    menu.AddEntry(Text(CreatePrefabText),
                  {.execute = Delegate<void()>::CreateLambda(
                       [self]() noexcept { self->MakePrefabFromSelection(); }),
                   .canExecute = Delegate<bool()>::CreateLambda(
                       [self]() noexcept { return self->CanMakePrefab(); }),
                   .icon = CreatePrefabIcon,
                   .toolTip = Text(CreatePrefabToolTipText)});
    return Result<void>::Success();
}

bool LevelActorMenu::CanMakePrefab() const noexcept {
    return makePrefab_.CanStart(*args_.source, *args_.context);
}

void LevelActorMenu::MakePrefabFromSelection() noexcept {
    Array<ObjectHandle> selected(allocator_);
    if (SelectedActors(selected)) {
        makePrefab_.Start(*args_.owner, *args_.source, *args_.context, selected.View());
    }
}

void LevelActorMenu::AddEditMenu(ui::MenuBuilder& menu) noexcept {
    if (edits_ == nullptr) {
        return;
    }

    const ui::CommandList* commands = edits_;
    menu.AddSubMenu(Text(OutlinerEditMenuText),
                    ui::MenuFill::CreateLambda([commands](ui::MenuBuilder& sub) noexcept {
                        const Guid edits[] = {GenericDuplicateCommand, GenericDeleteCommand,
                                              GenericRenameCommand};
                        for (const Guid id : edits) {
                            if (commands->IsMapped(id)) {
                                sub.AddCommand(id, *commands);
                            }
                        }

                        return Result<void>::Success();
                    }),
                    {.icon = ui::icons::Edit});
}

bool LevelActorMenu::AllowsStructure() const noexcept {
    return MakeOutlinerLevelTarget(allocator_, *args_.source).AllowsStructure();
}

Result<void> LevelActorMenu::FillVisibility(ui::MenuBuilder& menu) noexcept {
    menu.BeginSection(Text(OutlinerVisibilitySelectionHeading));
    for (const LevelEditorVisibilityCommand& command : LevelEditorVisibilityCommands) {
        // 고른 것에 쓰는 여섯 다음이 레벨 전체에 쓰는 둘이다.
        if (command.kind == LevelVisibilityKind::ShowOnlySelected) {
            menu.BeginSection(Text(OutlinerVisibilityWorldHeading));
        }

        menu.AddCommand(command.id, *commands_);
    }

    return Result<void>::Success();
}

Result<void> LevelActorMenu::FillAttachTo(ui::MenuBuilder& menu) noexcept {
    Array<ObjectHandle> selected(allocator_);
    World* world = args_.source->GetWorld();
    if (world == nullptr || !SelectedActors(selected) || selected.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // 붙은 것이 있으면 맨 위 "None"이 떼기다(UE — 명령의 켜짐·실행을 그대로 쓴다).
    if (commands_ &&
        OutlinerActions::CheckDetach(*world, selected.View()) == ActorAttachCheck::Allowed) {
        ui::MenuAction none = CommandMenuAction(*commands_, LevelEditorDetachCommand);
        none.icon = OutlinerDetachIcon;
        menu.AddEntry(Text(OutlinerAttachNoneText), Move(none));
    }

    auto picker = SharedPtr<OutlinerActorPicker>::TryMake(
        allocator_, allocator_, *args_.source, args_.context->types, args_.context->shaper);
    if (!picker) {
        return Result<void>::Failure(picker.Error());
    }

    LevelActorMenu* self = this;
    auto ready = picker.Value()->Initialize(
        selected.View(),
        Delegate<void(ObjectHandle)>::CreateLambda(
            [self](ObjectHandle parent) noexcept { self->AttachSelectionTo(parent); }));
    if (!ready) {
        Log::Warning(LogLevelEditor, "The Attach To picker could not be made ({Error})",
                     ErrorCodeName(ready.Error()));
        return ready;
    }

    menu.AddWidget(Text(), picker.Value());
    return Result<void>::Success();
}

bool LevelActorMenu::CanDetach() const noexcept {
    Array<ObjectHandle> selected(allocator_);
    World* world = args_.source->GetWorld();
    return world != nullptr && AllowsStructure() && SelectedActors(selected) &&
           OutlinerActions::CheckDetach(*world, selected.View()) == ActorAttachCheck::Allowed;
}

void LevelActorMenu::DetachSelection() noexcept {
    Array<ObjectHandle> selected(allocator_);
    const WorldDocument* document = args_.source->Document();
    if (document == nullptr || !SelectedActors(selected)) {
        return;
    }

    WarnActorMenuCommand(OutlinerActions::Detach(MakeOutlinerLevelTarget(allocator_, *args_.source),
                                                 document->Revision(), selected.View()),
                         "detach the selected actors");
}

void LevelActorMenu::AttachSelectionTo(ObjectHandle parent) noexcept {
    // 메뉴 전체를 먼저 닫는다(UE AttachToSocketSelection 앞 DismissAllMenus).
    args_.closeMenu.ExecuteIfBound();

    Array<ObjectHandle> selected(allocator_);
    const WorldDocument* document = args_.source->Document();
    if (document == nullptr) {
        Log::Warning(LogLevelEditor, "Attach To is ignored: no level is open");
        return;
    }

    // 목록을 만들지 못하면 SelectedActors이 Warning을 남겼다.
    if (!SelectedActors(selected)) {
        return;
    }

    WarnActorMenuCommand(OutlinerActions::Attach(MakeOutlinerLevelTarget(allocator_, *args_.source),
                                                 document->Revision(), selected.View(), parent),
                         "attach the selected actors");
}

} // namespace rocks::editor
