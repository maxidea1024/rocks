#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include "../../AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../../AssetDatabase/Tests/EditorPackageSetTestSupport.h"

#include <AssetCooker/EditorDependencyOpener.h>
#include <AssetTestFixtures/TestAssets.generated.h>
#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <Material/Material.generated.h>
#include <Material/MaterialAssetHooks.h>
#include <Material/MaterialFunction.generated.h>
#include <MaterialCompiler/MaterialNodeModule.h>
#include <MaterialCook/MaterialCookGatherContext.h>
#include <MaterialSchema/MaterialNodeLibrary.h>
#include <MaterialSchema/Nodes/Functions/FunctionCallProperties.generated.h>
#include <NodeGraph/GraphDocument.h>
#include <ObjectSerialization/StructRecord.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <Terrain/Edit/TerrainGrassMapKey.h>
#include <Terrain/Grass/TerrainGrassType.generated.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainMaterial/Nodes/TerrainGrassInput.generated.h>
#include <TerrainMaterial/Nodes/TerrainGrassOutputProperties.generated.h>
#include <TerrainMaterial/Nodes/TerrainLayerWeightProperties.generated.h>
#include <TerrainMaterial/Nodes/TerrainPhysicalMaterialInput.generated.h>
#include <TerrainMaterial/Nodes/TerrainPhysicalMaterialOutputProperties.generated.h>
#include <TerrainMaterial/TerrainGrassMaterial.h>
#include <TerrainMaterial/TerrainMaterialNodes.h>
#include <World/World.h>

#include "../../../Runtime/Terrain/Tests/TerrainGrassMapTestSupport.h"

// grass를 내는 지형 머티리얼을 패키지 집합에 만들고, 그 머티리얼로 만든 것처럼 grass map을 저장하는
// 시험 도구다(Docs/Design/Terrain 6.8.2절). 행 쿠킹과 레벨 쿠킹의 시험이 함께 쓴다.
namespace rocks::test::terrain_grass_assets {

using namespace rocks::editor_set_test;

inline constexpr uint64 GrassMaterialId = 5495;
inline constexpr uint64 GrassFunctionId = 5496;
inline constexpr uint64 GrassTypeId = 5497;
// grass 종류의 메시 자리에 놓는 에셋이다. 쿠킹 대상이 되는지만 본다.
inline constexpr uint64 GrassMeshId = 5498;
inline constexpr uint64 GrassNodeSpace = 0x6772617373636f6bull;
inline constexpr StringView GrassOutputName = "Meadow";
inline constexpr uint8 GrassOutputWeight = 200;

struct GrassAssets {
    // set과 lock은 이 객체보다 오래 산다. 지형과 지형 머티리얼 형식은 이미 등록돼 있다.
    GrassAssets(AssetEnv& assetEnv, EditorPackageSet& packages,
                const AssetDatabaseLock& databaseLock, AssetTypeHookTable& hooks,
                Array<AssetTypeHookRegistration>& tokens) noexcept
        : env(assetEnv), set(packages), lock(databaseLock), opener(packages, opens) {
        auto nodes = material::RegisterMaterialNodes(TerrainMaterialNodes());
        if (!nodes || !RegisterMaterialAssetHooks(hooks, tokens)) {
            return;
        }

        registration = Move(nodes.Value());
        ready = CreateGrassType() &&
                CreateGraph<MaterialFunction>("/Game/Terrain/GrassFunction", GrassFunctionId,
                                              "MaterialFunction") &&
                CreateGraph<Material>("/Game/Terrain/GrassMaterial", GrassMaterialId, "Material") &&
                Edit<Material>(GrassMaterialId, [&](nodegraph::GraphDocument& graph) noexcept {
                    return AddGrass(graph) && CallFunction(graph);
                });
    }

    bool CreateAsset(StringView path, TypeId type, uint64 id) noexcept {
        auto parsed = ParseLogicalPath(env.allocator, path);
        return parsed && set.Create(parsed.Value(), type, FixedId(id));
    }

    bool Save(uint64 id) noexcept {
        return set.Save(FixedId(id), lock, EditorSaveOptions{}).IsOk();
    }

    bool CreateGrassType() noexcept {
        return CreateAsset("/Game/Terrain/GrassMesh", IdOf<TestAsset>(), GrassMeshId) &&
               Save(GrassMeshId) &&
               CreateAsset("/Game/Terrain/GrassType", GeneratedType<TerrainGrassType>::Id(),
                           GrassTypeId) &&
               asset_test::WithBorrow<TerrainGrassType>(
                   set.Registry(), RepresentativeOf(set, GrassTypeId),
                   [](TerrainGrassType& value) noexcept {
                       return value.varieties.TryEmplaceBack(TerrainAllocator()) &&
                              value.varieties[0].grassMesh.TryAssign(FixedId(GrassMeshId), "");
                   }) &&
               Save(GrassTypeId);
    }

    // 빈 그래프 하나를 가진 에셋을 만들어 저장한다.
    template <class T>
    bool CreateGraph(StringView path, uint64 id, StringView domain) noexcept {
        return CreateAsset(path, GeneratedType<T>::Id(), id) &&
               Edit<T>(id, [&](nodegraph::GraphDocument& graph) noexcept {
                   auto name = set.Registry().Names()->TryIntern(domain);
                   nodegraph::Graph main(set.Registry().ObjectAllocator());
                   main.id = Guid{GrassNodeSpace, id};
                   graph.domain = name ? name.Value() : Name{};
                   graph.mainGraph = main.id;
                   graph.graphs.Clear();
                   return graph.graphs.TryPushBack(Move(main)).IsOk();
               });
    }

    // 에셋 id의 그래프를 바꿔 저장한다. 색인의 지문과 의존이 따른다.
    template <class T, class Function>
    bool Edit(uint64 id, Function&& edit) noexcept {
        const ObjectHandle asset = RepresentativeOf(set, id);
        return !asset.IsNull() &&
               asset_test::WithBorrow<T>(set.Registry(), asset,
                                         [&](T& value) noexcept { return edit(value.graph); }) &&
               Save(id);
    }

    template <class Properties>
    bool AddNode(nodegraph::GraphDocument& graph, StringView type,
                 const Properties& properties) noexcept {
        ObjectRegistry& registry = set.Registry();
        auto name = registry.Names()->TryIntern(type);
        auto lease = env.types.AcquireValueType(GeneratedType<Properties>::Id(), TypeKind::Struct);
        if (!name || !lease) {
            return false;
        }

        auto saved = SaveStructRecord(env.allocator, registry, registry.OwnerAccess(),
                                      lease.Value(), &properties);
        nodegraph::GraphNode node(registry.ObjectAllocator());
        node.id = Guid{GrassNodeSpace, ++nodeCount};
        node.type = name.Value();
        node.typeSchemaVersion = 1;
        return saved && node.properties.bytes.TryAppend(saved.Value().View()) &&
               graph.graphs[0].nodes.TryPushBack(Move(node));
    }

    bool AddGrass(nodegraph::GraphDocument& graph) noexcept {
        auto name = set.Registry().Names()->TryIntern(GrassOutputName);
        TerrainGrassOutputProperties properties(env.allocator);
        TerrainGrassInput input;
        input.id = Guid{GrassNodeSpace, ++nodeCount};
        input.name = name ? name.Value() : Name{};
        input.grassType.assetId = FixedId(GrassTypeId);
        return name && properties.grassTypes.TryPushBack(input) &&
               AddNode(graph, TerrainGrassOutputNodeType, properties);
    }

    // 어디에서나 물리 머티리얼 하나를 쓰는 출력이다.
    bool AddPhysicalMaterial(nodegraph::GraphDocument& graph, uint64 physicalMaterial) noexcept {
        TerrainPhysicalMaterialOutputProperties properties(env.allocator);
        TerrainPhysicalMaterialInput input;
        input.id = Guid{GrassNodeSpace, ++nodeCount};
        input.physicalMaterial.assetId = FixedId(physicalMaterial);
        return properties.inputs.TryPushBack(input) &&
               AddNode(graph, TerrainPhysicalMaterialOutputNodeType, properties);
    }

    bool CallFunction(nodegraph::GraphDocument& graph) noexcept {
        material::FunctionCallProperties call(env.allocator);
        call.materialFunction.assetId = FixedId(GrassFunctionId);
        return AddNode(graph, "Material.FunctionCall", call);
    }

    // 에셋 id의 그래프에 grass와 상관없는 노드를 하나 더해 저장한다.
    template <class T>
    bool Touch(uint64 id) noexcept {
        return Edit<T>(id, [&](nodegraph::GraphDocument& graph) noexcept {
            return AddNode(graph, TerrainLayerWeightNodeType, TerrainLayerWeightProperties{});
        });
    }

    // terrain의 머티리얼을 에셋 id로 정한다. 0이면 비운다.
    bool UseMaterial(World& world, ObjectHandle terrain, uint64 id) noexcept {
        auto used = world.With<TerrainProxy>(terrain, [id](TerrainProxy& proxy) noexcept {
            return proxy.terrainMaterial.TryAssign(id == 0 ? AssetId{} : FixedId(id), StringView());
        });
        return used.IsOk();
    }

    // component가 지금 값으로 만든 것처럼 map을 저장한다. bakesHeight는 지형이 머티리얼의 높이를
    // 굽는지다.
    bool StoreMap(World& world, ObjectHandle component, SharedPtr<const TerrainGrassMap> map,
                  bool bakesHeight = false) noexcept {
        auto library = material::MaterialNodeLibrary::Get().Current();
        if (!library) {
            return false;
        }

        auto material = TerrainGrassMaterial::Read(
            {&set.Registry(), set.Access(), &opener, library.Value().Get()},
            RepresentativeOf(set, GrassMaterialId));
        if (!material) {
            return false;
        }

        auto stored = world.With<TerrainComponent>(
            component, [&](TerrainComponent& value) noexcept -> Result<void> {
                auto key =
                    TerrainGrassMapKey({*value.EditData(), material.Value().hash, bakesHeight});
                Array<TerrainNamedGrassType> types(TerrainAllocator());
                auto name = world.Objects().Names()->TryIntern(GrassOutputName);
                if (!key || !name || !types.TryEmplaceBack(TerrainAllocator())) {
                    return Result<void>::Failure(ErrorCode::NotReady);
                }

                types[0].name = name.Value();
                if (auto typed = types[0].grassType.TryAssign(FixedId(GrassTypeId), StringView());
                    !typed) {
                    return typed;
                }

                // 자리는 쿠커가 보지 않는다. 어느 자리와도 다른 값을 넣는다.
                return value.StoreGrassMap({key.Value(), ContentHash{}, Move(map), {}},
                                           Move(types));
            });
        return stored.IsOk();
    }

    // 이름 GrassOutputName의 weight가 모두 GrassOutputWeight인 map을 저장한다.
    bool StoreMeadow(World& world, ObjectHandle component, int32 quads) noexcept {
        terrain_grass_map::GrassMapInput input(quads);
        if (!input.ok || !input.Add(GrassOutputName, GrassOutputWeight)) {
            return false;
        }

        auto map = input.Make();
        return map && StoreMap(world, component, Move(map.Value()));
    }

    AssetEnv& env;
    EditorPackageSet& set;
    const AssetDatabaseLock& lock;
    material::MaterialNodeRegistration registration;
    uint64 opens = 0;
    EditorDependencyOpener opener;
    uint64 nodeCount = 0;
    bool ready = false;
};

} // namespace rocks::test::terrain_grass_assets

#endif // ROCKS_WITH_EDITOR_DATA
