#include "GraphToolsTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Math/MathUtility.h>
#include <NodeGraph/GraphConnectCheck.h>
#include <NodeGraph/GraphValidation.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodePropertyWriter.h>
#include <NodeGraphTools/GraphActionSearch.h>
#include <NodeGraphTools/GraphActions.h>

// 노드 생성 메뉴 시험이다(Docs/Design/NodeGraph 11.4절 NG5e 세부 GD-V45–GD-V48): 항목
// 모으기(도메인· 이름 빈 종류·경계 종류·문서당 하나·재경유·끈 핀 거르기·동적 핀·schema 항목), 정렬,
// UE 검색 점수, 명령 만들기(격자 맞춤·입력 핀 밀기 경계·자동 잇기·사이 끼우기·끈 핀 둘·이을 핀
// 없음·도메인 항목·오류).
using namespace rocks;
namespace rocks::nodegraph_tools_test::graph_actions_tests_file {

using namespace rocks::nodegraph_tools_test;

constexpr uint32 MacroAction = 7;
constexpr uint64 ActionSeed = 0x4d454e55ull;
constexpr Guid ActionAsset{0x4d454e55, 1};

constexpr Guid MainGraph = Id(1);
constexpr Guid ConstantA = Id(10);
constexpr Guid ConstantB = Id(11);
constexpr Guid AddNode = Id(12);
constexpr Guid SequenceNode = Id(13);
constexpr Guid OutputNode = Id(14);
constexpr Guid SecondSequence = Id(15);
constexpr Guid PackNode = Id(16);
constexpr Guid LengthNode = Id(17);

// NodeGraphTools 로그 문구다(GraphActions.cpp).
constexpr StringView ProbeWarningTemplate =
    "The node menu could not check {Count} node type(s) against the dragged pin (first '{Name}', "
    "{Error}); they are left out of the menu";
constexpr StringView UnwiredInfoTemplate = "The new node '{Name}' is added without a wire to "
                                           "dragged pin {Index}: no pin on it accepts the "
                                           "connection";

// "Menu" 도메인 schema다(도메인 항목 하나 — 끈 핀이 없을 때만).
class MenuSchema final : public GraphSchema {
public:
    Name Domain() const noexcept override {
        return domain;
    }

    const PinTypeTable& PinTypes() const noexcept override {
        return table;
    }

    Result<void> CollectMenuActions(const GraphMenuQuery& query,
                                    GraphMenuSink& sink) const noexcept override {
        if (failCollect) {
            return Result<void>::Failure(ErrorCode::Busy);
        }

        if (addEmptyName) {
            return sink.Add(GraphMenuAction{});
        }

        if (!query.fromPins.IsEmpty()) {
            return Result<void>::Success();
        }

        GraphMenuAction macro;
        macro.displayName = "Macro Pair";
        macro.category = "Macros";
        macro.grouping = 1;
        macro.action = MacroAction;
        return sink.Add(macro);
    }

    Result<void> BuildMenuActionCommands(const GraphMenuQuery& query, uint32 action,
                                         GraphIdSource& ids,
                                         GraphCommandList& out) const noexcept override {
        if (action != MacroAction) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        auto first = ids.Next();
        if (!first) {
            return Result<void>::Failure(first.Error());
        }

        auto second = ids.Next();
        if (!second) {
            return Result<void>::Failure(second.Error());
        }

        GraphNode constant(*allocator);
        constant.id = first.Value();
        constant.type = constantType;
        constant.typeSchemaVersion = 1;
        GraphNode add(*allocator);
        add.id = second.Value();
        add.type = addType;
        add.typeSchemaVersion = 1;
        NodeLayout layout(*allocator);
        layout.position = query.position;
        if (auto added = out.AddNode(query.graph, constant, layout); !added) {
            return added;
        }

        return out.AddNode(query.graph, add, layout);
    }

    StringView ConnectReasonMessage(uint32 reasonCode) const noexcept override {
        return reasonCode == 1 ? StringView("Flow pins only connect to flow pins") : StringView();
    }

    // 새 노드 속성(NodeGraph 개정 40): pointProperties면 Point 종류에 InstancedPoint Record(x는
    // 문서 노드 7·시험 노드 3, label "new")를 쓰고, wrongRecord면 다른 schema(InstancedScale)
    // Record를 쓴다. 꺼져 있으면 기본 구현(속성 있음 → Unsupported)이다. 부른 수와 마지막 ids를
    // 남긴다.
    Result<void> WriteNewNodeProperties(const GraphReadView& view, const NodeTypeDescriptor& type,
                                        GraphIdSource* ids, Allocator& scratch,
                                        Array<uint8>& out) const noexcept override {
        ++propertyCalls;
        lastIdsNull = ids == nullptr;
        if (!pointProperties || type.type != pointType) {
            return GraphSchema::WriteNewNodeProperties(view, type, ids, scratch, out);
        }

        const TypeSchema& schema = wrongRecord ? GeneratedType<InstancedScale>::Schema()
                                               : GeneratedType<InstancedPoint>::Schema();
        NodePropertyWriter writer(scratch, schema);
        if (!wrongRecord) {
            if (auto x = writer.WriteInteger("x", ids != nullptr ? 7 : 3); !x) {
                return x;
            }

            if (auto label = writer.WriteText("label", "new"); !label) {
                return label;
            }
        }

        auto bytes = writer.Finish();
        if (!bytes) {
            return Result<void>::Failure(bytes.Error());
        }

        out = Move(bytes.Value());
        return Result<void>::Success();
    }

    // 부른 수와 끈 핀의 타입을 남긴다. pointProperties면 Point의 x에 그 타입 번호를 더해 쓴다.
    Result<void> FitNewNodeToPin(const NodeTypeDescriptor& type, const PinDescriptor& from,
                                 Allocator& scratch,
                                 Array<uint8>& properties) const noexcept override {
        ++fitCalls;
        fitType = from.type;
        if (!pointProperties || type.type != pointType || wrongRecord) {
            return Result<void>::Success();
        }

        const TypeSchema& schema = GeneratedType<InstancedPoint>::Schema();
        auto reader = NodePropertyReader::Open(scratch, properties.View(), schema);
        if (!reader) {
            return Result<void>::Failure(reader.Error());
        }

        const auto x = reader.Value().ReadInteger("x", 0);
        const StringView changed[] = {"x"};
        NodePropertyWriter writer(scratch, schema);
        if (!x || !writer.CopyFieldsExcept(reader.Value(), changed) ||
            !writer.WriteInteger("x", x.Value() + 100)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        auto bytes = writer.Finish();
        if (!bytes) {
            return Result<void>::Failure(bytes.Error());
        }

        properties = Move(bytes.Value());
        return Result<void>::Success();
    }

    // replaceFlowOutputs: 이미 이은 흐름 출력은 출력 쪽을 바꾼다(K2 exec식 — 끈 출력 핀 끼우기
    // 시험). makeAll: 찬 입력 핀에도 바꾸기 없는 잇기를 낸다(간선 수 한도에 걸린다).
    // convertVectors: Vector 출력을 Float 입력에 Add 변환 노드로 잇는다.
    ConnectVerdict CanConnect(const GraphReadView& view,
                              const ConnectQuery& query) const noexcept override {
        if (makeAll) {
            ConnectVerdict verdict;
            verdict.action = ConnectAction::Make;
            return verdict;
        }

        if (convertVectors && query.fromPin != nullptr && query.toPin != nullptr &&
            query.fromPin->type == TestVectorType && query.toPin->type == TestFloatType) {
            ConnectVerdict verdict;
            verdict.action = ConnectAction::MakeWithConversion;
            verdict.conversionNodeType = addType;
            return verdict;
        }

        ConnectVerdict verdict = GraphSchema::CanConnect(view, query);
        if (replaceFlowOutputs && verdict.action == ConnectAction::Make &&
            query.fromPin != nullptr && query.fromPin->kind == PinKind::Flow &&
            query.fromEdgeCount > 0) {
            verdict.action = ConnectAction::MakeReplacingOutput;
        }

        return verdict;
    }

    Allocator* allocator = nullptr;
    Name domain;
    Name constantType;
    Name addType;
    Name pointType;
    bool pointProperties = false;
    bool wrongRecord = false;
    mutable uint32 propertyCalls = 0;
    mutable uint32 fitCalls = 0;
    mutable PinTypeId fitType = UnresolvedPinType;
    mutable bool lastIdsNull = false;
    bool failCollect = false;
    bool addEmptyName = false;
    bool replaceFlowOutputs = false;
    bool makeAll = false;
    bool convertVectors = false;
    PinTypeTable table{Span<const PinTypeInfo>(TestPinTypeInfos, TestPinTypeCount)};
};

// 동적 핀 X(Float 입력)만 있는 종류다(정적 핀이 없어 동적 핀으로만 맞는다).
Result<void> MenuDynamicPins(const DynamicPinsInput& input, PinList& out) noexcept {
    auto key = input.names.TryIntern("X");
    if (!key) {
        return Result<void>::Failure(key.Error());
    }

    return out.Add(InputPin(key.Value(), TestFloatType, "X"));
}

// 핀 목록을 내지 못하는 동적 핀 함수다(시험 노드 판정 실패 — 오류는 menuBrokenError).
ErrorCode menuBrokenError = ErrorCode::IoError;

Result<void> MenuBrokenPins(const DynamicPinsInput& input, PinList& out) noexcept {
    (void)input;
    (void)out;
    return Result<void>::Failure(menuBrokenError);
}

// 시험 동안 Manual LogSystem에 붙여 레벨·템플릿으로 센다(조용한 대체 금지 — 원인 로그 확인).
class ToolsLogCapture final : public RuntimeLogSink {
public:
    static constexpr uint32 MaxRecords = 32;
    static constexpr usize TextBytes = 256;

    Result<void> Write(const LogEvent& event) noexcept override {
        if (count < MaxRecords) {
            levels[count] = event.level;
            const usize bytes = math::Min(event.messageTemplate.ByteCount(), TextBytes - 1);
            for (usize index = 0; index < bytes; ++index) {
                templates[count][index] = event.messageTemplate.Data()[index];
            }

            templates[count][bytes] = 0;
            ++count;
        }

        return Result<void>::Success();
    }

    LogLevel levels[MaxRecords]{};
    char templates[MaxRecords][TextBytes]{};
    uint32 count = 0;
};

struct ToolsLogs {
    ToolsLogs() noexcept : logs(allocator, MakeConfig()) {
        {
            LogSystem reset(allocator, LogSystemConfig::ForTool());
            (void)reset.Start();
            LogInstallScope drained(reset);
        }

        ready = logs.Start() && logs.AddSink(capture);
    }

    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    uint32 Count(LogLevel level, StringView text) noexcept {
        (void)logs.Pump();
        uint32 matches = 0;
        for (uint32 index = 0; index < capture.count; ++index) {
            if (capture.levels[index] == level && StringView(capture.templates[index]) == text) {
                ++matches;
            }
        }

        return matches;
    }

    SystemAllocator allocator;
    ToolsLogCapture capture;
    LogSystem logs;
    bool ready = false;
};

// 실패하는 id 발급기다.
class FailingIds final : public GraphIdSource {
public:
    Result<Guid> Next() noexcept override {
        return Result<Guid>::Failure(ErrorCode::IoError);
    }
};

struct MenuEnv {
    MenuEnv() noexcept {
        ready = env.ready && Setup();
    }

    Name Intern(StringView text) noexcept {
        return env.Intern(text);
    }

    bool Setup() noexcept {
        schema.allocator = &env.allocator;
        schema.domain = Intern("Menu");
        constant = Intern("Menu.Constant");
        add = Intern("Menu.Add");
        multiply = Intern("Menu.Multiply");
        length = Intern("Menu.VectorLength");
        output = Intern("Menu.Output");
        hidden = Intern("Menu.Hidden");
        sequence = Intern("Menu.Sequence");
        dynamic = Intern("Menu.Dynamic");
        pinA = Intern("A");
        pinB = Intern("B");
        pinResult = Intern("Result");
        pinValue = Intern("Value");
        pinV = Intern("V");
        pinLength = Intern("Length");
        pinColor = Intern("Color");
        pinIn = Intern("In");
        pinThen = Intern("Then");
        pinX = Intern("X");
        schema.constantType = constant;
        schema.addType = add;
        if (env.internFailed || !env.registry.RegisterSchema(schema, ModuleLease())) {
            return false;
        }

        const PinDescriptor constantPins[] = {OutputPin(pinValue, TestFloatType, "Value")};
        const PinDescriptor arithmeticPins[] = {InputPin(pinA, TestFloatType, "A"),
                                                InputPin(pinB, TestFloatType, "B"),
                                                OutputPin(pinResult, TestFloatType, "Result")};
        const PinDescriptor lengthPins[] = {InputPin(pinV, TestVectorType, "V"),
                                            OutputPin(pinLength, TestFloatType, "Length")};
        const PinDescriptor outputPins[] = {InputPin(pinColor, TestVectorType, "Color")};
        const PinDescriptor sequencePins[] = {
            InputPin(pinIn, TestFlowType, "In", PinKind::Flow),
            OutputPin(pinThen, TestFlowType, "Then", PinKind::Flow)};

        const auto describe = [](Name type, Span<const PinDescriptor> pins, StringView display,
                                 StringView category, StringView keywords) noexcept {
            NodeTypeDescriptor descriptor;
            descriptor.type = type;
            descriptor.staticPins = pins;
            descriptor.menu.displayName = display;
            descriptor.menu.category = category;
            descriptor.menu.keywords = keywords;
            descriptor.menu.tooltip = "Tooltip";
            return descriptor;
        };

        NodeTypeDescriptor outputType = describe(output, outputPins, "Output", "", "result final");
        outputType.capabilities = DefaultNodeCapabilities | NodeCapabilities::SinglePerDocument;
        NodeTypeDescriptor dynamicType = describe(dynamic, {}, "Dynamic Input", "Misc", "");
        dynamicType.dynamicPins = &MenuDynamicPins;
        NodeTypeDescriptor constantDescriptor =
            describe(constant, constantPins, "Constant", "Math|Constants", "scalar number");
        constantDescriptor.bodyExpanded = true;
        const NodeTypeDescriptor all[] = {
            constantDescriptor,
            describe(add, arithmeticPins, "Add", "Math|Arithmetic", "plus sum"),
            describe(multiply, arithmeticPins, "Multiply", "Math|Arithmetic", "times product"),
            describe(length, lengthPins, "Vector Length", "Math|Vector", "magnitude"),
            outputType,
            describe(hidden, constantPins, "", "Math", ""),
            describe(sequence, sequencePins, "Sequence", "Flow", "order"),
            dynamicType,
        };
        for (const NodeTypeDescriptor& descriptor : all) {
            if (!env.registry.RegisterNodeType(schema.domain, descriptor, ModuleLease())) {
                return false;
            }
        }

        return true;
    }

    // 주 그래프 문서: ConstantA(0,0)·ConstantB(0,100)·Add(300,0)·Sequence(0,300),
    // ConstantA.Value → Add.A. withOutput이면 Output 노드(문서당 하나)를 더한다.
    void Build(GraphDocument& document, GraphDocumentLayout& layout, bool withOutput) noexcept {
        document.domain = schema.domain;
        document.mainGraph = MainGraph;
        Graph main(env.allocator);
        main.id = MainGraph;
        main.role = GraphRole::Main;
        GraphLayout mainLayout(env.allocator);
        mainLayout.graph = MainGraph;
        const struct {
            Guid id;
            Name type;
            Vec2 position;
        } nodes[] = {{ConstantA, constant, {0.0f, 0.0f}},
                     {ConstantB, constant, {0.0f, 100.0f}},
                     {AddNode, add, {300.0f, 0.0f}},
                     {SequenceNode, sequence, {0.0f, 300.0f}},
                     {OutputNode, output, {600.0f, 0.0f}}};
        for (const auto& item : nodes) {
            if (item.id == OutputNode && !withOutput) {
                continue;
            }

            CHECK(main.nodes.TryPushBack(MakeNode(env, item.id, item.type)));
            NodeLayout node(env.allocator);
            node.node = item.id;
            node.position = item.position;
            CHECK(mainLayout.nodes.TryPushBack(Move(node)));
        }

        CHECK(main.edges.TryPushBack(MakeEdge(ConstantA, pinValue, AddNode, pinA)));
        CHECK(document.graphs.TryPushBack(Move(main)));
        CHECK(layout.graphs.TryPushBack(Move(mainLayout)));
        CHECK(CanonicalizeGraphDocument(document, &layout, env.names, env.allocator));
    }

    TestEnv env;
    MenuSchema schema;
    bool ready = false;
    Name constant;
    Name add;
    Name multiply;
    Name length;
    Name output;
    Name hidden;
    Name sequence;
    Name dynamic;
    Name pinA;
    Name pinB;
    Name pinResult;
    Name pinValue;
    Name pinV;
    Name pinLength;
    Name pinColor;
    Name pinIn;
    Name pinThen;
    Name pinX;
};

struct MenuDocument {
    explicit MenuDocument(MenuEnv& menu, bool withOutput = false) noexcept
        : document(menu.env.allocator), layout(menu.env.allocator),
          view(document, menu.env.registry) {
        menu.Build(document, layout, withOutput);
    }

    GraphMenuQuery Query(Vec2 position, Span<const GraphMenuPin> pins = {}) const noexcept {
        GraphMenuQuery query;
        query.view = &view;
        query.layout = &layout;
        query.graph = MainGraph;
        query.position = position;
        query.fromPins = pins;
        return query;
    }

    GraphDocument document;
    GraphDocumentLayout layout;
    GraphReadView view;
};

bool NamesAre(const Array<GraphActionEntry>& actions,
              std::initializer_list<StringView> expected) noexcept {
    if (actions.Size() != expected.size()) {
        return false;
    }

    usize index = 0;
    for (StringView name : expected) {
        if (!(actions[index].displayName == name)) {
            return false;
        }

        ++index;
    }

    return true;
}

GraphActionEntry EntryNamed(const Array<GraphActionEntry>& actions, StringView name) noexcept {
    for (const GraphActionEntry& entry : actions) {
        if (entry.displayName == name) {
            return entry;
        }
    }

    return GraphActionEntry{};
}

GraphMenuPin Pin(Guid node, Name pin, PinDirection direction) noexcept {
    return GraphMenuPin{PinRef{node, pin}, direction};
}

bool IsConnect(const GraphCommand& command, Guid fromNode, Name fromPin, Guid toNode,
               Name toPin) noexcept {
    return command.kind == GraphCommandKind::Connect && command.edge.fromNode == fromNode &&
           command.edge.fromPin == fromPin && command.edge.toNode == toNode &&
           command.edge.toPin == toPin;
}

Optional<int64> Score(StringView filter, const GraphActionEntry& entry) noexcept {
    SystemAllocator allocator;
    GraphActionTerms terms(allocator);
    GraphActionSearchText text(allocator);
    if (!terms.Parse(filter) || !text.Build(entry)) {
        return {};
    }

    return ScoreGraphAction(text, terms);
}

GraphActionEntry Entry(StringView name, StringView category, StringView keywords) noexcept {
    GraphActionEntry entry;
    entry.displayName = name;
    entry.category = category;
    entry.keywords = keywords;
    return entry;
}

} // namespace rocks::nodegraph_tools_test::graph_actions_tests_file

using namespace rocks::nodegraph_tools_test::graph_actions_tests_file;

TEST(GraphActions_ListNodeTypes) {
    MenuEnv menu;
    REQUIRE(menu.ready);
    Array<const RegisteredNodeType*> types(menu.env.allocator);
    REQUIRE(menu.env.registry.ListNodeTypes(menu.schema.domain, true, types));
    // 공통 종류 넷(재경유·입력·출력·접기) 다음 도메인 종류 여덟(등록 순서)이다.
    REQUIRE(types.Size() == 12u);
    CHECK(types[0]->descriptor.type == menu.env.registry.RerouteType());
    CHECK(types[0]->domain.IsNone());
    CHECK(types[4]->descriptor.type == menu.constant);
    CHECK(types[11]->descriptor.type == menu.dynamic);

    REQUIRE(menu.env.registry.ListNodeTypes(menu.schema.domain, false, types));
    CHECK(types.Size() == 8u);
    CHECK(types[0]->descriptor.type == menu.constant);

    REQUIRE(menu.env.registry.ListNodeTypes(Name(), true, types));
    CHECK(types.Size() == 4u);
    REQUIRE(menu.env.registry.ListNodeTypes(Name(), false, types));
    CHECK(types.IsEmpty());
}

TEST(GraphActions_CollectWithoutPins) {
    MenuEnv menu;
    REQUIRE(menu.ready);
    MenuDocument doc(menu);
    Array<GraphActionEntry> actions(menu.env.allocator);
    REQUIRE(CollectGraphActions(doc.Query({0.0f, 0.0f}), menu.env.allocator, actions));
    // grouping 1인 도메인 항목이 먼저, 그다음 분류("" < Flow < Math|Arithmetic < Math|Constants <
    // Math|Vector < Misc < Organization)와 이름 순이다. 이름 빈 종류·경계·접기 종류는 없다.
    CHECK(NamesAre(actions, {"Macro Pair", "Output", "Sequence", "Add", "Multiply", "Constant",
                             "Vector Length", "Dynamic Input", "Reroute"}));
    CHECK(actions[0].kind == GraphActionKind::Domain);
    CHECK(actions[0].domainAction == MacroAction);
    CHECK(actions[3].kind == GraphActionKind::NodeType);
    CHECK(actions[3].nodeType == menu.add);
    CHECK(actions[3].tooltip == StringView("Tooltip"));

    // 문서에 이미 있는 SinglePerDocument 종류는 뺀다.
    MenuDocument withOutput(menu, true);
    REQUIRE(CollectGraphActions(withOutput.Query({0.0f, 0.0f}), menu.env.allocator, actions));
    CHECK(NamesAre(actions, {"Macro Pair", "Sequence", "Add", "Multiply", "Constant",
                             "Vector Length", "Dynamic Input", "Reroute"}));
}

TEST(GraphActions_CollectFromPins) {
    MenuEnv menu;
    REQUIRE(menu.ready);
    MenuDocument doc(menu);
    Array<GraphActionEntry> actions(menu.env.allocator);

    // Float 출력에서: Float 입력이 있는 종류(동적 핀 포함)와 재경유. schema 항목은 끈 핀이 있으면
    // 더하지 않는다.
    const GraphMenuPin fromOutput[] = {Pin(ConstantA, menu.pinValue, PinDirection::Output)};
    REQUIRE(CollectGraphActions(doc.Query({0.0f, 0.0f}, fromOutput), menu.env.allocator, actions));
    CHECK(NamesAre(actions, {"Add", "Multiply", "Dynamic Input", "Reroute"}));

    // 빈 Float 입력에서: Float 출력이 있는 종류와 재경유.
    const GraphMenuPin fromInput[] = {Pin(AddNode, menu.pinB, PinDirection::Input)};
    REQUIRE(CollectGraphActions(doc.Query({0.0f, 0.0f}, fromInput), menu.env.allocator, actions));
    CHECK(NamesAre(actions, {"Add", "Multiply", "Constant", "Vector Length", "Reroute"}));

    // 흐름 출력에서: 흐름 입력이 있는 종류만(재경유는 UnresolvedPinType이지만 핀 종류가 Data라
    // 맞지 않는다).
    const GraphMenuPin fromFlow[] = {Pin(SequenceNode, menu.pinThen, PinDirection::Output)};
    REQUIRE(CollectGraphActions(doc.Query({0.0f, 0.0f}, fromFlow), menu.env.allocator, actions));
    CHECK(NamesAre(actions, {"Sequence"}));

    // 첫 핀만 거르기 기준이다(둘째 핀은 흐름이어도 Float 기준으로 모은다).
    const GraphMenuPin two[] = {Pin(ConstantA, menu.pinValue, PinDirection::Output),
                                Pin(SequenceNode, menu.pinThen, PinDirection::Output)};
    REQUIRE(CollectGraphActions(doc.Query({0.0f, 0.0f}, two), menu.env.allocator, actions));
    CHECK(NamesAre(actions, {"Add", "Multiply", "Dynamic Input", "Reroute"}));
}

// 팔레트 항목은 문서 없이 모은다: 메뉴와 같은 종류이고, 문서에 하나만 둘 수 있는 종류도 든다.
// 도메인 항목은 없다.
TEST(GraphActions_CollectNodeTypes) {
    MenuEnv menu;
    REQUIRE(menu.ready);
    Array<GraphActionEntry> actions(menu.env.allocator);
    REQUIRE(
        CollectNodeTypeActions(menu.env.registry, menu.schema.domain, menu.env.allocator, actions));
    CHECK(NamesAre(actions, {"Output", "Sequence", "Add", "Multiply", "Constant", "Vector Length",
                             "Dynamic Input", "Reroute"}));
    for (const GraphActionEntry& entry : actions) {
        CHECK(entry.kind == GraphActionKind::NodeType && entry.hostItem == Guid{});
    }

    // 모르는 도메인이면 공통 종류만이다.
    REQUIRE(CollectNodeTypeActions(menu.env.registry, Name(), menu.env.allocator, actions));
    CHECK(NamesAre(actions, {"Reroute"}));
}

// 놓을 수 있는지: 이미 있는 하나뿐인 종류, 핀과 맞지 않는 종류, 등록되지 않은 종류. 노드 종류가
// 아닌 항목은 막지 않는다.
TEST(GraphActions_CheckAction) {
    MenuEnv menu;
    REQUIRE(menu.ready);
    MenuDocument doc(menu, true);
    Array<GraphActionEntry> actions(menu.env.allocator);
    REQUIRE(
        CollectNodeTypeActions(menu.env.registry, menu.schema.domain, menu.env.allocator, actions));
    const auto check = [&](const GraphMenuQuery& query, const GraphActionEntry& entry) noexcept {
        auto checked = CheckGraphAction(query, entry, menu.env.allocator);
        CHECK(checked);
        return checked ? checked.Value() : GraphActionBlock::None;
    };
    const GraphMenuQuery empty = doc.Query({0.0f, 0.0f});
    CHECK(check(empty, EntryNamed(actions, "Output")) == GraphActionBlock::AlreadyPlaced);
    CHECK(check(empty, EntryNamed(actions, "Sequence")) == GraphActionBlock::None);

    const GraphMenuPin from[] = {Pin(ConstantA, menu.pinValue, PinDirection::Output)};
    const GraphMenuQuery wired = doc.Query({0.0f, 0.0f}, from);
    CHECK(check(wired, EntryNamed(actions, "Multiply")) == GraphActionBlock::None);
    CHECK(check(wired, EntryNamed(actions, "Reroute")) == GraphActionBlock::None);
    CHECK(check(wired, EntryNamed(actions, "Sequence")) == GraphActionBlock::NoConnection);
    CHECK(check(wired, EntryNamed(actions, "Constant")) == GraphActionBlock::NoConnection);
    CHECK(check(wired, EntryNamed(actions, "Output")) == GraphActionBlock::AlreadyPlaced);

    GraphActionEntry other;
    other.kind = GraphActionKind::Comment;
    CHECK(check(wired, other) == GraphActionBlock::None);
    other.kind = GraphActionKind::Domain;
    CHECK(check(wired, other) == GraphActionBlock::None);

    GraphActionEntry unknown = EntryNamed(actions, "Add");
    unknown.nodeType = Name();
    CHECK(CheckGraphAction(empty, unknown, menu.env.allocator).Error() == ErrorCode::NotFound);
    GraphMenuQuery broken = empty;
    broken.view = nullptr;
    CHECK(CheckGraphAction(broken, unknown, menu.env.allocator).Error() ==
          ErrorCode::InvalidArgument);
    broken = empty;
    broken.graph = Id(99);
    CHECK(CheckGraphAction(broken, unknown, menu.env.allocator).Error() ==
          ErrorCode::InvalidArgument);
}

TEST(GraphActions_CollectErrors) {
    MenuEnv menu;
    REQUIRE(menu.ready);
    MenuDocument doc(menu);
    Array<GraphActionEntry> actions(menu.env.allocator);

    GraphMenuQuery missing = doc.Query({0.0f, 0.0f});
    missing.graph = Id(99);
    CHECK(CollectGraphActions(missing, menu.env.allocator, actions).Error() ==
          ErrorCode::InvalidArgument);
    GraphMenuQuery noView = doc.Query({0.0f, 0.0f});
    noView.view = nullptr;
    CHECK(CollectGraphActions(noView, menu.env.allocator, actions).Error() ==
          ErrorCode::InvalidArgument);

    menu.schema.failCollect = true;
    CHECK(CollectGraphActions(doc.Query({0.0f, 0.0f}), menu.env.allocator, actions).Error() ==
          ErrorCode::Busy);
    CHECK(actions.IsEmpty());
    menu.schema.failCollect = false;

    // 이름 빈 도메인 항목은 sink가 거부한다.
    menu.schema.addEmptyName = true;
    CHECK(CollectGraphActions(doc.Query({0.0f, 0.0f}), menu.env.allocator, actions).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(actions.IsEmpty());
}

TEST(GraphActions_Sort) {
    SystemAllocator allocator;
    Array<GraphActionEntry> entries(allocator);
    const auto push = [&entries](StringView name, StringView category, int32 grouping) noexcept {
        GraphActionEntry entry = Entry(name, category, "");
        entry.grouping = grouping;
        entry.order = static_cast<uint32>(entries.Size());
        CHECK(entries.TryPushBack(entry));
    };
    push("beta", "Math", 0);
    push("Alpha", "math", 0);
    push("alpha", "Math", 0);
    push("Zed", "", 0);
    push("Top", "Zz", 2);
    push("alpha", "Math", 0);
    SortGraphActions(entries.View());
    // grouping 큰 것 → 분류(대소문자 무시, 같으면 byte) → 이름(대소문자 무시, 같으면 byte) → 모은
    // 순서.
    CHECK(entries[0].displayName == StringView("Top"));
    CHECK(entries[1].displayName == StringView("Zed"));
    CHECK(entries[2].category == StringView("Math"));
    CHECK(entries[2].displayName == StringView("alpha"));
    CHECK(entries[2].order == 2u);
    CHECK(entries[3].order == 5u);
    CHECK(entries[4].displayName == StringView("beta"));
    CHECK(entries[5].category == StringView("math"));
}

TEST(GraphActions_SearchScore) {
    // 검색어가 없으면 0, 하나라도 없으면 걸러진다.
    const GraphActionEntry add = Entry("Add", "Math|Arithmetic", "plus sum");
    REQUIRE(Score("", add).HasValue());
    CHECK(*Score("", add) == 0);
    CHECK(!Score("mul", add).HasValue());
    CHECK(!Score("add zzz", add).HasValue());

    // "add": +2, 키워드 없음, 이름(설명 10) 첫 단어 시작 30 × (100/1 × 1) = 3000, 이름(제목 1) 3 ×
    // 100 = 300, 분류 "math"·"arithmetic" 없음 → 3302.
    REQUIRE(Score("add", add).HasValue());
    CHECK(*Score("add", add) == 3302);
    // 대소문자 무시(검색어도 접는다).
    CHECK(*Score("ADD", add) == 3302);

    // "ar": 분류 둘째 단어 시작 1 × (100/2 × 1) = 50, +2 → 52.
    CHECK(*Score("ar", add) == 52);

    // "um": 키워드 "sum" 포함 4(온전 일치 없음 — 비율 없음), +2 → 6.
    CHECK(*Score("um", add) == 6);

    // 두 단어 이름 "Vector Length", 검색어 "len": 이름 둘째 단어 시작 — 설명 10 × (100/2) = 500,
    // 제목 1 × 50 = 50, +2 → 552.
    const GraphActionEntry length = Entry("Vector Length", "Math|Vector", "magnitude");
    CHECK(*Score("len", length) == 552);

    // "vec": 이름 첫 단어 시작(설명 30 × 50 = 1500, 제목 3 × 50 = 150) + 분류 둘째 단어 시작(1 ×
    // 50)
    // + 2 → 1702.
    CHECK(*Score("vec", length) == 1702);

    // 검색어 둘: 각각 더한다("vec" 1702 + "len" 552).
    CHECK(*Score("vec len", length) == 2254);

    // 검색 글은 목록 안 단어를 공백 없이 잇는다 — "vectorlength"는 이름 안에서 맞고(+2) 단어별
    // 시작·포함은 없다.
    CHECK(*Score("vectorlength", length) == 2);
    // 목록 사이는 줄바꿈이라 이름과 키워드를 건너 맞지 않는다.
    CHECK(!Score("lengthmagnitude", length).HasValue());

    // 앞뒤·여러 공백과 탭은 나누기만 한다.
    CHECK(*Score("  vec \t len ", length) == 2254);
}

TEST(GraphActions_SearchTextWords) {
    SystemAllocator allocator;
    GraphActionSearchText text(allocator);
    REQUIRE(text.Build(Entry("Make Vector", "Math | Vector|Ops", "Build  Combine")));
    CHECK(text.Text() == StringView("makevector\nbuildcombine\nmathvectorops"));
    REQUIRE(text.WordCount(GraphActionSearchList::Title) == 2u);
    CHECK(text.Word(GraphActionSearchList::Title, 1) == StringView("vector"));
    REQUIRE(text.WordCount(GraphActionSearchList::Keywords) == 2u);
    REQUIRE(text.WordCount(GraphActionSearchList::Category) == 3u);
    CHECK(text.Word(GraphActionSearchList::Category, 2) == StringView("ops"));

    GraphActionTerms terms(allocator);
    REQUIRE(terms.Parse(" Foo  BAR "));
    REQUIRE(terms.Count() == 2u);
    CHECK(terms.Term(0) == StringView("foo"));
    CHECK(terms.Term(1) == StringView("bar"));
    REQUIRE(terms.Parse(""));
    CHECK(terms.IsEmpty());
    const char invalid[] = {'a', static_cast<char>(0xff), 0};
    CHECK(terms.Parse(StringView(invalid, 2)).Error() == ErrorCode::InvalidArgument);
    CHECK(terms.IsEmpty());
}

TEST(GraphActions_BuildPlacement) {
    MenuEnv menu;
    REQUIRE(menu.ready);
    MenuDocument doc(menu);
    SeededGraphIdSource ids(ActionSeed, ActionAsset);
    const GraphActionEntry constant = Entry("Constant", "", "");
    GraphActionEntry entry = constant;
    entry.nodeType = menu.constant;

    // 빈 곳: 격자 16 맞춤(UE GridSnap — 반올림).
    GraphCommandList commands(menu.env.allocator);
    REQUIRE(BuildGraphActionCommands(doc.Query({101.0f, 37.0f}), entry, ids, menu.env.allocator,
                                     commands));
    REQUIRE(commands.Size() == 1u);
    const GraphCommand& added = commands.View()[0];
    CHECK(added.kind == GraphCommandKind::AddNode);
    CHECK(added.graph == MainGraph);
    CHECK(added.nodeData.type == menu.constant);
    CHECK(added.nodeData.typeSchemaVersion == 1u);
    CHECK(added.nodeData.properties.bytes.IsEmpty());
    CHECK(added.layout.node == added.nodeData.id);
    CHECK(added.layout.position == Vec2(96.0f, 32.0f));
    // 본문의 첫 상태는 종류가 정한다(NodeTypeDescriptor::bodyExpanded — Constant만 켰다).
    CHECK(!added.layout.collapsed);

    // 입력 핀(Add — x 300)에서 끌었고 가로 거리가 60 미만이면 x 240으로 민다(259 → 거리 41,
    // 359 → 거리 59). 거리 60이면 밀지 않는다(360 → 맞춤 368).
    entry.nodeType = menu.constant;
    const GraphMenuPin fromInput[] = {Pin(AddNode, menu.pinB, PinDirection::Input)};
    const float positions[] = {259.0f, 359.0f, 360.0f};
    const float expected[] = {240.0f, 240.0f, 368.0f};
    for (usize index = 0; index < 3; ++index) {
        GraphCommandList list(menu.env.allocator);
        REQUIRE(BuildGraphActionCommands(doc.Query({positions[index], 0.0f}, fromInput), entry, ids,
                                         menu.env.allocator, list));
        REQUIRE(!list.View().IsEmpty());
        CHECK(list.View()[0].layout.position.x == expected[index]);
    }

    // 출력 핀에서 끌면 밀지 않는다(Constant.Value 출력 — x 0, 위치 30).
    entry.nodeType = menu.add;
    const GraphMenuPin fromOutput[] = {Pin(ConstantA, menu.pinValue, PinDirection::Output)};
    GraphCommandList list(menu.env.allocator);
    REQUIRE(BuildGraphActionCommands(doc.Query({30.0f, 0.0f}, fromOutput), entry, ids,
                                     menu.env.allocator, list));
    CHECK(list.View()[0].layout.position.x == 32.0f);
    CHECK(list.View()[0].layout.collapsed);

    // 주석 항목은 화면이 만든다(상자 크기를 화면이 안다 — 11.4.12절 GD-V92).
    GraphActionEntry comment;
    comment.kind = GraphActionKind::Comment;
    GraphCommandList refused(menu.env.allocator);
    CHECK(
        BuildGraphActionCommands(doc.Query({0.0f, 0.0f}), comment, ids, menu.env.allocator, refused)
            .Error() == ErrorCode::InvalidArgument);

    // 배치가 없으면 밀지 않는다.
    GraphMenuQuery noLayout = doc.Query({259.0f, 0.0f}, fromInput);
    noLayout.layout = nullptr;
    entry.nodeType = menu.constant;
    GraphCommandList bare(menu.env.allocator);
    REQUIRE(BuildGraphActionCommands(noLayout, entry, ids, menu.env.allocator, bare));
    CHECK(bare.View()[0].layout.position.x == 256.0f);
}

TEST(GraphActions_BuildAutowire) {
    MenuEnv menu;
    REQUIRE(menu.ready);
    MenuDocument doc(menu);
    SeededGraphIdSource ids(ActionSeed, ActionAsset);
    GraphActionEntry entry = Entry("Add", "", "");
    entry.nodeType = menu.add;

    // Float 출력 → 새 Add: 판정이 Make인 첫 핀 A.
    const GraphMenuPin fromOutput[] = {Pin(ConstantA, menu.pinValue, PinDirection::Output)};
    GraphCommandList one(menu.env.allocator);
    REQUIRE(BuildGraphActionCommands(doc.Query({0.0f, 0.0f}, fromOutput), entry, ids,
                                     menu.env.allocator, one));
    REQUIRE(one.Size() == 2u);
    const Guid first = one.View()[0].nodeData.id;
    CHECK(IsConnect(one.View()[1], ConstantA, menu.pinValue, first, menu.pinA));

    // 끈 출력 둘 → A, B(이미 이은 A는 건너뛴다).
    const GraphMenuPin two[] = {Pin(ConstantA, menu.pinValue, PinDirection::Output),
                                Pin(ConstantB, menu.pinValue, PinDirection::Output)};
    GraphCommandList pair(menu.env.allocator);
    REQUIRE(BuildGraphActionCommands(doc.Query({0.0f, 0.0f}, two), entry, ids, menu.env.allocator,
                                     pair));
    REQUIRE(pair.Size() == 3u);
    const Guid second = pair.View()[0].nodeData.id;
    CHECK(IsConnect(pair.View()[1], ConstantA, menu.pinValue, second, menu.pinA));
    CHECK(IsConnect(pair.View()[2], ConstantB, menu.pinValue, second, menu.pinB));

    // 빈 입력 Add.B → 새 Add: 출력 Result가 Make.
    const GraphMenuPin fromEmpty[] = {Pin(AddNode, menu.pinB, PinDirection::Input)};
    GraphCommandList empty(menu.env.allocator);
    REQUIRE(BuildGraphActionCommands(doc.Query({0.0f, 0.0f}, fromEmpty), entry, ids,
                                     menu.env.allocator, empty));
    REQUIRE(empty.Size() == 2u);
    const Guid third = empty.View()[0].nodeData.id;
    CHECK(IsConnect(empty.View()[1], third, menu.pinResult, AddNode, menu.pinB));

    // 연결된 입력 Add.A(ConstantA에서) → 새 Add: 사이에 끼운다(기존 출처 → 새 A, 새 Result →
    // Add.A — mutator가 바꾸기 판정으로 기존 간선을 뺀다).
    const GraphMenuPin fromLinked[] = {Pin(AddNode, menu.pinA, PinDirection::Input)};
    GraphCommandList insert(menu.env.allocator);
    REQUIRE(BuildGraphActionCommands(doc.Query({0.0f, 0.0f}, fromLinked), entry, ids,
                                     menu.env.allocator, insert));
    REQUIRE(insert.Size() == 3u);
    const Guid fourth = insert.View()[0].nodeData.id;
    CHECK(IsConnect(insert.View()[1], ConstantA, menu.pinValue, fourth, menu.pinA));
    CHECK(IsConnect(insert.View()[2], fourth, menu.pinResult, AddNode, menu.pinA));

    // 이을 핀이 없으면(흐름 출력 → Add) 노드만 더한다.
    const GraphMenuPin fromFlow[] = {Pin(SequenceNode, menu.pinThen, PinDirection::Output)};
    GraphCommandList lone(menu.env.allocator);
    REQUIRE(BuildGraphActionCommands(doc.Query({0.0f, 0.0f}, fromFlow), entry, ids,
                                     menu.env.allocator, lone));
    CHECK(lone.Size() == 1u);

    // 동적 핀으로만 맞는 종류도 잇는다.
    GraphActionEntry dynamic = Entry("Dynamic Input", "", "");
    dynamic.nodeType = menu.dynamic;
    GraphCommandList dyn(menu.env.allocator);
    REQUIRE(BuildGraphActionCommands(doc.Query({0.0f, 0.0f}, fromOutput), dynamic, ids,
                                     menu.env.allocator, dyn));
    REQUIRE(dyn.Size() == 2u);
    CHECK(IsConnect(dyn.View()[1], ConstantA, menu.pinValue, dyn.View()[0].nodeData.id, menu.pinX));
}

TEST(GraphActions_BuildDomainAndErrors) {
    MenuEnv menu;
    REQUIRE(menu.ready);
    MenuDocument doc(menu);
    SeededGraphIdSource ids(ActionSeed, ActionAsset);

    GraphActionEntry macro;
    macro.kind = GraphActionKind::Domain;
    macro.displayName = "Macro Pair";
    macro.domainAction = MacroAction;
    GraphCommandList commands(menu.env.allocator);
    REQUIRE(BuildGraphActionCommands(doc.Query({0.0f, 0.0f}), macro, ids, menu.env.allocator,
                                     commands));
    REQUIRE(commands.Size() == 2u);
    CHECK(commands.View()[0].nodeData.type == menu.constant);
    CHECK(commands.View()[1].nodeData.type == menu.add);

    GraphActionEntry unknownAction = macro;
    unknownAction.domainAction = MacroAction + 1;
    GraphCommandList none(menu.env.allocator);
    CHECK(BuildGraphActionCommands(doc.Query({0.0f, 0.0f}), unknownAction, ids, menu.env.allocator,
                                   none)
              .Error() == ErrorCode::NotFound);

    GraphActionEntry unknownType = Entry("Missing", "", "");
    unknownType.nodeType = menu.Intern("Menu.Missing");
    CHECK(BuildGraphActionCommands(doc.Query({0.0f, 0.0f}), unknownType, ids, menu.env.allocator,
                                   none)
              .Error() == ErrorCode::NotFound);

    GraphActionEntry add = Entry("Add", "", "");
    add.nodeType = menu.add;
    GraphMenuQuery missing = doc.Query({0.0f, 0.0f});
    missing.graph = Id(99);
    CHECK(BuildGraphActionCommands(missing, add, ids, menu.env.allocator, none).Error() ==
          ErrorCode::InvalidArgument);

    FailingIds failing;
    CHECK(BuildGraphActionCommands(doc.Query({0.0f, 0.0f}), add, failing, menu.env.allocator, none)
              .Error() == ErrorCode::IoError);
    CHECK(none.Size() == 0u);

    // schema 거부 사유 문구(GD-V50).
    CHECK(menu.schema.ConnectReasonMessage(1) == StringView("Flow pins only connect to flow pins"));
    CHECK(menu.schema.ConnectReasonMessage(2).IsEmpty());
    const GraphSchema& base = menu.env.schema;
    CHECK(base.ConnectReasonMessage(1).IsEmpty());
}

TEST(GraphActions_CollectProbeFailures) {
    MenuEnv menu;
    REQUIRE(menu.ready);
    NodeTypeDescriptor broken;
    broken.type = menu.Intern("Menu.Broken");
    broken.menu.displayName = "Broken";
    broken.menu.category = "Misc";
    broken.dynamicPins = &MenuBrokenPins;
    REQUIRE(menu.env.registry.RegisterNodeType(menu.schema.domain, broken, ModuleLease()));
    MenuDocument doc(menu);
    Array<GraphActionEntry> actions(menu.env.allocator);

    // 끈 핀이 없으면 핀을 보지 않는다(보인다).
    REQUIRE(CollectGraphActions(doc.Query({0.0f, 0.0f}), menu.env.allocator, actions));
    CHECK(EntryNamed(actions, "Broken").displayName == "Broken");

    // 끈 핀이 있으면 판정하지 못한 종류를 빼고 Warning 하나로 남긴다(나머지는 그대로다).
    ToolsLogs logs;
    REQUIRE(logs.ready);
    LogInstallScope installed(logs.logs);
    menuBrokenError = ErrorCode::IoError;
    const GraphMenuPin fromOutput[] = {Pin(ConstantA, menu.pinValue, PinDirection::Output)};
    REQUIRE(CollectGraphActions(doc.Query({0.0f, 0.0f}, fromOutput), menu.env.allocator, actions));
    CHECK(EntryNamed(actions, "Broken").displayName.IsEmpty());
    CHECK(EntryNamed(actions, "Add").displayName == "Add");
    CHECK(logs.Count(LogLevel::Warning, ProbeWarningTemplate) == 1);

    // 할당 실패는 전파하고 목록은 빈다.
    menuBrokenError = ErrorCode::OutOfMemory;
    CHECK(CollectGraphActions(doc.Query({0.0f, 0.0f}, fromOutput), menu.env.allocator, actions)
              .Error() == ErrorCode::OutOfMemory);
    CHECK(actions.IsEmpty());
    menuBrokenError = ErrorCode::IoError;
}

TEST(GraphActions_BuildInsertFromOutput) {
    MenuEnv menu;
    REQUIRE(menu.ready);
    menu.schema.replaceFlowOutputs = true;
    MenuDocument doc(menu);
    // Sequence.Then → 둘째 Sequence.In을 잇는다(흐름 출력은 하나만 — 끈 출력 핀의 기존 간선).
    Graph& main = doc.document.graphs[0];
    REQUIRE(main.nodes.TryPushBack(MakeNode(menu.env, SecondSequence, menu.sequence)));
    REQUIRE(
        main.edges.TryPushBack(MakeEdge(SequenceNode, menu.pinThen, SecondSequence, menu.pinIn)));
    NodeLayout second(menu.env.allocator);
    second.node = SecondSequence;
    second.position = Vec2(300.0f, 300.0f);
    REQUIRE(doc.layout.graphs[0].nodes.TryPushBack(Move(second)));
    REQUIRE(
        CanonicalizeGraphDocument(doc.document, &doc.layout, menu.env.names, menu.env.allocator));

    // 메뉴 거르기도 자동 잇기와 같은 기준이다(출력 쪽 바꾸기는 끼우기로 받는다).
    const GraphMenuPin fromThen[] = {Pin(SequenceNode, menu.pinThen, PinDirection::Output)};
    Array<GraphActionEntry> actions(menu.env.allocator);
    REQUIRE(CollectGraphActions(doc.Query({0.0f, 0.0f}, fromThen), menu.env.allocator, actions));
    CHECK(NamesAre(actions, {"Sequence"}));

    // 끼운다(UE InsertNewNode): 새 노드 출력 → 기존 대상을 먼저, 그다음 끈 핀 → 새 노드
    // 입력(mutator가 출력 쪽 바꾸기 판정으로 기존 간선을 뺀다).
    SeededGraphIdSource ids(ActionSeed, ActionAsset);
    GraphActionEntry entry = Entry("Sequence", "", "");
    entry.nodeType = menu.sequence;
    GraphCommandList commands(menu.env.allocator);
    REQUIRE(BuildGraphActionCommands(doc.Query({0.0f, 0.0f}, fromThen), entry, ids,
                                     menu.env.allocator, commands));
    REQUIRE(commands.Size() == 3u);
    const Guid added = commands.View()[0].nodeData.id;
    CHECK(IsConnect(commands.View()[1], added, menu.pinThen, SecondSequence, menu.pinIn));
    CHECK(IsConnect(commands.View()[2], SequenceNode, menu.pinThen, added, menu.pinIn));
}

// 연결선 시험의 종류를 더한다: Pack은 Float 입력과 Vector 출력(입력 끝에 맞지 않는다), Many는 간선
// 넷까지 받는 Float 입력, Ordered는 간선 순서를 지키는 Float 출력이다.
struct WireInsertTypes {
    explicit WireInsertTypes(MenuEnv& menu) noexcept
        : pack(menu.Intern("Menu.Pack")), many(menu.Intern("Menu.Many")),
          ordered(menu.Intern("Menu.Ordered")) {
        const PinDescriptor packPins[] = {InputPin(menu.pinX, TestFloatType, "X"),
                                          OutputPin(menu.pinV, TestVectorType, "V")};
        PinDescriptor items = InputPin(menu.pinIn, TestFloatType, "In");
        items.maxEdges = 4;
        const PinDescriptor manyPins[] = {items};
        PinDescriptor steps = OutputPin(menu.pinThen, TestFloatType, "Then");
        steps.ordered = true;
        const PinDescriptor orderedPins[] = {steps};
        const struct {
            Name type;
            Span<const PinDescriptor> pins;
        } all[] = {{pack, packPins}, {many, manyPins}, {ordered, orderedPins}};
        ready = !menu.env.internFailed;
        for (const auto& item : all) {
            NodeTypeDescriptor descriptor;
            descriptor.type = item.type;
            descriptor.staticPins = item.pins;
            ready = ready && menu.env.registry.RegisterNodeType(menu.schema.domain, descriptor,
                                                                ModuleLease());
        }
    }

    Name pack;
    Name many;
    Name ordered;
    bool ready = false;
};

// 주 그래프에 노드를 더하고 표준 순서로 만든다.
bool AddWireNode(MenuEnv& menu, MenuDocument& doc, Guid id, Name type,
                 std::initializer_list<GraphEdge> edges) noexcept {
    Graph& main = doc.document.graphs[0];
    NodeLayout layout(menu.env.allocator);
    layout.node = id;
    bool ok = main.nodes.TryPushBack(MakeNode(menu.env, id, type)) &&
              doc.layout.graphs[0].nodes.TryPushBack(Move(layout));
    for (const GraphEdge& edge : edges) {
        ok = ok && main.edges.TryPushBack(edge);
    }

    return ok &&
           CanonicalizeGraphDocument(doc.document, &doc.layout, menu.env.names, menu.env.allocator);
}

// 연결선에서 연 메뉴(끈 핀이 출력과 입력이고 둘이 이어졌다)는 새 노드를 그 사이에 끼운다(11.4.15절
// GD-V131). 맞는 출력이 없으면 출력 핀만 잇고 원래 간선은 그대로다.
TEST(GraphActions_BuildInsertOnWire) {
    MenuEnv menu;
    REQUIRE(menu.ready);
    const WireInsertTypes types(menu);
    REQUIRE(types.ready);
    MenuDocument doc(menu);
    SeededGraphIdSource ids(ActionSeed, ActionAsset);
    const GraphMenuPin ends[] = {Pin(ConstantA, menu.pinValue, PinDirection::Output),
                                 Pin(AddNode, menu.pinA, PinDirection::Input)};

    // 항목은 출력 핀을 받을 수 있는 종류다(Constant는 입력이 없어 빠진다).
    Array<GraphActionEntry> actions(menu.env.allocator);
    REQUIRE(CollectGraphActions(doc.Query({0.0f, 0.0f}, ends), menu.env.allocator, actions));
    CHECK(EntryNamed(actions, "Multiply").nodeType == menu.multiply);
    CHECK(!(EntryNamed(actions, "Constant").nodeType == menu.constant));

    // 입력 핀은 간선 하나만 받으므로 새 간선이 원래 간선을 밀어낸다(끊기 명령이 없다).
    GraphActionEntry entry = Entry("Multiply", "", "");
    entry.nodeType = menu.multiply;
    GraphCommandList between(menu.env.allocator);
    REQUIRE(BuildGraphActionCommands(doc.Query({0.0f, 0.0f}, ends), entry, ids, menu.env.allocator,
                                     between));
    REQUIRE(between.Size() == 3u);
    const Guid added = between.View()[0].nodeData.id;
    CHECK(IsConnect(between.View()[1], ConstantA, menu.pinValue, added, menu.pinA));
    CHECK(IsConnect(between.View()[2], added, menu.pinResult, AddNode, menu.pinA));

    // Vector 출력은 Add.A에 맞지 않는다.
    entry.nodeType = types.pack;
    GraphCommandList front(menu.env.allocator);
    REQUIRE(BuildGraphActionCommands(doc.Query({0.0f, 0.0f}, ends), entry, ids, menu.env.allocator,
                                     front));
    REQUIRE(front.Size() == 2u);
    CHECK(IsConnect(front.View()[1], ConstantA, menu.pinValue, front.View()[0].nodeData.id,
                    menu.pinX));

    // 변환 노드로만 이어지는 출력도 맞지 않는 출력이다. 입력 핀이 차 있어도 같다.
    menu.schema.convertVectors = true;
    {
        const ConnectEnd vector{PinRef{Id(50), menu.pinV}, PinDirection::Output};
        const GraphNode pack = MakeNode(menu.env, Id(50), types.pack);
        auto check = CheckConnection(doc.view, MainGraph, vector,
                                     ConnectEnd{PinRef{AddNode, menu.pinA}, PinDirection::Input},
                                     menu.env.allocator, &pack);
        REQUIRE(check);
        CHECK(check.Value().Allowed() && check.Value().replacesInput);
        CHECK(check.Value().verdict.action == ConnectAction::MakeWithConversion);
    }

    GraphCommandList converted(menu.env.allocator);
    REQUIRE(BuildGraphActionCommands(doc.Query({0.0f, 0.0f}, ends), entry, ids, menu.env.allocator,
                                     converted));
    CHECK(converted.Size() == 2u);
}

// 선에 끼울 때는 변환 노드를 넣지 않으므로, 변환으로만 이어지는 종류는 선의 메뉴에 없다. 같은
// 핀에서 끌면 있다(11.4.23절 GD-V175).
TEST(GraphActions_WireMenuLeavesOutConversions) {
    MenuEnv menu;
    REQUIRE(menu.ready);
    const WireInsertTypes types(menu);
    REQUIRE(types.ready);
    menu.schema.convertVectors = true;
    MenuDocument doc(menu);
    REQUIRE(AddWireNode(menu, doc, PackNode, types.pack, {}));
    REQUIRE(AddWireNode(menu, doc, LengthNode, menu.length,
                        {MakeEdge(PackNode, menu.pinV, LengthNode, menu.pinV)}));
    const GraphMenuPin ends[] = {Pin(PackNode, menu.pinV, PinDirection::Output),
                                 Pin(LengthNode, menu.pinV, PinDirection::Input)};
    const auto isOffered = [&](Span<const GraphMenuPin> pins, StringView name, Name type) noexcept {
        Array<GraphActionEntry> actions(menu.env.allocator);
        CHECK(CollectGraphActions(doc.Query({0.0f, 0.0f}, pins), menu.env.allocator, actions));
        const bool isListed = EntryNamed(actions, name).nodeType == type;
        GraphActionEntry entry = Entry(name, "", "");
        entry.nodeType = type;
        auto block = CheckGraphAction(doc.Query({0.0f, 0.0f}, pins), entry, menu.env.allocator);
        CHECK(block && (block.Value() == GraphActionBlock::None) == isListed);
        return isListed;
    };
    CHECK(!isOffered(ends, "Add", menu.add));
    CHECK(isOffered(ends, "Vector Length", menu.length));
    CHECK(isOffered({ends, 1}, "Add", menu.add));
}

// 여러 간선을 받는 입력 핀은 원래 간선을 먼저 끊고 잇는다. 찬 핀에 바꾸기 없는 잇기를 내는
// 도메인에서도 끼운다(끼울 간선이 자리를 비운다).
TEST(GraphActions_BuildInsertOnWireDisconnects) {
    MenuEnv menu;
    REQUIRE(menu.ready);
    const WireInsertTypes types(menu);
    REQUIRE(types.ready);
    MenuDocument doc(menu);
    constexpr Guid ManyNode = Id(20);
    REQUIRE(AddWireNode(menu, doc, ManyNode, types.many,
                        {MakeEdge(ConstantA, menu.pinValue, ManyNode, menu.pinIn),
                         MakeEdge(ConstantB, menu.pinValue, ManyNode, menu.pinIn)}));
    SeededGraphIdSource ids(ActionSeed, ActionAsset);
    GraphActionEntry entry = Entry("Add", "", "");
    entry.nodeType = menu.add;
    const auto disconnects = [&](Guid target, Name pin) noexcept {
        const GraphMenuPin ends[] = {Pin(ConstantA, menu.pinValue, PinDirection::Output),
                                     Pin(target, pin, PinDirection::Input)};
        GraphCommandList commands(menu.env.allocator);
        if (!BuildGraphActionCommands(doc.Query({0.0f, 0.0f}, ends), entry, ids, menu.env.allocator,
                                      commands) ||
            commands.Size() != 4u) {
            return false;
        }

        const Guid added = commands.View()[0].nodeData.id;
        const GraphCommand& cut = commands.View()[1];
        return cut.kind == GraphCommandKind::Disconnect && cut.edge.fromNode == ConstantA &&
               cut.edge.toNode == target && cut.edge.toPin == pin &&
               IsConnect(commands.View()[2], ConstantA, menu.pinValue, added, menu.pinA) &&
               IsConnect(commands.View()[3], added, menu.pinResult, target, pin);
    };
    CHECK(disconnects(ManyNode, menu.pinIn));

    // 핀이 가득 차 바꾸는 잇기가 되어도 다른 간선은 남는다.
    REQUIRE(AddWireNode(menu, doc, Id(21), menu.constant,
                        {MakeEdge(Id(21), menu.pinValue, ManyNode, menu.pinIn)}));
    REQUIRE(AddWireNode(menu, doc, Id(22), menu.constant,
                        {MakeEdge(Id(22), menu.pinValue, ManyNode, menu.pinIn)}));
    CHECK(disconnects(ManyNode, menu.pinIn));
    menu.schema.makeAll = true;
    CHECK(disconnects(AddNode, menu.pinA));
}

// 재경유 넣기(11.4.15절 GD-V127): 자리는 격자에 맞추지 않는다. 간선 순서를 지키는 출력이면 새
// 간선이 원래 순번을 물려받는다. 없는 간선은 NotFound, 이을 수 없는 끝은 Unsupported다.
TEST(GraphActions_BuildInsertReroute) {
    MenuEnv menu;
    REQUIRE(menu.ready);
    const WireInsertTypes types(menu);
    REQUIRE(types.ready);
    MenuDocument doc(menu);
    constexpr Guid OrderedNode = Id(20);
    constexpr Guid SecondAdd = Id(21);
    constexpr Vec2 Corner{113.25f, 7.5f};
    REQUIRE(AddWireNode(menu, doc, SecondAdd, menu.add, {}));
    REQUIRE(AddWireNode(menu, doc, OrderedNode, types.ordered,
                        {MakeEdge(OrderedNode, menu.pinThen, AddNode, menu.pinB, 0),
                         MakeEdge(OrderedNode, menu.pinThen, SecondAdd, menu.pinA, 1),
                         MakeEdge(OrderedNode, menu.pinThen, SecondAdd, menu.pinB, 2)}));
    SeededGraphIdSource ids(ActionSeed, ActionAsset);

    // 순서가 없는 출력이다.
    const GraphEdge plain = MakeEdge(ConstantA, menu.pinValue, AddNode, menu.pinA);
    GraphCommandList first(menu.env.allocator);
    auto made = BuildInsertRerouteCommands(doc.view, MainGraph, plain, Corner, ids,
                                           menu.env.allocator, first);
    REQUIRE(made);
    REQUIRE(first.Size() == 3u);
    CHECK(first.View()[0].nodeData.id == made.Value());
    CHECK(first.View()[0].nodeData.type == menu.env.registry.RerouteType());
    CHECK(first.View()[0].layout.position == Corner);
    CHECK(IsConnect(first.View()[1], ConstantA, menu.pinValue, made.Value(), menu.pinIn));

    // 가운데 간선을 나눈다. 문서에 넣으면 순번 1이 재경유로 간다.
    const GraphEdge middle = MakeEdge(OrderedNode, menu.pinThen, SecondAdd, menu.pinA, 1);
    GraphCommandList second(menu.env.allocator);
    auto split = BuildInsertRerouteCommands(doc.view, MainGraph, middle, Corner, ids,
                                            menu.env.allocator, second);
    REQUIRE(split);
    {
        SeededGraphIdSource mutatorIds(ActionSeed + 1, ActionAsset);
        GraphMutator mutator(doc.document, doc.layout, menu.env.registry, mutatorIds);
        REQUIRE(mutator.Initialize());
        GraphCommandFailure failure;
        CHECK(mutator.Execute(TestSource, mutator.Revision(), second, &failure));
        CHECK(failure.reason == GraphCommandReason::None);
    }

    const GraphReadView after(doc.document, menu.env.registry);
    Array<GraphEdge> edges(menu.env.allocator);
    REQUIRE(after.CollectEdgesFrom(doc.document.graphs[0], OrderedNode, menu.pinThen, edges));
    REQUIRE(edges.Size() == 3u);
    CHECK(edges[0].toNode == AddNode);
    CHECK(edges[1].toNode == split.Value());
    CHECK(edges[2].toNode == SecondAdd && edges[2].toPin == menu.pinB);

    // 이제 없는 간선이고, 없는 그래프다.
    GraphCommandList none(menu.env.allocator);
    auto missing =
        BuildInsertRerouteCommands(after, MainGraph, middle, Corner, ids, menu.env.allocator, none);
    CHECK(!missing && missing.Error() == ErrorCode::NotFound);
    auto nowhere =
        BuildInsertRerouteCommands(after, Id(999), plain, Corner, ids, menu.env.allocator, none);
    CHECK(!nowhere && nowhere.Error() == ErrorCode::NotFound);
    CHECK(none.Size() == 0u);

    // 재경유는 Data 핀이라 Flow 연결에 들어가지 않는다.
    REQUIRE(AddWireNode(menu, doc, SecondSequence, menu.sequence,
                        {MakeEdge(SequenceNode, menu.pinThen, SecondSequence, menu.pinIn)}));
    const GraphReadView flows(doc.document, menu.env.registry);
    auto refused = BuildInsertRerouteCommands(
        flows, MainGraph, MakeEdge(SequenceNode, menu.pinThen, SecondSequence, menu.pinIn), Corner,
        ids, menu.env.allocator, none);
    CHECK(!refused && refused.Error() == ErrorCode::Unsupported);
}

// 사이에 변환 노드를 넣어야 이어지는 종류도 메뉴에 나오고, 고르면 이어진다(11.4.23절 GD-V175).
// 바로 이을 핀이 있으면 그 핀이 먼저다.
TEST(GraphActions_AutowireThroughConversion) {
    MenuEnv menu;
    REQUIRE(menu.ready);
    const WireInsertTypes types(menu);
    REQUIRE(types.ready);
    // Float 입력이 Vector 입력보다 앞에 있다.
    const PinDescriptor mixedPins[] = {InputPin(menu.pinA, TestFloatType, "A"),
                                       InputPin(menu.pinB, TestFloatType, "B"),
                                       InputPin(menu.pinV, TestVectorType, "V")};
    NodeTypeDescriptor mixed;
    mixed.type = menu.Intern("Menu.Mixed");
    mixed.staticPins = mixedPins;
    REQUIRE(menu.env.registry.RegisterNodeType(menu.schema.domain, mixed, ModuleLease()));
    MenuDocument doc(menu);
    REQUIRE(AddWireNode(menu, doc, PackNode, types.pack, {}));
    const GraphMenuPin fromVector[] = {Pin(PackNode, menu.pinV, PinDirection::Output)};
    const auto isListed = [&](StringView name, Name type) noexcept {
        Array<GraphActionEntry> actions(menu.env.allocator);
        CHECK(
            CollectGraphActions(doc.Query({0.0f, 0.0f}, fromVector), menu.env.allocator, actions));
        return EntryNamed(actions, name).nodeType == type;
    };

    SeededGraphIdSource ids(ActionSeed, ActionAsset);
    const auto build = [&](Name type, GraphCommandList& commands) noexcept {
        GraphActionEntry entry = Entry("Node", "", "");
        entry.nodeType = type;
        CHECK(BuildGraphActionCommands(doc.Query({0.0f, 0.0f}, fromVector), entry, ids,
                                       menu.env.allocator, commands));
    };

    // 변환을 모르는 도메인에서는 Add가 메뉴에 없고, 직접 고르면 노드만 더한다.
    CHECK(!isListed("Add", menu.add) && isListed("Vector Length", menu.length));
    {
        ToolsLogs logs;
        REQUIRE(logs.ready);
        LogInstallScope installed(logs.logs);
        GraphCommandList alone(menu.env.allocator);
        build(menu.add, alone);
        CHECK(alone.Size() == 1u);
        CHECK(logs.Count(LogLevel::Info, UnwiredInfoTemplate) == 1);
    }

    menu.schema.convertVectors = true;
    CHECK(isListed("Add", menu.add) && isListed("Vector Length", menu.length));
    CHECK(!isListed("Constant", menu.constant));
    {
        ToolsLogs logs;
        REQUIRE(logs.ready);
        LogInstallScope installed(logs.logs);
        GraphCommandList first(menu.env.allocator);
        build(menu.add, first);
        REQUIRE(first.Size() == 2u);
        const Guid added = first.View()[0].nodeData.id;
        CHECK(IsConnect(first.View()[1], PackNode, menu.pinV, added, menu.pinA));
        CHECK(logs.Count(LogLevel::Info, UnwiredInfoTemplate) == 0);

        // 문서에 넣으면 변환 노드가 사이에 생긴다.
        SeededGraphIdSource mutatorIds(ActionSeed + 1, ActionAsset);
        GraphMutator mutator(doc.document, doc.layout, menu.env.registry, mutatorIds);
        REQUIRE(mutator.Initialize());
        const usize nodes = doc.document.graphs[0].nodes.Size();
        GraphCommandFailure failure;
        CHECK(mutator.Execute(TestSource, mutator.Revision(), first, &failure));
        CHECK(failure.reason == GraphCommandReason::None);
        CHECK(doc.document.graphs[0].nodes.Size() == nodes + 2);
        Array<GraphEdge> edges(menu.env.allocator);
        const GraphReadView after(doc.document, menu.env.registry);
        REQUIRE(after.CollectEdgesFrom(doc.document.graphs[0], PackNode, menu.pinV, edges));
        CHECK(edges.Size() == 1u && !(edges[0].toNode == added));
    }

    GraphCommandList direct(menu.env.allocator);
    build(mixed.type, direct);
    REQUIRE(direct.Size() == 2u);
    CHECK(
        IsConnect(direct.View()[1], PackNode, menu.pinV, direct.View()[0].nodeData.id, menu.pinV));
}

// 이미 이어진 핀에서 끌 때다. 바로 이어지면 끼우되 옛 끝이 변환 노드로만 이어지면 옛 끝은 새 노드에
// 잇지 않는다. 변환 노드로 이으면 끼우지 않고 옛 연결을 바꾼다.
TEST(GraphActions_AutowireConversionFromLinkedPin) {
    MenuEnv menu;
    REQUIRE(menu.ready);
    const WireInsertTypes types(menu);
    REQUIRE(types.ready);
    menu.schema.convertVectors = true;
    MenuDocument doc(menu, true);
    REQUIRE(AddWireNode(menu, doc, PackNode, types.pack,
                        {MakeEdge(PackNode, menu.pinV, OutputNode, menu.pinColor)}));
    SeededGraphIdSource ids(ActionSeed, ActionAsset);
    GraphActionEntry entry = Entry("Pack", "", "");
    entry.nodeType = types.pack;

    const GraphMenuPin fromColor[] = {Pin(OutputNode, menu.pinColor, PinDirection::Input)};
    GraphCommandList moved(menu.env.allocator);
    REQUIRE(BuildGraphActionCommands(doc.Query({0.0f, 0.0f}, fromColor), entry, ids,
                                     menu.env.allocator, moved));
    REQUIRE(moved.Size() == 2u);
    CHECK(IsConnect(moved.View()[1], moved.View()[0].nodeData.id, menu.pinV, OutputNode,
                    menu.pinColor));

    const GraphMenuPin fromFilled[] = {Pin(AddNode, menu.pinA, PinDirection::Input)};
    GraphCommandList replaced(menu.env.allocator);
    REQUIRE(BuildGraphActionCommands(doc.Query({0.0f, 0.0f}, fromFilled), entry, ids,
                                     menu.env.allocator, replaced));
    REQUIRE(replaced.Size() == 2u);
    CHECK(IsConnect(replaced.View()[1], replaced.View()[0].nodeData.id, menu.pinV, AddNode,
                    menu.pinA));
    SeededGraphIdSource mutatorIds(ActionSeed + 1, ActionAsset);
    GraphMutator mutator(doc.document, doc.layout, menu.env.registry, mutatorIds);
    REQUIRE(mutator.Initialize());
    GraphCommandFailure failure;
    CHECK(mutator.Execute(TestSource, mutator.Revision(), replaced, &failure));
    CHECK(failure.reason == GraphCommandReason::None);
    const GraphReadView after(doc.document, menu.env.registry);
    Array<GraphEdge> edges(menu.env.allocator);
    REQUIRE(after.CollectEdgesFrom(doc.document.graphs[0], ConstantA, menu.pinValue, edges));
    CHECK(edges.IsEmpty());
}

// 새 노드 속성(NodeGraph 개정 40 — GD-V45a·GD-V48): 속성 struct가 있는 종류는 schema hook Record로
// AddNode를 만들고 mutator가 받는다. 기본 hook이면 Unsupported로 명령을 만들지 않고, 끈 핀 거르기는
// 그 종류를 빼고 Warning 하나로 남긴다. 다른 schema의 Record는 InvalidArgument다. 시험 노드는
// ids null로 hook을 부른다.
TEST(GraphActions_NewNodeProperties) {
    MenuEnv menu;
    REQUIRE(menu.ready);
    const TypeSchema& pointSchema = GeneratedType<InstancedPoint>::Schema();
    const PinDescriptor pointPins[] = {OutputPin(menu.pinValue, TestFloatType, "Value")};
    NodeTypeDescriptor point;
    point.type = menu.Intern("Menu.Point");
    point.propertiesStruct = pointSchema.id;
    point.staticPins = pointPins;
    point.menu.displayName = "Point";
    point.menu.category = "Math|Constants";
    menu.schema.pointType = point.type;
    REQUIRE(menu.env.registry.RegisterNodeType(menu.schema.domain, point, ModuleLease()));
    MenuDocument doc(menu);
    SeededGraphIdSource ids(ActionSeed, ActionAsset);
    GraphActionEntry entry = Entry("Point", "Math|Constants", "");
    entry.nodeType = point.type;

    // 기본 hook: 명령을 만들지 않는다(조용히 빈 속성을 넣지 않는다).
    GraphCommandList refused(menu.env.allocator);
    CHECK(BuildGraphActionCommands(doc.Query({0.0f, 0.0f}), entry, ids, menu.env.allocator, refused)
              .Error() == ErrorCode::Unsupported);
    CHECK(refused.Size() == 0u);

    // 끈 핀 거르기: hook이 실패한 종류는 빼고 Warning 하나다.
    const GraphMenuPin fromInput[] = {Pin(AddNode, menu.pinB, PinDirection::Input)};
    Array<GraphActionEntry> actions(menu.env.allocator);
    {
        ToolsLogs logs;
        REQUIRE(logs.ready);
        LogInstallScope installed(logs.logs);
        REQUIRE(
            CollectGraphActions(doc.Query({0.0f, 0.0f}, fromInput), menu.env.allocator, actions));
        CHECK(EntryNamed(actions, "Point").displayName.IsEmpty());
        CHECK(EntryNamed(actions, "Constant").displayName == "Constant");
        CHECK(logs.Count(LogLevel::Warning, ProbeWarningTemplate) == 1);
    }

    // schema hook: 시험 노드는 ids null로 불리고 항목이 보인다.
    menu.schema.pointProperties = true;
    menu.schema.propertyCalls = 0;
    menu.schema.fitCalls = 0;
    REQUIRE(CollectGraphActions(doc.Query({0.0f, 0.0f}, fromInput), menu.env.allocator, actions));
    CHECK(EntryNamed(actions, "Point").displayName == "Point");
    CHECK(menu.schema.propertyCalls == 1u);
    // 끈 핀에 맞춘 시험 노드로 본다(GD-V151).
    CHECK(menu.schema.fitCalls == 1u && menu.schema.fitType == TestFloatType);
    CHECK(menu.schema.lastIdsNull);

    // 고른 항목: AddNode 속성이 hook Record(ids 있음 — x 7)를 끈 핀에 맞춘 것이고 mutator가 받는다.
    GraphCommandList commands(menu.env.allocator);
    REQUIRE(BuildGraphActionCommands(doc.Query({0.0f, 0.0f}, fromInput), entry, ids,
                                     menu.env.allocator, commands));
    CHECK(!menu.schema.lastIdsNull);
    REQUIRE(commands.Size() == 2u);
    const GraphCommand& added = commands.View()[0];
    REQUIRE(added.kind == GraphCommandKind::AddNode);
    auto header = ReadRecordHeader(added.nodeData.properties.bytes.View());
    REQUIRE(header);
    CHECK(header.Value().schema == pointSchema.id);
    auto reader = NodePropertyReader::Open(menu.env.allocator,
                                           added.nodeData.properties.bytes.View(), pointSchema);
    REQUIRE(reader);
    auto x = reader.Value().ReadInteger("x", 0);
    auto label = reader.Value().ReadText("label");
    REQUIRE(x);
    REQUIRE(label);
    CHECK(x.Value() == 107);
    CHECK(label.Value() == "new");
    // 빈 곳에 만들면 맞출 핀이 없다.
    menu.schema.fitCalls = 0;
    GraphCommandList alone(menu.env.allocator);
    REQUIRE(
        BuildGraphActionCommands(doc.Query({0.0f, 0.0f}), entry, ids, menu.env.allocator, alone));
    CHECK(menu.schema.fitCalls == 0u);
    CHECK(IsConnect(commands.View()[1], added.nodeData.id, menu.pinValue, AddNode, menu.pinB));

    SeededGraphIdSource mutatorIds(ActionSeed + 1, ActionAsset);
    GraphMutator mutator(doc.document, doc.layout, menu.env.registry, mutatorIds);
    REQUIRE(mutator.Initialize());
    GraphCommandFailure failure;
    CHECK(mutator.Execute(TestSource, mutator.Revision(), commands, &failure));
    CHECK(failure.reason == GraphCommandReason::None);

    // 호스트 처리기(GD-V109): 문서에 넣을 노드에만 불리고, 고친 Record가 AddNode에 든다. 다른
    // schema의 Record와 처리기 오류는 명령을 만들지 않는다.
    struct {
        uint32 calls = 0;
        Guid item{1, 1};
        bool fails = false;
        ErrorCode error = ErrorCode::Busy;
        bool checking = false;
        const TypeSchema* schema = nullptr;
    } host;
    host.schema = &pointSchema;
    const GraphNodePrepare prepare = GraphNodePrepare::CreateLambda(
        [&](const GraphNodePrepareArgs& args, Array<uint8>& properties) noexcept {
            ++host.calls;
            host.item = args.hostItem;
            host.checking = args.checking;
            CHECK(args.type.type == entry.nodeType && !properties.IsEmpty());
            NodePropertyWriter writer(menu.env.allocator, *host.schema);
            if (host.schema == &pointSchema) {
                CHECK(writer.WriteInteger("x", 11));
            }

            auto bytes = writer.Finish();
            if (!bytes) {
                return Result<void>::Failure(bytes.Error());
            }

            properties = Move(bytes.Value());
            return host.fails ? Result<void>::Failure(host.error) : Result<void>::Success();
        });
    GraphMenuQuery hosted = doc.Query({0.0f, 0.0f}, fromInput);
    hosted.prepareNode = &prepare;
    actions.Clear();
    REQUIRE(CollectGraphActions(hosted, menu.env.allocator, actions));
    CHECK(host.calls == 0);
    GraphCommandList filled(menu.env.allocator);
    REQUIRE(BuildGraphActionCommands(hosted, entry, ids, menu.env.allocator, filled));
    CHECK(host.calls == 1 && host.item == Guid{} && !host.checking);
    REQUIRE(filled.Size() == 2u);
    auto filledReader = NodePropertyReader::Open(
        menu.env.allocator, filled.View()[0].nodeData.properties.bytes.View(), pointSchema);
    REQUIRE(filledReader);
    CHECK(filledReader.Value().ReadInteger("x", 0).Value() == 11);
    // 놓을 자리 판정도 호스트가 채운 노드로 보고, 처리기 오류는 그대로 넘긴다.
    GraphActionEntry hostEntry = entry;
    hostEntry.hostItem = Guid{0xA55E7, 3};
    auto checked = CheckGraphAction(hosted, hostEntry, menu.env.allocator);
    CHECK(checked && checked.Value() == GraphActionBlock::None);
    CHECK(host.calls == 2 && host.item == hostEntry.hostItem && host.checking);
    // 빈 곳에서는 호스트 항목만 채워 본다.
    GraphMenuQuery empty = doc.Query({0.0f, 0.0f});
    empty.prepareNode = &prepare;
    CHECK(CheckGraphAction(empty, entry, menu.env.allocator) && host.calls == 2);
    CHECK(CheckGraphAction(empty, hostEntry, menu.env.allocator) && host.calls == 3);
    GraphCommandList hostRefused(menu.env.allocator);
    host.fails = true;
    CHECK(CheckGraphAction(hosted, hostEntry, menu.env.allocator).Error() == ErrorCode::Busy);
    CHECK(CheckGraphAction(empty, hostEntry, menu.env.allocator).Error() == ErrorCode::Busy);
    // 이 문서를 다시 부르는 항목은 오류가 아니라 막힌 까닭이다.
    host.error = ErrorCode::DependencyFailed;
    for (const GraphMenuQuery* query : {&hosted, &empty}) {
        checked = CheckGraphAction(*query, hostEntry, menu.env.allocator);
        CHECK(checked && checked.Value() == GraphActionBlock::CircularDependency);
    }

    host.error = ErrorCode::Busy;
    CHECK(BuildGraphActionCommands(hosted, entry, ids, menu.env.allocator, hostRefused).Error() ==
          ErrorCode::Busy);
    host.fails = false;
    host.schema = &GeneratedType<InstancedScale>::Schema();
    CHECK(BuildGraphActionCommands(hosted, entry, ids, menu.env.allocator, hostRefused).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(hostRefused.Size() == 0u);

    // 다른 schema의 Record는 InvalidArgument다(명령 없음).
    menu.schema.wrongRecord = true;
    GraphCommandList wrong(menu.env.allocator);
    CHECK(BuildGraphActionCommands(doc.Query({0.0f, 0.0f}), entry, ids, menu.env.allocator, wrong)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(wrong.Size() == 0u);

    // 속성 없는 종류는 hook을 부르지 않고 빈 속성이다.
    menu.schema.propertyCalls = 0;
    GraphActionEntry constant = Entry("Constant", "", "");
    constant.nodeType = menu.constant;
    GraphCommandList plain(menu.env.allocator);
    REQUIRE(BuildGraphActionCommands(doc.Query({0.0f, 0.0f}), constant, ids, menu.env.allocator,
                                     plain));
    CHECK(plain.View()[0].nodeData.properties.bytes.IsEmpty());
    CHECK(menu.schema.propertyCalls == 0u);
}
