// 절차 메시 컴포넌트의 충돌·물리·재질·navmesh 시험이다(Docs/Design/DynamicMesh 4.3·4.8절).
#include "ProceduralMeshComponentTestSupport.h"

#include <Base/InitializerList.h>
#include <Collision/BodyMaterial.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Navigation/NavMeshBoundsVolume.generated.h>
#include <Navigation/NavigationModule.h>
#include <Navigation/NavigationSettings.generated.h>
#include <Navigation/NavigationSettings.h>
#include <Navigation/NavigationWorldSubsystem.h>
#include <Object/PropertyPath.h>
#include <Object/SoftObjectRef.h>
#include <Platform/PlatformMath.h>
#include <World/Physics/BodyMaterialResolver.h>
#include <World/Physics/PhysicsScene.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/BoxComponent.h>

using namespace procedural_mesh_component_test_support;

namespace procedural_mesh_collision_tests_file {

constexpr int FallSteps = 20;
constexpr int SettleSteps = 180;
constexpr int BuildStepLimit = 20000;
constexpr float BoxHalf = 20.0f;
constexpr double DropHeight = 150.0;
constexpr double RestTolerance = 3.0;
constexpr uint8 IceSurface = 3;

// 요청을 받고 값을 주지 않는다.
struct PendingMaterialResolver final : BodyMaterialResolver {
    Result<void> Request(ObjectHandle, AssetId) noexcept override {
        pending = true;
        return Result<void>::Success();
    }

    void Release(ObjectHandle) noexcept override {
        pending = false;
    }

    bool IsPending(ObjectHandle) const noexcept override {
        return pending;
    }

    bool pending = false;
};

Result<void> AddBoxConvex(MeshBench& bench, float half) noexcept {
    const BoxPoints box(half);
    return bench.Edit([&](ProceduralMeshComponent& mesh) noexcept {
        return mesh.AddCollisionConvexMesh(box.View());
    });
}

void SetComplexAsSimple(MeshBench& bench, bool enabled) noexcept {
    CHECK(bench.Edit([&](ProceduralMeshComponent& mesh) noexcept {
        mesh.SetUseComplexAsSimpleCollision(enabled);
        return Result<void>::Success();
    }));
}

bool HasBody(MeshBench& bench) noexcept {
    return bench.Of(
        [](ProceduralMeshComponent& mesh) noexcept { return !mesh.BodyHandle().IsNull(); });
}

double HeightOf(MeshBench& bench) noexcept {
    return bench.Of([](ProceduralMeshComponent& mesh) noexcept { return mesh.WorldLocation().z; });
}

double FallSpeed(MeshBench& bench) noexcept {
    const PhysicsBodyHandle body =
        bench.Of([](ProceduralMeshComponent& mesh) noexcept { return mesh.BodyHandle(); });
    auto read = bench.world->GetPhysicsScene()->ReadKinematics(body);
    CHECK(read);
    return read ? read.Value().linearVelocity.z : 0.0;
}

// 윗면이 z = 0인 정적 바닥이다.
bool AddFloor(World& world) noexcept {
    auto actor = world.SpawnActor<Actor>();
    if (!actor) {
        return false;
    }

    auto box = world.AddComponent<BoxComponent>(actor.Value());
    return box && world.With<BoxComponent>(box.Value(), [](BoxComponent& floor) noexcept {
        auto sized = floor.SetBoxExtent(Vec3d(1000, 1000, 50));
        return sized ? floor.SetRelativeLocation(Vec3d(0, 0, -50)) : Move(sized);
    });
}

// 볼록 상자를 DropHeight에서 떨어뜨린다.
bool Drop(MeshBench& bench) noexcept {
    return bench
        .Edit([](ProceduralMeshComponent& mesh) noexcept {
            auto placed = mesh.SetRelativeLocation(Vec3d(0, 0, DropHeight));
            mesh.SetSimulatePhysics(true);
            return placed;
        })
        .IsOk();
}

TEST(ProceduralMeshCollision_FacesNameTheirSection) {
    MeshBench bench;
    REQUIRE(bench.ready);
    // 충돌이 꺼진 구간 0이 앞에 있다.
    REQUIRE(bench.CreateQuad(0, Quad(0.0f, 10.0f), false));
    CHECK(!HasBody(bench));
    REQUIRE(bench.CreateQuad(1, Quad(200.0f, 20.0f)));
    REQUIRE(bench.CreateQuad(3, Quad(400.0f, 30.0f)));
    CHECK(HasBody(bench));
    CHECK(bench.Misses(50.0, 40.0));

    const auto sectionAt = [&](double x, bool fromBelow) noexcept {
        HitResult hit;
        if (!bench.Trace(x, 40.0, hit, ComplexQuery(), fromBelow)) {
            return -2;
        }

        return bench.Of([&](ProceduralMeshComponent& mesh) noexcept {
            return mesh.SectionFromCollisionFace(hit.faceIndex);
        });
    };

    CHECK(sectionAt(250.0, false) == 1);
    CHECK(sectionAt(450.0, false) == 3);
    // 양면이다.
    CHECK(sectionAt(450.0, true) == 3);
    CHECK(bench.Of([](ProceduralMeshComponent& mesh) noexcept {
        return mesh.SectionFromCollisionFace(-1) == -1 && mesh.SectionFromCollisionFace(4) == -1 &&
               mesh.SectionFromCollisionFace(3) == 3;
    }));

    // 숨긴 구간도 부딪친다.
    REQUIRE(bench.Edit([](ProceduralMeshComponent& mesh) noexcept {
        return mesh.SetMeshSectionVisible(3, false);
    }));
    CHECK(sectionAt(450.0, false) == 3);
}

TEST(ProceduralMeshCollision_UpdatesMoveTheShape) {
    LogCounts logs;
    MeshBench bench;
    REQUIRE(logs.ready && bench.ready);
    REQUIRE(bench.CreateQuad(0, Quad(0.0f, 0.0f)));
    REQUIRE(bench.CreateQuad(1, Quad(200.0f, 0.0f)));
    const uint32 before = logs.Warnings();
    REQUIRE(bench.MoveQuad(0, Quad(-300.0f, 40.0f)));
    CHECK(bench.HitsAt(-250.0, 40.0, 40.0));
    CHECK(bench.Misses(50.0, 40.0));
    CHECK(bench.HitsAt(250.0, 40.0, 0.0));

    // 볼록이 함께 있어도 정점만 보낸다.
    REQUIRE(AddBoxConvex(bench, BoxHalf));
    REQUIRE(bench.MoveQuad(0, Quad(-300.0f, 55.0f)));
    CHECK(bench.HitsAt(-250.0, 40.0, 55.0));

    // 비우면 사라지고, 마지막 충돌 구간까지 비우면 볼록만 남는다.
    REQUIRE(bench.Edit(
        [](ProceduralMeshComponent& mesh) noexcept { return mesh.ClearMeshSection(1); }));
    CHECK(bench.Misses(250.0, 40.0));
    REQUIRE(bench.Edit(
        [](ProceduralMeshComponent& mesh) noexcept { return mesh.ClearAllMeshSections(); }));
    CHECK(bench.HitsAt(0.0, 0.0, BoxHalf));
    REQUIRE(bench.Edit(
        [](ProceduralMeshComponent& mesh) noexcept { return mesh.ClearCollisionConvexMeshes(); }));
    CHECK(!HasBody(bench));
    CHECK(bench.Misses(0.0, 0.0));
    CHECK(logs.Warnings() == before);
}

// 모든 삼각형의 넓이가 0인 동안은 부딪치지 않고, 다시 펴면 부딪친다.
TEST(ProceduralMeshCollision_CollapsedSectionStopsColliding) {
    LogCounts logs;
    MeshBench bench;
    REQUIRE(logs.ready && bench.ready);
    REQUIRE(bench.CreateQuad(0, Quad(0.0f, 0.0f)));
    const uint32 before = logs.Warnings();
    const Quad collapsed(0.0f, 40.0f, 0.0f);
    REQUIRE(bench.MoveQuad(0, collapsed));
    CHECK(!HasBody(bench));
    CHECK(bench.Misses(50.0, 40.0));
    REQUIRE(bench.MoveQuad(0, collapsed));
    REQUIRE(bench.MoveQuad(0, Quad(0.0f, 15.0f)));
    CHECK(bench.HitsAt(50.0, 40.0, 15.0));

    // 다른 구간이 있으면 그 구간은 그대로 부딪친다.
    REQUIRE(bench.CreateQuad(1, Quad(200.0f, 30.0f)));
    REQUIRE(bench.MoveQuad(0, collapsed));
    CHECK(bench.HitsAt(250.0, 40.0, 30.0));
    CHECK(bench.Misses(50.0, 40.0));
    CHECK(logs.Warnings() == before);
    CHECK(logs.Errors() == 0);
}

// 쓸 수 없는 볼록체 하나가 나머지 충돌을 없애지 않는다. 같은 문제는 한 번만 알린다.
TEST(ProceduralMeshCollision_FlatConvexIsLeftOut) {
    LogCounts logs;
    MeshBench bench;
    REQUIRE(logs.ready && bench.ready);
    REQUIRE(bench.CreateQuad(0, Quad(0.0f, 30.0f)));
    Array<ProceduralMeshSection> sections(bench.allocator);
    Array<ProceduralCollisionConvex> convexes(bench.allocator);
    const Quad flat(0.0f, 0.0f);
    const BoxPoints solid(BoxHalf);
    REQUIRE(AppendConvex(convexes, Span<const Vec3>(flat.positions)));
    REQUIRE(AppendConvex(convexes, solid.View()));
    REQUIRE(bench.Edit([&](ProceduralMeshComponent& mesh) noexcept {
        return mesh.ReplaceContents(Move(sections), Move(convexes));
    }));
    CHECK(logs.Errors() == 1);
    CHECK(bench.HitsAt(0.0, 0.0, BoxHalf));
    CHECK(bench.Misses(50.0, 40.0));

    REQUIRE(bench.CreateQuad(0, Quad(100.0f, 45.0f)));
    CHECK(bench.HitsAt(150.0, 40.0, 45.0));
    CHECK(bench.HitsAt(0.0, 0.0, BoxHalf));
    CHECK(logs.Errors() == 1);
}

// 충돌이 바뀐 뒤에 알리므로, 알림을 받은 코드가 새 바닥을 맞힌다.
TEST(ProceduralMeshCollision_SubscribersSeeTheNewShape) {
    MeshBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.CreateQuad(0, Quad(0.0f, 0.0f)));
    PropertyPathBuffer path;
    auto lease = bench.types.Acquire(ObjectTypeIdOf<ProceduralMeshComponent>());
    REQUIRE(lease && ParsePropertyPath(lease.Value(), "sections", path));
    double height = 0.0;
    int seen = 0;
    auto subscribed = bench.world->Objects().TrySubscribe(
        bench.world->Access(), bench.component, NotifyTarget{path.View().steps[0].fieldId},
        FieldChangeDelegate::CreateLambda([&](ObjectHandle, Guid) noexcept {
            seen += bench.HitsAt(50.0, 40.0, height) ? 1 : 0;
        }));
    REQUIRE(subscribed);

    height = 25.0;
    REQUIRE(bench.MoveQuad(0, Quad(0.0f, 25.0f)));
    CHECK(seen == 1);
    height = 60.0;
    REQUIRE(bench.CreateQuad(0, Quad(0.0f, 60.0f)));
    CHECK(seen == 2);
    CHECK(bench.world->Objects().Unsubscribe(bench.world->Access(), subscribed.Value()));
}

// 재질 값을 기다리는 동안 구간을 더해도 바닥이 사라지지 않는다.
TEST(ProceduralMeshCollision_PendingMaterialKeepsTheBody) {
    PendingMaterialResolver resolver;
    MeshBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.CreateQuad(0, Quad(0.0f, 0.0f)));
    REQUIRE(bench.world->SetBodyMaterialResolver(&resolver));
    SoftObjectRef<Object> material(bench.allocator);
    REQUIRE(material.TryAssign(AssetId{Guid{0x1ce, 8}}, {}));
    REQUIRE(bench.Edit([&](ProceduralMeshComponent& mesh) noexcept {
        return mesh.SetPhysMaterialOverride(material);
    }));
    CHECK(resolver.pending);
    CHECK(bench.HitsAt(50.0, 40.0, 0.0));
    REQUIRE(bench.CreateQuad(1, Quad(200.0f, 10.0f)));
    CHECK(bench.HitsAt(50.0, 40.0, 0.0));
    CHECK(bench.HitsAt(250.0, 40.0, 10.0));
    REQUIRE(bench.MoveQuad(1, Quad(200.0f, 20.0f)));
    CHECK(bench.HitsAt(250.0, 40.0, 20.0));
}

TEST(ProceduralMeshCollision_SimpleQueriesFollowTheFlag) {
    MeshBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.CreateQuad(0, Quad(0.0f, 60.0f)));
    REQUIRE(AddBoxConvex(bench, BoxHalf));
    // 참이면 단순 질의가 삼각형을 보고, 볼록은 움직이는 body에서만 쓴다.
    CHECK(bench.HitsAt(50.0, 40.0, 60.0));
    CHECK(bench.Misses(-10.0, -10.0));
    CHECK(bench.HitsAt(50.0, 40.0, 60.0, ComplexQuery()));

    SetComplexAsSimple(bench, false);
    CHECK(bench.Misses(50.0, 40.0));
    CHECK(bench.HitsAt(-10.0, -10.0, BoxHalf));
    CHECK(bench.HitsAt(50.0, 40.0, 60.0, ComplexQuery()));
}

TEST(ProceduralMeshCollision_RejectsBadConvexes) {
    MeshBench bench;
    REQUIRE(bench.ready);
    BoxPoints box(BoxHalf);
    const auto add = [&](Span<const Vec3> points) noexcept {
        return bench.Edit([&](ProceduralMeshComponent& mesh) noexcept {
            return mesh.AddCollisionConvexMesh(points);
        });
    };

    CHECK(add(box.View().Left(3)).Error() == ErrorCode::InvalidArgument);
    box.points[2].y = platform::PlatformMath::QuietNaN<float>();
    CHECK(add(box.View()).Error() == ErrorCode::InvalidArgument);
    // 한 평면이나 한 줄에 모인 점은 껍질이 없다.
    const Quad flat(0.0f, 0.0f);
    CHECK(add(Span<const Vec3>(flat.positions)).Error() == ErrorCode::InvalidArgument);
    const Vec3 line[] = {Vec3(0, 0, 0), Vec3(10, 0, 0), Vec3(20, 0, 0), Vec3(30, 0, 0)};
    CHECK(add(Span<const Vec3>(line)).Error() == ErrorCode::InvalidArgument);
    CHECK(!HasBody(bench));

    // 자기 배열을 자기에게 넣어도 된다.
    REQUIRE(AddBoxConvex(bench, BoxHalf));
    REQUIRE(bench.Edit([](ProceduralMeshComponent& mesh) noexcept {
        return mesh.SetCollisionConvexMeshes(mesh.CollisionConvexMeshes());
    }));
    CHECK(bench.HitsAt(0.0, 0.0, BoxHalf));
}

// 끄고 볼록을 넣은 컴포넌트도, 켠 채로 삼각형을 가진 컴포넌트도 볼록으로 바닥에 선다.
TEST(ProceduralMeshCollision_ConvexesFallOnTheFloor) {
    for (const bool complexAsSimple : {false, true}) {
        MeshBench bench;
        REQUIRE(bench.ready && AddFloor(*bench.world));
        SetComplexAsSimple(bench, complexAsSimple);
        REQUIRE(AddBoxConvex(bench, BoxHalf));
        REQUIRE(bench.CreateQuad(0, Quad(-50.0f, 0.0f)));
        REQUIRE(Drop(bench));
        REQUIRE(bench.Step(SettleSteps));
        CHECK(math::Abs(HeightOf(bench) - BoxHalf) <= RestTolerance);
    }
}

// 형상만 바꾸므로 떨어지는 속도가 남는다.
TEST(ProceduralMeshCollision_ShapeChangesKeepTheVelocity) {
    MeshBench bench;
    REQUIRE(bench.ready);
    REQUIRE(AddBoxConvex(bench, BoxHalf));
    REQUIRE(Drop(bench) && bench.Step(FallSteps));
    const double before = FallSpeed(bench);
    CHECK(before < -100.0);
    REQUIRE(bench.CreateQuad(0, Quad(-50.0f, 0.0f)));
    CHECK(math::Abs(FallSpeed(bench) - before) <= 1.0);
    REQUIRE(bench.MoveQuad(0, Quad(-50.0f, 5.0f)));
    CHECK(math::Abs(FallSpeed(bench) - before) <= 1.0);
}

// 구간을 더한 뒤에도 슬롯 재질이 그 구간의 삼각형에 붙는다.
TEST(ProceduralMeshCollision_SlotMaterialsReachNewSections) {
    MeshBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.CreateQuad(0, Quad(0.0f, 0.0f)));
    const AssetId iceAsset{Guid{0x1ce, 7}};
    SoftObjectRef<MaterialBase> ice(bench.allocator);
    REQUIRE(ice.TryAssign(iceAsset, {}));
    REQUIRE(bench.Edit(
        [&](ProceduralMeshComponent& mesh) noexcept { return mesh.SetMaterial(1, ice); }));
    BodyMaterial body;
    body.surfaceType = IceSurface;
    REQUIRE(bench.Edit([&](ProceduralMeshComponent& mesh) noexcept {
        return mesh.ApplyOverrideMaterialPhysics(1, iceAsset, &body);
    }));

    REQUIRE(bench.CreateQuad(1, Quad(200.0f, 0.0f)));
    QueryParams params = ComplexQuery();
    params.returnPhysicalMaterial = true;
    HitResult hit;
    REQUIRE(bench.Trace(250.0, 40.0, hit, params));
    CHECK(hit.surfaceType == IceSurface);
    REQUIRE(bench.Trace(50.0, 40.0, hit, params));
    CHECK(hit.surfaceType == BodyMaterial{}.surfaceType);
}

// weld된 자식의 정점을 바꾸면 루트의 합친 형상이 따라간다.
TEST(ProceduralMeshCollision_WeldedChildFollowsUpdates) {
    MeshBench bench;
    REQUIRE(bench.ready);
    REQUIRE(AddBoxConvex(bench, BoxHalf));
    REQUIRE(bench.CreateQuad(0, Quad(100.0f, 0.0f)));
    auto rootActor = bench.world->SpawnActor<Actor>();
    REQUIRE(rootActor);
    auto root = bench.world->AddComponent<BoxComponent>(rootActor.Value());
    REQUIRE(root);
    REQUIRE(bench.world->With<BoxComponent>(root.Value(), [](BoxComponent& box) noexcept {
        box.SetSimulatePhysics(true);
        box.SetEnableGravity(false);
        return Result<void>::Success();
    }));
    AttachmentRules rules;
    rules.weldSimulatedBodies = true;
    REQUIRE(bench.Edit([&](ProceduralMeshComponent& mesh) noexcept {
        return mesh.AttachTo(root.Value(), rules);
    }));
    CHECK(bench.Of([](ProceduralMeshComponent& mesh) noexcept { return mesh.IsWelded(); }));
    CHECK(bench.HitsAt(150.0, 40.0, 0.0, ComplexQuery()));
    REQUIRE(bench.MoveQuad(0, Quad(100.0f, 45.0f)));
    CHECK(bench.HitsAt(150.0, 40.0, 45.0, ComplexQuery()));

    // 접었다 펴도 다시 합쳐진다.
    REQUIRE(bench.MoveQuad(0, Quad(100.0f, 45.0f, 0.0f)));
    CHECK(bench.Misses(150.0, 40.0, ComplexQuery()));
    REQUIRE(bench.MoveQuad(0, Quad(100.0f, 70.0f)));
    CHECK(bench.HitsAt(150.0, 40.0, 70.0, ComplexQuery()));
}

// 충돌 구간 위에 navmesh가 생기고, 옮기면 따라가고, 비우면 사라진다.
TEST(ProceduralMeshCollision_NavmeshFollowsTheSections) {
    constexpr float FloorSize = 1000.0f;
    constexpr double RaisedHeight = 100.0;
    SystemAllocator allocator;
    test::config::ConfigFixture settings;
    REQUIRE(RegisterNavigationTypes(settings.registration));
    REQUIRE(settings.Context().RegisterSettings<NavigationSettings>());
    REQUIRE(settings.Context().AddLayerText(
        config::ConfigLayer::Engine, "Engine.json5", "Engine", "<engine>",
        R"({ "Navigation": { "runtimeGeneration": "Dynamic" } })"));
    REQUIRE(settings.Context().Sync());
    TypeRegistry types(allocator);
    ModuleRegistration modules(types, allocator);
    REQUIRE(RegisterProceduralMeshTypes(modules));
    REQUIRE(RegisterNavigationTypes(modules));
    const WorldSubsystemType subsystems[] = {NavigationWorldSubsystem::Type()};
    WorldDesc desc;
    desc.name = "ProceduralMeshNavigation";
    desc.context = {0x50524f43, 2};
    desc.timeStep = {StepSeconds, 0.25, 8};
    desc.subsystems = Span<const WorldSubsystemType>(subsystems);
    desc.settings = &settings.Context();
    desc.objects.names = &settings.names;
    auto made = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
    REQUIRE(made && made.Value()->Initialize());
    World& world = *made.Value();
    auto actor = world.SpawnActor<Actor>();
    REQUIRE(actor);
    auto added = world.AddComponent<ProceduralMeshComponent>(actor.Value());
    REQUIRE(added);
    REQUIRE(world.With<ProceduralMeshComponent>(
        added.Value(), [&](ProceduralMeshComponent& mesh) noexcept {
            return mesh.CreateMeshSection(0, Quad(0.0f, 0.0f, FloorSize).Streams(),
                                          Span<const uint32>(QuadIndices), true);
        }));
    REQUIRE(world.SpawnActor<NavMeshBoundsVolume>(
        SpawnParams::At(Transform(Quatd::Identity(), Vec3d(500, 500, 0), Vec3d(8, 8, 3)))));
    REQUIRE(world.BeginPlay());

    NavigationWorldSubsystem* navigation = world.GetSubsystem<NavigationWorldSubsystem>();
    REQUIRE(navigation != nullptr);
    const Optional<Vec3d> extent(Vec3d(50, 50, 40));
    const auto walkableAt = [&](double z) noexcept {
        return navigation->ProjectPoint(Vec3d(500, 500, z), extent).IsOk();
    };
    // 바뀐 타일을 다 만들 때까지 돌린다.
    const auto settle = [&]() noexcept {
        CHECK(world.Tick(StepSeconds));
        for (int index = 0; index < BuildStepLimit &&
                            navigation->PendingTileCount() + navigation->RunningTileJobCount() != 0;
             ++index) {
            CHECK(world.Tick(StepSeconds));
        }
        CHECK(navigation->PendingTileCount() + navigation->RunningTileJobCount() == 0);
    };

    CHECK(walkableAt(0.0));
    REQUIRE(world.With<ProceduralMeshComponent>(
        added.Value(), [&](ProceduralMeshComponent& mesh) noexcept {
            return mesh.UpdateMeshSection(
                0, Quad(0.0f, static_cast<float>(RaisedHeight), FloorSize).Streams());
        }));
    settle();
    CHECK(walkableAt(RaisedHeight));
    CHECK(!walkableAt(0.0));

    REQUIRE(world.With<ProceduralMeshComponent>(
        added.Value(),
        [](ProceduralMeshComponent& mesh) noexcept { return mesh.ClearAllMeshSections(); }));
    settle();
    CHECK(!walkableAt(RaisedHeight));
    REQUIRE(world.Shutdown());
}

} // namespace procedural_mesh_collision_tests_file
