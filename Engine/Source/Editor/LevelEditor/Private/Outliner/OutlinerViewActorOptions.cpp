#include "OutlinerView.h"

#include "../LevelEditorLog.h"
#include "../Selection/LevelEditorCommands.h"
#include "OutlinerActorPicker.h"
#include "OutlinerRow.h"
#include "OutlinerViewWarnings.h"

#include <Core/Diagnostics/Log.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorFramework/Commands/CommandMenuItems.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <LevelEditor/LevelEditorIds.h>
#include <Localization/Loc.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <World/World.h>

// Outliner 문맥 메뉴의 Actor Options 묶음이다(Docs/Design/RocksStrata
// 36.3절 19 — UE LevelEditorContextMenu.cpp ActorOptions·FillActorMenu·AddSelectChildrenEntry).
// Select Immediate Children(붙은 자식이 있을 때만), Edit 하위 메뉴, Visibility 하위 메뉴(44.4.2절
// 5), Attach To 하위 메뉴("None" 행·Actor 선택기), Detach다.
namespace rocks::editor {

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

bool OutlinerView::LevelActorSelection(Array<ObjectHandle>& out) const noexcept {
    out.Clear();
    const WorldDocument* document = worldSource_.Document();
    World* world = worldSource_.GetWorld();
    if (document == nullptr || world == nullptr) {
        return true;
    }

    for (const ObjectHandle actor : document->Selection().Elements()) {
        if (OutlinerActions::IsLevelActor(*world, worldSource_.Level(), actor) &&
            !out.TryPushBack(actor)) {
            Log::Warning(LogLevelEditor, "The Outliner level selection could not be listed");
            out.Clear();
            return false;
        }
    }

    return true;
}

void OutlinerView::FillActorOptions(ui::MenuBuilder& menu) noexcept {
    Array<ObjectHandle> selected(allocator_);
    World* world = worldSource_.GetWorld();
    // 빈 자리 메뉴(고른 레벨 Actor 없음)에는 묶음이 없다(STD188).
    if (world == nullptr || !LevelActorSelection(selected) || selected.IsEmpty()) {
        return;
    }

    if (levelCommands_ &&
        OutlinerHasAttachedChildren(*world, worldSource_.Level(), selected.View())) {
        menu.AddCommand(LevelEditorSelectImmediateChildrenCommand, *levelCommands_);
    }

    AddEditMenu(menu);
    OutlinerView* self = this;
    if (levelCommands_) {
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
    if (levelCommands_) {
        menu.AddCommand(LevelEditorDetachCommand, *levelCommands_, ui::MenuCheckKind::None,
                        OutlinerDetachIcon);
    }

    if (selected.Size() == 1) {
        FillLevelScriptActor(menu, selected[0]);
    }
}

void OutlinerView::AddEditMenu(ui::MenuBuilder& menu) noexcept {
    if (!commands_) {
        return;
    }

    const ui::CommandList* commands = commands_.Get();
    menu.AddSubMenu(Text(OutlinerEditMenuText),
                    ui::MenuFill::CreateLambda([commands](ui::MenuBuilder& sub) noexcept {
                        const Guid edits[] = {GenericDuplicateCommand, GenericDeleteCommand,
                                              GenericRenameCommand};
                        for (const Guid id : edits) {
                            sub.AddCommand(id, *commands);
                        }

                        return Result<void>::Success();
                    }),
                    {.icon = ui::icons::Edit});
}

Result<void> OutlinerView::FillVisibility(ui::MenuBuilder& menu) noexcept {
    menu.BeginSection(Text(OutlinerVisibilitySelectionHeading));
    for (const LevelEditorVisibilityCommand& command : LevelEditorVisibilityCommands) {
        // 고른 것에 쓰는 여섯 다음이 레벨 전체에 쓰는 둘이다.
        if (command.kind == LevelVisibilityKind::ShowOnlySelected) {
            menu.BeginSection(Text(OutlinerVisibilityWorldHeading));
        }

        menu.AddCommand(command.id, *levelCommands_);
    }

    return Result<void>::Success();
}

Result<void> OutlinerView::FillAttachTo(ui::MenuBuilder& menu) noexcept {
    Array<ObjectHandle> selected(allocator_);
    World* world = worldSource_.GetWorld();
    if (world == nullptr || !LevelActorSelection(selected) || selected.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // 붙은 것이 있으면 맨 위 "None"이 떼기다(UE — 명령의 켜짐·실행을 그대로 쓴다).
    if (levelCommands_ &&
        OutlinerActions::CheckDetach(*world, selected.View()) == ActorAttachCheck::Allowed) {
        ui::MenuAction none = CommandMenuAction(*levelCommands_, LevelEditorDetachCommand);
        none.icon = OutlinerDetachIcon;
        menu.AddEntry(Text(OutlinerAttachNoneText), Move(none));
    }

    auto picker = SharedPtr<OutlinerActorPicker>::TryMake(allocator_, allocator_, worldSource_,
                                                          menuContext_.types, shaper_);
    if (!picker) {
        return Result<void>::Failure(picker.Error());
    }

    OutlinerView* self = this;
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

bool OutlinerView::CanDetach() const noexcept {
    Array<ObjectHandle> selected(allocator_);
    World* world = worldSource_.GetWorld();
    return world != nullptr && AllowsStructure() && LevelActorSelection(selected) &&
           OutlinerActions::CheckDetach(*world, selected.View()) == ActorAttachCheck::Allowed;
}

void OutlinerView::DetachSelection() noexcept {
    Array<ObjectHandle> selected(allocator_);
    const WorldDocument* document = worldSource_.Document();
    if (document == nullptr || !LevelActorSelection(selected)) {
        return;
    }

    WarnOutlinerCommand(OutlinerActions::Detach(Target(), document->Revision(), selected.View()),
                        "detach the selected actors");
}

void OutlinerView::AttachSelectionTo(ObjectHandle parent) noexcept {
    // 메뉴 전체를 먼저 닫는다(UE AttachToSocketSelection 앞 DismissAllMenus).
    if (contextMenu_ && contextMenu_->IsOpen()) {
        contextMenu_->Close();
    }

    Array<ObjectHandle> selected(allocator_);
    const WorldDocument* document = worldSource_.Document();
    if (document == nullptr) {
        Log::Warning(LogLevelEditor, "Attach To is ignored: no level is open");
        return;
    }

    // 목록을 만들지 못하면 LevelActorSelection이 Warning을 남겼다.
    if (!LevelActorSelection(selected)) {
        return;
    }

    WarnOutlinerCommand(
        OutlinerActions::Attach(Target(), document->Revision(), selected.View(), parent),
        "attach the selected actors");
}

} // namespace rocks::editor
