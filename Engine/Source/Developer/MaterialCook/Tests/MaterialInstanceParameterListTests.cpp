#include "MaterialCookProcessorTestSupport.h"

#include <MaterialCook/MaterialInstanceGraphFacts.h>
#include <MaterialCook/MaterialInstanceParameterList.h>
#include <MaterialCook/MaterialInstanceParameterWrite.h>
#include <MaterialCook/MaterialParameterDefaultGroup.h>
#include <MaterialSchema/Nodes/Font/FontSampleParameterProperties.generated.h>
#include <MaterialSchema/Nodes/Font/FontSampleParameterProperties.h>
#include <MaterialSchema/Nodes/Texture/UserSceneTextureProperties.generated.h>
#include <MaterialSchema/Nodes/Texture/UserSceneTextureProperties.h>
#include <MaterialSchema/ScalarParameterOverride.h>

// 인스턴스 편집기의 파라미터 목록과 값 시험이다(Docs/Design/MaterialEditor 15.4절): 묶음과 순서,
// 키의 소유 에셋, 부모의 값, 인스턴스가 덮은 값, None으로 덮은 텍스처, static 값의 키 규칙을 본다.
namespace rocks::material_cook_test {

namespace {

constexpr uint64 ListInstanceBase = 0xb40;
constexpr Guid ListParameterBase{0x71, 0};
constexpr Guid ListNodeBase{0x72, 0};
constexpr Guid ListTextureParameter{0x71, 0x20};
constexpr Guid ListSwitchParameter{0x71, 0x21};
constexpr Guid ListFontParameter{0x71, 0x22};
constexpr int32 ListFontPage = 3;
constexpr float RootGloss = GlossDefault;
constexpr float ParentGloss = 0.5f;

struct ListScene {
    ListScene() noexcept : catalog(scene.env.allocator, *scene.env.source->Names()) {
        ready = scene.ready && static_cast<bool>(catalog.Initialize());
    }

    MaterialCookGatherContext Gather() noexcept {
        return MaterialCookGatherContext{scene.env.source.Get(), scene.env.source->OwnerAccess(),
                                         &scene.opener, &catalog.Nodes()};
    }

    bool List(ObjectHandle asset, Array<MaterialInstanceParameter>& out) noexcept {
        return ListMaterialInstanceParameters(Gather(), catalog, nullptr, asset, out).IsOk();
    }

    // 부모가 parent인 인스턴스를 만들고 edit으로 채운다.
    template <typename Edit>
    bool MakeInstance(usize index, ObjectHandle parent, Edit&& edit) noexcept {
        ObjectRegistry& registry = *scene.env.source;
        const ObjectAccessContext access = registry.OwnerAccess();
        const AssetId id = asset_test::FixedId(ListInstanceBase + index);
        auto made = NewPackage(registry, access, id, PackageKind::Editor);
        if (!made) {
            return false;
        }

        packages[index] = Move(made.Value());
        instances[index] = asset_test::Make<MaterialInstance>(
            registry, GeneratedType<MaterialInstance>::Id(), packages[index].Handle(), "");
        return !instances[index].IsNull() && scene.opener.Add(id, packages[index].Handle()) &&
               asset_test::WithBorrow<MaterialInstance>(
                   registry, instances[index], [&](MaterialInstance& value) noexcept {
                       return (parent.IsNull() ||
                               registry.SetReference(access, instances[index], value.parent, parent)
                                   .IsOk()) &&
                              edit(registry, value);
                   });
    }

    // 루트 그래프에 이어지지 않은 스칼라 파라미터를 더한다.
    bool AddScalar(uint64 index, StringView name, StringView group, int32 priority,
                   bool usesPrimitiveData = false) noexcept {
        ObjectRegistry& registry = *scene.env.source;
        return asset_test::WithBorrow<Material>(
            registry, scene.material, [&](Material& value) noexcept {
                material::ScalarParameterProperties properties =
                    scene.Parameter(name, Guid{ListParameterBase.high, index}, 0.0f);
                properties.group = registry.Names()->TryIntern(group).Value();
                properties.sortPriority = priority;
                properties.useCustomPrimitiveData = usesPrimitiveData;
                return scene.AddNode(value.graph, Guid{ListNodeBase.high, index},
                                     "Material.ScalarParameter", &properties);
            });
    }

    // 루트 머티리얼의 묶음 차례를 names로 바꾼다.
    bool SetGroupOrder(Span<const StringView> names) noexcept {
        ObjectRegistry& registry = *scene.env.source;
        return asset_test::WithBorrow<Material>(
            registry, scene.material, [&](Material& value) noexcept {
                value.parameterGroups.Clear();
                for (const StringView name : names) {
                    String copy(registry.ObjectAllocator());
                    if (!copy.TryAssign(name) || !value.parameterGroups.TryPushBack(Move(copy))) {
                        return false;
                    }
                }

                return true;
            });
    }

    // 루트 그래프에 이어지지 않은 텍스처 파라미터 Albedo(기본값 Brick)를 더한다.
    bool AddAlbedo() noexcept {
        ObjectRegistry& registry = *scene.env.source;
        return asset_test::WithBorrow<Material>(
            registry, scene.material, [&](Material& value) noexcept {
                material::TextureSampleParameter2DProperties sample(registry.ObjectAllocator());
                sample.parameterName = registry.Names()->TryIntern("Albedo").Value();
                sample.parameterId = ListTextureParameter;
                sample.texture.assetId = asset_test::FixedId(BrickIdValue);
                return scene.AddNode(value.graph, Guid{ListNodeBase.high, 1},
                                     "Material.TextureSampleParameter2D", &sample);
            });
    }

    // 인스턴스가 Albedo를 texture로 덮은 항목을 더한다(null이면 None이다).
    bool AddAlbedoOverride(usize index, ObjectHandle texture) noexcept {
        ObjectRegistry& registry = *scene.env.source;
        const ObjectAccessContext access = registry.OwnerAccess();
        return asset_test::WithBorrow<MaterialInstance>(
            registry, instances[index], [&](MaterialInstance& value) noexcept {
                auto at = registry.AddElement(access, instances[index], value.textureOverrides);
                if (!at) {
                    return false;
                }

                auto& item = value.textureOverrides[at.Value()];
                item.key.ownerAssetId = asset_test::FixedId(MaterialIdValue);
                item.key.parameterId = ListTextureParameter;
                return texture.IsNull() ||
                       registry
                           .SetElementReference(access, instances[index], value.textureOverrides,
                                                at.Value(), item.value, texture)
                           .IsOk();
            });
    }

    ProcessorScene scene;
    MaterialCookCatalog catalog;
    RootRef<Package> packages[4];
    ObjectHandle instances[4];
    bool ready = false;
};

const MaterialInstanceParameter* FindListed(const Array<MaterialInstanceParameter>& list,
                                            Guid parameterId) noexcept {
    for (const MaterialInstanceParameter& item : list) {
        if (item.key.parameterId == parameterId) {
            return &item;
        }
    }

    return nullptr;
}

bool AddGlossOverride(ObjectRegistry& registry, MaterialInstance& value, AssetId owner,
                      float gloss) noexcept {
    material::ScalarParameterOverride item(registry.ObjectAllocator());
    item.key.ownerAssetId = owner;
    item.key.parameterId = GlossId;
    item.value = gloss;
    return value.scalarOverrides.TryPushBack(Move(item)).IsOk();
}

} // namespace

// 묶음은 이름 순이고 이름 없는 묶음(과 "Global")이 맨 뒤다. 묶음 안은 sortPriority, 이름 순이다.
// 이어지지 않은 파라미터도 나오되 보이지 않음이다. custom primitive data를 쓰는 것은 표시가 있다.
TEST(MaterialInstanceParameterList_Order) {
    ListScene list;
    REQUIRE(list.ready);
    REQUIRE(list.AddScalar(1, "Zeta", "Wear", 0));
    REQUIRE(list.AddScalar(2, "alpha", "wear", 0));
    REQUIRE(list.AddScalar(3, "First", "Wear", -1));
    REQUIRE(list.AddScalar(4, "Tone", "Color", 5));
    REQUIRE(list.AddScalar(5, "Amount", "global", 0));
    REQUIRE(list.AddScalar(6, "From Primitive", "Color", 0, true));
    Array<MaterialInstanceParameter> found(list.scene.env.allocator);
    REQUIRE(list.List(list.scene.material, found));
    const StringView names[] = {"From Primitive", "Tone",   "First", "alpha",
                                "Zeta",           "Amount", "Gloss"};
    constexpr usize NameCount = sizeof(names) / sizeof(names[0]);
    REQUIRE(found.Size() == NameCount);
    for (usize index = 0; index < NameCount; ++index) {
        CHECK(found[index].name.View() == names[index]);
        CHECK(found[index].isVisible == (names[index] == StringView("Gloss")));
        CHECK(found[index].usesPrimitiveData == (names[index] == StringView("From Primitive")));
        CHECK(found[index].key.ownerAssetId == asset_test::FixedId(MaterialIdValue));
        CHECK(found[index].key.scope.kind == material::ParameterScopeKind::Global);
    }

    CHECK(found[5].group.IsEmpty());
    CHECK(found[6].group.IsEmpty());
    CHECK(found[6].node == ParameterNodeId);
    CHECK(!found[6].properties.IsEmpty());
    CHECK(found[6].defaultValue.numbers[0] == static_cast<double>(RootGloss));
}

// 머티리얼이 적은 묶음이 적은 차례로 앞이고, 적지 않은 묶음은 이름 순으로 그 뒤다. 이름 없는 묶음은
// 그래도 맨 뒤다. "A|B"가 없으면 A를 따른다. 대소문자를 가리지 않는다.
TEST(MaterialInstanceParameterList_GroupOrder) {
    ListScene list;
    REQUIRE(list.ready);
    REQUIRE(list.AddScalar(1, "Dust", "Aged", 0));
    REQUIRE(list.AddScalar(2, "Depth", "Color", 0));
    REQUIRE(list.AddScalar(3, "Edge", "Wear|Edges", 0));
    REQUIRE(list.AddScalar(4, "Rust", "Wear", 0));
    REQUIRE(list.AddScalar(5, "Blur", "Bloom", 0));
    REQUIRE(list.MakeInstance(0, list.scene.material,
                              [](ObjectRegistry&, MaterialInstance&) noexcept { return true; }));
    const auto matches = [&list](Span<const StringView> expected) noexcept {
        Array<MaterialInstanceParameter> found(list.scene.env.allocator);
        bool same = list.List(list.instances[0], found) && found.Size() == expected.Size();
        for (usize index = 0; same && index < expected.Size(); ++index) {
            same = found[index].name.View() == expected[index];
        }

        return same;
    };
    const StringView byName[] = {"Dust", "Blur", "Depth", "Rust", "Edge", "Gloss"};
    CHECK(matches(byName));
    const StringView order[] = {"wear", "Color", "Gone"};
    REQUIRE(list.SetGroupOrder(order));
    const StringView ordered[] = {"Rust", "Edge", "Depth", "Dust", "Blur", "Gloss"};
    CHECK(matches(ordered));
    const StringView innerOrder[] = {"Wear|Edges", "Color", "Wear"};
    REQUIRE(list.SetGroupOrder(innerOrder));
    const StringView inner[] = {"Edge", "Depth", "Rust", "Dust", "Blur", "Gloss"};
    CHECK(matches(inner));
}

// 값은 가까운 인스턴스의 override, 없으면 노드의 기본값이다. 소유 에셋이 다른 키는 다른
// 파라미터다.
TEST(MaterialInstanceParameterList_ParentValue) {
    ListScene list;
    REQUIRE(list.ready);
    const AssetId root = asset_test::FixedId(MaterialIdValue);
    REQUIRE(list.MakeInstance(0, list.scene.material,
                              [&](ObjectRegistry& registry, MaterialInstance& value) noexcept {
                                  return AddGlossOverride(registry, value, root, ParentGloss);
                              }));
    REQUIRE(list.MakeInstance(
        1, list.instances[0], [&](ObjectRegistry& registry, MaterialInstance& value) noexcept {
            return AddGlossOverride(registry, value, asset_test::FixedId(BrickIdValue), 1.0f);
        }));
    Array<MaterialInstanceParameter> found(list.scene.env.allocator);
    REQUIRE(list.List(list.instances[1], found));
    const MaterialInstanceParameter* gloss = FindListed(found, GlossId);
    REQUIRE(gloss != nullptr);
    CHECK(gloss->isVisible);
    ObjectRegistry& registry = *list.scene.env.source;
    const ObjectAccessContext access = registry.OwnerAccess();
    const struct {
        ObjectHandle asset;
        float expected;
    } cases[] = {{list.scene.material, RootGloss},
                 {list.instances[0], ParentGloss},
                 {list.instances[1], ParentGloss}};
    for (const auto& item : cases) {
        MaterialParameterValue value;
        REQUIRE(ReadMaterialParameterValue(registry, access, item.asset, *gloss, value));
        CHECK(value.numbers[0] == static_cast<double>(item.expected));
    }

    // 스스로 덮은 값만 본다.
    const bool expected[] = {true, false};
    for (usize index = 0; index < 2; ++index) {
        CHECK(asset_test::WithBorrow<MaterialInstance>(
            registry, list.instances[index], [&](MaterialInstance& value) noexcept {
                MaterialParameterValue own;
                auto read = FindMaterialParameterOverride(registry, access, value, *gloss, own);
                return read && read.Value() == expected[index];
            }));
    }
}

// 이름 없는 파라미터는 종류로 나눈다. 이름이 앞서는 텍스처도 스칼라 뒤다.
TEST(MaterialInstanceParameterList_UnnamedGroups) {
    ListScene list;
    REQUIRE(list.ready);
    REQUIRE(list.AddAlbedo());
    Array<MaterialInstanceParameter> found(list.scene.env.allocator);
    REQUIRE(list.List(list.scene.material, found));
    REQUIRE(found.Size() == 2);
    CHECK(found[0].name.View() == "Gloss");
    CHECK(found[1].name.View() == "Albedo");
    CHECK(DefaultGroupOf(found[1].type) == MaterialParameterDefaultGroup::Texture);
}

// 텍스처를 None으로 덮은 인스턴스는 덮은 것으로 보이되 값은 부모의 것이다.
TEST(MaterialInstanceParameterList_TextureOverride) {
    ListScene list;
    REQUIRE(list.ready);
    ObjectRegistry& registry = *list.scene.env.source;
    const ObjectAccessContext access = registry.OwnerAccess();
    REQUIRE(list.AddAlbedo());
    REQUIRE(list.MakeInstance(0, list.scene.material,
                              [](ObjectRegistry&, MaterialInstance&) noexcept { return true; }));
    REQUIRE(list.AddAlbedoOverride(0, ObjectHandle{}));
    Array<MaterialInstanceParameter> found(list.scene.env.allocator);
    REQUIRE(list.List(list.instances[0], found));
    const MaterialInstanceParameter* albedo = FindListed(found, ListTextureParameter);
    REQUIRE(albedo != nullptr);
    CHECK(albedo->type == material::MaterialParameterType::Texture);
    CHECK(albedo->defaultValue.asset == asset_test::FixedId(BrickIdValue).value);
    MaterialParameterValue value;
    REQUIRE(ReadMaterialParameterValue(registry, access, list.instances[0], *albedo, value));
    CHECK(value.asset == asset_test::FixedId(BrickIdValue).value);
    CHECK(asset_test::WithBorrow<MaterialInstance>(
        registry, list.instances[0], [&](MaterialInstance& instance) noexcept {
            MaterialParameterValue own;
            auto read = FindMaterialParameterOverride(registry, access, instance, *albedo, own);
            return read && read.Value() && own.asset == Guid{};
        }));
}

// 같은 텍스처를 두 번 덮었으면 None이 아닌 것이 먼저다(실행이 None을 건너뛴다).
TEST(MaterialInstanceParameterList_RepeatedTextureOverride) {
    ListScene list;
    REQUIRE(list.ready);
    REQUIRE(list.AddAlbedo());
    REQUIRE(list.MakeInstance(0, list.scene.material,
                              [](ObjectRegistry&, MaterialInstance&) noexcept { return true; }));
    REQUIRE(list.AddAlbedoOverride(0, ObjectHandle{}));
    REQUIRE(list.AddAlbedoOverride(0, list.scene.brick));
    Array<MaterialInstanceParameter> found(list.scene.env.allocator);
    REQUIRE(list.List(list.instances[0], found));
    const MaterialInstanceParameter* albedo = FindListed(found, ListTextureParameter);
    REQUIRE(albedo != nullptr);
    ObjectRegistry& registry = *list.scene.env.source;
    CHECK(asset_test::WithBorrow<MaterialInstance>(
        registry, list.instances[0], [&](MaterialInstance& instance) noexcept {
            MaterialParameterValue own;
            auto read = FindMaterialParameterOverride(registry, registry.OwnerAccess(), instance,
                                                      *albedo, own);
            return read && read.Value() && own.asset == asset_test::FixedId(BrickIdValue).value;
        }));
}

// 글꼴 파라미터의 기본값에는 페이지도 든다.
TEST(MaterialInstanceParameterList_FontPage) {
    ListScene list;
    REQUIRE(list.ready);
    ObjectRegistry& registry = *list.scene.env.source;
    REQUIRE(asset_test::WithBorrow<Material>(
        registry, list.scene.material, [&](Material& value) noexcept {
            material::FontSampleParameterProperties font;
            font.parameterName = registry.Names()->TryIntern("Caption").Value();
            font.parameterId = ListFontParameter;
            font.fontTexturePage = ListFontPage;
            return list.scene.AddNode(value.graph, Guid{ListNodeBase.high, 1},
                                      "Material.FontSampleParameter", &font);
        }));
    Array<MaterialInstanceParameter> found(list.scene.env.allocator);
    REQUIRE(list.List(list.scene.material, found));
    const MaterialInstanceParameter* font = FindListed(found, ListFontParameter);
    REQUIRE(font != nullptr);
    CHECK(font->defaultValue.fontPage == ListFontPage);
}

// static 값은 키의 소유 에셋과 호출 경로를 가리지 않는다(쿠킹과 같다). 인스턴스의 값에 따라 닿는
// 쪽이 바뀐다.
TEST(MaterialInstanceParameterList_StaticSwitch) {
    ListScene list;
    REQUIRE(list.ready);
    ObjectRegistry& registry = *list.scene.env.source;
    const Guid switchNode{ListNodeBase.high, 0x10};
    REQUIRE(list.AddScalar(1, "When On", "", 0));
    REQUIRE(list.AddScalar(2, "When Off", "", 0));
    REQUIRE(asset_test::WithBorrow<Material>(
        registry, list.scene.material, [&](Material& value) noexcept {
            material::StaticSwitchParameterProperties flag;
            flag.parameterName = registry.Names()->TryIntern("Use On").Value();
            flag.parameterId = ListSwitchParameter;
            flag.defaultValue = true;
            // Gloss가 이어진 간선을 스위치로 바꾼다.
            value.graph.graphs[0].edges[0].fromNode = switchNode;
            return list.scene.AddNode(value.graph, switchNode, "Material.StaticSwitchParameter",
                                      &flag) &&
                   list.scene.Connect(value.graph, Guid{ListNodeBase.high, 1}, "Result", switchNode,
                                      "A") &&
                   list.scene.Connect(value.graph, Guid{ListNodeBase.high, 2}, "Result", switchNode,
                                      "B");
        }));
    REQUIRE(list.MakeInstance(0, list.scene.material,
                              [&](ObjectRegistry& owner, MaterialInstance& value) noexcept {
                                  material::StaticSwitchOverride item(owner.ObjectAllocator());
                                  item.key.parameterId = ListSwitchParameter;
                                  item.key.scope.kind = material::ParameterScopeKind::FunctionCall;
                                  item.value = false;
                                  return item.key.scope.callPath.TryPushBack(CallNodeId).IsOk() &&
                                         value.staticSwitchOverrides.TryPushBack(Move(item)).IsOk();
                              }));
    const struct {
        ObjectHandle asset;
        bool isOn;
    } cases[] = {{list.scene.material, true}, {list.instances[0], false}};
    for (const auto& item : cases) {
        Array<MaterialInstanceParameter> found(list.scene.env.allocator);
        REQUIRE(list.List(item.asset, found));
        const MaterialInstanceParameter* whenOn =
            FindListed(found, Guid{ListParameterBase.high, 1});
        const MaterialInstanceParameter* whenOff =
            FindListed(found, Guid{ListParameterBase.high, 2});
        const MaterialInstanceParameter* flag = FindListed(found, ListSwitchParameter);
        REQUIRE(whenOn != nullptr);
        REQUIRE(whenOff != nullptr);
        REQUIRE(flag != nullptr);
        CHECK(whenOn->isVisible == item.isOn);
        CHECK(whenOff->isVisible == !item.isOn);
        CHECK(flag->isVisible);
        MaterialParameterValue value;
        REQUIRE(
            ReadMaterialParameterValue(registry, registry.OwnerAccess(), item.asset, *flag, value));
        CHECK(value.numbers[0] == (item.isOn ? 1.0 : 0.0));
    }
}

// 목록을 정한 에셋과 사용자 scene texture를 함께 준다. 부모가 끊긴 인스턴스는 그때까지의 부모를
// 준다.
TEST(MaterialInstanceParameterList_GraphFacts) {
    ListScene list;
    REQUIRE(list.ready);
    ObjectRegistry& registry = *list.scene.env.source;
    REQUIRE(list.AddAlbedo());
    const StringView inputs[] = {"Glow", "Blur", "Glow"};
    REQUIRE(asset_test::WithBorrow<Material>(
        registry, list.scene.material, [&](Material& value) noexcept {
            uint64 node = 0x30;
            for (const StringView input : inputs) {
                material::UserSceneTextureProperties properties;
                properties.userSceneTexture = registry.Names()->TryIntern(input).Value();
                if (!list.scene.AddNode(value.graph, Guid{ListNodeBase.high, ++node},
                                        "Material.UserSceneTexture", &properties)) {
                    return false;
                }
            }

            return true;
        }));
    REQUIRE(list.MakeInstance(0, list.scene.material,
                              [](ObjectRegistry&, MaterialInstance&) noexcept { return true; }));
    REQUIRE(list.MakeInstance(1, list.instances[0],
                              [](ObjectRegistry&, MaterialInstance&) noexcept { return true; }));
    Array<MaterialInstanceParameter> found(list.scene.env.allocator);
    MaterialInstanceGraphFacts facts(list.scene.env.allocator);
    REQUIRE(ListMaterialInstanceParameters(list.Gather(), list.catalog, nullptr, list.instances[1],
                                           found, &facts));
    CHECK(facts.assets.Contains(asset_test::FixedId(ListInstanceBase)));
    CHECK(facts.assets.Contains(asset_test::FixedId(MaterialIdValue)));
    CHECK(facts.assets.Contains(asset_test::FixedId(BrickIdValue)));
    REQUIRE(facts.sceneTextures.Size() == 2);
    CHECK(facts.sceneTextures[0] == registry.Names()->TryIntern("Blur").Value());
    CHECK(facts.sceneTextures[1] == registry.Names()->TryIntern("Glow").Value());
    // 가운데 인스턴스의 부모가 사라졌다.
    REQUIRE(asset_test::WithBorrow<MaterialInstance>(
        registry, list.instances[0], [&](MaterialInstance& value) noexcept {
            return registry
                .SetReference(registry.OwnerAccess(), list.instances[0], value.parent,
                              ObjectHandle{})
                .IsOk();
        }));
    CHECK(!ListMaterialInstanceParameters(list.Gather(), list.catalog, nullptr, list.instances[1],
                                          found, &facts));
    CHECK(facts.assets.Size() == 1);
    CHECK(facts.assets.Contains(asset_test::FixedId(ListInstanceBase)));
}

// 덮으면 키 순서의 자리에 한 항목이 서고, 다시 덮으면 값만 바뀐다. 지우면 다른 파라미터의 것만
// 남는다.
TEST(MaterialInstanceParameterWrite_Scalar) {
    ListScene list;
    REQUIRE(list.ready);
    REQUIRE(list.AddScalar(1, "First", "", 0));
    REQUIRE(list.AddScalar(2, "Second", "", 0));
    REQUIRE(list.MakeInstance(0, list.scene.material,
                              [](ObjectRegistry&, MaterialInstance&) noexcept { return true; }));
    Array<MaterialInstanceParameter> found(list.scene.env.allocator);
    REQUIRE(list.List(list.instances[0], found));
    const MaterialInstanceParameter* first = FindListed(found, Guid{ListParameterBase.high, 1});
    const MaterialInstanceParameter* second = FindListed(found, Guid{ListParameterBase.high, 2});
    REQUIRE(first != nullptr);
    REQUIRE(second != nullptr);
    ObjectRegistry& registry = *list.scene.env.source;
    const ObjectAccessContext access = registry.OwnerAccess();
    const auto set = [&](const MaterialInstanceParameter& parameter, double value) noexcept {
        MaterialParameterValue wanted;
        wanted.numbers[0] = value;
        return SetMaterialParameterOverride(registry, access, list.instances[0], parameter, wanted,
                                            ObjectHandle{});
    };
    // 뒤의 키를 먼저 넣는다.
    auto changed = set(*second, 0.5);
    CHECK((changed && changed.Value()));
    changed = set(*first, 0.25);
    CHECK((changed && changed.Value()));
    changed = set(*first, 0.25);
    CHECK((changed && !changed.Value()));
    changed = set(*first, 0.75);
    CHECK((changed && changed.Value()));
    CHECK(asset_test::WithBorrow<MaterialInstance>(
        registry, list.instances[0], [&](MaterialInstance& value) noexcept {
            return value.scalarOverrides.Size() == 2 &&
                   value.scalarOverrides[0].key.parameterId == first->key.parameterId &&
                   value.scalarOverrides[0].value == 0.75f &&
                   value.scalarOverrides[1].value == 0.5f;
        }));
    changed = ClearMaterialParameterOverride(registry, access, list.instances[0], *first);
    CHECK((changed && changed.Value()));
    changed = ClearMaterialParameterOverride(registry, access, list.instances[0], *first);
    CHECK((changed && !changed.Value()));
    CHECK(asset_test::WithBorrow<MaterialInstance>(
        registry, list.instances[0], [&](MaterialInstance& value) noexcept {
            return value.scalarOverrides.Size() == 1 &&
                   value.scalarOverrides[0].key.parameterId == second->key.parameterId;
        }));
}

// 텍스처 override는 에셋 객체를 쥔다. 되풀이된 항목은 하나가 되고, 연 객체 없이 id만 주면
// 거절하고, 다른 형의 에셋은 아무것도 넣지 않는다.
TEST(MaterialInstanceParameterWrite_Texture) {
    ListScene list;
    REQUIRE(list.ready);
    REQUIRE(list.AddAlbedo());
    REQUIRE(list.MakeInstance(0, list.scene.material,
                              [](ObjectRegistry&, MaterialInstance&) noexcept { return true; }));
    Array<MaterialInstanceParameter> found(list.scene.env.allocator);
    REQUIRE(list.List(list.instances[0], found));
    const MaterialInstanceParameter* albedo = FindListed(found, ListTextureParameter);
    REQUIRE(albedo != nullptr);
    ObjectRegistry& registry = *list.scene.env.source;
    const ObjectAccessContext access = registry.OwnerAccess();
    const auto count = [&]() noexcept {
        usize items = 0;
        (void)asset_test::WithBorrow<MaterialInstance>(registry, list.instances[0],
                                                       [&](MaterialInstance& value) noexcept {
                                                           items = value.textureOverrides.Size();
                                                           return true;
                                                       });
        return items;
    };
    MaterialParameterValue brick;
    brick.asset = asset_test::FixedId(BrickIdValue).value;
    auto changed = SetMaterialParameterOverride(registry, access, list.instances[0], *albedo, brick,
                                                ObjectHandle{});
    CHECK((!changed && changed.Error() == ErrorCode::InvalidArgument));
    changed = SetMaterialParameterOverride(registry, access, list.instances[0], *albedo, brick,
                                           list.scene.material);
    CHECK((!changed && changed.Error() == ErrorCode::TypeMismatch));
    CHECK(count() == 0);
    REQUIRE(list.AddAlbedoOverride(0, ObjectHandle{}));
    REQUIRE(list.AddAlbedoOverride(0, ObjectHandle{}));
    changed = SetMaterialParameterOverride(registry, access, list.instances[0], *albedo, brick,
                                           list.scene.brick);
    CHECK((changed && changed.Value()));
    CHECK(count() == 1);
    MaterialParameterValue value;
    REQUIRE(ReadMaterialParameterValue(registry, access, list.instances[0], *albedo, value));
    CHECK(value.asset == brick.asset);
    changed = ClearMaterialParameterOverride(registry, access, list.instances[0], *albedo);
    CHECK((changed && changed.Value()));
    CHECK(count() == 0);
}

// 어느 파라미터도 가리키지 않는 override는 결과에 닿지 않는다. 종류가 다르거나 소유 에셋이 다른
// 것도 그렇다. 지우면 가리키는 것만 남는다.
TEST(MaterialInstanceParameterWrite_UnknownOverrides) {
    ListScene list;
    REQUIRE(list.ready);
    REQUIRE(list.AddAlbedo());
    REQUIRE(list.MakeInstance(
        0, list.scene.material, [&](ObjectRegistry& registry, MaterialInstance& value) noexcept {
            return AddGlossOverride(registry, value, asset_test::FixedId(MaterialIdValue),
                                    ParentGloss) &&
                   AddGlossOverride(registry, value, asset_test::FixedId(BrickIdValue), 1.0f);
        }));
    REQUIRE(list.AddAlbedoOverride(0, list.scene.brick));
    ObjectRegistry& registry = *list.scene.env.source;
    const ObjectAccessContext access = registry.OwnerAccess();
    // 텍스처를 가리키는 키를 스칼라로 덮었다.
    REQUIRE(asset_test::WithBorrow<MaterialInstance>(
        registry, list.instances[0], [&](MaterialInstance& value) noexcept {
            material::ScalarParameterOverride item(registry.ObjectAllocator());
            item.key.ownerAssetId = asset_test::FixedId(MaterialIdValue);
            item.key.parameterId = ListTextureParameter;
            return value.scalarOverrides.TryPushBack(Move(item)).IsOk();
        }));
    Array<MaterialInstanceParameter> found(list.scene.env.allocator);
    REQUIRE(list.List(list.instances[0], found));
    auto count = CountUnknownParameterOverrides(registry, access, list.instances[0], found.View());
    REQUIRE(count);
    CHECK(count.Value() == 2);
    auto removed =
        RemoveUnknownParameterOverrides(registry, access, list.instances[0], found.View());
    CHECK((removed && removed.Value()));
    CHECK(asset_test::WithBorrow<MaterialInstance>(
        registry, list.instances[0], [](MaterialInstance& value) noexcept {
            return value.scalarOverrides.Size() == 1 &&
                   value.scalarOverrides[0].value == ParentGloss &&
                   value.textureOverrides.Size() == 1;
        }));
    removed = RemoveUnknownParameterOverrides(registry, access, list.instances[0], found.View());
    CHECK((removed && !removed.Value()));
}

// 모든 종류의 필드 이름이 MaterialInstance에 있다.
TEST(MaterialInstanceParameterWrite_Fields) {
    for (uint32 type = 0; type <= static_cast<uint32>(material::MaterialParameterType::DynamicBool);
         ++type) {
        const StringView name =
            MaterialParameterOverrideField(static_cast<material::MaterialParameterType>(type));
        bool isField = false;
        for (const FieldSchema& field : GeneratedType<MaterialInstance>::Schema().fields) {
            isField |= StringView(field.name.Data(), field.name.Size()) == name;
        }

        CHECK(isField);
    }
}

// 부모가 없는 인스턴스는 NotFound이고 목록은 빈다.
TEST(MaterialInstanceParameterList_MissingParent) {
    ListScene list;
    REQUIRE(list.ready);
    REQUIRE(list.MakeInstance(0, ObjectHandle{},
                              [](ObjectRegistry&, MaterialInstance&) noexcept { return true; }));
    Array<MaterialInstanceParameter> found(list.scene.env.allocator);
    auto listed = ListMaterialInstanceParameters(list.Gather(), list.catalog, nullptr,
                                                 list.instances[0], found);
    REQUIRE(!listed);
    CHECK(listed.Error() == ErrorCode::NotFound);
    CHECK(found.IsEmpty());
}

// 종류가 쓰는 칸만 견준다.
TEST(MaterialInstanceParameterList_SameValues) {
    MaterialParameterValue left;
    MaterialParameterValue right;
    right.numbers[1] = 1.0;
    right.asset = Guid{1, 2};
    CHECK(SameMaterialParameterValues(material::MaterialParameterType::Scalar, left, right));
    CHECK(!SameMaterialParameterValues(material::MaterialParameterType::Vector, left, right));
    CHECK(!SameMaterialParameterValues(material::MaterialParameterType::Texture, left, right));
    right.asset = Guid{};
    right.fontPage = 1;
    CHECK(SameMaterialParameterValues(material::MaterialParameterType::Texture, left, right));
    CHECK(!SameMaterialParameterValues(material::MaterialParameterType::Font, left, right));
}

} // namespace rocks::material_cook_test
