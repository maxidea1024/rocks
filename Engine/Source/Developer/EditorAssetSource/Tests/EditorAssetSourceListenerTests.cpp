#include "../Private/EditorSlotGeneration.h"
#include "EditorAssetSourceDeliverSupport.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/InitializerList.h>
#include <EditorAssetSource/EditorAssetSourceListener.h>
#include <Platform/Thread.h>
#include <TestSupport/NFailAllocator.h>

// 에디터 소스 listener 시험이다(Docs/Design/AssetSystem 22.4.1 AS5e1): AddListener 오류 순서·첫
// client 뒤 거부·RemoveListener 뒤 다시 더하기·세대, OnPrepared(기록마다 한 번·request 칸·재사용만·
// 실패 기록 없음·순서·CookAndDeliver·할당 실패·닫기 실패 뒤 Cooked), 재진입(상태 변경 WrongContext·
// 읽기는 됨), OnEntriesChanged(added·덮기·경로 remove·같은 항목·Held·미룸·새 판 보호·실패 없음·
// client 파괴·할당 실패). 계약 위반 Fatal은 EditorAssetSourceDeathTests.cpp다.
namespace rocks::test::editor_asset_source_listener_tests_file {

using namespace rocks::editor_source_test;

constexpr uint64 LOldId = 2953;
constexpr uint64 LNewId = 2954;
constexpr uint64 LPairId = 2955;
constexpr StringView LSpotPath = "Content/LSpot.rasset";
constexpr StringView LPairPath = "Content/LPair.rasset";
constexpr StringView BaseFile = "Content/Base.rasset";
constexpr StringView BaseLogical = "/Game/Base";
constexpr StringView FirstClientText = "listeners must be added before the first client";
// 알 수 없는 Pump 일·우선순위 값이다(WrongContext가 먼저인지 본다).
constexpr uint8 UnknownWork = 7;
constexpr uint8 UnknownPriority = 200;
// 가짜 시계에서 OnPrepared 한 번이 걸리는 시간(2 ms)이다.
constexpr uint64 ListenerNanoseconds = 2000000;

// Base 디스크 판을 태그 하나로 바꾼다(cookKey가 바뀐다).
bool ChangeBaseFile(SourceScene& scene, StringView version) noexcept {
    const PackageTagInput tags[] = {{"Rocks.TestVersion", version}};
    scene.project.files.Remove(BaseFile);
    return scene.AddAsset<BaseGameAsset>(BaseFile, BaseId, tags) && scene.Reindex();
}

// 두 id 목록이 같은지다(순서 포함).
bool SameIds(Span<const AssetId> left, Span<const AssetId> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize at = 0; at < left.Size(); ++at) {
        if (!(left[at] == right[at])) {
            return false;
        }
    }

    return true;
}

// ids가 엄격 오름차순인지다.
bool StrictlyAscending(Span<const AssetId> ids) noexcept {
    for (usize at = 1; at < ids.Size(); ++at) {
        if (!GuidLess(ids[at - 1].value, ids[at].value)) {
            return false;
        }
    }

    return true;
}

// listener 안에서 소스·client를 다시 불러 결과를 적는다(재진입 시험).
struct ReentryProbe {
    EditorAssetSource* source = nullptr;
    EditorAssetSourceClient* client = nullptr;
    AssetEntrySink* sink = nullptr;
    EditorAssetSourceListener* other = nullptr;
    AssetPrepareHandle handle{};
    Allocator* allocator = nullptr;
    uint32 runs = 0;
    // 상태 변경은 WrongContext, 읽기는 성공해야 한다 — 어긋난 수다.
    uint32 mismatches = 0;
    // Describe가 preparing을 답한 수다(OnPrepared 안 — 그 기록은 아직 Pending, 22.4.2 9).
    uint32 preparingRuns = 0;

    void Expect(bool good) noexcept {
        mismatches += good ? 0 : 1;
    }

    void Run() noexcept {
        ++runs;
        Expect(source->Tick().Error() == ErrorCode::WrongContext);
        Expect(source->CreateClient().Error() == ErrorCode::WrongContext);
        Expect(source->AddListener(*other).Error() == ErrorCode::WrongContext);
        Expect(client->Begin(FixedId(LeafId), LoadPriority::Normal).Error() ==
               ErrorCode::WrongContext);
        Expect(client->Begin(FixedId(LeafId), static_cast<LoadPriority>(UnknownPriority)).Error() ==
               ErrorCode::WrongContext);
        Expect(client->Pump(*sink, AssetPrepareWork::Deliver).Error() == ErrorCode::WrongContext);
        Expect(client->Pump(*sink, static_cast<AssetPrepareWork>(UnknownWork)).Error() ==
               ErrorCode::WrongContext);
        EditorAssetSourceStats stats;
        Expect(static_cast<bool>(source->Describe(stats)));
        if (stats.preparing) {
            ++preparingRuns;
            Expect(stats.pendingRecords == 1 && stats.cookedRecords == 0);
        }

        Expect(client->Status(handle).state != AssetPrepareState::Failed);
        auto found = client->FindByPath(BaseLogical);
        Expect(found && found.Value() == FixedId(BaseId));
        Expect(static_cast<bool>(client->AssetType(FixedId(BaseId))));
        AssetPrimaryInfo info(*allocator);
        Expect(static_cast<bool>(client->PrimaryInfo(FixedId(BaseId), info)));
        Expect(!source->CookedRoot().IsEmpty() && !source->Header().profileId.IsEmpty());
        (void)source->Record();
        (void)source->Profile();
        (void)source->Settings();
        (void)client->DeliveredEntries();
    }
};

// 부른 것을 적는 listener다. 호출 순서 테이블(order)에 tag를 더하고, hook이 있으면 부른다.
class RecordingListener final : public EditorAssetSourceListener {
public:
    RecordingListener(Allocator& allocator, uint32 listenerTag) noexcept
        : preparedIds(allocator), removedIds(allocator), addedIds(allocator),
          removedKeys(allocator), addedKeys(allocator), tag(listenerTag) {
    }

    void OnPrepared(const CookArtifactRequest& request) noexcept override {
        ++prepared;
        preparedIds.Clear();
        for (const CookedManifestEntry* entry : request.packages) {
            (void)preparedIds.TryPushBack(entry->asset);
        }

        last = request;
        last.packages = {};
        extrasEmpty = request.mergedPackages.IsEmpty() && request.stagingDirectory.IsEmpty() &&
                      request.reusable.IsEmpty() && !request.verifyNuggets;
        if (order != nullptr) {
            (void)order->TryPushBack(tag);
        }

        if (probe != nullptr) {
            probe->Run();
        }

        if (onPrepared != nullptr) {
            onPrepared(request, hookContext);
        }
    }

    void OnEntriesChanged(const EditorAssetSourceClient& client,
                          Span<const CookedManifestEntry* const> removed,
                          Span<const CookedManifestEntry* const> added) noexcept override {
        ++changes;
        lastClient = &client;
        Copy(removed, removedIds, removedKeys);
        Copy(added, addedIds, addedKeys);
        if (order != nullptr) {
            (void)order->TryPushBack(tag);
        }

        if (probe != nullptr) {
            probe->Run();
        }
    }

    // added가 sink가 이번에 받은 항목과 같고, replaced면 removed도 같은 id(덮인 옛 판)인지다.
    bool MatchesLastAdd(const TestSink& sink, bool replaced) const noexcept {
        return SameIds(addedIds.View(), sink.lastAdd.View()) &&
               (replaced ? SameIds(removedIds.View(), sink.lastAdd.View()) : removedIds.IsEmpty());
    }

    bool Changed(std::initializer_list<uint64> removed,
                 std::initializer_list<uint64> added) const noexcept {
        return SortedIds(removedIds.View(), removed) && SortedIds(addedIds.View(), added);
    }

    uint32 prepared = 0;
    Array<AssetId> preparedIds;
    CookArtifactRequest last{};
    bool extrasEmpty = false;
    uint32 changes = 0;
    const EditorAssetSourceClient* lastClient = nullptr;
    Array<AssetId> removedIds;
    Array<AssetId> addedIds;
    Array<ContentHash> removedKeys;
    Array<ContentHash> addedKeys;
    uint32 tag = 0;
    Array<uint32>* order = nullptr;
    ReentryProbe* probe = nullptr;
    void (*onPrepared)(const CookArtifactRequest& request, void* context) noexcept = nullptr;
    void* hookContext = nullptr;

private:
    static void Copy(Span<const CookedManifestEntry* const> entries, Array<AssetId>& ids,
                     Array<ContentHash>& keys) noexcept {
        ids.Clear();
        keys.Clear();
        for (const CookedManifestEntry* entry : entries) {
            (void)ids.TryPushBack(entry->asset);
            (void)keys.TryPushBack(entry->cookKey);
        }
    }
};

// 소스·listener·client 한 벌이다. listener는 rig보다 먼저 만들고(오래 산다) Open 때 client보다 먼저
// 붙인다. Reset은 client 파괴 → listener 제거 → 소스 파괴 순서다.
struct ListenerRig {
    explicit ListenerRig(SourceScene& owner) noexcept : scene(owner), tokens(owner.env.allocator) {
    }

    ~ListenerRig() {
        Reset();
    }

    bool Open(const EditorAssetSourceConfig& config,
              std::initializer_list<EditorAssetSourceListener*> listeners) noexcept {
        auto made = UniquePtr<EditorAssetSource>::TryMake(scene.env.allocator);
        if (!made || !made.Value()->Initialize(config)) {
            return false;
        }

        source = Move(made.Value());
        for (EditorAssetSourceListener* listener : listeners) {
            auto added = source->AddListener(*listener);
            if (!added || !tokens.TryPushBack(added.Value())) {
                return false;
            }
        }

        auto created = source->CreateClient();
        if (!created) {
            return false;
        }

        client = created.Value();
        return true;
    }

    void Reset() noexcept {
        if (source == nullptr) {
            return;
        }

        if (client != nullptr) {
            source->DestroyClient(*client);
            client = nullptr;
        }

        for (const EditorAssetSourceListenerToken token : tokens) {
            source->RemoveListener(token);
        }

        tokens.Clear();
        source.Reset();
    }

    AssetPrepareHandle Cook(uint64 id) noexcept {
        auto begun = client->Begin(FixedId(id), LoadPriority::Normal);
        if (!begun || !source->Tick()) {
            return AssetPrepareHandle{};
        }

        return begun.Value();
    }

    bool Deliver(TestSink& sink, uint64 id) noexcept {
        const AssetPrepareHandle handle = Cook(id);
        if (handle.generation == 0 || !client->Pump(sink, AssetPrepareWork::Deliver) ||
            !IsReady(*client, handle)) {
            return false;
        }

        client->Release(handle);
        return true;
    }

    SourceScene& scene;
    UniquePtr<EditorAssetSource> source;
    EditorAssetSourceClient* client = nullptr;
    Array<EditorAssetSourceListenerToken> tokens;
};

// 경로 재사용 장면: LOld(LSpot 경로)와 LPair(→ LOld)를 넘긴 뒤 LNew가 LSpot 경로를 쓴다.
struct ReuseScene {
    explicit ReuseScene(SourceScene& owner) noexcept : scene(owner) {
    }

    bool Seed() noexcept {
        return MakeLinked(scene, LOldId, old) && MakeLinked(scene, LPairId, pair) &&
               MakeLinked(scene, LNewId, fresh) && LinkHard(scene, pair, old) &&
               Publish(scene, LSpotPath, old) && Publish(scene, LPairPath, pair) && scene.Reindex();
    }

    bool Replace() noexcept {
        return Publish(scene, LSpotPath, fresh) && scene.Reindex();
    }

    SourceScene& scene;
    LinkedAsset old;
    LinkedAsset pair;
    LinkedAsset fresh;
};

// listener 안에서 Base를 연 채(listener가 닫지 않음) 이후 할당을 모두 실패시킨다 — 소스 집합
// 닫기가 실패해 고장 상태가 된다.
// listener 안에서만 흐르는 가짜 시계다(쿠킹 시간은 0).
struct ListenerClock {
    uint64 now = 0;
};

uint64 ReadListenerClock(void* context) noexcept {
    return static_cast<ListenerClock*>(context)->now;
}

void AdvanceListenerClock(const CookArtifactRequest&, void* context) noexcept {
    static_cast<ListenerClock*>(context)->now += ListenerNanoseconds;
}

struct BreakAfterPrepared {
    test::NFailAllocator* failing = nullptr;
    bool opened = false;
};

void FailAfterPrepared(const CookArtifactRequest& request, void* context) noexcept {
    auto& state = *static_cast<BreakAfterPrepared*>(context);
    state.opened = static_cast<bool>(request.editorPackages->Open(FixedId(BaseId)));
    state.failing->FailFromAttempt(1);
}

// AddListener 오류 순서: Initialize 전 InvalidArgument, 다른 스레드 WrongThread, 같은 listener
// AlreadyExists, 성공한 CreateClient 뒤(모든 client를 파괴한 뒤도) InvalidArgument와 Error 로그.
// 실패한 CreateClient는 세지 않는다. 할당 실패는 그 오류이고 테이블은 그대로다. Describe
// listeners는 지금 수다.
TEST(EditorAssetSource_ListenerAddRejects) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceLogs logs;
    SourceScene scene(env, "source-listener-add");
    REQUIRE(scene.ready);
    RecordingListener first(env.allocator, 1);
    RecordingListener second(env.allocator, 2);
    {
        EditorAssetSource idle;
        CHECK(idle.AddListener(first).Error() == ErrorCode::InvalidArgument);
    }

    test::NFailAllocator failing(env.allocator);
    EditorAssetSourceConfig config = scene.Config();
    config.allocator = &failing;
    EditorAssetSource source;
    REQUIRE(source.Initialize(config));
    struct Call {
        EditorAssetSource* source = nullptr;
        EditorAssetSourceListener* listener = nullptr;
        ErrorCode error = ErrorCode::None;
    } call{&source, &first};
    platform::Thread thread;
    REQUIRE(thread.Start(
                [](void* context) noexcept {
                    auto& state = *static_cast<Call*>(context);
                    state.error = state.source->AddListener(*state.listener).Error();
                },
                &call) == platform::ThreadStatus::Success);
    (void)thread.Join();
    CHECK(call.error == ErrorCode::WrongThread);

    // 할당 실패: 순서 테이블·칸 테이블 각각.
    for (const uint64 attempt : {uint64{1}, uint64{2}}) {
        failing.FailOnAttempt(attempt);
        const auto added = source.AddListener(first);
        failing.DisableFailure();
        CHECK(added.Error() == ErrorCode::OutOfMemory);
        EditorAssetSourceStats stats;
        REQUIRE(source.Describe(stats));
        CHECK(stats.listeners == 0);
    }

    auto one = source.AddListener(first);
    REQUIRE(one);
    CHECK(one.Value().generation == 1);
    CHECK(source.AddListener(first).Error() == ErrorCode::AlreadyExists);

    // 실패한 CreateClient는 세지 않는다.
    failing.FailOnAttempt(1);
    CHECK(source.CreateClient().Error() == ErrorCode::OutOfMemory);
    failing.DisableFailure();
    auto two = source.AddListener(second);
    REQUIRE(two);
    EditorAssetSourceStats stats;
    REQUIRE(source.Describe(stats));
    CHECK(stats.listeners == 2);

    auto client = source.CreateClient();
    REQUIRE(client);
    RecordingListener late(env.allocator, 3);
    logs.Clear();
    CHECK(source.AddListener(late).Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Count(LogLevel::Error, FirstClientText) == 1);
    source.DestroyClient(*client.Value());
    CHECK(source.AddListener(late).Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Count(LogLevel::Error, FirstClientText) == 2);
    source.RemoveListener(one.Value());
    source.RemoveListener(two.Value());
    REQUIRE(source.Describe(stats));
    CHECK(stats.listeners == 0);
}

// RemoveListener 뒤 다시 더하면 같은 칸의 다음 세대이고, 부르는 순서는 더한 순서다(칸 번호가
// 아니라). 세대는 넘치면 0을 건너뛴다.
TEST(EditorAssetSource_ListenerRemoveReadds) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceScene scene(env, "source-listener-readd");
    REQUIRE(scene.ready);
    Array<uint32> order(env.allocator);
    RecordingListener first(env.allocator, 1);
    RecordingListener second(env.allocator, 2);
    first.order = &order;
    second.order = &order;
    EditorAssetSource source;
    REQUIRE(source.Initialize(scene.Config()));
    auto one = source.AddListener(first);
    auto two = source.AddListener(second);
    REQUIRE(one && two);
    CHECK(one.Value().slot == 0 && two.Value().slot == 1);
    source.RemoveListener(one.Value());
    auto again = source.AddListener(first);
    REQUIRE(again);
    CHECK(again.Value().slot == 0 && again.Value().generation == 2);
    auto client = source.CreateClient();
    REQUIRE(client);
    auto leaf = client.Value()->Begin(FixedId(LeafId), LoadPriority::Normal);
    REQUIRE(leaf && source.Tick());
    REQUIRE(order.Size() == 2);
    CHECK(order[0] == 2 && order[1] == 1);
    client.Value()->Release(leaf.Value());
    source.DestroyClient(*client.Value());
    source.RemoveListener(two.Value());
    source.RemoveListener(again.Value());

    CHECK(detail::NextEditorSlotGeneration(0) == 1);
    CHECK(detail::NextEditorSlotGeneration(5) == 6);
    CHECK(detail::NextEditorSlotGeneration(0xFFFFFFFFu) == 1);
}

// OnPrepared: 기록마다 한 번(넘기기 전), packages는 폐포(엄격 오름차순), 칸은 소스 값(allocator는
// scratch, 없으면 소스 allocator)이다. 재사용만인 준비도 부르고, 둘이면 더한 순서다. CookAndDeliver
// 쿠킹도 부른다.
TEST(EditorAssetSource_ListenerPrepared) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceScene scene(env, "source-listener-prepared");
    REQUIRE(scene.ready);
    test::NFailAllocator owner(env.allocator);
    test::NFailAllocator scratch(env.allocator);
    for (const bool withScratch : {false, true}) {
        Array<uint32> order(env.allocator);
        RecordingListener first(env.allocator, 1);
        RecordingListener second(env.allocator, 2);
        first.order = &order;
        second.order = &order;
        EditorAssetSourceConfig config = scene.Config();
        config.allocator = &owner;
        config.scratch = withScratch ? &scratch : nullptr;
        ListenerRig rig(scene);
        REQUIRE(rig.Open(config, {&first, &second}));
        const AssetPrepareHandle villain = rig.Cook(VillainId);
        REQUIRE(villain.generation != 0);
        CHECK(IsWaiting(*rig.client, villain));
        CHECK(first.prepared == 1 && second.prepared == 1);
        CHECK(order.Size() == 2 && order[0] == 1 && order[1] == 2);
        CHECK(SortedIds(first.preparedIds.View(), {BaseId, HeroId, VillainId}));
        CHECK(StrictlyAscending(first.preparedIds.View()));
        const CookArtifactRequest& request = first.last;
        CHECK(request.allocator ==
              (withScratch ? static_cast<Allocator*>(&scratch) : static_cast<Allocator*>(&owner)));
        CHECK(request.files == config.files);
        CHECK(request.profile == &rig.source->Profile());
        CHECK(request.settings == &rig.source->Settings());
        CHECK(request.cookedRoot == rig.source->CookedRoot());
        CHECK(request.nuggets == config.nuggets);
        CHECK(request.index == config.index);
        CHECK(request.editorPackages != nullptr);
        CHECK(first.extrasEmpty);
        CHECK(first.changes == 0);
        rig.client->Release(villain);

        // 재사용만인 준비도 부른다.
        const AssetPrepareHandle reused = rig.Cook(VillainId);
        EditorAssetSourceStats stats;
        REQUIRE(rig.source->Describe(stats));
        CHECK(stats.lastCooked == 0 && stats.lastReused == 3);
        CHECK(first.prepared == 2 && second.prepared == 2);
        rig.client->Release(reused);

        // CookAndDeliver 쿠킹도 부른다.
        TestSink sink(env.allocator);
        auto leaf = rig.client->Begin(FixedId(LeafId), LoadPriority::Normal);
        REQUIRE(leaf);
        REQUIRE(rig.client->Pump(sink, AssetPrepareWork::CookAndDeliver));
        CHECK(first.prepared == 3 && SortedIds(first.preparedIds.View(), {LeafId}));
        CHECK(first.changes == 1 && first.lastClient == rig.client);
        rig.client->Release(leaf.Value());
        scene.project.files.Remove(SourceRecord);
    }
}

// OnPrepared와 할당 실패: 한 번의 실패마다 기록은 Failed(부르지 않음)이거나 Cooked(한 번 부름)다 —
// packages 배열을 잡지 못하면 기록이 실패한다. 실패한 기록은 부르지 않는다.
TEST(EditorAssetSource_ListenerPreparedFailures) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceScene scene(env, "source-listener-prepared-oom");
    REQUIRE(scene.ready);
    test::NFailAllocator failing(env.allocator);
    EditorAssetSourceConfig config = scene.Config();
    config.allocator = &failing;
    uint32 failures = 0;
    bool done = false;
    for (uint64 attempt = 1; !done; ++attempt) {
        REQUIRE(attempt < 100000);
        scene.project.files.Remove(SourceRecord);
        RecordingListener listener(env.allocator, 1);
        ListenerRig rig(scene);
        REQUIRE(rig.Open(config, {&listener}));
        auto villain = rig.client->Begin(FixedId(VillainId), LoadPriority::Normal);
        REQUIRE(villain);
        failing.FailOnAttempt(attempt);
        const Result<void> ticked = rig.source->Tick();
        const bool injected = failing.Attempts() >= attempt;
        failing.DisableFailure();
        REQUIRE(ticked);
        if (rig.client->Status(villain.Value()).state == AssetPrepareState::Failed) {
            CHECK(injected);
            CHECK(listener.prepared == 0);
            ++failures;
        } else {
            CHECK(listener.prepared == 1);
            done = !injected;
        }

        rig.client->Release(villain.Value());
    }

    CHECK(failures > 0);
}

// 닫기 실패(고장): OnPrepared를 부른 뒤 소스 집합 닫기가 실패하면 Tick은 그 오류지만 그 기록은
// Cooked로 남아 넘길 수 있다.
TEST(EditorAssetSource_ListenerPreparedThenBroken) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceScene scene(env, "source-listener-broken");
    REQUIRE(scene.ready);
    test::NFailAllocator failing(env.allocator);
    EditorAssetSourceConfig config = scene.Config();
    config.allocator = &failing;
    RecordingListener listener(env.allocator, 1);
    BreakAfterPrepared state{&failing};
    listener.onPrepared = &FailAfterPrepared;
    listener.hookContext = &state;
    ListenerRig rig(scene);
    REQUIRE(rig.Open(config, {&listener}));
    auto villain = rig.client->Begin(FixedId(VillainId), LoadPriority::Normal);
    REQUIRE(villain);
    const Result<void> ticked = rig.source->Tick();
    failing.DisableFailure();
    CHECK(state.opened);
    CHECK(ticked.Error() == ErrorCode::OutOfMemory);
    CHECK(listener.prepared == 1);
    CHECK(IsWaiting(*rig.client, villain.Value()));
    TestSink sink(env.allocator);
    CHECK(rig.client->Pump(sink, AssetPrepareWork::Deliver));
    CHECK(IsReady(*rig.client, villain.Value()));
    CHECK(SortedIds(sink.lastAdd.View(), {BaseId, HeroId, VillainId}));
    CHECK(listener.changes == 1);
    rig.client->Release(villain.Value());
}

// OnPrepared 시간은 쿠킹 시간(lastNanoseconds)에서 빼고 lastListenerNanoseconds·누계로 따로 센다.
// Info 로그도 따로 적는다.
TEST(EditorAssetSource_ListenerPreparedTime) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceLogs logs;
    SourceScene scene(env, "source-listener-time");
    REQUIRE(scene.ready);
    ListenerClock clock;
    EditorAssetSourceConfig config = scene.Config();
    config.clock = &ReadListenerClock;
    config.clockContext = &clock;
    RecordingListener listener(env.allocator, 1);
    listener.onPrepared = &AdvanceListenerClock;
    listener.hookContext = &clock;
    ListenerRig rig(scene);
    REQUIRE(rig.Open(config, {&listener}));
    logs.Clear();
    const AssetPrepareHandle villain = rig.Cook(VillainId);
    REQUIRE(villain.generation != 0);
    EditorAssetSourceStats stats;
    REQUIRE(rig.source->Describe(stats));
    CHECK(stats.lastNanoseconds == 0);
    CHECK(stats.lastListenerNanoseconds == ListenerNanoseconds);
    CHECK(stats.listenerNanoseconds == ListenerNanoseconds);
    CHECK(logs.Count(LogLevel::Info, "0 ms, listeners 2 ms") == 1);
    const AssetPrepareHandle leaf = rig.Cook(LeafId);
    REQUIRE(leaf.generation != 0);
    REQUIRE(rig.source->Describe(stats));
    CHECK(stats.listenerNanoseconds == 2 * ListenerNanoseconds);
    rig.client->Release(villain);
    rig.client->Release(leaf);
}

// 재진입: listener 안에서 상태 변경 Result 함수(Tick·CreateClient·AddListener·Begin·Pump)는
// WrongContext이고(우선순위·work 검사보다 먼저), 읽기 함수(Describe·Status·FindByPath·AssetType·
// PrimaryInfo·접근자·DeliveredEntries)는 된다. OnPrepared·OnEntriesChanged 둘 다 같다.
// OnPrepared 안 Describe는 preparing이고 그 기록을 Pending으로 센다(넘기기 안 OnEntriesChanged는
// 일 밖이다 — 22.4.2 9).
TEST(EditorAssetSource_ListenerReentry) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceScene scene(env, "source-listener-reentry");
    REQUIRE(scene.ready);
    RecordingListener listener(env.allocator, 1);
    RecordingListener other(env.allocator, 2);
    ReentryProbe probe;
    listener.probe = &probe;
    ListenerRig rig(scene);
    REQUIRE(rig.Open(scene.Config(), {&listener}));
    TestSink sink(env.allocator);
    auto villain = rig.client->Begin(FixedId(VillainId), LoadPriority::Normal);
    REQUIRE(villain);
    probe.source = rig.source.Get();
    probe.client = rig.client;
    probe.sink = &sink;
    probe.other = &other;
    probe.handle = villain.Value();
    probe.allocator = &env.allocator;
    REQUIRE(rig.source->Tick());
    REQUIRE(rig.client->Pump(sink, AssetPrepareWork::Deliver));
    CHECK(probe.runs == 2);
    CHECK(probe.mismatches == 0);
    CHECK(IsReady(*rig.client, villain.Value()));
    rig.client->Release(villain.Value());
    auto leaf = rig.client->Begin(FixedId(LeafId), LoadPriority::Normal);
    REQUIRE(leaf);
    probe.handle = leaf.Value();
    REQUIRE(rig.source->Tick());
    CHECK(probe.runs == 3 && probe.mismatches == 0);
    // Run 셋 중 OnPrepared가 둘(villain·leaf 준비 — 일 안)이고 Deliver의 OnEntriesChanged가 하나다.
    CHECK(probe.preparingRuns == 2);
    rig.client->Release(leaf.Value());
    listener.probe = nullptr;

    // 마커는 호출 뒤 내려간다.
    CHECK(rig.Deliver(sink, LeafId));
    EditorAssetSourceStats stats;
    REQUIRE(rig.source->Describe(stats));
    CHECK(stats.clients == 1 && stats.listeners == 1);
}

// OnEntriesChanged: 새 항목은 added만, 같은 판은 부르지 않음, 덮기는 removed 옛·added 새, Held로
// 뺀 항목은 없음, 미룸·AddEntries 실패는 부르지 않음, 새 판 보호로 뺀 항목은 없음.
TEST(EditorAssetSource_ListenerEntriesChanged) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceScene scene(env, "source-listener-entries");
    REQUIRE(scene.ready);
    RecordingListener listener(env.allocator, 1);
    ListenerRig rig(scene);
    REQUIRE(rig.Open(scene.Config(), {&listener}));
    TestSink sink(env.allocator);
    REQUIRE(rig.Deliver(sink, VillainId));
    CHECK(listener.changes == 1 && listener.lastClient == rig.client);
    CHECK(listener.Changed({}, {BaseId, HeroId, VillainId}));

    // 같은 판: 부르지 않는다.
    REQUIRE(rig.Deliver(sink, VillainId));
    CHECK(listener.changes == 1);

    // 덮기: Base 새 판.
    const ContentHash oldKey = sink.Mutable(BaseId)->cookKey;
    REQUIRE(ChangeBaseFile(scene, "2"));
    REQUIRE(rig.Deliver(sink, VillainId));
    REQUIRE(listener.changes == 2);
    CHECK(listener.MatchesLastAdd(sink, true) && HasId(listener.addedIds.View(), BaseId));
    CHECK(listener.removedKeys[0] == oldKey);
    CHECK(listener.addedKeys[0] == sink.Mutable(BaseId)->cookKey);
    CHECK(!(listener.addedKeys[0] == oldKey));

    // Held: Base가 Held면 빼고(어느 쪽에도 없음) Hero 새 판만 넘긴다.
    sink.SetState(BaseId, AssetEntryReplaceState::Held);
    REQUIRE(ChangeBaseFile(scene, "3"));
    sink.Mutable(HeroId)->cookKey.bytes[0] ^= 1;
    REQUIRE(rig.Deliver(sink, VillainId));
    REQUIRE(listener.changes == 3);
    CHECK(listener.MatchesLastAdd(sink, true) && HasId(listener.addedIds.View(), HeroId));
    CHECK(!HasId(listener.addedIds.View(), BaseId) && !HasId(listener.removedIds.View(), BaseId));
    sink.SetState(BaseId, AssetEntryReplaceState::Free);

    // 미룸: 부르지 않고, 풀리면 부른다.
    sink.Mutable(HeroId)->cookKey.bytes[0] ^= 1;
    sink.SetState(HeroId, AssetEntryReplaceState::Draining);
    const AssetPrepareHandle deferred = rig.Cook(VillainId);
    REQUIRE(rig.client->Pump(sink, AssetPrepareWork::Deliver));
    CHECK(IsWaiting(*rig.client, deferred));
    CHECK(listener.changes == 3);
    sink.SetState(HeroId, AssetEntryReplaceState::Free);
    REQUIRE(rig.client->Pump(sink, AssetPrepareWork::Deliver));
    CHECK(listener.changes == 4);
    CHECK(listener.Changed({BaseId, HeroId}, {BaseId, HeroId}));
    rig.client->Release(deferred);

    // AddEntries 실패: 부르지 않는다.
    sink.Mutable(HeroId)->cookKey.bytes[0] ^= 1;
    sink.failNext = ErrorCode::OutOfMemory;
    const AssetPrepareHandle failed = rig.Cook(VillainId);
    REQUIRE(rig.client->Pump(sink, AssetPrepareWork::Deliver));
    CHECK(rig.client->Status(failed).state == AssetPrepareState::Failed);
    CHECK(listener.changes == 4);
    rig.client->Release(failed);

    // 새 판 보호: Villain(옛 Base)을 미룬 사이 Hero(새 Base)를 넘기면, 다음 Villain 넘기기의
    // removed·added에 Base가 없다.
    REQUIRE(rig.Deliver(sink, VillainId));
    const uint32 settled = listener.changes;
    const AssetPrepareHandle older = rig.Cook(VillainId);
    REQUIRE(ChangeBaseFile(scene, "4"));
    const AssetPrepareHandle newer = rig.Cook(HeroId);
    sink.Mutable(VillainId)->cookKey.bytes[0] ^= 1;
    sink.SetState(VillainId, AssetEntryReplaceState::Draining);
    REQUIRE(rig.client->Pump(sink, AssetPrepareWork::Deliver));
    CHECK(listener.changes == settled + 1);
    CHECK(listener.MatchesLastAdd(sink, true) && HasId(listener.addedIds.View(), BaseId));
    sink.SetState(VillainId, AssetEntryReplaceState::Free);
    REQUIRE(rig.client->Pump(sink, AssetPrepareWork::Deliver));
    CHECK(IsReady(*rig.client, older));
    CHECK(listener.changes == settled + 2);
    CHECK(listener.Changed({VillainId}, {VillainId}));
    rig.client->Release(older);
    rig.client->Release(newer);
}

// 경로 재사용: LNew가 LSpot 경로를 쓰면 removed는 LOld·LPair 옛 복사본, added는 LNew다.
TEST(EditorAssetSource_ListenerPathRemoves) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceScene scene(env, "source-listener-path");
    REQUIRE(scene.ready);
    ReuseScene reuse(scene);
    REQUIRE(reuse.Seed());
    RecordingListener listener(env.allocator, 1);
    ListenerRig rig(scene);
    REQUIRE(rig.Open(scene.Config(), {&listener}));
    TestSink sink(env.allocator);
    REQUIRE(rig.Deliver(sink, LPairId));
    CHECK(listener.Changed({}, {LOldId, LPairId}));
    REQUIRE(reuse.Replace());
    REQUIRE(rig.Deliver(sink, LNewId));
    CHECK(listener.changes == 2);
    CHECK(listener.Changed({LOldId, LPairId}, {LNewId}));
    CHECK(rig.client->DeliveredEntries() == 1);
}

// client 파괴: 넘긴 항목 전부(id 오름차순)가 removed, added는 빈다(그 client로). 다른 client는
// 따로다. RemoveListener 뒤 파괴는 부르지 않는다. 넘긴 것이 없으면 부르지 않는다. 할당이 모두
// 실패해도 전부 전달한다(통지 배열은 넘기기 때 잡았다).
TEST(EditorAssetSource_ListenerClientDestroy) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceScene scene(env, "source-listener-destroy");
    REQUIRE(scene.ready);
    test::NFailAllocator failing(env.allocator);
    EditorAssetSourceConfig config = scene.Config();
    config.allocator = &failing;
    RecordingListener listener(env.allocator, 1);
    RecordingListener quiet(env.allocator, 2);
    ListenerRig rig(scene);
    REQUIRE(rig.Open(config, {&listener, &quiet}));
    auto made = rig.source->CreateClient();
    auto empty = rig.source->CreateClient();
    REQUIRE(made && empty);
    EditorAssetSourceClient& other = *made.Value();
    TestSink sink(env.allocator);
    TestSink otherSink(env.allocator);
    REQUIRE(rig.Deliver(sink, VillainId));
    auto leaf = other.Begin(FixedId(LeafId), LoadPriority::Normal);
    REQUIRE(leaf && rig.source->Tick());
    REQUIRE(other.Pump(otherSink, AssetPrepareWork::Deliver));
    other.Release(leaf.Value());
    const uint32 changes = listener.changes;

    // 넘긴 것이 없는 client: 부르지 않는다.
    rig.source->DestroyClient(*empty.Value());
    CHECK(listener.changes == changes);

    failing.FailFromAttempt(1);
    rig.source->DestroyClient(other);
    failing.DisableFailure();
    CHECK(listener.changes == changes + 1 && quiet.changes == changes + 1);
    CHECK(listener.lastClient == &other);
    CHECK(listener.Changed({LeafId}, {}));

    // RemoveListener 뒤: quiet은 받지 않는다.
    rig.source->RemoveListener(rig.tokens[1]);
    (void)rig.tokens.TryRemoveAt(1);
    failing.FailFromAttempt(1);
    EditorAssetSourceClient* first = rig.client;
    rig.source->DestroyClient(*first);
    rig.client = nullptr;
    failing.DisableFailure();
    CHECK(listener.changes == changes + 2 && quiet.changes == changes + 1);
    CHECK(listener.lastClient == first);
    CHECK(listener.Changed({BaseId, HeroId, VillainId}, {}));
}

// OnEntriesChanged 할당 실패: 옮길 배열·통지 배열을 포함해 한 번의 실패마다 handle은 OutOfMemory로
// Failed(sink·listener 무변화)이거나 Ready(한 번 부름)다. 경로 충돌(R)이 있는 넘기기도 같다.
TEST(EditorAssetSource_ListenerEntriesFailures) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceScene scene(env, "source-listener-entries-oom");
    REQUIRE(scene.ready);
    ReuseScene reuse(scene);
    REQUIRE(reuse.Seed());
    test::NFailAllocator failing(env.allocator);
    EditorAssetSourceConfig config = scene.Config();
    config.allocator = &failing;
    for (const bool conflict : {false, true}) {
        uint32 failures = 0;
        bool done = false;
        for (uint64 attempt = 1; !done; ++attempt) {
            REQUIRE(attempt < 1000);
            REQUIRE(Publish(scene, LSpotPath, reuse.old) && scene.Reindex());
            REQUIRE(ChangeBaseFile(scene, "1"));
            RecordingListener listener(env.allocator, 1);
            ListenerRig rig(scene);
            REQUIRE(rig.Open(config, {&listener}));
            TestSink sink(env.allocator);
            uint64 root = VillainId;
            if (conflict) {
                REQUIRE(rig.Deliver(sink, LPairId));
                REQUIRE(reuse.Replace());
                root = LNewId;
            } else {
                REQUIRE(rig.Deliver(sink, VillainId));
                REQUIRE(ChangeBaseFile(scene, "2"));
            }

            const AssetPrepareHandle handle = rig.Cook(root);
            REQUIRE(handle.generation != 0);
            const uint32 calls = sink.addCalls;
            const uint32 changes = listener.changes;
            failing.FailOnAttempt(attempt);
            REQUIRE(rig.client->Pump(sink, AssetPrepareWork::Deliver));
            const bool injected = failing.Attempts() >= attempt;
            failing.DisableFailure();
            if (rig.client->Status(handle).state == AssetPrepareState::Failed) {
                CHECK(injected);
                CHECK(FailedAs(*rig.client, handle, ErrorCode::OutOfMemory,
                               AssetDiagnosticCode::None, root, 0));
                CHECK(sink.addCalls == calls && listener.changes == changes);
                ++failures;
            } else {
                CHECK(IsReady(*rig.client, handle));
                CHECK(sink.addCalls == calls + 1 && listener.changes == changes + 1);
                CHECK(conflict ? listener.Changed({LOldId, LPairId}, {LNewId})
                               : listener.MatchesLastAdd(sink, true) &&
                                     HasId(listener.addedIds.View(), BaseId));
                done = !injected;
            }

            rig.client->Release(handle);
        }

        CHECK(failures > 0);
    }
}

// 쿠킹 pass 안인지 세는 처리기다.
class PassCountingProcessor final : public CookProcessor {
public:
    NuggetProcessorId Identity() const noexcept override {
        return DefaultCookProcessorId;
    }

    Result<void> BeginPass() const noexcept override {
        if (failBegin) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        ++begun;
        return Result<void>::Success();
    }

    void EndPass() const noexcept override {
        ++ended;
    }

    Result<void> Cook(CookContext& context) const noexcept override {
        cookedInside = cookedInside && begun == ended + 1;
        ++cooks;
        return CookProcessor::Cook(context);
    }

    mutable uint32 begun = 0;
    mutable uint32 ended = 0;
    mutable uint32 cooks = 0;
    mutable bool cookedInside = true;
    bool failBegin = false;
};

// OnPrepared 안에서 본 pass 상태다.
struct PassProbe {
    const PassCountingProcessor* processor = nullptr;
    uint32 inside = 0;

    static void OnPrepared(const CookArtifactRequest&, void* context) noexcept {
        auto& self = *static_cast<PassProbe*>(context);
        self.inside += self.processor->begun == self.processor->ended + 1 ? 1u : 0u;
    }
};

// 쿠킹 pass는 OnPrepared가 끝날 때까지다(지형 14.6.1절): listener가 셰이더 묶음을 그 키로 다시 만들
// 수 있다. pass를 시작하지 못하면 그 준비는 실패하고 OnPrepared를 부르지 않는다.
TEST(EditorAssetSource_ListenerRunsInsideCookPass) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceScene scene(env, "source-listener-pass");
    REQUIRE(scene.ready);
    PassCountingProcessor processor;
    REQUIRE(scene.project.processors.Register(IdOf<TestAsset>(), processor));
    RecordingListener listener(env.allocator, 1);
    PassProbe probe{&processor};
    listener.onPrepared = &PassProbe::OnPrepared;
    listener.hookContext = &probe;
    ListenerRig rig(scene);
    REQUIRE(rig.Open(scene.Config(), {&listener}));

    processor.failBegin = true;
    const AssetPrepareHandle failed = rig.Cook(LeafId);
    REQUIRE(failed.generation != 0);
    CHECK(rig.client->Status(failed).state == AssetPrepareState::Failed);
    CHECK(rig.client->Status(failed).error == ErrorCode::OutOfMemory);
    CHECK(listener.prepared == 0);
    CHECK(processor.begun == 0 && processor.ended == 0 && processor.cooks == 0);
    rig.client->Release(failed);

    processor.failBegin = false;
    TestSink sink(env.allocator);
    CHECK(rig.Deliver(sink, LeafId));
    CHECK(listener.prepared == 1);
    CHECK(probe.inside == 1);
    CHECK(processor.cooks > 0 && processor.cookedInside);
    CHECK(processor.begun == processor.ended && processor.begun > 0);
}

} // namespace rocks::test::editor_asset_source_listener_tests_file
