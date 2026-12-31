#pragma once

#include "../../EditorBackend/Tests/EditorAssetImportTestSupport.h"
#include "../../EditorBackend/Tests/EditorAssetSessionTestSupport.h"
#include "../Private/Actions/AssetBrowserActions.h"

#include <AssetDatabase/AssetImportPreview.h>
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Localization/TextContext.h>
#include <Progress/ProgressHub.h>
#include <Progress/ProgressSnapshot.h>

// Asset Browser 조작 흐름 시험의 도우미다(Docs/Design/RocksStrata 22.5절 ST8a5b 10·23.10절 9): 답을
// 미리 정하는 가짜 prompter, 끝난 결과 받기, 시험 임포터 장면, 진행 hub.
#if ROCKS_WITH_EDITOR_DATA

namespace rocks::asset_browser_actions_test {

using namespace rocks::asset_test;
using namespace rocks::asset_database_test;
using namespace rocks::editor_set_test;
using namespace rocks::editor_session_test;
using namespace rocks::import_test;
using namespace rocks::editor;

// 임포트 창 답 하나다. flip이면 처음 시퀀스 선택을 뒤집고, choice가 0 이상이면 첫 칸에서 그 후보를
// 고른다.
struct FakeOptionsAnswer {
    bool proceed = true;
    bool flip = false;
    int32 choice = -1;
    bool applyToAll = false;
};

// 답을 미리 정해 두는 가짜 prompter다(defer면 콜백을 쥐고 답하지 않는다).
class FakePrompter final : public AssetBrowserPrompter {
public:
    explicit FakePrompter(Allocator& allocator) noexcept
        : lastFolderPath(allocator), referencers(allocator), failures(allocator),
          failurePaths(allocator), conflictAnswers(allocator), conflictPath(allocator),
          importReasons(allocator), importSources(allocator), importDiagnostics(allocator),
          missingImporter(allocator), optionsAnswers(allocator), lastSinglePath(allocator),
          lastSequencePath(allocator), advancedTarget(allocator) {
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

    void ChooseImportOptions(const AssetBrowserImportOptionsQuestion& question,
                             ImportOptionsCallback&& onAnswer) noexcept override {
        ++optionsAsked;
        Delegate<void()> opening = Move(onOptions);
        (void)opening.ExecuteIfBound();
        lastOptions = question.options;
        lastFileCount = question.fileCount;
        lastCanSequence = question.canSequence;
        lastSequence = question.sequence;
        applyOffered += question.canApplyToAll ? 1 : 0;
        lastCanApply = question.canApplyToAll;
        lastApply = question.applyToAll;
        lastSelected = question.options->rows[0].selected;
        lastDefault = question.options->rows[0].defaultChoice;
        (void)lastSinglePath.TryAssign(question.singlePath);
        (void)lastSequencePath.TryAssign(question.sequencePath);
        // 답이 다 떨어지면 처음 값 그대로 가져온다.
        const FakeOptionsAnswer answer = nextOptions < optionsAnswers.Size()
                                             ? optionsAnswers[nextOptions++]
                                             : FakeOptionsAnswer{};
        if (answer.choice >= 0) {
            question.options->rows[0].selected = static_cast<usize>(answer.choice);
        }

        pendingOptions = {.proceed = answer.proceed,
                          .sequence = answer.flip != question.sequence,
                          .applyToAll = answer.applyToAll};
        if (defer) {
            pendingOptionsAnswer = Move(onAnswer);
            return;
        }

        (void)onAnswer.ExecuteIfBound(pendingOptions);
    }

    // 다음 임포트 창 답들을 정한다(앞에서부터 하나씩 쓴다).
    void AnswerOptions(std::initializer_list<FakeOptionsAnswer> answers) noexcept {
        optionsAnswers.Clear();
        nextOptions = 0;
        for (const FakeOptionsAnswer& answer : answers) {
            (void)optionsAnswers.TryPushBack(answer);
        }
    }

    // 미룬 임포트 창 답을 지금 준다(한 번 쓰고 지운다).
    bool ReleaseOptions() noexcept {
        ImportOptionsCallback callback = Move(pendingOptionsAnswer);
        return callback.ExecuteIfBound(pendingOptions);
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
            (void)missingImporter.TryAssign(failure.missingImporter);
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
    // 마지막 실패 줄의 없는 임포터다.
    editor::MissingImporter missingImporter;
    // 임포트 창을 묻자마자 부른다(물음이 열리는 바퀴 안 — 한 번 쓰고 지운다).
    Delegate<void()> onOptions;
    // 임포트 창 물음이다.
    usize optionsAsked = 0;
    AssetImportOptionPreview* lastOptions = nullptr;
    usize lastFileCount = 0;
    bool lastCanSequence = false;
    bool lastSequence = false;
    // "나머지에도 적용"을 물은 횟수와, 마지막 창의 그 확인란과 첫 칸의 처음 모습이다.
    usize applyOffered = 0;
    bool lastCanApply = false;
    bool lastApply = false;
    usize lastSelected = 0;
    usize lastDefault = 0;
    Array<FakeOptionsAnswer> optionsAnswers;
    usize nextOptions = 0;
    String lastSinglePath;
    String lastSequencePath;
    ImportOptionsCallback pendingOptionsAnswer;
    AssetBrowserImportOptionsAnswer pendingOptions;
    // Advanced Copy 보고 물음이다(defer가 아니면 advancedOk·빈 Find/Replace로 바로 답한다).
    bool advancedOk = false;
    usize advancedAsked = 0;
    editor::AssetAdvancedCopyPlan* advancedPlan = nullptr;
    const AssetIndex* advancedIndex = nullptr;
    usize advancedPathCount = 0;
    String advancedTarget;
    AdvancedCopyCallback pendingAdvanced;
};

// 문구를 원문 문맥으로 해석해 기대 문자열과 비교한다.
inline bool ShowsAs(const Text& text, StringView expected) noexcept {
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

} // namespace rocks::asset_browser_actions_test

#endif
