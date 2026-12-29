#include "MaterialCookProcessorTestSupport.h"

#include <Base/Compiler.h>
#include <MaterialCook/MaterialUsedTextures.h>

// 머티리얼이 쓰는 텍스처 모으기 시험이다(Docs/Design/MeshEditor 8.7.1절 4 — UE GetUsedTextures):
// 닿는 텍스처만, 인스턴스 override(사슬·null·중복), 함수 호출 자리와 레이어마다 따로인 키, 함수
// 인스턴스 기본값, sparse volume texture, 번역 실패와 오류를 본다.
namespace rocks::material_cook_test {

#if ROCKS_WITH_EDITOR_DATA
namespace {

constexpr uint64 TwinIdValue = 0xb20;
constexpr uint64 OtherIdValue = 0xb21;
constexpr uint64 TexturedParentIdValue = 0xb22;
constexpr uint64 ChildIdValue = 0xb23;
constexpr uint64 UsedFunctionIdValue = 0xb24;
constexpr uint64 VolumeIdValue = 0xb25;
constexpr uint64 OtherVolumeIdValue = 0xb26;
constexpr usize UsedAssets = 7;
// BuildBudgetGraph의 파라미터 id다(번호 + 1).
constexpr uint64 BudgetParameterHigh = 0x200;
constexpr Guid TintId{0x67, 41};
constexpr Guid FirstCallId{0x14, 1};
constexpr Guid SecondCallId{0x14, 2};
constexpr Guid UsedLayerId{0x69, 11};
// 루트 그래프의 AttributeLayers 노드다(레이어 파라미터 키의 호출 경로에 든다).
constexpr Guid LayersNodeId{0x14, 5};

// 텍스처 둘·부모와 자식 인스턴스·함수·SVT 둘을 더한 장면이다.
struct UsedScene : ProcessorScene {
    UsedScene() noexcept : catalog(env.allocator, *env.source->Names()), used(env.allocator) {
        ready = ready && catalog.Initialize().IsOk() && Add<Texture2D>(TwinIdValue, twin) &&
                Add<Texture2D>(OtherIdValue, other) &&
                Add<MaterialInstance>(TexturedParentIdValue, parent) &&
                Add<MaterialInstance>(ChildIdValue, child) &&
                Add<MaterialFunction>(UsedFunctionIdValue, function) &&
                Add<StaticSparseVolumeTexture>(VolumeIdValue, volume) &&
                Add<StaticSparseVolumeTexture>(OtherVolumeIdValue, otherVolume) &&
                SetParent(parent, material) && SetParent(child, parent);
    }

    template <typename T>
    bool Add(uint64 id, ObjectHandle& out) noexcept {
        ObjectRegistry& registry = *env.source;
        auto made = NewPackage(registry, registry.OwnerAccess(), asset_test::FixedId(id),
                               PackageKind::Editor);
        if (!made) {
            return false;
        }

        owned[count] = Move(made.Value());
        const ObjectHandle package = owned[count++].Handle();
        out = asset_test::Make<T>(registry, GeneratedType<T>::Id(), package, "");
        return opener.Add(asset_test::FixedId(id), package) && !out.IsNull();
    }

    bool SetParent(ObjectHandle instance, ObjectHandle to) noexcept {
        ObjectRegistry& registry = *env.source;
        return asset_test::WithBorrow<MaterialInstance>(
            registry, instance, [&](MaterialInstance& value) noexcept {
                return registry.SetReference(registry.OwnerAccess(), instance, value.parent, to)
                    .IsOk();
            });
    }

    // instance에 텍스처(또는 SVT) override를 더한다. at은 FunctionCall이면 호출 노드, Layer면
    // 레이어 id다(레이어 키의 호출 경로는 LayersNodeId다 — 번역의 출처와 같다).
    bool Override(ObjectHandle instance, uint64 owner, Guid parameter, ObjectHandle texture,
                  material::ParameterScopeKind scope = material::ParameterScopeKind::Global,
                  Guid at = {}, bool sparseVolume = false) noexcept {
        ObjectRegistry& registry = *env.source;
        const ObjectAccessContext access = registry.OwnerAccess();
        const auto add = [&](auto& overrides) noexcept {
            auto index = registry.AddElement(access, instance, overrides);
            if (!index) {
                return false;
            }

            auto& item = overrides[index.Value()];
            item.key.ownerAssetId = asset_test::FixedId(owner);
            item.key.parameterId = parameter;
            item.key.scope.kind = scope;
            if (scope == material::ParameterScopeKind::Layer) {
                item.key.scope.layer = at;
                if (!item.key.scope.callPath.TryPushBack(LayersNodeId)) {
                    return false;
                }
            } else if (scope == material::ParameterScopeKind::FunctionCall &&
                       !item.key.scope.callPath.TryPushBack(at)) {
                return false;
            }

            return texture.IsNull() || registry
                                           .SetElementReference(access, instance, overrides,
                                                                index.Value(), item.value, texture)
                                           .IsOk();
        };
        return asset_test::WithBorrow<MaterialInstance>(
            registry, instance, [&](MaterialInstance& value) noexcept {
                return sparseVolume ? add(value.sparseVolumeTextureOverrides)
                                    : add(value.textureOverrides);
            });
    }

    // 텍스처 파라미터 Tint(기본 Brick)의 RGB를 내는 함수 본문이다(layer면 레이어 함수).
    bool BuildFunction(bool layer) noexcept {
        ObjectRegistry& registry = *env.source;
        NamePool& names = *registry.Names();
        return asset_test::WithBorrow<MaterialFunction>(
            registry, function, [&](MaterialFunction& value) noexcept {
                value.usage = layer ? material::MaterialFunctionUsage::Layer
                                    : material::MaterialFunctionUsage::General;
                value.graph.domain = names.TryIntern("MaterialFunction").Value();
                value.graph.mainGraph = FunctionGraphId;
                nodegraph::Graph main(registry.ObjectAllocator());
                main.id = FunctionGraphId;
                material::TextureSampleParameter2DProperties tint(registry.ObjectAllocator());
                tint.texture.assetId = asset_test::FixedId(BrickIdValue);
                tint.parameterName = names.TryIntern("Tint").Value();
                tint.parameterId = TintId;
                const Guid tintNode{0x12, 50};
                if (!value.graph.graphs.TryPushBack(Move(main)) ||
                    !AddNode(value.graph, tintNode, "Material.TextureSampleParameter2D", &tint)) {
                    return false;
                }

                if (!layer) {
                    material::FunctionOutputProperties output(registry.ObjectAllocator());
                    output.outputName = names.TryIntern("Result").Value();
                    output.id = FunctionOutputId;
                    return AddNode(value.graph, FunctionOutputNodeId, "Material.FunctionOutput",
                                   &output) &&
                           Connect(value.graph, tintNode, "RGB", FunctionOutputNodeId, "A");
                }

                material::LayerOutputProperties output(registry.ObjectAllocator());
                output.outputName = names.TryIntern("Result").Value();
                output.id = FunctionOutputId;
                const Guid makeNode{0x12, 51};
                return AddNode<material::ConstantProperties>(value.graph, makeNode,
                                                             "Material.MakeAttributes", nullptr) &&
                       AddNode(value.graph, FunctionOutputNodeId, "Material.LayerOutput",
                               &output) &&
                       Connect(value.graph, tintNode, "RGB", makeNode, "BaseColor") &&
                       Connect(value.graph, makeNode, "Result", FunctionOutputNodeId, "A");
            });
    }

    // 루트 Emissive를 node의 pin으로 돌린다(벽돌 샘플 노드는 연결 없이 남는다).
    bool DriveEmissive(Material& value, Guid node, Name pin) noexcept {
        for (nodegraph::GraphEdge& edge : value.graph.graphs[0].edges) {
            if (edge.toNode == UnlitNodeId) {
                edge.fromNode = node;
                edge.fromPin = pin;
                return true;
            }
        }

        return false;
    }

    // 모은 결과가 순서와 무관하게 first·second(null이면 first만)인가다. 번역했고 중복이 없어야
    // 한다.
    bool Uses(ObjectHandle target, ObjectHandle first, ObjectHandle second = {}) noexcept {
        auto collected = Collect(target);
        if (!collected || !collected.Value()) {
            return false;
        }

        if (second.IsNull()) {
            return used.Size() == 1 && used[0] == first;
        }

        return used.Size() == 2 &&
               ((used[0] == first && used[1] == second) || (used[0] == second && used[1] == first));
    }

    Result<bool> Collect(ObjectHandle target) noexcept {
        const MaterialCookGatherContext gather{env.source.Get(), env.source->OwnerAccess(), &opener,
                                               &catalog.Nodes()};
        return CollectMaterialUsedTextures(gather, catalog.Catalog(), target, used);
    }

    MaterialCookCatalog catalog;
    Array<ObjectHandle> used;
    RootRef<Package> owned[UsedAssets];
    usize count = 0;
    ObjectHandle twin{};
    ObjectHandle other{};
    ObjectHandle parent{};
    ObjectHandle child{};
    ObjectHandle function{};
    ObjectHandle volume{};
    ObjectHandle otherVolume{};
};

} // namespace

// 루트와 덮지 않은 인스턴스는 닿는 텍스처만이다: 연결 없는 노드의 텍스처는 참조 표에는 있어도
// 빠지고, 저장(참조 동기화) 전 편집도 반영한다.
TEST(MaterialCook_UsedTexturesReachedOnly) {
    UsedScene scene;
    REQUIRE(scene.ready);
    CHECK(scene.Uses(scene.material, scene.brick));
    CHECK(scene.Uses(scene.parent, scene.brick));
    CHECK(scene.Uses(scene.child, scene.brick));

    ObjectRegistry& registry = *scene.env.source;
    constexpr Guid TwinNodeId{0x14, 9};
    REQUIRE(
        asset_test::WithBorrow<Material>(registry, scene.material, [&](Material& value) noexcept {
            material::TextureSampleProperties sample(registry.ObjectAllocator());
            sample.texture.assetId = asset_test::FixedId(TwinIdValue);
            return scene.AddNode(value.graph, TwinNodeId, "Material.TextureSample", &sample);
        }));
    CHECK(scene.Uses(scene.material, scene.brick));
    REQUIRE(
        asset_test::WithBorrow<Material>(registry, scene.material, [&](Material& value) noexcept {
            return scene.DriveEmissive(value, TwinNodeId,
                                       registry.Names()->TryIntern("RGB").Value());
        }));
    CHECK(scene.Uses(scene.material, scene.twin));
    CHECK(scene.Uses(scene.child, scene.twin));
}

// override는 키마다 잎에 가장 가까운 null 아닌 값이다. 기본 텍스처는 덮이지 않은 자리가 하나라도
// 있으면 남고, 모두 덮이면 빠진다. 같은 텍스처는 하나다.
TEST(MaterialCook_UsedTexturesInstanceOverrides) {
    UsedScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.BuildBudgetGraph(scene.material, 2));
    const Guid first{BudgetParameterHigh, 1};
    const Guid second{BudgetParameterHigh, 2};
    CHECK(scene.Uses(scene.child, scene.brick));

    REQUIRE(scene.Override(scene.parent, MaterialIdValue, first, scene.twin));
    CHECK(scene.Uses(scene.parent, scene.twin, scene.brick));
    CHECK(scene.Uses(scene.child, scene.twin, scene.brick));
    CHECK(scene.Uses(scene.material, scene.brick));

    // 잎이 둘째를 덮으면 기본 텍스처를 쓰는 자리가 없다.
    REQUIRE(scene.Override(scene.child, MaterialIdValue, second, scene.twin));
    CHECK(scene.Uses(scene.child, scene.twin));
    CHECK(scene.Uses(scene.parent, scene.twin, scene.brick));

    // 잎의 null override는 부모 값으로 내려가고, 다른 소유 에셋의 키는 맞지 않는다.
    REQUIRE(scene.Override(scene.child, MaterialIdValue, first, ObjectHandle{}));
    REQUIRE(scene.Override(scene.child, UsedFunctionIdValue, first, scene.other));
    CHECK(scene.Uses(scene.child, scene.twin));

    // 잎이 부모보다 앞선다.
    REQUIRE(scene.Override(scene.child, MaterialIdValue, first, scene.other));
    CHECK(scene.Uses(scene.child, scene.other, scene.twin));
}

// 같은 함수를 두 번 부르면 호출 자리마다 다른 파라미터다: 한 자리만 덮으면 기본 텍스처가 남는다.
TEST(MaterialCook_UsedTexturesFunctionCalls) {
    UsedScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.BuildFunction(false));
    ObjectRegistry& registry = *scene.env.source;
    NamePool& names = *registry.Names();
    auto pin = material::MaterialGuidPinKey(names, "P_", FunctionOutputId);
    REQUIRE(pin);
    REQUIRE(
        asset_test::WithBorrow<Material>(registry, scene.material, [&](Material& value) noexcept {
            const Guid calls[] = {FirstCallId, SecondCallId};
            for (const Guid call : calls) {
                material::FunctionCallProperties properties(registry.ObjectAllocator());
                properties.materialFunction.assetId = asset_test::FixedId(UsedFunctionIdValue);
                material::FunctionCallOutput output;
                output.id = FunctionOutputId;
                output.outputName = names.TryIntern("Result").Value();
                if (!properties.outputs.TryPushBack(output) ||
                    !scene.AddNode(value.graph, call, "Material.FunctionCall", &properties)) {
                    return false;
                }
            }

            constexpr Guid SumId{0x14, 3};
            if (!scene.AddNode<material::ConstantProperties>(value.graph, SumId, "Material.Add",
                                                             nullptr)) {
                return false;
            }

            const char* inputs[] = {"A", "B"};
            for (usize index = 0; index < 2; ++index) {
                nodegraph::GraphEdge edge;
                edge.fromNode = calls[index];
                edge.fromPin = pin.Value();
                edge.toNode = SumId;
                edge.toPin = names.TryIntern(StringView(inputs[index])).Value();
                if (!value.graph.graphs[0].edges.TryPushBack(edge)) {
                    return false;
                }
            }

            return scene.DriveEmissive(value, SumId, names.TryIntern("Result").Value());
        }));
    CHECK(scene.Uses(scene.child, scene.brick));

    REQUIRE(scene.Override(scene.child, UsedFunctionIdValue, TintId, scene.twin,
                           material::ParameterScopeKind::FunctionCall, FirstCallId));
    CHECK(scene.Uses(scene.child, scene.twin, scene.brick));
    REQUIRE(scene.Override(scene.parent, UsedFunctionIdValue, TintId, scene.other,
                           material::ParameterScopeKind::FunctionCall, SecondCallId));
    CHECK(scene.Uses(scene.child, scene.twin, scene.other));
    CHECK(scene.Uses(scene.parent, scene.other, scene.brick));
}

// 레이어 함수의 파라미터는 레이어 id까지 키다. 다른 레이어 id의 override는 맞지 않는다. 인스턴스가
// 레이어를 숨기거나 바꾸면 그 스택으로 번역한다.
TEST(MaterialCook_UsedTexturesLayers) {
    UsedScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.BuildFunction(true));
    ObjectRegistry& registry = *scene.env.source;
    NamePool& names = *registry.Names();
    const ObjectAccessContext access = registry.OwnerAccess();
    // 루트: AttributeLayers(레이어 하나 = Tint 함수) → BreakAttributes → Unlit Emissive.
    REQUIRE(
        asset_test::WithBorrow<Material>(registry, scene.material, [&](Material& value) noexcept {
            constexpr Guid BreakId{0x14, 6};
            material::AttributeLayersProperties layers(registry.ObjectAllocator());
            material::LayerStackLayer layer(registry.ObjectAllocator());
            layer.layerId = UsedLayerId;
            layer.layer.assetId = asset_test::FixedId(UsedFunctionIdValue);
            return layers.defaultLayers.layers.TryPushBack(Move(layer)).IsOk() &&
                   scene.AddNode(value.graph, LayersNodeId, "Material.AttributeLayers", &layers) &&
                   scene.AddNode<material::ConstantProperties>(
                       value.graph, BreakId, "Material.BreakAttributes", nullptr) &&
                   scene.Connect(value.graph, LayersNodeId, "Result", BreakId,
                                 "MaterialAttributes") &&
                   scene.DriveEmissive(value, BreakId, names.TryIntern("BaseColor").Value());
        }));
    CHECK(scene.Uses(scene.child, scene.brick));
    REQUIRE(scene.Override(scene.parent, UsedFunctionIdValue, TintId, scene.other,
                           material::ParameterScopeKind::Layer, Guid{0x69, 12}));
    CHECK(scene.Uses(scene.child, scene.brick));
    REQUIRE(scene.Override(scene.parent, UsedFunctionIdValue, TintId, scene.twin,
                           material::ParameterScopeKind::Layer, UsedLayerId));
    CHECK(scene.Uses(scene.child, scene.twin));

    // 자식이 다른 텍스처를 쓰는 레이어 함수로 끊으면 그 함수의 텍스처다(루트 그래프에 없는 함수를
    // 연다).
    constexpr uint64 OwnLayerIdValue = 0xb27;
    auto made =
        NewPackage(registry, access, asset_test::FixedId(OwnLayerIdValue), PackageKind::Editor);
    REQUIRE(made);
    RootRef<Package> ownPackage = Move(made.Value());
    REQUIRE(scene.opener.Add(asset_test::FixedId(OwnLayerIdValue), ownPackage.Handle()));
    const ObjectHandle own = asset_test::Make<MaterialFunction>(
        registry, GeneratedType<MaterialFunction>::Id(), ownPackage.Handle(), "");
    REQUIRE(!own.IsNull());
    REQUIRE(asset_test::WithBorrow<MaterialFunction>(
        registry, own, [&](MaterialFunction& value) noexcept {
            value.usage = material::MaterialFunctionUsage::Layer;
            value.graph.domain = names.TryIntern("MaterialFunction").Value();
            value.graph.mainGraph = FunctionGraphId;
            nodegraph::Graph main(registry.ObjectAllocator());
            main.id = FunctionGraphId;
            material::TextureSampleProperties sample(registry.ObjectAllocator());
            sample.texture.assetId = asset_test::FixedId(OtherIdValue);
            material::LayerOutputProperties output(registry.ObjectAllocator());
            output.outputName = names.TryIntern("Result").Value();
            output.id = FunctionOutputId;
            constexpr Guid SampleId{0x12, 60};
            constexpr Guid MakeId{0x12, 61};
            return value.graph.graphs.TryPushBack(Move(main)).IsOk() &&
                   scene.AddNode(value.graph, SampleId, "Material.TextureSample", &sample) &&
                   scene.AddNode<material::ConstantProperties>(
                       value.graph, MakeId, "Material.MakeAttributes", nullptr) &&
                   scene.AddNode(value.graph, FunctionOutputNodeId, "Material.LayerOutput",
                                 &output) &&
                   scene.Connect(value.graph, SampleId, "RGB", MakeId, "BaseColor") &&
                   scene.Connect(value.graph, MakeId, "Result", FunctionOutputNodeId, "A");
        }));
    REQUIRE(asset_test::WithBorrow<MaterialInstance>(
        registry, scene.child, [&](MaterialInstance& value) noexcept {
            value.overridesLayerStack = true;
            auto at = registry.AddElement(access, scene.child, value.layers);
            if (!at) {
                return false;
            }

            MaterialLayerEntry& entry = value.layers[at.Value()];
            entry.layerId = UsedLayerId;
            entry.linkState = MaterialLayerLinkState::UnlinkedFromParent;
            return registry
                .SetElementReference(access, scene.child, value.layers, at.Value(), entry.layer,
                                     own)
                .IsOk();
        }));
    CHECK(scene.Uses(scene.child, scene.other));
    CHECK(scene.Uses(scene.parent, scene.twin));
}

// sparse volume texture도 텍스처다: 기본값과 SVT override를 본다.
TEST(MaterialCook_UsedTexturesSparseVolume) {
    UsedScene scene;
    REQUIRE(scene.ready);
    ObjectRegistry& registry = *scene.env.source;
    NamePool& names = *registry.Names();
    constexpr Guid SmokeId{0x67, 42};
    REQUIRE(
        asset_test::WithBorrow<Material>(registry, scene.material, [&](Material& value) noexcept {
            constexpr Guid SampleId{0x14, 7};
            constexpr Guid MaskId{0x14, 8};
            material::SparseVolumeTextureSampleParameterProperties parameter;
            parameter.sparseVolumeTexture.assetId = asset_test::FixedId(VolumeIdValue);
            parameter.parameterName = names.TryIntern("Smoke").Value();
            parameter.parameterId = SmokeId;
            material::ComponentMaskProperties rgb;
            rgb.r = true;
            rgb.g = true;
            rgb.b = true;
            return scene.AddNode(value.graph, SampleId,
                                 "Material.SparseVolumeTextureSampleParameter", &parameter) &&
                   scene.AddNode(value.graph, MaskId, "Material.ComponentMask", &rgb) &&
                   scene.Connect(value.graph, SampleId, "Attributes A", MaskId, "Input") &&
                   scene.DriveEmissive(value, MaskId, names.TryIntern("Result").Value());
        }));
    CHECK(scene.Uses(scene.child, scene.volume));
    // 같은 키라도 텍스처 override 목록은 SVT 파라미터에 맞지 않는다.
    REQUIRE(scene.Override(scene.child, MaterialIdValue, SmokeId, scene.twin));
    CHECK(scene.Uses(scene.child, scene.volume));
    REQUIRE(scene.Override(scene.parent, MaterialIdValue, SmokeId, scene.otherVolume,
                           material::ParameterScopeKind::Global, Guid{}, true));
    CHECK(scene.Uses(scene.child, scene.otherVolume));
}

// 런타임 가상 텍스처는 텍스처 에셋이 아니다. 읽는 머티리얼의 목록에 들지 않는다(UE
// GetUsedTextures).
TEST(MaterialCook_UsedTexturesSkipVirtualTextures) {
    UsedScene scene;
    REQUIRE(scene.ready);
    ObjectRegistry& registry = *scene.env.source;
    constexpr uint64 GroundIdValue = 0xb27;
    REQUIRE(!scene.MakeAsset<RuntimeVirtualTexture>(GroundIdValue, 2).IsNull());
    REQUIRE(
        asset_test::WithBorrow<Material>(registry, scene.material, [&](Material& value) noexcept {
            constexpr Guid SampleId{0x14, 9};
            material::RuntimeVirtualTextureSampleProperties sample;
            sample.virtualTexture.assetId = asset_test::FixedId(GroundIdValue);
            sample.materialType = VirtualTextureContent::BaseColorNormalSpecular;
            return scene.AddNode(value.graph, SampleId, "Material.RuntimeVirtualTextureSample",
                                 &sample) &&
                   scene.DriveEmissive(value, SampleId,
                                       registry.Names()->TryIntern("BaseColor").Value());
        }));
    auto collected = scene.Collect(scene.material);
    REQUIRE(collected);
    CHECK(collected.Value());
    CHECK(scene.used.IsEmpty());
}

// 번역하지 못하는 그래프는 false와 빈 목록이고, 잘못된 입력은 오류와 빈 목록이다.
TEST(MaterialCook_UsedTexturesFailures) {
    UsedScene scene;
    REQUIRE(scene.ready);
    ObjectRegistry& registry = *scene.env.source;
    REQUIRE(scene.Uses(scene.material, scene.brick));
    CHECK(scene.Collect(ObjectHandle{}).Error() == ErrorCode::InvalidArgument);
    CHECK(scene.used.IsEmpty());
    CHECK(scene.Collect(scene.brick).Error() == ErrorCode::TypeMismatch);
    MaterialCookGatherContext closed{&registry, registry.OwnerAccess(), nullptr,
                                     &scene.catalog.Nodes()};
    CHECK(CollectMaterialUsedTextures(closed, scene.catalog.Catalog(), scene.material, scene.used)
              .Error() == ErrorCode::InvalidArgument);

    // 열지 못하는(지워진) 텍스처를 쓰는 그래프는 번역 오류다 — 다른 텍스처도 나오지 않는다.
    constexpr Guid MissingNodeId{0x14, 10};
    constexpr uint64 MissingTextureId = 987654;
    REQUIRE(
        asset_test::WithBorrow<Material>(registry, scene.material, [&](Material& value) noexcept {
            material::TextureSampleProperties sample(registry.ObjectAllocator());
            sample.texture.assetId = asset_test::FixedId(MissingTextureId);
            return scene.AddNode(value.graph, MissingNodeId, "Material.TextureSample", &sample) &&
                   scene.DriveEmissive(value, MissingNodeId,
                                       registry.Names()->TryIntern("RGB").Value());
        }));
    auto broken = scene.Collect(scene.child);
    REQUIRE(broken);
    CHECK(!broken.Value());
    CHECK(scene.used.IsEmpty());

    // 출력 노드가 없는(그래프를 비운) 머티리얼도 번역하지 못한 것이다.
    REQUIRE(
        asset_test::WithBorrow<Material>(registry, scene.material, [](Material& value) noexcept {
            value.graph.graphs.Clear();
            return true;
        }));
    auto empty = scene.Collect(scene.material);
    REQUIRE(empty);
    CHECK(!empty.Value());
    CHECK(scene.used.IsEmpty());

    REQUIRE(scene.SetParent(scene.parent, ObjectHandle{}));
    CHECK(scene.Collect(scene.child).Error() == ErrorCode::NotFound);
    CHECK(scene.used.IsEmpty());
}
#endif

} // namespace rocks::material_cook_test
