#include "AssetBrowserView.h"

#include "../Actions/AssetAdvancedCopyPlan.h"
#include "../Actions/AssetBrowserActions.h"
#include "../AssetBrowserGamePath.h"
#include "../AssetBrowserLog.h"
#include "AssetAdvancedCopyReport.h"
#include "AssetBrowserAssetRow.h"
#include "AssetBrowserDialogPrompter.h"
#include "AssetBrowserMenuProbe.h"

#include <AssetDatabase/AssetAliasTable.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetDatabase/ProjectLayout.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <Input/InputEvent.h>
#include <Platform/File.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <ToolElements/Dialogs/CustomDialog.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Popups/MenuAnchor.h>

// Asset Browser 에셋 기본 조작 self-check다(Docs/Design/RocksStrata 36장 36.3절 22 PA1e): 끌어
// 놓기(Move Here·Copy Here·Advanced Copy Here — 36.3절 23)·이름 바꾸기·복제·삭제·되돌리기·다시
// 하기를 사람이 쓰는 길(끌기 → 놓을 곳 → 메뉴 행, chord, 이름 편집기 키, 대화상자 단추)로 부르고
// 디스크·색인·화면을 함께 본다. 끝에 검사가 만든 폴더를 폴더 Delete 흐름으로 지운다.
namespace rocks::editor {

namespace {

// 검사가 만드는 폴더 둘과 이름 바꾸기 새 이름이다(36.3절 22).
constexpr StringView BasicCheckFolderA = "A";
constexpr StringView BasicCheckFolderB = "B";
constexpr StringView BasicCheckRenamedName = "SelfTestRockRenamed";
// 검사가 쓰는 에셋(임포트 검사가 만든 것 — 33.12절)의 이름이다.
constexpr StringView BasicCheckAssetName = "SelfTestRock";
// 복제가 붙이는 첫 번호다(22.3절 복제 이름 규칙 — `<이름>1`).
constexpr StringView BasicCheckDuplicateSuffix = "1";
// 끌어 놓기 메뉴 글이다(그린 머리는 대문자 — 대소문자 무시 비교).
constexpr StringView BasicCheckHeadingPrefix = "Move/Copy to ";
constexpr StringView BasicCheckMoveRow = "Move Here";
constexpr StringView BasicCheckCopyRow = "Copy Here";
constexpr StringView BasicCheckAdvancedCopyRow = "Advanced Copy Here";
// Advanced Copy 보고의 OK 단추 번호와 캡처 파일 이름이다.
constexpr usize BasicCheckAdvancedCopyOkButton = 0;
constexpr usize BasicCheckAdvancedCopyCancelButton = 1;
constexpr StringView BasicCheckAdvancedCopyCapture = "AssetAdvancedCopyDialog.ppm";
// Advanced Copy 보고의 Find·Replace 글이다(사본 이름을 바꾼다).
constexpr StringView BasicCheckAdvancedFind = "selftestrock";
constexpr StringView BasicCheckAdvancedReplace = "SelfTestRockAdv";
// 놓는 자리(본체 좌표)다.
constexpr Vec2 BasicCheckDropOffset{80.0f, 120.0f};
// 삭제 확인의 Delete 단추·폴더 삭제 물음의 Yes 단추 번호다(첫 단추).
constexpr usize BasicCheckConfirmButton = 0;
// 정리에서 답할 대화상자 수다(폴더 물음 하나 + 에셋 삭제 확인 하나 — 36.3절 12, 넘으면 멈춘다).
constexpr usize BasicCheckCleanUpDialogs = 2;
// 검사가 남기는 `/Game` 바로 아래 폴더다(33.12절·36.4절 검사와 이 검사 — 정리 대상).
constexpr StringView BasicCheckLeftoverFolders[] = {AssetBrowserNewFolderName, "SelfTestFolder",
                                                    "SelfTestTreeFolder", BasicCheckFolderA,
                                                    BasicCheckFolderB};

// `/Game` 아래 경로를 조각으로 잇는다(할당 실패면 거짓).
bool BasicCheckJoin(String& out, StringView parent, StringView name) noexcept {
    return out.TryAssign(parent).IsOk() && out.TryAppend("/").IsOk() && out.TryAppend(name).IsOk();
}

} // namespace

bool AssetBrowserView::CheckBasicOperations(const PanelSelfCheckContext& context) noexcept {
    bool passed = true;
    const auto expect = [&passed](bool condition, StringView check) noexcept {
        if (!condition) {
            Log::Error(LogAssetBrowser, "Shell self-test check failed: {Check}", check);
            passed = false;
        }

        return condition;
    };

    ui::Application* application = ui::Application::Find(*this);
    const uint32 game = model_.FindFolderByPath(GameMount);
    if (!expect(actions_ && commands_ && contextMenu_ && prompter_ && application != nullptr &&
                    game != AssetBrowserNoFolder,
                "the Asset Browser actions, commands, menu, dialogs and /Game are there")) {
        return passed;
    }

    String rock(allocator_);
    String folderA(allocator_);
    String folderB(allocator_);
    String rockInA(allocator_);
    String rockInB(allocator_);
    String advancedInB(allocator_);
    String folderAInB(allocator_);
    String rockInAInB(allocator_);
    String renamed(allocator_);
    String duplicate(allocator_);
    const bool built = BasicCheckJoin(rock, GameMount, BasicCheckAssetName) &&
                       BasicCheckJoin(folderA, GameMount, BasicCheckFolderA) &&
                       BasicCheckJoin(folderB, GameMount, BasicCheckFolderB) &&
                       BasicCheckJoin(rockInA, folderA.View(), BasicCheckAssetName) &&
                       BasicCheckJoin(rockInB, folderB.View(), BasicCheckAssetName) &&
                       BasicCheckJoin(advancedInB, folderB.View(), BasicCheckAdvancedReplace) &&
                       BasicCheckJoin(folderAInB, folderB.View(), BasicCheckFolderA) &&
                       BasicCheckJoin(rockInAInB, folderAInB.View(), BasicCheckAssetName) &&
                       BasicCheckJoin(renamed, folderA.View(), BasicCheckRenamedName) &&
                       duplicate.TryAssign(rockInA.View()).IsOk() &&
                       duplicate.TryAppend(BasicCheckDuplicateSuffix).IsOk();
    if (!expect(built, "the basic operation paths are built")) {
        return passed;
    }

    // 디스크: 그 논리 경로의 패키지 파일이 있는지다(`/Game` 콘텐츠 폴더 + 상대 경로 + .rasset).
    const StringView content = session_.Layout().ContentDirectory(AssetMount::Game);
    const auto onDisk = [this, content](StringView path) noexcept {
        String file(allocator_);
        bool exists = false;
        return file.TryAssign(content).IsOk() &&
               file.TryAppend(path.SliceBytes(GameMount.ByteCount(),
                                              path.ByteCount() - GameMount.ByteCount()))
                   .IsOk() &&
               file.TryAppend(EditorPackageExtension).IsOk() &&
               platform::PhysicalFileSystem().FileExists(file.Data(), file.ByteCount(), exists) &&
               exists;
    };
    // 색인: 그 경로 항목의 id다(없으면 null).
    const auto indexed = [this](StringView path) noexcept {
        auto parsed = ParseLogicalPath(allocator_, path);
        auto found = parsed ? session_.Service().Index().FindByPath(parsed.Value())
                            : Result<const AssetIndexEntry*>::Failure(parsed.Error());
        return found ? found.Value()->id : AssetId{};
    };
    // 색인: 옛 경로 별칭이 가리키는 id다(없으면 null).
    const auto aliased = [this](StringView path) noexcept {
        auto parsed = ParseLogicalPath(allocator_, path);
        auto table = session_.Service().Aliases(AssetMount::Game);
        if (!parsed || !table) {
            return AssetId{};
        }

        const usize at = table.Value()->Find(parsed.Value().Key());
        return at != AssetAliasNone ? table.Value()->At(at).asset : AssetId{};
    };
    // 화면: 지금 폴더 보기 원본 줄에 그 경로가 있는지다.
    const auto listed = [this](StringView path) noexcept {
        const uint64 key = model_.FindViewKeyByPath(path);
        for (const uint64 shown : shown_) {
            if (key != 0 && shown == key) {
                return true;
            }
        }

        return false;
    };
    // 화면: 폴더 트리 부모 아래에 그 폴더 행이 있는지다.
    const auto inTree = [this](StringView path) noexcept {
        const uint32 folder = model_.FindFolderByPath(path);
        if (folder == AssetBrowserNoFolder) {
            return false;
        }

        const uint32 parent = model_.Folder(folder)->parent;
        const uint64 parentKey = parent == AssetBrowserNoFolder ? AssetBrowserAllViewKey
                                                                : model_.Folder(parent)->viewKey;
        for (uint32 i = 0; i < FolderChildCount(parentKey); ++i) {
            if (FolderChildKey(parentKey, i) == model_.Folder(folder)->viewKey) {
                return true;
            }
        }

        return false;
    };
    // 고른 것 하나의 논리 경로다(하나가 아니면 빈 값).
    const auto selectedPath = [this]() noexcept {
        const Span<const uint64> keys = AssetView()->SelectedKeys();
        return keys.Size() == 1 ? PathOfKey(keys[0]) : StringView();
    };
    // 지금 보기에서 path 하나만 고른다.
    const auto selectOnly = [this](StringView path) noexcept {
        const uint64 key = model_.FindViewKeyByPath(path);
        ui::ListView* view = AssetView();
        view->ClearSelection();
        return key != 0 && view->SetItemSelection(key, true).IsOk();
    };
    // 범위 목록에 그 명령의 지금 chord를 Process한다(26장 STD88).
    const auto chord = [this](Guid command) noexcept {
        const bool ran = commands_->Process(ShortcutOf(command), false);
        RebuildIfStale();
        return ran;
    };
    // 초점 받은 이름 편집기에 키를 보낸다(창 입력과 같은 길). 글은 ASCII다(byte 하나가 글자 하나 —
    // BasicCheckRenamedName).
    const auto typeText = [application](StringView text) noexcept {
        const uint32 user = application->LastInputUser();
        for (usize i = 0; i < text.ByteCount(); ++i) {
            const auto routed =
                application->RouteKey(user, input::InputEvent::Text(static_cast<uint32>(
                                                static_cast<unsigned char>(text.Data()[i]))));
            if (!routed || !routed.Value()) {
                return false;
            }
        }

        return true;
    };
    const auto pressKey = [application](input::Key key) noexcept {
        const uint32 user = application->LastInputUser();
        const auto down = application->RouteKey(user, input::InputEvent::KeyDown(key));
        (void)application->RouteKey(user, input::InputEvent::KeyUp(key));
        return down && down.Value();
    };
    // 이름 편집 중인 그 경로 행의 편집기다(배치 끝 대기 동작을 마친 뒤 — 없으면 null).
    const auto editorOf = [this](StringView path) noexcept {
        ArrangePendingForSelfTest();
        AssetBrowserAssetRow* row = AssetRowFor(model_.FindViewKeyByPath(path));
        ui::InlineEditableText* editor = row != nullptr ? row->NameEditor() : nullptr;
        return editor != nullptr && editor->IsInEditMode() ? editor : nullptr;
    };
    // 그 경로를 끌어 target 폴더에 놓는다: 판정 Accept·놓기 처리·메뉴 열림이다.
    const auto dragDrop = [this](StringView path, uint32 target) noexcept {
        const uint64 key = model_.FindViewKeyByPath(path);
        ui::ListView* view = AssetView();
        view->ClearSelection();
        if (key == 0 || target == AssetBrowserNoFolder || !view->SetItemSelection(key, true)) {
            return false;
        }

        const ui::PointerReply drag = BeginAssetDrag(key, {});
        if (!drag.handled || !drag.beginDrag) {
            return false;
        }

        ui::PointerEvent pointer{};
        pointer.position = GetGeometry().render.Apply(BasicCheckDropOffset);
        const ui::DragEvent event{.pointer = pointer, .modifiers = {}, .operation = drag.beginDrag};
        const uint64 targetKey = model_.Folder(target)->viewKey;
        return DragOverFolder(targetKey, event) == ui::DragOverReply::Accept &&
               DropOnFolder(targetKey, event) && dropMenu_ && contextMenu_->IsOpen();
    };
    // 열린 끌어 놓기 메뉴의 머리·행을 보고 press 행을 누른다(메뉴가 닫히고 동작이 돈다 — 동작의
    // 결과는 부르는 쪽이 디스크·색인·화면으로 본다). idle이면 누른 뒤 동작이 끝났어야 하고, 아니면
    // 대화상자를 연 채 진행 중이어야 한다(Advanced Copy 보고).
    const auto pressDropRow = [this](StringView folderName, bool moveRow, bool copyRow,
                                     StringView press, bool idle = true) noexcept {
        Array<AssetBrowserMenuProbeItem> items(allocator_);
        String heading(allocator_);
        if (!CollectAssetBrowserMenuProbe(contextMenu_->MenuContent(), items) ||
            !heading.TryAssign(BasicCheckHeadingPrefix).IsOk() ||
            !heading.TryAppend(folderName).IsOk()) {
            contextMenu_->Close();
            return false;
        }

        bool headingSeen = false;
        bool moveSeen = false;
        bool copySeen = false;
        bool advancedSeen = false;
        ui::MenuRow* chosen = nullptr;
        for (const AssetBrowserMenuProbeItem& item : items) {
            headingSeen =
                headingSeen || (item.heading && EqualsIgnoringAsciiCase(item.text, heading.View()));
            moveSeen = moveSeen || (!item.heading && item.text == BasicCheckMoveRow);
            copySeen = copySeen || (!item.heading && item.text == BasicCheckCopyRow);
            advancedSeen =
                advancedSeen || (!item.heading && item.text == BasicCheckAdvancedCopyRow);
            if (!item.heading && item.text == press) {
                chosen = item.row;
            }
        }

        // Advanced Copy Here는 Copy Here와 같은 때 보인다(36.3절 23).
        if (!headingSeen || moveSeen != moveRow || copySeen != copyRow || advancedSeen != copyRow ||
            chosen == nullptr) {
            for (const AssetBrowserMenuProbeItem& item : items) {
                Log::Info(LogAssetBrowser, "Drop menu item: '{Text}' (heading {Heading})",
                          item.text, item.heading);
            }

            contextMenu_->Close();
            return false;
        }

        chosen->Invoke();
        RebuildIfStale();
        return idle == !actions_->IsBusy();
    };

    // 차례 시작: `SelfTestRock`과 폴더 `A`·`B`다(폴더 만들기는 33.12절 검사가 본다 — 여기는 준비).
    const bool prepared =
        session_.AddFolder(folderA.View()).IsOk() && session_.AddFolder(folderB.View()).IsOk();
    RebuildIfStale();
    Navigate(game, true);
    const AssetId id = indexed(rock.View());
    const uint32 a = model_.FindFolderByPath(folderA.View());
    const uint32 b = model_.FindFolderByPath(folderB.View());
    if (!expect(prepared && !id.IsNull() && onDisk(rock.View()) && listed(rock.View()) &&
                    a != AssetBrowserNoFolder && b != AssetBrowserNoFolder &&
                    inTree(folderA.View()) && inTree(folderB.View()),
                "the basic operation check starts with /Game/SelfTestRock and folders A and B")) {
        return passed;
    }

    // 1. 에셋을 A에 끌어 Move Here: 옛 자리 없음·A에 같은 id·옛 경로 별칭. Undo·Redo.
    expect(dragDrop(rock.View(), a), "dragging the asset onto folder A opens the drop menu");
    expect(pressDropRow(BasicCheckFolderA, true, true, BasicCheckMoveRow),
           "the drop menu on A shows Move Here and Copy Here and Move Here is pressed");
    expect(!onDisk(rock.View()) && onDisk(rockInA.View()) && indexed(rockInA.View()) == id &&
               indexed(rock.View()).IsNull() && aliased(rock.View()) == id && !listed(rock.View()),
           "Move Here moves the asset file and index entry to A and keeps the old path alias");
    expect(chord(GenericUndoCommand) && onDisk(rock.View()) && !onDisk(rockInA.View()) &&
               indexed(rock.View()) == id && indexed(rockInA.View()).IsNull() &&
               listed(rock.View()) && selectedPath() == rock.View(),
           "Undo moves the asset back and selects it");
    expect(chord(GenericRedoCommand) && !onDisk(rock.View()) && onDisk(rockInA.View()) &&
               indexed(rockInA.View()) == id && !listed(rock.View()),
           "Redo moves the asset to A again");

    // 2. A의 에셋을 B에 끌어 Copy Here: 둘 다 있고 사본은 다른 id다. Undo는 사본만 지운다.
    Navigate(model_.FindFolderByPath(folderA.View()), true);
    expect(listed(rockInA.View()), "folder A lists the moved asset");
    expect(dragDrop(rockInA.View(), model_.FindFolderByPath(folderB.View())),
           "dragging the asset onto folder B opens the drop menu");
    expect(pressDropRow(BasicCheckFolderB, true, true, BasicCheckCopyRow),
           "Copy Here is pressed in the drop menu on B");
    const AssetId copied = indexed(rockInB.View());
    expect(onDisk(rockInA.View()) && onDisk(rockInB.View()) && !copied.IsNull() &&
               !(copied == id) && indexed(rockInA.View()) == id && listed(rockInA.View()),
           "Copy Here keeps the source and writes a copy with a new id in B");
    expect(chord(GenericUndoCommand) && !onDisk(rockInB.View()) &&
               indexed(rockInB.View()).IsNull() && onDisk(rockInA.View()),
           "Undo removes only the copy");

    // 2b. A의 에셋을 B에 끌어 Advanced Copy Here(36.3절 23·36.4절): 저장 물음(바뀐 것 없음) 뒤
    // 보고 대화상자가 열리고 바쁘다. 맨 위 행은 끈 에셋 하나(켜짐, Relative Destination "."), 의존
    // 행은 꺼짐. 행을 끄면 OK가 꺼지고, Cancel이면 아무것도 쓰지 않는다. 다시 열어 Generate
    // Dependencies를 껐다 켜도 맨 위 행은 켜진 채다. Find/Replace로 이름을 바꾸고 캡처한 뒤 OK면
    // B에 바꾼 이름의 새 id 사본(보기는 A라 고르지 않음), Undo·Redo(같은 id)·Undo.
    const auto openAdvancedCopy = [&](StringView what) noexcept -> AssetAdvancedCopyReport* {
        expect(dragDrop(rockInA.View(), model_.FindFolderByPath(folderB.View())),
               "dragging the asset onto folder B opens the drop menu again");
        expect(pressDropRow(BasicCheckFolderB, true, true, BasicCheckAdvancedCopyRow, false), what);
        AssetAdvancedCopyReport* opened = prompter_->OpenAdvancedCopyReport();
        return opened != nullptr && prompter_->OpenDialog() != nullptr ? opened : nullptr;
    };
    const auto onlyRootChecked = [](const AssetAdvancedCopyReport& shown,
                                    StringView source) noexcept {
        const AssetAdvancedCopyPlan& plan = shown.Plan();
        if (plan.Roots().Size() != 1 || plan.Row(plan.Roots()[0]).source.View() != source) {
            return false;
        }

        for (usize at = 0; at < plan.RowCount(); ++at) {
            if (plan.Row(at).checked != (at == plan.Roots()[0])) {
                return false;
            }
        }

        return true;
    };

    AssetAdvancedCopyReport* report = openAdvancedCopy(
        "Advanced Copy Here is pressed and keeps the Asset Browser busy with its report");
    String shownDirectory(allocator_);
    expect(report != nullptr && onlyRootChecked(*report, rockInA.View()) &&
               report->DestinationShown(report->Plan().Roots()[0], shownDirectory).IsOk() &&
               shownDirectory.View() == ".",
           "the Advanced Copy report lists the dragged asset checked with destination '.'");
    if (report != nullptr) {
        ui::CustomDialog* reportDialog = prompter_->OpenDialog();
        const uint32 root = report->Plan().Roots()[0];
        report->SetRowChecked(root, false, true);
        expect(reportDialog->PressButton(BasicCheckAdvancedCopyOkButton).Error() ==
                   ErrorCode::NotReady,
               "OK is disabled while no asset is checked");
        report->SetRowChecked(root, true, false);
        expect(reportDialog->PressButton(BasicCheckAdvancedCopyCancelButton).IsOk(),
               "Cancel is pressed in the Advanced Copy report");
    }

    RebuildIfStale();
    expect(!actions_->IsBusy() && prompter_->OpenAdvancedCopyReport() == nullptr &&
               !onDisk(rockInB.View()) && indexed(rockInB.View()).IsNull(),
           "Cancel in the Advanced Copy report writes nothing and ends the action");

    report = openAdvancedCopy("Advanced Copy Here opens the report again");
    if (expect(report != nullptr, "the Advanced Copy report is open again")) {
        expect(
            report->SetGenerateDependencies(false).IsOk() &&
                onlyRootChecked(*report, rockInA.View()) &&
                !report->Plan().GeneratesDependencies() &&
                report->SetGenerateDependencies(true).IsOk() &&
                onlyRootChecked(*report, rockInA.View()) && report->Plan().GeneratesDependencies(),
            "Generate Dependencies to Copy rebuilds the list and keeps the dragged asset checked");
        // Find/Replace(대소문자 무시)는 상대 대상 전체에 든다 — 이름만 바뀌어 열은 "."이다.
        String replacedShown(allocator_);
        expect(report->SetFindReplace(BasicCheckAdvancedFind, BasicCheckAdvancedReplace).IsOk() &&
                   report->FindText() == BasicCheckAdvancedFind &&
                   report->ReplaceText() == BasicCheckAdvancedReplace &&
                   report->DestinationShown(report->Plan().Roots()[0], replacedShown).IsOk() &&
                   replacedShown.View() == ".",
               "Find and Replace in the Advanced Copy report keep the destination folder '.'");
        if (context.captureModal.IsBound()) {
            expect(context.captureModal.Execute(BasicCheckAdvancedCopyCapture),
                   "the Advanced Copy report is captured");
        }

        expect(prompter_->OpenDialog()->PressButton(BasicCheckAdvancedCopyOkButton).IsOk(),
               "OK is pressed in the Advanced Copy report");
    }

    RebuildIfStale();
    const AssetId advanced = indexed(advancedInB.View());
    expect(!actions_->IsBusy() && onDisk(rockInA.View()) && onDisk(advancedInB.View()) &&
               !onDisk(rockInB.View()) && !advanced.IsNull() && !(advanced == id) &&
               indexed(rockInA.View()) == id && listed(rockInA.View()) &&
               !listed(advancedInB.View()),
           "Advanced Copy writes a renamed copy with a new id in B (not selected — folder A is "
           "shown)");
    expect(chord(GenericUndoCommand) && !onDisk(advancedInB.View()) &&
               indexed(advancedInB.View()).IsNull() && onDisk(rockInA.View()),
           "Undo removes only the advanced copy");
    expect(chord(GenericRedoCommand) && onDisk(advancedInB.View()) &&
               indexed(advancedInB.View()) == advanced,
           "Redo brings the advanced copy back with the same id");
    expect(chord(GenericUndoCommand) && !onDisk(advancedInB.View()) &&
               indexed(advancedInB.View()).IsNull(),
           "Undo removes the advanced copy again");

    // 3. 지금 폴더(A)에 놓기: Copy Here만 — 고유 이름 사본, Undo.
    const usize shownBefore = shown_.Size();
    expect(dragDrop(rockInA.View(), model_.FindFolderByPath(folderA.View())),
           "dragging the asset onto its own folder opens the drop menu");
    expect(pressDropRow(BasicCheckFolderA, false, true, BasicCheckCopyRow),
           "the drop menu on the asset's own folder shows only Copy Here");
    String sameFolderCopy(allocator_);
    expect(sameFolderCopy.TryAssign(selectedPath()).IsOk() && !sameFolderCopy.IsEmpty() &&
               sameFolderCopy.View() != rockInA.View() &&
               sameFolderCopy.View().StartsWith(rockInA.View()) && onDisk(sameFolderCopy.View()) &&
               !indexed(sameFolderCopy.View()).IsNull() &&
               !(indexed(sameFolderCopy.View()) == id) && shown_.Size() == shownBefore + 1,
           "Copy Here into the same folder writes a uniquely named copy and selects it");
    expect(chord(GenericUndoCommand) && !sameFolderCopy.IsEmpty() &&
               !onDisk(sameFolderCopy.View()) && indexed(sameFolderCopy.View()).IsNull() &&
               shown_.Size() == shownBefore,
           "Undo removes the same-folder copy");

    // 4. 폴더 A를 B에 끌어 Move Here → B/A 아래 에셋, Undo.
    Navigate(model_.FindFolderByPath(GameMount), true);
    expect(dragDrop(folderA.View(), model_.FindFolderByPath(folderB.View())),
           "dragging folder A onto folder B opens the drop menu");
    expect(pressDropRow(BasicCheckFolderB, true, true, BasicCheckMoveRow),
           "Move Here is pressed for folder A");
    expect(onDisk(rockInAInB.View()) && !onDisk(rockInA.View()) &&
               indexed(rockInAInB.View()) == id && inTree(folderAInB.View()) &&
               !inTree(folderA.View()) && !listed(folderA.View()),
           "Move Here moves folder A with its asset below B");
    expect(chord(GenericUndoCommand) && onDisk(rockInA.View()) && !onDisk(rockInAInB.View()) &&
               indexed(rockInA.View()) == id && inTree(folderA.View()) && listed(folderA.View()) &&
               selectedPath() == folderA.View(),
           "Undo moves folder A back and selects it");

    // 5. 이름 바꾸기(F2 → 글 → Enter): 새 이름 파일·옛 이름 별칭, Undo.
    Navigate(model_.FindFolderByPath(folderA.View()), true);
    // F2·Delete가 고른 에셋을 보게 한다(마지막 누름이 트리면 폴더를 본다 — 끝에 되돌린다).
    const bool pointerInTree = pointerInTree_;
    pointerInTree_ = false;
    expect(selectOnly(rockInA.View()) && chord(GenericRenameCommand),
           "the Rename chord starts renaming the selected asset");
    expect(editorOf(rockInA.View()) != nullptr && typeText(BasicCheckRenamedName) &&
               pressKey(input::Key::Enter),
           "the name editor takes the typed name and Enter");
    RebuildIfStale();
    expect(onDisk(renamed.View()) && !onDisk(rockInA.View()) && indexed(renamed.View()) == id &&
               aliased(rockInA.View()) == id && listed(renamed.View()) && !listed(rockInA.View()) &&
               selectedPath() == renamed.View(),
           "Enter renames the asset file and index entry, keeps the old path alias and selects it");
    expect(chord(GenericUndoCommand) && onDisk(rockInA.View()) && !onDisk(renamed.View()) &&
               indexed(rockInA.View()) == id && indexed(renamed.View()).IsNull() &&
               listed(rockInA.View()) && selectedPath() == rockInA.View(),
           "Undo restores the old name and selects it");

    // 6. 복제(Ctrl+D): `<이름>1`이 생기고 이름 편집 중, Esc → 이름 그대로 남음, Undo → 없음.
    expect(selectOnly(rockInA.View()) && chord(GenericDuplicateCommand),
           "the Duplicate chord duplicates the selected asset");
    ui::InlineEditableText* duplicateEditor = editorOf(duplicate.View());
    expect(onDisk(duplicate.View()) && selectedPath() == duplicate.View() &&
               duplicateEditor != nullptr,
           "Duplicate writes <name>1, selects it and starts naming it");
    expect(duplicateEditor != nullptr && pressKey(input::Key::Escape),
           "Escape reaches the duplicate name editor");
    RebuildIfStale();
    expect(editorOf(duplicate.View()) == nullptr, "Escape ends naming the duplicate");
    expect(onDisk(duplicate.View()) && listed(duplicate.View()) &&
               !indexed(duplicate.View()).IsNull(),
           "the duplicate keeps its name after Escape");
    expect(chord(GenericUndoCommand) && !onDisk(duplicate.View()) &&
               indexed(duplicate.View()).IsNull() && !listed(duplicate.View()),
           "Undo removes the duplicate");

    // 7. 삭제(Delete → 확인 Delete): 파일이 휴지통으로, 보기에서 사라짐, Undo → 되살아남.
    // 휴지통은 이 실행 휴지통의 `<id>.rasset`이 삭제로 생기고 Undo로 빠지는지로 본다(22.6절 —
    // AssetService::DeleteToTrash 이름 규칙).
    const auto trashed = [this, &id]() noexcept {
        auto file = TryFormat(allocator_, "{}/{}{}", session_.TrashDirectory(AssetMount::Game), id,
                              EditorPackageExtension);
        bool exists = false;
        return file &&
               platform::PhysicalFileSystem().FileExists(file.Value().Data(),
                                                         file.Value().ByteCount(), exists) &&
               exists;
    };
    expect(!trashed(), "the asset is not in the trash before Delete");
    expect(selectOnly(rockInA.View()) && chord(GenericDeleteCommand),
           "the Delete chord asks to delete the selected asset");
    ui::CustomDialog* dialog = prompter_->OpenDialog();
    expect(dialog != nullptr && dialog->PressButton(BasicCheckConfirmButton).IsOk(),
           "the delete confirmation is answered with Delete");
    RebuildIfStale();
    expect(!actions_->IsBusy() && !onDisk(rockInA.View()) && indexed(rockInA.View()).IsNull() &&
               !listed(rockInA.View()) && trashed(),
           "Delete moves the asset file to the trash and removes it from the index and view");
    expect(chord(GenericUndoCommand) && onDisk(rockInA.View()) && !trashed() &&
               indexed(rockInA.View()) == id && listed(rockInA.View()) &&
               selectedPath() == rockInA.View(),
           "Undo restores the deleted asset from the trash and selects it");
    pointerInTree_ = pointerInTree;
    // 다음 검사가 쉬는 Asset Browser에서 시작한다(실패한 단계가 동작·대화상자·메뉴를 남기지 않게).
    expect(!actions_->IsBusy() && prompter_->OpenDialog() == nullptr && !contextMenu_->IsOpen(),
           "the basic operation check leaves no action, dialog or menu open");
    Navigate(model_.FindFolderByPath(GameMount), true);
    return passed;
}

bool AssetBrowserView::CleanUpSelfTestContent() noexcept {
    bool passed = true;
    const auto expect = [&passed](bool condition, StringView check) noexcept {
        if (!condition) {
            Log::Error(LogAssetBrowser, "Shell self-test check failed: {Check}", check);
            passed = false;
        }

        return condition;
    };

    // 폴더 Delete 흐름(36.3절 12)으로 검사가 만든 폴더를 지운다(안 에셋 포함 — `A`의
    // `SelfTestRock`도 같이 간다).
    RebuildIfStale();
    const uint32 game = model_.FindFolderByPath(GameMount);
    if (!expect(actions_ && prompter_ && game != AssetBrowserNoFolder,
                "the Asset Browser actions and /Game are there for the clean-up")) {
        return passed;
    }

    Navigate(game, true);
    Array<String> paths(allocator_);
    Array<uint32> folders(allocator_);
    bool listedAll = true;
    for (const StringView name : BasicCheckLeftoverFolders) {
        String path(allocator_);
        const uint32 folder = BasicCheckJoin(path, GameMount, name)
                                  ? model_.FindFolderByPath(path.View())
                                  : AssetBrowserNoFolder;
        listedAll = listedAll && folder != AssetBrowserNoFolder &&
                    folders.TryPushBack(folder).IsOk() && paths.TryPushBack(Move(path)).IsOk();
    }

    if (!expect(listedAll, "every folder the self-test made is listed for the clean-up")) {
        return passed;
    }

    // 앞 검사가 남긴 동작·대화상자가 있으면 그 물음에 답하지 않는다(정리 물음이 아니다).
    if (!expect(CanDeleteFolders(folders.View()) && !actions_->IsBusy() &&
                    prompter_->OpenDialog() == nullptr,
                "the self-test folders can be deleted by an idle Asset Browser")) {
        return passed;
    }

    DeleteFolders(folders.View());
    usize answered = 0;
    for (ui::CustomDialog* dialog = prompter_->OpenDialog();
         dialog != nullptr && answered < BasicCheckCleanUpDialogs;
         dialog = prompter_->OpenDialog()) {
        if (!expect(dialog->PressButton(BasicCheckConfirmButton).IsOk(),
                    "the clean-up dialog is answered")) {
            break;
        }

        ++answered;
    }

    expect(answered == BasicCheckCleanUpDialogs,
           "the clean-up asks to delete the folders and then the assets in them");
    RebuildIfStale();
    const StringView content = session_.Layout().ContentDirectory(AssetMount::Game);
    for (const String& path : paths) {
        String disk(allocator_);
        bool exists = true;
        const bool checked =
            disk.TryAssign(content).IsOk() &&
            disk.TryAppend(path.View().SliceBytes(GameMount.ByteCount(),
                                                  path.View().ByteCount() - GameMount.ByteCount()))
                .IsOk() &&
            platform::PhysicalFileSystem().DirectoryExists(disk.Data(), disk.ByteCount(), exists);
        if (!expect(checked && !exists &&
                        model_.FindFolderByPath(path.View()) == AssetBrowserNoFolder,
                    "the clean-up removes the self-test folder from the disk and the view")) {
            Log::Info(LogAssetBrowser, "Self-test folder left behind: {Path}", path.View());
        }
    }

    expect(!actions_->IsBusy() && prompter_->OpenDialog() == nullptr,
           "the clean-up leaves no action or dialog open");
    return passed;
}

} // namespace rocks::editor
