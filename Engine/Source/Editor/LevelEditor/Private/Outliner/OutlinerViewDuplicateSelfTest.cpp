#include "OutlinerView.h"

#include "OutlinerViewWarnings.h"

#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Lists/TreeView.h>

// Outliner 폴더 복제 self-test다(Docs/Design/RocksStrata/61-DuplicateCommand.ko.md 61.8절): 폴더만
// 고른 Duplicate는 빈 폴더를 만들어 고르고, 검색 중의 Duplicate Hierarchy는 걸러진 것까지 복제하며,
// 되돌리기 하나로 처음으로 돌아온다.
namespace rocks::editor {

namespace {

// 폴더를 안의 것과 함께 복제한 트리다(직접 화면 확인).
constexpr StringView FolderDuplicateCapture = "OutlinerFolderDuplicate.ppm";

} // namespace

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
    const usize undoBefore = document->History().UndoCount();
    const usize foldersBefore = folderCount();
    const uint32 actorsBefore = model_.CountActors().total;

    // 폴더만 고르면 빈 폴더 하나다.
    SelectOnlyRow(model_.Item(source).key);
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
    }

    expect(context.capture.Execute(FolderDuplicateCapture), "the duplicated folders are captured");
    Step(true);
    FlushRebuild();
    expect(folderCount() == foldersBefore && model_.CountActors().total == actorsBefore &&
               document->History().UndoCount() == undoBefore,
           "undo removes the duplicated folders and actors");
    const ObjectHandle only[] = {child};
    WarnOutlinerCommand(OutlinerActions::Select(Target(), only), "select the self-test child");
    FlushRebuild();
    return passed;
}

} // namespace rocks::editor
