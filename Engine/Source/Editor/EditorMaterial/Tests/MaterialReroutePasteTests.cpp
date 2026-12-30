#include "../Private/Functions/MaterialFunctionPinRename.h"
#include "../Private/GraphTools/MaterialReroutes.h"
#include "../Private/Parameters/MaterialNodeTitleColors.h"
#include "../Private/Reroutes/MaterialRerouteEntries.h"
#include "MaterialGraphToolsTestBench.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <CoreTypeBindings/CoreValueTypes.generated.h>
#include <CoreTypeBindings/CoreValueTypes.h>
#include <EditorBackend/GraphEditing/GraphNodeDescriptionEdit.h>
#include <EditorBackend/GraphEditing/GraphNodePropertyEdit.h>
#include <MaterialSchema/MaterialNodeCatalog.h>
#include <MaterialSchema/MaterialNodeDefinition.h>
#include <MaterialSchema/MaterialReroute.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphIdSource.h>
#include <NodeGraph/GraphMenu.h>
#include <NodeGraphTools/GraphActions.h>
#include <NodeGraphTools/GraphPaste.h>
#include <TestSupport/Test.h>

// 이름 있는 재경유의 이름·색·목록 시험이다(Docs/Design/MaterialEditor 13.6절 MED79–MED82): 붙인
// 선언과 사용, 함수 핀의 이름과 id, 이름을 고칠 때의 겹침, 제목색, 사용 노드를 만드는 항목.
#if ROCKS_WITH_EDITOR_DATA

namespace material_reroute_paste_tests_file {

using namespace material_graph_tools_test;
using editor::GraphNodeDescriptionEdit;
using editor::GraphNodePropertyChange;
using editor::GraphNodePropertyEdit;
using editor::MaterialNodeTitleColors;
using editor::MaterialRerouteEntries;
using rocks::material::MaterialRerouteDeclaration;

namespace {

constexpr StringView FunctionInputType = "Material.FunctionInput";
constexpr StringView FunctionOutputType = "Material.FunctionOutput";
constexpr LinearColor RerouteRed{1.0f, 0.0f, 0.0f, 1.0f};
constexpr LinearColor RerouteBlue{0.0f, 0.25f, 1.0f, 1.0f};
constexpr LinearColor LostColor{0.0f, 0.0f, 0.0f, 1.0f};
constexpr Guid Glow = ToolNode(1);
constexpr Guid GlowUsage = ToolNode(2);
constexpr Guid Mask = ToolNode(3);
constexpr Guid InnerUsage = ToolNode(4);
constexpr Guid LostUsage = ToolNode(5);
constexpr Guid UsageOfUsage = ToolNode(6);
constexpr Guid OldPinId{0x5250, 1};

struct RerouteEditBench : GraphToolsBench {
    RerouteEditBench() noexcept
        : result(nodes.env.allocator), edits(nodes.env.allocator),
          descriptions(nodes.env.allocator) {
    }

    const TypeSchema& Schema(StringView type) noexcept {
        return nodes.catalog.Catalog().Find(nodes.Intern(type))->propertiesSchema();
    }

    // 선언의 Record다(실패하면 비었다).
    Array<uint8> Declared(StringView name, LinearColor color) noexcept {
        Allocator& allocator = nodes.env.allocator;
        const TypeSchema& colorSchema = GeneratedType<LinearColor>::Schema();
        NodePropertyWriter channels(allocator, colorSchema);
        NodePropertyWriter writer(allocator, Schema(DeclarationType));
        const bool isWritten = channels.WriteFloat("r", color.r) &&
                               channels.WriteFloat("g", color.g) &&
                               channels.WriteFloat("b", color.b) &&
                               channels.WriteFloat("a", color.a) && writer.WriteText("name", name);
        auto record = channels.Finish();
        const bool isStored =
            isWritten && record &&
            writer.WriteRecord("nodeColor", colorSchema, record.Value().View()).IsOk();
        auto bytes = writer.Finish();
        CHECK(isStored && bytes);
        return bytes ? Move(bytes.Value()) : Array<uint8>(allocator);
    }

    bool AddDeclaration(usize graph, Guid id, StringView name, LinearColor color) noexcept {
        return Add(graph, id, nodes.Intern(DeclarationType), Declared(name, color).View());
    }

    // selected를 복사해 주 그래프에 붙인다. 붙인 노드는 result에 남는다.
    bool Paste(Span<const Guid> selected) noexcept {
        return PasteWith(nodes.ids, selected);
    }

    bool PasteWith(GraphIdSource& ids, Span<const Guid> selected) noexcept {
        Allocator& allocator = nodes.env.allocator;
        GraphFragment fragment(allocator);
        const NodeTypeRegistry& registry = nodes.catalog.Registry();
        if (!CopyGraphFragment(document, &layout, registry, NodeAssetsGraph, selected, {}, Guid{},
                               fragment)) {
            return false;
        }

        GraphPasteOptions options;
        options.graph = NodeAssetsGraph;
        return BuildPasteCommands(fragment, document, registry, options, ids, result) &&
               result.diagnostics.items.IsEmpty() &&
               model->Execute(result.commands, Text(Invariant("Paste"))).IsSuccess();
    }

    Guid Pasted(Guid from) const noexcept {
        for (const GraphIdMapping& mapping : result.nodes) {
            if (mapping.from == from) {
                return mapping.to;
            }
        }

        return {};
    }

    // 지금 문서의 node 선언이다(없으면 빈 이름).
    MaterialRerouteDeclaration DeclarationOf(Guid node) noexcept {
        Allocator& allocator = nodes.env.allocator;
        Array<MaterialRerouteDeclaration> found(allocator);
        auto read = model->Read();
        CHECK(read && CollectMaterialReroutes(read.Value().View(), allocator, found));
        for (MaterialRerouteDeclaration& declaration : found) {
            if (declaration.node == node) {
                return Move(declaration);
            }
        }

        return MaterialRerouteDeclaration(allocator);
    }

    Guid TargetOf(Guid usage) noexcept {
        const GraphNode* node = Find(usage);
        const auto target = node != nullptr
                                ? editor::ReadRerouteDeclaration(*node, nodes.env.allocator)
                                : Result<Guid>::Failure(ErrorCode::NotFound);
        CHECK(target);
        return target ? target.Value() : Guid{};
    }

    bool AddFunctionPin(Guid id, StringView type, StringView field, StringView name,
                        int32 priority) noexcept {
        NodePropertyWriter writer(nodes.env.allocator, Schema(type));
        const bool isWritten = writer.WriteText(field, name) && writer.WriteGuid("id", OldPinId) &&
                               writer.WriteInteger("sortPriority", priority);
        auto bytes = writer.Finish();
        return isWritten && bytes && Add(0, id, nodes.Intern(type), bytes.Value().View());
    }

    struct FunctionPin {
        Guid id{};
        int64 priority = -1;
        bool nameMatches = false;
    };

    FunctionPin LookPin(Guid node, StringView type, StringView field, StringView name) noexcept {
        FunctionPin seen;
        auto reader = NodePropertyReader::Open(nodes.env.allocator, Stored(node), Schema(type));
        CHECK(reader);
        if (!reader) {
            return seen;
        }

        const auto id = reader.Value().ReadGuid("id", Guid{});
        const auto priority = reader.Value().ReadInteger("sortPriority", -1);
        const auto text = reader.Value().ReadText(field);
        CHECK(id && priority && text);
        if (id && priority && text) {
            seen = {id.Value(), priority.Value(), text.Value() == name};
        }

        return seen;
    }

    // node의 선언을 name으로 고치는 편집을 더한다.
    bool AskName(Guid node, StringView name) noexcept {
        GraphNodePropertyEdit edit(nodes.env.allocator);
        edit.place = {NodeAssetsGraph, node};
        edit.properties = Declared(name, RerouteRed);
        return edits.TryPushBack(Move(edit)).IsOk();
    }

    bool KeepUnique() noexcept {
        auto read = model->Read();
        if (!read) {
            return false;
        }

        GraphCommandList before(nodes.env.allocator);
        GraphCommandList after(nodes.env.allocator);
        GraphNodePropertyChange change{.view = read.Value().View(),
                                       .nodes = edits,
                                       .descriptions = descriptions,
                                       .before = before,
                                       .after = after};
        return editor::KeepRerouteNamesUnique(nodes.env.allocator, change).IsOk() &&
               editor::KeepFunctionPinNamesUnique(nodes.env.allocator, nodes.catalog.Catalog(),
                                                  change)
                   .IsOk();
    }

    // type(함수 입력이나 출력) node의 이름을 name으로 고치는 편집을 더한다.
    bool AskPinName(Guid node, StringView type, StringView field, StringView name) noexcept {
        NodePropertyWriter writer(nodes.env.allocator, Schema(type));
        GraphNodePropertyEdit edit(nodes.env.allocator);
        edit.place = {NodeAssetsGraph, node};
        auto bytes = writer.WriteText(field, name) && writer.WriteGuid("id", OldPinId)
                         ? writer.Finish()
                         : Result<Array<uint8>>::Failure(ErrorCode::InvalidArgument);
        if (!bytes) {
            return false;
        }

        edit.properties = Move(bytes.Value());
        return edits.TryPushBack(Move(edit)).IsOk();
    }

    // 고친 뒤의 이름이 name이고 핀 id는 그대로인지다.
    bool AskedPinIs(usize index, StringView type, StringView field, StringView name) noexcept {
        auto reader = NodePropertyReader::Open(nodes.env.allocator, edits[index].properties.View(),
                                               Schema(type));
        if (!reader) {
            return false;
        }

        const auto text = reader.Value().ReadText(field);
        const auto id = reader.Value().ReadGuid("id", Guid{});
        return text && text.Value() == name && id && id.Value() == OldPinId;
    }

    // 편집이 쓸 이름이 name인지다.
    bool AskedNameIs(usize index, StringView name) noexcept {
        auto reader = NodePropertyReader::Open(nodes.env.allocator, edits[index].properties.View(),
                                               Schema(DeclarationType));
        auto text =
            reader ? reader.Value().ReadText("name") : Result<StringView>::Failure(reader.Error());
        return text && text.Value() == name;
    }

    // 앞 붙여넣기의 결과를 버린다.
    void ForgetPaste() noexcept {
        result = GraphPasteResult(nodes.env.allocator);
    }

    GraphPasteResult result;
    Array<GraphNodePropertyEdit> edits;
    Array<GraphNodeDescriptionEdit> descriptions;
};

// budget개까지만 id를 준다(무작위 원천의 고장).
class LimitedIdSource final : public GraphIdSource {
public:
    LimitedIdSource(GraphIdSource& ids, usize budget) noexcept : ids_(ids), budget_(budget) {
    }

    Result<Guid> Next() noexcept override {
        if (budget_ == 0) {
            return Result<Guid>::Failure(ErrorCode::Unsupported);
        }

        --budget_;
        return ids_.Next();
    }

private:
    GraphIdSource& ids_;
    usize budget_ = 0;
};

constexpr usize MaxPasteIds = 16;

} // namespace

// 선언과 사용을 함께 붙이면 붙인 사용은 붙인 선언을 가리키고, 선언은 새 이름과 옛 색을 갖는다.
// 사용만 붙이면 문서의 선언 그대로다.
TEST(MaterialReroutePaste_FollowsPastedDeclaration) {
    RerouteEditBench bench;
    REQUIRE(bench.ok);
    REQUIRE(bench.AddDeclaration(0, Glow, "Glow", RerouteBlue) &&
            bench.AddUsage(0, GlowUsage, Glow) && bench.Open());
    const Guid both[] = {Glow, GlowUsage};
    REQUIRE(bench.Paste(both));
    const Guid declaration = bench.Pasted(Glow);
    CHECK(bench.TargetOf(bench.Pasted(GlowUsage)) == declaration);
    CHECK(bench.TargetOf(GlowUsage) == Glow);
    const MaterialRerouteDeclaration pasted = bench.DeclarationOf(declaration);
    CHECK(pasted.name.View() == "Glow_1" && pasted.color == RerouteBlue);
    CHECK(bench.DeclarationOf(Glow).name.View() == "Glow");

    const Guid usage[] = {GlowUsage};
    REQUIRE(bench.Paste(usage));
    CHECK(bench.TargetOf(bench.Pasted(GlowUsage)) == Glow);
    REQUIRE(bench.Paste(both));
    CHECK(bench.DeclarationOf(bench.Pasted(Glow)).name.View() == "Glow_2");
}

// 함께 붙인 선언끼리도 겹치지 않는다. 이름이 빈 선언은 기본 이름을 받는다.
TEST(MaterialReroutePaste_NamesInsideOnePaste) {
    RerouteEditBench bench;
    REQUIRE(bench.ok);
    REQUIRE(bench.AddDeclaration(0, Glow, "Glow", RerouteRed) &&
            bench.AddDeclaration(0, Mask, "GLOW", RerouteRed) &&
            bench.AddDeclaration(0, ToolNode(7), "", RerouteRed) && bench.Open());
    const Guid selected[] = {Glow, Mask, ToolNode(7)};
    REQUIRE(bench.Paste(selected));
    const MaterialRerouteDeclaration first = bench.DeclarationOf(bench.Pasted(Glow));
    const MaterialRerouteDeclaration second = bench.DeclarationOf(bench.Pasted(Mask));
    CHECK(first.name.View() == "Glow_1" && second.name.View() == "GLOW_2");
    CHECK(bench.DeclarationOf(bench.Pasted(ToolNode(7))).name.View() == "Name");
}

// 함수의 입력과 출력은 새 id와 겹치지 않는 이름을 받고 나머지 값은 그대로다. 입력과 출력의 이름은
// 서로 견주지 않는다.
TEST(MaterialReroutePaste_FunctionPins) {
    RerouteEditBench bench;
    REQUIRE(bench.ok);
    bench.document.domain = bench.nodes.Intern(rocks::material::MaterialFunctionDomainName);
    const Guid input = ToolNode(8);
    const Guid output = ToolNode(9);
    REQUIRE(bench.AddFunctionPin(input, FunctionInputType, "inputName", "Color", 3) &&
            bench.AddFunctionPin(output, FunctionOutputType, "outputName", "Color", 4) &&
            bench.Open());
    const Guid selected[] = {input, output};
    REQUIRE(bench.Paste(selected));
    const auto pastedInput =
        bench.LookPin(bench.Pasted(input), FunctionInputType, "inputName", "Color_1");
    const auto pastedOutput =
        bench.LookPin(bench.Pasted(output), FunctionOutputType, "outputName", "Color_1");
    CHECK(pastedInput.nameMatches && pastedInput.priority == 3);
    CHECK(pastedOutput.nameMatches && pastedOutput.priority == 4);
    CHECK(pastedInput.id != OldPinId && pastedInput.id != Guid{});
    CHECK(pastedOutput.id != OldPinId && pastedOutput.id != pastedInput.id);
    CHECK(bench.LookPin(input, FunctionInputType, "inputName", "Color").id == OldPinId);
}

// 새 id를 받지 못하면 붙여넣기 전체가 실패한다. 옛 id의 함수 핀이 남는 일은 없다.
TEST(MaterialReroutePaste_FailsWithoutIds) {
    RerouteEditBench bench;
    REQUIRE(bench.ok);
    bench.document.domain = bench.nodes.Intern(rocks::material::MaterialFunctionDomainName);
    const Guid input = ToolNode(8);
    REQUIRE(bench.AddFunctionPin(input, FunctionInputType, "inputName", "Color", 3) &&
            bench.Open());
    const usize before = bench.document.graphs[0].nodes.Size();
    const Guid selected[] = {input};
    usize budget = 0;
    for (; budget < MaxPasteIds; ++budget) {
        bench.ForgetPaste();
        LimitedIdSource ids(bench.nodes.ids, budget);
        if (bench.PasteWith(ids, selected)) {
            break;
        }

        CHECK(bench.document.graphs[0].nodes.Size() == before);
    }

    // 노드의 id와 핀의 id로 둘이 든다.
    CHECK(budget >= 2 && budget < MaxPasteIds);
    CHECK(bench.LookPin(bench.Pasted(input), FunctionInputType, "inputName", "Color_1").id !=
          OldPinId);
}

// 다른 선언의 이름으로 바꾸면 겹치지 않게 된다. 함께 고치는 선언끼리도 겹치지 않고, 이름을 고치지
// 않은 편집은 그대로다.
TEST(MaterialReroutes_RenameStaysUnique) {
    RerouteEditBench bench;
    REQUIRE(bench.ok);
    REQUIRE(bench.AddDeclaration(0, Glow, "Glow", RerouteRed) &&
            bench.AddDeclaration(0, Mask, "Mask", RerouteRed) &&
            bench.AddDeclaration(0, ToolNode(7), "Glow", RerouteRed) && bench.Open());
    REQUIRE(bench.AskName(Mask, "glow") && bench.KeepUnique());
    CHECK(bench.AskedNameIs(0, "glow_1"));

    bench.edits.Clear();
    REQUIRE(bench.AskName(Glow, "Shared") && bench.AskName(Mask, "Shared") && bench.KeepUnique());
    CHECK(bench.AskedNameIs(0, "Shared") && bench.AskedNameIs(1, "Shared_1"));

    // 옛 문서의 겹친 이름은 이름을 고칠 때까지 남는다.
    bench.edits.Clear();
    REQUIRE(bench.AskName(ToolNode(7), "Glow") && bench.AskName(Mask, "") && bench.KeepUnique());
    CHECK(bench.AskedNameIs(0, "Glow") && bench.AskedNameIs(1, "Name"));
}

// 선언과 사용은 선언의 색이다(접은 그래프 안까지). 선언을 잃었거나 선언이 아닌 노드를 가리키는
// 사용은 검정이다.
TEST(MaterialNodeTitleColors_Reroutes) {
    RerouteEditBench bench;
    REQUIRE(bench.ok);
    REQUIRE(bench.AddCollapsed(InnerGraph, ToolNode(20), ToolNode(21), ToolNode(22)) &&
            bench.AddDeclaration(0, Glow, "Glow", RerouteBlue) &&
            bench.AddUsage(0, GlowUsage, Glow) && bench.AddUsage(1, InnerUsage, Glow) &&
            bench.AddUsage(0, LostUsage, Mask) && bench.AddUsage(0, UsageOfUsage, GlowUsage) &&
            bench.Open());
    MaterialNodeTitleColors colors(bench.nodes.env.allocator);
    auto read = bench.model->Read();
    REQUIRE(read);
    const auto updated = colors.Update(read.Value().View(), bench.nodes.catalog.Catalog());
    REQUIRE(updated);
    CHECK(updated.Value());
    for (const Guid node : {Glow, GlowUsage, InnerUsage}) {
        const Optional<LinearColor> color = colors.Find(node);
        REQUIRE(color.HasValue());
        CHECK(*color == RerouteBlue);
    }

    for (const Guid node : {LostUsage, UsageOfUsage}) {
        const Optional<LinearColor> color = colors.Find(node);
        REQUIRE(color.HasValue());
        CHECK(*color == LostColor);
    }
}

// 항목은 모든 그래프의 선언마다 하나이고, 새 사용 노드는 그 선언을 가리킨다.
TEST(MaterialRerouteEntries_MakesUsages) {
    RerouteEditBench bench;
    REQUIRE(bench.ok);
    REQUIRE(bench.AddCollapsed(InnerGraph, ToolNode(20), ToolNode(21), ToolNode(22)) &&
            bench.AddDeclaration(0, Glow, "Glow", RerouteBlue) &&
            bench.AddDeclaration(1, Mask, "Mask", RerouteRed) && bench.Open());
    Allocator& allocator = bench.nodes.env.allocator;
    MaterialRerouteEntries reroutes(allocator);
    MaterialRerouteEntries same(allocator);
    {
        auto read = bench.model->Read();
        REQUIRE(read);
        REQUIRE(reroutes.Collect(read.Value().View()) && same.Collect(read.Value().View()));
    }

    CHECK(reroutes.IsSame(same) && !reroutes.IsSame(MaterialRerouteEntries(allocator)));
    CHECK(reroutes.Find(Mask) != nullptr && reroutes.Find(Mask)->graph == InnerGraph);
    CHECK(reroutes.Find(GlowUsage) == nullptr);
    Array<GraphActionEntry> entries(allocator);
    REQUIRE(reroutes.AppendTo("Named Reroutes", entries));
    REQUIRE(entries.Size() == 2);
    // 접은 그래프의 id가 앞이라 Mask가 먼저다. 메뉴는 이름으로 다시 정렬한다.
    CHECK(entries[0].displayName == "Mask" && entries[0].hostItem == Mask);
    const GraphActionEntry& glow = entries[1];
    CHECK(glow.displayName == "Glow" && glow.category == "Named Reroutes");
    CHECK(glow.tooltip == "Add a usage of Glow here" && glow.hostItem == Glow);

    // 노드 메뉴와 끌어 놓기가 같은 처리기로 Record를 만든다.
    const RegisteredNodeType* usage =
        bench.nodes.catalog.Registry().FindNodeType(bench.document.domain, entries[0].nodeType);
    const RegisteredNodeType* sum = bench.nodes.catalog.Registry().FindNodeType(
        bench.document.domain, bench.nodes.Intern(SumType));
    REQUIRE(usage != nullptr && sum != nullptr);
    Array<uint8> properties(allocator);
    const auto ask = [&](const RegisteredNodeType& type, Guid item) noexcept {
        auto read = bench.model->Read();
        CHECK(read);
        return editor::FillNewRerouteUsage(
            read.Value().View(), allocator, bench.nodes.catalog.Catalog(),
            GraphNodePrepareArgs{.type = type.descriptor, .hostItem = item, .checking = false},
            properties);
    };
    const auto fill = [&](const RegisteredNodeType& type, Guid item) noexcept {
        const auto filled = ask(type, item);
        CHECK(filled);
        return filled && filled.Value();
    };
    // 다른 머티리얼의 선언을 끌어 놓은 때다.
    const auto absent = ask(*usage, ToolNode(77));
    CHECK(!absent && absent.Error() == ErrorCode::NotFound);
    CHECK(!fill(*sum, Glow) && !fill(*usage, Guid{}) && properties.IsEmpty());
    REQUIRE(fill(*usage, Mask));
    GraphNode node(allocator);
    REQUIRE(node.properties.bytes.TryAppend(properties.View()));
    const auto target = editor::ReadRerouteDeclaration(node, allocator);
    CHECK(target && target.Value() == Mask);
}

// 함수 입력과 출력의 이름은 저마다 겹치지 않게 된다(15.6절 5): 대소문자만 다른 것도 겹친 것이고,
// 입력과 출력은 서로 견주지 않는다. 이름을 고치지 않은 편집은 겹쳐 있어도 그대로다.
TEST(MaterialFunctionPins_RenameKeepsNamesUnique) {
    constexpr Guid First = ToolNode(40);
    constexpr Guid Second = ToolNode(41);
    constexpr Guid Third = ToolNode(42);
    constexpr Guid Output = ToolNode(43);
    constexpr StringView InputField = "inputName";
    constexpr StringView OutputField = "outputName";
    RerouteEditBench bench;
    REQUIRE(bench.ok);
    REQUIRE(bench.AddFunctionPin(First, FunctionInputType, InputField, "Color", 0) &&
            bench.AddFunctionPin(Second, FunctionInputType, InputField, "Mask", 1) &&
            bench.AddFunctionPin(Third, FunctionInputType, InputField, "Mask", 2) &&
            bench.AddFunctionPin(Output, FunctionOutputType, OutputField, "Result", 0) &&
            bench.Open());
    // 겹치는 이름, 함께 고친 같은 이름, 입력과 같은 이름의 출력이다.
    REQUIRE(bench.AskPinName(Second, FunctionInputType, InputField, "Color") &&
            bench.AskPinName(Third, FunctionInputType, InputField, "color") &&
            bench.AskPinName(Output, FunctionOutputType, OutputField, "Color") &&
            bench.KeepUnique());
    CHECK(bench.AskedPinIs(0, FunctionInputType, InputField, "Color_1"));
    CHECK(bench.AskedPinIs(1, FunctionInputType, InputField, "color_2"));
    CHECK(bench.AskedPinIs(2, FunctionOutputType, OutputField, "Color"));

    // 빈 이름은 처음 이름이고, 고치지 않은 이름은 그대로다.
    bench.edits.Clear();
    REQUIRE(bench.AskPinName(First, FunctionInputType, InputField, "") &&
            bench.AskPinName(Second, FunctionInputType, InputField, "Mask") && bench.KeepUnique());
    CHECK(bench.AskedPinIs(0, FunctionInputType, InputField, "In"));
    CHECK(bench.AskedPinIs(1, FunctionInputType, InputField, "Mask"));
}

} // namespace material_reroute_paste_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
