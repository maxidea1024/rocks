// 지형 충돌 component 쿠킹 시험이다(Docs/Design/Terrain 9.7.4절 TN12a3): 쿠킹한 body의 ray와 질의 =
// 에디터의 것, 물리 재질과 layer info를 고치면 키와 값이 바뀜, 읽지 못한 재질의 경고, 거부와 손상.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include "../../AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../../AssetDatabase/Tests/EditorPackageSetTestSupport.h"

#include <AssetCooker/CookProcessor.h>
#include <AssetNugget/NuggetKey.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Transform.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <Object/CookedLevelData.h>
#include <Object/NativeEditData.h>
#include <Physics/PhysicsWorldSubsystem.h>
#include <PhysicsAssets/PhysicalMaterial.generated.h>
#include <PhysicsAssets/PhysicsAssetsTypes.h>
#include <TargetProfiles/TargetProfile.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Components/TerrainCollisionComponent.generated.h>
#include <Terrain/Components/TerrainCollisionData.h>
#include <Terrain/Components/TerrainCookedCollisionData.h>
#include <Terrain/Edit/TerrainCollisionMap.h>
#include <Terrain/Layers/TerrainLayerInfo.generated.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <Terrain/TerrainModule.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/Collision/TerrainCollisionBuild.h>
#include <TerrainTools/Cook/TerrainCollisionDataCooker.h>
#include <TerrainTools/RenderData/TerrainRenderData.h>
#include <TerrainTools/World/TerrainPackageLayers.h>
#include <TestSupport/Test.h>
#include <World/Physics/BodyGeometry.h>
#include <World/Physics/HeightfieldData.h>
#include <World/Physics/HitResult.h>
#include <World/Physics/QueryFilter.h>
#include <World/Physics/QueryParams.h>
#include <World/Physics/WorldCollision.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/World.h>

#include "../../../Runtime/Terrain/Tests/TerrainWorldTestSupport.h"

namespace rocks::test::terrain_collision_cook_tests_file {

using namespace rocks::editor_set_test;

namespace {

constexpr uint64 CookStoneId = 5601;
constexpr uint64 CookIceId = 5602;
constexpr uint64 CookGrassId = 5603;
constexpr uint64 CookRockId = 5604;
constexpr uint64 CookMissingId = 5605;
constexpr float CookStoneFriction = 0.75f;
constexpr float CookStoneNewFriction = 0.25f;
constexpr float CookIceFriction = 0.0625f;

constexpr Guid CookTerrainGuid{0x434f4f4b434f4c4cull, 1};
constexpr int32 CookQuads = 7;
constexpr int32 CookSimpleQuads = 3;
constexpr double CookRootScale = 100.0;
constexpr int32 CookUnitsPerQuad = 128;
constexpr double CookTraceTop = 5000.0;
constexpr double CookTolerance = 0.01;
// 물리의 float 접점과 double 기대값의 허용 오차다(cm).
constexpr double CookTraceTolerance = 0.05;
// componentLayerInfos의 번호다.
constexpr uint8 CookGrassLayer = 0;
constexpr uint8 CookHoleLayer = 1;
constexpr uint8 CookRockLayer = 2;
constexpr IntVec2 CookGrassCell{1, 1};
constexpr IntVec2 CookHoleCell{3, 3};
constexpr IntVec2 CookUnpaintedCell{5, 5};
constexpr IntVec2 CookNumberedCell{2, 1};
// 헤더의 판 번호 자리다.
constexpr usize CookVersionOffset = 4;

const QueryFilter CookStaticBodies =
    QueryFilter::ByObjectTypes(CollisionObjectTypeBit(CollisionChannel::WorldStatic));

// 저장된 데이터다. 앞 세 줄은 Grass, 나머지는 Rock이고 한 칸은 구멍, 한 칸은 칠하지 않았다. 칸
// 재질은 아직 정하지 않았다(모두 엔진 기본 재질).
TerrainCollisionData CookStoredData() noexcept {
    TerrainCollisionData data(TerrainAllocator());
    data.collisionSizeQuads = CookQuads;
    data.simpleCollisionSizeQuads = CookSimpleQuads;
    data.cachedLocalBox = Box<double>(Vec3d(0.0, 0.0, -1.0), Vec3d(CookQuads, CookQuads, 20.0));
    (void)data.componentLayerInfos.TryPushBack(FixedId(CookGrassId));
    (void)data.componentLayerInfos.TryPushBack(EngineTerrainHoleLayerId);
    (void)data.componentLayerInfos.TryPushBack(FixedId(CookRockId));
    for (int32 y = 0; y <= CookQuads; ++y) {
        for (int32 x = 0; x <= CookQuads; ++x) {
            (void)data.heights.TryPushBack(static_cast<uint16>(
                HeightfieldZeroHeight + x * CookUnitsPerQuad + (x * y) % 5 * 40));
            uint8 layer = y < 3 ? CookGrassLayer : CookRockLayer;
            if (IntVec2(x, y) == CookHoleCell) {
                layer = CookHoleLayer;
            } else if (IntVec2(x, y) == CookUnpaintedCell) {
                layer = TerrainCollisionNoDominantLayer;
            }

            (void)data.dominantLayers.TryPushBack(layer);
        }
    }

    for (int32 y = 0; y <= CookSimpleQuads; ++y) {
        for (int32 x = 0; x <= CookSimpleQuads; ++x) {
            (void)data.simpleHeights.TryPushBack(
                static_cast<uint16>(HeightfieldZeroHeight + (9 + x + y) * CookUnitsPerQuad));
            (void)data.simpleDominantLayers.TryPushBack(y == 0 ? CookGrassLayer : CookRockLayer);
        }
    }

    const usize cells = data.ComplexCellCount() + data.SimpleCellCount();
    (void)data.cellMaterials.TryResize(cells);
    (void)data.materials.TryPushBack(BodyMaterial{});
    return data;
}

// 저장된 데이터에 머티리얼 출력의 번호를 더한다. Grass 칸 하나는 Ice, 구멍은 구멍 그대로, 칸
// CookNumberedCell은 비운 출력, 나머지는 0이다.
void CookAddOutputs(TerrainCollisionData& data) noexcept {
    CHECK(data.outputMaterials.TryPushBack(FixedId(CookIceId)));
    CHECK(data.outputMaterials.TryPushBack(AssetId{}));
    CHECK(data.outputNumbers.TryResize(data.heights.Size()));
    CHECK(data.simpleOutputNumbers.TryResize(data.simpleHeights.Size()));
    const auto vertex = [](IntVec2 cell) noexcept {
        return static_cast<usize>(cell.y * (CookQuads + 1) + cell.x);
    };
    data.outputNumbers[vertex(CookGrassCell)] = 1;
    data.outputNumbers[vertex(CookHoleCell)] = 1;
    data.outputNumbers[vertex(CookNumberedCell)] = 2;
    for (uint8& number : data.simpleOutputNumbers) {
        number = 1;
    }

    data.mapHash.bytes[0] = 1;
}

// 쿠킹 실행기의 의존 열기다.
class CookPackages final : public CookDependencyOpener {
public:
    explicit CookPackages(EditorPackageSet& set) noexcept : set_(set) {
    }

    Result<ObjectHandle> Open(AssetId id, AssetDiagnostic* failure) noexcept override {
        ++opened;
        if (id == failingId) {
            return Result<ObjectHandle>::Failure(failingError);
        }

        return set_.Open(id, nullptr, failure);
    }

    uint32 opened = 0;
    // 열지 못하는 에셋(null이면 없다)과 그 오류다.
    AssetId failingId;
    ErrorCode failingError = ErrorCode::IoError;

private:
    EditorPackageSet& set_;
};

// 물리 재질 둘, layer info 둘(Grass는 Stone을 쓰고 Rock은 물리 재질이 없다)과 충돌 component 하나의
// 지형이다.
struct CookScene {
    CookScene(AssetEnv& env, Sources& sources) noexcept
        : assets(env, sources), physics(PhysicsWorldSubsystem::Type()),
          fixture(WorldKind::Editor, true, true, nullptr, &physics), packages(assets.set),
          bytes(TerrainAllocator()), warnings(env.allocator), profile(env.allocator) {
        ready = assets.ready && fixture.Ready() &&
                Create(env, "/Game/Stone", GeneratedType<PhysicalMaterial>::Id(), CookStoneId) &&
                Create(env, "/Game/Ice", GeneratedType<PhysicalMaterial>::Id(), CookIceId) &&
                Create(env, "/Game/Grass", GeneratedType<TerrainLayerInfo>::Id(), CookGrassId) &&
                Create(env, "/Game/Rock", GeneratedType<TerrainLayerInfo>::Id(), CookRockId) &&
                SaveFriction(CookStoneId, CookStoneFriction) &&
                SaveFriction(CookIceId, CookIceFriction) && SaveGrassMaterial(CookStoneId) &&
                Save(CookRockId) && Spawn().IsOk();
        context.allocator = &env.allocator;
        context.warnings = &warnings;
        context.profile = &profile;
        context.registry = &assets.set.Registry();
        context.access = assets.set.Access();
        context.dependencies = &packages;
        context.index = &assets.project.index;
    }

    bool Create(AssetEnv& env, StringView path, const TypeId& type, uint64 id) noexcept {
        auto logical = ParseLogicalPath(env.allocator, path);
        return logical && assets.set.Create(logical.Value(), type, FixedId(id)).IsOk();
    }

    bool Save(uint64 id) noexcept {
        return assets.set.Save(FixedId(id), assets.lock, EditorSaveOptions{}).IsOk();
    }

    // 연 패키지의 마찰만 바꾼다(저장하지 않는다).
    bool SetFriction(uint64 id, float friction) noexcept {
        return asset_test::WithBorrow<PhysicalMaterial>(
            assets.set.Registry(), RepresentativeOf(assets.set, id),
            [friction](PhysicalMaterial& value) noexcept {
                value.friction = friction;
                return true;
            });
    }

    bool SaveFriction(uint64 id, float friction) noexcept {
        return SetFriction(id, friction) && Save(id);
    }

    bool SaveGrassMaterial(uint64 material) noexcept {
        ObjectRegistry& registry = assets.set.Registry();
        const ObjectHandle layer = RepresentativeOf(assets.set, CookGrassId);
        const ObjectHandle body = RepresentativeOf(assets.set, material);
        return asset_test::WithBorrow<TerrainLayerInfo>(
                   registry, layer,
                   [&](TerrainLayerInfo& value) noexcept {
                       return registry
                           .SetReference(assets.set.Access(), layer, value.physicalMaterial, body)
                           .IsOk();
                   }) &&
               Save(CookGrassId);
    }

    World& GetWorld() noexcept {
        return *fixture.world;
    }

    Result<void> Spawn() noexcept {
        World& world = GetWorld();
        auto spawned = world.SpawnActorDeferred<Terrain>();
        if (!spawned) {
            return Result<void>::Failure(spawned.Error());
        }

        owner = spawned.Value();
        auto root = world.With<TerrainProxy>(owner, [](TerrainProxy& proxy) noexcept {
            proxy.terrainGuid = CookTerrainGuid;
            proxy.componentSizeQuads = CookQuads;
            proxy.subsectionSizeQuads = CookQuads;
            proxy.numSubsections = 1;
            return proxy.SceneRootHandle();
        });
        if (!root) {
            return Result<void>::Failure(root.Error());
        }

        auto placed = world.With<SceneComponent>(root.Value(), [](SceneComponent& scene) noexcept {
            return scene.SetRelativeTransform(
                Transform(Quatd::Identity(), Vec3d::Zero(),
                          Vec3d(CookRootScale, CookRootScale, CookRootScale)));
        });
        if (!placed) {
            return placed;
        }

        auto added = world.AddComponent<TerrainCollisionComponent>(owner);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        component = added.Value();
        return world.FinishSpawning(owner);
    }

    // 에디터의 병합 처리처럼 지금의 에셋으로 칸 재질을 정해 component에 넣는다.
    Result<void> Merge(const AssetId& defaultMaterial = AssetId{}) noexcept {
        return MergeData(CookStoredData(), defaultMaterial);
    }

    Result<void> MergeData(TerrainCollisionData&& data,
                           const AssetId& defaultMaterial = AssetId{}) noexcept {
        TerrainPackageLayers layers(assets.set, *GetWorld().Objects().Names());
        if (auto built = TerrainCollisionBuild::RebuildMaterials(data, defaultMaterial, layers);
            !built) {
            return built;
        }

        return GetWorld().With<TerrainCollisionComponent>(
            component, [&](TerrainCollisionComponent& value) noexcept {
                return value.SetCollisionData(Move(data));
            });
    }

    bool SetDefaultMaterial(const AssetId& material) noexcept {
        return GetWorld()
            .With<TerrainProxy>(owner,
                                [&](TerrainProxy& proxy) noexcept {
                                    proxy.defaultPhysicalMaterial.asset = material;
                                })
            .IsOk();
    }

    // component가 레벨에 저장하는 byte를 행으로 만든다.
    LevelComponentCookInput Input() noexcept {
        bytes.Clear();
        CHECK(GetWorld().With<TerrainCollisionComponent>(
            component, [&](TerrainCollisionComponent& value) noexcept {
                NativeEditDataWriter writer(bytes, NativeEditDataPurpose::LevelSave);
                return value.WriteNativeEditData(writer);
            }));
        row.type = GeneratedType<TerrainCollisionComponent>::Id();
        row.bytes = bytes.View();
        LevelComponentCookInput input;
        input.row = &row;
        input.cookerType = row.type;
        input.registry = &GetWorld().Objects();
        input.access = GetWorld().Access();
        input.node = component;
        input.rows = Span<const LevelComponentCookRow>(&row, 1);
        input.index = &assets.project.index;
        return input;
    }

    Result<void> Cook(const LevelComponentCookInput& input, Array<uint8>& out) noexcept {
        out.Clear();
        warnings.Clear();
        ObjectAccessScope scope(input.access);
        return cooker.CookComponent(context, input, out);
    }

    Result<ContentHash> Key(const LevelComponentCookInput& input) noexcept {
        Array<uint8> buffer(TerrainAllocator());
        NuggetKeyWriter writer(buffer);
        ObjectAccessScope scope(input.access);
        if (auto written = cooker.WriteComponentKey(writer, input); !written) {
            return Result<ContentHash>::Failure(written.Error());
        }

        return writer.Finish();
    }

    Result<void> Read(Span<const uint8> cooked) noexcept {
        return ReadNodeCookedLevelData(GetWorld().Objects(), GetWorld().Access(), component,
                                       cooked);
    }

    // 칸 (x, y)의 재질이 쓰는 마찰이다(구멍이나 데이터 없음은 −1).
    double FrictionAt(IntVec2 cell) noexcept {
        auto found = GetWorld().With<TerrainCollisionComponent>(
            component, [&](TerrainCollisionComponent& value) noexcept {
                const TerrainCollisionData* data = value.CollisionData();
                if (data == nullptr) {
                    return -1.0;
                }

                const uint8 material =
                    data->cellMaterials[static_cast<usize>(cell.y * CookQuads + cell.x)];
                return material == HeightfieldHoleMaterial
                           ? -1.0
                           : static_cast<double>(data->materials[material].friction);
            });
        return found ? found.Value() : -1.0;
    }

    Optional<AssetId> MaterialAt(IntVec2 cell) noexcept {
        return fixture.Subsystem()->CollisionPhysicalMaterialAtLocation(
            CookTerrainGuid,
            Vec3d((cell.x + 0.5) * CookRootScale, (cell.y + 0.5) * CookRootScale, 0.0),
            TerrainHeightfieldSource::Complex);
    }

    SaveScene assets;
    TerrainTestLogs logs;
    WorldSubsystemType physics;
    TerrainTestWorld fixture;
    CookPackages packages;
    ObjectHandle owner{};
    ObjectHandle component{};
    Array<uint8> bytes;
    LevelComponentCookRow row;
    Array<CookDiagnostic> warnings;
    TargetProfile profile;
    CookContext context;
    TerrainCollisionDataCooker cooker;
    bool ready = false;
};

// 칸 하나를 위에서 본 값이다: body의 ray(복잡, 단순)와 데이터 질의(복잡, 단순).
struct CookProbe {
    bool hit[2] = {};
    double z[2] = {};
    AssetId material[2] = {};
    Optional<double> height[2];
    Optional<AssetId> heightMaterial[2];
};

CookProbe CookProbeCell(CookScene& scene, int32 x, int32 y) noexcept {
    const World& world = scene.GetWorld();
    const Vec3d top((x + 0.4) * CookRootScale, (y + 0.3) * CookRootScale, CookTraceTop);
    const Vec3d bottom(top.x, top.y, -CookTraceTop);
    CookProbe probe;
    for (usize kind = 0; kind < 2; ++kind) {
        QueryParams params;
        params.traceComplex = kind == 0;
        params.returnPhysicalMaterial = true;
        HitResult hit;
        probe.hit[kind] = LineTraceFirst(world, top, bottom, CookStaticBodies, params, hit);
        probe.z[kind] = probe.hit[kind] ? hit.impactPoint.z : 0.0;
        probe.material[kind] = probe.hit[kind] ? hit.physicalMaterial : AssetId{};
        const TerrainHeightfieldSource source =
            kind == 0 ? TerrainHeightfieldSource::Complex : TerrainHeightfieldSource::Simple;
        probe.height[kind] =
            scene.fixture.Subsystem()->CollisionHeightAtLocation(CookTerrainGuid, top, source);
        probe.heightMaterial[kind] = scene.fixture.Subsystem()->CollisionPhysicalMaterialAtLocation(
            CookTerrainGuid, top, source);
    }

    return probe;
}

bool CookSameProbe(const CookProbe& left, const CookProbe& right) noexcept {
    bool same = true;
    for (usize kind = 0; kind < 2; ++kind) {
        same = same && left.hit[kind] == right.hit[kind] &&
               math::Abs(left.z[kind] - right.z[kind]) <= CookTolerance &&
               left.material[kind] == right.material[kind] &&
               left.height[kind] == right.height[kind] &&
               left.heightMaterial[kind] == right.heightMaterial[kind];
    }

    return same;
}

bool CookSame(Span<const uint8> left, Span<const uint8> right) noexcept {
    bool same = left.Size() == right.Size();
    for (usize index = 0; same && index < left.Size(); ++index) {
        same = left[index] == right[index];
    }

    return same;
}

bool CookEnvironment(AssetEnv& env, Sources& sources) noexcept {
    return env.Ready() && RegisterPhysicsAssetsTypes(env.modules).IsOk() &&
           RegisterTerrainTypes(env.modules).IsOk() && MakeSources(env, sources);
}

// component가 내비에 내는 heightfield 하나다. 원소가 하나가 아니거나 샘플이 없으면 null이다.
SharedPtr<HeightfieldData> CookNavigationSamples(CookScene& scene) noexcept {
    SharedPtr<HeightfieldData> samples;
    (void)scene.GetWorld().With<PrimitiveComponent>(
        scene.component, [&](PrimitiveComponent& value) noexcept {
            BodyGeometry geometry(TerrainAllocator());
            if (value.BuildNavigationGeometry(geometry) && geometry.View().Size() == 1) {
                samples = geometry.View()[0].heightfield;
            }
        });
    return samples;
}

bool CookSameSamples(const HeightfieldData& a, const HeightfieldData& b) noexcept {
    if (a.sampleCount != b.sampleCount || !(a.sampleScale == b.sampleScale) ||
        a.heights.Size() != b.heights.Size() || a.cellMaterials.Size() != b.cellMaterials.Size()) {
        return false;
    }

    for (usize i = 0; i < a.heights.Size(); ++i) {
        if (a.heights[i] != b.heights[i]) {
            return false;
        }
    }

    for (usize i = 0; i < a.cellMaterials.Size(); ++i) {
        if ((a.cellMaterials[i] == HeightfieldHoleMaterial) !=
            (b.cellMaterials[i] == HeightfieldHoleMaterial)) {
            return false;
        }
    }

    return true;
}

} // namespace

// 쿠킹한 형상으로 만든 body의 ray와 질의가 칸마다 에디터와 같다.
TEST(TerrainTools_CookedCollisionMatchesTheEditor) {
    AssetEnv env;
    Sources sources(env.allocator);
    REQUIRE(CookEnvironment(env, sources));
    CookScene scene(env, sources);
    REQUIRE(scene.ready);
    REQUIRE(scene.Merge());
    CookProbe editor[CookQuads * CookQuads];
    usize hits = 0;
    for (int32 y = 0; y < CookQuads; ++y) {
        for (int32 x = 0; x < CookQuads; ++x) {
            CookProbe& probe = editor[y * CookQuads + x];
            probe = CookProbeCell(scene, x, y);
            hits += probe.hit[0] ? 1 : 0;
        }
    }

    // 구멍 한 칸만 비고 두 형상의 높이가 다르다(시험이 아무것도 재지 않는 일이 없게).
    CHECK(hits == static_cast<usize>(CookQuads * CookQuads - 1));
    const CookProbe& grass = editor[CookGrassCell.y * CookQuads + CookGrassCell.x];
    CHECK(grass.hit[1] && grass.z[1] > grass.z[0] + CookRootScale);
    CHECK(grass.material[0] == FixedId(CookStoneId));

    Array<uint8> first(TerrainAllocator());
    Array<uint8> second(TerrainAllocator());
    const LevelComponentCookInput input = scene.Input();
    // 내비에는 단순 형상 하나를 낸다.
    const SharedPtr<HeightfieldData> editorSamples = CookNavigationSamples(scene);
    REQUIRE(editorSamples && editorSamples->sampleCount == CookSimpleQuads + 1);
    REQUIRE(scene.Cook(input, first) && scene.Cook(input, second));
    CHECK(!first.IsEmpty() && CookSame(first.View(), second.View()));
    CHECK(scene.warnings.IsEmpty());
    REQUIRE(scene.Read(first.View()));
    for (int32 y = 0; y < CookQuads; ++y) {
        for (int32 x = 0; x < CookQuads; ++x) {
            if (!CookSameProbe(editor[y * CookQuads + x], CookProbeCell(scene, x, y))) {
                CHECK(x == -1 && y == -1);
            }
        }
    }

    // 쿠킹한 형상으로 돌아도 내비 샘플이 같다.
    const SharedPtr<HeightfieldData> cookedSamples = CookNavigationSamples(scene);
    REQUIRE(cookedSamples);
    CHECK(CookSameSamples(*editorSamples, *cookedSamples));

    CHECK(scene.FrictionAt(CookGrassCell) == CookStoneFriction);
    CHECK(scene.FrictionAt(CookHoleCell) == -1.0);

    // 읽지 못한 데이터는 남지 않는다.
    CHECK(scene.Read(Span<const uint8>(first.Data(), first.Size() - 1)).Error() ==
          ErrorCode::CorruptData);
    CHECK(!CookProbeCell(scene, CookGrassCell.x, CookGrassCell.y).hit[0]);
    CHECK(scene.logs.Errors() == 0 && scene.logs.ToolErrors() == 0);
    REQUIRE(scene.GetWorld().Shutdown());
}

// 레벨을 다시 저장하지 않아도, 물리 재질의 값이나 layer info의 물리 재질을 고치면 키가 바뀌고 다시
// 쿠킹한 결과에 새 값이 나온다. 관계없는 에셋은 키를 바꾸지 않는다.
TEST(TerrainTools_CookedCollisionFollowsMaterials) {
    AssetEnv env;
    Sources sources(env.allocator);
    REQUIRE(CookEnvironment(env, sources));
    CookScene scene(env, sources);
    REQUIRE(scene.ready);
    REQUIRE(scene.Merge());
    const LevelComponentCookInput input = scene.Input();
    auto original = scene.Key(input);
    REQUIRE(original);
    REQUIRE(scene.SaveFriction(CookIceId, CookIceFriction * 2.0f));
    auto unrelated = scene.Key(input);
    REQUIRE(unrelated);
    CHECK(unrelated.Value() == original.Value());

    Array<uint8> cooked(TerrainAllocator());
    REQUIRE(scene.SaveFriction(CookStoneId, CookStoneNewFriction));
    auto rougher = scene.Key(input);
    REQUIRE(rougher);
    CHECK(rougher.Value() != original.Value());
    REQUIRE(scene.Cook(input, cooked) && scene.Read(cooked.View()));
    CHECK(scene.FrictionAt(CookGrassCell) == CookStoneNewFriction);
    CHECK(scene.MaterialAt(CookGrassCell) == Optional<AssetId>(FixedId(CookStoneId)));

    REQUIRE(scene.SaveFriction(CookIceId, CookIceFriction));
    REQUIRE(scene.SaveGrassMaterial(CookIceId));
    auto swapped = scene.Key(input);
    REQUIRE(swapped);
    CHECK(swapped.Value() != rougher.Value());
    REQUIRE(scene.Cook(input, cooked) && scene.Read(cooked.View()));
    CHECK(scene.FrictionAt(CookGrassCell) == CookIceFriction);
    CHECK(scene.MaterialAt(CookGrassCell) == Optional<AssetId>(FixedId(CookIceId)));

    // proxy의 기본 물리 재질은 칠하지 않은 칸에 나온다.
    REQUIRE(scene.SetDefaultMaterial(FixedId(CookStoneId)));
    auto defaulted = scene.Key(input);
    REQUIRE(defaulted);
    CHECK(defaulted.Value() != swapped.Value());
    REQUIRE(scene.Cook(input, cooked) && scene.Read(cooked.View()));
    CHECK(scene.FrictionAt(CookUnpaintedCell) == CookStoneNewFriction);
    CHECK(scene.MaterialAt(CookUnpaintedCell) == Optional<AssetId>(FixedId(CookStoneId)));
    CHECK(scene.warnings.IsEmpty());

    // 형상을 만드는 설정은 레벨 키에 든다.
    const auto levelKey = [&]() noexcept {
        Array<uint8> buffer(TerrainAllocator());
        NuggetKeyWriter writer(buffer);
        auto entry = scene.assets.project.index.FindById(FixedId(CookGrassId));
        CHECK(entry &&
              scene.cooker.WriteLevelKey(writer, *entry.Value(), scene.assets.project.index));
        auto key = writer.Finish();
        CHECK(key);
        return key ? key.Value() : ContentHash{};
    };
    const ContentHash before = levelKey();
    PhysicsSettings settings;
    settings.collisionMarginFraction *= 0.5f;
    REQUIRE(scene.cooker.SetPhysicsSettings(settings));
    CHECK(levelKey() != before);
    REQUIRE(scene.GetWorld().Shutdown());
}

// 머티리얼 출력이 정한 물리 재질도 지금 에셋을 따른다. 쿠킹한 데이터에는 번호가 남지 않는다.
TEST(TerrainTools_CookedCollisionFollowsMaterialOutputs) {
    AssetEnv env;
    Sources sources(env.allocator);
    REQUIRE(CookEnvironment(env, sources));
    CookScene scene(env, sources);
    REQUIRE(scene.ready);
    TerrainCollisionData stored = CookStoredData();
    CookAddOutputs(stored);
    REQUIRE(scene.MergeData(Move(stored)));
    CHECK(scene.FrictionAt(CookGrassCell) == CookIceFriction);
    CHECK(scene.FrictionAt(CookHoleCell) == -1.0);
    // 번호가 0이면 칠한 Grass의 Stone이 아니라 기본 재질이다.
    CHECK(scene.MaterialAt(CookNumberedCell) == Optional<AssetId>(AssetId{}));
    CHECK(scene.MaterialAt(IntVec2(0, 0)) == Optional<AssetId>(AssetId{}));
    const CookProbe editor = CookProbeCell(scene, CookGrassCell.x, CookGrassCell.y);
    CHECK(editor.hit[0] && editor.material[0] == FixedId(CookIceId));
    CHECK(editor.hit[1] && editor.material[1] == FixedId(CookIceId));

    const LevelComponentCookInput input = scene.Input();
    auto original = scene.Key(input);
    REQUIRE(original);
    REQUIRE(scene.SaveFriction(CookIceId, CookStoneNewFriction));
    auto changed = scene.Key(input);
    REQUIRE(changed);
    CHECK(changed.Value() != original.Value());

    // 출력의 물리 재질을 읽으므로 기본 재질이 없어도 에셋을 열어야 한다.
    Array<uint8> cooked(TerrainAllocator());
    REQUIRE(scene.Cook(input, cooked));
    CHECK(scene.warnings.IsEmpty());
    auto parsed = TerrainCookedCollisionData::TryRead(cooked.View());
    REQUIRE(parsed);
    CHECK(parsed.Value().values.outputMaterials.IsEmpty() &&
          parsed.Value().values.outputNumbers.IsEmpty() &&
          parsed.Value().values.simpleOutputNumbers.IsEmpty());
    CHECK(parsed.Value().values.mapHash == ContentHash{});
    REQUIRE(scene.Read(cooked.View()));
    CHECK(scene.FrictionAt(CookGrassCell) == CookStoneNewFriction);
    CHECK(CookSameProbe(CookProbeCell(scene, CookGrassCell.x, CookGrassCell.y), editor));
    REQUIRE(scene.GetWorld().Shutdown());
}

// 머티리얼의 값으로 만든 충돌에 쏜 trace는 옮긴 높이와 출력의 물리 재질을 준다(4.7.4절).
TEST(TerrainTools_CollisionTraceSeesTheMaterialMap) {
    AssetEnv env;
    Sources sources(env.allocator);
    REQUIRE(CookEnvironment(env, sources));
    CookScene scene(env, sources);
    REQUIRE(scene.ready);
    auto texels = TerrainComponentTexels::Create(CookQuads, 1);
    REQUIRE(texels);
    const usize vertices = texels.Value().VertexCount();
    Array<uint16> heights(TerrainAllocator());
    Array<uint8> normals(TerrainAllocator());
    Array<uint8> chain(TerrainAllocator());
    Array<int16> offsets(TerrainAllocator());
    Array<uint8> numbers(TerrainAllocator());
    Array<AssetId> materials(TerrainAllocator());
    REQUIRE(heights.TryResize(vertices) && normals.TryResize(vertices) &&
            chain.TryResize(texels.Value().MipChainByteSize()) && offsets.TryResize(vertices) &&
            numbers.TryResize(vertices) && materials.TryPushBack(FixedId(CookIceId)));
    // 정점 x마다 한 칸 높이씩 오르는 경사다. 앞의 세 줄만 Ice다.
    constexpr usize IceRows = 3;
    for (usize vertex = 0; vertex < vertices; ++vertex) {
        const usize x = vertex % (CookQuads + 1);
        heights[vertex] = HeightfieldZeroHeight;
        offsets[vertex] = static_cast<int16>(x * CookUnitsPerQuad);
        numbers[vertex] = vertex / (CookQuads + 1) < IceRows ? 1 : 0;
    }

    REQUIRE(TerrainRenderData::BuildHeightmapMips(texels.Value(), heights.View(), normals.View(),
                                                  normals.View(), chain.View()));
    auto map =
        TerrainCollisionMap::TryCreate(CookQuads, Move(offsets), Move(numbers), Move(materials));
    REQUIRE(map && map.Value());
    TerrainCollisionBuildInput input;
    input.texels = texels.Value();
    input.heightmapMipChain = chain.View();
    input.cachedLocalBox = Box<double>(Vec3d(0.0, 0.0, -1.0), Vec3d(CookQuads, CookQuads, 1.0));
    input.map = map.Value().Get();
    TerrainCollisionData data(TerrainAllocator());
    TerrainPackageLayers layers(scene.assets.set, *scene.GetWorld().Objects().Names());
    REQUIRE(TerrainCollisionBuild::Build(input, layers, data));
    REQUIRE(scene.GetWorld().With<TerrainCollisionComponent>(
        scene.component, [&](TerrainCollisionComponent& value) noexcept {
            return value.SetCollisionData(Move(data));
        }));
    for (int32 y = 0; y < CookQuads; ++y) {
        for (int32 x = 0; x < CookQuads; ++x) {
            const CookProbe probe = CookProbeCell(scene, x, y);
            // CookProbeCell은 칸의 0.4 자리를 본다.
            CHECK(probe.hit[0] &&
                  math::Abs(probe.z[0] - (x + 0.4) * CookRootScale) <= CookTraceTolerance);
            CHECK(probe.material[0] ==
                  (y < static_cast<int32>(IceRows) ? FixedId(CookIceId) : AssetId{}));
        }
    }

    REQUIRE(scene.GetWorld().Shutdown());
}

// 이 레벨을 굽는 바깥 레벨의 키는 안쪽 레벨이 쓰는 물리 재질과 layer info의 수정을 따른다. 지형이
// 없는 레벨은 쓰는 것이 없다.
TEST(TerrainTools_CookedCollisionEmbeddedKeyFollowsMaterials) {
    AssetEnv env;
    Sources sources(env.allocator);
    REQUIRE(CookEnvironment(env, sources));
    CookScene scene(env, sources);
    REQUIRE(scene.ready);
    AssetIndexEntry level(env.allocator);
    for (const uint64 id : {CookGrassId, CookIceId, CookMissingId}) {
        REQUIRE(level.dependencies.TryPushBack(
            PackageDependencyEntry{FixedId(id), PackageDependencyKind::Soft, TypeId{}, false}));
    }

    const auto keyOf = [&]() noexcept {
        Array<uint8> buffer(TerrainAllocator());
        NuggetKeyWriter writer(buffer);
        CHECK(scene.cooker.WriteEmbeddedLevelKey(writer, level, scene.assets.project.index));
        auto key = writer.Finish();
        CHECK(key);
        return key ? key.Value() : ContentHash{};
    };
    const ContentHash plain = keyOf();
    REQUIRE(scene.SaveFriction(CookIceId, CookIceFriction * 2.0f));
    CHECK(keyOf() == plain);

    constexpr usize TypeTextBytes = 36;
    char storage[TypeTextBytes];
    FixedStringBuilder text{Span<char>(storage)};
    REQUIRE(text.TryAppendFormat("{}", GeneratedType<TerrainCollisionComponent>::Id()));
    PackageTag tag(env.allocator);
    REQUIRE(tag.key.TryAssign(LevelBodyTypeTagKey) && tag.value.TryAssign(text.View()) &&
            level.tags.TryPushBack(Move(tag)));
    const ContentHash first = keyOf();
    CHECK(first != plain && keyOf() == first);
    REQUIRE(scene.SaveFriction(CookIceId, CookIceFriction));
    const ContentHash second = keyOf();
    CHECK(second != first);
    // layer info가 쓰는 물리 재질이다.
    REQUIRE(scene.SaveFriction(CookStoneId, CookStoneNewFriction));
    const ContentHash third = keyOf();
    CHECK(third != second);
    REQUIRE(scene.SaveGrassMaterial(CookIceId));
    const ContentHash fourth = keyOf();
    CHECK(fourth != third);
    // 색인에 없는 의존도 키에 든다. 없음을 적지 않으면 나중에 생겨도 바깥 레벨이 옛 재질로 남는다.
    REQUIRE(level.dependencies.TryPushBack(PackageDependencyEntry{
        FixedId(CookMissingId + 1000), PackageDependencyKind::Soft, TypeId{}, false}));
    CHECK(keyOf() != fourth);
    REQUIRE(scene.GetWorld().Shutdown());
}

// 없는 물리 재질은 에디터처럼 엔진 기본 재질로 두고 알린다. 나머지는 실패한다: 있는데 읽지 못한
// 물리 재질, 충돌 데이터 없는 저장, 에셋을 열 수 없는 실행기, 없는 layer info, 손상되거나 새 판인
// byte.
TEST(TerrainTools_CookedCollisionRefusals) {
    AssetEnv env;
    Sources sources(env.allocator);
    REQUIRE(CookEnvironment(env, sources));
    CookScene scene(env, sources);
    REQUIRE(scene.ready);
    REQUIRE(scene.Merge());
    LevelComponentCookInput input = scene.Input();
    Array<uint8> out(TerrainAllocator());

    REQUIRE(scene.SetDefaultMaterial(FixedId(CookMissingId)));
    REQUIRE(scene.Cook(input, out));
    REQUIRE(scene.warnings.Size() == 1);
    CHECK(scene.warnings[0].warning &&
          scene.warnings[0].code == AssetDiagnosticCode::MissingDependency &&
          scene.warnings[0].related == FixedId(CookMissingId));
    REQUIRE(scene.Read(out.View()));
    CHECK(scene.FrictionAt(CookUnpaintedCell) == static_cast<double>(BodyMaterial{}.friction));

    // 기본 재질로 덮은 결과가 너겟에 남지 않는다. 다시 읽을 수 있으면 쿠킹된다.
    REQUIRE(scene.SetDefaultMaterial(FixedId(CookStoneId)));
    scene.packages.failingId = FixedId(CookStoneId);
    CHECK(scene.Cook(input, out).Error() == ErrorCode::IoError && out.IsEmpty());
    CHECK(scene.warnings.IsEmpty());
    // 있는 에셋이 자기 의존을 찾지 못한 NotFound도 없는 에셋이 아니다.
    scene.packages.failingError = ErrorCode::NotFound;
    CHECK(scene.Cook(input, out).Error() == ErrorCode::NotFound && out.IsEmpty());
    CHECK(scene.warnings.IsEmpty());
    scene.packages.failingId = AssetId{};
    CHECK(scene.Cook(input, out) && !out.IsEmpty());

    // 읽었지만 물리에 넣을 수 없는 값도 덮지 않는다.
    constexpr float InvalidFriction = -1.0f;
    REQUIRE(scene.SetFriction(CookStoneId, InvalidFriction));
    CHECK(scene.Cook(input, out).Error() == ErrorCode::CorruptData && out.IsEmpty());
    CHECK(scene.warnings.IsEmpty());
    REQUIRE(scene.SetFriction(CookStoneId, CookStoneFriction));
    REQUIRE(scene.SetDefaultMaterial(AssetId{}));

    scene.context.dependencies = nullptr;
    CHECK(scene.Cook(input, out).Error() == ErrorCode::NotReady && out.IsEmpty());
    scene.context.dependencies = &scene.packages;

    Array<uint8> stored(TerrainAllocator());
    REQUIRE(stored.TryAppend(scene.bytes.View()));
    scene.row.bytes = Span<const uint8>(stored.Data(), stored.Size() - 1);
    CHECK(scene.Cook(input, out).Error() == ErrorCode::CorruptData && out.IsEmpty());
    // 손상된 행도 키는 만든다. 실패는 쿠킹이 알린다.
    CHECK(scene.Key(input));
    stored[CookVersionOffset] = 0xff;
    scene.row.bytes = stored.View();
    CHECK(scene.Cook(input, out).Error() == ErrorCode::Unsupported);
    scene.row.bytes = {};
    CHECK(scene.Cook(input, out).Error() == ErrorCode::NotReady);
    CHECK(scene.Cook(input, out).Error() == ErrorCode::NotReady && out.IsEmpty());

    // 프로젝트에 없는 layer info다.
    TerrainCollisionData unknown = CookStoredData();
    unknown.componentLayerInfos[CookGrassLayer] = FixedId(CookMissingId);
    REQUIRE(scene.GetWorld().With<TerrainCollisionComponent>(
        scene.component, [&](TerrainCollisionComponent& value) noexcept {
            return value.SetCollisionData(Move(unknown));
        }));
    input = scene.Input();
    auto missing = scene.Cook(input, out);
    CHECK(missing.Error() == ErrorCode::NotFound && out.IsEmpty());
    REQUIRE(scene.GetWorld().Shutdown());
}

// 쿠킹 byte의 형식이다: 왕복, 헤더 손상, 잘림, 남는 byte.
TEST(TerrainTools_CookedCollisionFormat) {
    AssetEnv env;
    Sources sources(env.allocator);
    REQUIRE(CookEnvironment(env, sources));
    CookScene scene(env, sources);
    REQUIRE(scene.ready);
    REQUIRE(scene.Merge());
    Array<uint8> cooked(TerrainAllocator());
    REQUIRE(scene.Cook(scene.Input(), cooked));
    auto read = TerrainCookedCollisionData::TryRead(cooked.View());
    REQUIRE(read);
    CHECK(read.Value().complexShape && read.Value().simpleShape);
    CHECK(read.Value().values.componentLayerInfos.IsEmpty() &&
          read.Value().values.dominantLayers.IsEmpty());
    const TerrainCollisionData expected = CookStoredData();
    CHECK(read.Value().values.heights.Size() == expected.heights.Size());
    for (usize vertex = 0; vertex < expected.heights.Size(); ++vertex) {
        CHECK(read.Value().values.heights[vertex] == expected.heights[vertex]);
    }

    Array<uint8> again(TerrainAllocator());
    REQUIRE(read.Value().TryWrite(again));
    CHECK(CookSame(cooked.View(), again.View()));

    const auto error = [](Span<const uint8> bytes) noexcept {
        auto parsed = TerrainCookedCollisionData::TryRead(bytes);
        return parsed ? ErrorCode::None : parsed.Error();
    };
    for (usize length = 0; length < cooked.Size(); ++length) {
        if (error(Span<const uint8>(cooked.Data(), length)) != ErrorCode::CorruptData) {
            CHECK(false);
            break;
        }
    }

    const uint8 magic = cooked[0];
    cooked[0] = static_cast<uint8>(magic + 1);
    CHECK(error(cooked.View()) == ErrorCode::CorruptData);
    cooked[0] = magic;
    cooked[CookVersionOffset] = TerrainCookedCollisionData::Version + 1;
    CHECK(error(cooked.View()) == ErrorCode::Unsupported);
    cooked[CookVersionOffset] = TerrainCookedCollisionData::Version;
    REQUIRE(cooked.TryPushBack(uint8{0}));
    CHECK(error(cooked.View()) == ErrorCode::CorruptData);

    // 번호, 충돌 map의 해시, 우세 layer가 남은 값과 형상 없는 값은 쓰지 않는다.
    TerrainCollisionData& values = read.Value().values;
    again.Clear();
    values.mapHash.bytes[0] = 1;
    CHECK(read.Value().TryWrite(again).Error() == ErrorCode::InvalidArgument);
    values.mapHash = ContentHash{};
    REQUIRE(read.Value().TryWrite(again));
    REQUIRE(values.outputMaterials.TryPushBack(FixedId(CookIceId)) &&
            values.outputNumbers.TryResize(values.heights.Size()) &&
            values.simpleOutputNumbers.TryResize(values.simpleHeights.Size()));
    REQUIRE(values.Validate());
    again.Clear();
    CHECK(read.Value().TryWrite(again).Error() == ErrorCode::InvalidArgument);
    values.outputMaterials.Clear();
    values.outputNumbers.Clear();
    values.simpleOutputNumbers.Clear();
    read.Value().simpleShape.Reset();
    again.Clear();
    CHECK(read.Value().TryWrite(again).Error() == ErrorCode::InvalidArgument && again.IsEmpty());
    REQUIRE(scene.GetWorld().Shutdown());
}

} // namespace rocks::test::terrain_collision_cook_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
