#include "OutlinerView.h"

#include "../LevelScript/LevelScriptFieldTask.h"
#include "../LevelScript/LevelScriptFields.h"
#include "../LevelScript/LevelScriptSources.h"
#include "OutlinerViewLevelScriptSelfTest.h"
#include "OutlinerViewWarnings.h"

#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/WorldCommands.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorFramework/ClassPicker/ClassChoices.h>
#include <EditorFramework/Commands/CommandMenuItems.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorFramework/Shell/SparksProject.h>
#include <Object/ClassRef.h>
#include <ToolElements/Dialogs/CustomDialog.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <World/LevelScript.generated.h>
#include <World/World.h>

// Sparks로 쓴 레벨 스크립트의 Outliner self-test다(Docs/Design/LevelScript 11.10절 "창 검사"): 고른
// Actor를 넣는 두 항목이 켜지고 이벤트 하위 메뉴가 열림, 가리키는 Actor를 지울 때 묻는 창의
// Cancel과 Delete, 한 번의 undo.
namespace rocks::editor {

namespace outliner_view_sparks_level_script_self_test_file {

namespace {

constexpr StringView ActorMenuCapture = "OutlinerSparksLevelScriptMenu.ppm";
constexpr StringView DeleteCapture = "OutlinerDeleteReferencedActor.ppm";
constexpr StringView ActorName = "Gate";
// 묻는 창의 단추 번호다(LevelDeletion).
constexpr usize DeleteButton = 0;
constexpr usize CancelButton = 1;

// type의 참조 필드 가운데 actor를 받는 첫 필드에 actor를 넣는다. 값은 그 필드의 ID다. 받는 필드가
// 없으면 빈 Guid다.
Result<Guid> PointFirstField(EditorLevelSession& session, TypeId type, ObjectHandle actor,
                             Allocator& allocator) noexcept {
    World& world = *session.GetWorld();
    auto lease = world.Objects().Types().Acquire(type);
    if (!lease) {
        return Result<Guid>::Failure(lease.Error());
    }

    const TypeSchema& schema = lease.Value().Schema();
    for (const FieldSchema& field : schema.fields) {
        const Span<const char> text = field.toolName.Size() != 0 ? field.toolName : field.name;
        const StringView name(text.Data(), text.Size());
        if (FindLevelScriptField(schema, name) == nullptr) {
            continue;
        }

        LevelScriptFieldTask task(allocator);
        auto ready = task.Initialize({.world = world,
                                      .level = session.Level(),
                                      .actor = actor,
                                      .className = LevelScriptTypeName(schema),
                                      .field = name,
                                      .actorName = ActorName});
        if (!ready) {
            return Result<Guid>::Failure(ready.Error());
        }

        Text problem;
        if (task.Try(session, problem) == LevelScriptWaitResult::Done) {
            return Result<Guid>::Success(field.id);
        }
    }

    return Result<Guid>::Success(Guid{});
}

} // namespace

} // namespace outliner_view_sparks_level_script_self_test_file

using namespace outliner_view_sparks_level_script_self_test_file;

bool OutlinerView::CheckSparksLevelScript(ObjectHandle child,
                                          const PanelSelfCheckContext& context) noexcept {
    bool passed = true;
    const auto expect = [&passed](bool condition, StringView check) noexcept {
        if (!condition) {
            Log::Error(LogLevelEditor, "Shell self-test check failed: {Check}", check);
            passed = false;
        }

        return condition;
    };
    WorldDocument* document = session_.Document();
    World* world = session_.GetWorld();
    const OutlinerEditTarget target = Target();
    if (!expect(document != nullptr && world != nullptr && target.IsValid(),
                "the Sparks level script check has an open level")) {
        return false;
    }

    const auto isSparks = [](const TypeLease& type) noexcept {
        return IsSparksClassName(LevelScriptTypeName(type.Schema()));
    };
    Array<ClassChoice> choices(allocator_);
    auto listed = CollectClassChoices(world->Objects().Types(), ObjectTypeIdOf<LevelScript>(),
                                      ClassChoiceFilter::CreateLambda(isSparks), choices);
    if (!expect(listed.IsOk() && !choices.IsEmpty(),
                "the Sparks program of the self-test has a level script class")) {
        return false;
    }

    const usize undoBefore = document->History().UndoCount();
    const ObjectHandle level = session_.Level();
    // 이 검사가 넣은 스크립트를 되돌린다. 실패해도 불러 뒤의 검사가 바뀐 레벨을 보지 않게 한다.
    const auto undoAll = [&]() noexcept {
        while (document->History().UndoCount() > undoBefore) {
            const usize count = document->History().UndoCount();
            Step(true);
            if (document->History().UndoCount() == count) {
                break;
            }
        }

        FlushRebuild();
    };
    // Actor를 받는 필드가 있는 첫 클래스를 쓴다.
    Guid field;
    for (usize index = 0; index < choices.Size() && field == Guid{}; ++index) {
        CommandHeader header;
        header.document = document->Id();
        const CommandResult made = target.structure->SetLevelScript(
            header, level, ClassRef<LevelScript>(choices[index].type));
        if (made.IsSuccess()) {
            auto pointed = PointFirstField(session_, choices[index].type, child, allocator_);
            field = pointed ? pointed.Value() : Guid{};
        }
    }

    FlushRebuild();
    const auto pointsAt = [&](ObjectHandle actor) noexcept {
        auto read = ReadLevelScriptField(*world, world->GetLevelScript(level), field, allocator_);
        return read && read.Value() == actor;
    };
    if (!expect(field != Guid{} && pointsAt(child),
                "a Sparks level script class has a field that takes the self-test actor")) {
        undoAll();
        return false;
    }

    // Actor를 넣는 두 항목이 켜져 있고, 이벤트 하위 메뉴가 열린다.
    const ObjectHandle one[] = {child};
    WarnOutlinerCommand(OutlinerActions::Select(target, one), "select the self-test child");
    FlushRebuild();
    const bool menuOpened =
        contextMenu_ && contextMenu_->OpenAt(Vec2{}, 0, ui::FocusCause::Pointer).IsOk();
    ui::Element* const rows = menuOpened ? contextMenu_->MenuContent() : nullptr;
    const ui::MenuRow* reference =
        FindLevelScriptSelfTestRow(rows, LevelScriptSelfTestReferenceRow);
    ui::MenuRow* event = FindLevelScriptSelfTestRow(rows, LevelScriptSelfTestEventRow);
    if (expect(reference != nullptr && reference->IsEnabled() && event != nullptr &&
                   event->HasSubMenu() && event->IsEnabled(),
               "an actor can be added to a Sparks level script")) {
        (void)event->OpenSubMenuFocused(0);
        // 저장 컴파일이 꺼져 있으면 까닭을 적은 꺼진 항목 하나다.
        const bool compiles =
            menuContext_.sparks != nullptr && menuContext_.sparks->IsCompileEnabled();
        expect(event->IsOpen() && event->MenuContent() != nullptr &&
                   levelScriptEvents_.IsEmpty() != compiles,
               "the event submenu lists the events, or tells why it cannot");
    }

    if (menuOpened && context.capture.IsBound()) {
        expect(context.capture.Execute(ActorMenuCapture),
               "the level script items of an actor are captured");
    }

    if (contextMenu_ && contextMenu_->IsOpen()) {
        contextMenu_->Close();
    }

    // 가리키는 Actor를 지우면 먼저 묻는다. Cancel은 아무것도 바꾸지 않는다.
    const usize undoAsked = document->History().UndoCount();
    const auto ask = [&]() noexcept -> ui::CustomDialog* {
        const bool ran = commands_ && commands_->Process(
                                          CommandShortcut(*commands_, GenericDeleteCommand), false);
        return ran ? deletion_.Dialog() : nullptr;
    };
    ui::CustomDialog* dialog = ask();
    if (expect(dialog != nullptr && !world->IsPendingDestroy(child),
               "deleting an actor the level script points at asks first")) {
        if (context.captureModal.IsBound()) {
            expect(context.captureModal.Execute(DeleteCapture),
                   "the delete confirmation is captured");
        }

        expect(dialog->PressButton(CancelButton).IsOk() && deletion_.Dialog() == nullptr &&
                   pointsAt(child) && document->History().UndoCount() == undoAsked,
               "Cancel keeps the actor and the reference");
    }

    dialog = ask();
    if (expect(dialog != nullptr && dialog->PressButton(DeleteButton).IsOk(),
               "the delete confirmation opens again")) {
        FlushRebuild();
        expect(model_.FindByActor(child) == OutlinerNoItem && !pointsAt(child) &&
                   document->History().UndoCount() == undoAsked + 1,
               "Delete removes the actor and clears the reference in one step");
        Step(true);
        FlushRebuild();
        expect(model_.FindByActor(child) != OutlinerNoItem && pointsAt(child),
               "one undo brings back the actor and the reference");
    }

    deletion_.Close();
    undoAll();
    expect(world->GetLevelScript(level).IsNull() && document->History().UndoCount() == undoBefore,
           "undo removes the Sparks level script of the check");
    WarnOutlinerCommand(OutlinerActions::Select(Target(), one), "select the self-test child");
    return passed;
}

} // namespace rocks::editor
