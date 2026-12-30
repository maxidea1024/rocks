#include "RagdollTestSupport.h"

#include "../Private/Components/SkeletalMeshClothInstance.h"

#include <Base/NumericLimits.h>
#include <Cloth/ClothRuntimeSettings.h>
#include <Cloth/ClothSolver.h>
#include <Platform/PlatformMath.h>
#include <WorldIntegration/Components/ClothInteractor.h>
#include <WorldIntegration/Components/ClothSimulationUpdate.h>
#include <WorldIntegration/Components/ClothSimulationInteractor.h>

// 천 interactor 시험이다(Docs/Design/ClothSimulation 13.6.9절 CX7e2): 천 명령의 칸·변환·마지막 값,
// 없는 속성 무시, 시뮬레이션 명령 차례(ClothConfigUpdated·PhysicsAssetUpdated), 반복 설정, 비유한
// 인자(인스턴스 — solver 값을 직접 본다), 찾기 API, 통계, 동기화 조건, 중력 override, reset,
// 다시 만들기(컴포넌트).
namespace rocks::test::skeletal_mesh_cloth_interactor_tests_file {

using ragdoll_test_support::UsePhysicsWorld;
using skinned_mesh_component_tests_file::EmptyActor;
using skinned_mesh_component_tests_file::Fixture;
using skinned_mesh_component_tests_file::HeroAsset;
using skinned_mesh_component_tests_file::SettingsFixture;
using skinned_mesh_component_tests_file::SkinnedAssets;

namespace {

constexpr double InteractorFrame = 1.0 / 60.0;
// 첫 결과까지(천 항목은 첫 주 Tick이 등록)와 자유 정점이 늘어질 만큼의 프레임 수다.
constexpr int InteractorFirstFrames = 2;
constexpr int InteractorHangFrames = 30;
// 시험 메시 LOD 수와 모든 LOD 천 비트, LOD 셋 중 LOD 1만 천인 비트와 천 없는 LOD 2 강제 값이다.
constexpr uint32 InteractorLods = 2;
constexpr uint32 InteractorAllLods = 3u;
constexpr uint32 InteractorThreeLods = 3;
constexpr uint32 InteractorSecondLodOnly = 2u;
constexpr int32 InteractorForceLastLod = 3;
// 천이 있는 LOD 1 강제 값이다.
constexpr int32 InteractorForceClothLod = 2;
// 천 있는 LOD로 바꾼 뒤 천 시작 항목이 다시 돌 때까지의 프레임 수다(등록 프레임 + 다음 프레임).
constexpr int InteractorLodSwitchFrames = 2;
// 시험 천(AddTestCloth): 자유 정점 3의 기준 위치, 고정·동적 입자 수(앞 두 정점 최대 거리 0)다.
constexpr uint32 InteractorFreeVertex = 3;
const Vec3 InteractorFreeRest(10.0f, 10.0f, 0.0f);
constexpr int32 InteractorKinematic = 2;
constexpr int32 InteractorDynamic = 2;
// 거리 판정(cm): 제자리, reset 뒤 한 프레임 낙하 안쪽, 늘어진 거리다.
constexpr float InteractorStill = 1.0e-3f;
constexpr float InteractorNear = 2.0f;
constexpr float InteractorFar = 5.0f;
// 공유 설정 반복·substep(ClothConfigUpdated 뒤 통계)이다.
constexpr int32 InteractorIterations = 3;
constexpr int32 InteractorSubsteps = 2;
// SimulationCommands의 반복·최대 반복·substep 명령 값과 다음 substep 값이다.
constexpr int32 InteractorCommandIterations = 5;
constexpr int32 InteractorCommandMaxIterations = 20;
constexpr int32 InteractorCommandSubsteps = 3;
constexpr int32 InteractorCommandNextSubsteps = 4;
// 시간 비례 반복을 끄는 CVar다(Stats — 진행 반복 수가 설정 반복 수와 같다).
constexpr StringView InteractorTimeDependentOffName =
    "physics.cloth.disable_time_dependent_iterations";
// 인스턴스 시험의 최대 물리 delta와 문맥 본 수(시험 메시 본 root·arm)다.
constexpr float InteractorMaxDelta = 1.0f / 30.0f;
constexpr usize InteractorBones = 2;

float InteractorDistance(const Vec3& a, const Vec3& b) noexcept {
    const Vec3 d = a - b;
    return math::Sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
}

bool InteractorSame(const ClothWeightedValue& value, float low, float high) noexcept {
    return value.low == low && value.high == high;
}

// 시험 천 데이터 편집이다(AddTestCloth editCloth 문맥).
struct InteractorClothEdit {
    Name name;
    bool removeTether = false;
    bool removeAnimDrive = false;
    bool elements = false;
    bool outer = false;
    bool clothGravityOverride = false;
    bool sharedIterations = false;
};

void InteractorEditCloth(ClothingSimulationData& data, const void* context) noexcept {
    const InteractorClothEdit& edit = *static_cast<const InteractorClothEdit*>(context);
    data.name = edit.name;
    if (edit.removeTether) {
        data.config.tetherStiffness = ClothWeightedValue{0.0f, 0.0f};
    }

    if (edit.removeAnimDrive) {
        data.config.animDriveStiffness = ClothWeightedValue{0.0f, 0.0f};
    }

    data.config.useBendingElements = edit.elements;
    data.config.enableOuterDrag = edit.outer;
    data.config.enableOuterLift = edit.outer;
    if (edit.clothGravityOverride) {
        // 천 설정 중력 override 0이면 천이 떨어지지 않는다.
        data.config.useGravityOverride = true;
        data.config.gravity = Vec3(0.0f, 0.0f, 0.0f);
    }

    if (edit.sharedIterations) {
        data.sharedConfig.iterationCount = InteractorIterations;
        data.sharedConfig.subdivisionCount = InteractorSubsteps;
    }
}

// 물리 장면이 있는 Game World와 천 시험 메시 컴포넌트다.
struct InteractorRig {
    InteractorRig() noexcept : settings(fixture), assets(fixture) {
        ready = fixture.registered && settings.ready && assets.ready &&
                UsePhysicsWorld(fixture, subsystems);
    }

    InteractorRig(const InteractorRig&) = delete;
    InteractorRig& operator=(const InteractorRig&) = delete;

    // 새 Actor에 천 메시 컴포넌트를 더한다(실패면 빈 handle).
    ObjectHandle AddMesh(const InteractorClothEdit& edit, uint32 clothLodMask = InteractorAllLods,
                         uint32 lodCount = InteractorLods) noexcept {
        auto actor = fixture.world->SpawnActor<EmptyActor>(SpawnParams{});
        if (!actor) {
            return {};
        }

        auto added = fixture.world->AddComponent<SkeletalMeshComponent>(actor.Value());
        if (!added) {
            return {};
        }

        const SharedPtr<const SkinnedMeshShared> shared =
            assets.ReadWithLods(fixture.allocator, lodCount, 0, {}, false, clothLodMask, {}, 0,
                                InteractorEditCloth, &edit);
        auto applied = fixture.world->With<SkeletalMeshComponent>(
            added.Value(), [&](SkeletalMeshComponent& component) noexcept -> Result<void> {
                SoftObjectRef<SkinnedAsset> reference(fixture.allocator);
                if (auto assigned = reference.TryAssign(HeroAsset, {}); !assigned) {
                    return assigned;
                }

                if (auto set = component.SetSkinnedAsset(reference); !set) {
                    return set;
                }

                return component.ApplyLoadedSkinnedMesh(HeroAsset, shared);
            });
        return shared && applied.IsOk() ? added.Value() : ObjectHandle{};
    }

    // 메시 없는 메시 컴포넌트다.
    ObjectHandle AddBareMesh() noexcept {
        auto actor = fixture.world->SpawnActor<EmptyActor>(SpawnParams{});
        if (!actor) {
            return {};
        }

        auto added = fixture.world->AddComponent<SkeletalMeshComponent>(actor.Value());
        return added ? added.Value() : ObjectHandle{};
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

    // 컴포넌트 interactor로 fn을 부른다(없으면 거짓).
    template <class Fn>
    bool WithInteractor(ObjectHandle mesh, Fn&& fn) noexcept {
        bool found = false;
        CHECK(With(mesh, [&](SkeletalMeshComponent& component) noexcept {
            ClothSimulationInteractor* interactor = component.GetClothingSimulationInteractor();
            found = interactor != nullptr;
            if (found) {
                fn(*interactor);
            }
        }));
        return found;
    }

    void Frames(int count) noexcept {
        for (int frame = 0; frame < count; ++frame) {
            CHECK(fixture.world->Tick(InteractorFrame));
        }
    }

    // 천 0번 결과의 자유 정점 위치다(결과가 없으면 거짓). 기다림 칸을 켠다.
    bool Free(ObjectHandle mesh, Vec3& out) noexcept {
        bool found = false;
        CHECK(With(mesh, [&](SkeletalMeshComponent& component) noexcept {
            component.SetWaitForParallelClothTask(true);
            found = component.GetClothSimulatedPosition(0, InteractorFreeVertex, out);
        }));
        return found;
    }

    Fixture fixture;
    SettingsFixture settings;
    SkinnedAssets assets;
    WorldSubsystemType subsystems[1];
    bool ready = false;
};

// 인스턴스 시험 묶음이다: 시험 메시로 인스턴스를 만들어 둔다(문맥은 초기화 갈래 — 본 단위).
struct InteractorInstance {
    explicit InteractorInstance(const InteractorClothEdit& edit) noexcept
        : settings(fixture), assets(fixture) {
        if (!fixture.registered || !settings.ready || !assets.ready) {
            return;
        }

        mesh = assets.ReadWithLods(fixture.allocator, InteractorLods, 0, {}, false,
                                   InteractorAllLods, {}, 0, InteractorEditCloth, &edit);
        if (!mesh) {
            return;
        }

        auto made = UniquePtr<SkeletalMeshClothInstance>::TryMake(
            fixture.allocator, fixture.allocator, mesh, InteractorMaxDelta);
        if (!made) {
            return;
        }

        instance = Move(made.Value());
        SkeletalMeshClothContext& context = instance->Context();
        if (!context.boneTransforms.TryResize(InteractorBones) ||
            !context.boneMatrices.TryResize(InteractorBones)) {
            return;
        }

        for (Mat4& matrix : context.boneMatrices) {
            matrix = Mat4::Identity();
        }

        ready = instance->Create().IsOk();
    }

    ClothRuntimeSettings Settings() const noexcept {
        auto settings = instance->Solver().RuntimeSettings(0);
        CHECK(settings.IsOk());
        return settings ? settings.Value() : ClothRuntimeSettings{};
    }

    const ClothConfig& DataConfig() const noexcept {
        return mesh->cloth[0].data.config;
    }

    ClothSimulationInteractor& Simulation() noexcept {
        return instance->Interactor();
    }

    // 천 interactor 0번이다(Create가 만든다).
    ClothInteractor& Cloth() noexcept {
        ClothInteractor* cloth = instance->Interactor().GetClothingInteractor(DataName());
        ROCKS_ASSERT(cloth != nullptr);
        return *cloth;
    }

    Name DataName() const noexcept {
        return mesh->cloth[0].data.name;
    }

    Fixture fixture;
    // 설정 문맥이 이 스레드를 묶는다(MakeFrame이 CVar를 읽는다).
    SettingsFixture settings;
    SkinnedAssets assets;
    SharedPtr<const SkinnedMeshShared> mesh;
    UniquePtr<SkeletalMeshClothInstance> instance;
    bool ready = false;
};

} // namespace

// 천 명령은 동기화 전에는 solver를 바꾸지 않고, 동기화가 칸마다 마지막 값을 변환해 쓴다(L(x),
// 공기 밀도 × 100³, 바람 / 100, 끈 제한 float 최댓값, tether (L, 1)·(scale, scale)). 한 번 쓴
// 표지는 비워 다음 동기화는 그대로다. SetAerodynamics는 공기 밀도를 기본값으로 돌리고 항력·양력을
// (x, x)로 쓴다.
TEST(SkeletalMeshClothInteractor_FieldsAndConversions) {
    InteractorClothEdit edit;
    InteractorInstance rig(edit);
    REQUIRE(rig.ready);
    const ClothRuntimeSettings original = rig.Settings();
    ClothInteractor& cloth = rig.Cloth();
    REQUIRE(cloth.SetMaterialLinear(0.1f, 0.1f, 0.5f));
    REQUIRE(cloth.SetLongRangeAttachmentLinear(0.5f, 2.0f));
    REQUIRE(cloth.SetDamping(0.2f, 0.1f));
    REQUIRE(cloth.SetDamping(0.3f, 0.05f));
    REQUIRE(
        cloth.SetWind(Vec2d(0.1, 0.2), Vec2d(0.3, 0.4), 1.225e-6f, Vec3d(500.0, -200.0, 100.0)));
    REQUIRE(cloth.SetVelocityClamps(true, Vec3d(100.0, 200.0, 300.0), false, Vec3d(1.0, 1.0, 1.0),
                                    false, 5.0f, true, 7.0f));
    REQUIRE(cloth.SetGravity(0.5f, true, Vec3d(0.0, 0.0, -100.0)));
    REQUIRE(cloth.SetCollision(2.0f, 0.5f, true, 3.0f));
    REQUIRE(cloth.SetVelocityScale(Vec3d(0.5, 0.25, 0.125), 0.5f, 0.25f));
    REQUIRE(cloth.SetPressure(Vec2d(1.0, 2.0)));
    cloth.SetBackstop(false);
    CHECK(rig.Settings().dampingCoefficient == original.dampingCoefficient);

    REQUIRE(rig.instance->SyncInteractor());
    const ClothRuntimeSettings synced = rig.Settings();
    const float tenth = ClothStiffnessFromLinear(0.1f);
    CHECK(InteractorSame(synced.edgeStiffness, tenth, 1.0f));
    CHECK(InteractorSame(synced.bendingStiffness, tenth, 1.0f));
    const float half = ClothStiffnessFromLinear(0.5f);
    CHECK(InteractorSame(synced.areaStiffness, half, 1.0f));
    CHECK(InteractorSame(synced.tetherStiffness, half, 1.0f));
    CHECK(InteractorSame(synced.tetherScale, 2.0f, 2.0f));
    CHECK(synced.dampingCoefficient == 0.3f && synced.localDampingCoefficient == 0.05f);
    CHECK(InteractorSame(synced.drag, 0.1f, 0.2f) && InteractorSame(synced.lift, 0.3f, 0.4f));
    CHECK(synced.fluidDensity == 1.225e-6f * (100.0f * 100.0f * 100.0f));
    CHECK(synced.windVelocity == Vec3(500.0f, -200.0f, 100.0f) / 100.0f);
    CHECK(synced.maxLinearVelocity == Vec3(100.0f, 200.0f, 300.0f));
    const float noClamp = NumericLimits<float>::Max();
    CHECK(synced.maxLinearAcceleration == Vec3(noClamp, noClamp, noClamp));
    CHECK(synced.maxAngularVelocity == noClamp && synced.maxAngularAcceleration == 7.0f);
    CHECK(synced.gravityScale == 0.5f && synced.useGravityOverride);
    CHECK(synced.gravity == Vec3(0.0f, 0.0f, -100.0f));
    CHECK(synced.collisionThickness == 2.0f && synced.frictionCoefficient == 0.5f);
    CHECK(synced.useCcd && synced.selfCollisionThickness == 3.0f);
    CHECK(synced.linearVelocityScale == Vec3(0.5f, 0.25f, 0.125f));
    CHECK(synced.angularVelocityScale == 0.5f && synced.fictitiousAngularScale == 0.25f);
    CHECK(InteractorSame(synced.pressure, 1.0f, 2.0f));
    CHECK(!synced.backstopEnabled);
    // 바깥 항력·양력은 데이터 설정에서 꺼져 있어 쓰지 않는다.
    CHECK(InteractorSame(synced.outerDrag, original.outerDrag.low, original.outerDrag.high));

    // 표지는 비었다: 다시 동기화해도 같고, 새 명령 한 칸만 바뀐다.
    REQUIRE(rig.instance->SyncInteractor());
    CHECK(rig.Settings().dampingCoefficient == 0.3f);
    REQUIRE(cloth.SetAnimDrive(Vec2d(0.25, 0.5), Vec2d(0.125, 0.75)));
    REQUIRE(rig.instance->SyncInteractor());
    const ClothRuntimeSettings driven = rig.Settings();
    CHECK(InteractorSame(driven.animDriveStiffness, 0.25f, 0.5f));
    CHECK(InteractorSame(driven.animDriveDamping, 0.125f, 0.75f));
    CHECK(driven.gravityScale == 0.5f);

    REQUIRE(cloth.SetAerodynamics(0.2f, 0.1f, Vec3d(300.0, 0.0, -100.0)));
    REQUIRE(rig.instance->SyncInteractor());
    const ClothRuntimeSettings aero = rig.Settings();
    CHECK(aero.fluidDensity == ClothDefaultFluidDensity);
    CHECK(InteractorSame(aero.drag, 0.2f, 0.2f) && InteractorSame(aero.lift, 0.1f, 0.1f));
    CHECK(aero.windVelocity == Vec3(300.0f, 0.0f, -100.0f) / 100.0f);
}

// 비유한 인자(좁힌 float 기준)는 InvalidArgument이고 아무것도 쌓지 않는다.
TEST(SkeletalMeshClothInteractor_NonFinite) {
    InteractorClothEdit edit;
    InteractorInstance rig(edit);
    REQUIRE(rig.ready);
    const ClothRuntimeSettings original = rig.Settings();
    ClothInteractor& cloth = rig.Cloth();
    const float nan = platform::PlatformMath::QuietNaN<float>();
    const double huge = 1.0e300;
    CHECK(cloth.SetDamping(nan, 0.5f).Error() == ErrorCode::InvalidArgument);
    CHECK(cloth.SetMaterial(Vec2d(huge, 1.0)).Error() == ErrorCode::InvalidArgument);
    CHECK(cloth.SetMaterialLinear(platform::PlatformMath::Infinity<float>()).Error() ==
          ErrorCode::InvalidArgument);
    // 1e38 × 100³은 float으로 넘친다.
    CHECK(cloth.SetWind(Vec2d(0.1, 0.1), Vec2d(0.1, 0.1), 1.0e38f).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(cloth.SetGravity(1.0f, true, Vec3d(0.0, 0.0, huge)).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(rig.Simulation().SetAnimDriveSpringStiffness(nan).Error() == ErrorCode::InvalidArgument);
    CHECK(rig.Simulation().EnableGravityOverride(Vec3d(huge, 0.0, 0.0)).Error() ==
          ErrorCode::InvalidArgument);
    REQUIRE(rig.instance->SyncInteractor());
    const ClothRuntimeSettings after = rig.Settings();
    CHECK(after.dampingCoefficient == original.dampingCoefficient);
    CHECK(after.localDampingCoefficient == original.localDampingCoefficient);
    CHECK(InteractorSame(after.drag, original.drag.low, original.drag.high));
    CHECK(InteractorSame(after.lift, original.lift.low, original.lift.high));
    CHECK(InteractorSame(after.edgeStiffness, original.edgeStiffness.low,
                         original.edgeStiffness.high));
    CHECK(after.fluidDensity == original.fluidDensity);
    CHECK(after.gravityScale == original.gravityScale);
    CHECK(InteractorSame(after.animDriveStiffness, original.animDriveStiffness.low,
                         original.animDriveStiffness.high));
}

// 없는 속성은 무시한다: tether 없는 천의 tether, element 천의 SetMaterial 굽힘(spring 속성만).
// element 천의 buckling·켠 바깥 항력은 쓴다. SetAnimDriveSpringStiffness는 천마다
// SetAnimDriveLinear이고, 뒤에 쓴 천 SetAnimDrive가 이긴다. anim drive 없는 천은 무시한다.
TEST(SkeletalMeshClothInteractor_MissingProperties) {
    InteractorClothEdit edit;
    edit.removeTether = true;
    edit.elements = true;
    edit.outer = true;
    InteractorInstance rig(edit);
    REQUIRE(rig.ready);
    const ClothRuntimeSettings original = rig.Settings();
    ClothInteractor& cloth = rig.Cloth();
    REQUIRE(cloth.SetLongRangeAttachment(Vec2d(0.5, 0.5), Vec2d(2.0, 2.0)));
    REQUIRE(cloth.SetMaterial(Vec2d(0.5, 0.5), Vec2d(0.25, 0.25), Vec2d(0.75, 0.75)));
    REQUIRE(cloth.SetMaterialBuckling(Vec2d(0.5, 0.9), Vec2d(0.25, 0.5)));
    REQUIRE(cloth.SetWind(Vec2d(0.1, 0.2), Vec2d(0.3, 0.4), 1.225e-6f, Vec3d(0.0, 0.0, 0.0),
                          Vec2d(0.5, 0.6), Vec2d(0.7, 0.8)));
    REQUIRE(rig.Simulation().SetAnimDriveSpringStiffness(0.1f));
    REQUIRE(rig.instance->SyncInteractor());
    const ClothRuntimeSettings synced = rig.Settings();
    CHECK(InteractorSame(synced.tetherStiffness, original.tetherStiffness.low,
                         original.tetherStiffness.high));
    CHECK(InteractorSame(synced.tetherScale, original.tetherScale.low, original.tetherScale.high));
    CHECK(InteractorSame(synced.bendingStiffness, original.bendingStiffness.low,
                         original.bendingStiffness.high));
    CHECK(InteractorSame(synced.edgeStiffness, 0.5f, 0.5f));
    CHECK(InteractorSame(synced.areaStiffness, 0.75f, 0.75f));
    CHECK(synced.bucklingRatio == 0.5f && InteractorSame(synced.bucklingStiffness, 0.25f, 0.5f));
    CHECK(InteractorSame(synced.outerDrag, 0.5f, 0.6f) &&
          InteractorSame(synced.outerLift, 0.7f, 0.8f));
    CHECK(InteractorSame(synced.animDriveStiffness, 0.0f, ClothStiffnessFromLinear(0.1f)));
    CHECK(InteractorSame(synced.animDriveDamping, 0.0f, 1.0f));

    // spring 천(바깥 꺼짐)은 buckling을 무시하고 굽힘을 쓴다.
    InteractorClothEdit springEdit;
    InteractorInstance spring(springEdit);
    REQUIRE(spring.ready);
    const ClothRuntimeSettings springOriginal = spring.Settings();
    REQUIRE(spring.Cloth().SetMaterial(Vec2d(1.0, 1.0), Vec2d(0.25, 0.25)));
    REQUIRE(spring.Cloth().SetMaterialBuckling(Vec2d(0.5, 0.5), Vec2d(0.25, 0.5)));
    REQUIRE(spring.Simulation().SetAnimDriveSpringStiffness(0.1f));
    REQUIRE(spring.Cloth().SetAnimDrive(Vec2d(0.25, 0.5), Vec2d(0.125, 0.75)));
    REQUIRE(spring.instance->SyncInteractor());
    CHECK(InteractorSame(spring.Settings().bendingStiffness, 0.25f, 0.25f));
    CHECK(spring.Settings().bucklingRatio == springOriginal.bucklingRatio);
    CHECK(InteractorSame(spring.Settings().animDriveStiffness, 0.25f, 0.5f));
    CHECK(InteractorSame(spring.Settings().animDriveDamping, 0.125f, 0.75f));

    InteractorClothEdit undrivenEdit;
    undrivenEdit.removeAnimDrive = true;
    InteractorInstance undriven(undrivenEdit);
    REQUIRE(undriven.ready);
    const ClothRuntimeSettings undrivenOriginal = undriven.Settings();
    REQUIRE(undriven.Simulation().SetAnimDriveSpringStiffness(0.5f));
    REQUIRE(undriven.instance->SyncInteractor());
    CHECK(InteractorSame(undriven.Settings().animDriveStiffness,
                         undrivenOriginal.animDriveStiffness.low,
                         undrivenOriginal.animDriveStiffness.high));
    CHECK(InteractorSame(undriven.Settings().animDriveDamping,
                         undrivenOriginal.animDriveDamping.low,
                         undrivenOriginal.animDriveDamping.high));
}

// 시뮬레이션 명령 차례(CXD49): 같은 동기화의 ClothConfigUpdated는 실행 중 설정·반복을 데이터 값으로
// 돌린 뒤 천 명령·반복 명령을 쓴다. PhysicsAssetUpdated는 값을 잇고 backstop을 켠다. 둘 다면
// HardReset만 한다.
TEST(SkeletalMeshClothInteractor_SimulationCommands) {
    InteractorClothEdit edit;
    InteractorInstance rig(edit);
    REQUIRE(rig.ready);
    const ClothConfig& data = rig.DataConfig();
    ClothInteractor& cloth = rig.Cloth();
    ClothSimulationInteractor& simulation = rig.Simulation();
    REQUIRE(cloth.SetDamping(0.3f, 0.0f));
    cloth.SetBackstop(false);
    simulation.SetNumIterations(InteractorCommandIterations);
    simulation.SetMaxNumIterations(InteractorCommandMaxIterations);
    simulation.SetNumSubsteps(InteractorCommandSubsteps);
    REQUIRE(rig.instance->SyncInteractor());
    CHECK(rig.Settings().dampingCoefficient == 0.3f);
    ClothSolverIterations iterations = rig.instance->Solver().Iterations();
    CHECK(iterations.iterationCount == InteractorCommandIterations &&
          iterations.maxIterationCount == InteractorCommandMaxIterations &&
          iterations.subdivisionCount == InteractorCommandSubsteps);

    simulation.PhysicsAssetUpdated();
    REQUIRE(rig.instance->SyncInteractor());
    CHECK(rig.Settings().dampingCoefficient == 0.3f);
    CHECK(rig.Settings().backstopEnabled);
    CHECK(rig.instance->Solver().Iterations().iterationCount == InteractorCommandIterations);

    // 같은 동기화에서 SetGravity 뒤 ClothConfigUpdated여도 중력 배율은 남는다(다시 만든 위에 쓴다).
    REQUIRE(cloth.SetGravity(0.25f));
    simulation.ClothConfigUpdated();
    simulation.SetNumSubsteps(InteractorCommandNextSubsteps);
    REQUIRE(rig.instance->SyncInteractor());
    CHECK(rig.Settings().gravityScale == 0.25f);
    CHECK(rig.Settings().dampingCoefficient == data.dampingCoefficient);
    iterations = rig.instance->Solver().Iterations();
    CHECK(iterations.iterationCount == rig.mesh->cloth[0].data.sharedConfig.iterationCount);
    CHECK(iterations.subdivisionCount == InteractorCommandNextSubsteps);

    REQUIRE(cloth.SetDamping(0.4f, 0.0f));
    REQUIRE(rig.instance->SyncInteractor());
    CHECK(rig.Settings().dampingCoefficient == 0.4f);
    simulation.ClothConfigUpdated();
    simulation.PhysicsAssetUpdated();
    REQUIRE(rig.instance->SyncInteractor());
    CHECK(rig.Settings().dampingCoefficient == data.dampingCoefficient);
}

// 찾기 API: 인스턴스 없음 null, 이름 없음은 interactor, 있는 이름은 interactor, 모르는 이름은
// null(컴포넌트·천 interactor 모두).
TEST(SkeletalMeshClothInteractor_Lookup) {
    InteractorRig rig;
    REQUIRE(rig.ready);
    const ObjectHandle bare = rig.AddBareMesh();
    REQUIRE(!bare.IsNull());
    CHECK(rig.With(bare, [](SkeletalMeshComponent& c) noexcept {
        CHECK(c.GetClothingSimulationInteractor() == nullptr);
    }));

    InteractorClothEdit edit;
    edit.name = rig.assets.Intern("Cape");
    const Name other = rig.assets.Intern("Skirt");
    const ObjectHandle mesh = rig.AddMesh(edit);
    REQUIRE(!mesh.IsNull());
    CHECK(rig.With(mesh, [&](SkeletalMeshComponent& c) noexcept {
        ClothSimulationInteractor* simulation = c.GetClothingSimulationInteractor();
        REQUIRE(simulation != nullptr);
        CHECK(c.GetClothingSimulationInteractor(edit.name) == simulation);
        CHECK(c.GetClothingSimulationInteractor(other) == nullptr);
        ClothInteractor* cape = simulation->GetClothingInteractor(edit.name);
        REQUIRE(cape != nullptr);
        CHECK(cape->ClothingDataName() == edit.name);
        CHECK(simulation->GetClothingInteractor(other) == nullptr);
    }));
}

// 통계: 만든 직후 천 수 1·입자 수 0(문맥 LOD 없음)·1·1·0, 진행 뒤 쓴 반복 수(시간 비례 반복을 꺼
// 설정 반복 수), ClothConfigUpdated 뒤 설정 반복·substep과 문맥 LOD 입자 수·시간 0이다.
TEST(SkeletalMeshClothInteractor_Stats) {
    InteractorRig rig;
    REQUIRE(rig.ready);
    REQUIRE(rig.settings.Assign(InteractorTimeDependentOffName, "true"));
    InteractorClothEdit edit;
    edit.sharedIterations = true;
    const ObjectHandle mesh = rig.AddMesh(edit);
    REQUIRE(!mesh.IsNull());
    CHECK(rig.WithInteractor(mesh, [](ClothSimulationInteractor& s) noexcept {
        CHECK(s.GetNumCloths() == 1);
        CHECK(s.GetNumKinematicParticles() == 0 && s.GetNumDynamicParticles() == 0);
        CHECK(s.GetNumIterations() == 1 && s.GetNumSubsteps() == 1);
        CHECK(s.GetSimulationTime() == 0.0f);
    }));

    rig.Frames(InteractorFirstFrames + 1);
    CHECK(rig.WithInteractor(mesh, [](ClothSimulationInteractor& s) noexcept {
        CHECK(s.GetNumIterations() == InteractorIterations);
        CHECK(s.GetNumSubsteps() == 1);
        // 진행 시간은 시계 값이라 부호만 본다.
        CHECK(s.GetSimulationTime() >= 0.0f);
    }));

    CHECK(rig.WithInteractor(
        mesh, [](ClothSimulationInteractor& s) noexcept { s.ClothConfigUpdated(); }));
    rig.Frames(1);
    CHECK(rig.WithInteractor(mesh, [](ClothSimulationInteractor& s) noexcept {
        CHECK(s.GetNumCloths() == 1);
        CHECK(s.GetNumKinematicParticles() == InteractorKinematic);
        CHECK(s.GetNumDynamicParticles() == InteractorDynamic);
        CHECK(s.GetNumIterations() == InteractorIterations);
        CHECK(s.GetNumSubsteps() == InteractorSubsteps);
        CHECK(s.GetSimulationTime() == 0.0f);
    }));
}

// 진행하지 않는 LOD에서는 동기화하지 않아 명령이 남고, 진행하는 LOD로 돌아오면 그 프레임에 한다.
TEST(SkeletalMeshClothInteractor_SyncNeedsSimulatedLod) {
    InteractorRig rig;
    REQUIRE(rig.ready);
    InteractorClothEdit edit;
    edit.sharedIterations = true;
    const ObjectHandle mesh = rig.AddMesh(edit, InteractorSecondLodOnly, InteractorThreeLods);
    REQUIRE(!mesh.IsNull());
    CHECK(rig.With(mesh, [](SkeletalMeshComponent& c) noexcept {
        CHECK(c.SetForcedLodModel(InteractorForceLastLod));
    }));
    CHECK(rig.WithInteractor(
        mesh, [](ClothSimulationInteractor& s) noexcept { s.ClothConfigUpdated(); }));
    rig.Frames(InteractorFirstFrames + 1);
    CHECK(rig.WithInteractor(mesh, [](ClothSimulationInteractor& s) noexcept {
        CHECK(s.GetNumSubsteps() == 1 && s.GetNumKinematicParticles() == 0);
    }));

    CHECK(rig.With(mesh, [](SkeletalMeshComponent& c) noexcept {
        CHECK(c.SetForcedLodModel(InteractorForceClothLod));
    }));
    // 진행하지 않는 LOD에서는 천 시작 항목 등록이 풀린다. 돌아온 프레임의 주 Tick이 다시 등록해
    // 다음 프레임부터 돈다(13.3.3절).
    rig.Frames(InteractorLodSwitchFrames);
    CHECK(rig.WithInteractor(mesh, [](ClothSimulationInteractor& s) noexcept {
        CHECK(s.GetNumSubsteps() == InteractorSubsteps);
        CHECK(s.GetNumKinematicParticles() == InteractorKinematic);
    }));
}

// 컴포넌트 중력 override: 0이면 천이 떨어지지 않고 HardReset 뒤에도 남는다. 끄면 다시 떨어진다.
// 켜져 있으면 천 설정 중력 override(0)를 무시한다.
TEST(SkeletalMeshClothInteractor_GravityOverride) {
    InteractorRig rig;
    REQUIRE(rig.ready);
    InteractorClothEdit edit;
    const ObjectHandle mesh = rig.AddMesh(edit);
    REQUIRE(!mesh.IsNull());
    CHECK(rig.WithInteractor(mesh, [](ClothSimulationInteractor& s) noexcept {
        CHECK(s.EnableGravityOverride(Vec3d(0.0, 0.0, 0.0)).IsOk());
    }));
    rig.Frames(InteractorHangFrames);
    Vec3 free;
    REQUIRE(rig.Free(mesh, free));
    CHECK(InteractorDistance(free, InteractorFreeRest) < InteractorStill);

    CHECK(rig.With(mesh, [](SkeletalMeshComponent& c) noexcept {
        c.SetClothTeleportMode(ClothTeleportMode::HardReset);
    }));
    rig.Frames(InteractorHangFrames);
    REQUIRE(rig.Free(mesh, free));
    CHECK(InteractorDistance(free, InteractorFreeRest) < InteractorStill);

    CHECK(rig.WithInteractor(
        mesh, [](ClothSimulationInteractor& s) noexcept { s.DisableGravityOverride(); }));
    rig.Frames(InteractorHangFrames);
    REQUIRE(rig.Free(mesh, free));
    CHECK(InteractorDistance(free, InteractorFreeRest) > InteractorFar);

    InteractorClothEdit floating;
    floating.clothGravityOverride = true;
    const ObjectHandle held = rig.AddMesh(floating);
    REQUIRE(!held.IsNull());
    rig.Frames(InteractorHangFrames);
    REQUIRE(rig.Free(held, free));
    CHECK(InteractorDistance(free, InteractorFreeRest) < InteractorStill);
    CHECK(rig.WithInteractor(held, [](ClothSimulationInteractor& s) noexcept {
        CHECK(s.EnableGravityOverride(Vec3d(0.0, 0.0, -981.0)).IsOk());
    }));
    rig.Frames(InteractorHangFrames);
    REQUIRE(rig.Free(held, free));
    CHECK(InteractorDistance(free, InteractorFreeRest) > InteractorFar);
}

// 천 명령: teleport만 하면 늘어진 천이 그대로다. 늘어진 천을 ResetAndTeleport(reset)하면 다음
// 진행이 skin pose에서 시작한다. 중력 배율 0이면 떨어지지 않는다. 다시 만들면 새 interactor라
// 쌓인 명령은 사라진다.
TEST(SkeletalMeshClothInteractor_ClothCommandsAndRecreate) {
    InteractorRig rig;
    REQUIRE(rig.ready);
    InteractorClothEdit edit;
    const ObjectHandle mesh = rig.AddMesh(edit);
    REQUIRE(!mesh.IsNull());
    rig.Frames(InteractorHangFrames);
    Vec3 free;
    REQUIRE(rig.Free(mesh, free));
    CHECK(InteractorDistance(free, InteractorFreeRest) > InteractorFar);

    CHECK(rig.WithInteractor(mesh, [&](ClothSimulationInteractor& s) noexcept {
        ClothInteractor* cloth = s.GetClothingInteractor(edit.name);
        REQUIRE(cloth != nullptr);
        cloth->ResetAndTeleport(false, true);
    }));
    rig.Frames(1);
    REQUIRE(rig.Free(mesh, free));
    CHECK(InteractorDistance(free, InteractorFreeRest) > InteractorFar);
    // 천 명령 뒤 되돌림은 렌더 갱신에서 이어지지 않는 결과다(천 14.3절). 그다음 진행은 아니다.
    const auto teleported = [&]() noexcept {
        bool value = false;
        CHECK(rig.With(mesh, [&](SkeletalMeshComponent& component) noexcept {
            ClothSimulationUpdate update(rig.fixture.allocator);
            CHECK(component.GetUpdateClothSimulationData(update).IsOk());
            value = update.teleported;
        }));
        return value;
    };
    CHECK(teleported());
    rig.Frames(1);
    CHECK(!teleported());

    CHECK(rig.WithInteractor(mesh, [&](ClothSimulationInteractor& s) noexcept {
        ClothInteractor* cloth = s.GetClothingInteractor(edit.name);
        REQUIRE(cloth != nullptr);
        cloth->ResetAndTeleport(true, false);
        CHECK(cloth->SetGravity(0.0f).IsOk());
    }));
    rig.Frames(1);
    REQUIRE(rig.Free(mesh, free));
    CHECK(InteractorDistance(free, InteractorFreeRest) < InteractorNear);
    CHECK(teleported());
    rig.Frames(InteractorHangFrames);
    REQUIRE(rig.Free(mesh, free));
    CHECK(InteractorDistance(free, InteractorFreeRest) < InteractorNear);

    // 쌓기만 하고 다시 만들면 사라진다: 새 천은 데이터 중력 배율로 떨어진다.
    CHECK(rig.WithInteractor(mesh, [&](ClothSimulationInteractor& s) noexcept {
        CHECK(s.GetClothingInteractor(edit.name)->SetGravity(0.0f).IsOk());
    }));
    CHECK(rig.With(mesh, [](SkeletalMeshComponent& c) noexcept {
        CHECK(c.RecreateClothingActors().IsOk());
        CHECK(c.GetClothingSimulationInteractor() != nullptr);
    }));
    rig.Frames(InteractorHangFrames);
    REQUIRE(rig.Free(mesh, free));
    CHECK(InteractorDistance(free, InteractorFreeRest) > InteractorFar);
}

} // namespace rocks::test::skeletal_mesh_cloth_interactor_tests_file
