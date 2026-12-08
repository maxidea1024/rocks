#include "../../EditorBackend/Tests/EditorAssetImportTestSupport.h"
#include "../../EditorBackend/Tests/EditorAssetSessionTestSupport.h"
#include "../Private/Actions/AssetBrowserActions.h"
#include "../Private/Model/AssetBrowserModel.h"

#include <AssetDatabase/LogicalPath.h>
#include <AssetTestFixtures/EditableAssets.generated.h>
#include <AssetTestFixtures/EditableAssets.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <Localization/TextContext.h>
#include <TestSupport/Test.h>

// Asset Browser 조작 흐름 시험이다(Docs/Design/RocksStrata/22-AssetBrowser.ko.md 22.5절 ST8a5b 10):
// 디스크 임시 프로젝트(시험 원본 Base·Derived·Hero·Villain·Leaf — Hero가 Base·Derived를, Villain이
// Hero를 참조)와 가짜 prompter로 이름 검사(빈 이름·'/'·같은 비교 키·대소문자만 바꾸기), 이름
// 바꾸기· 점유 실패 알림, 여러 개 복제(고를 경로·기록 하나·하나면 이름 편집), 삭제 확인
// 취소·Delete·참조되면 Force만·고른 것끼리 참조는 Delete로 지워짐(참조자 먼저 순서), 편집 버리기 한
// 번 묻기·아니오면 취소, 중간 실패에서 멈춤, undo·redo 고를 경로와 편집 버리기, 실패 갈래, 수명
// 표지가 죽은 뒤 답한 콜백 무시를 본다. 임포트 단계(23장 23.3절 5): 되돌리기 문구는 만든 패키지
// 이름("Undo Import 'Rock'"·여러 출력이면 개수), undo는 고를 것 없음, redo는 만든 패키지를 고른다.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace asset_browser_actions_tests_file {

using namespace rocks::asset_test;
using namespace rocks::asset_database_test;
using namespace rocks::editor_set_test;
using namespace rocks::editor_session_test;
using editor::AssetBrowserActionKind;
using editor::AssetBrowserActionResult;
using editor::AssetBrowserActions;
using editor::AssetBrowserDeleteChoice;
using editor::AssetBrowserDeletePrompt;
using editor::AssetBrowserFailure;
using editor::AssetBrowserFailureKind;
using editor::AssetBrowserModel;
using editor::AssetBrowserPrompter;
using editor::AssetOperationReport;
using editor::EditorAssetSession;

namespace {

// 답을 미리 정해 두는 가짜 prompter다(defer면 콜백을 쥐고 답하지 않는다).
class FakePrompter final : public AssetBrowserPrompter {
public:
    explicit FakePrompter(Allocator& allocator) noexcept
        : referencers(allocator), failures(allocator), failurePaths(allocator) {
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

    void ShowFailure(const AssetBrowserFailure& failure) noexcept override {
        (void)failures.TryPushBack(failure.kind);
        String copy(failurePaths.GetAllocator());
        (void)copy.TryAssign(failure.path);
        (void)failurePaths.TryPushBack(Move(copy));
    }

    AssetBrowserDeleteChoice deleteChoice = AssetBrowserDeleteChoice::Delete;
    bool discardAnswer = true;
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
    Array<String> referencers;
    Array<AssetBrowserFailureKind> failures;
    Array<String> failurePaths;
    DeleteCallback pendingDelete;
    ConfirmCallback pendingDiscard;
};

// /Engine 삭제 시험 패키지 id다.
constexpr uint64 ActionsEngineProbeId = 2981;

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
    const StringView base[] = {"/Game/Base"};
    const StringView propsFolder[] = {"/Game/Props"};
    const StringView leaf[] = {"/Game/Props/Deep/Leaf"};
    const StringView root[] = {"/Game"};
    const StringView missing[] = {"/Game/Missing"};
    CHECK(AssetBrowserActions::CanMoveTo(model, base, props));
    CHECK(AssetBrowserActions::CanMoveTo(model, leaf, game));
    CHECK(!AssetBrowserActions::CanMoveTo(model, base, editor::AssetBrowserNoFolder));
    CHECK(!AssetBrowserActions::CanMoveTo(model, base, game));
    CHECK(!AssetBrowserActions::CanMoveTo(model, leaf, deep));
    CHECK(!AssetBrowserActions::CanMoveTo(model, propsFolder, props));
    CHECK(!AssetBrowserActions::CanMoveTo(model, propsFolder, deep));
    CHECK(!AssetBrowserActions::CanMoveTo(model, root, props));
    CHECK(!AssetBrowserActions::CanMoveTo(model, missing, props));
    CHECK(engine == editor::AssetBrowserNoFolder ||
          !AssetBrowserActions::CanMoveTo(model, base, engine));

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

} // namespace asset_browser_actions_tests_file

#endif
