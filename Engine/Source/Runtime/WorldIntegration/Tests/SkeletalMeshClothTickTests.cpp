#include "SkinnedMeshTestSupport.h"

// SkeletalMeshComponent 천 판정 시험이다(Docs/Design/ClothSimulation 13.3.1절·13.3.3절·13.3.9절 —
// CX7b1b1): 천 칸 기본값·setter 검사, teleport 모드·정지 API, 천 쓰임, 진행 조건 칸마다 천 시작
// 항목 등록 여부, 주 Tick 끄면 해제·켜면 다음 Tick에 등록.
namespace rocks::test::skeletal_mesh_cloth_tick_tests_file {

using skinned_mesh_component_tests_file::EmptyActor;
using skinned_mesh_component_tests_file::ErrorOf;
using skinned_mesh_component_tests_file::Fixture;
using skinned_mesh_component_tests_file::HeroAsset;
using skinned_mesh_component_tests_file::SettingsFixture;
using skinned_mesh_component_tests_file::SkinnedAssets;

namespace {

constexpr double ClothTickFrame = 1.0 / 60.0;
constexpr StringView ClothEnabledName = "physics.cloth.enabled";
constexpr StringView ClothLodThresholdName = "physics.cloth.lod_threshold";
// 시험 메시 LOD 수와 천 섹션이 있는 LOD 비트다. 시험 메시 최소 LOD가 1이라 자동 예측 LOD는 1이다
// (LOD 0은 고를 수 없다). ClothOnSecondLod는 LOD 1만 — LOD 2엔 천이 없다.
constexpr uint32 ClothTickLods = 3;
constexpr uint32 ClothOnSecondLod = 2u;
constexpr uint32 ClothOnFirstTwoLods = 3u;
// 메시 최소 LOD(자동 예측 LOD)와 천 없는 LOD를 고르는 강제 값(LOD 2)이다.
constexpr int32 ClothAutoLod = 1;
constexpr int32 ClothForceLastLod = 3;
// 렌더 값이 없으면 자동 모드는 이전 LOD를 유지하므로 천 있는 LOD 1로 되돌릴 때도 강제한다.
constexpr int32 ClothForceClothLod = 2;

// Game World 하나와 천 판정용 메시 컴포넌트를 만든다.
struct ClothTickRig {
    ClothTickRig() noexcept : assets(fixture), settings(fixture) {
        ready = fixture.registered && assets.ready && settings.ready &&
                fixture.world->Initialize().IsOk() && fixture.world->BeginPlay().IsOk();
        if (ready) {
            auto spawned = fixture.world->SpawnActor<EmptyActor>(SpawnParams{});
            ready = spawned.IsOk();
            actor = ready ? spawned.Value() : ObjectHandle{};
        }
    }

    // clothLodMask 비트 LOD에 천 섹션이 있는 메시를 넣은 컴포넌트다(실패면 빈 handle).
    ObjectHandle AddMesh(uint32 clothLodMask) noexcept {
        auto added = fixture.world->AddComponent<SkeletalMeshComponent>(actor);
        if (!added) {
            return {};
        }

        auto shared =
            assets.ReadWithLods(fixture.allocator, ClothTickLods, 0, {}, false, clothLodMask);
        auto applied = fixture.world->With<SkeletalMeshComponent>(
            added.Value(), [&](SkeletalMeshComponent& component) noexcept -> Result<void> {
                SoftObjectRef<SkinnedAsset> hero(fixture.allocator);
                if (auto assigned = hero.TryAssign(HeroAsset, {}); !assigned) {
                    return assigned;
                }

                if (auto set = component.SetSkinnedAsset(hero); !set) {
                    return set;
                }

                return component.ApplyLoadedSkinnedMesh(HeroAsset, shared);
            });
        return shared && applied ? added.Value() : ObjectHandle{};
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

    // 한 프레임을 진행하고 천 시작 항목이 등록돼 있는지다.
    bool TickRegistered(ObjectHandle mesh) noexcept {
        CHECK(fixture.world->Tick(ClothTickFrame));
        return Registered(mesh);
    }

    bool Registered(ObjectHandle mesh) const noexcept {
        return fixture.world->IsTickFunctionRegistered(
            mesh, SkeletalMeshComponent::ClothStartTickFunction);
    }

    Fixture fixture;
    SkinnedAssets assets;
    SettingsFixture settings;
    ObjectHandle actor;
    bool ready = false;
};

} // namespace

// 4.1절 기본값(UE 생성자), setter 범위 검사(InvalidArgument — 값 유지), teleport 모드 API(높이지
// 않고 바로 씀), 정지·재개(재개는 Teleport).
TEST(SkeletalMeshCloth_DefaultsAndSetters) {
    ClothTickRig rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = rig.AddMesh(ClothOnSecondLod);
    REQUIRE(!mesh.IsNull());
    CHECK(rig.With(mesh, [](SkeletalMeshComponent& c) noexcept {
        CHECK(c.GetAllowClothActors() && !c.DisablesClothSimulation());
        CHECK(!c.CollidesWithEnvironment() && !c.ForcesCollisionUpdate());
        CHECK(c.ClothVelocityScale() == 1.0f && c.ResetsAfterTeleport());
        CHECK(c.ClothBlendWeight() == 1.0f && !c.WaitsForParallelClothTask());
        CHECK(c.GetClothMaxDistanceScale() == 1.0f && c.ClothGeometryScale() == 1.0f);
        CHECK(c.GetTeleportDistanceThreshold() == 300.0f);
        CHECK(c.GetTeleportRotationThreshold() == 0.0f);
        CHECK(c.GetClothTeleportMode() == ClothTeleportMode::None);
        CHECK(!c.IsClothingSimulationSuspended());

        const float infinity = INFINITY;
        CHECK(ErrorOf(c.SetClothVelocityScale(1.5f)) == ErrorCode::InvalidArgument);
        CHECK(ErrorOf(c.SetClothVelocityScale(-0.1f)) == ErrorCode::InvalidArgument);
        CHECK(ErrorOf(c.SetClothBlendWeight(infinity)) == ErrorCode::InvalidArgument);
        CHECK(ErrorOf(c.SetClothMaxDistanceScale(10001.0f)) == ErrorCode::InvalidArgument);
        CHECK(ErrorOf(c.SetClothGeometryScale(-1.0f)) == ErrorCode::InvalidArgument);
        CHECK(ErrorOf(c.SetTeleportDistanceThreshold(infinity)) == ErrorCode::InvalidArgument);
        CHECK(ErrorOf(c.SetTeleportRotationThreshold(infinity)) == ErrorCode::InvalidArgument);
        CHECK(c.ClothVelocityScale() == 1.0f && c.GetClothMaxDistanceScale() == 1.0f);

        CHECK(c.SetClothVelocityScale(0.25f) && c.SetClothBlendWeight(0.5f));
        CHECK(c.SetClothMaxDistanceScale(0.0f) && c.SetClothGeometryScale(2.0f));
        CHECK(c.SetTeleportDistanceThreshold(-1.0f) && c.SetTeleportRotationThreshold(45.0f));
        CHECK(c.ClothVelocityScale() == 0.25f && c.ClothBlendWeight() == 0.5f);
        CHECK(c.GetClothMaxDistanceScale() == 0.0f && c.ClothGeometryScale() == 2.0f);
        CHECK(c.GetTeleportDistanceThreshold() == -1.0f);
        CHECK(c.GetTeleportRotationThreshold() == 45.0f);

        // HardReset 같은 더 센 모드도 덮어쓴다(UE와 같다 — 높이기 없음).
        c.ForceClothNextUpdateTeleportAndReset();
        CHECK(c.GetClothTeleportMode() == ClothTeleportMode::TeleportAndReset);
        c.ForceClothNextUpdateTeleport();
        CHECK(c.GetClothTeleportMode() == ClothTeleportMode::Teleport);
        c.ResetClothTeleportMode();
        CHECK(c.GetClothTeleportMode() == ClothTeleportMode::None);

        c.SuspendClothingSimulation();
        CHECK(c.IsClothingSimulationSuspended());
        c.ResumeClothingSimulation();
        CHECK(!c.IsClothingSimulationSuspended());
        CHECK(c.GetClothTeleportMode() == ClothTeleportMode::Teleport);
    }));
}

// 천 쓰임(LOD별)과 진행 조건 칸마다 천 시작 항목 등록 여부: 허용·CVar·정지·예측 LOD에 천 없음·
// LOD 문턱, 천 없는 메시. 주 Tick을 끄면 바로 해제되고, 켜면 다음 Tick에 등록된다.
TEST(SkeletalMeshCloth_StartTickRegistration) {
    ClothTickRig rig;
    REQUIRE(rig.ready);
    const ObjectHandle cloth = rig.AddMesh(ClothOnSecondLod);
    const ObjectHandle plain = rig.AddMesh(0);
    REQUIRE(!cloth.IsNull() && !plain.IsNull());

    CHECK(rig.With(cloth, [](SkeletalMeshComponent& c) noexcept {
        CHECK(c.HasActiveClothing());
        CHECK(c.HasActiveClothingForLod(1) && !c.HasActiveClothingForLod(0));
        CHECK(!c.HasActiveClothingForLod(2) && !c.HasActiveClothingForLod(-1));
        CHECK(!c.HasActiveClothingForLod(3));
        CHECK(c.PredictedLod() == ClothAutoLod && c.ShouldRunClothTick());
    }));
    CHECK(rig.With(plain, [](SkeletalMeshComponent& c) noexcept {
        CHECK(!c.HasActiveClothing() && !c.CanSimulateClothing());
    }));

    // 시작 처리(OnRegisterTickFunctions)와 첫 주 Tick이 등록한다. 천 없는 메시는 등록하지 않는다.
    CHECK(rig.TickRegistered(cloth));
    CHECK(!rig.Registered(plain));

    // 허용 칸.
    CHECK(rig.With(cloth, [](SkeletalMeshComponent& c) noexcept { c.SetAllowClothActors(false); }));
    CHECK(!rig.TickRegistered(cloth));
    CHECK(rig.With(cloth, [](SkeletalMeshComponent& c) noexcept { c.SetAllowClothActors(true); }));
    CHECK(rig.TickRegistered(cloth));

    // CVar physics.cloth.enabled.
    REQUIRE(rig.settings.Assign(ClothEnabledName, "false"));
    CHECK(!rig.TickRegistered(cloth));
    REQUIRE(rig.settings.Assign(ClothEnabledName, "true"));
    CHECK(rig.TickRegistered(cloth));

    // 정지·재개.
    CHECK(
        rig.With(cloth, [](SkeletalMeshComponent& c) noexcept { c.SuspendClothingSimulation(); }));
    CHECK(!rig.TickRegistered(cloth));
    CHECK(rig.With(cloth, [](SkeletalMeshComponent& c) noexcept { c.ResumeClothingSimulation(); }));
    CHECK(rig.TickRegistered(cloth));

    // 예측 LOD 2에는 천이 없다(진행 가능이지만 진행 아님).
    CHECK(rig.With(cloth, [](SkeletalMeshComponent& c) noexcept {
        CHECK(c.SetForcedLodModel(ClothForceLastLod));
    }));
    CHECK(!rig.TickRegistered(cloth));
    CHECK(rig.With(cloth, [](SkeletalMeshComponent& c) noexcept {
        CHECK(c.PredictedLod() == 2 && c.CanSimulateClothing() && !c.ShouldRunClothTick());
        CHECK(c.SetForcedLodModel(ClothForceClothLod));
    }));
    CHECK(rig.TickRegistered(cloth));

    // 주 Tick 끄기는 바로 해제하고, 켜면 다음 주 Tick이 등록한다.
    CHECK(
        rig.With(cloth, [](SkeletalMeshComponent& c) noexcept { CHECK(c.SetTickEnabled(false)); }));
    CHECK(!rig.Registered(cloth));
    CHECK(!rig.TickRegistered(cloth));
    CHECK(
        rig.With(cloth, [](SkeletalMeshComponent& c) noexcept { CHECK(c.SetTickEnabled(true)); }));
    CHECK(rig.TickRegistered(cloth));
}

// LOD 문턱(physics.cloth.lod_threshold): 0 ≤ 예측 LOD ≤ 문턱일 때만 진행 가능하다(음수 문턱은 모든
// LOD).
TEST(SkeletalMeshCloth_LodThreshold) {
    ClothTickRig rig;
    REQUIRE(rig.ready);
    const ObjectHandle cloth = rig.AddMesh(ClothOnFirstTwoLods);
    REQUIRE(!cloth.IsNull());
    CHECK(
        rig.With(cloth, [](SkeletalMeshComponent& c) noexcept { CHECK(c.SetForcedLodModel(2)); }));
    CHECK(rig.TickRegistered(cloth));

    REQUIRE(rig.settings.Assign(ClothLodThresholdName, "0"));
    CHECK(!rig.TickRegistered(cloth));
    CHECK(rig.With(cloth, [](SkeletalMeshComponent& c) noexcept {
        CHECK(c.PredictedLod() == 1 && !c.CanSimulateClothing());
    }));
    REQUIRE(rig.settings.Assign(ClothLodThresholdName, "1"));
    CHECK(rig.TickRegistered(cloth));
    REQUIRE(rig.settings.Assign(ClothLodThresholdName, "-1"));
    CHECK(rig.TickRegistered(cloth));
}

} // namespace rocks::test::skeletal_mesh_cloth_tick_tests_file
