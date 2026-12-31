#include "ManagerTestSupport.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetTestFixtures/TestAssets.generated.h>
#include <Localization/CultureTag.h>
#include <TestSupport/NFailAllocator.h>

// AssetManager PrimaryAsset·bundle 시험이다(Docs/Design/AssetSystem 10.1절 5·11.7절 10):
// bundle 구성원 함께 로드·caseless 이름·bundle 사이 중복 제거·lease 묶음, 오류(PrimaryAsset
// 아님·없는 bundle· 매니페스트에 없음·AlreadyRegistered·lane), 처음 실패, 먼저 놓은 묶음 티켓·scope
// Revoke, 용량 추정.
using namespace rocks;
namespace manager_primary_tests_file {

using namespace rocks::asset_test;

namespace {

constexpr usize CorruptOffset = 70;

// 1(PrimaryAsset)은 2를 Soft로, 3을 Hard로 가리킨다. bundle: Empty{}, Gameplay{2, 3}, Visual{2}.
bool CookPrimaryScene(ManagerRig& rig) noexcept {
    rig.scene.Add(1).soft = 2;
    rig.scene.Add(2);
    rig.scene.Add(3);
    rig.scene.Hard(1, 3);
    if (!rig.Cook()) {
        return false;
    }

    CookedManifestEntry& entry = rig.scene.EntryOf(1);
    entry.flags = static_cast<uint32>(CookedManifestFlags::PrimaryAsset);
    const uint64 gameplay[] = {2, 3};
    const uint64 visual[] = {2};
    return AddBundle(entry, "Empty") && AddBundle(entry, "Gameplay", gameplay) &&
           AddBundle(entry, "Visual", visual);
}

struct PrimaryRecord {
    explicit PrimaryRecord(Allocator& allocator) noexcept : assets(allocator), lease(allocator) {
    }

    uint32 calls = 0;
    ErrorCode error = ErrorCode::None;
    AssetDiagnostic diagnostic;
    Array<AssetId> assets;
    PrimaryAssetLease lease;
};

PrimaryReadyCallback RecordPrimary(Allocator& allocator, PrimaryRecord& record) noexcept {
    auto made = PrimaryReadyCallback::TryCreate(
        allocator,
        [&record](Result<PrimaryAssetLease> lease, const AssetDiagnostic& diagnostic) noexcept {
            ++record.calls;
            record.error = lease ? ErrorCode::None : lease.Error();
            record.diagnostic = diagnostic;
            if (lease) {
                for (const AssetLease& one : lease.Value().Leases()) {
                    (void)record.assets.TryPushBack(one.Asset());
                }

                record.lease = Move(lease.Value());
            }
        });
    return made ? Move(made.Value()) : PrimaryReadyCallback();
}

bool SameAssets(const Array<AssetId>& assets, Span<const uint64> expected) noexcept {
    if (assets.Size() != expected.Size()) {
        return false;
    }

    for (usize index = 0; index < assets.Size(); ++index) {
        if (!(assets[index] == FixedId(expected[index]))) {
            return false;
        }
    }

    return true;
}

} // namespace

// bundle 로드(11.7절 10): bundle 없이는 대표와 그 Hard 의존만, 지정 bundle(caseless 이름)이면
// 구성원도 로드하고 lease 묶음은 대표 → 구성원 AssetId 순이다. bundle 사이 중복은 한 번이다. 묶음
// lease와 티켓을 놓으면 모두 Discard된다.
TEST(AssetManager_LoadPrimaryAssetWithBundles) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ManagerRig rig(env);
    REQUIRE(CookPrimaryScene(rig));
    REQUIRE(rig.Start());
    PrimaryRecord bare(env.allocator);
    PrimaryRecord visual(env.allocator);
    PrimaryRecord both(env.allocator);
    {
        auto ticket = rig.manager->LoadPrimaryAsset(FixedId(1), {});
        REQUIRE(ticket);
        REQUIRE(rig.manager->OnReady(ticket.Value(), TaskLane::Game,
                                     RecordPrimary(env.allocator, bare)));
        REQUIRE(rig.Settle());
        const uint64 expected[] = {1};
        CHECK(bare.calls == 1 && bare.error == ErrorCode::None &&
              SameAssets(bare.assets, expected));
        CHECK(rig.IsLoaded(1) && rig.IsLoaded(3) && !rig.IsLoaded(2));
    }

    {
        const StringView names[] = {"visual"};
        auto ticket = rig.manager->LoadPrimaryAsset(FixedId(1), names);
        REQUIRE(ticket);
        REQUIRE(rig.manager->OnReady(ticket.Value(), TaskLane::Game,
                                     RecordPrimary(env.allocator, visual)));
        REQUIRE(rig.Settle());
        const uint64 expected[] = {1, 2};
        CHECK(visual.calls == 1 && SameAssets(visual.assets, expected));
        CHECK(rig.IsLoaded(2));
    }

    {
        const StringView names[] = {"Visual", "GAMEPLAY", "Empty"};
        auto ticket = rig.manager->LoadPrimaryAsset(FixedId(1), names, LoadPriority::High);
        REQUIRE(ticket);
        REQUIRE(rig.manager->OnReady(ticket.Value(), TaskLane::Game,
                                     RecordPrimary(env.allocator, both)));
        REQUIRE(rig.Settle());
        const uint64 expected[] = {1, 2, 3};
        CHECK(both.calls == 1 && SameAssets(both.assets, expected));
        CHECK(both.lease.Leases().Size() == 3 && both.lease.Leases()[2].IsValid());
    }

    bare.lease = PrimaryAssetLease(env.allocator);
    visual.lease = PrimaryAssetLease(env.allocator);
    both.lease = PrimaryAssetLease(env.allocator);
    REQUIRE(rig.Pump());
    REQUIRE(rig.Pump());
    CHECK(!rig.IsLoaded(1) && !rig.IsLoaded(2) && !rig.IsLoaded(3));
    CHECK(rig.UnitCount() == 0);
}

// 오류(11.7절 10): PrimaryAsset이 아닌 항목 InvalidArgument, 없는 bundle NotFound(진단 asset =
// 대표), 매니페스트에 없는 id NotFound, 두 번째 등록 AlreadyRegistered, Game이 아닌 lane
// Unsupported.
TEST(AssetManager_LoadPrimaryAssetErrors) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ManagerRig rig(env);
    REQUIRE(CookPrimaryScene(rig));
    REQUIRE(rig.Start());
    CHECK(rig.manager->LoadPrimaryAsset(FixedId(3), {}).Error() == ErrorCode::InvalidArgument);
    AssetDiagnostic failure;
    const StringView unknown[] = {"Audio"};
    CHECK(
        rig.manager->LoadPrimaryAsset(FixedId(1), unknown, LoadPriority::Normal, nullptr, &failure)
            .Error() == ErrorCode::NotFound);
    CHECK(failure.asset == FixedId(1));
    CHECK(rig.manager->LoadPrimaryAsset(FixedId(99), {}).Error() == ErrorCode::NotFound);

    // HasBundle은 있는 이름(caseless — 구성원 없는 Empty도)을 참, 없는 이름을 거짓으로 답하고,
    // 항목의 오류는 LoadPrimaryAsset과 같다. 로드하지 않는다.
    auto hasVisual = rig.manager->HasBundle(FixedId(1), "vISUAL");
    auto hasEmpty = rig.manager->HasBundle(FixedId(1), "Empty");
    auto hasAudio = rig.manager->HasBundle(FixedId(1), "Audio");
    CHECK(hasVisual && hasVisual.Value() && hasEmpty && hasEmpty.Value());
    CHECK(hasAudio && !hasAudio.Value());
    CHECK(rig.manager->HasBundle(FixedId(3), "Visual").Error() == ErrorCode::InvalidArgument);
    CHECK(rig.manager->HasBundle(FixedId(99), "Visual").Error() == ErrorCode::NotFound);
    CHECK(!rig.IsLoaded(1));
    PrimaryRecord record(env.allocator);
    PrimaryRecord spare(env.allocator);
    auto ticket = rig.manager->LoadPrimaryAsset(FixedId(1), {});
    REQUIRE(ticket);
    CHECK(
        rig.manager->OnReady(ticket.Value(), TaskLane::Worker, RecordPrimary(env.allocator, spare))
            .Error() == ErrorCode::Unsupported);
    REQUIRE(
        rig.manager->OnReady(ticket.Value(), TaskLane::Game, RecordPrimary(env.allocator, record)));
    CHECK(rig.manager->OnReady(ticket.Value(), TaskLane::Game, RecordPrimary(env.allocator, spare))
              .Error() == ErrorCode::AlreadyRegistered);
    REQUIRE(rig.Settle());
    CHECK(record.calls == 1 && spare.calls == 0);
}

// 목록(11.7절 10): 매니페스트의 PrimaryAsset만 AssetId 순으로 준다. out의 앞 내용은 남는다. 다른
// 타입은 비고, 로드하지 않는다. 할당에 실패하면 out은 그대로다.
TEST(AssetManager_ListPrimaryAssets) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ManagerRig rig(env);
    REQUIRE(CookPrimaryScene(rig));
    rig.scene.EntryOf(3).flags = static_cast<uint32>(CookedManifestFlags::PrimaryAsset);
    REQUIRE(rig.Start());
    Array<AssetId> found(env.allocator);
    REQUIRE(found.TryPushBack(FixedId(9)));
    REQUIRE(rig.manager->ListPrimaryAssets(TestAssetType(), found));
    const uint64 expected[] = {9, 1, 3};
    CHECK(SameAssets(found, expected));
    REQUIRE(rig.manager->ListPrimaryAssets(TypeId{Guid{0x404, 0x404}}, found));
    CHECK(SameAssets(found, expected));
    CHECK(rig.manager->ListPrimaryAssets(TypeId{}, found).Error() == ErrorCode::InvalidArgument);
    // 기반 타입으로 물으면 파생도 준다.
    Array<AssetId> derived(env.allocator);
    REQUIRE(rig.manager->ListPrimaryAssets(TypeIdOf<Asset>(), derived));
    const uint64 both[] = {1, 3};
    CHECK(SameAssets(derived, both));
    CHECK(!rig.IsLoaded(1));

    test::NFailAllocator failing(env.allocator);
    Array<AssetId> none(failing);
    failing.FailOnAttempt(1);
    CHECK(rig.manager->ListPrimaryAssets(TestAssetType(), none).Error() == ErrorCode::OutOfMemory);
    CHECK(none.IsEmpty());
}

// 처음 실패(11.7절 10 — 6.2절 Hard 규칙의 엄격함): 구성원 하나가 손상이면 callback은 그 진단으로 한
// 번 끝나고 lease를 주지 않는다(받은 구성원 관심은 티켓이 놓을 때까지만).
TEST(AssetManager_LoadPrimaryAssetFirstFailure) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ManagerRig rig(env);
    REQUIRE(CookPrimaryScene(rig));
    rig.scene.FileOf(2)[CorruptOffset] ^= 0x01;
    REQUIRE(rig.Start());
    PrimaryRecord record(env.allocator);
    {
        const StringView names[] = {"Visual"};
        auto ticket = rig.manager->LoadPrimaryAsset(FixedId(1), names);
        REQUIRE(ticket);
        REQUIRE(rig.manager->OnReady(ticket.Value(), TaskLane::Game,
                                     RecordPrimary(env.allocator, record)));
        REQUIRE(rig.Settle());
        CHECK(record.calls == 1 && record.error == ErrorCode::CorruptData);
        CHECK(record.diagnostic.code == AssetDiagnosticCode::CorruptPackage &&
              record.diagnostic.asset == FixedId(2));
        CHECK(record.lease.Leases().IsEmpty());
        CHECK(rig.IsLoaded(1));
    }

    REQUIRE(rig.Pump());
    REQUIRE(rig.Pump());
    CHECK(!rig.IsLoaded(1) && !rig.IsLoaded(3));
}

// 기다려 읽는 묶음(11.7절 10): bundle 구성원까지 메모리에 두고 대표 → 구성원 순의 lease를 준다.
// 이미 상주한 것도 같고, 놓으면 모두 내려간다.
TEST(AssetManager_LoadPrimaryBlocking) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ManagerRig rig(env);
    REQUIRE(CookPrimaryScene(rig));
    REQUIRE(rig.Start());
    const StringView names[] = {"visual", "Gameplay"};
    for (uint32 round = 0; round < 2; ++round) {
        AssetLease resident;
        if (round == 1) {
            auto lease = rig.manager->LoadBlocking(RequestOf(1), "ManagerPrimaryTests.Resident");
            REQUIRE(lease);
            resident = Move(lease.Value());
        }

        AssetDiagnostic failure;
        auto loaded =
            rig.manager->LoadPrimaryBlocking(FixedId(1), names, "ManagerPrimaryTests", &failure);
        REQUIRE(loaded);
        CHECK(failure.code == AssetDiagnosticCode::None);
        Array<AssetId> assets(env.allocator);
        for (const AssetLease& one : loaded.Value().Leases()) {
            CHECK(one.IsValid());
            REQUIRE(assets.TryPushBack(one.Asset()));
        }

        const uint64 expected[] = {1, 2, 3};
        CHECK(SameAssets(assets, expected));
        CHECK(rig.IsLoaded(1) && rig.IsLoaded(2) && rig.IsLoaded(3));
        // 티켓은 남지 않는다. 묶음 lease만 붙잡는다.
        AssetManagerSnapshot snapshot(env.allocator);
        REQUIRE(rig.manager->Describe(snapshot));
        CHECK(snapshot.liveTickets == 0);
        REQUIRE(rig.Pump());
        CHECK(rig.IsLoaded(2));
        loaded.Value() = PrimaryAssetLease(env.allocator);
        resident = AssetLease();
        REQUIRE(rig.Pump());
        REQUIRE(rig.Pump());
        CHECK(!rig.IsLoaded(1) && !rig.IsLoaded(2) && !rig.IsLoaded(3));
    }

    // bundle 없이는 대표와 그 Hard 의존만이다.
    auto bare = rig.manager->LoadPrimaryBlocking(FixedId(1), {}, "ManagerPrimaryTests.Bare");
    REQUIRE(bare);
    CHECK(bare.Value().Leases().Size() == 1 && rig.IsLoaded(3) && !rig.IsLoaded(2));
}

// 기다려 읽는 묶음의 오류(11.7절 10): 인자 오류는 LoadPrimaryAsset과 같고, 구성원이 손상이면 그
// 오류와 진단을 준다. 실패하면 아무것도 붙잡지 않는다. 자리 오류는 LoadBlocking과 같다.
TEST(AssetManager_LoadPrimaryBlockingErrors) {
    constexpr const char* Site = "ManagerPrimaryTests.Errors";
    const StringView visual[] = {"Visual"};
    const StringView unknown[] = {"Audio"};
    AssetEnv env;
    REQUIRE(env.Ready());
    {
        ManagerRig rig(env);
        REQUIRE(CookPrimaryScene(rig));
        rig.scene.FileOf(2)[CorruptOffset] ^= 0x01;
        auto idle = UniquePtr<AssetManager>::TryMake(env.allocator, rig.config);
        REQUIRE(idle);
        CHECK(idle.Value()->LoadPrimaryBlocking(FixedId(1), {}, Site).Error() ==
              ErrorCode::InvalidArgument);
        REQUIRE(rig.Start());
        CHECK(rig.manager->LoadPrimaryBlocking(FixedId(3), {}, Site).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(rig.manager->LoadPrimaryBlocking(FixedId(99), {}, Site).Error() ==
              ErrorCode::NotFound);
        AssetDiagnostic failure;
        CHECK(rig.manager->LoadPrimaryBlocking(FixedId(1), unknown, Site, &failure).Error() ==
              ErrorCode::NotFound);
        CHECK(failure.asset == FixedId(1));
        CHECK(rig.manager->LoadPrimaryBlocking(FixedId(1), visual, Site, &failure).Error() ==
              ErrorCode::CorruptData);
        CHECK(failure.code == AssetDiagnosticCode::CorruptPackage && failure.asset == FixedId(2));
        REQUIRE(rig.Pump());
        REQUIRE(rig.Pump());
        CHECK(!rig.IsLoaded(1) && !rig.IsLoaded(3));

        // 준비 callback 안에서는 기다리지 못한다.
        ErrorCode inside = ErrorCode::None;
        LoadTicket other = rig.Request(3);
        auto callback = AssetReadyCallback::TryCreate(
            env.allocator, [&](Result<AssetLease>, const AssetDiagnostic&) noexcept {
                inside = rig.manager->LoadPrimaryBlocking(FixedId(1), {}, Site).Error();
            });
        REQUIRE(callback);
        REQUIRE(rig.manager->OnReady(other, TaskLane::Game, Move(callback.Value())));
        REQUIRE(rig.Settle());
        CHECK(inside == ErrorCode::WrongContext);
        REQUIRE(rig.manager->Shutdown());
        CHECK(rig.manager->LoadPrimaryBlocking(FixedId(1), {}, Site).Error() ==
              ErrorCode::ShuttingDown);
    }

    ManagerRig framed(env);
    REQUIRE(CookPrimaryScene(framed));
    framed.config.loader.inFrame = [](void*) noexcept { return true; };
    REQUIRE(framed.Start());
    CHECK(framed.manager->LoadPrimaryBlocking(FixedId(1), {}, Site).Error() ==
          ErrorCode::WrongContext);
}

// 먼저 놓은 묶음 티켓과 scope Revoke(11.7절 7·10): 끝나기 전에 놓으면 Cancelled, scope Revoke면
// ScopeClosed를 한 번 받고 구성 요청은 모두 취소된다.
TEST(AssetManager_PrimaryTicketCancelAndRevoke) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ManagerRig rig(env);
    REQUIRE(CookPrimaryScene(rig));
    REQUIRE(rig.Start());
    auto scope = rig.manager->CreateScope();
    REQUIRE(scope);
    PrimaryRecord cancelled(env.allocator);
    PrimaryRecord closed(env.allocator);
    const StringView names[] = {"Gameplay"};
    {
        auto ticket = rig.manager->LoadPrimaryAsset(FixedId(1), names);
        REQUIRE(ticket);
        REQUIRE(rig.manager->OnReady(ticket.Value(), TaskLane::Game,
                                     RecordPrimary(env.allocator, cancelled)));
        REQUIRE(rig.Pump());
    }

    auto scoped =
        rig.manager->LoadPrimaryAsset(FixedId(1), names, LoadPriority::Normal, &scope.Value());
    REQUIRE(scoped);
    REQUIRE(
        rig.manager->OnReady(scoped.Value(), TaskLane::Game, RecordPrimary(env.allocator, closed)));
    REQUIRE(scope.Value().Revoke());
    REQUIRE(rig.Settle());
    CHECK(cancelled.calls == 1 && cancelled.error == ErrorCode::Cancelled);
    CHECK(closed.calls == 1 && closed.error == ErrorCode::ScopeClosed);
    CHECK(rig.manager->LoadPrimaryAsset(FixedId(1), names, LoadPriority::Normal, &scope.Value())
              .Error() == ErrorCode::ScopeClosed);
    CHECK(!rig.IsLoaded(1) && !rig.IsLoaded(2) && !rig.IsLoaded(3));
}

// 용량 추정(계획 §24.2 audit): 대표와 지정 bundle 구성원의 Hard 전이 폐포에 대한 매니페스트 byte
// 합이고 로드하지 않는다. sidecar(스트리밍 bulk)는 bulkRawBytes가 아니라 sidecarBytes로 따로
// 센다(AS 20.1 7 — 1·3에 매니페스트 sidecar 칸을 준다).
TEST(AssetManager_EstimatePrimaryAsset) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ManagerRig rig(env);
    REQUIRE(CookPrimaryScene(rig));
    constexpr uint64 OneSidecar = 7000;
    constexpr uint64 ThreeSidecar = 500;
    rig.scene.EntryOf(1).sidecarBytes = OneSidecar;
    rig.scene.EntryOf(1).sidecarHash = ManifestDigestOf(0x71);
    rig.scene.EntryOf(3).sidecarBytes = ThreeSidecar;
    rig.scene.EntryOf(3).sidecarHash = ManifestDigestOf(0x73);
    // 선택 sidecar는 optionalSidecarBytes로 따로 센다(AS 21.1 5).
    constexpr uint64 ThreeOptional = 900;
    rig.scene.EntryOf(3).optionalSidecarBytes = ThreeOptional;
    rig.scene.EntryOf(3).optionalSidecarHash = ManifestDigestOf(0x74);
    REQUIRE(rig.Start());
    const CookedManifestEntry& one = rig.scene.EntryOf(1);
    const CookedManifestEntry& two = rig.scene.EntryOf(2);
    const CookedManifestEntry& three = rig.scene.EntryOf(3);
    auto bare = rig.manager->EstimatePrimaryAsset(FixedId(1), {});
    REQUIRE(bare);
    CHECK(bare.Value().packages == 2 &&
          bare.Value().packageBytes == one.packageBytes + three.packageBytes &&
          bare.Value().bulkRawBytes == one.bulkRawBytes + three.bulkRawBytes &&
          bare.Value().sidecarBytes == OneSidecar + ThreeSidecar &&
          bare.Value().optionalSidecarBytes == ThreeOptional);
    const StringView names[] = {"Visual", "Gameplay"};
    auto all = rig.manager->EstimatePrimaryAsset(FixedId(1), names);
    REQUIRE(all);
    CHECK(all.Value().packages == 3 &&
          all.Value().packageBytes == one.packageBytes + two.packageBytes + three.packageBytes &&
          all.Value().sidecarBytes == OneSidecar + ThreeSidecar);
    CHECK(rig.manager->EstimatePrimaryAsset(FixedId(3), {}).Error() == ErrorCode::InvalidArgument);
    CHECK(!rig.IsLoaded(1));
}

// 언어별 판(Localization 6.5절 LZ5d3b): PrimaryAsset 판정과 bundle은 원본 항목으로 보고, 요청하는
// 구성원과 Hard 의존은 판으로 바꾼다. ko에서 2의 판은 4, 3의 판은 5다 — Visual 묶음은 {1, 4}이고
// 1의 Hard 의존 3 대신 5가 로드된다. 추정도 판 항목의 byte다.
TEST(AssetManager_PrimaryAssetLocalized) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ManagerRig rig(env);
    rig.scene.Add(4);
    rig.scene.Add(5);
    REQUIRE(CookPrimaryScene(rig));
    CookedManifest& manifest = rig.scene.manifest;
    REQUIRE(AddLocalizedVariant(manifest, 2, "ko", 4));
    REQUIRE(AddLocalizedVariant(manifest, 3, "ko", 5));
    REQUIRE(rig.Start());
    auto culture = CultureTag::Parse("ko");
    REQUIRE(culture);
    REQUIRE(rig.manager->SetAssetCulture(culture.Value()));
    PrimaryRecord visual(env.allocator);
    {
        const StringView names[] = {"Visual"};
        auto ticket = rig.manager->LoadPrimaryAsset(FixedId(1), names);
        REQUIRE(ticket);
        REQUIRE(rig.manager->OnReady(ticket.Value(), TaskLane::Game,
                                     RecordPrimary(env.allocator, visual)));
        REQUIRE(rig.Settle());
    }

    const uint64 expected[] = {1, 4};
    CHECK(visual.calls == 1 && visual.error == ErrorCode::None &&
          SameAssets(visual.assets, expected));
    CHECK(rig.IsLoaded(1) && rig.IsLoaded(4) && rig.IsLoaded(5));
    CHECK(!rig.IsLoaded(2) && !rig.IsLoaded(3));

    const StringView names[] = {"Visual", "Gameplay"};
    auto all = rig.manager->EstimatePrimaryAsset(FixedId(1), names);
    REQUIRE(all);
    const CookedManifestEntry& one = rig.scene.EntryOf(1);
    const CookedManifestEntry& four = rig.scene.EntryOf(4);
    const CookedManifestEntry& five = rig.scene.EntryOf(5);
    CHECK(all.Value().packages == 3 &&
          all.Value().packageBytes == one.packageBytes + four.packageBytes + five.packageBytes);
}

} // namespace manager_primary_tests_file
