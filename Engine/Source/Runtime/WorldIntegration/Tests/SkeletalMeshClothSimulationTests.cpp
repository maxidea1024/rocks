#include "RagdollTestSupport.h"

#include "../Private/Components/SkeletalMeshClothHitch.h"

// SkeletalMeshComponent 천 인스턴스 시험이다(Docs/Design/ClothSimulation 13.3.5–13.3.13절 —
// CX7b1b2a): 만들기 조건(물리 장면·허용·CVar·천 없는 메시·메시 교체), 만든 직후 빈 결과와 첫 진행
// 뒤 결과, 진행 막기(disableClothSimulation·보이지 않음), 돌지 않는 프레임(정지·CVar·천 없는 LOD),
// teleport 문턱 거리, GetCurrentClothingData 기다림 칸, hitch 식, bounds·HardReset(CX7b1b2b).
namespace rocks::test::skeletal_mesh_cloth_simulation_tests_file {

using ragdoll_test_support::UsePhysicsWorld;
using skinned_mesh_component_tests_file::EmptyActor;
using skinned_mesh_component_tests_file::Fixture;
using skinned_mesh_component_tests_file::HeroAsset;
using skinned_mesh_component_tests_file::SettingsFixture;
using skinned_mesh_component_tests_file::SkinnedAssets;

namespace {

constexpr double ClothSimFrame = 1.0 / 60.0;
// 천 항목은 첫 주 Tick이 등록하므로 첫 결과까지 두 프레임을 진행한다.
constexpr int ClothSimFirstResultFrames = 2;
// 자유 정점이 고정 정점에 매달려 메시 bounds 아래로 늘어질 만큼의 프레임 수다(0.5초).
constexpr int ClothSimHangFrames = 30;
constexpr StringView ClothSimEnabledName = "physics.cloth.enabled";
// 시험 메시 LOD 수와 천 LOD 비트다. 시험 메시 최소 LOD가 1이라 자동 예측 LOD는 1이다.
constexpr uint32 ClothSimLods = 2;
constexpr uint32 ClothSimAllLods = 3u;
// LOD 셋 가운데 LOD 1만 천이 있는 메시와 천 없는 LOD 2를 고르는 강제 값이다.
constexpr uint32 ClothSimThreeLods = 3;
constexpr uint32 ClothSimSecondLodOnly = 2u;
constexpr int32 ClothSimForceLastLod = 3;
// 시험 천 정점 수·고정 정점 0·자유 정점 3의 기준 위치(cm)다(AddTestCloth).
constexpr usize ClothSimVertices = 4;
constexpr uint32 ClothSimFreeVertex = 3;
const Vec3 ClothSimFreeRest(10.0f, 10.0f, 0.0f);
constexpr float ClothSimTolerance = 1.0e-3f;
// teleport 시험: 옮기는 거리(cm — 기본 문턱 300보다 크다)와 결과 거리 판정 값이다. teleport면
// skin pose로 reset한 뒤 한 프레임 낙하(1 cm 안쪽)만 남고, 아니면 고정 정점에 이어진 늘이기
// 구속에 끌려 7 cm 남짓 뒤처진다.
constexpr double ClothSimJump = 1000.0;
constexpr float ClothSimNear = 2.0f;
constexpr float ClothSimFar = 5.0f;

float ClothSimDistance(const Vec3& a, const Vec3& b) noexcept {
    const Vec3 d = a - b;
    return math::Sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
}

// 물리 장면이 있는 Game World(physics가 참)나 물리 없는 Game World와 천 시험 메시 컴포넌트다.
struct ClothSimRig {
    explicit ClothSimRig(bool physics = true) noexcept : settings(fixture), assets(fixture) {
        ready = fixture.registered && settings.ready && assets.ready;
        if (ready && physics) {
            ready = UsePhysicsWorld(fixture, subsystems);
        } else if (ready) {
            ready = fixture.world->Initialize().IsOk() && fixture.world->BeginPlay().IsOk();
        }
    }

    // 새 Actor에 lodCount LOD·clothLodMask 천 메시 컴포넌트를 더한다(실패면 빈 handle).
    ObjectHandle AddMesh(uint32 clothLodMask, uint32 lodCount = ClothSimLods) noexcept {
        auto actor = fixture.world->SpawnActor<EmptyActor>(SpawnParams{});
        if (!actor) {
            return {};
        }

        auto added = fixture.world->AddComponent<SkeletalMeshComponent>(actor.Value());
        if (!added) {
            return {};
        }

        const ObjectHandle mesh = added.Value();
        return Apply(mesh, clothLodMask, lodCount) ? mesh : ObjectHandle{};
    }

    // 메시 사본을 바꿔 넣는다(메시 교체).
    bool Apply(ObjectHandle mesh, uint32 clothLodMask, uint32 lodCount = ClothSimLods) noexcept {
        auto shared = assets.ReadWithLods(fixture.allocator, lodCount, 0, {}, false, clothLodMask);
        auto applied = fixture.world->With<SkeletalMeshComponent>(
            mesh, [&](SkeletalMeshComponent& component) noexcept -> Result<void> {
                SoftObjectRef<SkinnedAsset> hero(fixture.allocator);
                if (auto assigned = hero.TryAssign(HeroAsset, {}); !assigned) {
                    return assigned;
                }

                if (auto set = component.SetSkinnedAsset(hero); !set) {
                    return set;
                }

                return component.ApplyLoadedSkinnedMesh(HeroAsset, shared);
            });
        return shared && applied.IsOk();
    }

    template <class Fn>
    bool With(ObjectHandle mesh, Fn&& fn) noexcept {
        auto called = fixture.world->With<SkeletalMeshComponent>(
            mesh, [&](SkeletalMeshComponent& component) noexcept {
                fn(component);
                return true;
            });
        return called && called.Value();
    }

    void Frames(int count) noexcept {
        for (int frame = 0; frame < count; ++frame) {
            CHECK(fixture.world->Tick(ClothSimFrame));
        }
    }

    // 천 0번 결과의 vertex 위치다(결과가 없으면 거짓). 기다림 칸을 켠다.
    bool Position(ObjectHandle mesh, uint32 vertex, Vec3& out) noexcept {
        bool found = false;
        CHECK(With(mesh, [&](SkeletalMeshComponent& component) noexcept {
            component.SetWaitForParallelClothTask(true);
            found = component.GetClothSimulatedPosition(0, vertex, out);
        }));
        return found;
    }

    bool HasSimulation(ObjectHandle mesh) noexcept {
        bool has = false;
        CHECK(With(mesh, [&](SkeletalMeshComponent& component) noexcept {
            has = component.HasClothingSimulation();
        }));
        return has;
    }

    ClothTeleportMode Mode(ObjectHandle mesh) noexcept {
        ClothTeleportMode mode = ClothTeleportMode::None;
        CHECK(With(mesh, [&](SkeletalMeshComponent& component) noexcept {
            mode = component.GetClothTeleportMode();
        }));
        return mode;
    }

    Fixture fixture;
    SettingsFixture settings;
    SkinnedAssets assets;
    WorldSubsystemType subsystems[1];
    bool ready = false;
};

} // namespace

// 만든 직후 결과는 비어 있고(문맥 LOD 없음 — 13.3.5절 8), 첫 진행 뒤 천마다 결과가 있다. 고정
// 정점은 skin 위치에 있고 자유 정점은 중력으로 내려간다. 범위 밖 번호는 거짓이다.
TEST(SkeletalMeshClothSim_CreateThenStep) {
    ClothSimRig rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = rig.AddMesh(ClothSimAllLods);
    REQUIRE(!mesh.IsNull());
    CHECK(rig.With(mesh, [](SkeletalMeshComponent& c) noexcept {
        CHECK(c.HasClothingSimulation());
        c.SetWaitForParallelClothTask(true);
        const Span<const ClothSimResult> data = c.GetCurrentClothingData();
        REQUIRE(data.Size() == 1);
        CHECK(data[0].positions.IsEmpty());
    }));

    rig.Frames(ClothSimFirstResultFrames);
    Vec3 pinned;
    REQUIRE(rig.Position(mesh, 0, pinned));
    CHECK(ClothSimDistance(pinned, Vec3(0.0f, 0.0f, 0.0f)) <= ClothSimTolerance);
    Vec3 first;
    REQUIRE(rig.Position(mesh, ClothSimFreeVertex, first));
    rig.Frames(10);
    Vec3 later;
    REQUIRE(rig.Position(mesh, ClothSimFreeVertex, later));
    CHECK(later.z < first.z);
    CHECK(rig.With(mesh, [](SkeletalMeshComponent& c) noexcept {
        CHECK(c.GetCurrentClothingData()[0].positions.Size() == ClothSimVertices);
        Vec3 unused;
        CHECK(!c.GetClothSimulatedPosition(0, static_cast<uint32>(ClothSimVertices), unused));
        CHECK(!c.GetClothSimulatedPosition(1, 0, unused));
    }));
}

// 인스턴스를 만들지 않는 조건: 물리 장면 없음, allowClothActors 꺼짐(RecreateClothingActors가
// 반영), CVar 꺼짐, 천 없는 메시. 메시 교체는 다시 만든다.
TEST(SkeletalMeshClothSim_CreationConditions) {
    {
        ClothSimRig plainWorld(false);
        REQUIRE(plainWorld.ready);
        const ObjectHandle mesh = plainWorld.AddMesh(ClothSimAllLods);
        REQUIRE(!mesh.IsNull());
        CHECK(!plainWorld.HasSimulation(mesh));
    }

    ClothSimRig rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = rig.AddMesh(ClothSimAllLods);
    REQUIRE(!mesh.IsNull());
    CHECK(rig.HasSimulation(mesh));
    CHECK(rig.With(mesh, [](SkeletalMeshComponent& c) noexcept {
        c.SetAllowClothActors(false);
        CHECK(c.HasClothingSimulation());
        CHECK(c.RecreateClothingActors());
        CHECK(!c.HasClothingSimulation());
        c.SetAllowClothActors(true);
        CHECK(c.RecreateClothingActors());
        CHECK(c.HasClothingSimulation());
    }));

    REQUIRE(rig.settings.Assign(ClothSimEnabledName, "false"));
    CHECK(rig.With(mesh, [](SkeletalMeshComponent& c) noexcept {
        CHECK(c.RecreateClothingActors());
        CHECK(!c.HasClothingSimulation());
    }));
    REQUIRE(rig.settings.Assign(ClothSimEnabledName, "true"));

    const ObjectHandle plain = rig.AddMesh(0);
    REQUIRE(!plain.IsNull());
    CHECK(!rig.HasSimulation(plain));

    // 메시 교체: 천 없는 사본이면 지우고, 천 있는 사본이면 다시 만든다.
    REQUIRE(rig.Apply(mesh, 0));
    CHECK(!rig.HasSimulation(mesh));
    REQUIRE(rig.Apply(mesh, ClothSimAllLods));
    CHECK(rig.HasSimulation(mesh));
}

// disableClothSimulation이면 진행하지 않고(결과 그대로), 보이지 않으면 다음 진행을 reset으로 건다.
// 진행한 프레임은 teleport 모드를 지운다.
TEST(SkeletalMeshClothSim_StepGates) {
    ClothSimRig rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = rig.AddMesh(ClothSimAllLods);
    REQUIRE(!mesh.IsNull());
    rig.Frames(2);
    Vec3 before;
    REQUIRE(rig.Position(mesh, ClothSimFreeVertex, before));

    CHECK(rig.With(mesh,
                   [](SkeletalMeshComponent& c) noexcept { c.SetDisableClothSimulation(true); }));
    rig.Frames(3);
    Vec3 frozen;
    REQUIRE(rig.Position(mesh, ClothSimFreeVertex, frozen));
    CHECK(ClothSimDistance(frozen, before) == 0.0f);

    CHECK(rig.With(mesh, [](SkeletalMeshComponent& c) noexcept {
        c.SetDisableClothSimulation(false);
        c.SetVisibilityBasedPoseTick(VisibilityBasedPoseTick::OnlyTickMontagesWhenNotRendered);
    }));
    rig.Frames(1);
    CHECK(rig.Mode(mesh) == ClothTeleportMode::TeleportAndReset);
    Vec3 hidden;
    REQUIRE(rig.Position(mesh, ClothSimFreeVertex, hidden));
    CHECK(ClothSimDistance(hidden, before) == 0.0f);

    CHECK(rig.With(mesh, [](SkeletalMeshComponent& c) noexcept {
        c.SetVisibilityBasedPoseTick(VisibilityBasedPoseTick::AlwaysTickPose);
    }));
    rig.Frames(1);
    CHECK(rig.Mode(mesh) == ClothTeleportMode::None);
}

// 천 항목이 돌지 않는 프레임: 정지·CVar 꺼짐이면 결과 공간만 맞추고(결과 유지, teleport 모드는
// 지우지 않음), 예측 LOD에 천이 없으면 다음 진행을 reset으로 건다.
TEST(SkeletalMeshClothSim_NotTickingFrames) {
    ClothSimRig rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = rig.AddMesh(ClothSimAllLods);
    REQUIRE(!mesh.IsNull());
    rig.Frames(ClothSimFirstResultFrames);

    CHECK(rig.With(mesh, [](SkeletalMeshComponent& c) noexcept {
        c.SuspendClothingSimulation();
        c.ForceClothNextUpdateTeleport();
    }));
    rig.Frames(1);
    Vec3 position;
    CHECK(rig.Position(mesh, ClothSimFreeVertex, position));
    CHECK(rig.Mode(mesh) == ClothTeleportMode::Teleport);
    CHECK(rig.With(mesh, [](SkeletalMeshComponent& c) noexcept { c.ResumeClothingSimulation(); }));
    rig.Frames(ClothSimFirstResultFrames);
    CHECK(rig.Mode(mesh) == ClothTeleportMode::None);

    REQUIRE(rig.settings.Assign(ClothSimEnabledName, "false"));
    rig.Frames(1);
    CHECK(rig.Position(mesh, ClothSimFreeVertex, position));
    CHECK(rig.Mode(mesh) == ClothTeleportMode::None);
    REQUIRE(rig.settings.Assign(ClothSimEnabledName, "true"));

    const ObjectHandle partial = rig.AddMesh(ClothSimSecondLodOnly, ClothSimThreeLods);
    REQUIRE(!partial.IsNull());
    CHECK(rig.HasSimulation(partial));
    CHECK(rig.With(partial, [](SkeletalMeshComponent& c) noexcept {
        CHECK(c.SetForcedLodModel(ClothSimForceLastLod));
    }));
    rig.Frames(1);
    CHECK(rig.Mode(partial) == ClothTeleportMode::TeleportAndReset);
}

// 루트 본이 거리 문턱(기본 300 cm)보다 멀리 옮겨지면 teleport라 자유 정점이 기준 본 근처에 남고,
// 문턱을 끄면(0) 관성으로 뒤처진다. 판정 뒤 앞 루트 본 행렬은 지금 값이다.
TEST(SkeletalMeshClothSim_TeleportDistance) {
    ClothSimRig rig;
    REQUIRE(rig.ready);
    const ObjectHandle teleported = rig.AddMesh(ClothSimAllLods);
    const ObjectHandle dragged = rig.AddMesh(ClothSimAllLods);
    REQUIRE(!teleported.IsNull() && !dragged.IsNull());
    CHECK(rig.With(dragged, [](SkeletalMeshComponent& c) noexcept {
        CHECK(c.SetTeleportDistanceThreshold(0.0f));
    }));
    rig.Frames(2);

    const ObjectHandle moved[] = {teleported, dragged};
    for (const ObjectHandle mesh : moved) {
        CHECK(rig.With(mesh, [](SkeletalMeshComponent& c) noexcept {
            CHECK(c.SetWorldLocationAndRotation(Vec3d(ClothSimJump, 0.0, 0.0), Quatd::Identity()));
        }));
    }

    rig.Frames(1);
    Vec3 near;
    Vec3 far;
    REQUIRE(rig.Position(teleported, ClothSimFreeVertex, near));
    REQUIRE(rig.Position(dragged, ClothSimFreeVertex, far));
    CHECK(ClothSimDistance(near, ClothSimFreeRest) < ClothSimNear);
    CHECK(ClothSimDistance(far, ClothSimFreeRest) > ClothSimFar);
    CHECK(rig.With(teleported, [](SkeletalMeshComponent& c) noexcept {
        CHECK(c.PreviousRootBoneMatrix().m[12] == c.RootBoneWorldMatrix().m[12]);
    }));
}

// 컴포넌트 bounds가 천 결과를 포함한다(13.3.10절): 천이 메시 아래로 늘어지면 bounds 아래 끝이 그
// 정점까지 내려가고, 인스턴스를 지우면 메시 bounds로 돌아간다.
TEST(SkeletalMeshClothSim_BoundsIncludeCloth) {
    ClothSimRig rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = rig.AddMesh(ClothSimAllLods);
    REQUIRE(!mesh.IsNull());
    rig.Frames(ClothSimHangFrames);
    Vec3 hanging;
    REQUIRE(rig.Position(mesh, ClothSimFreeVertex, hanging));
    CHECK(rig.With(mesh, [&](SkeletalMeshComponent& c) noexcept {
        const double clothBottom = c.Bounds().origin.z - c.Bounds().boxExtent.z;
        CHECK(clothBottom <= static_cast<double>(hanging.z) + ClothSimTolerance);
        c.SetAllowClothActors(false);
        CHECK(c.RecreateClothingActors());
        const double meshBottom = c.Bounds().origin.z - c.Bounds().boxExtent.z;
        CHECK(meshBottom > static_cast<double>(hanging.z));
        CHECK(clothBottom < meshBottom);
    }));
}

// HardReset(SetClothTeleportMode — UE 공개 칸 쓰기)은 다음 진행에서 solver를 지금 문맥으로 다시
// 만든다(13.3.5절): 늘어진 천이 skin pose로 돌아가고 모드가 지워진다. 바꾼 geometry 배율도 이때
// 반영된다(오류 없이 진행).
TEST(SkeletalMeshClothSim_HardResetRebuilds) {
    ClothSimRig rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = rig.AddMesh(ClothSimAllLods);
    REQUIRE(!mesh.IsNull());
    rig.Frames(ClothSimHangFrames);
    Vec3 hanging;
    REQUIRE(rig.Position(mesh, ClothSimFreeVertex, hanging));
    CHECK(ClothSimDistance(hanging, ClothSimFreeRest) > ClothSimFar);

    CHECK(rig.With(mesh, [](SkeletalMeshComponent& c) noexcept {
        c.SetClothTeleportMode(ClothTeleportMode::HardReset);
    }));
    rig.Frames(1);
    Vec3 reset;
    REQUIRE(rig.Position(mesh, ClothSimFreeVertex, reset));
    CHECK(ClothSimDistance(reset, ClothSimFreeRest) < ClothSimNear);
    CHECK(rig.Mode(mesh) == ClothTeleportMode::None);
    CHECK(rig.HasSimulation(mesh));

    CHECK(rig.With(mesh, [](SkeletalMeshComponent& c) noexcept {
        CHECK(c.SetClothGeometryScale(2.0f));
        c.SetClothTeleportMode(ClothTeleportMode::HardReset);
    }));
    rig.Frames(ClothSimFirstResultFrames);
    CHECK(rig.HasSimulation(mesh));
    CHECK(rig.Position(mesh, ClothSimFreeVertex, reset));
}

// GetCurrentClothingData: 기다림이 꺼져 있으면 빈 span을 주고 waitForParallelClothTask를 켠다.
TEST(SkeletalMeshClothSim_CurrentDataRequiresWait) {
    ClothSimRig rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = rig.AddMesh(ClothSimAllLods);
    REQUIRE(!mesh.IsNull());
    rig.Frames(1);
    CHECK(rig.With(mesh, [](SkeletalMeshComponent& c) noexcept {
        CHECK(!c.WaitsForParallelClothTask());
        CHECK(c.GetCurrentClothingData().IsEmpty());
        CHECK(c.WaitsForParallelClothTask());
        CHECK(c.GetCurrentClothingData().Size() == 1);
    }));
}

// hitch 식(4.3절): 자르기 전 delta가 최대 × 배수보다 크면 Teleport(같음은 아님, 더 센 모드는
// 그대로), 관성 비율은 min(delta, 최대) / delta 배, CVar 상한은 [0, 1]로 자른다.
TEST(SkeletalMeshClothSim_HitchMath) {
    constexpr float maxDelta = 1.0f / 30.0f;
    constexpr float multiplier = 1.5f;
    const float boundary = maxDelta * multiplier;
    CHECK(ClothHitchTeleportMode(ClothTeleportMode::None, boundary, maxDelta, multiplier) ==
          ClothTeleportMode::None);
    CHECK(ClothHitchTeleportMode(ClothTeleportMode::None, 0.1f, maxDelta, multiplier) ==
          ClothTeleportMode::Teleport);
    CHECK(ClothHitchTeleportMode(ClothTeleportMode::TeleportAndReset, 0.1f, maxDelta, multiplier) ==
          ClothTeleportMode::TeleportAndReset);
    CHECK(ClothHitchTeleportMode(ClothTeleportMode::HardReset, 0.0f, maxDelta, multiplier) ==
          ClothTeleportMode::HardReset);

    const float frame = 1.0f / 60.0f;
    CHECK(ClothHitchVelocityScale(ClothTeleportMode::None, 1.0f, 1.0f, frame, maxDelta) == 1.0f);
    CHECK(ClothHitchVelocityScale(ClothTeleportMode::None, 1.0f, 1.0f, 0.1f, maxDelta) ==
          1.0f * maxDelta / 0.1f);
    CHECK(ClothHitchVelocityScale(ClothTeleportMode::None, 1.0f, 0.5f, frame, maxDelta) == 0.5f);
    CHECK(ClothHitchVelocityScale(ClothTeleportMode::None, 0.75f, 2.0f, frame, maxDelta) == 0.75f);
    CHECK(ClothHitchVelocityScale(ClothTeleportMode::Teleport, 1.0f, 1.0f, frame, maxDelta) ==
          0.0f);
    CHECK(ClothHitchVelocityScale(ClothTeleportMode::None, 1.0f, 1.0f, 0.0f, maxDelta) == 0.0f);
}

} // namespace rocks::test::skeletal_mesh_cloth_simulation_tests_file
