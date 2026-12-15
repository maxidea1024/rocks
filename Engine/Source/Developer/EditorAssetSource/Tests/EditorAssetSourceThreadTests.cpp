#include "EditorAssetSourceThreadSupport.h"

#include <Base/InitializerList.h>
#include <EditorAssetSource/EditorAssetSourceClient.h>
#include <EditorAssetSource/EditorAssetSourceListener.h>
#include <TestSupport/Test.h>

// 에디터 원천 준비 스레드(Thread 방식) 시험이다(Docs/Design/AssetSystem 22.4.2 9 AS5f3b): 시작과
// 준비 스레드 쿠킹(원천 집합이 그 스레드 것), gate에서 멈춘 동안 Game 함수(Tick·Status·Pump
// Deliver·Describe)가 기다리지 않음과 일 하나·일 도중 Begin 새 기록, Describe·Status는 거두지 않음,
// CookAndDeliver가 다른 기록의 일을 기다려 거둔 뒤 자기 기록을 넘김, 일 중 놓기·파괴(취소·join),
// 스냅숏 갱신·같은 Revision이면 복사 없음·갱신 할당 실패, Inline과 같은 넘기기 결과, 닫기 실패의
// 고장 상태(Tick·Pump가 거둠). 순서는 처리기 gate와 완료 신호로 정한다(시간에 기대지 않는다).
namespace rocks::test::editor_asset_source_thread_tests_file {

using namespace rocks::editor_source_test;

// 할당 실패 지점을 도는 상한이다(넘으면 시험 실패 — 끝나지 않는 실패 주입).
constexpr uint64 ThreadFailureAttemptLimit = 1000;

// 일 하나를 거두기까지 돈다: 넘긴 일의 완료를 기다리고 Tick으로 거둔다.
bool HarvestThreadJob(EditorAssetSource& source) noexcept {
    EditorAssetSourceTestAccess::WaitPrepared(source);
    return static_cast<bool>(source.Tick());
}

// Begin → Tick(넘기기) → 완료 대기 → Tick(거두기)이다(실패하면 빈 handle).
AssetPrepareHandle CookOnThread(DeliverRig& rig, uint64 id) noexcept {
    auto begun = rig.client->Begin(FixedId(id), LoadPriority::Normal);
    if (!begun || !rig.source->Tick() || !HarvestThreadJob(*rig.source)) {
        return AssetPrepareHandle{};
    }

    return begun.Value();
}

// sink 두 개의 항목이 asset·패키지 해시·크기·쿠킹 키까지 같은지다.
bool SameThreadEntries(const TestSink& left, const TestSink& right) noexcept {
    if (left.entries.Size() != right.entries.Size()) {
        return false;
    }

    for (const CookedManifestEntry& entry : left.entries) {
        bool matched = false;
        for (const CookedManifestEntry& other : right.entries) {
            matched = matched ||
                      (other.asset == entry.asset && other.packageHash == entry.packageHash &&
                       other.packageBytes == entry.packageBytes && other.cookKey == entry.cookKey);
        }

        if (!matched) {
            return false;
        }
    }

    return true;
}

// OnPrepared에서 원천 집합으로 Base를 열어 두고 그 스레드의 할당을 모두 실패시킨다(뒤이은 닫기가
// 실패한다 — 준비 스레드 쪽 고장).
class BreakingListener final : public EditorAssetSourceListener {
public:
    explicit BreakingListener(ThreadFailAllocator& failing) noexcept : failing_(failing) {
    }

    void OnPrepared(const CookArtifactRequest& request) noexcept override {
        opened = static_cast<bool>(request.editorPackages->Open(FixedId(BaseId)));
        ++prepared;
        failing_.FailFromAttempt(1);
    }

    void OnEntriesChanged(const EditorAssetSourceClient&, Span<const CookedManifestEntry* const>,
                          Span<const CookedManifestEntry* const>) noexcept override {
    }

    bool opened = false;
    uint32 prepared = 0;

private:
    ThreadFailAllocator& failing_;
};

// 시작: Thread Initialize는 스냅숏 하나를 복사하고 준비 스레드를 연다. Tick은 넘기고 돌아오며,
// 완료 뒤에도 Describe·Status는 거두지 않는다(preparing 참, Pending). 다음 Tick이 거두고 Deliver로
// Ready다. 원천 집합 쿠킹이 성공하므로 그 Registry는 준비 스레드 것이다. 파괴는 루트 잠금을 놓는다.
TEST(EditorAssetSource_ThreadStartCooks) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ThreadScene thread(env, "source-thread-start");
    REQUIRE(thread.scene.ready);
    DeliverRig rig(thread.scene);
    REQUIRE(rig.Open(thread.Config()));
    EditorAssetSourceStats stats = ThreadStats(*rig.source);
    CHECK(stats.snapshotCopies == 1 && !stats.preparing && stats.preparations == 0);
    auto villain = rig.client->Begin(FixedId(VillainId), LoadPriority::Normal);
    REQUIRE(villain);
    REQUIRE(rig.source->Tick());
    EditorAssetSourceTestAccess::WaitPrepared(*rig.source);
    stats = ThreadStats(*rig.source);
    CHECK(stats.preparing && stats.pendingRecords == 1 && stats.cookedRecords == 0);
    CHECK(stats.preparations == 0);
    CHECK(IsWaiting(*rig.client, villain.Value()));
    REQUIRE(rig.source->Tick());
    stats = ThreadStats(*rig.source);
    CHECK(!stats.preparing && stats.pendingRecords == 0 && stats.cookedRecords == 1);
    CHECK(stats.preparations == 1 && stats.lastCooked == thread.processor.Calls());
    CHECK(stats.lastCooked > 0 && stats.snapshotCopies == 1);
    TestSink sink(env.allocator);
    REQUIRE(rig.client->Pump(sink, AssetPrepareWork::Deliver));
    CHECK(IsReady(*rig.client, villain.Value()));
    CHECK(SortedIds(sink.lastAdd.View(), {BaseId, HeroId, VillainId}));
    rig.client->Release(villain.Value());
    rig.Reset();
    CHECK(thread.scene.SourceLockFree());
}

// gate에서 준비 스레드가 멈춘 동안 Tick·Status·Pump(Deliver)·Describe는 돌아온다(새 일 없음 —
// 일은 하나, 넘기기 없음, preparing 참). 그동안 Begin은 일에 있는 기록에 붙지 않고 새 기록이다.
// gate를 풀면 Tick마다 하나씩 거두고 다음을 넘겨 모두 Ready가 된다.
TEST(EditorAssetSource_ThreadGateKeepsGameFree) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PrepareGate gate;
    ThreadScene thread(env, "source-thread-gate");
    REQUIRE(thread.scene.ready);
    DeliverRig rig(thread.scene);
    REQUIRE(rig.Open(thread.Config()));
    PrepareGateGuard openGate(gate);
    thread.processor.Arm(1, &gate);
    auto villain = rig.client->Begin(FixedId(VillainId), LoadPriority::Normal);
    REQUIRE(villain);
    REQUIRE(rig.source->Tick());
    REQUIRE(gate.entered.Wait() == platform::WaitResult::Signaled);
    CHECK(rig.source->Tick());
    TestSink sink(env.allocator);
    CHECK(rig.client->Pump(sink, AssetPrepareWork::Deliver));
    CHECK(sink.addCalls == 0);
    CHECK(IsWaiting(*rig.client, villain.Value()));
    EditorAssetSourceStats stats = ThreadStats(*rig.source);
    CHECK(stats.preparing && stats.pendingRecords == 1 && stats.preparations == 0);
    auto again = rig.client->Begin(FixedId(VillainId), LoadPriority::Normal);
    auto leaf = rig.client->Begin(FixedId(LeafId), LoadPriority::Normal);
    REQUIRE(again);
    REQUIRE(leaf);
    CHECK(rig.source->Tick());
    stats = ThreadStats(*rig.source);
    CHECK(stats.preparing && stats.pendingRecords == 3 && stats.handles == 3);
    CHECK(stats.preparations == 0);
    gate.release.Signal();
    // 일마다 거두고 다음 일을 넘긴다(villain → 다시 villain → leaf — Begin 순번).
    REQUIRE(HarvestThreadJob(*rig.source));
    stats = ThreadStats(*rig.source);
    CHECK(stats.preparing && stats.preparations == 1 && stats.cookedRecords == 1);
    REQUIRE(HarvestThreadJob(*rig.source));
    REQUIRE(HarvestThreadJob(*rig.source));
    stats = ThreadStats(*rig.source);
    CHECK(!stats.preparing && stats.preparations == 3 && stats.cookedRecords == 3);
    CHECK(stats.pendingRecords == 0);
    CHECK(rig.client->Pump(sink, AssetPrepareWork::Deliver));
    CHECK(IsReady(*rig.client, villain.Value()));
    CHECK(IsReady(*rig.client, again.Value()));
    CHECK(IsReady(*rig.client, leaf.Value()));
    rig.client->Release(villain.Value());
    rig.client->Release(again.Value());
    rig.client->Release(leaf.Value());
}

// CookAndDeliver는 다른 기록(다른 client)의 일이 있으면 그 끝을 기다려 거둔 뒤 자기 기록을 넘기고
// 기다려 넘긴다. 거둔 다른 기록은 Cooked로 남아 그 client의 Deliver가 넘긴다. 일이 없을 때의
// CookAndDeliver는 넘기고 기다려 그 자리에서 Ready다.
TEST(EditorAssetSource_ThreadCookAndDeliverWaits) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PrepareGate gate;
    ThreadScene thread(env, "source-thread-wait");
    REQUIRE(thread.scene.ready);
    DeliverRig rig(thread.scene);
    REQUIRE(rig.Open(thread.Config()));
    PrepareGateGuard openGate(gate);
    auto made = rig.source->CreateClient();
    REQUIRE(made);
    EditorAssetSourceClient& other = *made.Value();
    thread.processor.Arm(1, &gate);
    auto villain = rig.client->Begin(FixedId(VillainId), LoadPriority::Normal);
    REQUIRE(villain);
    REQUIRE(rig.source->Tick());
    REQUIRE(gate.entered.Wait() == platform::WaitResult::Signaled);
    auto leaf = other.Begin(FixedId(LeafId), LoadPriority::Normal);
    REQUIRE(leaf);
    gate.release.Signal();
    TestSink otherSink(env.allocator);
    CHECK(other.Pump(otherSink, AssetPrepareWork::CookAndDeliver));
    CHECK(IsReady(other, leaf.Value()));
    CHECK(SortedIds(otherSink.lastAdd.View(), {LeafId}));
    CHECK(IsWaiting(*rig.client, villain.Value()));
    EditorAssetSourceStats stats = ThreadStats(*rig.source);
    CHECK(!stats.preparing && stats.preparations == 2 && stats.cookedRecords == 2);
    TestSink sink(env.allocator);
    CHECK(rig.client->Pump(sink, AssetPrepareWork::Deliver));
    CHECK(IsReady(*rig.client, villain.Value()));
    auto hero = rig.client->Begin(FixedId(HeroId), LoadPriority::Normal);
    REQUIRE(hero);
    CHECK(rig.client->Pump(sink, AssetPrepareWork::CookAndDeliver));
    CHECK(IsReady(*rig.client, hero.Value()));
    CHECK(!ThreadStats(*rig.source).preparing);
    rig.client->Release(villain.Value());
    rig.client->Release(hero.Value());
    other.Release(leaf.Value());
    rig.source->DestroyClient(other);
}

// 일 중 놓기·파괴: gate에서 멈춘 동안 마지막 handle을 놓으면 기록은 세지 않고(handle 0·Pending 0)
// 일은 남는다. gate를 풀고 client와 원천을 파괴하면 취소(다음 패키지 전 — 처리기 호출 1)·join이다.
// 취소는 Error 로그가 아니고, 루트 잠금은 놓인다.
TEST(EditorAssetSource_ThreadDestroyDuringJob) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceLogs logs;
    PrepareGate gate;
    ThreadScene thread(env, "source-thread-destroy");
    REQUIRE(thread.scene.ready);
    DeliverRig rig(thread.scene);
    REQUIRE(rig.Open(thread.Config()));
    PrepareGateGuard openGate(gate);
    thread.processor.Arm(1, &gate);
    auto villain = rig.client->Begin(FixedId(VillainId), LoadPriority::Normal);
    REQUIRE(villain);
    REQUIRE(rig.source->Tick());
    REQUIRE(gate.entered.Wait() == platform::WaitResult::Signaled);
    rig.client->Release(villain.Value());
    const EditorAssetSourceStats stats = ThreadStats(*rig.source);
    CHECK(stats.preparing && stats.handles == 0 && stats.pendingRecords == 0);
    gate.release.Signal();
    rig.Reset();
    CHECK(thread.processor.Calls() == 1);
    CHECK(thread.scene.SourceLockFree());
    CHECK(logs.Count(LogLevel::Error, "Editor source preparation") == 0);
}

// 스냅숏 갱신: 셸 색인이 바뀌면 다음 넘기기가 복사하고(snapshotCopies), Revision이 같으면 복사하지
// 않는다. 갱신한 스냅숏으로 쿠킹한 결과는 Ready다.
TEST(EditorAssetSource_ThreadSnapshotRefresh) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ThreadScene thread(env, "source-thread-snapshot");
    REQUIRE(thread.scene.ready);
    DeliverRig rig(thread.scene);
    REQUIRE(rig.Open(thread.Config()));
    const AssetPrepareHandle leaf = CookOnThread(rig, LeafId);
    REQUIRE(leaf.generation != 0);
    CHECK(ThreadStats(*rig.source).snapshotCopies == 1);
    REQUIRE(thread.Reindex());
    const AssetPrepareHandle villain = CookOnThread(rig, VillainId);
    REQUIRE(villain.generation != 0);
    CHECK(ThreadStats(*rig.source).snapshotCopies == 2);
    const AssetPrepareHandle hero = CookOnThread(rig, HeroId);
    REQUIRE(hero.generation != 0);
    const EditorAssetSourceStats stats = ThreadStats(*rig.source);
    CHECK(stats.snapshotCopies == 2 && stats.preparations == 3 && stats.cookedRecords == 3);
    TestSink sink(env.allocator);
    CHECK(rig.client->Pump(sink, AssetPrepareWork::Deliver));
    CHECK(IsReady(*rig.client, leaf));
    CHECK(IsReady(*rig.client, villain));
    CHECK(IsReady(*rig.client, hero));
    rig.client->Release(leaf);
    rig.client->Release(villain);
    rig.client->Release(hero);
}

// 넘기기(Game — 준비 스레드가 쉰다)의 모든 할당 실패 지점: 그 기록은 OutOfMemory로 Failed이고 일을
// 넘기지 않으며(preparing 거짓) 스냅숏은 그대로다(snapshotCopies 불변). 색인이 바뀐 뒤에는 스냅숏
// 복사의 실패 지점이 더해진다. 지나면 넘겨 쿠킹하고 그때 복사한다. CookAndDeliver의 Game 쪽 실패
// 지점도 같은 기록 실패이고 Pump 오류가 아니다.
TEST(EditorAssetSource_ThreadSnapshotRefreshFailures) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ThreadScene thread(env, "source-thread-snapshot-oom");
    REQUIRE(thread.scene.ready);
    ThreadFailAllocator failing(env.allocator);
    EditorAssetSourceConfig config = thread.Config();
    config.allocator = &failing;
    DeliverRig rig(thread.scene);
    REQUIRE(rig.Open(config));
    // 실패 지점마다 새 기록(Leaf)을 넘겨 본다. 실패 수를 돌려준다.
    const auto failures = [&]() noexcept {
        uint32 failed = 0;
        for (uint64 attempt = 1;; ++attempt) {
            const uint64 copies = ThreadStats(*rig.source).snapshotCopies;
            auto begun = rig.client->Begin(FixedId(LeafId), LoadPriority::Normal);
            CHECK(begun);
            if (!begun || attempt >= ThreadFailureAttemptLimit) {
                return failed;
            }

            failing.FailOnAttempt(attempt);
            const Result<void> ticked = rig.source->Tick();
            failing.DisableFailure();
            CHECK(ticked);
            if (ThreadStats(*rig.source).preparing) {
                CHECK(HarvestThreadJob(*rig.source));
                CHECK(rig.client->Status(begun.Value()).state != AssetPrepareState::Failed);
                rig.client->Release(begun.Value());
                break;
            }

            const AssetPrepareStatus status = rig.client->Status(begun.Value());
            CHECK(status.state == AssetPrepareState::Failed);
            CHECK(status.error == ErrorCode::OutOfMemory);
            CHECK(ThreadStats(*rig.source).snapshotCopies == copies);
            rig.client->Release(begun.Value());
            ++failed;
            CHECK(attempt + 1 < ThreadFailureAttemptLimit);
        }

        return failed;
    };

    const uint32 plain = failures();
    CHECK(ThreadStats(*rig.source).snapshotCopies == 1);
    REQUIRE(thread.Reindex());
    const uint32 copying = failures();
    CHECK(plain > 0);
    CHECK(copying > plain);
    CHECK(ThreadStats(*rig.source).snapshotCopies == 2);

    // CookAndDeliver: 넘기기·넘겨주기(Game)의 실패 지점마다 그 handle은 OutOfMemory로 Failed이고
    // Pump는 성공이다. 셸 색인이 바뀐 뒤 스냅숏은 복사가 성공한 한 번만 늘어난다.
    REQUIRE(thread.Reindex());
    TestSink sink(env.allocator);
    uint32 pumped = 0;
    for (uint64 attempt = 1; attempt < ThreadFailureAttemptLimit; ++attempt) {
        auto begun = rig.client->Begin(FixedId(LeafId), LoadPriority::Normal);
        REQUIRE(begun);
        failing.FailOnAttempt(attempt);
        const Result<void> cooked = rig.client->Pump(sink, AssetPrepareWork::CookAndDeliver);
        failing.DisableFailure();
        CHECK(cooked);
        const AssetPrepareStatus status = rig.client->Status(begun.Value());
        rig.client->Release(begun.Value());
        if (status.state == AssetPrepareState::Ready) {
            break;
        }

        CHECK(status.state == AssetPrepareState::Failed && status.error == ErrorCode::OutOfMemory);
        ++pumped;
        CHECK(attempt + 1 < ThreadFailureAttemptLimit);
    }

    CHECK(pumped > 0);
    CHECK(!ThreadStats(*rig.source).preparing);
    CHECK(ThreadStats(*rig.source).snapshotCopies == 3);
}

// Thread와 Inline은 같은 넘기기 결과다: Thread로 새로 쿠킹해 넘긴 항목과, 기록을 지워 Inline으로
// 새로 쿠킹해 넘긴 항목이 asset·패키지 해시·크기·쿠킹 키까지 같다(같은 처리기 표).
TEST(EditorAssetSource_ThreadMatchesInline) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ThreadScene thread(env, "source-thread-same");
    REQUIRE(thread.scene.ready);
    TestSink threaded(env.allocator);
    TestSink inlined(env.allocator);
    const auto deliver = [&](EditorPrepareMode mode, TestSink& sink) noexcept {
        EditorAssetSourceConfig config = thread.Config();
        config.prepareMode = mode;
        DeliverRig rig(thread.scene);
        REQUIRE(rig.Open(config));
        auto villain = rig.client->Begin(FixedId(VillainId), LoadPriority::Normal);
        auto leaf = rig.client->Begin(FixedId(LeafId), LoadPriority::Normal);
        REQUIRE(villain);
        REQUIRE(leaf);
        CHECK(rig.client->Pump(sink, AssetPrepareWork::CookAndDeliver));
        CHECK(IsReady(*rig.client, villain.Value()));
        CHECK(IsReady(*rig.client, leaf.Value()));
        CHECK(ThreadStats(*rig.source).reusedPackages == 0);
        rig.client->Release(villain.Value());
        rig.client->Release(leaf.Value());
    };

    deliver(EditorPrepareMode::Thread, threaded);
    // 기록을 지우면 다음 Initialize 정리가 패키지 파일을 지워 Inline이 새로 쿠킹한다.
    thread.scene.project.files.Remove(SourceRecord);
    deliver(EditorPrepareMode::Inline, inlined);
    CHECK(threaded.entries.Size() == 4);
    CHECK(SameThreadEntries(threaded, inlined));
}

// 닫기 실패(Thread): 준비 스레드의 닫기가 실패하면 거두는 Tick이 그 오류이고 원천은 고장 상태다.
// 막 쿠킹한 기록은 Cooked로 남아 넘길 수 있고, 남은 Pending 기록은 그 오류로 Failed다. 다음 Tick도
// 같은 오류다.
TEST(EditorAssetSource_ThreadCloseFailureBreaks) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ThreadScene thread(env, "source-thread-broken");
    REQUIRE(thread.scene.ready);
    ThreadFailAllocator failing(env.allocator);
    EditorAssetSourceConfig config = thread.Config();
    config.allocator = &failing;
    BreakingListener listener(failing);
    EditorAssetSource source;
    REQUIRE(source.Initialize(config));
    auto token = source.AddListener(listener);
    REQUIRE(token);
    auto made = source.CreateClient();
    REQUIRE(made);
    EditorAssetSourceClient& client = *made.Value();
    auto villain = client.Begin(FixedId(VillainId), LoadPriority::Normal);
    auto leaf = client.Begin(FixedId(LeafId), LoadPriority::Normal);
    REQUIRE(villain);
    REQUIRE(leaf);
    REQUIRE(source.Tick());
    EditorAssetSourceTestAccess::WaitPrepared(source);
    failing.DisableFailure();
    const Result<void> harvested = source.Tick();
    CHECK(!harvested && harvested.Error() == ErrorCode::OutOfMemory);
    CHECK(listener.opened && listener.prepared == 1);
    CHECK(!ThreadStats(source).preparing);
    const AssetPrepareStatus failed = client.Status(leaf.Value());
    CHECK(failed.state == AssetPrepareState::Failed && failed.error == ErrorCode::OutOfMemory);
    TestSink sink(env.allocator);
    CHECK(client.Pump(sink, AssetPrepareWork::Deliver));
    CHECK(IsReady(client, villain.Value()));
    CHECK(source.Tick().Error() == ErrorCode::OutOfMemory);
    client.Release(villain.Value());
    client.Release(leaf.Value());
    source.DestroyClient(client);
    source.RemoveListener(token.Value());
}

// 닫기 실패를 Pump가 거둠(Thread): Tick 대신 Pump(Deliver)가 끝난 일을 거두면 막 쿠킹한 기록을 같은
// Pump에서 넘긴 뒤 그 닫기 오류를 돌려준다(원천은 고장 상태 — 남은 Pending은 그 오류로 Failed).
// 그 뒤 Begin·CookAndDeliver는 쿠킹 없이 같은 오류이고, Deliver는 넘길 것이 없어 성공이다.
TEST(EditorAssetSource_ThreadPumpHarvestsCloseFailure) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ThreadScene thread(env, "source-thread-pump-broken");
    REQUIRE(thread.scene.ready);
    ThreadFailAllocator failing(env.allocator);
    EditorAssetSourceConfig config = thread.Config();
    config.allocator = &failing;
    BreakingListener listener(failing);
    EditorAssetSource source;
    REQUIRE(source.Initialize(config));
    auto token = source.AddListener(listener);
    REQUIRE(token);
    auto made = source.CreateClient();
    REQUIRE(made);
    EditorAssetSourceClient& client = *made.Value();
    auto villain = client.Begin(FixedId(VillainId), LoadPriority::Normal);
    auto leaf = client.Begin(FixedId(LeafId), LoadPriority::Normal);
    REQUIRE(villain);
    REQUIRE(leaf);
    REQUIRE(source.Tick());
    EditorAssetSourceTestAccess::WaitPrepared(source);
    failing.DisableFailure();
    TestSink sink(env.allocator);
    const Result<void> harvested = client.Pump(sink, AssetPrepareWork::Deliver);
    CHECK(!harvested && harvested.Error() == ErrorCode::OutOfMemory);
    CHECK(listener.opened && listener.prepared == 1);
    CHECK(sink.addCalls == 1);
    CHECK(IsReady(client, villain.Value()));
    const AssetPrepareStatus failed = client.Status(leaf.Value());
    CHECK(failed.state == AssetPrepareState::Failed && failed.error == ErrorCode::OutOfMemory);
    const EditorAssetSourceStats stats = ThreadStats(source);
    CHECK(!stats.preparing && stats.preparations == 1 && stats.cookedRecords == 1);
    const uint32 cooks = thread.processor.Calls();
    const auto hero = client.Begin(FixedId(HeroId), LoadPriority::Normal);
    CHECK(!hero && hero.Error() == ErrorCode::OutOfMemory);
    const Result<void> again = client.Pump(sink, AssetPrepareWork::CookAndDeliver);
    CHECK(!again && again.Error() == ErrorCode::OutOfMemory);
    CHECK(thread.processor.Calls() == cooks);
    CHECK(client.Pump(sink, AssetPrepareWork::Deliver));
    CHECK(sink.addCalls == 1);
    client.Release(villain.Value());
    client.Release(leaf.Value());
    source.DestroyClient(client);
    source.RemoveListener(token.Value());
}

} // namespace rocks::test::editor_asset_source_thread_tests_file
