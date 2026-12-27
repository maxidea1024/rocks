#include "MaterialCookProcessorTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <MaterialCook/MaterialFunctionChain.h>
#include <MaterialCook/MaterialFunctionInstancePreview.h>
#include <MaterialCook/MaterialFunctionPreview.h>
#include <MaterialCook/MaterialInstanceParameterList.h>
#include <MaterialCook/MaterialInstanceParameterWrite.h>
#include <MaterialSchema/MaterialNodeLibrary.h>

// 함수 인스턴스를 보이는 임시 머티리얼 인스턴스의 시험이다(Docs/Design/MaterialEditor 15.7절): 부모
// 사슬 읽기, 함수 인스턴스의 override 쓰기, 사슬을 합친 인스턴스, 그 인스턴스의 쿠킹.

#if ROCKS_WITH_EDITOR_DATA
namespace rocks::material_cook_test {

namespace {

constexpr uint64 PreviewRootIdValue = 0xaa0;
constexpr uint64 PreviewInstanceIdValue = 0xaa1;
constexpr uint64 ParentIdValue = 0xaa2;
constexpr uint64 LeafIdValue = 0xaa3;
constexpr usize FunctionSlot = 2;
constexpr usize PreviewRootSlot = 3;
constexpr Guid PreviewSwitchNodeId{0x12, 0x21};
constexpr Guid PreviewConstantNodeId{0x12, 0x22};
constexpr Guid PreviewSwitchId{0x67, 0x21};
constexpr Guid PreviewTextureId{0x67, 0x22};
constexpr Guid PreviewOtherTextureId{0x67, 0x23};
constexpr Guid PreviewCallId{0x67, 0x24};
constexpr Guid PreviewNestedCallId{0x67, 0x25};

// 함수(UseInner ? Inner : 3) ← parent ← leaf와, 함수의 임시 머티리얼 root, 그 인스턴스 made다.
struct InstancePreviewScene {
    enum Slot : usize {
        Made,
        Parent,
        Leaf,
        SlotCount
    };

    InstancePreviewScene() noexcept {
        if (!scene.ready) {
            return;
        }

        function = scene.MakeAsset<MaterialFunction>(FunctionIdValue, FunctionSlot);
        root = scene.MakeAsset<Material>(PreviewRootIdValue, PreviewRootSlot);
        if (function.IsNull() || root.IsNull() || !scene.CallFunction(function) || !AddSwitch() ||
            !BuildFunctionPreviewMaterial(Gather(), function, root)) {
            return;
        }

        made = Make<MaterialInstance>(PreviewInstanceIdValue, Made);
        parent = Make<MaterialFunctionInstance>(ParentIdValue, Parent);
        leaf = Make<MaterialFunctionInstance>(LeafIdValue, Leaf);
        ready = !made.IsNull() && !parent.IsNull() && !leaf.IsNull() &&
                SetParent(parent, function) && SetParent(leaf, parent);
    }

    template <typename T>
    ObjectHandle Make(uint64 id, Slot slot) noexcept {
        ObjectRegistry& registry = *scene.env.source;
        auto package = NewPackage(registry, registry.OwnerAccess(), asset_test::FixedId(id),
                                  PackageKind::Editor);
        if (!package) {
            return {};
        }

        packages[slot] = Move(package.Value());
        return scene.opener.Add(asset_test::FixedId(id), packages[slot].Handle())
                   ? asset_test::Make<T>(registry, GeneratedType<T>::Id(), packages[slot].Handle(),
                                         "")
                   : ObjectHandle{};
    }

    bool AddSwitch() noexcept {
        NamePool& names = *scene.env.source->Names();
        return asset_test::WithBorrow<MaterialFunction>(
            *scene.env.source, function, [&](MaterialFunction& value) noexcept {
                material::StaticSwitchParameterProperties flag;
                flag.parameterName = names.TryIntern("UseInner").Value();
                flag.parameterId = PreviewSwitchId;
                flag.defaultValue = true;
                material::ConstantProperties three;
                three.r = 3.0f;
                if (!scene.AddNode(value.graph, PreviewSwitchNodeId,
                                   "Material.StaticSwitchParameter", &flag) ||
                    !scene.AddNode(value.graph, PreviewConstantNodeId, "Material.Constant",
                                   &three) ||
                    !scene.Connect(value.graph, InnerNodeId, "Result", PreviewSwitchNodeId, "A") ||
                    !scene.Connect(value.graph, PreviewConstantNodeId, "Result",
                                   PreviewSwitchNodeId, "B")) {
                    return false;
                }

                for (nodegraph::GraphEdge& edge : value.graph.graphs[0].edges) {
                    if (edge.toNode == FunctionOutputNodeId) {
                        edge.fromNode = PreviewSwitchNodeId;
                    }
                }

                return true;
            });
    }

    bool SetParent(ObjectHandle instance, ObjectHandle to) noexcept {
        ObjectRegistry& registry = *scene.env.source;
        return asset_test::WithBorrow<MaterialFunctionInstance>(
            registry, instance, [&](MaterialFunctionInstance& value) noexcept {
                return registry.SetReference(registry.OwnerAccess(), instance, value.parent, to)
                    .IsOk();
            });
    }

    MaterialCookGatherContext Gather() noexcept {
        return {scene.env.source.Get(), scene.env.source->OwnerAccess(), &scene.opener,
                nodes ? nodes.Value().Get() : nullptr};
    }

    // 함수에 바로 든 파라미터다. call이 있으면 그 호출 안의 것이다.
    MaterialInstanceParameter Parameter(material::MaterialParameterType type, Guid id,
                                        AssetId owner, Guid call = {}) noexcept {
        MaterialInstanceParameter parameter(scene.env.allocator);
        parameter.type = type;
        parameter.key.ownerAssetId = owner;
        parameter.key.parameterId = id;
        if (!(call == Guid{})) {
            parameter.key.scope.kind = material::ParameterScopeKind::FunctionCall;
            CHECK(parameter.key.scope.callPath.TryPushBack(call));
        }

        return parameter;
    }

    MaterialInstanceParameter OfFunction(material::MaterialParameterType type, Guid id) noexcept {
        return Parameter(type, id, asset_test::FixedId(FunctionIdValue));
    }

    Result<bool> SetNumber(ObjectHandle instance, const MaterialInstanceParameter& parameter,
                           double number) noexcept {
        MaterialParameterValue value;
        value.numbers[0] = number;
        return SetMaterialParameterOverride(*scene.env.source, scene.env.source->OwnerAccess(),
                                            instance, parameter, value, {});
    }

    // 텍스처를 덮는다. isNone이면 None이다.
    Result<bool> SetTexture(ObjectHandle instance, Guid id, bool isNone) noexcept {
        MaterialParameterValue value;
        value.asset = isNone ? Guid{} : asset_test::FixedId(BrickIdValue).value;
        return SetMaterialParameterOverride(
            *scene.env.source, scene.env.source->OwnerAccess(), instance,
            OfFunction(material::MaterialParameterType::Texture, id), value,
            isNone ? ObjectHandle{} : scene.brick);
    }

    // made가 스스로 덮은 값이다. 덮지 않았으면 비어 있다.
    Optional<MaterialParameterValue> Own(const MaterialInstanceParameter& parameter) noexcept {
        Optional<MaterialParameterValue> own;
        ObjectRegistry& registry = *scene.env.source;
        CHECK(asset_test::WithBorrow<MaterialInstance>(
            registry, made, [&](MaterialInstance& value) noexcept {
                MaterialParameterValue read;
                auto found = FindMaterialParameterOverride(registry, registry.OwnerAccess(), value,
                                                           parameter, read);
                if (found && found.Value()) {
                    own = read;
                }

                return found.IsOk();
            }));
        return own;
    }

    Result<void> Build(Span<const ObjectHandle> instances) noexcept {
        return BuildFunctionInstancePreview(Gather(),
                                            {.instances = instances,
                                             .parent = root,
                                             .root = asset_test::FixedId(PreviewRootIdValue)},
                                            made);
    }

    Result<SharedPtr<const material::MaterialNodeSnapshot>> nodes =
        material::MaterialNodeLibrary::Get().Current();
    ProcessorScene scene;
    RootRef<Package> packages[SlotCount];
    ObjectHandle function;
    ObjectHandle root;
    ObjectHandle made;
    ObjectHandle parent;
    ObjectHandle leaf;
    bool ready = false;
};

} // namespace

TEST(MaterialFunctionChain_ReadsParents) {
    InstancePreviewScene rig;
    REQUIRE(rig.ready);
    MaterialFunctionChain chain;
    REQUIRE(ReadMaterialFunctionChain(rig.Gather(), rig.leaf, chain));
    REQUIRE(chain.Instances().Size() == 2);
    CHECK(chain.instances[0] == rig.leaf);
    CHECK(chain.instances[1] == rig.parent);
    CHECK(chain.function == rig.function);

    // 함수에서 시작하면 인스턴스가 없다. 전에 읽은 것은 남지 않는다.
    REQUIRE(ReadMaterialFunctionChain(rig.Gather(), rig.function, chain));
    CHECK(chain.Instances().IsEmpty());
    CHECK(chain.function == rig.function);

    // 끊긴 사슬이다.
    REQUIRE(rig.SetParent(rig.parent, {}));
    REQUIRE(ReadMaterialFunctionChain(rig.Gather(), rig.leaf, chain));
    CHECK(chain.Instances().Size() == 2);
    CHECK(chain.function.IsNull());

    // 도는 사슬이다.
    REQUIRE(rig.SetParent(rig.parent, rig.leaf));
    CHECK(ReadMaterialFunctionChain(rig.Gather(), rig.leaf, chain).Error() ==
          ErrorCode::CorruptData);
}

// override 쓰기는 함수 인스턴스도 받는다.
TEST(MaterialInstanceParameterWrite_FunctionInstance) {
    using material::MaterialParameterType;
    InstancePreviewScene rig;
    REQUIRE(rig.ready);
    ObjectRegistry& registry = *rig.scene.env.source;
    const ObjectAccessContext access = registry.OwnerAccess();
    const MaterialInstanceParameter inner = rig.OfFunction(MaterialParameterType::Scalar, InnerId);
    const MaterialInstanceParameter flag =
        rig.OfFunction(MaterialParameterType::StaticSwitch, PreviewSwitchId);
    auto set = rig.SetNumber(rig.leaf, inner, 0.5);
    CHECK(set && set.Value());
    set = rig.SetNumber(rig.leaf, inner, 0.5);
    CHECK(set && !set.Value());
    set = rig.SetNumber(rig.leaf, flag, 0.0);
    CHECK(set && set.Value());
    set = rig.SetTexture(rig.leaf, PreviewTextureId, false);
    CHECK(set && set.Value());
    CHECK(asset_test::WithBorrow<MaterialFunctionInstance>(
        registry, rig.leaf, [&](MaterialFunctionInstance& value) noexcept {
            MaterialParameterValue own;
            auto found = FindMaterialParameterOverride(registry, access, value, inner, own);
            CHECK(found && found.Value() && own.numbers[0] == 0.5);
            return value.scalarOverrides.Size() == 1 && value.staticSwitchOverrides.Size() == 1 &&
                   value.textureOverrides.Size() == 1 &&
                   value.textureOverrides[0].value.Handle() == rig.scene.brick;
        }));

    // 함수 인스턴스에는 dynamic bool이 없다(UE와 같다).
    const MaterialInstanceParameter dynamicBool =
        rig.OfFunction(MaterialParameterType::DynamicBool, PreviewSwitchId);
    CHECK(rig.SetNumber(rig.leaf, dynamicBool, 1.0).Error() == ErrorCode::Unsupported);
    CHECK(ClearMaterialParameterOverride(registry, access, rig.leaf, dynamicBool).Error() ==
          ErrorCode::Unsupported);

    // 소유 에셋은 보지 않는다(번역과 같다). 있던 원소에 쓴다.
    const MaterialInstanceParameter renamed =
        rig.Parameter(MaterialParameterType::Scalar, InnerId, asset_test::FixedId(MaterialIdValue));
    set = rig.SetNumber(rig.leaf, renamed, 0.625);
    CHECK(set && set.Value());
    CHECK(asset_test::WithBorrow<MaterialFunctionInstance>(
        registry, rig.leaf, [&](MaterialFunctionInstance& value) noexcept {
            MaterialParameterValue own;
            auto found = FindMaterialParameterOverride(registry, access, value, inner, own);
            return found && found.Value() && own.numbers[0] == 0.625 &&
                   value.scalarOverrides.Size() == 1;
        }));

    // inner만 아는 목록이면 나머지 둘은 갈 곳이 없다.
    const Span<const MaterialInstanceParameter> known(&inner, 1);
    auto count = CountUnknownParameterOverrides(registry, access, rig.leaf, known);
    CHECK(count && count.Value() == 2);
    auto removed = RemoveUnknownParameterOverrides(registry, access, rig.leaf, known);
    CHECK(removed && removed.Value());
    count = CountUnknownParameterOverrides(registry, access, rig.leaf, known);
    CHECK(count && count.Value() == 0);
    auto cleared = ClearMaterialParameterOverride(registry, access, rig.leaf, inner);
    CHECK(cleared && cleared.Value());
    count = CountUnknownParameterOverrides(registry, access, rig.leaf, {});
    CHECK(count && count.Value() == 0);
}

// 가까운 인스턴스의 값이 이기고, None으로 덮은 텍스처는 뒤의 텍스처에 자리를 내준다. 함수에 바로 든
// 파라미터의 키만 임시 머티리얼의 것이 된다.
TEST(MaterialFunctionInstancePreview_MergesChain) {
    using material::MaterialParameterType;
    InstancePreviewScene rig;
    REQUIRE(rig.ready);
    const AssetId root = asset_test::FixedId(PreviewRootIdValue);
    const AssetId elsewhere = asset_test::FixedId(MaterialIdValue);
    const MaterialInstanceParameter inner = rig.OfFunction(MaterialParameterType::Scalar, InnerId);
    const MaterialInstanceParameter nested =
        rig.Parameter(MaterialParameterType::Scalar, InnerId, elsewhere, PreviewCallId);
    REQUIRE(rig.SetNumber(rig.parent, inner, 0.25));
    REQUIRE(rig.SetNumber(rig.parent, nested, 0.125));
    REQUIRE(rig.SetNumber(
        rig.parent, rig.OfFunction(MaterialParameterType::StaticSwitch, PreviewSwitchId), 0.0));
    REQUIRE(rig.SetTexture(rig.parent, PreviewTextureId, false));
    REQUIRE(rig.SetTexture(rig.parent, PreviewOtherTextureId, true));
    REQUIRE(rig.SetNumber(rig.leaf, inner, 0.75));
    REQUIRE(rig.SetTexture(rig.leaf, PreviewTextureId, true));
    REQUIRE(rig.SetTexture(rig.leaf, PreviewOtherTextureId, true));

    const MaterialInstanceParameter rootInner =
        rig.Parameter(MaterialParameterType::Scalar, InnerId, root);
    const MaterialInstanceParameter texture =
        rig.Parameter(MaterialParameterType::Texture, PreviewTextureId, root);
    const MaterialInstanceParameter otherTexture =
        rig.Parameter(MaterialParameterType::Texture, PreviewOtherTextureId, root);
    const ObjectHandle all[] = {rig.leaf, rig.parent};
    REQUIRE(rig.Build(Span<const ObjectHandle>(all)));
    auto own = rig.Own(rootInner);
    CHECK(own.HasValue() && own->numbers[0] == 0.75);
    CHECK(!rig.Own(inner).HasValue());
    own = rig.Own(nested);
    CHECK(own.HasValue() && own->numbers[0] == 0.125);
    own = rig.Own(rig.Parameter(MaterialParameterType::StaticSwitch, PreviewSwitchId, root));
    CHECK(own.HasValue() && own->numbers[0] == 0.0);
    own = rig.Own(texture);
    CHECK(own.HasValue() && own->asset == asset_test::FixedId(BrickIdValue).value);
    own = rig.Own(otherTexture);
    CHECK(own.HasValue() && own->asset == Guid{});
    ObjectRegistry& registry = *rig.scene.env.source;
    CHECK(asset_test::WithBorrow<MaterialInstance>(
        registry, rig.made, [&](MaterialInstance& value) noexcept {
            return value.parent.Handle() == rig.root && value.scalarOverrides.Size() == 2 &&
                   value.textureOverrides.Size() == 2;
        }));

    // 다시 채우면 전의 값은 남지 않는다. 잎만이면 None도 그대로 보인다.
    REQUIRE(rig.Build(Span<const ObjectHandle>(all, 1)));
    CHECK(!rig.Own(nested).HasValue());
    own = rig.Own(texture);
    CHECK(own.HasValue() && own->asset == Guid{});
    REQUIRE(rig.Build({}));
    CHECK(!rig.Own(rootInner).HasValue());

    // 함수 인스턴스는 그대로다.
    CHECK(asset_test::WithBorrow<MaterialFunctionInstance>(
        registry, rig.leaf, [&](MaterialFunctionInstance& value) noexcept {
            return value.parent.Handle() == rig.parent && value.scalarOverrides.Size() == 1 &&
                   value.scalarOverrides[0].key.ownerAssetId ==
                       asset_test::FixedId(FunctionIdValue);
        }));
}

// 저장한 소유 에셋이 낡았으면 지금 부르는 함수의 것이 된다. 안쪽 호출은 부른 함수 인스턴스의
// 바탕 함수에서 찾는다.
TEST(MaterialFunctionInstancePreview_FollowsTheCalls) {
    using material::MaterialParameterType;
    InstancePreviewScene rig;
    REQUIRE(rig.ready);
    ObjectRegistry& registry = *rig.scene.env.source;
    const AssetId stale = asset_test::FixedId(MaterialIdValue);
    const AssetId innermost = asset_test::FixedId(BrickIdValue);
    const auto addCall = [&](nodegraph::GraphDocument& graph, Guid node, AssetId callee) noexcept {
        material::FunctionCallProperties call(registry.ObjectAllocator());
        call.materialFunction.assetId = callee;
        return rig.scene.AddNode(graph, node, "Material.FunctionCall", &call);
    };
    REQUIRE(asset_test::WithBorrow<Material>(registry, rig.root, [&](Material& value) noexcept {
        return addCall(value.graph, PreviewCallId, asset_test::FixedId(LeafIdValue));
    }));
    REQUIRE(asset_test::WithBorrow<MaterialFunction>(
        registry, rig.function, [&](MaterialFunction& value) noexcept {
            return addCall(value.graph, PreviewNestedCallId, innermost);
        }));

    const auto nested = [&](AssetId owner, bool isGone) noexcept {
        MaterialInstanceParameter parameter =
            rig.Parameter(MaterialParameterType::Scalar, InnerId, owner, PreviewCallId);
        CHECK(parameter.key.scope.callPath.TryPushBack(isGone ? PreviewSwitchId
                                                              : PreviewNestedCallId));
        return parameter;
    };
    const MaterialInstanceParameter outer =
        rig.Parameter(MaterialParameterType::Scalar, InnerId, stale, PreviewCallId);
    REQUIRE(rig.SetNumber(rig.parent, outer, 0.25));
    REQUIRE(rig.SetNumber(rig.parent, nested(stale, false), 0.5));
    REQUIRE(rig.SetNumber(rig.parent, nested(stale, true), 0.75));
    REQUIRE(rig.Build(Span<const ObjectHandle>(&rig.parent, 1)));

    auto own = rig.Own(rig.Parameter(MaterialParameterType::Scalar, InnerId,
                                     asset_test::FixedId(LeafIdValue), PreviewCallId));
    CHECK(own.HasValue() && own->numbers[0] == 0.25);
    CHECK(!rig.Own(outer).HasValue());
    own = rig.Own(nested(innermost, false));
    CHECK(own.HasValue() && own->numbers[0] == 0.5);
    // 따라갈 수 없는 호출은 저장한 키 그대로다.
    own = rig.Own(nested(stale, true));
    CHECK(own.HasValue() && own->numbers[0] == 0.75);
}

TEST(MaterialFunctionInstancePreview_Rejects) {
    using material::MaterialParameterType;
    InstancePreviewScene rig;
    REQUIRE(rig.ready);
    const MaterialInstanceParameter inner = rig.OfFunction(MaterialParameterType::Scalar, InnerId);
    REQUIRE(rig.SetNumber(rig.leaf, inner, 0.75));
    const AssetId root = asset_test::FixedId(PreviewRootIdValue);
    CHECK(BuildFunctionInstancePreview(rig.Gather(), {{}, {}, root}, rig.made).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(BuildFunctionInstancePreview({}, {{}, rig.root, root}, rig.made).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(rig.Build(Span<const ObjectHandle>(&rig.function, 1)).Error() == ErrorCode::TypeMismatch);
    // 함수 인스턴스를 채울 수는 없다. 그 인스턴스의 override도 지우지 않는다.
    CHECK(BuildFunctionInstancePreview(rig.Gather(), {{}, rig.root, root}, rig.leaf).Error() ==
          ErrorCode::TypeMismatch);
    CHECK(asset_test::WithBorrow<MaterialFunctionInstance>(
        *rig.scene.env.source, rig.leaf, [&](MaterialFunctionInstance& value) noexcept {
            return value.scalarOverrides.Size() == 1 && value.parent.Handle() == rig.parent;
        }));
}

// static 값을 덮은 함수 인스턴스는 고른 출력을 보이는 변형으로 쿠킹한다.
TEST(MaterialFunctionInstancePreview_CooksViewedOutput) {
    using material::MaterialParameterType;
    InstancePreviewScene rig;
    REQUIRE(rig.ready);
    REQUIRE(rig.SetNumber(
        rig.leaf, rig.OfFunction(MaterialParameterType::StaticSwitch, PreviewSwitchId), 0.0));
    REQUIRE(rig.Build(Span<const ObjectHandle>(&rig.leaf, 1)));
    ProcessorScene& scene = rig.scene;
    MaterialShaderBundleTable table(scene.env.allocator);
    MaterialCookProcessor materials(scene.env.allocator,
                                    Span<const shader::ShaderFormatFacts>(scene.formats), nullptr);
    materials.SetBundleTable(&table);
    MaterialInstanceCookProcessor instances(materials);
    const auto cook = [&](CookProcessor& processor, ObjectHandle package, uint64 id,
                          Guid viewed) noexcept {
        scene.entry.copyUse.previewNode = viewed;
        CookOut out(scene.env.allocator);
        CookContext context = scene.Context(package, id, out);
        const MaterialShaderBundleRecord* record =
            processor.Cook(context) ? table.Find(asset_test::FixedId(id), context.cookKey)
                                    : nullptr;
        return record != nullptr && record->sets.Size() == 1 ? record->sets[0].shaderSetId
                                                             : ContentHash{};
    };
    const auto cookRoot = [&](Guid viewed) noexcept {
        return cook(materials, scene.packages[PreviewRootSlot].Handle(), PreviewRootIdValue,
                    viewed);
    };
    const auto cookInstance = [&](Guid viewed) noexcept {
        return cook(instances, rig.packages[InstancePreviewScene::Made].Handle(),
                    PreviewInstanceIdValue, viewed);
    };
    const ContentHash innerBranch = cookRoot(FunctionOutputNodeId);
    REQUIRE(!(innerBranch == ContentHash{}));
    const ContentHash constantBranch = cookInstance(FunctionOutputNodeId);
    REQUIRE(!(constantBranch == ContentHash{}));
    CHECK(!(constantBranch == innerBranch));
    // 출력 노드가 아닌 노드도 볼 수 있다.
    const ContentHash innerNode = cookInstance(InnerNodeId);
    REQUIRE(!(innerNode == ContentHash{}));
    CHECK(!(innerNode == constantBranch));
}

} // namespace rocks::material_cook_test
#endif
