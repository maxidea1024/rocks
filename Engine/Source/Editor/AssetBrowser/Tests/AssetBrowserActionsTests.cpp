#include "../../EditorBackend/Tests/EditorAssetImportTestSupport.h"
#include "../../EditorBackend/Tests/EditorAssetSessionTestSupport.h"
#include "../Private/Actions/AssetBrowserActions.h"
#include "../Private/Actions/AssetBrowserDropVerdict.h"
#include "../Private/Model/AssetBrowserModel.h"

#include <AssetDatabase/AssetImporter.h>
#include <AssetDatabase/LogicalPath.h>
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <AssetTestFixtures/EditableAssets.generated.h>
#include <AssetTestFixtures/EditableAssets.h>
#include <Core/Text/NameComponent.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <Localization/TextContext.h>
#include <Platform/File.h>
#include <Progress/ProgressHub.h>
#include <Progress/ProgressSnapshot.h>
#include <TestSupport/Test.h>

// Asset Browser 조작 흐름 시험이다(Docs/Design/RocksStrata/22-AssetBrowser.ko.md 22.5절 ST8a5b 10):
// 디스크 임시 프로젝트(시험 원본 Base·Derived·Hero·Villain·Leaf — Hero가 Base·Derived를, Villain이
// Hero를 참조)와 가짜 prompter로 이름 검사(빈 이름·'/'·같은 비교 키·대소문자만 바꾸기), 이름
// 바꾸기· 점유 실패 알림, 여러 개 복제(고를 경로·기록 하나·하나면 이름 편집), 삭제 확인
// 취소·Delete·참조되면 Force만·고른 것끼리 참조는 Delete로 지워짐(참조자 먼저 순서), 편집 버리기 한
// 번 묻기·아니오면 취소, 중간 실패에서 멈춤, undo·redo 고를 경로와 편집 버리기, 실패 갈래, 수명
// 표지가 죽은 뒤 답한 콜백 무시를 본다. 임포트 단계(23장 23.3절 5): 되돌리기 문구는 만든 패키지
// 이름("Undo Import 'Rock'"·여러 출력이면 개수), undo는 고를 것 없음, redo는 만든 패키지를 고른다.
// 임포트 흐름(23장 23.4절 세부): 이름 정리·같은 일괄 고유 이름·임포터 없는 파일 실패 줄·묶음 하나,
// 충돌 답마다(Overwrite·Replace·Keep Both·Skip·Cancel·applyToAll 갈래 규칙), Replace의 참조 거부·
// 새 임포트 실패 시 되살림, 별칭 점유는 묻지 않고 Keep Both, 편집 버리기 한 번, 재임포트. OS 끌기
// 받을 파일 수(23.5절 세부 5): 확장자 기본 임포터가 있는 경로 수. Advanced Copy(36장 36.3절 23):
// 보고 동안 바쁨·Cancel·켠 행만 Find/Replace 대상으로 복사·사본 참조 고침·기록 하나·실패 갈래.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace asset_browser_actions_tests_file {

using namespace rocks::asset_test;
using namespace rocks::asset_database_test;
using namespace rocks::editor_set_test;
using namespace rocks::editor_session_test;
using namespace rocks::import_test;
using editor::AssetBrowserActionKind;
using editor::AssetBrowserActionResult;
using editor::AssetBrowserActions;
using editor::AssetBrowserDeleteChoice;
using editor::AssetBrowserDeletePrompt;
using editor::AssetBrowserDropVerdict;
using editor::AssetBrowserFailure;
using editor::AssetBrowserFailureKind;
using editor::AssetBrowserFolderDeletePrompt;
using editor::AssetBrowserImportAnswer;
using editor::AssetBrowserImportChoice;
using editor::AssetBrowserImportConflict;
using editor::AssetBrowserImportFailureList;
using editor::AssetBrowserImportFailureReason;
using editor::AssetBrowserModel;
using editor::AssetBrowserPrompter;
using editor::AssetOperationReport;
using editor::EditorAssetSession;

namespace {

// 답을 미리 정해 두는 가짜 prompter다(defer면 콜백을 쥐고 답하지 않는다).
class FakePrompter final : public AssetBrowserPrompter {
public:
    explicit FakePrompter(Allocator& allocator) noexcept
        : lastFolderPath(allocator), referencers(allocator), failures(allocator),
          failurePaths(allocator), conflictAnswers(allocator), conflictPath(allocator),
          importReasons(allocator), importSources(allocator), importDiagnostics(allocator),
          advancedTarget(allocator) {
    }

    void ConfirmDelete(const AssetBrowserDeletePrompt& prompt,
                       DeleteCallback&& onAnswer) noexcept override {
        ++deleteAsked;
        Delegate<void()> before = Move(beforeDeleteAnswer);
        (void)before.ExecuteIfBound();
        lastCount = prompt.count;
        lastReferenced = prompt.IsReferenced();
        lastHidden = prompt.hiddenReferencers;
        lastEngine = prompt.engine;
        lastForce = prompt.RequiresForce();
        referencers.Clear();
        for (const String& path : prompt.referencers) {
            String copy(referencers.GetAllocator());
            (void)copy.TryAssign(path.View());
            (void)referencers.TryPushBack(Move(copy));
        }

        if (defer) {
            pendingDelete = Move(onAnswer);
            return;
        }

        (void)onAnswer.ExecuteIfBound(deleteChoice);
    }

    void ConfirmDiscard(usize dirtyCount, ConfirmCallback&& onAnswer) noexcept override {
        ++discardAsked;
        lastDirty = dirtyCount;
        Delegate<void()> before = Move(beforeDiscardAnswer);
        (void)before.ExecuteIfBound();
        if (defer) {
            pendingDiscard = Move(onAnswer);
            return;
        }

        (void)onAnswer.ExecuteIfBound(discardAnswer);
    }

    void ConfirmDeleteFolders(const AssetBrowserFolderDeletePrompt& prompt,
                              ConfirmCallback&& onAnswer) noexcept override {
        ++folderAsked;
        lastFolderCount = prompt.count;
        (void)lastFolderPath.TryAssign(prompt.path);
        (void)onAnswer.ExecuteIfBound(folderAnswer);
    }

    void ShowFailure(const AssetBrowserFailure& failure) noexcept override {
        (void)failures.TryPushBack(failure.kind);
        String copy(failurePaths.GetAllocator());
        (void)copy.TryAssign(failure.path);
        (void)failurePaths.TryPushBack(Move(copy));
    }

    void ResolveImportConflict(const AssetBrowserImportConflict& conflict,
                               ImportConflictCallback&& onAnswer) noexcept override {
        ++conflictAsked;
        Delegate<void()> asked = Move(onConflict);
        (void)asked.ExecuteIfBound();
        lastOverwrite = conflict.overwrite;
        lastMore = conflict.more;
        (void)conflictPath.TryAssign(conflict.path);
        // 답이 다 떨어지면 Cancel이다.
        const AssetBrowserImportAnswer answer = nextAnswer < conflictAnswers.Size()
                                                    ? conflictAnswers[nextAnswer++]
                                                    : AssetBrowserImportAnswer{};
        if (defer) {
            pendingConflict = Move(onAnswer);
            pendingAnswer = answer;
            return;
        }

        (void)onAnswer.ExecuteIfBound(answer);
    }

    // 미룬 충돌 답을 지금 준다(실제 대화상자처럼 나중에 콜백한다 — 한 번 쓰고 지운다).
    bool ReleaseConflict() noexcept {
        ImportConflictCallback callback = Move(pendingConflict);
        return callback.ExecuteIfBound(pendingAnswer);
    }

    // 미룬 편집 버리기 답을 지금 준다(한 번 쓰고 지운다).
    bool ReleaseDiscard() noexcept {
        ConfirmCallback callback = Move(pendingDiscard);
        return callback.ExecuteIfBound(discardAnswer);
    }

    void ShowImportFailures(const AssetBrowserImportFailureList& list) noexcept override {
        ++importShown;
        importHidden = list.hidden;
        importReasons.Clear();
        importSources.Clear();
        importDiagnostics.Clear();
        for (const editor::AssetBrowserImportFailure& failure : list.failures) {
            (void)importReasons.TryPushBack(failure.reason);
            (void)importDiagnostics.TryPushBack(failure.diagnostic);
            String copy(importSources.GetAllocator());
            (void)copy.TryAssign(failure.source.View());
            (void)importSources.TryPushBack(Move(copy));
        }
    }

    // 다음 충돌 답들을 정한다(앞에서부터 하나씩 쓴다).
    void Answer(std::initializer_list<AssetBrowserImportAnswer> answers) noexcept {
        conflictAnswers.Clear();
        nextAnswer = 0;
        for (const AssetBrowserImportAnswer& answer : answers) {
            (void)conflictAnswers.TryPushBack(answer);
        }
    }

    void ReviewAdvancedCopy(const editor::AssetBrowserAdvancedCopyReview& review,
                            AdvancedCopyCallback&& onAnswer) noexcept override {
        ++advancedAsked;
        advancedPlan = review.plan;
        advancedIndex = review.index;
        advancedPathCount = review.paths.Size();
        (void)advancedTarget.TryAssign(review.targetFolder);
        if (defer) {
            pendingAdvanced = Move(onAnswer);
            return;
        }

        (void)onAnswer.ExecuteIfBound(advancedOk, "", "");
    }

    // 미룬 Advanced Copy 답을 지금 준다(보고 대화상자의 OK·Cancel처럼 — 한 번 쓰고 지운다).
    bool ReleaseAdvanced(bool ok, StringView find, StringView replace) noexcept {
        AdvancedCopyCallback callback = Move(pendingAdvanced);
        return callback.ExecuteIfBound(ok, find, replace);
    }

    // 실패 줄 source 끝이 name인지다.
    bool FailedFile(usize index, StringView name) const noexcept {
        return index < importSources.Size() && importSources[index].View().EndsWith(name);
    }

    AssetBrowserDeleteChoice deleteChoice = AssetBrowserDeleteChoice::Delete;
    bool discardAnswer = true;
    // 폴더 삭제 확인 답과 마지막 물음이다.
    bool folderAnswer = true;
    usize folderAsked = 0;
    usize lastFolderCount = 0;
    String lastFolderPath;
    bool defer = false;
    usize deleteAsked = 0;
    usize discardAsked = 0;
    usize lastCount = 0;
    usize lastDirty = 0;
    usize lastHidden = 0;
    bool lastReferenced = false;
    bool lastEngine = false;
    bool lastForce = false;
    // 편집 버리기 물음에 답하기 직전에 부른다(확인 뒤 dirty가 되는 경로 — 한 번 쓰고 지운다).
    Delegate<void()> beforeDiscardAnswer;
    // 삭제 확인에 답하기 직전에 부른다(한 번 쓰고 지운다).
    Delegate<void()> beforeDeleteAnswer;
    // 충돌 물음을 받자마자 부른다(물음이 열리는 바퀴 안 — 한 번 쓰고 지운다).
    Delegate<void()> onConflict;
    Array<String> referencers;
    Array<AssetBrowserFailureKind> failures;
    Array<String> failurePaths;
    DeleteCallback pendingDelete;
    ConfirmCallback pendingDiscard;
    ImportConflictCallback pendingConflict;
    AssetBrowserImportAnswer pendingAnswer;
    Array<AssetBrowserImportAnswer> conflictAnswers;
    usize nextAnswer = 0;
    usize conflictAsked = 0;
    bool lastOverwrite = false;
    bool lastMore = false;
    String conflictPath;
    usize importShown = 0;
    usize importHidden = 0;
    Array<AssetBrowserImportFailureReason> importReasons;
    Array<String> importSources;
    Array<AssetDiagnosticCode> importDiagnostics;
    // Advanced Copy 보고 물음이다(defer가 아니면 advancedOk·빈 Find/Replace로 바로 답한다).
    bool advancedOk = false;
    usize advancedAsked = 0;
    editor::AssetAdvancedCopyPlan* advancedPlan = nullptr;
    const AssetIndex* advancedIndex = nullptr;
    usize advancedPathCount = 0;
    String advancedTarget;
    AdvancedCopyCallback pendingAdvanced;
};

// /Engine 삭제 시험 패키지 id다.
constexpr uint64 ActionsEngineProbeId = 2981;
// 폴더 삭제 시험의 저장하지 않은 새 패키지 id다.
constexpr uint64 ActionsPendingFolderId = 2982;
// 끌어 놓기 시험의 /Engine 패키지 id다.
constexpr uint64 ActionsCopyProbeId = 2983;
// 폴더 복사 시험의 저장하지 않은 새 패키지 id다.
constexpr uint64 ActionsCopyFreshId = 2984;

// 디스크 디렉터리가 있는지다.
bool FolderOnDisk(StringView path) noexcept {
    bool exists = false;
    return platform::PhysicalFileSystem().DirectoryExists(path.Data(), path.ByteCount(), exists) &&
           exists;
}

// 문구를 원문 문맥으로 해석해 기대 문자열과 비교한다.
bool ShowsAs(const Text& text, StringView expected) noexcept {
    SourceTextContextProvider source;
    auto shown = ResolveText(text, source.Acquire());
    return shown && shown.Value().value.View() == expected;
}

// 끝난 동작 결과를 담는다.
struct DoneProbe {
    explicit DoneProbe(Allocator& allocator) noexcept : select(allocator) {
    }

    AssetBrowserActions::DoneCallback Callback() noexcept {
        return AssetBrowserActions::DoneCallback::CreateRaw(this, &DoneProbe::OnDone);
    }

    void OnDone(const AssetBrowserActionResult& result) noexcept {
        ++calls;
        changed = result.changed;
        renameFirst = result.renameFirst;
        select.Clear();
        for (const String& path : result.select) {
            String copy(select.GetAllocator());
            (void)copy.TryAssign(path.View());
            (void)select.TryPushBack(Move(copy));
        }
    }

    bool Selected(usize index, StringView path) const noexcept {
        return index < select.Size() && select[index].View() == path;
    }

    usize calls = 0;
    bool changed = false;
    bool renameFirst = false;
    Array<String> select;
};

// 시험 원본 다섯으로 연 장면과 흐름이다.
struct ActionsScene {
    ActionsScene(AssetEnv& env, const char* projectTag, const char* engineTag) noexcept
        : sources(env.allocator), scene(env, projectTag, engineTag), prompter(env.allocator),
          actions(env.allocator, scene.session, prompter), done(env.allocator) {
        ready = MakeSources(env, sources) && scene.Prepare(env, &sources) && scene.Open(env);
    }

    Sources sources;
    SessionScene scene;
    FakePrompter prompter;
    AssetBrowserActions actions;
    DoneProbe done;
    bool ready = false;
};

// 시험 임포터 표로 연 장면과 흐름이다(withSources면 시험 원본 다섯도 둔다).
struct ImportActionsScene {
    ImportActionsScene(AssetEnv& env, const char* projectTag, const char* engineTag,
                       bool withSources) noexcept
        : sources(env.allocator), made(!withSources || MakeSources(env, sources)),
          fixture(env, projectTag, engineTag, true, false, withSources ? &sources : nullptr),
          prompter(env.allocator), actions(env.allocator, fixture.scene.session, prompter),
          done(env.allocator) {
        ready = made && fixture.ready;
    }

    // SourceArt/name에 text를 쓰고 그 절대 경로를 path에 둔다(path가 이미 있으면 그대로 — 앞서
    // 만든 StringView 배열이 계속 가리키게).
    bool Put(StringView name, StringView text, String& path) noexcept {
        if (path.IsEmpty()) {
            path = fixture.SourcePath(name);
        }

        return fixture.PutSource(name, text);
    }

    AssetId IdAt(StringView path) noexcept {
        const AssetIndexEntry* entry = fixture.scene.Entry(path);
        return entry == nullptr ? AssetId{} : entry->id;
    }

    Sources sources;
    bool made;
    editor_import_test::ImportSessionScene fixture;
    FakePrompter prompter;
    AssetBrowserActions actions;
    DoneProbe done;
    bool ready = false;
};

// 시험 동안 진행 hub를 켜고 사건을 당긴다(23.9절 ST8c5 — 셸이 켜는 hub와 같다).
struct ImportProgressHub {
    explicit ImportProgressHub(Allocator& allocator) noexcept : snapshot(allocator) {
        initialized = ProgressHub::Get().Initialize(allocator, {}).IsOk();
        ready = initialized && Pull();
    }

    ~ImportProgressHub() noexcept {
        if (initialized) {
            ProgressHub::Get().Shutdown();
        }
    }

    ImportProgressHub(const ImportProgressHub&) = delete;
    ImportProgressHub& operator=(const ImportProgressHub&) = delete;

    // 앞서 당긴 뒤의 사건과 살아 있는 작업을 당긴다.
    bool Pull() noexcept {
        return ProgressHub::Get().Snapshot(snapshot, cursor).IsOk();
    }

    // 최상위 Blocking 작업(진행 창)의 사건 수다(임포터의 하위 작업과 섞지 않는다 — End는 그런
    // Begin과 같은 id만).
    usize Count(ProgressEventKind kind) const noexcept {
        usize count = 0;
        for (const ProgressEvent& event : snapshot.events) {
            if (event.kind != kind) {
                continue;
            }

            for (const ProgressEvent& begin : snapshot.events) {
                if (begin.kind == ProgressEventKind::Begin && begin.id == event.id &&
                    begin.parent == NoProgressTask &&
                    begin.presentation == ProgressPresentation::Blocking) {
                    ++count;
                    break;
                }
            }
        }

        return count;
    }

    // 살아 있는 최상위 Blocking 작업이다(앞서 당긴 스냅샷 — 없으면 nullptr).
    const ProgressTaskView* LiveBlocking() const noexcept {
        for (const ProgressTaskView& task : snapshot.tasks) {
            if (task.parent == NoProgressTask &&
                task.presentation == ProgressPresentation::Blocking) {
                return &task;
            }
        }

        return nullptr;
    }

    const ProgressEvent* First(ProgressEventKind kind) const noexcept {
        for (const ProgressEvent& event : snapshot.events) {
            if (event.kind == kind) {
                return &event;
            }
        }

        return nullptr;
    }

    // 살아 있는 Blocking 작업에 취소를 요청한다(진행 창 Cancel과 같다). 요청한 수다.
    usize CancelBlocking() noexcept {
        if (!Pull()) {
            return 0;
        }

        usize cancelled = 0;
        for (const ProgressTaskView& task : snapshot.tasks) {
            if (task.presentation == ProgressPresentation::Blocking &&
                ProgressHub::Get().RequestCancel(task.id).IsOk()) {
                ++cancelled;
            }
        }

        return cancelled;
    }

    ProgressSnapshot snapshot;
    uint64 cursor = 0;
    bool initialized = false;
    bool ready = false;
};

} // namespace

TEST(AssetBrowserActions_RenameAndValidate) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ActionsScene fixture(env, "actions-rename", "actions-rename-engine");
    REQUIRE(fixture.ready);
    SessionScene& scene = fixture.scene;
    AssetBrowserModel model(env.allocator);
    REQUIRE(model.Rebuild(scene.session, nullptr));

    Text error;
    CHECK(!AssetBrowserActions::ValidateName(env.allocator, model, "/Game/Leaf", "", error));
    CHECK(!AssetBrowserActions::ValidateName(env.allocator, model, "/Game/Leaf", "A/B", error));
    CHECK(!AssetBrowserActions::ValidateName(env.allocator, model, "/Game/Leaf", "villain", error));
    CHECK(AssetBrowserActions::ValidateName(env.allocator, model, "/Game/Leaf", "LEAF", error));
    CHECK(AssetBrowserActions::ValidateName(env.allocator, model, "/Game/Leaf", "Stone", error));

    REQUIRE(fixture.actions.Rename("/Game/Leaf", "Stone", fixture.done.Callback()));
    CHECK(fixture.done.calls == 1 && fixture.done.changed &&
          fixture.done.Selected(0, "/Game/Stone") && !fixture.actions.IsBusy());
    CHECK(scene.Entry("/Game/Stone") != nullptr);
    const editor::AssetOperationHistory& history = scene.session.History();
    CHECK(ShowsAs(AssetBrowserActions::HistoryLabel(env.allocator, history.PeekUndo(), true),
                  "Undo Rename 'Leaf'"));

    // 그 사이 생긴 점유는 서비스가 거부한다 — 실패 알림(Occupied).
    REQUIRE(fixture.actions.Rename("/Game/Stone", "Villain", fixture.done.Callback()));
    CHECK(fixture.done.calls == 2 && !fixture.done.changed);
    REQUIRE(fixture.prompter.failures.Size() == 1);
    CHECK(fixture.prompter.failures[0] == AssetBrowserFailureKind::Occupied);
}

TEST(AssetBrowserActions_Duplicate) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ActionsScene fixture(env, "actions-duplicate", "actions-duplicate-engine");
    REQUIRE(fixture.ready);
    const editor::AssetOperationHistory& history = fixture.scene.session.History();

    const StringView many[] = {"/Game/Base", "/Game/Leaf"};
    REQUIRE(fixture.actions.Duplicate(many, fixture.done.Callback()));
    CHECK(fixture.done.changed && !fixture.done.renameFirst && fixture.done.select.Size() == 2 &&
          fixture.done.Selected(0, "/Game/Base1") && fixture.done.Selected(1, "/Game/Leaf1"));
    CHECK(history.UndoCount() == 1 && history.PeekUndo()->steps.Size() == 2);
    // 빈 자리 문맥 메뉴 문구(22.5절 ST8a5b 5).
    CHECK(ShowsAs(AssetBrowserActions::HistoryLabel(env.allocator, history.PeekUndo(), true),
                  "Undo Duplicate 2 Items"));
    CHECK(ShowsAs(AssetBrowserActions::HistoryLabel(env.allocator, nullptr, false), "Redo"));

    const StringView one[] = {"/Game/Derived"};
    REQUIRE(fixture.actions.Duplicate(one, fixture.done.Callback()));
    CHECK(fixture.done.renameFirst && fixture.done.Selected(0, "/Game/Derived1"));

    // undo는 사본을 지운다(고를 것 없음), redo는 사본을 고른다.
    REQUIRE(fixture.actions.Undo(fixture.done.Callback()));
    CHECK(fixture.done.changed && fixture.done.select.IsEmpty() &&
          fixture.scene.Entry("/Game/Derived1") == nullptr);
    REQUIRE(fixture.actions.Redo(fixture.done.Callback()));
    CHECK(fixture.done.Selected(0, "/Game/Derived1") &&
          fixture.scene.Entry("/Game/Derived1") != nullptr);
}

// "New Folder" 확정(36장 STD183): 사람이 지은 경로 그대로 빈 폴더를 만들고 고른다(이름 편집은
// 이미 끝났다 — renameFirst 거짓). 폴더 만들기는 되돌리기 기록에 남지 않는다(UE와 같다). 같은
// 이름이 있으면 실패 알림이고, `/Game` 밖·마운트 뿌리도 실패 알림(General)이며 아무것도 바뀌지
// 않는다.
TEST(AssetBrowserActions_CreateFolder) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ActionsScene fixture(env, "actions-create-folder", "actions-create-folder-engine");
    REQUIRE(fixture.ready);
    const editor::AssetOperationHistory& history = fixture.scene.session.History();
    const usize undoCount = history.UndoCount();

    REQUIRE(fixture.actions.CreateFolder("/Game/Props", fixture.done.Callback()));
    CHECK(fixture.done.calls == 1 && fixture.done.changed && !fixture.done.renameFirst &&
          fixture.done.select.Size() == 1 && fixture.done.Selected(0, "/Game/Props"));
    REQUIRE(fixture.actions.CreateFolder("/Game/Props/Rocks", fixture.done.Callback()));
    CHECK(fixture.done.calls == 2 && fixture.done.Selected(0, "/Game/Props/Rocks"));
    CHECK(history.UndoCount() == undoCount);

    AssetBrowserModel model(env.allocator);
    REQUIRE(model.Rebuild(fixture.scene.session, nullptr));
    CHECK(model.FindFolderByPath("/Game/Props") != editor::AssetBrowserNoFolder);
    CHECK(model.FindFolderByPath("/Game/Props/Rocks") != editor::AssetBrowserNoFolder);

    // 같은 이름은 실패 알림이다(그 사이 생긴 폴더 — 검사 글을 지나온 경우).
    REQUIRE(fixture.actions.CreateFolder("/Game/Props", fixture.done.Callback()));
    CHECK(fixture.done.calls == 3 && !fixture.done.changed && fixture.done.select.IsEmpty());
    REQUIRE(fixture.prompter.failures.Size() == 1);

    REQUIRE(fixture.actions.CreateFolder("/Engine/NewFolder", fixture.done.Callback()));
    CHECK(fixture.done.calls == 4 && !fixture.done.changed && fixture.done.select.IsEmpty());
    REQUIRE(fixture.actions.CreateFolder("/Game", fixture.done.Callback()));
    CHECK(fixture.done.calls == 5 && !fixture.done.changed);
    REQUIRE(fixture.prompter.failures.Size() == 3);
    CHECK(fixture.prompter.failures[1] == AssetBrowserFailureKind::General);
    CHECK(fixture.prompter.failures[2] == AssetBrowserFailureKind::General);
    REQUIRE(model.Rebuild(fixture.scene.session, nullptr));
    CHECK(model.FindFolderByPath("/Engine/NewFolder") == editor::AssetBrowserNoFolder);
    CHECK(!fixture.actions.IsBusy());
}

// 새 폴더 임시 항목(36장 STD183): 모델에만 빈 폴더로 들어가고(트리 자식·자산 보기 폴더 카드),
// 같은 이름은 AlreadyExists, 다시 만들면 사라진다. 디스크에는 없다.
TEST(AssetBrowserModel_PendingFolder) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ActionsScene fixture(env, "model-pending-folder", "model-pending-folder-engine");
    REQUIRE(fixture.ready);
    AssetBrowserModel model(env.allocator);
    REQUIRE(model.Rebuild(fixture.scene.session, nullptr));
    const uint32 game = model.FindFolderByPath("/Game");
    REQUIRE(game != editor::AssetBrowserNoFolder);

    auto added = model.AddPendingFolder(game, "NewFolder");
    REQUIRE(added);
    const editor::AssetBrowserFolder* folder = model.Folder(added.Value());
    REQUIRE(folder != nullptr);
    CHECK(folder->pending && folder->parent == game && folder->Name() == "NewFolder");
    CHECK(model.FindFolderByPath("/Game/NewFolder") == added.Value());
    bool child = false;
    for (const uint32 at : model.Folder(game)->children) {
        child = child || at == added.Value();
    }

    CHECK(child);
    Array<uint64> shown(env.allocator);
    REQUIRE(model.Collect({.folder = game}, shown));
    bool card = false;
    for (const uint64 key : shown) {
        card = card || key == folder->viewKey;
    }

    CHECK(card);
    auto again = model.AddPendingFolder(game, "newfolder");
    CHECK(!again && again.Error() == ErrorCode::AlreadyExists);
    auto invalid = model.AddPendingFolder(game, "Bad/Name");
    CHECK(!invalid && invalid.Error() == ErrorCode::InvalidArgument);

    REQUIRE(model.Rebuild(fixture.scene.session, nullptr));
    CHECK(model.FindFolderByPath("/Game/NewFolder") == editor::AssetBrowserNoFolder);
}

TEST(AssetBrowserActions_DeleteFlow) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ActionsScene fixture(env, "actions-delete", "actions-delete-engine");
    REQUIRE(fixture.ready);
    SessionScene& scene = fixture.scene;
    FakePrompter& prompter = fixture.prompter;
    const editor::AssetOperationHistory& history = scene.session.History();

    // 취소하면 아무것도 지우지 않는다.
    prompter.deleteChoice = AssetBrowserDeleteChoice::Cancel;
    const StringView hero[] = {"/Game/Hero"};
    REQUIRE(fixture.actions.Delete(hero, fixture.done.Callback()));
    CHECK(prompter.deleteAsked == 1 && prompter.lastCount == 1 && prompter.lastReferenced &&
          prompter.referencers.Size() == 1 && prompter.referencers[0].View() == "/Game/Villain");
    CHECK(fixture.done.calls == 1 && !fixture.done.changed && scene.Entry("/Game/Hero") != nullptr);

    // 고른 것끼리의 참조는 거부 사유가 아니다(Delete) — 참조자(Villain) 먼저 지운다.
    prompter.deleteChoice = AssetBrowserDeleteChoice::Delete;
    const StringView pair[] = {"/Game/Hero", "/Game/Villain"};
    REQUIRE(fixture.actions.Delete(pair, fixture.done.Callback()));
    CHECK(!prompter.lastReferenced && prompter.lastCount == 2 && fixture.done.changed);
    CHECK(scene.Entry("/Game/Hero") == nullptr && scene.Entry("/Game/Villain") == nullptr);
    REQUIRE(history.PeekUndo() != nullptr && history.PeekUndo()->steps.Size() == 2);
    CHECK(history.PeekUndo()->steps[0].before.View() == "/Game/Villain");
    CHECK(ShowsAs(AssetBrowserActions::HistoryLabel(env.allocator, history.PeekUndo(), true),
                  "Undo Delete 2 Items"));
    // undo는 둘을 되살리고 고른다.
    REQUIRE(fixture.actions.Undo(fixture.done.Callback()));
    CHECK(fixture.done.select.Size() == 2 && scene.Entry("/Game/Hero") != nullptr &&
          scene.Entry("/Game/Villain") != nullptr);

    // 참조되면 Force Delete로만 지운다. undo 뒤 redo도 Force로 다시 지운다(단계가 Force를 기억 —
    // ST8a5b 리뷰 필수 2).
    prompter.deleteChoice = AssetBrowserDeleteChoice::ForceDelete;
    REQUIRE(fixture.actions.Delete(hero, fixture.done.Callback()));
    CHECK(prompter.lastReferenced && prompter.lastForce && !prompter.lastEngine &&
          scene.Entry("/Game/Hero") == nullptr);
    REQUIRE(history.PeekUndo() != nullptr && history.PeekUndo()->steps[0].force);
    REQUIRE(fixture.actions.Undo(fixture.done.Callback()));
    REQUIRE(scene.Entry("/Game/Hero") != nullptr);
    const usize failuresBefore = prompter.failures.Size();
    REQUIRE(fixture.actions.Redo(fixture.done.Callback()));
    CHECK(fixture.done.changed && scene.Entry("/Game/Hero") == nullptr &&
          prompter.failures.Size() == failuresBefore && !history.CanRedo());
    REQUIRE(fixture.actions.Undo(fixture.done.Callback()));
    REQUIRE(scene.Entry("/Game/Hero") != nullptr);

    // /Engine 에셋은 참조자가 보이지 않아도 Force Delete만 있다(ST8a5b 리뷰 필수 1) — redo도 같다.
    REQUIRE(scene.CreateSaved("/Engine/Probe", ActionsEngineProbeId));
    const StringView probe[] = {"/Engine/Probe"};
    REQUIRE(fixture.actions.Delete(probe, fixture.done.Callback()));
    CHECK(prompter.lastEngine && prompter.lastForce && !prompter.lastReferenced &&
          scene.Entry("/Engine/Probe") == nullptr && prompter.failures.Size() == failuresBefore);
    REQUIRE(fixture.actions.Undo(fixture.done.Callback()));
    REQUIRE(scene.Entry("/Engine/Probe") != nullptr);
    REQUIRE(fixture.actions.Redo(fixture.done.Callback()));
    CHECK(scene.Entry("/Engine/Probe") == nullptr && prompter.failures.Size() == failuresBefore);

    // 열린 dirty는 한 번 묻는다 — 아니오면 취소, 예면 버리고 지운다.
    const AssetId leaf = FixedId(LeafId);
    REQUIRE(scene.session.Packages().Open(leaf) && scene.session.Packages().MarkDirty(leaf));
    prompter.deleteChoice = AssetBrowserDeleteChoice::Delete;
    prompter.discardAnswer = false;
    const StringView leafPath[] = {"/Game/Leaf"};
    const usize deleteAsked = prompter.deleteAsked;
    REQUIRE(fixture.actions.Delete(leafPath, fixture.done.Callback()));
    CHECK(prompter.discardAsked == 1 && prompter.lastDirty == 1 &&
          prompter.deleteAsked == deleteAsked && scene.Entry("/Game/Leaf") != nullptr);
    prompter.discardAnswer = true;
    REQUIRE(fixture.actions.Delete(leafPath, fixture.done.Callback()));
    CHECK(prompter.discardAsked == 2 && scene.Entry("/Game/Leaf") == nullptr &&
          scene.session.Packages().Find(leaf) == nullptr);

    // undo·redo 중 열린 dirty는 편집 버리기를 묻고 다시 한다 — redo(다시 지우기)가 dirty를 만나는
    // 경로다(22.5절 ST8a5b 10). 아니오면 기록은 redo 쪽에 남는다.
    REQUIRE(fixture.actions.Undo(fixture.done.Callback()));
    REQUIRE(scene.Entry("/Game/Leaf") != nullptr);
    REQUIRE(scene.session.Packages().Open(leaf) && scene.session.Packages().MarkDirty(leaf));
    const usize discardBefore = prompter.discardAsked;
    prompter.discardAnswer = false;
    REQUIRE(fixture.actions.Redo(fixture.done.Callback()));
    CHECK(prompter.discardAsked == discardBefore + 1 && scene.Entry("/Game/Leaf") != nullptr &&
          history.CanRedo());
    prompter.discardAnswer = true;
    REQUIRE(fixture.actions.Redo(fixture.done.Callback()));
    CHECK(prompter.discardAsked == discardBefore + 2 && scene.Entry("/Game/Leaf") == nullptr &&
          !history.CanRedo());

    // 확인한 뒤 dirty가 된 항목은 그 항목에 한 번 더 묻는다(RunDelete 재질문 — 참조자 없는
    // Villain).
    const AssetId villain = FixedId(VillainId);
    REQUIRE(scene.session.Packages().Open(villain));
    prompter.beforeDeleteAnswer = Delegate<void()>::CreateLambda(
        [&scene, villain]() noexcept { (void)scene.session.Packages().MarkDirty(villain); });
    const StringView villainPath[] = {"/Game/Villain"};
    REQUIRE(fixture.actions.Delete(villainPath, fixture.done.Callback()));
    CHECK(prompter.discardAsked == discardBefore + 3 && prompter.lastDirty == 1 &&
          scene.Entry("/Game/Villain") == nullptr);
    REQUIRE(fixture.actions.Undo(fixture.done.Callback()));
    REQUIRE(scene.Entry("/Game/Villain") != nullptr);

    // 중간 실패에서 멈춘다(앞의 것은 남고 기록은 하나).
    REQUIRE(fixture.actions.Undo(fixture.done.Callback()));
    const usize undoCount = history.UndoCount();
    const StringView partial[] = {"/Game/Leaf", "/Game/Missing"};
    REQUIRE(fixture.actions.Delete(partial, fixture.done.Callback()));
    CHECK(fixture.done.changed && scene.Entry("/Game/Leaf") == nullptr &&
          history.UndoCount() == undoCount + 1 && history.PeekUndo()->steps.Size() == 1);
    REQUIRE(!prompter.failures.IsEmpty());
    CHECK(prompter.failurePaths.Last().View() == "/Game/Missing");
}

TEST(AssetBrowserActions_FailuresAndLifetime) {
    AssetEnv env;
    REQUIRE(env.Ready());

    AssetOperationReport report(env.allocator);
    CHECK(AssetBrowserActions::Classify(AssetBrowserActionKind::Delete, ErrorCode::Busy, report) ==
          AssetBrowserFailureKind::Locked);
    report.unsavedEdits = true;
    CHECK(AssetBrowserActions::Classify(AssetBrowserActionKind::Delete, ErrorCode::Busy, report) ==
          AssetBrowserFailureKind::General);
    report.Clear();
    CHECK(AssetBrowserActions::Classify(AssetBrowserActionKind::Rename, ErrorCode::AlreadyExists,
                                        report) == AssetBrowserFailureKind::Occupied);
    report.diagnostic.code = AssetDiagnosticCode::ReferencedBy;
    CHECK(AssetBrowserActions::Classify(AssetBrowserActionKind::Undo, ErrorCode::InvalidArgument,
                                        report) == AssetBrowserFailureKind::ReferencedSince);
    report.Clear();
    report.droppedStep = true;
    CHECK(AssetBrowserActions::Classify(AssetBrowserActionKind::Undo, ErrorCode::NotFound,
                                        report) == AssetBrowserFailureKind::Stale);

    // 진행 중에는 새 동작이 Busy이고, 흐름이 사라진 뒤 답한 콜백은 아무것도 하지 않는다.
    Sources sources(env.allocator);
    SessionScene scene(env, "actions-lifetime", "actions-lifetime-engine");
    REQUIRE(MakeSources(env, sources) && scene.Prepare(env, &sources) && scene.Open(env));
    FakePrompter prompter(env.allocator);
    prompter.defer = true;
    DoneProbe done(env.allocator);
    {
        AssetBrowserActions actions(env.allocator, scene.session, prompter);
        const StringView leaf[] = {"/Game/Leaf"};
        REQUIRE(actions.Delete(leaf, done.Callback()));
        CHECK(actions.IsBusy() && prompter.deleteAsked == 1);
        CHECK(!actions.Rename("/Game/Base", "Other", done.Callback()));
    }

    (void)prompter.pendingDelete.ExecuteIfBound(AssetBrowserDeleteChoice::Delete);
    CHECK(done.calls == 0 && scene.Entry("/Game/Leaf") != nullptr);
}

// 끌어 옮기기 흐름이다(22.5절 ST8a5c 2·3·4).
TEST(AssetBrowserActions_MoveTo) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ActionsScene fixture(env, "actions-move", "actions-move-engine");
    REQUIRE(fixture.ready);
    SessionScene& scene = fixture.scene;
    const editor::AssetOperationHistory& history = scene.session.History();

    // 하위 폴더 /Game/Props/Deep을 만든다(Leaf를 그 안으로 옮긴다).
    AssetOperationReport report(env.allocator);
    REQUIRE(scene.session.Move("/Game/Leaf", "/Game/Props/Deep/Leaf", report));
    AssetBrowserModel model(env.allocator);
    REQUIRE(model.Rebuild(scene.session, nullptr));
    const uint32 game = model.FindFolderByPath("/Game");
    const uint32 props = model.FindFolderByPath("/Game/Props");
    const uint32 deep = model.FindFolderByPath("/Game/Props/Deep");
    const uint32 engine = model.FindFolderByPath("/Engine");
    REQUIRE(game != editor::AssetBrowserNoFolder && props != editor::AssetBrowserNoFolder &&
            deep != editor::AssetBrowserNoFolder);

    // 놓을 곳 판정: All·제자리·자기 자신·자기 아래·마운트 뿌리·다른 마운트는 거부한다.
    CHECK(AssetBrowserActions::CanMoveItem(model, "/Game/Base", props));
    CHECK(AssetBrowserActions::CanMoveItem(model, "/Game/Props/Deep/Leaf", game));
    CHECK(!AssetBrowserActions::CanMoveItem(model, "/Game/Base", editor::AssetBrowserNoFolder));
    CHECK(!AssetBrowserActions::CanMoveItem(model, "/Game/Base", game));
    CHECK(!AssetBrowserActions::CanMoveItem(model, "/Game/Props/Deep/Leaf", deep));
    CHECK(!AssetBrowserActions::CanMoveItem(model, "/Game/Props", props));
    CHECK(!AssetBrowserActions::CanMoveItem(model, "/Game/Props", deep));
    CHECK(!AssetBrowserActions::CanMoveItem(model, "/Game", props));
    CHECK(!AssetBrowserActions::CanMoveItem(model, "/Game/Missing", props));
    CHECK(engine == editor::AssetBrowserNoFolder ||
          !AssetBrowserActions::CanMoveItem(model, "/Game/Base", engine));

    // 여러 개 이동은 기록 하나이고 옮긴 경로를 고른다.
    const usize before = history.UndoCount();
    const StringView pair[] = {"/Game/Base", "/Game/Hero"};
    REQUIRE(fixture.actions.MoveTo(pair, "/Game/Props", fixture.done.Callback()));
    CHECK(fixture.done.changed && fixture.done.select.Size() == 2 &&
          fixture.done.Selected(0, "/Game/Props/Base") &&
          fixture.done.Selected(1, "/Game/Props/Hero"));
    CHECK(scene.Entry("/Game/Props/Base") != nullptr && scene.Entry("/Game/Base") == nullptr);
    REQUIRE(history.UndoCount() == before + 1 && history.PeekUndo()->steps.Size() == 2);
    CHECK(ShowsAs(AssetBrowserActions::HistoryLabel(env.allocator, history.PeekUndo(), true),
                  "Undo Move 2 Items"));

    // 중간 실패에서 멈춘다(앞의 것은 남고 기록은 하나), undo는 그것을 되돌린다.
    const StringView partial[] = {"/Game/Villain", "/Game/Missing"};
    REQUIRE(fixture.actions.MoveTo(partial, "/Game/Props", fixture.done.Callback()));
    CHECK(scene.Entry("/Game/Props/Villain") != nullptr && history.UndoCount() == before + 2 &&
          history.PeekUndo()->steps.Size() == 1);
    REQUIRE(!fixture.prompter.failures.IsEmpty());
    CHECK(fixture.prompter.failurePaths.Last().View() == "/Game/Missing");
    REQUIRE(fixture.actions.Undo(fixture.done.Callback()));
    CHECK(scene.Entry("/Game/Villain") != nullptr && fixture.done.Selected(0, "/Game/Villain"));

    // 대상 폴더에 같은 이름이 있으면 서비스가 거부한다 — 점유 알림(ST8a5c 리뷰 권장 2).
    // 옮긴 자리(/Game/Base)에는 별칭이 남으므로 새 이름(Base1)으로 겹침을 만든다.
    report.Clear();
    REQUIRE(scene.session.Duplicate("/Game/Props/Base", report));
    REQUIRE(report.path.View() == "/Game/Props/Base1");
    REQUIRE(scene.session.Duplicate("/Game/Villain", report));
    String copy(env.allocator);
    REQUIRE(copy.TryAssign(report.path.View()));
    REQUIRE(scene.session.Move(copy.View(), "/Game/Base1", report));
    const usize failures = fixture.prompter.failures.Size();
    const StringView occupied[] = {"/Game/Base1"};
    REQUIRE(fixture.actions.MoveTo(occupied, "/Game/Props", fixture.done.Callback()));
    CHECK(!fixture.done.changed && scene.Entry("/Game/Base1") != nullptr);
    REQUIRE(fixture.prompter.failures.Size() == failures + 1);
    CHECK(fixture.prompter.failures.Last() == AssetBrowserFailureKind::Occupied &&
          fixture.prompter.failurePaths.Last().View() == "/Game/Base1");
}

// 끌어 놓기 항목별 판정이다(36장 36.3절 21 — UE CanMoveItem·CanCopyItem): 에셋은 지금 폴더로는
// 옮기지 않지만 복사는 되고, 폴더는 자기 자신·자기 아래·제 부모로 복사하지 않으며, `/Engine`은
// 복사 원본은 되지만 대상은 아니고 다른 마운트로는 옮기지 않는다.
TEST(AssetBrowserActions_CanMoveCopyItem) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ActionsScene fixture(env, "actions-can-move-copy", "actions-can-move-copy-engine");
    REQUIRE(fixture.ready);
    SessionScene& scene = fixture.scene;
    AssetOperationReport report(env.allocator);
    REQUIRE(scene.session.Move("/Game/Leaf", "/Game/Props/Deep/Leaf", report));
    REQUIRE(scene.CreateSaved("/Engine/Rocks/Probe", ActionsCopyProbeId));
    AssetBrowserModel model(env.allocator);
    REQUIRE(model.Rebuild(scene.session, nullptr));
    const uint32 game = model.FindFolderByPath("/Game");
    const uint32 props = model.FindFolderByPath("/Game/Props");
    const uint32 deep = model.FindFolderByPath("/Game/Props/Deep");
    const uint32 rocks = model.FindFolderByPath("/Engine/Rocks");
    REQUIRE(game != editor::AssetBrowserNoFolder && props != editor::AssetBrowserNoFolder &&
            deep != editor::AssetBrowserNoFolder && rocks != editor::AssetBrowserNoFolder);

    // 옮기기: 폴더는 조상으로 옮길 수 있고, 마운트 뿌리·다른 마운트·모르는 대상은 거부한다.
    CHECK(AssetBrowserActions::CanMoveItem(model, "/Game/Props/Deep", game));
    CHECK(!AssetBrowserActions::CanMoveItem(model, "/Engine/Rocks/Probe", props));
    CHECK(!AssetBrowserActions::CanMoveItem(model, "/Game/Base", rocks));

    // 복사: 에셋은 지금 폴더로도 된다(고유 이름).
    CHECK(AssetBrowserActions::CanCopyItem(model, "/Game/Base", game));
    CHECK(AssetBrowserActions::CanCopyItem(model, "/Game/Base", props));
    CHECK(AssetBrowserActions::CanCopyItem(model, "/Game/Props/Deep/Leaf", deep));
    // 폴더는 다른 곳으로만 된다 — 자기 자신·자기 아래·제 부모·마운트 뿌리는 거부한다.
    CHECK(AssetBrowserActions::CanCopyItem(model, "/Game/Props/Deep", game));
    CHECK(!AssetBrowserActions::CanCopyItem(model, "/Game/Props", props));
    CHECK(!AssetBrowserActions::CanCopyItem(model, "/Game/Props", deep));
    CHECK(!AssetBrowserActions::CanCopyItem(model, "/Game/Props/Deep", props));
    CHECK(!AssetBrowserActions::CanCopyItem(model, "/Game", props));
    // `/Engine`은 원본으로는 되지만 대상은 아니다. 모르는 경로·모르는 대상은 거부한다.
    CHECK(AssetBrowserActions::CanCopyItem(model, "/Engine/Rocks/Probe", props));
    CHECK(AssetBrowserActions::CanCopyItem(model, "/Engine/Rocks", props));
    CHECK(!AssetBrowserActions::CanCopyItem(model, "/Game/Base", rocks));
    CHECK(!AssetBrowserActions::CanCopyItem(model, "/Game/Missing", props));
    CHECK(!AssetBrowserActions::CanCopyItem(model, "/Game/Base", editor::AssetBrowserNoFolder));

    // 이름 짓는 중인 임시 폴더는 대상이 아니다.
    auto pending = model.AddPendingFolder(game, "NewFolder");
    REQUIRE(pending);
    CHECK(!AssetBrowserActions::CanMoveItem(model, "/Game/Base", pending.Value()));
    CHECK(!AssetBrowserActions::CanCopyItem(model, "/Game/Base", pending.Value()));
}

// Copy Here 흐름이다(36장 36.3절 21): 여러 에셋은 기록 하나·사본 경로를 고르고 원본은 남는다,
// 지금 폴더로는 고유 이름, `/Engine` 원본도 된다, 폴더는 빈 하위 폴더·저장 안 한 새 패키지까지
// 같은 구조로 복사한다, 이미 있는 대상 폴더(대소문자만 다름)는 그 철자로 합치고 겹치면 고유
// 이름이다, `/Engine` 폴더도 `/Game`으로 복사된다, undo는 사본 에셋을 지운다(폴더는 남는다 —
// 36.6절 23), 폴더의 자기 아래·제 부모·`/Game` 밖 대상은 실패 알림이고, 중간 실패에서 멈춘다(폴더
// 복사 중이면 뿌리는 고르고 실패한 에셋 경로를 알린다).
TEST(AssetBrowserActions_CopyTo) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ActionsScene fixture(env, "actions-copy", "actions-copy-engine");
    REQUIRE(fixture.ready);
    SessionScene& scene = fixture.scene;
    const editor::AssetOperationHistory& history = scene.session.History();
    AssetOperationReport report(env.allocator);
    REQUIRE(scene.session.Move("/Game/Leaf", "/Game/Kit/Deep/Leaf", report));
    REQUIRE(scene.session.AddFolder("/Game/Kit/Empty"));
    REQUIRE(scene.session.AddFolder("/Game/Shelf"));
    REQUIRE(scene.CreateSaved("/Engine/Rocks/Probe", ActionsCopyProbeId));

    const usize before = history.UndoCount();
    const StringView pair[] = {"/Game/Base", "/Game/Hero"};
    REQUIRE(fixture.actions.CopyTo(pair, "/Game/Shelf", fixture.done.Callback()));
    CHECK(fixture.done.changed && fixture.done.select.Size() == 2 &&
          fixture.done.Selected(0, "/Game/Shelf/Base") &&
          fixture.done.Selected(1, "/Game/Shelf/Hero"));
    const AssetIndexEntry* copied = scene.Entry("/Game/Shelf/Base");
    REQUIRE(copied != nullptr && scene.Entry("/Game/Base") != nullptr);
    CHECK(copied->id != FixedId(BaseId) && scene.Entry("/Game/Base")->id == FixedId(BaseId));
    REQUIRE(history.UndoCount() == before + 1 && history.PeekUndo()->steps.Size() == 2);

    // 지금 폴더로는 고유 이름이고, `/Engine` 원본도 `/Game` 안으로 복사된다.
    const StringView base[] = {"/Game/Base"};
    REQUIRE(fixture.actions.CopyTo(base, "/Game", fixture.done.Callback()));
    CHECK(fixture.done.Selected(0, "/Game/Base1") && scene.Entry("/Game/Base1") != nullptr);
    const StringView probe[] = {"/Engine/Rocks/Probe"};
    REQUIRE(fixture.actions.CopyTo(probe, "/Game/Shelf", fixture.done.Callback()));
    CHECK(fixture.done.Selected(0, "/Game/Shelf/Probe") &&
          scene.Entry("/Engine/Rocks/Probe") != nullptr);

    // 폴더는 `<대상>/<이름>` 아래 같은 구조로 복사한다(빈 하위 폴더 포함 — 원본은 남는다).
    const StringView kit[] = {"/Game/Kit"};
    REQUIRE(fixture.actions.CopyTo(kit, "/Game/Shelf", fixture.done.Callback()));
    CHECK(fixture.done.changed && fixture.done.select.Size() == 1 &&
          fixture.done.Selected(0, "/Game/Shelf/Kit"));
    CHECK(scene.Entry("/Game/Shelf/Kit/Deep/Leaf") != nullptr &&
          scene.Entry("/Game/Kit/Deep/Leaf") != nullptr);
    AssetBrowserModel model(env.allocator);
    REQUIRE(model.Rebuild(scene.session, nullptr));
    CHECK(model.FindFolderByPath("/Game/Shelf/Kit/Empty") != editor::AssetBrowserNoFolder);
    CHECK(model.FindFolderByPath("/Game/Shelf/Kit/Deep") != editor::AssetBrowserNoFolder);

    // undo는 사본 에셋을 지운다(만든 폴더는 남는다).
    REQUIRE(fixture.actions.Undo(fixture.done.Callback()));
    CHECK(fixture.done.changed && scene.Entry("/Game/Shelf/Kit/Deep/Leaf") == nullptr &&
          scene.Entry("/Game/Kit/Deep/Leaf") != nullptr);
    REQUIRE(model.Rebuild(scene.session, nullptr));
    CHECK(model.FindFolderByPath("/Game/Shelf/Kit/Empty") != editor::AssetBrowserNoFolder);

    // 저장하지 않은 새 패키지(색인에 없다)도 폴더와 함께 메모리 상태로 복사된다.
    auto fresh = ParseLogicalPath(env.allocator, "/Game/Kit/Fresh");
    REQUIRE(fresh);
    REQUIRE(scene.session.Packages().Create(fresh.Value(), GeneratedType<EditableAsset>::Id(),
                                            FixedId(ActionsCopyFreshId)));
    REQUIRE(scene.session.AddFolder("/Game/Crate"));
    REQUIRE(fixture.actions.CopyTo(kit, "/Game/Crate", fixture.done.Callback()));
    CHECK(fixture.done.Selected(0, "/Game/Crate/Kit") &&
          scene.Entry("/Game/Crate/Kit/Fresh") != nullptr &&
          scene.Entry("/Game/Crate/Kit/Deep/Leaf") != nullptr &&
          scene.session.Packages().Find(FixedId(ActionsCopyFreshId)) != nullptr);

    // 이미 있는 대상 폴더는 그 철자로 합친다(대소문자만 다른 폴더가 둘로 갈리지 않는다). 다시
    // 복사하면 겹치는 에셋은 고유 이름이다.
    REQUIRE(scene.session.AddFolder("/Game/Bin/kit"));
    REQUIRE(fixture.actions.CopyTo(kit, "/Game/Bin", fixture.done.Callback()));
    CHECK(fixture.done.Selected(0, "/Game/Bin/kit"));
    const AssetIndexEntry* merged = scene.Entry("/Game/Bin/kit/Deep/Leaf");
    CHECK(merged != nullptr && merged->path.View() == "/Game/Bin/kit/Deep/Leaf");
    REQUIRE(fixture.actions.CopyTo(kit, "/Game/Bin", fixture.done.Callback()));
    const AssetIndexEntry* again = scene.Entry("/Game/Bin/kit/Deep/Leaf1");
    CHECK(again != nullptr && again->path.View() == "/Game/Bin/kit/Deep/Leaf1");

    // `/Engine` 폴더도 `/Game` 안으로 복사된다.
    const StringView rocks[] = {"/Engine/Rocks"};
    REQUIRE(fixture.actions.CopyTo(rocks, "/Game/Shelf", fixture.done.Callback()));
    CHECK(fixture.done.Selected(0, "/Game/Shelf/Rocks") &&
          scene.Entry("/Game/Shelf/Rocks/Probe") != nullptr);

    // 폴더의 제 부모·자기 아래·`/Game` 밖 대상은 실패 알림이고 아무것도 바뀌지 않는다.
    const usize failures = fixture.prompter.failures.Size();
    const usize undoCount = history.UndoCount();
    REQUIRE(fixture.actions.CopyTo(kit, "/Game", fixture.done.Callback()));
    CHECK(!fixture.done.changed);
    REQUIRE(fixture.actions.CopyTo(kit, "/Game/Kit/Empty", fixture.done.Callback()));
    CHECK(!fixture.done.changed);
    REQUIRE(fixture.actions.CopyTo(base, "/Engine/Rocks", fixture.done.Callback()));
    CHECK(!fixture.done.changed);
    const Span<const StringView> none;
    REQUIRE(fixture.actions.CopyTo(none, "/Game/Shelf", fixture.done.Callback()));
    CHECK(!fixture.done.changed);
    REQUIRE(fixture.prompter.failures.Size() == failures + 4);
    CHECK(fixture.prompter.failurePaths[failures].View() == "/Game/Kit" &&
          history.UndoCount() == undoCount && scene.Entry("/Engine/Rocks/Base") == nullptr);

    // 중간 실패에서 멈춘다(앞의 사본은 남고 기록은 하나).
    const StringView partial[] = {"/Game/Villain", "/Game/Missing", "/Game/Derived"};
    REQUIRE(fixture.actions.CopyTo(partial, "/Game/Shelf", fixture.done.Callback()));
    CHECK(fixture.done.changed && scene.Entry("/Game/Shelf/Villain") != nullptr &&
          scene.Entry("/Game/Shelf/Derived") == nullptr);
    REQUIRE(history.UndoCount() == undoCount + 1 && history.PeekUndo()->steps.Size() == 1);
    CHECK(fixture.prompter.failurePaths.Last().View() == "/Game/Missing");

    // 폴더 복사 중 에셋이 실패하면(파일이 사라진 색인 항목) 뿌리는 이미 골랐고 실패한 에셋 경로를
    // 알린다(앞 사본의 경로가 아니다).
    REQUIRE(scene.session.Move("/Game/Hero", "/Game/Broken/Hero", report));
    REQUIRE(scene.session.Move("/Game/Derived", "/Game/Broken/A/Derived", report));
    const String lost = scene.ContentPath("Broken/Hero.rasset");
    REQUIRE(platform::PhysicalFileSystem().Delete(lost.Data(), lost.ByteCount()));
    const StringView broken[] = {"/Game/Broken"};
    REQUIRE(fixture.actions.CopyTo(broken, "/Game/Shelf", fixture.done.Callback()));
    CHECK(fixture.done.changed && fixture.done.Selected(0, "/Game/Shelf/Broken"));
    CHECK(fixture.prompter.failurePaths.Last().View() == "/Game/Broken/Hero");
    CHECK(!fixture.actions.IsBusy());
}

// 끌기 장식 판정이다(36장 36.3절 21 — UE ValidateGenericDragEvent 문구). 메뉴 행을 고를 때의
// 다시 거르기(Filter)도 본다.
TEST(AssetBrowserDropMenu_Verdict) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ActionsScene fixture(env, "drop-verdict", "drop-verdict-engine");
    REQUIRE(fixture.ready);
    SessionScene& scene = fixture.scene;
    AssetOperationReport report(env.allocator);
    REQUIRE(scene.session.Move("/Game/Leaf", "/Game/Props/Leaf", report));
    REQUIRE(scene.CreateSaved("/Engine/Rocks/Probe", ActionsCopyProbeId));
    AssetBrowserModel model(env.allocator);
    REQUIRE(model.Rebuild(scene.session, nullptr));
    const uint32 game = model.FindFolderByPath("/Game");
    const uint32 props = model.FindFolderByPath("/Game/Props");
    const uint32 rocks = model.FindFolderByPath("/Engine/Rocks");
    REQUIRE(game != editor::AssetBrowserNoFolder && props != editor::AssetBrowserNoFolder &&
            rocks != editor::AssetBrowserNoFolder);

    const StringView base[] = {"/Game/Base"};
    AssetBrowserDropVerdict verdict = AssetBrowserDropVerdict::Judge(model, base, props);
    CHECK(verdict.accepted && verdict.move && verdict.copy && verdict.valid == 1 &&
          ShowsAs(verdict.hint, "Move or copy 'Base'"));
    // 지금 폴더로는 복사만 된다.
    verdict = AssetBrowserDropVerdict::Judge(model, base, game);
    CHECK(verdict.accepted && !verdict.move && verdict.copy &&
          ShowsAs(verdict.hint, "Copy 'Base'"));
    // `/Engine` 원본은 복사만, `/Engine` 대상은 옮기기만(같은 마운트) 된다.
    const StringView probe[] = {"/Engine/Rocks/Probe"};
    verdict = AssetBrowserDropVerdict::Judge(model, probe, props);
    CHECK(verdict.accepted && !verdict.move && verdict.copy &&
          ShowsAs(verdict.hint, "Copy 'Probe'"));
    verdict = AssetBrowserDropVerdict::Judge(model, base, rocks);
    CHECK(!verdict.accepted && !verdict.move && !verdict.copy &&
          ShowsAs(verdict.hint, "Cannot move or copy to this folder"));

    // 여럿이면 첫 이름과 나머지 수다(UE와 같이 끄는 수 - 1).
    const StringView pair[] = {"/Game/Base", "/Game/Hero"};
    verdict = AssetBrowserDropVerdict::Judge(model, pair, props);
    CHECK(verdict.valid == 2 && ShowsAs(verdict.hint, "Move or copy 'Base' and 1 other"));
    const StringView three[] = {"/Game/Base", "/Game/Hero", "/Game/Villain"};
    verdict = AssetBrowserDropVerdict::Judge(model, three, props);
    CHECK(ShowsAs(verdict.hint, "Move or copy 'Base' and 2 others"));

    // 일부만 되면 건너뛸 수를 덧붙인다.
    const StringView partial[] = {"/Game/Base", "/Game/Missing"};
    verdict = AssetBrowserDropVerdict::Judge(model, partial, props);
    CHECK(verdict.accepted && verdict.valid == 1 &&
          ShowsAs(verdict.hint, "Move or copy 'Base'\n\n1 item will be ignored as they cannot be "
                                "moved or copied"));
    const StringView mixed[] = {"/Game/Base", "/Game/Hero", "/Game/Missing", "/Game"};
    verdict = AssetBrowserDropVerdict::Judge(model, mixed, props);
    CHECK(verdict.valid == 2 &&
          ShowsAs(verdict.hint, "Move or copy 'Base' and 3 others\n\n2 items will be ignored as "
                                "they cannot be moved or copied"));

    // 폴더를 자기 위에 놓으면 따로 알린다. 빈 목록·모르는 대상은 받지 않는다.
    const StringView self[] = {"/Game/Props"};
    verdict = AssetBrowserDropVerdict::Judge(model, self, props);
    CHECK(!verdict.accepted && ShowsAs(verdict.hint, "Cannot move or copy a folder onto itself"));
    verdict = AssetBrowserDropVerdict::Judge(model, Span<const StringView>(), props);
    CHECK(!verdict.accepted && ShowsAs(verdict.hint, "Cannot move or copy to this folder"));
    verdict = AssetBrowserDropVerdict::Judge(model, base, editor::AssetBrowserNoFolder);
    CHECK(!verdict.accepted);

    // 고를 때 다시 거르기: 섞어 끈 항목 가운데 고른 동작이 안 되는 것은 skipped다(차례 그대로).
    const StringView dragged[] = {"/Game/Base", "/Engine/Rocks/Probe", "/Game/Missing"};
    Array<StringView> allowed(env.allocator);
    Array<StringView> skipped(env.allocator);
    REQUIRE(AssetBrowserDropVerdict::Filter(model, dragged, props, false, allowed, skipped));
    CHECK(allowed.Size() == 1 && allowed[0] == "/Game/Base" && skipped.Size() == 2 &&
          skipped[0] == "/Engine/Rocks/Probe" && skipped[1] == "/Game/Missing");
    REQUIRE(AssetBrowserDropVerdict::Filter(model, dragged, props, true, allowed, skipped));
    CHECK(allowed.Size() == 2 && allowed[1] == "/Engine/Rocks/Probe" && skipped.Size() == 1 &&
          skipped[0] == "/Game/Missing");
    // 모르는 대상이면 모두 건너뛴다.
    REQUIRE(AssetBrowserDropVerdict::Filter(model, dragged, editor::AssetBrowserNoFolder, true,
                                            allowed, skipped));
    CHECK(allowed.IsEmpty() && skipped.Size() == 3);
}

TEST(AssetBrowserActions_ImportHistory) {
    AssetEnv env;
    REQUIRE(env.Ready());
    editor_import_test::ImportSessionScene fixture(env, "actions-import", "actions-import-engine");
    REQUIRE(fixture.ready);
    SessionScene& scene = fixture.scene;
    FakePrompter prompter(env.allocator);
    AssetBrowserActions actions(env.allocator, scene.session, prompter);
    DoneProbe done(env.allocator);
    const editor::AssetOperationHistory& history = scene.session.History();
    AssetOperationReport report(env.allocator);

    REQUIRE(fixture.PutSource("Rock.trock", "value=1\n"));
    const String rock = fixture.SourcePath("Rock.trock");
    REQUIRE(scene.session.Import(rock.View(), "/Game/Rock", report));
    CHECK(ShowsAs(AssetBrowserActions::HistoryLabel(env.allocator, history.PeekUndo(), true),
                  "Undo Import 'Rock'"));

    // undo는 만든 패키지를 지운다(고를 것 없음), redo는 그것을 고른다.
    REQUIRE(actions.Undo(done.Callback()));
    CHECK(done.changed && done.select.IsEmpty() && scene.Entry("/Game/Rock") == nullptr);
    CHECK(ShowsAs(AssetBrowserActions::HistoryLabel(env.allocator, history.PeekRedo(), false),
                  "Redo Import 'Rock'"));
    REQUIRE(actions.Redo(done.Callback()));
    CHECK(done.Selected(0, "/Game/Rock") && scene.Entry("/Game/Rock") != nullptr);

    // 추가 출력이 있으면 만든 패키지 수다.
    REQUIRE(fixture.PutSource("Cliff.trock", "value=1\noutputs=extra\n"));
    const String cliff = fixture.SourcePath("Cliff.trock");
    REQUIRE(scene.session.Import(cliff.View(), "/Game/Cliff", report));
    CHECK(ShowsAs(AssetBrowserActions::HistoryLabel(env.allocator, history.PeekUndo(), true),
                  "Undo Import 2 Items"));
}

TEST(AssetBrowserActions_ImportNames) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ImportActionsScene fixture(env, "actions-import-names", "actions-import-names-engine", false);
    REQUIRE(fixture.ready);
    SessionScene& scene = fixture.fixture.scene;
    FakePrompter& prompter = fixture.prompter;
    const editor::AssetOperationHistory& history = scene.session.History();
    REQUIRE(scene.MakeDirectory(scene.project.Root(), "/SourceArt/A") &&
            scene.MakeDirectory(scene.project.Root(), "/SourceArt/B"));

    // 공백은 '_', 글자·숫자가 아닌 첫 문자는 접두, 같은 일괄의 같은 이름은 Rock1, 64 byte로 자름,
    // 기본 임포터 없는 파일은 실패 줄이다.
    String spaced(env.allocator);
    String first(env.allocator);
    String second(env.allocator);
    String hidden(env.allocator);
    String longName(env.allocator);
    String notes(env.allocator);
    String longFile(env.allocator);
    for (usize at = 0; at < 70; ++at) {
        REQUIRE(longFile.TryAppend("a"));
    }

    REQUIRE(longFile.TryAppend(".trock"));
    REQUIRE(fixture.Put("My Rock.trock", "value=1\n", spaced) &&
            fixture.Put("A/Rock.trock", "value=2\n", first) &&
            fixture.Put("B/Rock.trock", "value=3\n", second) &&
            fixture.Put("_hidden.trock", "value=4\n", hidden) &&
            fixture.Put(longFile.View(), "value=5\n", longName) &&
            fixture.Put("notes.txt", "text\n", notes));
    const StringView files[] = {spaced.View(), first.View(),  second.View(),
                                notes.View(),  hidden.View(), longName.View()};
    REQUIRE(fixture.actions.Import(files, "/Game", fixture.done.Callback()));
    String expectedLong(env.allocator);
    REQUIRE(expectedLong.TryAssign("/Game/"));
    for (usize at = 0; at < MaxNameComponentBytes; ++at) {
        REQUIRE(expectedLong.TryAppend("a"));
    }

    CHECK(fixture.done.calls == 1 && fixture.done.changed && fixture.done.select.Size() == 5);
    CHECK(fixture.done.Selected(0, "/Game/My_Rock") && fixture.done.Selected(1, "/Game/Rock") &&
          fixture.done.Selected(2, "/Game/Rock1") &&
          fixture.done.Selected(3, "/Game/Asset_hidden") &&
          fixture.done.Selected(4, expectedLong.View()));
    CHECK(fixture.fixture.ValueOf(fixture.IdAt("/Game/Rock1")) == 3);
    REQUIRE(prompter.importShown == 1 && prompter.importReasons.Size() == 1);
    CHECK(prompter.importReasons[0] == AssetBrowserImportFailureReason::NoImporter &&
          prompter.FailedFile(0, "notes.txt") && prompter.importHidden == 0);
    CHECK(prompter.conflictAsked == 0);

    // 한 동작은 기록 하나다(undo 한 번에 모두 사라진다).
    REQUIRE(history.UndoCount() == 1 && history.PeekUndo()->steps.Size() == 5);
    CHECK(ShowsAs(AssetBrowserActions::HistoryLabel(env.allocator, history.PeekUndo(), true),
                  "Undo Import 5 Items"));
    REQUIRE(fixture.actions.Undo(fixture.done.Callback()));
    CHECK(scene.Entry("/Game/My_Rock") == nullptr && scene.Entry("/Game/Rock1") == nullptr);

    // `/Game` 밖은 동작 전체가 실패 알림이다.
    REQUIRE(fixture.actions.Import(files, "/Engine", fixture.done.Callback()));
    CHECK(!fixture.done.changed && prompter.failures.Size() == 1 &&
          prompter.failures[0] == AssetBrowserFailureKind::General && prompter.importShown == 1);
}

TEST(AssetBrowserActions_ImportConflicts) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ImportActionsScene fixture(env, "actions-import-conflict", "actions-import-conflict-engine",
                               true);
    REQUIRE(fixture.ready);
    SessionScene& scene = fixture.fixture.scene;
    FakePrompter& prompter = fixture.prompter;
    AssetBrowserActions& actions = fixture.actions;
    const editor::AssetOperationHistory& history = scene.session.History();
    String rock(env.allocator);
    REQUIRE(fixture.Put("Rock.trock", "value=1\n", rock));
    const StringView rockOnly[] = {rock.View()};
    REQUIRE(actions.Import(rockOnly, "/Game", fixture.done.Callback()));
    const AssetId rockId = fixture.IdAt("/Game/Rock");
    REQUIRE(!rockId.IsNull() && history.UndoCount() == 1);

    // Overwrite(같은 임포터의 소유 기록): 제자리 재임포트 — id 유지, 기록 없음.
    REQUIRE(fixture.Put("Rock.trock", "value=5\n", rock));
    prompter.Answer({{AssetBrowserImportChoice::Overwrite, false}});
    REQUIRE(actions.Import(rockOnly, "/Game", fixture.done.Callback()));
    CHECK(prompter.conflictAsked == 1 && prompter.lastOverwrite && !prompter.lastMore &&
          prompter.conflictPath.View() == "/Game/Rock");
    CHECK(fixture.IdAt("/Game/Rock") == rockId && fixture.fixture.ValueOf(rockId) == 5 &&
          fixture.done.Selected(0, "/Game/Rock") && history.UndoCount() == 1);

    // Skip은 아무것도 하지 않고 실패 줄도 없다. Keep Both는 Rock1이다.
    prompter.Answer({{AssetBrowserImportChoice::Skip, false}});
    REQUIRE(actions.Import(rockOnly, "/Game", fixture.done.Callback()));
    CHECK(!fixture.done.changed && prompter.importShown == 0);
    prompter.Answer({{AssetBrowserImportChoice::KeepBoth, false}});
    REQUIRE(actions.Import(rockOnly, "/Game", fixture.done.Callback()));
    CHECK(fixture.done.Selected(0, "/Game/Rock1") && fixture.IdAt("/Game/Rock") == rockId &&
          history.UndoCount() == 2);

    // Replace(소유 기록 아님): 옛 에셋은 휴지통으로, 같은 경로에 새로 — 기록 하나(삭제 + 임포트).
    String leaf(env.allocator);
    REQUIRE(fixture.Put("Leaf.trock", "value=7\n", leaf));
    const AssetId oldLeaf = fixture.IdAt("/Game/Leaf");
    const StringView leafOnly[] = {leaf.View()};
    prompter.Answer({{AssetBrowserImportChoice::Replace, false}});
    REQUIRE(actions.Import(leafOnly, "/Game", fixture.done.Callback()));
    CHECK(!prompter.lastOverwrite);
    const AssetId newLeaf = fixture.IdAt("/Game/Leaf");
    CHECK(!newLeaf.IsNull() && !(newLeaf == oldLeaf) && fixture.fixture.ValueOf(newLeaf) == 7);
    const editor::AssetOperationRecord* top = history.PeekUndo();
    REQUIRE(top != nullptr && top->steps.Size() == 2);
    CHECK(top->steps[0].kind == editor::AssetOperationKind::Delete &&
          top->steps[1].kind == editor::AssetOperationKind::Import);
    REQUIRE(actions.Undo(fixture.done.Callback()));
    CHECK(fixture.IdAt("/Game/Leaf") == oldLeaf);
    REQUIRE(actions.Redo(fixture.done.Callback()));
    CHECK(fixture.IdAt("/Game/Leaf") == newLeaf);

    // Replace가 참조로 거부되면(Hero가 Base를 참조) 새 임포트를 하지 않는다.
    String base(env.allocator);
    REQUIRE(fixture.Put("Base.trock", "value=1\n", base));
    const AssetId oldBase = fixture.IdAt("/Game/Base");
    const StringView baseOnly[] = {base.View()};
    const usize records = history.UndoCount();
    prompter.Answer({{AssetBrowserImportChoice::Replace, false}});
    REQUIRE(actions.Import(baseOnly, "/Game", fixture.done.Callback()));
    CHECK(fixture.IdAt("/Game/Base") == oldBase && history.UndoCount() == records);
    REQUIRE(prompter.importReasons.Size() == 1);
    CHECK(prompter.importReasons[0] == AssetBrowserImportFailureReason::Failed &&
          prompter.importDiagnostics[0] == AssetDiagnosticCode::ReferencedBy);

    // Replace의 새 임포트가 실패하면 옛 에셋이 되살아나고 삭제 단계가 기록에 남지 않는다.
    String villain(env.allocator);
    REQUIRE(fixture.Put("Villain.trock", "value=1\nopen=bogus\n", villain));
    const AssetId oldVillain = fixture.IdAt("/Game/Villain");
    const StringView villainOnly[] = {villain.View()};
    prompter.Answer({{AssetBrowserImportChoice::Replace, false}});
    REQUIRE(actions.Import(villainOnly, "/Game", fixture.done.Callback()));
    CHECK(fixture.IdAt("/Game/Villain") == oldVillain && history.UndoCount() == records);
    REQUIRE(prompter.importReasons.Size() == 1);
    CHECK(prompter.importReasons[0] == AssetBrowserImportFailureReason::Failed &&
          prompter.FailedFile(0, "Villain.trock"));

    // Cancel은 지금 파일과 남은 파일을 건너뛴다(앞의 것은 남는다).
    String fresh(env.allocator);
    REQUIRE(fixture.Put("Fresh.trock", "value=1\n", fresh));
    const StringView cancelFiles[] = {rock.View(), fresh.View()};
    prompter.Answer({{AssetBrowserImportChoice::Cancel, false}});
    REQUIRE(actions.Import(cancelFiles, "/Game", fixture.done.Callback()));
    CHECK(prompter.lastMore && scene.Entry("/Game/Fresh") == nullptr && !fixture.done.changed);

    // applyToAll Overwrite는 같은 갈래(Rock·Rock1 — 소유 기록)에만 쓰이고, 다른 갈래(Villain —
    // Replace)는 다시 묻는다.
    String rockOne(env.allocator);
    REQUIRE(fixture.Put("Rock1.trock", "value=9\n", rockOne));
    REQUIRE(fixture.Put("Villain.trock", "value=1\n", villain));
    const StringView allFiles[] = {rock.View(), rockOne.View(), villain.View()};
    const usize asked = prompter.conflictAsked;
    prompter.Answer(
        {{AssetBrowserImportChoice::Overwrite, true}, {AssetBrowserImportChoice::Skip, false}});
    REQUIRE(actions.Import(allFiles, "/Game", fixture.done.Callback()));
    CHECK(prompter.conflictAsked == asked + 2 && !prompter.lastOverwrite);
    CHECK(fixture.fixture.ValueOf(fixture.IdAt("/Game/Rock1")) == 9 &&
          fixture.IdAt("/Game/Villain") == oldVillain && fixture.done.select.Size() == 2);
}

TEST(AssetBrowserActions_ImportAliasAndDiscard) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ImportActionsScene fixture(env, "actions-import-discard", "actions-import-discard-engine",
                               true);
    REQUIRE(fixture.ready);
    SessionScene& scene = fixture.fixture.scene;
    EditorAssetSession& session = scene.session;
    EditorPackageSet& set = session.Packages();
    FakePrompter& prompter = fixture.prompter;
    AssetBrowserActions& actions = fixture.actions;
    AssetOperationReport report(env.allocator);

    // 별칭 점유(옮긴 Leaf의 옛 경로)는 묻지 않고 Keep Both다.
    REQUIRE(session.Move("/Game/Leaf", "/Game/Stone", report));
    String leaf(env.allocator);
    REQUIRE(fixture.Put("Leaf.trock", "value=1\n", leaf));
    const StringView leafOnly[] = {leaf.View()};
    REQUIRE(actions.Import(leafOnly, "/Game", fixture.done.Callback()));
    CHECK(prompter.conflictAsked == 0 && fixture.done.Selected(0, "/Game/Leaf1"));

    // Overwrite 대상 둘이 열린 dirty면 편집 버리기는 한 번만 묻는다.
    String rock(env.allocator);
    String rockOne(env.allocator);
    REQUIRE(fixture.Put("Rock.trock", "value=1\n", rock));
    REQUIRE(fixture.Put("Rock1.trock", "value=1\n", rockOne));
    const StringView pair[] = {rock.View(), rockOne.View()};
    REQUIRE(actions.Import(pair, "/Game", fixture.done.Callback()));
    const AssetId rockId = fixture.IdAt("/Game/Rock");
    const AssetId rockOneId = fixture.IdAt("/Game/Rock1");
    REQUIRE(!rockId.IsNull() && !rockOneId.IsNull());
    REQUIRE(set.Open(rockId) && set.MarkDirty(rockId) && set.Open(rockOneId) &&
            set.MarkDirty(rockOneId));
    REQUIRE(fixture.Put("Rock.trock", "value=4\n", rock));
    REQUIRE(fixture.Put("Rock1.trock", "value=6\n", rockOne));
    prompter.Answer({{AssetBrowserImportChoice::Overwrite, true}});
    REQUIRE(actions.Import(pair, "/Game", fixture.done.Callback()));
    CHECK(prompter.discardAsked == 1 && prompter.lastDirty == 1);
    CHECK(fixture.fixture.ValueOf(rockId) == 4 && fixture.fixture.ValueOf(rockOneId) == 6);

    // 아니오면 그 파일과 뒤의 dirty 파일 모두 UnsavedEdits 줄이다(다시 묻지 않는다).
    REQUIRE(set.MarkDirty(rockId) && set.MarkDirty(rockOneId));
    prompter.discardAnswer = false;
    prompter.Answer({{AssetBrowserImportChoice::Overwrite, true}});
    REQUIRE(actions.Import(pair, "/Game", fixture.done.Callback()));
    CHECK(prompter.discardAsked == 2 && prompter.importReasons.Size() == 2);
    CHECK(prompter.importReasons[0] == AssetBrowserImportFailureReason::UnsavedEdits &&
          prompter.importReasons[1] == AssetBrowserImportFailureReason::UnsavedEdits);
    const EditorPackageInfo* info = set.Find(rockId);
    CHECK(info != nullptr && info->dirty);

    // 재임포트: 기록 원본으로, 새 파일로, 소유 기록이 아닌 에셋은 실패 줄, dirty면 한 번 묻기.
    prompter.discardAnswer = true;
    REQUIRE(fixture.Put("Rock.trock", "value=8\n", rock));
    const StringView reimport[] = {"/Game/Rock", "/Game/Hero"};
    REQUIRE(actions.Reimport(reimport, fixture.done.Callback()));
    CHECK(prompter.discardAsked == 3 && fixture.done.Selected(0, "/Game/Rock") &&
          fixture.fixture.ValueOf(rockId) == 8);
    REQUIRE(prompter.importReasons.Size() == 1);
    CHECK(prompter.importReasons[0] == AssetBrowserImportFailureReason::Failed &&
          prompter.FailedFile(0, "/Game/Hero"));
    String other(env.allocator);
    REQUIRE(fixture.Put("Other.trock", "value=11\n", other));
    REQUIRE(actions.ReimportWithFile("/Game/Rock", other.View(), fixture.done.Callback()));
    CHECK(fixture.done.Selected(0, "/Game/Rock") && fixture.fixture.ValueOf(rockId) == 11 &&
          fixture.IdAt("/Game/Rock") == rockId);
}

TEST(AssetBrowserActions_ImportDeferredAnswers) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ImportActionsScene fixture(env, "actions-import-deferred", "actions-import-deferred-engine",
                               true);
    REQUIRE(fixture.ready);
    SessionScene& scene = fixture.fixture.scene;
    EditorAssetSession& session = scene.session;
    EditorPackageSet& set = session.Packages();
    FakePrompter& prompter = fixture.prompter;
    AssetBrowserActions& actions = fixture.actions;
    const editor::AssetOperationHistory& history = session.History();

    String rock(env.allocator);
    String rockOne(env.allocator);
    String fresh(env.allocator);
    REQUIRE(fixture.Put("Rock.trock", "value=1\n", rock));
    REQUIRE(fixture.Put("Rock1.trock", "value=1\n", rockOne));
    const StringView pair[] = {rock.View(), rockOne.View()};
    REQUIRE(actions.Import(pair, "/Game", fixture.done.Callback()));
    const AssetId rockId = fixture.IdAt("/Game/Rock");
    const AssetId rockOneId = fixture.IdAt("/Game/Rock1");
    REQUIRE(!rockId.IsNull() && !rockOneId.IsNull());
    const usize calls = fixture.done.calls;

    // 실제 대화상자처럼 답이 나중에 온다: 기다리는 동안 동작은 Busy, 묶음은 열려 있고, done은
    // 불리지 않는다. 답하면 다음 파일로 이어지고 applyToAll이 남은 충돌(Rock1)에 쓰인다.
    prompter.defer = true;
    REQUIRE(fixture.Put("Rock.trock", "value=4\n", rock));
    REQUIRE(fixture.Put("Rock1.trock", "value=6\n", rockOne));
    REQUIRE(fixture.Put("Fresh.trock", "value=2\n", fresh));
    const StringView triple[] = {rock.View(), rockOne.View(), fresh.View()};
    prompter.Answer({{AssetBrowserImportChoice::Overwrite, true}});
    REQUIRE(actions.Import(triple, "/Game", fixture.done.Callback()));
    CHECK(prompter.conflictAsked == 1 && prompter.lastMore && actions.IsBusy() &&
          session.GroupDepth() == 1 && fixture.done.calls == calls);
    REQUIRE(prompter.ReleaseConflict());
    CHECK(prompter.conflictAsked == 1 && !actions.IsBusy() && session.GroupDepth() == 0 &&
          fixture.done.calls == calls + 1);
    CHECK(fixture.fixture.ValueOf(rockId) == 4 && fixture.fixture.ValueOf(rockOneId) == 6 &&
          scene.Entry("/Game/Fresh") != nullptr && fixture.done.select.Size() == 3);

    // 편집 버리기 답이 미뤄진 Overwrite: 기다리는 동안 Busy, 답하면 이어서 끝난다.
    REQUIRE(set.Open(rockId) && set.MarkDirty(rockId));
    REQUIRE(fixture.Put("Rock.trock", "value=7\n", rock));
    const StringView rockOnly[] = {rock.View()};
    const usize discards = prompter.discardAsked;
    prompter.Answer({{AssetBrowserImportChoice::Overwrite, false}});
    REQUIRE(actions.Import(rockOnly, "/Game", fixture.done.Callback()));
    REQUIRE(prompter.ReleaseConflict());
    CHECK(prompter.discardAsked == discards + 1 && actions.IsBusy() && session.GroupDepth() == 1 &&
          fixture.done.calls == calls + 1);
    REQUIRE(prompter.ReleaseDiscard());
    CHECK(!actions.IsBusy() && session.GroupDepth() == 0 && fixture.done.calls == calls + 2 &&
          fixture.fixture.ValueOf(rockId) == 7 && fixture.IdAt("/Game/Rock") == rockId);

    // 재임포트의 편집 버리기 답이 미뤄진 경우: 묶음 없이 기다렸다가 이어진다.
    REQUIRE(set.MarkDirty(rockId));
    REQUIRE(fixture.Put("Rock.trock", "value=9\n", rock));
    const usize records = history.UndoCount();
    const StringView reimport[] = {"/Game/Rock"};
    REQUIRE(actions.Reimport(reimport, fixture.done.Callback()));
    CHECK(prompter.discardAsked == discards + 2 && actions.IsBusy() && session.GroupDepth() == 0 &&
          fixture.done.calls == calls + 2);
    REQUIRE(prompter.ReleaseDiscard());
    CHECK(!actions.IsBusy() && fixture.done.calls == calls + 3 &&
          fixture.fixture.ValueOf(rockId) == 9 && history.UndoCount() == records);
}

// 임포트·재임포트 진행 창(23.9절 ST8c5): 바퀴마다 Blocking 작업 하나(제목·취소 가능 여부),
// 물음을 기다리기 직전 Cancel은 답한 파일 뒤 남은 파일을 건너뛰고 새 작업을 열지 않는다.
TEST(AssetBrowserActions_ImportProgress) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ImportProgressHub hub(env.allocator);
    REQUIRE(hub.ready);
    ImportActionsScene fixture(env, "actions-import-progress", "actions-import-progress-engine",
                               true);
    REQUIRE(fixture.ready);
    SessionScene& scene = fixture.fixture.scene;
    FakePrompter& prompter = fixture.prompter;
    AssetBrowserActions& actions = fixture.actions;

    // 셋은 취소 가능한 "Importing" 작업 하나로 끝난다.
    String first(env.allocator);
    String second(env.allocator);
    String third(env.allocator);
    REQUIRE(fixture.Put("First.trock", "value=1\n", first) &&
            fixture.Put("Second.trock", "value=2\n", second) &&
            fixture.Put("Third.trock", "value=3\n", third));
    const StringView triple[] = {first.View(), second.View(), third.View()};
    REQUIRE(actions.Import(triple, "/Game", fixture.done.Callback()));
    REQUIRE(hub.Pull());
    const ProgressEvent* begun = hub.First(ProgressEventKind::Begin);
    const ProgressEvent* ended = hub.First(ProgressEventKind::End);
    CHECK(hub.Count(ProgressEventKind::Begin) == 1 && hub.Count(ProgressEventKind::End) == 1);
    REQUIRE(begun != nullptr && ended != nullptr);
    CHECK(ShowsAs(begun->title, "Importing") &&
          begun->presentation == ProgressPresentation::Blocking &&
          begun->cancel == ProgressCancel::UserCancellable && begun->parent == NoProgressTask);
    CHECK(ended->id == begun->id && ended->outcome == ProgressOutcome::Succeeded);
    CHECK(scene.Entry("/Game/First") != nullptr && scene.Entry("/Game/Second") != nullptr &&
          scene.Entry("/Game/Third") != nullptr);

    // 하나는 취소할 수 없다(UE — 임포터 정책, 기본 거짓).
    String single(env.allocator);
    REQUIRE(fixture.Put("Single.trock", "value=4\n", single));
    const StringView one[] = {single.View()};
    REQUIRE(actions.Import(one, "/Game", fixture.done.Callback()));
    REQUIRE(hub.Pull());
    begun = hub.First(ProgressEventKind::Begin);
    REQUIRE(begun != nullptr);
    CHECK(begun->cancel == ProgressCancel::NotCancellable);

    // 첫 파일의 충돌 물음이 열리기 직전 Cancel: 그 바퀴는 Cancelled로 끝나고, 답한 첫 파일은
    // 임포트되며(Keep Both) 남은 둘은 건너뛰고 새 작업은 없다.
    String fourth(env.allocator);
    String fifth(env.allocator);
    REQUIRE(fixture.Put("Fourth.trock", "value=5\n", fourth) &&
            fixture.Put("Fifth.trock", "value=6\n", fifth));
    usize cancelled = 0;
    prompter.defer = true;
    prompter.onConflict = Delegate<void()>::CreateLambda(
        [&hub, &cancelled]() noexcept { cancelled = hub.CancelBlocking(); });
    prompter.Answer({{AssetBrowserImportChoice::KeepBoth, false}});
    const StringView conflicted[] = {first.View(), fourth.View(), fifth.View()};
    REQUIRE(actions.Import(conflicted, "/Game", fixture.done.Callback()));
    CHECK(cancelled == 1 && actions.IsBusy());
    REQUIRE(hub.Pull());
    ended = hub.First(ProgressEventKind::End);
    REQUIRE(ended != nullptr);
    CHECK(ended->outcome == ProgressOutcome::Cancelled);
    REQUIRE(prompter.ReleaseConflict());
    REQUIRE(hub.Pull());
    CHECK(!actions.IsBusy() && hub.Count(ProgressEventKind::Begin) == 0);
    CHECK(scene.Entry("/Game/First1") != nullptr && scene.Entry("/Game/Fourth") == nullptr &&
          scene.Entry("/Game/Fifth") == nullptr);
    prompter.defer = false;

    // 재임포트 둘은 취소 가능한 "Reimporting..." 작업 하나다.
    const StringView reimport[] = {"/Game/First", "/Game/Second"};
    REQUIRE(actions.Reimport(reimport, fixture.done.Callback()));
    REQUIRE(hub.Pull());
    begun = hub.First(ProgressEventKind::Begin);
    ended = hub.First(ProgressEventKind::End);
    REQUIRE(begun != nullptr && ended != nullptr);
    CHECK(ShowsAs(begun->title, "Reimporting...") &&
          begun->cancel == ProgressCancel::UserCancellable &&
          ended->outcome == ProgressOutcome::Succeeded);

    // 재임포트 첫 에셋의 편집 버리기 물음이 열리기 직전 Cancel: 계수는 0/3·문구는 첫 에셋, 예로
    // 답한 첫 에셋은 재임포트되고 남은 둘은 건너뛴다(23.9절 3).
    const AssetId firstId = fixture.IdAt("/Game/First");
    const AssetId secondId = fixture.IdAt("/Game/Second");
    const AssetId thirdId = fixture.IdAt("/Game/Third");
    EditorPackageSet& set = scene.session.Packages();
    REQUIRE(set.Open(firstId) && set.MarkDirty(firstId));
    REQUIRE(fixture.Put("First.trock", "value=11\n", first) &&
            fixture.Put("Second.trock", "value=12\n", second) &&
            fixture.Put("Third.trock", "value=13\n", third));
    bool seenLive = false;
    usize discardCancelled = 0;
    prompter.defer = true;
    prompter.discardAnswer = true;
    prompter.beforeDiscardAnswer =
        Delegate<void()>::CreateLambda([&hub, &seenLive, &discardCancelled]() noexcept {
            if (hub.Pull()) {
                const ProgressTaskView* live = hub.LiveBlocking();
                seenLive = live != nullptr && live->done == 0 && live->total == 3 &&
                           ShowsAs(live->taskMessage, "Reimporting \"First\"...");
            }

            discardCancelled = hub.CancelBlocking();
        });
    const StringView reimportAll[] = {"/Game/First", "/Game/Second", "/Game/Third"};
    REQUIRE(actions.Reimport(reimportAll, fixture.done.Callback()));
    CHECK(seenLive && discardCancelled == 1 && actions.IsBusy());
    REQUIRE(prompter.ReleaseDiscard());
    REQUIRE(hub.Pull());
    CHECK(!actions.IsBusy() && hub.Count(ProgressEventKind::Begin) == 0);
    CHECK(fixture.fixture.ValueOf(firstId) == 11 && fixture.fixture.ValueOf(secondId) == 2 &&
          fixture.fixture.ValueOf(thirdId) == 3);
    prompter.defer = false;

    // 충돌 물음이 그 자리에서 답하면(대화상자를 못 연 prompter) 바퀴가 이어 돈다: 작업 하나이고
    // done(결과 처리)보다 먼저 끝난다(23.9절 1).
    String sixth(env.allocator);
    REQUIRE(fixture.Put("Sixth.trock", "value=7\n", sixth));
    REQUIRE(hub.Pull());
    usize begunAtDone = 0;
    usize endedAtDone = 0;
    usize doneCalls = 0;
    prompter.Answer({{AssetBrowserImportChoice::KeepBoth, true}});
    const StringView inline3[] = {first.View(), second.View(), sixth.View()};
    REQUIRE(actions.Import(inline3, "/Game",
                           AssetBrowserActions::DoneCallback::CreateLambda(
                               [&hub, &begunAtDone, &endedAtDone,
                                &doneCalls](const AssetBrowserActionResult&) noexcept {
                                   ++doneCalls;
                                   if (hub.Pull()) {
                                       begunAtDone = hub.Count(ProgressEventKind::Begin);
                                       endedAtDone = hub.Count(ProgressEventKind::End);
                                   }
                               })));
    CHECK(doneCalls == 1 && begunAtDone == 1 && endedAtDone == 1 && !actions.IsBusy());
    CHECK(scene.Entry("/Game/Sixth") != nullptr && scene.Entry("/Game/Second1") != nullptr);
}

TEST(AssetBrowserActions_CountImportableFiles) {
    AssetEnv env;
    REQUIRE(env.Ready());
    AssetImporterTable table(env.allocator, env.types);
    TestImporter rock(TestImporterInfo());
    auto token = table.Register(rock);
    REQUIRE(token);
    const auto count = [&](std::initializer_list<StringView> names) noexcept {
        Array<String> paths(env.allocator);
        for (const StringView name : names) {
            String path(env.allocator);
            if (!path.TryAssign(name) || !paths.TryPushBack(Move(path))) {
                return NumericLimits<usize>::Max();
            }
        }

        return AssetBrowserActions::CountImportableFiles(table, paths.View());
    };

    CHECK(count({}) == 0);
    // 확장자는 대소문자를 가리지 않고, 두 구분자 모두 마지막 성분만 본다.
    CHECK(count({"D:/Art/Rock.trock", "D:\\Art\\Stone.TROCK"}) == 2);
    // 이름 안 점은 마지막 점만 본다. 모르는 확장자·확장자 없음·끝 점은 세지 않는다.
    CHECK(count({"D:/Art/Rock.v2.trock", "D:/Art/Rock.trock.txt"}) == 1);
    CHECK(count({"D:/Art/Rock", "D:/Art/Rock.", "D:/Art/Notes.txt"}) == 0);
    // 디렉터리 이름은 확장자가 없다(점 있는 부모는 보지 않는다).
    CHECK(count({"D:/Art.v2/Rocks", "D:/Art.trock/Rocks"}) == 0);
}

// 폴더 삭제 기록 제목(36장 36.3절 11): 대상 폴더(다른 폴더 단계 아래가 아닌 것)만 센다. 대상이
// 하나면 그 이름, 여럿이면 수다(안의 에셋·하위 폴더 단계와 이름 접두만 같은 형제는 대상이다).
TEST(AssetBrowserActions_DeleteFolderLabel) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Allocator& allocator = env.allocator;
    editor::AssetOperationRecord record(allocator);
    const auto add = [&](editor::AssetOperationKind kind, StringView path) noexcept {
        editor::AssetOperationStep step(allocator);
        step.kind = kind;
        return step.before.TryAssign(path) && record.steps.TryPushBack(Move(step));
    };
    REQUIRE(add(editor::AssetOperationKind::Delete, "/Game/Box/Leaf"));
    REQUIRE(add(editor::AssetOperationKind::RemoveFolder, "/Game/Box/Inner"));
    REQUIRE(add(editor::AssetOperationKind::RemoveFolder, "/Game/Box"));
    CHECK(ShowsAs(AssetBrowserActions::HistoryLabel(allocator, &record, true),
                  "Undo Delete Folder 'Box'"));
    REQUIRE(add(editor::AssetOperationKind::RemoveFolder, "/Game/Boxes"));
    CHECK(ShowsAs(AssetBrowserActions::HistoryLabel(allocator, &record, false),
                  "Redo Delete Folder 2 Items"));
}

// 폴더 삭제 흐름(36장 36.3절 12 — UE AssetViewUtils::DeleteFolders): 빈 폴더만이면 묻지 않고
// 깊은 것부터 지운다. 에셋이 든 폴더는 폴더 확인(하나면 전체 경로, 여럿이면 수 — 다른 대상의 자손은
// 빠진다) 뒤 에셋 삭제 확인을 묻고, 어느 쪽이든 취소하면 아무것도 지우지 않는다. 모두 지우면 기록
// 하나("Delete Folder")이고 undo가 에셋·디렉터리를 되살린다. 바깥 참조자면 Force, 열린 dirty는 편집
// 버리기를 묻는다. 에셋 지우기가 실패하면 폴더는 남는다. 에셋이 아닌 파일·저장하지 않은 새 에셋이
// 남은 폴더와 그 조상은 남고 실패 알림은 없다. `/Engine`·마운트 뿌리·빈 목록은 실패 알림이다.
TEST(AssetBrowserActions_DeleteFolder) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ActionsScene fixture(env, "actions-delete-folder", "actions-delete-folder-engine");
    REQUIRE(fixture.ready);
    SessionScene& scene = fixture.scene;
    EditorAssetSession& session = scene.session;
    FakePrompter& prompter = fixture.prompter;
    const editor::AssetOperationHistory& history = session.History();
    AssetOperationReport report(env.allocator);

    // 빈 폴더만이면 묻지 않고 깊은 것부터 지운다(기록 하나 — 대상 이름).
    REQUIRE(session.AddFolder("/Game/Empty/Sub"));
    const StringView empty[] = {"/Game/Empty"};
    REQUIRE(fixture.actions.DeleteFolders(empty, fixture.done.Callback()));
    CHECK(prompter.folderAsked == 0 && prompter.deleteAsked == 0 && fixture.done.calls == 1 &&
          fixture.done.changed && fixture.done.select.IsEmpty() && !fixture.actions.IsBusy());
    CHECK(!FolderOnDisk(scene.ContentPath("Empty").View()));
    const editor::AssetOperationRecord* top = history.PeekUndo();
    REQUIRE(top != nullptr && top->steps.Size() == 2);
    CHECK(top->steps[0].before.View() == "/Game/Empty/Sub" &&
          top->steps[1].before.View() == "/Game/Empty");
    CHECK(ShowsAs(AssetBrowserActions::HistoryLabel(env.allocator, top, true),
                  "Undo Delete Folder 'Empty'"));
    REQUIRE(fixture.actions.Undo(fixture.done.Callback()));
    CHECK(FolderOnDisk(scene.ContentPath("Empty/Sub").View()));

    // 에셋이 든 폴더 둘: Box(Leaf, Inner/Villain), Other(Hero — Villain이 참조하지만 같이 지운다).
    REQUIRE(session.AddFolder("/Game/Box/Inner"));
    REQUIRE(session.AddFolder("/Game/Other"));
    REQUIRE(session.Move("/Game/Leaf", "/Game/Box/Leaf", report));
    REQUIRE(session.Move("/Game/Villain", "/Game/Box/Inner/Villain", report));
    REQUIRE(session.Move("/Game/Hero", "/Game/Other/Hero", report));

    // 폴더 확인에서 아니오면 아무것도 지우지 않는다(하나면 전체 경로).
    prompter.folderAnswer = false;
    const StringView box[] = {"/Game/Box"};
    REQUIRE(fixture.actions.DeleteFolders(box, fixture.done.Callback()));
    CHECK(prompter.folderAsked == 1 && prompter.lastFolderCount == 1 &&
          prompter.lastFolderPath.View() == "/Game/Box" && prompter.deleteAsked == 0);
    CHECK(!fixture.done.changed && scene.Entry("/Game/Box/Leaf") != nullptr &&
          FolderOnDisk(scene.ContentPath("Box").View()));

    // 에셋 삭제 확인에서 취소해도 아무것도 지우지 않는다(물음 둘 — UE와 같다).
    prompter.folderAnswer = true;
    prompter.deleteChoice = AssetBrowserDeleteChoice::Cancel;
    REQUIRE(fixture.actions.DeleteFolders(box, fixture.done.Callback()));
    CHECK(prompter.folderAsked == 2 && prompter.deleteAsked == 1 && prompter.lastCount == 2 &&
          !prompter.lastReferenced && !fixture.done.changed &&
          scene.Entry("/Game/Box/Inner/Villain") != nullptr);

    // 대상 셋(Inner는 Box 자손이라 빠진다) → 물음은 수 2, 에셋 셋 → 모두 지우고 기록 하나.
    prompter.deleteChoice = AssetBrowserDeleteChoice::Delete;
    const StringView targets[] = {"/Game/Box", "/Game/Box/Inner", "/Game/Other"};
    const usize undoCount = history.UndoCount();
    const usize failures = prompter.failures.Size();
    REQUIRE(fixture.actions.DeleteFolders(targets, fixture.done.Callback()));
    CHECK(prompter.folderAsked == 3 && prompter.lastFolderCount == 2 && prompter.lastCount == 3 &&
          !prompter.lastReferenced && prompter.failures.Size() == failures);
    CHECK(fixture.done.changed && fixture.done.select.IsEmpty() &&
          scene.Entry("/Game/Box/Leaf") == nullptr &&
          scene.Entry("/Game/Box/Inner/Villain") == nullptr &&
          scene.Entry("/Game/Other/Hero") == nullptr);
    CHECK(!FolderOnDisk(scene.ContentPath("Box").View()) &&
          !FolderOnDisk(scene.ContentPath("Other").View()));
    REQUIRE(history.UndoCount() == undoCount + 1);
    top = history.PeekUndo();
    REQUIRE(top != nullptr && top->steps.Size() == 6);
    CHECK(top->steps[3].kind == editor::AssetOperationKind::RemoveFolder &&
          top->steps[3].before.View() == "/Game/Box/Inner");
    CHECK(ShowsAs(AssetBrowserActions::HistoryLabel(env.allocator, top, true),
                  "Undo Delete Folder 2 Items"));

    // undo는 에셋과 디렉터리를 되살린다.
    REQUIRE(fixture.actions.Undo(fixture.done.Callback()));
    CHECK(scene.Entry("/Game/Box/Leaf") != nullptr &&
          scene.Entry("/Game/Box/Inner/Villain") != nullptr &&
          scene.Entry("/Game/Other/Hero") != nullptr &&
          FolderOnDisk(scene.ContentPath("Box/Inner").View()) &&
          FolderOnDisk(scene.ContentPath("Other").View()));

    // 바깥 참조자(Villain → Hero)면 에셋 삭제 확인이 Force다.
    prompter.deleteChoice = AssetBrowserDeleteChoice::Cancel;
    const StringView other[] = {"/Game/Other"};
    REQUIRE(fixture.actions.DeleteFolders(other, fixture.done.Callback()));
    CHECK(prompter.lastReferenced && prompter.lastForce && prompter.referencers.Size() == 1 &&
          prompter.referencers[0].View() == "/Game/Box/Inner/Villain" &&
          scene.Entry("/Game/Other/Hero") != nullptr);

    // 에셋 지우기가 실패하면 폴더는 그대로다(확인 사이 Leaf가 밖으로 옮겨졌다 — 실패 알림). 경로
    // 순으로 먼저 지운 Villain은 기록에 남고 undo가 되살린다.
    prompter.deleteChoice = AssetBrowserDeleteChoice::Delete;
    prompter.beforeDeleteAnswer = Delegate<void()>::CreateLambda([&session, &report]() noexcept {
        (void)session.Move("/Game/Box/Leaf", "/Game/Leaf", report);
    });
    REQUIRE(fixture.actions.DeleteFolders(box, fixture.done.Callback()));
    CHECK(prompter.failures.Size() == failures + 1 &&
          FolderOnDisk(scene.ContentPath("Box/Inner").View()) &&
          scene.Entry("/Game/Leaf") != nullptr &&
          scene.Entry("/Game/Box/Inner/Villain") == nullptr);
    REQUIRE(history.PeekUndo() != nullptr && history.PeekUndo()->steps.Size() == 1);
    REQUIRE(fixture.actions.Undo(fixture.done.Callback()));
    REQUIRE(scene.Entry("/Game/Box/Inner/Villain") != nullptr);

    // 열린 dirty는 편집 버리기를 묻는다(아니오면 그대로).
    const AssetId villain = FixedId(VillainId);
    REQUIRE(session.Packages().Open(villain) && session.Packages().MarkDirty(villain));
    prompter.discardAnswer = false;
    const usize discardAsked = prompter.discardAsked;
    REQUIRE(fixture.actions.DeleteFolders(box, fixture.done.Callback()));
    CHECK(prompter.discardAsked == discardAsked + 1 && !fixture.done.changed &&
          scene.Entry("/Game/Box/Inner/Villain") != nullptr);
    prompter.discardAnswer = true;

    // 에셋이 아닌 파일이 남은 폴더와 그 조상은 남는다(실패 알림 없음 — Warning). 형제 빈 폴더는
    // 지운다.
    const uint8 notes[] = {'n', 'o', 't', 'e'};
    REQUIRE(session.AddFolder("/Game/Notes/Deep"));
    REQUIRE(session.AddFolder("/Game/Notes/Clean"));
    REQUIRE(WriteContentFile(env.allocator, scene.project, "Notes/Deep/readme.txt",
                             Span<const uint8>(notes)));
    const usize failuresNotes = prompter.failures.Size();
    const StringView notesFolder[] = {"/Game/Notes"};
    REQUIRE(fixture.actions.DeleteFolders(notesFolder, fixture.done.Callback()));
    CHECK(fixture.done.changed && prompter.failures.Size() == failuresNotes &&
          !FolderOnDisk(scene.ContentPath("Notes/Clean").View()) &&
          FolderOnDisk(scene.ContentPath("Notes/Deep").View()) &&
          FolderOnDisk(scene.ContentPath("Notes").View()));

    // 저장하지 않은 새 에셋이 든 폴더도 남는다.
    REQUIRE(session.AddFolder("/Game/Pending"));
    auto fresh = ParseLogicalPath(env.allocator, "/Game/Pending/Fresh");
    REQUIRE(fresh);
    REQUIRE(session.Packages().Create(fresh.Value(), GeneratedType<EditableAsset>::Id(),
                                      FixedId(ActionsPendingFolderId)));
    const StringView pending[] = {"/Game/Pending"};
    REQUIRE(fixture.actions.DeleteFolders(pending, fixture.done.Callback()));
    CHECK(!fixture.done.changed && prompter.failures.Size() == failuresNotes &&
          FolderOnDisk(scene.ContentPath("Pending").View()));

    // `/Engine`·마운트 뿌리·빈 목록·색인 폴더 기록 없음은 실패 알림이다.
    const StringView engine[] = {"/Engine/Props"};
    const StringView root[] = {"/Game"};
    REQUIRE(fixture.actions.DeleteFolders(engine, fixture.done.Callback()));
    REQUIRE(fixture.actions.DeleteFolders(root, fixture.done.Callback()));
    REQUIRE(fixture.actions.DeleteFolders({}, fixture.done.Callback()));
    const StringView never[] = {"/Game/NeverMade"};
    REQUIRE(fixture.actions.DeleteFolders(never, fixture.done.Callback()));
    CHECK(prompter.failures.Size() == failuresNotes + 4 && !fixture.done.changed &&
          !fixture.actions.IsBusy());
}

// Advanced Copy 흐름이다(36장 36.3절 23): 보고 대화상자를 여는 동안 바쁘고 Cancel은 아무것도
// 바꾸지 않는다. OK면 켠 행만 Find/Replace한 상대 대상으로 복사하고 사본끼리의 참조를 사본으로
// 고친다(기록 하나 — Undo는 사본을 모두 지운다). 켠 행 없는 OK·잘못된 대상·빈 입력·풀 수 없는
// 대상은 바뀌지 않는다.
TEST(AssetBrowserActions_AdvancedCopy) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ActionsScene fixture(env, "actions-advanced-copy", "actions-advanced-copy-engine");
    REQUIRE(fixture.ready);
    SessionScene& scene = fixture.scene;
    FakePrompter& prompter = fixture.prompter;
    const editor::AssetOperationHistory& history = scene.session.History();
    REQUIRE(scene.session.AddFolder("/Game/Shelf"));
    const usize before = history.UndoCount();

    // 보고 동안 바쁘다(다른 동작은 Busy). 계획은 Villain 하나가 맨 위(켜짐), 의존은 꺼짐이다.
    prompter.defer = true;
    const StringView villain[] = {"/Game/Villain"};
    REQUIRE(fixture.actions.AdvancedCopy(villain, "/Game/Shelf", fixture.done.Callback()));
    REQUIRE(prompter.advancedAsked == 1 && prompter.advancedPlan != nullptr);
    editor::AssetAdvancedCopyPlan& plan = *prompter.advancedPlan;
    CHECK(fixture.actions.IsBusy() && prompter.advancedTarget.View() == "/Game/Shelf" &&
          prompter.advancedPathCount == 1 && prompter.advancedIndex != nullptr);
    REQUIRE(plan.Roots().Size() == 1 && plan.RowCount() == 4);
    CHECK(plan.Row(plan.Roots()[0]).source.View() == "/Game/Villain" &&
          plan.Row(plan.Roots()[0]).checked && plan.GeneratesDependencies());
    uint32 heroRow = static_cast<uint32>(plan.RowCount());
    for (usize row = 0; row < plan.RowCount(); ++row) {
        if (plan.Row(row).source.View() == "/Game/Hero") {
            heroRow = static_cast<uint32>(row);
        }

        CHECK(plan.Row(row).checked == (row == plan.Roots()[0]));
    }

    REQUIRE(heroRow < plan.RowCount());
    auto busy = fixture.actions.CopyTo(villain, "/Game/Shelf", fixture.done.Callback());
    CHECK(!busy && busy.Error() == ErrorCode::Busy);

    // Cancel: 끝 콜백만, 아무것도 바뀌지 않는다.
    CHECK(prompter.ReleaseAdvanced(false, "", ""));
    CHECK(!fixture.actions.IsBusy() && fixture.done.calls == 1 && !fixture.done.changed &&
          scene.Entry("/Game/Shelf/Villain") == nullptr && history.UndoCount() == before);

    // OK: Villain과 의존 Hero를 켜고(Base·Derived는 끔) "villain"을 "Boss"로 바꾼다(대소문자 무시).
    REQUIRE(fixture.actions.AdvancedCopy(villain, "/Game/Shelf", fixture.done.Callback()));
    REQUIRE(prompter.advancedPlan == &plan);
    plan.SetChecked(heroRow, true, false);
    CHECK(prompter.ReleaseAdvanced(true, "villain", "Boss"));
    CHECK(!fixture.actions.IsBusy() && fixture.done.calls == 2 && fixture.done.changed);
    const bool bossSelected = fixture.done.Selected(0, "/Game/Shelf/Boss") ||
                              fixture.done.Selected(1, "/Game/Shelf/Boss");
    const bool heroSelected = fixture.done.Selected(0, "/Game/Shelf/Hero") ||
                              fixture.done.Selected(1, "/Game/Shelf/Hero");
    CHECK(fixture.done.select.Size() == 2 && bossSelected && heroSelected);
    const AssetIndexEntry* boss = scene.Entry("/Game/Shelf/Boss");
    const AssetIndexEntry* hero = scene.Entry("/Game/Shelf/Hero");
    REQUIRE(boss != nullptr && hero != nullptr);
    CHECK(boss->id != FixedId(VillainId) && hero->id != FixedId(HeroId) &&
          scene.Entry("/Game/Shelf/Base") == nullptr &&
          scene.Entry("/Game/Shelf/Derived") == nullptr &&
          scene.Entry("/Game/Villain") != nullptr && scene.Entry("/Game/Hero") != nullptr);
    // 참조: 사본 Boss → 사본 Hero, 사본 Hero → 원래 Base(켜지 않음), 원래 Villain → 원래 Hero.
    const auto hardTarget = [&](AssetId id, AssetId expected) noexcept {
        Array<const PackageDependencyEntry*> found(env.allocator);
        if (!scene.session.Service().Index().Dependencies(
                id, DependencyKindBit(PackageDependencyKind::Hard), found)) {
            return false;
        }

        return found.Size() == 1 && found[0]->asset == expected;
    };
    CHECK(hardTarget(boss->id, hero->id));
    CHECK(hardTarget(hero->id, FixedId(BaseId)));
    CHECK(hardTarget(FixedId(VillainId), FixedId(HeroId)));
    REQUIRE(history.UndoCount() == before + 1 && history.PeekUndo()->steps.Size() == 2);

    // Undo는 사본 둘을 지운다(원본은 남는다).
    prompter.defer = false;
    REQUIRE(fixture.actions.Undo(fixture.done.Callback()));
    CHECK(fixture.done.changed && scene.Entry("/Game/Shelf/Boss") == nullptr &&
          scene.Entry("/Game/Shelf/Hero") == nullptr && scene.Entry("/Game/Villain") != nullptr &&
          scene.Entry("/Game/Hero") != nullptr);
    const usize afterUndo = history.UndoCount();

    // 켠 행이 없는 OK는 계약 위반(Error 로그)이고 아무것도 바꾸지 않는다.
    prompter.defer = true;
    REQUIRE(fixture.actions.AdvancedCopy(villain, "/Game/Shelf", fixture.done.Callback()));
    plan.SetChecked(plan.Roots()[0], false, true);
    CHECK(!plan.HasChecked());
    CHECK(prompter.ReleaseAdvanced(true, "", ""));
    CHECK(!fixture.actions.IsBusy() && !fixture.done.changed &&
          scene.Entry("/Game/Shelf/Villain") == nullptr && history.UndoCount() == afterUndo);

    // 바꾼 대상이 경로 규칙을 어기면(빈 이름) 실패 알림이고 바뀌지 않는다.
    const usize failures = prompter.failures.Size();
    REQUIRE(fixture.actions.AdvancedCopy(villain, "/Game/Shelf", fixture.done.Callback()));
    CHECK(prompter.ReleaseAdvanced(true, "Villain", ""));
    CHECK(!fixture.actions.IsBusy() && !fixture.done.changed &&
          prompter.failures.Size() == failures + 1 && history.UndoCount() == afterUndo);

    // `/Game` 밖 대상·빈 입력은 보고를 열지 않고 실패 알림이다.
    prompter.defer = false;
    const usize asked = prompter.advancedAsked;
    REQUIRE(fixture.actions.AdvancedCopy(villain, "/Engine/Rocks", fixture.done.Callback()));
    CHECK(!fixture.done.changed && prompter.failures.Size() == failures + 2);
    const Span<const StringView> none;
    REQUIRE(fixture.actions.AdvancedCopy(none, "/Game/Shelf", fixture.done.Callback()));
    CHECK(!fixture.done.changed && prompter.failures.Size() == failures + 3 &&
          prompter.advancedAsked == asked && !fixture.actions.IsBusy() &&
          history.UndoCount() == afterUndo);

    // 바로 답하는 prompter의 Cancel(advancedOk 거짓)도 바쁨을 푼다.
    REQUIRE(fixture.actions.AdvancedCopy(villain, "/Game/Shelf", fixture.done.Callback()));
    CHECK(prompter.advancedAsked == asked + 1 && !fixture.actions.IsBusy() &&
          !fixture.done.changed && scene.Entry("/Game/Shelf/Villain") == nullptr);
}

} // namespace asset_browser_actions_tests_file

#endif
