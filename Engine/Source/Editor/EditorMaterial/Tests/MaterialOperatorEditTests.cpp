#include "../Private/GraphTools/MaterialConvertEdit.h"
#include "../Private/GraphTools/MaterialConvertEntries.h"
#include "../Private/GraphTools/MaterialNodeControls.h"
#include "../Private/GraphTools/MaterialOperatorEdit.h"
#include "MaterialGraphToolsTestBench.h"

#include <Base/Compiler.h>
#include <EditorBackend/GraphEditing/GraphNodeDescriptionEdit.h>
#include <EditorBackend/GraphEditing/GraphNodePropertyEdit.h>
#include <MaterialSchema/Nodes/Math/ConvertInput.generated.h>
#include <MaterialSchema/Nodes/Math/ConvertInput.h>
#include <MaterialSchema/Nodes/Math/ConvertMapping.generated.h>
#include <MaterialSchema/Nodes/Math/ConvertMapping.h>
#include <MaterialSchema/Nodes/Math/ConvertOutput.generated.h>
#include <MaterialSchema/Nodes/Math/ConvertOutput.h>
#include <MaterialSchema/Nodes/Math/MathNodeEnums.generated.h>
#include <MaterialSchema/Nodes/Math/MathNodeEnums.h>
#include <MaterialSchema/Nodes/Math/OperatorInput.generated.h>
#include <MaterialSchema/Nodes/Math/OperatorInput.h>
#include <NodeGraph/GraphMenu.h>
#include <NodeGraph/NodePropertyList.h>
#include <TestSupport/Test.h>

// Operator와 Convert의 핀과 Convert 안의 연결을 바꾸는 명령
// 시험이다(Docs/Design/MaterialEditor 15.9절).
#if ROCKS_WITH_EDITOR_DATA

namespace material_operator_edit_tests_file {

using namespace material_graph_tools_test;
using editor::GraphNodeControl;
using editor::GraphNodeDescriptionEdit;
using editor::GraphNodePropertyChange;
using editor::GraphNodePropertyEdit;
using editor::MaterialConvertNodeType;
using editor::MaterialGraphEditContext;
using editor::MaterialOperatorNodeType;
using rocks::material::ConvertValueType;
using rocks::material::OperatorKind;

namespace {

constexpr Guid EditedNode = ToolNode(1);
constexpr Guid SourceNode = ToolNode(2);

bool IsLink(const editor::GraphInnerLink& link, Name input, uint8 inputComponent, Name output,
            uint8 outputComponent) noexcept {
    return link == editor::GraphInnerLink{input, inputComponent, output, outputComponent};
}

struct OperatorEditBench : GraphToolsBench {
    const TypeSchema& SchemaOf(StringView type) noexcept {
        return nodes.catalog.Catalog().Find(nodes.Intern(type))->propertiesSchema();
    }

    // values마다 입력 하나인 Operator의 속성이다(실패하면 비었다).
    Array<uint8> OperatorBytes(OperatorKind kind, Span<const float> values) noexcept {
        Allocator& allocator = nodes.env.allocator;
        const TypeSchema& schema = GeneratedType<rocks::material::OperatorInput>::Schema();
        Array<Array<uint8>> items(allocator);
        for (const float value : values) {
            NodePropertyWriter item(allocator, schema);
            const bool isWritten = item.WriteFloat("constValue", value).IsOk();
            auto bytes = item.Finish();
            CHECK(isWritten && bytes && items.TryPushBack(Move(bytes.Value())));
        }

        NodePropertyWriter writer(allocator, SchemaOf(MaterialOperatorNodeType));
        CHECK(writer.WriteEnum("operatorKind", kind) &&
              writer.WriteRecordArray("dynamicInputs", schema, items.View()));
        auto bytes = writer.Finish();
        CHECK(bytes);
        return bytes ? Move(bytes.Value()) : Array<uint8>(allocator);
    }

    bool AddOperator(OperatorKind kind, Span<const float> values) noexcept {
        return Add(0, EditedNode, nodes.Intern(MaterialOperatorNodeType),
                   OperatorBytes(kind, values).View());
    }

    bool AddPin(PinDirection direction, ConvertValueType type = ConvertValueType::Scalar) noexcept {
        return Edit([&](const MaterialGraphEditContext& context, GraphCommandList& list) noexcept {
            const Result<void> built =
                editor::BuildAddMaterialPin(context, EditedNode, direction, type, list);
            error = built ? ErrorCode::None : built.Error();
            return built.IsOk();
        });
    }

    bool SetKind(OperatorKind kind, usize* commands = nullptr) noexcept {
        return Edit([&](const MaterialGraphEditContext& context, GraphCommandList& list) noexcept {
            const Result<void> built =
                editor::BuildMaterialOperatorKind(context, EditedNode, kind, list);
            error = built ? ErrorCode::None : built.Error();
            if (commands != nullptr) {
                *commands = list.Size();
            }

            return built.IsOk() && list.Size() > 0;
        });
    }

    Result<NodePropertyReader> Read(Span<const uint8> bytes, StringView type) noexcept {
        return NodePropertyReader::Open(nodes.env.allocator, bytes, SchemaOf(type));
    }

    // 연산과 상수들이 그대로인지다.
    bool IsOperator(Span<const uint8> bytes, OperatorKind kind, Span<const float> values) noexcept {
        auto reader = Read(bytes, MaterialOperatorNodeType);
        if (!reader ||
            reader.Value().ReadInteger("operatorKind", 0).Value() != static_cast<int64>(kind)) {
            return false;
        }

        auto items = reader.Value().OpenStructArray(
            "dynamicInputs", GeneratedType<rocks::material::OperatorInput>::Schema());
        if (!items || items.Value().Count() != values.Size()) {
            return false;
        }

        for (usize index = 0; index < values.Size(); ++index) {
            auto item = items.Value().Element(index);
            if (!item || item.Value().ReadFloat("constValue", 1.0f).Value() != values[index]) {
                return false;
            }
        }

        return true;
    }

    // Convert의 field 배열이 types 차례인지다.
    bool HasTypes(StringView field, const TypeSchema& element,
                  Span<const ConvertValueType> types) noexcept {
        auto reader = Read(Stored(EditedNode), MaterialConvertNodeType);
        auto items = reader ? reader.Value().OpenStructArray(field, element)
                            : Result<NodePropertyList>::Failure(reader.Error());
        if (!items || items.Value().Count() != types.Size()) {
            return false;
        }

        for (usize index = 0; index < types.Size(); ++index) {
            auto item = items.Value().Element(index);
            if (!item ||
                item.Value().ReadInteger("type", 0).Value() != static_cast<int64>(types[index])) {
                return false;
            }
        }

        return true;
    }

    // Details가 노드의 속성을 bytes로 바꾸는 편집을 맞춘 결과다.
    Array<uint8> Fit(Array<uint8>&& bytes) noexcept {
        Allocator& allocator = nodes.env.allocator;
        Array<GraphNodePropertyEdit> edits(allocator);
        Array<GraphNodeDescriptionEdit> descriptions(allocator);
        GraphCommandList before(allocator);
        GraphCommandList after(allocator);
        GraphNodePropertyEdit edit(allocator);
        edit.place = {.graph = NodeAssetsGraph, .node = EditedNode};
        edit.properties = Move(bytes);
        auto read = model->Read();
        const bool isReady = read && edits.TryPushBack(Move(edit));
        CHECK(isReady);
        if (!isReady) {
            return Array<uint8>(allocator);
        }

        GraphNodePropertyChange change{.view = read.Value().View(),
                                       .nodes = edits,
                                       .descriptions = descriptions,
                                       .before = before,
                                       .after = after};
        CHECK(FitMaterialOperatorInputs(allocator, nodes.catalog.Catalog(), change));
        return Move(edits[0].properties);
    }

    // node의 안쪽 핀이다(읽지 못하면 비었다).
    editor::GraphInnerPinSet Pins(Guid node) noexcept {
        Allocator& allocator = nodes.env.allocator;
        editor::GraphInnerPinSet pins(allocator);
        auto read = model->Read();
        CHECK(read);
        if (read) {
            const GraphReadView view = read.Value().View();
            CHECK(editor::ReadMaterialConvertPins(allocator, nodes.catalog.Catalog(), view,
                                                  *view.FindGraph(NodeAssetsGraph), *Find(node),
                                                  pins));
        }

        return pins;
    }

    // 속성이 bytes인 Convert를 넣고 안쪽 핀을 읽는다.
    editor::GraphInnerPinSet PlaceConvert(Guid id, Span<const uint8> bytes) noexcept {
        CHECK(Edit([&](const MaterialGraphEditContext& context, GraphCommandList& list) noexcept {
            GraphNode node(context.allocator);
            node.id = id;
            node.type = nodes.Intern(MaterialConvertNodeType);
            node.typeSchemaVersion = 1;
            NodeLayout place(context.allocator);
            place.node = id;
            return node.properties.bytes.TryAppend(bytes) &&
                   list.InsertNode(NodeAssetsGraph, node, place);
        }));
        return Pins(id);
    }

    ErrorCode error = ErrorCode::None;
};

// 입력 Vector3·Scalar와 출력 Vector4가 있는 Convert다.
struct ConvertBench : OperatorEditBench {
    ConvertBench() noexcept {
        isReady = ok && Add(0, EditedNode, MaterialConvertNodeType) &&
                  Add(0, SourceNode, "Material.Constant") && Open() &&
                  AddPin(PinDirection::Input, ConvertValueType::Vector3) &&
                  AddPin(PinDirection::Input, ConvertValueType::Scalar) &&
                  AddPin(PinDirection::Output, ConvertValueType::Vector4);
    }

    // build(context, list)의 명령을 실행한다. 명령이 없으면 거짓이다.
    template <typename Build>
    bool Run(Build&& build) noexcept {
        return Edit([&](const MaterialGraphEditContext& context, GraphCommandList& list) noexcept {
            const Result<void> built = build(context, list);
            error = built ? ErrorCode::None : built.Error();
            return built.IsOk() && list.Size() > 0;
        });
    }

    bool Connect(const editor::GraphInnerLink& link, Guid node = EditedNode) noexcept {
        return Run([&](const MaterialGraphEditContext& context, GraphCommandList& list) noexcept {
            return editor::BuildConnectMaterialConvert(context, node, link, list);
        });
    }

    bool Break(const editor::GraphInnerPinRef& pin) noexcept {
        return Run([&](const MaterialGraphEditContext& context, GraphCommandList& list) noexcept {
            return editor::BuildBreakMaterialConvert(context, EditedNode, pin, list);
        });
    }

    bool SetValue(const editor::GraphInnerPinRef& pin, float value) noexcept {
        return Run([&](const MaterialGraphEditContext& context, GraphCommandList& list) noexcept {
            return editor::BuildMaterialConvertValue(context, EditedNode, pin, value, list);
        });
    }

    // 연결을 {입력, 성분, 출력, 성분}의 목록으로 바꾼다.
    template <usize Count>
    bool WriteMappings(const int64 (&mappings)[Count][4]) noexcept {
        return Run([&](const MaterialGraphEditContext& context, GraphCommandList& list) noexcept {
            constexpr StringView Fields[] = {"inputIndex", "inputComponentIndex", "outputIndex",
                                             "outputComponentIndex"};
            const TypeSchema& schema = GeneratedType<rocks::material::ConvertMapping>::Schema();
            Array<Array<uint8>> items(context.allocator);
            for (const auto& mapping : mappings) {
                NodePropertyWriter item(context.allocator, schema);
                for (usize field = 0; field < 4; ++field) {
                    CHECK(item.WriteInteger(Fields[field], mapping[field]));
                }

                auto bytes = item.Finish();
                CHECK(bytes && items.TryPushBack(Move(bytes.Value())));
            }

            auto source = Read(Stored(EditedNode), MaterialConvertNodeType);
            NodePropertyWriter writer(context.allocator, SchemaOf(MaterialConvertNodeType));
            const StringView replaced[] = {"convertMappings"};
            CHECK(source && writer.WriteRecordArray("convertMappings", schema, items.View()) &&
                  writer.CopyFieldsExcept(source.Value(), replaced));
            auto bytes = writer.Finish();
            return bytes ? list.SetNodeProperties(NodeAssetsGraph, EditedNode, bytes.Value().View())
                         : Result<void>::Failure(bytes.Error());
        });
    }

    bool isReady = false;
};

} // namespace

TEST(MaterialOperatorEdit_AddsInputs) {
    OperatorEditBench bench;
    const float values[] = {2.0f, 3.0f};
    REQUIRE(bench.ok && bench.AddOperator(OperatorKind::Multiply, values) &&
            bench.Add(0, SourceNode, "Material.Constant") &&
            bench.Wire(0, SourceNode, "Result", EditedNode, "B") && bench.Open());
    REQUIRE(bench.AddPin(PinDirection::Input));
    const float grown[] = {2.0f, 3.0f, 1.0f};
    CHECK(bench.IsOperator(bench.Stored(EditedNode), OperatorKind::Multiply, grown));
    CHECK(bench.HasWire(SourceNode, "Result", EditedNode, "B"));

    // 출력은 더할 수 없다. 입력 수가 정해진 연산도 그렇다.
    CHECK(!bench.AddPin(PinDirection::Output) && bench.error == ErrorCode::Unsupported);
    REQUIRE(bench.SetKind(OperatorKind::Subtract));
    CHECK(!bench.AddPin(PinDirection::Input) && bench.error == ErrorCode::Unsupported);
}

// 둘 다 입력을 더 둘 수 있으면 그대로고, 아니면 새 연산에 필요한 수가 된다.
TEST(MaterialOperatorEdit_FitsInputsToTheOperation) {
    OperatorEditBench bench;
    const float three[] = {2.0f, 3.0f, 4.0f};
    REQUIRE(bench.ok && bench.AddOperator(OperatorKind::Add, three) &&
            bench.Add(0, SourceNode, "Material.Constant") &&
            bench.Wire(0, SourceNode, "Result", EditedNode, "C") && bench.Open());
    REQUIRE(bench.SetKind(OperatorKind::Multiply));
    CHECK(bench.IsOperator(bench.Stored(EditedNode), OperatorKind::Multiply, three));

    usize commands = 1;
    CHECK(!bench.SetKind(OperatorKind::Multiply, &commands));
    CHECK(commands == 0u && bench.error == ErrorCode::None);

    // 사라진 핀의 연결은 남는다.
    REQUIRE(bench.SetKind(OperatorKind::Divide));
    CHECK(bench.IsOperator(bench.Stored(EditedNode), OperatorKind::Divide,
                           Span<const float>(three, 2)));
    CHECK(bench.HasWire(SourceNode, "Result", EditedNode, "C"));

    REQUIRE(bench.SetKind(OperatorKind::Abs));
    CHECK(
        bench.IsOperator(bench.Stored(EditedNode), OperatorKind::Abs, Span<const float>(three, 1)));
    REQUIRE(bench.SetKind(OperatorKind::Lerp));
    const float lerp[] = {2.0f, 1.0f, 1.0f};
    CHECK(bench.IsOperator(bench.Stored(EditedNode), OperatorKind::Lerp, lerp));
    REQUIRE(bench.SetKind(OperatorKind::Add));
    CHECK(
        bench.IsOperator(bench.Stored(EditedNode), OperatorKind::Add, Span<const float>(lerp, 2)));

    REQUIRE(bench.model->Undo().IsSuccess());
    CHECK(bench.IsOperator(bench.Stored(EditedNode), OperatorKind::Lerp, lerp));
}

TEST(MaterialOperatorEdit_AddsConvertPins) {
    OperatorEditBench bench;
    REQUIRE(bench.ok && bench.Add(0, EditedNode, MaterialConvertNodeType) && bench.Open());
    REQUIRE(bench.AddPin(PinDirection::Input, ConvertValueType::Vector3) &&
            bench.AddPin(PinDirection::Input, ConvertValueType::Scalar) &&
            bench.AddPin(PinDirection::Output, ConvertValueType::Vector4));
    const ConvertValueType inputs[] = {ConvertValueType::Vector3, ConvertValueType::Scalar};
    const ConvertValueType outputs[] = {ConvertValueType::Vector4};
    CHECK(bench.HasTypes("convertInputs", GeneratedType<rocks::material::ConvertInput>::Schema(),
                         inputs));
    CHECK(bench.HasTypes("convertOutputs", GeneratedType<rocks::material::ConvertOutput>::Schema(),
                         outputs));
    CHECK(!bench.SetKind(OperatorKind::Add) && bench.error == ErrorCode::Unsupported);
}

// Details에서 연산만 바꿔도 입력 수가 맞는다. 배열만 고친 편집은 그대로다.
TEST(MaterialOperatorEdit_FitsDetailsEdits) {
    OperatorEditBench bench;
    const float values[] = {2.0f, 3.0f, 4.0f};
    const float more[] = {2.0f, 3.0f, 4.0f, 5.0f};
    REQUIRE(bench.ok && bench.AddOperator(OperatorKind::Add, values) && bench.Open());
    const Array<uint8> single = bench.Fit(bench.OperatorBytes(OperatorKind::Sin, values));
    CHECK(bench.IsOperator(single.View(), OperatorKind::Sin, Span<const float>(values, 1)));
    const Array<uint8> listed = bench.Fit(bench.OperatorBytes(OperatorKind::Add, more));
    CHECK(bench.IsOperator(listed.View(), OperatorKind::Add, more));
}

// 핀을 채운 Convert다. 다른 항목과 다른 노드는 그대로다.
TEST(MaterialConvertEntries_FillNewNodes) {
    OperatorEditBench bench;
    REQUIRE(bench.ok && bench.Open());
    Allocator& allocator = bench.nodes.env.allocator;
    const rocks::material::MaterialNodeCatalog& catalog = bench.nodes.catalog.Catalog();
    Array<GraphActionEntry> entries(allocator);
    REQUIRE(editor::AppendMaterialConvertEntries({}, entries));
    REQUIRE(entries.Size() == 6u);
    NodeTypeDescriptor convert;
    convert.type = bench.nodes.Intern(MaterialConvertNodeType);
    NodeTypeDescriptor other;
    other.type = bench.nodes.Intern("Material.Constant");
    Array<uint8> bytes(allocator);
    const Result<bool> ignored =
        editor::FillNewConvert(allocator, catalog, {.type = convert}, bytes);
    CHECK(ignored && !ignored.Value() && bytes.IsEmpty());
    const Result<bool> foreign = editor::FillNewConvert(
        allocator, catalog, {.type = other, .hostItem = entries[0].hostItem}, bytes);
    CHECK(foreign && !foreign.Value() && bytes.IsEmpty());

    for (usize index = 0; index < entries.Size(); ++index) {
        const Result<bool> filled = editor::FillNewConvert(
            allocator, catalog, {.type = convert, .hostItem = entries[index].hostItem}, bytes);
        REQUIRE(filled && filled.Value());
        const Guid id = ToolNode(10 + static_cast<uint32>(index));
        const editor::GraphInnerPinSet pins = bench.PlaceConvert(id, bytes.View());
        const bool isMake = index < 3;
        const uint32 parts = static_cast<uint32>(index % 3) + 2;
        REQUIRE(pins.rows.Size() == parts + 1u && pins.links.Size() == parts);
        const editor::GraphInnerPinRow& vector = pins.rows[isMake ? parts : 0];
        CHECK(vector.count == parts);
        CHECK(vector.direction == (isMake ? PinDirection::Output : PinDirection::Input));
        for (uint32 part = 0; part < parts; ++part) {
            const editor::GraphInnerPinRow& scalar = pins.rows[isMake ? part : part + 1];
            const editor::GraphInnerLink expected =
                isMake
                    ? editor::GraphInnerLink{scalar.pin, 0, vector.pin, static_cast<uint8>(part)}
                    : editor::GraphInnerLink{vector.pin, static_cast<uint8>(part), scalar.pin, 0};
            CHECK(scalar.count == 1u && pins.links[part] == expected);
        }

        auto reader = bench.Read(bytes.View(), MaterialConvertNodeType);
        REQUIRE(reader);
        const auto name = reader.Value().ReadText("nodeName");
        CHECK(name && name.Value() == entries[index].displayName);
    }
}

// 출력의 성분에는 연결이 하나다. 입력의 성분은 여럿에 이을 수 있다.
TEST(MaterialConvertEdit_ConnectsParts) {
    ConvertBench bench;
    REQUIRE(bench.isReady);
    const editor::GraphInnerPinSet empty = bench.Pins(EditedNode);
    REQUIRE(empty.rows.Size() == 3u && empty.links.IsEmpty());
    const Name vector = empty.rows[0].pin;
    const Name scalar = empty.rows[1].pin;
    const Name result = empty.rows[2].pin;
    CHECK(empty.rows[0].count == 3u && empty.rows[1].count == 1u && empty.rows[2].count == 4u);

    REQUIRE(bench.Connect({vector, 2, result, 0}) && bench.Connect({vector, 2, result, 3}));
    CHECK(bench.Pins(EditedNode).links.Size() == 2u);
    REQUIRE(bench.Connect({scalar, 0, result, 0}));
    const editor::GraphInnerPinSet replaced = bench.Pins(EditedNode);
    REQUIRE(replaced.links.Size() == 2u);
    CHECK(IsLink(replaced.links[0], vector, 2, result, 3));
    CHECK(IsLink(replaced.links[1], scalar, 0, result, 0));

    // 이미 있는 연결은 명령이 없다. 없는 성분과 핀, 다른 노드는 잇지 못한다.
    CHECK(!bench.Connect({scalar, 0, result, 0}) && bench.error == ErrorCode::None);
    CHECK(!bench.Connect({scalar, 1, result, 0}) && bench.error == ErrorCode::NotFound);
    CHECK(!bench.Connect({result, 0, result, 0}) && bench.error == ErrorCode::NotFound);
    CHECK(!bench.Connect({vector, 0, result, 1}, SourceNode) &&
          bench.error == ErrorCode::Unsupported);

    REQUIRE(bench.model->Undo().IsSuccess());
    CHECK(bench.Pins(EditedNode).links.Size() == 2u);
    CHECK(IsLink(bench.Pins(EditedNode).links[0], vector, 2, result, 0));
}

TEST(MaterialConvertEdit_BreaksParts) {
    ConvertBench bench;
    REQUIRE(bench.isReady);
    const editor::GraphInnerPinSet pins = bench.Pins(EditedNode);
    REQUIRE(pins.rows.Size() == 3u);
    const Name vector = pins.rows[0].pin;
    const Name result = pins.rows[2].pin;
    REQUIRE(bench.Connect({vector, 0, result, 0}) && bench.Connect({vector, 0, result, 1}) &&
            bench.Connect({vector, 1, result, 2}));
    CHECK(!bench.Break({vector, PinDirection::Input, 2}) && bench.error == ErrorCode::None);
    CHECK(!bench.Break({vector, PinDirection::Input, 3}) && bench.error == ErrorCode::NotFound);
    REQUIRE(bench.Break({result, PinDirection::Output, 0}));
    CHECK(bench.Pins(EditedNode).links.Size() == 2u);
    REQUIRE(bench.Break({vector, PinDirection::Input, 0}));
    const editor::GraphInnerPinSet left = bench.Pins(EditedNode);
    REQUIRE(left.links.Size() == 1u);
    CHECK(IsLink(left.links[0], vector, 1, result, 2));
}

// 한 성분만 바뀐다. 적지 않은 알파는 1이다.
TEST(MaterialConvertEdit_SetsValues) {
    ConvertBench bench;
    REQUIRE(bench.isReady);
    const editor::GraphInnerPinSet pins = bench.Pins(EditedNode);
    REQUIRE(pins.rows.Size() == 3u);
    CHECK(pins.rows[2].values[0] == 0.0f && pins.rows[2].values[3] == 1.0f);
    const Name result = pins.rows[2].pin;
    REQUIRE(bench.SetValue({result, PinDirection::Output, 1}, 0.25f));
    REQUIRE(bench.SetValue({pins.rows[0].pin, PinDirection::Input, 2}, -2.0f));
    const editor::GraphInnerPinSet set = bench.Pins(EditedNode);
    REQUIRE(set.rows.Size() == 3u);
    CHECK(set.rows[2].values[0] == 0.0f && set.rows[2].values[1] == 0.25f &&
          set.rows[2].values[3] == 1.0f);
    CHECK(set.rows[0].values[2] == -2.0f && set.rows[0].count == 3u);
    CHECK(set.rows[1].values[0] == 0.0f);
    CHECK(!bench.SetValue({result, PinDirection::Output, 1}, 0.25f) &&
          bench.error == ErrorCode::None);
    CHECK(!bench.SetValue({result, PinDirection::Output, 4}, 1.0f) &&
          bench.error == ErrorCode::NotFound);
}

// 핀을 지우면 가리킬 핀이 없는 연결은 읽지 않는다.
TEST(MaterialConvertEdit_SkipsLostParts) {
    ConvertBench bench;
    REQUIRE(bench.isReady);
    constexpr int64 Mappings[][4] = {{0, 1, 0, 1}, {4, 0, 0, 2}, {1, 1, 0, 3}, {0, 0, 2, 0}};
    REQUIRE(bench.WriteMappings(Mappings));
    const editor::GraphInnerPinSet pins = bench.Pins(EditedNode);
    REQUIRE(pins.links.Size() == 1u);
    CHECK(IsLink(pins.links[0], pins.rows[0].pin, 1, pins.rows[2].pin, 1));
}

TEST(MaterialNodeControls_OffersButtons) {
    OperatorEditBench bench;
    const float values[] = {2.0f, 3.0f};
    REQUIRE(bench.ok && bench.AddOperator(OperatorKind::Add, values) &&
            bench.Add(0, SourceNode, MaterialConvertNodeType) &&
            bench.Add(0, ToolNode(3), "Material.Constant") && bench.Open());
    const editor::MaterialNodeControls controls(bench.nodes.env.allocator,
                                                bench.nodes.catalog.Catalog(), {});
    const auto offered = [&](Guid node) noexcept {
        auto read = bench.model->Read();
        return read ? controls.ControlsOf(read.Value().View(), *bench.Find(node))
                    : editor::GraphNodeControlSet{};
    };
    const editor::GraphNodeControlSet sum = offered(EditedNode);
    CHECK(sum.addInput == GraphNodeControl::Press && sum.addOutput == GraphNodeControl::None);
    CHECK(sum.title == GraphNodeControl::Menu);
    const editor::GraphNodeControlSet convert = offered(SourceNode);
    CHECK(convert.addInput == GraphNodeControl::Menu &&
          convert.addOutput == GraphNodeControl::Menu);
    CHECK(convert.title == GraphNodeControl::None);
    CHECK(offered(ToolNode(3)) == editor::GraphNodeControlSet{});

    REQUIRE(bench.SetKind(OperatorKind::Dot));
    const editor::GraphNodeControlSet dot = offered(EditedNode);
    CHECK(dot.addInput == GraphNodeControl::None && dot.title == GraphNodeControl::Menu);
}

} // namespace material_operator_edit_tests_file

#endif
