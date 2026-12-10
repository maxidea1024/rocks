// SkeletalMeshComponent per-poly 충돌 물리 상태 시험이다(Docs/Design/PhysicsModule 9.9.1절
// PH9e2b2 — UE bEnablePerPolyCollision): physics asset이 없어도 메시 삼각형 body 하나를 만들고 뼈
// body는 없다. line trace가 삼각형과 만나고, 원천이 없으면 Warning 한 번 뒤 body가 없다. 모드
// 전환은 다시 만들고, follower에는 상태가 없다. 컴포넌트 단위 API는 body에 닿지 않지만 object
// type은 들어간다. 자기 overlap은 없고 다른 질의는 만난다. weld하지 않고(Warning) transform을
// 따라가지 않는다. 시뮬레이션하는 body의 결과도 컴포넌트에 되돌리지 않는다. 삼각형 재질은 슬롯
// 물리 재질이고 body 대체 재질은 슬롯 0이다.
#include "RagdollTestSupport.h"

#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Mesh/SkeletalMesh/SkeletalMeshPerPolySource.h>
#include <Collision/CollisionShape.h>
#include <World/Physics/HitResult.h>
#include <World/Physics/MtdResult.h>
#include <World/Physics/OverlapResult.h>
#include <World/Physics/QueryFilter.h>
#include <World/Physics/QueryParams.h>
#include <World/Physics/WorldCollision.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/BoxComponent.h>
#include <World/Primitives/ShapeComponent.generated.h>

namespace rocks::test::skeletal_mesh_per_poly_physics_tests_file {

using ragdoll_test_support::Near;
using ragdoll_test_support::Ragdoll;
using ragdoll_test_support::TestBodies;
using skinned_mesh_component_tests_file::EmptyActor;
using skinned_mesh_component_tests_file::HeroAsset;

namespace {

// 원천 사각형: 메시 공간 x = PerPolyX 평면, y·z ∈ [−PerPolyHalf, PerPolyHalf], 앞면 −X(삼각형 둘
// — index는 이미 기하 앞면 순서다).
constexpr double PerPolyX = 30.0;
constexpr double PerPolyHalf = 20.0;
constexpr usize PerPolyVertices = 4;
constexpr uint32 PerPolyIndices[] = {1u, 0u, 2u, 2u, 0u, 3u};
constexpr uint32 PerPolyInfluences = 4;
// 삼각형 수다(삼각형 t의 머티리얼 슬롯은 t — 삼각형 0은 y > z 쪽, 1은 z > y 쪽).
constexpr usize PerPolyTriangles = 2;
// 삼각형마다 맞힐 자리(y, z — 대각선에서 비킨다)다.
constexpr double PerPolyOffDiagonal = 10.0;
// 슬롯 물리 재질 에셋 id다.
constexpr AssetId PerPolySlotAsset0{Guid{0x5050534c00000000ull, 1}};
constexpr AssetId PerPolySlotAsset1{Guid{0x5050534c00000000ull, 2}};
// 사각형 안의 trace 자리와 trace 끝 x다.
constexpr double PerPolyProbe = 5.0;
constexpr double PerPolyRayEnd = 100.0;
// 옮긴 컴포넌트 자리(z)와 겹침 구 반경이다.
constexpr double PerPolyMoveZ = 300.0;
constexpr double PerPolySphere = 5.0;
constexpr int PerPolyFrames = 10;
constexpr double PerPolyImpulse = 1000.0;
// weld 시험 상자 반폭이다.
constexpr double PerPolyBoxHalf = 5.0;

// 메시지에 code가 든 Warning 수다.
class CodeWarnings final : public RuntimeLogSink {
public:
    explicit CodeWarnings(StringView code) noexcept : code_(code) {
    }

    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.level == LogLevel::Warning &&
            StringView(event.message).Contains(code_, StringComparison::CaseSensitive)) {
            ++count;
        }

        return Result<void>::Success();
    }

    uint32 count = 0;

private:
    StringView code_;
};

struct PerPolyLogs {
    explicit PerPolyLogs(StringView code) noexcept : warnings(code), logs(allocator, Config()) {
        started = logs.Start().IsOk() && logs.AddSink(warnings).IsOk();
    }

    static LogSystemConfig Config() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    uint32 Count() noexcept {
        (void)logs.Pump();
        return warnings.count;
    }

    CodeWarnings warnings;
    SystemAllocator allocator;
    LogSystem logs;
    bool started = false;
};

SharedPtr<const SkeletalMeshPerPolySource> MakeQuadSource(Allocator& allocator) noexcept {
    auto made = SharedPtr<SkeletalMeshPerPolySource>::TryMake(allocator, allocator);
    if (!made) {
        return {};
    }

    SkeletalMeshPerPolySource& source = *made.Value();
    source.influencesPerVertex = PerPolyInfluences;
    bool filled = true;
    for (usize corner = 0; corner < PerPolyVertices; ++corner) {
        const double y = corner == 1 || corner == 2 ? PerPolyHalf : -PerPolyHalf;
        const double z = corner >= 2 ? PerPolyHalf : -PerPolyHalf;
        filled = filled && source.vertices.TryPushBack(Vec3d(PerPolyX, y, z)).IsOk();
        for (uint32 slot = 0; slot < PerPolyInfluences; ++slot) {
            filled = filled && source.influenceBones.TryPushBack(uint16{0}).IsOk() &&
                     source.influenceWeights.TryPushBack(slot == 0 ? 1.0f : 0.0f).IsOk();
        }
    }

    for (const uint32 index : PerPolyIndices) {
        filled = filled && source.indices.TryPushBack(index).IsOk();
    }

    for (usize triangle = 0; triangle < PerPolyTriangles; ++triangle) {
        filled = filled && source.materialSlots.TryPushBack(static_cast<uint16>(triangle)).IsOk();
    }

    return filled ? SharedPtr<const SkeletalMeshPerPolySource>(Move(made.Value()))
                  : SharedPtr<const SkeletalMeshPerPolySource>{};
}

// 메시 사본에 per-poly 원천(withSource면 사각형, 아니면 메시 칸 끔)과 physics asset을 붙여 넣는다.
// slotMaterials가 있으면 슬롯 수와 슬롯 물리 재질 값으로 쓴다.
bool ApplyPerPolyMesh(Ragdoll& rig, ObjectHandle mesh, bool withSource,
                      SharedPtr<const PhysicsAssetShared> physics,
                      Span<const BodyMaterial> slotMaterials = {}) noexcept {
    Allocator& allocator = rig.fixture.allocator;
    auto made = SharedPtr<SkinnedMeshShared>::TryMake(allocator, allocator);
    auto borrowed = rig.assets.Write();
    SkeletalMesh* skeletal =
        borrowed ? skinned_mesh_component_tests_file::Get(borrowed.Value()) : nullptr;
    if (!made || skeletal == nullptr ||
        !ReadSkinnedMeshShared(*skeletal, rig.assets.skeleton, nullptr, &rig.assets.registry,
                               *made.Value())) {
        return false;
    }

    SkinnedMeshShared& shared = *made.Value();
    shared.physicsAsset = Move(physics);
    if (withSource) {
        shared.perPolyCollisionEnabled = true;
        shared.perPolyCollision = MakeQuadSource(allocator);
        if (!shared.perPolyCollision) {
            return false;
        }
    }

    if (!slotMaterials.IsEmpty()) {
        shared.materialSlotCount = slotMaterials.Size();
        if (!shared.perPolySlotMaterials.TryAppend(slotMaterials).IsOk()) {
            return false;
        }
    }

    SharedPtr<const SkinnedMeshShared> loaded(Move(made.Value()));
    return rig.With(mesh, [&](SkeletalMeshComponent& component) noexcept {
        return component.SetSkinnedAsset(rig.hero).IsOk() &&
               component.ApplyLoadedSkinnedMesh(HeroAsset, loaded).IsOk();
    });
}

// 새 Actor에 per-poly 컴포넌트를 더한다(perPoly면 모드를 켜고, setup은 메시를 넣기 전에 부른다).
template <class Setup>
ObjectHandle SpawnPerPoly(Ragdoll& rig, bool perPoly, bool withSource,
                          SharedPtr<const PhysicsAssetShared> physics, Setup&& setup,
                          Span<const BodyMaterial> slotMaterials = {}) noexcept {
    auto spawned = rig.fixture.world->SpawnActor<EmptyActor>(SpawnParams{});
    if (!spawned) {
        return {};
    }

    auto added = rig.fixture.world->AddComponent<SkeletalMeshComponent>(spawned.Value());
    if (!added) {
        return {};
    }

    const ObjectHandle mesh = added.Value();
    const bool configured = rig.With(mesh, [&](SkeletalMeshComponent& component) noexcept {
        component.SetEnablePerPolyCollision(perPoly);
        setup(component);
        return true;
    });
    return configured && ApplyPerPolyMesh(rig, mesh, withSource, Move(physics), slotMaterials)
               ? mesh
               : ObjectHandle{};
}

ObjectHandle SpawnPerPoly(Ragdoll& rig, bool withSource = true,
                          SharedPtr<const PhysicsAssetShared> physics = {}) noexcept {
    return SpawnPerPoly(rig, true, withSource, Move(physics),
                        [](SkeletalMeshComponent&) noexcept {});
}

// (0, probe, probe)에서 +X로 쏜 Visibility trace다.
bool TracePerPoly(Ragdoll& rig, const QueryFilter& filter, HitResult& hit,
                  double z = 0.0) noexcept {
    return LineTraceFirst(*rig.fixture.world, Vec3d(0.0, PerPolyProbe, z + PerPolyProbe),
                          Vec3d(PerPolyRayEnd, PerPolyProbe, z + PerPolyProbe), filter, {}, hit);
}

PhysicsBodyHandle OwnBody(Ragdoll& rig, ObjectHandle mesh) noexcept {
    PhysicsBodyHandle body;
    rig.Inspect(mesh,
                [&](SkeletalMeshComponent& component) noexcept { body = component.BodyHandle(); });
    return body;
}

// (0, y, z)에서 +X로 쏜 trace가 맞힌 물리 재질이다(못 맞히면 null).
AssetId TraceMaterialAt(Ragdoll& rig, double y, double z) noexcept {
    QueryParams params;
    params.returnPhysicalMaterial = true;
    HitResult hit;
    const bool found =
        LineTraceFirst(*rig.fixture.world, Vec3d(0.0, y, z), Vec3d(PerPolyRayEnd, y, z),
                       QueryFilter::ByChannel(CollisionChannel::Visibility), params, hit);
    return found ? hit.physicalMaterial : AssetId{};
}

bool ConfigurePerPolyBox(BoxComponent& box) noexcept {
    return box.SetBoxExtent(Vec3d(PerPolyBoxHalf, PerPolyBoxHalf, PerPolyBoxHalf)).IsOk() &&
           box.SetCollisionEnabled(CollisionEnabled::QueryAndPhysics).IsOk() &&
           box.SetCollisionObjectType(CollisionChannel::PhysicsBody).IsOk() &&
           box.SetCollisionResponseToAllChannels(CollisionResponse::Block).IsOk();
}

} // namespace

// 9.9.1절 PH9e2b2: physics asset이 없어도 body 하나를 만들고 뼈 body·constraint는 없다(뼈 이름
// API는 body 없음). physics asset이 있어도 그 body를 만들지 않는다. line trace가 삼각형 자리에서
// 컴포넌트를 맞힌다.
TEST(SkeletalPerPoly_OneBodyWithoutPhysicsAsset) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const uint32 sceneBodies = rig.Scene().Stats().bodies;
    const ObjectHandle mesh = SpawnPerPoly(rig);
    REQUIRE(!mesh.IsNull());
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        CHECK(component.HasSystemState(SystemStateKind::Physics));
        CHECK(!component.BodyHandle().IsNull());
        CHECK(component.PhysicsBodies().IsEmpty() && component.PhysicsConstraints().IsEmpty());
        CHECK(component.RootBodyIndex() == SkeletalMeshComponent::NoPhysicsBody);
        CHECK(component.GetBodyHandle(Name()).IsNull());
        CHECK(component.GetBodyHandle(rig.assets.Intern("arm")).IsNull());
    });
    CHECK(rig.Scene().Stats().bodies == sceneBodies + 1u);

    HitResult hit;
    REQUIRE(TracePerPoly(rig, QueryFilter::ByChannel(CollisionChannel::Visibility), hit));
    CHECK(hit.component == mesh);
    CHECK(Near(hit.impactPoint.x, PerPolyX));

    const ObjectHandle withAsset = SpawnPerPoly(rig, true, rig.MakePhysics());
    REQUIRE(!withAsset.IsNull());
    rig.Inspect(withAsset, [](SkeletalMeshComponent& component) noexcept {
        CHECK(!component.BodyHandle().IsNull());
        CHECK(component.PhysicsBodies().IsEmpty());
    });
    CHECK(rig.Scene().Stats().bodies == sceneBodies + 2u);
}

// 9.9.1절 PH9e2b2: 원천이 없으면(메시 칸 끔) physics asset이 있어도 그 body로 바꾸지 않는다.
// Warning PerPolyCollisionUnavailable은 컴포넌트마다 한 번이고 상태는 있지만 body가 없다.
TEST(SkeletalPerPoly_NoSourceWarnsOnce) {
    PerPolyLogs logs("(PerPolyCollisionUnavailable)");
    REQUIRE(logs.started);
    LogInstallScope installed(logs.logs);
    Ragdoll rig;
    REQUIRE(rig.ready);
    const uint32 sceneBodies = rig.Scene().Stats().bodies;
    const ObjectHandle mesh = SpawnPerPoly(rig, false, rig.MakePhysics());
    REQUIRE(!mesh.IsNull());
    CHECK(logs.Count() == 1u);
    rig.Inspect(mesh, [](SkeletalMeshComponent& component) noexcept {
        CHECK(component.HasSystemState(SystemStateKind::Physics));
        CHECK(component.BodyHandle().IsNull());
        CHECK(component.PhysicsBodies().IsEmpty());
        CHECK(component.SetCollisionEnabled(CollisionEnabled::NoCollision));
        CHECK(component.SetCollisionEnabled(CollisionEnabled::QueryAndPhysics));
        CHECK(component.HasSystemState(SystemStateKind::Physics));
    });
    CHECK(logs.Count() == 1u);
    CHECK(rig.Scene().Stats().bodies == sceneBodies);
}

// 9.9.1절 PH9e2b2: 모드를 켜면 뼈 body를 지우고 삼각형 body를 만들고, 끄면 되돌린다(등록 중
// 다시 만들기). follower에는 per-poly여도 물리 상태가 없다.
TEST(SkeletalPerPoly_ToggleAndFollower) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const uint32 sceneBodies = rig.Scene().Stats().bodies;
    const ObjectHandle mesh =
        SpawnPerPoly(rig, false, true, rig.MakePhysics(), [](SkeletalMeshComponent&) noexcept {});
    REQUIRE(!mesh.IsNull());
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        CHECK(component.PhysicsBodies().Size() == TestBodies);
        CHECK(component.BodyHandle().IsNull());
        component.SetEnablePerPolyCollision(true);
        CHECK(component.HasSystemState(SystemStateKind::Physics));
        CHECK(component.PhysicsBodies().IsEmpty());
        CHECK(!component.BodyHandle().IsNull());
    });
    CHECK(rig.Scene().Stats().bodies == sceneBodies + 1u);
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        component.SetEnablePerPolyCollision(false);
        CHECK(component.PhysicsBodies().Size() == TestBodies);
        CHECK(component.BodyHandle().IsNull());
    });

    const ObjectHandle leader = SpawnPerPoly(rig);
    const ObjectHandle follower = SpawnPerPoly(rig);
    REQUIRE(!leader.IsNull() && !follower.IsNull());
    rig.Inspect(follower, [&](SkeletalMeshComponent& component) noexcept {
        CHECK(!component.BodyHandle().IsNull());
        REQUIRE(component.SetLeaderPoseComponent(leader));
        CHECK(!component.HasSystemState(SystemStateKind::Physics));
        CHECK(component.BodyHandle().IsNull());
        component.SetEnablePerPolyCollision(false);
        component.SetEnablePerPolyCollision(true);
        CHECK(!component.HasSystemState(SystemStateKind::Physics));
    });
}

// 9.9.1절 PH9e2b2: 컴포넌트 단위 API(시뮬레이션·충격량)는 루트 body 경로라 body에 닿지 않는다
// (body는 Kinematic 그대로 — 떨어지지 않고 속도 0). object type은 body에 들어간다. 컴포넌트를
// 옮겨도 body는 따라가지 않는다(UE SkipPhysicsUpdate).
TEST(SkeletalPerPoly_ComponentApiAndTransform) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = SpawnPerPoly(rig);
    REQUIRE(!mesh.IsNull());
    const PhysicsBodyHandle body = OwnBody(rig, mesh);
    REQUIRE(!body.IsNull());
    const BodyKinematics before = rig.Read(body);
    rig.Inspect(mesh, [](SkeletalMeshComponent& component) noexcept {
        component.SetSimulatePhysics(true);
        CHECK(!component.IsSimulatingPhysics());
        component.AddImpulse(Vec3d(0.0, 0.0, PerPolyImpulse), true);
    });
    rig.Frames(PerPolyFrames);
    const BodyKinematics after = rig.Read(body);
    CHECK(after.location == before.location);
    CHECK(after.linearVelocity == Vec3d::Zero());

    const QueryFilter physicsBodies =
        QueryFilter::ByObjectTypes(CollisionObjectTypeBit(CollisionChannel::PhysicsBody));
    HitResult hit;
    CHECK(!TracePerPoly(rig, physicsBodies, hit));
    rig.Inspect(mesh, [](SkeletalMeshComponent& component) noexcept {
        CHECK(component.SetCollisionObjectType(CollisionChannel::PhysicsBody));
    });
    REQUIRE(TracePerPoly(rig, physicsBodies, hit));
    CHECK(hit.component == mesh);

    rig.Inspect(mesh, [](SkeletalMeshComponent& component) noexcept {
        CHECK(component.SetWorldLocationAndRotation(Vec3d(0.0, 0.0, PerPolyMoveZ), Quatd()));
    });
    CHECK(rig.Read(body).location == before.location);
    CHECK(TracePerPoly(rig, physicsBodies, hit));
    CHECK(!TracePerPoly(rig, physicsBodies, hit, PerPolyMoveZ));
}

// 9.9.1절 PH9e2b2: 컴포넌트 자기 overlap은 결과가 없다(UE — 삼각형 메시는 질의 형상이 아니다).
// 다른 질의(구 overlap)는 이 body를 만난다.
TEST(SkeletalPerPoly_NoSelfOverlap) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = SpawnPerPoly(rig);
    REQUIRE(!mesh.IsNull());
    rig.Inspect(mesh, [](SkeletalMeshComponent& component) noexcept {
        CHECK(component.SetCollisionObjectType(CollisionChannel::PhysicsBody));
    });
    World& world = *rig.fixture.world;
    Array<OverlapResult> overlaps(rig.fixture.allocator);
    auto own = ComponentOverlapAll(world, mesh, Vec3d::Zero(), Quatd(), {}, overlaps);
    REQUIRE(own);
    CHECK(!own.Value());
    CHECK(overlaps.IsEmpty());
    // 컴포넌트 body(루트 body 경로)가 없어 침투 계산도 거짓이다(UE GetBodyInstance null).
    rig.Inspect(mesh, [](SkeletalMeshComponent& component) noexcept {
        MtdResult mtd;
        CHECK(!component.ComputePenetration(mtd, CollisionShape::Sphere(PerPolySphere),
                                            Vec3d(PerPolyX, 0.0, 0.0), Quatd()));
    });

    const QueryFilter physicsBodies =
        QueryFilter::ByObjectTypes(CollisionObjectTypeBit(CollisionChannel::PhysicsBody));
    auto found = OverlapAll(world, Vec3d(PerPolyX, 0.0, 0.0), Quatd(),
                            CollisionShape::Sphere(PerPolySphere), physicsBodies, {}, overlaps);
    REQUIRE(found);
    bool met = false;
    for (const OverlapResult& overlap : overlaps) {
        met = met || overlap.component == mesh;
    }

    CHECK(met);
}

// 9.9.1절 PH9e2b2: per-poly 컴포넌트는 자동 weld·WeldTo 모두 하지 않고 Warning
// PerPolyWeldUnsupported를 컴포넌트마다 한 번 남기며 자기 body로 남는다. 자식의 weld 찾기는
// per-poly 컴포넌트에서 멈춘다(뼈 body가 없어 weld하지 않는다).
TEST(SkeletalPerPoly_DoesNotWeld) {
    PerPolyLogs logs("(PerPolyWeldUnsupported)");
    REQUIRE(logs.started);
    LogInstallScope installed(logs.logs);
    Ragdoll rig;
    REQUIRE(rig.ready);
    World& world = *rig.fixture.world;
    auto actor = world.SpawnActorDeferred<EmptyActor>();
    REQUIRE(actor);
    auto rootAdded = world.AddComponent<BoxComponent>(actor.Value());
    auto meshAdded = world.AddComponent<SkeletalMeshComponent>(actor.Value());
    auto leafAdded = world.AddComponent<BoxComponent>(actor.Value());
    REQUIRE(rootAdded && meshAdded && leafAdded);
    const ObjectHandle root = rootAdded.Value();
    const ObjectHandle mesh = meshAdded.Value();
    const ObjectHandle leaf = leafAdded.Value();
    CHECK(world.With<BoxComponent>(root, [](BoxComponent& box) noexcept {
        CHECK(ConfigurePerPolyBox(box));
        box.SetSimulatePhysics(true);
        box.SetEnableGravity(false);
    }));
    CHECK(world.With<SkeletalMeshComponent>(mesh, [&](SkeletalMeshComponent& component) noexcept {
        component.SetEnablePerPolyCollision(true);
        component.SetAutoWeld(true);
        CHECK(component.AttachTo(root));
    }));
    CHECK(world.With<BoxComponent>(leaf, [&](BoxComponent& box) noexcept {
        CHECK(ConfigurePerPolyBox(box));
        box.SetAutoWeld(true);
        CHECK(box.AttachTo(mesh));
    }));
    REQUIRE(world.FinishSpawning(actor.Value()));
    CHECK(logs.Count() == 0u);

    REQUIRE(ApplyPerPolyMesh(rig, mesh, true, {}));
    CHECK(logs.Count() == 1u);
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        CHECK(!component.IsWelded());
        CHECK(!component.BodyHandle().IsNull());
        component.WeldTo(root);
        CHECK(!component.IsWelded());
        CHECK(!component.BodyHandle().IsNull());
    });
    CHECK(logs.Count() == 1u);
    CHECK(world.With<BoxComponent>(leaf, [](BoxComponent& box) noexcept {
        CHECK(!box.IsWelded());
        CHECK(!box.BodyHandle().IsNull());
    }));
}

// 9.9.1절 PH9e2b2: 시뮬레이션을 켠 채 만들면 body는 Dynamic이라 떨어지지만 컴포넌트는 그
// 자리다(UE SyncComponentToRBPhysics — GetBodyInstance null). 컴포넌트 충격량은 body에 닿지 않는다.
TEST(SkeletalPerPoly_SimulatedBodyResultsStayOff) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh =
        SpawnPerPoly(rig, true, true, {}, [](SkeletalMeshComponent& component) noexcept {
            component.SetSimulatePhysics(true);
        });
    REQUIRE(!mesh.IsNull());
    const PhysicsBodyHandle body = OwnBody(rig, mesh);
    REQUIRE(!body.IsNull());
    const BodyKinematics before = rig.Read(body);
    rig.Inspect(mesh, [](SkeletalMeshComponent& component) noexcept {
        component.AddImpulse(Vec3d(PerPolyImpulse, 0.0, 0.0), true);
    });
    rig.Frames(PerPolyFrames);
    const BodyKinematics after = rig.Read(body);
    CHECK(after.location.z < before.location.z);
    CHECK(after.linearVelocity.x == 0.0);
    rig.Inspect(mesh, [](SkeletalMeshComponent& component) noexcept {
        CHECK(component.WorldLocation() == Vec3d::Zero());
    });
}

// 9.9.1절 PH9e2b2: 삼각형 재질은 그 삼각형 슬롯의 물리 재질이고, body 대체 재질은 슬롯 0이다.
// 모드를 켜면 대체 재질을 다시 정한다(꺼져 있으면 기본 재질).
TEST(SkeletalPerPoly_SlotMaterials) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    BodyMaterial slots[PerPolyTriangles];
    slots[0].source = PerPolySlotAsset0;
    slots[1].source = PerPolySlotAsset1;
    const ObjectHandle mesh = SpawnPerPoly(
        rig, false, true, {}, [](SkeletalMeshComponent&) noexcept {},
        Span<const BodyMaterial>(slots));
    REQUIRE(!mesh.IsNull());
    rig.Inspect(mesh, [](SkeletalMeshComponent& component) noexcept {
        CHECK(component.GetBodyMaterial().source == AssetId{});
        component.SetEnablePerPolyCollision(true);
        CHECK(component.GetBodyMaterial().source == PerPolySlotAsset0);
    });
    CHECK(TraceMaterialAt(rig, PerPolyOffDiagonal, -PerPolyOffDiagonal) == PerPolySlotAsset0);
    CHECK(TraceMaterialAt(rig, -PerPolyOffDiagonal, PerPolyOffDiagonal) == PerPolySlotAsset1);
}

} // namespace rocks::test::skeletal_mesh_per_poly_physics_tests_file
