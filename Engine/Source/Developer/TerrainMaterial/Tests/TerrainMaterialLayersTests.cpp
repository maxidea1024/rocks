#include "TerrainMaterialGraphSceneTestSupport.h"

#include <Base/Compiler.h>
#include <Core/Error.h>
#include <Core/Text/NamePool.h>
#include <TerrainMaterial/Nodes/TerrainLayerSampleProperties.generated.h>
#include <TerrainMaterial/Nodes/TerrainLayerSwitchProperties.generated.h>
#include <TerrainMaterial/Nodes/TerrainLayerWeightProperties.generated.h>
#include <TerrainMaterial/TerrainMaterialHoles.h>
#include <TerrainMaterial/TerrainMaterialLayers.h>
#include <TerrainMaterial/TerrainMaterialNodes.h>

// 머티리얼이 쓰는 그래프를 보는 두 물음의 시험이다. 칠 layer 이름 모으기(Docs/Design/Terrain
// 7.9.6절): 네 노드, 연결하지 않은 노드, 겹치는 이름과 빈 이름, 읽지 못하는 노드, 함수와 instance가
// 덮은 머티리얼 layer, 틀린 객체. 구멍 노드 찾기(8.9.6절): 루트 그래프, 함수, instance, 덮은 layer.
namespace rocks::material_cook_test {

#if ROCKS_WITH_EDITOR_DATA
namespace {

constexpr Guid BrokenNodeId{LayerNodeSpace, 100};

// material의 layer 이름이 expected와 차례까지 같은지다.
bool Collects(MaterialGraphScene& scene, ObjectHandle material,
              Span<const StringView> expected) noexcept {
    Array<Name> found(scene.Memory());
    if (!CollectTerrainMaterialLayers(scene.set, material, *scene.set.Registry().Names(), found) ||
        found.Size() != expected.Size()) {
        return false;
    }

    for (usize index = 0; index < expected.Size(); ++index) {
        if (!(found[index] == scene.Intern(expected[index]))) {
            return false;
        }
    }

    return true;
}

bool HasMask(MaterialGraphScene& scene, ObjectHandle material) noexcept {
    const auto masked = HasTerrainVisibilityMask(scene.set, material);
    CHECK(masked);
    return masked && masked.Value();
}

} // namespace

// 노드는 모두 연결하지 않았다. 이름이 비었거나 읽지 못하는 노드는 건너뛴다.
TEST(TerrainMaterialLayers_CollectsNodeNames) {
    MaterialGraphScene scene;
    REQUIRE(scene.ready);
    CHECK(Collects(scene, scene.root, {}));
    REQUIRE(scene.EditRoot([&](nodegraph::GraphDocument& graph) noexcept {
        const StringView blended[] = {"Grass", "", "Rock"};
        return scene.AddBlend(graph, blended) &&
               scene.AddParameter<TerrainLayerWeightProperties>(graph, TerrainLayerWeightNodeType,
                                                                "gRASS") &&
               scene.AddParameter<TerrainLayerSampleProperties>(graph, TerrainLayerSampleNodeType,
                                                                "Mud") &&
               scene.AddParameter<TerrainLayerSwitchProperties>(graph, TerrainLayerSwitchNodeType,
                                                                "Sand") &&
               scene.AddParameter<TerrainLayerSwitchProperties>(graph, TerrainLayerSwitchNodeType,
                                                                "Rock");
    }));
    const StringView expected[] = {"Grass", "Rock", "Mud", "Sand"};
    CHECK(Collects(scene, scene.root, expected));
    // instance는 부모의 그래프를 쓴다.
    CHECK(Collects(scene, scene.parent, expected));

    REQUIRE(scene.EditRoot([&](nodegraph::GraphDocument& graph) noexcept {
        const TerrainLayerWeightProperties* none = nullptr;
        return scene.Scene().AddNode(graph, BrokenNodeId, TerrainLayerWeightNodeType, none) &&
               graph.graphs[0].nodes.Last().properties.bytes.TryPushBack(uint8{0xff}) &&
               scene.AddParameter<TerrainLayerWeightProperties>(graph, TerrainLayerWeightNodeType,
                                                                "Clay");
    }));
    const StringView more[] = {"Grass", "Rock", "Mud", "Sand", "Clay"};
    CHECK(Collects(scene, scene.root, more));
}

// 닫혀 있던 함수 패키지도 연다.
TEST(TerrainMaterialLayers_FollowsFunctions) {
    MaterialGraphScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.set.Find(asset_test::FixedId(FunctionIdValue)) == nullptr);
    REQUIRE(scene.EditRoot([&](nodegraph::GraphDocument& graph) noexcept {
        return scene.AddParameter<TerrainLayerWeightProperties>(graph, TerrainLayerWeightNodeType,
                                                                "Grass") &&
               scene.CallFunction(graph);
    }));
    const StringView expected[] = {"Grass", "Snow"};
    CHECK(Collects(scene, scene.root, expected));
    CHECK(Collects(scene, scene.parent, expected));
}

// 덮은 stack은 그 instance에만 있다.
TEST(TerrainMaterialLayers_FollowsInstanceLayers) {
    MaterialGraphScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.OverrideLayers());
    const StringView expected[] = {"Snow"};
    CHECK(Collects(scene, scene.parent, expected));
    CHECK(Collects(scene, scene.root, {}));
}

TEST(TerrainMaterialLayers_RejectsOtherObjects) {
    MaterialGraphScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.set.Open(asset_test::FixedId(BrickIdValue)));
    const ObjectHandle brick = editor_set_test::RepresentativeOf(scene.set, BrickIdValue);
    REQUIRE(!brick.IsNull());
    NamePool& names = *scene.set.Registry().Names();
    Array<Name> found(scene.Memory());
    REQUIRE(found.TryPushBack(scene.Intern("Old")));
    CHECK(CollectTerrainMaterialLayers(scene.set, brick, names, found).Error() ==
          ErrorCode::TypeMismatch);
    CHECK(found.IsEmpty());
    CHECK(CollectTerrainMaterialLayers(scene.set, {}, names, found).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(HasTerrainVisibilityMask(scene.set, brick).Error() == ErrorCode::TypeMismatch);
    CHECK(HasTerrainVisibilityMask(scene.set, {}).Error() == ErrorCode::InvalidArgument);
}

TEST(TerrainMaterialHoles_FindsMaskInRoot) {
    MaterialGraphScene scene;
    REQUIRE(scene.ready);
    CHECK(!HasMask(scene, scene.root));
    REQUIRE(scene.EditRoot([&](nodegraph::GraphDocument& graph) noexcept {
        return scene.AddParameter<TerrainLayerWeightProperties>(graph, TerrainLayerWeightNodeType,
                                                                "Grass");
    }));
    CHECK(!HasMask(scene, scene.root) && !HasMask(scene, scene.parent));
    REQUIRE(scene.EditRoot(
        [&](nodegraph::GraphDocument& graph) noexcept { return scene.AddMask(graph); }));
    CHECK(HasMask(scene, scene.root) && HasMask(scene, scene.parent));
}

TEST(TerrainMaterialHoles_FindsMaskInFunction) {
    MaterialGraphScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.EditRoot(
        [&](nodegraph::GraphDocument& graph) noexcept { return scene.CallFunction(graph); }));
    CHECK(HasMask(scene, scene.root) && HasMask(scene, scene.parent));
}

TEST(TerrainMaterialHoles_FindsMaskInInstanceLayers) {
    MaterialGraphScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.OverrideLayers());
    CHECK(HasMask(scene, scene.parent));
    CHECK(!HasMask(scene, scene.root));
}
#endif

} // namespace rocks::material_cook_test
