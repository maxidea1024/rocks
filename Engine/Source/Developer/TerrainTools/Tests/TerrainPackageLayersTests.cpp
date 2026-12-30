// 에디터 패키지로 답하는 layer 소스 시험이다(Docs/Design/Terrain 14.7.5절 TN5g1 — 에디터 데이터
// 빌드): 섞기 값과 충돌 값이 에셋과 같음(에디터 전용 최소 weight 포함), 다른 pool의 이름, 물리 재질
// 유무와 값, 색인에 없는 id, 다른 클래스, 범위 밖 값, 실패하면 out 그대로, 이 소스로 병합한 World.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../AssetDatabase/Tests/EditorPackageSetTestSupport.h"

#include <AssetRuntime/PackageWriter.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/ObjectAccessContext.h>
#include <PhysicsAssets/PhysicalMaterial.generated.h>
#include <PhysicsAssets/PhysicsAssetsTypes.h>
#include <Terrain/Components/TerrainCollisionData.h>
#include <Terrain/Components/TerrainWeightmapAllocation.generated.h>
#include <Terrain/Layers/TerrainLayerInfo.generated.h>
#include <Terrain/World/TerrainInfo.h>
#include <TerrainTools/World/TerrainPackageLayers.h>

#include "TerrainEditLayerOpsTestSupport.h"

namespace rocks::test::terrain_edit_layer_ops::package_layers_tests_file {

namespace {

using asset_test::AssetEnv;
using asset_test::FixedId;

constexpr uint64 LayersStoneId = 0x7b10;
constexpr uint64 LayersMissingId = 0x7b11;
constexpr uint64 LayersBrokenId = 0x7b12;
constexpr float LayersGrassMinimum = 0.25f;
constexpr float LayersStoneFriction = 0.75f;
constexpr float LayersOutsideMinimum = 1.5f;
constexpr float LayersHardness = 0.75f;
constexpr LinearColor LayersUsageColor(0.25f, 0.5f, 0.125f, 1.0f);
// 이웃한 정점의 rock weight가 이만큼 벌어진다(256과 서로소).
constexpr usize LayersRockStep = 37;
constexpr StringView LayersGrassName = "Grass";
constexpr StringView LayersRockName = "Rock";
constexpr StringView LayersGroupName = "Ground";
// 이 이름은 World pool에만 먼저 넣는다. 두 pool의 토큰이 우연히 같아지지 않게 한다.
constexpr StringView LayersFillerName = "Filler";

// 에셋 패키지 넷(물리 재질 Stone, layer info Grass와 Rock과 값이 범위 밖인 Broken)과 그것을 여는
// 패키지 집합, 집합과 다른 이름 pool이다.
struct LayersScene {
    LayersScene() noexcept
        : project(env.allocator), set(env.allocator, editor_set_test::Config(env, project)),
          worldNames(env.allocator) {
        ready = env.Ready() && RegisterPhysicsAssetsTypes(env.modules).IsOk() &&
                RegisterTerrainTypes(env.modules).IsOk() && worldNames.Initialize().IsOk() &&
                worldNames.TryIntern(LayersFillerName).IsOk() && WriteAssets() &&
                project.Rebuild() && set.Initialize().IsOk();
    }

    ObjectRegistry& Source() noexcept {
        return *env.source;
    }

    bool Write(StringView file, const RootRef<Package>& package) noexcept {
        const Array<uint8> bytes = asset_test::Write(env.allocator, Source(), package.Handle(),
                                                     asset_test::EditorOptions());
        return !bytes.IsEmpty() && project.files.AddFile(file, bytes.View());
    }

    template <class Asset>
    ObjectHandle Make(const AssetId& id, RootRef<Package>& package) noexcept {
        auto made = NewPackage(Source(), Source().OwnerAccess(), id, PackageKind::Editor);
        if (!made) {
            return ObjectHandle{};
        }

        package = Move(made.Value());
        return asset_test::Make<Asset>(Source(), GeneratedType<Asset>::Id(), package.Handle(), "");
    }

    bool WriteLayer(StringView file, const AssetId& id, StringView name, float minimum,
                    ObjectHandle physical, RootRef<Package>& package) noexcept {
        const ObjectHandle layer = Make<TerrainLayerInfo>(id, package);
        auto layerName = env.names.TryIntern(name);
        auto group = env.names.TryIntern(LayersGroupName);
        if (layer.IsNull() || !layerName || !group) {
            return false;
        }

        const bool filled = asset_test::WithBorrow<TerrainLayerInfo>(
            Source(), layer, [&](TerrainLayerInfo& value) noexcept {
                value.layerName = layerName.Value();
                value.blendMethod = TerrainLayerBlendMethod::PremultipliedAlphaBlending;
                value.blendGroup = group.Value();
                value.minimumCollisionRelevanceWeight = minimum;
                value.hardness = LayersHardness;
                value.layerUsageDebugColor = LayersUsageColor;
                return physical.IsNull() || Source()
                                                .SetReference(Source().OwnerAccess(), layer,
                                                              value.physicalMaterial, physical)
                                                .IsOk();
            });
        return filled && Write(file, package);
    }

    bool WriteAssets() noexcept {
        const ObjectHandle stone = Make<PhysicalMaterial>(FixedId(LayersStoneId), packages[0]);
        PhysicalMaterial* material = asset_test::Pointer<PhysicalMaterial>(Source(), stone);
        if (material == nullptr) {
            return false;
        }

        material->friction = LayersStoneFriction;
        return Write("Stone.rasset", packages[0]) &&
               WriteLayer("Grass.rasset", OpsGrass, LayersGrassName, LayersGrassMinimum, stone,
                          packages[1]) &&
               WriteLayer("Rock.rasset", OpsRock, LayersRockName, 0.0f, ObjectHandle{},
                          packages[2]) &&
               WriteLayer("Broken.rasset", FixedId(LayersBrokenId), LayersRockName,
                          LayersOutsideMinimum, ObjectHandle{}, packages[3]);
    }

    AssetEnv env;
    editor_set_test::Project project;
    EditorPackageSet set;
    NamePool worldNames;
    RootRef<Package> packages[4];
    bool ready = false;
};

// LayersScene의 에셋과 같은 값을 손으로 적은 테이블이다.
class LayersTable final : public TerrainPaintLayerSource, public TerrainCollisionSource {
public:
    explicit LayersTable(NamePool& names) noexcept : names_(names) {
    }

    Result<void> Find(const AssetId& layerInfo, TerrainPaintLayerBlend& out) noexcept override {
        if (layerInfo != OpsGrass && layerInfo != OpsRock) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        auto name = names_.TryIntern(layerInfo == OpsGrass ? LayersGrassName : LayersRockName);
        auto group = names_.TryIntern(LayersGroupName);
        if (!name || !group) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        out = TerrainPaintLayerBlend{};
        out.layerInfo = layerInfo;
        out.layerName = name.Value();
        out.blendMethod = TerrainLayerBlendMethod::PremultipliedAlphaBlending;
        out.blendGroup = group.Value();
        return Result<void>::Success();
    }

    Result<void> FindLayer(const AssetId& layerInfo, TerrainCollisionLayer& out) noexcept override {
        if (layerInfo != OpsGrass && layerInfo != OpsRock) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        out = TerrainCollisionLayer{};
        if (layerInfo == OpsGrass) {
            out.minimumCollisionRelevanceWeight = LayersGrassMinimum;
            out.physicalMaterial = FixedId(LayersStoneId);
        }

        return Result<void>::Success();
    }

    Result<void> FindBodyMaterial(const AssetId& physicalMaterial,
                                  BodyMaterial& out) noexcept override {
        if (physicalMaterial != FixedId(LayersStoneId)) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        out = BodyMaterial{};
        out.source = physicalMaterial;
        out.friction = LayersStoneFriction;
        // 에셋의 필드는 float이라 기본값도 float을 거친 값이다.
        out.restitution = static_cast<float>(DefaultPhysicalMaterialRestitution);
        return Result<void>::Success();
    }

private:
    NamePool& names_;
};

// 병합할 지형이다. grass 위에 rock을 정점마다 다르게 칠해, 두 layer의 섞기와 우세 layer가 모두
// 결과에 드러난다.
void PaintRock(OpsScene& scene) noexcept {
    CHECK(scene.GetWorld().With<TerrainComponent>(
        scene.component, [](TerrainComponent& value) noexcept {
            TerrainComponentEditData* data = value.EditData();
            REQUIRE(data != nullptr);
            auto rock = data->layers[0].TryAddWeights(OpsRock, data->VertexCount());
            REQUIRE(rock);
            Array<uint8>& weights = rock.Value()->weights;
            for (usize vertex = 0; vertex < weights.Size(); ++vertex) {
                weights[vertex] = static_cast<uint8>(vertex * LayersRockStep);
            }
        }));
}

// scene의 높이, weight, 충돌을 layers와 collision으로 병합한다.
bool MergeLayers(OpsScene& scene, TerrainPaintLayerSource& layers,
                 TerrainCollisionSource& collision) noexcept {
    World& world = scene.GetWorld();
    return scene.Subsystem()
               .RequestFullMerge(OpsTerrainGuid(),
                                 TerrainMergeKind::Heightmap | TerrainMergeKind::Weightmap)
               .IsOk() &&
           TerrainWorldMerge::Process(world, OpsTerrainGuid(), layers, collision, world.Access())
               .IsOk();
}

template <class T>
void CheckSameValues(const Array<T>& left, const Array<T>& right) noexcept {
    REQUIRE(left.Size() == right.Size());
    usize different = 0;
    for (usize index = 0; index < left.Size(); ++index) {
        different += left[index] == right[index] ? 0 : 1;
    }

    CHECK(different == 0u);
}

const TerrainCollisionData* MergedCollision(OpsScene& scene) noexcept {
    const TerrainInfo* info = scene.Subsystem().FindInfo(OpsTerrainGuid());
    const TerrainCollisionData* data = nullptr;
    if (info != nullptr) {
        CHECK(scene.GetWorld().With<TerrainCollisionComponent>(
            info->FindCollisionComponent(IntVec2{0, 0}),
            [&](TerrainCollisionComponent& value) noexcept { data = value.CollisionData(); }));
    }

    return data;
}

} // namespace

TEST(TerrainPackageLayers_ReadsLayerAssets) {
    LayersScene scene;
    REQUIRE(scene.ready);
    TerrainPackageLayers layers(scene.set, scene.worldNames);

    TerrainPaintLayerBlend blend;
    REQUIRE(layers.Find(OpsGrass, blend));
    CHECK(blend.layerInfo == OpsGrass);
    CHECK(blend.blendMethod == TerrainLayerBlendMethod::PremultipliedAlphaBlending);
    CHECK(!blend.hole);
    // 이름은 World pool의 토큰이다. 집합 pool의 토큰은 여기서 읽을 수 없다.
    auto worldGrass = scene.worldNames.TryFind(LayersGrassName);
    auto worldGroup = scene.worldNames.TryFind(LayersGroupName);
    REQUIRE(worldGrass && worldGroup);
    CHECK(blend.layerName == worldGrass.Value());
    CHECK(blend.blendGroup == worldGroup.Value());

    TerrainCollisionLayer grass;
    REQUIRE(layers.FindLayer(OpsGrass, grass));
    CHECK(grass.minimumCollisionRelevanceWeight == LayersGrassMinimum);
    CHECK(grass.physicalMaterial == FixedId(LayersStoneId));
    TerrainCollisionLayer rock = grass;
    REQUIRE(layers.FindLayer(OpsRock, rock));
    CHECK(rock.minimumCollisionRelevanceWeight == 0.0f);
    CHECK(rock.physicalMaterial.IsNull());

    BodyMaterial stone;
    REQUIRE(layers.FindBodyMaterial(FixedId(LayersStoneId), stone));
    CHECK(stone.source == FixedId(LayersStoneId));
    CHECK(static_cast<float>(stone.friction) == LayersStoneFriction);

    auto hardness = layers.FindHardness(OpsRock);
    REQUIRE(hardness);
    CHECK(hardness.Value() == LayersHardness);
    auto color = layers.Find(OpsRock);
    REQUIRE(color);
    CHECK(color.Value() == LayersUsageColor);
}

// 집합과 World가 pool을 나눠 쓰면 토큰을 그대로 준다.
TEST(TerrainPackageLayers_SharedNamePool) {
    LayersScene scene;
    REQUIRE(scene.ready);
    TerrainPackageLayers layers(scene.set, scene.env.names);
    TerrainPaintLayerBlend blend;
    REQUIRE(layers.Find(OpsRock, blend));
    auto name = scene.env.names.TryFind(LayersRockName);
    REQUIRE(name);
    CHECK(blend.layerName == name.Value());
}

// 엔진 콜백처럼 다른 레지스트리의 문맥 안에서 불러도 읽고, 끝나면 그 문맥이 그대로다.
TEST(TerrainPackageLayers_ReadsInsideOtherContext) {
    constexpr ContextId Other{0x7b20, 1};
    LayersScene scene;
    REQUIRE(scene.ready);
    REQUIRE(!(scene.set.Access().context == Other));
    TerrainPackageLayers layers(scene.set, scene.worldNames);

    ObjectAccessScope scope(ObjectAccessContext{Other});
    TerrainPaintLayerBlend blend;
    CHECK(layers.Find(OpsGrass, blend));
    TerrainCollisionLayer collision;
    CHECK(layers.FindLayer(OpsGrass, collision));
    BodyMaterial stone;
    CHECK(layers.FindBodyMaterial(FixedId(LayersStoneId), stone));
    CHECK(layers.Find(OpsRock));
    CHECK(layers.FindHardness(OpsRock));
    auto current = ObjectAccessScope::Current();
    REQUIRE(current);
    CHECK(current.Value().context == Other);
}

// 실패는 오류 코드로 갈리고 out을 바꾸지 않는다.
TEST(TerrainPackageLayers_ReportsFailures) {
    LayersScene scene;
    REQUIRE(scene.ready);
    TerrainPackageLayers layers(scene.set, scene.worldNames);
    const AssetId stone = FixedId(LayersStoneId);

    TerrainPaintLayerBlend blend;
    blend.layerInfo = OpsSand;
    const auto findFails = [&](const AssetId& id, ErrorCode error) noexcept {
        auto found = layers.Find(id, blend);
        CHECK(!found && found.Error() == error);
        CHECK(blend.layerInfo == OpsSand);
    };
    findFails(FixedId(LayersMissingId), ErrorCode::NotFound);
    findFails(stone, ErrorCode::InvalidArgument);
    findFails(FixedId(LayersBrokenId), ErrorCode::InvalidArgument);

    TerrainCollisionLayer collision;
    collision.physicalMaterial = OpsSand;
    auto missingLayer = layers.FindLayer(FixedId(LayersMissingId), collision);
    CHECK(!missingLayer && missingLayer.Error() == ErrorCode::NotFound);
    auto wrongLayer = layers.FindLayer(stone, collision);
    CHECK(!wrongLayer && wrongLayer.Error() == ErrorCode::InvalidArgument);
    auto brokenLayer = layers.FindLayer(FixedId(LayersBrokenId), collision);
    CHECK(!brokenLayer && brokenLayer.Error() == ErrorCode::InvalidArgument);
    CHECK(collision.physicalMaterial == OpsSand);

    CHECK(layers.Find(FixedId(LayersMissingId)).Error() == ErrorCode::NotFound);
    CHECK(layers.Find(stone).Error() == ErrorCode::InvalidArgument);
    CHECK(layers.FindHardness(FixedId(LayersMissingId)).Error() == ErrorCode::NotFound);
    CHECK(layers.FindHardness(stone).Error() == ErrorCode::InvalidArgument);

    BodyMaterial body;
    body.source = OpsSand;
    auto wrongBody = layers.FindBodyMaterial(OpsGrass, body);
    CHECK(!wrongBody && wrongBody.Error() == ErrorCode::InvalidArgument);
    CHECK(body.source == OpsSand);
}

// 이 소스로 병합하면 배치 필드에 World pool의 이름이 적히고, 충돌 재질이 layer의 물리 재질이 된다.
TEST(TerrainPackageLayers_MergesWorldTerrain) {
    LayersScene assets;
    REQUIRE(assets.ready);
    OpsScene scene(1, true);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    NamePool* names = world.Objects().Names();
    REQUIRE(names != nullptr);
    TerrainPackageLayers layers(assets.set, *names);
    REQUIRE(scene.Subsystem().RequestFullMerge(OpsTerrainGuid(), TerrainMergeKind::Heightmap |
                                                                     TerrainMergeKind::Weightmap));
    REQUIRE(TerrainWorldMerge::Process(world, OpsTerrainGuid(), layers, layers, world.Access()));

    auto grassName = names->TryFind(LayersGrassName);
    REQUIRE(grassName);
    CHECK(world.With<TerrainComponent>(scene.component, [&](TerrainComponent& value) noexcept {
        REQUIRE(value.weightmapLayerAllocations.Size() == 1u);
        CHECK(value.weightmapLayerAllocations[0].layerInfo.asset == OpsGrass);
        CHECK(value.weightmapLayerAllocations[0].layerName == grassName.Value());
    }));

    const TerrainInfo* info = scene.Subsystem().FindInfo(OpsTerrainGuid());
    REQUIRE(info != nullptr);
    const ObjectHandle pair = info->FindCollisionComponent(IntVec2{0, 0});
    REQUIRE(!pair.IsNull());
    CHECK(
        world.With<TerrainCollisionComponent>(pair, [](TerrainCollisionComponent& value) noexcept {
            const TerrainCollisionData* data = value.CollisionData();
            REQUIRE(data != nullptr);
            bool found = false;
            for (const BodyMaterial& material : data->materials) {
                found = found || material.source == FixedId(LayersStoneId);
            }

            CHECK(found);
        }));
}

// 같은 값을 답하는 테이블로 병합한 것과 결과가 같다.
TEST(TerrainPackageLayers_MergesLikeTableSource) {
    LayersScene assets;
    REQUIRE(assets.ready);
    OpsScene packaged(1, true);
    OpsScene tabled(1, true);
    REQUIRE(packaged.ready && tabled.ready);
    PaintRock(packaged);
    PaintRock(tabled);
    TerrainPackageLayers layers(assets.set, *packaged.GetWorld().Objects().Names());
    LayersTable table(*tabled.GetWorld().Objects().Names());
    REQUIRE(MergeLayers(packaged, layers, layers));
    REQUIRE(MergeLayers(tabled, table, table));

    CHECK(packaged.GetWorld().With<TerrainComponent>(
        packaged.component, [&](TerrainComponent& left) noexcept {
            CHECK(tabled.GetWorld().With<TerrainComponent>(
                tabled.component, [&](TerrainComponent& right) noexcept {
                    REQUIRE(left.EditData() != nullptr && right.EditData() != nullptr);
                    const TerrainMergedData& a = left.EditData()->merged;
                    const TerrainMergedData& b = right.EditData()->merged;
                    CheckSameValues(a.heights, b.heights);
                    CheckSameValues(a.normalX, b.normalX);
                    CheckSameValues(a.normalY, b.normalY);
                    REQUIRE(a.weights.Size() == 2u && b.weights.Size() == 2u);
                    for (usize plane = 0; plane < a.weights.Size(); ++plane) {
                        CHECK(a.weights[plane].layerInfo == b.weights[plane].layerInfo);
                        CheckSameValues(a.weights[plane].weights, b.weights[plane].weights);
                    }
                }));
        }));

    const TerrainCollisionData* left = MergedCollision(packaged);
    const TerrainCollisionData* right = MergedCollision(tabled);
    REQUIRE(left != nullptr && right != nullptr);
    CHECK(!left->dominantLayers.IsEmpty());
    CHECK(left->SameAs(*right));
}

} // namespace rocks::test::terrain_edit_layer_ops::package_layers_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
