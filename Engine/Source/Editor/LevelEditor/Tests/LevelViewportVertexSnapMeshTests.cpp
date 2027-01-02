#include "../../../Runtime/Ai/Tests/AiCookedSceneSupport.h"
#include "../../../Runtime/EnginePlume/Tests/EnginePlumeSkeletalMeshPackages.h"
#include "../../../Runtime/Mesh/Tests/StaticMeshLodTestSupport.h"
#include "../Private/Viewport/LevelViewportSceneSnap.h"
#include "../Private/Viewport/LevelViewportVertexSnap.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <AssetRuntime/MemoryBulkSource.h>
#include <EditorFramework/Rendering/SceneViewElements.h>
#include <EditorViewport/EditorViewportCamera.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/World.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.generated.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.generated.h>
#include <WorldIntegration/Components/SplineMeshComponent.generated.h>
#include <WorldIntegration/Components/SplineMeshComponent.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>
#include <WorldIntegration/WorldIntegrationTypes.h>

// 정점 스냅이 읽는 메시 정점의 시험이다(Docs/Design/RocksStrata 42.11절 6): 놓은 변환, 인스턴스,
// 휘는 메시, 스킨 메시, 뒷면, 스트리밍하는 LOD, 읽을 수 없는 메시. 메시는 쿠킹한 byte를 에셋
// 관리자로 읽는다.
#if ROCKS_WITH_EDITOR_DATA

namespace level_viewport_vertex_snap_mesh_tests_file {

using namespace rocks;
using namespace rocks::editor;
using asset_test::AssetEnv;
using static_mesh_lod_test_support::LodLayout;
using static_mesh_lod_test_support::LodVertex;
using static_mesh_lod_test_support::WriteLod;
using test::ai_cooked::AiCookedScene;

namespace {

constexpr uint64 SquareMesh = 0x7e10;
constexpr uint64 StreamedMesh = 0x7e11;
constexpr uint64 EmptyMesh = 0x7e12;
constexpr uint64 RigSkeleton = 0x7e13;
constexpr uint64 RigMesh = 0x7e14;
constexpr uint64 CookedContext = 0x564552544558ull;
constexpr uint32 CornerCount = 4;
constexpr double HalfSide = 50.0;
constexpr float Side = 50.0f;
constexpr double Tolerance = 1.0e-3;
constexpr auto AxisX = EditorViewportGizmoPart::TranslateX;
constexpr auto Screen = EditorViewportGizmoPart::TranslateScreen;

bool IsNear(const Vec3d& left, const Vec3d& right) noexcept {
    return (left - right).Length() <= Tolerance;
}

// z = 0의 100 cm 정사각형이다. 위를 본다.
bool AddSquare(StaticMesh& mesh, MemoryBulkSource& bulk, SystemAllocator& allocator) noexcept {
    LodVertex vertices[CornerCount];
    vertices[0].position = Vec3(-Side, -Side, 0.0f);
    vertices[1].position = Vec3(Side, -Side, 0.0f);
    vertices[2].position = Vec3(Side, Side, 0.0f);
    vertices[3].position = Vec3(-Side, Side, 0.0f);
    constexpr uint32 Indices[] = {0, 2, 1, 0, 3, 2};
    Array<uint8> bytes(allocator);
    auto lod = mesh.renderData.lods.TryEmplaceBack(mesh.renderData.lods.GetAllocator());
    if (!lod || !WriteLod(*lod.Value(), bytes, Span<const LodVertex>(vertices),
                          Span<const uint32>(Indices), LodLayout())) {
        return false;
    }

    MeshRenderSection section;
    section.triangleCount = 2;
    section.maxVertex = CornerCount - 1;
    auto stored = bulk.Add(Move(bytes));
    if (!stored || !lod.Value()->sections.TryPushBack(section)) {
        return false;
    }

    lod.Value()->data = stored.Value();
    return true;
}

// 메시 셋(정사각형, 첫 LOD가 아직 없는 것, LOD가 없는 것)을 읽는 편집 World다.
struct MeshScene {
    MeshScene() noexcept
        : cooked(env, CookedContext), bulk(allocator), scene(allocator), vertex(allocator) {
        EditorViewportCamera camera;
        camera.type = EditorViewportType::Perspective;
        camera.perspective.location = Vec3d(0.0, 0.0, 1000.0);
        camera.perspective.rotation = Rotator<double>(-90.0, 0.0, 0.0);
        projection = EditorViewportProjection::Make(camera, IntVec2(1280, 720));
        ready = projection && env.Ready() && RegisterWorldIntegrationTypes(env.modules).IsOk() &&
                AddMesh(SquareMesh,
                        [this](StaticMesh& mesh) noexcept {
                            return AddSquare(mesh, bulk, allocator);
                        }) &&
                AddMesh(StreamedMesh,
                        [this](StaticMesh& mesh) noexcept {
                            return mesh.renderData.lods
                                       .TryEmplaceBack(mesh.renderData.lods.GetAllocator())
                                       .IsOk() &&
                                   AddSquare(mesh, bulk, allocator);
                        }) &&
                AddMesh(EmptyMesh, [](StaticMesh&) noexcept { return true; }) && AddRig() &&
                cooked.Publish() && OpenWorld();
    }

    ~MeshScene() {
        vertex.Clear();
        if (world) {
            CHECK(world->Shutdown());
            world.Reset();
        }

        if (cooked.manager) {
            CHECK(cooked.manager->Pump());
            CHECK(cooked.manager->Shutdown());
            cooked.manager.Reset();
        }
    }

    template <class Fill>
    bool AddMesh(uint64 id, Fill&& fill) noexcept {
        ObjectRegistry& registry = *env.source;
        auto package = NewPackage(registry, registry.OwnerAccess(), asset_test::FixedId(id),
                                  PackageKind::Cooked);
        if (!package) {
            return false;
        }

        const ObjectHandle mesh = asset_test::Make<StaticMesh>(
            registry, GeneratedType<StaticMesh>::Id(), package.Value().Handle(), "");
        const bool isFilled =
            asset_test::WithBorrow<StaticMesh>(registry, mesh, [&](StaticMesh& value) noexcept {
                value.renderData.box =
                    Box<double>(Vec3d(-HalfSide, -HalfSide, -1.0), Vec3d(HalfSide, HalfSide, 1.0));
                value.renderData.sphereRadius = 2.0 * HalfSide;
                return registry.AddElement(registry.OwnerAccess(), mesh, value.materialSlots)
                           .IsOk() &&
                       fill(value);
            });
        return isFilled && cooked.Add(Move(package.Value()), id, &bulk);
    }

    // 본 둘에 사각형 하나(0에서 10 cm)가 붙은 스킨 메시와 그 스켈레톤이다.
    bool AddRig() noexcept {
        namespace rig = skeletal_mesh_package_test;
        ObjectRegistry& registry = *env.source;
        const ObjectAccessContext access = registry.OwnerAccess();
        auto skeletonPackage =
            NewPackage(registry, access, asset_test::FixedId(RigSkeleton), PackageKind::Cooked);
        auto meshPackage =
            NewPackage(registry, access, asset_test::FixedId(RigMesh), PackageKind::Cooked);
        if (!skeletonPackage || !meshPackage) {
            return false;
        }

        const ObjectHandle skeleton = asset_test::Make<Skeleton>(
            registry, GeneratedType<Skeleton>::Id(), skeletonPackage.Value().Handle(), "");
        const ObjectHandle mesh = asset_test::Make<SkeletalMesh>(
            registry, GeneratedType<SkeletalMesh>::Id(), meshPackage.Value().Handle(), "");
        const bool hasBones =
            asset_test::WithBorrow<Skeleton>(registry, skeleton, [this](Skeleton& value) noexcept {
                return rig::FillPackageBones(value.bones, env.names, allocator) &&
                       value.retargetModes.TryResize(rig::PackageBoneCount).IsOk();
            });
        const bool isFilled =
            asset_test::WithBorrow<SkeletalMesh>(registry, mesh, [&](SkeletalMesh& value) noexcept {
                Array<rig::SkinnedLodVertex> vertices(allocator);
                Array<uint32> indices(allocator);
                value.renderData.box = Box<double>(Vec3d(-HalfSide, -HalfSide, -HalfSide),
                                                   Vec3d(HalfSide, HalfSide, HalfSide));
                value.renderData.sphereRadius = 2.0 * HalfSide;
                return registry.SetReference(access, mesh, value.skeleton, skeleton) &&
                       registry.AddElement(access, mesh, value.materialSlots) &&
                       rig::FillPackageBones(value.bones, env.names, allocator) &&
                       rig::AddIdentityInverseBinds(value, bulk, allocator) &&
                       rig::AppendSkinnedQuad(vertices, indices, 0.0f, rig::PackageQuadSize,
                                              static_cast<uint16>(rig::PackageLeg)) &&
                       rig::AddSkinnedRenderLod(value, bulk, allocator, vertices.View(),
                                                indices.View(),
                                                static_cast<usize>(rig::PackageBoneCount));
            });
        return hasBones && isFilled && cooked.Add(Move(skeletonPackage.Value()), RigSkeleton) &&
               cooked.Add(Move(meshPackage.Value()), RigMesh, &bulk);
    }

    bool OpenWorld() noexcept {
        const WorldSubsystemType subsystems[] = {ComponentAssetLoader::Type()};
        WorldDesc desc;
        desc.name = "VertexSnap";
        desc.context = {CookedContext, 2};
        desc.kind = WorldKind::Editor;
        desc.objects.names = env.source->Names();
        desc.subsystems = Span<const WorldSubsystemType>(subsystems);
        auto made = UniquePtr<World>::TryMake(allocator, allocator, env.types, desc);
        if (!made) {
            return false;
        }

        world = Move(made.Value());
        return world->Initialize().IsOk() &&
               world->GetSubsystem<ComponentAssetLoader>()->BindManager(*cooked.manager).IsOk() &&
               scene.Ignore(*world, {}).IsOk();
    }

    // location에 mesh를 그리는 Component 하나를 단 Actor다.
    template <class Mesh>
    ObjectHandle Add(uint64 mesh, const Vec3d& location) noexcept {
        const ObjectHandle actor = AddComponent<Mesh>(location);
        SoftObjectRef<StaticMesh> asset(allocator);
        CHECK(asset.TryAssign(asset_test::FixedId(mesh), StringView()));
        CHECK(world->With<StaticMeshComponent>(
            component, [&asset](auto& value) noexcept { return value.SetStaticMesh(asset); }));
        return actor;
    }

    template <class Added>
    ObjectHandle AddComponent(const Vec3d& location) noexcept {
        auto actor = world->SpawnActor<Actor>();
        auto added = actor ? world->AddComponent<Added>(actor.Value())
                           : Result<ObjectHandle>::Failure(actor.Error());
        if (!added) {
            CHECK(added);
            return {};
        }

        component = added.Value();
        CHECK(world->With<Actor>(actor.Value(), [this](Actor& value) noexcept {
            return value.SetRootComponent(component);
        }));
        CHECK(world->With<SceneComponent>(component, [&location](SceneComponent& value) noexcept {
            return value.SetRelativeLocation(location);
        }));
        return actor.Value();
    }

    // 놓은 컴포넌트의 메시까지 다 읽는다.
    bool Load() noexcept {
        world->FlushDeferredEditEffects();
        world->GetSubsystem<ComponentAssetLoader>()->RequestChangedAssets();
        return cooked.Settle() && !world->GetSubsystem<ComponentAssetLoader>()->HasPendingAssets();
    }

    Vec3d Step(EditorViewportGizmoPart part, const Vec3d& current, const Vec3d& desired) noexcept {
        LevelVertexDrag step;
        step.part = part;
        step.pixel = *projection->WorldToPixel(desired);
        step.current = current;
        step.desired = desired;
        return vertex.Snap(*world, *projection, step, scene);
    }

    usize PointCount() noexcept {
        SceneViewElements out(allocator);
        CHECK(vertex.Append(*world, *projection, out));
        return out.Points(render::RenderDepthGroup::World).Size();
    }

    SystemAllocator allocator;
    AssetEnv env;
    AiCookedScene cooked;
    MemoryBulkSource bulk;
    UniquePtr<World> world;
    LevelViewportSceneSnap scene;
    LevelViewportVertexSnap vertex;
    Optional<EditorViewportProjection> projection;
    ObjectHandle component;
    bool ready = false;
};

} // namespace

// 옮기고 돌리고 늘인 메시의 꼭짓점에 맞춘다.
TEST(LevelViewportVertexSnap_ReadsMeshVertices) {
    MeshScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle actor = scene.Add<StaticMeshComponent>(SquareMesh, Vec3d(200.0, 0.0, 0.0));
    REQUIRE(scene.Load());
    CHECK(IsNear(scene.Step(AxisX, Vec3d(), Vec3d(100.0, 0.0, 0.0)), Vec3d(150.0, 0.0, 0.0)));
    CHECK(scene.vertex.Shown() == actor && scene.PointCount() == CornerCount);
    CHECK(IsNear(scene.Step(AxisX, Vec3d(), Vec3d(200.0, 0.0, 0.0)), Vec3d(250.0, 0.0, 0.0)));

    CHECK(scene.world->With<SceneComponent>(scene.component, [](SceneComponent& value) noexcept {
        return value.SetRelativeScale(Vec3d(0.5, 2.0, 1.0));
    }));
    CHECK(IsNear(scene.Step(AxisX, Vec3d(), Vec3d(100.0, 0.0, 0.0)), Vec3d(175.0, 0.0, 0.0)));
    CHECK(scene.world->With<SceneComponent>(scene.component, [](SceneComponent& value) noexcept {
        return value.SetRelativeRotation(Rotator<double>(0.0, 90.0, 0.0).ToQuaternion());
    }));
    CHECK(IsNear(scene.Step(AxisX, Vec3d(), Vec3d(80.0, 0.0, 0.0)), Vec3d(100.0, 0.0, 0.0)));
}

// 화면 이동은 카메라를 등진 정점을 보지 않는다.
TEST(LevelViewportVertexSnap_ScreenSkipsBackFaces) {
    MeshScene scene;
    REQUIRE(scene.ready);
    (void)scene.Add<StaticMeshComponent>(SquareMesh, Vec3d());
    REQUIRE(scene.Load());
    const Vec3d from(0.0, 0.0, 10.0);
    const Vec3d wanted(45.0, 40.0, 0.0);
    CHECK(IsNear(scene.Step(Screen, from, wanted), Vec3d(HalfSide, HalfSide, 0.0)));
    CHECK(scene.world->With<SceneComponent>(scene.component, [](SceneComponent& value) noexcept {
        return value.SetRelativeRotation(Rotator<double>(0.0, 0.0, 180.0).ToQuaternion());
    }));
    CHECK(scene.Step(Screen, from, wanted) == from);
    // 뒤집는 크기는 면의 방향도 뒤집는다.
    CHECK(scene.world->With<SceneComponent>(scene.component, [](SceneComponent& value) noexcept {
        CHECK(value.SetRelativeRotation(Quatd::Identity()));
        return value.SetRelativeScale(Vec3d(1.0, 1.0, -1.0));
    }));
    CHECK(scene.Step(Screen, from, wanted) == from);
}

// 인스턴스는 둘레에 닿는 것만 본다.
TEST(LevelViewportVertexSnap_ReadsNearInstances) {
    MeshScene scene;
    REQUIRE(scene.ready);
    (void)scene.Add<InstancedStaticMeshComponent>(SquareMesh, Vec3d());
    CHECK(scene.world->With<InstancedStaticMeshComponent>(
        scene.component, [](InstancedStaticMeshComponent& value) noexcept {
            for (const double x : {200.0, 320.0, 5000.0}) {
                Transform at;
                at.translation = Vec3d(x, 0.0, 0.0);
                CHECK(value.AddInstance(at));
            }
        }));
    REQUIRE(scene.Load());
    CHECK(IsNear(scene.Step(AxisX, Vec3d(), Vec3d(100.0, 0.0, 0.0)), Vec3d(150.0, 0.0, 0.0)));
    CHECK(scene.PointCount() == CornerCount * 2);
    CHECK(IsNear(scene.Step(AxisX, Vec3d(160.0, 0.0, 0.0), Vec3d(255.0, 0.0, 0.0)),
                 Vec3d(270.0, 0.0, 0.0)));
}

// 휘는 메시는 휜 자리의 정점이다. 같은 메시를 쓰는 곧은 것과 섞이지 않는다.
TEST(LevelViewportVertexSnap_ReadsBentMeshes) {
    MeshScene scene;
    REQUIRE(scene.ready);
    (void)scene.Add<StaticMeshComponent>(SquareMesh, Vec3d(0.0, 200.0, 0.0));
    (void)scene.Add<SplineMeshComponent>(SquareMesh, Vec3d());
    SplineMeshParams params;
    params.endPos = Vec3d(240.0, 0.0, 0.0);
    params.startTangent = params.endTangent = params.endPos;
    CHECK(scene.world->With<SplineMeshComponent>(
        scene.component,
        [&params](SplineMeshComponent& value) noexcept { return value.SetSpline(params); }));
    REQUIRE(scene.Load());
    CHECK(IsNear(scene.Step(AxisX, Vec3d(), Vec3d(30.0, 0.0, 0.0)), Vec3d(HalfSide, 0.0, 0.0)));
    CHECK(IsNear(scene.Step(AxisX, Vec3d(), Vec3d(140.0, 0.0, 0.0)), Vec3d(240.0, 0.0, 0.0)));
}

// 스킨 메시는 지금 자세가 아니라 기본 자세의 정점이다.
TEST(LevelViewportVertexSnap_ReadsSkinnedMeshes) {
    MeshScene scene;
    REQUIRE(scene.ready);
    (void)scene.AddComponent<SkeletalMeshComponent>(Vec3d(100.0, 0.0, 0.0));
    SoftObjectRef<SkinnedAsset> asset(scene.allocator);
    REQUIRE(asset.TryAssign(asset_test::FixedId(RigMesh), StringView()));
    CHECK(scene.world->With<SkinnedMeshComponent>(
        scene.component, [&asset](auto& value) noexcept { return value.SetSkinnedAsset(asset); }));
    REQUIRE(scene.Load());
    CHECK(IsNear(scene.Step(AxisX, Vec3d(), Vec3d(60.0, 0.0, 0.0)), Vec3d(100.0, 0.0, 0.0)));
    CHECK(scene.PointCount() == CornerCount);
    CHECK(IsNear(scene.Step(AxisX, Vec3d(), Vec3d(105.0, 0.0, 0.0)), Vec3d(110.0, 0.0, 0.0)));
}

// 아직 메모리에 없는 LOD는 지나가고, LOD가 없거나 읽는 중인 메시는 Actor의 자리 하나다.
TEST(LevelViewportVertexSnap_FallsBackWithoutVertices) {
    MeshScene scene;
    REQUIRE(scene.ready);
    (void)scene.Add<StaticMeshComponent>(EmptyMesh, Vec3d(200.0, 0.0, 0.0));
    CHECK(IsNear(scene.Step(AxisX, Vec3d(), Vec3d(120.0, 0.0, 0.0)), Vec3d(200.0, 0.0, 0.0)));
    REQUIRE(scene.Load());
    CHECK(IsNear(scene.Step(AxisX, Vec3d(), Vec3d(120.0, 0.0, 0.0)), Vec3d(200.0, 0.0, 0.0)));
    CHECK(scene.PointCount() == 1);

    (void)scene.Add<StaticMeshComponent>(StreamedMesh, Vec3d(200.0, 0.0, 0.0));
    REQUIRE(scene.Load());
    CHECK(IsNear(scene.Step(AxisX, Vec3d(), Vec3d(120.0, 0.0, 0.0)), Vec3d(150.0, 0.0, 0.0)));
}

} // namespace level_viewport_vertex_snap_mesh_tests_file

#endif
