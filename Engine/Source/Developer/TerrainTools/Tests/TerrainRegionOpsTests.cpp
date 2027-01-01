// 지형의 region 시험이다(Docs/Design/Terrain 9.8.7절 TN12b1 — 에디터 데이터 빌드): 격자의 칸 셈,
// 격자 바꾸기(값, 머티리얼, 선택, 기록 없음, 빈 region, 격자에 맞지 않는 region), region이 있는 새
// 지형과 Add, Delete, Resize, 도중 실패.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Core/Error.h>
#include <Material/EngineMaterialIds.h>
#include <Terrain/Actors/TerrainRegion.h>
#include <Terrain/World/TerrainSelection.h>
#include <TerrainTools/World/TerrainRegionGrid.h>
#include <TerrainTools/World/TerrainRegionOps.h>
#include <TerrainTools/World/TerrainResize.h>
#include <TerrainTools/World/TerrainResizeOps.h>
#include <TestSupport/Test.h>

#include "TerrainSculptWorldTestSupport.h"

namespace rocks::test::terrain_sculpt_world::region_ops_tests_file {

namespace {

constexpr AssetId RegionMaterial{Guid{0x526567696f6eull, 1}};
constexpr AssetId RegionFarMaterial{Guid{0x526567696f6eull, 2}};
constexpr AssetId RegionHoleMaterial{Guid{0x526567696f6eull, 3}};
constexpr int32 RegionFarLod = 2;
constexpr int32 RegionForcedLod = 1;
constexpr double RegionPlaceTolerance = 1.0e-6;

// 언제나 실패하는 준비다.
class RegionRefusal final : public TerrainSpawnPrepare {
public:
    Result<void> Prepare(World&, ObjectHandle) noexcept override {
        return Result<void>::Failure(ErrorCode::Cancelled);
    }
};

// 구조 함수의 호출과 대상을 세고, 정한 번호의 Actor 생성을 거부한다.
class RegionSink final : public TerrainChangeSink {
public:
    Result<void> RecordChange(const TerrainChangeRecord&) noexcept override {
        return Result<void>::Success();
    }

    Result<void> RecordLayerEntry(const TerrainLayerEntryRecord&) noexcept override {
        return Result<void>::Success();
    }

    Result<void> SpawnActors(World& world, Span<const TerrainActorSpawn> spawns,
                             Span<ObjectHandle> made) noexcept override {
        Array<TerrainActorSpawn> wrapped(TerrainAllocator());
        CHECK(wrapped.TryAppend(spawns));
        RegionRefusal refusal;
        if (refusedSpawn >= spawned && refusedSpawn - spawned < wrapped.Size()) {
            wrapped[refusedSpawn - spawned].prepare = &refusal;
        }

        ++spawnCalls;
        spawned += spawns.Size();
        return TerrainChangeSink::SpawnActors(world, wrapped.View(), made);
    }

    Result<void> DestroyActors(World& world, Span<const ObjectHandle> actors) noexcept override {
        ++destroyCalls;
        destroyedActors += actors.Size();
        return TerrainChangeSink::DestroyActors(world, actors);
    }

    Result<void> AddComponents(World& world, Span<const TerrainComponentAdd> adds,
                               Span<ObjectHandle> added) noexcept override {
        ++addCalls;
        return TerrainChangeSink::AddComponents(world, adds, added);
    }

    Result<void> DestroyComponents(World& world,
                                   Span<const ObjectHandle> components) noexcept override {
        ++destroys;
        return TerrainChangeSink::DestroyComponents(world, components);
    }

    usize Calls() const noexcept {
        return spawnCalls + destroyCalls + addCalls + destroys;
    }

    usize refusedSpawn = NumericLimits<usize>::Max();
    usize spawned = 0;
    usize destroyedActors = 0;
    usize spawnCalls = 0;
    usize destroyCalls = 0;
    usize addCalls = 0;
    usize destroys = 0;
};

struct RegionScene : SculptScene {
    using SculptScene::SculptScene;

    const TerrainInfo& Info() noexcept {
        return *PartsInfo(GetWorld(), guid);
    }

    bool SetGrid(int32 size) noexcept {
        RegionSink sink;
        auto changed = ChangeTerrainGridSize(GetWorld(), guid, size, sink);
        return changed && changed.Value() && GetWorld().Settle().IsOk() && MergeWeights();
    }

    int32 Grid() noexcept {
        auto size = GetWorld().With<Terrain>(
            owner, [](Terrain& terrain) noexcept { return terrain.gridSizeInComponents; });
        CHECK(size);
        return size ? size.Value() : -1;
    }

    IntVec2 ProxyBase(IntVec2 key) noexcept {
        auto base = GetWorld().With<TerrainProxy>(
            Info().ComponentProxy(key),
            [](TerrainProxy& proxy) noexcept { return proxy.sectionBase; });
        CHECK(base);
        return base ? base.Value() : IntVec2();
    }

    // 모든 component가 격자 size에 맞는 region에 있고, 상대 위치도 맞는지다.
    bool FitsGrid(int32 size) noexcept {
        const TerrainRegionGrid grid{size};
        Array<ObjectHandle> components(TerrainAllocator());
        if (!Info().ComponentsInRowMajorOrder(components)) {
            return false;
        }

        for (const ObjectHandle component : components) {
            const IntVec2 key = *Info().ComponentKey(component);
            const IntVec2 base =
                size > 0 ? grid.SectionBaseOf(grid.CellOf(key), PartsQuads) : IntVec2();
            const bool isOwned = Info().ComponentProxy(key) == owner;
            auto placed =
                GetWorld().With<TerrainComponent>(component, [&](TerrainComponent& value) noexcept {
                    return value.RelativeTransform().translation ==
                           TerrainComponent::ExpectedRelativeLocation(value.sectionBase, base);
                });
            if (isOwned != (size == 0) || !(ProxyBase(key) == base) || !placed || !placed.Value() ||
                Info().FindCollisionComponent(key).IsNull()) {
                return false;
            }
        }

        return true;
    }

    template <class Change>
    void ChangeComponent(IntVec2 key, Change&& change) noexcept {
        CHECK(GetWorld().With<TerrainComponent>(Info().FindComponent(key), change));
    }

    template <class Change>
    void ChangeProxy(ObjectHandle proxy, Change&& change) noexcept {
        CHECK(GetWorld().With<TerrainProxy>(proxy, change));
    }

    bool Dig(int32 x, int32 y) noexcept {
        const uint8 full[] = {255};
        TerrainDiscardChangeSink discard;
        {
            auto edit = TerrainWorldEdit::Open(GetWorld(), guid, discard);
            const TerrainVertexRect rect{IntVec2(x, y), IntVec2(x, y)};
            if (!edit ||
                !edit.Value().Data().WriteWeights(base, EngineTerrainHoleLayerId, rect, full)) {
                return false;
            }
        }

        return Subsystem().RequestFullMerge(guid, TerrainMergeKind::Weightmap).IsOk() &&
               MergeWeights();
    }
};

// handle만 빼고 편집 소스와 병합 결과가 모두 같은지다.
bool RegionSameValues(const Array<PartsValues>& left, const Array<PartsValues>& right) noexcept {
    if (!PartsSame(left, right, false)) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (!PartsSameLayers(left[index], right[index])) {
            return false;
        }
    }

    return true;
}

} // namespace

TEST(Terrain_RegionGridCells) {
    constexpr TerrainRegionGrid Grid{3};
    CHECK(Grid.CellOf(IntVec2(0, 2)) == IntVec2(0, 0));
    CHECK(Grid.CellOf(IntVec2(3, 8)) == IntVec2(1, 2));
    // 음수에서도 내린다.
    CHECK(Grid.CellOf(IntVec2(-1, -3)) == IntVec2(-1, -1));
    CHECK(Grid.CellOf(IntVec2(-4, -7)) == IntVec2(-2, -3));
    CHECK(Grid.SectionBaseOf(IntVec2(-2, 1), 63) == IntVec2(-378, 189));
    CHECK(TerrainRegionGrid::IsValidSize(0) && TerrainRegionGrid::IsValidSize(256));
    CHECK(!TerrainRegionGrid::IsValidSize(-1) && !TerrainRegionGrid::IsValidSize(257));
    CHECK(!TerrainRegionGrid{}.HasRegions());
}

// 0 → 2 → 3 → 0으로 바꿔도 편집 소스와 병합 결과(높이, weight, 구멍), component의 값과 선택이
// 그대로다.
TEST(Terrain_RegionGridKeepsEverything) {
    RegionScene scene(5, 3, true, true);
    REQUIRE(scene.ready);
    REQUIRE(scene.PaintRock(scene.base, 9));
    REQUIRE(scene.Dig(16, 10));
    constexpr IntVec2 Marked(2, 1);
    constexpr IntVec2 Far(4, 2);
    scene.ChangeComponent(Marked, [&](TerrainComponent& component) noexcept {
        component.forcedLod = RegionForcedLod;
        CHECK(component.overrideMaterial.TryAssign(RegionMaterial, StringView()));
    });
    CHECK(scene.GetWorld().With<TerrainCollisionComponent>(
        scene.Info().FindCollisionComponent(Marked),
        [](TerrainCollisionComponent& pair) noexcept { pair.SetNeverDistanceCull(true); }));
    TerrainSelection& selection = *scene.Subsystem().FindSelection(scene.guid);
    const ObjectHandle picked[] = {scene.Info().FindComponent(Marked),
                                   scene.Info().FindComponent(Far)};
    REQUIRE(selection.SetComponents(picked));

    Array<PartsValues> before(TerrainAllocator());
    REQUIRE(PartsRead(scene.GetWorld(), scene.guid, before));
    struct Step {
        int32 size = 0;
        usize regions = 0;
    };

    for (const Step& step : {Step{2, 6}, Step{3, 2}, Step{0, 0}}) {
        REQUIRE(scene.SetGrid(step.size));
        CHECK(scene.Grid() == step.size && scene.Info().RegionCount() == step.regions);
        CHECK(scene.Info().Owner() == scene.owner && scene.FitsGrid(step.size));
        CHECK(scene.Info().CollisionComponentCount() == before.Size());
        Array<PartsValues> now(TerrainAllocator());
        REQUIRE(PartsRead(scene.GetWorld(), scene.guid, now));
        CHECK(RegionSameValues(before, now));
        scene.ChangeComponent(Marked, [&](TerrainComponent& component) noexcept {
            CHECK(component.forcedLod == RegionForcedLod);
            CHECK(component.overrideMaterial.asset == RegionMaterial);
        });
        CHECK(scene.GetWorld().With<TerrainCollisionComponent>(
            scene.Info().FindCollisionComponent(Marked),
            [](TerrainCollisionComponent& pair) noexcept { CHECK(pair.NeverDistanceCull()); }));
        CHECK(selection.ComponentCount() == 2);
        CHECK(selection.IsComponentSelected(scene.Info().FindComponent(Marked)) &&
              selection.IsComponentSelected(scene.Info().FindComponent(Far)));
        // region은 주인의 값으로 태어나 맞출 것이 없다.
        CHECK(scene.Info().ModifiedProxyCount() == 0);
    }

    CHECK(scene.logs.Warnings() == 0 && scene.logs.Errors() == 0);
}

// 새 region은 주인의 값을 받는다.
TEST(Terrain_RegionTakesOwnerValues) {
    RegionScene scene(2, 2, false);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const Name runtimeGrid = scene.fixture.Intern("Mountains");
    SoftObjectRef<Object> hlodLayer(TerrainAllocator());
    REQUIRE(hlodLayer.TryAssign(AssetId{Guid{0x4c41, 1}}, ""));
    REQUIRE(world.With<Terrain>(scene.owner, [&](Terrain& owner) noexcept -> Result<void> {
        owner.newRegionsSpatiallyLoaded = false;
        owner.castShadow = false;
        if (auto set = owner.SetRuntimeGrid(runtimeGrid); !set) {
            return set;
        }

        if (auto set = owner.SetIncludeInHlod(false); !set) {
            return set;
        }

        if (auto set = owner.SetHlodLayer(hlodLayer); !set) {
            return set;
        }

        return owner.SetLabel("Alps");
    }));
    REQUIRE(scene.SetGrid(1));
    REQUIRE(scene.Info().RegionCount() == 4);
    const ObjectHandle region = scene.Info().ComponentProxy(IntVec2(1, 0));
    REQUIRE(world.With<TerrainRegion>(region, [&](TerrainRegion& value) noexcept {
        CHECK(value.terrainGuid == scene.guid && value.sectionBase == IntVec2(PartsQuads, 0));
        CHECK(value.componentSizeQuads == PartsQuads && value.subsectionSizeQuads == PartsQuads);
        CHECK(value.numSubsections == 1 && !value.castShadow);
        CHECK(!value.IsSpatiallyLoaded() && value.RuntimeGrid() == runtimeGrid);
        CHECK(!value.IncludesInHlod() && value.HlodLayer() == hlodLayer);
        CHECK(value.Label() == StringView("Alps_Region_X1_Y0"));
        auto reference = value.terrain.ToRef(TerrainAllocator());
        REQUIRE(reference);
        CHECK(world.Resolve(reference.Value(), world.PersistentLevel()) == scene.owner);
    }));
}

// 돌리고 늘인 지형에서도 region에 든 component의 월드 자리는 주인이 가졌을 때와 같다.
TEST(Terrain_RegionPlacesWithOwner) {
    RegionScene scene(1, 1, false);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    TerrainCreateParams params = PartsParams(3, 2);
    params.location = Vec3d(1200.0, -340.0, 56.0);
    params.rotation = Rotator(0.0, 30.0, 0.0).ToQuaternion();
    params.scale = Vec3d(150.0, 250.0, 80.0);
    const Guid made = PartsCreate(world, params, {});
    REQUIRE(made != Guid{});
    const auto placeOf = [&](IntVec2 key) noexcept {
        auto place = world.With<TerrainComponent>(
            PartsInfo(world, made)->FindComponent(key),
            [](TerrainComponent& component) noexcept { return component.TryWorldTransform(); });
        CHECK(place);
        return place ? place.Value() : Transform::Identity();
    };
    constexpr IntVec2 Keys[] = {{0, 0}, {1, 1}, {2, 1}};
    Transform before[3];
    for (usize index = 0; index < 3; ++index) {
        before[index] = placeOf(Keys[index]);
    }

    TerrainDiscardChangeSink discard;
    REQUIRE(ChangeTerrainGridSize(world, made, 1, discard));
    REQUIRE(world.Settle());
    CHECK(PartsInfo(world, made)->RegionCount() == 6);
    for (usize index = 0; index < 3; ++index) {
        const Transform now = placeOf(Keys[index]);
        // 네 점이 같은 자리로 가면 위치, 회전, scale이 모두 같다.
        for (const Vec3d& point : {Vec3d(0.0, 0.0, 0.0), Vec3d(1.0, 0.0, 0.0), Vec3d(0.0, 1.0, 0.0),
                                   Vec3d(0.0, 0.0, 1.0)}) {
            const Vec3d moved = now.TransformPoint(point) - before[index].TransformPoint(point);
            CHECK(moved.Length() < RegionPlaceTolerance);
        }
    }

    CHECK(PartsInfo(world, made)->ModifiedProxyCount() == 0);
}

// region의 자리가 새 격자의 칸과 우연히 같아도 다시 쓰지 않는다. 그래서 이름이 새 칸과 맞는다.
// 조작은 대상의 수와 상관없이 구조 함수를 한 번씩만 부른다.
TEST(Terrain_RegionGridMakesNewRegions) {
    RegionScene scene(4, 1, false);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    REQUIRE(scene.SetGrid(1));
    const ObjectHandle old = scene.Info().ComponentProxy(IntVec2(2, 0));
    REQUIRE(scene.ProxyBase(IntVec2(2, 0)) == IntVec2(2 * PartsQuads, 0));

    RegionSink wider;
    REQUIRE(ChangeTerrainGridSize(world, scene.guid, 2, wider));
    REQUIRE(world.Settle());
    CHECK(wider.destroys == 1 && wider.spawnCalls == 1 && wider.destroyCalls == 1);
    CHECK(wider.addCalls == 0 && wider.spawned == 2 && wider.destroyedActors == 4);
    CHECK(!scene.Info().IsRegistered(old) && scene.Info().RegionCount() == 2);
    CHECK(scene.FitsGrid(2));
    REQUIRE(world.With<TerrainRegion>(
        scene.Info().ComponentProxy(IntVec2(3, 0)), [](TerrainRegion& region) noexcept {
            CHECK(region.sectionBase == IntVec2(2 * PartsQuads, 0));
            CHECK(region.Label().EndsWith(StringView("Region_X1_Y0")));
        }));

    RegionSink none;
    REQUIRE(ChangeTerrainGridSize(world, scene.guid, 0, none));
    REQUIRE(world.Settle());
    CHECK(none.destroys == 1 && none.addCalls == 1 && none.destroyCalls == 1);
    CHECK(none.spawnCalls == 0 && none.destroyedActors == 2);
    CHECK(scene.Info().RegionCount() == 0 && scene.FitsGrid(0));
}

// 옛 proxy에 구멍 머티리얼이 없었으면 지킬 방법이 없으므로 알린다. 구멍이 없는 component는 세지
// 않는다.
TEST(Terrain_RegionGridNotesHoleMaterial) {
    RegionScene scene(2, 1, true, true);
    REQUIRE(scene.ready);
    REQUIRE(scene.SetGrid(1));
    REQUIRE(scene.Dig(2, 2));
    scene.ChangeProxy(scene.owner, [](TerrainProxy& proxy) noexcept {
        CHECK(proxy.terrainHoleMaterial.TryAssign(RegionHoleMaterial, StringView()));
    });
    REQUIRE(scene.SetGrid(0));
    CHECK(scene.logs.ToolWarnings() == 1);
    CHECK(scene.logs.LastToolWarning().Contains(StringView("the holes of 1 components")));
}

// region마다 다른 머티리얼은 component의 덮어쓰기로 남아 보이는 것이 같다.
TEST(Terrain_RegionGridKeepsMaterials) {
    RegionScene scene(4, 1, false);
    REQUIRE(scene.ready);
    REQUIRE(scene.SetGrid(1));
    const auto setMaterial = [&](IntVec2 key, const AssetId& material) noexcept {
        scene.ChangeProxy(scene.Info().ComponentProxy(key), [&](TerrainProxy& proxy) noexcept {
            CHECK(proxy.terrainMaterial.TryAssign(material, StringView()));
        });
    };
    // 주인과 region 0만 RegionMaterial이고, 1은 LOD와 구멍까지 다르다. 2는 비어 있다.
    setMaterial(IntVec2(0, 0), RegionMaterial);
    scene.ChangeProxy(scene.owner, [&](TerrainProxy& proxy) noexcept {
        CHECK(proxy.terrainMaterial.TryAssign(RegionMaterial, StringView()));
    });
    setMaterial(IntVec2(1, 0), RegionFarMaterial);
    scene.ChangeProxy(
        scene.Info().ComponentProxy(IntVec2(1, 0)), [&](TerrainProxy& proxy) noexcept {
            TerrainPerLodMaterial far(TerrainAllocator());
            far.lodIndex = RegionFarLod;
            CHECK(far.material.TryAssign(RegionMaterial, StringView()));
            CHECK(proxy.perLodOverrideMaterials.TryPushBack(Move(far)));
            CHECK(proxy.terrainHoleMaterial.TryAssign(RegionHoleMaterial, StringView()));
        });
    // 이미 있던 덮어쓰기는 region의 것보다 앞서므로 그대로다.
    setMaterial(IntVec2(3, 0), RegionFarMaterial);
    scene.ChangeComponent(IntVec2(3, 0), [&](TerrainComponent& component) noexcept {
        CHECK(component.overrideMaterial.TryAssign(RegionHoleMaterial, StringView()));
    });
    REQUIRE(scene.SetGrid(0));
    scene.ChangeComponent(IntVec2(3, 0), [&](TerrainComponent& component) noexcept {
        CHECK(component.overrideMaterial.asset == RegionHoleMaterial);
        CHECK(component.perLodOverrideMaterials.IsEmpty());
    });
    scene.ChangeComponent(IntVec2(0, 0), [&](TerrainComponent& component) noexcept {
        CHECK(component.overrideMaterial.asset.IsNull());
        CHECK(component.overrideHoleMaterial.asset.IsNull());
    });
    scene.ChangeComponent(IntVec2(1, 0), [&](TerrainComponent& component) noexcept {
        CHECK(component.overrideMaterial.asset == RegionFarMaterial);
        CHECK(component.overrideHoleMaterial.asset == RegionHoleMaterial);
        REQUIRE(component.perLodOverrideMaterials.Size() == 1);
        CHECK(component.perLodOverrideMaterials[0].lodIndex == RegionFarLod);
        CHECK(component.perLodOverrideMaterials[0].material.asset == RegionMaterial);
    });
    scene.ChangeComponent(IntVec2(2, 0), [&](TerrainComponent& component) noexcept {
        CHECK(component.overrideMaterial.asset == EngineDefaultSurfaceMaterialId);
    });
}

TEST(Terrain_RegionGridNothingToChange) {
    RegionScene scene(2, 2, true);
    REQUIRE(scene.ready);
    REQUIRE(scene.SetGrid(2));
    RegionSink sink;
    auto same = ChangeTerrainGridSize(scene.GetWorld(), scene.guid, 2, sink);
    CHECK(same && !same.Value());
    CHECK(!scene.Subsystem().HasMergeRequests(scene.guid));
    CHECK(sink.Calls() == 0 && scene.logs.ToolWarnings() == 0);

    for (const int32 size : {-1, 257}) {
        auto refused = ChangeTerrainGridSize(scene.GetWorld(), scene.guid, size, sink);
        CHECK(!refused && refused.Error() == ErrorCode::InvalidArgument);
    }

    auto unknown = ChangeTerrainGridSize(scene.GetWorld(), RegionMaterial.value, 2, sink);
    CHECK(!unknown && unknown.Error() == ErrorCode::InvalidArgument);
    CHECK(sink.Calls() == 0 && scene.Grid() == 2);
    CHECK(scene.logs.ToolWarnings() == 3 && scene.logs.ToolErrors() == 0);
}

// 손으로 둔 region의 component도 새 격자의 region으로 간다. 비게 된 region은 없앤다.
TEST(Terrain_RegionOffGrid) {
    OpsScene scene(1, false, true);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    TerrainDiscardChangeSink discard;
    auto changed = ChangeTerrainGridSize(world, OpsTerrainGuid(), 2, discard);
    REQUIRE(changed && changed.Value());
    REQUIRE(world.Settle());
    const TerrainInfo* info = PartsInfo(world, OpsTerrainGuid());
    REQUIRE(info != nullptr);
    CHECK(info->RegionCount() == 1 && info->ComponentCount() == 2);
    CHECK(!info->IsRegistered(scene.region));
    CHECK(info->ComponentProxy(IntVec2(0, 0)) == info->RegionAt(0));
    CHECK(info->ComponentProxy(IntVec2(1, 0)) == info->RegionAt(0));
}

// 격자를 정한 새 지형은 처음부터 region이 component를 갖고, 병합 결과는 region 없는 것과 같다.
TEST(Terrain_CreateWithRegions) {
    RegionScene scene(1, 1, false);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    TerrainCreateParams params = PartsParams(3, 2);
    params.gridSizeInComponents = 2;
    params.label = StringView("Ridge");
    Array<uint16> heights(TerrainAllocator());
    REQUIRE(PartsHeights(params.sizing, heights));
    const Guid made = PartsCreate(world, params, heights.View());
    REQUIRE(made != Guid{});
    const TerrainInfo* info = PartsInfo(world, made);
    REQUIRE(info != nullptr);
    CHECK(info->RegionCount() == 2 && info->ComponentCount() == 6);
    CHECK(info->ComponentProxy(IntVec2(1, 1)) != info->Owner());
    CHECK(info->ComponentProxy(IntVec2(1, 1)) != info->ComponentProxy(IntVec2(2, 1)));
    CHECK(PartsMatchesFresh(world, made, 3, 2));

    params.gridSizeInComponents = 257;
    TerrainDiscardChangeSink discard;
    auto refused = CreateTerrain(world, params, heights.View(), discard);
    CHECK(!refused && refused.Error() == ErrorCode::InvalidArgument);
    CHECK(scene.logs.ToolWarnings() == 1 && scene.logs.ToolErrors() == 0);
}

// 둘째 region을 만들지 못하면 첫 region도, 주인도 남기지 않는다.
TEST(Terrain_CreateWithRegionsFailsWhole) {
    RegionScene scene(1, 1, false);
    REQUIRE(scene.ready);
    TerrainCreateParams params = PartsParams(3, 1);
    params.gridSizeInComponents = 1;
    RegionSink sink;
    sink.refusedSpawn = 2;
    auto created = CreateTerrain(scene.GetWorld(), params, {}, sink);
    CHECK(!created && created.Error() == ErrorCode::Cancelled);
    CHECK(sink.destroyedActors == 1);
    REQUIRE(scene.GetWorld().Settle());
    CHECK(scene.Subsystem().InfoCount() == 1);
    CHECK(scene.logs.ToolErrors() == 1);
}

TEST(Terrain_AddAndRemoveWithRegions) {
    RegionScene scene(2, 1, true);
    REQUIRE(scene.ready);
    REQUIRE(scene.SetGrid(2));
    World& world = scene.GetWorld();
    const ObjectHandle first = scene.Info().ComponentProxy(IntVec2(0, 0));
    // 하나는 있는 region에, 하나는 음수 칸의 새 region에 든다.
    RegionSink sink;
    const IntVec2 keys[] = {{0, 1}, {-1, 0}};
    Array<ObjectHandle> added(TerrainAllocator());
    REQUIRE(AddTerrainComponents(world, scene.guid, keys, sink, added));
    CHECK(added.Size() == 2 && sink.spawned == 1);
    REQUIRE(PartsMerge(world, scene.guid));
    CHECK(scene.FitsGrid(2) && scene.Info().RegionCount() == 2);
    CHECK(scene.Info().ComponentProxy(IntVec2(0, 1)) == first);
    CHECK(scene.ProxyBase(IntVec2(-1, 0)) == IntVec2(-2 * PartsQuads, 0));

    // 새 region의 하나뿐인 component를 지우면 region도 없어지고, 다른 region은 남는다.
    const ObjectHandle emptied = scene.Info().ComponentProxy(IntVec2(-1, 0));
    REQUIRE(scene.RemoveComponent(IntVec2(-1, 0)));
    REQUIRE(scene.RemoveComponent(IntVec2(0, 1)));
    REQUIRE(world.Settle());
    CHECK(scene.Info().RegionCount() == 1 && !scene.Info().IsRegistered(emptied));
    CHECK(scene.Info().IsRegistered(first) && scene.Info().ComponentCount() == 2);
    CHECK(PartsMatchesFresh(world, scene.guid, 2, 1));
}

// 크기를 바꾸면 옛 주인과 region이 모두 없어지고 새 격자로 나뉜다.
TEST(Terrain_ResizeWithRegions) {
    RegionScene scene(4, 2, true);
    REQUIRE(scene.ready);
    REQUIRE(scene.SetGrid(2));
    World& world = scene.GetWorld();
    const Guid old = scene.guid;
    TerrainResize resize{
        .subsectionSizeQuads = PartsQuads, .numSubsections = 2, .mode = TerrainResizeMode::Expand};
    resize.gridSizeInComponents = 257;
    auto refusal = CheckTerrainResize(world, old, resize);
    CHECK(refusal && refusal.Value() == TerrainResizeRefusal::InvalidGrid);

    // 14 quad component 2 × 1개다. 격자는 옛 지형의 것(2)이라 region은 하나다.
    resize.gridSizeInComponents = TerrainResize::KeepGridSize;
    TerrainDiscardChangeSink discard;
    auto kept = ResizeTerrain(world, old, resize, discard);
    REQUIRE(kept);
    REQUIRE(world.Settle());
    CHECK(PartsInfo(world, old) == nullptr && scene.Subsystem().InfoCount() == 1);
    auto guid = world.With<Terrain>(kept.Value(), [](Terrain& terrain) noexcept {
        CHECK(terrain.gridSizeInComponents == 2);
        return terrain.terrainGuid;
    });
    REQUIRE(guid);
    REQUIRE(PartsMerge(world, guid.Value()));
    const TerrainInfo* info = PartsInfo(world, guid.Value());
    REQUIRE(info != nullptr);
    CHECK(info->RegionCount() == 1 && info->ComponentCount() == 2);

    // 격자를 없애며 되돌리면 region이 없다.
    resize.numSubsections = 1;
    resize.gridSizeInComponents = 0;
    auto back = ResizeTerrain(world, guid.Value(), resize, discard);
    REQUIRE(back);
    REQUIRE(world.Settle());
    scene.guid = world
                     .With<Terrain>(back.Value(),
                                    [](Terrain& terrain) noexcept { return terrain.terrainGuid; })
                     .Value();
    REQUIRE(PartsMerge(world, scene.guid));
    CHECK(scene.Info().RegionCount() == 0 && scene.Info().ComponentCount() == 8);
    CHECK(PartsMatchesFresh(world, scene.guid, 4, 2));
    CHECK(scene.MergedHeight(20, 9) == PartsHeight(20, 9));
}

// 새 region을 만들지 못한 크기 바꾸기는 옛 지형을 그대로 둔다.
TEST(Terrain_ResizeWithRegionsFailsWhole) {
    RegionScene scene(4, 1, true);
    REQUIRE(scene.ready);
    REQUIRE(scene.SetGrid(1));
    TerrainResize resize{
        .subsectionSizeQuads = PartsQuads, .numSubsections = 2, .mode = TerrainResizeMode::Expand};
    RegionSink sink;
    sink.refusedSpawn = 2;
    auto resized = ResizeTerrain(scene.GetWorld(), scene.guid, resize, sink);
    CHECK(!resized && resized.Error() == ErrorCode::Cancelled);
    REQUIRE(scene.GetWorld().Settle());
    CHECK(scene.Subsystem().InfoCount() == 1);
    CHECK(scene.Info().RegionCount() == 4 && scene.Info().ComponentCount() == 4);
}

} // namespace rocks::test::terrain_sculpt_world::region_ops_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
