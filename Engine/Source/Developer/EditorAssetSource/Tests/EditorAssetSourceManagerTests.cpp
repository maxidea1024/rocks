#include "EditorAssetSourceManagerSupport.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <EditorAssetSource/EditorAssetSourceClient.h>
#include <EditorAssetSource/EditorAssetSourceListener.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 에디터 원천과 AssetManager를 잇는 시험이다(Docs/Design/AssetSystem 22.4절 5 "AS5d3 세부"): 실제
// 로더가 원천 루트(메모리 파일 시스템)의 쿠킹 패키지를 읽는다 — RequestAsset의 준비 → Tick → Pump
// → 로드, LoadBlocking의 CookAndDeliver, 같은 판의 다시 요청, Held Base의 Warning(옛 판 유지),
// 경로 재사용의 remove(Held holder는 Busy), 붙잡은 IO로 Draining이 된 칸(결과 항목 쪽·R 쪽)을
// LoadBlocking이 로더 Pump로 풀어 넘기기, 고장 상태(쿠킹을 마친 티켓은 로드·새 요청은 Begin 실패).
namespace rocks::test::editor_asset_source_manager_tests_file {

using namespace rocks::editor_source_test;

// AssetManager 에셋 객체 Registry 문맥이다(원천·시험 Registry와 다르다).
constexpr ContextId ManagerContext{0x4544534d414e4147ull, 3};

// OnEntriesChanged 안에서 AssetManager를 부른다(준비자 Pump 안 — 콜백 표지).
class ManagerProbeListener final : public EditorAssetSourceListener {
public:
    void OnPrepared(const CookArtifactRequest&) noexcept override {
    }

    void OnEntriesChanged(const EditorAssetSourceClient&, Span<const CookedManifestEntry* const>,
                          Span<const CookedManifestEntry* const>) noexcept override {
        ++calls;
        // client 파괴의 removed는 AssetManager가 끝난 뒤다(manager를 비워 둔다).
        if (manager == nullptr) {
            return;
        }

        requestError = manager->RequestAsset(ManagerRequestOf(LeafId)).Error();
        blockingError =
            manager->LoadBlocking(ManagerRequestOf(LeafId), "EditorSource.Listener").Error();
        auto found = manager->FindByPath(BaseHint);
        foundBase = found && found.Value() == FixedId(BaseId);
        typed = static_cast<bool>(manager->AssetType(FixedId(BaseId)));
    }

    AssetManager* manager = nullptr;
    uint32 calls = 0;
    ErrorCode requestError = ErrorCode::None;
    ErrorCode blockingError = ErrorCode::None;
    bool foundBase = false;
    bool typed = false;
};

// client가 알린 항목의 보유 수를 (AssetId, cookKey)마다 센다(머티리얼 묶음 구독자와 같은 셈).
class ManagerHoldListener final : public EditorAssetSourceListener {
public:
    static constexpr usize MaxHolds = 32;

    struct Hold {
        AssetId asset{};
        ContentHash cookKey{};
        int32 count = 0;
    };

    void OnPrepared(const CookArtifactRequest&) noexcept override {
    }

    void OnEntriesChanged(const EditorAssetSourceClient&,
                          Span<const CookedManifestEntry* const> removed,
                          Span<const CookedManifestEntry* const> added) noexcept override {
        for (const CookedManifestEntry* entry : removed) {
            Change(*entry, -1);
        }

        for (const CookedManifestEntry* entry : added) {
            Change(*entry, 1);
        }
    }

    int32 CountOf(uint64 id, const ContentHash& cookKey) const noexcept {
        for (const Hold& hold : holds) {
            if (hold.asset == FixedId(id) && hold.cookKey == cookKey) {
                return hold.count;
            }
        }

        return 0;
    }

    // 모두 놓였고 놓은 적보다 많이 뺀 항목이 없는가다.
    bool IsBalanced() const noexcept {
        for (const Hold& hold : holds) {
            if (hold.count != 0) {
                return false;
            }
        }

        return !failed;
    }

    Hold holds[MaxHolds];
    bool failed = false;

private:
    void Change(const CookedManifestEntry& entry, int32 by) noexcept {
        for (Hold& hold : holds) {
            if (hold.asset.IsNull()) {
                hold.asset = entry.asset;
                hold.cookKey = entry.cookKey;
            }

            if (hold.asset == entry.asset && hold.cookKey == entry.cookKey) {
                hold.count += by;
                failed = failed || hold.count < 0;
                return;
            }
        }

        failed = true;
    }
};

// 원천·client·AssetManager 한 벌이다(AssetManager가 먼저 사라진다 — client를 빌린다).
struct ManagerSourceRig {
    explicit ManagerSourceRig(SourceScene& owner) noexcept
        : scene(owner), io(owner.env.allocator, owner.project.files) {
    }

    ~ManagerSourceRig() {
        // 붙잡은 완료를 내보내야 Shutdown의 IO 대기가 끝난다(실패한 시험이 남긴 것).
        io.hold = false;
        io.Complete();
        manager.Reset();
        if (client != nullptr) {
            source->DestroyClient(*client);
        }

        if (token.generation != 0) {
            source->RemoveListener(token);
        }

        source.Reset();
    }

    bool Open(const EditorAssetSourceConfig& sourceConfig) noexcept {
        auto made = UniquePtr<EditorAssetSource>::TryMake(scene.env.allocator);
        if (!made || !made.Value()->Initialize(sourceConfig)) {
            return false;
        }

        source = Move(made.Value());
        if (listener != nullptr) {
            auto added = source->AddListener(*listener);
            if (!added) {
                return false;
            }

            token = added.Value();
        }

        auto created = source->CreateClient();
        if (!created) {
            return false;
        }

        client = created.Value();
        AssetManagerConfig config;
        config.loader.allocator = &scene.env.allocator;
        config.loader.types = &scene.env.types;
        config.loader.manifest = &source->Header();
        config.loader.cookedRoot = SourceRoot;
        config.loader.runtimeProfile = "Windows";
        config.loader.io = &io;
        config.loader.worker = &worker;
        config.registryContext = ManagerContext;
        config.registryOptions.names = &scene.env.names;
        config.preparer = client;
        auto started = UniquePtr<AssetManager>::TryMake(scene.env.allocator, config);
        if (!started) {
            return false;
        }

        manager = Move(started.Value());
        return manager->Initialize().IsOk();
    }

    // Open 전에 두면 client보다 먼저 붙인다(소멸 때 client 파괴 뒤 뗀다).
    EditorAssetSourceListener* listener = nullptr;
    EditorAssetSourceListenerToken token{};

    // id를 callback 하나로 요청한다(실패하면 빈 티켓).
    LoadTicket Request(uint64 id, ManagerReady& ready) noexcept {
        auto ticket = manager->RequestAsset(ManagerRequestOf(id));
        if (!ticket || !manager->OnReady(ticket.Value(), TaskLane::Game,
                                         RecordManagerReady(scene.env.allocator, ready))) {
            return LoadTicket();
        }

        return Move(ticket.Value());
    }

    // callback이 올 때까지 원천 Tick(tick이 참일 때)과 AssetManager Pump를 되풀이한다.
    bool Drive(ManagerReady& ready, bool tick) noexcept {
        for (uint32 round = 0; round < DriveRounds && ready.calls == 0; ++round) {
            if ((tick && !source->Tick()) || !manager->Pump()) {
                return false;
            }
        }

        return ready.calls != 0;
    }

    // id가 상주하지 않을 때까지 Pump한다(lease를 놓은 뒤 — Discard).
    bool Unload(uint64 id) noexcept {
        for (uint32 round = 0; round < DriveRounds; ++round) {
            if (!IsLoaded(id)) {
                return true;
            }

            if (!manager->Pump()) {
                return false;
            }
        }

        return !IsLoaded(id);
    }

    // 지난 판이 모두 내려갈 때까지 Pump한다(놓은 간선은 Pump마다 한 층씩 반영된다).
    bool DrainSuperseded() noexcept {
        for (uint32 round = 0; round < DriveRounds; ++round) {
            const AssetManagerSnapshot snapshot = Snapshot();
            uint32 superseded = 0;
            for (const AssetManagerUnitInfo& unit : snapshot.units) {
                superseded += unit.supersededCount;
            }

            if (superseded == 0) {
                return true;
            }

            if (!manager->Pump()) {
                return false;
            }
        }

        return false;
    }

    bool IsLoaded(uint64 id) noexcept {
        return manager->Loader().FindPackage(FixedId(id)).IsOk();
    }

    const CookedManifestEntry* Entry(uint64 id) noexcept {
        AssetLoader& loader = manager->Loader();
        return loader.EntryAt(loader.FindEntryIndex(FixedId(id)));
    }

    bool HasEntry(uint64 id) noexcept {
        return manager->Loader().FindEntryIndex(FixedId(id)) != AssetLoaderNoEntry;
    }

    AssetEntryReplaceState StateOf(uint64 id) noexcept {
        return manager->Loader().EntryReplaceState(FixedId(id));
    }

    AssetManagerSnapshot Snapshot() noexcept {
        AssetManagerSnapshot snapshot(scene.env.allocator);
        CHECK(manager->Describe(snapshot));
        return snapshot;
    }

    EditorAssetSourceStats Stats() noexcept {
        EditorAssetSourceStats stats;
        CHECK(source->Describe(stats));
        return stats;
    }

    // id를 LoadBlocking으로 로드하고 lease를 바로 놓아 내린다.
    bool LoadAndUnload(uint64 id) noexcept {
        {
            auto lease = manager->LoadBlocking(ManagerRequestOf(id), "EditorSource.LoadAndUnload");
            if (!lease) {
                return false;
            }
        }

        return Unload(id);
    }

    // id 준비를 넘기고 로더가 IO를 시작한 뒤(hold) 티켓을 놓아 그 칸을 Draining으로 만든다.
    bool DrainingSlot(uint64 id) noexcept {
        io.hold = true;
        ManagerReady ready(scene.env.allocator);
        {
            LoadTicket ticket = Request(id, ready);
            if (!ticket.IsValid() || !source->Tick() || !manager->Pump() || io.held.IsEmpty() ||
                ready.calls != 0) {
                return false;
            }
        }

        // 놓은 티켓의 Cancelled callback이 여기서 와야 지역 ready가 사라진 뒤 불리지 않는다.
        return static_cast<bool>(manager->Pump()) && ready.calls == 1 &&
               ready.error == ErrorCode::Cancelled &&
               StateOf(id) == AssetEntryReplaceState::Draining;
    }

    SourceScene& scene;
    SourcePackageIo io;
    InlineLoaderWorker worker;
    UniquePtr<EditorAssetSource> source;
    EditorAssetSourceClient* client = nullptr;
    UniquePtr<AssetManager> manager;
};

// RequestAsset: 티켓은 준비 중(Preparing)이고 원천 Tick → Pump가 폐포를 넘겨 로드한다.
// LoadBlocking은 Tick 없이 CookAndDeliver로 로드하고 대기를 센다. 내린 뒤 같은 판을 다시 요청하면
// 같은 항목이라 새 넘기기 없이 로드한다.
TEST(EditorAssetSource_ManagerRequestLoads) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceScene scene(env, "source-manager-request");
    REQUIRE(scene.ready);
    ManagerSourceRig rig(scene);
    REQUIRE(rig.Open(scene.Config()));
    ManagerReady ready(env.allocator);
    {
        LoadTicket ticket = rig.Request(VillainId, ready);
        REQUIRE(ticket.IsValid());
        CHECK(rig.Snapshot().preparingTickets == 1);
        REQUIRE(rig.Drive(ready, true));
    }

    CHECK(ready.error == ErrorCode::None);
    CHECK(rig.IsLoaded(VillainId) && rig.IsLoaded(HeroId) && rig.IsLoaded(BaseId));
    CHECK(rig.Stats().deliveries == 1);
    CHECK(rig.Snapshot().preparingTickets == 0);

    {
        auto leaf = rig.manager->LoadBlocking(ManagerRequestOf(LeafId), "EditorSource.Leaf");
        REQUIRE(leaf);
        CHECK(rig.IsLoaded(LeafId));
        CHECK(rig.Snapshot().prepareWaits == 1);
        CHECK(rig.Stats().deliveries == 2);
    }

    ready.leases.Clear();
    REQUIRE(rig.Unload(VillainId));
    REQUIRE(rig.Unload(LeafId));
    ManagerReady again(env.allocator);
    {
        LoadTicket ticket = rig.Request(VillainId, again);
        REQUIRE(ticket.IsValid());
        REQUIRE(rig.Drive(again, true));
    }

    CHECK(again.error == ErrorCode::None);
    CHECK(rig.IsLoaded(VillainId));
    CHECK(rig.Stats().deliveries == 2);
    CHECK(rig.client->DeliveredEntries() == 4);
}

// Held Base가 디스크에서 바뀌면 Warning을 남기고 Villain은 옛 Base로 로드한다. Base를 내린 뒤 다시
// 요청하면 새 판을 넘긴다.
TEST(EditorAssetSource_ManagerHeldBaseWarns) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceLogs logs;
    SourceScene scene(env, "source-manager-held");
    REQUIRE(scene.ready);
    ManagerSourceRig rig(scene);
    REQUIRE(rig.Open(scene.Config()));
    ContentHash oldKey{};
    {
        auto base = rig.manager->LoadBlocking(ManagerRequestOf(BaseId), "EditorSource.Base");
        REQUIRE(base);
        REQUIRE(rig.StateOf(BaseId) == AssetEntryReplaceState::Held);
        oldKey = rig.Entry(BaseId)->cookKey;
        REQUIRE(ChangeManagerBase(scene, "2"));
        logs.Clear();
        ManagerReady ready(env.allocator);
        {
            LoadTicket ticket = rig.Request(VillainId, ready);
            REQUIRE(ticket.IsValid());
            REQUIRE(rig.Drive(ready, true));
        }

        CHECK(ready.error == ErrorCode::None);
        CHECK(rig.IsLoaded(VillainId));
        CHECK(rig.Entry(BaseId)->cookKey == oldKey);
        CHECK(logs.Count(LogLevel::Warning, HeldWarningText, BaseHint) == 1);
    }

    REQUIRE(rig.Unload(VillainId));
    REQUIRE(rig.Unload(BaseId));
    REQUIRE(rig.LoadAndUnload(VillainId));
    CHECK(!(rig.Entry(BaseId)->cookKey == oldKey));
    CHECK(logs.Count(LogLevel::Warning, HeldWarningText) == 1);
}

// RefreshAssets(AS 22.9절): 디스크에서 바뀐 Base를 바꾸면 그것을 쓰는 Villain까지 다음 요청이 새
// 판을 받고(Held Warning 없음) 옛 lease는 그대로다. 요청 준비(Tick)와 LoadBlocking 두 길을 모두
// 본다.
TEST(EditorAssetSource_ManagerRefreshLoadsSavedVersion) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceLogs logs;
    SourceScene scene(env, "source-manager-refresh");
    REQUIRE(scene.ready);
    ManagerSourceRig rig(scene);
    REQUIRE(rig.Open(scene.Config()));
    const AssetId base[] = {FixedId(BaseId)};
    auto first = rig.manager->LoadBlocking(ManagerRequestOf(VillainId), "EditorSource.First");
    REQUIRE(first);
    REQUIRE(rig.StateOf(BaseId) == AssetEntryReplaceState::Held);
    const ContentHash firstKey = rig.Entry(BaseId)->cookKey;

    REQUIRE(ChangeManagerBase(scene, "2"));
    logs.Clear();
    REQUIRE(rig.manager->RefreshAssets(base));
    REQUIRE(rig.manager->Pump());
    CHECK(rig.manager->PendingRefreshes() == 0);
    CHECK(rig.manager->AssetRevision(FixedId(BaseId)) == 1);
    CHECK(rig.manager->AssetRevision(FixedId(VillainId)) == 1);
    CHECK(!rig.IsLoaded(VillainId) && !rig.IsLoaded(BaseId));
    ManagerReady second(env.allocator);
    {
        LoadTicket ticket = rig.Request(VillainId, second);
        REQUIRE(ticket.IsValid());
        REQUIRE(rig.Drive(second, true));
    }

    REQUIRE(second.error == ErrorCode::None && second.leases.Size() == 1);
    const ContentHash secondKey = rig.Entry(BaseId)->cookKey;
    CHECK(!(secondKey == firstKey));
    CHECK(second.leases[0].Object() != first.Value().Object());

    REQUIRE(ChangeManagerBase(scene, "3"));
    REQUIRE(rig.manager->RefreshAssets(base));
    REQUIRE(rig.manager->Pump());
    auto third = rig.manager->LoadBlocking(ManagerRequestOf(VillainId), "EditorSource.Third");
    REQUIRE(third);
    CHECK(!(rig.Entry(BaseId)->cookKey == secondKey));
    CHECK(rig.manager->AssetRevision(FixedId(BaseId)) == 2);
    CHECK(first.Value().IsValid() && second.leases[0].IsValid());
    CHECK(third.Value().Object() != second.leases[0].Object());
    CHECK(logs.Count(LogLevel::Warning, HeldWarningText) == 0);

    // 옛 판을 모두 놓아도 지금 판은 남는다.
    first.Value() = AssetLease();
    second.leases.Clear();
    REQUIRE(rig.manager->Pump());
    CHECK(rig.DrainSuperseded());
    CHECK(rig.IsLoaded(VillainId) && rig.IsLoaded(BaseId));
}

// 지난 판이 상주하는 동안 listener는 그 항목을 계속 보유로 센다(셰이더 묶음 구독자가 아직 그리는 옛
// 머티리얼의 묶음을 놓지 않는다). 지난 판이 내려가면 놓고, 새 판만 남는다. client 파괴 뒤에는 남은
// 보유가 없다(상주한 지난 판이 있어도).
TEST(EditorAssetSource_ManagerRefreshHoldsOldEntries) {
    ManagerHoldListener holds;
    {
        AssetEnv env;
        REQUIRE(env.Ready());
        SourceScene scene(env, "source-manager-refresh-holds");
        REQUIRE(scene.ready);
        ManagerSourceRig rig(scene);
        rig.listener = &holds;
        REQUIRE(rig.Open(scene.Config()));
        const AssetId base[] = {FixedId(BaseId)};
        auto first = rig.manager->LoadBlocking(ManagerRequestOf(BaseId), "EditorSource.HoldFirst");
        REQUIRE(first);
        const ContentHash firstKey = rig.Entry(BaseId)->cookKey;
        CHECK(holds.CountOf(BaseId, firstKey) == 1);

        // 내용이 그대로면 지난 판과 지금 판의 키가 같다.
        REQUIRE(rig.manager->RefreshAssets(base));
        REQUIRE(rig.manager->Pump());
        CHECK(holds.CountOf(BaseId, firstKey) == 2);
        auto same = rig.manager->LoadBlocking(ManagerRequestOf(BaseId), "EditorSource.HoldSame");
        REQUIRE(same);
        CHECK(holds.CountOf(BaseId, firstKey) == 2);

        REQUIRE(ChangeManagerBase(scene, "2"));
        REQUIRE(rig.manager->RefreshAssets(base));
        REQUIRE(rig.manager->Pump());
        CHECK(holds.CountOf(BaseId, firstKey) == 3);
        auto second = rig.manager->LoadBlocking(ManagerRequestOf(BaseId), "EditorSource.HoldNew");
        REQUIRE(second);
        const ContentHash secondKey = rig.Entry(BaseId)->cookKey;
        REQUIRE(!(secondKey == firstKey));
        CHECK(holds.CountOf(BaseId, firstKey) == 2 && holds.CountOf(BaseId, secondKey) == 1);

        first.Value() = AssetLease();
        REQUIRE(rig.manager->Pump());
        CHECK(holds.CountOf(BaseId, firstKey) == 1);
        same.Value() = AssetLease();
        REQUIRE(rig.manager->Pump());
        CHECK(holds.CountOf(BaseId, firstKey) == 0 && holds.CountOf(BaseId, secondKey) == 1);

        REQUIRE(rig.manager->RefreshAssets(base));
        REQUIRE(rig.manager->Pump());
        CHECK(holds.CountOf(BaseId, secondKey) == 2);
    }

    CHECK(holds.IsBalanced());
}

// 경로 재사용: Old가 Held면(Pair lease) New는 Busy DuplicatePath다. 놓은 뒤에는 Old와 그것을
// 가리키는 Pair를 remove하고 New를 로드한다.
TEST(EditorAssetSource_ManagerPathReuse) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceScene scene(env, "source-manager-path");
    REQUIRE(scene.ready);
    ManagerSpot spot(scene);
    REQUIRE(spot.Seed());
    ManagerSourceRig rig(scene);
    REQUIRE(rig.Open(scene.Config()));
    {
        auto pair = rig.manager->LoadBlocking(ManagerRequestOf(PairId), "EditorSource.Pair");
        REQUIRE(pair);
        REQUIRE(rig.StateOf(OldId) == AssetEntryReplaceState::Held);
        REQUIRE(spot.Replace());
        AssetDiagnostic diagnostic;
        CHECK(rig.manager->LoadBlocking(ManagerRequestOf(NewId), "EditorSource.Busy", &diagnostic)
                  .Error() == ErrorCode::Busy);
        CHECK(diagnostic.code == AssetDiagnosticCode::DuplicatePath);
        CHECK(diagnostic.asset == FixedId(NewId));
        CHECK(diagnostic.related == FixedId(OldId));
        CHECK(rig.HasEntry(OldId) && rig.HasEntry(PairId) && !rig.HasEntry(NewId));
    }

    REQUIRE(rig.Unload(PairId));
    REQUIRE(rig.Unload(OldId));
    {
        auto fresh = rig.manager->LoadBlocking(ManagerRequestOf(NewId), "EditorSource.New");
        REQUIRE(fresh);
        CHECK(rig.IsLoaded(NewId));
    }

    CHECK(!rig.HasEntry(OldId) && !rig.HasEntry(PairId));
}

// PathOf는 로드한 적이 있는 에셋만 답한다. 내린 뒤에도 답하고, 디스크에서 옮긴 에셋은 다시 로드할
// 때까지 옛 경로다.
TEST(EditorAssetSource_ManagerPathOf) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceScene scene(env, "source-manager-path-of");
    REQUIRE(scene.ready);
    ManagerSpot spot(scene);
    REQUIRE(spot.Seed());
    ManagerSourceRig rig(scene);
    REQUIRE(rig.Open(scene.Config()));
    const auto answers = [&](StringView path) noexcept {
        auto found = rig.manager->PathOf(FixedId(OldId));
        return found && found.Value() == path;
    };
    CHECK(rig.manager->PathOf(FixedId(OldId)).Error() == ErrorCode::NotFound);
    REQUIRE(rig.LoadAndUnload(OldId));
    CHECK(answers("/Game/Spot"));
    CHECK(rig.manager->PathOf(FixedId(PairId)).Error() == ErrorCode::NotFound);

    scene.project.files.Remove(SpotPath);
    REQUIRE(PublishManagerLinked(scene, "Content/Moved.rasset", spot.old) && scene.Reindex());
    CHECK(answers("/Game/Spot"));
    REQUIRE(rig.LoadAndUnload(OldId));
    CHECK(answers("/Game/Moved"));
}

// Draining: 붙잡은 IO가 남은 칸이 결과 항목(바뀐 Base)이거나 R(경로를 넘겨줄 Old)이면 넘기기를
// 미룬다. 완료가 큐에 있으면 LoadBlocking이 로더 Pump로 거두어 풀고 넘긴 뒤 로드한다.
TEST(EditorAssetSource_ManagerDrainingLoadBlocking) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceScene scene(env, "source-manager-draining");
    REQUIRE(scene.ready);
    ManagerSpot spot(scene);
    REQUIRE(spot.Seed());
    ManagerSourceRig rig(scene);
    REQUIRE(rig.Open(scene.Config()));

    // 결과 항목 쪽: Base 칸이 Draining인 동안 Base가 바뀌고 Villain(→ Base)을 요청한다.
    REQUIRE(rig.LoadAndUnload(BaseId));
    const ContentHash oldKey = rig.Entry(BaseId)->cookKey;
    REQUIRE(rig.DrainingSlot(BaseId));
    REQUIRE(ChangeManagerBase(scene, "2"));
    rig.io.hold = false;
    rig.io.Complete();
    REQUIRE(rig.StateOf(BaseId) == AssetEntryReplaceState::Draining);
    const uint64 waits = rig.Snapshot().prepareWaits;
    {
        auto villain = rig.manager->LoadBlocking(ManagerRequestOf(VillainId), "EditorSource.Drain");
        REQUIRE(villain);
        CHECK(rig.IsLoaded(VillainId));
    }

    CHECK(rig.Stats().deferredDeliveries == 1);
    CHECK(rig.Snapshot().prepareWaits == waits + 1);
    CHECK(!(rig.Entry(BaseId)->cookKey == oldKey));
    REQUIRE(rig.Unload(VillainId));

    // R 쪽: Old 칸이 Draining인 동안 New가 Spot 경로를 쓴다.
    REQUIRE(rig.LoadAndUnload(PairId));
    REQUIRE(rig.Unload(OldId));
    REQUIRE(rig.DrainingSlot(OldId));
    REQUIRE(spot.Replace());
    rig.io.hold = false;
    rig.io.Complete();
    {
        auto fresh = rig.manager->LoadBlocking(ManagerRequestOf(NewId), "EditorSource.DrainPath");
        REQUIRE(fresh);
        CHECK(rig.IsLoaded(NewId));
    }

    CHECK(rig.Stats().deferredDeliveries == 2);
    CHECK(!rig.HasEntry(OldId) && !rig.HasEntry(PairId));
}

// 고장 상태: Tick이 원천을 고장 내면 Pending이던 티켓(Villain)은 고장 오류다. 앞서 쿠킹을 마친
// 티켓(Leaf)은 다음 Pump가 넘겨 로드한다. 고장 뒤 새 요청(RequestAsset·LoadBlocking)은 Begin에서
// 실패한다(LoadBlocking의 CookAndDeliver 도중 고장은 ManagerPrepare·DeliverBrokenSource 시험).
TEST(EditorAssetSource_ManagerBrokenSource) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceScene scene(env, "source-manager-broken");
    REQUIRE(scene.ready);
    test::NFailAllocator failing(env.allocator);
    EditorAssetSourceConfig config = scene.Config();
    config.allocator = &failing;
    bool broken = false;
    for (uint64 attempt = 1; !broken; ++attempt) {
        scene.project.files.Remove(SourceRecord);
        ManagerSourceRig rig(scene);
        REQUIRE(rig.Open(config));
        ManagerReady leaf(env.allocator);
        LoadTicket leafTicket = rig.Request(LeafId, leaf);
        REQUIRE(leafTicket.IsValid());
        REQUIRE(rig.source->Tick());
        ManagerReady villain(env.allocator);
        LoadTicket villainTicket = rig.Request(VillainId, villain);
        REQUIRE(villainTicket.IsValid());
        failing.FailFromAttempt(attempt);
        const Result<void> ticked = rig.source->Tick();
        failing.DisableFailure();
        if (ticked) {
            continue;
        }

        broken = true;
        CHECK(rig.Snapshot().preparingTickets == 2);
        REQUIRE(rig.Drive(leaf, false));
        CHECK(leaf.error == ErrorCode::None);
        CHECK(rig.IsLoaded(LeafId));
        REQUIRE(rig.Drive(villain, false));
        CHECK(villain.error == ErrorCode::OutOfMemory);
        CHECK(!rig.IsLoaded(VillainId));
        AssetDiagnostic diagnostic;
        CHECK(rig.manager->RequestAsset(ManagerRequestOf(HeroId), &diagnostic).Error() ==
              ErrorCode::OutOfMemory);
        CHECK(diagnostic.asset == FixedId(HeroId));
        CHECK(rig.manager->LoadBlocking(ManagerRequestOf(HeroId), "EditorSource.AfterBroken")
                  .Error() == ErrorCode::OutOfMemory);
        leaf.leases.Clear();
    }
}

// listener 안(준비자 Pump 안 — AssetManager 콜백 표지)의 AssetManager 상태 변경(RequestAsset·
// LoadBlocking)은 WrongContext이고 조회(FindByPath·AssetType)는 된다(22.4.1 재진입).
TEST(EditorAssetSource_ManagerListenerContext) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceScene scene(env, "source-manager-listener");
    REQUIRE(scene.ready);
    ManagerProbeListener listener;
    ManagerSourceRig rig(scene);
    rig.listener = &listener;
    REQUIRE(rig.Open(scene.Config()));
    listener.manager = rig.manager.Get();
    ManagerReady ready(env.allocator);
    {
        LoadTicket ticket = rig.Request(VillainId, ready);
        REQUIRE(ticket.IsValid());
        REQUIRE(rig.Drive(ready, true));
    }

    CHECK(ready.error == ErrorCode::None);
    CHECK(listener.calls == 1);
    CHECK(listener.requestError == ErrorCode::WrongContext);
    CHECK(listener.blockingError == ErrorCode::WrongContext);
    CHECK(listener.foundBase && listener.typed);
    CHECK(!rig.HasEntry(LeafId));
    listener.manager = nullptr;
}

} // namespace rocks::test::editor_asset_source_manager_tests_file
