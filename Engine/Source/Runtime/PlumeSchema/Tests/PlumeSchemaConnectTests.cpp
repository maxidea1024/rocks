#include "PlumeSchemaTestEnv.h"

#include <Core/Text/String.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphIdSource.h>
#include <NodeGraph/GraphMutator.h>
#include <Plume/PlumeTypeRegistry.h>
#include <PlumeSchema/PlumeConnectReason.h>
#include <PlumeSchema/PlumeCustomCodeNodeProperties.generated.h>
#include <PlumeSchema/PlumeGraphSchema.h>
#include <PlumeSchema/PlumeInputNodeProperties.generated.h>
#include <PlumeSchema/PlumeOutputNodeProperties.generated.h>
#include <PlumeSchema/PlumePinListProperties.generated.h>
#include <PlumeSchema/PlumePinType.h>

// PU3b 연결 판정 시험이다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.11.2·6.11.6절, UE
// FNiagaraTypeDefinition::TypesAreAssignable 엄격 모드): 규칙마다 양성·음성.
namespace plume_schema_connect_tests_file {

using namespace rocks;
using namespace plume_schema_test_env;

namespace {

constexpr StringView ConnectTestEnumName = "PlumeSchemaConnectMode";
constexpr StringView ConnectTestOtherEnumName = "PlumeSchemaConnectShape";

PlumeTypeId ConnectTestEnum(StringView name) noexcept {
    const PlumeEnumValue values[] = {{"First", 0}, {"Second", 1}};
    auto registered = PlumeTypeRegistry::RegisterEnum(name, values);
    if (!registered) {
        platform::Fatal("Plume schema connect test enum was not registered");
    }

    return registered.Value();
}

PlumePinTypeRef Plain(PlumeTypeId type) noexcept {
    return PlumePinTypeRef{type, false};
}

PlumePinTypeRef Static(PlumeTypeId type) noexcept {
    return PlumePinTypeRef{type, true};
}

// 그래프 입력 노드(출력 핀 "Output" 하나)다.
Guid AddSource(PlumeSchemaDocument& doc, StringView type, bool isStatic = false) noexcept {
    PlumeInputNodeProperties properties(doc.env.objects.ObjectAllocator());
    properties.name = doc.env.Intern("Value");
    properties.type = doc.env.Intern(type);
    properties.isStatic = isStatic;
    return doc.Add(PlumeNodeKind::Input, properties);
}

// 입력 핀 하나(키 "In")인 사용자 코드 노드다.
Guid AddSink(PlumeSchemaDocument& doc, StringView type, bool isStatic = false) noexcept {
    PlumeCustomCodeNodeProperties properties(doc.env.objects.ObjectAllocator());
    if (!properties.inputs.TryPushBack(doc.env.Pin("In", type, isStatic))) {
        platform::Fatal("Plume schema connect test pin was not added");
    }

    return doc.Add(PlumeNodeKind::CustomCode, properties);
}

nodegraph::ConnectVerdict Judge(PlumeSchemaEnv& env, StringView from, bool fromStatic,
                                StringView to, bool toStatic) noexcept {
    PlumeSchemaDocument doc(env);
    const Guid source = AddSource(doc, from, fromStatic);
    const Guid sink = AddSink(doc, to, toStatic);
    if (!doc.ready) {
        platform::Fatal("Plume schema connect test document was not built");
    }

    return JudgeConnect(doc, source, "Output", sink, "In");
}

uint32 Reason(PlumeConnectReason reason) noexcept {
    return static_cast<uint32>(reason);
}

} // namespace

TEST(PlumeSchema_AssignableTable) {
    const PlumeTypeId mode = ConnectTestEnum(ConnectTestEnumName);
    const PlumeTypeId shape = ConnectTestEnum(ConnectTestOtherEnumName);
    using Schema = PlumeGraphSchema;

    // 같은 타입.
    CHECK(Schema::Assignable(Plain(PlumeTypes::Vec3), Plain(PlumeTypes::Vec3)));
    CHECK(Schema::Assignable(Plain(mode), Plain(mode)));
    // enum 입력은 같은 enum에서만, enum 출력은 같은 enum 또는 비정적 int로.
    CHECK(!Schema::Assignable(Plain(mode), Plain(PlumeTypes::Int)));
    CHECK(!Schema::Assignable(Plain(mode), Plain(shape)));
    CHECK(Schema::Assignable(Plain(PlumeTypes::Int), Plain(mode)));
    CHECK(!Schema::Assignable(Static(PlumeTypes::Int), Plain(mode)));
    CHECK(!Schema::Assignable(Plain(PlumeTypes::Float), Plain(mode)));
    // 정적: 정적 → 정적·비정적, 비정적 → 정적은 거부, 기반이 다르면 거부.
    CHECK(Schema::Assignable(Static(PlumeTypes::Bool), Static(PlumeTypes::Bool)));
    CHECK(Schema::Assignable(Plain(PlumeTypes::Bool), Static(PlumeTypes::Bool)));
    CHECK(!Schema::Assignable(Static(PlumeTypes::Bool), Plain(PlumeTypes::Bool)));
    CHECK(Schema::Assignable(Plain(mode), Static(mode)));
    CHECK(!Schema::Assignable(Static(mode), Plain(mode)));
    CHECK(!Schema::Assignable(Plain(PlumeTypes::Float), Static(PlumeTypes::Int)));
    CHECK(!Schema::Assignable(Static(PlumeTypes::Int), Plain(PlumeTypes::Float)));
    // 정적 enum 출력 → 비정적 int 입력은 UE처럼 같은 기반(int)이라 된다.
    CHECK(Schema::Assignable(Plain(PlumeTypes::Int), Static(mode)));
    // 스칼라: int ↔ float, int ↔ bool만.
    CHECK(Schema::Assignable(Plain(PlumeTypes::Float), Plain(PlumeTypes::Int)));
    CHECK(Schema::Assignable(Plain(PlumeTypes::Int), Plain(PlumeTypes::Float)));
    CHECK(Schema::Assignable(Plain(PlumeTypes::Bool), Plain(PlumeTypes::Int)));
    CHECK(Schema::Assignable(Plain(PlumeTypes::Int), Plain(PlumeTypes::Bool)));
    CHECK(!Schema::Assignable(Plain(PlumeTypes::Float), Plain(PlumeTypes::Bool)));
    CHECK(!Schema::Assignable(Plain(PlumeTypes::Half), Plain(PlumeTypes::Float)));
    // color ↔ vec4.
    CHECK(Schema::Assignable(Plain(PlumeTypes::Color), Plain(PlumeTypes::Vec4)));
    CHECK(Schema::Assignable(Plain(PlumeTypes::Vec4), Plain(PlumeTypes::Color)));
    CHECK(!Schema::Assignable(Plain(PlumeTypes::Quat), Plain(PlumeTypes::Vec4)));
    // 엄격 모드: position ↔ vec3는 대입 불가.
    CHECK(!Schema::Assignable(Plain(PlumeTypes::Vec3), Plain(PlumeTypes::Position)));
    CHECK(!Schema::Assignable(Plain(PlumeTypes::Position), Plain(PlumeTypes::Vec3)));
    // genericNumeric ↔ 수치(enum·bool·matrix 제외).
    CHECK(Schema::Assignable(Plain(PlumeTypes::GenericNumeric), Plain(PlumeTypes::Quat)));
    CHECK(Schema::Assignable(Plain(PlumeTypes::Position), Plain(PlumeTypes::GenericNumeric)));
    CHECK(Schema::Assignable(Plain(PlumeTypes::GenericNumeric), Static(PlumeTypes::Int)));
    CHECK(!Schema::Assignable(Plain(PlumeTypes::GenericNumeric), Plain(PlumeTypes::Bool)));
    CHECK(!Schema::Assignable(Plain(PlumeTypes::GenericNumeric), Plain(PlumeTypes::Matrix)));
    CHECK(!Schema::Assignable(Plain(PlumeTypes::GenericNumeric), Plain(mode)));
    CHECK(!Schema::Assignable(Plain(mode), Plain(PlumeTypes::GenericNumeric)));
    // 일반 수치 핀이 풀릴 수 있는 타입(UE IsValidNumericInput): enum은 int 기반이라 된다(PUD119).
    CHECK(Schema::NumericInput(Plain(mode)));
    CHECK(Schema::NumericInput(Plain(PlumeTypes::Int)));
    CHECK(Schema::NumericInput(Plain(PlumeTypes::Position)));
    CHECK(!Schema::NumericInput(Static(mode)));
    CHECK(!Schema::NumericInput(Static(PlumeTypes::Float)));
    CHECK(!Schema::NumericInput(Plain(PlumeTypes::GenericNumeric)));
    CHECK(!Schema::NumericInput(Plain(PlumeTypes::Bool)));
    CHECK(!Schema::NumericInput(Plain(PlumeTypes::Matrix)));
    CHECK(!Schema::NumericInput(Plain(PlumeTypes::Texture)));
    // 객체 타입은 같은 타입끼리만.
    CHECK(Schema::Assignable(Plain(PlumeTypes::Texture), Plain(PlumeTypes::Texture)));
    CHECK(!Schema::Assignable(Plain(PlumeTypes::Texture), Plain(PlumeTypes::Object)));
    CHECK(!Schema::Assignable(Plain(PlumeTypes::DataPort), Plain(PlumeTypes::Float)));

    // 손실 표지는 int ↔ float·bool ↔ float·position ↔ vec3다.
    CHECK(Schema::Lossy(Plain(PlumeTypes::Int), Plain(PlumeTypes::Float)));
    CHECK(Schema::Lossy(Plain(PlumeTypes::Float), Plain(PlumeTypes::Int)));
    CHECK(Schema::Lossy(Plain(PlumeTypes::Bool), Plain(PlumeTypes::Float)));
    CHECK(Schema::Lossy(Plain(PlumeTypes::Position), Plain(PlumeTypes::Vec3)));
    CHECK(!Schema::Lossy(Plain(PlumeTypes::Int), Plain(PlumeTypes::Bool)));
    CHECK(!Schema::Lossy(Plain(PlumeTypes::Color), Plain(PlumeTypes::Vec4)));
}

TEST(PlumeSchema_ConnectVerdicts) {
    PlumeSchemaEnv env;
    REQUIRE(env.ready);
    ConnectTestEnum(ConnectTestEnumName);

    // 같은 타입은 연결.
    nodegraph::ConnectVerdict same = Judge(env, "vec3", false, "vec3", false);
    CHECK(same.action == nodegraph::ConnectAction::Make);
    CHECK(same.reasonCode == 0);
    // int → float는 연결하고 손실 경고를 단다.
    nodegraph::ConnectVerdict lossy = Judge(env, "int", false, "float", false);
    CHECK(lossy.action == nodegraph::ConnectAction::Make);
    CHECK(lossy.reasonCode == Reason(PlumeConnectReason::LossyConversion));
    // color → vec4는 경고 없이 연결.
    nodegraph::ConnectVerdict color = Judge(env, "color", false, "vec4", false);
    CHECK(color.action == nodegraph::ConnectAction::Make);
    CHECK(color.reasonCode == 0);
    // enum → int 연결, int → enum은 변환 노드.
    CHECK(Judge(env, ConnectTestEnumName, false, "int", false).action ==
          nodegraph::ConnectAction::Make);
    nodegraph::ConnectVerdict toEnum = Judge(env, "int", false, ConnectTestEnumName, false);
    CHECK(toEnum.action == nodegraph::ConnectAction::MakeWithConversion);
    // position → vec3는 엄격 모드라 자동 변환 노드를 끼운다.
    nodegraph::ConnectVerdict position = Judge(env, "position", false, "vec3", false);
    CHECK(position.action == nodegraph::ConnectAction::MakeWithConversion);
    CHECK(position.conversionNodeType == env.Intern("Plume.AutoConvert"));
    CHECK(position.reasonCode == Reason(PlumeConnectReason::ConversionInserted));
    // genericNumeric 입력은 수치를 받는다.
    CHECK(Judge(env, "quat", false, "genericNumeric", false).action ==
          nodegraph::ConnectAction::Make);
    // 정적 → 비정적은 연결, 비정적 → 정적은 대입 불가이고 정적이 끼므로 거부.
    CHECK(Judge(env, "bool", true, "bool", false).action == nodegraph::ConnectAction::Make);
    nodegraph::ConnectVerdict toStatic = Judge(env, "bool", false, "bool", true);
    CHECK(toStatic.action == nodegraph::ConnectAction::Deny);
    CHECK(toStatic.reasonCode == Reason(PlumeConnectReason::TypeMismatch));
    nodegraph::ConnectVerdict staticFloat = Judge(env, "int", true, "float", false);
    CHECK(staticFloat.action == nodegraph::ConnectAction::Deny);
    CHECK(staticFloat.reasonCode == Reason(PlumeConnectReason::TypeMismatch));
    // 객체 입력은 변환하지 않는다.
    nodegraph::ConnectVerdict object = Judge(env, "material", false, "texture", false);
    CHECK(object.action == nodegraph::ConnectAction::Deny);
    CHECK(object.reasonCode == Reason(PlumeConnectReason::TypeMismatch));
    // 출력만 객체면 UE처럼 변환 노드를 끼운다(입력 쪽 객체·정적만 막는다).
    nodegraph::ConnectVerdict objectOut = Judge(env, "texture", false, "float", false);
    CHECK(objectOut.action == nodegraph::ConnectAction::MakeWithConversion);
    CHECK(objectOut.reasonCode == Reason(PlumeConnectReason::ConversionInserted));
    // 매개변수 맵은 매개변수 맵끼리만.
    CHECK(Judge(env, "parameterMap", false, "parameterMap", false).action ==
          nodegraph::ConnectAction::Make);
    nodegraph::ConnectVerdict mapHalf = Judge(env, "parameterMap", false, "float", false);
    CHECK(mapHalf.action == nodegraph::ConnectAction::Deny);
    CHECK(mapHalf.reasonCode == Reason(PlumeConnectReason::TypeMismatch));
    CHECK(Judge(env, "float", false, "parameterMap", false).action ==
          nodegraph::ConnectAction::Deny);
}

TEST(PlumeSchema_ConnectStructuralRules) {
    PlumeSchemaEnv env;
    REQUIRE(env.ready);
    PlumeSchemaDocument doc(env);
    const Guid first = AddSource(doc, "float");
    const Guid second = AddSource(doc, "float");
    const Guid sink = AddSink(doc, "float");

    // MapGet 기본값 핀은 연결을 받는다(Custom 기본값 모드 — 06.12.17 PUD107). 엔진 매개변수
    // 기본값 핀만 막는다(첫 마디 Engine, 대소문자 무시 — UE SynchronizeDefaultInputPin).
    PlumePinListProperties getProperties(env.objects.ObjectAllocator());
    REQUIRE(getProperties.outputs.TryPushBack(env.Pin("Particles.Age", "float")));
    REQUIRE(getProperties.outputs.TryPushBack(env.Pin("Engine.DeltaTime", "float")));
    REQUIRE(getProperties.outputs.TryPushBack(env.Pin("ENGINE.Owner.Scale", "float")));
    REQUIRE(getProperties.outputs.TryPushBack(env.Pin("EngineX.Value", "float")));
    const Guid get = doc.Add(PlumeNodeKind::MapGet, getProperties);
    REQUIRE(doc.ready);
    CHECK(JudgeConnect(doc, first, "Output", get, "Particles.Age Default").action ==
          nodegraph::ConnectAction::Make);
    CHECK(JudgeConnect(doc, first, "Output", get, "EngineX.Value Default").action ==
          nodegraph::ConnectAction::Make);
    nodegraph::ConnectVerdict engineDefault =
        JudgeConnect(doc, first, "Output", get, "Engine.DeltaTime Default");
    CHECK(engineDefault.action == nodegraph::ConnectAction::Deny);
    CHECK(engineDefault.reasonCode == Reason(PlumeConnectReason::NotConnectable));
    nodegraph::ConnectVerdict upperDefault =
        JudgeConnect(doc, first, "Output", get, "ENGINE.Owner.Scale Default");
    CHECK(upperDefault.action == nodegraph::ConnectAction::Deny);
    CHECK(upperDefault.reasonCode == Reason(PlumeConnectReason::NotConnectable));

    // 입력 핀이 차 있으면 바꾸기다.
    CHECK(JudgeConnect(doc, first, "Output", sink, "In").action == nodegraph::ConnectAction::Make);
    doc.Connect(first, "Output", sink, "In");
    CHECK(JudgeConnect(doc, second, "Output", sink, "In").action ==
          nodegraph::ConnectAction::MakeReplacingInput);

    // 순환은 거부한다: sink 출력을 first 쪽으로 되돌리는 대신 두 사용자 코드 노드로 고리를 만든다.
    PlumeCustomCodeNodeProperties loopProperties(env.objects.ObjectAllocator());
    REQUIRE(loopProperties.inputs.TryPushBack(env.Pin("In", "float")));
    REQUIRE(loopProperties.outputs.TryPushBack(env.Pin("Out", "float")));
    const Guid loopA = doc.Add(PlumeNodeKind::CustomCode, loopProperties);
    const Guid loopB = doc.Add(PlumeNodeKind::CustomCode, loopProperties);
    REQUIRE(doc.ready);
    doc.Connect(loopA, "Out", loopB, "In");
    nodegraph::ConnectVerdict cycle = JudgeConnect(doc, loopB, "Out", loopA, "In");
    CHECK(cycle.action == nodegraph::ConnectAction::Deny);
    CHECK(cycle.reasonCode == Reason(PlumeConnectReason::Cycle));
    // 같은 노드 두 핀은 거부한다.
    CHECK(JudgeConnect(doc, loopA, "Out", loopA, "In").action == nodegraph::ConnectAction::Deny);

    // 자동 변환 노드(wildcard)는 공통 규칙으로 잇는다.
    const Guid convert = doc.Add(PlumeNodeKind::AutoConvert);
    REQUIRE(doc.ready);
    CHECK(JudgeConnect(doc, second, "Output", convert, "In").action ==
          nodegraph::ConnectAction::Make);
    CHECK(JudgeConnect(doc, convert, "Out", sink, "In").action ==
          nodegraph::ConnectAction::MakeReplacingInput);
}

TEST(PlumeSchema_ConnectUnknownUserType) {
    PlumeSchemaEnv env;
    REQUIRE(env.ready);
    PlumeSchemaDocument doc(env);
    const Guid source = AddSource(doc, "float");
    const Guid sink = AddSink(doc, "float");
    REQUIRE(doc.ready);
    nodegraph::PinList sourcePins(env.allocator);
    nodegraph::PinList sinkPins(env.allocator);
    REQUIRE(doc.Pins(source, sourcePins));
    REQUIRE(doc.Pins(sink, sinkPins));

    // 등록되지 않은 사용자 자리·정적이 될 수 없는 정적 자리는 모르는 타입이다.
    nodegraph::PinDescriptor unknownOut = sourcePins.View()[0];
    unknownOut.type = PlumeTypes::FirstUserId + PlumeTypes::MaxUserTypes - 1;
    nodegraph::ConnectQuery query;
    query.graph = &doc.Main();
    query.from = nodegraph::PinRef{source, unknownOut.key};
    query.to = nodegraph::PinRef{sink, sinkPins.View()[0].key};
    query.fromPin = &unknownOut;
    query.toPin = &sinkPins.View()[0];
    const nodegraph::GraphReadView view(doc.document, env.registry);
    nodegraph::ConnectVerdict unknown = env.catalog.Schema().CanConnect(view, query);
    CHECK(unknown.action == nodegraph::ConnectAction::Deny);
    CHECK(unknown.reasonCode == Reason(PlumeConnectReason::UnknownType));
    unknownOut.type = PlumePinType(PlumeTypes::Float, true);
    CHECK(env.catalog.Schema().CanConnect(view, query).reasonCode ==
          Reason(PlumeConnectReason::UnknownType));

    // 핀 서술이 없으면 거부한다.
    query.fromPin = nullptr;
    CHECK(env.catalog.Schema().CanConnect(view, query).action == nodegraph::ConnectAction::Deny);
}

TEST(PlumeSchema_PinTypeStoredNames) {
    PlumeSchemaEnv env;
    REQUIRE(env.ready);
    const PlumeTypeId mode = ConnectTestEnum(ConnectTestEnumName);
    const nodegraph::GraphSchema& schema = env.catalog.Schema();
    String name(env.allocator);

    // 사용자 타입은 번호가 아니라 등록표 이름으로 저장한다(세션마다 같은 이름).
    REQUIRE(schema.PinTypeStoredName(PlumePinType(mode, true), name));
    CHECK(name.View() == "static PlumeSchemaConnectMode");
    CHECK(schema.FindPinTypeByStoredName(name.View()) == PlumePinType(mode, true));
    REQUIRE(schema.PinTypeStoredName(PlumePinType(PlumeTypes::Vec3, false), name));
    CHECK(name.View() == "vec3");
    CHECK(schema.FindPinTypeByStoredName("VEC3") == PlumePinType(PlumeTypes::Vec3, false));
    CHECK(schema.FindPinTypeByStoredName("plumeschemaconnectmode") == PlumePinType(mode, false));
    // 모르는 이름·정적이 될 수 없는 정적·표 자리 이름·빈 이름은 풀리지 않는다.
    CHECK(schema.FindPinTypeByStoredName("NoSuchType") == nodegraph::UnresolvedPinType);
    CHECK(schema.FindPinTypeByStoredName("static float") == nodegraph::UnresolvedPinType);
    CHECK(schema.FindPinTypeByStoredName("user#256") == nodegraph::UnresolvedPinType);
    CHECK(schema.FindPinTypeByStoredName("static ") == nodegraph::UnresolvedPinType);
    CHECK(schema.FindPinTypeByStoredName("") == nodegraph::UnresolvedPinType);
    // 모르는 id는 빈 이름이다.
    REQUIRE(schema.PinTypeStoredName(nodegraph::UnresolvedPinType, name));
    CHECK(name.View().IsEmpty());
    REQUIRE(schema.PinTypeStoredName(PlumeTypes::FirstUserId + PlumeTypes::MaxUserTypes - 1, name));
    CHECK(name.View().IsEmpty());

    // 접은 그래프 경계 핀은 저장 이름으로 핀 타입을 푼다(NodeGraph 10장).
    PlumeSchemaDocument doc(env);
    const Guid input = doc.Add(PlumeNodeKind::Input);
    REQUIRE(doc.ready);
    nodegraph::GraphNode* boundaryNode = doc.Find(input);
    REQUIRE(boundaryNode != nullptr);
    boundaryNode->type = env.Intern(nodegraph::GraphInputNodeTypeName);
    boundaryNode->typeSchemaVersion = 1;
    nodegraph::GraphBoundaryPin pin;
    pin.key = env.Intern("In0");
    pin.type = env.Intern("static PlumeSchemaConnectMode");
    REQUIRE(doc.Main().inputs.TryPushBack(pin));
    pin.key = env.Intern("In1");
    pin.type = env.Intern("NoSuchType");
    REQUIRE(doc.Main().inputs.TryPushBack(pin));
    nodegraph::PinList pins(env.allocator);
    REQUIRE(doc.Pins(input, pins));
    REQUIRE(pins.Size() == 2);
    CHECK(pins.View()[0].type == PlumePinType(mode, true));
    CHECK(pins.View()[1].type == nodegraph::UnresolvedPinType);
}

TEST(PlumeSchema_ConnectInsertsAutoConvert) {
    PlumeSchemaEnv env;
    REQUIRE(env.ready);
    PlumeSchemaDocument doc(env);
    const Guid source = AddSource(doc, "position");
    const Guid sink = AddSink(doc, "vec3");
    REQUIRE(doc.ready);

    // 배치는 노드마다 하나다(GI6).
    nodegraph::GraphDocumentLayout layout(env.allocator);
    nodegraph::GraphLayout graphLayout(env.allocator);
    graphLayout.graph = PlumeSchemaMainGraphId;
    for (const nodegraph::GraphNode& node : doc.Main().nodes) {
        nodegraph::NodeLayout nodeLayout(env.allocator);
        nodeLayout.node = node.id;
        REQUIRE(graphLayout.nodes.TryPushBack(Move(nodeLayout)));
    }

    REQUIRE(layout.graphs.TryPushBack(Move(graphLayout)));
    nodegraph::SeededGraphIdSource ids(PlumeSchemaNodeIdHigh, PlumeSchemaMainGraphId);
    nodegraph::GraphMutator mutator(doc.document, layout, env.registry, ids);
    REQUIRE(mutator.Initialize());

    // position → vec3는 엄격 모드라 자동 변환 노드가 사이에 들어간다.
    nodegraph::GraphCommandList commands(env.allocator);
    nodegraph::GraphEdge edge;
    edge.fromNode = source;
    edge.fromPin = env.Intern("Output");
    edge.toNode = sink;
    edge.toPin = env.Intern("In");
    REQUIRE(commands.Connect(PlumeSchemaMainGraphId, edge));
    nodegraph::GraphCommandFailure failure;
    auto patch = mutator.Execute(1, mutator.Revision(), commands, &failure);
    REQUIRE(patch);
    REQUIRE(doc.Main().nodes.Size() == 3);
    const nodegraph::GraphNode* convert = nullptr;
    for (const nodegraph::GraphNode& node : doc.Main().nodes) {
        if (node.type == env.Intern("Plume.AutoConvert")) {
            convert = &node;
        }
    }

    REQUIRE(convert != nullptr);
    REQUIRE(doc.Main().edges.Size() == 2);
    bool intoConvert = false;
    bool outOfConvert = false;
    for (const nodegraph::GraphEdge& added : doc.Main().edges) {
        intoConvert = intoConvert || (added.fromNode == source && added.toNode == convert->id &&
                                      added.toPin == env.Intern("In"));
        outOfConvert = outOfConvert || (added.fromNode == convert->id && added.toNode == sink &&
                                        added.fromPin == env.Intern("Out"));
    }

    CHECK(intoConvert);
    CHECK(outOfConvert);
}

} // namespace plume_schema_connect_tests_file
