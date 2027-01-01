#include "EditorAssetSourceDeliverSupport.h"
#include "EditorAssetSourceManagerSupport.h"
#include "EditorAssetSourceThreadSupport.h"

#include <AssetTestFixtures/ValueAssets.h>
#include <Base/InitializerList.h>
#include <EditorAssetSource/EditorAssetSourceClient.h>
#include <EditorAssetSource/EditorAssetSourceListener.h>
#include <EditorAssetSource/EditorAssetSourceService.h>
#include <EngineAssets/EngineAssetManager.h>
#include <TestSupport/Test.h>

// 실제 원천 하나와 AssetManager 둘 시험이다(Docs/Design/AssetSystem 22.4.1 AS5e3 — 22.4.2 9 AS5f4가
// 시나리오마다 Inline·Thread 두 방식으로 돈다): 원천 시험 장면(메모리 파일 시스템 — 원천은 잠금
// 감싸개) 위에 원천·서비스를 두고, 서비스가 준 준비자 둘로
// CreateEngineAssetManager가 만든 AssetManager 둘(각자 TypeRegistry·이름 pool·시험 IO)이 같은
// 원천에서 로드한다. 쿠킹은 한 번, 상주 상태가 다른 두 client의 같은 기록(Held Warning·새 항목,
// 상주 공용 Base에 기대는 새 에셋은 Busy 아님), 넘기기 전에 놓은 쪽, 한쪽에만 낡은 경로, 붙잡은
// IO의 넘기기 보류, listener와 종료 순서.
namespace rocks::test::editor_asset_source_dual_manager_tests_file {

using namespace rocks::editor_source_test;
using rocks::asset_fixture::SimpleAsset;

// Name 칸을 가진 에셋(SimpleAsset)이다.
constexpr uint64 NamedId = 2960;
constexpr uint64 NamedPreviewId = 2961;
constexpr StringView NamedPath = "Content/Named.rasset";
constexpr StringView SharedTag = "Dual.SharedTag";
// 저장하지 않은 편집본의 값과 파일이다(22.10절).
constexpr StringView EditedTag = "Dual.EditedTag";
constexpr StringView NamedCopyDirectory = "Saved/EditorPreview";
constexpr StringView NamedCopyPath = "Saved/EditorPreview/Named.1.rasset";
// Villain 폐포(Villain·Hero·Base)의 항목 수다.
constexpr usize VillainClosure = 3;
// listener가 남기는 호출·id 수의 상한이다.
constexpr usize MaxListenerCalls = 16;
constexpr usize MaxListenerIds = 8;

// 원천 Tick 뒤 넘긴 일의 끝을 기다린다(Thread — 다음 Pump가 거둔다. Inline은 Tick 안에서 끝났다).
// 그래서 AssetManager 시험 IO(메모리 파일 시스템 직접 읽기)는 준비 스레드 쓰기와 겹치지 않는다.
bool SettleTick(EditorAssetSource& source) noexcept {
    if (!source.Tick()) {
        return false;
    }

    EditorAssetSourceTestAccess::WaitPrepared(source);
    return true;
}

// 넘긴 기록을 쿠킹까지 끝낸다: SettleTick을 두 번 한다(Thread — 둘째 Tick이 거둬 기록이 Cooked가
// 되고, 다른 Pending 기록을 넘기면 그 일의 끝도 기다린다. Inline은 첫 Tick이 쿠킹했다). 어느 쪽이든
// 돌아오면 준비 스레드는 쉬고 있다.
bool CookTick(EditorAssetSource& source) noexcept {
    return SettleTick(source) && SettleTick(source);
}

// AssetManager 한 쪽이다: 자기 TypeRegistry·이름 pool(AssetEnv), 시험 IO·worker, 서비스가 준
// 준비자.
struct DualSide {
    DualSide(SourceScene& owner, AssetEnv& sideEnv) noexcept
        : scene(owner), env(sideEnv), io(owner.env.allocator, owner.project.files) {
    }

    EditorAssetSourceClient& Client() noexcept {
        return *static_cast<EditorAssetSourceClient*>(preparer);
    }

    // id를 callback 하나로 요청한다(실패하면 빈 티켓).
    LoadTicket Request(uint64 id, ManagerReady& ready) noexcept {
        auto ticket = manager->RequestAsset(ManagerRequestOf(id));
        if (!ticket || !manager->OnReady(ticket.Value(), TaskLane::Game,
                                         RecordManagerReady(scene.env.allocator, ready))) {
            return LoadTicket();
        }

        return Move(ticket.Value());
    }

    // callback이 올 때까지 원천 Tick(넘긴 일의 끝까지 — Thread)과 이 AssetManager Pump를
    // 되풀이한다.
    bool Drive(EditorAssetSource& source, ManagerReady& ready) noexcept {
        for (uint32 round = 0; round < DriveRounds && ready.calls == 0; ++round) {
            if (!SettleTick(source) || !manager->Pump()) {
                return false;
            }
        }

        return ready.calls != 0;
    }

    bool IsLoaded(uint64 id) noexcept {
        return manager->Loader().FindPackage(FixedId(id)).IsOk();
    }

    bool HasEntry(uint64 id) noexcept {
        return manager->Loader().FindEntryIndex(FixedId(id)) != AssetLoaderNoEntry;
    }

    const CookedManifestEntry* Entry(uint64 id) noexcept {
        AssetLoader& loader = manager->Loader();
        return loader.EntryAt(loader.FindEntryIndex(FixedId(id)));
    }

    AssetEntryReplaceState StateOf(uint64 id) noexcept {
        return manager->Loader().EntryReplaceState(FixedId(id));
    }

    // id가 상주하지 않을 때까지 Pump한다(lease를 놓은 뒤 — Discard).
    bool Unload(uint64 id) noexcept {
        for (uint32 round = 0; round < DriveRounds && IsLoaded(id); ++round) {
            if (!manager->Pump()) {
                return false;
            }
        }

        return !IsLoaded(id);
    }

    // id를 LoadBlocking으로 로드하고 lease를 바로 놓아 내린다.
    bool LoadAndUnload(uint64 id) noexcept {
        {
            auto lease = manager->LoadBlocking(ManagerRequestOf(id), "EditorSource.Dual");
            if (!lease) {
                return false;
            }
        }

        return Unload(id);
    }

    // id 준비를 넘기고 로더가 IO를 시작한 뒤(hold) 티켓을 놓아 그 칸을 Draining으로 만든다.
    bool DrainingSlot(EditorAssetSource& source, uint64 id) noexcept {
        io.hold = true;
        ManagerReady ready(scene.env.allocator);
        {
            LoadTicket ticket = Request(id, ready);
            if (!ticket.IsValid() || !SettleTick(source) || !manager->Pump() || io.held.IsEmpty() ||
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
    AssetEnv& env;
    SourcePackageIo io;
    InlineLoaderWorker worker;
    AssetPackagePreparer* preparer = nullptr;
    UniquePtr<AssetManager> manager;
};

// OnPrepared 수와 OnEntriesChanged마다 받은 client·added·removed id를 남긴다.
class DualListener final : public EditorAssetSourceListener {
public:
    struct Call {
        const EditorAssetSourceClient* client = nullptr;
        usize added = 0;
        usize removed = 0;
        AssetId removedIds[MaxListenerIds]{};
    };

    void OnPrepared(const CookArtifactRequest&) noexcept override {
        ++prepared;
    }

    void OnEntriesChanged(const EditorAssetSourceClient& client,
                          Span<const CookedManifestEntry* const> removed,
                          Span<const CookedManifestEntry* const> added) noexcept override {
        if (count == MaxListenerCalls) {
            ++overflow;
            return;
        }

        Call& call = calls[count++];
        call.client = &client;
        call.added = added.Size();
        call.removed = removed.Size();
        for (usize index = 0; index < removed.Size() && index < MaxListenerIds; ++index) {
            call.removedIds[index] = removed[index]->asset;
        }
    }

    // client가 받은 호출 수다.
    usize CallsFor(const EditorAssetSourceClient& client) const noexcept {
        usize found = 0;
        for (usize index = 0; index < count; ++index) {
            found += calls[index].client == &client ? 1 : 0;
        }

        return found;
    }

    // client가 받은 removed 수의 합이다.
    usize RemovedFor(const EditorAssetSourceClient& client) const noexcept {
        usize total = 0;
        for (usize index = 0; index < count; ++index) {
            total += calls[index].client == &client ? calls[index].removed : 0;
        }

        return total;
    }

    // client가 받은 removed에 id가 있는지다.
    bool RemovedHas(const EditorAssetSourceClient& client, uint64 id) const noexcept {
        for (usize index = 0; index < count; ++index) {
            const Call& call = calls[index];
            for (usize at = 0; call.client == &client && at < call.removed && at < MaxListenerIds;
                 ++at) {
                if (call.removedIds[at] == FixedId(id)) {
                    return true;
                }
            }
        }

        return false;
    }

    Call calls[MaxListenerCalls]{};
    usize count = 0;
    uint32 prepared = 0;
    uint32 overflow = 0;
};

// 원천·서비스·AssetManager 둘이다. 정리 순서는 22.4.1 AS5e3: AssetManager 둘 → 준비자 둘 →
// listener 제거 → 서비스 → 원천. 첫 쪽은 원천 장면의 AssetEnv(원천과 같은 TypeRegistry·이름 pool)를
// 같이 쓰고 둘째 쪽은 따로다 — 원천 pool과 다른 pool로 로드하는 것은 둘째 쪽이 보인다.
struct DualRig {
    DualRig(ThreadScene& owner, AssetEnv& secondEnv, EditorPrepareMode prepareMode) noexcept
        : scene(owner.scene), thread(owner), mode(prepareMode), first(owner.scene, owner.scene.env),
          second(owner.scene, secondEnv) {
    }

    ~DualRig() {
        CloseManagers();
        ClosePreparers();
        CloseSource();
    }

    DualRig(const DualRig&) = delete;
    DualRig& operator=(const DualRig&) = delete;

    bool Open(EditorAssetSourceListener* withListener) noexcept {
        auto made = UniquePtr<EditorAssetSource>::TryMake(scene.env.allocator);
        if (!made || !made.Value()->Initialize(thread.ConfigFor(mode))) {
            return false;
        }

        source = Move(made.Value());
        if (withListener != nullptr) {
            auto added = source->AddListener(*withListener);
            if (!added) {
                return false;
            }

            listener = withListener;
            token = added.Value();
        }

        auto service = UniquePtr<EditorAssetSourceService>::TryMake(scene.env.allocator, *source);
        if (!service) {
            return false;
        }

        services = Move(service.Value());
        return OpenSide(first) && OpenSide(second);
    }

    // 서비스로 준비자를 받아 CreateEngineAssetManager로 그 쪽 AssetManager를 만든다(셸 viewport가
    // 하는 일 — 매니페스트·루트·프로필은 서비스의 것).
    bool OpenSide(DualSide& side) noexcept {
        AssetPrepareService& prepare = *services;
        auto preparer = prepare.CreatePreparer();
        if (!preparer) {
            return false;
        }

        side.preparer = preparer.Value();
        side.io.absoluteRoot = prepare.CookedRoot();
        EngineAssetManagerDesc desc;
        desc.allocator = &scene.env.allocator;
        desc.types = &side.env.types;
        desc.names = &side.env.names;
        desc.manifest = &prepare.Manifest();
        desc.cookedRoot = prepare.CookedRoot();
        desc.runtimeProfile = prepare.Manifest().profileId.View();
        desc.io = &side.io;
        desc.worker = &side.worker;
        desc.preparer = side.preparer;
        return CreateEngineAssetManager(desc, side.manager, nullptr).IsOk();
    }

    // 붙잡은 완료를 내보내고(Shutdown의 IO 대기) AssetManager 둘을 파괴한다.
    void CloseManagers() noexcept {
        for (DualSide* side : {&first, &second}) {
            side->io.hold = false;
            side->io.Complete();
            side->manager.Reset();
        }
    }

    // 준비자는 서비스가 있을 때만 받았다(Open이 중간에 실패해도 받은 것만 놓는다).
    void ClosePreparers() noexcept {
        if (services.Get() == nullptr) {
            return;
        }

        for (DualSide* side : {&first, &second}) {
            if (side->preparer != nullptr) {
                services->DestroyPreparer(*side->preparer);
                side->preparer = nullptr;
            }
        }
    }

    void CloseSource() noexcept {
        if (listener != nullptr) {
            source->RemoveListener(token);
            listener = nullptr;
        }

        services.Reset();
        source.Reset();
    }

    EditorAssetSourceStats Stats() noexcept {
        EditorAssetSourceStats stats;
        CHECK(source->Describe(stats));
        return stats;
    }

    SourceScene& scene;
    ThreadScene& thread;
    EditorPrepareMode mode;
    UniquePtr<EditorAssetSource> source;
    UniquePtr<EditorAssetSourceService> services;
    EditorAssetSourceListener* listener = nullptr;
    EditorAssetSourceListenerToken token{};
    DualSide first;
    DualSide second;
};

// asset(SimpleAsset)의 tag를 text로 바꿔 relative에 쓴다(쓰기 Registry의 이름 pool). alias가 있으면
// 그 id의 사본으로 쓴다(미리보기 사본).
bool WriteNamed(SourceScene& scene, const RootRef<Package>& package, ObjectHandle asset,
                StringView relative, StringView text, AssetId alias = {}) noexcept {
    ObjectRegistry& registry = *scene.env.source;
    SimpleAsset* value = Pointer<SimpleAsset>(registry, asset);
    auto tag = scene.env.names.TryIntern(text);
    if (value == nullptr || !tag) {
        return false;
    }

    value->tag = tag.Value();
    PackageWriteOptions options = EditorOptions();
    options.duplicateId = alias;
    const Array<uint8> bytes = Write(scene.env.allocator, registry, package.Handle(), options);
    return !bytes.IsEmpty() && scene.project.files.AddFile(relative, bytes.View());
}

// SimpleAsset(NamedId, tag = SharedTag)을 Named 경로에 쓴다.
bool AddNamedAsset(SourceScene& scene) noexcept {
    RootRef<Package> package;
    const ObjectHandle asset = MakeAsset<SimpleAsset>(*scene.env.source, NamedId, package);
    return WriteNamed(scene, package, asset, NamedPath, SharedTag) && scene.Reindex();
}

// 그 쪽 Registry에서 lease 객체의 tag 문자열이 expected이고 그 쪽 이름 pool에 있는지다.
bool TagMatches(DualSide& side, const AssetLease& lease, StringView expected = SharedTag) noexcept {
    SimpleAsset* value = Pointer<SimpleAsset>(side.manager->Registry(), lease.Object());
    if (value == nullptr) {
        return false;
    }

    auto found = side.env.names.TryFind(expected);
    auto text = side.env.names.Acquire(value->tag);
    return found && found.Value() == value->tag && text && text.Value().View() == expected;
}

// 원천 단독 Name 칸(AS5d 결함 회귀): AssetManager 없이 손 sink로 Name 칸이 있는 에디터 패키지를
// 쿠킹해 넘기면 handle이 Ready이고 sink가 그 항목을 받는다(원천 패키지 집합에 이름 pool이 없으면
// 읽기가 Unsupported라 준비가 UnsupportedVersion으로 Failed였다).
TEST(EditorAssetSource_SourceNameField) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SourceScene scene(env, "source-name-field");
    REQUIRE(scene.ready);
    REQUIRE(AddNamedAsset(scene));
    DeliverRig rig(scene);
    REQUIRE(rig.Open(scene.Config()));
    TestSink sink(env.allocator);
    const AssetPrepareHandle named = rig.Cook(NamedId);
    REQUIRE(named.generation != 0);
    REQUIRE(rig.client->Pump(sink, AssetPrepareWork::Deliver));
    CHECK(IsReady(*rig.client, named));
    CHECK(sink.addCalls == 1);
    CHECK(SortedIds(sink.lastAdd.View(), {NamedId}));
    CHECK(StatsOf(*rig.source).preparations == 1);
    rig.client->Release(named);
}

// 두 AssetManager가 같은 원천으로 각자 로드한다: 둘 다 요청한 뒤 Tick 한 번으로 쿠킹은 한 번이고
// (`preparations`), 각 client가 폐포를 받아 각자 로드한다. Name 칸은 각 AssetManager의 이름
// pool에서 같은 문자열이다.
void DualManagersLoadOnce(EditorPrepareMode mode) noexcept {
    AssetEnv env;
    REQUIRE(env.Ready());
    AssetEnv otherEnv;
    REQUIRE(otherEnv.Ready());
    ThreadScene thread(env, "source-dual-load");
    SourceScene& scene = thread.scene;
    REQUIRE(scene.ready);
    REQUIRE(AddNamedAsset(scene));
    DualRig rig(thread, otherEnv, mode);
    REQUIRE(rig.Open(nullptr));
    CHECK(&rig.first.env.names != &rig.second.env.names);
    ManagerReady firstReady(env.allocator);
    ManagerReady secondReady(env.allocator);
    {
        LoadTicket firstTicket = rig.first.Request(VillainId, firstReady);
        LoadTicket secondTicket = rig.second.Request(VillainId, secondReady);
        REQUIRE(firstTicket.IsValid() && secondTicket.IsValid());
        REQUIRE(rig.first.Drive(*rig.source, firstReady));
        REQUIRE(rig.second.Drive(*rig.source, secondReady));
    }

    CHECK(firstReady.error == ErrorCode::None && secondReady.error == ErrorCode::None);
    for (DualSide* side : {&rig.first, &rig.second}) {
        CHECK(side->IsLoaded(VillainId) && side->IsLoaded(HeroId) && side->IsLoaded(BaseId));
        CHECK(side->Client().DeliveredEntries() == VillainClosure);
    }

    EditorAssetSourceStats stats = rig.Stats();
    CHECK(stats.preparations == 1);
    CHECK(stats.deliveries == 2);
    CHECK(stats.clients == 2);

    ManagerReady firstNamed(env.allocator);
    ManagerReady secondNamed(env.allocator);
    {
        LoadTicket firstTicket = rig.first.Request(NamedId, firstNamed);
        LoadTicket secondTicket = rig.second.Request(NamedId, secondNamed);
        REQUIRE(firstTicket.IsValid() && secondTicket.IsValid());
        REQUIRE(rig.first.Drive(*rig.source, firstNamed));
        REQUIRE(rig.second.Drive(*rig.source, secondNamed));
    }

    REQUIRE(firstNamed.leases.Size() == 1 && secondNamed.leases.Size() == 1);
    CHECK(TagMatches(rig.first, firstNamed.leases[0]));
    CHECK(TagMatches(rig.second, secondNamed.leases[0]));
    CHECK(rig.Stats().preparations == 2);
}

// 두 쪽이 Named의 새 판을 읽게 하고 그 tag가 expected인지 본다.
bool RefreshNamed(DualRig& rig, StringView expected) noexcept {
    const AssetId named[] = {FixedId(NamedId)};
    bool matches = true;
    for (DualSide* side : {&rig.first, &rig.second}) {
        ManagerReady ready(rig.scene.env.allocator);
        if (!side->manager->RefreshAssets(named) || !side->manager->Pump()) {
            return false;
        }

        LoadTicket ticket = side->Request(NamedId, ready);
        matches = matches && ticket.IsValid() && side->Drive(*rig.source, ready) &&
                  ready.leases.Size() == 1 && TagMatches(*side, ready.leases[0], expected);
    }

    return matches;
}

// 저장하지 않은 편집본(22.10절): 상주한 에셋도 RefreshAssets 뒤 두 쪽이 편집본의 값을 읽고,
// 편집본을 지우면 저장된 값으로 돌아간다. 저장된 파일은 그대로다.
TEST(EditorAssetSource_DualEditedCopy) {
    AssetEnv env;
    REQUIRE(env.Ready());
    AssetEnv otherEnv;
    REQUIRE(otherEnv.Ready());
    ThreadScene thread(env, "source-dual-edited");
    SourceScene& scene = thread.scene;
    REQUIRE(scene.ready && scene.EnsureDirectory("Saved") &&
            scene.EnsureDirectory(NamedCopyDirectory));
    RootRef<Package> package;
    const ObjectHandle asset = MakeAsset<SimpleAsset>(*env.source, NamedId, package);
    REQUIRE(WriteNamed(scene, package, asset, NamedPath, SharedTag) && scene.Reindex());
    REQUIRE(WriteNamed(scene, package, asset, NamedCopyPath, EditedTag));
    DualRig rig(thread, otherEnv, EditorPrepareMode::Thread);
    REQUIRE(rig.Open(nullptr));
    ManagerReady firstReady(env.allocator);
    ManagerReady secondReady(env.allocator);
    LoadTicket firstTicket = rig.first.Request(NamedId, firstReady);
    LoadTicket secondTicket = rig.second.Request(NamedId, secondReady);
    REQUIRE(rig.first.Drive(*rig.source, firstReady) && rig.second.Drive(*rig.source, secondReady));
    REQUIRE(firstReady.leases.Size() == 1 && secondReady.leases.Size() == 1);
    CHECK(TagMatches(rig.first, firstReady.leases[0]));

    StringBuilder path(env.allocator);
    const StringView pieces[] = {scene.project.layout.Root(), "/", NamedCopyPath};
    REQUIRE(path.TryAppendJoin(pieces, ""));
    REQUIRE(rig.source->SetEditedCopy(FixedId(NamedId), path.View()));
    CHECK(RefreshNamed(rig, EditedTag));
    // 앞서 받은 lease는 놓을 때까지 옛 값이다.
    CHECK(TagMatches(rig.first, firstReady.leases[0]));

    REQUIRE(rig.source->ClearEditedCopy(FixedId(NamedId)));
    CHECK(RefreshNamed(rig, SharedTag));
    CHECK(!rig.source->IsReadingEditedCopy(path.View()));
}

// 머티리얼 편집기를 저장하고 바로 닫는 순서다(22.10절 EPS22): 미리보기 사본을 새로 고친 요청이 남은
// 채 사본을 거두면 그 요청은 Cancelled로 끝나고 Error 로그가 없다. 다시 열면 같은 id가 새 사본을
// 읽고, 원본도 저장된 값을 읽는다. 정말 사라진 파일은 여전히 Error 하나다.
TEST(EditorAssetSource_ClosedPreviewLeavesNoError) {
    AssetEnv env;
    REQUIRE(env.Ready());
    AssetEnv otherEnv;
    REQUIRE(otherEnv.Ready());
    SourceLogs logs;
    ThreadScene thread(env, "source-preview-closed");
    SourceScene& scene = thread.scene;
    REQUIRE(scene.ready && scene.EnsureDirectory("Saved") &&
            scene.EnsureDirectory(NamedCopyDirectory));
    RootRef<Package> package;
    const ObjectHandle asset = MakeAsset<SimpleAsset>(*env.source, NamedId, package);
    REQUIRE(WriteNamed(scene, package, asset, NamedPath, SharedTag) && scene.Reindex());
    REQUIRE(WriteNamed(scene, package, asset, NamedCopyPath, EditedTag, FixedId(NamedPreviewId)));
    DualRig rig(thread, otherEnv, EditorPrepareMode::Thread);
    REQUIRE(rig.Open(nullptr));
    StringBuilder path(env.allocator);
    const StringView pieces[] = {scene.project.layout.Root(), "/", NamedCopyPath};
    REQUIRE(path.TryAppendJoin(pieces, ""));
    const AssetId preview = FixedId(NamedPreviewId);
    const AssetId changed[] = {preview};

    // 연다.
    REQUIRE(rig.source->SetPreviewCopy(preview, FixedId(NamedId), path.View()));
    ManagerReady opened(env.allocator);
    LoadTicket openedTicket = rig.first.Request(NamedPreviewId, opened);
    REQUIRE(openedTicket.IsValid() && rig.first.Drive(*rig.source, opened));
    REQUIRE(opened.leases.Size() == 1);
    CHECK(TagMatches(rig.first, opened.leases[0], EditedTag));

    // 저장: 새 사본을 읽게 하고 새 판을 요청한다. 그 요청이 남은 채 닫는다.
    logs.Clear();
    REQUIRE(rig.source->SetPreviewCopy(preview, FixedId(NamedId), path.View()));
    REQUIRE(rig.first.manager->RefreshAssets(changed) && rig.first.manager->Pump());
    ManagerReady saved(env.allocator);
    LoadTicket savedTicket = rig.first.Request(NamedPreviewId, saved);
    REQUIRE(savedTicket.IsValid() && saved.calls == 0);
    REQUIRE(rig.source->ClearEditedCopy(preview));
    REQUIRE(rig.first.Drive(*rig.source, saved));
    CHECK(saved.leases.IsEmpty() && saved.error == ErrorCode::Cancelled);
    REQUIRE(CookTick(*rig.source));
    CHECK(logs.Count(LogLevel::Error, "") == 0);

    // 다시 연다. 원본은 저장된 값이다.
    REQUIRE(rig.source->SetPreviewCopy(preview, FixedId(NamedId), path.View()));
    REQUIRE(rig.first.manager->RefreshAssets(changed) && rig.first.manager->Pump());
    ManagerReady again(env.allocator);
    LoadTicket againTicket = rig.first.Request(NamedPreviewId, again);
    REQUIRE(againTicket.IsValid() && rig.first.Drive(*rig.source, again));
    REQUIRE(again.leases.Size() == 1);
    CHECK(TagMatches(rig.first, again.leases[0], EditedTag));
    ManagerReady original(env.allocator);
    LoadTicket originalTicket = rig.first.Request(NamedId, original);
    REQUIRE(originalTicket.IsValid() && rig.first.Drive(*rig.source, original));
    REQUIRE(original.leases.Size() == 1);
    CHECK(TagMatches(rig.first, original.leases[0], SharedTag));
    CHECK(logs.Count(LogLevel::Error, "") == 0);

    // 요청한 뒤 파일이 정말 사라졌다.
    ManagerReady missing(env.allocator);
    LoadTicket missingTicket = rig.second.Request(NamedId, missing);
    REQUIRE(missingTicket.IsValid());
    scene.project.files.Remove(NamedPath);
    REQUIRE(scene.Reindex());
    REQUIRE(rig.second.Drive(*rig.source, missing));
    CHECK(missing.leases.IsEmpty() && missing.error == ErrorCode::NotFound);
    // 원인을 아는 소스만 Error를 남긴다. AssetManager는 Info다(22.11절).
    CHECK(logs.Count(LogLevel::Error, "Editor source preparation of", "MissingFile") == 1);
    CHECK(logs.Count(LogLevel::Error, "") == 1);
    CHECK(logs.Count(LogLevel::Info, "Preparing asset", "MissingFile") == 1);
}

TEST(EditorAssetSource_DualManagersLoadOnce) {
    DualManagersLoadOnce(EditorPrepareMode::Inline);
    DualManagersLoadOnce(EditorPrepareMode::Thread);
}

// 같은 기록을 상주 상태가 다른 두 client가 받는다: 첫 쪽은 Base를 쥐고(Held) 둘째 쪽은 내렸다.
// Base가 디스크에서 바뀐 뒤 둘 다 Villain(처음 보는 에셋 — 상주 공용 Base에 기댄다)을 요청하면
// 쿠킹은 한 번이고, 첫 쪽은 Held Warning과 옛 Base 항목으로 Villain을 로드하며(Busy 아님), 둘째
// 쪽은 새 Base 항목으로 로드한다.
void DualHeldAndFresh(EditorPrepareMode mode) noexcept {
    AssetEnv env;
    REQUIRE(env.Ready());
    AssetEnv otherEnv;
    REQUIRE(otherEnv.Ready());
    SourceLogs logs;
    ThreadScene thread(env, "source-dual-held");
    SourceScene& scene = thread.scene;
    REQUIRE(scene.ready);
    DualRig rig(thread, otherEnv, mode);
    REQUIRE(rig.Open(nullptr));
    REQUIRE(rig.second.LoadAndUnload(BaseId));
    auto held = rig.first.manager->LoadBlocking(ManagerRequestOf(BaseId), "EditorSource.Held");
    REQUIRE(held);
    REQUIRE(rig.first.StateOf(BaseId) == AssetEntryReplaceState::Held);
    const ContentHash oldKey = rig.first.Entry(BaseId)->cookKey;
    REQUIRE(rig.second.Entry(BaseId)->cookKey == oldKey);
    REQUIRE(ChangeManagerBase(scene, "2"));
    logs.Clear();
    const uint64 preparations = rig.Stats().preparations;
    ManagerReady firstReady(env.allocator);
    ManagerReady secondReady(env.allocator);
    {
        LoadTicket firstTicket = rig.first.Request(VillainId, firstReady);
        LoadTicket secondTicket = rig.second.Request(VillainId, secondReady);
        REQUIRE(firstTicket.IsValid() && secondTicket.IsValid());
        REQUIRE(rig.first.Drive(*rig.source, firstReady));
        REQUIRE(rig.second.Drive(*rig.source, secondReady));
    }

    CHECK(rig.Stats().preparations == preparations + 1);
    CHECK(firstReady.error == ErrorCode::None);
    CHECK(rig.first.IsLoaded(VillainId));
    CHECK(rig.first.Entry(BaseId)->cookKey == oldKey);
    CHECK(logs.Count(LogLevel::Warning, HeldWarningText, BaseHint) == 1);
    CHECK(secondReady.error == ErrorCode::None);
    CHECK(rig.second.IsLoaded(VillainId));
    CHECK(!(rig.second.Entry(BaseId)->cookKey == oldKey));
    held.Value() = AssetLease();
    firstReady.leases.Clear();
    secondReady.leases.Clear();
}

TEST(EditorAssetSource_DualHeldAndFresh) {
    DualHeldAndFresh(EditorPrepareMode::Inline);
    DualHeldAndFresh(EditorPrepareMode::Thread);
}

// 넘기기 전에 한쪽이 놓는다: 둘 다 Leaf를 요청하고 쿠킹을 마친 뒤 첫 쪽 티켓을 놓으면, 첫 쪽 Pump는
// 넘기지 않고(sink·항목 그대로, listener 호출 없음) 둘째 쪽만 넘겨 로드한다.
void DualReleaseBeforeDelivery(EditorPrepareMode mode) noexcept {
    AssetEnv env;
    REQUIRE(env.Ready());
    AssetEnv otherEnv;
    REQUIRE(otherEnv.Ready());
    ThreadScene thread(env, "source-dual-release");
    SourceScene& scene = thread.scene;
    REQUIRE(scene.ready);
    DualListener listener;
    DualRig rig(thread, otherEnv, mode);
    REQUIRE(rig.Open(&listener));
    ManagerReady firstReady(env.allocator);
    ManagerReady secondReady(env.allocator);
    LoadTicket firstTicket = rig.first.Request(LeafId, firstReady);
    LoadTicket secondTicket = rig.second.Request(LeafId, secondReady);
    REQUIRE(firstTicket.IsValid() && secondTicket.IsValid());
    REQUIRE(CookTick(*rig.source));
    REQUIRE(rig.Stats().cookedRecords == 1);
    firstTicket = LoadTicket();
    REQUIRE(rig.first.manager->Pump());
    CHECK(!rig.first.HasEntry(LeafId));
    CHECK(rig.first.Client().DeliveredEntries() == 0);
    CHECK(firstReady.calls == 1 && firstReady.error == ErrorCode::Cancelled);
    CHECK(firstReady.leases.IsEmpty());
    REQUIRE(rig.second.Drive(*rig.source, secondReady));
    CHECK(secondReady.error == ErrorCode::None);
    CHECK(rig.second.IsLoaded(LeafId));
    CHECK(rig.Stats().deliveries == 1);
    CHECK(listener.CallsFor(rig.first.Client()) == 0);
    CHECK(listener.CallsFor(rig.second.Client()) == 1);
    CHECK(listener.prepared == 1);
    secondTicket = LoadTicket();
    secondReady.leases.Clear();
}

TEST(EditorAssetSource_DualReleaseBeforeDelivery) {
    DualReleaseBeforeDelivery(EditorPrepareMode::Inline);
    DualReleaseBeforeDelivery(EditorPrepareMode::Thread);
}

// 한쪽에만 낡은 경로: 첫 쪽만 Pair(→ Old)를 로드했다가 내렸다. Old를 지우고 New를 Spot 경로에 쓰면
// 둘째 쪽은 remove 없이 New를 받고, 첫 쪽은 New를 받을 때 그 client 표의 Old·Pair만 remove한다.
void DualStalePathOneSide(EditorPrepareMode mode) noexcept {
    AssetEnv env;
    REQUIRE(env.Ready());
    AssetEnv otherEnv;
    REQUIRE(otherEnv.Ready());
    ThreadScene thread(env, "source-dual-path");
    SourceScene& scene = thread.scene;
    REQUIRE(scene.ready);
    ManagerSpot spot(scene);
    REQUIRE(spot.Seed());
    DualListener listener;
    DualRig rig(thread, otherEnv, mode);
    REQUIRE(rig.Open(&listener));
    REQUIRE(rig.first.LoadAndUnload(PairId));
    REQUIRE(rig.first.Unload(OldId));
    REQUIRE(rig.first.HasEntry(OldId) && rig.first.HasEntry(PairId));
    REQUIRE(spot.Replace());
    {
        auto fresh = rig.second.manager->LoadBlocking(ManagerRequestOf(NewId), "EditorSource.New");
        REQUIRE(fresh);
    }

    CHECK(rig.second.HasEntry(NewId) && !rig.second.HasEntry(OldId));
    CHECK(listener.RemovedFor(rig.second.Client()) == 0);
    CHECK(rig.first.HasEntry(OldId) && rig.first.HasEntry(PairId));
    {
        auto fresh = rig.first.manager->LoadBlocking(ManagerRequestOf(NewId), "EditorSource.New");
        REQUIRE(fresh);
    }

    CHECK(rig.first.IsLoaded(NewId));
    CHECK(!rig.first.HasEntry(OldId) && !rig.first.HasEntry(PairId));
    CHECK(listener.RemovedFor(rig.first.Client()) == 2);
    CHECK(listener.RemovedHas(rig.first.Client(), OldId));
    CHECK(listener.RemovedHas(rig.first.Client(), PairId));
    CHECK(listener.RemovedFor(rig.second.Client()) == 0);
}

TEST(EditorAssetSource_DualStalePathOneSide) {
    DualStalePathOneSide(EditorPrepareMode::Inline);
    DualStalePathOneSide(EditorPrepareMode::Thread);
}

// 버린 단위의 IO를 붙잡은 채 재요청: 첫 쪽 Base 칸이 Draining인 동안 Base가 바뀌고 첫 쪽이
// Villain을 다시 요청하면 넘기기를 미룬다(Warning·실패 없음, 둘째 쪽은 새 Base를 받는다). 붙잡은
// IO를 풀면 첫 쪽도 새 Base로 넘겨 로드한다.
void DualDrainingGate(EditorPrepareMode mode) noexcept {
    AssetEnv env;
    REQUIRE(env.Ready());
    AssetEnv otherEnv;
    REQUIRE(otherEnv.Ready());
    SourceLogs logs;
    ThreadScene thread(env, "source-dual-gate");
    SourceScene& scene = thread.scene;
    REQUIRE(scene.ready);
    DualRig rig(thread, otherEnv, mode);
    REQUIRE(rig.Open(nullptr));
    REQUIRE(rig.first.LoadAndUnload(BaseId));
    const ContentHash oldKey = rig.first.Entry(BaseId)->cookKey;
    REQUIRE(rig.first.DrainingSlot(*rig.source, BaseId));
    REQUIRE(ChangeManagerBase(scene, "2"));
    logs.Clear();
    {
        auto villain =
            rig.second.manager->LoadBlocking(ManagerRequestOf(VillainId), "EditorSource.Gate");
        REQUIRE(villain);
    }

    CHECK(!(rig.second.Entry(BaseId)->cookKey == oldKey));
    const uint64 deferred = rig.Stats().deferredDeliveries;
    ManagerReady ready(env.allocator);
    LoadTicket ticket = rig.first.Request(VillainId, ready);
    REQUIRE(ticket.IsValid());
    REQUIRE(CookTick(*rig.source));
    REQUIRE(rig.first.manager->Pump());
    CHECK(ready.calls == 0);
    CHECK(rig.first.StateOf(BaseId) == AssetEntryReplaceState::Draining);
    CHECK(rig.first.Entry(BaseId)->cookKey == oldKey);
    CHECK(rig.Stats().deferredDeliveries > deferred);
    CHECK(rig.Stats().failedRecords == 0);
    rig.first.io.hold = false;
    rig.first.io.Complete();
    REQUIRE(rig.first.Drive(*rig.source, ready));
    CHECK(ready.error == ErrorCode::None);
    CHECK(rig.first.IsLoaded(VillainId));
    CHECK(!(rig.first.Entry(BaseId)->cookKey == oldKey));
    CHECK(logs.Count(LogLevel::Warning, HeldWarningText) == 0);
    CHECK(logs.Count(LogLevel::Error, "") == 0);
    ticket = LoadTicket();
    ready.leases.Clear();
}

TEST(EditorAssetSource_DualDrainingGate) {
    DualDrainingGate(EditorPrepareMode::Inline);
    DualDrainingGate(EditorPrepareMode::Thread);
}

// listener와 종료 순서: 두 client의 OnEntriesChanged는 각자 client로 오고 OnPrepared는 기록마다 한
// 번이다. AssetManager 둘 → 준비자 둘 순서로 끝내면 각 준비자 파괴의 removed가 그 client 복사본
// 전부이고, 그 뒤 listener 제거 → 서비스 → 원천이다.
void DualListenerAndShutdown(EditorPrepareMode mode) noexcept {
    AssetEnv env;
    REQUIRE(env.Ready());
    AssetEnv otherEnv;
    REQUIRE(otherEnv.Ready());
    ThreadScene thread(env, "source-dual-listener");
    SourceScene& scene = thread.scene;
    REQUIRE(scene.ready);
    DualListener listener;
    DualRig rig(thread, otherEnv, mode);
    REQUIRE(rig.Open(&listener));
    ManagerReady firstReady(env.allocator);
    ManagerReady secondReady(env.allocator);
    {
        LoadTicket firstTicket = rig.first.Request(VillainId, firstReady);
        LoadTicket secondTicket = rig.second.Request(VillainId, secondReady);
        REQUIRE(firstTicket.IsValid() && secondTicket.IsValid());
        REQUIRE(rig.first.Drive(*rig.source, firstReady));
        REQUIRE(rig.second.Drive(*rig.source, secondReady));
    }

    CHECK(listener.prepared == 1);
    REQUIRE(listener.count == 2);
    CHECK(listener.calls[0].client != listener.calls[1].client);
    for (DualSide* side : {&rig.first, &rig.second}) {
        CHECK(listener.CallsFor(side->Client()) == 1);
    }

    for (usize index = 0; index < listener.count; ++index) {
        CHECK(listener.calls[index].added == VillainClosure);
        CHECK(listener.calls[index].removed == 0);
    }

    firstReady.leases.Clear();
    secondReady.leases.Clear();
    const EditorAssetSourceClient* firstClient = &rig.first.Client();
    const EditorAssetSourceClient* secondClient = &rig.second.Client();
    rig.CloseManagers();
    CHECK(listener.count == 2);
    rig.ClosePreparers();
    REQUIRE(listener.count == 4);
    CHECK(listener.calls[2].client == firstClient);
    CHECK(listener.calls[3].client == secondClient);
    for (usize index = 2; index < listener.count; ++index) {
        CHECK(listener.calls[index].added == 0);
        CHECK(listener.calls[index].removed == VillainClosure);
    }

    CHECK(rig.services->LivePreparers() == 0);
    CHECK(rig.Stats().clients == 0);
    CHECK(rig.Stats().listeners == 1);
    rig.CloseSource();
    CHECK(rig.source.Get() == nullptr);
    CHECK(listener.overflow == 0);
}

TEST(EditorAssetSource_DualListenerAndShutdown) {
    DualListenerAndShutdown(EditorPrepareMode::Inline);
    DualListenerAndShutdown(EditorPrepareMode::Thread);
}

} // namespace rocks::test::editor_asset_source_dual_manager_tests_file
