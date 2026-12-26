#include "ManagerTestSupport.h"

#include <AssetTestFixtures/TestAssets.generated.h>
#include <Localization/CultureTag.h>
#include <TestSupport/NFailAllocator.h>

// AssetManager 언어별 에셋 판 시험이다(Docs/Design/Localization 6.5절 "LZ5d3 구현 규칙", 10장
// LZ5d3b): 판으로 바뀐 요청·Hard 의존·import가 판 객체를 가리킴, 진행 중 단위는 요청 때 판, 언어를
// 바꾼 뒤 상주한 것 그대로·새 요청은 새 판, 원문 언어로 돌리면 원본, AcquireResidentLease·
// RunWhenReady 바꾸기와 NotReady, 오류(시작 전·callback 안·모르는 언어·빈 태그·Shutdown 뒤·판 표가
// 있을 때 AddEntries). 준비자 Unsupported는 ManagerPrepareTests, PrimaryAsset은
// ManagerPrimaryTests에 있다.
using namespace rocks;
namespace manager_localized_tests_file {

using namespace rocks::asset_test;

namespace {

// 1(Holder)은 2(Logo)와 5(Icon)를 Hard로 가리킨다. 2의 판은 ko 3·ja 4, 5는 판이 없다. 6(Banner)은
// 7(Leaf)을 Hard로 가리키고 7의 판은 ko 8이다.
bool CookLocalizedScene(ManagerRig& rig) noexcept {
    for (uint64 id = 1; id <= 8; ++id) {
        rig.scene.Add(id);
    }

    rig.scene.Hard(1, 2);
    rig.scene.Hard(1, 5);
    rig.scene.Hard(6, 7);
    if (!rig.Cook()) {
        return false;
    }

    CookedManifest& manifest = rig.scene.manifest;
    return AddLocalizedVariant(manifest, 2, "ja", 4) && AddLocalizedVariant(manifest, 2, "ko", 3) &&
           AddLocalizedVariant(manifest, 7, "ko", 8) &&
           ValidateCookedManifest(manifest, rig.env.allocator).IsOk();
}

CultureTag Culture(StringView text) noexcept {
    auto parsed = CultureTag::Parse(text);
    return parsed ? parsed.Value() : CultureTag{};
}

// id를 요청해 상주시키고 lease를 ready에 쥔다(티켓은 놓는다). 받은 lease의 에셋을 돌려준다(실패면
// 빈 id).
AssetId LoadResident(ManagerRig& rig, uint64 id, ReadyRecord& ready) noexcept {
    LoadTicket ticket = rig.Request(id);
    if (!ticket.IsValid() ||
        !rig.manager->OnReady(ticket, TaskLane::Game, RecordReady(rig.env.allocator, ready)) ||
        !rig.Settle() || ready.calls != 1 || ready.leases.IsEmpty()) {
        return AssetId{};
    }

    return ready.leases[ready.leases.Size() - 1].Asset();
}

// owner 에셋의 hardList가 targets 에셋 객체를 그 순서로 가리키는지다.
bool PointsTo(ManagerRig& rig, uint64 owner, Span<const uint64> targets) noexcept {
    TestAsset* asset = Pointer<TestAsset>(rig.manager->Registry(), rig.AssetObject(owner));
    if (asset == nullptr || asset->hardList.Size() != targets.Size()) {
        return false;
    }

    for (usize index = 0; index < targets.Size(); ++index) {
        if (!(asset->hardList[index] == rig.AssetObject(targets[index])) ||
            asset->hardList[index].IsNull()) {
            return false;
        }
    }

    return true;
}

// ResolveLocalizedAsset(asset)이 expected인지다.
bool ResolvedAs(ManagerRig& rig, uint64 asset, uint64 expected) noexcept {
    auto resolved = rig.manager->ResolveLocalizedAsset(FixedId(asset));
    return resolved && resolved.Value() == FixedId(expected);
}

// SourceAssetOf(asset)이 expected인지다.
bool SourceOf(ManagerRig& rig, uint64 asset, uint64 expected) noexcept {
    auto source = rig.manager->SourceAssetOf(FixedId(asset));
    return source && source.Value() == FixedId(expected);
}

} // namespace

// 요청 들머리와 Hard 의존·import(LZ5d3b): ko에서 2를 요청하면 판 3이 상주하고 lease의 Asset()은
// 3이다. 1의 Hard 의존 2는 3으로 로드되고 1의 hardList는 3의 객체를 가리킨다(판이 없는 5는 그대로).
// 원본 2는 로드되지 않는다. AcquireResidentLease(2)는 3의 lease다.
TEST(AssetManagerLocalized_RequestAndDependencies) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ManagerRig rig(env);
    REQUIRE(CookLocalizedScene(rig));
    REQUIRE(rig.Start());
    REQUIRE(rig.manager->SetAssetCulture(Culture("ko")));
    ReadyRecord logo(env.allocator);
    ReadyRecord holder(env.allocator);
    CHECK(LoadResident(rig, 2, logo) == FixedId(3));
    CHECK(rig.IsLoaded(3) && !rig.IsLoaded(2));

    CHECK(LoadResident(rig, 1, holder) == FixedId(1));
    const uint64 targets[] = {3, 5};
    CHECK(PointsTo(rig, 1, targets));
    CHECK(!rig.IsLoaded(2) && !rig.IsLoaded(4));

    auto resident = rig.manager->AcquireResidentLease(FixedId(2));
    REQUIRE(resident);
    CHECK(resident.Value().Asset() == FixedId(3));
    // 상주 객체 찾기도 판을 본다.
    auto loaded = rig.manager->FindLoadedObject(FixedId(2), StringView());
    REQUIRE(loaded);
    CHECK(loaded.Value() == rig.AssetObject(3));
    // 판이 없는 에셋·매니페스트에 없는 에셋은 그대로다.
    auto icon = rig.manager->AcquireResidentLease(FixedId(5));
    REQUIRE(icon);
    CHECK(icon.Value().Asset() == FixedId(5));
    CHECK(rig.manager->AcquireResidentLease(FixedId(99)).Error() == ErrorCode::NotFound);
    // 판 id 조회(LZ5d3c 요청): 판이 있으면 판, 없거나 모르는 id면 그대로, 판 id는 판 그대로다.
    CHECK(ResolvedAs(rig, 2, 3) && ResolvedAs(rig, 5, 5) && ResolvedAs(rig, 99, 99) &&
          ResolvedAs(rig, 3, 3));
    // 원본 id 조회: 지금 언어와 무관하게 어느 판이든 원본, 판이 아니면 그대로다.
    CHECK(SourceOf(rig, 3, 2) && SourceOf(rig, 4, 2) && SourceOf(rig, 8, 7) &&
          SourceOf(rig, 2, 2) && SourceOf(rig, 5, 5) && SourceOf(rig, 99, 99));
    // 경로 조회는 바꾸지 않는다(이름 붙인 에셋 그대로 — 원본 경로는 원본, 판 경로는 판).
    auto source = rig.manager->FindByPath(rig.scene.EntryOf(2).pathHint.View());
    auto variant = rig.manager->FindByPath(rig.scene.EntryOf(3).pathHint.View());
    REQUIRE(source && variant);
    CHECK(source.Value() == FixedId(2) && variant.Value() == FixedId(3));
}

// 타입별 언어(LZ11): 화면 ja여도 그 타입은 ko 판이고 Hard 의존도 같은 규칙이다. 다시 한 인자로
// 부르면 타입별 언어가 없어진다.
TEST(AssetManagerLocalized_TypeCultures) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ManagerRig rig(env);
    REQUIRE(CookLocalizedScene(rig));
    REQUIRE(rig.Start());
    const AssetTypeCulture korean[] = {{rig.scene.EntryOf(2).type, Culture("ko")}};
    REQUIRE(rig.manager->SetAssetCulture(Culture("ja"), Span<const AssetTypeCulture>(korean)));
    CHECK(ResolvedAs(rig, 2, 3) && ResolvedAs(rig, 7, 8));
    ReadyRecord holder(env.allocator);
    CHECK(LoadResident(rig, 1, holder) == FixedId(1));
    const uint64 targets[] = {3, 5};
    CHECK(PointsTo(rig, 1, targets));

    // 실패하면 앞 표 그대로다.
    const AssetTypeCulture unknown[] = {{rig.scene.EntryOf(2).type, Culture("qaa")}};
    CHECK(rig.manager->SetAssetCulture(Culture("ja"), Span<const AssetTypeCulture>(unknown))
              .Error() == ErrorCode::Unsupported);
    CHECK(ResolvedAs(rig, 2, 3));
    REQUIRE(rig.manager->SetAssetCulture(Culture("ja")));
    CHECK(ResolvedAs(rig, 2, 4) && ResolvedAs(rig, 7, 7));
}

// 언어 바꾸기(LZ5d3b): 상주한 ko 판은 그대로이고 ja에서 AcquireResidentLease(2)는 판 4가 상주가
// 아니라 NotReady, 새 요청은 4다. 원문 언어 en은 판이 없어 원본 2다. RunWhenReady도 바꾼 id로
// 판정한다(Fail 정책 — 4가 상주면 성공, en에서 2가 상주가 아니면 NotReady).
TEST(AssetManagerLocalized_SwitchCulture) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ManagerRig rig(env);
    REQUIRE(CookLocalizedScene(rig));
    REQUIRE(rig.Start());
    // 처음은 원본이다(빈 표).
    ReadyRecord first(env.allocator);
    CHECK(LoadResident(rig, 2, first) == FixedId(2));

    REQUIRE(rig.manager->SetAssetCulture(Culture("ko")));
    ReadyRecord korean(env.allocator);
    CHECK(LoadResident(rig, 2, korean) == FixedId(3));

    REQUIRE(rig.manager->SetAssetCulture(Culture("ja")));
    CHECK(rig.IsLoaded(2) && rig.IsLoaded(3));
    CHECK(rig.manager->AcquireResidentLease(FixedId(2)).Error() == ErrorCode::NotReady);
    uint32 ran = 0;
    auto run = DeferredRun::TryCreate(env.allocator, [&ran](const AssetLease&) noexcept { ++ran; });
    auto fail =
        DeferredFail::TryCreate(env.allocator, [](ErrorCode, const AssetDiagnostic&) noexcept {});
    REQUIRE(run && fail);
    CHECK(rig.manager
              ->RunWhenReady(FixedId(2), NotReadyPolicy::Fail, nullptr, Move(run.Value()),
                             Move(fail.Value()))
              .Error() == ErrorCode::NotReady);

    ReadyRecord japanese(env.allocator);
    CHECK(LoadResident(rig, 2, japanese) == FixedId(4));
    auto again = DeferredRun::TryCreate(env.allocator, [&ran](const AssetLease& lease) noexcept {
        ran += lease.Asset() == FixedId(4) ? 1u : 100u;
    });
    auto ignored =
        DeferredFail::TryCreate(env.allocator, [](ErrorCode, const AssetDiagnostic&) noexcept {});
    REQUIRE(again && ignored);
    auto command = rig.manager->RunWhenReady(FixedId(2), NotReadyPolicy::Fail, nullptr,
                                             Move(again.Value()), Move(ignored.Value()));
    REQUIRE(command);
    REQUIRE(rig.Settle());
    CHECK(ran == 1);

    CHECK(ResolvedAs(rig, 2, 4));
    // 원문 언어로 돌리면 판이 없어 원본이다.
    REQUIRE(rig.manager->SetAssetCulture(Culture("en")));
    CHECK(ResolvedAs(rig, 2, 2) && SourceOf(rig, 4, 2));
    auto source = rig.manager->AcquireResidentLease(FixedId(2));
    REQUIRE(source);
    CHECK(source.Value().Asset() == FixedId(2));
}

// 로드한 의존 목록(AudioSystem 3.60.4절): ko로 로드한 1의 의존은 판 3과 5다. 언어를 ja로 바꾼
// 뒤에도 같다(AcquireResidentLease(2)는 NotReady). 무효 lease는 StaleHandle, 의존이 없으면 빈
// 목록이고 out에 있던 것은 그대로다.
TEST(AssetManagerLocalized_LoadedHardDependencies) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ManagerRig rig(env);
    REQUIRE(CookLocalizedScene(rig));
    REQUIRE(rig.Start());
    REQUIRE(rig.manager->SetAssetCulture(Culture("ko")));
    ReadyRecord holder(env.allocator);
    REQUIRE(LoadResident(rig, 1, holder) == FixedId(1));
    REQUIRE(rig.manager->SetAssetCulture(Culture("ja")));
    CHECK(rig.manager->AcquireResidentLease(FixedId(2)).Error() == ErrorCode::NotReady);

    Array<AssetLease> direct(env.allocator);
    REQUIRE(rig.manager->AppendLoadedHardDependencies(holder.leases[0], direct));
    REQUIRE(direct.Size() == 2);
    // 매니페스트 의존 순서(원본 id)다.
    CHECK(direct[0].Asset() == FixedId(3) && direct[1].Asset() == FixedId(5));
    REQUIRE(rig.manager->AppendLoadedHardDependencies(direct[1], direct));
    CHECK(direct.Size() == 2);
    CHECK(rig.manager->AppendLoadedHardDependencies(AssetLease(), direct).Error() ==
          ErrorCode::StaleHandle);
    CHECK(direct.Size() == 2);
}

// ko 판으로 로드한 1을 내리고 원본 언어로 다시 로드하면, 앞 로드의 판 기록이 남지 않아 Hard 의존이
// 원본 id다.
TEST(AssetManagerLocalized_HardDependenciesAfterReload) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ManagerRig rig(env);
    REQUIRE(CookLocalizedScene(rig));
    REQUIRE(rig.Start());
    const AssetId expected[] = {FixedId(3), FixedId(2)};
    const char* const cultures[] = {"ko", "en"};
    for (usize round = 0; round < 2; ++round) {
        REQUIRE(rig.manager->SetAssetCulture(Culture(cultures[round])));
        {
            ReadyRecord holder(env.allocator);
            REQUIRE(LoadResident(rig, 1, holder) == FixedId(1));
            Array<AssetLease> direct(env.allocator);
            REQUIRE(rig.manager->AppendLoadedHardDependencies(holder.leases[0], direct));
            REQUIRE(direct.Size() == 2);
            CHECK(direct[0].Asset() == expected[round] && direct[1].Asset() == FixedId(5));
        }

        for (uint32 pump = 0; pump < 64 && rig.IsLoaded(1); ++pump) {
            REQUIRE(rig.Pump());
        }

        REQUIRE(!rig.IsLoaded(1));
    }
}

// 진행 중 단위는 요청 때 판이다(LZ5d3b 단위 쌍): ko에서 6(→ 7)을 요청한 뒤 공개 전에 ja로 바꿔도
// 6의 hardList는 ko 판 8의 객체를 가리키고 원본 7은 로드되지 않는다.
TEST(AssetManagerLocalized_InFlightKeepsCulture) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ManagerRig rig(env);
    REQUIRE(CookLocalizedScene(rig));
    REQUIRE(rig.Start());
    REQUIRE(rig.manager->SetAssetCulture(Culture("ko")));
    ReadyRecord banner(env.allocator);
    LoadTicket ticket = rig.Request(6);
    REQUIRE(ticket.IsValid());
    REQUIRE(rig.manager->OnReady(ticket, TaskLane::Game, RecordReady(env.allocator, banner)));
    // 아직 공개 전이다(공개는 Pump가 한다).
    CHECK(!rig.IsLoaded(6) && !rig.IsLoaded(8));
    REQUIRE(rig.manager->SetAssetCulture(Culture("ja")));
    REQUIRE(rig.Settle());
    REQUIRE(banner.calls == 1 && banner.error == ErrorCode::None);
    const uint64 targets[] = {8};
    CHECK(PointsTo(rig, 6, targets));
    CHECK(rig.IsLoaded(8) && !rig.IsLoaded(7));
}

// 오류(LZ5d3b): 시작 전 InvalidArgument, 모르는 언어 Unsupported·빈 태그 InvalidArgument(표 그대로
// — 다음 요청도 ko 판), callback 안 WrongContext, 판 표가 있을 때 AddEntries Unsupported, Shutdown
// 뒤 ShuttingDown, AddEntries가 성공한 뒤 SetAssetCulture Unsupported(판 짝이 바뀐 항목 표와
// 어긋난다).
TEST(AssetManagerLocalized_Errors) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ManagerRig rig(env);
    REQUIRE(CookLocalizedScene(rig));
    {
        AssetManager idle(rig.config);
        CHECK(idle.SetAssetCulture(Culture("ko")).Error() == ErrorCode::InvalidArgument);
        CHECK(idle.ResolveLocalizedAsset(FixedId(2)).Error() == ErrorCode::InvalidArgument);
        CHECK(idle.SourceAssetOf(FixedId(3)).Error() == ErrorCode::InvalidArgument);
    }

    REQUIRE(rig.Start());
    REQUIRE(rig.manager->SetAssetCulture(Culture("ko")));
    CHECK(rig.manager->SetAssetCulture(Culture("qaa")).Error() == ErrorCode::Unsupported);
    CHECK(rig.manager->SetAssetCulture(CultureTag()).Error() == ErrorCode::InvalidArgument);
    CHECK(rig.manager->AddEntries({}, {}).Error() == ErrorCode::Unsupported);

    // callback 안에서는 바꾸지 않는다.
    ErrorCode inside = ErrorCode::None;
    {
        LoadTicket ticket = rig.Request(2);
        REQUIRE(ticket.IsValid());
        AssetManager* manager = rig.manager.Get();
        CultureTag japanese = Culture("ja");
        auto callback = AssetReadyCallback::TryCreate(
            env.allocator,
            [manager, &inside, &japanese](Result<AssetLease>, const AssetDiagnostic&) noexcept {
                auto set = manager->SetAssetCulture(japanese);
                inside = set ? ErrorCode::None : set.Error();
            });
        REQUIRE(callback);
        REQUIRE(rig.manager->OnReady(ticket, TaskLane::Game, Move(callback.Value())));
        REQUIRE(rig.Settle());
    }

    CHECK(inside == ErrorCode::WrongContext);
    // 표는 ko 그대로다.
    ReadyRecord logo(env.allocator);
    CHECK(LoadResident(rig, 2, logo) == FixedId(3));
    logo.leases.Clear();

    REQUIRE(rig.manager->Shutdown());
    CHECK(rig.manager->SetAssetCulture(Culture("ko")).Error() == ErrorCode::ShuttingDown);

    // 항목 표를 바꾼 뒤(판 4를 뺌)에는 언어를 정하지 않는다.
    rig.manager.Reset();
    ManagerRig changed(env);
    REQUIRE(CookLocalizedScene(changed));
    REQUIRE(changed.Start());
    const AssetId removed[] = {FixedId(4)};
    REQUIRE(changed.manager->AddEntries({}, removed));
    CHECK(changed.manager->SetAssetCulture(Culture("ko")).Error() == ErrorCode::Unsupported);
}

// 할당 실패(LZ5d3b — 에셋 시험 완료 조건): 모든 할당 지점에서 한 번씩 실패시켜도 언어 정하기·판
// 요청· 단위 쌍 고정·import 바꾸기가 일관된다. 언어를 정했으면 1은 판 3을, 못 정했으면 원본 2를
// 가리키고, 놓은 뒤에는 단위·티켓·lease가 남지 않고 아무것도 상주하지 않는다. 끝 실행은 실패 없이
// 전 과정을 돈다.
TEST(AssetManagerLocalized_AllocationFailures) {
    AssetEnv env;
    REQUIRE(env.Ready());
    constexpr uint32 SweepRounds = 64;
    test::NFailAllocator failing(env.allocator);
    uint32 failures = 0;
    uint32 completeRuns = 0;
    for (uint64 attempt = 1;; ++attempt) {
        ManagerRig rig(env);
        REQUIRE(CookLocalizedScene(rig));
        rig.config.loader.allocator = &failing;
        failing.FailOnAttempt(attempt);
        auto made = UniquePtr<AssetManager>::TryMake(env.allocator, rig.config);
        REQUIRE(made);
        rig.manager = Move(made.Value());
        bool failed = false;
        if (rig.manager->Initialize().IsOk()) {
            const bool localized = rig.manager->SetAssetCulture(Culture("ko")).IsOk();
            ReadyRecord ready(env.allocator);
            {
                LoadTicket ticket = rig.Request(1);
                if (ticket.IsValid() && rig.manager->OnReady(ticket, TaskLane::Game,
                                                             RecordReady(env.allocator, ready))) {
                    for (uint32 round = 0; round < SweepRounds && ready.calls == 0; ++round) {
                        rig.io.Complete();
                        rig.worker.RunAll();
                        REQUIRE(rig.Pump());
                    }
                }
            }

            if (ready.calls == 1 && ready.error == ErrorCode::None) {
                const uint64 korean[] = {3, 5};
                const uint64 source[] = {2, 5};
                CHECK(PointsTo(
                    rig, 1, localized ? Span<const uint64>(korean) : Span<const uint64>(source)));
            }

            failed = failing.Attempts() >= attempt;
            failing.DisableFailure();
            completeRuns += failed ? 0 : 1;
            ready.leases.Clear();
            for (uint32 round = 0; round < SweepRounds; ++round) {
                rig.io.Complete();
                rig.worker.RunAll();
                REQUIRE(rig.Pump());
            }

            AssetManagerSnapshot snapshot(env.allocator);
            REQUIRE(rig.manager->Describe(snapshot));
            CHECK(snapshot.units.IsEmpty() && snapshot.liveTickets == 0 &&
                  snapshot.liveLeases == 0 && snapshot.loader.units.IsEmpty());
            for (uint64 id = 1; id <= 8; ++id) {
                CHECK(!rig.IsLoaded(id));
            }
        } else {
            failed = failing.Attempts() >= attempt;
        }

        failing.DisableFailure();
        rig.manager.Reset();
        if (!failed) {
            break;
        }

        ++failures;
    }

    CHECK(completeRuns == 1);
    CHECK(failures > 0);
}

} // namespace manager_localized_tests_file
