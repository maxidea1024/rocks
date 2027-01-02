// 굽기 세션의 시험이다(Docs/Design/Ignis 14.16.10절): 처음부터 끝까지, 상태마다의 취소와 실패, 시작
// 검사, 최신인지 확인, 굽지 않는 레벨, 결과를 폴더에 쓰기, 진행 보고.
#include "LightBakeSessionFixture.h"

#include "../Private/Fingerprint/BakeFingerprints.h"
#include "../Private/Session/ApplyLightingData.h"
#include "../Private/Session/BakeSessionProgress.h"
#include "../Private/Session/CheckPublishLevels.h"

#include <IgnisCore/Worker/BakeWorkerFailure.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <LevelAssetsEditor/LevelStreamingOwners.h>
#include <Progress/ProgressHub.h>
#include <World/LevelCellSplit.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.generated.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.h>
#include <WorldTestFixtures/SaveFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

namespace rocks::light_bake_session_tests_file {

namespace {

using namespace rocks::light_bake_session_test;
using bake_session::BakeRefusal;

// 취소하기 전에 다 굽지 않도록 첫 묶음 뒤에 취소를 기다린다.
constexpr StringView WaitForCancel[] = {"--test-hooks", "--test-wait-cancel-after=1"};
// 잠금을 기다리는 동안 Update를 부르는 횟수다.
constexpr uint32 WaitingFrames = 4;
// Cornell box의 블록 둘이 다른 셀에 드는 크기(cm)다.
constexpr int32 StreamingCellSize = 200;
// 편집으로 옮긴 메시의 x다(cm).
constexpr double MovedMeshX = 37.0;
constexpr Guid InstancedActor{0x49534d00ull, 1};
constexpr uint32 InstancedBlocks = 20;
constexpr StringView ExitEarly[] = {"--test-hooks", "--test-exit-after=1"};

bool HasDiagnostic(const LightBakeOutcome& outcome, IgnisDiagnosticCode code,
                   uint64 detail) noexcept {
    for (const BakeDiagnostic& diagnostic : outcome.diagnostics) {
        if (diagnostic.code == code && diagnostic.detail == detail) {
            return true;
        }
    }

    return false;
}

bool IsRefused(const LightBakeSession& session, BakeRefusal refusal) noexcept {
    return session.State() == LightBakeState::Finished &&
           session.Outcome().result == LightBakeResult::Blocked &&
           session.Outcome().diagnostics.Size() == 1 &&
           HasDiagnostic(session.Outcome(), IgnisDiagnosticCode::BakeRefused,
                         static_cast<uint64>(refusal));
}

// 최신이 아니라 굽기 시작했는지 보고 취소한다.
bool StartsAgain(SessionScene& scene, LightBakeSession& session,
                 const LightBakeRequest& request) noexcept {
    if (!session.Start(scene.GetWorld(), request) || !session.IsRunning()) {
        return false;
    }

    session.Cancel();
    return scene.Finish(session) == LightBakeResult::Cancelled;
}

// Level 알림 안에서 다른 Level에 자료를 적용해 본다.
struct NestedApply {
    static void OnLevel(void* owner, World& world, ObjectHandle, LevelChange change) noexcept {
        auto& self = *static_cast<NestedApply*>(owner);
        if (change == LevelChange::LightingDataChanged) {
            ++self.calls;
            self.isApplied = bake_session::ApplyLightingData(world, FixedId(SubLevelId), self.data);
        }
    }

    AssetId data;
    uint32 calls = 0;
    bool isApplied = true;
};

// 주 Level에 배치 하나를 두고 Actor 하나를 그 배치가 펼친 것으로 만든다(prefab 인스턴스와 같은
// 길이다). scene보다 늦게 만든다.
class ScenePlacement {
public:
    using Element = world_fixture::SavePlacement;

    static constexpr Guid Instance{0x504c4143ull, 21};

    explicit ScenePlacement(SessionScene& scene) noexcept : scene_(scene) {
    }

    bool Place(ObjectHandle actor) noexcept {
        World& world = scene_.GetWorld();
        LevelPlacementHooks table;
        table.spawn = &SpawnNone;
        table.memberOf = &MemberOf;
        table.user = this;
        if (!generated::WorldTestFixtures::RegisterModuleTypes(scene_.env.modules) ||
            !world.BindLevelPlacementHooks(GeneratedType<Element>::Id(), table)) {
            return false;
        }

        auto remap =
            RegisterLevelPlacementRemap(scene_.project.hooks, GeneratedType<Element>::Id(), Remap);
        InstancedStruct<> element;
        if (!remap || !element.Emplace<Element>(scene_.env.types, scene_.env.allocator)) {
            return false;
        }

        remap_ = Move(remap.Value());
        element.Get<Element>()->instance = Instance;
        Array<InstancedStruct<>> placements(scene_.env.allocator);
        actor_ = actor;
        return placements.TryPushBack(Move(element)) &&
               world.SetLevelPlacements(scene_.mainLevel, Move(placements)) &&
               world.MoveActorsToList(Span<const ObjectHandle>(&actor_, 1),
                                      ActorAdoptList::Spawned);
    }

    // 배치를 풀어 Actor를 레벨의 것으로 만든다. Entity Guid는 그대로다.
    bool Unpack() noexcept {
        World& world = scene_.GetWorld();
        const ObjectHandle actor = actor_;
        actor_ = {};
        return world.SetLevelPlacements(scene_.mainLevel,
                                        Array<InstancedStruct<>>(scene_.env.allocator)) &&
               world.MoveActorsToList(Span<const ObjectHandle>(&actor, 1), ActorAdoptList::Placed);
    }

private:
    static Result<uint32> SpawnNone(World&, ObjectHandle, Span<const uint32>, void*) noexcept {
        return Result<uint32>::Success(0);
    }

    static LevelPlacementMember MemberOf(World&, ObjectHandle actor, void* user) noexcept {
        LevelPlacementMember member;
        if (actor == static_cast<const ScenePlacement*>(user)->actor_) {
            member.instance = Instance;
            member.first = true;
        }

        return member;
    }

    static Result<Guid> InstanceOf(const InstancedStruct<>& element) noexcept {
        return Result<Guid>::Success(element.Get<Element>()->instance);
    }

    static Result<void> Derive(const EntityRemapAssets*, const InstancedStruct<>&, Guid,
                               Array<EntityRemap>&) noexcept {
        return Result<void>::Success();
    }

    static Result<void> Apply(Allocator&, const EntityRemapAssets*, InstancedStruct<>& element,
                              Guid fresh, Span<const EntityRemap>) noexcept {
        element.Get<Element>()->instance = fresh;
        return Result<void>::Success();
    }

    static constexpr EntityRemapPlacementHook Remap{&InstanceOf, &Derive, &Apply,
                                                    nullptr,     nullptr, nullptr};

    SessionScene& scene_;
    AssetTypeHookRegistration remap_;
    ObjectHandle actor_;
};

// 셀에 드는 Actor 가운데 Guid가 가장 작은 것이다.
Guid FirstCellActor(const LevelStreamingOwners& owners) noexcept {
    Guid first{};
    owners.actors.ForEach([&](const Guid& actor, uint32) noexcept {
        if (first == Guid{} || GuidLess(actor, first)) {
            first = actor;
        }
    });
    return first;
}

} // namespace

// 구워 저장하고 World에 적용한다. 바뀐 것이 없으면 다시 굽지 않고, 설정만 달라도 다시 굽는다.
TEST(LightBakeSession_BakesAndApplies) {
    SessionScene scene("LightBakeSession");
    REQUIRE(scene.ready);
    LightBakeSession session;
    CHECK(session.State() == LightBakeState::Idle);
    CHECK(!session.IsRunning());
    CHECK(session.Update(&scene.GetWorld()));
    REQUIRE(session.Start(scene.GetWorld(), scene.BothRequest()));
    CHECK(session.State() == LightBakeState::Baking);
    auto again = session.Start(scene.GetWorld(), scene.BothRequest());
    CHECK((!again && again.Error() == ErrorCode::Busy));
    REQUIRE(scene.Finish(session) == LightBakeResult::Succeeded);
    const LightBakeOutcome& outcome = session.Outcome();
    CHECK(outcome.error == ErrorCode::None);
    CHECK(outcome.bakedObjects == CornellInstances * 2);
    CHECK(outcome.atlases == 2);
    CHECK((outcome.extractNanoseconds > 0 && outcome.bakeNanoseconds > 0));
    REQUIRE(outcome.levels.Size() == 2);
    CHECK((outcome.levels[MainIndex].isPublished && outcome.levels[SubIndex].isPublished));
    CHECK(scene.LightingOf(scene.mainLevel) == outcome.levels[MainIndex].data);
    CHECK(scene.LightingOf(scene.subLevel) == outcome.levels[SubIndex].data);
    CHECK(outcome.staleLevels.IsEmpty());
    REQUIRE(outcome.statistics.Size() == 2);
    for (usize index = 0; index < 2; ++index) {
        const LightBakeLevelStatistics& level = outcome.statistics[index];
        CHECK(level.level == outcome.levels[index].level);
        CHECK((level.objects == CornellInstances && level.atlases == 1));
        CHECK(level.atlasTexels ==
              static_cast<uint64>(level.largestAtlasWidth) * level.largestAtlasHeight);
        CHECK((level.usedTexels > 0 && level.usedTexels <= level.atlasTexels));
        CHECK((level.coveredTexels > 0 && level.coveredTexels <= level.usedTexels));
        CHECK(level.invalidTexels < level.coveredTexels);
        const auto* volumes =
            OpenValue<LevelLightingData>(scene.service, outcome.levels[index].data);
        REQUIRE(volumes != nullptr);
        CHECK(volumes->volumes.Size() == (level.volumeBricks > 0 ? 1u : 0u));
        CHECK((level.volumeBytes > 0) == (level.volumeBricks > 0));
    }

    // 거친 벽돌은 모두 주 Level의 것이다.
    CHECK(outcome.statistics[MainIndex].volumeBricks > 0);
    CHECK(outcome.volume.bricks ==
          outcome.statistics[MainIndex].volumeBricks + outcome.statistics[SubIndex].volumeBricks);
    CHECK((scene.project.files.Has(MainDataFile) && scene.project.files.Has(SubDataFile)));
    CHECK(scene.IntermediateCount() == 0);
    const auto* data = OpenValue<LevelLightingData>(scene.service, outcome.levels[MainIndex].data);
    REQUIRE(data != nullptr);
    CHECK((data->Validate() && data->instances.Size() == CornellInstances));

    LightBakeRequest request = scene.BothRequest();
    request.skipIfCurrent = true;
    LightBakeSession second;
    REQUIRE(second.Start(scene.GetWorld(), request));
    CHECK(second.State() == LightBakeState::Finished);
    CHECK(second.Outcome().result == LightBakeResult::UpToDate);
    CHECK(second.Outcome().levels.IsEmpty());

    LightBakeRequest otherSeed = request;
    otherSeed.overrides.seed = 77;
    CHECK(StartsAgain(scene, second, otherSeed));

    // 볼륨을 굽지 않던 판의 자료다.
    auto* old = OpenValue<LevelLightingData>(scene.service, outcome.levels[MainIndex].data);
    REQUIRE(old != nullptr);
    CHECK(old->fingerprintVersion == bake_extract::BakeFingerprintVersion);
    --old->fingerprintVersion;
    CHECK(StartsAgain(scene, second, request));
    old = OpenValue<LevelLightingData>(scene.service, outcome.levels[MainIndex].data);
    REQUIRE(old != nullptr);
    old->fingerprintVersion = bake_extract::BakeFingerprintVersion;

    // 라이트맵 없는 가림 물체의 항목을 쓰기 전에 구운 자료처럼 항목 하나가 빠졌다. 지문은 같다.
    auto* incomplete = OpenValue<LevelLightingData>(scene.service, outcome.levels[MainIndex].data);
    REQUIRE(incomplete != nullptr);
    REQUIRE(incomplete->instances.TryPopBack());
    CHECK(incomplete->Validate());
    CHECK(StartsAgain(scene, second, request));
}

// ISM은 인스턴스가 몇이든 항목 하나를 남긴다(14.8.12절). 바뀐 것이 없으면 다시 굽지 않고, 그 항목이
// 없던 옛 자료는 다시 굽는다.
TEST(LightBakeSession_InstancedMeshLeavesOneEntry) {
    SessionScene scene("LightBakeSessionInstanced");
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    SpawnParams params;
    params.level = scene.mainLevel;
    params.entityGuid = InstancedActor;
    auto actor = world.SpawnActor<Actor>(params);
    REQUIRE(actor);
    auto component = world.AddComponent<InstancedStaticMeshComponent>(actor.Value());
    REQUIRE(component);
    SoftObjectRef<StaticMesh> mesh(scene.env.allocator);
    REQUIRE(mesh.TryAssign(scene.mesh, ""));
    auto placed = world.With<InstancedStaticMeshComponent>(
        component.Value(), [&](InstancedStaticMeshComponent& value) noexcept -> Result<void> {
            value.SetMobility(ComponentMobility::Static);
            if (auto set = value.SetStaticMesh(mesh); !set) {
                return set;
            }

            for (uint32 index = 0; index < InstancedBlocks; ++index) {
                auto added = value.AddInstance(Transform(
                    Quatd::Identity(), Vec3d(10.0 * index, 0.0, 0.0), Vec3d(5.0, 5.0, 5.0)));
                if (!added) {
                    return Result<void>::Failure(added.Error());
                }
            }

            return Result<void>::Success();
        });
    REQUIRE(placed);

    LightBakeRequest request = scene.Request();
    request.skipIfCurrent = true;
    LightBakeSession session;
    REQUIRE(session.Start(world, request));
    REQUIRE(scene.Finish(session) == LightBakeResult::Succeeded);
    REQUIRE(session.Outcome().levels.Size() == 1);
    const AssetId lighting = session.Outcome().levels[0].data;
    auto* data = OpenValue<LevelLightingData>(scene.service, lighting);
    REQUIRE(data != nullptr);
    CHECK(data->instances.Size() == CornellInstances + 1);
    const LightBakeKey key = MakeLightBakeKey(
        InstancedActor,
        world.MakeEntityRef(scene.env.allocator, component.Value()).Value().subPath.View());
    usize found = data->instances.Size();
    for (usize index = 0; index < data->instances.Size(); ++index) {
        found = data->instances[index].key == key ? index : found;
    }

    REQUIRE(found < data->instances.Size());
    CHECK((data->instances[found].atlas < 0 && data->instances[found].lod == 0));

    REQUIRE(session.Start(world, request));
    CHECK(session.Outcome().result == LightBakeResult::UpToDate);

    REQUIRE(data->instances.TryRemoveAt(found));
    CHECK(StartsAgain(scene, session, request));
}

// 결과에 닿는 것이 하나라도 다르면 최신이 아니다. 다른 Level을 고친 것도 그렇다.
TEST(LightBakeSession_FindsStaleLighting) {
    SessionScene scene("LightBakeSessionStale");
    REQUIRE(scene.ready);
    LightBakeSession session;
    REQUIRE(session.Start(scene.GetWorld(), scene.BothRequest()));
    REQUIRE(scene.Finish(session) == LightBakeResult::Succeeded);
    LightBakeRequest both = scene.BothRequest();
    both.skipIfCurrent = true;
    LightBakeRequest main = scene.Request();
    main.skipIfCurrent = true;
    REQUIRE(session.Start(scene.GetWorld(), main));
    CHECK(session.Outcome().result == LightBakeResult::UpToDate);

    both.supportLowQualityLightmaps = false;
    CHECK(StartsAgain(scene, session, both));
    both.supportLowQualityLightmaps = true;

    // Sub의 물체는 Main의 빛도 막는다.
    REQUIRE(scene.EditFirstMesh(scene.subLevel, SessionLightmapResolution * 2));
    CHECK(StartsAgain(scene, session, main));

    // Sub만 다시 구워도 Main에는 옛 Sub의 빛이 남아 있다.
    LightBakeRequest sub = scene.Request();
    sub.buildLevels = Span<const ObjectHandle>(&scene.subLevel, 1);
    REQUIRE(session.Start(scene.GetWorld(), sub));
    REQUIRE(scene.Finish(session) == LightBakeResult::Succeeded);
    CHECK((session.Outcome().staleLevels.Size() == 1 &&
           session.Outcome().staleLevels[0] == FixedId(MainLevelId)));
    CHECK(session.Outcome().statistics.Size() == 1);
    // 구울 것이 없어도 알린다.
    sub.skipIfCurrent = true;
    REQUIRE(session.Start(scene.GetWorld(), sub));
    CHECK(session.Outcome().result == LightBakeResult::UpToDate);
    CHECK(session.Outcome().staleLevels.Size() == 1);
    // 방금 고쳐 전파가 아직 미뤄진 값도 본다. Main의 물체는 Sub의 빛도 막는다.
    REQUIRE((scene.MoveFirstMesh(scene.mainLevel, MovedMeshX) && !scene.GetWorld().IsSettled()));
    CHECK(StartsAgain(scene, session, sub));
    CHECK(StartsAgain(scene, session, both));
}

// 주 Level을 굽기 전에 구운 Level의 볼륨은 저장할 수 없다. 주 Level을 굽고 나면 다시 구우라고
// 알리고, 최신으로 보지 않는다. 함께 구운 뒤에는 하나만 다시 구워도 볼륨이 같다.
TEST(LightBakeSession_VolumeFollowsMainLevel) {
    SessionScene scene("LightBakeSessionVolume");
    REQUIRE((scene.ready && scene.EditFirstMesh(scene.subLevel, SessionLightmapResolution * 8)));
    REQUIRE(scene.EditSettings([](WorldSettings& settings) noexcept {
        settings.lightBakeSettings.volumeLightmapDetailCellSize = 50.0f;
    }));
    LightBakeRequest main = scene.Request();
    LightBakeRequest sub = scene.Request();
    sub.buildLevels = Span<const ObjectHandle>(&scene.subLevel, 1);
    LightBakeSession session;
    REQUIRE(session.Start(scene.GetWorld(), sub));
    REQUIRE(scene.Finish(session) == LightBakeResult::Succeeded);
    CHECK(HasDiagnostic(session.Outcome(), IgnisDiagnosticCode::VolumeDoesNotMatchMainLevel, 1));
    REQUIRE(session.Outcome().statistics.Size() == 1);
    REQUIRE(session.Outcome().statistics[0].volumeBricks > 0);

    REQUIRE(session.Start(scene.GetWorld(), main));
    REQUIRE(scene.Finish(session) == LightBakeResult::Succeeded);
    CHECK((session.Outcome().staleLevels.Size() == 1 &&
           session.Outcome().staleLevels[0] == FixedId(SubLevelId)));

    LightBakeRequest both = scene.BothRequest();
    both.skipIfCurrent = true;
    REQUIRE(session.Start(scene.GetWorld(), both));
    REQUIRE(session.IsRunning());
    REQUIRE(scene.Finish(session) == LightBakeResult::Succeeded);
    CHECK(session.Outcome().staleLevels.IsEmpty());
    const AssetId data = scene.LightingOf(scene.subLevel);
    const auto ambient = [&](Array<uint8>& out) noexcept {
        const auto* lighting = OpenValue<LevelLightingData>(scene.service, data);
        const EditorPackageInfo* info = scene.service.Packages().Find(data);
        REQUIRE((lighting != nullptr && info != nullptr && lighting->volumes.Size() == 1));
        auto bytes = info->store->ReadBulk(lighting->volumes[0].data.ambientVector.data);
        REQUIRE((bytes && out.TryAppend(bytes.Value())));
    };
    Array<uint8> whole(scene.env.allocator);
    Array<uint8> alone(scene.env.allocator);
    ambient(whole);
    REQUIRE(session.Start(scene.GetWorld(), sub));
    REQUIRE(scene.Finish(session) == LightBakeResult::Succeeded);
    for (const BakeDiagnostic& diagnostic : session.Outcome().diagnostics) {
        CHECK(diagnostic.code != IgnisDiagnosticCode::VolumeDoesNotMatchMainLevel);
    }

    ambient(alone);
    CHECK((!whole.IsEmpty() && whole == alone));
}

// 저장하지 못하면 PublishFailed다. 확정하지 못한 Level의 옛 조명은 그대로다.
TEST(LightBakeSession_ReportsPublishFailure) {
    SessionScene scene("LightBakeSessionPublish");
    REQUIRE(scene.ready);
    const ContentSnapshot before(scene.env.allocator, scene.project.files);
    LightBakeSession session;
    REQUIRE(session.Start(scene.GetWorld(), scene.Request()));
    REQUIRE(scene.PumpUntil(session, LightBakeState::Publishing));
    scene.project.files.faults.replace = MemoryError;
    CHECK(scene.PumpUntil(session, LightBakeState::Finished));
    scene.project.files.faults.replace = {};
    CHECK(session.Outcome().result == LightBakeResult::PublishFailed);
    CHECK(session.Outcome().error == ErrorCode::None);
    REQUIRE(session.Outcome().levels.Size() == 1);
    CHECK(!session.Outcome().levels[0].isPublished);
    CHECK(session.Outcome().levels[0].error != ErrorCode::None);
    CHECK(HasDiagnostic(session.Outcome(), IgnisDiagnosticCode::PublishFailed,
                        static_cast<uint64>(session.Outcome().levels[0].error)));
    CHECK(scene.LightingOf(scene.mainLevel).IsNull());
    CHECK(before.Matches(scene.project.files));

    // atlas를 저장하는 동안이다.
    REQUIRE(session.Start(scene.GetWorld(), scene.Request()));
    REQUIRE(scene.PumpUntil(session, LightBakeState::Baking) ||
            session.State() == LightBakeState::Assembling);
    scene.project.files.faults.replace = MemoryError;
    CHECK(scene.PumpUntil(session, LightBakeState::Finished));
    scene.project.files.faults.replace = {};
    CHECK(session.Outcome().result == LightBakeResult::PublishFailed);
    CHECK(before.Matches(scene.project.files));
}

// World가 알리는 중이면 적용을 미룬다. 자료를 적용할 Level이 없으면 할 일이 없다.
TEST(LightBakeSession_WaitsForBusyWorld) {
    SessionScene scene("LightBakeSessionBusy");
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    NestedApply nested;
    nested.data = FixedId(0x5003);
    REQUIRE(world.AddLevelListener(&NestedApply::OnLevel, &nested));
    CHECK(bake_session::ApplyLightingData(world, FixedId(MainLevelId), FixedId(0x5004)));
    CHECK(nested.calls == 1);
    CHECK(!nested.isApplied);
    CHECK(scene.LightingOf(scene.subLevel).IsNull());
    REQUIRE(world.RemoveLevelListener(&NestedApply::OnLevel, &nested));
    CHECK(bake_session::ApplyLightingData(world, FixedId(SubLevelId), nested.data));
    CHECK(scene.LightingOf(scene.subLevel) == nested.data);
    CHECK(bake_session::ApplyLightingData(world, FixedId(0x5005), nested.data));
}

// 어느 상태에서 취소해도 이미 확정한 것만 남는다.
TEST(LightBakeSession_CancelsInEveryState) {
    SessionScene scene("LightBakeSessionCancel");
    REQUIRE(scene.ready);
    const ContentSnapshot before(scene.env.allocator, scene.project.files);
    // 추출 전이다.
    auto source = CancelSource::Create(scene.env.allocator);
    REQUIRE(source);
    source.Value().Cancel();
    LightBakeRequest request = scene.BothRequest();
    request.cancel = source.Value().Token();
    LightBakeSession session;
    CHECK(session.Start(scene.GetWorld(), request));
    CHECK(session.Outcome().result == LightBakeResult::Cancelled);
    CHECK(session.Outcome().error == ErrorCode::None);

    // 계산하는 동안이다. 중간 결과를 남긴다.
    request = scene.BothRequest();
    request.extraWorkerArguments = Span<const StringView>(WaitForCancel);
    REQUIRE(session.Start(scene.GetWorld(), request));
    session.Cancel();
    CHECK(scene.Finish(session) == LightBakeResult::Cancelled);
    CHECK(scene.IntermediateCount() == 1);
    CHECK(before.Matches(scene.project.files));

    // atlas를 저장하는 동안이다.
    REQUIRE(session.Start(scene.GetWorld(), scene.BothRequest()));
    REQUIRE(scene.PumpUntil(session, LightBakeState::Assembling));
    session.Cancel();
    CHECK(scene.Finish(session) == LightBakeResult::Cancelled);
    CHECK(before.Matches(scene.project.files));

    // Level 하나를 확정한 뒤다.
    REQUIRE(session.Start(scene.GetWorld(), scene.BothRequest()));
    REQUIRE(scene.PumpUntil(session, LightBakeState::Publishing));
    REQUIRE(session.Update(&scene.GetWorld()));
    REQUIRE(session.IsRunning());
    session.Cancel();
    CHECK(scene.Finish(session) == LightBakeResult::Cancelled);
    REQUIRE(session.Outcome().levels.Size() == 2);
    CHECK(session.Outcome().levels[MainIndex].isPublished);
    CHECK(!session.Outcome().levels[SubIndex].isPublished);
    CHECK((scene.project.files.Has(MainDataFile) && !scene.project.files.Has(SubDataFile)));
    CHECK(!scene.LightingOf(scene.mainLevel).IsNull());
    CHECK(scene.LightingOf(scene.subLevel).IsNull());
}

// worker가 죽으면 아무것도 저장하지 않는다. 다시 구우면 남은 단위에서 이어진다.
TEST(LightBakeSession_ReportsWorkerFailure) {
    SessionScene scene("LightBakeSessionWorker");
    REQUIRE(scene.ready);
    const ContentSnapshot before(scene.env.allocator, scene.project.files);
    LightBakeRequest request = scene.Request();
    request.extraWorkerArguments = Span<const StringView>(ExitEarly);
    LightBakeSession session;
    REQUIRE(session.Start(scene.GetWorld(), request));
    CHECK(scene.PumpUntil(session, LightBakeState::Finished));
    CHECK(session.Outcome().result == LightBakeResult::ComputeFailed);
    CHECK(session.Outcome().error == ErrorCode::None);
    CHECK((session.Outcome().extractNanoseconds > 0 && session.Outcome().bakeNanoseconds > 0));
    CHECK(HasDiagnostic(session.Outcome(), IgnisDiagnosticCode::WorkerFailed,
                        static_cast<uint64>(ignis::BakeWorkerFailure::Exited)));
    CHECK(scene.IntermediateCount() == 1);
    CHECK(before.Matches(scene.project.files));

    request.extraWorkerArguments = {};
    request.keepIntermediate = true;
    REQUIRE(session.Start(scene.GetWorld(), request));
    CHECK(scene.Finish(session) == LightBakeResult::Succeeded);
    CHECK(scene.IntermediateCount() == 1);

    request.workerPath = "no-such-worker.exe";
    REQUIRE(session.Start(scene.GetWorld(), request));
    CHECK(session.Outcome().result == LightBakeResult::Blocked);
    CHECK(HasDiagnostic(session.Outcome(), IgnisDiagnosticCode::WorkerFailed,
                        static_cast<uint64>(ignis::BakeWorkerFailure::NotStarted)));
}

// 저장할 수 없거나 이미 굽고 있는 Level은 시작하지 않는다.
TEST(LightBakeSession_RefusesToStart) {
    SessionScene scene("LightBakeSessionRefuse");
    REQUIRE(scene.ready);
    LightBakeSession session;
    // target을 만들 때 생긴, 저장하지 않은 Level이다.
    LightBakeRequest request = scene.Request();
    request.buildLevels = Span<const ObjectHandle>(&scene.target.level, 1);
    REQUIRE(session.Start(scene.GetWorld(), request));
    CHECK(IsRefused(session, BakeRefusal::LevelNotSaved));

    scene.project.files.faults.readOnlyPath = "Content/Maps/Main.rasset";
    REQUIRE(session.Start(scene.GetWorld(), scene.BothRequest()));
    CHECK(IsRefused(session, BakeRefusal::NotWritable));
    CHECK(session.Outcome().diagnostics[0].asset == FixedId(MainLevelId));
    scene.project.files.faults.readOnlyPath = nullptr;

    // Sub만 구워도 폴더를 두는 Main까지 잠근다.
    request = scene.Request();
    request.buildLevels = Span<const ObjectHandle>(&scene.subLevel, 1);
    request.extraWorkerArguments = Span<const StringView>(WaitForCancel);
    LightBakeSession other;
    REQUIRE(other.Start(scene.GetWorld(), request));
    REQUIRE(other.IsRunning());
    REQUIRE(session.Start(scene.GetWorld(), scene.Request()));
    CHECK(IsRefused(session, BakeRefusal::AlreadyBaking));
    other.Cancel();
    CHECK(scene.Finish(other) == LightBakeResult::Cancelled);

    request = scene.Request();
    request.overrides.backend = LightBakeBackend::Gpu;
    REQUIRE(session.Start(scene.GetWorld(), request));
    CHECK(session.Outcome().result == LightBakeResult::Blocked);
    CHECK(HasDiagnostic(session.Outcome(), IgnisDiagnosticCode::GpuBackendUnavailable, 0));

    // 정적 조명을 끈 프로젝트는 굽지 않는다.
    scene.profile.shaderSettings.allowStaticLighting = false;
    REQUIRE(session.Start(scene.GetWorld(), scene.Request()));
    CHECK(IsRefused(session, BakeRefusal::StaticLightingNotAllowed));
    scene.profile.shaderSettings.allowStaticLighting = true;

    request = scene.Request();
    request.assets = nullptr;
    auto started = session.Start(scene.GetWorld(), request);
    CHECK((!started && started.Error() == ErrorCode::InvalidArgument));
    CHECK(session.State() == LightBakeState::Finished);
    CHECK(session.Outcome().error == ErrorCode::InvalidArgument);

    // 소스의 표를 빠뜨리면 식생이 조용히 사라지므로 거부한다.
    request = scene.Request();
    request.savedInstances = nullptr;
    started = session.Start(scene.GetWorld(), request);
    CHECK((!started && started.Error() == ErrorCode::InvalidArgument));

    // 잡지 않은 잠금은 굽기 전에 거부한다. 저장하지 않으면 잠금이 없어도 된다.
    const AssetDatabaseLock released;
    request = scene.Request();
    request.lock = &released;
    started = session.Start(scene.GetWorld(), request);
    CHECK((!started && started.Error() == ErrorCode::InvalidArgument));
    CHECK(session.Outcome().bakedObjects == 0);
}

// 잠금 없이 시작하면 저장할 차례에 기다린다. 기다리는 동안 저장하지 않고, 취소할 수 있다.
TEST(LightBakeSession_WaitsForLock) {
    SessionScene scene("LightBakeSessionLock");
    REQUIRE(scene.ready);
    const ContentSnapshot before(scene.env.allocator, scene.project.files);
    LightBakeRequest request = scene.Request();
    request.lock = nullptr;
    LightBakeSession session;
    CHECK(!session.NeedsLock());
    CHECK(!session.SetLock(scene.project.lock));
    REQUIRE(session.Start(scene.GetWorld(), request));
    CHECK(!session.NeedsLock());
    auto early = session.SetLock(scene.project.lock);
    CHECK((!early && early.Error() == ErrorCode::InvalidArgument));
    REQUIRE(scene.PumpUntil(session, LightBakeState::Assembling));
    CHECK(session.NeedsLock());
    for (uint32 frame = 0; frame < WaitingFrames; ++frame) {
        REQUIRE(session.Update(&scene.GetWorld()));
    }

    CHECK(session.State() == LightBakeState::Assembling);
    CHECK(before.Matches(scene.project.files));
    const AssetDatabaseLock released;
    CHECK(!session.SetLock(released));
    CHECK(session.NeedsLock());
    REQUIRE(session.SetLock(scene.project.lock));
    CHECK(!session.NeedsLock());
    CHECK(scene.Finish(session) == LightBakeResult::Succeeded);
    CHECK(!scene.LightingOf(scene.mainLevel).IsNull());

    REQUIRE(session.Start(scene.GetWorld(), request));
    REQUIRE(scene.PumpUntil(session, LightBakeState::Assembling));
    CHECK(!session.IsCancelRequested());
    session.Cancel();
    CHECK(session.IsCancelRequested());
    CHECK(scene.Finish(session) == LightBakeResult::Cancelled);
    CHECK(!session.IsCancelRequested());

    // 잠금을 얻을 수 없으면 부르는 쪽이 그 오류로 끝낸다.
    session.Fail(ErrorCode::IoError);
    CHECK(session.Outcome().result == LightBakeResult::Cancelled);
    REQUIRE(session.Start(scene.GetWorld(), request));
    REQUIRE(scene.PumpUntil(session, LightBakeState::Assembling));
    const ContentSnapshot unsaved(scene.env.allocator, scene.project.files);
    session.Fail(ErrorCode::IoError);
    CHECK(session.State() == LightBakeState::Finished);
    CHECK(session.Outcome().result == LightBakeResult::PublishFailed);
    CHECK(session.Outcome().error == ErrorCode::IoError);
    CHECK(session.Outcome().failedTask == NoProgressTask);
    CHECK(unsaved.Matches(scene.project.files));

    // 구운 조명을 끈 레벨은 계산 없이 바로 기다린다.
    REQUIRE(scene.EditSettings(
        [](WorldSettings& settings) noexcept { settings.forceNoPrecomputedLighting = true; }));
    REQUIRE(session.Start(scene.GetWorld(), request));
    CHECK(session.NeedsLock());
    REQUIRE(session.Update(&scene.GetWorld()));
    CHECK(session.State() == LightBakeState::Publishing);
    session.Cancel();
    CHECK(scene.Finish(session) == LightBakeResult::Cancelled);
    REQUIRE(session.Start(scene.GetWorld(), request));
    REQUIRE(session.SetLock(scene.project.lock));
    CHECK(scene.Finish(session) == LightBakeResult::Succeeded);
}

// 굽는 동안 레벨을 닫으면 파일만 저장한다. 세션을 없애면 worker까지 멈춘다.
TEST(LightBakeSession_OutlivesClosedLevel) {
    SessionScene scene("LightBakeSessionClosed");
    REQUIRE(scene.ready);
    {
        LightBakeRequest request = scene.Request();
        request.extraWorkerArguments = Span<const StringView>(WaitForCancel);
        LightBakeSession abandoned;
        REQUIRE(abandoned.Start(scene.GetWorld(), request));
    }

    LightBakeSession session;
    REQUIRE(session.Start(scene.GetWorld(), scene.Request()));
    while (session.IsRunning()) {
        REQUIRE(session.Update(nullptr));
        platform::SleepFor(1);
    }

    CHECK(session.Outcome().result == LightBakeResult::Succeeded);
    CHECK(scene.project.files.Has(MainDataFile));
    CHECK(scene.LightingOf(scene.mainLevel).IsNull());

    // World는 그대로이고 굽던 Level만 닫는다.
    REQUIRE(session.Start(scene.GetWorld(), scene.BothRequest()));
    REQUIRE(scene.GetWorld().DestroyLevel(scene.subLevel));
    CHECK(scene.Finish(session) == LightBakeResult::Succeeded);
    CHECK(scene.project.files.Has(SubDataFile));
    CHECK(!scene.LightingOf(scene.mainLevel).IsNull());
}

// 구운 조명을 끈 레벨은 전에 구운 자료를 비운다. 굽지 않은 Level에는 자료를 만들지 않는다.
TEST(LightBakeSession_ClearsDisabledLevels) {
    SessionScene scene("LightBakeSessionDisabled");
    REQUIRE(scene.ready);
    LightBakeSession session;
    REQUIRE(session.Start(scene.GetWorld(), scene.Request()));
    REQUIRE(scene.Finish(session) == LightBakeResult::Succeeded);
    const AssetId data = scene.LightingOf(scene.mainLevel);
    REQUIRE(!data.IsNull());
    REQUIRE(scene.EditSettings(
        [](WorldSettings& settings) noexcept { settings.forceNoPrecomputedLighting = true; }));

    LightBakeRequest request = scene.BothRequest();
    request.skipIfCurrent = true;
    REQUIRE(session.Start(scene.GetWorld(), request));
    CHECK(session.State() == LightBakeState::Publishing);
    CHECK(scene.Finish(session) == LightBakeResult::Succeeded);
    CHECK(HasDiagnostic(session.Outcome(), IgnisDiagnosticCode::PrecomputedLightingDisabled, 0));
    REQUIRE(session.Outcome().levels.Size() == 1);
    CHECK(session.Outcome().levels[0].data == data);
    CHECK(!scene.project.files.Has(SubDataFile));
    const auto* emptied = OpenValue<LevelLightingData>(scene.service, data);
    REQUIRE(emptied != nullptr);
    CHECK((emptied->instances.IsEmpty() && emptied->atlases.IsEmpty() &&
           emptied->lights.IsEmpty() && emptied->volumes.IsEmpty() &&
           emptied->backendVersion.IsEmpty()));

    REQUIRE(session.Start(scene.GetWorld(), request));
    CHECK(session.Outcome().result == LightBakeResult::UpToDate);
}

// 다른 레벨의 자료를 가리켜도 그 조명이 이 레벨의 것과 같으면 다시 굽지 않는다.
TEST(LightBakeSession_SharedDataCanBeCurrent) {
    SessionScene scene("LightBakeSessionSharedCurrent");
    REQUIRE(scene.ready);
    LightBakeSession session;
    REQUIRE(session.Start(scene.GetWorld(), scene.Request()));
    REQUIRE(scene.Finish(session) == LightBakeResult::Succeeded);
    const AssetId data = scene.LightingOf(scene.mainLevel);
    LevelAsset* sub = OpenValue<LevelAsset>(scene.service, FixedId(SubLevelId));
    REQUIRE(sub != nullptr && sub->lightingData.TryAssign(data, ""));
    REQUIRE(scene.service.Packages().MarkDirty(FixedId(SubLevelId)));

    LightBakeRequest request = scene.Request();
    request.skipIfCurrent = true;
    REQUIRE(session.Start(scene.GetWorld(), request));
    CHECK(session.Outcome().result == LightBakeResult::UpToDate);
    CHECK(scene.LightingOf(scene.mainLevel) == data);
}

// 구운 조명을 끈 레벨이 다른 레벨의 자료를 가리키면, 그 자료는 두고 빈 자료로 연결을 바꾼다.
TEST(LightBakeSession_DisabledLevelLeavesSharedData) {
    SessionScene scene("LightBakeSessionDisabledShared");
    REQUIRE(scene.ready);
    LightBakeSession session;
    REQUIRE(session.Start(scene.GetWorld(), scene.Request()));
    REQUIRE(scene.Finish(session) == LightBakeResult::Succeeded);
    const AssetId data = scene.LightingOf(scene.mainLevel);
    REQUIRE(!data.IsNull());
    LevelAsset* sub = OpenValue<LevelAsset>(scene.service, FixedId(SubLevelId));
    REQUIRE(sub != nullptr && sub->lightingData.TryAssign(data, ""));
    REQUIRE(scene.service.Packages().MarkDirty(FixedId(SubLevelId)));
    REQUIRE(scene.EditSettings(
        [](WorldSettings& settings) noexcept { settings.forceNoPrecomputedLighting = true; }));

    LightBakeRequest request = scene.Request();
    request.skipIfCurrent = true;
    REQUIRE(session.Start(scene.GetWorld(), request));
    CHECK(scene.Finish(session) == LightBakeResult::Succeeded);
    REQUIRE(session.Outcome().levels.Size() == 1);
    const AssetId emptied = session.Outcome().levels[0].data;
    CHECK(!(emptied == data));
    CHECK(scene.LightingOf(scene.mainLevel) == emptied);
    const auto* kept = OpenValue<LevelLightingData>(scene.service, data);
    REQUIRE(kept != nullptr);
    CHECK(!kept->instances.IsEmpty());
}

// 결과를 폴더에만 쓰면 에셋과 World는 그대로다.
TEST(LightBakeSession_WritesOutputOnly) {
    SessionScene scene("LightBakeSessionOutput");
    REQUIRE(scene.ready);
    const ContentSnapshot before(scene.env.allocator, scene.project.files);
    auto directory = TryFormat(scene.env.allocator, "{}/BakeOutput",
                               scene.project.layout.IntermediateDirectory());
    REQUIRE(directory);
    LightBakeRequest request = scene.Request();
    request.outputDirectory = directory.Value().View();
    request.lock = nullptr;
    LightBakeSession session;
    REQUIRE(session.Start(scene.GetWorld(), request));
    CHECK(scene.Finish(session) == LightBakeResult::Succeeded);
    CHECK(session.Outcome().levels.IsEmpty());
    CHECK(before.Matches(scene.project.files));
    CHECK(scene.LightingOf(scene.mainLevel).IsNull());
    const StringView names[] = {"Atlas0_HighQuality.bin", "Atlas0_LowQuality.bin", "lightmaps.json",
                                "result.rigr", "volume.rigv"};
    Array<String> files(scene.env.allocator);
    bool exists = false;
    REQUIRE(ListDirectoryFiles(platform::PhysicalFileSystem(), directory.Value().View(), "", files,
                               exists));
    CHECK(files.Size() == 5);
    for (const StringView name : names) {
        bool isFound = false;
        for (const String& file : files) {
            isFound = isFound || file.View().EndsWith(name);
        }

        CHECK(isFound);
    }
}

// 진행 창에 작업 하나로 보이고 거기서 취소할 수 있다.
TEST(LightBakeSession_ReportsProgress) {
    SessionScene scene("LightBakeSessionProgress");
    REQUIRE(scene.ready);
    ProgressHub& hub = ProgressHub::Get();
    REQUIRE(hub.Initialize(scene.env.allocator, {}));
    {
        LightBakeRequest request = scene.Request();
        request.extraWorkerArguments = Span<const StringView>(WaitForCancel);
        LightBakeSession session;
        REQUIRE(session.Start(scene.GetWorld(), request));
        ProgressSnapshot snapshot(scene.env.allocator);
        uint64 cursor = 0;
        REQUIRE(hub.Snapshot(snapshot, cursor));
        ProgressTaskId top = NoProgressTask;
        for (const ProgressTaskView& task : snapshot.tasks) {
            if (task.parent == NoProgressTask) {
                CHECK(top == NoProgressTask);
                top = task.id;
                // 추출이 끝났다. 진행 창을 띄우지 않는다.
                CHECK(task.presentation == ProgressPresentation::Background);
                CHECK(task.cancellable);
            }
        }

        REQUIRE(top != NoProgressTask);
        REQUIRE(hub.RequestCancel(top));
        CHECK(session.IsCancelRequested());
        CHECK(scene.Finish(session) == LightBakeResult::Cancelled);
        CHECK(session.Outcome().failedTask == NoProgressTask);
        CHECK(hub.Snapshot(snapshot, cursor));
        CHECK(snapshot.tasks.IsEmpty());

        // 실패는 진행 작업의 실패로도 보인다.
        request.extraWorkerArguments = Span<const StringView>(ExitEarly);
        REQUIRE(session.Start(scene.GetWorld(), request));
        REQUIRE(hub.Snapshot(snapshot, cursor));
        top = NoProgressTask;
        for (const ProgressTaskView& task : snapshot.tasks) {
            top = task.parent == NoProgressTask ? task.id : top;
        }

        REQUIRE(top != NoProgressTask);
        CHECK(scene.PumpUntil(session, LightBakeState::Finished));
        CHECK(session.Outcome().result == LightBakeResult::ComputeFailed);
        CHECK(session.Outcome().failedTask == top);

        // 추출하는 동안은 진행 창을 띄우는 최상위 작업 하나다. 하위 작업은 창에 보이지 않는다.
        bake_session::BakeSessionProgress progress;
        const CancelToken token = progress.BeginExtract(CancelToken());
        REQUIRE(hub.Snapshot(snapshot, cursor));
        REQUIRE(snapshot.tasks.Size() == 1);
        CHECK(snapshot.tasks[0].parent == NoProgressTask);
        CHECK(snapshot.tasks[0].presentation == ProgressPresentation::Blocking);
        CHECK(snapshot.tasks[0].id == progress.Task(bake_session::BakeSessionStage::Extract));
        CHECK(!token.IsCancellationRequested());
        REQUIRE(hub.RequestCancel(snapshot.tasks[0].id));
        CHECK(token.IsCancellationRequested());
        CHECK(progress.Finish(ProgressOutcome::Cancelled) == snapshot.tasks[0].id);
    }

    hub.Shutdown();
}

// 스트리밍 레벨은 셀마다 atlas를 나누고, 결과마다 주인을 적는다(14.17.3절). 격자를 바꿔도 자료는
// 최신이다. 셀을 알아내지 못하면 IGN041을 남기고 한 묶음으로 굽는다.
TEST(LightBakeSession_GroupsAtlasesByStreamingCell) {
    SessionScene scene("LightBakeSessionCells");
    REQUIRE(scene.ready);
    REQUIRE(scene.EditSettings([](WorldSettings& settings) noexcept {
        settings.streaming.enabled = true;
        settings.streaming.mainGrid.cellSize = StreamingCellSize;
    }));
    World& world = scene.GetWorld();
    LevelStreamingOwners owners(scene.env.allocator);
    REQUIRE(ListLevelStreamingOwners(scene.env.allocator, world, scene.mainLevel,
                                     scene.service.Packages(), LevelStreamingRowSource::World,
                                     owners));
    REQUIRE(owners.actors.Count() > 1);
    // 그 가운데 하나를 배치가 펼친 Actor로 만든다.
    const Guid placedActor = FirstCellActor(owners);
    ScenePlacement placement(scene);
    REQUIRE(placement.Place(world.FindActorByEntityId(placedActor)));
    REQUIRE(ListLevelStreamingOwners(scene.env.allocator, world, scene.mainLevel,
                                     scene.service.Packages(), LevelStreamingRowSource::World,
                                     owners));
    REQUIRE((owners.placements.Find(ScenePlacement::Instance) != nullptr &&
             owners.actors.Find(placedActor) == nullptr));
    LightBakeSession session;
    REQUIRE(session.Start(world, scene.BothRequest()));
    REQUIRE(scene.Finish(session) == LightBakeResult::Succeeded);
    const LightBakeOutcome& outcome = session.Outcome();
    for (const BakeDiagnostic& diagnostic : outcome.diagnostics) {
        CHECK(diagnostic.code != IgnisDiagnosticCode::StreamingCellsUnavailable);
    }

    const auto* data = OpenValue<LevelLightingData>(scene.service, outcome.levels[MainIndex].data);
    REQUIRE(data != nullptr);
    REQUIRE(data->instances.Size() == CornellInstances);
    // 셀 번호다. 셀에 들지 않으면 LevelMainBodyCell이다.
    const auto cellOf = [&](const LightmapInstanceEntry& entry) noexcept {
        const uint32* cell = entry.ownerIsPlacement ? owners.placements.Find(entry.owner)
                                                    : owners.actors.Find(entry.owner);
        return cell != nullptr ? *cell : LevelMainBodyCell;
    };
    Array<uint32> cells(scene.env.allocator);
    uint32 placed = 0;
    for (const LightmapInstanceEntry& entry : data->instances) {
        placed += entry.ownerIsPlacement ? 1u : 0u;
        CHECK((entry.ownerIsPlacement ? entry.owner == ScenePlacement::Instance
                                      : !world.FindActorByEntityId(entry.owner).IsNull()));
        for (const LightmapInstanceEntry& other : data->instances) {
            CHECK((entry.atlas != other.atlas || cellOf(entry) == cellOf(other)));
        }

        const uint32 cell = cellOf(entry);
        if (cell != LevelMainBodyCell && !cells.Contains(cell)) {
            REQUIRE(cells.TryPushBack(cell));
        }
    }

    CHECK(cells.Size() > 1);
    CHECK((placed == 1 && cells.Contains(*owners.placements.Find(ScenePlacement::Instance))));
    CHECK(outcome.statistics[MainIndex].streamingCells == cells.Size());
    CHECK(outcome.statistics[MainIndex].atlases == data->atlases.Size());
    // 하위 Level은 스트리밍하지 않는다.
    CHECK(outcome.statistics[SubIndex].streamingCells == 0);

    LightBakeRequest current = scene.BothRequest();
    current.skipIfCurrent = true;
    REQUIRE(scene.EditSettings([](WorldSettings& settings) noexcept {
        settings.streaming.mainGrid.cellSize = StreamingCellSize * 4;
    }));
    REQUIRE(session.Start(world, current));
    CHECK(session.Outcome().result == LightBakeResult::UpToDate);

    // 배치를 풀면 입력은 그대로인데 주인만 바뀐다. 셀에 나눠 쿠킹할 레벨만 다시 굽는다.
    REQUIRE(placement.Unpack());
    REQUIRE(scene.EditSettings(
        [](WorldSettings& settings) noexcept { settings.streaming.enabled = false; }));
    REQUIRE(session.Start(world, current));
    CHECK(session.Outcome().result == LightBakeResult::UpToDate);
    REQUIRE(scene.EditSettings(
        [](WorldSettings& settings) noexcept { settings.streaming.enabled = true; }));
    CHECK(StartsAgain(scene, session, current));

    // 월드 층이 아닌 에셋을 층으로 쓴다.
    bool isAdded = false;
    REQUIRE(scene.EditSettings([&](WorldSettings& settings) noexcept {
        WorldLayerEntry layer(scene.env.allocator);
        isAdded = layer.layer.TryAssign(scene.mesh, "").IsOk() &&
                  settings.streaming.layers.TryPushBack(Move(layer)).IsOk();
    }));
    REQUIRE(isAdded);
    REQUIRE(session.Start(world, scene.Request()));
    REQUIRE(scene.Finish(session) == LightBakeResult::Succeeded);
    CHECK(HasDiagnostic(session.Outcome(), IgnisDiagnosticCode::StreamingCellsUnavailable,
                        static_cast<uint64>(ErrorCode::TypeMismatch)));
    REQUIRE(session.Outcome().statistics.Size() == 1);
    CHECK((session.Outcome().statistics[0].streamingCells == 0 &&
           session.Outcome().statistics[0].atlases == 1));

    // 주 Level을 게시하지 않으면 셀을 묻지 않는다.
    LightBakeRequest sub = scene.Request();
    sub.buildLevels = Span<const ObjectHandle>(&scene.subLevel, 1);
    REQUIRE(session.Start(world, sub));
    REQUIRE(scene.Finish(session) == LightBakeResult::Succeeded);
    for (const BakeDiagnostic& diagnostic : session.Outcome().diagnostics) {
        CHECK(diagnostic.code != IgnisDiagnosticCode::StreamingCellsUnavailable);
    }
}

} // namespace rocks::light_bake_session_tests_file
