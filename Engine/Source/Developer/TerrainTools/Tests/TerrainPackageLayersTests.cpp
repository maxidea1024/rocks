// 에디터 패키지로 답하는 layer 소스 시험이다(Docs/Design/Terrain 14.7.5절 TN5g1 — 에디터 데이터
// 빌드): 섞기 값과 충돌 값이 에셋과 같음(에디터 전용 최소 weight 포함), 다른 pool의 이름, 물리 재질
// 유무와 값, 색인에 없는 id, 다른 클래스, 범위 밖 값, 실패하면 out 그대로, 이 소스로 병합한 World.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../AssetDatabase/Tests/EditorPackageSetTestSupport.h"

#include <AssetRuntime/PackageWriter.h>
#include <Core/Memory/SystemAllocator.h>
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
    CHECK(collision.physicalMaterial == OpsSand);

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

} // namespace rocks::test::terrain_edit_layer_ops::package_layers_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
