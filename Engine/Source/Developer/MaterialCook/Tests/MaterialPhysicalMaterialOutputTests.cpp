#include "../../MaterialCompiler/Tests/MaterialNodeTestSupport.h"
#include "MaterialCookProcessorTestSupport.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <MaterialCook/MaterialTranslationKey.h>
#include <PhysicsAssets/PhysicalMaterial.generated.h>
#include <PhysicsAssets/PhysicalMaterial.h>

// 출력마다의 물리 재질을 쿠킹하는 시험이다(Docs/Design/MaterialSystem 21.5절): 참조 동기화가 재질을
// 한 번씩 담고, 쿠킹 데이터가 출력 번호 순서로 그 번호를 갖고, 레이어를 덮은 인스턴스가 루트
// 테이블 뒤에 이은 번호를 쓴다.
namespace rocks::material_cook_test {

#if ROCKS_WITH_EDITOR_DATA
namespace {

namespace nodes_test = material_node_test_support;

// 테이블은 AssetId 순서라 흙이 0번, 바위가 1번이다.
constexpr uint64 SoilIdValue = 0xb10;
constexpr uint64 RockIdValue = 0xb11;
constexpr uint64 MissingPhysicalIdValue = 0xb12;
constexpr uint64 SoilLayerIdValue = 0xb20;
constexpr uint64 RockLayerIdValue = 0xb21;
constexpr uint64 LayeredInstanceIdValue = 0xb22;
constexpr usize SoilSlot = 2;
constexpr usize RockSlot = 3;
constexpr Guid PhysicalOutputNodeId{0x5048ull, 1};
constexpr Guid PhysicalLayerId{0x5048ull, 3};
constexpr Guid PhysicalLayersNodeId{0x5048ull, 4};
constexpr Guid PhysicalBreakNodeId{0x5048ull, 5};
constexpr Guid PhysicalLayerOutputId{0x5048ull, 6};

// 물리 재질 둘이 있는 장면이다.
struct PhysicalScene {
    PhysicalScene() noexcept {
        soil =
            scene.ready ? scene.MakeAsset<PhysicalMaterial>(SoilIdValue, SoilSlot) : ObjectHandle{};
        rock =
            scene.ready ? scene.MakeAsset<PhysicalMaterial>(RockIdValue, RockSlot) : ObjectHandle{};
        ready = !soil.IsNull() && !rock.IsNull();
    }

    ObjectRegistry& Registry() noexcept {
        return *scene.env.source;
    }

    // graph에 재질이 materials인 출력 노드를 더한다. 0은 정하지 않은 재질이다.
    bool AddOutput(nodegraph::GraphDocument& graph, Span<const uint64> materials) noexcept {
        Array<Guid> assets(scene.env.allocator);
        for (const uint64 id : materials) {
            if (!assets.TryPushBack(id == 0 ? Guid{} : asset_test::FixedId(id).value)) {
                return false;
            }
        }

        material::LayerStackDefaults properties(Registry().ObjectAllocator());
        return nodes_test::MakePhysicalProperties(Registry().ObjectAllocator(), assets.View(),
                                                  properties) &&
               scene.AddNode(graph, PhysicalOutputNodeId, nodes_test::PhysicalOutputType,
                             &properties);
    }

    // 머티리얼의 출력 노드를 재질이 materials인 것으로 바꾼다.
    bool SetOutput(std::initializer_list<uint64> materials) noexcept {
        return asset_test::WithBorrow<Material>(
            Registry(), scene.material, [&](Material& value) noexcept {
                Array<nodegraph::GraphNode>& nodes = value.graph.graphs[0].nodes;
                for (usize index = nodes.Size(); index-- > 0;) {
                    if (nodes[index].id == PhysicalOutputNodeId && !nodes.TryRemoveAt(index)) {
                        return false;
                    }
                }

                return AddOutput(value.graph,
                                 Span<const uint64>(materials.begin(), materials.size()));
            });
    }

    // 머티리얼의 물리 재질 테이블이 expected인가다.
    bool TableIs(std::initializer_list<ObjectHandle> expected) noexcept {
        return asset_test::WithBorrow<Material>(
            Registry(), scene.material, [&](Material& value) noexcept {
                bool same = value.referencedPhysicalMaterials.Size() == expected.size();
                for (usize index = 0; same && index < expected.size(); ++index) {
                    same = value.referencedPhysicalMaterials[index] == expected.begin()[index];
                }

                return same;
            });
    }

    // 텍스처와 물리 재질을 기본 처리기로 쿠킹해 files에 더한다.
    bool CookDependencies(Array<Array<uint8>>& files) noexcept {
        const uint64 ids[] = {BrickIdValue, SoilIdValue, RockIdValue};
        DefaultCookProcessor processor;
        for (usize index = 0; index < 3; ++index) {
            CookOut out(scene.env.allocator);
            CookContext context =
                scene.Context(scene.packages[index + 1].Handle(), ids[index], out);
            if (!processor.Cook(context) ||
                !files.TryPushBack(asset_test::Copy(scene.env.allocator, out.sink.Bytes()))) {
                return false;
            }
        }

        return true;
    }

    ProcessorScene scene;
    ObjectHandle soil{};
    ObjectHandle rock{};
    bool ready = false;
};

bool SameIndices(Span<const uint32> values, std::initializer_list<uint32> expected) noexcept {
    bool same = values.Size() == expected.size();
    for (usize index = 0; same && index < expected.size(); ++index) {
        same = values[index] == expected.begin()[index];
    }

    return same;
}

} // namespace

// 동기화는 재질을 AssetId 순서로 한 번씩 담는다. 물리 재질이 아닌 에셋은 넣지 않고, 노드를 모르는
// 동안에는 있던 참조를 지키며, 노드가 없어지면 비운다.
TEST(MaterialCook_PhysicalMaterialsSync) {
    PhysicalScene physical;
    REQUIRE(physical.ready);
    REQUIRE(physical.TableIs({}));
    REQUIRE(physical.SetOutput({RockIdValue, SoilIdValue, RockIdValue}));
    {
        auto registered = material::RegisterMaterialNodes(nodes_test::PhysicalOutputModule());
        REQUIRE(registered);
        REQUIRE(physical.scene.Sync());
        CHECK(physical.TableIs({physical.soil, physical.rock}));
    }

    // 모듈이 없다.
    REQUIRE(physical.scene.Sync());
    CHECK(physical.TableIs({physical.soil, physical.rock}));

    auto registered = material::RegisterMaterialNodes(nodes_test::PhysicalOutputModule());
    REQUIRE(registered);
    REQUIRE(physical.SetOutput({BrickIdValue, SoilIdValue}));
    REQUIRE(physical.scene.Sync());
    CHECK(physical.TableIs({physical.soil}));

    REQUIRE(physical.SetOutput({}));
    REQUIRE(physical.scene.Sync());
    CHECK(physical.TableIs({}));
}

// 쿠킹 데이터는 출력 번호마다 테이블 번호를 갖는다. 같은 재질을 쓰는 출력 둘은 테이블 한 칸을
// 가리킨다. 번역을 너겟에서 읽어도 같은 byte다.
TEST(MaterialCook_PhysicalMaterialsCook) {
    PhysicalScene physical;
    REQUIRE(physical.ready);
    ProcessorScene& scene = physical.scene;
    auto registered = material::RegisterMaterialNodes(nodes_test::PhysicalOutputModule());
    REQUIRE(registered);
    REQUIRE(physical.SetOutput({RockIdValue, SoilIdValue, RockIdValue}));
    // 저장된 테이블이 뒤처진 채 쿠킹해도 맞춘 테이블의 쿠킹과 같다.
    NuggetScene nuggets(scene.env.allocator);
    REQUIRE(nuggets.ready);
    CookOut stale(scene.env.allocator);
    REQUIRE(scene.Cook(stale, nuggets.cache.Get()));
    CHECK(physical.TableIs({}));
    REQUIRE(scene.Sync());
    REQUIRE(nuggets.Reopen());
    CookOut out(scene.env.allocator);
    REQUIRE(scene.Cook(out, nuggets.cache.Get()));
    CHECK(out.warnings.IsEmpty());
    CHECK(SameBytes(stale.sink.Bytes(), out.sink.Bytes()));

    Array<Array<uint8>> files(scene.env.allocator);
    REQUIRE(files.TryPushBack(asset_test::Copy(scene.env.allocator, out.sink.Bytes())));
    REQUIRE(physical.CookDependencies(files));
    RootRef<Object> loaded[4];
    ObjectHandle handles[4];
    ObjectRegistry& target = *scene.env.target;
    REQUIRE(asset_test::LoadAll(scene.env, target, files.View(), PackageKind::Cooked, nullptr,
                                loaded, handles));
    auto found = target.FindObject(target.OwnerAccess(), handles[0], StringView());
    REQUIRE(found);
    const Material* cooked = asset_test::Pointer<Material>(target, found.Value());
    REQUIRE(cooked != nullptr);
    CHECK(cooked->referencedPhysicalMaterials.Size() == 2);
    REQUIRE(cooked->artifacts.Size() == 1);
    CHECK(SameIndices(cooked->artifacts[0].physicalMaterialOutputs.View(), {1, 0, 1}));
}

// 재질만 바꾸면 쿠킹 데이터가 달라지지만 셰이더 집합은 같다: 재질 목록은 셰이더에 들지 않는다.
TEST(MaterialCook_PhysicalMaterialsKeepShaders) {
    PhysicalScene physical;
    REQUIRE(physical.ready);
    ProcessorScene& scene = physical.scene;
    auto registered = material::RegisterMaterialNodes(nodes_test::PhysicalOutputModule());
    REQUIRE(registered);
    const ContentHash cookKey = ContentHasher::Hash(Span<const uint8>());
    const auto cook = [&](uint64 asset, CookOut& out, ContentHash& set) noexcept {
        MaterialShaderBundleTable table(scene.env.allocator);
        if (!physical.SetOutput({asset}) || !scene.Sync() ||
            !scene.Cook(out, nullptr, false, &table)) {
            return false;
        }

        const MaterialShaderBundleRecord* record =
            table.Find(asset_test::FixedId(MaterialIdValue), cookKey);
        if (record == nullptr || record->sets.Size() != 1) {
            return false;
        }

        set = record->sets[0].shaderSetId;
        return true;
    };
    CookOut soil(scene.env.allocator);
    CookOut rock(scene.env.allocator);
    ContentHash soilSet;
    ContentHash rockSet;
    REQUIRE(cook(SoilIdValue, soil, soilSet));
    REQUIRE(cook(RockIdValue, rock, rockSet));
    CHECK(!SameBytes(soil.sink.Bytes(), rock.sink.Bytes()));
    CHECK(soilSet == rockSet);
}

// 물리 재질이 아니거나 없는 에셋을 고른 출력이 있으면 쿠킹이 번역 오류로 실패한다. 재질을 정하지
// 않은 것도 같다.
TEST(MaterialCook_PhysicalMaterialsMissing) {
    PhysicalScene physical;
    REQUIRE(physical.ready);
    auto registered = material::RegisterMaterialNodes(nodes_test::PhysicalOutputModule());
    REQUIRE(registered);
    for (const uint64 id : {BrickIdValue, MissingPhysicalIdValue}) {
        REQUIRE(physical.SetOutput({SoilIdValue, id}));
        CookOut out(physical.scene.env.allocator);
        CHECK(!physical.scene.Cook(out));
        CHECK(out.failure.code == AssetDiagnosticCode::MaterialTranslationFailed);
    }

    REQUIRE(physical.SetOutput({SoilIdValue, 0}));
    CookOut out(physical.scene.env.allocator);
    CHECK(!physical.scene.Cook(out));
    CHECK(out.failure.code == AssetDiagnosticCode::MaterialTranslationFailed);

    // 노드에서 고친 뒤에는 쿠킹된다.
    REQUIRE(physical.SetOutput({SoilIdValue, RockIdValue}));
    CookOut fixed(physical.scene.env.allocator);
    CHECK(physical.scene.Cook(fixed));
}

// 같은 AssetId의 물리 재질이 없어지면 번역 키가 바뀐다. 키가 같으면 앞서 성공한 번역을 캐시에서
// 다시 써서 그 노드의 오류가 나지 않는다.
TEST(MaterialCook_PhysicalMaterialPresenceChangesKey) {
    PhysicalScene physical;
    REQUIRE(physical.ready);
    auto registered = material::RegisterMaterialNodes(nodes_test::PhysicalOutputModule());
    REQUIRE(registered);
    auto nodes = material::MaterialNodeLibrary::Get().Current();
    REQUIRE(nodes);
    ObjectRegistry& registry = physical.Registry();
    const ObjectAccessContext access = registry.OwnerAccess();
    MaterialCookCatalog catalog(physical.scene.env.allocator, *registry.Names());
    REQUIRE(catalog.Initialize());
    // 재질이 흙인 출력 노드 하나뿐인 그래프의 키다. opener가 흙을 열지 못하면 없는 에셋이다.
    const auto keyWith = [&](TestOpener& opener) noexcept {
        auto result = Result<ContentHash>::Failure(ErrorCode::InvalidArgument);
        (void)asset_test::WithBorrow<Material>(
            registry, physical.scene.material, [&](Material& value) noexcept {
                const MaterialCookGatherContext gather{&registry, access, &opener,
                                                       nodes.Value().Get()};
                MaterialCookSources sources(physical.scene.env.allocator);
                value.graph.graphs[0].nodes.Clear();
                value.graph.graphs[0].edges.Clear();
                const uint64 materials[] = {SoilIdValue};
                if (!physical.AddOutput(value.graph, materials) ||
                    !sources.Gather(gather, value.graph)) {
                    return false;
                }

                const material::MaterialTraitsDesc traits;
                MaterialTranslationKeyDesc desc;
                desc.catalog = &catalog;
                desc.registry = &registry;
                desc.access = access;
                desc.root = &value.graph;
                desc.traits = &traits;
                desc.sources = &sources;
                result = ComputeMaterialTranslationKey(desc);
                return true;
            });
        return result;
    };
    TestOpener none(physical.scene.env.allocator);
    const auto present = keyWith(physical.scene.opener);
    const auto again = keyWith(physical.scene.opener);
    const auto missing = keyWith(none);
    REQUIRE(present);
    REQUIRE(again);
    REQUIRE(missing);
    CHECK(present.Value() == again.Value());
    CHECK(!(present.Value() == missing.Value()));
}

// 레이어 안의 출력이다. 레이어를 다른 함수로 바꾼 인스턴스는 자기 목록을 갖고, 루트에 없는 재질의
// 번호는 루트 테이블 뒤에 이어진다.
TEST(MaterialCook_PhysicalMaterialsInstanceLayers) {
    PhysicalScene physical;
    REQUIRE(physical.ready);
    ProcessorScene& scene = physical.scene;
    ObjectRegistry& registry = physical.Registry();
    NamePool& names = *registry.Names();
    const ObjectAccessContext access = registry.OwnerAccess();
    auto registered = material::RegisterMaterialNodes(nodes_test::PhysicalOutputModule());
    REQUIRE(registered);
    const uint64 ids[] = {SoilLayerIdValue, RockLayerIdValue, LayeredInstanceIdValue};
    RootRef<Package> packages[3];
    ObjectHandle handles[3];
    for (usize index = 0; index < 3; ++index) {
        auto made =
            NewPackage(registry, access, asset_test::FixedId(ids[index]), PackageKind::Editor);
        REQUIRE(made);
        packages[index] = Move(made.Value());
        REQUIRE(scene.opener.Add(asset_test::FixedId(ids[index]), packages[index].Handle()));
        handles[index] =
            index < 2 ? asset_test::Make<MaterialFunction>(registry,
                                                           GeneratedType<MaterialFunction>::Id(),
                                                           packages[index].Handle(), "")
                      : asset_test::Make<MaterialInstance>(registry,
                                                           GeneratedType<MaterialInstance>::Id(),
                                                           packages[index].Handle(), "");
        REQUIRE(!handles[index].IsNull());
    }

    // 레이어 함수: Constant → MakeAttributes(BaseColor) → LayerOutput, 그리고 물리 재질 출력 하나.
    const auto buildLayer = [&](ObjectHandle function, uint64 asset) noexcept {
        return asset_test::WithBorrow<MaterialFunction>(
            registry, function, [&](MaterialFunction& value) noexcept {
                value.usage = material::MaterialFunctionUsage::Layer;
                value.graph.domain = names.TryIntern("MaterialFunction").Value();
                value.graph.mainGraph = FunctionGraphId;
                nodegraph::Graph main(registry.ObjectAllocator());
                main.id = FunctionGraphId;
                if (!value.graph.graphs.TryPushBack(Move(main))) {
                    return false;
                }

                material::ConstantProperties constant;
                constant.r = 0.25f;
                material::LayerOutputProperties output(registry.ObjectAllocator());
                output.outputName = names.TryIntern("Result").Value();
                output.id = PhysicalLayerOutputId;
                const Guid constantNode{0x12, 30};
                const Guid makeNode{0x12, 31};
                const Guid outputNode{0x12, 32};
                return scene.AddNode(value.graph, constantNode, "Material.Constant", &constant) &&
                       scene.AddNode<material::ConstantProperties>(
                           value.graph, makeNode, "Material.MakeAttributes", nullptr) &&
                       scene.AddNode(value.graph, outputNode, "Material.LayerOutput", &output) &&
                       scene.Connect(value.graph, constantNode, "Result", makeNode, "BaseColor") &&
                       scene.Connect(value.graph, makeNode, "Result", outputNode, "A") &&
                       physical.AddOutput(value.graph, Span<const uint64>(&asset, 1));
            });
    };
    REQUIRE(buildLayer(handles[0], SoilIdValue));
    REQUIRE(buildLayer(handles[1], RockIdValue));
    // 루트: AttributeLayers(흙 레이어) → BreakAttributes → Unlit Emissive.
    REQUIRE(
        asset_test::WithBorrow<Material>(registry, scene.material, [&](Material& value) noexcept {
            material::AttributeLayersProperties layers(registry.ObjectAllocator());
            material::LayerStackLayer layer(registry.ObjectAllocator());
            layer.layerId = PhysicalLayerId;
            layer.layer.assetId = asset_test::FixedId(SoilLayerIdValue);
            if (!layers.defaultLayers.layers.TryPushBack(Move(layer)) ||
                !scene.AddNode(value.graph, PhysicalLayersNodeId, "Material.AttributeLayers",
                               &layers) ||
                !scene.AddNode<material::ConstantProperties>(value.graph, PhysicalBreakNodeId,
                                                             "Material.BreakAttributes", nullptr) ||
                !scene.Connect(value.graph, PhysicalLayersNodeId, "Result", PhysicalBreakNodeId,
                               "MaterialAttributes")) {
                return false;
            }

            for (nodegraph::GraphEdge& edge : value.graph.graphs[0].edges) {
                if (edge.toNode == UnlitNodeId) {
                    edge.fromNode = PhysicalBreakNodeId;
                    edge.fromPin = names.TryIntern("BaseColor").Value();
                }
            }

            return true;
        }));
    REQUIRE(scene.Sync());
    CHECK(physical.TableIs({physical.soil}));
    REQUIRE(asset_test::WithBorrow<MaterialInstance>(
        registry, handles[2], [&](MaterialInstance& value) noexcept {
            if (!registry.SetReference(access, handles[2], value.parent, scene.material)) {
                return false;
            }

            value.overridesLayerStack = true;
            auto at = registry.AddElement(access, handles[2], value.layers);
            if (!at) {
                return false;
            }

            MaterialLayerEntry& entry = value.layers[at.Value()];
            entry.layerId = PhysicalLayerId;
            entry.linkState = MaterialLayerLinkState::UnlinkedFromParent;
            return registry
                .SetElementReference(access, handles[2], value.layers, at.Value(), entry.layer,
                                     handles[1])
                .IsOk();
        }));
    auto nodes = material::MaterialNodeLibrary::Get().Current();
    REQUIRE(nodes);
    const MaterialCookGatherContext gather{&registry, access, &scene.opener, nodes.Value().Get()};
    bool changed = false;
    REQUIRE(SyncMaterialInstanceReferences(gather, handles[2], changed));
    CHECK(changed);
    REQUIRE(asset_test::WithBorrow<MaterialInstance>(
        registry, handles[2], [&](MaterialInstance& value) noexcept {
            return value.layerPhysicalMaterials.Size() == 1 &&
                   value.layerPhysicalMaterials[0] == physical.rock;
        }));

    CookOut root(scene.env.allocator);
    REQUIRE(scene.Cook(root));
    MaterialCookProcessor materials(scene.env.allocator,
                                    Span<const shader::ShaderFormatFacts>(scene.formats), nullptr);
    MaterialInstanceCookProcessor instances(materials);
    CookOut layered(scene.env.allocator);
    CookContext context = scene.Context(packages[2].Handle(), LayeredInstanceIdValue, layered);
    REQUIRE(instances.Cook(context));

    Array<Array<uint8>> files(scene.env.allocator);
    REQUIRE(files.TryPushBack(asset_test::Copy(scene.env.allocator, layered.sink.Bytes())));
    REQUIRE(files.TryPushBack(asset_test::Copy(scene.env.allocator, root.sink.Bytes())));
    REQUIRE(physical.CookDependencies(files));
    RootRef<Object> loaded[5];
    ObjectHandle loadedHandles[5];
    ObjectRegistry& target = *scene.env.target;
    REQUIRE(asset_test::LoadAll(scene.env, target, files.View(), PackageKind::Cooked, nullptr,
                                loaded, loadedHandles));
    auto instance = target.FindObject(target.OwnerAccess(), loadedHandles[0], StringView());
    auto parent = target.FindObject(target.OwnerAccess(), loadedHandles[1], StringView());
    REQUIRE((instance && parent));
    const MaterialInstance* cooked =
        asset_test::Pointer<MaterialInstance>(target, instance.Value());
    const Material* cookedRoot = asset_test::Pointer<Material>(target, parent.Value());
    REQUIRE((cooked != nullptr && cookedRoot != nullptr));
    REQUIRE(cookedRoot->artifacts.Size() == 1);
    REQUIRE(cooked->staticPermutation.artifacts.Size() == 1);
    CHECK(SameIndices(cookedRoot->artifacts[0].physicalMaterialOutputs.View(), {0}));
    CHECK(SameIndices(cooked->staticPermutation.artifacts[0].physicalMaterialOutputs.View(), {1}));
}
#endif

} // namespace rocks::material_cook_test
