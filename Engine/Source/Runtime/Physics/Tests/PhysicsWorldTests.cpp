// Physics 모듈 PH1 World 접점 시험이다(Docs/Design/PhysicsModule 2.1·2.2절, 7.1.1절): Subsystem이
// 장면을 꽂고 떼는 수명, World 종류별 장면·step, World::SetPhysicsScene 규칙. 공개 API만 쓰므로
// Modular 시험에서도 돈다.
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Physics/PhysicsWorldSubsystem.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Physics/BodyMaterialResolver.h>
#include <World/Physics/PhysicsScene.h>
#include <World/World.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>

using namespace rocks;
namespace physics_world_tests_file {

namespace {

constexpr double StepSeconds = 1.0 / 60.0;
// World Tick 한 번에 넣는 시간(고정 스텝 3.5개 — 누적 오차 없이 고정 스텝 3번).
constexpr int TickSteps = 3;
constexpr double TickStepsAndHalf = TickSteps + 0.5;

// WorldSettings 중력 override 값(cm/s²)이다.
constexpr double OverrideGravityZ = -300.0;

// 생성자 기본값으로 중력 override를 켠 WorldSettings 클래스다(WorldDesc::worldSettingsType — 실제
// Initialize 순서에서 설정 spawn 값이 장면에 가는지 본다).
class OverrideGravitySettings final : public WorldSettings {
    ROCKS_NATIVE_TYPE(OverrideGravitySettings, WorldSettings, 0x57d4a1c39e6b2f80ull,
                      0x1c8e5a7d3b9f6042ull)

public:
    explicit OverrideGravitySettings(Allocator& allocator) noexcept : WorldSettings(allocator) {
        overrideWorldGravity = true;
        globalGravityZ = OverrideGravityZ;
    }
};

// 엔진 자리를 미리 채우는 콜백이다(아무것도 하지 않는다).
Result<void> OccupyStage(World&, const TickContext&, void*) noexcept {
    return Result<void>::Success();
}

// WorldSubsystemTests와 같은 수명 순서의 World 고정 장치다.
struct WorldFixture {
    // overrideGravity면 OverrideGravitySettings를 등록해 World 설정 클래스로 쓴다.
    WorldFixture(Span<const WorldSubsystemType> subsystems, WorldKind kind,
                 WorkerScheduler* scheduler = nullptr, bool overrideGravity = false) noexcept
        : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk();
        WorldDesc desc;
        if (overrideGravity && registered) {
            auto settings = RegisterNativeClass<OverrideGravitySettings>(types);
            registered = settings.IsOk();
            if (settings) {
                settingsToken = settings.Value();
                settingsRegistered = true;
            }

            desc.worldSettingsType = ObjectTypeIdOf<OverrideGravitySettings>();
        }

        desc.name = "PhysicsTest";
        desc.context = {0x5048595349435331ull, 1};
        desc.timeStep = {StepSeconds, 0.25, 8};
        desc.subsystems = subsystems;
        desc.kind = kind;
        desc.gcScheduler = scheduler;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
        }
    }

    ~WorldFixture() {
        world.Reset();
        if (settingsRegistered) {
            CHECK(types.Unregister(settingsToken).IsOk());
        }

        CHECK(modules.Unregister().IsOk());
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken settingsToken;
    bool settingsRegistered = false;
    bool registered = false;
    UniquePtr<World> world;
};

constexpr double SceneDefaultGravityZ = -490.0;

// 아무것도 하지 않는 물리 장면이다(접점 규칙·중력 넘기기 시험).
struct NullScene final : PhysicsScene {
    PhysicsSceneStats Stats() const noexcept override {
        return {};
    }

    Result<PhysicsBodyHandle> CreateBody(const BodyCreateDesc&) noexcept override {
        return Result<PhysicsBodyHandle>::Failure(ErrorCode::Unsupported);
    }

    Result<void> CreateBodies(Span<const BodyCreateDesc>,
                              Span<PhysicsBodyHandle>) noexcept override {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    Result<void> SetBodyIndex(PhysicsBodyHandle, int32) noexcept override {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    Result<int32> BodyIndex(PhysicsBodyHandle) const noexcept override {
        return Result<int32>::Failure(ErrorCode::StaleHandle);
    }

    void DestroyBody(PhysicsBodyHandle) noexcept override {
    }

    void SetBodyTransform(PhysicsBodyHandle, const Transform&, TeleportMode) noexcept override {
    }

    void SetBodyMotion(PhysicsBodyHandle, BodyMotion, bool) noexcept override {
    }

    void SetBodyCollision(PhysicsBodyHandle, const ResolvedCollision&) noexcept override {
    }

    Result<void> SetBodyGeometry(PhysicsBodyHandle,
                                 Span<const BodyShapeElement>) noexcept override {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    Result<void> ReplaceDeformableVertices(PhysicsBodyHandle, Span<const Vec3d>) noexcept override {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    Result<void> ReplaceHeightfield(PhysicsBodyHandle, ObjectHandle, usize,
                                    SharedPtr<HeightfieldData>) noexcept override {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    void SetBodyNotifyContacts(PhysicsBodyHandle, bool) noexcept override {
    }

    void SetBodyMaterial(PhysicsBodyHandle, ObjectHandle, const BodyMaterial&) noexcept override {
    }

    void SetBodyTriangleMaterials(PhysicsBodyHandle, ObjectHandle,
                                  Span<const BodyMaterial>) noexcept override {
    }

    void SetBodyTriangleMasks(PhysicsBodyHandle, ObjectHandle,
                              Span<const SharedPtr<const TriangleMaterialMask>>) noexcept override {
    }

    Result<bool> ComputePenetration(PhysicsBodyHandle, ObjectHandle, const CollisionShape&,
                                    const Vec3d&, const Quatd&,
                                    MtdResult&) const noexcept override {
        return Result<bool>::Failure(ErrorCode::StaleHandle);
    }

    Result<bool> TraceAgainstBody(PhysicsBodyHandle, ObjectHandle, const Vec3d&, const Vec3d&,
                                  const Quatd&, const CollisionShape&, const QueryParams&,
                                  HitResult&) const noexcept override {
        return Result<bool>::Failure(ErrorCode::StaleHandle);
    }

    Result<bool> DistanceToBody(PhysicsBodyHandle, ObjectHandle, const Vec3d&,
                                BodyPointDistance&) const noexcept override {
        return Result<bool>::Failure(ErrorCode::StaleHandle);
    }

    Result<bool> OverlapBodyWithBody(PhysicsBodyHandle, ObjectHandle, const Vec3d&, const Quatd&,
                                     PhysicsBodyHandle, ObjectHandle) const noexcept override {
        return Result<bool>::Failure(ErrorCode::StaleHandle);
    }

    Result<BodyKinematics> ReadKinematics(PhysicsBodyHandle) const noexcept override {
        return Result<BodyKinematics>::Failure(ErrorCode::StaleHandle);
    }

    void ApplyBodyForce(PhysicsBodyHandle, const BodyForce&) noexcept override {
    }

    void SetBodyLinearVelocity(PhysicsBodyHandle, const Vec3d&, bool) noexcept override {
    }

    void SetBodyAngularVelocity(PhysicsBodyHandle, const Vec3d&, bool) noexcept override {
    }

    void UpdateBodySettings(PhysicsBodyHandle, const BodySettings&,
                            BodySettingsChange) noexcept override {
    }

    void SetBodyAwake(PhysicsBodyHandle, bool) noexcept override {
    }

    Result<void> SetBodyPhysicsDisabled(PhysicsBodyHandle, bool) noexcept override {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    Result<bool> IsBodyPhysicsDisabled(PhysicsBodyHandle) const noexcept override {
        return Result<bool>::Failure(ErrorCode::StaleHandle);
    }

    double DefaultMaxAngularVelocityDegrees() const noexcept override {
        return 0.0;
    }

    // 프로젝트 기본 중력은 −490이다(World 기본 −980과 구별한다). SetGravityZ를 센다.
    double DefaultGravityZ() const noexcept override {
        return SceneDefaultGravityZ;
    }

    void SetGravityZ(double gravityZ) noexcept override {
        ++gravityCalls;
        applied = gravityZ;
    }

    double GravityZ() const noexcept override {
        return applied;
    }

    int gravityCalls = 0;
    double applied = SceneDefaultGravityZ;

    float MaxPhysicsDeltaTime() const noexcept override {
        return 0.0f;
    }

    Result<bool> TraceLine(const Vec3d&, const Vec3d&, const QueryFilter&, const QueryParams&,
                           TraceMode, HitResult*, Array<HitResult>*) const noexcept override {
        return Result<bool>::Success(false);
    }

    Result<Vec2> FindHitUv(const HitResult&, uint32) const noexcept override {
        return Result<Vec2>::Failure(ErrorCode::StaleHandle);
    }

    Result<bool> TraceShape(const Vec3d&, const Vec3d&, const Quatd&, const CollisionShape&,
                            const QueryFilter&, const QueryParams&, TraceMode, HitResult*,
                            Array<HitResult>*) const noexcept override {
        return Result<bool>::Success(false);
    }

    Result<bool> OverlapShape(const Vec3d&, const Quatd&, const CollisionShape&, const QueryFilter&,
                              const QueryParams&, OverlapMode,
                              Array<OverlapResult>*) const noexcept override {
        return Result<bool>::Success(false);
    }

    Result<bool> TraceBody(PhysicsBodyHandle, const Vec3d&, const Vec3d&, const Quatd&,
                           const QueryFilter&, const QueryParams&,
                           Array<HitResult>&) const noexcept override {
        return Result<bool>::Success(false);
    }

    Result<bool> OverlapBody(PhysicsBodyHandle, ObjectHandle, const Vec3d&, const Quatd&,
                             const QueryFilter&, const QueryParams&,
                             Array<OverlapResult>&) const noexcept override {
        return Result<bool>::Success(false);
    }

    Result<void> WeldBody(PhysicsBodyHandle, const BodyWeldDesc&) noexcept override {
        return Result<void>::Success();
    }

    void UnweldBody(PhysicsBodyHandle, ObjectHandle) noexcept override {
    }

    Result<PhysicsConstraintHandle>
    CreateConstraint(const PhysicsConstraintDesc&) noexcept override {
        return Result<PhysicsConstraintHandle>::Failure(ErrorCode::NotFound);
    }

    void DestroyConstraint(PhysicsConstraintHandle) noexcept override {
    }

    Result<void> SetConstraintLimits(PhysicsConstraintHandle,
                                     const ConstraintLimits&) noexcept override {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    Result<void> SetConstraintFrames(PhysicsConstraintHandle, const Transform&,
                                     const Transform&) noexcept override {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    Result<void> SetConstraintDisableCollision(PhysicsConstraintHandle, bool) noexcept override {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    Result<ConstraintState> ReadConstraint(PhysicsConstraintHandle) const noexcept override {
        return Result<ConstraintState>::Failure(ErrorCode::StaleHandle);
    }
    Result<void> SetConstraintDrives(PhysicsConstraintHandle,
                                     const ConstraintDrives&) noexcept override {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }
    Result<void> SetConstraintBreak(PhysicsConstraintHandle,
                                    const ConstraintBreakSettings&) noexcept override {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }
    Result<PhysicsBodyHandle> CreateAnchorBody(const Transform&) noexcept override {
        return Result<PhysicsBodyHandle>::Failure(ErrorCode::InvalidArgument);
    }
    Result<void> DisableBodyPairCollision(PhysicsBodyHandle, PhysicsBodyHandle) noexcept override {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }
    void EnableBodyPairCollision(PhysicsBodyHandle, PhysicsBodyHandle) noexcept override {
    }
    void SetFixedStepLoop(bool) noexcept override {
    }

    Result<void> MarkDeferredKinematicUpdate(ObjectHandle, TeleportMode, bool) noexcept override {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    void ClearDeferredKinematicUpdate(ObjectHandle) noexcept override {
    }

    bool HasDeferredKinematicUpdate(ObjectHandle) const noexcept override {
        return false;
    }

    Span<const DeferredKinematicUpdate> TakeDeferredKinematicUpdates() noexcept override {
        return {};
    }

    Result<void> SetEndPhysicsCallback(ObjectHandle, bool) noexcept override {
        return Result<void>::Success();
    }
};

} // namespace

// Game World: Subsystem이 장면을 꽂고 step한다. 정리하면 접점이 비고 공유 자원이 풀린다. 진행 중
// World에는 접점을 바꿀 수 없다.
TEST(Physics_GameWorldPlugsSceneAndSimulates) {
    const WorldSubsystemType subsystems[] = {PhysicsWorldSubsystem::Type()};
    WorldFixture fixture(subsystems, WorldKind::Game);
    REQUIRE(fixture.registered);
    REQUIRE(fixture.world);
    World& world = *fixture.world;
    CHECK(world.GetPhysicsScene() == nullptr);
    REQUIRE(world.Initialize());
    auto* physics = world.GetSubsystem<PhysicsWorldSubsystem>();
    REQUIRE(physics != nullptr);
    REQUIRE(world.GetPhysicsScene() != nullptr);
    CHECK(world.GetPhysicsScene() == physics->Scene());
    CHECK(physics->Simulates());
    CHECK(physics->SimulateStep(StepSeconds));
    CHECK(physics->SimulateStep(0.0).Error() == ErrorCode::InvalidArgument);
    CHECK(world.GetPhysicsScene()->Stats().steps == 1u);

    REQUIRE(world.BeginPlay());
    // 엔진 자리 PhysicsSimulate가 고정 스텝마다 step한다(3.5 스텝 길이 → 고정 스텝 3번).
    REQUIRE(world.Tick(StepSeconds * TickStepsAndHalf));
    CHECK(world.GetPhysicsScene()->Stats().steps == 1u + static_cast<uint64>(TickSteps));
    CHECK(world.Stats().engineStageFailures == 0u);
    CHECK(world.SetPhysicsScene(nullptr).Error() == ErrorCode::InvalidArgument);
    REQUIRE(world.Shutdown());
    CHECK(world.GetPhysicsScene() == nullptr);
}

// Editor·Preview World는 장면(질의용)만 있고 step하지 않는다. Inactive World는 장면이 없다.
TEST(Physics_EditorAndPreviewWorldsHaveSceneWithoutSteps) {
    const WorldSubsystemType subsystems[] = {PhysicsWorldSubsystem::Type()};
    for (WorldKind kind : {WorldKind::Editor, WorldKind::Preview}) {
        WorldFixture fixture(subsystems, kind);
        REQUIRE(fixture.world);
        REQUIRE(fixture.world->Initialize());
        auto* physics = fixture.world->GetSubsystem<PhysicsWorldSubsystem>();
        REQUIRE(physics != nullptr);
        CHECK(fixture.world->GetPhysicsScene() != nullptr);
        CHECK(!physics->Simulates());
        CHECK(physics->SimulateStep(StepSeconds).Error() == ErrorCode::WrongContext);
        // 엔진 자리에 걸지 않았다(비어 있어 다른 쪽이 걸 수 있다). Tick해도 step이 없다.
        CHECK(fixture.world->SetEngineStage(EngineStage::PhysicsSimulate, &OccupyStage, nullptr));
        fixture.world->ClearEngineStage(EngineStage::PhysicsSimulate);
        REQUIRE(fixture.world->Tick(StepSeconds * TickStepsAndHalf));
        CHECK(fixture.world->GetPhysicsScene()->Stats().steps == 0u);
        REQUIRE(fixture.world->Shutdown());
    }

    WorldFixture inactive(subsystems, WorldKind::Inactive);
    REQUIRE(inactive.world);
    REQUIRE(inactive.world->Initialize());
    CHECK(inactive.world->GetSubsystem<PhysicsWorldSubsystem>() == nullptr);
    CHECK(inactive.world->GetPhysicsScene() == nullptr);
    REQUIRE(inactive.world->Shutdown());
}

// PhysicsSimulate 자리를 다른 쪽이 먼저 쓰면 초기화가 AlreadyExists로 실패하고 장면을 떼고
// 파괴한다. 정리는 남의 자리를 지우지 않는다.
TEST(Physics_InitializeRollsBackWhenSimulateStageIsTaken) {
    const WorldSubsystemType subsystems[] = {PhysicsWorldSubsystem::Type()};
    // 설정 클래스가 override를 켜도 되돌린 뒤 World 값은 기본이다(WorldSettings 3.4.2절).
    WorldFixture fixture(subsystems, WorldKind::Game, nullptr, true);
    REQUIRE(fixture.registered);
    REQUIRE(fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.SetEngineStage(EngineStage::PhysicsSimulate, &OccupyStage, nullptr));
    CHECK(world.Initialize().Error() == ErrorCode::AlreadyExists);
    CHECK(world.GetPhysicsScene() == nullptr);
    CHECK(world.GravityZ() == DefaultGravityZ);
    CHECK(world.SettingsValues().killZ == DefaultKillZ);
    CHECK(world.SetEngineStage(EngineStage::PhysicsSimulate, &OccupyStage, nullptr).Error() ==
          ErrorCode::AlreadyExists);
    world.ClearEngineStage(EngineStage::PhysicsSimulate);
}

// 접점 규칙: Initialized에서 다른 장면을 겹쳐 꽂으면 AlreadyExists, Created에서는 InvalidArgument.
TEST(Physics_WorldSetPhysicsSceneRules) {
    NullScene first;
    NullScene second;
    WorldFixture fixture({}, WorldKind::Game);
    REQUIRE(fixture.world);
    World& world = *fixture.world;
    CHECK(world.SetPhysicsScene(&first).Error() == ErrorCode::InvalidArgument);
    REQUIRE(world.Initialize());
    CHECK(world.SetPhysicsScene(&first));
    CHECK(world.SetPhysicsScene(&first));
    CHECK(world.SetPhysicsScene(&second).Error() == ErrorCode::AlreadyExists);
    CHECK(world.GetPhysicsScene() == &first);
    CHECK(world.SetPhysicsScene(nullptr));
    CHECK(world.SetPhysicsScene(&second));
    REQUIRE(world.Shutdown());
    CHECK(world.GetPhysicsScene() == nullptr);
}

// WorldSettings 3.4.3절: 접점을 꽂으면 같은 값이어도 SetGravityZ 한 번, 그 뒤 다시 읽기는 값이
// 바뀔 때만 넘긴다. override가 없으면 장면의 DefaultGravityZ(적용 값이 아니다), 떼면 −980,
// Shutdown 뒤 기본값이다.
TEST(WorldSettingsValues_SceneGravityHandoff) {
    NullScene scene;
    NullScene other;
    WorldFixture fixture({}, WorldKind::Game);
    REQUIRE(fixture.world);
    World& world = *fixture.world;
    CHECK(world.GravityZ() == DefaultGravityZ);
    REQUIRE(world.Initialize());
    CHECK(world.GravityZ() == DefaultGravityZ);
    REQUIRE(world.SetPhysicsScene(&scene));
    CHECK(scene.gravityCalls == 1 && scene.applied == SceneDefaultGravityZ);
    CHECK(world.GravityZ() == SceneDefaultGravityZ);
    // 다시 꽂아도 한 번 더 넘긴다(같은 값).
    REQUIRE(world.SetPhysicsScene(&scene));
    CHECK(scene.gravityCalls == 2);
    world.RefreshWorldSettingsValues();
    CHECK(scene.gravityCalls == 2);

    // 장면이 적용 중인 값은 읽지 않는다(순환 없음).
    scene.applied = 123.0;
    world.RefreshWorldSettingsValues();
    CHECK(world.GravityZ() == SceneDefaultGravityZ && scene.gravityCalls == 2);

    auto overridden = world.WithWorldSettings<WorldSettings>([](WorldSettings& settings) noexcept {
        settings.overrideWorldGravity = true;
        settings.globalGravityZ = -100.0;
    });
    REQUIRE(overridden);
    world.RefreshWorldSettingsValues();
    CHECK(world.GravityZ() == -100.0);
    CHECK(scene.gravityCalls == 3 && scene.applied == -100.0);
    world.RefreshWorldSettingsValues();
    CHECK(scene.gravityCalls == 3);
    // override가 켜진 채 떼면 override 값이고, 다른 장면을 꽂으면 그 장면에 한 번 넘긴다.
    REQUIRE(world.SetPhysicsScene(nullptr));
    CHECK(world.GravityZ() == -100.0 && scene.gravityCalls == 3);
    REQUIRE(world.SetPhysicsScene(&other));
    CHECK(other.gravityCalls == 1 && other.applied == -100.0);

    auto restored = world.WithWorldSettings<WorldSettings>(
        [](WorldSettings& settings) noexcept { settings.overrideWorldGravity = false; });
    REQUIRE(restored);
    world.RefreshWorldSettingsValues();
    CHECK(world.GravityZ() == SceneDefaultGravityZ);
    CHECK(other.gravityCalls == 2 && other.applied == SceneDefaultGravityZ);
    REQUIRE(world.SetPhysicsScene(nullptr));
    CHECK(world.GravityZ() == DefaultGravityZ);
    REQUIRE(world.SetPhysicsScene(&other));
    REQUIRE(world.Shutdown());
    CHECK(world.GravityZ() == DefaultGravityZ);
    CHECK(world.SettingsValues().killZ == DefaultKillZ);
}

// WorldSettings 3.4.3절 실제 Initialize 순서: 설정 spawn(override 클래스) 뒤 물리 Subsystem이
// 접점을 꽂으면 Jolt 장면이 override 중력을 받는다(장면 기본값은 프로젝트 값 그대로). 정리는 설정을
// 먼저 지워 프로젝트 기본, 접점을 떼면 −980이다.
TEST(WorldSettingsValues_InitializeOrderWithOverrideClass) {
    const WorldSubsystemType subsystems[] = {PhysicsWorldSubsystem::Type()};
    WorldFixture fixture(subsystems, WorldKind::Game, nullptr, true);
    REQUIRE(fixture.registered);
    REQUIRE(fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    PhysicsScene* scene = world.GetPhysicsScene();
    REQUIRE(scene != nullptr);
    const bool overrideClass =
        world.WithWorldSettings<OverrideGravitySettings>([](OverrideGravitySettings&) noexcept {})
            .IsOk();
    CHECK(overrideClass);
    CHECK(world.GravityZ() == OverrideGravityZ);
    CHECK(scene->GravityZ() == OverrideGravityZ);
    CHECK(scene->DefaultGravityZ() == DefaultGravityZ);
    REQUIRE(world.BeginPlay());
    REQUIRE(world.Tick(StepSeconds * TickStepsAndHalf));
    CHECK(scene->GravityZ() == OverrideGravityZ);
    REQUIRE(world.Shutdown());
    CHECK(world.GetPhysicsScene() == nullptr);
    CHECK(world.GravityZ() == DefaultGravityZ);
}

// 재질 해석 접점 규칙(PhysicsModule 7.1.31절 PH7a2): 장면 접점과 같다 — Created는 InvalidArgument,
// 다른 접점을 겹쳐 꽂으면 AlreadyExists, 종료가 비운다.
TEST(Physics_WorldSetBodyMaterialResolverRules) {
    struct NullResolver final : BodyMaterialResolver {
        Result<void> Request(ObjectHandle, AssetId) noexcept override {
            return Result<void>::Success();
        }

        void Release(ObjectHandle) noexcept override {
        }

        bool IsPending(ObjectHandle) const noexcept override {
            return false;
        }
    };

    NullResolver first;
    NullResolver second;
    WorldFixture fixture({}, WorldKind::Game);
    REQUIRE(fixture.world);
    World& world = *fixture.world;
    CHECK(world.SetBodyMaterialResolver(&first).Error() == ErrorCode::InvalidArgument);
    REQUIRE(world.Initialize());
    CHECK(world.SetBodyMaterialResolver(&first));
    CHECK(world.SetBodyMaterialResolver(&first));
    CHECK(world.SetBodyMaterialResolver(&second).Error() == ErrorCode::AlreadyExists);
    CHECK(world.GetBodyMaterialResolver() == &first);
    REQUIRE(world.BeginPlay());
    CHECK(world.SetBodyMaterialResolver(nullptr).Error() == ErrorCode::InvalidArgument);
    REQUIRE(world.Shutdown());
    CHECK(world.GetBodyMaterialResolver() == nullptr);
}

} // namespace physics_world_tests_file
