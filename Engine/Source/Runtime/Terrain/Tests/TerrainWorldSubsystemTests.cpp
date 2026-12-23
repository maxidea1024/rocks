// 지형 World 색인 시험이다(Docs/Design/Terrain 2.7절 TN2c1·12.1절 "등록·질의"): 등록 순서와
// 관계없는 같은 테이블(region 먼저·주인 나중 — 복사·맞춤·재저장 목록 포함), Spawn Transform으로
// 놓은 지형의 맞춤, GUID null·크기 다른 proxy, 주인 둘(두 번째 해제), 같은 자리 region 순서,
// 겹친·배수 아닌 component, 칸 범위, 나중에 더한·따로 파괴한 component, 해제 뒤 비움, World API 밖
// 파괴, 게임 World, subsystem 없는 World, LOD 그룹(region 먼저 온 키 포함), 칠 layer 사용
// 테이블·병합 예약 테이블(TN2c2a — 에디터 데이터 빌드).
#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Transform.h>
#include <Core/Move.h>
#include <Object/EditObjects.h>
#include <Object/PropertyPath.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Actors/TerrainTargetLayerSettings.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Actors/TerrainRegion.generated.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <Terrain/TerrainSizing.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainMergeBatch.h>
#include <Terrain/World/TerrainMergeKind.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TestSupport/Test.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

#include "TerrainWorldTestSupport.h"

namespace rocks::test::terrain_world_subsystem_tests_file {

namespace {

constexpr int32 TerrainIndexQuads = TerrainSizing::DefaultComponentSizeQuads;
constexpr int32 TerrainIndexLargeQuads = 127;
constexpr uint64 TerrainIndexGuidHigh = 0x7465727261696e31ull;
constexpr uint64 TerrainIndexFirstGuidLow = 1;
constexpr uint64 TerrainIndexSecondGuidLow = 2;
constexpr uint64 TerrainIndexThirdGuidLow = 3;
constexpr uint32 TerrainIndexLodGroup = 3;
constexpr uint32 TerrainIndexOtherLodGroup = 5;
constexpr double TerrainIndexStrayX = 5000.0;
constexpr uint64 TerrainIndexGrassLayerHigh = 0x6772617373303031ull;
constexpr uint64 TerrainIndexGrassLayerLow = 0x0123456789abcdefull;
// TerrainMergeKind 마커 밖 값이다(RequestMerge 거부 시험).
constexpr uint8 TerrainIndexUnknownMergeBit = 8;
constexpr double TerrainIndexStrayYawDegrees = 75.0;
constexpr double TerrainIndexOwnerX = 1000.0;
constexpr double TerrainIndexYawDegrees = 30.0;
constexpr double TerrainIndexScale = 100.0;
constexpr int32 TerrainIndexUnalignedX = 10;
constexpr double TerrainIndexStep = 1.0 / 60.0;
// 테이블 모양 비교의 칸 범위다(키 0–3 × 0–2).
constexpr int32 TerrainIndexShapeWidth = 4;
constexpr int32 TerrainIndexShapeHeight = 3;
constexpr usize TerrainIndexShapeRegions = 4;

constexpr Guid TerrainIndexGuid(uint64 low) noexcept {
    return Guid{TerrainIndexGuidHigh, low};
}

// spawn할 지형 Actor 값이다.
struct TerrainIndexActor {
    Guid guid{};
    IntVec2 sectionBase{};
    int32 quads = TerrainIndexQuads;
    uint32 lodGroupKey = 0;
    bool castShadow = true;
    Transform root = Transform::Identity();
    // 참이면 root를 직접 놓지 않고 SpawnParams::At(root)로 spawn한다.
    bool placeBySpawn = false;
};

// 지형 Actor(T)를 지연 spawn해 값을 정하고, bases마다 component를 하나씩(주인 기준 맞는 자리에)
// 더한 뒤 FinishSpawning한다. 더한 component handle은 components에 담는다(nullptr이면 버린다).
template <class T>
Result<ObjectHandle> TerrainIndexSpawn(World& world, const TerrainIndexActor& desc,
                                       Span<const IntVec2> bases,
                                       Array<ObjectHandle>* components = nullptr) noexcept {
    auto spawned = desc.placeBySpawn ? world.SpawnActorDeferred<T>(SpawnParams::At(desc.root))
                                     : world.SpawnActorDeferred<T>();
    if (!spawned) {
        return Result<ObjectHandle>::Failure(spawned.Error());
    }

    const ObjectHandle actor = spawned.Value();
    auto root = world.With<TerrainProxy>(actor, [&](TerrainProxy& proxy) noexcept {
        proxy.terrainGuid = desc.guid;
        proxy.sectionBase = desc.sectionBase;
        proxy.componentSizeQuads = desc.quads;
        proxy.subsectionSizeQuads = desc.quads;
        proxy.numSubsections = 1;
        proxy.lodGroupKey = desc.lodGroupKey;
        proxy.castShadow = desc.castShadow;
        return proxy.SceneRootHandle();
    });
    if (!root) {
        return Result<ObjectHandle>::Failure(root.Error());
    }

    if (!desc.placeBySpawn) {
        if (auto placed =
                world.With<SceneComponent>(root.Value(),
                                           [&](SceneComponent& scene) noexcept {
                                               return scene.SetRelativeTransform(desc.root);
                                           });
            !placed) {
            return Result<ObjectHandle>::Failure(placed.Error());
        }
    }

    for (const IntVec2 base : bases) {
        auto added = world.AddComponent<TerrainComponent>(actor);
        if (!added) {
            return Result<ObjectHandle>::Failure(added.Error());
        }

        auto set =
            world.With<TerrainComponent>(added.Value(), [&](TerrainComponent& value) noexcept {
                value.sectionBase = base;
                value.componentSizeQuads = desc.quads;
                value.subsectionSizeQuads = desc.quads;
                value.numSubsections = 1;
                return value.SetRelativeTransform(
                    Transform(Quatd::Identity(),
                              TerrainComponent::ExpectedRelativeLocation(base, desc.sectionBase),
                              Vec3d::One()));
            });
        if (!set) {
            return Result<ObjectHandle>::Failure(set.Error());
        }

        if (components != nullptr) {
            (void)components->TryPushBack(added.Value());
        }
    }

    if (auto finished = world.FinishSpawning(actor); !finished) {
        return Result<ObjectHandle>::Failure(finished.Error());
    }

    return Result<ObjectHandle>::Success(actor);
}

// 테이블 모양이다(handle 없이 두 World를 비교한다).
struct TerrainIndexShape {
    bool hasOwner = false;
    usize components = 0;
    uint32 occupied = 0;
    IntVec2 boundsMin{};
    IntVec2 boundsMax{};
    usize regions = 0;
    IntVec2 regionBases[TerrainIndexShapeRegions]{};

    bool operator==(const TerrainIndexShape&) const noexcept = default;
};

TerrainIndexShape TerrainIndexShapeOf(World& world, const TerrainInfo& info) noexcept {
    TerrainIndexShape shape;
    shape.hasOwner = !info.Owner().IsNull();
    shape.components = info.ComponentCount();
    for (int32 y = 0; y < TerrainIndexShapeHeight; ++y) {
        for (int32 x = 0; x < TerrainIndexShapeWidth; ++x) {
            if (!info.FindComponent(IntVec2{x, y}).IsNull()) {
                shape.occupied |= 1u << static_cast<uint32>(y * TerrainIndexShapeWidth + x);
            }
        }
    }

    (void)info.ComponentBounds(shape.boundsMin, shape.boundsMax);
    shape.regions = info.RegionCount();
    for (usize index = 0; index < info.RegionCount() && index < TerrainIndexShapeRegions; ++index) {
        auto base = world.With<TerrainProxy>(
            info.RegionAt(index), [](TerrainProxy& proxy) noexcept { return proxy.sectionBase; });
        shape.regionBases[index] = base ? base.Value() : IntVec2{-1, -1};
    }

    return shape;
}

bool TerrainIndexCastsShadow(World& world, ObjectHandle component) noexcept {
    auto casts = world.With<TerrainComponent>(
        component, [](TerrainComponent& value) noexcept { return value.CastsShadow(); });
    return casts && casts.Value();
}

ObjectHandle TerrainIndexRoot(World& world, ObjectHandle proxy) noexcept {
    auto root = world.With<TerrainProxy>(
        proxy, [](TerrainProxy& value) noexcept { return value.SceneRootHandle(); });
    return root ? root.Value() : ObjectHandle{};
}

Vec3d TerrainIndexRootLocation(World& world, ObjectHandle proxy) noexcept {
    auto relative = world.With<SceneComponent>(
        TerrainIndexRoot(world, proxy),
        [](SceneComponent& scene) noexcept { return scene.RelativeTransform(); });
    return relative ? relative.Value().translation : Vec3d::Zero();
}

Transform TerrainIndexRootTransform(World& world, ObjectHandle proxy) noexcept {
    auto relative = world.With<SceneComponent>(
        TerrainIndexRoot(world, proxy),
        [](SceneComponent& scene) noexcept { return scene.RelativeTransform(); });
    return relative ? relative.Value() : Transform::Identity();
}

Transform TerrainIndexOwnerTransform() noexcept {
    return Transform(Rotator<double>(0.0, TerrainIndexYawDegrees, 0.0).ToQuaternion(),
                     Vec3d(TerrainIndexOwnerX, 0.0, 0.0),
                     Vec3d(TerrainIndexScale, TerrainIndexScale, TerrainIndexScale));
}

// 순서 시험의 지형 셋을 order 순으로 만든다(0 주인, 1 region A, 2 region B).
struct TerrainIndexScene {
    ObjectHandle owner{};
    ObjectHandle regionA{};
    ObjectHandle regionB{};
    Array<ObjectHandle> regionAComponents{TerrainAllocator()};
};

Result<void> TerrainIndexBuildScene(World& world, const uint32 (&order)[3],
                                    TerrainIndexScene& scene) noexcept {
    const IntVec2 ownerBases[] = {IntVec2{0, 0}, IntVec2{TerrainIndexQuads, 0}};
    const IntVec2 regionABases[] = {IntVec2{2 * TerrainIndexQuads, 0},
                                    IntVec2{3 * TerrainIndexQuads, 0}};
    const IntVec2 regionBBases[] = {IntVec2{0, 2 * TerrainIndexQuads}};
    for (const uint32 which : order) {
        TerrainIndexActor desc;
        desc.guid = TerrainIndexGuid(TerrainIndexFirstGuidLow);
        Result<ObjectHandle> made = Result<ObjectHandle>::Failure(ErrorCode::InvalidArgument);
        if (which == 0) {
            desc.castShadow = false;
            desc.root = TerrainIndexOwnerTransform();
            made = TerrainIndexSpawn<Terrain>(world, desc, ownerBases);
            scene.owner = made ? made.Value() : ObjectHandle{};
        } else if (which == 1) {
            desc.sectionBase = regionABases[0];
            made = TerrainIndexSpawn<TerrainRegion>(world, desc, regionABases,
                                                    &scene.regionAComponents);
            scene.regionA = made ? made.Value() : ObjectHandle{};
        } else {
            desc.sectionBase = regionBBases[0];
            made = TerrainIndexSpawn<TerrainRegion>(world, desc, regionBBases);
            scene.regionB = made ? made.Value() : ObjectHandle{};
        }

        if (!made) {
            return Result<void>::Failure(made.Error());
        }
    }

    return Result<void>::Success();
}

} // namespace

// 주인 먼저와 region 먼저가 같은 테이블을 만든다: region은 sectionBase (x, y) 순, 칸 테이블·범위가
// 같다. 편집 World에서는 둘이 만나는 순간 region을 맞춘다 — 다른 공유 값(castShadow)을 쓰고 Warning
// 하나, transform을 고치고 Info 하나(region마다), component 렌더 값도 따라온다(UE FixupSharedData·
// FixupProxiesTransform).
TEST(Terrain_InfoIsTheSameInAnyRegistrationOrder) {
    TerrainTestLogs logs;
    const uint32 orders[2][3] = {{0, 1, 2}, {2, 1, 0}};
    TerrainIndexShape shapes[2];
    for (usize run = 0; run < 2; ++run) {
        const uint32 warningsBefore = logs.Warnings();
        const uint32 infosBefore = logs.Infos();
        TerrainTestWorld fixture;
        REQUIRE(fixture.Ready());
        World& world = *fixture.world;
        TerrainIndexScene scene;
        REQUIRE(TerrainIndexBuildScene(world, orders[run], scene));
        TerrainWorldSubsystem* subsystem = fixture.Subsystem();
        REQUIRE(subsystem != nullptr);
        CHECK(subsystem->InfoCount() == 1u);
        const TerrainInfo* info = subsystem->FindInfo(TerrainIndexGuid(TerrainIndexFirstGuidLow));
        REQUIRE(info != nullptr);
        CHECK(info->Owner() == scene.owner);
        REQUIRE(info->RegionCount() == 2u);
        // B (0, 126)가 A (126, 0)보다 앞이다(x 먼저).
        CHECK(info->RegionAt(0) == scene.regionB && info->RegionAt(1) == scene.regionA);
        CHECK(info->ComponentSizeQuads() == TerrainIndexQuads);
        CHECK(info->FindComponent(IntVec2{2, 0}) == scene.regionAComponents[0]);
        CHECK(info->FindComponent(IntVec2{3, 0}) == scene.regionAComponents[1]);
        shapes[run] = TerrainIndexShapeOf(world, *info);
        CHECK(shapes[run].components == 5u);
        CHECK((shapes[run].boundsMin == IntVec2{0, 0} && shapes[run].boundsMax == IntVec2{3, 2}));

        Array<ObjectHandle> ordered(TerrainAllocator());
        REQUIRE(info->ComponentsInRowMajorOrder(ordered));
        REQUIRE(ordered.Size() == 5u);
        CHECK(ordered[2] == scene.regionAComponents[0] && ordered[3] == scene.regionAComponents[1]);
        CHECK(ordered[4] == info->FindComponent(IntVec2{0, 2}));

#if ROCKS_WITH_EDITOR_DATA
        auto ownerRoot = world.With<SceneComponent>(
            TerrainIndexRoot(world, scene.owner),
            [](SceneComponent& value) noexcept { return value.RelativeTransform(); });
        REQUIRE(ownerRoot);
        const Transform owner = ownerRoot.Value();
        CHECK(world.With<TerrainRegion>(
            scene.regionA, [](TerrainRegion& region) noexcept { CHECK(!region.castShadow); }));
        CHECK(!TerrainIndexCastsShadow(world, scene.regionAComponents[0]));
        CHECK(TerrainIndexRootLocation(world, scene.regionA) ==
              owner.TransformPoint(Vec3d(2.0 * TerrainIndexQuads, 0.0, 0.0)));
        CHECK(TerrainIndexRootLocation(world, scene.regionB) ==
              owner.TransformPoint(Vec3d(0.0, 2.0 * TerrainIndexQuads, 0.0)));
        CHECK(logs.Warnings() - warningsBefore == 2u);
        CHECK(logs.Infos() - infosBefore == 2u);
        // 바뀐 region 둘이 재저장 목록에 있다(주인은 바뀌지 않았다).
        REQUIRE(info->ModifiedProxyCount() == 2u);
        CHECK(info->ModifiedProxyAt(0) != scene.owner && info->ModifiedProxyAt(1) != scene.owner);
#else
        (void)warningsBefore;
        (void)infosBefore;
#endif
        REQUIRE(world.Shutdown());
    }

    CHECK(shapes[0] == shapes[1]);
    CHECK(logs.Errors() == 0);
}

#if ROCKS_WITH_EDITOR_DATA
// Spawn Transform으로 놓은 지형도 맞춘다: 편집 World의 등록 hook은 Spawn Transform
// 뒤라(EngineRuntime 17.8절) region 맞춤이 옮긴 뒤 위치를 기준으로 한다(주인 먼저·region 먼저
// 모두).
TEST(Terrain_InfoAlignsActorsPlacedBySpawnTransform) {
    TerrainTestLogs logs;
    for (uint32 regionFirst = 0; regionFirst < 2; ++regionFirst) {
        TerrainTestWorld fixture;
        REQUIRE(fixture.Ready());
        World& world = *fixture.world;
        TerrainIndexActor ownerDesc;
        ownerDesc.guid = TerrainIndexGuid(TerrainIndexFirstGuidLow);
        ownerDesc.root = TerrainIndexOwnerTransform();
        ownerDesc.placeBySpawn = true;
        TerrainIndexActor regionDesc = ownerDesc;
        regionDesc.sectionBase = IntVec2{TerrainIndexQuads, 0};
        regionDesc.root =
            Transform(Rotator<double>(0.0, TerrainIndexStrayYawDegrees, 0.0).ToQuaternion(),
                      Vec3d(TerrainIndexStrayX, TerrainIndexStrayX, 0.0), Vec3d::One());
        const IntVec2 ownerBases[] = {IntVec2{0, 0}};
        const IntVec2 regionBases[] = {regionDesc.sectionBase};
        ObjectHandle owner;
        ObjectHandle region;
        for (uint32 step = 0; step < 2; ++step) {
            if ((step == 0) == (regionFirst != 0)) {
                auto made = TerrainIndexSpawn<TerrainRegion>(world, regionDesc, regionBases);
                REQUIRE(made);
                region = made.Value();
            } else {
                auto made = TerrainIndexSpawn<Terrain>(world, ownerDesc, ownerBases);
                REQUIRE(made);
                owner = made.Value();
            }
        }

        const Transform ownerRoot = TerrainIndexRootTransform(world, owner);
        CHECK(ownerRoot.translation == Vec3d(TerrainIndexOwnerX, 0.0, 0.0));
        const Transform regionRoot = TerrainIndexRootTransform(world, region);
        CHECK(regionRoot.translation ==
              ownerRoot.TransformPoint(Vec3d(static_cast<double>(TerrainIndexQuads), 0.0, 0.0)));
        CHECK(regionRoot.rotation == ownerRoot.rotation);
        CHECK(regionRoot.scale == ownerRoot.scale);
        REQUIRE(world.Shutdown());
    }

    CHECK(logs.Errors() == 0);
}
#endif

// GUID가 null인 지형은 등록하지 않는다. 크기가 다른 proxy는 Error와 함께 그 proxy와 component를
// 색인에서 뺀다(UE check).
TEST(Terrain_InfoSkipsNullGuidAndRejectsOtherSizes) {
    TerrainTestLogs logs;
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    TerrainWorldSubsystem* subsystem = fixture.Subsystem();
    REQUIRE(subsystem != nullptr);
    const IntVec2 origin[] = {IntVec2{0, 0}};
    REQUIRE(TerrainIndexSpawn<Terrain>(world, TerrainIndexActor{}, origin));
    CHECK(subsystem->InfoCount() == 0u);

    TerrainIndexActor owner;
    owner.guid = TerrainIndexGuid(TerrainIndexFirstGuidLow);
    REQUIRE(TerrainIndexSpawn<Terrain>(world, owner, origin));
    TerrainIndexActor large;
    large.guid = owner.guid;
    large.quads = TerrainIndexLargeQuads;
    large.sectionBase = IntVec2{TerrainIndexLargeQuads, 0};
    const IntVec2 largeBases[] = {large.sectionBase};
    CHECK(logs.Errors() == 0);
    REQUIRE(TerrainIndexSpawn<TerrainRegion>(world, large, largeBases));
    CHECK(logs.Errors() == 1);
    const TerrainInfo* info = subsystem->FindInfo(owner.guid);
    REQUIRE(info != nullptr);
    CHECK(info->RegionCount() == 0u);
    CHECK(info->ComponentCount() == 1u);
    CHECK(info->ComponentSizeQuads() == TerrainIndexQuads);
    REQUIRE(world.Shutdown());
}

// 같은 GUID의 두 번째 주인은 Warning이고 첫 주인이 남지만 그 component는 칸 테이블에 든다(UE와
// 같다). 같은 칸의 두 번째 component와 sectionBase가 크기의 배수가 아닌 component는 Error와 함께
// 넣지 않는다(먼저 온 것이 남는다).
TEST(Terrain_InfoKeepsTheFirstOwnerAndComponent) {
    TerrainTestLogs logs;
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    TerrainWorldSubsystem* subsystem = fixture.Subsystem();
    REQUIRE(subsystem != nullptr);
    TerrainIndexActor desc;
    desc.guid = TerrainIndexGuid(TerrainIndexFirstGuidLow);
    const IntVec2 firstBases[] = {IntVec2{0, 0}};
    Array<ObjectHandle> firstComponents(TerrainAllocator());
    auto first = TerrainIndexSpawn<Terrain>(world, desc, firstBases, &firstComponents);
    REQUIRE(first);
    const IntVec2 secondBases[] = {IntVec2{TerrainIndexQuads, 0}};
    Array<ObjectHandle> secondComponents(TerrainAllocator());
    auto second = TerrainIndexSpawn<Terrain>(world, desc, secondBases, &secondComponents);
    REQUIRE(second);
    CHECK(logs.Warnings() == 1);
    const TerrainInfo* info = subsystem->FindInfo(desc.guid);
    REQUIRE(info != nullptr);
    CHECK(info->Owner() == first.Value());
    CHECK(info->FindComponent(IntVec2{1, 0}) == secondComponents[0]);

    const IntVec2 overlapping[] = {IntVec2{0, 0}};
    REQUIRE(TerrainIndexSpawn<TerrainRegion>(world, desc, overlapping));
    CHECK(logs.Errors() == 1);
    CHECK(info->FindComponent(IntVec2{0, 0}) == firstComponents[0]);
    const IntVec2 unaligned[] = {IntVec2{TerrainIndexUnalignedX, TerrainIndexQuads}};
    TerrainIndexActor unalignedDesc = desc;
    unalignedDesc.sectionBase = unaligned[0];
    REQUIRE(TerrainIndexSpawn<TerrainRegion>(world, unalignedDesc, unaligned));
    CHECK(logs.Errors() == 2);
    CHECK(info->ComponentCount() == 2u);
    CHECK(info->RegionCount() == 2u);

    // 두 번째 주인을 파괴해도 주인은 그대로이고 그 칸만 빠진다(UE와 같다).
    REQUIRE(world.DestroyActor(second.Value()));
    REQUIRE(world.Tick(TerrainIndexStep));
    CHECK(info->Owner() == first.Value());
    CHECK(info->FindComponent(IntVec2{1, 0}).IsNull());
    CHECK(info->ComponentCount() == 1u);
    REQUIRE(world.Shutdown());
}

// 같은 sectionBase의 region은 나중에 온 것이 앞이다(UE Algo::LowerBound).
TEST(Terrain_InfoPutsTheLaterRegionFirstAtTheSameSection) {
    TerrainTestLogs logs;
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    TerrainIndexActor desc;
    desc.guid = TerrainIndexGuid(TerrainIndexFirstGuidLow);
    desc.sectionBase = IntVec2{TerrainIndexQuads, 0};
    auto earlier = TerrainIndexSpawn<TerrainRegion>(world, desc, Span<const IntVec2>());
    auto later = TerrainIndexSpawn<TerrainRegion>(world, desc, Span<const IntVec2>());
    REQUIRE(earlier && later);
    const TerrainInfo* info = fixture.Subsystem()->FindInfo(desc.guid);
    REQUIRE(info != nullptr);
    REQUIRE(info->RegionCount() == 2u);
    CHECK(info->RegionAt(0) == later.Value());
    CHECK(info->RegionAt(1) == earlier.Value());
    CHECK(logs.Errors() == 0);
    REQUIRE(world.Shutdown());
}

// World API 밖에서 파괴된 지형(정리 hook을 받지 못한다 — EngineRuntime 7.4절)은 주인 자리·칸이 막힐
// 때 Warning과 함께 색인에서 빠지고 새 Actor가 그 자리를 갖는다(UE는 약한 참조라 null이 된다).
TEST(Terrain_InfoDropsActorsDestroyedOutsideTheWorld) {
    TerrainTestLogs logs;
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    TerrainWorldSubsystem* subsystem = fixture.Subsystem();
    REQUIRE(subsystem != nullptr);
    TerrainIndexActor desc;
    desc.guid = TerrainIndexGuid(TerrainIndexFirstGuidLow);
    const IntVec2 origin[] = {IntVec2{0, 0}};
    auto stale = TerrainIndexSpawn<Terrain>(world, desc, origin);
    REQUIRE(stale);
    TerrainIndexActor regionDesc = desc;
    regionDesc.sectionBase = IntVec2{TerrainIndexQuads, 0};
    const IntVec2 regionBases[] = {regionDesc.sectionBase};
    Array<ObjectHandle> regionComponents(TerrainAllocator());
    auto region =
        TerrainIndexSpawn<TerrainRegion>(world, regionDesc, regionBases, &regionComponents);
    REQUIRE(region);
    REQUIRE(world.Objects().RequestDestroy(world.Access(), stale.Value()));
    REQUIRE(world.Objects().RequestDestroy(world.Access(), regionComponents[0]));
    REQUIRE(world.Tick(TerrainIndexStep));
    const uint32 warningsBefore = logs.Warnings();

    Array<ObjectHandle> fresh(TerrainAllocator());
    auto owner = TerrainIndexSpawn<Terrain>(world, desc, origin, &fresh);
    REQUIRE(owner);
    const TerrainInfo* info = subsystem->FindInfo(desc.guid);
    REQUIRE(info != nullptr);
    CHECK(info->Owner() == owner.Value());
    CHECK(info->FindComponent(IntVec2{0, 0}) == fresh[0]);
    // 사라진 주인 하나와 사라진 region component 하나다(주인의 칸은 주인과 같이 빠진다).
    CHECK(logs.Warnings() - warningsBefore == 2u);
    CHECK(info->FindComponent(IntVec2{1, 0}).IsNull());
    CHECK(info->ComponentCount() == 1u);
    CHECK(logs.Errors() == 0);
    REQUIRE(world.Shutdown());
}

// 등록된 proxy에 나중에 더한 component는 그 OnRegister가 넣고, 따로 파괴한 component는 그
// OnUnregister가 뺀다(범위를 다시 구한다). region을 파괴하면 그 component가 빠지고, 마지막 proxy가
// 빠지면 색인이 사라진다.
TEST(Terrain_InfoFollowsLaterComponentsAndUnregistration) {
    TerrainTestLogs logs;
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    TerrainWorldSubsystem* subsystem = fixture.Subsystem();
    REQUIRE(subsystem != nullptr);
    TerrainIndexActor ownerDesc;
    ownerDesc.guid = TerrainIndexGuid(TerrainIndexFirstGuidLow);
    // 주인의 (0, 0) 칸은 비워 둔다 — 나중 component(AddComponent는 기본 sectionBase (0, 0)으로 바로
    // 등록한다)가 들어갈 자리다.
    const IntVec2 ownerBases[] = {IntVec2{TerrainIndexQuads, 0}};
    auto owner = TerrainIndexSpawn<Terrain>(world, ownerDesc, ownerBases);
    REQUIRE(owner);
    TerrainIndexActor regionDesc = ownerDesc;
    regionDesc.sectionBase = IntVec2{2 * TerrainIndexQuads, 0};
    const IntVec2 regionBases[] = {regionDesc.sectionBase};
    auto region = TerrainIndexSpawn<TerrainRegion>(world, regionDesc, regionBases);
    REQUIRE(region);
    const TerrainInfo* info = subsystem->FindInfo(ownerDesc.guid);
    REQUIRE(info != nullptr);
    CHECK(info->ComponentCount() == 2u);
    IntVec2 minimum{};
    IntVec2 maximum{};
    REQUIRE(info->ComponentBounds(minimum, maximum));
    CHECK((minimum == IntVec2{1, 0} && maximum == IntVec2{2, 0}));

    auto later = world.AddComponent<TerrainComponent>(owner.Value());
    REQUIRE(later);
    CHECK(info->ComponentCount() == 3u);
    CHECK(info->FindComponent(IntVec2{0, 0}) == later.Value());
    REQUIRE(info->ComponentBounds(minimum, maximum));
    CHECK((minimum == IntVec2{0, 0} && maximum == IntVec2{2, 0}));
#if ROCKS_WITH_EDITOR_DATA
    // 색인에서 빠진 component는 편집 선택에서도 빠진다.
    TerrainSelection* selection = subsystem->FindSelection(ownerDesc.guid);
    REQUIRE(selection != nullptr && selection == &info->Selection());
    const ObjectHandle picked[] = {later.Value(), info->FindComponent(IntVec2{1, 0})};
    REQUIRE(selection->SetComponents(picked));
#endif
    REQUIRE(world.DestroyComponent(later.Value()));
    REQUIRE(world.Tick(TerrainIndexStep));
#if ROCKS_WITH_EDITOR_DATA
    CHECK(selection->ComponentCount() == 1u && selection->IsComponentSelected(picked[1]));
#endif
    CHECK(info->ComponentCount() == 2u);
    CHECK(info->FindComponent(IntVec2{0, 0}).IsNull());
    REQUIRE(info->ComponentBounds(minimum, maximum));
    CHECK((minimum == IntVec2{1, 0} && maximum == IntVec2{2, 0}));

    const ObjectHandle regionComponent = info->FindComponent(IntVec2{2, 0});
    REQUIRE(!regionComponent.IsNull());
    REQUIRE(world.DestroyComponent(regionComponent));
    REQUIRE(world.Tick(TerrainIndexStep));
    CHECK(info->ComponentCount() == 1u);
    REQUIRE(info->ComponentBounds(minimum, maximum));
    CHECK((minimum == IntVec2{1, 0} && maximum == IntVec2{1, 0}));

    REQUIRE(world.DestroyActor(region.Value()));
    REQUIRE(world.Tick(TerrainIndexStep));
    CHECK(info->RegionCount() == 0u);
    CHECK(info->ComponentCount() == 1u);
    REQUIRE(world.DestroyActor(owner.Value()));
    REQUIRE(world.Tick(TerrainIndexStep));
    CHECK(subsystem->FindInfo(ownerDesc.guid) == nullptr);
    CHECK(subsystem->InfoCount() == 0u);
    CHECK(logs.Warnings() == 0 && logs.Errors() == 0);
    REQUIRE(world.Shutdown());
}

// 게임 World도 색인을 만들지만 region을 맞추지 않는다(쿠킹 데이터는 맞춰져 있다).
TEST(Terrain_InfoGameWorldDoesNotSynchronize) {
    TerrainTestLogs logs;
    TerrainTestWorld fixture(WorldKind::Game);
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    TerrainIndexActor ownerDesc;
    ownerDesc.guid = TerrainIndexGuid(TerrainIndexFirstGuidLow);
    ownerDesc.castShadow = false;
    ownerDesc.root = TerrainIndexOwnerTransform();
    const IntVec2 ownerBases[] = {IntVec2{0, 0}};
    REQUIRE(TerrainIndexSpawn<Terrain>(world, ownerDesc, ownerBases));
    TerrainIndexActor regionDesc;
    regionDesc.guid = ownerDesc.guid;
    regionDesc.sectionBase = IntVec2{TerrainIndexQuads, 0};
    const IntVec2 regionBases[] = {regionDesc.sectionBase};
    auto region = TerrainIndexSpawn<TerrainRegion>(world, regionDesc, regionBases);
    REQUIRE(region);
    const TerrainInfo* info = fixture.Subsystem()->FindInfo(ownerDesc.guid);
    REQUIRE(info != nullptr);
    CHECK(info->RegionCount() == 1u && info->ComponentCount() == 2u);
    CHECK(world.With<TerrainRegion>(
        region.Value(), [](TerrainRegion& value) noexcept { CHECK(value.castShadow); }));
    CHECK(TerrainIndexRootLocation(world, region.Value()) == Vec3d::Zero());
    CHECK(logs.Warnings() == 0 && logs.Infos() == 0 && logs.Errors() == 0);
    REQUIRE(world.Shutdown());
}

// subsystem이 없는 World(지형 모듈이 시작되지 않은 World)에서는 등록이 조용히 아무것도 하지 않는다.
TEST(Terrain_InfoWithoutSubsystemIsQuiet) {
    TerrainTestLogs logs;
    TerrainTestWorld fixture(WorldKind::Editor, false);
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    CHECK(fixture.Subsystem() == nullptr);
    TerrainIndexActor desc;
    desc.guid = TerrainIndexGuid(TerrainIndexFirstGuidLow);
    const IntVec2 bases[] = {IntVec2{0, 0}};
    auto owner = TerrainIndexSpawn<Terrain>(world, desc, bases);
    REQUIRE(owner);
    REQUIRE(world.DestroyActor(owner.Value()));
    REQUIRE(world.Tick(TerrainIndexStep));
    CHECK(logs.Warnings() == 0 && logs.Errors() == 0);
    REQUIRE(world.Shutdown());
}

// LOD 그룹 구성원은 GUID 순이고 키 0은 빈 목록이다. 주인의 lodGroupKey 편집과 undo가 테이블을
// 고친다.
TEST(Terrain_InfoLodGroupMembers) {
    TerrainTestLogs logs;
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    TerrainWorldSubsystem* subsystem = fixture.Subsystem();
    REQUIRE(subsystem != nullptr);
    const IntVec2 bases[] = {IntVec2{0, 0}};
    const uint64 lows[] = {TerrainIndexSecondGuidLow, TerrainIndexFirstGuidLow,
                           TerrainIndexThirdGuidLow};
    const uint32 groups[] = {TerrainIndexLodGroup, TerrainIndexLodGroup, 0};
    ObjectHandle owners[3];
    for (usize index = 0; index < 3; ++index) {
        TerrainIndexActor desc;
        desc.guid = TerrainIndexGuid(lows[index]);
        desc.lodGroupKey = groups[index];
        auto made = TerrainIndexSpawn<Terrain>(world, desc, bases);
        REQUIRE(made);
        owners[index] = made.Value();
    }

    CHECK(subsystem->InfoCount() == 3u);
    CHECK(subsystem->InfoAt(0).TerrainGuid() == TerrainIndexGuid(TerrainIndexFirstGuidLow));
    Array<Guid> members(TerrainAllocator());
    REQUIRE(subsystem->LodGroupMembers(TerrainIndexLodGroup, members));
    REQUIRE(members.Size() == 2u);
    CHECK(members[0] == TerrainIndexGuid(TerrainIndexFirstGuidLow));
    CHECK(members[1] == TerrainIndexGuid(TerrainIndexSecondGuidLow));
    REQUIRE(subsystem->LodGroupMembers(0, members));
    CHECK(members.IsEmpty());

#if ROCKS_WITH_EDITOR_DATA
    auto terrainType = fixture.types.Acquire(ObjectTypeIdOf<Terrain>());
    REQUIRE(terrainType);
    PropertyPathBuffer path;
    REQUIRE(ParsePropertyPath(terrainType.Value(), StringView("lodGroupKey"), path));
    const Guid lodField = path.View().steps[0].fieldId;
    DetachedValue before(world.Objects().ObjectAllocator());
    REQUIRE(CaptureUndoValue(world.Objects(), world.Access(), owners[1], lodField, before));
    FieldValue other(fixture.allocator);
    other.kind = ValueKind::UInt32;
    other.unsignedInteger = TerrainIndexOtherLodGroup;
    const ObjectHandle targets[] = {owners[1]};
    REQUIRE(EditField(world.Objects(), world.Access(), targets, path.View(), other,
                      EditChangeKind::Committed, EditOrigin::User));
    REQUIRE(subsystem->LodGroupMembers(TerrainIndexLodGroup, members));
    REQUIRE(members.Size() == 1u);
    CHECK(members[0] == TerrainIndexGuid(TerrainIndexSecondGuidLow));
    REQUIRE(subsystem->LodGroupMembers(TerrainIndexOtherLodGroup, members));
    REQUIRE(members.Size() == 1u);
    CHECK(members[0] == TerrainIndexGuid(TerrainIndexFirstGuidLow));

    const Guid fields[] = {lodField};
    DetachedValue* const boxes[] = {&before};
    const UndoTarget undo[] = {
        {owners[1], Span<const Guid>(fields, 1), Span<DetachedValue* const>(boxes, 1)}};
    REQUIRE(ApplyUndo(world.Objects(), world.Access(), Span<const UndoTarget>(undo, 1)));
    REQUIRE(subsystem->LodGroupMembers(TerrainIndexLodGroup, members));
    CHECK(members.Size() == 2u);

    // region이 다른 키로 먼저 오면 주인이 등록될 때 주인 키가 된다.
    TerrainIndexActor regionDesc;
    regionDesc.guid = TerrainIndexGuid(TerrainIndexThirdGuidLow + 1);
    regionDesc.sectionBase = IntVec2{TerrainIndexQuads, 0};
    regionDesc.lodGroupKey = TerrainIndexOtherLodGroup;
    const IntVec2 regionBases[] = {regionDesc.sectionBase};
    auto lateRegion = TerrainIndexSpawn<TerrainRegion>(world, regionDesc, regionBases);
    REQUIRE(lateRegion);
    REQUIRE(subsystem->LodGroupMembers(TerrainIndexOtherLodGroup, members));
    CHECK(members.Size() == 1u);
    TerrainIndexActor lateOwner = regionDesc;
    lateOwner.sectionBase = IntVec2{0, 0};
    lateOwner.lodGroupKey = TerrainIndexLodGroup;
    REQUIRE(TerrainIndexSpawn<Terrain>(world, lateOwner, bases));
    REQUIRE(subsystem->LodGroupMembers(TerrainIndexOtherLodGroup, members));
    CHECK(members.IsEmpty());
    REQUIRE(subsystem->LodGroupMembers(TerrainIndexLodGroup, members));
    REQUIRE(members.Size() == 3u);
    CHECK(members[2] == regionDesc.guid);
    CHECK(world.With<TerrainRegion>(lateRegion.Value(), [](TerrainRegion& value) noexcept {
        CHECK(value.lodGroupKey == TerrainIndexLodGroup);
    }));
#else
    (void)owners;
#endif
    CHECK(logs.Errors() == 0);
    REQUIRE(world.Shutdown());
}

#if ROCKS_WITH_EDITOR_DATA
// 칠 layer 사용 테이블은 주인 targetLayers 순서이고, 이름이 "Hole"인 빈 자리는 구멍 layer로
// 채운다(UE UpdateLayerInfoMapInternal — layer info가 이미 있는 Hole은 그대로). region만 있으면
// 비어 있다. 주인 편집(AfterEdit)과 targetLayers undo(AfterUndo)가 다시 만들고, region 편집은 다시
// 만들지 않으며, 주인이 빠지면 비운다.
TEST(Terrain_InfoListsTheOwnerPaintLayers) {
    TerrainTestLogs logs;
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    TerrainWorldSubsystem* subsystem = fixture.Subsystem();
    REQUIRE(subsystem != nullptr);
    const Name grass = fixture.Intern("Grass");
    const Name hole = fixture.Intern("Hole");
    const Name rock = fixture.Intern("Rock");
    const AssetId grassInfo{Guid{TerrainIndexGrassLayerHigh, TerrainIndexGrassLayerLow}};

    TerrainIndexActor regionDesc;
    regionDesc.guid = TerrainIndexGuid(TerrainIndexFirstGuidLow);
    regionDesc.sectionBase = IntVec2{TerrainIndexQuads, 0};
    const IntVec2 regionBases[] = {regionDesc.sectionBase};
    auto region = TerrainIndexSpawn<TerrainRegion>(world, regionDesc, regionBases);
    REQUIRE(region);
    const TerrainInfo* info = subsystem->FindInfo(regionDesc.guid);
    REQUIRE(info != nullptr);
    CHECK(info->LayerCount() == 0u);

    // 주인을 지연 spawn해 targetLayers(Grass·Hole·Rock 순)를 넣은 뒤 끝낸다.
    auto owner = world.SpawnActorDeferred<Terrain>();
    REQUIRE(owner);
    REQUIRE(world.With<TerrainProxy>(owner.Value(), [&](TerrainProxy& proxy) noexcept {
        proxy.terrainGuid = regionDesc.guid;
        TerrainTargetLayerSettings grassSettings(fixture.allocator);
        CHECK(grassSettings.layerInfo.TryAssign(grassInfo, StringView()));
        CHECK(proxy.targetLayers.Insert(grass, Move(grassSettings)));
        CHECK(proxy.targetLayers.Insert(hole, TerrainTargetLayerSettings(fixture.allocator)));
        CHECK(proxy.targetLayers.Insert(rock, TerrainTargetLayerSettings(fixture.allocator)));
    }));
    REQUIRE(world.FinishSpawning(owner.Value()));
    REQUIRE(info->LayerCount() == 3u);
    CHECK(info->LayerAt(0).layerName == grass && info->LayerAt(0).layerInfo == grassInfo);
    CHECK(info->LayerAt(1).layerName == hole &&
          info->LayerAt(1).layerInfo == EngineTerrainHoleLayerId);
    CHECK(info->LayerAt(2).layerName == rock && info->LayerAt(2).layerInfo == AssetId{});
    REQUIRE(info->FindLayer(rock) != nullptr);
    CHECK(info->FindLayer(fixture.Intern("Sand")) == nullptr);

    auto terrainType = fixture.types.Acquire(ObjectTypeIdOf<Terrain>());
    REQUIRE(terrainType);
    PropertyPathBuffer layersPath;
    REQUIRE(ParsePropertyPath(terrainType.Value(), StringView("targetLayers"), layersPath));
    const Guid layersField = layersPath.View().steps[0].fieldId;
    DetachedValue before(world.Objects().ObjectAllocator());
    REQUIRE(CaptureUndoValue(world.Objects(), world.Access(), owner.Value(), layersField, before));
    PropertyPathBuffer lodPath;
    REQUIRE(ParsePropertyPath(terrainType.Value(), StringView("lodGroupKey"), lodPath));
    FieldValue key(fixture.allocator);
    key.kind = ValueKind::UInt32;
    key.unsignedInteger = TerrainIndexLodGroup;
    auto editLod = [&](ObjectHandle target, EditOrigin origin) noexcept {
        const ObjectHandle targets[] = {target};
        return EditField(world.Objects(), world.Access(), targets, lodPath.View(), key,
                         EditChangeKind::Committed, origin);
    };

    // Rock을 hook 없이 뺀다. region 편집은 테이블을 다시 만들지 않고, 주인 편집은 다시 만든다.
    // region의 lodGroupKey는 상속 필드라 주인 → region 복사(Propagation)로만 바뀐다(TN2b2b2 잠금).
    REQUIRE(world.With<TerrainProxy>(owner.Value(), [&](TerrainProxy& proxy) noexcept {
        CHECK(proxy.targetLayers.Erase(rock));
    }));
    REQUIRE(editLod(region.Value(), EditOrigin::Propagation));
    CHECK(info->LayerCount() == 3u);
    REQUIRE(editLod(owner.Value(), EditOrigin::User));
    CHECK(info->LayerCount() == 2u);
    CHECK(info->FindLayer(rock) == nullptr);

    // targetLayers undo가 테이블을 되돌린다.
    const Guid fields[] = {layersField};
    DetachedValue* const boxes[] = {&before};
    const UndoTarget undo[] = {
        {owner.Value(), Span<const Guid>(fields, 1), Span<DetachedValue* const>(boxes, 1)}};
    REQUIRE(ApplyUndo(world.Objects(), world.Access(), Span<const UndoTarget>(undo, 1)));
    REQUIRE(info->LayerCount() == 3u);
    CHECK(info->LayerAt(2).layerName == rock);

    // layer info가 이미 있는 Hole은 구멍 layer로 바꾸지 않는다.
    REQUIRE(world.With<TerrainProxy>(owner.Value(), [&](TerrainProxy& proxy) noexcept {
        TerrainTargetLayerSettings* settings = proxy.targetLayers.Find(hole);
        CHECK(settings != nullptr);
        if (settings != nullptr) {
            CHECK(settings->layerInfo.TryAssign(grassInfo, StringView()));
        }
    }));
    key.unsignedInteger = TerrainIndexOtherLodGroup;
    REQUIRE(editLod(owner.Value(), EditOrigin::User));
    CHECK(info->LayerAt(1).layerName == hole && info->LayerAt(1).layerInfo == grassInfo);

    REQUIRE(world.DestroyActor(owner.Value()));
    REQUIRE(world.Tick(TerrainIndexStep));
    CHECK(info->LayerCount() == 0u);
    CHECK(logs.Errors() == 0);
    REQUIRE(world.Shutdown());
}

// 병합 예약 테이블: 같은 component 예약은 OR로 합치고, 꺼내기는 칸 키 행 우선(y 다음 x)으로 담고
// 테이블을 비운다. 없는 지형·칸 테이블에 없는 component는 NotFound, 종류 None·모르는 마커는
// InvalidArgument다. component가 칸 테이블에서 빠지면 그 예약도 지운다.
TEST(Terrain_InfoMergeRequests) {
    TerrainTestLogs logs;
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    TerrainWorldSubsystem* subsystem = fixture.Subsystem();
    REQUIRE(subsystem != nullptr);
    TerrainIndexActor desc;
    desc.guid = TerrainIndexGuid(TerrainIndexFirstGuidLow);
    const IntVec2 bases[] = {IntVec2{TerrainIndexQuads, 0}, IntVec2{0, TerrainIndexQuads},
                             IntVec2{0, 0}};
    Array<ObjectHandle> components(TerrainAllocator());
    auto owner = TerrainIndexSpawn<Terrain>(world, desc, bases, &components);
    REQUIRE(owner);
    REQUIRE(components.Size() == 3u);
    const ObjectHandle right = components[0];
    const ObjectHandle below = components[1];
    const ObjectHandle origin = components[2];

    CHECK(!subsystem->HasMergeRequests(desc.guid));
    REQUIRE(subsystem->RequestMerge(desc.guid, below, TerrainMergeKind::Heightmap));
    REQUIRE(subsystem->RequestMerge(desc.guid, right, TerrainMergeKind::Weightmap));
    REQUIRE(subsystem->RequestMerge(desc.guid, right, TerrainMergeKind::Heightmap));
    REQUIRE(subsystem->RequestMerge(desc.guid, origin, TerrainMergeKind::Weightmap));
    REQUIRE(subsystem->RequestFullMerge(desc.guid, TerrainMergeKind::Weightmap));
    CHECK(subsystem->HasMergeRequests(desc.guid));

    CHECK(subsystem
              ->RequestMerge(TerrainIndexGuid(TerrainIndexSecondGuidLow), origin,
                             TerrainMergeKind::Heightmap)
              .Error() == ErrorCode::NotFound);
    CHECK(subsystem->RequestMerge(desc.guid, owner.Value(), TerrainMergeKind::Heightmap).Error() ==
          ErrorCode::NotFound);
    CHECK(subsystem->RequestMerge(desc.guid, origin, TerrainMergeKind::None).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(subsystem
              ->RequestMerge(desc.guid, origin,
                             static_cast<TerrainMergeKind>(TerrainIndexUnknownMergeBit))
              .Error() == ErrorCode::InvalidArgument);
    CHECK(subsystem->RequestFullMerge(desc.guid, TerrainMergeKind::None).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(subsystem
              ->RequestFullMerge(TerrainIndexGuid(TerrainIndexSecondGuidLow),
                                 TerrainMergeKind::Heightmap)
              .Error() == ErrorCode::NotFound);
    CHECK(!subsystem->HasMergeRequests(TerrainIndexGuid(TerrainIndexSecondGuidLow)));

    TerrainMergeBatch batch;
    REQUIRE(subsystem->TakeMergeRequests(desc.guid, batch));
    CHECK(batch.full == TerrainMergeKind::Weightmap);
    REQUIRE(batch.components.Size() == 3u);
    CHECK(batch.components[0].component == origin);
    CHECK(batch.components[0].kind == TerrainMergeKind::Weightmap);
    CHECK(batch.components[1].component == right);
    CHECK(batch.components[1].kind == (TerrainMergeKind::Heightmap | TerrainMergeKind::Weightmap));
    CHECK(batch.components[2].component == below);
    CHECK(batch.components[2].kind == TerrainMergeKind::Heightmap);
    CHECK(!subsystem->HasMergeRequests(desc.guid));
    REQUIRE(subsystem->TakeMergeRequests(desc.guid, batch));
    CHECK(batch.IsEmpty());

    // region을 파괴하면 그 component 예약만 빠지고 주인 component 예약은 남는다.
    TerrainIndexActor regionDesc = desc;
    regionDesc.sectionBase = IntVec2{2 * TerrainIndexQuads, 0};
    const IntVec2 regionBases[] = {regionDesc.sectionBase};
    Array<ObjectHandle> regionComponents(TerrainAllocator());
    auto region =
        TerrainIndexSpawn<TerrainRegion>(world, regionDesc, regionBases, &regionComponents);
    REQUIRE(region);
    REQUIRE(subsystem->RequestMerge(desc.guid, regionComponents[0], TerrainMergeKind::Weightmap));
    REQUIRE(subsystem->RequestMerge(desc.guid, origin, TerrainMergeKind::Heightmap));
    REQUIRE(world.DestroyActor(region.Value()));
    REQUIRE(world.Tick(TerrainIndexStep));
    REQUIRE(subsystem->TakeMergeRequests(desc.guid, batch));
    REQUIRE(batch.components.Size() == 1u);
    CHECK(batch.components[0].component == origin);

    // World API 밖에서 파괴한 component는 예약을 거부하고(정리 Warning) 남은 예약도 지운다.
    REQUIRE(subsystem->RequestMerge(desc.guid, below, TerrainMergeKind::Heightmap));
    REQUIRE(world.Objects().RequestDestroy(world.Access(), below));
    REQUIRE(world.Tick(TerrainIndexStep));
    const uint32 warningsBefore = logs.Warnings();
    CHECK(subsystem->RequestMerge(desc.guid, below, TerrainMergeKind::Weightmap).Error() ==
          ErrorCode::NotFound);
    CHECK(logs.Warnings() - warningsBefore == 1u);
    CHECK(!subsystem->HasMergeRequests(desc.guid));

    // 파괴한 component의 예약은 빠진다.
    REQUIRE(subsystem->RequestMerge(desc.guid, right, TerrainMergeKind::Heightmap));
    REQUIRE(world.DestroyComponent(right));
    REQUIRE(world.Tick(TerrainIndexStep));
    CHECK(!subsystem->HasMergeRequests(desc.guid));
    CHECK(subsystem->RequestMerge(desc.guid, right, TerrainMergeKind::Heightmap).Error() ==
          ErrorCode::NotFound);

    // 지형이 색인에서 빠지면 예약도 사라지고 꺼내기는 NotFound다.
    REQUIRE(subsystem->RequestFullMerge(desc.guid, TerrainMergeKind::Heightmap));
    REQUIRE(world.DestroyActor(owner.Value()));
    REQUIRE(world.Tick(TerrainIndexStep));
    CHECK(!subsystem->HasMergeRequests(desc.guid));
    CHECK(subsystem->TakeMergeRequests(desc.guid, batch).Error() == ErrorCode::NotFound);
    CHECK(batch.IsEmpty());
    CHECK(logs.Errors() == 0);
    REQUIRE(world.Shutdown());
}

// 색인의 번호 셋이다(7.8.4절): 다시 만든 색인, 칸 테이블, 편집 소스.
TEST(Terrain_InfoRevisions) {
    TerrainTestLogs logs;
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    TerrainWorldSubsystem* subsystem = fixture.Subsystem();
    REQUIRE(subsystem != nullptr);

    TerrainIndexActor desc;
    desc.guid = TerrainIndexGuid(TerrainIndexFirstGuidLow);
    const IntVec2 bases[] = {IntVec2{0, 0}, IntVec2{TerrainIndexQuads, 0}};
    Array<ObjectHandle> components(TerrainAllocator());
    auto owner = TerrainIndexSpawn<Terrain>(world, desc, bases, &components);
    REQUIRE(owner);
    REQUIRE(components.Size() == 2u);

    const TerrainInfo* info = subsystem->FindInfo(desc.guid);
    REQUIRE(info != nullptr);
    const uint64 serial = info->Serial();
    const uint64 componentsBefore = info->ComponentsRevision();
    CHECK(serial != 0u);
    CHECK(info->EditRevision(components[0]) == 0u);

    // 예약한 component만 오르고, 같은 예약을 다시 해도 또 오른다.
    REQUIRE(subsystem->RequestMerge(desc.guid, components[0], TerrainMergeKind::Heightmap));
    const uint64 first = info->EditRevision(components[0]);
    CHECK(first != 0u);
    CHECK(info->EditRevision(components[1]) == 0u);
    REQUIRE(subsystem->RequestMerge(desc.guid, components[0], TerrainMergeKind::Heightmap));
    const uint64 second = info->EditRevision(components[0]);
    CHECK(second > first);

    // 예약을 꺼내도 번호는 그대로고, 전체 예약은 모두를 올린다.
    TerrainMergeBatch batch;
    REQUIRE(subsystem->TakeMergeRequests(desc.guid, batch));
    CHECK(info->EditRevision(components[0]) == second);
    REQUIRE(subsystem->RequestFullMerge(desc.guid, TerrainMergeKind::Weightmap));
    CHECK(info->EditRevision(components[0]) > second);
    CHECK(info->EditRevision(components[0]) == info->EditRevision(components[1]));
    CHECK(info->ComponentsRevision() == componentsBefore);

    // 편집 소스를 통째로 바꾸면 병합 예약 없이도 그 component가 오른다.
    const uint64 beforeData = info->EditRevision(components[1]);
    auto data = TerrainComponentEditData::TryCreate(TerrainIndexQuads);
    REQUIRE(data);
    auto replaced =
        world.With<TerrainComponent>(components[0], [&](TerrainComponent& component) noexcept {
            return component.SetEditData(Move(data.Value()));
        });
    REQUIRE(replaced);
    CHECK(info->EditRevision(components[0]) > beforeData);
    CHECK(info->EditRevision(components[1]) == beforeData);

    REQUIRE(world.DestroyComponent(components[1]));
    REQUIRE(world.Tick(TerrainIndexStep));
    CHECK(info->ComponentsRevision() > componentsBefore);

    // 같은 GUID로 다시 만든 색인은 다른 번호다.
    REQUIRE(world.DestroyActor(owner.Value()));
    REQUIRE(world.Tick(TerrainIndexStep));
    REQUIRE(subsystem->FindInfo(desc.guid) == nullptr);
    auto again = TerrainIndexSpawn<Terrain>(world, desc, bases);
    REQUIRE(again);
    info = subsystem->FindInfo(desc.guid);
    REQUIRE(info != nullptr);
    CHECK(info->Serial() != serial);
    CHECK(info->EditRevision(components[0]) == 0u);
    CHECK(logs.Errors() == 0);
    REQUIRE(world.Shutdown());
}
#endif

} // namespace rocks::test::terrain_world_subsystem_tests_file
