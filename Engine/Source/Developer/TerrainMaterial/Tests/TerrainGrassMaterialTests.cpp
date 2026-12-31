#include "TerrainMaterialGraphSceneTestSupport.h"

#include <AssetCooker/EditorDependencyOpener.h>
#include <Base/Compiler.h>
#include <Core/Error.h>
#include <Core/Hash/ContentHash.h>
#include <Material/MaterialAggregate.generated.h>
#include <Material/MaterialAggregate.h>
#include <Material/MaterialAggregateAttribute.generated.h>
#include <MaterialCook/MaterialCookGatherContext.h>
#include <MaterialSchema/MaterialNodeLibrary.h>
#include <MaterialSchema/Nodes/Functions/MaterialSampleProperties.generated.h>
#include <MaterialSchema/Nodes/Functions/MaterialSampleProperties.h>
#include <MaterialSchema/Nodes/MaterialAttributes/AggregateProperties.generated.h>
#include <MaterialSchema/Nodes/MaterialAttributes/AggregateProperties.h>
#include <PhysicsAssets/PhysicalMaterial.generated.h>
#include <PhysicsAssets/PhysicalMaterial.h>
#include <TerrainMaterial/Nodes/TerrainGrassInput.generated.h>
#include <TerrainMaterial/Nodes/TerrainGrassOutputProperties.generated.h>
#include <TerrainMaterial/Nodes/TerrainPhysicalMaterialInput.generated.h>
#include <TerrainMaterial/Nodes/TerrainPhysicalMaterialOutputProperties.generated.h>
#include <TerrainMaterial/TerrainGrassMaterial.h>

// 지형 머티리얼의 grass 이름, 물리 머티리얼과 해시의 시험이다(Docs/Design/Terrain 6.8.2절). 이름:
// 입력 순서와 번호, 겹친 이름과 빈 이름, 끈 노드, 함수와 instance가 덮은 layer, 번역이 부르지 않는
// 함수와 MaterialSample의 제외. 해시: 값, 그래프, aggregate의 칸을 따르고, 배치와 다른 필드에서
// 계산한 테이블은 따르지 않는다.
namespace rocks::material_cook_test {

#if ROCKS_WITH_EDITOR_DATA
namespace terrain_grass_material_tests_file {

namespace {

constexpr Guid GrassNodeId{LayerNodeSpace, 300};
constexpr Guid AggregateNodeId{LayerNodeSpace, 301};
constexpr Guid PhysicalNodeId{LayerNodeSpace, 302};
constexpr AssetId RockSurface{Guid{0x726f636b, 1}};
constexpr AssetId MudSurface{Guid{0x6d7564, 1}};
constexpr AssetId MeadowType{Guid{0x6d656164, 1}};
constexpr AssetId FernType{Guid{0x6665726e, 1}};
constexpr uint64 SampledMaterialId = 0x9c5;
constexpr uint64 GrassAggregateId = 0x9c6;

struct GrassEntry {
    StringView name;
    AssetId type{};
};

struct GrassMaterialScene : MaterialGraphScene {
    bool AddGrass(nodegraph::GraphDocument& graph, Span<const GrassEntry> entries) noexcept {
        TerrainGrassOutputProperties properties(Memory());
        for (const GrassEntry& entry : entries) {
            TerrainGrassInput input;
            input.id = Guid{LayerNodeSpace, ++nodes};
            input.name = entry.name.IsEmpty() ? Name{} : Intern(entry.name);
            input.grassType.assetId = entry.type;
            if (!properties.grassTypes.TryPushBack(input)) {
                return false;
            }
        }

        return Scene().AddNode(graph, GrassNodeId, TerrainGrassOutputNodeType, &properties);
    }

    bool AddPhysicalMaterials(nodegraph::GraphDocument& graph,
                              Span<const AssetId> materials) noexcept {
        TerrainPhysicalMaterialOutputProperties properties(Memory());
        for (const AssetId& material : materials) {
            TerrainPhysicalMaterialInput input;
            input.id = Guid{LayerNodeSpace, ++nodes};
            input.physicalMaterial.assetId = material;
            if (!properties.inputs.TryPushBack(input)) {
                return false;
            }
        }

        return Scene().AddNode(graph, PhysicalNodeId, TerrainPhysicalMaterialOutputNodeType,
                               &properties);
    }

    // material의 물리 머티리얼이 expected와 차례까지 같은지다.
    bool Surfaces(ObjectHandle material, Span<const AssetId> expected) noexcept {
        auto read = Read(material);
        if (!read || read.Value().physicalMaterials.Size() != expected.Size()) {
            return false;
        }

        for (usize index = 0; index < expected.Size(); ++index) {
            if (read.Value().physicalMaterials[index] != expected[index]) {
                return false;
            }
        }

        return true;
    }

    // 함수 "FunctionLayer"를 열어 그 그래프를 바꾼다.
    template <typename Edit>
    bool EditFunction(Edit&& edit) noexcept {
        if (!set.Open(asset_test::FixedId(FunctionIdValue))) {
            return false;
        }

        return asset_test::WithBorrow<MaterialFunction>(
            set.Registry(), editor_set_test::RepresentativeOf(set, FunctionIdValue),
            [&](MaterialFunction& value) noexcept { return edit(value.graph); });
    }

    // grass를 내는 다른 머티리얼을 프로젝트에 쓴다.
    bool WriteSampledMaterial(Span<const GrassEntry> entries) noexcept {
        ProcessorScene& scene = Scene();
        scene.editing = nullptr;
        const ObjectHandle material =
            scene.MakeAsset<Material>(SampledMaterialId, LayerFunctionSlot);
        const bool isBuilt = !material.IsNull() && scene.BuildGraph(material, false) &&
                             asset_test::WithBorrow<Material>(
                                 source.Registry(), material, [&](Material& value) noexcept {
                                     return AddGrass(value.graph, entries);
                                 });
        const Array<uint8> bytes =
            isBuilt ? asset_test::Write(Memory(), source.Registry(),
                                        scene.packages[LayerFunctionSlot].Handle(),
                                        asset_test::EditorOptions())
                    : Array<uint8>(Memory());
        scene.editing = &set.Registry();
        return !bytes.IsEmpty() && project.files.AddFile("Sampled.rasset", bytes.View()) &&
               project.Rebuild();
    }

    // 칸 "Weight" 하나를 가진 aggregate를 프로젝트에 쓰고 연다.
    bool WriteAggregate() noexcept {
        ProcessorScene& scene = Scene();
        scene.editing = nullptr;
        ObjectRegistry& registry = source.Registry();
        const ObjectHandle aggregate =
            scene.MakeAsset<MaterialAggregate>(GrassAggregateId, LayerFunctionSlot);
        const bool isBuilt = !aggregate.IsNull() &&
                             asset_test::WithBorrow<MaterialAggregate>(
                                 registry, aggregate, [&](MaterialAggregate& value) noexcept {
                                     auto name = registry.Names()->TryIntern("Weight");
                                     auto at = registry.AddElement(registry.OwnerAccess(),
                                                                   aggregate, value.attributes);
                                     if (!name || !at) {
                                         return false;
                                     }

                                     value.attributes[at.Value()].name = name.Value();
                                     return true;
                                 });
        const Array<uint8> bytes =
            isBuilt
                ? asset_test::Write(Memory(), registry, scene.packages[LayerFunctionSlot].Handle(),
                                    asset_test::EditorOptions())
                : Array<uint8>(Memory());
        scene.editing = &set.Registry();
        return !bytes.IsEmpty() && project.files.AddFile("Aggregate.rasset", bytes.View()) &&
               project.Rebuild() && set.Open(asset_test::FixedId(GrassAggregateId)).IsOk();
    }

    // 함수 "FunctionLayer"를 쓰는 layer다.
    material::LayerStackLayer FunctionLayer(uint64 id) noexcept {
        material::LayerStackLayer layer(Memory());
        layer.layerId = Guid{LayerNodeSpace, id};
        layer.layer.assetId = asset_test::FixedId(FunctionIdValue);
        return layer;
    }

    // 루트의 layer 노드를 지우고 layers로 다시 만든 뒤 grass 이름이 나오는지다.
    bool RootLayersGrow(Span<const material::LayerStackLayer> layers) noexcept {
        const bool isRemoved = EditRoot([](nodegraph::GraphDocument& graph) noexcept {
            Array<nodegraph::GraphNode>& list = graph.graphs[0].nodes;
            for (usize index = list.Size(); index-- > 0;) {
                if (list[index].id == RootLayersNodeId && !list.TryRemoveAt(index)) {
                    return false;
                }
            }

            return true;
        });
        CHECK(isRemoved && AddRootLayers(layers));
        auto read = Read(root);
        CHECK(read);
        return read && !read.Value().outputs.IsEmpty();
    }

    Result<TerrainGrassMaterial> Read(ObjectHandle material) noexcept {
        auto library = material::MaterialNodeLibrary::Get().Current();
        if (!library) {
            return Result<TerrainGrassMaterial>::Failure(library.Error());
        }

        uint64 opens = 0;
        EditorDependencyOpener opener(set, opens);
        return TerrainGrassMaterial::Read(
            {&set.Registry(), set.Access(), &opener, library.Value().Get()}, material);
    }

    // 읽은 해시다. 읽지 못하면 시험이 실패하고 0이다.
    ContentHash HashOf(ObjectHandle material) noexcept {
        auto read = Read(material);
        CHECK(read);
        return read ? read.Value().hash : ContentHash{};
    }

    // material의 grass 이름이 expected와 차례까지 같은지다.
    bool Outputs(ObjectHandle material, Span<const StringView> expected) noexcept {
        auto read = Read(material);
        if (!read || read.Value().outputs.Size() != expected.Size()) {
            return false;
        }

        for (usize index = 0; index < expected.Size(); ++index) {
            if (read.Value().outputs[index].name.View() != expected[index]) {
                return false;
            }
        }

        return true;
    }

    template <typename Edit>
    bool EditParent(Edit&& edit) noexcept {
        return asset_test::WithBorrow<MaterialInstance>(set.Registry(), parent,
                                                        static_cast<Edit&&>(edit));
    }
};

// 같은 장면을 새로 만들어 읽은 instance의 해시다.
ContentHash FreshHash() noexcept {
    GrassMaterialScene scene;
    CHECK(scene.ready);
    return scene.ready ? scene.HashOf(scene.parent) : ContentHash{};
}

} // namespace

// 번호는 노드 안의 자리다. 이름이 비었거나 앞의 것과 겹치면 빼되 뒤의 번호는 그대로다.
TEST(TerrainGrassMaterial_ReadsOutputs) {
    GrassMaterialScene scene;
    REQUIRE(scene.ready);
    CHECK(scene.Outputs(scene.root, {}));
    const GrassEntry entries[] = {{"Meadow", MeadowType},
                                  {"", MeadowType},
                                  {"mEADOW", FernType},
                                  {"Fern", FernType},
                                  {"Bare"}};
    REQUIRE(scene.EditRoot(
        [&](nodegraph::GraphDocument& graph) noexcept { return scene.AddGrass(graph, entries); }));
    const StringView expected[] = {"Meadow", "Fern", "Bare"};
    REQUIRE(scene.Outputs(scene.root, expected));
    CHECK(scene.Outputs(scene.parent, expected));
    auto read = scene.Read(scene.root);
    REQUIRE(read);
    const Array<TerrainGrassMaterialOutput>& outputs = read.Value().outputs;
    CHECK(outputs[0].index == 0 && outputs[0].grassType == MeadowType);
    CHECK(outputs[1].index == 3 && outputs[1].grassType == FernType);
    CHECK(outputs[2].index == 4 && outputs[2].grassType.IsNull());

    REQUIRE(scene.EditRoot([](nodegraph::GraphDocument& graph) noexcept {
        graph.graphs[0].nodes.Last().enableState = nodegraph::NodeEnableState::Disabled;
        return true;
    }));
    CHECK(scene.Outputs(scene.root, {}));
}

// 물리 머티리얼은 노드의 차례 그대로다. 정하지 않은 입력도 자리를 차지하고, 모두 정하지 않았거나 끈
// 노드는 없는 것과 같다. grass와 상관없이 읽는다.
TEST(TerrainGrassMaterial_ReadsPhysicalMaterials) {
    {
        GrassMaterialScene scene;
        REQUIRE(scene.ready);
        CHECK(scene.Surfaces(scene.root, {}));
        const AssetId surfaces[] = {RockSurface, AssetId{}, MudSurface, RockSurface};
        REQUIRE(scene.EditRoot([&](nodegraph::GraphDocument& graph) noexcept {
            return scene.AddPhysicalMaterials(graph, surfaces);
        }));
        CHECK(scene.Surfaces(scene.root, surfaces));
        CHECK(scene.Surfaces(scene.parent, surfaces));
        CHECK(scene.Outputs(scene.root, {}));
        REQUIRE(scene.EditRoot([](nodegraph::GraphDocument& graph) noexcept {
            graph.graphs[0].nodes.Last().enableState = nodegraph::NodeEnableState::Disabled;
            return true;
        }));
        CHECK(scene.Surfaces(scene.root, {}));
    }

    GrassMaterialScene open;
    REQUIRE(open.ready);
    const AssetId nothing[] = {AssetId{}, AssetId{}};
    REQUIRE(open.EditRoot([&](nodegraph::GraphDocument& graph) noexcept {
        return open.AddPhysicalMaterials(graph, nothing);
    }));
    CHECK(open.Surfaces(open.root, {}));
}

// 물리 머티리얼 노드도 부른 함수와 layer 안에서 찾는다. grass 노드와 다른 그래프에 있어도 된다.
TEST(TerrainGrassMaterial_FindsPhysicalMaterialsInFunctions) {
    const GrassEntry entries[] = {{"Meadow", MeadowType}};
    const StringView names[] = {"Meadow"};
    const AssetId surfaces[] = {MudSurface};
    GrassMaterialScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.EditFunction([&](nodegraph::GraphDocument& graph) noexcept {
        return scene.AddPhysicalMaterials(graph, surfaces);
    }));
    REQUIRE(scene.EditRoot(
        [&](nodegraph::GraphDocument& graph) noexcept { return scene.AddGrass(graph, entries); }));
    CHECK(scene.Surfaces(scene.root, {}));
    REQUIRE(scene.OverrideLayers());
    CHECK(scene.Surfaces(scene.parent, surfaces));
    CHECK(scene.Outputs(scene.parent, names));
    CHECK(scene.Surfaces(scene.root, {}));
    REQUIRE(scene.EditRoot(
        [&](nodegraph::GraphDocument& graph) noexcept { return scene.CallFunction(graph); }));
    CHECK(scene.Surfaces(scene.root, surfaces));
    CHECK(scene.Outputs(scene.root, names));
}

// 부른 함수의 노드는 이 머티리얼의 출력이다. instance가 덮은 layer의 함수는 그 instance의 것이다.
TEST(TerrainGrassMaterial_FindsOutputInFunctions) {
    const GrassEntry entries[] = {{"Meadow", MeadowType}};
    const StringView expected[] = {"Meadow"};
    {
        GrassMaterialScene scene;
        REQUIRE(scene.ready);
        REQUIRE(scene.EditFunction([&](nodegraph::GraphDocument& graph) noexcept {
            return scene.AddGrass(graph, entries);
        }));
        CHECK(scene.Outputs(scene.root, {}));
        REQUIRE(scene.EditRoot(
            [&](nodegraph::GraphDocument& graph) noexcept { return scene.CallFunction(graph); }));
        CHECK(scene.Outputs(scene.root, expected));
        CHECK(scene.Outputs(scene.parent, expected));
    }

    GrassMaterialScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.EditFunction(
        [&](nodegraph::GraphDocument& graph) noexcept { return scene.AddGrass(graph, entries); }));
    REQUIRE(scene.OverrideLayers());
    CHECK(scene.Outputs(scene.parent, expected));
    CHECK(scene.Outputs(scene.root, {}));
}

// instance가 layer 목록을 덮으면 루트 노드의 기본 layer는 쓰이지 않는다.
TEST(TerrainGrassMaterial_IgnoresReplacedLayers) {
    GrassMaterialScene scene;
    REQUIRE(scene.ready);
    const GrassEntry entries[] = {{"Meadow", MeadowType}};
    REQUIRE(scene.EditFunction(
        [&](nodegraph::GraphDocument& graph) noexcept { return scene.AddGrass(graph, entries); }));
    const material::LayerStackLayer defaults[] = {scene.FunctionLayer(400)};
    REQUIRE(scene.AddRootLayers(defaults));
    const StringView expected[] = {"Meadow"};
    CHECK(scene.Outputs(scene.root, expected));
    CHECK(scene.Outputs(scene.parent, expected));

    REQUIRE(scene.EditParent([](MaterialInstance& value) noexcept {
        value.overridesLayerStack = true;
        return true;
    }));
    CHECK(scene.Outputs(scene.parent, {}));
}

// 번역이 부르지 않는 함수의 grass는 없다: 숨긴 layer, 맨 아래 layer의 혼합, 꺼진 layer 노드와 꺼진
// 함수 호출이다.
TEST(TerrainGrassMaterial_IgnoresUnusedFunctions) {
    GrassMaterialScene scene;
    REQUIRE(scene.ready);
    const GrassEntry entries[] = {{"Meadow", MeadowType}};
    REQUIRE(scene.EditFunction(
        [&](nodegraph::GraphDocument& graph) noexcept { return scene.AddGrass(graph, entries); }));
    material::LayerStackLayer layers[] = {scene.FunctionLayer(400), scene.FunctionLayer(401)};
    CHECK(scene.RootLayersGrow(layers));
    layers[0].visible = false;
    CHECK(scene.RootLayersGrow(layers));
    layers[1].visible = false;
    CHECK(!scene.RootLayersGrow(layers));

    // 다른 함수의 layer 둘이다. 색인에 없는 함수는 그래프가 없다.
    constexpr uint64 MissingFunctionId = 0x9c7;
    for (material::LayerStackLayer& layer : layers) {
        layer.visible = true;
        layer.layer.assetId = asset_test::FixedId(MissingFunctionId);
    }

    layers[0].blend.assetId = asset_test::FixedId(FunctionIdValue);
    CHECK(!scene.RootLayersGrow(layers));
    layers[1].blend.assetId = asset_test::FixedId(FunctionIdValue);
    CHECK(scene.RootLayersGrow(layers));
    const auto disableLast = [](nodegraph::GraphDocument& graph) noexcept {
        graph.graphs[0].nodes.Last().enableState = nodegraph::NodeEnableState::Disabled;
        return true;
    };
    REQUIRE(scene.EditRoot(disableLast));
    CHECK(scene.Outputs(scene.root, {}));

    REQUIRE(scene.EditRoot(
        [&](nodegraph::GraphDocument& graph) noexcept { return scene.CallFunction(graph); }));
    const StringView expected[] = {"Meadow"};
    CHECK(scene.Outputs(scene.root, expected));
    REQUIRE(scene.EditRoot(disableLast));
    CHECK(scene.Outputs(scene.root, {}));
}

// instance가 덮은 layer를 숨겨도 그 함수의 grass는 없다.
TEST(TerrainGrassMaterial_IgnoresHiddenInstanceLayers) {
    GrassMaterialScene scene;
    REQUIRE(scene.ready);
    const GrassEntry entries[] = {{"Meadow", MeadowType}};
    REQUIRE(scene.EditFunction(
        [&](nodegraph::GraphDocument& graph) noexcept { return scene.AddGrass(graph, entries); }));
    REQUIRE(scene.OverrideLayers());
    const StringView expected[] = {"Meadow"};
    CHECK(scene.Outputs(scene.parent, expected));
    REQUIRE(scene.EditParent([](MaterialInstance& value) noexcept {
        value.layers[0].visible = false;
        return true;
    }));
    CHECK(scene.Outputs(scene.parent, {}));
}

// MaterialSample로 읽은 머티리얼의 grass는 이 머티리얼이 내지 않는다.
TEST(TerrainGrassMaterial_IgnoresSampledMaterials) {
    GrassMaterialScene scene;
    REQUIRE(scene.ready);
    const GrassEntry entries[] = {{"Meadow", MeadowType}};
    REQUIRE(scene.WriteSampledMaterial(entries));
    const ContentHash before = scene.HashOf(scene.root);
    REQUIRE(scene.EditRoot([&](nodegraph::GraphDocument& graph) noexcept {
        material::MaterialSampleProperties sample;
        sample.materialReference.assetId = asset_test::FixedId(SampledMaterialId);
        return scene.Scene().AddNode(graph, CallNodeId, "Material.MaterialSample", &sample);
    }));
    CHECK(scene.Outputs(scene.root, {}));
    CHECK(!(scene.HashOf(scene.root) == before));
}

// 장면을 다시 만들어도 해시는 같다. 배치와 계산한 테이블은 들지 않는다.
TEST(TerrainGrassMaterial_HashIsStable) {
    const ContentHash first = FreshHash();
    CHECK(FreshHash() == first);

    GrassMaterialScene scene;
    REQUIRE(scene.ready);
    REQUIRE(asset_test::WithBorrow<Material>(
        scene.set.Registry(), scene.root, [&](Material& value) noexcept {
            nodegraph::GraphLayout layout(scene.set.Registry().ObjectAllocator());
            return value.layout.graphs.TryPushBack(Move(layout)).IsOk();
        }));
    REQUIRE(scene.set.Open(asset_test::FixedId(BrickIdValue)));
    const ObjectHandle brick = editor_set_test::RepresentativeOf(scene.set, BrickIdValue);
    REQUIRE(scene.EditParent([&](MaterialInstance& value) noexcept {
        ObjectRegistry& registry = scene.set.Registry();
        const ObjectAccessContext access = scene.set.Access();
        // 원소의 수만으로도 필드의 byte가 달라지므로 나머지 테이블은 null 하나로 충분하다.
        const auto addEmpty = [&](auto& table) noexcept {
            return registry.AddReference(access, scene.parent, table, ObjectHandle{}).IsOk();
        };
        return registry.AddReference(access, scene.parent, value.layerTextures, brick).IsOk() &&
               addEmpty(value.layerSparseVolumeTextures) && addEmpty(value.layerVirtualTextures) &&
               addEmpty(value.layerToonProfiles) && addEmpty(value.layerSpecularProfiles) &&
               addEmpty(value.layerPhysicalMaterials);
    }));
    CHECK(scene.HashOf(scene.parent) == first);
}

// 값 하나나 그래프 하나를 바꿀 때마다 새 해시다. instance의 값은 부모의 해시를 바꾸지 않는다.
TEST(TerrainGrassMaterial_HashFollowsMaterial) {
    GrassMaterialScene scene;
    REQUIRE(scene.ready);
    ObjectRegistry& registry = scene.set.Registry();
    Array<ContentHash> seen(scene.Memory());
    const auto changed = [&]() noexcept {
        const ContentHash now = scene.HashOf(scene.parent);
        bool isNew = true;
        for (const ContentHash& earlier : seen) {
            isNew = isNew && !(earlier == now);
        }

        return seen.TryPushBack(now) && isNew;
    };
    CHECK(changed());
    const ContentHash root = scene.HashOf(scene.root);
    REQUIRE(scene.EditParent([&](MaterialInstance& value) noexcept {
        material::ScalarParameterOverride gloss(registry.ObjectAllocator());
        gloss.key.ownerAssetId = asset_test::FixedId(MaterialIdValue);
        gloss.key.parameterId = GlossId;
        gloss.value = 0.125f;
        return value.scalarOverrides.TryPushBack(Move(gloss)).IsOk();
    }));
    CHECK(changed());
    REQUIRE(scene.EditParent([&](MaterialInstance& value) noexcept {
        value.scalarOverrides[0].value = 0.25f;
        return true;
    }));
    CHECK(changed());
    CHECK(scene.HashOf(scene.root) == root);

    REQUIRE(asset_test::WithBorrow<Material>(registry, scene.root, [](Material& value) noexcept {
        value.traits.twoSided = !value.traits.twoSided;
        return true;
    }));
    CHECK(changed());
    REQUIRE(scene.EditRoot(
        [&](nodegraph::GraphDocument& graph) noexcept { return scene.CallFunction(graph); }));
    CHECK(changed());
    REQUIRE(scene.EditFunction(
        [&](nodegraph::GraphDocument& graph) noexcept { return scene.AddMask(graph); }));
    CHECK(changed());
    REQUIRE(scene.OverrideLayers());
    CHECK(changed());
    CHECK(!(scene.HashOf(scene.root) == root));
}

// 잇지 않은 aggregate 칸은 기본값을 낸다. 그 값을 고치면 새 해시다.
TEST(TerrainGrassMaterial_HashFollowsAggregates) {
    GrassMaterialScene scene;
    REQUIRE(scene.ready && scene.WriteAggregate());
    REQUIRE(scene.EditRoot([&](nodegraph::GraphDocument& graph) noexcept {
        material::AggregateProperties properties(scene.Memory());
        properties.kind = material::AggregateKind::UserDefined;
        properties.userAggregate.assetId = asset_test::FixedId(GrassAggregateId);
        return scene.Scene().AddNode(graph, AggregateNodeId, "Material.Aggregate", &properties);
    }));
    const ContentHash before = scene.HashOf(scene.root);
    CHECK(scene.HashOf(scene.root) == before);
    REQUIRE(asset_test::WithBorrow<MaterialAggregate>(
        scene.set.Registry(), editor_set_test::RepresentativeOf(scene.set, GrassAggregateId),
        [](MaterialAggregate& value) noexcept {
            value.attributes[0].defaultValue.x += 1.0f;
            return true;
        }));
    CHECK(!(scene.HashOf(scene.root) == before));
}

// 부모를 잃은 instance는 엔진 기본 머티리얼로 그린다. grass가 없는 것이지 오류가 아니다.
TEST(TerrainGrassMaterial_InstanceWithoutParent) {
    GrassMaterialScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.EditParent([&](MaterialInstance& value) noexcept {
        return scene.set.Registry()
            .SetReference(scene.set.Access(), scene.parent, value.parent, {})
            .IsOk();
    }));
    auto read = scene.Read(scene.parent);
    REQUIRE(read);
    CHECK(read.Value().outputs.IsEmpty() && read.Value().hash == ContentHash{});
}

TEST(TerrainGrassMaterial_RejectsOtherObjects) {
    GrassMaterialScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.set.Open(asset_test::FixedId(BrickIdValue)));
    CHECK(scene.Read(editor_set_test::RepresentativeOf(scene.set, BrickIdValue)).Error() ==
          ErrorCode::TypeMismatch);
    CHECK(!scene.Read({}));
}

} // namespace terrain_grass_material_tests_file
#endif

} // namespace rocks::material_cook_test
