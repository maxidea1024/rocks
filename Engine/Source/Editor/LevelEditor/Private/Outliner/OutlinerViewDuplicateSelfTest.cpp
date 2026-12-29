#include "OutlinerView.h"

#include "OutlinerViewWarnings.h"

#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/WorldCommands.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorFramework/Commands/CommandMenuItems.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Lists/TreeView.h>
#include <World/Actor.generated.h>
#include <World/World.h>

// Outliner 복제 self-test다(Docs/Design/RocksStrata/61-DuplicateCommand.ko.md 61.8절): Ctrl+D가
// 고른 Actor를 복제해 고르고, 복제할 수 없는 것은 알림으로 까닭을 말한다. 폴더만 고른 Duplicate는
// 빈 폴더를 만들어 고르고, 검색 중의 Duplicate Hierarchy는 걸러진 것까지 복제하며, 되돌리기 하나로
// 처음으로 돌아온다.
namespace rocks::editor {

namespace {

// 폴더를 안의 것과 함께 복제한 트리다(직접 화면 확인).
constexpr StringView FolderDuplicateCapture = "OutlinerFolderDuplicate.ppm";
// 복제할 수 없는 Actor의 알림이다.
constexpr StringView DuplicateRefusedCapture = "OutlinerDuplicateRefused.ppm";
// 복제할 수 없는 Actor의 이름이다.
constexpr StringView UnsavedActorLabel = "SelfTestUnsaved";

} // namespace

bool OutlinerView::CheckDuplicateCommand(ObjectHandle parent, ObjectHandle child,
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
    if (!expect(document != nullptr && world != nullptr && commands_ &&
                    document->Selection().Count() == 1 && document->Selection().Contains(child),
                "the self-test child is selected before the duplicate checks")) {
        return false;
    }

    // Ctrl+D: 사본이 같은 부모에 붙고 선택이 된다.
    const uint32 itemsBefore = model_.ItemCount();
    const usize undoBefore = document->History().UndoCount();
    expect(commands_->Process(CommandShortcut(*commands_, GenericDuplicateCommand), false),
           "the Duplicate chord runs the Outliner Duplicate command");
    FlushRebuild();
    if (expect(model_.ItemCount() == itemsBefore + 1 && document->Selection().Count() == 1 &&
                   !document->Selection().Contains(child) &&
                   document->History().UndoCount() == undoBefore + 1,
               "the Duplicate chord adds one selected copy in one step")) {
        const uint32 copy = model_.FindByActor(document->Selection().Elements()[0]);
        expect(copy != OutlinerNoItem && model_.Item(copy).parent == model_.FindByActor(parent) &&
                   tree_->IsSelected(model_.Item(copy).key),
               "the copy is attached to the same parent and its row is selected");
    }

    Step(true);
    FlushRebuild();
    expect(model_.ItemCount() == itemsBefore && document->Selection().Contains(child),
           "undo removes the copy and selects the source again");

    // 복제할 수 없는 것만 고르면 아무것도 바꾸지 않고 알린다. World Settings는 고를 수 없으므로
    // 저장하지 않는 Actor를 잠시 만든다.
    SpawnParams params;
    params.transient = true;
    auto unsaved = world->SpawnActor<Actor>(params);
    if (!expect(unsaved.IsOk(), "the self-test creates an actor that is not saved")) {
        return false;
    }

    auto labeled = world->With<Actor>(unsaved.Value(), [](Actor& value) noexcept {
        return value.SetLabel(UnsavedActorLabel).IsOk();
    });
    expect(labeled && labeled.Value(), "the self-test names the unsaved actor");
    const ObjectHandle refused[] = {unsaved.Value()};
    WarnOutlinerCommand(OutlinerActions::Select(Target(), refused),
                        "select the self-test unsaved actor");
    ScheduleRebuild(false);
    FlushRebuild();
    expect(document->Selection().Count() == 1 && document->Selection().Contains(unsaved.Value()),
           "the unsaved actor can be selected");
    const uint32 itemsSelected = model_.ItemCount();
    const usize undoSelected = document->History().UndoCount();
    expect(commands_->Process(CommandShortcut(*commands_, GenericDuplicateCommand), false),
           "the Duplicate chord answers for an actor that cannot be duplicated");
    FlushRebuild();
    expect(model_.ItemCount() == itemsSelected && document->History().UndoCount() == undoSelected,
           "a refused duplicate changes nothing");
    if (context.capture.IsBound() && context.drawFrames.IsBound()) {
        expect(context.drawFrames.Execute() && context.capture.Execute(DuplicateRefusedCapture),
               "the refused duplicate notification is captured");
    }

    const ObjectHandle only[] = {child};
    WarnOutlinerCommand(OutlinerActions::Select(Target(), only), "select the self-test child");
    WarnOutlinerFailure(world->DestroyActor(unsaved.Value()), "remove the self-test actor");
    ScheduleRebuild(false);
    FlushRebuild();
    expect(model_.ItemCount() == itemsBefore, "the unsaved self-test actor is gone");
    return passed;
}

bool OutlinerView::CheckFolderDuplicate(const Guid& outer, const Guid& inner, ObjectHandle parent,
                                        ObjectHandle child,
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
    const uint32 source = model_.FindByFolder(outer);
    if (!expect(document != nullptr && source != OutlinerNoItem &&
                    model_.FindByFolder(inner) != OutlinerNoItem,
                "the self-test folders exist before the duplicate checks")) {
        return false;
    }

    const auto folderCount = [this]() noexcept { return model_.Folders().Folders().Size(); };
    const auto folderAt = [this](ObjectHandle actor) noexcept {
        const uint32 index = model_.FindByActor(actor);
        return index != OutlinerNoItem ? model_.Item(index).parent : OutlinerNoItem;
    };
    const usize foldersBefore = folderCount();
    const uint32 actorsBefore = model_.CountActors().total;

    // 폴더만 고르면 빈 폴더 하나다. 문서 선택을 비운 것도 기록이라 그 뒤부터 센다.
    SelectOnlyRow(model_.Item(source).key);
    const usize undoBefore = document->History().UndoCount();
    expect(CanDuplicateSelection(), "a selected folder can be duplicated");
    DuplicateSelection();
    FlushRebuild();
    const uint32 copy = OnlySelectedFolder();
    expect(copy != OutlinerNoItem && model_.Item(copy).folder != outer &&
               model_.Item(copy).label.View() == "Props1" && model_.ChildCount(copy) == 0 &&
               folderCount() == foldersBefore + 1 && model_.CountActors().total == actorsBefore &&
               document->Selection().Count() == 0 &&
               document->History().UndoCount() == undoBefore + 1 &&
               document->History().NextUndoTitle() == ActorFolders::DuplicateTitle,
           "Duplicate copies the selected folder without its contents and selects the copy");
    Step(true);
    FlushRebuild();
    expect(folderCount() == foldersBefore, "undo removes the duplicated folder");

    // 검색에 걸러진 것도 복제한다.
    WarnOutlinerFailure(search_->SetText("Props"), "search for the self-test folder");
    ApplyFilter("Props");
    SelectOnlyRow(model_.Item(model_.FindByFolder(outer)).key);
    DuplicateFolderHierarchy();
    FlushRebuild();
    WarnOutlinerFailure(search_->SetText({}), "clear the search");
    ApplyFilter({});
    FlushRebuild();
    const Span<const ObjectHandle> copies = document->Selection().Elements();
    if (expect(copies.Size() == 2 && folderCount() == foldersBefore + 2 &&
                   model_.CountActors().total == actorsBefore + 2 &&
                   document->History().UndoCount() == undoBefore + 1 &&
                   document->History().NextUndoTitle() ==
                       OutlinerFolderActions::DuplicateHierarchyTitle,
               "Duplicate Hierarchy copies the folders and actors in one step")) {
        // 사본의 차례는 모델의 차례라 폴더로 가린다. 하나는 새 바깥 폴더, 하나는 새 안쪽 폴더다.
        const uint32 first = folderAt(copies[0]);
        const uint32 second = folderAt(copies[1]);
        const bool nested =
            first != OutlinerNoItem && second != OutlinerNoItem &&
            (model_.Item(first).parent == second || model_.Item(second).parent == first);
        const uint32 newOuter = nested && model_.Item(first).parent == second ? second : first;
        expect(nested && model_.Item(newOuter).folder != outer &&
                   model_.Item(newOuter).label.View() == "Props1" &&
                   tree_->IsSelected(model_.Item(newOuter).key) &&
                   !tree_->IsSelected(model_.Item(model_.FindByFolder(outer)).key),
               "the copies are inside the new folders and the new folder is selected");
        expect(folderAt(parent) == model_.FindByFolder(outer) &&
                   folderAt(child) == model_.FindByFolder(inner),
               "the source actors stay in their folders");
        expect(tree_->IsExpanded(model_.Item(newOuter).key),
               "the new folder stays expanded after the search is cleared");
    }

    expect(context.capture.Execute(FolderDuplicateCapture), "the duplicated folders are captured");
    Step(true);
    FlushRebuild();
    expect(folderCount() == foldersBefore && model_.CountActors().total == actorsBefore &&
               document->History().UndoCount() == undoBefore,
           "undo removes the duplicated folders and actors");

    // 폴더와 그 안의 Actor를 함께 고르면 사본이 새 폴더에 든다.
    const ObjectHandle inside[] = {parent};
    WarnOutlinerCommand(OutlinerActions::Select(Target(), inside), "select the self-test parent");
    FlushRebuild();
    syncingSelection_ = true;
    WarnOutlinerFailure(tree_->SetItemSelection(model_.Item(model_.FindByFolder(outer)).key, true),
                        "add the self-test folder to the selection");
    syncingSelection_ = false;
    RememberOwnSelection();
    const usize undoMixed = document->History().UndoCount();
    DuplicateSelection();
    FlushRebuild();
    const uint32 mixedFolder = document->Selection().Count() == 1
                                   ? folderAt(document->Selection().Elements()[0])
                                   : OutlinerNoItem;
    expect(mixedFolder != OutlinerNoItem && model_.IsFolder(mixedFolder) &&
               model_.Item(mixedFolder).folder != outer &&
               tree_->IsSelected(model_.Item(mixedFolder).key) &&
               !document->Selection().Contains(parent) && folderCount() == foldersBefore + 1 &&
               document->History().UndoCount() == undoMixed + 1 &&
               document->History().NextUndoTitle() == WorldCommands::DuplicateActorsTitle,
           "Duplicate puts the copy of the actor in the copy of its selected folder");
    Step(true);
    FlushRebuild();
    expect(folderCount() == foldersBefore, "undo removes the mixed duplicate");
    const ObjectHandle only[] = {child};
    WarnOutlinerCommand(OutlinerActions::Select(Target(), only), "select the self-test child");
    FlushRebuild();
    return passed;
}

} // namespace rocks::editor
