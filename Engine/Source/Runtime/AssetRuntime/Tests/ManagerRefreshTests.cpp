#include "GateStreamedIoTestSupport.h"
#include "ManagerTestSupport.h"
#include "PrepareTestSupport.h"

#include <AssetRuntime/AssetVersionWatch.h>
#include <AssetTestFixtures/TestAssets.generated.h>
#include <Base/InitializerList.h>
#include <Core/Math/RandomStream.h>
#include <Platform/Thread.h>
#include <TestSupport/NFailAllocator.h>

// AssetManager::RefreshAssets 시험이다(Docs/Design/AssetSystem 22.9절 — AS5g). 같은 id의 여러 판을
// 따로 쿠킹해 두고 손 준비자(TestPreparer)가 넘기는 판을 바꾸며 본다: 옛 lease와 새 요청의 값·판
// 번호·전이·순환·로드 중·로더 보유·먼저 시작한 준비·Discard 관찰자·지난 판의 스트리밍과 의존 목록·
// 실패·할당 실패·오류 코드·고정 seed 섞기. 순서는 모두 시험이 정한다.
using namespace rocks;

namespace manager_refresh_tests_file {

using namespace rocks::asset_test;

namespace {

// 판마다 value에 더하는 값이다(판 2의 에셋 3은 203).
constexpr int32 VersionStride = 100;

constexpr int32 ValueAt(int32 version, uint64 id) noexcept {
    return version * VersionStride + static_cast<int32>(id);
}

// 장면의 간선을 만든다(모든 판이 같은 함수를 쓴다).
using BuildScene = void (*)(LoaderScene& scene) noexcept;

// 저장한 판 하나다. 같은 id의 패키지를 다시 만드므로 Registry가 따로 있어야 한다.
struct SavedVersion {
    SavedVersion() noexcept : scene(env) {
    }

    bool Cook(BuildScene build, std::initializer_list<uint64> ids, int32 version) noexcept {
        if (!env.Ready()) {
            return false;
        }

        build(scene);
        for (const uint64 id : ids) {
            scene.Find(id)->value = ValueAt(version, id);
        }

        return scene.Cook();
    }

    AssetEnv env;
    LoaderScene scene;
};

ErrorCode CodeOf(const Result<void>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

// 첫 판은 rig의 장면(value = id)이고 준비자는 요청마다 바로 쿠킹한다. 소멸 순서: AssetManager(rig)
// → 매니페스트 → 준비자.
struct RefreshRig {
    explicit RefreshRig(AssetEnv& env) noexcept : initial(env.allocator), rig(env) {
        preparer.scene = &rig.scene;
        preparer.allocator = &env.allocator;
        preparer.autoCook = true;
    }

    bool Start(BuildScene build, std::initializer_list<uint64> ids,
               Allocator* allocator = nullptr) noexcept {
        build(rig.scene);
        preparer.Know(ids);
        if (!rig.Cook()) {
            return false;
        }

        // 표에는 첫 id만 있다(나머지는 준비자가 넘긴다). 표의 Hard 의존 대상은 모두 표에 있어야
        // 하므로 첫 id가 Hard로 가리키는 것이 있으면 표를 비우고 첫 id도 준비자가 넘긴다.
        FillManifestHeader(initial);
        const CookedManifestEntry& first = rig.scene.EntryOf(*ids.begin());
        bool hasHard = false;
        for (const CookedManifestDependency& dependency : first.dependencies) {
            hasHard = hasHard || dependency.kind == PackageDependencyKind::Hard;
        }

        if (!hasHard) {
            auto added = initial.entries.TryEmplaceBack(initial.entries.GetAllocator());
            if (!added || !CopyCookedManifestEntry(first, *added.Value())) {
                return false;
            }
        }

        if (!ValidateCookedManifest(initial, initial.entries.GetAllocator()).IsOk()) {
            return false;
        }

        rig.config.loader.manifest = &initial;
        rig.config.preparer = &preparer;
        if (allocator != nullptr) {
            rig.config.loader.allocator = allocator;
        }

        return rig.Start();
    }

    // 디스크가 version이 된 것으로 한다(다음 준비부터 그 판을 넘긴다).
    bool Save(SavedVersion& version) noexcept {
        preparer.scene = &version.scene;
        return rig.io.AddScene(version.scene);
    }

    Result<void> Refresh(std::initializer_list<uint64> ids) noexcept {
        Array<AssetId> assets(rig.env.allocator);
        for (const uint64 id : ids) {
            if (!assets.TryPushBack(FixedId(id))) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        return rig.manager->RefreshAssets(assets.View());
    }

    // id를 끝까지 로드해 lease를 준다(실패면 빈 lease).
    AssetLease Load(uint64 id) noexcept {
        auto lease = rig.manager->LoadBlocking(RequestOf(id), "ManagerRefreshTests");
        return lease ? Move(lease.Value()) : AssetLease();
    }

    LoadTicket Watch(uint64 id, ReadyRecord& ready) noexcept {
        LoadTicket ticket = rig.Request(id);
        if (ticket.IsValid() &&
            !rig.manager->OnReady(ticket, TaskLane::Game, RecordReady(rig.env.allocator, ready))) {
            return LoadTicket();
        }

        return ticket;
    }

    int32 ValueOf(const AssetLease& lease) noexcept {
        int32 value = 0;
        (void)rig.manager->With(lease, [&](ObjectHandle object) noexcept {
            const TestAsset* asset = Pointer<TestAsset>(rig.manager->Registry(), object);
            value = asset != nullptr ? asset->value : 0;
        });
        return value;
    }

    // lease 에셋의 hardList[index]가 가리키는 에셋의 value다(없으면 0).
    int32 HardValueOf(const AssetLease& lease, usize index = 0) noexcept {
        int32 value = 0;
        (void)rig.manager->With(lease, [&](ObjectHandle object) noexcept {
            ObjectRegistry& registry = rig.manager->Registry();
            const TestAsset* asset = Pointer<TestAsset>(registry, object);
            if (asset != nullptr && index < asset->hardList.Size()) {
                const TestAsset* target = Pointer<TestAsset>(registry, asset->hardList[index]);
                value = target != nullptr ? target->value : 0;
            }
        });
        return value;
    }

    uint32 Revision(uint64 id) const noexcept {
        return rig.manager->AssetRevision(FixedId(id));
    }

    // 상주 단위 전체의 패키지 수와 지난 판 수다.
    struct Counts {
        usize packages = 0;
        usize superseded = 0;
    };

    Counts CountPackages() noexcept {
        Counts counts;
        AssetManagerSnapshot snapshot(rig.env.allocator);
        CHECK(rig.manager->Describe(snapshot));
        counts.packages = snapshot.unitAssets.Size();
        for (const AssetManagerUnitInfo& unit : snapshot.units) {
            counts.superseded += unit.supersededCount;
        }

        return counts;
    }

    // 놓은 간선은 Pump마다 한 층씩 반영된다. 두 번 이어 패키지 수가 그대로일 때까지 Settle한다.
    bool Drain() noexcept {
        usize previous = CountPackages().packages;
        for (uint32 same = 0; same < 2;) {
            if (!rig.Settle()) {
                return false;
            }

            const usize now = CountPackages().packages;
            same = now == previous ? same + 1 : 0;
            previous = now;
        }

        return true;
    }

    // 에셋 객체 owner의 hard 필드를 target으로 바꾼다(지난 판의 객체도 쓴다).
    bool SetHard(ObjectHandle owner, ObjectHandle target) noexcept {
        ObjectRegistry& registry = rig.manager->Registry();
        const ObjectAccessContext access = registry.OwnerAccess();
        auto borrow = registry.ResolveForWrite<TestAsset>(access, owner);
        return borrow &&
               registry.SetReference(access, owner, borrow.Value().Get().Value()->hard, target)
                   .IsOk();
    }

    // 에셋 객체 owner의 hardList[index]를 target으로 바꾼다.
    bool ReplaceHard(ObjectHandle owner, usize index, ObjectHandle target) noexcept {
        ObjectRegistry& registry = rig.manager->Registry();
        const ObjectAccessContext access = registry.OwnerAccess();
        auto borrow = registry.ResolveForWrite<TestAsset>(access, owner);
        return borrow && registry
                             .SetReferenceAt(access, owner, borrow.Value().Get().Value()->hardList,
                                             index, target)
                             .IsOk();
    }

    TestPreparer preparer;
    CookedManifest initial;
    ManagerRig rig;
};

void BuildSingle(LoaderScene& scene) noexcept {
    scene.Add(1);
}

// 1 → 2 → 3, 4 → 3, 5는 3을 Soft로만 가리키고 6은 무관하다.
void BuildChain(LoaderScene& scene) noexcept {
    for (uint64 id = 1; id <= 6; ++id) {
        scene.Add(id);
    }

    scene.Hard(1, 2);
    scene.Hard(2, 3);
    scene.Hard(4, 3);
    scene.Soft(5, 3);
}

// 1 ↔ 2.
void BuildCycle(LoaderScene& scene) noexcept {
    scene.Add(1);
    scene.Add(2);
    scene.Hard(1, 2);
    scene.Hard(2, 1);
}

// 마름모: 1 → 2 → 4, 1 → 3 → 4.
void BuildDiamond(LoaderScene& scene) noexcept {
    for (uint64 id = 1; id <= 4; ++id) {
        scene.Add(id);
    }

    scene.Hard(1, 2);
    scene.Hard(1, 3);
    scene.Hard(2, 4);
    scene.Hard(3, 4);
}

// 순환 1 → 3 → 4 → 1과, 1이 쓰는 2다.
void BuildCycleWithTarget(LoaderScene& scene) noexcept {
    for (uint64 id = 1; id <= 4; ++id) {
        scene.Add(id);
    }

    scene.Hard(1, 2);
    scene.Hard(1, 3);
    scene.Hard(3, 4);
    scene.Hard(4, 1);
}

// asset 아래 공개 전 객체를 만든 트랜잭션을 연다(그동안 Discard가 Busy다).
bool HoldPending(RefreshRig& refresh, UniquePtr<ConstructionContext>& transaction,
                 ObjectHandle asset) noexcept {
    ObjectRegistry& registry = refresh.rig.manager->Registry();
    auto made = UniquePtr<ConstructionContext>::TryMake(refresh.rig.env.allocator, registry,
                                                        registry.OwnerAccess());
    if (!made) {
        return false;
    }

    transaction = Move(made.Value());
    return transaction->Create<TestPart>(TestPartType(), asset, "Pending").IsOk();
}

struct RefreshNotices {
    explicit RefreshNotices(Allocator& allocator) noexcept : assets(allocator) {
    }

    AssetManager* manager = nullptr;
    Array<AssetId> assets;
    uint32 calls = 0;
    // 관찰자 안에서 다시 바꾼 결과다(재진입).
    bool refreshInside = false;
    ErrorCode inside = ErrorCode::None;
};

void RecordNotice(Span<const AssetId> assets, void* user) noexcept {
    auto& notices = *static_cast<RefreshNotices*>(user);
    ++notices.calls;
    for (const AssetId asset : assets) {
        (void)notices.assets.TryPushBack(asset);
    }

    if (notices.refreshInside) {
        notices.refreshInside = false;
        notices.inside = CodeOf(notices.manager->RefreshAssets(assets));
    }
}

} // namespace

// 기본: 바꾼 뒤에도 옛 lease는 옛 값이고 새 요청은 새 값이며 판 번호가 1 오른다. 옛 lease를 놓으면
// 옛 패키지만 Discard된다.
TEST(AssetManagerRefresh_OldLeaseKeepsOldVersion) {
    SavedVersion second;
    REQUIRE(second.Cook(BuildSingle, {1}, 2));
    AssetEnv env;
    REQUIRE(env.Ready());
    RefreshRig refresh(env);
    REQUIRE(refresh.Start(BuildSingle, {1}));
    AssetLease old = refresh.Load(1);
    REQUIRE(old.IsValid());
    CHECK(refresh.ValueOf(old) == 1 && refresh.Revision(1) == 0);

    REQUIRE(refresh.Save(second));
    REQUIRE(refresh.Refresh({1}));
    CHECK(refresh.rig.manager->PendingRefreshes() == 1);
    // Pump 전에는 아무것도 바뀌지 않는다.
    CHECK(refresh.Revision(1) == 0 && refresh.rig.IsLoaded(1));
    auto pumped = refresh.rig.manager->Pump();
    REQUIRE(pumped);
    CHECK(pumped.Value().supersededPackages == 1);
    CHECK(refresh.rig.manager->PendingRefreshes() == 0);
    CHECK(refresh.Revision(1) == 1 && !refresh.rig.IsLoaded(1));
    CHECK(refresh.ValueOf(old) == 1);
    auto resident = refresh.rig.manager->AcquireResidentLease(FixedId(1));
    CHECK(!resident && resident.Error() == ErrorCode::NotReady);

    AssetLease fresh = refresh.Load(1);
    REQUIRE(fresh.IsValid());
    CHECK(refresh.ValueOf(fresh) == ValueAt(2, 1) && refresh.ValueOf(old) == 1);
    CHECK(fresh.Object() != old.Object());
    CHECK(refresh.CountPackages().packages == 2 && refresh.CountPackages().superseded == 1);

    old = AssetLease();
    REQUIRE(refresh.rig.Settle());
    CHECK(refresh.CountPackages().packages == 1 && refresh.CountPackages().superseded == 0);
    CHECK(refresh.rig.discarded == 1 && refresh.rig.released == 1);
    CHECK(refresh.rig.IsLoaded(1) && refresh.ValueOf(fresh) == ValueAt(2, 1));
    CHECK(refresh.Revision(1) == 1);
}

// 전이: 3을 바꾸면 그것을 Hard로 가리키는 1·2·4도 지난 판이 되고, 새 1은 새 2를, 새 2는 새 3을
// 가리킨다. Soft로만 가리키는 5와 무관한 6은 그대로다.
TEST(AssetManagerRefresh_HardReferrersFollow) {
    SavedVersion second;
    REQUIRE(second.Cook(BuildChain, {3}, 2));
    AssetEnv env;
    REQUIRE(env.Ready());
    RefreshRig refresh(env);
    REQUIRE(refresh.Start(BuildChain, {1, 2, 3, 4, 5, 6}));
    AssetLease one = refresh.Load(1);
    AssetLease four = refresh.Load(4);
    AssetLease five = refresh.Load(5);
    AssetLease six = refresh.Load(6);
    REQUIRE(one.IsValid() && four.IsValid() && five.IsValid() && six.IsValid());

    REQUIRE(refresh.Save(second));
    REQUIRE(refresh.Refresh({3}));
    auto pumped = refresh.rig.manager->Pump();
    REQUIRE(pumped);
    CHECK(pumped.Value().supersededPackages == 4);
    for (const uint64 id : {1, 2, 3, 4}) {
        CHECK(refresh.Revision(id) == 1);
        CHECK(!refresh.rig.IsLoaded(id));
    }

    CHECK(refresh.Revision(5) == 0 && refresh.Revision(6) == 0);
    CHECK(refresh.rig.IsLoaded(5) && refresh.rig.IsLoaded(6));

    AssetLease freshTwo = refresh.Load(2);
    AssetLease freshOne = refresh.Load(1);
    AssetLease freshFour = refresh.Load(4);
    REQUIRE(freshTwo.IsValid() && freshOne.IsValid() && freshFour.IsValid());
    CHECK(refresh.HardValueOf(freshTwo) == ValueAt(2, 3));
    CHECK(refresh.HardValueOf(freshFour) == ValueAt(2, 3));
    CHECK(refresh.HardValueOf(four) == 3);
    (void)refresh.rig.manager->With(freshOne, [&](ObjectHandle object) noexcept {
        const TestAsset* asset = Pointer<TestAsset>(refresh.rig.manager->Registry(), object);
        CHECK(asset != nullptr && asset->hardList.Size() == 1 &&
              asset->hardList[0] == freshTwo.Object());
    });

    CHECK(refresh.preparer.heldCount == 4);
    one = AssetLease();
    four = AssetLease();
    REQUIRE(refresh.Drain());
    CHECK(refresh.preparer.heldCount == 0 && refresh.preparer.contractViolations == 0);
    CHECK(refresh.CountPackages().superseded == 0);
    CHECK(refresh.CountPackages().packages == 6);
    CHECK(refresh.HardValueOf(freshTwo) == ValueAt(2, 3));
}

// 순환 단위는 한쪽만 바꿔도 함께 지난 판이 되고, 새 순환도 새것끼리 가리킨다.
TEST(AssetManagerRefresh_CycleMovesTogether) {
    SavedVersion second;
    REQUIRE(second.Cook(BuildCycle, {1, 2}, 2));
    AssetEnv env;
    REQUIRE(env.Ready());
    RefreshRig refresh(env);
    REQUIRE(refresh.Start(BuildCycle, {1, 2}));
    AssetLease old = refresh.Load(1);
    REQUIRE(old.IsValid());
    REQUIRE(refresh.Save(second));
    REQUIRE(refresh.Refresh({1}));
    REQUIRE(refresh.rig.Pump());
    CHECK(refresh.Revision(1) == 1 && refresh.Revision(2) == 1);
    AssetLease fresh = refresh.Load(2);
    REQUIRE(fresh.IsValid());
    CHECK(refresh.HardValueOf(fresh) == ValueAt(2, 1) && refresh.HardValueOf(old) == 2);
    CHECK(refresh.CountPackages().packages == 4 && refresh.CountPackages().superseded == 2);
    old = AssetLease();
    REQUIRE(refresh.rig.Settle());
    CHECK(refresh.CountPackages().packages == 2 && refresh.CountPackages().superseded == 0);
    CHECK(refresh.HardValueOf(fresh) == ValueAt(2, 1));
}

// 지난 판과 새 판을 런타임 참조로 서로 물려 순환을 만들어도 단위로 합쳐져 함께 내려간다(새지 않고
// 새 판의 표 칸도 비운다). 다음 요청은 다시 로드한다.
TEST(AssetManagerRefresh_MixedCycleReleases) {
    SavedVersion second;
    REQUIRE(second.Cook(BuildSingle, {1}, 2));
    AssetEnv env;
    REQUIRE(env.Ready());
    RefreshRig refresh(env);
    REQUIRE(refresh.Start(BuildSingle, {1}));
    AssetLease old = refresh.Load(1);
    REQUIRE(old.IsValid());
    REQUIRE(refresh.Save(second));
    REQUIRE(refresh.Refresh({1}));
    REQUIRE(refresh.rig.Pump());
    AssetLease fresh = refresh.Load(1);
    REQUIRE(fresh.IsValid());
    REQUIRE(refresh.ValueOf(fresh) == ValueAt(2, 1));
    REQUIRE(refresh.SetHard(old.Object(), fresh.Object()));
    REQUIRE(refresh.SetHard(fresh.Object(), old.Object()));
    REQUIRE(refresh.rig.Pump());
    CHECK(refresh.rig.UnitCount() == 1);
    CHECK(refresh.CountPackages().packages == 2 && refresh.CountPackages().superseded == 1);

    old = AssetLease();
    REQUIRE(refresh.rig.Settle());
    CHECK(refresh.CountPackages().packages == 2);
    fresh = AssetLease();
    REQUIRE(refresh.rig.Settle());
    CHECK(refresh.rig.UnitCount() == 0 && !refresh.rig.IsLoaded(1));
    AssetLease again = refresh.Load(1);
    REQUIRE(again.IsValid());
    CHECK(refresh.ValueOf(again) == ValueAt(2, 1));
}

// 상주 에셋이 아닌 소유자(World 패키지 등)의 간선은 넘지 않는다. 그 간선은 지난 판을 계속 붙든다.
TEST(AssetManagerRefresh_OutsideOwnerKeepsOldVersion) {
    SavedVersion second;
    REQUIRE(second.Cook(BuildSingle, {1}, 2));
    AssetEnv env;
    REQUIRE(env.Ready());
    RefreshRig refresh(env);
    REQUIRE(refresh.Start(BuildSingle, {1}));
    AssetLease old = refresh.Load(1);
    REQUIRE(old.IsValid());
    {
        ObjectRegistry& registry = refresh.rig.manager->Registry();
        auto outside = NewPackage(registry, registry.OwnerAccess(), FixedId(900));
        REQUIRE(outside);
        const ObjectHandle owner =
            Make<TestAsset>(registry, TestAssetType(), outside.Value().Handle(), "");
        REQUIRE(!owner.IsNull());
        REQUIRE(refresh.SetHard(owner, old.Object()));
        REQUIRE(refresh.Save(second));
        REQUIRE(refresh.Refresh({1}));
        auto pumped = refresh.rig.manager->Pump();
        REQUIRE(pumped);
        CHECK(pumped.Value().supersededPackages == 1);
        old = AssetLease();
        REQUIRE(refresh.rig.Settle());
        CHECK(refresh.CountPackages().superseded == 1);
        REQUIRE(refresh.SetHard(owner, ObjectHandle{}));
    }

    REQUIRE(refresh.rig.Settle());
    CHECK(refresh.rig.UnitCount() == 0);
}

// 로드 중인 id는 그 로드를 취소하지 않고, 공개된 Pump에서 바꾼다: 티켓은 옛 판을 받고 다음 요청은
// 새 판이다.
TEST(AssetManagerRefresh_LoadingWaitsForPublish) {
    SavedVersion second;
    REQUIRE(second.Cook(BuildSingle, {1}, 2));
    AssetEnv env;
    REQUIRE(env.Ready());
    RefreshRig refresh(env);
    REQUIRE(refresh.Start(BuildSingle, {1}));
    refresh.rig.io.hold = true;
    ReadyRecord ready(env.allocator);
    LoadTicket ticket = refresh.Watch(1, ready);
    REQUIRE(ticket.IsValid());
    REQUIRE(refresh.rig.Pump());
    REQUIRE(refresh.rig.manager->Loader().EntryReplaceState(FixedId(1)) ==
            AssetEntryReplaceState::Held);
    REQUIRE(refresh.Save(second));
    REQUIRE(refresh.Refresh({1}));
    REQUIRE(refresh.rig.Pump());
    CHECK(refresh.rig.manager->PendingRefreshes() == 1 && refresh.Revision(1) == 0);

    refresh.rig.io.hold = false;
    REQUIRE(refresh.rig.Settle());
    REQUIRE(ready.calls == 1 && ready.leases.Size() == 1);
    CHECK(refresh.ValueOf(ready.leases[0]) == 1);
    CHECK(refresh.rig.manager->PendingRefreshes() == 0 && refresh.Revision(1) == 1);
    AssetLease fresh = refresh.Load(1);
    REQUIRE(fresh.IsValid());
    CHECK(refresh.ValueOf(fresh) == ValueAt(2, 1));
}

// 로드 중인 2가 상주한 3을 쓰는 동안(로더 보유)은 3을 바꾸지 않는다. 2가 공개된 Pump에 둘을 한
// 번에 바꾼다 — 새 2가 옛 3을 가리킨 채 남지 않는다.
TEST(AssetManagerRefresh_LoaderHoldDefersWholeSet) {
    SavedVersion second;
    REQUIRE(second.Cook(BuildChain, {3}, 2));
    AssetEnv env;
    REQUIRE(env.Ready());
    RefreshRig refresh(env);
    REQUIRE(refresh.Start(BuildChain, {1, 2, 3, 4, 5, 6}));
    AssetLease three = refresh.Load(3);
    AssetLease four = refresh.Load(4);
    REQUIRE(three.IsValid() && four.IsValid());
    refresh.rig.io.hold = true;
    ReadyRecord two(env.allocator);
    LoadTicket ticket = refresh.Watch(2, two);
    REQUIRE(ticket.IsValid());
    REQUIRE(refresh.rig.Pump());
    REQUIRE(refresh.Save(second));
    REQUIRE(refresh.Refresh({3}));
    REQUIRE(refresh.rig.Pump());
    CHECK(refresh.Revision(3) == 0 && refresh.Revision(4) == 0);
    CHECK(refresh.rig.manager->PendingRefreshes() == 1);

    refresh.rig.io.hold = false;
    REQUIRE(refresh.rig.Settle());
    REQUIRE(two.leases.Size() == 1);
    CHECK(refresh.HardValueOf(two.leases[0]) == 3);
    CHECK(refresh.Revision(2) == 1 && refresh.Revision(3) == 1 && refresh.Revision(4) == 1);
    CHECK(refresh.rig.manager->PendingRefreshes() == 0);
    AssetLease fresh = refresh.Load(2);
    REQUIRE(fresh.IsValid());
    CHECK(refresh.HardValueOf(fresh) == ValueAt(2, 3));
}

// 저장 전에 시작한 준비가 옛 내용을 쿠킹 중이면, 그것이 상주한 뒤에 바꾼다.
TEST(AssetManagerRefresh_EarlierPreparationIsReplaced) {
    SavedVersion second;
    REQUIRE(second.Cook(BuildSingle, {1}, 2));
    AssetEnv env;
    REQUIRE(env.Ready());
    RefreshRig refresh(env);
    REQUIRE(refresh.Start(BuildSingle, {1}));
    refresh.preparer.autoCook = false;
    ReadyRecord ready(env.allocator);
    LoadTicket ticket = refresh.Watch(1, ready);
    REQUIRE(ticket.IsValid());
    // 준비자 장면은 첫 판 그대로다 — 저장 전에 읽은 내용을 쿠킹하는 중이다.
    REQUIRE(refresh.Refresh({1}));
    REQUIRE(refresh.rig.Settle());
    CHECK(ready.calls == 0);
    CHECK(refresh.rig.manager->PendingRefreshes() == 1 && refresh.Revision(1) == 0);

    REQUIRE(refresh.preparer.Cook(1));
    for (uint32 round = 0; round < 4; ++round) {
        REQUIRE(refresh.rig.Settle());
    }

    REQUIRE(ready.leases.Size() == 1);
    CHECK(refresh.ValueOf(ready.leases[0]) == 1);
    CHECK(refresh.rig.manager->PendingRefreshes() == 0 && refresh.Revision(1) == 1);
    refresh.preparer.autoCook = true;
    REQUIRE(refresh.Save(second));
    AssetLease fresh = refresh.Load(1);
    REQUIRE(fresh.IsValid());
    CHECK(refresh.ValueOf(fresh) == ValueAt(2, 1));
}

// 상주한 판을 바꾼 뒤에도 먼저 시작한 준비가 남아 있으면 지켜보다가, 그것이 되돌린 옛 판을 한 번
// 더 바꾼다. 바꾼 뒤에 시작한 준비는 기다리지 않는다.
TEST(AssetManagerRefresh_EarlierPreparationCannotRestoreOldVersion) {
    SavedVersion second;
    REQUIRE(second.Cook(BuildChain, {3}, 2));
    AssetEnv env;
    REQUIRE(env.Ready());
    RefreshRig refresh(env);
    REQUIRE(refresh.Start(BuildChain, {1, 2, 3, 4, 5, 6}));
    AssetLease three = refresh.Load(3);
    REQUIRE(three.IsValid());
    refresh.preparer.autoCook = false;
    ReadyRecord two(env.allocator);
    LoadTicket ticket = refresh.Watch(2, two);
    REQUIRE(ticket.IsValid());
    REQUIRE(refresh.Refresh({3}));
    REQUIRE(refresh.rig.Pump());
    CHECK(refresh.Revision(3) == 1);
    CHECK(refresh.rig.manager->PendingRefreshes() == 1);

    // 2의 준비가 옛 3까지 넘겨 상주시킨다.
    REQUIRE(refresh.preparer.Cook(2));
    for (uint32 round = 0; round < 4; ++round) {
        REQUIRE(refresh.rig.Settle());
    }

    REQUIRE(two.leases.Size() == 1);
    CHECK(refresh.HardValueOf(two.leases[0]) == 3);
    CHECK(refresh.Revision(3) == 2 && refresh.Revision(2) == 1);
    CHECK(refresh.rig.manager->PendingRefreshes() == 0);

    // 바꾼 뒤에 시작한 준비가 있어도 목록은 비운다.
    ReadyRecord six(env.allocator);
    REQUIRE(refresh.Refresh({3}));
    LoadTicket later = refresh.Watch(6, six);
    REQUIRE(later.IsValid());
    REQUIRE(refresh.rig.Pump());
    CHECK(refresh.rig.manager->PendingRefreshes() == 0);
    REQUIRE(refresh.preparer.Cook(6));
    REQUIRE(refresh.rig.Settle());
}

// 상주도 로드 중도 아닌 id·모르는 id는 무시하고, 같은 id를 여러 번 적어도 한 번만 바꾼다.
TEST(AssetManagerRefresh_UnloadedUnknownAndDuplicateIds) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RefreshRig refresh(env);
    REQUIRE(refresh.Start(BuildChain, {1, 2, 3, 4, 5, 6}));
    REQUIRE(refresh.Refresh({1, 5, 777}));
    CHECK(refresh.rig.manager->PendingRefreshes() == 3);
    REQUIRE(refresh.rig.Pump());
    CHECK(refresh.rig.manager->PendingRefreshes() == 0);
    CHECK(refresh.Revision(1) == 0 && refresh.Revision(777) == 0);
    REQUIRE(refresh.Refresh({}));

    AssetLease six = refresh.Load(6);
    REQUIRE(six.IsValid());
    REQUIRE(refresh.Refresh({6, 6}));
    REQUIRE(refresh.Refresh({6}));
    CHECK(refresh.rig.manager->PendingRefreshes() == 1);
    REQUIRE(refresh.rig.Pump());
    CHECK(refresh.Revision(6) == 1);
}

// 마름모의 끝을 바꾸면 넷이 한 번씩 지난 판이 되고, 새 1에서 두 길로 간 4가 같은 새것이다.
TEST(AssetManagerRefresh_DiamondMovesOnce) {
    SavedVersion second;
    REQUIRE(second.Cook(BuildDiamond, {4}, 2));
    AssetEnv env;
    REQUIRE(env.Ready());
    RefreshRig refresh(env);
    REQUIRE(refresh.Start(BuildDiamond, {1, 2, 3, 4}));
    AssetLease old = refresh.Load(1);
    REQUIRE(old.IsValid());
    REQUIRE(refresh.Save(second));
    REQUIRE(refresh.Refresh({4}));
    auto pumped = refresh.rig.manager->Pump();
    REQUIRE(pumped);
    CHECK(pumped.Value().supersededPackages == 4);
    for (const uint64 id : {1, 2, 3, 4}) {
        CHECK(refresh.Revision(id) == 1);
    }

    AssetLease fresh = refresh.Load(1);
    AssetLease left = refresh.Load(2);
    AssetLease right = refresh.Load(3);
    REQUIRE(fresh.IsValid() && left.IsValid() && right.IsValid());
    CHECK(refresh.HardValueOf(left) == ValueAt(2, 4));
    CHECK(refresh.HardValueOf(right) == ValueAt(2, 4));
    CHECK(refresh.CountPackages().packages == 8);
    old = AssetLease();
    REQUIRE(refresh.Drain());
    CHECK(refresh.CountPackages().packages == 4 && refresh.CountPackages().superseded == 0);
}

// 공개됐지만 PostLoad가 남아 아직 넘겨받지 않은 1이 2를 가리키면 2를 바꾸지 않고 기다린다. 넘겨받은
// Pump에 함께 바꾼다 — 1이 옛 2를 가리킨 채 지금 판으로 남지 않는다.
TEST(AssetManagerRefresh_UningestedOwnerDefersSet) {
    SavedVersion second;
    REQUIRE(second.Cook(BuildCycleWithTarget, {2}, 2));
    AssetEnv env;
    REQUIRE(env.Ready());
    RefreshRig refresh(env);
    RecordingPostLoad postLoad(env.allocator);
    refresh.rig.config.loader.postLoad = &postLoad;
    REQUIRE(refresh.Start(BuildCycleWithTarget, {1, 2, 3, 4}));
    AssetLease two = refresh.Load(2);
    REQUIRE(two.IsValid());

    // PostLoad를 Pump마다 하나씩 하므로 순환 {1, 3, 4}는 공개된 뒤 세 번째 Pump에 넘어온다.
    AssetManagerPumpBudget slow;
    slow.loader.maxPostLoads = 1;
    ReadyRecord one(env.allocator);
    LoadTicket ticket = refresh.Watch(1, one);
    REQUIRE(ticket.IsValid());
    constexpr uint32 PumpLimit = 64;
    bool isPublished = false;
    for (uint32 round = 0; round < PumpLimit && !isPublished; ++round) {
        refresh.rig.io.Complete();
        refresh.rig.worker.RunAll();
        REQUIRE(refresh.rig.Pump(slow));
        isPublished = refresh.rig.IsLoaded(1);
    }

    REQUIRE(isPublished && !refresh.rig.UnitOf(1).found);
    REQUIRE(refresh.Save(second));
    REQUIRE(refresh.Refresh({2}));
    REQUIRE(refresh.rig.Pump(slow));
    CHECK(!refresh.rig.UnitOf(1).found);
    CHECK(refresh.rig.manager->PendingRefreshes() == 1 && refresh.Revision(2) == 0);
    REQUIRE(refresh.rig.Settle());
    CHECK(refresh.rig.manager->PendingRefreshes() == 0);
    CHECK(refresh.Revision(1) == 1 && refresh.Revision(2) == 1 && refresh.Revision(4) == 1);
    REQUIRE(one.leases.Size() == 1);
    CHECK(refresh.HardValueOf(one.leases[0]) == 2);
    AssetLease fresh = refresh.Load(1);
    REQUIRE(fresh.IsValid());
    CHECK(refresh.HardValueOf(fresh) == ValueAt(2, 2));
}

// 로드·넘겨받기·바꾸기가 이어지는 여러 Pump의 어느 할당이 실패해도 마지막에는 새 판만 받는다(넘겨
// 받기가 미뤄진 소유자가 옛 판을 가리킨 채 남지 않는다).
TEST(AssetManagerRefresh_AllocationFailuresWhileLoading) {
    constexpr uint64 AttemptLimit = 2000;
    constexpr uint32 Rounds = 4;
    SavedVersion second;
    REQUIRE(second.Cook(BuildChain, {3}, 2));
    bool reachedEnd = false;
    for (uint64 attempt = 1; attempt <= AttemptLimit && !reachedEnd; ++attempt) {
        AssetEnv env;
        REQUIRE(env.Ready());
        test::NFailAllocator failing(env.allocator);
        RefreshRig refresh(env);
        REQUIRE(refresh.Start(BuildChain, {1, 2, 3, 4, 5, 6}, &failing));
        AssetLease three = refresh.Load(3);
        LoadTicket ticket = refresh.rig.Request(1);
        REQUIRE(three.IsValid() && ticket.IsValid());
        REQUIRE(refresh.rig.Pump());
        REQUIRE(refresh.Save(second));
        REQUIRE(refresh.Refresh({3}));

        failing.FailOnAttempt(attempt);
        for (uint32 round = 0; round < Rounds; ++round) {
            refresh.rig.io.Complete();
            refresh.rig.worker.RunAll();
            (void)refresh.rig.manager->Pump();
        }

        reachedEnd = failing.Attempts() < attempt;
        failing.DisableFailure();
        ticket = LoadTicket();
        REQUIRE(refresh.Drain());
        CHECK(refresh.rig.manager->PendingRefreshes() == 0);
        AssetLease one = refresh.Load(1);
        AssetLease two = refresh.Load(2);
        REQUIRE(one.IsValid() && two.IsValid());
        CHECK(refresh.HardValueOf(two) == ValueAt(2, 3) && refresh.HardValueOf(one) == 2);
        one = AssetLease();
        two = AssetLease();
        three = AssetLease();
        REQUIRE(refresh.Drain());
        CHECK(refresh.rig.UnitCount() == 0 && refresh.preparer.heldCount == 0);
    }

    CHECK(reachedEnd);
}

// 준비 callback 안에서 바꾸면 다음 Pump가 한다. 같은 Pump에 받은 lease는 옛 판이다.
TEST(AssetManagerRefresh_InsideReadyCallback) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RefreshRig refresh(env);
    REQUIRE(refresh.Start(BuildSingle, {1}));
    struct Inside {
        AssetManager* manager = nullptr;
        ErrorCode error = ErrorCode::InvalidArgument;
        AssetLease lease;
    };

    Inside inside;
    inside.manager = refresh.rig.manager.Get();
    LoadTicket ticket = refresh.rig.Request(1);
    REQUIRE(ticket.IsValid());
    auto callback = AssetReadyCallback::TryCreate(
        env.allocator, [&inside](Result<AssetLease> lease, const AssetDiagnostic&) noexcept {
            const AssetId assets[] = {FixedId(1)};
            inside.error = CodeOf(inside.manager->RefreshAssets(assets));
            if (lease) {
                inside.lease = Move(lease.Value());
            }
        });
    REQUIRE(callback);
    REQUIRE(refresh.rig.manager->OnReady(ticket, TaskLane::Game, Move(callback.Value())));
    constexpr uint32 PumpLimit = 64;
    for (uint32 round = 0; round < PumpLimit && !inside.lease.IsValid(); ++round) {
        refresh.rig.io.Complete();
        refresh.rig.worker.RunAll();
        REQUIRE(refresh.rig.Pump());
    }

    REQUIRE(inside.lease.IsValid());
    CHECK(inside.error == ErrorCode::None);
    CHECK(refresh.rig.manager->PendingRefreshes() == 1 && refresh.Revision(1) == 0);
    REQUIRE(refresh.rig.Pump());
    CHECK(refresh.rig.manager->PendingRefreshes() == 0 && refresh.Revision(1) == 1);
    CHECK(refresh.ValueOf(inside.lease) == 1);
    inside.lease = AssetLease();
}

// Discard가 Busy라 Closing에 남은 단위도 바뀐다: 되살아나지 않고, 새 요청은 새 판이다.
TEST(AssetManagerRefresh_BusyClosingUnit) {
    SavedVersion second;
    REQUIRE(second.Cook(BuildSingle, {1}, 2));
    AssetEnv env;
    REQUIRE(env.Ready());
    RefreshRig refresh(env);
    REQUIRE(refresh.Start(BuildSingle, {1}));
    UniquePtr<ConstructionContext> pending;
    {
        AssetLease old = refresh.Load(1);
        REQUIRE(old.IsValid());
        REQUIRE(HoldPending(refresh, pending, old.Object()));
    }

    REQUIRE(refresh.rig.Pump());
    REQUIRE(refresh.rig.UnitOf(1).info.state == ResidentUnitState::Closing);
    REQUIRE(refresh.Save(second));
    REQUIRE(refresh.Refresh({1}));
    REQUIRE(refresh.rig.Pump());
    CHECK(refresh.Revision(1) == 1 && !refresh.rig.IsLoaded(1));
    CHECK(refresh.CountPackages().superseded == 1);
    AssetLease fresh = refresh.Load(1);
    REQUIRE(fresh.IsValid());
    CHECK(refresh.ValueOf(fresh) == ValueAt(2, 1));
    CHECK(refresh.CountPackages().packages == 2);
    pending.Reset();
    REQUIRE(refresh.Drain());
    CHECK(refresh.CountPackages().packages == 1 && refresh.CountPackages().superseded == 0);
    CHECK(refresh.ValueOf(fresh) == ValueAt(2, 1));
}

// 옛 판과 지금 판이 섞인 단위를 Discard 예산 1로 여러 Pump에 걸쳐 내려도, 그사이 요청은 새로
// 로드한 판을 받고 옛 단위는 끝까지 내려간다.
TEST(AssetManagerRefresh_MixedUnitDiscardsAcrossPumps) {
    SavedVersion second;
    REQUIRE(second.Cook(BuildCycle, {1, 2}, 2));
    AssetEnv env;
    REQUIRE(env.Ready());
    RefreshRig refresh(env);
    REQUIRE(refresh.Start(BuildCycle, {1, 2}));
    AssetLease old = refresh.Load(1);
    REQUIRE(old.IsValid());
    REQUIRE(refresh.Save(second));
    REQUIRE(refresh.Refresh({1}));
    REQUIRE(refresh.rig.Pump());
    AssetLease fresh = refresh.Load(1);
    REQUIRE(fresh.IsValid());
    REQUIRE(refresh.SetHard(old.Object(), fresh.Object()));
    REQUIRE(refresh.SetHard(fresh.Object(), old.Object()));
    REQUIRE(refresh.rig.Pump());
    REQUIRE(refresh.rig.UnitCount() == 1 && refresh.CountPackages().packages == 4);

    old = AssetLease();
    fresh = AssetLease();
    AssetManagerPumpBudget one;
    one.maxDiscards = 1;
    refresh.rig.discarded = 0;
    REQUIRE(refresh.rig.Pump(one));
    CHECK(refresh.rig.discarded == 1);
    CHECK(!refresh.rig.IsLoaded(1) && !refresh.rig.IsLoaded(2));
    AssetLease again = refresh.Load(2);
    REQUIRE(again.IsValid());
    CHECK(refresh.ValueOf(again) == ValueAt(2, 2));
    REQUIRE(refresh.Drain());
    CHECK(refresh.rig.discarded == 4 && refresh.CountPackages().packages == 2);
    CHECK(refresh.CountPackages().superseded == 0 && refresh.preparer.heldCount == 0);
}

// 대표와 bundle 구성원을 묶은 티켓은 요청이 끝난 판을 준다. 바꾼 뒤 다시 묶으면 새 판이다. 보류
// 명령이 받는 lease도 그 명령이 기다린 판이다.
TEST(AssetManagerRefresh_PrimaryAndDeferredKeepTheirVersion) {
    SavedVersion second;
    REQUIRE(second.Cook(BuildChain, {3, 6}, 2));
    AssetEnv env;
    REQUIRE(env.Ready());
    RefreshRig refresh(env);
    REQUIRE(refresh.Start(BuildChain, {1, 2, 3, 4, 5, 6}));
    refresh.preparer.primary = 2;
    refresh.preparer.bundleCount = 1;
    refresh.preparer.bundles[0].name = "Extra";
    refresh.preparer.bundles[0].members[0] = 6;
    refresh.preparer.bundles[0].count = 1;
    const StringView bundles[] = {"Extra"};
    auto first = refresh.rig.manager->LoadPrimaryAsset(FixedId(2), bundles);
    REQUIRE(first);
    REQUIRE(refresh.rig.Settle());
    REQUIRE(refresh.Save(second));
    REQUIRE(refresh.Refresh({3, 6}));
    REQUIRE(refresh.rig.Pump());
    CHECK(refresh.CountPackages().superseded == 3);
    auto again = refresh.rig.manager->LoadPrimaryAsset(FixedId(2), bundles);
    REQUIRE(again);
    REQUIRE(refresh.rig.Settle());
    CHECK(refresh.CountPackages().packages == 6 && refresh.CountPackages().superseded == 3);
    first.Value() = PrimaryAssetTicket();
    REQUIRE(refresh.Drain());
    CHECK(refresh.CountPackages().packages == 3 && refresh.CountPackages().superseded == 0);

    // 보류 명령: 끝난 Pump에 바꾸기가 앞서도(5a) 명령은 자기가 기다린 판을 받는다.
    int32 value = 0;
    auto run =
        DeferredRun::TryCreate(env.allocator, [&refresh, &value](const AssetLease& lease) noexcept {
            value = refresh.ValueOf(lease);
        });
    auto fail =
        DeferredFail::TryCreate(env.allocator, [](ErrorCode, const AssetDiagnostic&) noexcept {});
    REQUIRE(run && fail);
    auto command = refresh.rig.manager->RunWhenReady(FixedId(6), NotReadyPolicy::Defer, nullptr,
                                                     Move(run.Value()), Move(fail.Value()));
    REQUIRE(command);
    REQUIRE(refresh.Refresh({6}));
    REQUIRE(refresh.rig.Settle());
    CHECK(value == ValueAt(2, 6));
    CHECK(refresh.Revision(6) == 2);
}

// 준비자가 지난 판의 부속을 붙들지 못하면 아무것도 바꾸지 않고 다음 Pump에 다시 한다.
TEST(AssetManagerRefresh_HoldFailureDefersSet) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RefreshRig refresh(env);
    REQUIRE(refresh.Start(BuildChain, {1, 2, 3, 4, 5, 6}));
    AssetLease one = refresh.Load(1);
    REQUIRE(one.IsValid());
    refresh.preparer.failHold = ErrorCode::OutOfMemory;
    REQUIRE(refresh.Refresh({3}));
    REQUIRE(refresh.rig.Pump());
    CHECK(refresh.Revision(3) == 0 && refresh.rig.IsLoaded(3) && refresh.preparer.heldCount == 0);
    CHECK(refresh.rig.manager->PendingRefreshes() == 1);
    refresh.preparer.failHold = ErrorCode::None;
    REQUIRE(refresh.rig.Pump());
    CHECK(refresh.Revision(3) == 1 && refresh.preparer.heldCount == 3);
    CHECK(refresh.rig.manager->PendingRefreshes() == 0);
    one = AssetLease();
    REQUIRE(refresh.Drain());
    CHECK(refresh.preparer.heldCount == 0 && refresh.preparer.contractViolations == 0);
}

// 함께 바뀌는 id를 어느 순서로 적어도 각 id는 한 번만 바뀐다. 먼저 시작한 준비가 있으면 그사이 새로
// 로드한 판을 두었다가 그 준비가 끝난 뒤 한 번만 더 바꾼다.
TEST(AssetManagerRefresh_ChangesOncePerSet) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RefreshRig refresh(env);
    REQUIRE(refresh.Start(BuildChain, {1, 2, 3, 4, 5, 6}));
    AssetLease two = refresh.Load(2);
    REQUIRE(two.IsValid());
    REQUIRE(refresh.Refresh({2, 3}));
    REQUIRE(refresh.rig.Pump());
    CHECK(refresh.Revision(2) == 1 && refresh.Revision(3) == 1);
    two = refresh.Load(2);
    REQUIRE(two.IsValid());
    REQUIRE(refresh.Refresh({3, 2}));
    REQUIRE(refresh.rig.Pump());
    CHECK(refresh.Revision(2) == 2 && refresh.Revision(3) == 2);
    CHECK(refresh.rig.manager->PendingRefreshes() == 0);

    // 6의 준비가 붙잡힌 동안 3을 바꾼다. 3은 상주하지 않는다.
    two = AssetLease();
    REQUIRE(refresh.Drain());
    refresh.preparer.autoCook = false;
    LoadTicket earlier = refresh.rig.Request(6);
    REQUIRE(earlier.IsValid());
    REQUIRE(refresh.Refresh({3}));
    REQUIRE(refresh.rig.Pump());
    CHECK(refresh.rig.manager->PendingRefreshes() == 1);
    LoadTicket later = refresh.rig.Request(3);
    REQUIRE(later.IsValid());
    REQUIRE(refresh.preparer.Cook(3));
    REQUIRE(refresh.rig.Settle());
    REQUIRE(refresh.rig.Settle());
    CHECK(refresh.rig.IsLoaded(3) && refresh.Revision(3) == 2);
    CHECK(refresh.rig.manager->PendingRefreshes() == 1);
    REQUIRE(refresh.preparer.Cook(6));
    REQUIRE(refresh.rig.Settle());
    REQUIRE(refresh.rig.Settle());
    CHECK(refresh.Revision(3) == 3);
    CHECK(refresh.rig.manager->PendingRefreshes() == 0);
}

// 세 판이 함께 있어도 lease마다 자기 판을 읽고, 놓는 순서와 상관없이 그 판만 내려간다.
TEST(AssetManagerRefresh_ThreeVersionsTogether) {
    SavedVersion second;
    SavedVersion third;
    REQUIRE(second.Cook(BuildSingle, {1}, 2) && third.Cook(BuildSingle, {1}, 3));
    AssetEnv env;
    REQUIRE(env.Ready());
    RefreshRig refresh(env);
    REQUIRE(refresh.Start(BuildSingle, {1}));
    AssetLease first = refresh.Load(1);
    REQUIRE(refresh.Save(second));
    REQUIRE(refresh.Refresh({1}));
    REQUIRE(refresh.rig.Pump());
    AssetLease middle = refresh.Load(1);
    REQUIRE(refresh.Save(third));
    REQUIRE(refresh.Refresh({1}));
    REQUIRE(refresh.rig.Pump());
    AssetLease last = refresh.Load(1);
    REQUIRE(first.IsValid() && middle.IsValid() && last.IsValid());
    CHECK(refresh.ValueOf(first) == 1 && refresh.ValueOf(middle) == ValueAt(2, 1) &&
          refresh.ValueOf(last) == ValueAt(3, 1));
    CHECK(refresh.Revision(1) == 2);
    CHECK(refresh.CountPackages().superseded == 2);
    middle = AssetLease();
    REQUIRE(refresh.rig.Settle());
    CHECK(refresh.CountPackages().superseded == 1);
    CHECK(refresh.ValueOf(first) == 1 && refresh.ValueOf(last) == ValueAt(3, 1));
    first = AssetLease();
    REQUIRE(refresh.rig.Settle());
    CHECK(refresh.CountPackages().packages == 1);
    CHECK(refresh.rig.IsLoaded(1) && refresh.ValueOf(last) == ValueAt(3, 1));
}

// 마지막 lease를 놓은 프레임에 바꾸면 지난 판이 된 뒤 바로 Discard된다. Discard를 시작한
// 단위(예산에 걸려 남은 것)는 이미 내려가는 중이라 바꿀 것이 없다.
TEST(AssetManagerRefresh_ReleasedAndDiscardingUnits) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RefreshRig refresh(env);
    REQUIRE(refresh.Start(BuildCycle, {1, 2}));
    AssetLease lease = refresh.Load(1);
    REQUIRE(lease.IsValid());
    lease = AssetLease();
    REQUIRE(refresh.Refresh({1}));
    auto pumped = refresh.rig.manager->Pump();
    REQUIRE(pumped);
    CHECK(pumped.Value().supersededPackages == 2);
    CHECK(pumped.Value().discardedPackages == 2 && pumped.Value().releasedPackages == 2);
    CHECK(refresh.rig.UnitCount() == 0 && refresh.Revision(1) == 1);

    lease = refresh.Load(1);
    REQUIRE(lease.IsValid());
    lease = AssetLease();
    AssetManagerPumpBudget one;
    one.maxDiscards = 1;
    REQUIRE(refresh.rig.Pump(one));
    REQUIRE(refresh.rig.UnitCount() == 1);
    REQUIRE(refresh.Refresh({1, 2}));
    REQUIRE(refresh.rig.Pump());
    CHECK(refresh.Revision(1) == 1 && refresh.Revision(2) == 1);
    CHECK(refresh.rig.manager->PendingRefreshes() == 0);
    CHECK(refresh.rig.UnitCount() == 0);
}

// Discard 관찰자는 지난 판이 될 때 집합마다 한 번, 실제로 Discard할 때 단위마다 한 번 받는다.
// 관찰자 안에서 바꾸기를 부르면 다음 Pump가 한다.
TEST(AssetManagerRefresh_DiscardObserverHearsTwice) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RefreshRig refresh(env);
    REQUIRE(refresh.Start(BuildChain, {1, 2, 3, 4, 5, 6}));
    RefreshNotices notices(env.allocator);
    notices.manager = refresh.rig.manager.Get();
    auto observer = refresh.rig.manager->AddDiscardObserver(&RecordNotice, &notices);
    REQUIRE(observer);
    AssetLease two = refresh.Load(2);
    AssetLease six = refresh.Load(6);
    REQUIRE(two.IsValid() && six.IsValid());
    notices.refreshInside = true;
    REQUIRE(refresh.Refresh({3, 6}));
    REQUIRE(refresh.rig.Pump());
    CHECK(notices.calls == 2 && notices.assets.Size() == 3);
    CHECK(notices.inside == ErrorCode::None);
    CHECK(refresh.rig.manager->PendingRefreshes() == 2);
    REQUIRE(refresh.rig.Pump());
    // 새 판이 없으므로 바꿀 것이 없다.
    CHECK(refresh.rig.manager->PendingRefreshes() == 0 && refresh.Revision(3) == 1);

    notices.calls = 0;
    notices.assets.Clear();
    two = AssetLease();
    six = AssetLease();
    REQUIRE(refresh.Drain());
    CHECK(notices.assets.Size() == 3);
    CHECK(refresh.rig.UnitCount() == 0);
    REQUIRE(refresh.rig.manager->RemoveDiscardObserver(observer.Value()));
}

// 로드한 뒤 참조를 바꾸면 새 대상이 의존 목록 뒤에 붙는다. 옛 대상은 다른 것이 붙잡아 상주일 때만
// 남는다.
TEST(AssetManagerRefresh_DependenciesAfterAReferenceChange) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RefreshRig refresh(env);
    REQUIRE(refresh.Start(BuildChain, {1, 2, 3, 4, 5, 6}));
    const AssetLease two = refresh.Load(2);
    AssetLease three = refresh.Load(3);
    const AssetLease six = refresh.Load(6);
    REQUIRE(two.IsValid() && three.IsValid() && six.IsValid());
    REQUIRE(refresh.ReplaceHard(two.Object(), 0, six.Object()));
    REQUIRE(refresh.Drain());
    Array<AssetLease> direct(env.allocator);
    REQUIRE(refresh.rig.manager->AppendLoadedHardDependencies(two, direct));
    REQUIRE(direct.Size() == 2);
    CHECK(direct[0].Asset() == FixedId(3) && direct[1].Asset() == FixedId(6));

    direct.Clear();
    three = AssetLease();
    REQUIRE(refresh.Drain());
    CHECK(refresh.CountPackages().packages == 2);
    REQUIRE(refresh.rig.manager->AppendLoadedHardDependencies(two, direct));
    CHECK(direct.Size() == 1 && direct[0].Asset() == FixedId(6));
}

// 지난 판 lease의 의존 목록은 그 판이 실제로 가리키는 패키지이고, 새 판의 목록과 섞이지 않는다.
TEST(AssetManagerRefresh_DependenciesOfOldLease) {
    SavedVersion second;
    REQUIRE(second.Cook(BuildChain, {3}, 2));
    AssetEnv env;
    REQUIRE(env.Ready());
    RefreshRig refresh(env);
    REQUIRE(refresh.Start(BuildChain, {1, 2, 3, 4, 5, 6}));
    AssetLease old = refresh.Load(2);
    AssetLease alone = refresh.Load(6);
    REQUIRE(old.IsValid() && alone.IsValid());
    REQUIRE(refresh.Save(second));
    REQUIRE(refresh.Refresh({3, 6}));
    REQUIRE(refresh.rig.Pump());
    AssetLease fresh = refresh.Load(2);
    REQUIRE(fresh.IsValid());

    Array<AssetLease> oldTargets(env.allocator);
    Array<AssetLease> freshTargets(env.allocator);
    Array<AssetLease> none(env.allocator);
    REQUIRE(refresh.rig.manager->AppendLoadedHardDependencies(old, oldTargets));
    REQUIRE(refresh.rig.manager->AppendLoadedHardDependencies(fresh, freshTargets));
    REQUIRE(refresh.rig.manager->AppendLoadedHardDependencies(alone, none));
    REQUIRE(oldTargets.Size() == 1 && freshTargets.Size() == 1);
    CHECK(oldTargets[0].Asset() == FixedId(3) && freshTargets[0].Asset() == FixedId(3));
    CHECK(refresh.ValueOf(oldTargets[0]) == 3);
    CHECK(refresh.ValueOf(freshTargets[0]) == ValueAt(2, 3));
    CHECK(none.IsEmpty());
    // 지난 판의 lease를 복제해도 지난 판이다.
    auto copy = refresh.rig.manager->DuplicateLease(old);
    REQUIRE(copy);
    CHECK(refresh.HardValueOf(copy.Value()) == 3);
}

// 스트리밍 bulk는 lease가 쥔 판의 파일을 읽는다. 새 판의 bulk가 없어져도 지난 판은 열린다.
TEST(AssetManagerRefresh_StreamedBulkFollowsLease) {
    constexpr uint32 Bytes = 70000;
    constexpr uint8 SecondFill = 0x5a;
    SavedVersion second;
    SavedVersion third;
    Array<uint8> secondBytes(second.env.allocator);
    REQUIRE(secondBytes.TryResize(Bytes));
    for (uint8& byte : secondBytes) {
        byte = SecondFill;
    }

    LoaderNode& changed = second.scene.Add(1, Bytes);
    changed.sidecar = true;
    changed.bulkContent = secondBytes.View();
    REQUIRE(second.env.Ready() && second.scene.Cook());
    REQUIRE(third.Cook(BuildSingle, {1}, 3));

    AssetEnv env;
    REQUIRE(env.Ready());
    GateStreamedIo io(env.allocator);
    RefreshRig refresh(env);
    refresh.rig.config.streamedIo = &io;
    REQUIRE(refresh.Start([](LoaderScene& scene) noexcept { scene.Add(1, Bytes).sidecar = true; },
                          {1}));
    REQUIRE(io.Add(refresh.rig.scene.SidecarPathOf(1), refresh.rig.scene.SidecarOf(1).View()));
    REQUIRE(io.Add(second.scene.SidecarPathOf(1), second.scene.SidecarOf(1).View()));
    Array<uint8> firstBytes(env.allocator);
    FillCompressible(firstBytes, Bytes, 1);

    const auto matches = [&](const AssetLease& lease, const Array<uint8>& expected) noexcept {
        BulkDataRef pixels;
        (void)refresh.rig.manager->With(lease, [&](ObjectHandle object) noexcept {
            const TestAsset* asset = Pointer<TestAsset>(refresh.rig.manager->Registry(), object);
            pixels = asset != nullptr ? asset->pixels : BulkDataRef{};
        });
        auto bulk = refresh.rig.manager->OpenStreamedBulk(lease, pixels);
        Array<uint8> read(env.allocator);
        if (!bulk || !read.TryResize(Bytes)) {
            return false;
        }

        ErrorCode error = ErrorCode::NotReady;
        auto handle = bulk.Value().Read(
            0, read.View(), BulkReadPriority::Normal,
            [](void* context, const BulkReadResult& result) noexcept {
                *static_cast<ErrorCode*>(context) = result.error;
            },
            &error);
        // 읽기가 worker 검증 작업을 걸고, 검증이 다음 읽기를 걸 수 있다.
        for (uint32 round = 0; round < 8 && !refresh.rig.worker.pending.IsEmpty(); ++round) {
            refresh.rig.worker.RunAll();
        }

        return handle && error == ErrorCode::None && SameBytes(read.View(), expected.View());
    };

    AssetLease one = refresh.Load(1);
    REQUIRE(one.IsValid());
    REQUIRE(refresh.Save(second));
    REQUIRE(refresh.Refresh({1}));
    REQUIRE(refresh.rig.Pump());
    // 새 판을 요청하기 전(표의 항목은 아직 옛 판)과 뒤에 모두 옛 파일이다.
    CHECK(matches(one, firstBytes));
    AssetLease two = refresh.Load(1);
    REQUIRE(two.IsValid());
    CHECK(matches(one, firstBytes));
    CHECK(matches(two, secondBytes));

    REQUIRE(refresh.Save(third));
    REQUIRE(refresh.Refresh({1}));
    REQUIRE(refresh.rig.Pump());
    AssetLease three = refresh.Load(1);
    REQUIRE(three.IsValid());
    CHECK(refresh.ValueOf(three) == ValueAt(3, 1));
    CHECK(matches(one, firstBytes));
    CHECK(matches(two, secondBytes));
}

// 새 판의 쿠킹·로드가 실패하면 그 요청만 실패하고 옛 lease는 그대로다. 고쳐 다시 바꾸면 된다.
TEST(AssetManagerRefresh_FailedVersionKeepsOldLease) {
    SavedVersion second;
    REQUIRE(second.Cook(BuildSingle, {1}, 2));
    AssetEnv env;
    REQUIRE(env.Ready());
    RefreshRig refresh(env);
    REQUIRE(refresh.Start(BuildSingle, {1}));
    AssetLease old = refresh.Load(1);
    REQUIRE(old.IsValid());
    REQUIRE(refresh.Save(second));
    REQUIRE(refresh.Refresh({1}));
    REQUIRE(refresh.rig.Pump());

    refresh.preparer.autoCook = false;
    refresh.preparer.failCook = ErrorCode::CorruptData;
    CHECK(!refresh.Load(1).IsValid());
    CHECK(refresh.ValueOf(old) == 1);
    refresh.preparer.failCook = ErrorCode::None;
    refresh.preparer.autoCook = true;

    auto* file = refresh.rig.io.FindFile(second.scene.PathOf(1));
    REQUIRE(file != nullptr);
    file->completeError = ErrorCode::NotFound;
    CHECK(!refresh.Load(1).IsValid());
    CHECK(refresh.ValueOf(old) == 1);
    file->completeError = ErrorCode::None;

    REQUIRE(refresh.Refresh({1}));
    REQUIRE(refresh.rig.Pump());
    AssetLease fresh = refresh.Load(1);
    REQUIRE(fresh.IsValid());
    CHECK(refresh.ValueOf(fresh) == ValueAt(2, 1) && refresh.ValueOf(old) == 1);
}

// 오류 코드: 시작 전 InvalidArgument, 준비자 없음 Unsupported, null id InvalidArgument(하나도 적지
// 않는다), 다른 스레드 WrongThread, 종료 뒤 ShuttingDown.
TEST(AssetManagerRefresh_Errors) {
    AssetEnv env;
    REQUIRE(env.Ready());
    const AssetId one[] = {FixedId(1)};
    {
        AssetManagerConfig config;
        config.loader.allocator = &env.allocator;
        AssetManager idle(config);
        CHECK(CodeOf(idle.RefreshAssets(one)) == ErrorCode::InvalidArgument);
        CHECK(idle.AssetRevision(FixedId(1)) == 0 && idle.PendingRefreshes() == 0);
    }

    {
        AssetEnv manifestEnv;
        REQUIRE(manifestEnv.Ready());
        ManagerRig rig(manifestEnv);
        rig.scene.Add(1);
        REQUIRE(rig.Cook() && rig.Start());
        CHECK(CodeOf(rig.manager->RefreshAssets(one)) == ErrorCode::Unsupported);
    }

    RefreshRig refresh(env);
    REQUIRE(refresh.Start(BuildSingle, {1}));
    const AssetId withNull[] = {FixedId(1), AssetId{}};
    CHECK(CodeOf(refresh.rig.manager->RefreshAssets(withNull)) == ErrorCode::InvalidArgument);
    CHECK(refresh.rig.manager->PendingRefreshes() == 0);

    struct Remote {
        AssetManager* manager;
        ErrorCode error = ErrorCode::None;
    } remote{refresh.rig.manager.Get()};
    platform::Thread thread;
    REQUIRE(thread.Start(
                [](void* context) noexcept {
                    auto& state = *static_cast<Remote*>(context);
                    const AssetId id[] = {FixedId(1)};
                    state.error = CodeOf(state.manager->RefreshAssets(id));
                },
                &remote) == platform::ThreadStatus::Success);
    (void)thread.Join();
    CHECK(remote.error == ErrorCode::WrongThread);

    AssetLease lease = refresh.Load(1);
    REQUIRE(lease.IsValid());
    REQUIRE(refresh.Refresh({1}));
    REQUIRE(refresh.rig.Pump());
    REQUIRE(refresh.Refresh({1}));
    // 지난 판 lease와 적용 전 목록이 남은 채 끝낸다.
    REQUIRE(refresh.rig.manager->Shutdown());
    CHECK(CodeOf(refresh.rig.manager->RefreshAssets(one)) == ErrorCode::ShuttingDown);
    CHECK(refresh.rig.manager->PendingRefreshes() == 0);
}

// 할당 실패: 목록에 적기가 실패하면 아무것도 적히지 않는다. 적용 Pump의 어느 할당이 실패해도 집합은
// 전부 바뀌거나 전혀 바뀌지 않고, 다음 Pump가 끝낸다.
TEST(AssetManagerRefresh_AllocationFailures) {
    SavedVersion second;
    REQUIRE(second.Cook(BuildChain, {3}, 2));
    uint32 deferred = 0;
    bool reachedEnd = false;
    for (uint64 attempt = 1; attempt <= 64 && !reachedEnd; ++attempt) {
        AssetEnv env;
        REQUIRE(env.Ready());
        test::NFailAllocator failing(env.allocator);
        RefreshRig refresh(env);
        REQUIRE(refresh.Start(BuildChain, {1, 2, 3, 4, 5, 6}, &failing));
        AssetLease old = refresh.Load(1);
        REQUIRE(old.IsValid());
        REQUIRE(refresh.Save(second));

        failing.FailOnAttempt(1);
        const ErrorCode listed = CodeOf(refresh.Refresh({3}));
        failing.DisableFailure();
        CHECK(listed == ErrorCode::OutOfMemory);
        CHECK(refresh.rig.manager->PendingRefreshes() == 0);
        REQUIRE(refresh.Refresh({3}));

        failing.FailOnAttempt(attempt);
        auto pumped = refresh.rig.manager->Pump();
        reachedEnd = failing.Attempts() < attempt;
        failing.DisableFailure();
        CHECK(pumped.IsOk() || pumped.Error() == ErrorCode::OutOfMemory);
        const uint32 revision = refresh.Revision(3);
        CHECK(refresh.Revision(1) == revision && refresh.Revision(2) == revision);
        CHECK(refresh.rig.manager->PendingRefreshes() == 1 - revision);
        CHECK(refresh.CountPackages().superseded == 3 * revision);
        deferred += revision == 0 ? 1u : 0u;

        REQUIRE(refresh.rig.Settle());
        CHECK(refresh.Revision(1) == 1 && refresh.Revision(3) == 1);
        AssetLease fresh = refresh.Load(2);
        REQUIRE(fresh.IsValid());
        CHECK(refresh.HardValueOf(fresh) == ValueAt(2, 3));
        old = AssetLease();
        fresh = AssetLease();
        REQUIRE(refresh.Drain());
        CHECK(refresh.rig.UnitCount() == 0 && refresh.preparer.heldCount == 0);
    }

    CHECK(reachedEnd);
    CHECK(deferred > 0);
}

// 고정 seed로 로드·놓기·바꾸기·런타임 간선·IO 붙잡기를 섞는다. 매 단계 뒤 "id마다 지금 판은 하나"와
// "바꾼 뒤 끝난 요청은 그 판 이후의 값"을 보고, 모두 놓으면 패키지가 0이다.
TEST(AssetManagerRefresh_RandomMix) {
    constexpr uint32 Versions = 6;
    constexpr uint32 Holds = 8;
    constexpr uint32 Tickets = 4;
    constexpr uint32 Steps = 150;
    constexpr uint64 Ids = 6;
    SavedVersion saved[Versions];
    for (uint32 index = 0; index < Versions; ++index) {
        REQUIRE(saved[index].Cook(BuildChain, {1, 2, 3, 4, 5, 6}, static_cast<int32>(index) + 2));
    }

    for (const uint64 seed : {11ull, 22ull, 33ull, 44ull}) {
        AssetEnv env;
        REQUIRE(env.Ready());
        RefreshRig refresh(env);
        REQUIRE(refresh.Start(BuildChain, {1, 2, 3, 4, 5, 6}));
        RandomStream random(seed);
        const auto below = [&random](uint32 count) noexcept { return random.NextUInt32() % count; };
        AssetLease holds[Holds];
        LoadTicket tickets[Tickets];
        // id마다 마지막 바꾸기 때 디스크의 판이다(첫 판은 value = id라 0이다).
        int32 floors[Ids + 1] = {};
        uint32 version = 0;
        for (uint32 step = 0; step < Steps; ++step) {
            const uint64 id = 1 + below(Ids);
            AssetLease& hold = holds[below(Holds)];
            switch (below(8)) {
            case 0:
            case 1: {
                // IO를 붙잡은 동안의 동기 로드는 끝나지 않는다. 바꾸기는 목록이 빈 뒤부터 보장한다.
                if (!refresh.rig.io.hold) {
                    const bool isApplied = refresh.rig.manager->PendingRefreshes() == 0;
                    hold = refresh.Load(id);
                    REQUIRE(hold.IsValid());
                    CHECK(!isApplied || refresh.ValueOf(hold) >= floors[id]);
                }

                break;
            }
            case 2: {
                hold = AssetLease();
                break;
            }
            case 3: {
                if (version < Versions) {
                    REQUIRE(refresh.Save(saved[version]));
                    ++version;
                }

                if (version > 0) {
                    REQUIRE(refresh.Refresh({id}));
                    floors[id] = ValueAt(static_cast<int32>(version) + 1, id);
                }

                break;
            }
            case 4: {
                const AssetLease& other = holds[below(Holds)];
                if (hold.IsValid() && other.IsValid()) {
                    REQUIRE(refresh.SetHard(hold.Object(), other.Object()));
                }

                break;
            }
            case 5: {
                LoadTicket& ticket = tickets[below(Tickets)];
                ticket = ticket.IsValid() ? LoadTicket() : refresh.rig.Request(id);
                break;
            }
            case 6: {
                refresh.rig.io.hold = !refresh.rig.io.hold;
                if (!refresh.rig.io.hold) {
                    refresh.rig.io.Complete();
                }

                break;
            }
            default: {
                REQUIRE(refresh.rig.Pump());
                break;
            }
            }

            const bool isSettled = below(3) == 0;
            if (isSettled) {
                // 넘기기 미룸(Draining)이 풀리는 데 한 바퀴 더 걸린다.
                REQUIRE(refresh.rig.Settle());
                REQUIRE(refresh.rig.Settle());
                CHECK(refresh.rig.manager->PendingRefreshes() == 0);
            }

            usize current = 0;
            for (uint64 each = 1; each <= Ids; ++each) {
                current += refresh.rig.IsLoaded(each) ? 1u : 0u;
            }

            const RefreshRig::Counts counts = refresh.CountPackages();
            CHECK(counts.packages - counts.superseded <= current);
            if (isSettled && !refresh.rig.io.hold) {
                // 상주한 지금 판은 id마다 정확히 하나다.
                CHECK(counts.packages - counts.superseded == current);
            }

            for (const AssetLease& each : holds) {
                CHECK(!each.IsValid() || refresh.ValueOf(each) != 0);
            }
        }

        for (AssetLease& each : holds) {
            each = AssetLease();
        }

        for (LoadTicket& each : tickets) {
            each = LoadTicket();
        }

        REQUIRE(refresh.Drain());
        CHECK(refresh.rig.UnitCount() == 0);
        CHECK(refresh.CountPackages().packages == 0);
        CHECK(refresh.preparer.heldCount == 0);
        CHECK(refresh.preparer.live == 0 && refresh.preparer.contractViolations == 0);
    }
}

// 새 판의 로드가 실패하면 상주한 판이 없어 다시 저장해도 판 번호가 오르지 않는다. 끝난 바꾸기 수가
// 올라 AssetVersionWatch가 실패한 쪽만 다시 요청하게 한다(그것을 Hard로 가리켜 함께 실패한 쪽도).
TEST(AssetManagerRefresh_WatchRetriesAfterFailure) {
    SavedVersion second;
    REQUIRE(second.Cook(BuildChain, {3}, 2));
    SavedVersion third;
    REQUIRE(third.Cook(BuildChain, {3}, 3));
    AssetEnv env;
    REQUIRE(env.Ready());
    RefreshRig refresh(env);
    REQUIRE(refresh.Start(BuildChain, {1, 2, 3, 4, 5, 6}));
    AssetManager& manager = *refresh.rig.manager;
    AssetLease two = refresh.Load(2);
    REQUIRE(two.IsValid());
    AssetVersionWatch watch;
    watch.Note(manager, FixedId(2));
    CHECK(manager.CompletedRefreshes() == 0);
    CHECK(!watch.NeedsRequest(manager, FixedId(2), false) &&
          !watch.NeedsRequest(manager, FixedId(2), true));

    REQUIRE(refresh.Save(second));
    REQUIRE(refresh.Refresh({3}));
    REQUIRE(refresh.rig.Pump());
    CHECK(manager.CompletedRefreshes() == 1 && refresh.Revision(2) == 1);
    CHECK(watch.NeedsRequest(manager, FixedId(2), false));
    watch.Note(manager, FixedId(2));
    StringBuilder<128> path(env.allocator);
    REQUIRE(LoaderPackagePath(path, second.scene.root, 3, second.scene.EntryOf(3).packageHash));
    TestPackageIo::File* file = refresh.rig.io.FindFile(path.View());
    REQUIRE(file != nullptr);
    file->completeError = ErrorCode::IoError;
    CHECK(!refresh.Load(2).IsValid());
    // 저장이 없으면 다시 요청하지 않는다.
    CHECK(!watch.NeedsRequest(manager, FixedId(2), true));

    REQUIRE(refresh.Save(third));
    REQUIRE(refresh.Refresh({3}));
    REQUIRE(refresh.rig.Pump());
    CHECK(refresh.Revision(2) == 1 && refresh.Revision(3) == 1);
    CHECK(manager.CompletedRefreshes() == 2);
    CHECK(!watch.NeedsRequest(manager, FixedId(2), false));
    CHECK(watch.NeedsRequest(manager, FixedId(2), true));
    AssetLease fresh = refresh.Load(2);
    REQUIRE(fresh.IsValid());
    CHECK(refresh.HardValueOf(fresh) == ValueAt(3, 3) && refresh.HardValueOf(two) == 3);
}

} // namespace manager_refresh_tests_file
