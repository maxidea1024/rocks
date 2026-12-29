#include "PlumeSchemaTestEnv.h"

#include <Base/InitializerList.h>
#include <Core/Text/String.h>
#include <NodeGraph/GraphClone.h>
#include <NodeGraph/NodePropertyReader.h>
#include <Platform/Memory.h>
#include <Plume/PlumeTypeRegistry.h>
#include <PlumeSchema/PlumeCallNodeProperties.generated.h>
#include <PlumeSchema/PlumeCustomCodeNodeProperties.generated.h>
#include <PlumeSchema/PlumeInputNodeProperties.generated.h>
#include <PlumeSchema/PlumePinType.h>
#include <PlumeSchema/PlumePinValue.generated.h>
#include <PlumeSchema/PlumePortCalls.h>
#include <PlumeSchema/PlumeGraphSchema.h>
#include <PlumeTestFixtures/PlumeCompilerTestLogs.h>
#include <PlumeTestFixtures/PlumeFixturePorts.h>
#include <TestSupport/NFailAllocator.h>

// PU8a 포트 함수 호출 노드 시험이다(Docs/Design/Plume/09-DataPorts/09.7-Pu8aPortFoundation.ko.md
// 9.7.4·9.7.7절): 서술에서 만든 핀·기본값, 포트 핀 연결, 판 올림(key 바꿈·고아 핀·결과 넷).
namespace plume_schema_port_tests_file {

using namespace rocks;
using namespace plume_schema_test_env;

namespace {

const PlumeGraphPin* FindPin(PlumeSchemaEnv& env, const Array<PlumeGraphPin>& pins,
                             StringView name) noexcept {
    const Name key = env.Intern(name);
    for (const PlumeGraphPin& pin : pins) {
        if (pin.name == key) {
            return &pin;
        }
    }

    return nullptr;
}

bool PinIs(PlumeSchemaEnv& env, const PlumeGraphPin& pin, StringView name,
           StringView type) noexcept {
    return pin.name == env.Intern(name) && pin.type == env.Intern(type) && !pin.isStatic;
}

// PlumePinValue Record의 값 byte다(읽지 못하면 빈 Span).
Span<const uint8> PinValueBytes(SystemAllocator& scratch, const Array<uint8>& record) noexcept {
    auto reader = nodegraph::NodePropertyReader::Open(scratch, record.View(),
                                                      GeneratedType<PlumePinValue>::Schema());
    if (!reader) {
        return Span<const uint8>();
    }

    auto bytes = reader.Value().ReadBytes("value");
    return bytes ? bytes.Value() : Span<const uint8>();
}

template <class T>
bool PinValueIs(const Array<uint8>& record, T expected) noexcept {
    SystemAllocator scratch;
    const Span<const uint8> bytes = PinValueBytes(scratch, record);
    if (bytes.Size() != sizeof(T)) {
        return false;
    }

    T value{};
    platform::MemoryCopy(&value, bytes.Data(), sizeof(T));
    return value == expected;
}

// float 하나 PlumePinValue Record다.
Array<uint8> FloatValue(PlumeSchemaEnv& env, float value) noexcept {
    PlumePinValue pin(env.allocator);
    if (!pin.value.TryAppend(
            Span<const uint8>(reinterpret_cast<const uint8*>(&value), sizeof(value)))) {
        platform::Fatal("Plume schema port test value was not built");
    }

    return env.Save(pin);
}

Guid AddInput(PlumeSchemaDocument& doc, StringView name, StringView type) noexcept {
    PlumeInputNodeProperties properties(doc.env.objects.ObjectAllocator());
    properties.name = doc.env.Intern(name);
    properties.type = doc.env.Intern(type);
    return doc.Add(PlumeNodeKind::Input, properties);
}

Guid AddSink(PlumeSchemaDocument& doc, StringView type) noexcept {
    PlumeCustomCodeNodeProperties properties(doc.env.objects.ObjectAllocator());
    if (!properties.inputs.TryPushBack(doc.env.Pin("In", type))) {
        platform::Fatal("Plume schema port test pin was not added");
    }

    return doc.Add(PlumeNodeKind::CustomCode, properties);
}

nodegraph::ConnectAction PortJudge(PlumeSchemaEnv& env, StringView from, StringView to) noexcept {
    PlumeSchemaDocument doc(env);
    const Guid source = AddInput(doc, "Port", from);
    const Guid sink = AddSink(doc, to);
    if (!doc.ready) {
        platform::Fatal("Plume schema port test document was not built");
    }

    return JudgeConnect(doc, source, "Output", sink, "In").action;
}

// 포트 함수 호출 노드다(핀 목록은 pins, 판은 version).
Guid AddPortCall(PlumeSchemaDocument& doc, StringView portType, StringView function, uint32 version,
                 std::initializer_list<PlumeGraphPin> inputs,
                 std::initializer_list<PlumeGraphPin> outputs) noexcept {
    PlumeCallNodeProperties properties(doc.env.objects.ObjectAllocator());
    properties.name = doc.env.Intern(function);
    properties.portType = doc.env.Intern(portType);
    properties.function = doc.env.Intern(function);
    properties.functionVersion = version;
    for (const PlumeGraphPin& pin : inputs) {
        (void)properties.inputs.TryPushBack(pin);
    }

    for (const PlumeGraphPin& pin : outputs) {
        (void)properties.outputs.TryPushBack(pin);
    }

    return doc.Add(PlumeNodeKind::Call, properties);
}

void SetValue(PlumeSchemaDocument& doc, Guid node, StringView pin, float value) noexcept {
    nodegraph::PinValueEntry entry(doc.env.allocator);
    entry.pin = doc.env.Intern(pin);
    Array<uint8> record = FloatValue(doc.env, value);
    if (!entry.value.bytes.TryAppend(record.View()) ||
        !doc.Find(node)->inputDefaults.TryPushBack(Move(entry))) {
        platform::Fatal("Plume schema port test value was not set");
    }
}

const nodegraph::GraphEdge* FindEdge(PlumeSchemaDocument& doc, Guid from, StringView fromPin,
                                     Guid to, StringView toPin) noexcept {
    for (const nodegraph::GraphEdge& edge : doc.Main().edges) {
        if (edge.fromNode == from && edge.fromPin == doc.env.Intern(fromPin) && edge.toNode == to &&
            edge.toPin == doc.env.Intern(toPin)) {
            return &edge;
        }
    }

    return nullptr;
}

const PlumePortUpgradeEntry* FindEntry(const Array<PlumePortUpgradeEntry>& entries,
                                       Guid node) noexcept {
    for (const PlumePortUpgradeEntry& entry : entries) {
        if (entry.node == node) {
            return &entry;
        }
    }

    return nullptr;
}

// 노드 속성을 읽는다(실패하면 Fatal).
void LoadCall(PlumeSchemaEnv& env, const nodegraph::GraphNode& node,
              PlumeCallNodeProperties& out) noexcept {
    auto lease =
        env.types.AcquireValueType(GeneratedType<PlumeCallNodeProperties>::Id(), TypeKind::Struct);
    if (!lease || !LoadStructRecord(env.allocator, env.objects, env.objects.OwnerAccess(),
                                    node.properties.bytes.View(), lease.Value(), &out)) {
        platform::Fatal("Plume schema port test call properties were not loaded");
    }
}

} // namespace

TEST(PlumeSchema_PortCallPins) {
    const PlumeFixturePortTypes ports = PlumeEnsureFixturePorts();
    PlumeSchemaEnv env;
    REQUIRE(env.ready);
    PlumePortCallPins pins(env.allocator);

    // 순수 함수: [멤버 포트 핀, 서명 입력] → [서명 출력], 입력 기본값.
    REQUIRE(PlumeMakePortCallPins(ports.port, "Scale", env.objects, pins));
    REQUIRE(pins.inputs.Size() == 2);
    CHECK(PinIs(env, pins.inputs[0], "Fixture", "PlumeFixturePort"));
    CHECK(PinIs(env, pins.inputs[1], "value", "float"));
    REQUIRE(pins.outputs.Size() == 1);
    CHECK(PinIs(env, pins.outputs[0], "result", "float"));
    REQUIRE(pins.inputDefaults.Size() == 1);
    CHECK(pins.inputDefaults[0].pin == env.Intern("value"));
    CHECK(PinValueIs(pins.inputDefaults[0].value.bytes, 2.0f));

    // RequiresExecPin: 맵 핀 Source·Dest가 맨 앞이다.
    REQUIRE(PlumeMakePortCallPins(ports.port, "Emit", env.objects, pins));
    REQUIRE(pins.inputs.Size() == 3);
    CHECK(PinIs(env, pins.inputs[0], "Source", "parameterMap"));
    CHECK(PinIs(env, pins.inputs[1], "Fixture", "PlumeFixturePort"));
    CHECK(PinIs(env, pins.inputs[2], "count", "int"));
    REQUIRE(pins.outputs.Size() == 1);
    CHECK(PinIs(env, pins.outputs[0], "Dest", "parameterMap"));
    REQUIRE(pins.inputDefaults.Size() == 1);
    CHECK(PinValueIs(pins.inputDefaults[0].value.bytes, int32{1}));

    // 같은 이름 입출력: 노드 핀 key는 "value"와 "value#Out"이다.
    REQUIRE(PlumeMakePortCallPins(ports.port, "Echo", env.objects, pins));
    CHECK(pins.inputDefaults.IsEmpty());
    PlumeSchemaDocument doc(env);
    PlumeCallNodeProperties echo(env.objects.ObjectAllocator());
    echo.portType = env.Intern("PlumeFixturePort");
    echo.function = env.Intern("Echo");
    echo.inputs = Move(pins.inputs);
    echo.outputs = Move(pins.outputs);
    const Guid echoNode = doc.Add(PlumeNodeKind::Call, echo);
    REQUIRE(doc.ready);
    nodegraph::PinList list(env.allocator);
    REQUIRE(doc.Pins(echoNode, list));
    const nodegraph::PinDescriptor* member = list.Find(env.Intern("Fixture"));
    REQUIRE(member != nullptr);
    CHECK(member->type == PlumePinType(ports.port, false));
    const nodegraph::PinDescriptor* in = list.Find(env.Intern("value"));
    const nodegraph::PinDescriptor* out = list.Find(env.Intern("value#Out"));
    REQUIRE((in != nullptr && out != nullptr));
    CHECK(in->direction == nodegraph::PinDirection::Input);
    CHECK(out->direction == nodegraph::PinDirection::Output);

    // 포트 아님·함수 없음(대소문자 구별): 오류와 빈 결과.
    REQUIRE(PlumeMakePortCallPins(ports.port, "Scale", env.objects, pins));
    auto notPort = PlumeMakePortCallPins(PlumeTypes::Float, "Scale", env.objects, pins);
    REQUIRE(!notPort);
    CHECK(notPort.Error() == ErrorCode::InvalidArgument);
    CHECK((pins.inputs.IsEmpty() && pins.outputs.IsEmpty() && pins.inputDefaults.IsEmpty()));
    auto missing = PlumeMakePortCallPins(ports.port, "scale", env.objects, pins);
    REQUIRE(!missing);
    CHECK(missing.Error() == ErrorCode::NotFound);

    // 할당 실패: OutOfMemory와 빈 결과.
    test::NFailAllocator failing(env.allocator);
    PlumePortCallPins failingPins(failing);
    for (uint64 attempt = 1; attempt <= 3; ++attempt) {
        failing.FailOnAttempt(attempt);
        auto made = PlumeMakePortCallPins(ports.port, "Emit", env.objects, failingPins);
        failing.DisableFailure();
        REQUIRE(!made);
        CHECK(made.Error() == ErrorCode::OutOfMemory);
        CHECK((failingPins.inputs.IsEmpty() && failingPins.outputs.IsEmpty() &&
               failingPins.inputDefaults.IsEmpty()));
    }
}

TEST(PlumeSchema_PortConnect) {
    const PlumeFixturePortTypes ports = PlumeEnsureFixturePorts();
    PlumeSchemaEnv env;
    REQUIRE(env.ready);
    // 포트 핀 타입은 포트 타입 이름으로 저장하고 그 이름으로 찾는다.
    const nodegraph::GraphSchema& schema = env.catalog.Schema();
    String stored(env.allocator);
    REQUIRE(schema.PinTypeStoredName(PlumePinType(ports.port, false), stored));
    CHECK(stored.View() == "PlumeFixturePort");
    CHECK(schema.FindPinTypeByStoredName(stored.View()) == PlumePinType(ports.port, false));
    CHECK(schema.FindPinTypeByStoredName("plumefixtureotherport") ==
          PlumePinType(ports.other, false));

    // 같은 포트 타입끼리만 잇는다(UE class 비교).
    CHECK(PortJudge(env, "PlumeFixturePort", "PlumeFixturePort") == nodegraph::ConnectAction::Make);
    CHECK(PortJudge(env, "PlumeFixturePort", "PlumeFixtureOtherPort") ==
          nodegraph::ConnectAction::Deny);
    CHECK(PortJudge(env, "PlumeFixturePort", "dataPort") == nodegraph::ConnectAction::Deny);
    CHECK(PortJudge(env, "dataPort", "PlumeFixturePort") == nodegraph::ConnectAction::Deny);
    // 입력이 포트면 막는다. 출력 쪽 포트는 UE처럼 막지 않고 자동 변환 노드를 끼운다(UE
    // CanCreateConnection — 변환은 컴파일이 UnsupportedType으로 알린다, 09.8.2절).
    CHECK(PortJudge(env, "int", "PlumeFixturePort") == nodegraph::ConnectAction::Deny);
    CHECK(PortJudge(env, "PlumeFixturePort", "float") ==
          nodegraph::ConnectAction::MakeWithConversion);
}

TEST(PlumeSchema_PortCallUpgrade) {
    (void)PlumeEnsureFixturePorts();
    PlumeSchemaEnv env;
    REQUIRE(env.ready);
    PlumeSchemaDocument doc(env);
    const PlumeGraphPin fixture = env.Pin("Fixture", "PlumeFixturePort");

    // Scale 판 0: 입력 in(→ value), 판 0에만 있던 gone.
    const Guid port = AddInput(doc, "Port", "PlumeFixturePort");
    const Guid number = AddInput(doc, "Number", "float");
    const Guid extra = AddInput(doc, "Extra", "float");
    const Guid scale = AddPortCall(doc, "PlumeFixturePort", "Scale", 0,
                                   {fixture, env.Pin("in", "float"), env.Pin("gone", "float")},
                                   {env.Pin("result", "float")});
    const Guid sink = AddSink(doc, "float");
    SetValue(doc, scale, "in", 5.0f);
    SetValue(doc, scale, "gone", 7.0f);
    doc.Connect(port, "Output", scale, "Fixture");
    doc.Connect(number, "Output", scale, "in");
    doc.Connect(extra, "Output", scale, "gone");
    doc.Connect(scale, "result", sink, "In");
    // 같은 판·높은 판·갱신 없는 판(fixture 갱신이 Echo를 올리지 못함·Other는 갱신 함수 없음).
    const Guid current = AddPortCall(doc, "PlumeFixturePort", "Scale", 1, {fixture}, {});
    const Guid newer = AddPortCall(doc, "PlumeFixturePort", "Scale", 5, {fixture}, {});
    const Guid echo = AddPortCall(doc, "PlumeFixturePort", "Echo", 0, {fixture}, {});
    const Guid other = AddPortCall(doc, "PlumeFixtureOtherPort", "Value", 0,
                                   {env.Pin("Other", "PlumeFixtureOtherPort")}, {});
    // 모르는 포트 함수는 건너뛴다(컴파일 오류 — PU8b).
    const Guid unknown = AddPortCall(doc, "PlumeFixturePort", "Missing", 0, {fixture}, {});
    REQUIRE(doc.ready);

    Array<PlumePortUpgradeEntry> results(env.allocator);
    REQUIRE(PlumeUpgradePortCalls(doc.document, env.objects, env.allocator, results));
    CHECK(results.Size() == 5);
    const PlumePortUpgradeEntry* upgraded = FindEntry(results, scale);
    REQUIRE(upgraded != nullptr);
    CHECK(upgraded->result == PlumePortUpgradeResult::Upgraded);
    CHECK(upgraded->graph == PlumeSchemaMainGraphId);
    CHECK((upgraded->fromVersion == 0 && upgraded->toVersion == 1));
    REQUIRE(FindEntry(results, current) != nullptr);
    CHECK(FindEntry(results, current)->result == PlumePortUpgradeResult::AlreadyCurrent);
    REQUIRE(FindEntry(results, newer) != nullptr);
    CHECK(FindEntry(results, newer)->result == PlumePortUpgradeResult::Newer);
    CHECK(FindEntry(results, newer)->fromVersion == 5);
    REQUIRE(FindEntry(results, echo) != nullptr);
    CHECK(FindEntry(results, echo)->result == PlumePortUpgradeResult::NoUpgrade);
    REQUIRE(FindEntry(results, other) != nullptr);
    CHECK(FindEntry(results, other)->result == PlumePortUpgradeResult::NoUpgrade);
    CHECK(FindEntry(results, unknown) == nullptr);

    // 올린 노드: 서술 핀·판, 간선 in → value, 사용자 값은 새 key로, gone은 고아 핀(값·간선 보존).
    const nodegraph::GraphNode* node = doc.Find(scale);
    REQUIRE(node != nullptr);
    PlumeCallNodeProperties properties(env.objects.ObjectAllocator());
    LoadCall(env, *node, properties);
    CHECK(properties.functionVersion == 1);
    REQUIRE(properties.inputs.Size() == 2);
    CHECK(FindPin(env, properties.inputs, "value") != nullptr);
    CHECK(FindPin(env, properties.inputs, "in") == nullptr);
    CHECK(FindPin(env, properties.outputs, "result") != nullptr);
    CHECK(FindEdge(doc, number, "Output", scale, "value") != nullptr);
    CHECK(FindEdge(doc, number, "Output", scale, "in") == nullptr);
    CHECK(FindEdge(doc, extra, "Output", scale, "gone") != nullptr);
    CHECK(FindEdge(doc, port, "Output", scale, "Fixture") != nullptr);
    CHECK(FindEdge(doc, scale, "result", sink, "In") != nullptr);
    REQUIRE(node->inputDefaults.Size() == 1);
    CHECK(node->inputDefaults[0].pin == env.Intern("value"));
    CHECK(PinValueIs(node->inputDefaults[0].value.bytes, 5.0f));
    REQUIRE(node->retainedPins.Size() == 1);
    CHECK(node->retainedPins[0].key == env.Intern("gone"));
    CHECK(node->retainedPins[0].direction == nodegraph::PinDirection::Input);
    CHECK(node->retainedPins[0].lastType == PlumePinType(PlumeTypes::Float, false));
    CHECK(PinValueIs(node->retainedPins[0].value.bytes, 7.0f));

    // 갱신하지 않은 노드는 판 그대로다.
    PlumeCallNodeProperties newerProperties(env.objects.ObjectAllocator());
    LoadCall(env, *doc.Find(newer), newerProperties);
    CHECK(newerProperties.functionVersion == 5);

    // 다시 부르면 올릴 노드가 없다(AlreadyCurrent).
    REQUIRE(PlumeUpgradePortCalls(doc.document, env.objects, env.allocator, results));
    REQUIRE(FindEntry(results, scale) != nullptr);
    CHECK(FindEntry(results, scale)->result == PlumePortUpgradeResult::AlreadyCurrent);

    // 할당 실패: 문서 사본·적용·정규화·결과 어디서 실패해도 문서는 그대로, 결과는 빈다. 문서·
    // scratch·결과가 모두 실패하는 allocator를 쓰고 성공할 때까지 실패 자리를 옮긴다.
    PlumeSchemaDocument source(env);
    const Guid failingScale =
        AddPortCall(source, "PlumeFixturePort", "Scale", 0, {fixture, env.Pin("in", "float")}, {});
    const Guid failingInput = AddInput(source, "Number", "float");
    SetValue(source, failingScale, "in", 4.0f);
    source.Connect(failingInput, "Output", failingScale, "in");
    REQUIRE(source.ready);
    test::NFailAllocator failing(env.allocator);
    constexpr uint64 MaxAttempts = 4096;
    bool succeeded = false;
    for (uint64 attempt = 1; attempt <= MaxAttempts && !succeeded; ++attempt) {
        nodegraph::GraphDocument document(failing);
        REQUIRE(nodegraph::CloneGraphDocument(source.document, document));
        Array<PlumePortUpgradeEntry> failingResults(failing);
        failing.FailOnAttempt(attempt);
        auto upgradedOrNot = PlumeUpgradePortCalls(document, env.objects, failing, failingResults);
        failing.DisableFailure();
        const nodegraph::GraphNode* found = nullptr;
        for (const nodegraph::GraphNode& candidate : document.graphs[0].nodes) {
            if (candidate.id == failingScale) {
                found = &candidate;
            }
        }

        REQUIRE(found != nullptr);
        PlumeCallNodeProperties after(env.objects.ObjectAllocator());
        LoadCall(env, *found, after);
        if (upgradedOrNot) {
            succeeded = true;
            CHECK(after.functionVersion == 1);
            CHECK(failingResults.Size() == 1);
            continue;
        }

        CHECK(upgradedOrNot.Error() == ErrorCode::OutOfMemory);
        CHECK(failingResults.IsEmpty());
        CHECK(after.functionVersion == 0);
        CHECK(FindPin(env, after.inputs, "in") != nullptr);
        CHECK(found->inputDefaults.Size() == 1);
    }

    CHECK(succeeded);
}

TEST(PlumeSchema_PortCallUpgradeCopy) {
    // 사본 판 올리기(9.7.4절 PUD405): 원본은 그대로이고 올린 사본을 out에 준다. 올릴 노드가 없으면
    // 거짓이고 out은 그대로다. 결과 항목은 PlumeUpgradePortCalls와 같다.
    (void)PlumeEnsureFixturePorts();
    PlumeSchemaEnv env;
    REQUIRE(env.ready);
    PlumeSchemaDocument doc(env);
    const PlumeGraphPin fixture = env.Pin("Fixture", "PlumeFixturePort");
    const Guid scale =
        AddPortCall(doc, "PlumeFixturePort", "Scale", 0, {fixture, env.Pin("in", "float")}, {});
    const Guid number = AddInput(doc, "Number", "float");
    SetValue(doc, scale, "in", 5.0f);
    doc.Connect(number, "Output", scale, "in");
    REQUIRE(doc.ready);

    nodegraph::GraphDocument upgraded(env.allocator);
    Array<PlumePortUpgradeEntry> entries(env.allocator);
    auto made =
        PlumeUpgradePortCallsCopy(doc.document, env.objects, env.allocator, upgraded, entries);
    REQUIRE(made);
    CHECK(made.Value());
    REQUIRE(entries.Size() == 1);
    CHECK(entries[0].node == scale);
    CHECK(entries[0].result == PlumePortUpgradeResult::Upgraded);

    // 원본은 판 0·옛 핀·옛 간선 그대로다.
    PlumeCallNodeProperties original(env.objects.ObjectAllocator());
    LoadCall(env, *doc.Find(scale), original);
    CHECK(original.functionVersion == 0);
    CHECK(FindPin(env, original.inputs, "in") != nullptr);
    CHECK(FindEdge(doc, number, "Output", scale, "in") != nullptr);

    // 사본은 판 1·새 핀·새 간선이다.
    const nodegraph::GraphNode* copied = nullptr;
    for (const nodegraph::GraphNode& candidate : upgraded.graphs[0].nodes) {
        copied = candidate.id == scale ? &candidate : copied;
    }

    REQUIRE(copied != nullptr);
    PlumeCallNodeProperties after(env.objects.ObjectAllocator());
    LoadCall(env, *copied, after);
    CHECK(after.functionVersion == 1);
    CHECK(FindPin(env, after.inputs, "value") != nullptr);
    bool movedEdge = false;
    for (const nodegraph::GraphEdge& edge : upgraded.graphs[0].edges) {
        movedEdge = movedEdge || (edge.fromNode == number && edge.toNode == scale &&
                                  edge.toPin == env.Intern("value"));
    }

    CHECK(movedEdge);

    // 올린 사본을 다시 넣으면 올릴 노드가 없다: 거짓, out 그대로(AlreadyCurrent 항목).
    nodegraph::GraphDocument again(env.allocator);
    auto none = PlumeUpgradePortCallsCopy(upgraded, env.objects, env.allocator, again, entries);
    REQUIRE(none);
    CHECK(!none.Value());
    CHECK(again.graphs.IsEmpty());
    REQUIRE(entries.Size() == 1);
    CHECK(entries[0].result == PlumePortUpgradeResult::AlreadyCurrent);
}

TEST(PlumeSchema_PortCallUpgradeKeyConflict) {
    (void)PlumeEnsureFixturePorts();
    PlumeSchemaEnv env;
    REQUIRE(env.ready);
    plume_compiler_test::PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    constexpr StringView ConflictTemplate =
        "Plume port call upgrade of {Function} leaves two pins with the key {Pin}";
    const PlumeGraphPin fixture = env.Pin("Fixture", "PlumeFixturePort");

    // 두 옛 핀(in → value, value)이 한 새 key로 간다.
    {
        PlumeSchemaDocument doc(env);
        const Guid scale =
            AddPortCall(doc, "PlumeFixturePort", "Scale", 0,
                        {fixture, env.Pin("in", "float"), env.Pin("value", "float")}, {});
        REQUIRE(doc.ready);
        Array<PlumePortUpgradeEntry> results(env.allocator);
        auto upgraded = PlumeUpgradePortCalls(doc.document, env.objects, env.allocator, results);
        REQUIRE(!upgraded);
        CHECK(upgraded.Error() == ErrorCode::InvalidArgument);
        CHECK(results.IsEmpty());
        CHECK(logs.CountWith(LogLevel::Error, ConflictTemplate, "Function=Scale;Pin=value;") == 1);
        PlumeCallNodeProperties unchanged(env.objects.ObjectAllocator());
        LoadCall(env, *doc.Find(scale), unchanged);
        CHECK(unchanged.functionVersion == 0);
    }

    // 값이 남은 옛 입력 result가 새 출력 result와 같은 key다(다른 방향 — GI8).
    {
        PlumeSchemaDocument doc(env);
        const Guid scale = AddPortCall(doc, "PlumeFixturePort", "Scale", 0,
                                       {fixture, env.Pin("result", "float")}, {});
        SetValue(doc, scale, "result", 1.0f);
        REQUIRE(doc.ready);
        Array<PlumePortUpgradeEntry> results(env.allocator);
        auto upgraded = PlumeUpgradePortCalls(doc.document, env.objects, env.allocator, results);
        REQUIRE(!upgraded);
        CHECK(upgraded.Error() == ErrorCode::InvalidArgument);
        CHECK(logs.CountWith(LogLevel::Error, ConflictTemplate, "Function=Scale;Pin=result;") == 1);
    }
}

} // namespace plume_schema_port_tests_file
