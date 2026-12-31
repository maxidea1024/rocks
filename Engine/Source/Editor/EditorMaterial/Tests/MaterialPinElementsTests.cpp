#include "../Private/GraphTools/MaterialPinElements.h"
#include "../Private/MaterialPinPresenter.h"
#include "../Private/NodeTitles/MaterialAssetTitles.h"
#include "MaterialGraphToolsTestBench.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <EditorBackend/GraphEditing/GraphNodeDescriptionEdit.h>
#include <EditorBackend/GraphEditing/GraphNodePropertyEdit.h>
#include <GraphView/GraphPinPresentation.h>
#include <MaterialSchema/MaterialGuidPinKey.h>
#include <MaterialSchema/MaterialNodeLibrary.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphIdSource.h>
#include <NodeGraph/NodePropertyList.h>
#include <NodeGraph/NodeTypeDescriptor.h>
#include <TerrainMaterial/Nodes/TerrainBlendLayer.generated.h>
#include <TerrainMaterial/Nodes/TerrainGrassInput.generated.h>
#include <TerrainMaterial/Nodes/TerrainPhysicalMaterialInput.generated.h>
#include <TerrainMaterial/TerrainMaterialNodes.h>
#include <TestSupport/Test.h>

// 핀을 만드는 배열 원소의 시험이다(Docs/Design/MaterialEditor 7.7절 MED122·MED123): 더하거나 복제한
// 원소의 id와 이름, 값만 바꾼 자리의 연결, 고치지 않은 원소, 에셋 이름을 보이는 핀.
#if ROCKS_WITH_EDITOR_DATA

namespace material_pin_elements_tests_file {

using namespace material_graph_tools_test;
using editor::GraphNodeDescriptionEdit;
using editor::GraphPinPresentation;
using editor::KeepPinElementsDistinct;
using editor::MaterialAssetTitles;
using editor::MaterialPinPresenter;

namespace {

constexpr Guid ElementNode = ToolNode(1);
constexpr Guid FirstElement{0x5045ull, 1};
constexpr Guid SecondElement{0x5045ull, 2};
constexpr StringView PhysicalPrefix = "M_";

// 카탈로그를 만들기 전에 지형 노드를 등록한다(먼저 만들어지도록 앞에 상속한다).
struct TerrainNodes {
    TerrainNodes() noexcept : registered(material::RegisterMaterialNodes(TerrainMaterialNodes())) {
    }

    Result<material::MaterialNodeRegistration> registered;
};

bool TextIs(const Text& text, StringView expected) noexcept {
    TextPersistentView view;
    return text.TryGetPersistentForm(view) && view.source == expected;
}

struct ElementSpec {
    Guid id{};
    StringView name;
};

// 아무 id도 주지 못하는 원천이다.
class EmptyIdSource final : public GraphIdSource {
public:
    Result<Guid> Next() noexcept override {
        return Result<Guid>::Failure(ErrorCode::Unsupported);
    }
};

struct ElementBench : TerrainNodes, GraphToolsBench {
    ElementBench() noexcept : edits(nodes.env.allocator), descriptions(nodes.env.allocator) {
        ok = ok && registered.IsOk();
    }

    const TypeSchema& Schema(StringView type) noexcept {
        return nodes.catalog.Catalog().Find(nodes.Intern(type))->propertiesSchema();
    }

    // field 배열에 items를 담은 type의 Record다.
    Array<uint8> Listed(StringView type, StringView field, const TypeSchema& element,
                        const Array<Array<uint8>>& items) noexcept {
        NodePropertyWriter writer(nodes.env.allocator, Schema(type));
        auto record = writer.WriteRecordArray(field, element, items.View())
                          ? writer.Finish()
                          : Result<Array<uint8>>::Failure(ErrorCode::InvalidArgument);
        CHECK(record);
        return record ? Move(record.Value()) : Array<uint8>(nodes.env.allocator);
    }

    Array<uint8> Grass(Span<const ElementSpec> elements) noexcept {
        const TypeSchema& schema = GeneratedType<TerrainGrassInput>::Schema();
        Array<Array<uint8>> items(nodes.env.allocator);
        for (const ElementSpec& element : elements) {
            NodePropertyWriter writer(nodes.env.allocator, schema);
            auto item = writer.WriteGuid("id", element.id) && writer.WriteText("name", element.name)
                            ? writer.Finish()
                            : Result<Array<uint8>>::Failure(ErrorCode::InvalidArgument);
            CHECK(item && items.TryPushBack(Move(item.Value())));
        }

        return Listed(TerrainGrassOutputNodeType, "grassTypes", schema, items);
    }

    // stored가 문서에 있는 노드를 edited로 고친다. 결과는 edits[0]에 남는다.
    Result<void> Edit(StringView type, const Array<uint8>& stored, const Array<uint8>& edited,
                      GraphIdSource& ids) noexcept {
        GraphNodePropertyEdit edit(nodes.env.allocator);
        edit.place = {NodeAssetsGraph, ElementNode};
        edits.Clear();
        if (model == nullptr &&
            (!Add(0, ElementNode, nodes.Intern(type), stored.View()) || !Open())) {
            return Result<void>::Failure(ErrorCode::NotReady);
        }

        if (!edit.properties.TryAppend(edited.View()) || !edits.TryPushBack(Move(edit))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        auto read = model->Read();
        if (!read) {
            return Result<void>::Failure(read.Error());
        }

        GraphCommandList before(nodes.env.allocator);
        GraphCommandList after(nodes.env.allocator);
        GraphNodePropertyChange change{.view = read.Value().View(),
                                       .nodes = edits,
                                       .descriptions = descriptions,
                                       .before = before,
                                       .after = after};
        return KeepPinElementsDistinct(nodes.env.allocator, nodes.catalog.Catalog(), ids, change);
    }

    bool EditGrass(Span<const ElementSpec> stored, Span<const ElementSpec> edited) noexcept {
        return Edit(TerrainGrassOutputNodeType, Grass(stored), Grass(edited), nodes.ids).IsOk();
    }

    // 고친 원소 index의 id와 이름이다.
    bool Read(usize index, Guid& id, String& name) noexcept {
        auto reader = NodePropertyReader::Open(nodes.env.allocator, edits[0].properties.View(),
                                               Schema(TerrainGrassOutputNodeType));
        if (!reader) {
            return false;
        }

        auto list = reader.Value().OpenStructArray("grassTypes",
                                                   GeneratedType<TerrainGrassInput>::Schema());
        if (!list || index >= list.Value().Count()) {
            return false;
        }

        auto item = list.Value().Element(index);
        if (!item) {
            return false;
        }

        const auto read = item.Value().ReadGuid("id", Guid{});
        const auto text = item.Value().ReadText("name");
        if (!read || !text) {
            return false;
        }

        id = read.Value();
        return name.TryAssign(text.Value()).IsOk();
    }

    bool Is(usize index, Guid expected, StringView expectedName) noexcept {
        Guid id{};
        String name(nodes.env.allocator);
        return Read(index, id, name) && id == expected && name.View() == expectedName;
    }

    // 새 id를 받은 원소인지다.
    bool IsFresh(usize index, StringView expectedName) noexcept {
        Guid id{};
        String name(nodes.env.allocator);
        return Read(index, id, name) && !(id == Guid{}) && !(id == FirstElement) &&
               !(id == SecondElement) && name.View() == expectedName;
    }

    Array<GraphNodePropertyEdit> edits;
    Array<GraphNodeDescriptionEdit> descriptions;
};

constexpr ElementSpec StoredGrass[] = {{FirstElement, "Grass"}, {SecondElement, "Rock"}};

struct PinTitlesBench : TerrainNodes, NodeAssetsBench {
    // 물리 재질이 assets인 지형 출력 노드다. 0은 고르지 않은 재질이다.
    bool MakeNode(GraphNode& node, Span<const uint64> assets) noexcept {
        const TypeSchema& schema = GeneratedType<TerrainPhysicalMaterialInput>::Schema();
        const TypeSchema& referenceSchema =
            GeneratedType<material::MaterialAssetReference>::Schema();
        Array<Array<uint8>> items(env.allocator);
        for (usize index = 0; index < assets.Size(); ++index) {
            NodePropertyWriter reference(env.allocator, referenceSchema);
            NodePropertyWriter writer(env.allocator, schema);
            if ((assets[index] != 0 &&
                 !reference.WriteGuid("assetId", FixedId(assets[index]).value)) ||
                !writer.WriteGuid("id", Guid{0x5045ull, index + 1})) {
                return false;
            }

            auto chosen = reference.Finish();
            if (!chosen ||
                !writer.WriteRecord("physicalMaterial", referenceSchema, chosen.Value().View())) {
                return false;
            }

            auto item = writer.Finish();
            if (!item || !items.TryPushBack(Move(item.Value()))) {
                return false;
            }
        }

        node.id = ElementNode;
        node.type = Intern(TerrainPhysicalMaterialOutputNodeType);
        node.typeSchemaVersion = 1;
        const material::MaterialNodeDefinition* definition = catalog.Catalog().Find(node.type);
        if (definition == nullptr) {
            return false;
        }

        NodePropertyWriter writer(env.allocator, definition->propertiesSchema());
        auto record = writer.WriteRecordArray("inputs", schema, items.View())
                          ? writer.Finish()
                          : Result<Array<uint8>>::Failure(ErrorCode::InvalidArgument);
        return record && node.properties.bytes.TryAppend(record.Value().View()).IsOk();
    }

    Name PhysicalPin(uint64 id) noexcept {
        auto key = material::MaterialGuidPinKey(env.names, PhysicalPrefix, Guid{0x5045ull, id});
        CHECK(key);
        return key ? key.Value() : Name();
    }
};

} // namespace

// 더한 원소와 복제한 원소는 새 id와 겹치지 않는 이름을 받고, 있던 원소는 그대로다. 고친 노드의 핀을
// 계산할 수 있다.
TEST(MaterialPinElements_AddAndDuplicate) {
    ElementBench bench;
    REQUIRE(bench.ok);
    const ElementSpec edited[] = {{FirstElement, "Grass"},
                                  {FirstElement, "Grass"},
                                  {{}, ""},
                                  {SecondElement, "Rock"},
                                  {{}, ""}};
    REQUIRE(bench.EditGrass(StoredGrass, edited));
    CHECK(bench.Is(0, FirstElement, "Grass"));
    CHECK(bench.IsFresh(1, "Grass_1"));
    CHECK(bench.IsFresh(2, "Input"));
    CHECK(bench.Is(3, SecondElement, "Rock"));
    CHECK(bench.IsFresh(4, "Input_1"));

    GraphNode node(bench.nodes.env.allocator);
    node.id = ElementNode;
    node.type = bench.nodes.Intern(TerrainGrassOutputNodeType);
    node.typeSchemaVersion = 1;
    REQUIRE(node.properties.bytes.TryAppend(bench.edits[0].properties.View()));
    PinList pins(bench.nodes.env.allocator);
    REQUIRE(bench.nodes.catalog.Registry().CollectPins(bench.document, bench.Main(), node, pins));
    CHECK(pins.Size() == 5);
}

// 원소 수가 같고 값만 덮이면(되돌리기, 붙여넣기) 그 자리의 id를 지킨다. 겹친 id는 그 id를 갖던
// 자리의 원소가 지킨다.
TEST(MaterialPinElements_ReplacedValuesKeepTheirPin) {
    ElementBench bench;
    REQUIRE(bench.ok);
    const ElementSpec ontoFirst[] = {{SecondElement, "Rock"}, {SecondElement, "Rock"}};
    REQUIRE(bench.EditGrass(StoredGrass, ontoFirst));
    CHECK(bench.Is(0, FirstElement, "Rock_1"));
    CHECK(bench.Is(1, SecondElement, "Rock"));

    const ElementSpec cleared[] = {{FirstElement, "Grass"}, {{}, ""}};
    REQUIRE(bench.EditGrass(StoredGrass, cleared));
    CHECK(bench.Is(0, FirstElement, "Grass"));
    CHECK(bench.Is(1, SecondElement, "Input"));

    // 다른 노드에서 복사한 원소와 배열이다. 원소 수가 다르면 옛 자리가 없으므로 온 id를 쓴다.
    constexpr Guid Foreign{0x5046ull, 1};
    constexpr Guid OtherForeign{0x5046ull, 2};
    const ElementSpec pasted[] = {{FirstElement, "Grass"}, {Foreign, "Moss"}};
    REQUIRE(bench.EditGrass(StoredGrass, pasted));
    CHECK(bench.Is(0, FirstElement, "Grass"));
    CHECK(bench.Is(1, SecondElement, "Moss"));
    const ElementSpec whole[] = {{Foreign, "Moss"}, {OtherForeign, "Fern"}};
    REQUIRE(bench.EditGrass(StoredGrass, whole));
    CHECK(bench.Is(0, FirstElement, "Moss"));
    CHECK(bench.Is(1, SecondElement, "Fern"));
    const ElementSpec shorter[] = {{Foreign, "Moss"}};
    REQUIRE(bench.EditGrass(StoredGrass, shorter));
    CHECK(bench.Is(0, Foreign, "Moss"));
}

// 이름을 고친 원소가 양보한다(대소문자만 다른 이름도 겹친다). 순서만 옮기거나 지운 편집은
// 바이트까지 그대로다.
TEST(MaterialPinElements_OnlyEditedElementsChange) {
    ElementBench bench;
    REQUIRE(bench.ok);
    const ElementSpec renamed[] = {{FirstElement, "ROCK"}, {SecondElement, "Rock"}};
    REQUIRE(bench.EditGrass(StoredGrass, renamed));
    CHECK(bench.Is(0, FirstElement, "ROCK_1"));
    CHECK(bench.Is(1, SecondElement, "Rock"));

    const auto isKept = [&](Span<const ElementSpec> edited) noexcept {
        const Array<uint8> asked = bench.Grass(edited);
        const Array<uint8> stored = bench.Grass(StoredGrass);
        return bench.Edit(TerrainGrassOutputNodeType, stored, asked, bench.nodes.ids).IsOk() &&
               bench.edits[0].properties == asked;
    };
    const ElementSpec moved[] = {{SecondElement, "Rock"}, {FirstElement, "Grass"}};
    const ElementSpec removed[] = {{SecondElement, "Rock"}};
    CHECK(isKept(moved));
    CHECK(isKept(removed));
}

// 옛 문서에 이미 겹친 이름이 있으면 순서만 옮긴 편집은 이름을 고치지 않는다. 벤치는 지형 노드를
// 등록하므로 한 시험에 하나만 둔다(둘이 함께 살면 두 번째 등록이 거절된다).
TEST(MaterialPinElements_OldTwinNamesStay) {
    ElementBench old;
    REQUIRE(old.ok);
    const ElementSpec twins[] = {{FirstElement, "Grass"}, {SecondElement, "Grass"}};
    const ElementSpec swapped[] = {{SecondElement, "Grass"}, {FirstElement, "Grass"}};
    REQUIRE(old.EditGrass(twins, swapped));
    CHECK(old.Is(0, SecondElement, "Grass"));
    CHECK(old.Is(1, FirstElement, "Grass"));
}

// LayerBlend의 layer 이름은 겹쳐도 되고, 새 id를 줄 때 나머지 값은 그대로 옮긴다. id를 받지 못하면
// 실패한다.
TEST(MaterialPinElements_LayerBlendKeepsValues) {
    ElementBench bench;
    REQUIRE(bench.ok);
    Allocator& allocator = bench.nodes.env.allocator;
    const TypeSchema& schema = GeneratedType<TerrainBlendLayer>::Schema();
    constexpr float Preview = 0.75f;
    const auto blend = [&](usize count) noexcept {
        Array<Array<uint8>> items(allocator);
        for (usize index = 0; index < count; ++index) {
            NodePropertyWriter writer(allocator, schema);
            auto item = writer.WriteGuid("id", FirstElement) &&
                                writer.WriteText("layerName", "Dirt") &&
                                writer.WriteFloat("previewWeight", Preview)
                            ? writer.Finish()
                            : Result<Array<uint8>>::Failure(ErrorCode::InvalidArgument);
            CHECK(item && items.TryPushBack(Move(item.Value())));
        }

        return bench.Listed(TerrainLayerBlendNodeType, "layers", schema, items);
    };
    EmptyIdSource none;
    CHECK(bench.Edit(TerrainLayerBlendNodeType, blend(1), blend(2), none).Error() ==
          ErrorCode::Unsupported);
    REQUIRE(bench.Edit(TerrainLayerBlendNodeType, blend(1), blend(2), bench.nodes.ids));
    auto reader = NodePropertyReader::Open(allocator, bench.edits[0].properties.View(),
                                           bench.Schema(TerrainLayerBlendNodeType));
    REQUIRE(reader);
    auto list = reader.Value().OpenStructArray("layers", schema);
    REQUIRE(list);
    REQUIRE(list.Value().Count() == 2);
    for (usize index = 0; index < 2; ++index) {
        auto item = list.Value().Element(index);
        REQUIRE(item);
        const auto id = item.Value().ReadGuid("id", Guid{});
        const auto name = item.Value().ReadText("layerName");
        const auto preview = item.Value().ReadFloat("previewWeight", 0.0f);
        REQUIRE(id);
        REQUIRE(name);
        REQUIRE(preview);
        CHECK(!(id.Value() == Guid{}) && (id.Value() == FirstElement) == (index == 0));
        CHECK(name.Value() == StringView("Dirt") && preview.Value() == Preview);
    }
}

// 배열 원소의 에셋마다 만든 핀은 그 에셋의 이름을 보인다. 고르지 않았거나 모르는 에셋의 핀은 서술
// 이름 그대로다. 이름이 바뀐 것을 알도록 에셋도 모은다.
TEST(MaterialPinElements_PinsShowAssetNames) {
    PinTitlesBench bench;
    REQUIRE(bench.ok && bench.registered.IsOk());
    Allocator& allocator = bench.env.allocator;
    const uint64 assets[] = {MaskTextureId, 0, AbsentAssetId, NormalTextureId};
    GraphNode node(allocator);
    REQUIRE(bench.MakeNode(node, assets));
    auto titles = SharedPtr<MaterialAssetTitles>::TryMake(
        allocator, allocator,
        MaterialAssetTitles::Sources{.index = bench.project.index,
                                     .packages = *bench.set,
                                     .catalog = bench.catalog.Catalog(),
                                     .material = FixedId(GroundTextureId)});
    REQUIRE(titles);
    MaterialPinPresenter presenter(allocator);
    REQUIRE(presenter.Initialize(bench.env.names));
    presenter.SetAssetTitles(titles.Value());
    const StringView shown[] = {"T_Mask", {}, {}, "T_Normal"};
    for (usize index = 0; index < 4; ++index) {
        PinDescriptor pin;
        pin.key = bench.PhysicalPin(index + 1);
        pin.direction = PinDirection::Input;
        pin.displayName = "Input 1";
        GraphPinPresentation out;
        presenter.Present({node, pin}, out);
        CHECK(!out.unnamed);
        CHECK(shown[index].IsEmpty() ? out.name.IsEmpty() : TextIs(out.name, shown[index]));
    }

    GraphCommandList list(allocator);
    REQUIRE(bench.AddNode(list, ElementNode, TerrainPhysicalMaterialOutputNodeType,
                          node.properties.bytes));
    REQUIRE(bench.Apply(list));
    Array<MaterialAssetTitles::ShownName> names(allocator);
    REQUIRE(titles.Value()->CollectNames(bench.mutator->View(), names));
    usize found = 0;
    for (const MaterialAssetTitles::ShownName& name : names) {
        found += name.asset == FixedId(MaskTextureId) && name.name.View() == "T_Mask" ? 1 : 0;
        found += name.asset == FixedId(NormalTextureId) && name.name.View() == "T_Normal" ? 1 : 0;
        found += name.asset == FixedId(AbsentAssetId) && name.name.IsEmpty() ? 1 : 0;
    }

    CHECK(found == 3);
    presenter.Stop();
}

} // namespace material_pin_elements_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
