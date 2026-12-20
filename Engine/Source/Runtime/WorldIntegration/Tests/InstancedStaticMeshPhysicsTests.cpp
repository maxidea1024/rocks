#include <Base/Compiler.h>
#include <Collision/CollisionShape.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Meta/GeneratedType.h>
#include <Meta/TypeSchema.h>
#include <Object/PathTarget.h>
#include <Object/PropertyPath.h>
#include <Physics/PhysicsWorldSubsystem.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Physics/BodyKinematics.h>
#include <World/Physics/HitResult.h>
#include <World/Physics/MoveOptions.h>
#include <World/Physics/OverlapResult.h>
#include <World/Physics/PhysicsScene.h>
#include <World/Physics/QueryFilter.h>
#include <World/Physics/QueryParams.h>
#include <World/Physics/WorldCollision.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <World/WorldCreationPermit.h>
#include <World/WorldTypes.h>
#include <WorldIntegration/Actors/StaticMeshActor.generated.h>
#include <WorldIntegration/Actors/StaticMeshActor.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.generated.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/WorldIntegrationTypes.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

// 인스턴스 정적 메시 CM6a3 시험이다(Docs/Design/EngineRuntime 43.10절 시험 1–8, PhysicsModule
// 13.5절): 인스턴스마다 body·빈 자리, 지우기 뒤 번호, 옮기기, 상태 조건, 컴포넌트 질의, weld 거부,
// 충돌·재질 값, 칸 확보 실패.
using namespace rocks;
namespace instanced_static_mesh_physics_tests_file {

namespace {

constexpr double Tolerance = 1.0e-3;
constexpr AssetId CubeAsset{Guid{0x4953504800000000ull, 1}};
// 재질 override 에셋이다(시험 7 — hit의 physicalMaterial로 확인한다).
constexpr AssetId IceAsset{Guid{0x4953504800000000ull, 2}};
// 메시 렌더 bounds와 상자 충돌 반 길이(cm)다(±10 정육면체).
constexpr double MeshHalf = 10.0;
// 인스턴스 사이 간격(cm)이다(상자가 겹치지 않는다).
constexpr double Spacing = 100.0;
// 세로 trace 높이(cm)다.
constexpr double TraceHeight = 50.0;

template <class T>
T* Get(Borrow<T>& borrow) noexcept {
    auto pointer = borrow.Get();
    return pointer ? pointer.Value() : nullptr;
}

Transform At(double x, double y = 0.0, double z = 0.0) noexcept {
    return Transform(Quatd::Identity(), Vec3d(x, y, z), Vec3d::One());
}

Transform Flat(double x) noexcept {
    return Transform(Quatd::Identity(), Vec3d(x, 0.0, 0.0), Vec3d::Zero());
}

// 진단 이름이 든 Warning 수를 센다(Manual 모드 LogSystem에 붙여 Pump로 받는다).
class WarningCounter final : public RuntimeLogSink {
public:
    explicit WarningCounter(const char* needle) noexcept : needle_(needle) {
    }

    Result<void> Write(const LogEvent& event) noexcept override {
        const usize needleBytes = strlen(needle_);
        const StringView text = event.message;
        for (usize start = 0; start + needleBytes <= text.ByteCount(); ++start) {
            if (memcmp(text.Data() + start, needle_, needleBytes) == 0) {
                if (event.level == LogLevel::Warning) {
                    ++warnings;
                }

                break;
            }
        }

        return Result<void>::Success();
    }

    uint32 warnings = 0;

private:
    const char* needle_;
};

// 물리 장면이 있는 게임 World다. World 객체 할당은 gate를 거친다(칸 확보 실패 주입).
struct Fixture {
    Fixture() noexcept : types(allocator), modules(types, allocator), gate(allocator) {
        registered = RegisterWorldIntegrationTypes(modules).IsOk();
        subsystemTypes[0] = PhysicsWorldSubsystem::Type();
        WorldDesc desc;
        desc.name = "InstanceBodies";
        desc.context = {0x49535048ull, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.kind = WorldKind::Game;
        desc.subsystems = Span<const WorldSubsystemType>(subsystemTypes, 1);
        auto created = UniquePtr<World>::TryMake(allocator, gate, types, desc);
        if (created) {
            world = Move(created.Value());
        }

        started = registered && world.Get() != nullptr && world->Initialize().IsOk() &&
                  world->BeginPlay().IsOk();
    }

    ~Fixture() {
        if (world.Get() != nullptr) {
            CHECK(world->Shutdown());
        }

        world.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    // StaticMeshActor(메시 없는 root)를 놓고 root 밑에 ISM을 붙인다. location은 Actor 자리다.
    ObjectHandle AddInstanced(const Vec3d& location = Vec3d::Zero()) noexcept {
        SpawnParams params;
        params.transform = Transform(Quatd::Identity(), location, Vec3d::One());
        params.hasTransform = true;
        auto spawned = world->SpawnActor<StaticMeshActor>(params);
        if (!spawned) {
            return {};
        }

        auto added = world->AddComponent<InstancedStaticMeshComponent>(spawned.Value());
        if (!added) {
            return {};
        }

        auto root = world->With<Actor>(spawned.Value(),
                                       [](Actor& value) noexcept { return value.RootComponent(); });
        if (!root) {
            return {};
        }

        auto attached = world->With<InstancedStaticMeshComponent>(
            added.Value(),
            [&](InstancedStaticMeshComponent& ism) noexcept { return ism.AttachTo(root.Value()); });
        return attached ? added.Value() : ObjectHandle{};
    }

    PhysicsScene& Scene() noexcept {
        return *world->GetPhysicsScene();
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    test::NFailAllocator gate;
    WorldSubsystemType subsystemTypes[1];
    bool registered = false;
    bool started = false;
    UniquePtr<World> world;
};

// 에셋 Registry의 ±10 정육면체 StaticMesh다(collision이면 같은 크기의 상자 단순 충돌).
struct CubeMesh {
    CubeMesh(Fixture& fixture, bool collision) noexcept
        : registry(fixture.allocator, fixture.types, {0x49535043ull, 1}) {
        auto made = registry.NewObject<StaticMesh>(registry.OwnerAccess(), TypeIdOf<StaticMesh>());
        if (made) {
            handle = made.Value().Handle();
            root = Move(made.Value());
        }

        auto borrowed = registry.ResolveForWrite<StaticMesh>(registry.OwnerAccess(), handle);
        if (borrowed) {
            borrow = Move(borrowed.Value());
            mesh = Get(borrow);
        }

        if (mesh == nullptr) {
            return;
        }

        mesh->renderData.box.min = Vec3d(-MeshHalf, -MeshHalf, -MeshHalf);
        mesh->renderData.box.max = Vec3d(MeshHalf, MeshHalf, MeshHalf);
        mesh->renderData.sphereRadius = MeshHalf;
        if (collision) {
            CollisionBox box;
            box.size = Vec3d(MeshHalf, MeshHalf, MeshHalf) * 2.0;
            ready = mesh->simpleCollision.boxes.TryPushBack(box).IsOk();
        } else {
            ready = true;
        }
    }

    ~CubeMesh() noexcept {
        borrow = {};
        root.Reset();
        CHECK(registry.Shutdown(registry.OwnerAccess()));
    }

    // 메시를 정하고 로드 정보를 넣는다(물리 상태를 원하면 여기서 만든다 — 33.4절).
    Result<void> Apply(StaticMeshComponent& component, Allocator& allocator) noexcept {
        SoftObjectRef<StaticMesh> reference(allocator);
        if (auto assigned = reference.TryAssign(CubeAsset, {}); !assigned) {
            return assigned;
        }

        if (auto set = component.SetStaticMesh(reference); !set) {
            return set;
        }

        StaticMeshLoadInfo info(allocator);
        if (auto read = ReadStaticMeshLoadInfo(*mesh, nullptr, info); !read) {
            return read;
        }

        return component.ApplyLoadedMeshInfo(CubeAsset, info);
    }

    ObjectRegistry registry;
    ObjectHandle handle{};
    RootRef<StaticMesh> root;
    Borrow<StaticMesh> borrow;
    StaticMesh* mesh = nullptr;
    bool ready = false;
};

// x 자리 세로 trace의 막는 hit다(없으면 거짓).
bool TraceAt(const World& world, double x, HitResult& hit, bool material = false) noexcept {
    QueryParams params;
    params.returnPhysicalMaterial = material;
    return LineTraceFirst(world, Vec3d(x, 0.0, TraceHeight), Vec3d(x, 0.0, -TraceHeight),
                          QueryFilter::ByChannel(CollisionChannel::Visibility), params, hit);
}

// x 자리 trace가 component의 item 번 인스턴스를 맞히는지다.
bool HitsItem(const World& world, double x, ObjectHandle component, int32 item) noexcept {
    HitResult hit;
    if (!TraceAt(world, x, hit)) {
        printf("  no hit at x %.1f\n", x);
        return false;
    }

    if (hit.component != component || hit.item != item) {
        printf("  hit at x %.1f is item %d, expected %d\n", x, hit.item, item);
        return false;
    }

    return true;
}

bool Misses(const World& world, double x) noexcept {
    HitResult hit;
    return !TraceAt(world, x, hit);
}

// x 자리 작은 구 overlap의 component 결과 item이다(없거나 질의 실패면 MissingItem).
constexpr int32 MissingItem = NoBodyIndex - 1;

int32 OverlapItem(const World& world, Allocator& allocator, double x,
                  ObjectHandle component) noexcept {
    Array<OverlapResult> overlaps(allocator);
    constexpr double ProbeRadius = 2.0;
    auto found = OverlapAll(world, Vec3d(x, 0.0, 0.0), Quatd::Identity(),
                            CollisionShape::Sphere(ProbeRadius),
                            QueryFilter::ByChannel(CollisionChannel::Visibility), {}, overlaps);
    if (!found) {
        return MissingItem;
    }

    for (const OverlapResult& overlap : overlaps) {
        if (overlap.component == component) {
            return overlap.item;
        }
    }

    return MissingItem;
}

bool NearVector(const Vec3d& value, const Vec3d& expected) noexcept {
    const bool same = fabs(value.x - expected.x) <= Tolerance &&
                      fabs(value.y - expected.y) <= Tolerance &&
                      fabs(value.z - expected.z) <= Tolerance;
    if (!same) {
        printf("  (%.4f, %.4f, %.4f), expected (%.4f, %.4f, %.4f)\n", value.x, value.y, value.z,
               expected.x, expected.y, expected.z);
    }

    return same;
}

// body 위치다(없으면 NaN).
Vec3d BodyLocation(Fixture& fixture, PhysicsBodyHandle body) noexcept {
    auto read = fixture.Scene().ReadKinematics(body);
    return read ? read.Value().location : Vec3d(NAN, NAN, NAN);
}

// 경로 쓰기·원소 지우기다(setter 경유 — 43.2절, 맞추기가 body를 다시 만든다).
Result<void> WritePath(Fixture& fixture, ObjectHandle component, const char* text,
                       const FieldValue& value) noexcept {
    auto lease = fixture.types.Acquire(ObjectTypeIdOf<InstancedStaticMeshComponent>());
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    PropertyPathBuffer path;
    if (auto parsed = ParsePropertyPath(lease.Value(), text, path); !parsed) {
        return parsed;
    }

    return PathWrite(fixture.world->Objects(), fixture.world->Access(), component, path.View(),
                     value);
}

Result<void> RemovePath(Fixture& fixture, ObjectHandle component, const char* text) noexcept {
    auto lease = fixture.types.Acquire(ObjectTypeIdOf<InstancedStaticMeshComponent>());
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    PropertyPathBuffer path;
    if (auto parsed = ParsePropertyPath(lease.Value(), text, path); !parsed) {
        return parsed;
    }

    return PathRemoveElement(fixture.world->Objects(), fixture.world->Access(), component,
                             path.View());
}

FieldValue BoolValue(Allocator& allocator, bool flag) noexcept {
    FieldValue value(allocator);
    value.kind = ValueKind::Bool;
    value.boolean = flag;
    return value;
}

// ISM에 메시를 넣고 x = 0, 100, … 에 인스턴스 count개를 더한다.
Result<void> Populate(InstancedStaticMeshComponent& ism, CubeMesh& cube, Allocator& allocator,
                      int32 count) noexcept {
    if (auto applied = cube.Apply(ism, allocator); !applied) {
        return applied;
    }

    for (int32 index = 0; index < count; ++index) {
        if (auto added = ism.AddInstance(At(Spacing * index)); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    return Result<void>::Success();
}

// 컴포넌트의 부착 부모다(없으면 null).
ObjectHandle ParentOf(World& world, ObjectHandle component) noexcept {
    auto parent = world.With<SceneComponent>(
        component, [](SceneComponent& scene) noexcept { return scene.Parent(); });
    return parent ? parent.Value() : ObjectHandle{};
}

} // namespace

// 43.10절 시험 1: 인스턴스마다 body(번호 = 인스턴스 번호), 컴포넌트 자기 body 없음, scale 0
// 인스턴스는 빈 자리, Movable은 Kinematic(질량 있음)·Static mobility는 Static(질량 0).
TEST(InstancedStaticMeshPhysics_BodiesPerInstance) {
    Fixture fixture;
    REQUIRE(fixture.started);
    CubeMesh cube(fixture, true);
    REQUIRE(cube.ready);
    const ObjectHandle handle = fixture.AddInstanced();
    REQUIRE(!handle.IsNull());
    World& world = *fixture.world;
    Allocator& allocator = fixture.allocator;
    REQUIRE(world.With<InstancedStaticMeshComponent>(
        handle, [&](InstancedStaticMeshComponent& ism) noexcept {
            REQUIRE(Populate(ism, cube, allocator, 3));
            REQUIRE(ism.AddInstance(Flat(Spacing * 3)));
            CHECK(ism.HasSystemState(SystemStateKind::Physics));
            CHECK(!ism.HasSystemState(SystemStateKind::Render));
            CHECK(ism.PhysicsBody().IsNull());
            CHECK(!ism.IsSimulatingPhysics());
            for (int32 index = 0; index < 3; ++index) {
                const PhysicsBodyHandle body = ism.GetInstanceBodyHandle(index);
                REQUIRE(!body.IsNull());
                auto number = fixture.Scene().BodyIndex(body);
                CHECK(number && number.Value() == index);
                CHECK(NearVector(BodyLocation(fixture, body), Vec3d(Spacing * index, 0.0, 0.0)));
                auto kinematics = fixture.Scene().ReadKinematics(body);
                CHECK(kinematics && kinematics.Value().mass > 0.0);
            }

            CHECK(ism.GetInstanceBodyHandle(3).IsNull());
            CHECK(ism.GetInstanceBodyHandle(4).IsNull());
            CHECK(ism.GetInstanceBodyHandle(-1).IsNull());
        }));
    for (int32 index = 0; index < 3; ++index) {
        CHECK(HitsItem(world, Spacing * index, handle, index));
        CHECK(OverlapItem(world, allocator, Spacing * index, handle) == index);
    }

    CHECK(Misses(world, Spacing * 3));
    // Static mobility는 Static body다(질량 0 — UE InitStaticBodies).
    REQUIRE(world.With<InstancedStaticMeshComponent>(
        handle, [&](InstancedStaticMeshComponent& ism) noexcept {
            ism.SetMobility(ComponentMobility::Static);
            REQUIRE(ism.RecreateSystemStateNow(SystemStateKind::Physics));
            auto kinematics = fixture.Scene().ReadKinematics(ism.GetInstanceBodyHandle(1));
            CHECK(kinematics && kinematics.Value().mass == 0.0);
        }));
    CHECK(HitsItem(world, Spacing, handle, 1));
}

// 43.10절 시험 1: 충돌 없는 메시와 인스턴스 0개도 물리 상태가 있다(빈 칸 목록 — UE BodySetup
// 없음). 메시 로드 정보가 없으면 상태가 없다.
TEST(InstancedStaticMeshPhysics_EmptySlotsKeepState) {
    Fixture fixture;
    REQUIRE(fixture.started);
    CubeMesh bare(fixture, false);
    REQUIRE(bare.ready);
    const ObjectHandle handle = fixture.AddInstanced();
    REQUIRE(!handle.IsNull());
    Allocator& allocator = fixture.allocator;
    REQUIRE(fixture.world->With<InstancedStaticMeshComponent>(
        handle, [&](InstancedStaticMeshComponent& ism) noexcept {
            CHECK(!ism.HasSystemState(SystemStateKind::Physics));
            REQUIRE(bare.Apply(ism, allocator));
            CHECK(ism.HasSystemState(SystemStateKind::Physics));
            REQUIRE(ism.AddInstance(At(0.0)));
            REQUIRE(ism.AddInstance(At(Spacing)));
            CHECK(ism.HasSystemState(SystemStateKind::Physics));
            CHECK(ism.GetInstanceBodyHandle(0).IsNull() && ism.GetInstanceBodyHandle(1).IsNull());
            REQUIRE(ism.RemoveInstance(0));
            REQUIRE(ism.ClearInstances());
            CHECK(ism.HasSystemState(SystemStateKind::Physics));
        }));
    CHECK(Misses(*fixture.world, 0.0));
}

// 43.10절 시험 2: RemoveAt·RemoveAtSwap 뒤 hit·overlap item과 BodyIndex가 새 인스턴스 번호, 빈
// 자리를 포함한 지우기, Clear 뒤 body 없음.
TEST(InstancedStaticMeshPhysics_RemoveRenumbers) {
    Fixture fixture;
    REQUIRE(fixture.started);
    CubeMesh cube(fixture, true);
    REQUIRE(cube.ready);
    const ObjectHandle handle = fixture.AddInstanced();
    REQUIRE(!handle.IsNull());
    World& world = *fixture.world;
    Allocator& allocator = fixture.allocator;
    // x = 0, 100, 200(빈 자리), 300, 400.
    REQUIRE(world.With<InstancedStaticMeshComponent>(
        handle, [&](InstancedStaticMeshComponent& ism) noexcept {
            REQUIRE(Populate(ism, cube, allocator, 2));
            REQUIRE(ism.AddInstance(Flat(Spacing * 2)));
            REQUIRE(ism.AddInstance(At(Spacing * 3)));
            REQUIRE(ism.AddInstance(At(Spacing * 4)));
            // RemoveAt(1): 뒤 인스턴스가 당겨진다 — 300은 2번, 400은 3번.
            REQUIRE(ism.RemoveInstance(1));
            CHECK(ism.GetInstanceBodyHandle(1).IsNull());
            auto number = fixture.Scene().BodyIndex(ism.GetInstanceBodyHandle(3));
            CHECK(number && number.Value() == 3);
        }));
    CHECK(Misses(world, Spacing));
    CHECK(HitsItem(world, 0.0, handle, 0));
    CHECK(HitsItem(world, Spacing * 3, handle, 2));
    CHECK(HitsItem(world, Spacing * 4, handle, 3));
    CHECK(OverlapItem(world, allocator, Spacing * 4, handle) == 3);
    // RemoveAtSwap(0): 끝(400)이 0번으로 온다. 빈 자리(1번)를 지우면 끝(300)이 1번으로 온다.
    REQUIRE(world.With<InstancedStaticMeshComponent>(
        handle, [&](InstancedStaticMeshComponent& ism) noexcept {
            ism.SetSupportRemoveAtSwap(true);
            REQUIRE(ism.RemoveInstance(0));
            REQUIRE(ism.RemoveInstance(1));
            CHECK(ism.GetInstanceCount() == 2);
            auto first = fixture.Scene().BodyIndex(ism.GetInstanceBodyHandle(0));
            auto second = fixture.Scene().BodyIndex(ism.GetInstanceBodyHandle(1));
            CHECK(first && first.Value() == 0 && second && second.Value() == 1);
        }));
    CHECK(Misses(world, 0.0));
    CHECK(HitsItem(world, Spacing * 4, handle, 0));
    CHECK(HitsItem(world, Spacing * 3, handle, 1));
    CHECK(OverlapItem(world, allocator, Spacing * 3, handle) == 1);
    REQUIRE(world.With<InstancedStaticMeshComponent>(
        handle, [&](InstancedStaticMeshComponent& ism) noexcept {
            const PhysicsBodyHandle old = ism.GetInstanceBodyHandle(0);
            REQUIRE(ism.ClearInstances());
            CHECK(ism.GetInstanceBodyHandle(0).IsNull());
            CHECK(!fixture.Scene().BodyIndex(old));
        }));
    CHECK(Misses(world, Spacing * 3));
    CHECK(Misses(world, Spacing * 4));
}

// 43.10절 시험 3: 인스턴스 변환 바꾸기(teleport), 컴포넌트 이동(teleport)이 모든 body를 옮김, scale
// 0 ↔ 1, skipPhysicsMove 이동은 body를 옮기지 않음.
TEST(InstancedStaticMeshPhysics_MovesFollowInstances) {
    Fixture fixture;
    REQUIRE(fixture.started);
    CubeMesh cube(fixture, true);
    REQUIRE(cube.ready);
    const ObjectHandle handle = fixture.AddInstanced();
    REQUIRE(!handle.IsNull());
    World& world = *fixture.world;
    Allocator& allocator = fixture.allocator;
    REQUIRE(world.With<InstancedStaticMeshComponent>(handle, [&](InstancedStaticMeshComponent&
                                                                     ism) noexcept {
        REQUIRE(Populate(ism, cube, allocator, 2));
        const PhysicsBodyHandle body = ism.GetInstanceBodyHandle(0);
        REQUIRE(ism.UpdateInstanceTransform(0, At(500.0), false, TeleportMode::TeleportPhysics));
        CHECK(ism.GetInstanceBodyHandle(0) == body);
        CHECK(NearVector(BodyLocation(fixture, body), Vec3d(500.0, 0.0, 0.0)));
        // scale 0 → 빈 자리, 다시 1 → 새 body(번호 0).
        REQUIRE(ism.UpdateInstanceTransform(0, Flat(500.0), false, TeleportMode::TeleportPhysics));
        CHECK(ism.GetInstanceBodyHandle(0).IsNull());
        REQUIRE(ism.UpdateInstanceTransform(0, At(600.0), false, TeleportMode::TeleportPhysics));
        const PhysicsBodyHandle again = ism.GetInstanceBodyHandle(0);
        REQUIRE(!again.IsNull());
        auto number = fixture.Scene().BodyIndex(again);
        CHECK(number && number.Value() == 0);
    }));
    CHECK(Misses(world, 500.0));
    CHECK(HitsItem(world, 600.0, handle, 0));
    // 컴포넌트를 y로 50 teleport 옮기면 모든 body가 따라간다.
    REQUIRE(world.With<InstancedStaticMeshComponent>(
        handle, [&](InstancedStaticMeshComponent& ism) noexcept {
            MoveOptions options;
            options.teleport = TeleportMode::TeleportPhysics;
            REQUIRE(ism.MoveComponent(Vec3d(0.0, 50.0, 0.0), ism.WorldQuaternion(), false, nullptr,
                                      options));
            CHECK(NearVector(BodyLocation(fixture, ism.GetInstanceBodyHandle(0)),
                             Vec3d(600.0, 50.0, 0.0)));
            CHECK(NearVector(BodyLocation(fixture, ism.GetInstanceBodyHandle(1)),
                             Vec3d(Spacing, 50.0, 0.0)));
            // skipPhysicsMove는 body를 옮기지 않는다(UE SkipPhysicsUpdate).
            MoveOptions skip;
            skip.skipPhysicsMove = true;
            REQUIRE(ism.MoveComponent(Vec3d(0.0, 50.0, 0.0), ism.WorldQuaternion(), false, nullptr,
                                      skip));
            CHECK(NearVector(BodyLocation(fixture, ism.GetInstanceBodyHandle(1)),
                             Vec3d(Spacing, 50.0, 0.0)));
        }));
}

// 43.10절 시험 4: disableCollision(setter·경로 쓰기)·NoCollision 전환은 상태를 지우고 다시 만들고,
// 필드 직접 변경(경로 원소 지우기)은 body를 다시 만든다.
TEST(InstancedStaticMeshPhysics_CollisionConditions) {
    Fixture fixture;
    REQUIRE(fixture.started);
    CubeMesh cube(fixture, true);
    REQUIRE(cube.ready);
    const ObjectHandle handle = fixture.AddInstanced();
    REQUIRE(!handle.IsNull());
    World& world = *fixture.world;
    Allocator& allocator = fixture.allocator;
    REQUIRE(world.With<InstancedStaticMeshComponent>(
        handle, [&](InstancedStaticMeshComponent& ism) noexcept {
            REQUIRE(Populate(ism, cube, allocator, 3));
            REQUIRE(ism.SetDisableCollision(true));
            CHECK(!ism.HasSystemState(SystemStateKind::Physics));
            CHECK(ism.GetInstanceBodyHandle(0).IsNull());
        }));
    CHECK(Misses(world, 0.0));
    REQUIRE(world.With<InstancedStaticMeshComponent>(
        handle, [&](InstancedStaticMeshComponent& ism) noexcept {
            REQUIRE(ism.SetDisableCollision(false));
            CHECK(ism.HasSystemState(SystemStateKind::Physics));
            REQUIRE(ism.SetCollisionEnabled(CollisionEnabled::NoCollision));
            CHECK(!ism.HasSystemState(SystemStateKind::Physics));
            REQUIRE(ism.SetCollisionEnabled(CollisionEnabled::QueryAndPhysics));
            CHECK(ism.HasSystemState(SystemStateKind::Physics));
        }));
    CHECK(HitsItem(world, Spacing * 2, handle, 2));
    // 경로 쓰기(Apply)도 다시 만든다.
    REQUIRE(WritePath(fixture, handle, "disableCollision", BoolValue(allocator, true)));
    CHECK(Misses(world, 0.0));
    REQUIRE(WritePath(fixture, handle, "disableCollision", BoolValue(allocator, false)));
    CHECK(HitsItem(world, 0.0, handle, 0));
    // 경로 원소 지우기(번호를 모르는 길이 변경 — 43.2절): 맞추기가 body를 다시 만든다.
    REQUIRE(RemovePath(fixture, handle, "perInstanceSmData[0]"));
    CHECK(Misses(world, 0.0));
    CHECK(HitsItem(world, Spacing, handle, 0));
    CHECK(HitsItem(world, Spacing * 2, handle, 1));
}

// 43.10절 시험 5: 컴포넌트 overlap·sweep이 인스턴스 body마다, 놓는 쪽 ISM
// ComponentOverlapComponent는 거짓, 받는 쪽 ISM은 인스턴스 body로 잰다.
TEST(InstancedStaticMeshPhysics_ComponentQueries) {
    Fixture fixture;
    REQUIRE(fixture.started);
    CubeMesh cube(fixture, true);
    REQUIRE(cube.ready);
    World& world = *fixture.world;
    Allocator& allocator = fixture.allocator;
    // A: x = 0, 100. B: Actor (0, 1000, 0)에 x = 100 인스턴스 하나.
    const ObjectHandle first = fixture.AddInstanced();
    const ObjectHandle second = fixture.AddInstanced(Vec3d(0.0, 1000.0, 0.0));
    REQUIRE(!first.IsNull() && !second.IsNull());
    REQUIRE(world.With<InstancedStaticMeshComponent>(
        first, [&](InstancedStaticMeshComponent& ism) noexcept {
            REQUIRE(Populate(ism, cube, allocator, 2));
        }));
    REQUIRE(world.With<InstancedStaticMeshComponent>(
        second, [&](InstancedStaticMeshComponent& ism) noexcept {
            REQUIRE(cube.Apply(ism, allocator));
            REQUIRE(ism.AddInstance(At(Spacing)));
        }));
    // A를 (0, 1000, 0)에 놓고 재면 A의 1번 인스턴스(x = 100)가 B의 0번과 겹친다.
    Array<OverlapResult> overlaps(allocator);
    auto found =
        ComponentOverlapAll(world, first, Vec3d(0.0, 1000.0, 0.0), Quatd::Identity(), {}, overlaps);
    REQUIRE(found);
    CHECK(found.Value());
    bool sawSecond = false;
    for (const OverlapResult& overlap : overlaps) {
        sawSecond = sawSecond || (overlap.component == second && overlap.item == 0);
    }

    CHECK(sawSecond);
    // A를 x로 쓸면 1번 인스턴스가 B의 0번에 먼저 닿는다(B는 y 1000 — A를 y 1000 줄에서 쓴다).
    Array<HitResult> hits(allocator);
    REQUIRE(ComponentTraceAll(world, first, Vec3d(-500.0, 1000.0, 0.0), Vec3d(500.0, 1000.0, 0.0),
                              Quatd::Identity(), {}, hits));
    bool hitSecond = false;
    for (const HitResult& hit : hits) {
        hitSecond = hitSecond || hit.component == second;
    }

    CHECK(hitSecond);
    // ComponentOverlapComponent(other)는 other를 놓는다. 놓는 쪽이 ISM이면 거짓이다(여러 body —
    // Warning).
    REQUIRE(world.With<InstancedStaticMeshComponent>(
        second, [&](InstancedStaticMeshComponent& ism) noexcept {
            CHECK(
                !ism.ComponentOverlapComponent(first, Vec3d(0.0, 1000.0, 0.0), Quatd::Identity()));
        }));
    // 받는 쪽 A에 body 하나인 메시 컴포넌트(C의 root)를 놓으면 A 인스턴스 body와 잰다: 1번
    // 인스턴스 자리(x = 100)는 겹치고 두 인스턴스 사이(x = 50)는 겹치지 않는다.
    const ObjectHandle third = fixture.AddInstanced(Vec3d(0.0, 2000.0, 0.0));
    REQUIRE(!third.IsNull());
    const ObjectHandle placed = ParentOf(world, third);
    REQUIRE(!placed.IsNull());
    REQUIRE(world.With<StaticMeshComponent>(placed, [&](StaticMeshComponent& root) noexcept {
        // 등록된 Static 컴포넌트는 메시를 바꿀 수 없다(UE AreDynamicDataChangesAllowed).
        root.SetMobility(ComponentMobility::Movable);
        REQUIRE(cube.Apply(root, allocator));
        CHECK(!root.PhysicsBody().IsNull());
    }));
    REQUIRE(world.With<InstancedStaticMeshComponent>(
        first, [&](InstancedStaticMeshComponent& ism) noexcept {
            CHECK(
                ism.ComponentOverlapComponent(placed, Vec3d(Spacing, 0.0, 0.0), Quatd::Identity()));
            CHECK(!ism.ComponentOverlapComponent(placed, Vec3d(Spacing * 0.5, 0.0, 0.0),
                                                 Quatd::Identity()));
        }));
}

// 43.10절 시험 5: 인스턴스 0개일 때 옮긴 컴포넌트에 더한 인스턴스도 컴포넌트 질의가 지금 자세
// 기준이다(기준 자세 — PhysicsModule 13.3절 6).
TEST(InstancedStaticMeshPhysics_EmptyMoveKeepsReferencePose) {
    Fixture fixture;
    REQUIRE(fixture.started);
    CubeMesh cube(fixture, true);
    REQUIRE(cube.ready);
    World& world = *fixture.world;
    Allocator& allocator = fixture.allocator;
    const ObjectHandle handle = fixture.AddInstanced();
    // 막는 쪽: Actor (0, 2000, 0)의 원점 인스턴스 하나.
    const ObjectHandle blocker = fixture.AddInstanced(Vec3d(0.0, 2000.0, 0.0));
    REQUIRE(!handle.IsNull() && !blocker.IsNull());
    REQUIRE(world.With<InstancedStaticMeshComponent>(
        blocker, [&](InstancedStaticMeshComponent& ism) noexcept {
            REQUIRE(Populate(ism, cube, allocator, 1));
        }));
    REQUIRE(world.With<InstancedStaticMeshComponent>(
        handle, [&](InstancedStaticMeshComponent& ism) noexcept {
            REQUIRE(Populate(ism, cube, allocator, 0));
            REQUIRE(ism.HasSystemState(SystemStateKind::Physics));
            // 인스턴스 없이 y로 500 옮긴 뒤 원점 인스턴스를 더한다(body는 (0, 500, 0)).
            REQUIRE(ism.MoveComponent(Vec3d(0.0, 500.0, 0.0), ism.WorldQuaternion(), false, nullptr,
                                      MoveOptions{}));
            REQUIRE(ism.AddInstance(At(0.0)));
            CHECK(NearVector(BodyLocation(fixture, ism.GetInstanceBodyHandle(0)),
                             Vec3d(0.0, 500.0, 0.0)));
        }));
    // 컴포넌트를 막는 쪽 자리에 놓으면 그 인스턴스 body가 겹친다(낡은 기준이면 500 어긋난다).
    Array<OverlapResult> overlaps(allocator);
    auto found = ComponentOverlapAll(world, handle, Vec3d(0.0, 2000.0, 0.0), Quatd::Identity(), {},
                                     overlaps);
    REQUIRE(found);
    bool sawBlocker = false;
    for (const OverlapResult& overlap : overlaps) {
        sawBlocker = sawBlocker || overlap.component == blocker;
    }

    CHECK(sawBlocker);
}

// 43.10절 시험 6: 부착 weld는 거부된다(Warning 한 번, body는 인스턴스마다 그대로).
TEST(InstancedStaticMeshPhysics_WeldRejected) {
    WarningCounter welds("(InstancedStaticMeshWeldUnsupported)");
    SystemAllocator logAllocator;
    LogSystemConfig logConfig;
    logConfig.mode = LogMode::Manual;
    logConfig.globalMinimum = LogLevel::Debug;
    LogSystem logs(logAllocator, logConfig);
    REQUIRE(logs.Start() && logs.AddSink(welds));
    LogInstallScope installed(logs);

    Fixture fixture;
    REQUIRE(fixture.started);
    CubeMesh cube(fixture, true);
    REQUIRE(cube.ready);
    World& world = *fixture.world;
    Allocator& allocator = fixture.allocator;
    // 부모: 메시가 있는 Movable StaticMeshComponent(자기 Kinematic body). ISM을 weld로 붙인다.
    const ObjectHandle handle = fixture.AddInstanced();
    REQUIRE(!handle.IsNull());
    auto parent = world.With<InstancedStaticMeshComponent>(
        handle, [](InstancedStaticMeshComponent& ism) noexcept { return ism.Parent(); });
    REQUIRE(parent);
    REQUIRE(
        world.With<StaticMeshComponent>(parent.Value(), [&](StaticMeshComponent& root) noexcept {
            // 등록된 Static 컴포넌트는 메시를 바꿀 수 없다(UE AreDynamicDataChangesAllowed).
            root.SetMobility(ComponentMobility::Movable);
            REQUIRE(cube.Apply(root, allocator));
            CHECK(!root.PhysicsBody().IsNull());
        }));
    REQUIRE(world.With<InstancedStaticMeshComponent>(
        handle, [&](InstancedStaticMeshComponent& ism) noexcept {
            REQUIRE(Populate(ism, cube, allocator, 2));
            // Kinematic 부모에도 합치려 한다(weldToKinematicParent) — 거부된다.
            ism.WeldTo(parent.Value(), {}, true);
            ism.WeldTo(parent.Value(), {}, true);
            CHECK(!ism.IsWelded());
            CHECK(!ism.GetInstanceBodyHandle(0).IsNull() && !ism.GetInstanceBodyHandle(1).IsNull());
        }));
    static_cast<void>(logs.Pump());
    CHECK(welds.warnings == 1);
}

// 43.10절 시험 6: 자동 weld도 거부된다. 시뮬레이션을 켠 부모가 autoWeld ISM을 합치지 않는다
// (ERD167 — ApplyWeldOnChildren, Warning 한 번).
TEST(InstancedStaticMeshPhysics_AutoWeldRejected) {
    WarningCounter welds("(InstancedStaticMeshWeldUnsupported)");
    SystemAllocator logAllocator;
    LogSystemConfig logConfig;
    logConfig.mode = LogMode::Manual;
    logConfig.globalMinimum = LogLevel::Debug;
    LogSystem logs(logAllocator, logConfig);
    REQUIRE(logs.Start() && logs.AddSink(welds));
    LogInstallScope installed(logs);

    Fixture fixture;
    REQUIRE(fixture.started);
    CubeMesh cube(fixture, true);
    REQUIRE(cube.ready);
    World& world = *fixture.world;
    Allocator& allocator = fixture.allocator;
    const ObjectHandle handle = fixture.AddInstanced();
    REQUIRE(!handle.IsNull());
    const ObjectHandle parent = ParentOf(world, handle);
    REQUIRE(!parent.IsNull());
    REQUIRE(world.With<InstancedStaticMeshComponent>(
        handle, [&](InstancedStaticMeshComponent& ism) noexcept {
            ism.SetAutoWeld(true);
            REQUIRE(Populate(ism, cube, allocator, 2));
        }));
    REQUIRE(world.With<StaticMeshComponent>(parent, [&](StaticMeshComponent& root) noexcept {
        root.SetMobility(ComponentMobility::Movable);
        REQUIRE(cube.Apply(root, allocator));
        root.SetEnableGravity(false);
        root.SetSimulatePhysics(true);
        CHECK(!root.PhysicsBody().IsNull());
    }));
    REQUIRE(world.With<InstancedStaticMeshComponent>(
        handle, [&](InstancedStaticMeshComponent& ism) noexcept {
            CHECK(!ism.IsWelded());
            CHECK(!ism.GetInstanceBodyHandle(0).IsNull() && !ism.GetInstanceBodyHandle(1).IsNull());
        }));
    static_cast<void>(logs.Pump());
    CHECK(welds.warnings == 1);
    CHECK(HitsItem(world, Spacing, handle, 1));
}

// 43.10절 시험 7: 충돌 응답 변경이 모든 인스턴스 body에, 그 뒤 더한 인스턴스 body도 그 값, 재질
// override가 모든 인스턴스 body와 새 body에.
TEST(InstancedStaticMeshPhysics_ValuesReachAllBodies) {
    Fixture fixture;
    REQUIRE(fixture.started);
    CubeMesh cube(fixture, true);
    REQUIRE(cube.ready);
    const ObjectHandle handle = fixture.AddInstanced();
    REQUIRE(!handle.IsNull());
    World& world = *fixture.world;
    Allocator& allocator = fixture.allocator;
    REQUIRE(world.With<InstancedStaticMeshComponent>(
        handle, [&](InstancedStaticMeshComponent& ism) noexcept {
            REQUIRE(Populate(ism, cube, allocator, 2));
            REQUIRE(ism.SetCollisionResponseToChannel(CollisionChannel::Visibility,
                                                      CollisionResponse::Ignore));
            REQUIRE(ism.AddInstance(At(Spacing * 2)));
        }));
    CHECK(Misses(world, 0.0));
    CHECK(Misses(world, Spacing));
    CHECK(Misses(world, Spacing * 2));
    REQUIRE(world.With<InstancedStaticMeshComponent>(
        handle, [&](InstancedStaticMeshComponent& ism) noexcept {
            REQUIRE(ism.SetCollisionResponseToChannel(CollisionChannel::Visibility,
                                                      CollisionResponse::Block));
            // 재질 override(해석 접점이 없어 값을 직접 넣는다 — 기반 ApplyOverrideBodyMaterial).
            SoftObjectRef<Object> ice(allocator);
            REQUIRE(ice.TryAssign(IceAsset, {}));
            REQUIRE(ism.SetPhysMaterialOverride(ice));
            BodyMaterial material;
            material.friction = 0.05;
            material.source = IceAsset;
            REQUIRE(ism.ApplyOverrideBodyMaterial(IceAsset, &material));
            REQUIRE(ism.AddInstance(At(Spacing * 3)));
        }));
    for (int32 index = 0; index < 4; ++index) {
        HitResult hit;
        REQUIRE(TraceAt(world, Spacing * index, hit, true));
        CHECK(hit.item == index);
        CHECK(hit.physicalMaterial == IceAsset);
    }
}

// 43.10절 시험 8: 물리 상태가 있을 때 body 칸 확보 실패는 OutOfMemory·무변경이다.
TEST(InstancedStaticMeshPhysics_SlotReserveFailureLeavesStateUnchanged) {
    Fixture fixture;
    REQUIRE(fixture.started);
    CubeMesh cube(fixture, true);
    REQUIRE(cube.ready);
    const ObjectHandle handle = fixture.AddInstanced();
    REQUIRE(!handle.IsNull());
    Allocator& allocator = fixture.allocator;
    test::NFailAllocator& gate = fixture.gate;
    REQUIRE(fixture.world->With<InstancedStaticMeshComponent>(
        handle, [&](InstancedStaticMeshComponent& ism) noexcept {
            // 상태 없이 인스턴스 4개를 더한 뒤 상태를 만든다. 인스턴스 배열과 칸 배열의 첫 용량이
            // 모두 4라 다섯 번째에서 둘 다 늘어난다(첫 할당은 인스턴스 배열, 둘째가 칸 배열).
            REQUIRE(ism.SetDisableCollision(true));
            REQUIRE(Populate(ism, cube, allocator, 4));
            REQUIRE(ism.SetDisableCollision(false));
            REQUIRE(ism.HasSystemState(SystemStateKind::Physics));
            gate.FailOnAttempt(2);
            auto added = ism.AddInstance(At(Spacing * 4));
            gate.DisableFailure();
            CHECK(!added && added.Error() == ErrorCode::OutOfMemory);
            CHECK(ism.GetInstanceCount() == 4);
            CHECK(ism.GetInstanceBodyHandle(4).IsNull());
            REQUIRE(ism.AddInstance(At(Spacing * 4)));
            CHECK(!ism.GetInstanceBodyHandle(4).IsNull());
        }));
    CHECK(HitsItem(*fixture.world, Spacing * 4, handle, 4));
}

} // namespace instanced_static_mesh_physics_tests_file
