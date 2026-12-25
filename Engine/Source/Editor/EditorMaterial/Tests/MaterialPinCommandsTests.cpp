#include "../Private/GraphTools/MaterialPinCommands.h"
#include "MaterialGraphToolsTestBench.h"

#include <Base/Compiler.h>
#include <MaterialCompiler/MaterialOperatorInputs.h>
#include <MaterialSchema/MaterialOutputPins.h>
#include <MaterialSchema/Nodes/Math/ConvertInput.generated.h>
#include <MaterialSchema/Nodes/Math/ConvertInput.h>
#include <MaterialSchema/Nodes/Math/ConvertMapping.generated.h>
#include <MaterialSchema/Nodes/Math/ConvertMapping.h>
#include <MaterialSchema/Nodes/Math/ConvertOutput.generated.h>
#include <MaterialSchema/Nodes/Math/ConvertOutput.h>
#include <MaterialSchema/Nodes/Math/MathNodeEnums.h>
#include <MaterialSchema/Nodes/Math/OperatorInput.generated.h>
#include <MaterialSchema/Nodes/Math/OperatorInput.h>
#include <NodeGraph/NodePropertyList.h>
#include <NodeGraphTools/GraphActions.h>
#include <TestSupport/Test.h>

// 핀 메뉴의 머티리얼 명령 시험이다(Docs/Design/MaterialEditor 13.4절 MED68).
#if ROCKS_WITH_EDITOR_DATA

namespace material_pin_commands_tests_file {

using namespace material_graph_tools_test;
using editor::BuildDeleteMaterialPin;
using editor::BuildPromotePin;
using editor::CanDeleteMaterialPin;
using editor::MaterialGraphEditContext;
using editor::MaterialPromotedType;
using rocks::material::MaterialOutputPin;
using rocks::material::MaterialOutputPinInfo;
using rocks::material::MaterialOutputPins;
using rocks::material::OperatorKind;

namespace {

constexpr Guid ResultNode = ToolNode(1);
constexpr Guid SampleNode = ToolNode(2);
constexpr Guid EditedNode = ToolNode(3);
constexpr Guid FirstSource = ToolNode(4);
constexpr Guid SecondSource = ToolNode(5);
constexpr Guid ThirdSource = ToolNode(6);
constexpr Guid SumNode = ToolNode(7);
constexpr StringView ScalarType = "Material.ScalarParameter";
constexpr StringView VectorType = "Material.VectorParameter";
constexpr StringView OperatorType = "Material.Operator";
constexpr StringView ConvertType = "Material.Convert";

struct PinCommandsBench : GraphToolsBench {
    // node의 입력 key를 파라미터로 만든다(실패는 0).
    Guid Promote(Guid node, StringView key, StringView name) noexcept {
        Guid made{};
        const PinRef pin{node, nodes.Intern(key)};
        const bool edited =
            Edit([&](const MaterialGraphEditContext& context, GraphCommandList& list) noexcept {
                const Result<Guid> built = BuildPromotePin(context, pin, name, list);
                error = built ? ErrorCode::None : built.Error();
                made = built ? built.Value() : Guid{};
                return built.IsOk();
            });
        return edited ? made : Guid{};
    }

    // 핀을 지운다. 지울 수 있다는 판정과 결과가 같은지도 본다.
    bool Delete(Guid node, StringView key, PinDirection direction) noexcept {
        const PinRef pin{node, nodes.Intern(key)};
        bool canDelete = false;
        const bool edited =
            Edit([&](const MaterialGraphEditContext& context, GraphCommandList& list) noexcept {
                canDelete = CanDeleteMaterialPin(context, pin, direction);
                const Result<void> built = BuildDeleteMaterialPin(context, pin, direction, list);
                error = built ? ErrorCode::None : built.Error();
                return built.IsOk();
            });
        CHECK(canDelete == edited);
        return edited;
    }

    // key 핀의 파라미터 종류다.
    StringView PromotedTypeOf(Guid node, StringView key) noexcept {
        StringView type;
        const Name name = nodes.Intern(key);
        CHECK(Edit([&](const MaterialGraphEditContext& context, GraphCommandList&) noexcept {
            const Graph& graph = context.view.Document().graphs[0];
            const GraphNode* found = context.view.FindNode(graph, node);
            PinList pins(nodes.env.allocator);
            if (found == nullptr || !context.view.CollectPins(graph, *found, pins)) {
                return false;
            }

            for (const PinDescriptor& pin : pins.View()) {
                if (pin.key == name && pin.direction == PinDirection::Input) {
                    type = MaterialPromotedType(context, *found, pin);
                    return true;
                }
            }

            return false;
        }));
        return type;
    }

    bool HasType(Guid id, StringView type) noexcept {
        const GraphNode* node = Find(id);
        return node != nullptr && node->type == nodes.Intern(type);
    }

    bool HasName(Guid id, StringView name) noexcept {
        auto reader = Read(id);
        auto text = reader ? reader.Value().ReadText("parameterName")
                           : Result<StringView>::Failure(reader.Error());
        return text && text.Value() == name;
    }

    Result<NodePropertyReader> Read(Guid id) noexcept {
        const GraphNode* node = Find(id);
        return node != nullptr ? NodePropertyReader::Open(
                                     nodes.env.allocator, node->properties.bytes.View(),
                                     nodes.catalog.Catalog().Find(node->type)->propertiesSchema())
                               : Result<NodePropertyReader>::Failure(ErrorCode::NotFound);
    }

    // values마다 원소 하나인 Operator를 더한다.
    bool AddOperator(Guid id, OperatorKind kind, Span<const float> values) noexcept {
        Allocator& allocator = nodes.env.allocator;
        const TypeSchema& schema = GeneratedType<rocks::material::OperatorInput>::Schema();
        Array<Array<uint8>> items(allocator);
        for (const float value : values) {
            NodePropertyWriter item(allocator, schema);
            auto bytes = item.WriteFloat("constValue", value)
                             ? item.Finish()
                             : Result<Array<uint8>>::Failure(ErrorCode::InvalidArgument);
            if (!bytes || !items.TryPushBack(Move(bytes.Value()))) {
                return false;
            }
        }

        NodePropertyWriter writer(allocator, SchemaOf(OperatorType));
        if (!writer.WriteEnum("operatorKind", kind) ||
            !writer.WriteRecordArray("dynamicInputs", schema, items.View())) {
            return false;
        }

        auto bytes = writer.Finish();
        return bytes && Add(0, id, nodes.Intern(OperatorType), bytes.Value().View());
    }

    // 입력 셋·출력 둘과, 입력 i → 출력 i % 2 대응 셋이 있는 Convert를 더한다.
    bool AddConvert(Guid id) noexcept {
        constexpr usize Inputs = 3;
        constexpr usize Outputs = 2;
        Allocator& allocator = nodes.env.allocator;
        Array<Array<uint8>> inputs(allocator);
        Array<Array<uint8>> outputs(allocator);
        Array<Array<uint8>> mappings(allocator);
        for (usize index = 0; index < Inputs; ++index) {
            NodePropertyWriter input(allocator,
                                     GeneratedType<rocks::material::ConvertInput>::Schema());
            NodePropertyWriter mapping(allocator,
                                       GeneratedType<rocks::material::ConvertMapping>::Schema());
            const int64 place = static_cast<int64>(index);
            if (!mapping.WriteInteger("inputIndex", place) ||
                !mapping.WriteInteger("outputIndex", place % static_cast<int64>(Outputs)) ||
                !Push(input, inputs) || !Push(mapping, mappings)) {
                return false;
            }
        }

        for (usize index = 0; index < Outputs; ++index) {
            NodePropertyWriter output(allocator,
                                      GeneratedType<rocks::material::ConvertOutput>::Schema());
            if (!Push(output, outputs)) {
                return false;
            }
        }

        NodePropertyWriter writer(allocator, SchemaOf(ConvertType));
        if (!writer.WriteRecordArray("convertInputs",
                                     GeneratedType<rocks::material::ConvertInput>::Schema(),
                                     inputs.View()) ||
            !writer.WriteRecordArray("convertOutputs",
                                     GeneratedType<rocks::material::ConvertOutput>::Schema(),
                                     outputs.View()) ||
            !writer.WriteRecordArray("convertMappings",
                                     GeneratedType<rocks::material::ConvertMapping>::Schema(),
                                     mappings.View()) ||
            !writer.WriteText("nodeName", "Swizzle")) {
            return false;
        }

        auto bytes = writer.Finish();
        return bytes && Add(0, id, nodes.Intern(ConvertType), bytes.Value().View());
    }

    static bool Push(NodePropertyWriter& writer, Array<Array<uint8>>& out) noexcept {
        auto bytes = writer.Finish();
        return bytes && out.TryPushBack(Move(bytes.Value()));
    }

    const TypeSchema& SchemaOf(StringView type) noexcept {
        return nodes.catalog.Catalog().Find(nodes.Intern(type))->propertiesSchema();
    }

    // 배열 필드의 원소 수다(실패는 IndexNone).
    usize CountOf(Guid id, StringView field, const TypeSchema& element) noexcept {
        auto reader = Read(id);
        auto items = reader ? reader.Value().OpenStructArray(field, element)
                            : Result<NodePropertyList>::Failure(reader.Error());
        return items ? items.Value().Count() : IndexNone;
    }

    // index 대응이 입력 input과 출력 output을 잇는지다.
    bool HasMapping(Guid id, usize index, int64 input, int64 output) noexcept {
        auto reader = Read(id);
        auto items = reader ? reader.Value().OpenStructArray(
                                  "convertMappings",
                                  GeneratedType<rocks::material::ConvertMapping>::Schema())
                            : Result<NodePropertyList>::Failure(reader.Error());
        if (!items || index >= items.Value().Count()) {
            return false;
        }

        auto item = items.Value().Element(index);
        return item && item.Value().ReadInteger("inputIndex", 0).Value() == input &&
               item.Value().ReadInteger("outputIndex", 0).Value() == output;
    }

    float ConstantOf(Guid id, usize index) noexcept {
        auto reader = Read(id);
        auto items =
            reader ? reader.Value().OpenStructArray(
                         "dynamicInputs", GeneratedType<rocks::material::OperatorInput>::Schema())
                   : Result<NodePropertyList>::Failure(reader.Error());
        if (!items || index >= items.Value().Count()) {
            return -1.0f;
        }

        auto item = items.Value().Element(index);
        return item ? item.Value().ReadFloat("constValue", -2.0f).Value() : -3.0f;
    }

    bool HasRetainedPins(Guid id) const noexcept {
        const GraphNode* node = Find(id);
        return node == nullptr || !node->retainedPins.IsEmpty();
    }

    ErrorCode error = ErrorCode::None;
};

} // namespace

TEST(MaterialPinCommands_PromotedTypes) {
    PinCommandsBench bench;
    REQUIRE(bench.ok && bench.Add(0, ResultNode, rocks::material::MaterialOutputNodeTypeName) &&
            bench.Add(0, SampleNode, SampleType) &&
            bench.Add(0, EditedNode, "Material.StaticSwitch") && bench.Open());

    const MaterialOutputPin vectors[] = {
        MaterialOutputPin::BaseColor,       MaterialOutputPin::EmissiveColor,
        MaterialOutputPin::Normal,          MaterialOutputPin::Tangent,
        MaterialOutputPin::SubsurfaceColor, MaterialOutputPin::WorldPositionOffset};
    for (const MaterialOutputPinInfo& info : MaterialOutputPins()) {
        const bool isUv = info.pin >= MaterialOutputPin::CustomizedUv0 &&
                          info.pin <= MaterialOutputPin::CustomizedUv7;
        const bool isNone = isUv || info.pin == MaterialOutputPin::Attributes ||
                            info.pin == MaterialOutputPin::Surface;
        bool isVector = false;
        for (const MaterialOutputPin pin : vectors) {
            isVector = isVector || pin == info.pin;
        }

        const StringView expected = isNone ? StringView()
                                    : info.pin == MaterialOutputPin::ShadingModel
                                        ? StringView("Material.ShadingModel")
                                    : isVector ? VectorType
                                               : ScalarType;
        CHECK(bench.PromotedTypeOf(ResultNode, info.key) == expected);
    }

    CHECK(bench.PromotedTypeOf(SampleNode, "Coordinates") == ScalarType);
    CHECK(bench.PromotedTypeOf(SampleNode, "TextureObject") == "Material.TextureObjectParameter");
    CHECK(bench.PromotedTypeOf(SampleNode, "AutomaticViewMipBiasValue") ==
          "Material.StaticBoolParameter");
    // 아무 값이나 받는 핀은 종류를 정할 수 없다.
    CHECK(bench.PromotedTypeOf(EditedNode, "A").IsEmpty());
}

TEST(MaterialPinCommands_PromotesAPin) {
    PinCommandsBench bench;
    REQUIRE(bench.ok && bench.Add(0, ResultNode, rocks::material::MaterialOutputNodeTypeName) &&
            bench.Open());

    const Guid metallic = bench.Promote(ResultNode, "Metallic", "Metallic");
    REQUIRE(metallic != Guid{});
    CHECK(bench.HasType(metallic, ScalarType));
    CHECK(bench.HasName(metallic, "Metallic"));
    CHECK(bench.HasWire(metallic, "Result", ResultNode, "Metallic"));
    const NodeLayout* place = FindNodeLayout(bench.layout, NodeAssetsGraph, metallic);
    REQUIRE(place != nullptr);
    CHECK(place->position.x == -256.0f);
    CHECK(place->position.y == 0.0f);

    // 같은 종류의 이름은 문서에서 겹치지 않는다.
    const Guid second = bench.Promote(ResultNode, "Specular", "Metallic");
    CHECK(bench.HasName(second, "Metallic_1"));

    const Guid color = bench.Promote(ResultNode, "BaseColor", "Base Color");
    CHECK(bench.HasType(color, VectorType));
    CHECK(bench.HasName(color, "Base Color"));
    CHECK(bench.HasWire(color, "RGB", ResultNode, "BaseColor"));

    // 파라미터가 아닌 종류는 이름이 없다.
    const Guid model = bench.Promote(ResultNode, "ShadingModel", "Shading Model");
    CHECK(bench.HasType(model, "Material.ShadingModel"));
    CHECK(bench.HasWire(model, "Result", ResultNode, "ShadingModel"));

    // 이름 없는 핀은 종류의 기본 이름이다.
    const Guid unnamed = bench.Promote(ResultNode, "Roughness", {});
    CHECK(bench.HasName(unnamed, "Param"));

    const usize count = bench.Count();
    CHECK(bench.Promote(ResultNode, "Surface", "Surface") == Guid{});
    CHECK(bench.error == ErrorCode::Unsupported);
    CHECK(bench.Promote(ToolNode(99), "Metallic", "Metallic") == Guid{});
    CHECK(bench.error == ErrorCode::NotFound);
    CHECK(bench.Count() == count);
}

TEST(MaterialPinCommands_DeletesOperatorInputs) {
    PinCommandsBench bench;
    const float values[] = {2.0f, 3.0f, 4.0f};
    REQUIRE(bench.ok && bench.AddOperator(EditedNode, OperatorKind::Add, values) &&
            bench.Add(0, FirstSource, "Material.Constant") &&
            bench.Add(0, SecondSource, "Material.Constant") &&
            bench.Add(0, ThirdSource, "Material.Constant") &&
            bench.Wire(0, FirstSource, "Result", EditedNode, "A") &&
            bench.Wire(0, SecondSource, "Result", EditedNode, "B") &&
            bench.Wire(0, ThirdSource, "Result", EditedNode, "C") && bench.Open());

    REQUIRE(bench.Delete(EditedNode, "B", PinDirection::Input));
    CHECK(bench.HasWire(FirstSource, "Result", EditedNode, "A"));
    CHECK(bench.HasWire(ThirdSource, "Result", EditedNode, "B"));
    CHECK(bench.document.graphs[0].edges.Size() == 2u);
    CHECK(bench.ConstantOf(EditedNode, 0) == 2.0f);
    CHECK(bench.ConstantOf(EditedNode, 1) == 4.0f);
    CHECK(!bench.HasRetainedPins(EditedNode));

    // 연산에 필요한 만큼은 남는다. 출력은 지울 수 없다.
    CHECK(!bench.Delete(EditedNode, "A", PinDirection::Input));
    CHECK(bench.error == ErrorCode::Unsupported);
    CHECK(!bench.Delete(EditedNode, "Result", PinDirection::Output));
    CHECK(!bench.Delete(FirstSource, "Result", PinDirection::Output));

    REQUIRE(bench.model->Undo().IsSuccess());
    CHECK(bench.HasWire(SecondSource, "Result", EditedNode, "B"));
    CHECK(bench.HasWire(ThirdSource, "Result", EditedNode, "C"));
    CHECK(bench.ConstantOf(EditedNode, 1) == 3.0f);
}

// 뒤 핀의 연결은 다른 끝이 종류에서 사라진 핀이어도 따라간다.
TEST(MaterialPinCommands_KeepsWiresToVanishedPins) {
    PinCommandsBench bench;
    const float values[] = {2.0f, 3.0f, 4.0f};
    REQUIRE(bench.ok && bench.AddOperator(EditedNode, OperatorKind::Add, values) &&
            bench.Add(0, FirstSource, "Material.Constant") &&
            bench.Retain(FirstSource, "OldResult", PinDirection::Output) &&
            bench.Wire(0, FirstSource, "OldResult", EditedNode, "C") && bench.Open());
    REQUIRE(bench.Delete(EditedNode, "A", PinDirection::Input));
    CHECK(bench.HasWire(FirstSource, "OldResult", EditedNode, "B"));
    CHECK(bench.HasRetainedPins(FirstSource) && !bench.HasRetainedPins(EditedNode));
}

TEST(MaterialPinCommands_OperatorInputCounts) {
    using rocks::material::MaterialOperatorInputsOf;
    CHECK(MaterialOperatorInputsOf(OperatorKind::Add).minimum == 2);
    CHECK(MaterialOperatorInputsOf(OperatorKind::Add).isVariable);
    CHECK(MaterialOperatorInputsOf(OperatorKind::Multiply).isVariable);
    CHECK(!MaterialOperatorInputsOf(OperatorKind::Subtract).isVariable);
    CHECK(MaterialOperatorInputsOf(OperatorKind::Abs).minimum == 1);
    CHECK(MaterialOperatorInputsOf(OperatorKind::Lerp).minimum == 3);
    CHECK(MaterialOperatorInputsOf(OperatorKind::Select).minimum == 3);
    CHECK(MaterialOperatorInputsOf(static_cast<OperatorKind>(200)).minimum == 0);

    // 입력 하나짜리 연산이면 둘째 입력도 지울 수 있다.
    PinCommandsBench bench;
    const float values[] = {2.0f, 3.0f};
    REQUIRE(bench.ok && bench.AddOperator(EditedNode, OperatorKind::Abs, values) && bench.Open());
    CHECK(bench.Delete(EditedNode, "B", PinDirection::Input));
    CHECK(!bench.Delete(EditedNode, "A", PinDirection::Input));
}

TEST(MaterialPinCommands_DeletesConvertPins) {
    PinCommandsBench bench;
    const TypeSchema& inputs = GeneratedType<rocks::material::ConvertInput>::Schema();
    const TypeSchema& outputs = GeneratedType<rocks::material::ConvertOutput>::Schema();
    const TypeSchema& mappings = GeneratedType<rocks::material::ConvertMapping>::Schema();
    REQUIRE(bench.ok && bench.AddConvert(EditedNode) &&
            bench.Add(0, FirstSource, "Material.Constant") &&
            bench.Add(0, SecondSource, "Material.Constant") &&
            bench.Add(0, ThirdSource, "Material.Constant") && bench.Add(0, SumNode, SumType) &&
            bench.Wire(0, FirstSource, "Result", EditedNode, "Input0") &&
            bench.Wire(0, SecondSource, "Result", EditedNode, "Input1") &&
            bench.Wire(0, ThirdSource, "Result", EditedNode, "Input2") &&
            bench.Wire(0, EditedNode, "Output0", SumNode, "A") &&
            bench.Wire(0, EditedNode, "Output1", SumNode, "B") && bench.Open());

    // 대응 (0→0)이 사라지고 (1→1)·(2→0)이 입력 한 칸씩 당겨진다.
    REQUIRE(bench.Delete(EditedNode, "Input0", PinDirection::Input));
    CHECK(bench.CountOf(EditedNode, "convertInputs", inputs) == 2u);
    CHECK(bench.CountOf(EditedNode, "convertOutputs", outputs) == 2u);
    CHECK(bench.CountOf(EditedNode, "convertMappings", mappings) == 2u);
    CHECK(bench.HasMapping(EditedNode, 0, 0, 1));
    CHECK(bench.HasMapping(EditedNode, 1, 1, 0));
    CHECK(bench.HasWire(SecondSource, "Result", EditedNode, "Input0"));
    CHECK(bench.HasWire(ThirdSource, "Result", EditedNode, "Input1"));
    CHECK(bench.document.graphs[0].edges.Size() == 4u);

    REQUIRE(bench.Delete(EditedNode, "Output0", PinDirection::Output));
    CHECK(bench.CountOf(EditedNode, "convertOutputs", outputs) == 1u);
    CHECK(bench.CountOf(EditedNode, "convertMappings", mappings) == 1u);
    CHECK(bench.HasMapping(EditedNode, 0, 0, 0));
    CHECK(bench.HasWire(EditedNode, "Output0", SumNode, "B"));
    CHECK(bench.document.graphs[0].edges.Size() == 3u);
    CHECK(!bench.HasRetainedPins(EditedNode));
    CHECK(!bench.HasRetainedPins(SumNode));

    // 나머지 속성은 그대로다.
    auto reader = bench.Read(EditedNode);
    REQUIRE(reader);
    CHECK(reader.Value().ReadText("nodeName").Value() == "Swizzle");

    // UE처럼 마지막 핀까지 지울 수 있다.
    CHECK(bench.Delete(EditedNode, "Output0", PinDirection::Output));
    CHECK(!bench.Delete(EditedNode, "Output0", PinDirection::Output));
}

} // namespace material_pin_commands_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
