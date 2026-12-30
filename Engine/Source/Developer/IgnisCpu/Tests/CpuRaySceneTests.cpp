// CPU 광선 질의 시험(Docs/Design/Ignis 14.10.11·14.10.13절): 같은 식의 전수 교차와 hit의 bit가
// 같은지, 겹친 평면의 순서, filter가 불리는지, 납작한 인스턴스, 스레드 수와 무관한지, 메모리 상한과
// 취소를 본다.
#include "../../IgnisCore/Tests/BakeTraceTestScene.h"
#include "../Private/CpuRayScene.h"
#include "BakePlueckerQuery.h"

#include <Core/Math/RandomStream.h>
#include <Core/Memory/SystemAllocator.h>
#include <IgnisCore/Backend/BakeMemoryBudget.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>

namespace rocks::ignis::test::cpu_ray_scene_tests_file {

namespace {

constexpr uint64 PlentyOfMemory = uint64{1} << 30;
constexpr uint64 TestSeed = 0x51a7u;
constexpr uint32 WorkerCount = 3;
constexpr float SceneExtent = 100.0f;

bool SameHit(const BakeRayHit& a, const BakeRayHit& b) noexcept {
    return a.instance == b.instance && a.triangle == b.triangle && a.weightB == b.weightB &&
           a.weightC == b.weightC && a.distance == b.distance &&
           a.transmittance == b.transmittance && a.emission == b.emission &&
           a.isOverflow == b.isOverflow;
}

bool SameShadow(const BakeShadow& a, const BakeShadow& b) noexcept {
    return a.transmittance == b.transmittance && a.isOverflow == b.isOverflow;
}

Vec3 RandomPoint(RandomStream& random, float extent) noexcept {
    const float x = random.NextFloatInRange(-extent, extent);
    const float y = random.NextFloatInRange(-extent, extent);
    const float z = random.NextFloatInRange(-extent, extent);
    return Vec3(x, y, z);
}

BakeRay RandomRay(RandomStream& random) noexcept {
    constexpr float ShortestRay = 10.0f;
    constexpr float LongestRay = 600.0f;
    BakeRay ray;
    ray.origin = RandomPoint(random, SceneExtent * 1.5f);
    ray.direction = RandomPoint(random, 1.0f).NormalizedOr(Vec3::UnitX());
    ray.maxDistance = random.NextFloatInRange(ShortestRay, LongestRay);
    return ray;
}

// 삼각형 묶음 메시를 더하고 메시 번호를 돌려준다. spread는 꼭짓점이 삼각형 가운데서 벗어나는
// 정도다.
uint32 AddSoup(BakeScene& scene, Allocator& allocator, RandomStream& random, uint32 triangles,
               float spread) noexcept {
    const uint32 index = static_cast<uint32>(scene.meshes.Size());
    auto added = scene.meshes.TryEmplaceBack(allocator);
    CHECK(static_cast<bool>(added));
    BakeMesh& mesh = *added.Value();
    for (uint32 triangle = 0; triangle < triangles; ++triangle) {
        const Vec3 center = RandomPoint(random, SceneExtent * 0.3f);
        for (uint32 corner = 0; corner < 3; ++corner) {
            const uint32 vertex = static_cast<uint32>(mesh.positions.Size());
            CHECK(static_cast<bool>(
                mesh.positions.TryPushBack(center + RandomPoint(random, spread))));
            CHECK(static_cast<bool>(mesh.normals.TryPushBack(Vec3::UnitZ())));
            CHECK(static_cast<bool>(mesh.tangents.TryPushBack(Vec4(1.0f, 0.0f, 0.0f, 1.0f))));
            CHECK(static_cast<bool>(mesh.uv0.TryPushBack(Vec2())));
            CHECK(static_cast<bool>(mesh.indices.TryPushBack(vertex)));
        }
    }

    CHECK(static_cast<bool>(mesh.sections.TryPushBack(BakeMeshSection{0, triangles})));
    return index;
}

void AddInstance(BakeScene& scene, uint32 mesh, const BakeTransform& transform,
                 uint32 material) noexcept {
    BakeInstance instance;
    instance.key.low = scene.instances.Size() + 1;
    instance.mesh = mesh;
    instance.firstMaterial = static_cast<uint32>(scene.instanceMaterials.Size());
    instance.flags = BakeTraceTestScene::DefaultFlags;
    instance.localToWorld = transform;
    const Vec3d x(transform.axisX);
    if (Dot(x, Cross(Vec3d(transform.axisY), Vec3d(transform.axisZ))) < 0.0) {
        instance.flags |= BakeInstanceFlagBit(BakeInstanceFlags::NegativeDeterminant);
    }

    CHECK(static_cast<bool>(scene.instances.TryPushBack(instance)));
    CHECK(static_cast<bool>(scene.instanceMaterials.TryPushBack(material)));
}

// 돌리고 축마다 다르게 늘리고 절반은 뒤집은 변환이다.
BakeTransform RandomTransform(RandomStream& random) noexcept {
    constexpr float SmallestScale = 0.3f;
    constexpr float LargestScale = 2.0f;
    const Vec3 x = RandomPoint(random, 1.0f).NormalizedOr(Vec3::UnitX());
    const Vec3 y = Cross(RandomPoint(random, 1.0f), x).NormalizedOr(Vec3::UnitY());
    const float side = random.NextFloat01() < 0.5f ? -1.0f : 1.0f;
    BakeTransform out;
    out.axisX = x * random.NextFloatInRange(SmallestScale, LargestScale);
    out.axisY = y * random.NextFloatInRange(SmallestScale, LargestScale);
    out.axisZ = Cross(x, y) * (side * random.NextFloatInRange(SmallestScale, LargestScale));
    out.translation = RandomPoint(random, SceneExtent);
    return out;
}

// 스레드와 메모리 상한을 갖춘 Embree 장면이다. budget_이 rays보다 오래 살도록 묶는다.
class RayRig {
public:
    RayRig(Allocator& allocator, uint64 limitBytes) noexcept
        : allocator_(allocator), scheduler_(allocator), budget_(limitBytes) {
        WorkerSchedulerConfig config;
        config.workerCount = WorkerCount;
        CHECK(static_cast<bool>(scheduler_.Start(config)));
    }

    Result<CpuRayScene> Make(const BakeTraceScene& trace, uint32 maxHelpers = WorkerCount,
                             const CancelToken& cancel = {}) noexcept {
        const CpuBackendOptions options{
            .scheduler = &scheduler_, .budget = &budget_, .maxHelpers = maxHelpers};
        return CpuRayScene::TryMake(trace, options, cancel, allocator_);
    }

    const BakeMemoryBudget& Budget() const noexcept {
        return budget_;
    }

private:
    Allocator& allocator_;
    WorkerScheduler scheduler_;
    BakeMemoryBudget budget_;
};

BakeRay DownRay(float x, float y) noexcept {
    BakeRay ray;
    ray.origin = Vec3(x, y, 50.0f);
    ray.direction = -Vec3::UnitZ();
    ray.maxDistance = 1000.0f;
    return ray;
}

} // namespace

// 무작위 장면에서 hit과 그림자가 전수 교차와 bit까지 같다.
TEST(CpuRayScene_MatchesExhaustiveQuery) {
    constexpr uint32 MeshCount = 12;
    constexpr uint32 InstancesPerMesh = 2;
    constexpr uint32 TrianglesPerMesh = 24;
    constexpr uint32 RayCount = 1500;
    constexpr uint32 EnoughHits = RayCount / 5;
    constexpr float TriangleSpread = 25.0f;
    SystemAllocator allocator;
    BakeTraceTestScene builder(allocator);
    BakeTestMaterial opaque;
    BakeTestMaterial twoSided;
    twoSided.twoSided = true;
    BakeTestMaterial hole;
    hole.blendMode = BakeBlendMode::Masked;
    hole.opacity = 0.0f;
    BakeTestMaterial glass;
    glass.blendMode = BakeBlendMode::Translucent;
    glass.transmission = Vec3(0.9f, 0.5f, 0.7f);
    glass.emissive = Vec3(0.25f, 0.5f, 0.125f);
    const uint32 materials[] = {builder.AddMaterial(opaque), builder.AddMaterial(twoSided),
                                builder.AddMaterial(hole), builder.AddMaterial(glass)};
    constexpr uint32 MaterialCount = 4;
    RandomStream random(TestSeed);
    BakeScene& scene = builder.Scene();
    for (uint32 mesh = 0; mesh < MeshCount; ++mesh) {
        const uint32 index = AddSoup(scene, allocator, random, TrianglesPerMesh, TriangleSpread);
        for (uint32 copy = 0; copy < InstancesPerMesh; ++copy) {
            AddInstance(scene, index, RandomTransform(random),
                        materials[(mesh + copy) % MaterialCount]);
        }
    }

    REQUIRE(builder.IsReady());
    auto trace = BakeTraceScene::TryMake(scene, allocator);
    REQUIRE(trace);
    const BakePlueckerQuery expected(trace.Value(), allocator);
    REQUIRE(expected.IsReady());
    RayRig rig(allocator, PlentyOfMemory);
    auto rays = rig.Make(trace.Value());
    REQUIRE(rays);
    uint32 hits = 0;
    uint32 layers = 0;
    uint32 blocked = 0;
    uint32 occluded = 0;
    for (uint32 index = 0; index < RayCount; ++index) {
        const BakeRay ray = RandomRay(random);
        const BakeRayHit hit = rays.Value().TraceClosest(ray);
        CHECK(SameHit(hit, expected.TraceClosest(ray)));
        hits += hit.IsHit() ? 1 : 0;
        layers += hit.transmittance.x < 1.0f ? 1 : 0;
        const BakeRayKind kinds[] = {BakeRayKind::DirectShadow, BakeRayKind::Indirect};
        for (const BakeRayKind kind : kinds) {
            const BakeShadow shadow = rays.Value().TraceShadow(ray, kind);
            CHECK(SameShadow(shadow, expected.TraceShadow(ray, kind)));
            blocked += shadow.transmittance.x == 0.0f ? 1 : 0;
        }

        BakeRay occluderRay = ray;
        occluderRay.isFromLight = index % 2 != 0;
        const float occluder = rays.Value().TraceOccluder(occluderRay);
        CHECK(occluder == expected.TraceOccluder(occluderRay));
        occluded += occluder >= 0.0f ? 1 : 0;
    }

    CHECK(hits > EnoughHits);
    CHECK(layers > EnoughHits / 4);
    CHECK(blocked > EnoughHits);
    CHECK(occluded > 0);
}

// 같은 자리에 겹친 면은 (인스턴스, 삼각형) 번호가 작은 쪽이 이기고, 뚫린 면은 filter가 지나보낸다.
TEST(CpuRayScene_CoplanarSurfacesUseLowestIndex) {
    SystemAllocator allocator;
    BakeTraceTestScene builder(allocator);
    BakeTestMaterial hole;
    hole.blendMode = BakeBlendMode::Masked;
    hole.opacity = 0.0f;
    const uint32 holed = builder.AddMaterial(hole);
    const uint32 opaque = builder.AddMaterial({});
    const Vec3 u = Vec3::UnitX() * 40.0f;
    const Vec3 v = Vec3::UnitY() * 40.0f;
    (void)builder.AddQuad(Vec3(), u, v, holed);
    for (uint32 copy = 0; copy < 8; ++copy) {
        const uint32 quad = builder.AddQuad(Vec3(), u, v, opaque);
        // 삼각형 둘을 한 번 더 넣어 메시 안에서도 겹치게 한다.
        BakeMesh& mesh = builder.Scene().meshes[quad];
        const uint32 again[] = {0, 2, 1, 0, 3, 2};
        REQUIRE(mesh.indices.TryAppend(Span<const uint32>(again, 6)));
        mesh.sections[0].triangleCount = 4;
    }

    REQUIRE(builder.IsReady());
    auto trace = BakeTraceScene::TryMake(builder.Scene(), allocator);
    REQUIRE(trace);
    RayRig rig(allocator, PlentyOfMemory);
    auto rays = rig.Make(trace.Value());
    REQUIRE(rays);
    // 대각선의 양쪽이다.
    const BakeRayHit upper = rays.Value().TraceClosest(DownRay(-10.0f, 20.0f));
    CHECK(upper.instance == 1);
    CHECK(upper.triangle == 1);
    CHECK(upper.distance == 50.0f);
    const BakeRayHit lower = rays.Value().TraceClosest(DownRay(20.0f, -10.0f));
    CHECK(lower.instance == 1);
    CHECK(lower.triangle == 0);
}

// 원점에서 멀고 크기가 다른 인스턴스 둘이 같은 평면에 있어도 둘을 모두 본다. 거리의 bit가
// 인스턴스마다 다르고 상자가 납작하므로, 먼저 닿은 면의 거리에서 바로 자르면 순회 순서에 따라 다른
// 쪽을 놓친다.
TEST(CpuRayScene_CoplanarInstancesFarFromOrigin) {
    constexpr uint32 RayCount = 3000;
    constexpr float Distance = 1.0e4f;
    constexpr float Scale = 1.3f;
    constexpr float HalfSize = 40.0f;
    SystemAllocator allocator;
    BakeTestMaterial glass;
    glass.blendMode = BakeBlendMode::Translucent;
    glass.transmission = Vec3(0.5f, 0.25f, 0.75f);
    const bool orders[] = {false, true};
    for (const bool isGlassFirst : orders) {
        BakeTraceTestScene builder(allocator);
        const uint32 wall = builder.AddMaterial({});
        const uint32 decal = builder.AddMaterial(glass);
        const uint32 materials[] = {isGlassFirst ? decal : wall, isGlassFirst ? wall : decal, wall};
        BakeScene& scene = builder.Scene();
        for (uint32 quad = 0; quad < 3; ++quad) {
            const uint32 index = builder.AddQuad(Vec3(), Vec3::UnitX() * HalfSize,
                                                 Vec3::UnitY() * HalfSize, materials[quad]);
            // 가운데 인스턴스만 크기가 다르다. 셋 모두 z = 3.7 평면이다.
            const float scale = quad == 1 ? Scale : 1.0f;
            BakeTransform& transform = scene.instances[index].localToWorld;
            transform.axisX = Vec3::UnitX() * scale;
            transform.axisY = Vec3::UnitY() * scale;
            transform.axisZ = Vec3::UnitZ() * scale;
            transform.translation =
                Vec3(Distance + 3.0f * static_cast<float>(quad), -Distance, 3.7f);
        }

        REQUIRE(builder.IsReady());
        auto trace = BakeTraceScene::TryMake(scene, allocator);
        REQUIRE(trace);
        const BakePlueckerQuery expected(trace.Value(), allocator);
        REQUIRE(expected.IsReady());
        RayRig rig(allocator, PlentyOfMemory);
        auto rays = rig.Make(trace.Value());
        REQUIRE(rays);
        RandomStream random(TestSeed);
        uint32 layered = 0;
        for (uint32 index = 0; index < RayCount; ++index) {
            BakeRay ray;
            ray.origin = Vec3(Distance, -Distance, 3.7f) + RandomPoint(random, HalfSize);
            ray.direction = RandomPoint(random, 1.0f).NormalizedOr(Vec3::UnitZ());
            ray.maxDistance = 1000.0f;
            const BakeRayHit hit = rays.Value().TraceClosest(ray);
            CHECK(SameHit(hit, expected.TraceClosest(ray)));
            layered += hit.transmittance.x < 1.0f ? 1 : 0;
        }

        CHECK(layered > RayCount / 20);
    }
}

// 그림자를 만들지 않는 인스턴스는 넣지 않고, 넣을 것이 없는 장면도 질의할 수 있다.
TEST(CpuRayScene_SkipsInstancesWithoutShadow) {
    SystemAllocator allocator;
    BakeTraceTestScene builder(allocator);
    const uint32 opaque = builder.AddMaterial({});
    (void)builder.AddQuad(Vec3(), Vec3::UnitX() * 40.0f, Vec3::UnitY() * 40.0f, opaque, 0);
    REQUIRE(builder.IsReady());
    auto trace = BakeTraceScene::TryMake(builder.Scene(), allocator);
    REQUIRE(trace);
    RayRig rig(allocator, PlentyOfMemory);
    auto rays = rig.Make(trace.Value());
    REQUIRE(rays);
    CHECK(!rays.Value().TraceClosest(DownRay(0.0f, 0.0f)).IsHit());
    const BakeShadow shadow =
        rays.Value().TraceShadow(DownRay(0.0f, 0.0f), BakeRayKind::DirectShadow);
    CHECK((shadow.transmittance == Vec3(1.0f, 1.0f, 1.0f)));
}

// 한 축이 0이거나 거의 납작한 인스턴스도 역행렬 없이 맞힌다.
TEST(CpuRayScene_HitsFlatInstances) {
    SystemAllocator allocator;
    BakeTraceTestScene builder(allocator);
    BakeTestMaterial material;
    material.twoSided = true;
    const uint32 surface = builder.AddMaterial(material);
    const Vec3 u = Vec3::UnitX() * 40.0f;
    const Vec3 v = Vec3::UnitY() * 40.0f;
    const uint32 zero = builder.AddQuad(Vec3(), u, v, surface);
    const uint32 thin = builder.AddQuad(Vec3(), u, v, surface);
    const uint32 sheared = builder.AddQuad(Vec3(), u, v, surface);
    REQUIRE(builder.IsReady());
    BakeScene& scene = builder.Scene();
    // 인스턴스마다 200 cm 옆이고 높이는 10 cm씩 다르다.
    constexpr float Spacing = 200.0f;
    constexpr float Step = 10.0f;
    const uint32 quads[] = {zero, thin, sheared};
    for (const uint32 quad : quads) {
        scene.instances[quad].localToWorld.translation = Vec3(Spacing * quad, 0.0f, Step * quad);
    }

    scene.instances[zero].localToWorld.axisZ = Vec3();
    scene.instances[thin].localToWorld.axisZ = Vec3(0.0f, 0.0f, 1.0e-30f);
    scene.instances[sheared].localToWorld.axisZ = Vec3(1.0f, 0.0f, 1.0e-4f);
    auto trace = BakeTraceScene::TryMake(scene, allocator);
    REQUIRE(trace);
    RayRig rig(allocator, PlentyOfMemory);
    auto rays = rig.Make(trace.Value());
    REQUIRE(rays);
    for (const uint32 quad : quads) {
        const BakeRayHit hit = rays.Value().TraceClosest(DownRay(Spacing * quad + 5.0f, 12.0f));
        CHECK(hit.instance == quad);
        CHECK(math::Abs(hit.distance - (50.0f - Step * quad)) <= 1.0e-3f);
    }
}

// 비스듬한 삼각형이 많이 겹쳐도 helper 수가 결과를 바꾸지 않는다. 상자 거르기의 반올림에 따라
// 후보가 갈릴 수 있는 장면이라, BVH 모양이 달라지면 여기서 드러난다.
TEST(CpuRayScene_ThreadCountKeepsHits) {
    constexpr uint32 MeshCount = 16;
    constexpr uint32 TrianglesPerMesh = 300;
    constexpr uint32 RayCount = 2000;
    constexpr float LargeSpread = 80.0f;
    SystemAllocator allocator;
    BakeTraceTestScene builder(allocator);
    const uint32 opaque = builder.AddMaterial({});
    RandomStream random(TestSeed);
    for (uint32 mesh = 0; mesh < MeshCount; ++mesh) {
        const uint32 index =
            AddSoup(builder.Scene(), allocator, random, TrianglesPerMesh, LargeSpread);
        AddInstance(builder.Scene(), index, RandomTransform(random), opaque);
    }

    REQUIRE(builder.IsReady());
    auto trace = BakeTraceScene::TryMake(builder.Scene(), allocator);
    REQUIRE(trace);
    RayRig rig(allocator, PlentyOfMemory);
    auto alone = rig.Make(trace.Value(), 0);
    auto together = rig.Make(trace.Value(), WorkerCount);
    REQUIRE(alone);
    REQUIRE(together);
    uint32 hits = 0;
    for (uint32 index = 0; index < RayCount; ++index) {
        const BakeRay ray = RandomRay(random);
        const BakeRayHit hit = alone.Value().TraceClosest(ray);
        CHECK(SameHit(hit, together.Value().TraceClosest(ray)));
        hits += hit.IsHit() ? 1 : 0;
    }

    CHECK(hits > RayCount / 2);
}

// 상한을 넘으면 OutOfMemory이고, 어느 쪽이든 놓은 뒤에는 센 메모리가 0이다.
TEST(CpuRayScene_MemoryLimitIsError) {
    constexpr uint32 ManyTriangles = 20000;
    constexpr uint64 SmallLimit = 256 * 1024;
    constexpr float TriangleSpread = 5.0f;
    SystemAllocator allocator;
    BakeTraceTestScene builder(allocator);
    const uint32 opaque = builder.AddMaterial({});
    RandomStream random(TestSeed);
    const uint32 mesh = AddSoup(builder.Scene(), allocator, random, ManyTriangles, TriangleSpread);
    AddInstance(builder.Scene(), mesh, BakeTransform{}, opaque);
    REQUIRE(builder.IsReady());
    auto trace = BakeTraceScene::TryMake(builder.Scene(), allocator);
    REQUIRE(trace);

    RayRig small(allocator, SmallLimit);
    CHECK(small.Make(trace.Value()).Error() == ErrorCode::OutOfMemory);
    CHECK(small.Budget().WasRefused());
    CHECK(small.Budget().RefusedRequestBytes() > 0);
    CHECK(small.Budget().UsedBytes() == 0);

    RayRig large(allocator, PlentyOfMemory);
    {
        auto rays = large.Make(trace.Value());
        REQUIRE(rays);
        CHECK(large.Budget().UsedBytes() > ManyTriangles * sizeof(Vec3));
    }

    CHECK(large.Budget().UsedBytes() == 0);
    CHECK(!large.Budget().WasRefused());
}

// 상한이 어느 단계에서 걸리든(버퍼, 메시 BVH, 인스턴스, 최상위 BVH) 오류이고 샌 메모리가 없다.
TEST(CpuRayScene_MemoryLimitAtEveryStage) {
    constexpr uint32 Steps = 40;
    constexpr uint32 TrianglesPerMesh = 600;
    constexpr uint32 MeshCount = 3;
    constexpr uint32 InstanceCount = 60;
    constexpr float TriangleSpread = 5.0f;
    SystemAllocator allocator;
    BakeTraceTestScene builder(allocator);
    const uint32 opaque = builder.AddMaterial({});
    RandomStream random(TestSeed);
    uint32 meshes[MeshCount];
    for (uint32& mesh : meshes) {
        mesh = AddSoup(builder.Scene(), allocator, random, TrianglesPerMesh, TriangleSpread);
    }

    for (uint32 instance = 0; instance < InstanceCount; ++instance) {
        AddInstance(builder.Scene(), meshes[instance % MeshCount], RandomTransform(random), opaque);
    }

    REQUIRE(builder.IsReady());
    auto trace = BakeTraceScene::TryMake(builder.Scene(), allocator);
    REQUIRE(trace);
    RayRig roomy(allocator, PlentyOfMemory);
    REQUIRE(roomy.Make(trace.Value(), 0));
    const uint64 peak = roomy.Budget().PeakBytes();
    uint32 refusals = 0;
    for (uint32 step = 1; step < Steps; ++step) {
        RayRig limited(allocator, peak * step / Steps);
        const ErrorCode error = limited.Make(trace.Value(), 0).Error();
        CHECK((error == ErrorCode::OutOfMemory) == limited.Budget().WasRefused());
        CHECK((error == ErrorCode::OutOfMemory || error == ErrorCode::None));
        CHECK(limited.Budget().UsedBytes() == 0);
        refusals += error == ErrorCode::OutOfMemory ? 1 : 0;
    }

    CHECK(refusals > Steps / 2);
}

TEST(CpuRayScene_CancelIsError) {
    SystemAllocator allocator;
    BakeTraceTestScene builder(allocator);
    builder.AddRoom(Vec3(), SceneExtent, builder.AddMaterial({}));
    REQUIRE(builder.IsReady());
    auto trace = BakeTraceScene::TryMake(builder.Scene(), allocator);
    REQUIRE(trace);
    auto cancel = CancelSource::Create(allocator);
    REQUIRE(cancel);
    cancel.Value().Cancel();
    RayRig rig(allocator, PlentyOfMemory);
    CHECK(rig.Make(trace.Value(), WorkerCount, cancel.Value().Token()).Error() ==
          ErrorCode::Cancelled);
    CHECK(rig.Budget().UsedBytes() == 0);
}

} // namespace rocks::ignis::test::cpu_ray_scene_tests_file
