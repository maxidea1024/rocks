#include "EditorAssetSourceThreadSupport.h"

#include <ContentHashing/ContentHasher.h>
#include <EditorAssetSource/EditorAssetSourceClient.h>
#include <EditorAssetSource/EditorAssetSourceListener.h>
#include <TestSupport/Test.h>

// 에디터 원천 준비 스레드의 일 시험이다(Docs/Design/AssetSystem 22.4.2 9 AS5f3c): 해시
// 돌려주기(거둔 뒤 셸 색인 항목에 해시), 일 도중 저장 뒤 Begin이 새 판을 새 기록으로 쿠킹, 놓기 중
// 일(결과 버림·cancelledPreparations·기록 칸 놓임·취소된 일이 Put한 패키지 파일은 다음 Initialize
// 정리가 지움), 버린 일의 닫기 실패도 고장 상태, RemoveListener가 지금 일을 거둠. 순서는 처리기
// gate와 완료 신호로 정한다(시간에 기대지 않는다).
namespace rocks::test::editor_asset_source_thread_job_tests_file {

using namespace rocks::editor_source_test;

// 일 도중 저장 장면의 에셋이다(저장하는 에셋과 저장 뒤 새로 Hard로 가리키는 에셋).
constexpr uint64 SavedId = 2970;
constexpr uint64 SavedDependencyId = 2971;
constexpr StringView SavedPath = "Content/ThreadSaved.rasset";
constexpr StringView SavedDependencyPath = "Content/ThreadSavedDependency.rasset";

// Game 마운트 항목의 파일 경로 앞부분이다(시험 장면의 Content 디렉터리).
constexpr StringView GameContentPrefix = "Content/";

// OnPrepared 호출 수를 세는 listener다(준비 스레드가 부른다 — 시험은 거둔 뒤 읽는다).
class CountingListener final : public EditorAssetSourceListener {
public:
    void OnPrepared(const CookArtifactRequest&) noexcept override {
        ++prepared;
    }

    void OnEntriesChanged(const EditorAssetSourceClient&, Span<const CookedManifestEntry* const>,
                          Span<const CookedManifestEntry* const>) noexcept override {
    }

    uint32 prepared = 0;
};

// 셸 색인의 id 항목이다(없으면 null).
const AssetIndexEntry* ShellEntry(ThreadScene& thread, uint64 id) noexcept {
    auto found = thread.scene.project.index.FindById(FixedId(id));
    return found ? found.Value() : nullptr;
}

// 셸 색인 항목에 해시가 있고, Game 마운트면 그 값이 파일 byte의 해시와 같은지다.
bool ShellHashMatches(ThreadScene& thread, const AssetIndexEntry& entry) noexcept {
    if (!entry.hasContentHash) {
        return false;
    }

    if (entry.mount != AssetMount::Game) {
        return true;
    }

    StringBuilder<128> path(thread.scene.env.allocator);
    if (!path.TryAppendFormat("{}{}", GameContentPrefix, entry.fileName.View())) {
        return false;
    }

    return entry.contentHash == ContentHasher::Hash(thread.scene.project.files.Bytes(path.View()));
}

// 해시 돌려주기: Thread Initialize는 해시 없는 셸 색인을 스냅숏으로 복사한다. 준비 스레드가
// 쿠킹하며 스냅숏에 해시를 계산해도, 거두기 전에는 셸 색인에 없다. 거둔 뒤에는 넘긴 폐포의 모든
// 항목에 파일 byte와 같은 해시가 있고, 폐포 밖 Leaf는 그대로 없다. 해시 옮기기는 Revision을 바꾸지
// 않아 다음 넘기기는 스냅숏을 복사하지 않는다.
TEST(EditorAssetSource_ThreadAdoptsContentHashes) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ThreadScene thread(env, "source-thread-hashes");
    REQUIRE(thread.scene.ready);
    REQUIRE(thread.Reindex());
    DeliverRig rig(thread.scene);
    REQUIRE(rig.Open(thread.Config()));
    const AssetIndexEntry* villainEntry = ShellEntry(thread, VillainId);
    REQUIRE(villainEntry != nullptr);
    CHECK(!villainEntry->hasContentHash);
    auto villain = rig.client->Begin(FixedId(VillainId), LoadPriority::Normal);
    REQUIRE(villain);
    REQUIRE(rig.source->Tick());
    EditorAssetSourceTestAccess::WaitPrepared(*rig.source);
    CHECK(!ShellEntry(thread, VillainId)->hasContentHash);
    REQUIRE(rig.source->Tick());
    TestSink sink(env.allocator);
    REQUIRE(rig.client->Pump(sink, AssetPrepareWork::Deliver));
    REQUIRE(IsReady(*rig.client, villain.Value()));
    CHECK(sink.entries.Size() >= 2);
    CHECK(sink.FindEntry(FixedId(LeafId)) == nullptr);
    for (const CookedManifestEntry& entry : sink.entries) {
        auto shell = thread.scene.project.index.FindById(entry.asset);
        REQUIRE(shell);
        CHECK(ShellHashMatches(thread, *shell.Value()));
    }

    CHECK(!ShellEntry(thread, LeafId)->hasContentHash);
    const uint64 copies = ThreadStats(*rig.source).snapshotCopies;
    const AssetPrepareHandle leaf = CookOnThread(rig, LeafId);
    REQUIRE(leaf.generation != 0);
    CHECK(ThreadStats(*rig.source).snapshotCopies == copies);
    CHECK(ShellHashMatches(thread, *ShellEntry(thread, LeafId)));
    rig.client->Release(villain.Value());
    rig.client->Release(leaf);
}

// 일 도중 저장: gate에서 멈춘 동안 그 에셋을 다시 써(새 Hard 의존을 더함) 셸 색인을 갱신하면, 같은
// 에셋 Begin은 일에 있는 기록에 붙지 않고 새 기록이다. gate를 풀면 옛 기록은 옛 판으로(새 의존
// 없음), 새 기록은 새 판으로(1단계 뿌리 검사를 받고 새 의존까지) 쿠킹한다. 넘기기는 새 판이 남는다.
TEST(EditorAssetSource_ThreadSaveDuringJobMakesNewRecord) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ThreadScene thread(env, "source-thread-save");
    REQUIRE(thread.scene.ready);
    LinkedAsset saved;
    LinkedAsset dependency;
    REQUIRE(MakeLinked(thread.scene, SavedId, saved) &&
            MakeLinked(thread.scene, SavedDependencyId, dependency));
    REQUIRE(Publish(thread.scene, SavedPath, saved) &&
            Publish(thread.scene, SavedDependencyPath, dependency));
    REQUIRE(thread.Reindex());
    PrepareGate gate;
    DeliverRig rig(thread.scene);
    REQUIRE(rig.Open(thread.Config()));
    PrepareGateGuard openGate(gate);
    thread.processor.Arm(1, &gate);
    auto before = rig.client->Begin(FixedId(SavedId), LoadPriority::Normal);
    REQUIRE(before);
    REQUIRE(rig.source->Tick());
    REQUIRE(gate.entered.Wait() == platform::WaitResult::Signaled);
    // 준비 스레드는 처리기 안에서 멈춰 있다 — 파일 시스템을 쓰지 않는다(LinkedAsset은 bulk가 없어
    // 처리기가 쿠킹 중 원천 파일을 다시 읽지 않는다 — 그런 처리기라면 이 쓰기는 잠금 파일 시스템을
    // 거쳐야 한다).
    REQUIRE(LinkHard(thread.scene, saved, dependency));
    REQUIRE(Publish(thread.scene, SavedPath, saved));
    REQUIRE(thread.Reindex());
    auto after = rig.client->Begin(FixedId(SavedId), LoadPriority::Normal);
    REQUIRE(after);
    EditorAssetSourceStats stats = ThreadStats(*rig.source);
    CHECK(stats.preparing && stats.pendingRecords == 2);
    gate.release.Signal();
    REQUIRE(HarvestThreadJob(*rig.source));
    stats = ThreadStats(*rig.source);
    CHECK(stats.preparing && stats.preparations == 1 && stats.cookedRecords == 1);
    CHECK(stats.lastTargets == 1);
    REQUIRE(HarvestThreadJob(*rig.source));
    stats = ThreadStats(*rig.source);
    CHECK(!stats.preparing && stats.preparations == 2 && stats.cookedRecords == 2);
    CHECK(stats.lastTargets == 2);
    CHECK(stats.snapshotCopies == 2);
    TestSink sink(env.allocator);
    REQUIRE(rig.client->Pump(sink, AssetPrepareWork::Deliver));
    CHECK(IsReady(*rig.client, before.Value()));
    CHECK(IsReady(*rig.client, after.Value()));
    const CookedManifestEntry* savedEntry = sink.FindEntry(FixedId(SavedId));
    REQUIRE(savedEntry != nullptr);
    CHECK(EntryReferences(*savedEntry, FixedId(SavedDependencyId)));
    CHECK(sink.FindEntry(FixedId(SavedDependencyId)) != nullptr);
    rig.client->Release(before.Value());
    rig.client->Release(after.Value());
}

// 놓기 중 일: gate에서 멈춘 동안 마지막 handle을 놓고 gate를 풀면 다음 패키지 전에 취소되고(처리기
// 호출 1), 거두기가 결과를 버린다(cancelledPreparations 1·기록 칸 놓임·Info "cancelled", Error
// 없음). 취소 전에 쿠킹한 패키지 파일은 원천 루트에 남지만 기록에는 없고, 다시 연 원천의 Initialize
// 정리가 지운다. 놓인 칸은 다음 Begin이 다시 쓴다. 버린 일도 취소 전에 계산한 해시는 셸 색인에
// 돌려준다(뿌리 Villain).
TEST(EditorAssetSource_ThreadAbandonedJobDiscarded) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceLogs logs;
    ThreadScene thread(env, "source-thread-abandon");
    REQUIRE(thread.scene.ready);
    REQUIRE(thread.Reindex());
    PrepareGate gate;
    DeliverRig rig(thread.scene);
    REQUIRE(rig.Open(thread.Config()));
    PrepareGateGuard openGate(gate);
    CHECK(thread.scene.SourcePackageFiles() == 0);
    CHECK(!ShellEntry(thread, VillainId)->hasContentHash);
    thread.processor.Arm(1, &gate);
    auto villain = rig.client->Begin(FixedId(VillainId), LoadPriority::Normal);
    REQUIRE(villain);
    REQUIRE(rig.source->Tick());
    REQUIRE(gate.entered.Wait() == platform::WaitResult::Signaled);
    rig.client->Release(villain.Value());
    gate.release.Signal();
    REQUIRE(HarvestThreadJob(*rig.source));
    EditorAssetSourceStats stats = ThreadStats(*rig.source);
    CHECK(!stats.preparing && stats.preparations == 1 && stats.cancelledPreparations == 1);
    CHECK(stats.handles == 0 && stats.pendingRecords == 0 && stats.cookedRecords == 0);
    CHECK(thread.processor.Calls() == 1);
    CHECK(logs.Count(LogLevel::Info, "Preparation of", "cancelled") == 1);
    CHECK(logs.Count(LogLevel::Error, "Editor source preparation") == 0);
    CHECK(rig.source->Record().entries.IsEmpty());
    CHECK(thread.scene.SourcePackageFiles() == 1);
    CHECK(ShellHashMatches(thread, *ShellEntry(thread, VillainId)));

    thread.processor.Arm(0, nullptr);
    const AssetPrepareHandle leaf = CookOnThread(rig, LeafId);
    REQUIRE(leaf.generation != 0);
    stats = ThreadStats(*rig.source);
    CHECK(stats.cookedRecords == 1 && stats.cancelledPreparations == 1);
    rig.client->Release(leaf);
    const usize recorded = rig.source->Record().entries.Size();
    const usize files = thread.scene.SourcePackageFiles();
    CHECK(recorded > 0 && files > 1);
    rig.Reset();

    REQUIRE(rig.Open(thread.Config()));
    CHECK(rig.source->Record().entries.Size() == recorded);
    CHECK(thread.scene.SourcePackageFiles() == files - 1);
}

// 버린 일의 닫기 실패: 하나뿐인 패키지를 쿠킹하는 동안 handle을 놓아도(취소 표지) 남은 패키지가
// 없어 쿠킹은 성공하고 OnPrepared가 불린다. 그 listener가 연 패키지의 닫기가 실패하면 거두는 Tick이
// 그 오류이고, 결과는 버리되(cancelledPreparations 1) 원천은 고장 상태다(다음 Begin도 그 오류).
TEST(EditorAssetSource_ThreadAbandonedCloseFailureBreaks) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ThreadScene thread(env, "source-thread-abandon-broken");
    REQUIRE(thread.scene.ready);
    ThreadFailAllocator failing(env.allocator);
    EditorAssetSourceConfig config = thread.Config();
    config.allocator = &failing;
    BreakingListener listener(failing);
    PrepareGate gate;
    EditorAssetSource source;
    PrepareGateGuard openGate(gate);
    REQUIRE(source.Initialize(config));
    auto token = source.AddListener(listener);
    REQUIRE(token);
    auto made = source.CreateClient();
    REQUIRE(made);
    EditorAssetSourceClient& client = *made.Value();
    thread.processor.Arm(1, &gate);
    auto leaf = client.Begin(FixedId(LeafId), LoadPriority::Normal);
    REQUIRE(leaf);
    REQUIRE(source.Tick());
    REQUIRE(gate.entered.Wait() == platform::WaitResult::Signaled);
    client.Release(leaf.Value());
    gate.release.Signal();
    EditorAssetSourceTestAccess::WaitPrepared(source);
    failing.DisableFailure();
    const Result<void> harvested = source.Tick();
    CHECK(!harvested && harvested.Error() == ErrorCode::OutOfMemory);
    CHECK(listener.opened && listener.prepared == 1);
    const EditorAssetSourceStats stats = ThreadStats(source);
    CHECK(!stats.preparing && stats.cancelledPreparations == 1 && stats.cookedRecords == 0);
    const auto again = client.Begin(FixedId(LeafId), LoadPriority::Normal);
    CHECK(!again && again.Error() == ErrorCode::OutOfMemory);
    source.DestroyClient(client);
    source.RemoveListener(token.Value());
}

// RemoveListener 거두기: 일을 넘긴 뒤 바로 그 일의 listener를 떼면, 돌아왔을 때 일은 거둬졌다
// (preparing 거짓·preparations 1·listener 호출 1). 준비 스레드가 이미 끝났든 아니든 결과가 같다.
// 뗀 뒤의 일은 그 listener를 부르지 않는다.
TEST(EditorAssetSource_ThreadRemoveListenerHarvests) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ThreadScene thread(env, "source-thread-remove-listener");
    REQUIRE(thread.scene.ready);
    CountingListener listener;
    EditorAssetSource source;
    REQUIRE(source.Initialize(thread.Config()));
    auto token = source.AddListener(listener);
    REQUIRE(token);
    auto made = source.CreateClient();
    REQUIRE(made);
    EditorAssetSourceClient& client = *made.Value();
    auto leaf = client.Begin(FixedId(LeafId), LoadPriority::Normal);
    REQUIRE(leaf);
    REQUIRE(source.Tick());
    source.RemoveListener(token.Value());
    EditorAssetSourceStats stats = ThreadStats(source);
    CHECK(!stats.preparing && stats.preparations == 1 && stats.cookedRecords == 1);
    CHECK(stats.listeners == 0);
    CHECK(listener.prepared == 1);
    TestSink sink(env.allocator);
    CHECK(client.Pump(sink, AssetPrepareWork::Deliver));
    CHECK(IsReady(client, leaf.Value()));
    auto hero = client.Begin(FixedId(HeroId), LoadPriority::Normal);
    REQUIRE(hero);
    CHECK(client.Pump(sink, AssetPrepareWork::CookAndDeliver));
    CHECK(IsReady(client, hero.Value()));
    CHECK(listener.prepared == 1);
    client.Release(leaf.Value());
    client.Release(hero.Value());
    source.DestroyClient(client);
}

} // namespace rocks::test::editor_asset_source_thread_job_tests_file
