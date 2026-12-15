#include "EditorAssetSourceThreadSupport.h"

#include <EditorAssetSource/EditorAssetSourceClient.h>
#include <EditorAssetSource/EditorAssetSourceListener.h>
#include <Platform/Thread.h>
#include <TestSupport/Test.h>

// 에디터 원천 준비 스레드의 listener 규칙·기다림 시험이다(Docs/Design/AssetSystem 22.4.2 6·9
// AS5f4): OnPrepared는 준비 스레드에서 오고 그 안 Result 함수는 WrongThread다(원천 상태 그대로), 한
// 기록의 OnPrepared는 그 기록을 넘기는 OnEntriesChanged보다 먼저 끝나고 OnPrepared끼리 겹치지
// 않는다. RemoveListener·CookAndDeliver는 끝나지 않은 일을 기다려 거둔다(preparationWaits). helper
// 스레드가 Game이 정말 기다리는 중임을 본 뒤 처리기 gate를 풀어 기다리는 분기를 결정적으로
// 지난다(시간에 기대지 않는다).
namespace rocks::test::editor_asset_source_thread_listener_tests_file {

using namespace rocks::editor_source_test;

// 시험이 기록하는 listener 호출 수의 상한이다(넘으면 세기만 한다).
constexpr uint32 MaxRecordedCalls = 8;
// OnPrepared 안에서 부르는 Result 함수 수다(Tick·Describe·CreateClient·AddListener·Begin·
// Pump(Deliver)·Pump(CookAndDeliver)·FindByPath·AssetType·PrimaryInfo).
constexpr uint32 PreparedCallCount = 10;

// OnPrepared 한 번의 기록이다(준비 스레드가 쓰고 시험은 완료 뒤 읽는다).
struct PreparedCall {
    uint64 thread = 0;
    uint32 sequence = 0;
    usize packages = 0;
    ErrorCode errors[PreparedCallCount] = {};
};

// OnEntriesChanged 한 번의 기록이다(Game).
struct ChangedCall {
    uint32 sequence = 0;
    usize added = 0;
};

// 규칙 시험 listener다: 두 스레드가 같은 순번(원자 값)을 쓰고, OnPrepared 안에서 원천·client의
// Result 함수를 모두 불러 오류를 남긴다.
class RulesListener final : public EditorAssetSourceListener {
public:
    explicit RulesListener(Allocator& allocator) noexcept : sink_(allocator), info_(allocator) {
    }

    void OnPrepared(const CookArtifactRequest& request) noexcept override {
        const uint32 inside = inside_.FetchAdd<platform::MemoryOrder::AcquireRelease>(1) + 1;
        if (inside > maxInside) {
            maxInside = inside;
        }

        if (prepared < MaxRecordedCalls) {
            PreparedCall& call = preparedCalls[prepared];
            call.thread = platform::CurrentThreadId();
            call.sequence = Next();
            call.packages = request.packages.Size();
            CallSource(call.errors);
        }

        ++prepared;
        (void)inside_.FetchSub<platform::MemoryOrder::AcquireRelease>(1);
    }

    void OnEntriesChanged(const EditorAssetSourceClient&, Span<const CookedManifestEntry* const>,
                          Span<const CookedManifestEntry* const> added) noexcept override {
        if (changed < MaxRecordedCalls) {
            changedCalls[changed].sequence = Next();
            changedCalls[changed].added = added.Size();
        }

        ++changed;
    }

    EditorAssetSource* source = nullptr;
    EditorAssetSourceClient* client = nullptr;
    PreparedCall preparedCalls[MaxRecordedCalls] = {};
    ChangedCall changedCalls[MaxRecordedCalls] = {};
    uint32 prepared = 0;
    uint32 changed = 0;
    uint32 maxInside = 0;

private:
    uint32 Next() noexcept {
        return sequence_.FetchAdd<platform::MemoryOrder::AcquireRelease>(1) + 1;
    }

    // 원천·client의 Result 함수를 모두 부른다(다른 스레드라 모두 WrongThread여야 한다).
    void CallSource(ErrorCode (&errors)[PreparedCallCount]) noexcept {
        uint32 at = 0;
        const auto note = [&](ErrorCode error) noexcept { errors[at++] = error; };
        const auto errorOf = [](const auto& result) noexcept {
            return result ? ErrorCode::None : result.Error();
        };
        EditorAssetSourceStats stats;

        note(errorOf(source->Tick()));
        note(errorOf(source->Describe(stats)));
        note(errorOf(source->CreateClient()));
        note(errorOf(source->AddListener(*this)));
        note(errorOf(client->Begin(FixedId(HeroId), LoadPriority::Normal)));
        note(errorOf(client->Pump(sink_, AssetPrepareWork::Deliver)));
        note(errorOf(client->Pump(sink_, AssetPrepareWork::CookAndDeliver)));
        note(errorOf(client->FindByPath("Content/Leaf.rasset")));
        note(errorOf(client->AssetType(FixedId(LeafId))));
        note(errorOf(client->PrimaryInfo(FixedId(LeafId), info_)));
    }

    TestSink sink_;
    AssetPrimaryInfo info_;
    platform::Atomic<uint32> sequence_{0};
    platform::Atomic<uint32> inside_{0};
};

// OnPrepared 수만 세는 listener다(준비 스레드가 쓰고 시험은 거둔 뒤 읽는다).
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

// Game이 끝나지 않은 일을 기다리는 것을 본 뒤 처리기 gate를 푸는 helper 스레드 문맥이다.
struct GameWaitRelease {
    EditorAssetSource* source = nullptr;
    PrepareGate* gate = nullptr;
    bool stop = false;
    bool observed = false;
};

void RunGameWaitRelease(void* raw) noexcept {
    GameWaitRelease& context = *static_cast<GameWaitRelease*>(raw);
    context.observed = EditorAssetSourceTestAccess::WaitGameWaiting(*context.source, context.stop);
    context.gate->release.Signal();
}

// helper를 시작한다(실패하면 gate를 풀어 둔다 — 시험이 멈추지 않는다).
bool StartGameWaitRelease(platform::Thread& thread, GameWaitRelease& context) noexcept {
    if (thread.Start(&RunGameWaitRelease, &context) == platform::ThreadStatus::Success) {
        return true;
    }

    context.gate->release.Signal();
    return false;
}

// helper를 끝내고 기다림을 봤는지 돌려준다(Game이 기다리지 않았으면 stop으로 끝낸다).
bool FinishGameWaitRelease(platform::Thread& thread, GameWaitRelease& context) noexcept {
    EditorAssetSourceTestAccess::StopGameWaiting(*context.source, context.stop);
    (void)thread.Join();
    return context.observed;
}

// OnPrepared 규칙: 준비 스레드(원천을 만든 스레드가 아님)에서 오고, 그 안 Result 함수는 모두
// WrongThread이며 원천 상태는 그대로다(listener 없는 실행과 같은 결과 — 쿠킹 2·넘기기 2·기다림 0).
// 한 기록의 OnPrepared는 그 기록을 넘기는 OnEntriesChanged보다 먼저 끝나고(순번), OnPrepared끼리
// 겹치지 않는다. Tick·Pump(Deliver)·Describe는 기다리지 않는다(preparationWaits 0).
TEST(EditorAssetSource_ThreadOnPreparedRules) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ThreadScene thread(env, "source-thread-prepared-rules");
    REQUIRE(thread.scene.ready);
    RulesListener listener(env.allocator);
    DeliverRig rig(thread.scene);
    auto made = UniquePtr<EditorAssetSource>::TryMake(env.allocator);
    REQUIRE(made);
    rig.source = Move(made.Value());
    REQUIRE(rig.source->Initialize(thread.Config()));
    auto token = rig.source->AddListener(listener);
    REQUIRE(token);
    auto created = rig.source->CreateClient();
    REQUIRE(created);
    rig.client = created.Value();
    listener.source = rig.source.Get();
    listener.client = rig.client;
    const uint64 owner = platform::CurrentThreadId();
    auto leaf = rig.client->Begin(FixedId(LeafId), LoadPriority::Normal);
    auto villain = rig.client->Begin(FixedId(VillainId), LoadPriority::Normal);
    REQUIRE(leaf && villain);
    TestSink sink(env.allocator);
    for (uint32 round = 0; round < 2; ++round) {
        REQUIRE(rig.source->Tick());
        EditorAssetSourceTestAccess::WaitPrepared(*rig.source);
        REQUIRE(rig.client->Pump(sink, AssetPrepareWork::Deliver));
    }

    CHECK(IsReady(*rig.client, leaf.Value()) && IsReady(*rig.client, villain.Value()));
    REQUIRE(listener.prepared == 2 && listener.changed == 2);
    CHECK(listener.maxInside == 1);
    for (uint32 at = 0; at < 2; ++at) {
        const PreparedCall& call = listener.preparedCalls[at];
        CHECK(call.thread != 0 && call.thread != owner);
        CHECK(call.sequence < listener.changedCalls[at].sequence);
        CHECK(call.packages == listener.changedCalls[at].added);
        for (const ErrorCode error : call.errors) {
            CHECK(error == ErrorCode::WrongThread);
        }
    }

    CHECK(listener.preparedCalls[0].thread == listener.preparedCalls[1].thread);
    CHECK(listener.changedCalls[0].sequence < listener.preparedCalls[1].sequence);
    const EditorAssetSourceStats stats = ThreadStats(*rig.source);
    CHECK(stats.preparations == 2 && stats.deliveries == 2 && stats.clients == 1);
    CHECK(stats.preparationWaits == 0 && stats.preparationWaitNanoseconds == 0);
    CHECK(stats.handles == 2 && !stats.preparing);
    rig.client->Release(leaf.Value());
    rig.client->Release(villain.Value());
    rig.source->RemoveListener(token.Value());
}

// RemoveListener 기다림: 처리기 gate에서 일이 멈춘 동안 그 일의 listener를 떼면 Game은 끝나지 않은
// 일을 기다린다(helper가 표지를 본 뒤 gate를 푼다). 돌아오면 일은 거둬졌고(preparing 거짓·
// preparations 1·세 listener 호출 1) preparationWaits는 1이다. 끝났지만 거두지 않은 일의 listener를
// 떼면 거두되 기다림으로 세지 않는다. 일이 없을 때 떼면 기다리지 않고, 뗀 뒤의 일은 그 listener를
// 부르지 않는다.
TEST(EditorAssetSource_ThreadRemoveListenerWaits) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ThreadScene thread(env, "source-thread-remove-waits");
    REQUIRE(thread.scene.ready);
    CountingListener first;
    CountingListener second;
    CountingListener third;
    PrepareGate gate;
    EditorAssetSource source;
    PrepareGateGuard openGate(gate);
    REQUIRE(source.Initialize(thread.Config()));
    auto firstToken = source.AddListener(first);
    auto secondToken = source.AddListener(second);
    auto thirdToken = source.AddListener(third);
    REQUIRE(firstToken && secondToken && thirdToken);
    auto made = source.CreateClient();
    REQUIRE(made);
    EditorAssetSourceClient& client = *made.Value();
    thread.processor.Arm(1, &gate);
    auto leaf = client.Begin(FixedId(LeafId), LoadPriority::Normal);
    REQUIRE(leaf);
    REQUIRE(source.Tick());
    REQUIRE(gate.entered.Wait() == platform::WaitResult::Signaled);
    GameWaitRelease helper;
    helper.source = &source;
    helper.gate = &gate;
    platform::Thread releaser;
    REQUIRE(StartGameWaitRelease(releaser, helper));
    source.RemoveListener(firstToken.Value());
    CHECK(FinishGameWaitRelease(releaser, helper));
    EditorAssetSourceStats stats = ThreadStats(source);
    CHECK(!stats.preparing && stats.preparations == 1 && stats.listeners == 2);
    CHECK(stats.preparationWaits == 1);
    CHECK(first.prepared == 1 && second.prepared == 1 && third.prepared == 1);
    thread.processor.Arm(0, nullptr);
    auto villain = client.Begin(FixedId(VillainId), LoadPriority::Normal);
    REQUIRE(villain);
    REQUIRE(source.Tick());
    EditorAssetSourceTestAccess::WaitPrepared(source);
    source.RemoveListener(secondToken.Value());
    stats = ThreadStats(source);
    CHECK(!stats.preparing && stats.preparations == 2 && stats.listeners == 1);
    CHECK(stats.preparationWaits == 1);
    CHECK(first.prepared == 1 && second.prepared == 2 && third.prepared == 2);
    source.RemoveListener(thirdToken.Value());
    stats = ThreadStats(source);
    CHECK(stats.preparationWaits == 1 && stats.listeners == 0);
    auto hero = client.Begin(FixedId(HeroId), LoadPriority::Normal);
    REQUIRE(hero);
    REQUIRE(source.Tick());
    REQUIRE(HarvestThreadJob(source));
    CHECK(ThreadStats(source).preparations == 3);
    CHECK(first.prepared == 1 && second.prepared == 2 && third.prepared == 2);
    client.Release(leaf.Value());
    client.Release(villain.Value());
    client.Release(hero.Value());
    source.DestroyClient(client);
}

// CookAndDeliver 기다림: 그 client의 기록을 넘기고 처리기 gate에서 멈춘 일을 기다린다(helper가
// 표지를 본 뒤 gate를 푼다 — preparationWaits 1, Ready). 이미 끝난 일을 거둘 때는 세지
// 않는다(Tick으로 넘기고 완료 뒤 CookAndDeliver — preparationWaits 그대로, Ready).
TEST(EditorAssetSource_ThreadCookAndDeliverWaitCount) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ThreadScene thread(env, "source-thread-cook-waits");
    REQUIRE(thread.scene.ready);
    PrepareGate gate;
    DeliverRig rig(thread.scene);
    REQUIRE(rig.Open(thread.Config()));
    PrepareGateGuard openGate(gate);
    thread.processor.Arm(1, &gate);
    auto leaf = rig.client->Begin(FixedId(LeafId), LoadPriority::Normal);
    REQUIRE(leaf);
    GameWaitRelease helper;
    helper.source = rig.source.Get();
    helper.gate = &gate;
    platform::Thread releaser;
    REQUIRE(StartGameWaitRelease(releaser, helper));
    TestSink sink(env.allocator);
    CHECK(rig.client->Pump(sink, AssetPrepareWork::CookAndDeliver));
    CHECK(FinishGameWaitRelease(releaser, helper));
    CHECK(IsReady(*rig.client, leaf.Value()));
    EditorAssetSourceStats stats = ThreadStats(*rig.source);
    CHECK(stats.preparationWaits == 1 && stats.preparations == 1 && !stats.preparing);
    thread.processor.Arm(0, nullptr);
    auto villain = rig.client->Begin(FixedId(VillainId), LoadPriority::Normal);
    REQUIRE(villain);
    REQUIRE(rig.source->Tick());
    EditorAssetSourceTestAccess::WaitPrepared(*rig.source);
    CHECK(rig.client->Pump(sink, AssetPrepareWork::CookAndDeliver));
    CHECK(IsReady(*rig.client, villain.Value()));
    stats = ThreadStats(*rig.source);
    CHECK(stats.preparationWaits == 1 && stats.preparations == 2);
    rig.client->Release(leaf.Value());
    rig.client->Release(villain.Value());
}

} // namespace rocks::test::editor_asset_source_thread_listener_tests_file
