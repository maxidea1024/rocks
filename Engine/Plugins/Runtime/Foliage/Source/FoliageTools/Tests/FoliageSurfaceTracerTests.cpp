// 식생을 놓을 면 찾기의 시험이다(Docs/Design/Foliage 9.5절, 9.11절 FL2b): 지나가는 면, 종류 필터,
// 바닥, 평균 법선, 면을 더 가리는 visitor.
#include "FoliageSurfaceTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <World/Physics/PhysicsVolume.generated.h>
#include <World/Physics/PhysicsVolume.h>
#include <WorldIntegration/Components/SplineMeshComponent.generated.h>
#include <WorldIntegration/Components/SplineMeshComponent.h>

namespace rocks::test::foliage_surface_tracer_tests_file {

namespace {

using namespace rocks::test::foliage_surface;

constexpr uint64 GlassMaterial = 0x7f30;

FoliageSurfaceFilter Only(bool FoliageSurfaceFilter::* kind) noexcept {
    FoliageSurfaceFilter filter;
    filter.terrain = false;
    filter.staticMeshes = false;
    filter.*kind = true;
    return filter;
}

// 정한 답을 차례로 준다.
class ScriptedVisitor final : public FoliageSurfaceVisitor {
public:
    explicit ScriptedVisitor(Span<const FoliageSurfaceVerdict> verdicts) noexcept
        : verdicts_(verdicts) {
    }

    FoliageSurfaceVerdict Visit(const FoliageSurfaceHit& hit) noexcept override {
        CHECK(count < verdicts_.Size() && count < 4);
        heights[count] = hit.position.z;
        return verdicts_[count++];
    }

    usize count = 0;
    double heights[4] = {};

private:
    Span<const FoliageSurfaceVerdict> verdicts_;
};

} // namespace

TEST(FoliageTools_SurfaceIsTheNearestOne) {
    SurfaceBench bench;
    const ObjectHandle low = bench.AddPlate(0.0);
    const ObjectHandle high = bench.AddPlate(50.0, 300.0);
    const Optional<FoliageSurfaceHit> hit = bench.Look(150.0, 0.0);
    REQUIRE(hit);
    CHECK(hit->surface.component == high && hit->kind == FoliageSurfaceKind::Mesh);
    CHECK(IsNear(hit->position.x, 150.0) && IsNear(hit->position.z, 50.0));
    CHECK(IsNear(hit->normal.z, 1.0));
    CHECK(bench.Finds(low, 0.0, -100.0));
    CHECK(!bench.Look(900.0, 0.0));
}

// 구로 찾으면 선이 지나가는 틈 옆의 판에도 닿는다.
TEST(FoliageTools_SurfaceSweepsASphere) {
    SurfaceBench bench;
    const ObjectHandle plate = bench.AddPlate(0.0, 300.0);
    FoliageSurfaceTracer tracer(bench.Current());
    FoliageSurfaceQuery query = SurfaceBench::Down(90.0, 0.0);
    auto line = tracer.Trace(query);
    CHECK(line && !line.Value());
    query.radius = 20.0;
    auto swept = tracer.Trace(query);
    REQUIRE(swept && swept.Value());
    CHECK(swept.Value()->surface.component == plate && IsNear(swept.Value()->position.z, 0.0));
}

TEST(FoliageTools_SurfacePassesThroughWhatDoesNotBlock) {
    SurfaceBench bench;
    World& world = bench.Current();
    const ObjectHandle ground = bench.AddPlate(0.0);
    const ObjectHandle actor = bench.AddActor();
    const ObjectHandle plate = bench.AddPlate(50.0, 0.0, 200.0, actor);
    REQUIRE(bench.Finds(plate, 50.0));

    const auto edit = [&](auto change) noexcept {
        CHECK(world.With<ProceduralMeshComponent>(plate, change));
    };
    edit([](ProceduralMeshComponent& mesh) noexcept {
        return mesh.SetCollisionEnabled(CollisionEnabled::PhysicsOnly);
    });
    CHECK(bench.Finds(ground, 0.0));
    edit([](ProceduralMeshComponent& mesh) noexcept {
        return mesh.SetCollisionEnabled(CollisionEnabled::QueryAndPhysics);
    });
    CHECK(bench.Finds(plate, 50.0));
    edit([](ProceduralMeshComponent& mesh) noexcept {
        return mesh.SetCollisionResponseToChannel(CollisionChannel::WorldStatic,
                                                  CollisionResponse::Overlap);
    });
    CHECK(bench.Finds(ground, 0.0));
    edit([](ProceduralMeshComponent& mesh) noexcept {
        return mesh.SetCollisionResponseToChannel(CollisionChannel::WorldStatic,
                                                  CollisionResponse::Block);
    });
    CHECK(bench.Finds(plate, 50.0));

    // 편집기에서 숨긴 Actor다.
    REQUIRE(world.With<Actor>(
        actor, [](Actor& value) noexcept { value.SetTemporarilyHiddenInEditor(true); }));
    CHECK(bench.Finds(ground, 0.0));
}

TEST(FoliageTools_SurfaceIgnoresVolumesAndGivenActors) {
    SurfaceBench bench;
    World& world = bench.Current();
    const ObjectHandle ground = bench.AddPlate(0.0);
    auto volume = world.SpawnActor<PhysicsVolume>();
    REQUIRE(volume);
    (void)bench.AddBox(Vec3d(0.0, 0.0, 50.0), Vec3d(20.0, 20.0, 20.0), volume.Value());
    CHECK(bench.Finds(ground, 0.0));

    const ObjectHandle actor = bench.AddActor();
    const ObjectHandle plate = bench.AddPlate(80.0, 0.0, 200.0, actor);
    CHECK(bench.Finds(plate, 80.0));
    FoliageSurfaceTracer tracer(world);
    FoliageSurfaceQuery query = SurfaceBench::Down(0.0, 0.0);
    query.ignoredActors = Span<const ObjectHandle>(&actor, 1);
    auto found = tracer.Trace(query);
    CHECK(found && found.Value() && found.Value()->surface.component == ground);
}

TEST(FoliageTools_SurfaceFilterChoosesKinds) {
    SurfaceBench bench;
    const ObjectHandle plate = bench.AddPlate(0.0);
    const ObjectHandle box = bench.AddBox(Vec3d(0.0, 0.0, 40.0), Vec3d(20.0, 20.0, 10.0));
    // 충돌 상자는 필터 없이 찾을 때만 나온다.
    const FoliageSurfaceFilter usual;
    const Optional<FoliageSurfaceHit> any = bench.Look(0.0, 0.0);
    CHECK(any && any->surface.component == box && any->kind == FoliageSurfaceKind::Other);
    CHECK(bench.Finds(plate, 0.0, 0.0, &usual));
    const FoliageSurfaceFilter terrain = Only(&FoliageSurfaceFilter::terrain);
    const FoliageSurfaceFilter meshes = Only(&FoliageSurfaceFilter::staticMeshes);
    CHECK(!bench.Look(0.0, 0.0, &terrain) && bench.Finds(plate, 0.0, 0.0, &meshes));

    // 놓은 나무는 foliage를 켰을 때만 받는다.
    const ObjectHandle cell = bench.AddTree(Vec3d(100.0, 0.0, 0.0), plate);
    const ObjectHandle tree = bench.rig.Part(cell, 0);
    const FoliageSurfaceFilter foliage = Only(&FoliageSurfaceFilter::foliage);
    CHECK(bench.Finds(plate, 0.0, 100.0, &usual) && bench.Finds(tree, 20.0, 100.0, &foliage));
    CHECK(!bench.Look(0.0, 0.0, &foliage));
}

// 0번 머티리얼이 반투명인 메시는 translucent를 켜야 받는다. 메시의 종류도 켜져 있어야 한다.
TEST(FoliageTools_SurfaceFilterSeesTranslucentMaterials) {
    PlantAssets plants(0x464f4c36ull);
    ObjectRegistry& registry = *plants.env.source;
    auto package = NewPackage(registry, registry.OwnerAccess(), asset_test::FixedId(GlassMaterial),
                              PackageKind::Cooked);
    REQUIRE(package && RegisterProceduralMeshTypes(plants.env.modules));
    const ObjectHandle glass = asset_test::Make<Material>(registry, GeneratedType<Material>::Id(),
                                                          package.Value().Handle(), "");
    REQUIRE(asset_test::WithBorrow<Material>(registry, glass,
                                             [](Material& value) noexcept {
                                                 value.traits.blendMode = BlendMode::Translucent;
                                                 return true;
                                             }) &&
            plants.cooked.Add(Move(package.Value()), GlassMaterial) && plants.cooked.Publish());
    const WorldSubsystemType physics = PhysicsWorldSubsystem::Type();
    FoliageWorldRig rig(plants, WorldKind::Editor, Span<const WorldSubsystemType>(&physics, 1));
    REQUIRE(rig.isReady);
    auto actor = rig.world->SpawnActor<Actor>();
    REQUIRE(actor);
    auto plate = rig.world->AddComponent<ProceduralMeshComponent>(actor.Value());
    REQUIRE(plate);
    const Vec3 corners[] = {Vec3(-50.0f, -50.0f, 0.0f), Vec3(50.0f, -50.0f, 0.0f),
                            Vec3(50.0f, 50.0f, 0.0f), Vec3(-50.0f, 50.0f, 0.0f)};
    constexpr uint32 Triangles[] = {0, 2, 1, 0, 3, 2};
    SoftObjectRef<MaterialBase> material(rig.allocator);
    REQUIRE(material.TryAssign(asset_test::FixedId(GlassMaterial), StringView()));
    REQUIRE(rig.world->With<ProceduralMeshComponent>(
        plate.Value(), [&](ProceduralMeshComponent& mesh) noexcept -> Result<void> {
            ProceduralMeshStreams streams;
            streams.positions = Span<const Vec3>(corners);
            auto made = mesh.CreateMeshSection(0, streams, Span<const uint32>(Triangles), true);
            return made ? mesh.SetMaterial(0, material) : Move(made);
        }));
    AssetRequest request;
    request.id = asset_test::FixedId(GlassMaterial);
    auto held = plants.cooked.manager->RequestAsset(request);
    REQUIRE(held && rig.Settle());

    const auto finds = [&](bool meshes, bool translucent) noexcept {
        FoliageSurfaceFilter filter;
        filter.staticMeshes = meshes;
        filter.translucent = translucent;
        FoliageSurfaceTracer tracer(*rig.world);
        FoliageSurfaceQuery query = SurfaceBench::Down(0.0, 0.0);
        query.filter = &filter;
        auto found = tracer.Trace(query);
        CHECK(found);
        return found && found.Value().HasValue();
    };
    CHECK(!finds(true, false) && finds(true, true) && !finds(false, true));
}

TEST(FoliageTools_SurfaceBaseIsTheSavedComponent) {
    SurfaceBench bench;
    World& world = bench.Current();
    const ObjectHandle plate = bench.AddPlate(30.0);
    const Optional<FoliageSurfaceHit> hit = bench.Look(10.0, 0.0);
    REQUIRE(hit);
    CHECK(hit->base.component == plate);
    CHECK(hit->base.worldTransform.translation == Vec3d(0.0, 0.0, 30.0));

    // 칸의 Level을 기준으로 적은 번호가 같은 컴포넌트로 풀린다.
    auto ref = MakeFoliageBaseRef(world, hit->base, world.PersistentLevel());
    REQUIRE(ref);
    auto entity = ref.Value().component.ToRef(FoliageAllocator());
    REQUIRE(entity);
    CHECK(world.Resolve(entity.Value(), world.PersistentLevel()) == plate);
    CHECK(MakeFoliageBaseRef(world, FoliageSurfaceBase{}, world.PersistentLevel()).Error() ==
          ErrorCode::InvalidArgument);

    // 저장하지 않는 Actor에는 바닥 없이 놓는다. 미리보기 Actor는 지나친다.
    SpawnParams transient;
    transient.transient = true;
    SpawnParams preview;
    preview.editorPreview = true;
    const ObjectHandle shown = bench.AddPlate(60.0, 0.0, 200.0, bench.AddActor(transient));
    (void)bench.AddPlate(80.0, 0.0, 200.0, bench.AddActor(preview));
    const Optional<FoliageSurfaceHit> found = bench.Look(10.0, 0.0);
    CHECK(found && found->surface.component == shown && found->base.component.IsNull());
}

// 식생 위에 놓으면 그 식생의 바닥과 그 식생이 기억하는 변환을 물려받는다.
TEST(FoliageTools_SurfaceOnFoliageInheritsItsBase) {
    SurfaceBench bench;
    const ObjectHandle plate = bench.AddPlate(0.0);
    const ObjectHandle cell = bench.AddTree(Vec3d(0.0, 0.0, 0.0), plate);
    const Optional<FoliageSurfaceHit> hit = bench.Look(0.0, 0.0);
    REQUIRE(hit);
    CHECK(hit->kind == FoliageSurfaceKind::Foliage && IsNear(hit->position.z, 20.0));
    CHECK(hit->surface == (FoliageSurfaceItem{bench.rig.Part(cell, 0), 0}));
    CHECK(hit->base.component == plate);
    CHECK(hit->base.worldTransform.translation == SurfaceBench::StoredBase);

    // 물려받을 바닥이 없는 식생은 지나간다.
    (void)bench.AddTree(Vec3d(100.0, 0.0, 0.0), {}, 1);
    CHECK(bench.Finds(plate, 0.0, 100.0));
}

// 다시 다루는 식생 자신만 빼고, 같은 종류의 다른 것에는 맞는다.
TEST(FoliageTools_SurfaceSkipsOnlyTheInstanceItself) {
    SurfaceBench bench;
    const ObjectHandle plate = bench.AddPlate(0.0);
    const ObjectHandle firstCell = bench.AddTree(Vec3d(0.0, 0.0, 0.0), plate);
    const ObjectHandle secondCell = bench.AddTree(Vec3d(0.0, 0.0, 40.0), plate, 1);
    const ObjectHandle first = bench.rig.Part(firstCell, 0);
    const ObjectHandle second = bench.rig.Part(secondCell, 0);
    FoliageSurfaceTracer tracer(bench.Current());
    FoliageSurfaceQuery query = SurfaceBench::Down(0.0, 0.0);
    query.self = FoliageInstanceKey{secondCell, 0, 1};
    auto found = tracer.Trace(query);
    CHECK(found && found.Value() && found.Value()->surface.component == first);
    query.self = FoliageInstanceKey{firstCell, 0, 1};
    found = tracer.Trace(query);
    CHECK(found && found.Value() && found.Value()->surface.component == second);
    // 번호가 다르면 다른 식생이다.
    query.self = FoliageInstanceKey{secondCell, 0, 2};
    found = tracer.Trace(query);
    CHECK(found && found.Value() && found.Value()->surface.component == second);
}

TEST(FoliageTools_SurfaceVisitorSkipsAndStops) {
    SurfaceBench bench;
    (void)bench.AddPlate(0.0);
    (void)bench.AddPlate(20.0);
    (void)bench.AddPlate(40.0);
    FoliageSurfaceTracer tracer(bench.Current());
    const FoliageSurfaceVerdict second[] = {FoliageSurfaceVerdict::Skip,
                                            FoliageSurfaceVerdict::Accept};
    ScriptedVisitor skips{Span<const FoliageSurfaceVerdict>(second)};
    // 판은 삼각형 둘이다. 둘이 만나는 대각선에서는 같은 판이 두 번 맞는다.
    auto found = tracer.Trace(SurfaceBench::Down(10.0, 0.0), &skips);
    CHECK(found && found.Value() && IsNear(found.Value()->position.z, 20.0));
    CHECK(skips.count == 2 && IsNear(skips.heights[0], 40.0));

    const FoliageSurfaceVerdict none[] = {FoliageSurfaceVerdict::Skip, FoliageSurfaceVerdict::Stop};
    ScriptedVisitor stops{Span<const FoliageSurfaceVerdict>(none)};
    found = tracer.Trace(SurfaceBench::Down(10.0, 0.0), &stops);
    CHECK(found && !found.Value() && stops.count == 2);
}

// 평평한 판과 비탈의 경계에서는 둘 사이의 법선이고, 같은 자리는 늘 같은 답이다.
TEST(FoliageTools_SurfaceAverageNormalMixesNeighbors) {
    SurfaceBench bench;
    const ObjectHandle flat = bench.AddPlate(0.0, -100.0, 100.0);
    (void)bench.AddPlate(100.0, 100.0, 100.0, {}, 1.0f);
    FoliageSurfaceTracer tracer(bench.Current());
    const FoliageSurfaceQuery query = SurfaceBench::Down(-1.0, 0.0);
    auto hit = tracer.Trace(query);
    REQUIRE(hit && hit.Value() && hit.Value()->surface.component == flat);

    FoliageNormalSampling sampling;
    sampling.radius = 40.0;
    sampling.sampleCount = 32;
    auto single = tracer.AverageNormal(query, *hit.Value(), sampling);
    REQUIRE(single);
    CHECK(IsNear(single.Value().z, 1.0));

    sampling.singleComponent = false;
    auto mixed = tracer.AverageNormal(query, *hit.Value(), sampling);
    REQUIRE(mixed);
    // 비탈의 법선은 (−0.707, 0, 0.707)이다.
    CHECK(mixed.Value().x < -0.1 && mixed.Value().x > -0.65);
    CHECK(IsNear(mixed.Value().Length(), 1.0));
    FoliageSurfaceTracer again(bench.Current());
    auto repeated = again.AverageNormal(query, *hit.Value(), sampling);
    CHECK(repeated && repeated.Value() == mixed.Value());
}

// 비탈에서 짧은 광선은 둘레가 모두 빗나간다. 늘리면 맞는다.
TEST(FoliageTools_SurfaceAverageNormalExtendsShortSegments) {
    SurfaceBench bench;
    (void)bench.AddPlate(-60.0, 0.0, 100.0, {}, 1.0f);
    // 가운데에만 있는 평평한 판이라, 둘레가 빗나가면 법선이 위를 본다.
    const ObjectHandle cap = bench.AddPlate(1.0, 0.0, 1.0);
    FoliageSurfaceTracer tracer(bench.Current());
    FoliageSurfaceQuery query;
    query.segment.start = Vec3d(0.0, 0.0, 2.0);
    query.segment.end = Vec3d(0.0, 0.0, 0.5);
    auto hit = tracer.Trace(query);
    REQUIRE(hit && hit.Value() && hit.Value()->surface.component == cap);
    FoliageNormalSampling sampling;
    sampling.radius = 40.0;
    sampling.sampleCount = 16;
    sampling.singleComponent = false;
    auto shortened = tracer.AverageNormal(query, *hit.Value(), sampling);
    sampling.extension = 80.0;
    auto extended = tracer.AverageNormal(query, *hit.Value(), sampling);
    REQUIRE(shortened && extended);
    CHECK(IsNear(shortened.Value().z, 1.0) && extended.Value().z < 0.9);
}

} // namespace rocks::test::foliage_surface_tracer_tests_file
#endif
