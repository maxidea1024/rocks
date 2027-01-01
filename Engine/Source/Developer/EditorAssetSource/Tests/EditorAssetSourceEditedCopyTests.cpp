#include "EditorAssetSourceThreadSupport.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetTestFixtures/BundleAssets.generated.h>
#include <AssetTestFixtures/BundleAssets.h>
#include <Base/InitializerList.h>
#include <EditorAssetSource/EditorAssetSourceClient.h>
#include <TestSupport/Test.h>

// 저장하지 않은 편집본의 쿠킹 시험이다(Docs/Design/AssetSystem 22.10절 AS5h): 편집본 우선·바꾸기·
// 지우기, 미리보기 사본(EPS19), 새 의존, 셸 색인은 저장된 상태 그대로, 일 도중 바꾸기, 읽지 못하는
// 사본, 오류 코드와 할당 실패. 순서는 처리기 gate와 완료 신호로 정한다(시간에 기대지 않는다).
namespace rocks::test::editor_asset_source_edited_copy_tests_file {

using namespace rocks::editor_source_test;

constexpr uint64 EditedId = 2980;
constexpr uint64 FirstDependencyId = 2981;
constexpr uint64 SecondDependencyId = 2982;
constexpr uint64 PreviewId = 2983;
constexpr uint64 ToolId = 2984;
constexpr StringView EditedPath = "Content/Edited.rasset";
constexpr StringView FirstDependencyPath = "Content/EditedFirst.rasset";
constexpr StringView SecondDependencyPath = "Content/EditedSecond.rasset";
constexpr StringView ToolPath = "Content/EditedTool.rasset";
constexpr StringView CopyDirectory = "Saved/EditorPreview";
constexpr StringView FirstCopy = "Saved/EditorPreview/Edited.1.rasset";
constexpr StringView SecondCopy = "Saved/EditorPreview/Edited.2.rasset";
constexpr StringView PreviewCopy = "Saved/EditorPreview/Preview.1.rasset";
constexpr StringView NextPreviewCopy = "Saved/EditorPreview/Preview.2.rasset";
constexpr usize PathBytes = 512;
using AbsolutePath = StringBuilder<PathBytes>;

// 저장된 Edited(의존 없음)와 의존 후보 둘이 있는 장면이다. 사본은 메모리의 Edited로 쓴다.
struct EditedScene {
    EditedScene(AssetEnv& env, const char* tag) noexcept : thread(env, tag), rig(thread.scene) {
        SourceScene& scene = thread.scene;
        ready = scene.ready && MakeLinked(scene, EditedId, edited) &&
                MakeLinked(scene, FirstDependencyId, first) &&
                MakeLinked(scene, SecondDependencyId, second) &&
                Publish(scene, EditedPath, edited) && Publish(scene, FirstDependencyPath, first) &&
                Publish(scene, SecondDependencyPath, second) && scene.EnsureDirectory("Saved") &&
                scene.EnsureDirectory(CopyDirectory) && thread.Reindex();
    }

    // 프로젝트 상대 이름의 절대 경로다(원천은 절대 경로를 받는다).
    bool Absolute(StringView relative, AbsolutePath& out) noexcept {
        const StringView pieces[] = {thread.scene.project.layout.Root(), "/", relative};
        return static_cast<bool>(out.TryAppendJoin(pieces, ""));
    }

    // 메모리의 Edited를 relative에 쓰고 편집본으로 둔다.
    bool SetCopy(StringView relative) noexcept {
        AbsolutePath path(thread.scene.env.allocator);
        return Publish(thread.scene, relative, edited) && Absolute(relative, path) &&
               rig.source->SetEditedCopy(FixedId(EditedId), path.View());
    }

    // 메모리의 Edited를 PreviewId의 이름으로 relative에 쓰고 미리보기 사본으로 둔다.
    bool SetPreview(StringView relative, const AssetCopyUse& use = {}) noexcept {
        AbsolutePath path(thread.scene.env.allocator);
        return Publish(thread.scene, relative, edited, FixedId(PreviewId)) &&
               Absolute(relative, path) &&
               rig.source->SetPreviewCopy(FixedId(PreviewId), FixedId(EditedId), path.View(), use);
    }

    bool IsReading(StringView relative) noexcept {
        AbsolutePath path(thread.scene.env.allocator);
        return Absolute(relative, path) && rig.source->IsReadingEditedCopy(path.View());
    }

    ThreadScene thread;
    LinkedAsset edited;
    LinkedAsset first;
    LinkedAsset second;
    DeliverRig rig;
    bool ready = false;
};

// asset(기본은 Edited)을 준비해 sink에 넘기고 그 항목을 돌려준다(실패하면 null). handle은 놓는다.
const CookedManifestEntry* CookEdited(EditedScene& scene, TestSink& sink,
                                      uint64 asset = EditedId) noexcept {
    const AssetPrepareHandle handle = CookOnThread(scene.rig, asset);
    if (handle.generation == 0 || !scene.rig.client->Pump(sink, AssetPrepareWork::Deliver)) {
        return nullptr;
    }

    const bool ready = IsReady(*scene.rig.client, handle);
    scene.rig.client->Release(handle);
    return ready ? sink.FindEntry(FixedId(asset)) : nullptr;
}

// 편집본 우선: 편집본이 가리키는 새 의존까지 함께 쿠킹하고, 바꾸면 새 사본, 지우면 저장된 파일이다.
// 셸 색인의 지문·의존·해시는 저장된 파일 것 그대로다.
TEST(EditorAssetSource_EditedCopyReplacesSavedFile) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EditedScene scene(env, "source-edited-replace");
    REQUIRE(scene.ready);
    REQUIRE(scene.rig.Open(scene.thread.Config()));
    const AssetIndex& index = scene.thread.scene.project.index;
    const PackageFingerprint saved = index.FindById(FixedId(EditedId)).Value()->fingerprint;
    TestSink sink(env.allocator);

    REQUIRE(LinkHard(scene.thread.scene, scene.edited, scene.first));
    REQUIRE(scene.SetCopy(FirstCopy));
    CHECK(scene.IsReading(FirstCopy));
    const CookedManifestEntry* entry = CookEdited(scene, sink);
    REQUIRE(entry != nullptr);
    CHECK(EntryReferences(*entry, FixedId(FirstDependencyId)));
    CHECK(sink.FindEntry(FixedId(FirstDependencyId)) != nullptr);
    const AssetIndexEntry& shell = *index.FindById(FixedId(EditedId)).Value();
    CHECK(shell.fingerprint == saved);
    CHECK(shell.dependencies.IsEmpty());
    CHECK(!shell.hasContentHash);
    // 의존은 저장된 파일이므로 해시를 돌려받는다.
    CHECK(index.FindById(FixedId(FirstDependencyId)).Value()->hasContentHash);

    REQUIRE(LinkHard(scene.thread.scene, scene.edited, scene.second));
    REQUIRE(scene.SetCopy(SecondCopy));
    CHECK(!scene.IsReading(FirstCopy) && scene.IsReading(SecondCopy));
    entry = CookEdited(scene, sink);
    REQUIRE(entry != nullptr);
    CHECK(EntryReferences(*entry, FixedId(FirstDependencyId)) &&
          EntryReferences(*entry, FixedId(SecondDependencyId)));

    REQUIRE(scene.rig.source->ClearEditedCopy(FixedId(EditedId)));
    CHECK(!scene.IsReading(SecondCopy));
    entry = CookEdited(scene, sink);
    REQUIRE(entry != nullptr);
    CHECK(!EntryReferences(*entry, FixedId(FirstDependencyId)) &&
          !EntryReferences(*entry, FixedId(SecondDependencyId)));
}

// 셸 색인이 바뀌어도 편집본은 남는다. 저장한 파일이 편집본과 같은 byte면 편집본을 지운 다음에도
// 다시 쿠킹하지 않는다(쿠킹 키가 내용 해시다).
TEST(EditorAssetSource_EditedCopySurvivesIndexChangeAndReusesSaved) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EditedScene scene(env, "source-edited-save");
    REQUIRE(scene.ready);
    REQUIRE(scene.rig.Open(scene.thread.Config()));
    REQUIRE(LinkHard(scene.thread.scene, scene.edited, scene.first));
    REQUIRE(scene.SetCopy(FirstCopy));
    REQUIRE(scene.thread.Reindex());
    TestSink sink(env.allocator);
    const CookedManifestEntry* entry = CookEdited(scene, sink);
    REQUIRE(entry != nullptr);
    CHECK(EntryReferences(*entry, FixedId(FirstDependencyId)));
    // 바뀐 것이 없으면 스냅숏을 다시 만들지 않는다.
    const uint64 copies = ThreadStats(*scene.rig.source).snapshotCopies;
    REQUIRE(CookEdited(scene, sink) != nullptr);
    CHECK(ThreadStats(*scene.rig.source).snapshotCopies == copies);

    REQUIRE(Publish(scene.thread.scene, EditedPath, scene.edited));
    REQUIRE(scene.thread.Reindex());
    REQUIRE(scene.rig.source->ClearEditedCopy(FixedId(EditedId)));
    const uint64 cooked = ThreadStats(*scene.rig.source).cookedPackages;
    entry = CookEdited(scene, sink);
    REQUIRE(entry != nullptr);
    CHECK(EntryReferences(*entry, FixedId(FirstDependencyId)));
    CHECK(ThreadStats(*scene.rig.source).cookedPackages == cooked);
}

// 일 도중 바꾸기: gate에서 멈춘 일은 넘길 때의 사본을 끝까지 읽고, 그동안 그 파일은 읽는 중이다.
// 다음 일이 새 사본을 쓴다.
TEST(EditorAssetSource_EditedCopyChangesDuringJob) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EditedScene scene(env, "source-edited-job");
    REQUIRE(scene.ready);
    PrepareGate gate;
    REQUIRE(scene.rig.Open(scene.thread.Config()));
    PrepareGateGuard openGate(gate);
    REQUIRE(LinkHard(scene.thread.scene, scene.edited, scene.first));
    REQUIRE(scene.SetCopy(FirstCopy));
    scene.thread.processor.Arm(1, &gate);
    auto before = scene.rig.client->Begin(FixedId(EditedId), LoadPriority::Normal);
    REQUIRE(before);
    REQUIRE(scene.rig.source->Tick());
    REQUIRE(gate.entered.Wait() == platform::WaitResult::Signaled);
    REQUIRE(LinkHard(scene.thread.scene, scene.edited, scene.second));
    REQUIRE(scene.SetCopy(SecondCopy));
    CHECK(scene.IsReading(FirstCopy) && scene.IsReading(SecondCopy));
    auto after = scene.rig.client->Begin(FixedId(EditedId), LoadPriority::Normal);
    REQUIRE(after);
    gate.release.Signal();
    // 거두는 Tick이 다음 일을 넘긴다 — 그때부터 앞 사본은 읽지 않는다.
    REQUIRE(HarvestThreadJob(*scene.rig.source));
    CHECK(ThreadStats(*scene.rig.source).lastTargets == 2);
    CHECK(!scene.IsReading(FirstCopy));
    REQUIRE(HarvestThreadJob(*scene.rig.source));
    CHECK(ThreadStats(*scene.rig.source).lastTargets == 3);
    TestSink sink(env.allocator);
    REQUIRE(scene.rig.client->Pump(sink, AssetPrepareWork::Deliver));
    CHECK(IsReady(*scene.rig.client, before.Value()) && IsReady(*scene.rig.client, after.Value()));
    const CookedManifestEntry* entry = sink.FindEntry(FixedId(EditedId));
    REQUIRE(entry != nullptr);
    CHECK(EntryReferences(*entry, FixedId(SecondDependencyId)));
    scene.rig.client->Release(before.Value());
    scene.rig.client->Release(after.Value());
}

// 읽지 못하는 사본(없음·깨짐·다른 id)은 Error를 남기고 그 에셋의 준비가 실패한다. 다른 에셋은
// 그대로 쿠킹하고, 새 사본이 오면 살아난다.
TEST(EditorAssetSource_EditedCopyUnreadableFails) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceLogs logs;
    EditedScene scene(env, "source-edited-unreadable");
    REQUIRE(scene.ready);
    REQUIRE(scene.rig.Open(scene.thread.Config()));
    asset_database_test::MemoryFileSystem& files = scene.thread.scene.project.files;
    const uint8 broken[] = {1, 2, 3, 4};
    enum class Damage : uint8 {
        Missing,
        Broken,
        OtherAsset
    };
    for (const Damage damage : {Damage::Missing, Damage::Broken, Damage::OtherAsset}) {
        REQUIRE(scene.SetCopy(FirstCopy));
        files.Remove(FirstCopy);
        if (damage == Damage::Broken) {
            REQUIRE(files.AddFile(FirstCopy, broken));
        } else if (damage == Damage::OtherAsset) {
            REQUIRE(Publish(scene.thread.scene, FirstCopy, scene.second));
        }

        logs.Clear();
        const AssetPrepareHandle failed = CookOnThread(scene.rig, EditedId);
        REQUIRE(failed.generation != 0);
        CHECK(scene.rig.client->Status(failed).state == AssetPrepareState::Failed);
        CHECK(logs.Count(LogLevel::Error, "The unsaved copy", "could not be read") == 1);
        scene.rig.client->Release(failed);
        const AssetPrepareHandle leaf = CookOnThread(scene.rig, LeafId);
        REQUIRE(leaf.generation != 0);
        TestSink sink(env.allocator);
        REQUIRE(scene.rig.client->Pump(sink, AssetPrepareWork::Deliver));
        CHECK(IsReady(*scene.rig.client, leaf));
        scene.rig.client->Release(leaf);
    }

    REQUIRE(scene.SetCopy(SecondCopy));
    TestSink sink(env.allocator);
    CHECK(CookEdited(scene, sink) != nullptr);
}

// 호출 규칙: 오류 코드, 색인에 없는 에셋의 편집본은 무해, 편집본 없는 지우기는 무동작이다.
TEST(EditorAssetSource_EditedCopyCallErrors) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EditorAssetSource closed;
    CHECK(closed.SetEditedCopy(FixedId(EditedId), "C:/Copy.rasset").Error() ==
          ErrorCode::InvalidArgument);
    CHECK(closed.ClearEditedCopy(FixedId(EditedId)).Error() == ErrorCode::InvalidArgument);

    EditedScene scene(env, "source-edited-errors");
    REQUIRE(scene.ready);
    REQUIRE(scene.rig.Open(scene.thread.Config()));
    EditorAssetSource& source = *scene.rig.source;
    CHECK(source.SetEditedCopy(AssetId{}, "C:/Copy.rasset").Error() == ErrorCode::InvalidArgument);
    CHECK(source.SetEditedCopy(FixedId(EditedId), StringView()).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(source.ClearEditedCopy(FixedId(EditedId)));
    // 색인에 없는 id의 편집본은 적어 두기만 한다.
    REQUIRE(source.SetEditedCopy(FixedId(EditedId + 100), "C:/Copy.rasset"));
    TestSink sink(env.allocator);
    CHECK(CookEdited(scene, sink) != nullptr);
    scene.rig.Reset();

    REQUIRE(scene.rig.Open(scene.thread.ConfigFor(EditorPrepareMode::Inline)));
    CHECK(scene.rig.source->SetEditedCopy(FixedId(EditedId), "C:/Copy.rasset").Error() ==
          ErrorCode::Unsupported);
    CHECK(scene.rig.source->ClearEditedCopy(FixedId(EditedId)).Error() == ErrorCode::Unsupported);
    CHECK(!scene.rig.source->IsReadingEditedCopy("C:/Copy.rasset"));
}

// 미리보기 사본: 색인에 없는 id가 원본의 타입으로 준비되고 사본의 의존까지 쿠킹한다. 원본은 저장된
// 내용이거나 자기 편집본이다. 바꾸면 새 사본이고, 거두면 NotFound다. 셸 색인은 그대로다.
TEST(EditorAssetSource_PreviewCopyIsSeparateAsset) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EditedScene scene(env, "source-preview");
    REQUIRE(scene.ready);
    REQUIRE(scene.rig.Open(scene.thread.Config()));
    const AssetIndex& index = scene.thread.scene.project.index;
    const usize indexed = index.Count();
    const uint64 revision = index.Revision();
    TestSink sink(env.allocator);
    CHECK(scene.rig.client->AssetType(FixedId(PreviewId)).Error() == ErrorCode::NotFound);

    REQUIRE(LinkHard(scene.thread.scene, scene.edited, scene.first));
    REQUIRE(scene.SetPreview(PreviewCopy));
    CHECK(scene.IsReading(PreviewCopy));
    auto type = scene.rig.client->AssetType(FixedId(PreviewId));
    auto original = scene.rig.client->AssetType(FixedId(EditedId));
    REQUIRE(type && original);
    CHECK(type.Value() == original.Value());
    const CookedManifestEntry* entry = CookEdited(scene, sink, PreviewId);
    REQUIRE(entry != nullptr);
    CHECK(EntryReferences(*entry, FixedId(FirstDependencyId)));
    CHECK(sink.FindEntry(FixedId(FirstDependencyId)) != nullptr);
    entry = CookEdited(scene, sink);
    REQUIRE(entry != nullptr);
    CHECK(!EntryReferences(*entry, FixedId(FirstDependencyId)));
    // 사본의 항목만 원본을 가리킨다(EPS20).
    CHECK(scene.thread.processor.LastCopy() == FixedId(PreviewId));
    CHECK(scene.thread.processor.LastCopyOf() == FixedId(EditedId));
    CHECK(scene.thread.processor.LastUse() == AssetCopyUse{});

    // 원본의 편집본과 함께: 앞의 사본에는 없는 의존이 원본에만 있다.
    REQUIRE(LinkHard(scene.thread.scene, scene.edited, scene.second));
    REQUIRE(scene.SetCopy(FirstCopy));
    entry = CookEdited(scene, sink);
    REQUIRE(entry != nullptr);
    CHECK(EntryReferences(*entry, FixedId(SecondDependencyId)));
    entry = CookEdited(scene, sink, PreviewId);
    REQUIRE(entry != nullptr);
    CHECK(!EntryReferences(*entry, FixedId(SecondDependencyId)));

    const AssetCopyUse use{.shownOn = FixedId(FirstDependencyId), .previewNode = Guid{3, 4}};
    REQUIRE(scene.SetPreview(NextPreviewCopy, use));
    CHECK(!scene.IsReading(PreviewCopy) && scene.IsReading(NextPreviewCopy));
    entry = CookEdited(scene, sink, PreviewId);
    REQUIRE(entry != nullptr);
    CHECK(EntryReferences(*entry, FixedId(SecondDependencyId)));

    CHECK(scene.thread.processor.LastUse() == use);

    // 셸 색인이 바뀐 다음에도 남는다.
    CHECK(index.Count() == indexed && index.Revision() == revision);
    REQUIRE(scene.thread.Reindex());
    CHECK(CookEdited(scene, sink, PreviewId) != nullptr);

    REQUIRE(scene.rig.source->ClearEditedCopy(FixedId(PreviewId)));
    CHECK(!scene.IsReading(NextPreviewCopy));
    CHECK(scene.rig.client->Begin(FixedId(PreviewId), LoadPriority::Normal).Error() ==
          ErrorCode::NotFound);
    CHECK(CookEdited(scene, sink) != nullptr);
}

// 사본이 거둬져 끝난 handle인지다.
bool IsCancelled(EditedScene& scene, AssetPrepareHandle handle) noexcept {
    const AssetPrepareStatus status = scene.rig.client->Status(handle);
    return status.state == AssetPrepareState::Failed && status.error == ErrorCode::Cancelled &&
           status.diagnostic.code == AssetDiagnosticCode::None &&
           status.diagnostic.asset == FixedId(PreviewId);
}

// 거둔 사본의 남은 준비(EPS22): 기다리던 것은 Cancelled로 끝나고 다음 Tick도 MissingFile로 바꾸지
// 않는다. 끝난 준비와 원본의 준비는 그대로고, 같은 id로 다시 두면 옛 handle이 남아 있어도 준비된다.
TEST(EditorAssetSource_ClearedPreviewCancelsPendingPrepares) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceLogs logs;
    EditedScene scene(env, "source-preview-cancel");
    REQUIRE(scene.ready);
    REQUIRE(scene.rig.Open(scene.thread.Config()));
    EditorAssetSource& source = *scene.rig.source;
    REQUIRE(scene.SetPreview(PreviewCopy));
    TestSink sink(env.allocator);
    const AssetPrepareHandle done = CookOnThread(scene.rig, PreviewId);
    REQUIRE(done.generation != 0);
    REQUIRE(scene.rig.client->Pump(sink, AssetPrepareWork::Deliver));
    REQUIRE(IsReady(*scene.rig.client, done));

    REQUIRE(scene.SetPreview(NextPreviewCopy));
    logs.Clear();
    auto waiting = scene.rig.client->Begin(FixedId(PreviewId), LoadPriority::Normal);
    auto original = scene.rig.client->Begin(FixedId(EditedId), LoadPriority::Normal);
    REQUIRE(waiting && original);
    REQUIRE(source.ClearEditedCopy(FixedId(PreviewId)));
    CHECK(IsCancelled(scene, waiting.Value()));
    CHECK(IsReady(*scene.rig.client, done));
    CHECK(scene.rig.client->Status(original.Value()).state == AssetPrepareState::Pending);

    // 놓지 않은 handle이 있는 채로 준비가 돈다: 첫 Tick은 거둔 사본의 기록을 쿠킹 없이 끝내고,
    // 둘째가 원본의 일을 넘긴다.
    REQUIRE(source.Tick());
    REQUIRE(source.Tick());
    REQUIRE(HarvestThreadJob(source));
    REQUIRE(scene.rig.client->Pump(sink, AssetPrepareWork::Deliver));
    CHECK(IsReady(*scene.rig.client, original.Value()));
    CHECK(IsCancelled(scene, waiting.Value()));
    CHECK(logs.Count(LogLevel::Error, "", "") == 0);

    // 닫았다가 다시 연 것이다.
    REQUIRE(scene.SetPreview(PreviewCopy));
    CHECK(CookEdited(scene, sink, PreviewId) != nullptr);
    CHECK(IsCancelled(scene, waiting.Value()));
    scene.rig.client->Release(waiting.Value());
    scene.rig.client->Release(original.Value());
    scene.rig.client->Release(done);
}

// 일이 도는 동안 거둠: gate에 멈춘 일의 handle도 그 자리에서 Cancelled고, 일이 끝나도 되살아나지
// 않는다. 편집본을 지운 준비는 끝내지 않는다(저장된 파일로 이어진다).
TEST(EditorAssetSource_ClearedPreviewCancelsRunningPrepare) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceLogs logs;
    EditedScene scene(env, "source-preview-running");
    REQUIRE(scene.ready);
    PrepareGate gate;
    REQUIRE(scene.rig.Open(scene.thread.Config()));
    PrepareGateGuard openGate(gate);
    EditorAssetSource& source = *scene.rig.source;
    REQUIRE(scene.SetPreview(PreviewCopy));
    REQUIRE(scene.SetCopy(FirstCopy));
    logs.Clear();
    scene.thread.processor.Arm(1, &gate);
    auto running = scene.rig.client->Begin(FixedId(PreviewId), LoadPriority::High);
    auto edited = scene.rig.client->Begin(FixedId(EditedId), LoadPriority::Low);
    REQUIRE(running && edited);
    REQUIRE(source.Tick());
    REQUIRE(gate.entered.Wait() == platform::WaitResult::Signaled);
    REQUIRE(source.ClearEditedCopy(FixedId(PreviewId)));
    REQUIRE(source.ClearEditedCopy(FixedId(EditedId)));
    CHECK(IsCancelled(scene, running.Value()));
    CHECK(scene.rig.client->Status(edited.Value()).state == AssetPrepareState::Pending);
    gate.release.Signal();
    REQUIRE(HarvestThreadJob(source));
    REQUIRE(HarvestThreadJob(source));
    TestSink sink(env.allocator);
    REQUIRE(scene.rig.client->Pump(sink, AssetPrepareWork::Deliver));
    CHECK(IsCancelled(scene, running.Value()));
    CHECK(IsReady(*scene.rig.client, edited.Value()));
    CHECK(logs.Count(LogLevel::Error, "", "") == 0);
    scene.rig.client->Release(running.Value());
    scene.rig.client->Release(edited.Value());
}

// 원본과 타입이 다른 미리보기 사본(함수를 보이는 머티리얼 — MaterialEditor 15.6절): 원본은 쿠킹
// 대상이 아닌 편집기 전용 에셋이어도 사본은 자기 타입으로 준비된다.
TEST(EditorAssetSource_PreviewCopyHasOwnType) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EditedScene scene(env, "source-preview-type");
    REQUIRE(scene.ready);
    LinkedAsset tool;
    tool.object = MakeAsset<asset_fixture::EditorToolAsset>(*env.source, ToolId, tool.package);
    REQUIRE(!tool.object.IsNull());
    REQUIRE(Publish(scene.thread.scene, ToolPath, tool));
    REQUIRE(scene.thread.Reindex());
    REQUIRE(scene.rig.Open(scene.thread.Config()));
    CHECK(scene.rig.client->Begin(FixedId(ToolId), LoadPriority::Normal).Error() ==
          ErrorCode::InvalidArgument);

    REQUIRE(LinkHard(scene.thread.scene, scene.edited, scene.first));
    AbsolutePath path(env.allocator);
    REQUIRE(Publish(scene.thread.scene, PreviewCopy, scene.edited, FixedId(PreviewId)));
    REQUIRE(scene.Absolute(PreviewCopy, path));
    REQUIRE(scene.rig.source->SetPreviewCopy(FixedId(PreviewId), FixedId(ToolId), path.View(), {}));
    auto type = scene.rig.client->AssetType(FixedId(PreviewId));
    REQUIRE(type);
    CHECK(type.Value() == IdOf<TestAsset>());
    TestSink sink(env.allocator);
    const CookedManifestEntry* entry = CookEdited(scene, sink, PreviewId);
    REQUIRE(entry != nullptr);
    CHECK(EntryReferences(*entry, FixedId(FirstDependencyId)));
    CHECK(scene.thread.processor.LastCopyOf() == FixedId(ToolId));
}

// 저장하지 않은 편집본과 미리보기 사본의 새 의존은 준비 폐포에 든다: 그 의존의 Begin은 새 기록을
// 만들지 않는다. 편집본을 거두면 저장된 파일의 의존으로 돌아간다.
TEST(EditorAssetSource_CopyDependenciesJoinClosure) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EditedScene scene(env, "source-copy-closure");
    REQUIRE(scene.ready);
    REQUIRE(scene.rig.Open(scene.thread.Config()));
    REQUIRE(LinkHard(scene.thread.scene, scene.edited, scene.first));
    REQUIRE(scene.SetCopy(FirstCopy));
    REQUIRE(LinkHard(scene.thread.scene, scene.edited, scene.second));
    REQUIRE(scene.SetPreview(PreviewCopy));
    // 두 에셋을 요청했을 때의 기록 수다.
    const auto records = [&](uint64 asset, uint64 dependency) noexcept -> usize {
        auto first = scene.rig.client->Begin(FixedId(asset), LoadPriority::Normal);
        auto second = scene.rig.client->Begin(FixedId(dependency), LoadPriority::Normal);
        if (!first || !second) {
            return 0;
        }

        const usize count = ThreadStats(*scene.rig.source).pendingRecords;
        scene.rig.client->Release(first.Value());
        scene.rig.client->Release(second.Value());
        return count;
    };
    CHECK(records(EditedId, FirstDependencyId) == 1);
    CHECK(records(EditedId, SecondDependencyId) == 2);
    CHECK(records(PreviewId, SecondDependencyId) == 1);
    // 미리보기 사본과 그 원본은 서로 다른 에셋이다.
    CHECK(records(PreviewId, EditedId) == 2);
    REQUIRE(scene.rig.source->ClearEditedCopy(FixedId(EditedId)));
    CHECK(records(EditedId, FirstDependencyId) == 2);
}

// 미리보기 사본의 호출 규칙: 색인에 있는 id, 편집본과 겹침, 없는 원본, 자기 자신, 빈 값.
TEST(EditorAssetSource_PreviewCopyCallErrors) {
    AssetEnv env;
    REQUIRE(env.Ready());
    constexpr StringView Path = "C:/Copy.rasset";
    EditorAssetSource closed;
    CHECK(closed.SetPreviewCopy(FixedId(PreviewId), FixedId(EditedId), Path).Error() ==
          ErrorCode::InvalidArgument);

    EditedScene scene(env, "source-preview-errors");
    REQUIRE(scene.ready);
    REQUIRE(scene.rig.Open(scene.thread.Config()));
    EditorAssetSource& source = *scene.rig.source;
    CHECK(source.SetPreviewCopy(AssetId{}, FixedId(EditedId), Path).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(source.SetPreviewCopy(FixedId(PreviewId), AssetId{}, Path).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(source.SetPreviewCopy(FixedId(PreviewId), FixedId(PreviewId), Path).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(source.SetPreviewCopy(FixedId(PreviewId), FixedId(EditedId), StringView()).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(source.SetPreviewCopy(FixedId(FirstDependencyId), FixedId(EditedId), Path).Error() ==
          ErrorCode::AlreadyExists);
    CHECK(source.SetPreviewCopy(FixedId(PreviewId), FixedId(EditedId + 100), Path).Error() ==
          ErrorCode::NotFound);
    CHECK(source.ClearEditedCopy(FixedId(PreviewId)));

    // 편집본과 미리보기 사본은 서로를 바꾸지 않는다.
    REQUIRE(source.SetEditedCopy(FixedId(EditedId + 100), Path));
    CHECK(source.SetPreviewCopy(FixedId(EditedId + 100), FixedId(EditedId), Path).Error() ==
          ErrorCode::AlreadyExists);
    REQUIRE(source.SetPreviewCopy(FixedId(PreviewId), FixedId(EditedId), Path));
    CHECK(source.SetEditedCopy(FixedId(PreviewId), Path).Error() == ErrorCode::AlreadyExists);
    scene.rig.Reset();

    REQUIRE(scene.rig.Open(scene.thread.ConfigFor(EditorPrepareMode::Inline)));
    CHECK(scene.rig.source->SetPreviewCopy(FixedId(PreviewId), FixedId(EditedId), Path).Error() ==
          ErrorCode::Unsupported);
}

// 할당 실패: 두기와 스냅숏 다시 만들기의 어느 할당이 실패해도 다음 시도가 편집본으로 쿠킹한다. 앞의
// 실패가 저장된 내용이나 반쯤 바뀐 스냅숏을 남기지 않는다.
TEST(EditorAssetSource_EditedCopyAllocationFailures) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EditedScene scene(env, "source-edited-allocation");
    REQUIRE(scene.ready);
    ThreadFailAllocator failing(env.allocator);
    EditorAssetSourceConfig config = scene.thread.Config();
    config.allocator = &failing;
    REQUIRE(scene.rig.Open(config));
    REQUIRE(LinkHard(scene.thread.scene, scene.edited, scene.first));
    REQUIRE(Publish(scene.thread.scene, FirstCopy, scene.edited));
    AbsolutePath path(env.allocator);
    REQUIRE(scene.Absolute(FirstCopy, path));

    bool passed = false;
    for (uint64 attempt = 1; !passed; ++attempt) {
        failing.FailOnAttempt(attempt);
        const Result<void> set = scene.rig.source->SetEditedCopy(FixedId(EditedId), path.View());
        passed = !failing.Fired();
        failing.DisableFailure();
        CHECK(static_cast<bool>(set) == passed);
        CHECK(scene.IsReading(FirstCopy) == passed);
    }

    bool finished = false;
    for (uint64 attempt = 1; !finished; ++attempt) {
        // 시도마다 스냅숏을 다시 만들게 한다.
        REQUIRE(scene.rig.source->SetEditedCopy(FixedId(EditedId), path.View()));
        auto begun = scene.rig.client->Begin(FixedId(EditedId), LoadPriority::Normal);
        REQUIRE(begun);
        failing.FailOnAttempt(attempt);
        const Result<void> ticked = scene.rig.source->Tick();
        const bool fired = failing.Fired();
        failing.DisableFailure();
        CHECK(ticked);
        REQUIRE(HarvestThreadJob(*scene.rig.source));
        const AssetPrepareStatus status = scene.rig.client->Status(begun.Value());
        CHECK((status.state == AssetPrepareState::Failed) == fired);
        scene.rig.client->Release(begun.Value());
        finished = !fired;
        TestSink sink(env.allocator);
        const CookedManifestEntry* entry = CookEdited(scene, sink);
        REQUIRE(entry != nullptr);
        CHECK(EntryReferences(*entry, FixedId(FirstDependencyId)));
    }
}

} // namespace rocks::test::editor_asset_source_edited_copy_tests_file
