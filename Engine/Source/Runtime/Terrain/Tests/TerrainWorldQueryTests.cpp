// 지형 World 질의 시험이다(Docs/Design/Terrain 2.7절 TN2c2b·12.1절 "등록·질의" — 에디터 데이터
// 빌드): frame(주인·주인 없으면 첫 region·sectionBase 되돌림·주인 해제 뒤 칸 빠짐), 로컬·world
// 높이·법선·ray(pitch·yaw·roll·비균일 scale, 단위가 아닌 기울인 ray), 구멍 칸 170 경계, 편집 소스
// 없는 component 빠짐 Warning, 칸 테이블·편집 소스 바뀜 뒤 다시 만들기, World API 밖 파괴 정리,
// NotifyMergedDataChanged 높이·구멍·오류·component With 안 알림·빠졌던 component 되돌림, 0 scale
// Warning, component With 안 질의, 칠 weight 보간·없는 layer 0·밖은 비움, 없는 지형은 비움.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Transform.h>
#include <Core/Move.h>
#include <Platform/Fatal.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Actors/TerrainRegion.generated.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <Terrain/Layers/TerrainHoleWeight.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <Terrain/TerrainHeightCodec.h>
#include <Terrain/TerrainSizing.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainMergeKind.h>
#include <Terrain/World/TerrainWorldRayHit.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TestSupport/Test.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

#include "TerrainWorldTestSupport.h"

namespace rocks::test::terrain_world_query_tests_file {

namespace {

constexpr int32 TerrainQueryQuads = TerrainSizing::DefaultComponentSizeQuads;
constexpr int32 TerrainQuerySide = TerrainQueryQuads + 1;
constexpr uint64 TerrainQueryGuidHigh = 0x7465727261696e71ull;
constexpr uint64 TerrainQueryGrassHigh = 0x6772617373717279ull;
constexpr uint64 TerrainQueryGrassLow = 0x0fedcba987654321ull;
constexpr double TerrainQueryTolerance = 1e-7;
constexpr double TerrainQueryStep = 1.0 / 60.0;
// 시험 지형 높이 평면이다: 로컬 높이(cm) = x · SlopeX + y · SlopeY(x·y는 지형 정점 좌표). 값이
// 1/128 cm 배수라 16 bit 부호화가 정확하다.
constexpr double TerrainQuerySlopeX = 1.0;
constexpr double TerrainQuerySlopeY = 2.0;
constexpr double TerrainQueryRayHeight = 100000.0;
constexpr double TerrainQueryFarDistance = 1.0e7;
// 올린 정점 높이다(로컬 높이 범위 ±256 cm 안 — 16 bit 부호화가 자르지 않는다).
constexpr float TerrainQueryRaisedHeight = 200.0f;
constexpr float TerrainQueryEditedHeight = 150.0f;
// 기울인 ray가 출발하는 표면 위 로컬 높이 차이(cm)와, 단위가 아닌 방향의 배율이다(맞는 t = 1 /
// 배율).
constexpr double TerrainQueryRayLift = 400.0;
constexpr double TerrainQueryRayDirectionScale = 0.5;
// 칠 weight byte 최대값과 비교 허용 오차다.
constexpr double TerrainQueryWeightByteMax = 255.0;
constexpr double TerrainQueryWeightTolerance = 1e-6;
// 주인 없는 region 시험의 Actor scale·root 위치와 world 질의 점이다.
constexpr double TerrainQueryRegionScale = 100.0;
constexpr double TerrainQueryRegionRoot = TerrainQueryQuads * TerrainQueryRegionScale;
constexpr double TerrainQueryRegionProbe = 70.0;
constexpr double TerrainQueryOwnerLift = 500.0;
// TerrainMergeKind 마커 밖 값이다.
constexpr uint8 TerrainQueryUnknownMergeBit = 8;

constexpr Guid TerrainQueryGuid(uint64 low) noexcept {
    return Guid{TerrainQueryGuidHigh, low};
}

constexpr AssetId TerrainQueryGrassLayer() noexcept {
    return AssetId{Guid{TerrainQueryGrassHigh, TerrainQueryGrassLow}};
}

bool TerrainQueryNear(double left, double right) noexcept {
    return math::Abs(left - right) <= TerrainQueryTolerance * math::Max(1.0, math::Abs(right));
}

bool TerrainQueryNearVector(const Vec3d& left, const Vec3d& right) noexcept {
    return TerrainQueryNear(left.x, right.x) && TerrainQueryNear(left.y, right.y) &&
           TerrainQueryNear(left.z, right.z);
}

double TerrainQueryPlane(double x, double y) noexcept {
    return x * TerrainQuerySlopeX + y * TerrainQuerySlopeY;
}

// sectionBase의 component 편집 소스다: 병합 높이는 높이 평면, 칠 layer 없음. 할당 실패는 시험을
// 이어갈 수 없어 Fatal이다.
TerrainComponentEditData TerrainQueryEditData(IntVec2 sectionBase) noexcept {
    auto created = TerrainComponentEditData::TryCreate(TerrainQueryQuads);
    if (!created) {
        platform::Fatal("Terrain query test edit data could not be created");
    }

    TerrainComponentEditData data = Move(created.Value());
    for (int32 y = 0; y < TerrainQuerySide; ++y) {
        for (int32 x = 0; x < TerrainQuerySide; ++x) {
            data.merged.heights[static_cast<usize>(y * TerrainQuerySide + x)] =
                TerrainHeightCodec::FromLocalHeight(
                    static_cast<float>(TerrainQueryPlane(sectionBase.x + x, sectionBase.y + y)));
        }
    }

    return data;
}

// component에 병합 weight 평면 하나를 더한다(값은 모두 0 — 시험이 정점을 고친다).
TerrainMergedWeights& TerrainQueryAddWeights(TerrainComponentEditData& data,
                                             const AssetId& layerInfo) noexcept {
    TerrainMergedWeights weights;
    weights.layerInfo = layerInfo;
    if (!weights.weights.TryResize(static_cast<usize>(TerrainQuerySide) * TerrainQuerySide) ||
        !data.merged.weights.TryPushBack(Move(weights))) {
        platform::Fatal("Terrain query test weights could not be added");
    }

    return data.merged.weights[data.merged.weights.Size() - 1];
}

usize TerrainQueryVertex(int32 x, int32 y) noexcept {
    return static_cast<usize>(y * TerrainQuerySide + x);
}

// 지형 Actor(T)를 지연 spawn해 GUID·sectionBase·root를 정하고 bases마다 component(편집 소스 —
// 병합 높이는 높이 평면)를 더한 뒤 FinishSpawning한다. component handle은 components에 담는다.
template <class T>
Result<ObjectHandle> TerrainQuerySpawn(World& world, const Guid& guid, IntVec2 sectionBase,
                                       const Transform& root, Span<const IntVec2> bases,
                                       Array<ObjectHandle>* components = nullptr) noexcept {
    using SpawnResult = Result<ObjectHandle>;
    auto spawned = world.SpawnActorDeferred<T>();
    if (!spawned) {
        return SpawnResult::Failure(spawned.Error());
    }

    const ObjectHandle actor = spawned.Value();
    auto rootHandle = world.With<TerrainProxy>(actor, [&](TerrainProxy& proxy) noexcept {
        proxy.terrainGuid = guid;
        proxy.sectionBase = sectionBase;
        proxy.componentSizeQuads = TerrainQueryQuads;
        proxy.subsectionSizeQuads = TerrainQueryQuads;
        proxy.numSubsections = 1;
        return proxy.SceneRootHandle();
    });
    if (!rootHandle) {
        return SpawnResult::Failure(rootHandle.Error());
    }

    if (auto placed = world.With<SceneComponent>(
            rootHandle.Value(),
            [&](SceneComponent& scene) noexcept { return scene.SetRelativeTransform(root); });
        !placed) {
        return SpawnResult::Failure(placed.Error());
    }

    for (const IntVec2 base : bases) {
        auto added = world.AddComponent<TerrainComponent>(actor);
        if (!added) {
            return SpawnResult::Failure(added.Error());
        }

        auto set = world.With<TerrainComponent>(
            added.Value(), [&](TerrainComponent& value) noexcept -> Result<void> {
                value.sectionBase = base;
                if (auto data = value.SetEditData(TerrainQueryEditData(base)); !data) {
                    return data;
                }

                return value.SetRelativeTransform(Transform(
                    Quatd::Identity(),
                    TerrainComponent::ExpectedRelativeLocation(base, sectionBase), Vec3d::One()));
            });
        if (!set) {
            return SpawnResult::Failure(set.Error());
        }

        if (components != nullptr) {
            if (auto pushed = components->TryPushBack(added.Value()); !pushed) {
                return SpawnResult::Failure(pushed.Error());
            }
        }
    }

    if (auto finished = world.FinishSpawning(actor); !finished) {
        return SpawnResult::Failure(finished.Error());
    }

    return SpawnResult::Success(actor);
}

// 지형 정점 공간 → world 기대값이다(UE LandscapeActorToWorld).
Transform TerrainQueryExpectedFrame(const Transform& root, IntVec2 sectionBase) noexcept {
    Transform frame = root;
    frame.translation =
        frame.translation + frame.TransformVector(Vec3d(-static_cast<double>(sectionBase.x),
                                                        -static_cast<double>(sectionBase.y), 0.0));
    return frame;
}

// pitch·yaw·roll이 모두 있고 x·y·z scale이 다른 root다(축 뒤바뀜·투영 축을 가린다).
Transform TerrainQueryTiltedRoot() noexcept {
    return Transform(Rotator<double>(10.0, 90.0, 5.0).ToQuaternion(), Vec3d(1000.0, 500.0, 20.0),
                     Vec3d(100.0, 200.0, 50.0));
}

} // namespace

// 주인 frame은 root 변환에서 sectionBase만큼 되돌린 것이고, 로컬 높이·world 높이·법선·ray가 높이
// 평면과 맞는다(주인 sectionBase (63, 0), pitch·yaw·roll·비균일 scale). world 높이는 지형 로컬 위쪽
// 축을 따른 표면 점이고, 단위가 아닌 기울인 ray의 distance는 world 방향 매개변수 t다. ray는 맞힌
// component handle과 칸을 준다. 없는 지형·지형 밖은 비움이다.
TEST(Terrain_WorldQueryFollowsTheOwnerFrame) {
    TerrainTestLogs logs;
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    TerrainWorldSubsystem* subsystem = fixture.Subsystem();
    REQUIRE(subsystem != nullptr);
    const Guid guid = TerrainQueryGuid(1);
    const IntVec2 ownerBase{TerrainQueryQuads, 0};
    const IntVec2 bases[] = {ownerBase, IntVec2{2 * TerrainQueryQuads, 0}};
    const Transform root = TerrainQueryTiltedRoot();
    Array<ObjectHandle> components(TerrainAllocator());
    REQUIRE(TerrainQuerySpawn<Terrain>(world, guid, ownerBase, root, bases, &components));

    const Optional<Transform> frame = subsystem->TerrainToWorld(guid);
    REQUIRE(frame);
    const Transform expected = TerrainQueryExpectedFrame(root, ownerBase);
    CHECK(TerrainQueryNearVector(frame->translation, expected.translation));
    CHECK(TerrainQueryNearVector(frame->scale, expected.scale));
    CHECK(TerrainQueryNear(Dot(frame->rotation, expected.rotation), 1.0));

    const Optional<float> vertex = subsystem->SampleHeight(guid, IntVec2{70, 2});
    REQUIRE(vertex);
    CHECK(TerrainQueryNear(*vertex, TerrainQueryPlane(70.0, 2.0)));
    const double x = 100.5;
    const double y = 3.25;
    const Optional<double> local = subsystem->SampleHeightAt(guid, x, y);
    REQUIRE(local);
    CHECK(TerrainQueryNear(*local, TerrainQueryPlane(x, y)));

    // 표면 점의 world 위치다. world 높이는 로컬 (x, y)를 지나는 로컬 위쪽 축 위 표면 점의 Z다.
    const Vec3d surface = expected.TransformPoint(Vec3d(x, y, TerrainQueryPlane(x, y)));
    const Optional<double> worldHeight = subsystem->HeightAtLocation(
        guid, expected.TransformPoint(Vec3d(x, y, -TerrainQueryRayHeight)));
    REQUIRE(worldHeight);
    CHECK(TerrainQueryNear(*worldHeight, surface.z));

    // scale 공간 평면 법선 (−sx_z · a, −sy_z · b, 1)을 frame 회전으로 돌린 것이다.
    const Vec3d scaledNormal = Vec3d(-TerrainQuerySlopeX * root.scale.z / root.scale.x,
                                     -TerrainQuerySlopeY * root.scale.z / root.scale.y, 1.0)
                                   .TryNormalize()
                                   .Value();
    const Vec3d expectedNormal = expected.TransformDirection(scaledNormal);
    const Optional<Vec3d> normal = subsystem->SampleNormalAt(guid, x, y);
    REQUIRE(normal);
    CHECK(TerrainQueryNearVector(*normal, expectedNormal));

    // world에서 기울고 길이가 1이 아닌 ray다(로컬에서는 표면 점 위에서 곧장 내려온다).
    const Vec3d origin =
        expected.TransformPoint(Vec3d(x, y, TerrainQueryPlane(x, y) + TerrainQueryRayLift));
    const Vec3d direction = (surface - origin) * TerrainQueryRayDirectionScale;
    const Optional<TerrainWorldRayHit> hit =
        subsystem->RayCast(guid, origin, direction, TerrainQueryFarDistance);
    REQUIRE(hit);
    CHECK(TerrainQueryNearVector(hit->position, surface));
    CHECK(TerrainQueryNear(hit->distance, 1.0 / TerrainQueryRayDirectionScale));
    CHECK(TerrainQueryNearVector(hit->normal, expectedNormal));
    CHECK(hit->component == components[0]);
    CHECK((hit->quad == IntVec2{100, 3}));
    // maxDistance(t)가 모자라면 맞지 않는다.
    CHECK(!subsystem->RayCast(guid, origin, direction, 1.0));

    // 지형 밖·없는 지형은 비움이다.
    const Guid missing = TerrainQueryGuid(9);
    CHECK(!subsystem->SampleHeightAt(guid, 0.5, 0.5));
    CHECK(!subsystem->SampleHeight(missing, IntVec2{70, 2}));
    CHECK(!subsystem->SampleHeightAt(missing, x, y));
    CHECK(!subsystem->SampleNormalAt(missing, x, y));
    CHECK(!subsystem->RayCast(missing, origin, direction, TerrainQueryFarDistance));
    CHECK(!subsystem->TerrainToWorld(missing));
    CHECK(!subsystem->HeightAtLocation(missing, surface));
    CHECK(logs.Warnings() == 0 && logs.Errors() == 0);
    REQUIRE(world.Shutdown());
}

// 주인이 없으면 region 목록 첫 항목의 root에서 그 sectionBase만큼 되돌린 frame이다. 주인이 오면
// 주인 frame이고, 주인이 해제되면 다시 region이며 주인 component 칸은 질의에서 빠진다.
TEST(Terrain_WorldQueryUsesTheFirstRegionWithoutOwner) {
    TerrainTestLogs logs;
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    TerrainWorldSubsystem* subsystem = fixture.Subsystem();
    REQUIRE(subsystem != nullptr);
    const Guid guid = TerrainQueryGuid(2);
    const IntVec2 regionBase{TerrainQueryQuads, TerrainQueryQuads};
    const IntVec2 regionBases[] = {regionBase};
    const Vec3d regionScale(TerrainQueryRegionScale, TerrainQueryRegionScale,
                            TerrainQueryRegionScale);
    const Transform regionRoot(
        Quatd::Identity(), Vec3d(TerrainQueryRegionRoot, TerrainQueryRegionRoot, 0.0), regionScale);
    REQUIRE(TerrainQuerySpawn<TerrainRegion>(world, guid, regionBase, regionRoot, regionBases));

    Optional<Transform> frame = subsystem->TerrainToWorld(guid);
    REQUIRE(frame);
    CHECK(TerrainQueryNearVector(frame->translation, Vec3d::Zero()));
    const double probe = TerrainQueryRegionProbe * TerrainQueryRegionScale;
    const Optional<double> height = subsystem->HeightAtLocation(guid, Vec3d(probe, probe, 0.0));
    REQUIRE(height);
    CHECK(TerrainQueryNear(*height,
                           TerrainQueryPlane(TerrainQueryRegionProbe, TerrainQueryRegionProbe) *
                               TerrainQueryRegionScale));

    // 주인이 오면 region을 주인에 맞추고(편집 World) frame은 주인 것이다.
    const Transform ownerRoot(Quatd::Identity(), Vec3d(0.0, 0.0, TerrainQueryOwnerLift),
                              regionScale);
    const IntVec2 ownerBases[] = {IntVec2{0, 0}};
    auto owner = TerrainQuerySpawn<Terrain>(world, guid, IntVec2{0, 0}, ownerRoot, ownerBases);
    REQUIRE(owner);
    frame = subsystem->TerrainToWorld(guid);
    REQUIRE(frame);
    CHECK(TerrainQueryNearVector(frame->translation, ownerRoot.translation));
    CHECK(subsystem->SampleHeight(guid, IntVec2{1, 1}));

    REQUIRE(world.DestroyActor(owner.Value()));
    REQUIRE(world.Tick(TerrainQueryStep));
    frame = subsystem->TerrainToWorld(guid);
    REQUIRE(frame);
    // 맞춘 region은 주인과 같은 frame을 준다. 주인 component 칸은 빠졌다.
    CHECK(TerrainQueryNearVector(frame->translation, ownerRoot.translation));
    CHECK(!subsystem->SampleHeight(guid, IntVec2{1, 1}));
    CHECK(subsystem->SampleHeight(guid, IntVec2{70, 70}));
    CHECK(logs.Errors() == 0);
    REQUIRE(world.Shutdown());
}

// 구멍 칸은 칸 왼쪽 위 정점의 구멍 layer weight가 170보다 큰 칸이다: ray는 지나가고 높이는 값을
// 준다. 170은 구멍이 아니다.
TEST(Terrain_WorldQueryHolesFollowTheHoleLayer) {
    TerrainTestLogs logs;
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    TerrainWorldSubsystem* subsystem = fixture.Subsystem();
    REQUIRE(subsystem != nullptr);
    const Guid guid = TerrainQueryGuid(3);
    const IntVec2 bases[] = {IntVec2{0, 0}};
    Array<ObjectHandle> components(TerrainAllocator());
    REQUIRE(TerrainQuerySpawn<Terrain>(world, guid, IntVec2{0, 0}, Transform::Identity(), bases,
                                       &components));
    REQUIRE(world.With<TerrainComponent>(components[0], [](TerrainComponent& value) noexcept {
        TerrainComponentEditData data = TerrainQueryEditData(IntVec2{0, 0});
        TerrainMergedWeights& holes = TerrainQueryAddWeights(data, EngineTerrainHoleLayerId);
        holes.weights[TerrainQueryVertex(1, 1)] = TerrainHoleWeightThreshold + 1;
        holes.weights[TerrainQueryVertex(3, 1)] = TerrainHoleWeightThreshold;
        // 칸 (4, 1)의 오른쪽 아래 정점만 구멍 weight다 — 왼쪽 위가 아니라 구멍이 아니다.
        holes.weights[TerrainQueryVertex(5, 2)] = 255;
        return value.SetEditData(Move(data));
    }));

    const Vec3d down(0.0, 0.0, -1.0);
    auto above = [](double x, double y) noexcept { return Vec3d(x, y, TerrainQueryRayHeight); };
    CHECK(!subsystem->RayCast(guid, above(1.5, 1.25), down, TerrainQueryFarDistance));
    CHECK(subsystem->RayCast(guid, above(1.5, 1.25), down, TerrainQueryFarDistance,
                             TerrainRayHoles::Solid));
    CHECK(subsystem->RayCast(guid, above(3.5, 1.25), down, TerrainQueryFarDistance));
    CHECK(subsystem->RayCast(guid, above(4.5, 1.75), down, TerrainQueryFarDistance));
    const Optional<double> inHole = subsystem->SampleHeightAt(guid, 1.5, 1.25);
    REQUIRE(inHole);
    CHECK(TerrainQueryNear(*inHole, TerrainQueryPlane(1.5, 1.25)));
    CHECK(logs.Warnings() == 0 && logs.Errors() == 0);
    REQUIRE(world.Shutdown());
}

// 묶음은 칸 테이블·편집 소스가 바뀌면 다시 만든다: 편집 소스 없는 나중 component는 Warning과 함께
// 빠지고, SetEditData 뒤 들어오며, 해제·World API 밖 파괴(Warning)로 빠진다. ResetEditData도
// 버린다.
TEST(Terrain_WorldQueryRebuildsAfterChanges) {
    TerrainTestLogs logs;
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    TerrainWorldSubsystem* subsystem = fixture.Subsystem();
    REQUIRE(subsystem != nullptr);
    const Guid guid = TerrainQueryGuid(4);
    // (0, 0) 칸은 비운다 — 나중 component(AddComponent는 기본 sectionBase (0, 0)으로 바로 등록한다)
    // 자리다.
    const IntVec2 ownerBases[] = {IntVec2{TerrainQueryQuads, 0}};
    auto spawnedOwner =
        TerrainQuerySpawn<Terrain>(world, guid, IntVec2{0, 0}, Transform::Identity(), ownerBases);
    REQUIRE(spawnedOwner);
    const ObjectHandle owner = spawnedOwner.Value();
    CHECK(subsystem->SampleHeight(guid, IntVec2{70, 1}));
    CHECK(!subsystem->SampleHeight(guid, IntVec2{1, 1}));

    auto later = world.AddComponent<TerrainComponent>(owner);
    REQUIRE(later);
    uint32 warnings = logs.Warnings();
    CHECK(!subsystem->SampleHeight(guid, IntVec2{1, 1}));
    CHECK(logs.Warnings() - warnings == 1u);
    REQUIRE(world.With<TerrainComponent>(later.Value(), [](TerrainComponent& value) noexcept {
        return value.SetEditData(TerrainQueryEditData(IntVec2{0, 0}));
    }));
    const Optional<float> added = subsystem->SampleHeight(guid, IntVec2{1, 1});
    REQUIRE(added);
    CHECK(TerrainQueryNear(*added, TerrainQueryPlane(1.0, 1.0)));

    // 편집 소스를 해제하면 그 component가 다시 빠진다(Warning).
    warnings = logs.Warnings();
    REQUIRE(world.With<TerrainComponent>(
        later.Value(), [](TerrainComponent& value) noexcept { value.ResetEditData(); }));
    CHECK(!subsystem->SampleHeight(guid, IntVec2{1, 1}));
    CHECK(logs.Warnings() - warnings == 1u);
    REQUIRE(world.DestroyComponent(later.Value()));
    REQUIRE(world.Tick(TerrainQueryStep));
    warnings = logs.Warnings();
    CHECK(subsystem->SampleHeight(guid, IntVec2{70, 1}));
    CHECK(logs.Warnings() == warnings);

    // region component를 World API 밖에서 파괴하면 묶음을 만들 때 정리한다(Warning 하나).
    const IntVec2 regionBase{2 * TerrainQueryQuads, 0};
    const IntVec2 regionBases[] = {regionBase};
    Array<ObjectHandle> regionComponents(TerrainAllocator());
    const Transform regionRoot(Quatd::Identity(), Vec3d(2.0 * TerrainQueryQuads, 0.0, 0.0),
                               Vec3d::One());
    REQUIRE(TerrainQuerySpawn<TerrainRegion>(world, guid, regionBase, regionRoot, regionBases,
                                             &regionComponents));
    CHECK(subsystem->SampleHeight(guid, IntVec2{130, 1}));
    REQUIRE(world.Objects().RequestDestroy(world.Access(), regionComponents[0]));
    REQUIRE(world.Tick(TerrainQueryStep));
    // 지금 묶음은 사본이라 정리 전에는 옛 값으로 답한다. 칸 테이블이 바뀌면(새 component) 다시
    // 만들면서 사라진 component를 정리한다.
    auto another = world.AddComponent<TerrainComponent>(owner);
    REQUIRE(another);
    REQUIRE(world.With<TerrainComponent>(another.Value(), [](TerrainComponent& value) noexcept {
        return value.SetEditData(TerrainQueryEditData(IntVec2{0, 0}));
    }));
    warnings = logs.Warnings();
    CHECK(!subsystem->SampleHeight(guid, IntVec2{130, 1}));
    CHECK(subsystem->SampleHeight(guid, IntVec2{1, 1}));
    CHECK(logs.Warnings() - warnings == 1u);
    const TerrainInfo* info = subsystem->FindInfo(guid);
    REQUIRE(info != nullptr);
    CHECK(info->FindComponent(IntVec2{2, 0}).IsNull());
    CHECK(logs.Errors() == 0);
    REQUIRE(world.Shutdown());
}

// 병합 결과를 그 자리에서 고치면 알림 전에는 옛 사본, 알림 뒤에는 새 값이다: 높이(범위를 다시
// 구해 ray가 올린 곳을 맞힌다)와 구멍. 오류: 종류 0·모르는 마커 InvalidArgument, 없는 지형·칸
// 테이블에 없는 component NotFound. 묶음이 없으면 할 일이 없다. 그 component의 With 안에서도 알릴
// 수 있다. 읽을 수 없게 된 component는 알림이 묶음을 버려 다음 질의가 Warning과 함께 빼고, 다시
// 읽을 수 있게 된 뒤의 알림이 되돌린다.
TEST(Terrain_WorldQueryNotifyMergedDataChanged) {
    TerrainTestLogs logs;
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    TerrainWorldSubsystem* subsystem = fixture.Subsystem();
    REQUIRE(subsystem != nullptr);
    const Guid guid = TerrainQueryGuid(5);
    const IntVec2 bases[] = {IntVec2{0, 0}, IntVec2{TerrainQueryQuads, 0}};
    Array<ObjectHandle> components(TerrainAllocator());
    auto spawnedOwner = TerrainQuerySpawn<Terrain>(world, guid, IntVec2{0, 0},
                                                   Transform::Identity(), bases, &components);
    REQUIRE(spawnedOwner);
    const ObjectHandle owner = spawnedOwner.Value();
    const ObjectHandle component = components[0];
    // 묶음이 없을 때도 성공이다.
    CHECK(subsystem->NotifyMergedDataChanged(guid, component, TerrainMergeKind::Heightmap));

    const Vec3d down(0.0, 0.0, -1.0);
    const Vec3d origin(10.0, 10.0, TerrainQueryRayHeight);
    const Optional<TerrainWorldRayHit> before =
        subsystem->RayCast(guid, origin, down, TerrainQueryFarDistance);
    REQUIRE(before);
    CHECK(TerrainQueryNear(before->position.z, TerrainQueryPlane(10.0, 10.0)));
    const usize raised = TerrainQueryVertex(10, 10);
    REQUIRE(world.With<TerrainComponent>(component, [&](TerrainComponent& value) noexcept {
        value.EditData()->merged.heights[raised] =
            TerrainHeightCodec::FromLocalHeight(TerrainQueryRaisedHeight);
        TerrainMergedWeights& holes =
            TerrainQueryAddWeights(*value.EditData(), EngineTerrainHoleLayerId);
        holes.weights[TerrainQueryVertex(20, 20)] = 255;
    }));
    CHECK(TerrainQueryNear(*subsystem->SampleHeight(guid, IntVec2{10, 10}),
                           TerrainQueryPlane(10.0, 10.0)));

    // 알린 component만 새 병합 번호를 받고, grass map의 입력이 바뀐 것으로 보인다.
    const TerrainInfo* revisions = subsystem->FindInfo(guid);
    REQUIRE(revisions != nullptr);
    const uint64 merged = revisions->MergedRevision(component);
    const uint64 otherMerged = revisions->MergedRevision(components[1]);
    const uint64 inputs = subsystem->GrassInputSerial();
    CHECK(merged != 0 && otherMerged != 0 && merged != otherMerged);
    REQUIRE(subsystem->NotifyMergedDataChanged(guid, component, TerrainMergeKind::Heightmap));
    CHECK(revisions->MergedRevision(component) > merged);
    CHECK(revisions->MergedRevision(components[1]) == otherMerged);
    CHECK(revisions->MergedRevision(owner) == 0);
    CHECK(subsystem->GrassInputSerial() > inputs);
    CHECK(TerrainQueryNear(*subsystem->SampleHeight(guid, IntVec2{10, 10}),
                           TerrainQueryRaisedHeight));
    const Optional<TerrainWorldRayHit> after =
        subsystem->RayCast(guid, origin, down, TerrainQueryFarDistance);
    REQUIRE(after);
    CHECK(TerrainQueryNear(after->position.z, TerrainQueryRaisedHeight));
    // 구멍은 Weightmap 알림 뒤에야 보인다.
    const Vec3d holeOrigin(20.5, 20.25, TerrainQueryRayHeight);
    CHECK(subsystem->RayCast(guid, holeOrigin, down, TerrainQueryFarDistance));
    REQUIRE(subsystem->NotifyMergedDataChanged(guid, component, TerrainMergeKind::Weightmap));
    CHECK(!subsystem->RayCast(guid, holeOrigin, down, TerrainQueryFarDistance));

    auto invalid = subsystem->NotifyMergedDataChanged(guid, component, TerrainMergeKind::None);
    CHECK((!invalid && invalid.Error() == ErrorCode::InvalidArgument));
    auto unknownBit = subsystem->NotifyMergedDataChanged(
        guid, component, static_cast<TerrainMergeKind>(TerrainQueryUnknownMergeBit));
    CHECK((!unknownBit && unknownBit.Error() == ErrorCode::InvalidArgument));
    // 충돌은 알림 대상이 아니다(4.6절 5): 혼자든 다른 종류와 함께든 거부한다.
    auto collision =
        subsystem->NotifyMergedDataChanged(guid, component, TerrainMergeKind::Collision);
    CHECK((!collision && collision.Error() == ErrorCode::InvalidArgument));
    auto withCollision = subsystem->NotifyMergedDataChanged(
        guid, component, TerrainMergeKind::Heightmap | TerrainMergeKind::Collision);
    CHECK((!withCollision && withCollision.Error() == ErrorCode::InvalidArgument));
    auto noTerrain = subsystem->NotifyMergedDataChanged(TerrainQueryGuid(9), component,
                                                        TerrainMergeKind::Heightmap);
    CHECK((!noTerrain && noTerrain.Error() == ErrorCode::NotFound));
    auto notIndexed = subsystem->NotifyMergedDataChanged(guid, owner, TerrainMergeKind::Heightmap);
    CHECK((!notIndexed && notIndexed.Error() == ErrorCode::NotFound));

    // 그 component의 With 안에서도 알린다(Borrow는 겹칠 수 있다).
    const usize edited = TerrainQueryVertex(30, 30);
    REQUIRE(world.With<TerrainComponent>(component, [&](TerrainComponent& value) noexcept {
        value.EditData()->merged.heights[edited] =
            TerrainHeightCodec::FromLocalHeight(TerrainQueryEditedHeight);
        CHECK(subsystem->NotifyMergedDataChanged(guid, component, TerrainMergeKind::Heightmap));
    }));
    CHECK(TerrainQueryNear(*subsystem->SampleHeight(guid, IntVec2{30, 30}),
                           TerrainQueryEditedHeight));

    // 둘째 component의 병합 높이 길이가 틀리면 알림이 묶음을 버리고 다음 질의가 Warning과 함께
    // 뺀다.
    const ObjectHandle second = components[1];
    CHECK(subsystem->SampleHeight(guid, IntVec2{70, 1}));
    REQUIRE(world.With<TerrainComponent>(second, [](TerrainComponent& value) noexcept {
        CHECK(value.EditData()->merged.heights.TryResize(1));
    }));
    REQUIRE(subsystem->NotifyMergedDataChanged(guid, second, TerrainMergeKind::Heightmap));
    const uint32 warnings = logs.Warnings();
    CHECK(!subsystem->SampleHeight(guid, IntVec2{70, 1}));
    CHECK(logs.Warnings() - warnings == 1u);
    // 고친 뒤의 알림은 빠졌던 component를 되돌린다(묶음을 버린다).
    REQUIRE(world.With<TerrainComponent>(second, [](TerrainComponent& value) noexcept {
        Array<uint16>& heights = value.EditData()->merged.heights;
        CHECK(heights.TryResize(static_cast<usize>(TerrainQuerySide) * TerrainQuerySide));
        for (int32 y = 0; y < TerrainQuerySide; ++y) {
            for (int32 x = 0; x < TerrainQuerySide; ++x) {
                heights[TerrainQueryVertex(x, y)] = TerrainHeightCodec::FromLocalHeight(
                    static_cast<float>(TerrainQueryPlane(TerrainQueryQuads + x, y)));
            }
        }
    }));
    REQUIRE(subsystem->NotifyMergedDataChanged(guid, second, TerrainMergeKind::Heightmap));
    const Optional<float> restored = subsystem->SampleHeight(guid, IntVec2{70, 1});
    REQUIRE(restored);
    CHECK(TerrainQueryNear(*restored, TerrainQueryPlane(70.0, 1.0)));
    CHECK(logs.Warnings() == warnings + 1u && logs.Errors() == 0);
    REQUIRE(world.Shutdown());
}

// 칠 weight는 칸 네 정점의 쌍선형 보간이고, 그 component에 없는 layer는 0, 지형 밖은 비움이다.
TEST(Terrain_WorldQueryLayerWeight) {
    TerrainTestLogs logs;
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    TerrainWorldSubsystem* subsystem = fixture.Subsystem();
    REQUIRE(subsystem != nullptr);
    const Guid guid = TerrainQueryGuid(6);
    const IntVec2 bases[] = {IntVec2{0, 0}, IntVec2{TerrainQueryQuads, 0}};
    Array<ObjectHandle> components(TerrainAllocator());
    REQUIRE(TerrainQuerySpawn<Terrain>(world, guid, IntVec2{0, 0}, Transform::Identity(), bases,
                                       &components));
    REQUIRE(world.With<TerrainComponent>(components[0], [](TerrainComponent& value) noexcept {
        TerrainMergedWeights& grass =
            TerrainQueryAddWeights(*value.EditData(), TerrainQueryGrassLayer());
        grass.weights[TerrainQueryVertex(3, 2)] = 0;
        grass.weights[TerrainQueryVertex(4, 2)] = 255;
        grass.weights[TerrainQueryVertex(3, 3)] = 51;
        grass.weights[TerrainQueryVertex(4, 3)] = 102;
    }));

    const Optional<float> weight =
        subsystem->GetLayerWeightAt(guid, TerrainQueryGrassLayer(), 3.5, 2.25);
    REQUIRE(weight);
    const double top = 0.5;
    const double bottom = (51.0 + 0.5 * (102.0 - 51.0)) / TerrainQueryWeightByteMax;
    CHECK(math::Abs(*weight - (top + 0.25 * (bottom - top))) < TerrainQueryWeightTolerance);
    const Optional<float> corner =
        subsystem->GetLayerWeightAt(guid, TerrainQueryGrassLayer(), 4.0, 2.0);
    REQUIRE(corner);
    CHECK(*corner == 1.0f);
    // 둘째 component에는 그 layer가 없다.
    const Optional<float> absent =
        subsystem->GetLayerWeightAt(guid, TerrainQueryGrassLayer(), 70.5, 2.5);
    REQUIRE(absent);
    CHECK(*absent == 0.0f);
    CHECK(!subsystem->GetLayerWeightAt(guid, TerrainQueryGrassLayer(), -0.5, 2.0));
    CHECK(!subsystem->GetLayerWeightAt(TerrainQueryGuid(9), TerrainQueryGrassLayer(), 3.5, 2.25));
    CHECK(logs.Warnings() == 0 && logs.Errors() == 0);
    REQUIRE(world.Shutdown());
}

// 0 scale Actor는 frame 역변환·법선이 없어 world 높이·ray·법선이 Warning과 비움이다(로컬 높이는
// 답한다).
TEST(Terrain_WorldQueryZeroScaleWarns) {
    TerrainTestLogs logs;
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    TerrainWorldSubsystem* subsystem = fixture.Subsystem();
    REQUIRE(subsystem != nullptr);
    const Guid guid = TerrainQueryGuid(7);
    const IntVec2 bases[] = {IntVec2{0, 0}};
    const Transform flat(Quatd::Identity(), Vec3d::Zero(),
                         Vec3d(TerrainQueryRegionScale, TerrainQueryRegionScale, 0.0));
    REQUIRE(TerrainQuerySpawn<Terrain>(world, guid, IntVec2{0, 0}, flat, bases));
    const uint32 warnings = logs.Warnings();
    CHECK(subsystem->SampleHeightAt(guid, 1.5, 1.5));
    CHECK(!subsystem->HeightAtLocation(guid, Vec3d(150.0, 150.0, 0.0)));
    CHECK(!subsystem->RayCast(guid, Vec3d(150.0, 150.0, TerrainQueryRayHeight),
                              Vec3d(0.0, 0.0, -1.0), TerrainQueryFarDistance));
    CHECK(!subsystem->SampleNormalAt(guid, 1.5, 1.5));
    CHECK(logs.Warnings() - warnings == 3u);
    CHECK(logs.Errors() == 0);
    REQUIRE(world.Shutdown());
}

// terrain component의 With 안에서 부른 질의도 모든 component로 답하고(Borrow는 겹칠 수 있다) 그
// 묶음을 남긴다: Warning이 없다.
TEST(Terrain_WorldQueryInsideABorrow) {
    TerrainTestLogs logs;
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    TerrainWorldSubsystem* subsystem = fixture.Subsystem();
    REQUIRE(subsystem != nullptr);
    const Guid guid = TerrainQueryGuid(8);
    const IntVec2 bases[] = {IntVec2{0, 0}, IntVec2{TerrainQueryQuads, 0}};
    Array<ObjectHandle> components(TerrainAllocator());
    REQUIRE(TerrainQuerySpawn<Terrain>(world, guid, IntVec2{0, 0}, Transform::Identity(), bases,
                                       &components));
    REQUIRE(world.With<TerrainComponent>(components[0], [&](TerrainComponent&) noexcept {
        const Optional<float> inside = subsystem->SampleHeight(guid, IntVec2{1, 1});
        CHECK((inside && TerrainQueryNear(*inside, TerrainQueryPlane(1.0, 1.0))));
        CHECK(subsystem->SampleHeight(guid, IntVec2{70, 1}));
    }));
    const Optional<float> height = subsystem->SampleHeight(guid, IntVec2{1, 1});
    REQUIRE(height);
    CHECK(TerrainQueryNear(*height, TerrainQueryPlane(1.0, 1.0)));
    CHECK(logs.Warnings() == 0 && logs.Errors() == 0);
    REQUIRE(world.Shutdown());
}

} // namespace rocks::test::terrain_world_query_tests_file
#endif
