#include "RenderSceneTestSupport.h"

#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 렌더 장면 연결의 subsurface profile 시험이다(Docs/Design/Renderer 32.6.12절 RS9b1b4a): profile
// 사용자는 머티리얼이고, 추가는 첫 월드 packet, 제거는 마지막 월드 packet 또는 관리용 packet이다.
using namespace rocks;

namespace render_scene_profile_tests_file {

using namespace rocks::test::render_scene_test_support;

constexpr AssetId SecondMaterial{Guid{0x5253505250000000ull, 1}};
constexpr AssetId ProfileP{Guid{0x5253505250000000ull, 2}};
constexpr AssetId ProfileQ{Guid{0x5253505250000000ull, 3}};
constexpr AssetId ProfileR{Guid{0x5253505250000000ull, 4}};
// 할당 실패 주입 시도 상한이다(이 안에 실패 없이 끝나야 한다).
constexpr uint64 FailureAttemptLimit = 256;
// 잡기 실패를 본 최소 지점 수다(칸 기록·칸 profile·override profile·기록 넣기).
constexpr uint32 MinimumFailurePoints = 3;

// profile마다 다른 값이다(값 복사 확인 — 평균 자유 경로 거리).
constexpr float DistanceP = 0.25f;
constexpr float DistanceQ = 0.5f;
constexpr float DistanceR = 0.75f;

float DistanceOf(AssetId profile) noexcept {
    return profile == ProfileP ? DistanceP : profile == ProfileQ ? DistanceQ : DistanceR;
}

material::SubsurfaceProfileSettings SettingsOf(AssetId profile) noexcept {
    material::SubsurfaceProfileSettings settings;
    settings.meanFreePathDistance = DistanceOf(profile);
    return settings;
}

// material을 Ready로 두고 profile 칸(slots)과 override(null이면 없음)를 정한다.
void ReadyWith(FakeResources& resources, AssetId material, Span<const AssetId> slots,
               AssetId overrideProfile = AssetId{}) noexcept {
    FakeResources::Entry& entry = resources.Ensure(material);
    entry.state = MaterialRenderState::Ready;
    entry.profileCount = slots.Size();
    for (usize index = 0; index < slots.Size(); ++index) {
        entry.profiles[index] = slots[index];
        entry.profileSettings[index] = SettingsOf(slots[index]);
    }

    entry.profileOverride = overrideProfile;
    entry.overrideSettings = overrideProfile.IsNull() ? material::SubsurfaceProfileSettings{}
                                                      : SettingsOf(overrideProfile);
}

// 기본 머티리얼을 실은 첫 프레임을 받아들인다(뒤 프레임은 시험이 더한 것만 싣는다).
bool Prime(SceneRig& rig) noexcept {
    RenderSceneFrame frame;
    if (!rig.Frame(frame)) {
        return false;
    }

    rig.connection->Commit(true);
    return true;
}

// 받아들인 뒤 lane 표지를 기다려 Retiring 항목을 놓는다.
bool Accept(SceneRig& rig) noexcept {
    rig.connection->Commit(true);
    if (!rig.Settle()) {
        return false;
    }

    rig.connection->Update();
    return true;
}

// 첫 packet에서 id가 profile인 추가다(없으면 null).
const render::RenderSubsurfaceProfileAdd* FindProfileAdd(const render::SceneChangeList& changes,
                                                         render::RenderSubsurfaceProfileId id) {
    for (const render::RenderSubsurfaceProfileAdd& add : changes.subsurfaceProfileAdds) {
        if (add.id == id) {
            return &add;
        }
    }

    return nullptr;
}

// 렌더 장면 Error 수를 센다(Manual 모드 LogSystem — 이 범위 동안 Log::*가 여기로 간다).
struct ConnectionErrors {
    ConnectionErrors() noexcept : logs(logAllocator, Config()), installed(logs) {
        started = logs.Start().IsOk() && logs.AddSink(sink).IsOk();
    }

    static LogSystemConfig Config() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Error;
        return config;
    }

    uint32 Count() noexcept {
        (void)logs.Pump();
        return sink.errors;
    }

    class Sink final : public RuntimeLogSink {
    public:
        Result<void> Write(const LogEvent& event) noexcept override {
            if (event.level >= LogLevel::Error &&
                event.category == StringView("WorldIntegration.RenderScene")) {
                ++errors;
            }

            return Result<void>::Success();
        }

        uint32 errors = 0;
    };

    Sink sink;
    SystemAllocator logAllocator;
    LogSystem logs;
    LogInstallScope installed;
    bool started = false;
};

// 두 머티리얼이 같은 profile을 쓰면 추가 하나·사용자 둘이고, 첫 packet의 profile 추가 값과 두
// 머티리얼 desc 복사본의 id가 맞다. 머티리얼 하나를 지우면 profile 제거가 없고, 둘 다 지우면
// 마지막 머티리얼 제거와 같은 packet에 profile 제거가 실린다.
TEST(WorldIntegration_RenderSceneProfileSharedByMaterials) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    REQUIRE(Prime(rig));
    const AssetId slots[1] = {ProfileP};
    ReadyWith(rig.resources, MaterialAsset, Span<const AssetId>(slots, 1));
    ReadyWith(rig.resources, SecondMaterial, Span<const AssetId>(slots, 1));
    ObjectHandle firstActor;
    ObjectHandle secondActor;
    const ObjectHandle first = rig.AddMeshTo(*rig.world, firstActor, MaterialAsset);
    const ObjectHandle second = rig.AddMeshTo(*rig.world, secondActor, SecondMaterial);
    REQUIRE(!first.IsNull() && !second.IsNull());

    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets.Size() == 1);
    const render::SceneChangeList& added = frame.packets[0].changes;
    REQUIRE(added.subsurfaceProfileAdds.Size() == 1);
    const render::RenderSubsurfaceProfileAdd& profile = added.subsurfaceProfileAdds[0];
    CHECK(!profile.id.IsNull());
    REQUIRE(profile.desc.settings != nullptr);
    CHECK(profile.desc.settings->meanFreePathDistance == DistanceOf(ProfileP));
    REQUIRE(added.materialAdds.Size() == 2);
    for (const render::RenderMaterialAdd& material : added.materialAdds) {
        CHECK(material.desc.subsurfaceProfileCount == 1);
        REQUIRE(material.desc.subsurfaceProfiles.Size() == 1);
        CHECK(material.desc.subsurfaceProfiles[0] == profile.id);
        CHECK(material.desc.subsurfaceProfileOverride.IsNull());
    }

    CHECK(rig.connection->LiveSubsurfaceProfiles() == 1);
    CHECK(rig.connection->SubsurfaceProfileUsers(ProfileP) == 2);
    const render::RenderSubsurfaceProfileId profileId = profile.id;
    REQUIRE(Accept(rig));

    REQUIRE(rig.world->DestroyComponent(first));
    REQUIRE(rig.Frame(frame));
    const render::SceneChangeList& firstGone = frame.packets[0].changes;
    CHECK(firstGone.materialRemoves.Size() == 1);
    CHECK(firstGone.subsurfaceProfileRemoves.IsEmpty());
    CHECK(rig.connection->SubsurfaceProfileUsers(ProfileP) == 1);
    REQUIRE(Accept(rig));

    REQUIRE(rig.world->DestroyComponent(second));
    REQUIRE(rig.Frame(frame));
    const render::SceneChangeList& secondGone = frame.packets[0].changes;
    CHECK(secondGone.materialRemoves.Size() == 1);
    REQUIRE(secondGone.subsurfaceProfileRemoves.Size() == 1);
    CHECK(secondGone.subsurfaceProfileRemoves[0] == profileId);
    CHECK(rig.connection->LiveSubsurfaceProfiles() == 0);
    REQUIRE(Accept(rig));
    CHECK(rig.connection->PendingReleases() == 0);
}

// 받아들여지지 않은 packet 뒤 다음 packet에 같은 id로 다시 싣고 사용자를 다시 잡지 않는다. 보낸
// 적 없이 놓으면 제거 없이 바로 놓고, 다음 추가는 같은 index(새 세대)를 쓴다.
TEST(WorldIntegration_RenderSceneProfileRetryAndUnsentRelease) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    REQUIRE(Prime(rig));
    const AssetId slots[1] = {ProfileP};
    ReadyWith(rig.resources, MaterialAsset, Span<const AssetId>(slots, 1));
    ObjectHandle actor;
    const ObjectHandle component = rig.AddMesh(actor);
    REQUIRE(!component.IsNull());

    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.subsurfaceProfileAdds.Size() == 1);
    const render::RenderSubsurfaceProfileId sent =
        frame.packets[0].changes.subsurfaceProfileAdds[0].id;
    rig.connection->Commit(false);
    REQUIRE(rig.Frame(frame));
    const render::SceneChangeList& retried = frame.packets[0].changes;
    REQUIRE(retried.subsurfaceProfileAdds.Size() == 1);
    CHECK(retried.subsurfaceProfileAdds[0].id == sent);
    REQUIRE(retried.materialAdds.Size() == 1);
    REQUIRE(retried.materialAdds[0].desc.subsurfaceProfiles.Size() == 1);
    CHECK(retried.materialAdds[0].desc.subsurfaceProfiles[0] == sent);
    CHECK(rig.connection->SubsurfaceProfileUsers(ProfileP) == 1);
    rig.connection->Commit(false);

    REQUIRE(rig.world->DestroyComponent(component));
    REQUIRE(rig.Frame(frame));
    const render::SceneChangeList& released = frame.packets[0].changes;
    CHECK(released.subsurfaceProfileAdds.IsEmpty() && released.subsurfaceProfileRemoves.IsEmpty());
    CHECK(released.materialAdds.IsEmpty() && released.materialRemoves.IsEmpty());
    CHECK(rig.connection->LiveSubsurfaceProfiles() == 0);
    CHECK(rig.connection->SubsurfaceProfileUsers(ProfileP) == 0);
    REQUIRE(Accept(rig));
    CHECK(rig.connection->PendingReleases() == 0);

    ObjectHandle againActor;
    REQUIRE(!rig.AddMesh(againActor).IsNull());
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.subsurfaceProfileAdds.Size() == 1);
    const render::RenderSubsurfaceProfileId reused =
        frame.packets[0].changes.subsurfaceProfileAdds[0].id;
    CHECK(reused.slot.index == sent.slot.index);
    CHECK(reused != sent);
    REQUIRE(Accept(rig));
}

// M1·M2가 P를 쓰고 M1만 받아들여진 뒤(M2 추가는 거부, 그 뒤 캐시 항목이 Failed) M1을 놓으면 M1
// 제거만 실리고, 보낸 적 없는 M2를 놓으면 P 제거가 혼자 실린다(기록한 목록으로 놓는다).
TEST(WorldIntegration_RenderSceneProfileRemoveAfterLastUser) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    REQUIRE(Prime(rig));
    const AssetId slots[1] = {ProfileP};
    ReadyWith(rig.resources, MaterialAsset, Span<const AssetId>(slots, 1));
    ObjectHandle firstActor;
    const ObjectHandle first = rig.AddMeshTo(*rig.world, firstActor, MaterialAsset);
    REQUIRE(!first.IsNull());
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.subsurfaceProfileAdds.Size() == 1);
    const render::RenderSubsurfaceProfileId profileId =
        frame.packets[0].changes.subsurfaceProfileAdds[0].id;
    REQUIRE(Accept(rig));

    ReadyWith(rig.resources, SecondMaterial, Span<const AssetId>(slots, 1));
    ObjectHandle secondActor;
    const ObjectHandle second = rig.AddMeshTo(*rig.world, secondActor, SecondMaterial);
    REQUIRE(!second.IsNull());
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.materialAdds.Size() == 1);
    CHECK(frame.packets[0].changes.subsurfaceProfileAdds.IsEmpty());
    CHECK(rig.connection->SubsurfaceProfileUsers(ProfileP) == 2);
    rig.connection->Commit(false);
    // 캐시 항목이 Failed가 된다(정보에 profile이 없다 — 놓기는 기록으로 한다).
    rig.resources.Ensure(SecondMaterial).state = MaterialRenderState::Failed;

    REQUIRE(rig.world->DestroyComponent(first));
    REQUIRE(rig.Frame(frame));
    const render::SceneChangeList& firstGone = frame.packets[0].changes;
    CHECK(firstGone.materialAdds.IsEmpty());
    CHECK(firstGone.materialRemoves.Size() == 1);
    CHECK(firstGone.subsurfaceProfileRemoves.IsEmpty());
    CHECK(rig.connection->SubsurfaceProfileUsers(ProfileP) == 1);
    REQUIRE(Accept(rig));

    REQUIRE(rig.world->DestroyComponent(second));
    REQUIRE(rig.Frame(frame));
    const render::SceneChangeList& alone = frame.packets[0].changes;
    CHECK(alone.materialRemoves.IsEmpty());
    REQUIRE(alone.subsurfaceProfileRemoves.Size() == 1);
    CHECK(alone.subsurfaceProfileRemoves[0] == profileId);
    CHECK(rig.connection->SubsurfaceProfileUsers(ProfileP) == 0);
    REQUIRE(Accept(rig));
    CHECK(rig.connection->PendingReleases() == 0);
}

// 월드가 없으면 profile 제거만 남아도 관리용 packet(장면 null)에 싣는다: 메시·머티리얼 추가는
// 거부되어 보낸 적이 없고(바로 놓는다) profile 추가만 받아들여진 상태에서 월드를 없앤다.
TEST(WorldIntegration_RenderSceneProfileRemoveHousekeeping) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    REQUIRE(Prime(rig));
    const AssetId slots[1] = {ProfileP};
    ReadyWith(rig.resources, MaterialAsset, Span<const AssetId>(slots, 1));
    ObjectHandle actor;
    REQUIRE(!rig.AddMesh(actor).IsNull());
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    const render::SceneChangeList& first = frame.packets[0].changes;
    REQUIRE(first.meshAdds.Size() == 1 && first.materialAdds.Size() == 1 &&
            first.subsurfaceProfileAdds.Size() == 1);
    const render::RenderSubsurfaceProfileId profileId = first.subsurfaceProfileAdds[0].id;
    rig.connection->Commit(false);
    // 메시·머티리얼은 더 싣지 않는다(준비 안 됨·Failed) — profile 추가만 다시 실린다.
    rig.resources.meshReady = false;
    rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Failed;
    REQUIRE(rig.Frame(frame));
    const render::SceneChangeList& profileOnly = frame.packets[0].changes;
    CHECK(profileOnly.meshAdds.IsEmpty() && profileOnly.materialAdds.IsEmpty());
    REQUIRE(profileOnly.subsurfaceProfileAdds.Size() == 1);
    CHECK(profileOnly.subsurfaceProfileAdds[0].id == profileId);
    REQUIRE(Accept(rig));

    rig.world.Reset();
    rig.scene = nullptr;
    (void)rig.arena.Reset();
    rig.connection->Update();
    REQUIRE(rig.connection->BuildFrame(rig.arena, nullptr, nullptr, frame));
    REQUIRE(frame.packets.Size() == 1);
    const render::RendererFramePacket& housekeeping = frame.packets[0];
    CHECK(housekeeping.scene == render::RenderSceneId{});
    CHECK(housekeeping.changes.meshRemoves.IsEmpty());
    CHECK(housekeeping.changes.materialRemoves.IsEmpty());
    REQUIRE(housekeeping.changes.subsurfaceProfileRemoves.Size() == 1);
    CHECK(housekeeping.changes.subsurfaceProfileRemoves[0] == profileId);
    CHECK(housekeeping.changes.subsurfaceProfileAdds.IsEmpty());
    REQUIRE(Accept(rig));
    CHECK(rig.connection->PendingReleases() == 0);
    CHECK(rig.connection->LiveSubsurfaceProfiles() == 0);
}

// Retiring 중(제거가 거부되어 아직 렌더러에 있다) 같은 머티리얼을 다시 쓰면 새 머티리얼·profile
// id의 추가와 옛 id의 제거가 같은 packet에 실린다(옛 index는 받아들여진 뒤에만 다시 쓴다).
TEST(WorldIntegration_RenderSceneProfileReuseWhileRetiring) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    REQUIRE(Prime(rig));
    const AssetId slots[1] = {ProfileP};
    ReadyWith(rig.resources, MaterialAsset, Span<const AssetId>(slots, 1));
    ObjectHandle actor;
    const ObjectHandle component = rig.AddMesh(actor);
    REQUIRE(!component.IsNull());
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.materialAdds.Size() == 1 &&
            frame.packets[0].changes.subsurfaceProfileAdds.Size() == 1);
    const render::RenderMaterialId oldMaterial = frame.packets[0].changes.materialAdds[0].id;
    const render::RenderSubsurfaceProfileId oldProfile =
        frame.packets[0].changes.subsurfaceProfileAdds[0].id;
    REQUIRE(Accept(rig));

    REQUIRE(rig.world->DestroyComponent(component));
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.subsurfaceProfileRemoves.Size() == 1);
    rig.connection->Commit(false);

    ObjectHandle againActor;
    REQUIRE(!rig.AddMesh(againActor).IsNull());
    REQUIRE(rig.Frame(frame));
    const render::SceneChangeList& swapped = frame.packets[0].changes;
    REQUIRE(swapped.materialAdds.Size() == 1 && swapped.materialRemoves.Size() == 1);
    CHECK(swapped.materialRemoves[0] == oldMaterial);
    CHECK(swapped.materialAdds[0].id != oldMaterial);
    REQUIRE(swapped.subsurfaceProfileAdds.Size() == 1 &&
            swapped.subsurfaceProfileRemoves.Size() == 1);
    const render::RenderSubsurfaceProfileId newProfile = swapped.subsurfaceProfileAdds[0].id;
    CHECK(swapped.subsurfaceProfileRemoves[0] == oldProfile);
    CHECK(newProfile.slot.index != oldProfile.slot.index);
    REQUIRE(swapped.materialAdds[0].desc.subsurfaceProfiles.Size() == 1);
    CHECK(swapped.materialAdds[0].desc.subsurfaceProfiles[0] == newProfile);
    CHECK(rig.connection->SubsurfaceProfileUsers(ProfileP) == 1);
    REQUIRE(Accept(rig));
    CHECK(rig.connection->PendingReleases() == 0);
    CHECK(rig.connection->LiveSubsurfaceProfiles() == 1);
}

// override는 칸과 별도로 사용자 하나다: 같은 에셋이 칸과 override면 사용자 둘이고 추가는 하나,
// 다른 override는 따로 추가된다. 지우면 사용자가 대칭으로 0이 되어 제거가 실린다.
TEST(WorldIntegration_RenderSceneProfileOverrideUsers) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    REQUIRE(Prime(rig));
    const AssetId sameSlots[1] = {ProfileP};
    const AssetId otherSlots[2] = {ProfileP, ProfileQ};
    ReadyWith(rig.resources, MaterialAsset, Span<const AssetId>(sameSlots, 1), ProfileP);
    ReadyWith(rig.resources, SecondMaterial, Span<const AssetId>(otherSlots, 2), ProfileR);
    ObjectHandle firstActor;
    ObjectHandle secondActor;
    const ObjectHandle first = rig.AddMeshTo(*rig.world, firstActor, MaterialAsset);
    const ObjectHandle second = rig.AddMeshTo(*rig.world, secondActor, SecondMaterial);
    REQUIRE(!first.IsNull() && !second.IsNull());

    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    const render::SceneChangeList& added = frame.packets[0].changes;
    CHECK(added.subsurfaceProfileAdds.Size() == 3);
    CHECK(rig.connection->SubsurfaceProfileUsers(ProfileP) == 3);
    CHECK(rig.connection->SubsurfaceProfileUsers(ProfileQ) == 1);
    CHECK(rig.connection->SubsurfaceProfileUsers(ProfileR) == 1);
    REQUIRE(added.materialAdds.Size() == 2);
    for (const render::RenderMaterialAdd& material : added.materialAdds) {
        const render::RenderMaterialDesc& desc = material.desc;
        REQUIRE(desc.subsurfaceProfileCount == desc.subsurfaceProfiles.Size());
        REQUIRE(!desc.subsurfaceProfileOverride.IsNull());
        const render::RenderSubsurfaceProfileAdd* overrideAdd =
            FindProfileAdd(added, desc.subsurfaceProfileOverride);
        REQUIRE(overrideAdd != nullptr);
        if (desc.subsurfaceProfiles.Size() == 1) {
            CHECK(desc.subsurfaceProfileOverride == desc.subsurfaceProfiles[0]);
            CHECK(overrideAdd->desc.settings->meanFreePathDistance == DistanceOf(ProfileP));
        } else {
            REQUIRE(desc.subsurfaceProfiles.Size() == 2);
            CHECK(desc.subsurfaceProfileOverride != desc.subsurfaceProfiles[0]);
            CHECK(desc.subsurfaceProfileOverride != desc.subsurfaceProfiles[1]);
            CHECK(overrideAdd->desc.settings->meanFreePathDistance == DistanceOf(ProfileR));
            const render::RenderSubsurfaceProfileAdd* q =
                FindProfileAdd(added, desc.subsurfaceProfiles[1]);
            REQUIRE(q != nullptr);
            CHECK(q->desc.settings->meanFreePathDistance == DistanceOf(ProfileQ));
        }
    }

    REQUIRE(Accept(rig));
    REQUIRE(rig.world->DestroyComponent(first));
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.subsurfaceProfileRemoves.IsEmpty());
    CHECK(rig.connection->SubsurfaceProfileUsers(ProfileP) == 1);
    REQUIRE(Accept(rig));
    REQUIRE(rig.world->DestroyComponent(second));
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.subsurfaceProfileRemoves.Size() == 3);
    CHECK(rig.connection->LiveSubsurfaceProfiles() == 0);
    REQUIRE(Accept(rig));
}

// profile 추가는 첫 월드 packet, 제거는 마지막 월드 packet에 실린다(두 번째 월드의 머티리얼이어도).
TEST(WorldIntegration_RenderSceneProfileTwoWorlds) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    REQUIRE(rig.AttachSecondWorld());
    REQUIRE(Prime(rig));
    const AssetId slots[1] = {ProfileP};
    ReadyWith(rig.resources, MaterialAsset, Span<const AssetId>(slots, 1));
    ObjectHandle actor;
    const ObjectHandle component = rig.AddMeshTo(*rig.secondWorld, actor, MaterialAsset);
    REQUIRE(!component.IsNull());

    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets.Size() == 2);
    CHECK(frame.packets[0].changes.subsurfaceProfileAdds.Size() == 1);
    CHECK(frame.packets[0].changes.materialAdds.Size() == 1);
    CHECK(frame.packets[1].changes.subsurfaceProfileAdds.IsEmpty());
    REQUIRE(Accept(rig));

    REQUIRE(rig.secondWorld->DestroyComponent(component));
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets.Size() == 2);
    CHECK(frame.packets[0].changes.subsurfaceProfileRemoves.IsEmpty());
    CHECK(frame.packets[1].changes.subsurfaceProfileRemoves.Size() == 1);
    CHECK(frame.packets[1].changes.materialRemoves.Size() == 1);
    REQUIRE(Accept(rig));
}

// 잡기는 머티리얼 단위로 원자적이다: 할당 실패를 한 지점씩 넣으면 그 프레임은 머티리얼·profile
// 추가를 싣지 않고(Error 로그 하나) 사용자가 하나도 남지 않으며, 다음 프레임에 정확한 수로 싣는다.
TEST(WorldIntegration_RenderSceneProfileTakeIsAtomic) {
    uint32 failures = 0;
    for (uint64 failAt = 1;; ++failAt) {
        REQUIRE(failAt < FailureAttemptLimit);
        SystemAllocator inner;
        test::NFailAllocator gate(inner);
        ConnectionErrors errors;
        REQUIRE(errors.started);
        SceneRig rig;
        rig.connectionAllocator = &gate;
        REQUIRE(rig.Begin());
        REQUIRE(Prime(rig));
        ObjectHandle actor;
        REQUIRE(!rig.AddMesh(actor).IsNull());
        // 머티리얼이 Loading인 프레임에 메시·머티리얼 사용자를 먼저 잡는다(실패 주입은 profile
        // 잡기만 겨눈다).
        RenderSceneFrame frame;
        REQUIRE(rig.Frame(frame));
        rig.connection->Commit(true);
        const AssetId slots[2] = {ProfileP, ProfileQ};
        ReadyWith(rig.resources, MaterialAsset, Span<const AssetId>(slots, 2), ProfileR);

        // Tick·Update는 실패 없이, BuildFrame만 실패를 넣는다.
        (void)rig.arena.Reset();
        REQUIRE(rig.world->Tick(1.0 / 60.0));
        rig.connection->Update();
        gate.FailOnAttempt(failAt);
        auto built = rig.connection->BuildFrame(rig.arena, nullptr, nullptr, frame);
        gate.DisableFailure();
        REQUIRE(built);
        const render::SceneChangeList& changes = frame.packets[0].changes;
        if (!changes.materialAdds.IsEmpty()) {
            CHECK(changes.subsurfaceProfileAdds.Size() == 3);
            CHECK(rig.connection->SubsurfaceProfileUsers(ProfileP) == 1);
            CHECK(rig.connection->SubsurfaceProfileUsers(ProfileQ) == 1);
            CHECK(rig.connection->SubsurfaceProfileUsers(ProfileR) == 1);
            CHECK(errors.Count() == 0);
            rig.connection->Commit(true);
            break;
        }

        ++failures;
        CHECK(changes.subsurfaceProfileAdds.IsEmpty());
        CHECK(rig.connection->LiveSubsurfaceProfiles() == 0);
        CHECK(errors.Count() == 1);
        rig.connection->Commit(true);

        REQUIRE(rig.Frame(frame));
        const render::SceneChangeList& retried = frame.packets[0].changes;
        CHECK(retried.materialAdds.Size() == 1);
        CHECK(retried.subsurfaceProfileAdds.Size() == 3);
        CHECK(rig.connection->LiveSubsurfaceProfiles() == 3);
        CHECK(rig.connection->SubsurfaceProfileUsers(ProfileP) == 1);
        CHECK(rig.connection->SubsurfaceProfileUsers(ProfileQ) == 1);
        CHECK(rig.connection->SubsurfaceProfileUsers(ProfileR) == 1);
        rig.connection->Commit(true);
    }

    CHECK(failures >= MinimumFailurePoints);
}

// 잡기 실패가 이어지면 매 프레임 다시 시도하지만 Error는 머티리얼마다 한 번이다. 성공한 뒤에는
// 표지를 지운다.
TEST(WorldIntegration_RenderSceneProfileTakeFailureReportedOnce) {
    SystemAllocator inner;
    test::NFailAllocator gate(inner);
    ConnectionErrors errors;
    REQUIRE(errors.started);
    SceneRig rig;
    rig.connectionAllocator = &gate;
    REQUIRE(rig.Begin());
    REQUIRE(Prime(rig));
    ObjectHandle actor;
    REQUIRE(!rig.AddMesh(actor).IsNull());
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    rig.connection->Commit(true);
    const AssetId slots[1] = {ProfileP};
    ReadyWith(rig.resources, MaterialAsset, Span<const AssetId>(slots, 1));

    // 매 프레임 BuildFrame의 첫 할당(잡은 목록 기록)이 실패한다.
    constexpr uint32 FailingFrames = 3;
    for (uint32 attempt = 0; attempt < FailingFrames; ++attempt) {
        (void)rig.arena.Reset();
        REQUIRE(rig.world->Tick(1.0 / 60.0));
        rig.connection->Update();
        gate.FailOnAttempt(1);
        auto built = rig.connection->BuildFrame(rig.arena, nullptr, nullptr, frame);
        gate.DisableFailure();
        REQUIRE(built);
        CHECK(frame.packets[0].changes.materialAdds.IsEmpty());
        rig.connection->Commit(true);
    }

    CHECK(errors.Count() == 1);
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.materialAdds.Size() == 1);
    CHECK(rig.connection->SubsurfaceProfileUsers(ProfileP) == 1);
    rig.connection->Commit(true);
    CHECK(errors.Count() == 1);
}

// 월드가 없는 프레임에 Ready인 엔진 기본 머티리얼은 추가로 받아들여진 것이 아니다: 그 프레임을
// 받아들여도 첫 월드 packet에 기본 머티리얼 추가가 실린다(32.6.12절 — 추가 표지를 지운다).
TEST(WorldIntegration_RenderSceneNoWorldFrameKeepsAdds) {
    SceneRig rig;
    REQUIRE(rig.StartConnection());
    REQUIRE(rig.connection->IsReady());
    RenderSceneFrame frame;
    REQUIRE(rig.connection->BuildFrame(rig.arena, nullptr, nullptr, frame));
    CHECK(frame.packets.IsEmpty());
    rig.connection->Commit(true);

    REQUIRE(rig.AttachWorld());
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets.Size() == 1);
    const render::SceneChangeList& first = frame.packets[0].changes;
    REQUIRE(!first.engineDefaultMaterial.IsNull());
    REQUIRE(first.materialAdds.Size() == 1);
    CHECK(first.materialAdds[0].id == first.engineDefaultMaterial);
    rig.connection->Commit(true);
}

} // namespace render_scene_profile_tests_file
