#include "TerrainCombinationSceneTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Error.h>
#include <Core/Text/NamePool.h>
#include <Material/MaterialFunction.generated.h>
#include <Material/MaterialFunction.h>
#include <TerrainMaterial/Nodes/TerrainBlendLayer.generated.h>
#include <TerrainMaterial/Nodes/TerrainLayerBlendProperties.generated.h>
#include <TerrainMaterial/Nodes/TerrainLayerSampleProperties.generated.h>
#include <TerrainMaterial/Nodes/TerrainLayerSwitchProperties.generated.h>
#include <TerrainMaterial/Nodes/TerrainLayerWeightProperties.generated.h>
#include <TerrainMaterial/TerrainMaterialHoles.h>
#include <TerrainMaterial/TerrainMaterialLayers.h>
#include <TerrainMaterial/TerrainMaterialModule.h>
#include <TerrainMaterial/TerrainMaterialNodes.h>

// 머티리얼이 쓰는 그래프를 보는 두 물음의 시험이다. 칠 layer 이름 모으기(Docs/Design/Terrain
// 7.9.6절): 네 노드, 연결하지 않은 노드, 겹치는 이름과 빈 이름, 읽지 못하는 노드, 함수와 instance가
// 덮은 머티리얼 layer, 틀린 객체. 구멍 노드 찾기(8.9.6절): 루트 그래프, 함수, instance, 덮은 layer.
namespace rocks::material_cook_test {

#if ROCKS_WITH_EDITOR_DATA
namespace {

constexpr usize LayerFunctionSlot = 3;
constexpr uint64 LayerNodeSpace = 0x7e44a1;
constexpr Guid BrokenNodeId{LayerNodeSpace, 100};
constexpr Guid LayerStackEntryId{LayerNodeSpace, 200};

// 원본 머티리얼을 열어 그 그래프를 바꾸는 장면이다. 함수 "FunctionLayer"는 칠 layer "Snow"와 구멍
// 노드를 쓴다.
struct LayerNameScene : CombinationScene {
    LayerNameScene() noexcept {
        ready = ready && RegisterTerrainMaterialTypes(Env().modules) && WriteFunction() &&
                set.Open(asset_test::FixedId(CombinationParentId));
        Scene().editing = &set.Registry();
        root = editor_set_test::RepresentativeOf(set, MaterialIdValue);
        parent = editor_set_test::RepresentativeOf(set, CombinationParentId);
        ready = ready && !root.IsNull() && !parent.IsNull();
    }

    ProcessorScene& Scene() noexcept {
        return source.variants.scene;
    }

    Name Intern(StringView text) noexcept {
        auto name = Scene().Editing().Names()->TryIntern(text);
        return name ? name.Value() : Name{};
    }

    bool WriteFunction() noexcept {
        const ObjectHandle function =
            Scene().MakeAsset<MaterialFunction>(FunctionIdValue, LayerFunctionSlot);
        const bool isBuilt = asset_test::WithBorrow<MaterialFunction>(
            source.Registry(), function, [&](MaterialFunction& value) noexcept {
                value.graph.domain = Intern("MaterialFunction");
                value.graph.mainGraph = FunctionGraphId;
                nodegraph::Graph main(source.Registry().ObjectAllocator());
                main.id = FunctionGraphId;
                return value.graph.graphs.TryPushBack(Move(main)) &&
                       AddParameter<TerrainLayerWeightProperties>(
                           value.graph, TerrainLayerWeightNodeType, "Snow") &&
                       AddMask(value.graph);
            });
        if (!isBuilt) {
            return false;
        }

        const Array<uint8> bytes = asset_test::Write(Memory(), source.Registry(),
                                                     Scene().packages[LayerFunctionSlot].Handle(),
                                                     asset_test::EditorOptions());
        return !bytes.IsEmpty() && project.files.AddFile("FunctionLayer.rasset", bytes.View()) &&
               project.Rebuild();
    }

    template <typename Properties>
    bool AddParameter(nodegraph::GraphDocument& graph, StringView type, StringView name) noexcept {
        Properties properties;
        properties.parameterName = Intern(name);
        return Scene().AddNode(graph, Guid{LayerNodeSpace, ++nodes}, type, &properties);
    }

    // 연결하지 않은 구멍 노드를 더한다. 속성이 없는 노드다.
    bool AddMask(nodegraph::GraphDocument& graph) noexcept {
        const TerrainLayerWeightProperties* none = nullptr;
        return Scene().AddNode(graph, Guid{LayerNodeSpace, ++nodes}, TerrainVisibilityMaskNodeType,
                               none);
    }

    bool HasMask(ObjectHandle material) noexcept {
        const auto masked = HasTerrainVisibilityMask(set, material);
        CHECK(masked);
        return masked && masked.Value();
    }

    // parent의 머티리얼 layer 하나를 함수 "FunctionLayer"로 덮는다.
    bool OverrideLayers() noexcept {
        ObjectRegistry& registry = set.Registry();
        if (!set.Open(asset_test::FixedId(FunctionIdValue))) {
            return false;
        }

        const ObjectHandle function = editor_set_test::RepresentativeOf(set, FunctionIdValue);
        return !function.IsNull() &&
               asset_test::WithBorrow<MaterialInstance>(
                   registry, parent, [&](MaterialInstance& value) noexcept {
                       const ObjectAccessContext access = set.Access();
                       auto at = registry.AddElement(access, parent, value.layerStack.layers);
                       if (!at) {
                           return false;
                       }

                       MaterialLayerEntry& layer = value.layerStack.layers[at.Value()];
                       layer.layerId = LayerStackEntryId;
                       value.overridesLayerStack = true;
                       return registry
                           .SetElementReference(access, parent, value.layerStack.layers, at.Value(),
                                                layer.layer, function)
                           .IsOk();
                   });
    }

    // 루트 그래프가 함수 "FunctionLayer"를 부른다.
    bool CallFunction(nodegraph::GraphDocument& graph) noexcept {
        material::FunctionCallProperties call(set.Registry().ObjectAllocator());
        call.materialFunction.assetId = asset_test::FixedId(FunctionIdValue);
        return Scene().AddNode(graph, CallNodeId, "Material.FunctionCall", &call);
    }

    bool AddBlend(nodegraph::GraphDocument& graph, Span<const StringView> names) noexcept {
        TerrainLayerBlendProperties properties(Memory());
        for (const StringView name : names) {
            TerrainBlendLayer layer;
            layer.id = Guid{LayerNodeSpace, ++nodes};
            layer.layerName = name.IsEmpty() ? Name{} : Intern(name);
            if (!properties.layers.TryPushBack(layer)) {
                return false;
            }
        }

        return Scene().AddNode(graph, Guid{LayerNodeSpace, ++nodes}, TerrainLayerBlendNodeType,
                               &properties);
    }

    template <typename Edit>
    bool EditRoot(Edit&& edit) noexcept {
        return asset_test::WithBorrow<Material>(
            set.Registry(), root, [&](Material& value) noexcept { return edit(value.graph); });
    }

    // material의 layer 이름이 expected와 차례까지 같은지다.
    bool Collects(ObjectHandle material, Span<const StringView> expected) noexcept {
        Array<Name> found(Memory());
        if (!CollectTerrainMaterialLayers(set, material, *set.Registry().Names(), found) ||
            found.Size() != expected.Size()) {
            return false;
        }

        for (usize index = 0; index < expected.Size(); ++index) {
            if (!(found[index] == Intern(expected[index]))) {
                return false;
            }
        }

        return true;
    }

    ObjectHandle root{};
    ObjectHandle parent{};
    uint64 nodes = 0;
};

} // namespace

// 노드는 모두 연결하지 않았다. 이름이 비었거나 읽지 못하는 노드는 건너뛴다.
TEST(TerrainMaterialLayers_CollectsNodeNames) {
    LayerNameScene scene;
    REQUIRE(scene.ready);
    CHECK(scene.Collects(scene.root, {}));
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
    CHECK(scene.Collects(scene.root, expected));
    // instance는 부모의 그래프를 쓴다.
    CHECK(scene.Collects(scene.parent, expected));

    REQUIRE(scene.EditRoot([&](nodegraph::GraphDocument& graph) noexcept {
        const TerrainLayerWeightProperties* none = nullptr;
        return scene.Scene().AddNode(graph, BrokenNodeId, TerrainLayerWeightNodeType, none) &&
               graph.graphs[0].nodes.Last().properties.bytes.TryPushBack(uint8{0xff}) &&
               scene.AddParameter<TerrainLayerWeightProperties>(graph, TerrainLayerWeightNodeType,
                                                                "Clay");
    }));
    const StringView more[] = {"Grass", "Rock", "Mud", "Sand", "Clay"};
    CHECK(scene.Collects(scene.root, more));
}

// 닫혀 있던 함수 패키지도 연다.
TEST(TerrainMaterialLayers_FollowsFunctions) {
    LayerNameScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.set.Find(asset_test::FixedId(FunctionIdValue)) == nullptr);
    REQUIRE(scene.EditRoot([&](nodegraph::GraphDocument& graph) noexcept {
        return scene.AddParameter<TerrainLayerWeightProperties>(graph, TerrainLayerWeightNodeType,
                                                                "Grass") &&
               scene.CallFunction(graph);
    }));
    const StringView expected[] = {"Grass", "Snow"};
    CHECK(scene.Collects(scene.root, expected));
    CHECK(scene.Collects(scene.parent, expected));
}

// 덮은 stack은 그 instance에만 있다.
TEST(TerrainMaterialLayers_FollowsInstanceLayers) {
    LayerNameScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.OverrideLayers());
    const StringView expected[] = {"Snow"};
    CHECK(scene.Collects(scene.parent, expected));
    CHECK(scene.Collects(scene.root, {}));
}

TEST(TerrainMaterialLayers_RejectsOtherObjects) {
    LayerNameScene scene;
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
    LayerNameScene scene;
    REQUIRE(scene.ready);
    CHECK(!scene.HasMask(scene.root));
    REQUIRE(scene.EditRoot([&](nodegraph::GraphDocument& graph) noexcept {
        return scene.AddParameter<TerrainLayerWeightProperties>(graph, TerrainLayerWeightNodeType,
                                                                "Grass");
    }));
    CHECK(!scene.HasMask(scene.root) && !scene.HasMask(scene.parent));
    REQUIRE(scene.EditRoot(
        [&](nodegraph::GraphDocument& graph) noexcept { return scene.AddMask(graph); }));
    CHECK(scene.HasMask(scene.root) && scene.HasMask(scene.parent));
}

TEST(TerrainMaterialHoles_FindsMaskInFunction) {
    LayerNameScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.EditRoot(
        [&](nodegraph::GraphDocument& graph) noexcept { return scene.CallFunction(graph); }));
    CHECK(scene.HasMask(scene.root) && scene.HasMask(scene.parent));
}

TEST(TerrainMaterialHoles_FindsMaskInInstanceLayers) {
    LayerNameScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.OverrideLayers());
    CHECK(scene.HasMask(scene.parent));
    CHECK(!scene.HasMask(scene.root));
}
#endif

} // namespace rocks::material_cook_test
