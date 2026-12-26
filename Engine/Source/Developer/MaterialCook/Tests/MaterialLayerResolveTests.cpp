#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialFunction.generated.h>
#include <Material/MaterialFunction.h>
#include <Material/MaterialFunctionBase.generated.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <Material/MaterialModule.h>
#include <MaterialCook/MaterialInstanceParameter.h>
#include <MaterialCook/MaterialInstanceParameterList.h>
#include <MaterialCook/MaterialInstanceParameterWrite.h>
#include <MaterialCook/MaterialLayerResolve.h>
#include <MaterialCook/MaterialStaticVariant.h>
#include <MaterialSchema/StaticSwitchOverride.h>
#include <MaterialSchema/Nodes/MaterialAttributes/AttributeLayersProperties.generated.h>
#include <MaterialSchema/Nodes/MaterialAttributes/AttributeLayersProperties.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackLayer.generated.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackLayer.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackProperties.generated.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackProperties.h>
#include <ObjectSerialization/StructRecord.h>
#include <TestSupport/Test.h>

// 인스턴스 유효 레이어 스택 시험이다(Docs/Design/MaterialSystem 12.10절 MS7a 1·2항 — UE
// FMaterialLayersFunctions::ResolveParent): 연결·끊김·자기 레이어, 부모에 더해진 레이어
// 끼우기(위치· 부모 visible)·지운 부모 레이어, 0번 혼합 정규화, Uninitialized·중복 연결·기반 자리
// 거부, 유효 스택 대비 변형 판정, 레이어 노드 없는 루트, Layer Stack 노드가 고르게 하는 함수.
using namespace rocks;
namespace material_layer_resolve_tests_file {

namespace {

constexpr uint64 RootIdValue = 0xb00;
constexpr uint64 FirstFunctionIdValue = 0xb01;
constexpr usize FunctionCount = 5;
constexpr uint64 FirstInstanceIdValue = 0xb10;
constexpr usize InstanceCount = 10;
constexpr uint64 LayerIdHigh = 0x4c41594552525331ull;
const Guid L1{LayerIdHigh, 1};
const Guid L2{LayerIdHigh, 2};
const Guid L3{LayerIdHigh, 3};
const Guid LX{LayerIdHigh, 9};

struct LayerScene {
    LayerScene() noexcept {
        ready = env.Ready() && RegisterMaterialTypes(env.modules) && Make();
    }

    bool Make() noexcept {
        ObjectRegistry& registry = *env.source;
        const ObjectAccessContext access = registry.OwnerAccess();
        const auto package = [&](uint64 id, RootRef<Package>& out) noexcept {
            auto made = NewPackage(registry, access, asset_test::FixedId(id), PackageKind::Editor);
            if (!made) {
                return false;
            }

            out = Move(made.Value());
            return true;
        };
        if (!package(RootIdValue, rootPackage)) {
            return false;
        }

        root = asset_test::Make<Material>(registry, GeneratedType<Material>::Id(),
                                          rootPackage.Handle(), "");
        for (usize index = 0; index < FunctionCount; ++index) {
            if (!package(FirstFunctionIdValue + index, functionPackages[index])) {
                return false;
            }

            functions[index] =
                asset_test::Make<MaterialFunction>(registry, GeneratedType<MaterialFunction>::Id(),
                                                   functionPackages[index].Handle(), "");
        }

        for (usize index = 0; index < InstanceCount; ++index) {
            if (!package(FirstInstanceIdValue + index, instancePackages[index])) {
                return false;
            }

            instances[index] =
                asset_test::Make<MaterialInstance>(registry, GeneratedType<MaterialInstance>::Id(),
                                                   instancePackages[index].Handle(), "");
            if (instances[index].IsNull()) {
                return false;
            }
        }

        return !root.IsNull();
    }

    Guid FunctionId(usize index) const noexcept {
        return asset_test::FixedId(FirstFunctionIdValue + index).value;
    }

    // 루트 그래프에 AttributeLayers 노드 하나(L1 = F0, L2 = F1·혼합 F4, L3 = F2·혼합 F4)를 둔다.
    // baseBlend면 L1에도 혼합 F4를 둔다(번역이 보지 않는 칸 — 정규화 시험).
    bool AddLayerNode(bool baseBlend = false) noexcept {
        ObjectRegistry& registry = *env.source;
        return asset_test::WithBorrow<Material>(registry, root, [&](Material& value) noexcept {
            material::AttributeLayersProperties properties(registry.ObjectAllocator());
            const Guid ids[] = {L1, L2, L3};
            const usize layers[] = {0, 1, 2};
            const StringView names[] = {"Stone", "Moss", "Snow"};
            for (usize at = 0; at < 3; ++at) {
                material::LayerStackLayer layer(registry.ObjectAllocator());
                layer.layerId = ids[at];
                layer.layer.assetId = AssetId{FunctionId(layers[at])};
                layer.restrictToLayerRelatives = at == 1;
                if (!layer.displayName.TryAssign(names[at])) {
                    return false;
                }

                if (at > 0 || baseBlend) {
                    layer.blend.assetId = AssetId{FunctionId(4)};
                }

                if (!properties.defaultLayers.layers.TryPushBack(Move(layer))) {
                    return false;
                }
            }

            return SetNode(value, "Material.AttributeLayers", properties);
        });
    }

    // 루트 그래프에 LayerStack 노드 하나를 둔다. 목록에 함수의 번호를 주고, FunctionCount는 빈
    // 칸이다.
    bool AddStackNode(Span<const usize> layers, Span<const usize> blends) noexcept {
        ObjectRegistry& registry = *env.source;
        return asset_test::WithBorrow<Material>(registry, root, [&](Material& value) noexcept {
            material::LayerStackProperties properties(registry.ObjectAllocator());
            const auto fill = [&](Span<const usize> from,
                                  Array<material::MaterialAssetReference>& to) noexcept {
                for (const usize index : from) {
                    material::MaterialAssetReference reference;
                    if (index < FunctionCount) {
                        reference.assetId = AssetId{FunctionId(index)};
                    }

                    if (!to.TryPushBack(reference)) {
                        return false;
                    }
                }

                return true;
            };
            return fill(layers, properties.availableLayers) &&
                   fill(blends, properties.availableBlends) &&
                   SetNode(value, "Material.LayerStack", properties);
        });
    }

    // material의 그래프를 이 노드 하나로 바꾼다.
    template <class Properties>
    bool SetNode(Material& material, StringView typeName, const Properties& properties) noexcept {
        ObjectRegistry& registry = *env.source;
        auto lease = env.types.AcquireValueType(GeneratedType<Properties>::Id(), TypeKind::Struct);
        if (!lease) {
            return false;
        }

        auto saved = SaveStructRecord(env.allocator, registry, registry.OwnerAccess(),
                                      lease.Value(), &properties);
        auto type = registry.Names()->TryIntern(typeName);
        if (!saved || !type) {
            return false;
        }

        material.graph.graphs.Clear();
        nodegraph::Graph main(registry.ObjectAllocator());
        main.id = Guid{0x10, 1};
        material.graph.mainGraph = main.id;
        nodegraph::GraphNode node(registry.ObjectAllocator());
        node.id = Guid{0x11, 1};
        node.type = type.Value();
        node.typeSchemaVersion = 1;
        return node.properties.bytes.TryAppend(saved.Value().View()).IsOk() &&
               main.nodes.TryPushBack(Move(node)).IsOk() &&
               material.graph.graphs.TryPushBack(Move(main)).IsOk();
    }

    struct Entry {
        Guid layerId;
        MaterialLayerLinkState link = MaterialLayerLinkState::LinkedToParent;
        // 자기 레이어·혼합 함수 번호다(없으면 FunctionCount).
        usize layer = FunctionCount;
        usize blend = FunctionCount;
        bool visible = true;
    };

    // index 인스턴스의 부모와 레이어 스택 override를 정한다(entries가 비면 override 없음).
    bool SetInstance(usize index, ObjectHandle parent, Span<const Entry> entries,
                     Span<const Guid> deleted = {}) noexcept {
        ObjectRegistry& registry = *env.source;
        const ObjectAccessContext access = registry.OwnerAccess();
        const ObjectHandle self = instances[index];
        return asset_test::WithBorrow<MaterialInstance>(
            registry, self, [&](MaterialInstance& value) noexcept {
                if (!registry.SetReference(access, self, value.parent, parent) ||
                    !registry.ClearElements(access, self, value.layers)) {
                    return false;
                }

                value.overridesLayerStack = !entries.IsEmpty();
                value.deletedParentLayerIds.Clear();
                if (!value.deletedParentLayerIds.TryAppend(deleted)) {
                    return false;
                }

                for (const Entry& entry : entries) {
                    auto at = registry.AddElement(access, self, value.layers);
                    if (!at) {
                        return false;
                    }

                    MaterialLayerEntry& layer = value.layers[at.Value()];
                    layer.layerId = entry.layerId;
                    layer.linkState = entry.link;
                    layer.visible = entry.visible;
                    if (entry.layer < FunctionCount &&
                        !registry.SetElementReference(access, self, value.layers, at.Value(),
                                                      layer.layer, functions[entry.layer])) {
                        return false;
                    }

                    if (entry.blend < FunctionCount &&
                        !registry.SetElementReference(access, self, value.layers, at.Value(),
                                                      layer.blend, functions[entry.blend])) {
                        return false;
                    }
                }

                return true;
            });
    }

    Result<bool> Resolve(ObjectHandle material,
                         Array<material::MaterialLayerOverride>& out) noexcept {
        ObjectRegistry& registry = *env.source;
        return ResolveMaterialLayerStack(registry, registry.OwnerAccess(), material, out);
    }

    asset_test::AssetEnv env;
    RootRef<Package> rootPackage;
    RootRef<Package> functionPackages[FunctionCount];
    RootRef<Package> instancePackages[InstanceCount];
    ObjectHandle root{};
    ObjectHandle functions[FunctionCount];
    ObjectHandle instances[InstanceCount];
    bool ready = false;
};

using Entry = LayerScene::Entry;

} // namespace

// Layer Stack 노드는 목록에 든 함수만 고르게 한다. 빈 목록이면 고를 것이 없다. Attribute Layers
// 노드에는 목록이 없다.
TEST(MaterialCook_ReadLayerChoices) {
    LayerScene scene;
    REQUIRE(scene.ready);
    SystemAllocator allocator;
    ObjectRegistry& registry = *scene.env.source;
    MaterialLayerChoices choices(allocator);
    const auto read = [&](ObjectHandle material) noexcept {
        return ReadMaterialLayerChoices(registry, registry.OwnerAccess(), material, choices).IsOk();
    };
    CHECK(read(scene.root) && !choices.isLimited);

    const usize layers[] = {1, FunctionCount, 2};
    const usize blends[] = {4};
    REQUIRE(scene.AddStackNode(layers, blends));
    REQUIRE(scene.SetInstance(0, scene.root, {}) && scene.SetInstance(1, scene.instances[0], {}));
    for (const ObjectHandle material : {scene.root, scene.instances[1]}) {
        REQUIRE(read(material));
        CHECK(choices.isLimited);
        // 빈 칸은 뺀다.
        REQUIRE(choices.layers.Size() == 2 && choices.blends.Size() == 1);
        CHECK(choices.layers[0] == scene.FunctionId(1));
        CHECK(choices.layers[1] == scene.FunctionId(2));
        CHECK(choices.blends[0] == scene.FunctionId(4));
    }

    REQUIRE(scene.AddStackNode({}, {}));
    CHECK(read(scene.root) && choices.isLimited);
    CHECK(choices.layers.IsEmpty() && choices.blends.IsEmpty());

    REQUIRE(scene.AddLayerNode());
    CHECK(read(scene.instances[1]) && !choices.isLimited);

    // 앞의 값은 실패해도 남지 않는다.
    choices.isLimited = true;
    REQUIRE(choices.layers.TryPushBack(L1));
    REQUIRE(scene.SetInstance(2, {}, {}));
    CHECK(!read(scene.instances[2]));
    CHECK(!read({}));
    CHECK(!choices.isLimited && choices.layers.IsEmpty());
}

// 화면이 쓰는 스택은 이름과 거르기와 링크 상태까지 든다. 쿠킹이 쓰는 스택과 순서와 값이 같다.
TEST(MaterialCook_ReadLayerStack) {
    LayerScene scene;
    REQUIRE(scene.ready && scene.AddLayerNode());
    SystemAllocator allocator;
    ObjectRegistry& registry = *scene.env.source;
    const ObjectAccessContext access = registry.OwnerAccess();
    MaterialLayerStackView stack(allocator);
    MaterialLayerStackView parent(allocator);
    REQUIRE(parent.deletedParentLayerIds.TryPushBack(LX));
    auto read = ReadMaterialLayerStack(registry, access, scene.root, stack, &parent);
    REQUIRE(read && read.Value() && stack.layers.Size() == 3);
    CHECK(stack.layers[1].displayName.View() == "Moss");
    CHECK(stack.layers[1].restrictsLayer && !stack.layers[1].restrictsBlend);
    CHECK(!stack.layers[2].restrictsLayer);
    // 머티리얼에는 부모가 없다.
    CHECK(parent.layers.IsEmpty() && parent.deletedParentLayerIds.IsEmpty());

    // 이어진 레이어의 이름은 부모의 것이고 거르기는 자기 것이다. 지운 레이어는 부모에 있는 것만
    // 남는다.
    const Entry entries[] = {{L1, MaterialLayerLinkState::LinkedToParent},
                             {L2, MaterialLayerLinkState::LinkedToParent, 3, 3, false},
                             {LX, MaterialLayerLinkState::UnlinkedFromParent, 3, 4}};
    const Guid deleted[] = {L3, LX};
    REQUIRE(scene.SetInstance(0, scene.root, entries, deleted));
    REQUIRE(asset_test::WithBorrow<MaterialInstance>(
        registry, scene.instances[0], [](MaterialInstance& value) noexcept {
            value.layers[1].restrictToBlendRelatives = true;
            return value.layers[1].displayName.TryAssign("Stored").IsOk() &&
                   value.layers[2].displayName.TryAssign("Dust").IsOk();
        }));
    read = ReadMaterialLayerStack(registry, access, scene.instances[0], stack, &parent);
    REQUIRE(read && read.Value() && stack.layers.Size() == 3 && parent.layers.Size() == 3);
    CHECK(stack.layers[1].displayName.View() == "Moss");
    CHECK(stack.layers[1].value.layer == scene.FunctionId(1) && !stack.layers[1].value.visible);
    CHECK(!stack.layers[1].restrictsLayer && stack.layers[1].restrictsBlend);
    CHECK(stack.layers[1].linkState == MaterialLayerLinkState::LinkedToParent);
    CHECK(stack.layers[2].displayName.View() == "Dust");
    CHECK(stack.layers[2].linkState == MaterialLayerLinkState::NotFromParent);
    CHECK(stack.deletedParentLayerIds.Size() == 1 && stack.deletedParentLayerIds[0] == L3);
    CHECK(parent.layers[1].displayName.View() == "Moss" && parent.layers[1].restrictsLayer);

    // 덮지 않은 자식의 레이어는 모두 이어져 있다. 부모의 끊은 상태나 지운 것은 자기 것이 아니다.
    REQUIRE(scene.SetInstance(1, scene.instances[0], {}));
    read = ReadMaterialLayerStack(registry, access, scene.instances[1], stack, &parent);
    REQUIRE(read && read.Value() && stack.layers.Size() == 3 && parent.layers.Size() == 3);
    for (const MaterialLayerView& layer : stack.layers) {
        CHECK(layer.linkState == MaterialLayerLinkState::LinkedToParent);
    }

    CHECK(stack.deletedParentLayerIds.IsEmpty());
    CHECK(stack.layers[2].displayName.View() == "Dust");
    Array<material::MaterialLayerOverride> cooked(allocator);
    Array<material::MaterialLayerOverride> shown(allocator);
    REQUIRE(scene.Resolve(scene.instances[1], cooked));
    for (const MaterialLayerView& layer : stack.layers) {
        REQUIRE(shown.TryPushBack(layer.value));
    }

    CHECK(SameMaterialLayerStacks(cooked.View(), shown.View()));
}

// 자리의 종류와 레이어가 모두 맞는 override만 지운다.
TEST(MaterialInstanceParameterWrite_RemovesLayerScopes) {
    using material::ParameterScopeKind;
    LayerScene scene;
    REQUIRE(scene.ready);
    ObjectRegistry& registry = *scene.env.source;
    const ObjectAccessContext access = registry.OwnerAccess();
    const ObjectHandle instance = scene.instances[0];
    const MaterialLayerScope all[] = {{ParameterScopeKind::Global, {}},
                                      {ParameterScopeKind::Layer, L2},
                                      {ParameterScopeKind::LayerBlend, L2},
                                      {ParameterScopeKind::Layer, L3}};
    const material::MaterialParameterType types[] = {material::MaterialParameterType::Scalar,
                                                     material::MaterialParameterType::StaticSwitch};
    const auto parameterAt = [&](usize at, material::MaterialParameterType type) noexcept {
        MaterialInstanceParameter parameter(scene.env.allocator);
        parameter.type = type;
        parameter.key.ownerAssetId = AssetId{scene.FunctionId(1)};
        parameter.key.parameterId = Guid{0x77, type == types[0] ? 1u : 2u};
        parameter.key.scope.kind = all[at].kind;
        parameter.key.scope.layer = all[at].layerId;
        return parameter;
    };
    const auto isKept = [&](usize at, material::MaterialParameterType type) noexcept {
        bool kept = false;
        CHECK(asset_test::WithBorrow<MaterialInstance>(
            registry, instance, [&](MaterialInstance& value) noexcept {
                MaterialParameterValue own;
                auto found = FindMaterialParameterOverride(registry, access, value,
                                                           parameterAt(at, type), own);
                kept = found && found.Value();
                return found.IsOk();
            }));
        return kept;
    };
    MaterialParameterValue one;
    one.numbers[0] = 1.0;
    for (usize at = 0; at < 4; ++at) {
        for (const material::MaterialParameterType type : types) {
            auto set = SetMaterialParameterOverride(registry, access, instance,
                                                    parameterAt(at, type), one, {});
            REQUIRE(set && set.Value());
        }
    }

    const MaterialLayerScope gone[] = {{ParameterScopeKind::Layer, L2}};
    auto removed = RemoveLayerParameterOverrides(registry, access, instance, gone);
    REQUIRE(removed);
    CHECK(removed.Value());
    for (usize at = 0; at < 4; ++at) {
        for (const material::MaterialParameterType type : types) {
            CHECK(isKept(at, type) == (at != 1));
        }
    }

    removed = RemoveLayerParameterOverrides(registry, access, instance, gone);
    CHECK(removed && !removed.Value());
    CHECK(RemoveLayerParameterOverrides(registry, access, scene.root, gone).Error() ==
          ErrorCode::TypeMismatch);

    removed = RemoveAllLayerParameterOverrides(registry, access, instance);
    CHECK(removed && removed.Value());
    for (usize at = 0; at < 4; ++at) {
        for (const material::MaterialParameterType type : types) {
            CHECK(isKept(at, type) == (at == 0));
        }
    }
}

TEST(MaterialCook_ResolveLayerStack) {
    LayerScene scene;
    REQUIRE(scene.ready);
    SystemAllocator allocator;
    Array<material::MaterialLayerOverride> layers(allocator);

    // 레이어 노드가 없으면 false다(인스턴스 override는 무시).
    const Entry own[] = {{LX, MaterialLayerLinkState::NotFromParent, 3}};
    REQUIRE(scene.SetInstance(9, scene.root, own));
    auto none = scene.Resolve(scene.instances[9], layers);
    REQUIRE(none);
    CHECK(!none.Value());
    CHECK(layers.IsEmpty());

    REQUIRE(scene.AddLayerNode(true));
    auto rooted = scene.Resolve(scene.root, layers);
    REQUIRE(rooted && rooted.Value());
    REQUIRE(layers.Size() == 3);
    CHECK(layers[0].blend == Guid{});
    CHECK(layers[1].blend == scene.FunctionId(4));

    // (a) L1·L3 연결(L3 숨김): 부모 L2를 L1 뒤에 부모 visible로 끼운다.
    const Entry linked[] = {{L1}, {L3, MaterialLayerLinkState::LinkedToParent, 5, 5, false}};
    REQUIRE(scene.SetInstance(0, scene.root, linked));
    REQUIRE(scene.Resolve(scene.instances[0], layers));
    REQUIRE(layers.Size() == 3);
    CHECK(layers[0].layerId == L1);
    CHECK(layers[1].layerId == L2);
    CHECK(layers[1].visible);
    CHECK(layers[2].layerId == L3);
    CHECK(!layers[2].visible);
    CHECK(layers[2].layer == scene.FunctionId(2));

    // (b) L2를 지운 부모 레이어로 두면 끼우지 않는다.
    const Guid deleted[] = {L2};
    REQUIRE(scene.SetInstance(1, scene.root, linked, deleted));
    REQUIRE(scene.Resolve(scene.instances[1], layers));
    REQUIRE(layers.Size() == 2);
    CHECK(layers[1].layerId == L3);

    // (c) 끊긴 L2(자기 함수 F3)는 자기 값이고, 부모 L3은 L2 뒤에 끼운다.
    const Entry unlinked[] = {{L1}, {L2, MaterialLayerLinkState::UnlinkedFromParent, 3, 4}};
    REQUIRE(scene.SetInstance(2, scene.root, unlinked));
    REQUIRE(scene.Resolve(scene.instances[2], layers));
    REQUIRE(layers.Size() == 3);
    CHECK(layers[1].layerId == L2);
    CHECK(layers[1].layer == scene.FunctionId(3));
    CHECK(layers[2].layerId == L3);

    // (d) 기반 레이어가 지워져(부모 0번은 끼우지 않는다) 위로 온 레이어의 혼합은 비운다.
    const Entry upper[] = {{L2}, {L3}};
    const Guid baseDeleted[] = {L1};
    REQUIRE(scene.SetInstance(3, scene.root, upper, baseDeleted));
    REQUIRE(scene.Resolve(scene.instances[3], layers));
    REQUIRE(layers.Size() == 2);
    CHECK(layers[0].layerId == L2);
    CHECK(layers[0].blend == Guid{});

    // (e) Uninitialized·중복 연결·기반 레이어가 0번이 아닌 자리는 CorruptData다.
    const Entry uninitialized[] = {{L1, MaterialLayerLinkState::Uninitialized}};
    REQUIRE(scene.SetInstance(4, scene.root, uninitialized));
    CHECK(scene.Resolve(scene.instances[4], layers).Error() == ErrorCode::CorruptData);
    const Entry twice[] = {{L1}, {L1}};
    REQUIRE(scene.SetInstance(4, scene.root, twice));
    CHECK(scene.Resolve(scene.instances[4], layers).Error() == ErrorCode::CorruptData);
    const Entry baseUp[] = {{LX, MaterialLayerLinkState::NotFromParent, 3}, {L1}};
    REQUIRE(scene.SetInstance(4, scene.root, baseUp));
    CHECK(scene.Resolve(scene.instances[4], layers).Error() == ErrorCode::CorruptData);

    // 변형 판정(12.11절 MS7c — UE 규칙): 레이어 스택 override는 유효 스택이 부모와 같아도 변형이다.
    // 같은 스택이면 번역 입력에 넘기지 않는다(루트 셰이더 집합과 같다).
    const Entry sameAsA[] = {{L1}, {L2}, {L3, MaterialLayerLinkState::LinkedToParent, 5, 5, false}};
    const Entry same[] = {{L1}, {L2}, {L3}};
    REQUIRE(scene.SetInstance(5, scene.instances[0], sameAsA));
    REQUIRE(scene.SetInstance(6, scene.root, same));
    ObjectRegistry& registry = *scene.env.source;
    const ObjectAccessContext access = registry.OwnerAccess();
    const auto variant = [&](usize index) noexcept {
        auto judged = IsMaterialStaticVariant(registry, access, scene.instances[index]);
        return judged ? (judged.Value() ? 1 : 0) : -1;
    };
    CHECK(variant(0) == 1);
    CHECK(variant(5) == 1);
    CHECK(variant(6) == 1);
    REQUIRE(scene.Resolve(scene.instances[5], layers));
    REQUIRE(layers.Size() == 3);
    CHECK(!layers[2].visible);

    // 끊긴 L2가 부모에 없는 id면 자기 레이어(NotFromParent와 같다)이고, 부모 L2·L3은 L1 뒤에 차례로
    // 끼운다(앞선 끼움으로 밀린 자리를 따른다).
    const Entry fresh[] = {{L1}, {LX, MaterialLayerLinkState::UnlinkedFromParent, 3}};
    REQUIRE(scene.SetInstance(7, scene.root, fresh));
    REQUIRE(scene.Resolve(scene.instances[7], layers));
    REQUIRE(layers.Size() == 4);
    CHECK(layers[0].layerId == L1);
    CHECK(layers[1].layerId == L2);
    CHECK(layers[2].layerId == L3);
    CHECK(layers[3].layerId == LX);
    // 끊긴 레이어가 부모 기반 id(L1)로 1번 이상 자리에 있으면 자기 혼합을 쓰므로 허용한다.
    const Entry relinked[] = {{LX, MaterialLayerLinkState::NotFromParent, 3},
                              {L1, MaterialLayerLinkState::UnlinkedFromParent, 0, 4}};
    const Guid restDeleted[] = {L2, L3};
    REQUIRE(scene.SetInstance(8, scene.root, relinked, restDeleted));
    REQUIRE(scene.Resolve(scene.instances[8], layers));
    REQUIRE(layers.Size() == 2);
    CHECK(layers[1].blend == scene.FunctionId(4));
    // 빈 스택 위에 부모 레이어를 끼워야 하면 CorruptData다(UE 범위 assert).
    const Entry gone[] = {{L1, MaterialLayerLinkState::LinkedToParent}};
    const Guid baseGone[] = {L2};
    REQUIRE(scene.SetInstance(8, scene.instances[3], gone, baseGone));
    CHECK(scene.Resolve(scene.instances[8], layers).Error() == ErrorCode::CorruptData);

    // 2단 사슬: (c) 아래에서 L3을 숨긴 자식은 (c)의 끊긴 L2를 연결로 받는다.
    const Entry second[] = {{L1}, {L2}, {L3, MaterialLayerLinkState::LinkedToParent, 5, 5, false}};
    REQUIRE(scene.SetInstance(8, scene.instances[2], second));
    REQUIRE(scene.Resolve(scene.instances[8], layers));
    REQUIRE(layers.Size() == 3);
    CHECK(layers[1].layer == scene.FunctionId(3));
    CHECK(!layers[2].visible);
    CHECK(variant(8) == 1);

    // 레이어 scope static override는 그 레이어 값이고 Global 키와 따로 남는다(MS7a0).
    REQUIRE(asset_test::WithBorrow<MaterialInstance>(
        registry, scene.instances[6], [&](MaterialInstance& value) noexcept {
            material::StaticSwitchOverride global(value.staticSwitchOverrides.GetAllocator());
            global.key.parameterId = Guid{0x77, 30};
            global.value = true;
            material::StaticSwitchOverride layered(value.staticSwitchOverrides.GetAllocator());
            layered.key.parameterId = Guid{0x77, 30};
            layered.key.scope.kind = material::ParameterScopeKind::Layer;
            layered.key.scope.layer = L2;
            layered.value = false;
            return value.staticSwitchOverrides.TryPushBack(Move(global)).IsOk() &&
                   value.staticSwitchOverrides.TryPushBack(Move(layered)).IsOk();
        }));

    // 유효 입력: 루트와 다르면 overridesLayers다.
    MaterialStaticVariantInputs inputs(allocator);
    REQUIRE(ResolveMaterialStaticVariantInputs(registry, access, scene.instances[0], inputs));
    CHECK(inputs.overridesLayers);
    CHECK(inputs.layers.Size() == 3);
    REQUIRE(ResolveMaterialStaticVariantInputs(registry, access, scene.instances[6], inputs));
    CHECK(!inputs.overridesLayers);
    REQUIRE(inputs.statics.Size() == 2);
    bool sawGlobal = false;
    bool sawLayer = false;
    for (const material::MaterialStaticParameterValue& value : inputs.statics) {
        if (value.scope == material::ParameterScopeKind::Layer) {
            sawLayer = value.layer == L2 && !value.value;
        } else {
            sawGlobal = value.value;
        }
    }

    CHECK(sawGlobal);
    CHECK(sawLayer);
}

} // namespace material_layer_resolve_tests_file
