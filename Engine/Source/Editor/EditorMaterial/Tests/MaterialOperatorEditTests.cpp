#include "../Private/GraphTools/MaterialNodeControls.h"
#include "../Private/GraphTools/MaterialOperatorEdit.h"
#include "MaterialGraphToolsTestBench.h"

#include <Base/Compiler.h>
#include <EditorBackend/GraphEditing/GraphNodeDescriptionEdit.h>
#include <EditorBackend/GraphEditing/GraphNodePropertyEdit.h>
#include <MaterialSchema/Nodes/Math/ConvertInput.generated.h>
#include <MaterialSchema/Nodes/Math/ConvertInput.h>
#include <MaterialSchema/Nodes/Math/ConvertOutput.generated.h>
#include <MaterialSchema/Nodes/Math/ConvertOutput.h>
#include <MaterialSchema/Nodes/Math/MathNodeEnums.generated.h>
#include <MaterialSchema/Nodes/Math/MathNodeEnums.h>
#include <MaterialSchema/Nodes/Math/OperatorInput.generated.h>
#include <MaterialSchema/Nodes/Math/OperatorInput.h>
#include <NodeGraph/NodePropertyList.h>
#include <TestSupport/Test.h>

// Operator와 Convert의 핀 수를 바꾸는 명령 시험이다(Docs/Design/MaterialEditor 15.9절).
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

    ErrorCode error = ErrorCode::None;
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
