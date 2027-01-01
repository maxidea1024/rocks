#include "LoaderTestSupport.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetTestFixtures/TestAssets.generated.h>
#include <Base/InitializerList.h>
#include <Core/Math/RandomStream.h>
#include <Platform/Process.h>
#include <Platform/Thread.h>
#include <TestSupport/HostFailure.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/ProcessProbe.h>
#include <string.h>

// 로더 항목 표 바꾸기 시험이다(Docs/Design/AssetSystem 22.4절 1 — AS5a): 덧붙인 항목 로드, 같은
// 항목 무동작, Hard·bundle 대상, remove 불변식·빈 칸·칸 재사용, Busy(Held·Draining)·퇴출 칸, 경로
// 충돌, 오류 판정 순서, 문맥 오류, 할당 실패 주입(remove·빈 칸 재사용 포함), 표 포인터 배열이 다시
// 할당되는 동안의 job, 소유 항목 해제, worker 단계·실패 단위·재요청의 Draining, 불변식 훑기 계수,
// 무작위 묶음 모델 대조, 준비 묶음 계약 위반 Fatal. IO·worker는 시험이 내보내므로 순서가
// 결정적이다.
using namespace rocks;

namespace rocks::test {
bool RegisterProcessProbe(const char* mode,
                          int (*function)(int, const char* const*) noexcept) noexcept;
} // namespace rocks::test

namespace loader_entry_tests_file {

using namespace rocks::asset_test;

namespace {

// scene 매니페스트에서 ids 항목만 담은 매니페스트를 out에 만든다(머리는 같다, ids는 오름차순).
bool EntryPartialManifest(LoaderScene& scene, std::initializer_list<uint64> ids,
                          CookedManifest& out) noexcept {
    FillManifestHeader(out);
    for (uint64 id : ids) {
        auto added = out.entries.TryEmplaceBack(out.entries.GetAllocator());
        if (!added || !CopyCookedManifestEntry(scene.EntryOf(id), *added.Value())) {
            return false;
        }
    }

    return ValidateCookedManifest(out, out.entries.GetAllocator()).IsOk();
}

// scene 항목 ids의 복사본이다.
bool EntryCopies(LoaderScene& scene, std::initializer_list<uint64> ids,
                 Array<CookedManifestEntry>& out) noexcept {
    for (uint64 id : ids) {
        auto added = out.TryEmplaceBack(out.GetAllocator());
        if (!added || !CopyCookedManifestEntry(scene.EntryOf(id), *added.Value())) {
            return false;
        }
    }

    return true;
}

// 로더 묶음: 장면 전체를 쿠킹해 IO에 올리고, 로더는 initial 항목만으로 시작한다.
struct EntryRig {
    explicit EntryRig(AssetEnv& env) noexcept : rig(env), initial(env.allocator) {
    }

    bool Start(std::initializer_list<uint64> ids) noexcept {
        if (!rig.Cook() || !EntryPartialManifest(rig.scene, ids, initial)) {
            return false;
        }

        rig.config.manifest = &initial;
        // Cook이 env allocator로 채운 뒤 시험 allocator로 바꾼다.
        if (allocator != nullptr) {
            rig.config.allocator = allocator;
        }

        return rig.Start();
    }

    // add를 Prepare·Commit한다(실패면 그 오류).
    Result<void> Add(Span<const CookedManifestEntry> add, Span<const AssetId> remove = {},
                     AssetDiagnostic* failure = nullptr) noexcept {
        auto prepared = rig.loader->PrepareAddEntries(add, remove, failure);
        if (!prepared) {
            return Result<void>::Failure(prepared.Error());
        }

        rig.loader->CommitAddEntries();
        return Result<void>::Success();
    }

    Result<void> AddIds(std::initializer_list<uint64> ids,
                        AssetDiagnostic* failure = nullptr) noexcept {
        Array<CookedManifestEntry> entries(rig.env.allocator);
        if (!EntryCopies(rig.scene, ids, entries)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        return Add(entries.View(), {}, failure);
    }

    uint32 Count() noexcept {
        return rig.loader->EntryCount();
    }

    uint32 IndexOf(uint64 id) noexcept {
        return rig.loader->FindEntryIndex(FixedId(id));
    }

    AssetLoadState Load(uint64 id) noexcept {
        const AssetLoadHandle handle = rig.Request(id);
        if (!rig.PumpUntilSettled()) {
            return AssetLoadState::Pending;
        }

        return rig.StateOf(handle);
    }

    LoaderRig rig;
    CookedManifest initial;
    // null이 아니면 로더 allocator다(할당 실패 주입·산 할당 수).
    Allocator* allocator = nullptr;
};

// id 항목의 복사본에서 cookKey만 바꾼 것이다(내용은 같은 패키지 — 다른 항목으로 덮기).
bool EntryChanged(LoaderScene& scene, uint64 id, uint8 key, Array<CookedManifestEntry>& out) {
    if (!EntryCopies(scene, {id}, out)) {
        return false;
    }

    out[out.Size() - 1].cookKey = ManifestDigestOf(key);
    return true;
}

ErrorCode EntryErrorOf(const Result<void>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

// 살아 있는 할당 수를 센다(해제 횟수 대조 — ASan 대신).
class EntryLiveAllocator final : public Allocator {
public:
    explicit EntryLiveAllocator(Allocator& inner) noexcept : inner_(inner) {
    }

    Result<void*> Allocate(usize bytes, usize alignment, uint32 tag = 0) noexcept override {
        auto made = inner_.Allocate(bytes, alignment, tag);
        if (made) {
            ++live;
        }

        return made;
    }

    Result<void> Deallocate(void* address) noexcept override {
        if (address != nullptr) {
            --live;
        }

        return inner_.Deallocate(address);
    }

    int64 live = 0;

private:
    Allocator& inner_;
};

} // namespace

// CopyCookedManifestEntry는 모든 칸을 깊게 복사하고 SameCookedManifestEntry는 칸 하나만 달라도
// 다르다고 본다.
TEST(AssetLoaderEntries_CopyAndCompareEntry) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CookedManifest manifest(env.allocator);
    FillManifestHeader(manifest);
    CookedManifestEntry* source =
        AddEntry(manifest, 7, "Seven", static_cast<uint32>(CookedManifestFlags::PrimaryAsset));
    REQUIRE(source != nullptr);
    REQUIRE(source->dependencies.TryPushBack({FixedId(8), PackageDependencyKind::Soft}));
    auto bundle = source->bundles.TryEmplaceBack(env.allocator);
    REQUIRE(bundle);
    REQUIRE(bundle.Value()->name.TryAssign("Main"));
    REQUIRE(bundle.Value()->members.TryPushBack(FixedId(8)));
    source->sidecarBytes = 10;
    source->sidecarHash = ManifestDigestOf(3);
    source->contentHash = ManifestDigestOf(5);

    CookedManifestEntry copy(env.allocator);
    REQUIRE(CopyCookedManifestEntry(*source, copy));
    CHECK(SameCookedManifestEntry(*source, copy));
    CHECK(copy.pathHint.View().Data() != source->pathHint.View().Data());
    CHECK(copy.bundles[0].members[0] == FixedId(8));
    CHECK(copy.contentHash == ManifestDigestOf(5));

    auto differs = [&](auto&& change) {
        CookedManifestEntry other(env.allocator);
        if (!CopyCookedManifestEntry(*source, other)) {
            return false;
        }

        change(other);
        return !SameCookedManifestEntry(*source, other);
    };
    CHECK(differs([](CookedManifestEntry& e) { e.cookKey = ManifestDigestOf(9); }));
    CHECK(differs([](CookedManifestEntry& e) { e.contentHash = ManifestDigestOf(6); }));
    CHECK(differs([](CookedManifestEntry& e) { e.packageBytes += 1; }));
    CHECK(differs([](CookedManifestEntry& e) { e.bulkRawBytes += 1; }));
    CHECK(differs([](CookedManifestEntry& e) { e.sidecarHash = ManifestDigestOf(4); }));
    CHECK(differs([](CookedManifestEntry& e) { e.optionalSidecarBytes = 1; }));
    CHECK(differs([](CookedManifestEntry& e) { e.flags = 0; }));
    CHECK(differs([](CookedManifestEntry& e) { (void)e.pathHint.TryAssign("/Game/Other"); }));
    CHECK(differs(
        [](CookedManifestEntry& e) { e.dependencies[0].kind = PackageDependencyKind::Hard; }));
    CHECK(differs([](CookedManifestEntry& e) { e.bundles[0].members[0] = FixedId(9); }));
    CHECK(differs([](CookedManifestEntry& e) { (void)e.bundles[0].name.TryAssign("Other"); }));
    CHECK(differs([](CookedManifestEntry& e) { e.bundles.Clear(); }));

    // 할당 실패면 오류이고 out은 빈 항목이다.
    test::NFailAllocator failing(env.allocator);
    for (uint64 attempt = 1; attempt <= 4; ++attempt) {
        CookedManifestEntry target(failing);
        failing.FailOnAttempt(attempt);
        auto copied = CopyCookedManifestEntry(*source, target);
        failing.DisableFailure();
        if (copied) {
            continue;
        }

        CHECK(copied.Error() == ErrorCode::OutOfMemory);
        CHECK(target.pathHint.IsEmpty());
        CHECK(target.bundles.IsEmpty());
        CHECK(target.dependencies.IsEmpty());
        CHECK(target.asset.IsNull());
    }
}

// 덧붙인 항목(Hard 의존 포함)이 로드되고 경로·타입 조회에 나온다. 칸 번호는 뒤에 붙는다.
TEST(AssetLoaderEntries_AddedEntriesLoad) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EntryRig entries(env);
    entries.rig.scene.Add(1);
    entries.rig.scene.Add(2);
    entries.rig.scene.Add(3);
    entries.rig.scene.Hard(2, 3);
    REQUIRE(entries.Start({1}));
    CHECK(entries.Count() == 1);
    CHECK(entries.IndexOf(2) == AssetLoaderNoEntry);
    CHECK(entries.rig.loader->FindByPath("/Game/P2").Error() == ErrorCode::NotFound);

    REQUIRE(entries.AddIds({2, 3}));
    CHECK(entries.Count() == 3);
    CHECK(entries.IndexOf(1) == 0);
    CHECK(entries.IndexOf(2) == 1);
    CHECK(entries.IndexOf(3) == 2);
    CHECK(entries.rig.loader->FindByPath("/Game/P2").Value() == FixedId(2));
    CHECK(entries.rig.loader->FindByPath("/Game/P1").Value() == FixedId(1));
    CHECK(entries.rig.loader->AssetType(FixedId(3)).Value() == TestAssetType());
    CHECK(entries.Load(2) == AssetLoadState::Succeeded);
    CHECK(entries.rig.IsLoaded(3));
    CHECK(entries.rig.loader->EntryReplaceState(FixedId(2)) == AssetEntryReplaceState::Held);
    CHECK(entries.rig.loader->EntryReplaceState(FixedId(9)) == AssetEntryReplaceState::Free);
}

// Hard 의존·bundle 구성원이 표·묶음에 없으면 InvalidArgument(MissingDependency, asset = 참조자,
// related = 대상)이고 표는 그대로다.
TEST(AssetLoaderEntries_MissingTargetsRejected) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EntryRig entries(env);
    entries.rig.scene.Add(1);
    entries.rig.scene.Add(2);
    entries.rig.scene.Add(3);
    entries.rig.scene.Hard(2, 3);
    REQUIRE(entries.Start({1}));

    AssetDiagnostic diagnostic;
    CHECK(EntryErrorOf(entries.AddIds({2}, &diagnostic)) == ErrorCode::InvalidArgument);
    CHECK(diagnostic.code == AssetDiagnosticCode::MissingDependency);
    CHECK(diagnostic.asset == FixedId(2));
    CHECK(diagnostic.related == FixedId(3));
    CHECK(entries.Count() == 1);

    // bundle 구성원(Soft 의존)도 표에 있어야 한다.
    Array<CookedManifestEntry> primary(env.allocator);
    REQUIRE(EntryChanged(entries.rig.scene, 1, 41, primary));
    primary[0].flags |= static_cast<uint32>(CookedManifestFlags::PrimaryAsset);
    REQUIRE(primary[0].dependencies.TryPushBack({FixedId(3), PackageDependencyKind::Soft}));
    auto bundle = primary[0].bundles.TryEmplaceBack(env.allocator);
    REQUIRE(bundle);
    REQUIRE(bundle.Value()->name.TryAssign("Main"));
    REQUIRE(bundle.Value()->members.TryPushBack(FixedId(3)));
    CHECK(EntryErrorOf(entries.Add(primary.View(), {}, &diagnostic)) == ErrorCode::InvalidArgument);
    CHECK(diagnostic.related == FixedId(3));
    CHECK(entries.Count() == 1);

    // 같은 묶음에 대상이 있으면 된다.
    REQUIRE(EntryCopies(entries.rig.scene, {3}, primary));
    CHECK(entries.Add(primary.View()));
    CHECK(entries.Count() == 2);
}

// 항목 규칙 위반·묶음 안 중복·remove의 null id·add와 remove의 같은 id는 InvalidArgument, 없거나 빈
// 칸 remove는 NotFound다.
TEST(AssetLoaderEntries_ArgumentErrors) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EntryRig entries(env);
    entries.rig.scene.Add(1);
    entries.rig.scene.Add(2);
    REQUIRE(entries.Start({1, 2}));

    Array<CookedManifestEntry> bad(env.allocator);
    REQUIRE(EntryChanged(entries.rig.scene, 1, 9, bad));
    bad[0].type = TypeId{};
    AssetDiagnostic diagnostic;
    CHECK(EntryErrorOf(entries.Add(bad.View(), {}, &diagnostic)) == ErrorCode::InvalidArgument);
    CHECK(diagnostic.code == AssetDiagnosticCode::CorruptPackage);
    CHECK(diagnostic.error == ErrorCode::InvalidArgument);

    Array<CookedManifestEntry> twice(env.allocator);
    REQUIRE(EntryChanged(entries.rig.scene, 1, 9, twice));
    REQUIRE(EntryChanged(entries.rig.scene, 1, 10, twice));
    CHECK(EntryErrorOf(entries.Add(twice.View())) == ErrorCode::InvalidArgument);

    Array<CookedManifestEntry> one(env.allocator);
    REQUIRE(EntryChanged(entries.rig.scene, 1, 9, one));
    const AssetId same[] = {FixedId(1)};
    CHECK(EntryErrorOf(entries.Add(one.View(), Span<const AssetId>(same))) ==
          ErrorCode::InvalidArgument);
    const AssetId repeated[] = {FixedId(2), FixedId(2)};
    CHECK(EntryErrorOf(entries.Add({}, Span<const AssetId>(repeated))) ==
          ErrorCode::InvalidArgument);
    const AssetId unknown[] = {FixedId(77)};
    CHECK(EntryErrorOf(entries.Add({}, Span<const AssetId>(unknown))) == ErrorCode::NotFound);
    const AssetId null[] = {AssetId{}};
    CHECK(EntryErrorOf(entries.Add({}, Span<const AssetId>(null))) == ErrorCode::InvalidArgument);

    const AssetId two[] = {FixedId(2)};
    REQUIRE(entries.Add({}, Span<const AssetId>(two)));
    CHECK(EntryErrorOf(entries.Add({}, Span<const AssetId>(two))) == ErrorCode::NotFound);
    CHECK(entries.Count() == 2);
}

// 같은 항목은 상주 중이어도 무동작이다(칸·포인터 그대로). 다른 항목으로 덮으면 같은 칸이다.
TEST(AssetLoaderEntries_SameEntryIsNoOpWhileResident) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EntryRig entries(env);
    entries.rig.scene.Add(1);
    entries.rig.scene.Add(2);
    REQUIRE(entries.Start({1, 2}));
    REQUIRE(entries.Load(1) == AssetLoadState::Succeeded);
    const CookedManifestEntry* before = entries.rig.loader->EntryAt(0);

    REQUIRE(entries.AddIds({1}));
    CHECK(entries.rig.loader->EntryAt(0) == before);
    CHECK(entries.rig.IsLoaded(1));
    CHECK(entries.Count() == 2);

    Array<CookedManifestEntry> changed(env.allocator);
    REQUIRE(EntryChanged(entries.rig.scene, 2, 50, changed));
    REQUIRE(entries.Add(changed.View()));
    CHECK(entries.IndexOf(2) == 1);
    CHECK(entries.rig.loader->EntryAt(1)->cookKey == ManifestDigestOf(50));
    CHECK(entries.Load(2) == AssetLoadState::Succeeded);
}

// 공개·Pending·PostLoading 칸을 덮거나 빼면 Busy(Held)다. 퇴출(Retired) 칸은 바꿀 수 있다.
TEST(AssetLoaderEntries_HeldEntriesAreBusy) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EntryRig entries(env);
    entries.rig.scene.Add(1);
    entries.rig.scene.Add(2);
    entries.rig.scene.Add(3);
    // 2↔3은 한 단위(SCC)라 PostLoad를 하나씩 하면 중간에 PostLoading이 남는다.
    entries.rig.scene.Hard(2, 3);
    entries.rig.scene.Hard(3, 2);
    RecordingPostLoad postLoad(env.allocator);
    entries.rig.config.postLoad = &postLoad;
    REQUIRE(entries.Start({1, 2, 3}));
    REQUIRE(entries.Load(1) == AssetLoadState::Succeeded);

    Array<CookedManifestEntry> changed(env.allocator);
    REQUIRE(EntryChanged(entries.rig.scene, 1, 60, changed));
    AssetDiagnostic diagnostic;
    CHECK(EntryErrorOf(entries.Add(changed.View(), {}, &diagnostic)) == ErrorCode::Busy);
    CHECK(diagnostic.asset == FixedId(1));
    CHECK(diagnostic.detail == static_cast<uint64>(AssetEntryReplaceState::Held));
    const AssetId one[] = {FixedId(1)};
    CHECK(EntryErrorOf(entries.Add({}, Span<const AssetId>(one))) == ErrorCode::Busy);

    // Pending(IO 대기) 단위의 칸.
    entries.rig.io.hold = true;
    const AssetLoadHandle pending = entries.rig.Request(2);
    REQUIRE(entries.rig.loader->Pump());
    CHECK(entries.rig.loader->EntryReplaceState(FixedId(2)) == AssetEntryReplaceState::Held);
    Array<CookedManifestEntry> second(env.allocator);
    REQUIRE(EntryChanged(entries.rig.scene, 2, 61, second));
    CHECK(EntryErrorOf(entries.Add(second.View())) == ErrorCode::Busy);
    entries.rig.io.hold = false;
    entries.rig.io.Complete();

    // PostLoading(공개됐지만 PostLoad가 남은) 칸. Pump마다 PostLoad 하나다.
    AssetLoaderPumpBudget onePostLoad;
    onePostLoad.maxPostLoads = 1;
    const usize before = postLoad.order.Size();
    for (uint32 round = 0; round < 16 && postLoad.order.Size() == before; ++round) {
        REQUIRE(entries.rig.loader->Pump(onePostLoad));
    }

    REQUIRE(postLoad.order.Size() == before + 1);

    CHECK(entries.rig.StateOf(pending) == AssetLoadState::Pending);
    CHECK(entries.rig.loader->EntryReplaceState(FixedId(2)) == AssetEntryReplaceState::Held);
    CHECK(EntryErrorOf(entries.Add(second.View())) == ErrorCode::Busy);
    REQUIRE(entries.rig.PumpUntilSettled());
    CHECK(entries.rig.StateOf(pending) == AssetLoadState::Succeeded);

    // 퇴출한 칸은 바꿀 수 있다.
    Array<AssetLoaderPublished> published(env.allocator);
    REQUIRE(entries.rig.loader->TakePublished(published));
    REQUIRE(entries.rig.loader->RetirePublished(Span<const AssetId>(one)));
    CHECK(entries.rig.loader->EntryReplaceState(FixedId(1)) == AssetEntryReplaceState::Free);
    CHECK(entries.Add(changed.View()));
    CHECK(entries.rig.loader->EntryAt(0)->cookKey == ManifestDigestOf(60));
    for (const AssetLoaderPublished& record : published) {
        if (record.asset == FixedId(1)) {
            const uint32 slots[] = {record.slot};
            CHECK(entries.rig.loader->ReleaseRetired(Span<const uint32>(slots)));
        }
    }

    CHECK(entries.Load(1) == AssetLoadState::Succeeded);
}

// 버린 단위의 작업이 IO에 남은 동안 그 칸은 Draining이고 덮기·빼기는 Busy(detail Draining)다. IO를
// 내보내고 Pump하면
// Free가 되어 덮을 수 있다(gate — 시점과 상관없이 같은 결과).
TEST(AssetLoaderEntries_DrainingUntilAbandonedJobFinishes) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EntryRig entries(env);
    entries.rig.scene.Add(1);
    REQUIRE(entries.Start({1}));
    entries.rig.io.hold = true;
    const AssetLoadHandle handle = entries.rig.Request(1);
    REQUIRE(entries.rig.loader->Pump());
    REQUIRE(entries.rig.io.held.Size() == 1);
    REQUIRE(entries.rig.loader->Release(handle));
    REQUIRE(entries.rig.loader->Pump());
    CHECK(entries.rig.loader->EntryReplaceState(FixedId(1)) == AssetEntryReplaceState::Draining);

    Array<CookedManifestEntry> changed(env.allocator);
    REQUIRE(EntryChanged(entries.rig.scene, 1, 70, changed));
    AssetDiagnostic diagnostic;
    CHECK(EntryErrorOf(entries.Add(changed.View(), {}, &diagnostic)) == ErrorCode::Busy);
    CHECK(diagnostic.detail == static_cast<uint64>(AssetEntryReplaceState::Draining));
    const AssetId one[] = {FixedId(1)};
    CHECK(EntryErrorOf(entries.Add({}, Span<const AssetId>(one), &diagnostic)) == ErrorCode::Busy);
    CHECK(diagnostic.detail == static_cast<uint64>(AssetEntryReplaceState::Draining));

    entries.rig.io.Complete();
    REQUIRE(entries.rig.PumpUntilSettled());
    CHECK(entries.rig.loader->EntryReplaceState(FixedId(1)) == AssetEntryReplaceState::Free);
    CHECK(entries.Add(changed.View()));
    entries.rig.io.hold = false;
    CHECK(entries.Load(1) == AssetLoadState::Succeeded);
}

// remove는 칸을 빈 칸으로 만든다(번호 유지, 조회 NotFound). 남는 항목이 Hard로 가리키는 id는 뺄 수
// 없다. 같은 id를 다시 더하면 그 칸을 쓴다.
TEST(AssetLoaderEntries_RemoveKeepsInvariantAndReusesSlot) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EntryRig entries(env);
    entries.rig.scene.Add(1);
    entries.rig.scene.Add(2);
    entries.rig.scene.Add(3);
    entries.rig.scene.Hard(2, 3);
    REQUIRE(entries.Start({1, 2, 3}));

    const AssetId three[] = {FixedId(3)};
    AssetDiagnostic diagnostic;
    CHECK(EntryErrorOf(entries.Add({}, Span<const AssetId>(three), &diagnostic)) ==
          ErrorCode::InvalidArgument);
    CHECK(diagnostic.code == AssetDiagnosticCode::MissingDependency);
    CHECK(diagnostic.asset == FixedId(2));
    CHECK(diagnostic.related == FixedId(3));
    CHECK(entries.IndexOf(3) == 2);

    const AssetId both[] = {FixedId(3), FixedId(2)};
    REQUIRE(entries.Add({}, Span<const AssetId>(both)));
    CHECK(entries.Count() == 3);
    CHECK(entries.IndexOf(2) == AssetLoaderNoEntry);
    CHECK(entries.rig.loader->EntryAt(1) == nullptr);
    CHECK(entries.rig.loader->AssetType(FixedId(2)).Error() == ErrorCode::NotFound);
    CHECK(entries.rig.loader->FindByPath("/Game/P3").Error() == ErrorCode::NotFound);
    AssetDiagnostic requestFailure;
    CHECK(entries.rig.loader->Request(LoaderRequestOf(2), &requestFailure).Error() ==
          ErrorCode::NotFound);
    CHECK(entries.Load(1) == AssetLoadState::Succeeded);

    // 다시 더하면 같은 칸이고 표는 늘지 않는다.
    REQUIRE(entries.AddIds({3}));
    CHECK(entries.IndexOf(3) == 2);
    CHECK(entries.Count() == 3);
    REQUIRE(entries.AddIds({2}));
    CHECK(entries.IndexOf(2) == 1);
    CHECK(entries.Load(2) == AssetLoadState::Succeeded);
}

// 경로 키가 다른 id와 겹치면 AlreadyExists다. 같은 묶음에서 빼는 것·다른 키로 옮기는 것과는
// 겹쳐도 되고, 묶음 안 같은 키는 AlreadyExists다.
TEST(AssetLoaderEntries_PathConflicts) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EntryRig entries(env);
    entries.rig.scene.Add(1);
    entries.rig.scene.Add(2);
    entries.rig.scene.Add(3);
    REQUIRE(entries.Start({1}));

    // 2가 /Game/P1(1의 키, 대소문자 다름)을 쓰려 한다.
    Array<CookedManifestEntry> taker(env.allocator);
    REQUIRE(EntryCopies(entries.rig.scene, {2}, taker));
    REQUIRE(taker[0].pathHint.TryAssign("/Game/p1"));
    AssetDiagnostic diagnostic;
    CHECK(EntryErrorOf(entries.Add(taker.View(), {}, &diagnostic)) == ErrorCode::AlreadyExists);
    CHECK(diagnostic.asset == FixedId(2));
    CHECK(diagnostic.related == FixedId(1));

    // 1을 빼는 묶음이면 된다.
    const AssetId one[] = {FixedId(1)};
    REQUIRE(entries.Add(taker.View(), Span<const AssetId>(one)));
    CHECK(entries.rig.loader->FindByPath("/Game/P1").Value() == FixedId(2));

    // 2가 /Game/Q2로 옮기고 3이 /Game/p1을 가져간다.
    Array<CookedManifestEntry> swap(env.allocator);
    REQUIRE(EntryCopies(entries.rig.scene, {2, 3}, swap));
    REQUIRE(swap[0].pathHint.TryAssign("/Game/Q2"));
    REQUIRE(swap[1].pathHint.TryAssign("/Game/P1"));
    REQUIRE(entries.Add(swap.View()));
    CHECK(entries.rig.loader->FindByPath("/Game/P1").Value() == FixedId(3));
    CHECK(entries.rig.loader->FindByPath("/Game/q2").Value() == FixedId(2));
    CHECK(entries.rig.loader->FindByPath("/Game/P2").Error() == ErrorCode::NotFound);

    // 묶음 안 같은 키.
    Array<CookedManifestEntry> clash(env.allocator);
    REQUIRE(EntryCopies(entries.rig.scene, {1, 2}, clash));
    REQUIRE(clash[0].pathHint.TryAssign("/Game/Same"));
    REQUIRE(clash[1].pathHint.TryAssign("/Game/SAME"));
    CHECK(EntryErrorOf(entries.Add(clash.View())) == ErrorCode::AlreadyExists);
    CHECK(entries.rig.loader->FindByPath("/Game/Same").Error() == ErrorCode::NotFound);
}

// 오류 판정 순서: 항목 규칙 위반과 Busy가 겹치면 InvalidArgument, remove NotFound와 Busy가 겹치면
// NotFound, Busy와 경로 충돌이 겹치면 Busy, 불변식 위반과 경로 충돌이 겹치면 InvalidArgument다.
TEST(AssetLoaderEntries_ErrorPriority) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EntryRig entries(env);
    entries.rig.scene.Add(1);
    entries.rig.scene.Add(2);
    entries.rig.scene.Add(3);
    entries.rig.scene.Hard(3, 2);
    REQUIRE(entries.Start({1, 2}));
    REQUIRE(entries.Load(1) == AssetLoadState::Succeeded);

    // 1(상주)을 덮으며 경로를 2의 것으로 — Busy가 먼저다.
    Array<CookedManifestEntry> busy(env.allocator);
    REQUIRE(EntryChanged(entries.rig.scene, 1, 80, busy));
    REQUIRE(busy[0].pathHint.TryAssign("/Game/P2"));
    CHECK(EntryErrorOf(entries.Add(busy.View())) == ErrorCode::Busy);

    // 1(상주) 덮기와 규칙 위반 항목 — 규칙 위반이 먼저다.
    Array<CookedManifestEntry> ruled(env.allocator);
    REQUIRE(EntryChanged(entries.rig.scene, 1, 81, ruled));
    REQUIRE(EntryChanged(entries.rig.scene, 2, 82, ruled));
    ruled[1].type = TypeId{};
    AssetDiagnostic diagnostic;
    CHECK(EntryErrorOf(entries.Add(ruled.View(), {}, &diagnostic)) == ErrorCode::InvalidArgument);
    CHECK(diagnostic.code == AssetDiagnosticCode::CorruptPackage);

    // 1(상주) 덮기와 없는 id remove — NotFound가 먼저다.
    const AssetId unknown[] = {FixedId(77)};
    CHECK(EntryErrorOf(entries.Add(busy.View(), Span<const AssetId>(unknown))) ==
          ErrorCode::NotFound);

    // 3(대상 2를 빼는 묶음)이 경로 /Game/P1 — 불변식(InvalidArgument)이 먼저다.
    Array<CookedManifestEntry> invalid(env.allocator);
    REQUIRE(EntryCopies(entries.rig.scene, {3}, invalid));
    REQUIRE(invalid[0].pathHint.TryAssign("/Game/P1"));
    const AssetId two[] = {FixedId(2)};
    CHECK(EntryErrorOf(entries.Add(invalid.View(), Span<const AssetId>(two))) ==
          ErrorCode::InvalidArgument);
    CHECK(entries.Count() == 2);
}

// 문맥 오류: 초기화 전 InvalidArgument, 다른 스레드 WrongThread, 콜백 안 WrongContext, Shutdown 뒤
// ShuttingDown.
TEST(AssetLoaderEntries_ContextErrors) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EntryRig entries(env);
    entries.rig.scene.Add(1);
    entries.rig.scene.Add(2);
    REQUIRE(entries.rig.Cook());
    REQUIRE(EntryPartialManifest(entries.rig.scene, {1}, entries.initial));
    entries.rig.config.manifest = &entries.initial;

    Array<CookedManifestEntry> two(env.allocator);
    REQUIRE(EntryCopies(entries.rig.scene, {2}, two));
    {
        AssetLoader unstarted(entries.rig.config);
        CHECK(unstarted.PrepareAddEntries(two.View(), {}).Error() == ErrorCode::InvalidArgument);
    }

    struct AddingPostLoad final : AssetPostLoadHandler {
        void PostLoad(ObjectHandle, AssetId) noexcept override {
            auto prepared = loader->PrepareAddEntries(add, {});
            error = prepared ? ErrorCode::None : prepared.Error();
        }

        AssetLoader* loader = nullptr;
        Span<const CookedManifestEntry> add;
        ErrorCode error = ErrorCode::None;
    } adding;
    adding.add = two.View();
    entries.rig.config.postLoad = &adding;
    REQUIRE(entries.rig.Start());
    adding.loader = entries.rig.loader.Get();
    CHECK(entries.Load(1) == AssetLoadState::Succeeded);
    CHECK(adding.error == ErrorCode::WrongContext);

    struct OffThread {
        AssetLoader* loader = nullptr;
        Span<const CookedManifestEntry> add;
        ErrorCode error = ErrorCode::None;
    } off{entries.rig.loader.Get(), two.View()};
    platform::Thread thread;
    REQUIRE(thread.Start(
                [](void* context) noexcept {
                    auto& state = *static_cast<OffThread*>(context);
                    auto prepared = state.loader->PrepareAddEntries(state.add, {});
                    state.error = prepared ? ErrorCode::None : prepared.Error();
                },
                &off) == platform::ThreadStatus::Success);
    REQUIRE(thread.Join() == platform::ThreadStatus::Success);
    CHECK(off.error == ErrorCode::WrongThread);
    CHECK(entries.Count() == 1);

    REQUIRE(entries.rig.loader->Shutdown());
    CHECK(entries.rig.loader->PrepareAddEntries(two.View(), {}).Error() == ErrorCode::ShuttingDown);
}

// 할당 실패 주입: 준비의 어느 할당이 실패해도 그 오류이고 표·색인은 그대로이며 준비 묶음이 남지
// 않는다(다음 준비가 Fatal 없이 된다). Abandon은 표를 바꾸지 않고 새지 않는다.
TEST(AssetLoaderEntries_AllocationFailureLeavesTable) {
    AssetEnv env;
    REQUIRE(env.Ready());
    test::NFailAllocator failing(env.allocator);
    EntryRig entries(env);
    entries.rig.scene.Add(1);
    entries.rig.scene.Add(2);
    entries.rig.scene.Add(3);
    entries.rig.scene.Hard(2, 3);
    entries.allocator = &failing;
    REQUIRE(entries.Start({1, 3}));

    Array<CookedManifestEntry> add(env.allocator);
    REQUIRE(EntryCopies(entries.rig.scene, {2}, add));
    REQUIRE(EntryChanged(entries.rig.scene, 1, 90, add));
    bool succeeded = false;
    uint32 failures = 0;
    for (uint64 attempt = 1; attempt <= 200 && !succeeded; ++attempt) {
        failing.FailOnAttempt(attempt);
        auto prepared = entries.rig.loader->PrepareAddEntries(add.View(), {});
        failing.DisableFailure();
        if (prepared) {
            succeeded = true;
            entries.rig.loader->CommitAddEntries();
            continue;
        }

        ++failures;
        CHECK(prepared.Error() == ErrorCode::OutOfMemory);
        CHECK(entries.Count() == 2);
        CHECK(entries.IndexOf(2) == AssetLoaderNoEntry);
        CHECK(entries.rig.loader->FindByPath("/Game/P2").Error() == ErrorCode::NotFound);
        CHECK(entries.rig.loader->EntryAt(0)->cookKey == entries.rig.scene.EntryOf(1).cookKey);
    }

    CHECK(succeeded);
    CHECK(failures > 0);
    CHECK(entries.Count() == 3);
    CHECK(entries.rig.loader->FindByPath("/Game/P2").Value() == FixedId(2));
    CHECK(entries.Load(2) == AssetLoadState::Succeeded);

    // Abandon은 표를 바꾸지 않는다. 두 번째 되풀이부터 산 할당 수가 늘지 않는다(준비 묶음이 새지
    // 않는다 — 첫 준비가 늘린 표 용량은 남는다).
    EntryLiveAllocator live(env.allocator);
    EntryRig counted(env);
    counted.rig.scene.Add(1);
    counted.rig.scene.Add(2);
    counted.allocator = &live;
    REQUIRE(counted.Start({1}));
    Array<CookedManifestEntry> more(env.allocator);
    REQUIRE(EntryCopies(counted.rig.scene, {2}, more));
    int64 after[2] = {};
    for (int64& value : after) {
        REQUIRE(counted.rig.loader->PrepareAddEntries(more.View(), {}));
        counted.rig.loader->AbandonAddEntries();
        value = live.live;
        CHECK(counted.Count() == 1);
        CHECK(counted.IndexOf(2) == AssetLoaderNoEntry);
    }

    CHECK(after[0] == after[1]);
}

// 소유 항목 해제: 빌린 칸을 덮으면 소유 항목 하나가 생기고, 다시 덮으면 옛 소유 항목을 놓으며,
// remove하면 놓는다(산 할당 수 대조).
TEST(AssetLoaderEntries_OwnedEntriesAreReleased) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EntryLiveAllocator live(env.allocator);
    EntryRig entries(env);
    entries.rig.scene.Add(1);
    entries.rig.scene.Add(2);
    entries.allocator = &live;
    REQUIRE(entries.Start({1, 2}));

    Array<CookedManifestEntry> first(env.allocator);
    REQUIRE(EntryChanged(entries.rig.scene, 2, 101, first));
    REQUIRE(entries.Add(first.View()));
    const int64 afterFirst = live.live;
    CHECK(entries.rig.loader->EntryAt(1) != &entries.initial.entries[1]);

    Array<CookedManifestEntry> second(env.allocator);
    REQUIRE(EntryChanged(entries.rig.scene, 2, 102, second));
    REQUIRE(entries.Add(second.View()));
    CHECK(live.live == afterFirst);
    CHECK(entries.rig.loader->EntryAt(1)->cookKey == ManifestDigestOf(102));

    const AssetId two[] = {FixedId(2)};
    REQUIRE(entries.Add({}, Span<const AssetId>(two)));
    CHECK(live.live < afterFirst);
    // 빌린 칸 덮기는 매니페스트 항목을 건드리지 않는다.
    CHECK(entries.initial.entries[1].cookKey == entries.rig.scene.EntryOf(2).cookKey);
}

// worker가 항목 포인터를 쥔 job을 가진 동안 표 포인터 배열이 다시 할당되는 추가를 해도 그 job은
// 같은 항목으로 끝난다(gate — 소유 항목 주소 불변).
TEST(AssetLoaderEntries_TableGrowsWhileWorkerHoldsEntry) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EntryRig entries(env);
    for (uint64 id = 1; id <= 40; ++id) {
        entries.rig.scene.Add(id);
    }

    REQUIRE(entries.Start({1}));
    // 1을 소유 항목으로 바꾼 뒤 로드를 worker 앞에서 멈춘다.
    Array<CookedManifestEntry> owned(env.allocator);
    REQUIRE(EntryChanged(entries.rig.scene, 1, 110, owned));
    REQUIRE(entries.Add(owned.View()));
    const CookedManifestEntry* held = entries.rig.loader->EntryAt(0);
    entries.rig.worker.hold = true;
    const AssetLoadHandle handle = entries.rig.Request(1);
    for (uint32 round = 0; round < 4 && entries.rig.worker.pending.IsEmpty(); ++round) {
        REQUIRE(entries.rig.loader->Pump());
    }

    REQUIRE(!entries.rig.worker.pending.IsEmpty());
    Array<CookedManifestEntry> many(env.allocator);
    for (uint64 id = 2; id <= 40; ++id) {
        REQUIRE(EntryCopies(entries.rig.scene, {id}, many));
    }

    REQUIRE(entries.Add(many.View()));
    CHECK(entries.Count() == 40);
    CHECK(entries.rig.loader->EntryAt(0) == held);
    entries.rig.worker.hold = false;
    entries.rig.worker.RunAll();
    REQUIRE(entries.rig.PumpUntilSettled());
    CHECK(entries.rig.StateOf(handle) == AssetLoadState::Succeeded);
    CHECK(entries.Load(40) == AssetLoadState::Succeeded);
}

// worker 단계에서 버린 작업: worker가 작업을 쥔 동안 Release하면 칸은 Draining이고 덮기는 Busy다.
// worker를 돌리고 Pump하면 Free다(gate).
TEST(AssetLoaderEntries_WorkerStageAbandonDrains) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EntryRig entries(env);
    entries.rig.scene.Add(1);
    REQUIRE(entries.Start({1}));
    entries.rig.worker.hold = true;
    const AssetLoadHandle handle = entries.rig.Request(1);
    for (uint32 round = 0; round < 4 && entries.rig.worker.pending.IsEmpty(); ++round) {
        REQUIRE(entries.rig.loader->Pump());
    }

    REQUIRE(!entries.rig.worker.pending.IsEmpty());
    REQUIRE(entries.rig.loader->Release(handle));
    REQUIRE(entries.rig.loader->Pump());
    CHECK(entries.rig.loader->EntryReplaceState(FixedId(1)) == AssetEntryReplaceState::Draining);
    Array<CookedManifestEntry> changed(env.allocator);
    REQUIRE(EntryChanged(entries.rig.scene, 1, 71, changed));
    CHECK(EntryErrorOf(entries.Add(changed.View())) == ErrorCode::Busy);

    entries.rig.worker.RunAll();
    entries.rig.worker.hold = false;
    REQUIRE(entries.rig.PumpUntilSettled());
    CHECK(entries.rig.loader->EntryReplaceState(FixedId(1)) == AssetEntryReplaceState::Free);
    CHECK(entries.Add(changed.View()));
    CHECK(entries.Load(1) == AssetLoadState::Succeeded);
}

// 실패한 단위의 남은 작업: 같은 단위의 다른 패키지 IO가 실패해 단위가 Failed가 되고 요청을 놓아도
// 아직 IO에 있는 패키지 칸은 Draining이다(실패한 패키지 칸은 Free). IO를 내보내면 Free다.
TEST(AssetLoaderEntries_FailedUnitDrainsRemainingJob) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EntryRig entries(env);
    entries.rig.scene.Add(1);
    entries.rig.scene.Add(2);
    entries.rig.scene.Hard(1, 2);
    REQUIRE(entries.Start({1, 2}));
    const StringView failingPath = entries.rig.scene.PathOf(2);
    REQUIRE(entries.rig.io.FindFile(failingPath) != nullptr);
    entries.rig.io.FindFile(failingPath)->completeError = ErrorCode::IoError;
    entries.rig.io.hold = true;
    const AssetLoadHandle handle = entries.rig.Request(1);
    for (uint32 round = 0; round < 4 && entries.rig.io.held.Size() < 2; ++round) {
        REQUIRE(entries.rig.loader->Pump());
    }

    REQUIRE(entries.rig.io.held.Size() == 2);
    REQUIRE(entries.rig.io.CompletePath(failingPath));
    for (uint32 round = 0; round < 4 && entries.rig.StateOf(handle) == AssetLoadState::Pending;
         ++round) {
        REQUIRE(entries.rig.loader->Pump());
    }

    REQUIRE(entries.rig.StateOf(handle) == AssetLoadState::Failed);
    REQUIRE(entries.rig.loader->Release(handle));
    REQUIRE(entries.rig.loader->Pump());
    CHECK(entries.rig.io.held.Size() == 1);
    CHECK(entries.rig.loader->EntryReplaceState(FixedId(1)) == AssetEntryReplaceState::Draining);
    CHECK(entries.rig.loader->EntryReplaceState(FixedId(2)) == AssetEntryReplaceState::Free);
    Array<CookedManifestEntry> changed(env.allocator);
    REQUIRE(EntryChanged(entries.rig.scene, 1, 72, changed));
    CHECK(EntryErrorOf(entries.Add(changed.View())) == ErrorCode::Busy);

    entries.rig.io.hold = false;
    entries.rig.io.Complete();
    REQUIRE(entries.rig.PumpUntilSettled());
    CHECK(entries.rig.loader->EntryReplaceState(FixedId(1)) == AssetEntryReplaceState::Free);
    CHECK(entries.Add(changed.View()));
}

// 버린 단위의 IO가 남은 채 같은 id를 다시 요청하면 칸은 Held(새 단위)이고, 새 단위가 공개된 뒤
// 퇴출해도 옛 IO가 남아 있으면 Draining이다. 옛 IO를 내보내면 Free다.
TEST(AssetLoaderEntries_RerequestWhileAbandonedIoRemains) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EntryRig entries(env);
    entries.rig.scene.Add(1);
    REQUIRE(entries.Start({1}));
    entries.rig.io.hold = true;
    const AssetLoadHandle first = entries.rig.Request(1);
    REQUIRE(entries.rig.loader->Pump());
    REQUIRE(entries.rig.io.held.Size() == 1);
    REQUIRE(entries.rig.loader->Release(first));
    REQUIRE(entries.rig.loader->Pump());
    REQUIRE(entries.rig.loader->EntryReplaceState(FixedId(1)) == AssetEntryReplaceState::Draining);

    const AssetLoadHandle second = entries.rig.Request(1);
    for (uint32 round = 0; round < 4 && entries.rig.io.held.Size() < 2; ++round) {
        REQUIRE(entries.rig.loader->Pump());
    }

    REQUIRE(entries.rig.io.held.Size() == 2);
    CHECK(entries.rig.loader->EntryReplaceState(FixedId(1)) == AssetEntryReplaceState::Held);
    // 새 단위의 IO(뒤)만 내보낸다.
    TestPackageIo::Held newest = entries.rig.io.held[1];
    REQUIRE(entries.rig.io.held.TryRemoveAt(1));
    newest.read->complete(*newest.read, newest.result);
    for (uint32 round = 0; round < 16 && entries.rig.StateOf(second) == AssetLoadState::Pending;
         ++round) {
        REQUIRE(entries.rig.loader->Pump());
    }

    REQUIRE(entries.rig.StateOf(second) == AssetLoadState::Succeeded);
    CHECK(entries.rig.loader->EntryReplaceState(FixedId(1)) == AssetEntryReplaceState::Held);
    Array<AssetLoaderPublished> published(env.allocator);
    REQUIRE(entries.rig.loader->TakePublished(published));
    const AssetId one[] = {FixedId(1)};
    REQUIRE(entries.rig.loader->RetirePublished(Span<const AssetId>(one)));
    CHECK(entries.rig.loader->EntryReplaceState(FixedId(1)) == AssetEntryReplaceState::Draining);
    for (const AssetLoaderPublished& record : published) {
        const uint32 slots[] = {record.slot};
        CHECK(entries.rig.loader->ReleaseRetired(Span<const uint32>(slots)));
    }

    entries.rig.io.hold = false;
    entries.rig.io.Complete();
    REQUIRE(entries.rig.PumpUntilSettled());
    CHECK(entries.rig.loader->EntryReplaceState(FixedId(1)) == AssetEntryReplaceState::Free);
}

// remove가 없으면 남는 표를 훑지 않는다(계수 그대로). remove가 있는 준비는 한 번 훑고, remove 대상
// 판정(NotFound)에서 끝난 준비는 훑지 않는다.
TEST(AssetLoaderEntries_InvariantScanOnlyWithRemove) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EntryRig entries(env);
    entries.rig.scene.Add(1);
    entries.rig.scene.Add(2);
    entries.rig.scene.Add(3);
    REQUIRE(entries.Start({1, 2}));
    auto scans = [&]() noexcept {
        AssetLoaderSnapshot snapshot(env.allocator);
        return entries.rig.loader->Describe(snapshot) ? snapshot.entryInvariantScans
                                                      : NumericLimits<uint64>::Max();
    };
    CHECK(scans() == 0);
    REQUIRE(entries.AddIds({3}));
    Array<CookedManifestEntry> changed(env.allocator);
    REQUIRE(EntryChanged(entries.rig.scene, 1, 73, changed));
    REQUIRE(entries.Add(changed.View()));
    CHECK(scans() == 0);
    const AssetId unknown[] = {FixedId(77)};
    CHECK(EntryErrorOf(entries.Add({}, Span<const AssetId>(unknown))) == ErrorCode::NotFound);
    CHECK(scans() == 0);
    const AssetId two[] = {FixedId(2)};
    REQUIRE(entries.Add({}, Span<const AssetId>(two)));
    CHECK(scans() == 1);
}

// 남는 항목의 bundle 구성원을 빼면 InvalidArgument(MissingDependency)다. 참조자도 같은 묶음에서
// 빼면 된다.
TEST(AssetLoaderEntries_RemovingBundleMemberRejected) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EntryRig entries(env);
    entries.rig.scene.Add(1);
    entries.rig.scene.Add(2);
    REQUIRE(entries.Start({1, 2}));
    Array<CookedManifestEntry> primary(env.allocator);
    REQUIRE(EntryChanged(entries.rig.scene, 1, 42, primary));
    primary[0].flags |= static_cast<uint32>(CookedManifestFlags::PrimaryAsset);
    REQUIRE(primary[0].dependencies.TryPushBack({FixedId(2), PackageDependencyKind::Soft}));
    auto bundle = primary[0].bundles.TryEmplaceBack(env.allocator);
    REQUIRE(bundle);
    REQUIRE(bundle.Value()->name.TryAssign("Main"));
    REQUIRE(bundle.Value()->members.TryPushBack(FixedId(2)));
    REQUIRE(entries.Add(primary.View()));

    const AssetId two[] = {FixedId(2)};
    AssetDiagnostic diagnostic;
    CHECK(EntryErrorOf(entries.Add({}, Span<const AssetId>(two), &diagnostic)) ==
          ErrorCode::InvalidArgument);
    CHECK(diagnostic.code == AssetDiagnosticCode::MissingDependency);
    CHECK(diagnostic.asset == FixedId(1));
    CHECK(diagnostic.related == FixedId(2));
    CHECK(entries.IndexOf(2) == 1);

    const AssetId both[] = {FixedId(1), FixedId(2)};
    REQUIRE(entries.Add({}, Span<const AssetId>(both)));
    CHECK(entries.IndexOf(1) == AssetLoaderNoEntry);
    CHECK(entries.IndexOf(2) == AssetLoaderNoEntry);
}

// 할당 실패 주입(remove를 섞은 묶음, 빈 칸 재사용 묶음): 어느 할당이 실패해도 그 오류이고 표·색인은
// 그대로다.
TEST(AssetLoaderEntries_AllocationFailureWithRemoveAndReuse) {
    AssetEnv env;
    REQUIRE(env.Ready());
    test::NFailAllocator failing(env.allocator);
    EntryRig entries(env);
    entries.rig.scene.Add(1);
    entries.rig.scene.Add(2);
    entries.rig.scene.Add(3);
    entries.allocator = &failing;
    REQUIRE(entries.Start({1, 2, 3}));

    auto inject = [&](Span<const CookedManifestEntry> add, Span<const AssetId> remove,
                      auto&& unchanged) noexcept {
        uint32 failures = 0;
        for (uint64 attempt = 1; attempt <= 300; ++attempt) {
            failing.FailOnAttempt(attempt);
            auto prepared = entries.rig.loader->PrepareAddEntries(add, remove);
            failing.DisableFailure();
            if (prepared) {
                entries.rig.loader->CommitAddEntries();
                return failures > 0;
            }

            ++failures;
            CHECK(prepared.Error() == ErrorCode::OutOfMemory);
            CHECK(unchanged());
        }

        return false;
    };

    Array<CookedManifestEntry> changed(env.allocator);
    REQUIRE(EntryChanged(entries.rig.scene, 1, 91, changed));
    const AssetId two[] = {FixedId(2)};
    const ContentHash original = entries.rig.scene.EntryOf(1).cookKey;
    CHECK(inject(changed.View(), Span<const AssetId>(two), [&]() noexcept {
        return entries.Count() == 3 && entries.IndexOf(2) == 1 &&
               entries.rig.loader->EntryAt(0)->cookKey == original &&
               entries.rig.loader->FindByPath("/Game/P2").IsOk();
    }));
    CHECK(entries.IndexOf(2) == AssetLoaderNoEntry);
    CHECK(entries.rig.loader->EntryAt(0)->cookKey == ManifestDigestOf(91));

    Array<CookedManifestEntry> again(env.allocator);
    REQUIRE(EntryCopies(entries.rig.scene, {2}, again));
    CHECK(inject(again.View(), {}, [&]() noexcept {
        return entries.Count() == 3 && entries.IndexOf(2) == AssetLoaderNoEntry &&
               entries.rig.loader->FindByPath("/Game/P2").Error() == ErrorCode::NotFound;
    }));
    CHECK(entries.IndexOf(2) == 1);
    CHECK(entries.Count() == 3);
    CHECK(entries.Load(2) == AssetLoadState::Succeeded);
}

namespace {

constexpr uint64 EntryModelIds = 12;
constexpr uint32 EntryModelRounds = 400;
constexpr uint64 EntryModelSeed = 0xA55E7E17u;
// 경로 풀 크기다(작아야 충돌이 자주 난다). 처음 항목 1의 경로(/Game/P1)는 키 EntryModelKeys다.
constexpr uint32 EntryModelKeys = 24;

// 단순 모델: id마다 산 여부·칸·경로 키·cookKey 값(0 = 장면 원래 값)이다.
struct EntryModel {
    bool present[EntryModelIds + 1] = {};
    uint32 slot[EntryModelIds + 1] = {};
    uint32 key[EntryModelIds + 1] = {};
    uint8 cook[EntryModelIds + 1] = {};
    uint32 count = 0;
};

bool EntryModelPath(uint32 key, bool upper, StringBuilderBase& out) noexcept {
    out.Clear();
    if (key == EntryModelKeys) {
        return out.TryAppend(upper ? "/Game/P1" : "/game/p1").IsOk();
    }

    return out.TryAppendFormat(upper ? "/Game/K{}" : "/game/k{}", key).IsOk();
}

} // namespace

// 무작위 묶음(고정 seed): 덧붙이기·덮기(경로 옮기기·cookKey 바꾸기)·빼기·빈 칸 재사용을 섞어 수백
// 번 하고, 매번 결과(성공·NotFound·AlreadyExists)와 표(칸 수, 모든 id의 칸·항목, 모든 경로 키의
// FindByPath)를 단순 모델과 대조한다(키 순서 병합·빈 칸 색인 회귀).
TEST(AssetLoaderEntries_RandomBatchesMatchModel) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EntryRig entries(env);
    for (uint64 id = 1; id <= EntryModelIds; ++id) {
        entries.rig.scene.Add(id);
    }

    REQUIRE(entries.Start({1}));
    EntryModel model;
    for (uint32& slot : model.slot) {
        slot = AssetLoaderNoEntry;
    }

    model.present[1] = true;
    model.slot[1] = 0;
    model.key[1] = EntryModelKeys;
    model.count = 1;
    RandomStream random(EntryModelSeed);
    StringBuilder<64> path(env.allocator);
    uint32 successes = 0;
    uint32 conflicts = 0;
    uint32 missing = 0;
    for (uint32 round = 0; round < EntryModelRounds; ++round) {
        Array<CookedManifestEntry> add(env.allocator);
        uint64 addIds[3] = {};
        uint32 addKeys[3] = {};
        uint8 addCooks[3] = {};
        uint32 addCount = 0;
        const uint32 wantAdds = random.NextUInt32Below(4);
        for (uint32 pick = 0; pick < wantAdds; ++pick) {
            const uint64 id = 1 + random.NextUInt32Below(static_cast<uint32>(EntryModelIds));
            bool taken = false;
            for (uint32 index = 0; index < addCount; ++index) {
                taken = taken || addIds[index] == id;
            }

            if (taken) {
                continue;
            }

            const uint32 key = random.NextUInt32Below(EntryModelKeys);
            const uint8 cook = random.NextUInt32Below(2) == 0
                                   ? model.cook[id]
                                   : static_cast<uint8>(1 + random.NextUInt32Below(250));
            REQUIRE(EntryCopies(entries.rig.scene, {id}, add));
            REQUIRE(EntryModelPath(key, random.NextUInt32Below(2) == 0, path));
            REQUIRE(add[addCount].pathHint.TryAssign(path.View()));
            if (cook != 0) {
                add[addCount].cookKey = ManifestDigestOf(cook);
            }

            addIds[addCount] = id;
            addKeys[addCount] = key;
            addCooks[addCount] = cook;
            ++addCount;
        }

        AssetId remove[2] = {};
        uint64 removeNumbers[2] = {};
        uint32 removeCount = 0;
        const uint32 wantRemoves = random.NextUInt32Below(3);
        for (uint32 pick = 0; pick < wantRemoves; ++pick) {
            const uint64 id = 1 + random.NextUInt32Below(static_cast<uint32>(EntryModelIds));
            bool taken = false;
            for (uint32 index = 0; index < addCount; ++index) {
                taken = taken || addIds[index] == id;
            }

            for (uint32 index = 0; index < removeCount; ++index) {
                taken = taken || remove[index] == FixedId(id);
            }

            if (!taken) {
                removeNumbers[removeCount] = id;
                remove[removeCount++] = FixedId(id);
            }
        }

        // 모델의 기대 결과: 빠진 remove 대상 NotFound → 결과 표의 경로 키 겹침 AlreadyExists.
        ErrorCode expected = ErrorCode::None;
        bool present[EntryModelIds + 1] = {};
        uint32 key[EntryModelIds + 1] = {};
        for (uint64 id = 1; id <= EntryModelIds; ++id) {
            present[id] = model.present[id];
            key[id] = model.key[id];
        }

        for (uint32 index = 0; index < removeCount; ++index) {
            const uint64 id = removeNumbers[index];
            if (!present[id]) {
                expected = ErrorCode::NotFound;
            }

            present[id] = false;
        }

        for (uint32 index = 0; index < addCount; ++index) {
            present[addIds[index]] = true;
            key[addIds[index]] = addKeys[index];
        }

        if (expected == ErrorCode::None) {
            for (uint64 left = 1; left <= EntryModelIds; ++left) {
                for (uint64 right = left + 1; right <= EntryModelIds; ++right) {
                    if (present[left] && present[right] && key[left] == key[right]) {
                        expected = ErrorCode::AlreadyExists;
                    }
                }
            }
        }

        const auto result =
            entries.Add(add.View(), Span<const AssetId>(remove, removeCount), nullptr);
        REQUIRE(EntryErrorOf(result) == expected);
        if (expected == ErrorCode::None) {
            ++successes;
            for (uint32 index = 0; index < addCount; ++index) {
                const uint64 id = addIds[index];
                if (model.slot[id] == AssetLoaderNoEntry) {
                    model.slot[id] = model.count++;
                }

                model.present[id] = true;
                model.key[id] = addKeys[index];
                model.cook[id] = addCooks[index];
            }

            for (uint32 index = 0; index < removeCount; ++index) {
                model.present[removeNumbers[index]] = false;
            }
        } else if (expected == ErrorCode::AlreadyExists) {
            ++conflicts;
        } else {
            ++missing;
        }

        REQUIRE(entries.Count() == model.count);
        for (uint64 id = 1; id <= EntryModelIds; ++id) {
            const uint32 slot = entries.IndexOf(id);
            REQUIRE(slot == (model.present[id] ? model.slot[id] : AssetLoaderNoEntry));
            if (model.present[id]) {
                const ContentHash cook = model.cook[id] == 0 ? entries.rig.scene.EntryOf(id).cookKey
                                                             : ManifestDigestOf(model.cook[id]);
                REQUIRE(entries.rig.loader->EntryAt(slot)->cookKey == cook);
            }
        }

        for (uint32 candidate = 0; candidate <= EntryModelKeys; ++candidate) {
            REQUIRE(EntryModelPath(candidate, true, path));
            uint64 holder = 0;
            for (uint64 id = 1; id <= EntryModelIds; ++id) {
                if (model.present[id] && model.key[id] == candidate) {
                    holder = id;
                }
            }

            auto found = entries.rig.loader->FindByPath(path.View());
            if (holder == 0) {
                REQUIRE(found.Error() == ErrorCode::NotFound);
            } else {
                REQUIRE(found && found.Value() == FixedId(holder));
            }
        }
    }

    // 세 결과가 모두 충분히 나왔다(seed가 바뀌어 덮임이 줄면 실패한다).
    CHECK(successes > EntryModelRounds / 4);
    CHECK(conflicts > EntryModelRounds / 20);
    CHECK(missing > EntryModelRounds / 20);
}

namespace {

// 자식 프로세스 probe다(22.4절 1): 준비 묶음이 있는 동안 두 번째 Prepare·Request, 준비 묶음 없는
// Commit·Abandon은 Fatal이다. 돌아오면 검출이 빠졌다는 뜻이라 0을 돌려준다.
int EntryBatchFatalProbe(int argc, const char* const* argv) noexcept {
    rocks::test::PrepareFatalTestProcess();
    constexpr int ScenarioArgument = 3;
    if (argc <= ScenarioArgument) {
        return 5;
    }

    AssetEnv env;
    if (!env.Ready()) {
        return 2;
    }

    EntryRig entries(env);
    entries.rig.scene.Add(1);
    entries.rig.scene.Add(2);
    if (!entries.Start({1})) {
        return 3;
    }

    Array<CookedManifestEntry> two(env.allocator);
    if (!EntryCopies(entries.rig.scene, {2}, two)) {
        return 4;
    }

    const StringView scenario(argv[ScenarioArgument]);
    if (scenario == StringView("commit-without-batch")) {
        entries.rig.loader->CommitAddEntries();
        return 0;
    }

    if (scenario == StringView("abandon-without-batch")) {
        entries.rig.loader->AbandonAddEntries();
        return 0;
    }

    if (!entries.rig.loader->PrepareAddEntries(two.View(), {})) {
        return 6;
    }

    if (scenario == StringView("prepare-twice")) {
        (void)entries.rig.loader->PrepareAddEntries(two.View(), {});
    } else {
        (void)entries.rig.Request(1);
    }

    return 0;
}

const bool EntryBatchProbeRegistered =
    rocks::test::RegisterProcessProbe("asset-loader-entries", &EntryBatchFatalProbe);

bool EntryBatchProbeFails(const char* scenario, const char* message) noexcept {
    char executable[4096];
    usize executableBytes = 0;
    if (!platform::GetExecutablePath(executable, sizeof(executable), executableBytes)) {
        return false;
    }

    const platform::ProcessArgument arguments[] = {
        {"--process-probe", 15}, {"asset-loader-entries", 20}, {scenario, strlen(scenario)}};
    platform::ProcessStartInfo info;
    info.executable = executable;
    info.executableBytes = executableBytes;
    info.arguments = arguments;
    info.argumentCount = 3;
    info.output = platform::ProcessStreamMode::Null;
    info.error = platform::ProcessStreamMode::Pipe;
    static char error[4096];
    platform::ProcessRunOptions options;
    options.error = error;
    options.errorCapacity = sizeof(error) - 1;
    const platform::ProcessRunResult run = platform::RunProcess(info, options);
    if (!run.status || run.timedOut) {
        return false;
    }

    error[run.errorBytes < sizeof(error) ? run.errorBytes : sizeof(error) - 1] = '\0';
    const bool abnormal = run.exit.kind != platform::ProcessExitKind::Exited || run.exit.code != 0;
    return abnormal && strstr(error, message) != nullptr;
}

} // namespace

// 준비 묶음 계약 위반은 Fatal이다(죽음 시험).
TEST(AssetLoaderEntries_BatchContractViolationsAreFatal) {
    if (!rocks::test::ProcessSpawnExpected()) {
        return;
    }

    REQUIRE(EntryBatchProbeRegistered);
    CHECK(EntryBatchProbeFails("prepare-twice", "AddEntries batch is prepared"));
    CHECK(EntryBatchProbeFails("request-during-batch", "AddEntries batch is prepared"));
    CHECK(
        EntryBatchProbeFails("commit-without-batch", "CommitAddEntries without a prepared batch"));
    CHECK(EntryBatchProbeFails("abandon-without-batch",
                               "AbandonAddEntries without a prepared batch"));
}

} // namespace loader_entry_tests_file
