#include "PlumeSchemaTestEnv.h"

#include <Base/InitializerList.h>
#include <Core/Text/String.h>
#include <NodeGraph/NodePropertyReader.h>
#include <Platform/Memory.h>
#include <PlumeSchema/PlumeCallNodeProperties.generated.h>
#include <PlumeSchema/PlumeInputNodeProperties.generated.h>
#include <PlumeSchema/PlumePinNames.h>
#include <PlumeSchema/PlumePinValue.generated.h>
#include <PlumeSchema/PlumePortCalls.h>
#include <PlumeTestFixtures/PlumeCompilerTestLogs.h>
#include <PlumeTestFixtures/PlumeFixturePorts.h>

// PU8f2 배열 포트 판 올림 시험이다(Docs/Design/Plume/09-DataPorts/09.13-Pu8f2ArrayPorts.ko.md
// 9.13.4·9.13.9절): UE 옛 이름 일곱과 판 0 새 이름이 판 1 정규 이름으로 오르고, SkipSet 핀이
// 생기며, 잘못된 이름 바꿈(없는 함수·판을 올리지 않는 함수)은 문서를 바꾸지 않고 실패한다.
namespace plume_array_port_upgrade_tests_file {

using namespace rocks;
using namespace plume_schema_test_env;

namespace {

constexpr StringView FloatArrayType = "FloatArrayPort";
constexpr StringView Int32ArrayType = "Int32ArrayPort";
constexpr StringView ArrayMemberPin = "Array interface";
constexpr uint32 OldVersion = 0;
constexpr uint32 ArrayFunctionVersion = 1;
constexpr float SetValueUserValue = 3.5f;

// 옛 이름과 판 1 정규 이름이다(UE NiagaraDataInterfaceArrayFunctionLibrary의 판 올림).
struct ArrayRenameCase {
    StringView from;
    StringView to;
};

constexpr ArrayRenameCase OldNames[] = {
    {"GetNum", "Length"},           {"GetValue", "Get"},          {"Reset", "Clear"},
    {"SetNum", "Resize"},           {"SetValue", "SetArrayElem"}, {"PushValue", "Add"},
    {"PopValue", "RemoveLastElem"},
};

constexpr usize OldNameCount = sizeof(OldNames) / sizeof(OldNames[0]);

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

// PlumePinValue Record의 값이 float 하나 expected인지 본다.
bool FloatValueIs(const Array<uint8>& record, float expected) noexcept {
    SystemAllocator scratch;
    auto reader = nodegraph::NodePropertyReader::Open(scratch, record.View(),
                                                      GeneratedType<PlumePinValue>::Schema());
    if (!reader) {
        return false;
    }

    auto bytes = reader.Value().ReadBytes("value");
    if (!bytes || bytes.Value().Size() != sizeof(float)) {
        return false;
    }

    float value = 0.0f;
    platform::MemoryCopy(&value, bytes.Value().Data(), sizeof(float));
    return value == expected;
}

Guid AddInput(PlumeSchemaDocument& doc, StringView name, StringView type) noexcept {
    PlumeInputNodeProperties properties(doc.env.objects.ObjectAllocator());
    properties.name = doc.env.Intern(name);
    properties.type = doc.env.Intern(type);
    return doc.Add(PlumeNodeKind::Input, properties);
}

// 포트 함수 호출 노드다(이름·판은 저장된 그대로 — 옛 문서를 흉내 낸다).
Guid AddPortCall(PlumeSchemaDocument& doc, StringView portType, StringView function, uint32 version,
                 std::initializer_list<PlumeGraphPin> inputs) noexcept {
    PlumeCallNodeProperties properties(doc.env.objects.ObjectAllocator());
    properties.name = doc.env.Intern(function);
    properties.portType = doc.env.Intern(portType);
    properties.function = doc.env.Intern(function);
    properties.functionVersion = version;
    for (const PlumeGraphPin& pin : inputs) {
        if (!properties.inputs.TryPushBack(pin)) {
            platform::Fatal("Plume array port upgrade test pin was not added");
        }
    }

    return doc.Add(PlumeNodeKind::Call, properties);
}

void SetFloatValue(PlumeSchemaDocument& doc, Guid node, StringView pin, float value) noexcept {
    PlumePinValue record(doc.env.allocator);
    if (!record.value.TryAppend(
            Span<const uint8>(reinterpret_cast<const uint8*>(&value), sizeof(value)))) {
        platform::Fatal("Plume array port upgrade test value was not built");
    }

    nodegraph::PinValueEntry entry(doc.env.allocator);
    entry.pin = doc.env.Intern(pin);
    Array<uint8> bytes = doc.env.Save(record);
    if (!entry.value.bytes.TryAppend(bytes.View()) ||
        !doc.Find(node)->inputDefaults.TryPushBack(Move(entry))) {
        platform::Fatal("Plume array port upgrade test value was not set");
    }
}

bool HasEdge(PlumeSchemaDocument& doc, Guid from, StringView fromPin, Guid to,
             StringView toPin) noexcept {
    for (const nodegraph::GraphEdge& edge : doc.Main().edges) {
        if (edge.fromNode == from && edge.fromPin == doc.env.Intern(fromPin) && edge.toNode == to &&
            edge.toPin == doc.env.Intern(toPin)) {
            return true;
        }
    }

    return false;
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

void LoadCall(PlumeSchemaEnv& env, const nodegraph::GraphNode& node,
              PlumeCallNodeProperties& out) noexcept {
    auto lease =
        env.types.AcquireValueType(GeneratedType<PlumeCallNodeProperties>::Id(), TypeKind::Struct);
    if (!lease || !LoadStructRecord(env.allocator, env.objects, env.objects.OwnerAccess(),
                                    node.properties.bytes.View(), lease.Value(), &out)) {
        platform::Fatal("Plume array port upgrade test call properties were not loaded");
    }
}

// 노드가 판 1 정규 이름 to로 올랐는지 본다(entry 0 → 1, 속성 function·functionVersion).
bool UpgradedTo(PlumeSchemaEnv& env, PlumeSchemaDocument& doc,
                const Array<PlumePortUpgradeEntry>& results, Guid node, StringView to) noexcept {
    const PlumePortUpgradeEntry* entry = FindEntry(results, node);
    if (entry == nullptr || entry->result != PlumePortUpgradeResult::Upgraded ||
        entry->fromVersion != OldVersion || entry->toVersion != ArrayFunctionVersion) {
        return false;
    }

    PlumeCallNodeProperties properties(env.objects.ObjectAllocator());
    LoadCall(env, *doc.Find(node), properties);
    return properties.function == env.Intern(to) &&
           properties.functionVersion == ArrayFunctionVersion;
}

// 잘못된 이름 바꿈 하나를 시험한다: 판 올림이 InvalidArgument·Error 한 줄이고 노드는 그대로다.
void CheckBadRename(PlumeSchemaEnv& env, plume_compiler_test::PlumeCompilerTestLogs& logs,
                    StringView function, StringView logTemplate, StringView logArguments) noexcept {
    PlumeSchemaDocument doc(env);
    const Guid node = AddPortCall(doc, "PlumeFixturePort", function, OldVersion,
                                  {env.Pin("Fixture", "PlumeFixturePort")});
    REQUIRE(doc.ready);
    Array<PlumePortUpgradeEntry> results(env.allocator);
    auto upgraded = PlumeUpgradePortCalls(doc.document, env.objects, env.allocator, results);
    REQUIRE(!upgraded);
    CHECK(upgraded.Error() == ErrorCode::InvalidArgument);
    CHECK(results.IsEmpty());
    CHECK(logs.CountWith(LogLevel::Error, logTemplate, logArguments) == 1);
    PlumeCallNodeProperties unchanged(env.objects.ObjectAllocator());
    LoadCall(env, *doc.Find(node), unchanged);
    CHECK(unchanged.function == env.Intern(function));
    CHECK(unchanged.functionVersion == OldVersion);
    CHECK(unchanged.inputs.Size() == 1);
}

} // namespace

TEST(PlumeArrayPort_Upgrade) {
    (void)PlumeEnsureFixturePorts();
    PlumeSchemaEnv env;
    REQUIRE(env.ready);
    PlumeSchemaDocument doc(env);
    const PlumeGraphPin member = env.Pin(ArrayMemberPin, FloatArrayType);

    // 옛 이름 일곱(판 0)이다. SetValue는 UE 판 0 핀(Index·Value)에 간선·사용자 값을 둔다.
    Guid olds[OldNameCount] = {};
    for (usize index = 0; index < OldNameCount; ++index) {
        olds[index] = AddPortCall(doc, FloatArrayType, OldNames[index].from, OldVersion, {member});
    }

    const Guid setValue = AddPortCall(doc, FloatArrayType, "SetValue", OldVersion,
                                      {member, env.Pin("Index", "int"), env.Pin("Value", "float")});
    const Guid port = AddInput(doc, "Array", FloatArrayType);
    const Guid index = AddInput(doc, "Slot", "int");
    SetFloatValue(doc, setValue, "Value", SetValueUserValue);
    doc.Connect(port, "Output", setValue, ArrayMemberPin);
    doc.Connect(index, "Output", setValue, "Index");
    // 판 0에 이미 있던 새 이름(정규 철자)과 대소문자가 다른 옛 이름·새 이름이다.
    const Guid current = AddPortCall(doc, FloatArrayType, "Get", OldVersion, {member});
    const Guid lowerOld = AddPortCall(doc, FloatArrayType, "getnum", OldVersion, {member});
    const Guid lowerNew = AddPortCall(doc, FloatArrayType, "length", OldVersion, {member});
    // Float에는 원자 함수가 없다(원자 이름은 갱신 비교에서 뺀다). 모르는 옛 이름도 건너뛴다.
    const Guid atomic = AddPortCall(doc, FloatArrayType, "atomicadd", OldVersion, {member});
    const Guid unknown = AddPortCall(doc, FloatArrayType, "Frobnicate", OldVersion, {member});
    // Int32의 판 0 AtomicAdd는 판 1에 생긴 이름이라 갱신 함수가 올리지 않는다(NoUpgrade).
    const Guid intAtomic = AddPortCall(doc, Int32ArrayType, "AtomicAdd", OldVersion,
                                       {env.Pin(ArrayMemberPin, Int32ArrayType)});
    REQUIRE(doc.ready);

    Array<PlumePortUpgradeEntry> results(env.allocator);
    REQUIRE(PlumeUpgradePortCalls(doc.document, env.objects, env.allocator, results));
    constexpr usize UpgradedCount = OldNameCount + 4;
    CHECK(results.Size() == UpgradedCount + 1);
    for (usize old = 0; old < OldNameCount; ++old) {
        CHECK(UpgradedTo(env, doc, results, olds[old], OldNames[old].to));
    }

    CHECK(UpgradedTo(env, doc, results, setValue, "SetArrayElem"));
    CHECK(UpgradedTo(env, doc, results, current, "Get"));
    CHECK(UpgradedTo(env, doc, results, lowerOld, "Length"));
    CHECK(UpgradedTo(env, doc, results, lowerNew, "Length"));
    CHECK(FindEntry(results, atomic) == nullptr);
    CHECK(FindEntry(results, unknown) == nullptr);
    REQUIRE(FindEntry(results, intAtomic) != nullptr);
    CHECK(FindEntry(results, intAtomic)->result == PlumePortUpgradeResult::NoUpgrade);

    // SetArrayElem: 새 서명 핀 [Source, 멤버, SkipSet, Index, Value](쓰기 함수라 exec 핀이
    // 앞이다 — UE bRequiresExecPin), SkipSet은 서술 기본값(값 없음 — 거짓)이고 간선·사용자 값은
    // 남는다.
    constexpr usize SetArrayElemInputs = 5;
    PlumeCallNodeProperties properties(env.objects.ObjectAllocator());
    LoadCall(env, *doc.Find(setValue), properties);
    REQUIRE(properties.inputs.Size() == SetArrayElemInputs);
    CHECK(properties.inputs[0].name == env.Intern(PlumeSourcePinName));
    CHECK(properties.inputs[1].name == env.Intern(ArrayMemberPin));
    CHECK(properties.inputs[2].name == env.Intern("SkipSet"));
    CHECK(properties.inputs[2].type == env.Intern("bool"));
    CHECK(properties.inputs[3].name == env.Intern("Index"));
    CHECK(properties.inputs[4].name == env.Intern("Value"));
    CHECK(HasEdge(doc, port, "Output", setValue, ArrayMemberPin));
    CHECK(HasEdge(doc, index, "Output", setValue, "Index"));
    const nodegraph::GraphNode* node = doc.Find(setValue);
    REQUIRE(node->inputDefaults.Size() == 1);
    CHECK(node->inputDefaults[0].pin == env.Intern("Value"));
    CHECK(FloatValueIs(node->inputDefaults[0].value.bytes, SetValueUserValue));
    CHECK(node->retainedPins.IsEmpty());

    // 올리지 않은 노드는 이름·판 그대로다.
    PlumeCallNodeProperties skipped(env.objects.ObjectAllocator());
    LoadCall(env, *doc.Find(unknown), skipped);
    CHECK(skipped.function == env.Intern("Frobnicate"));
    CHECK(skipped.functionVersion == OldVersion);
    CHECK(FindPin(env, skipped.inputs, ArrayMemberPin) != nullptr);

    // 다시 부르면 모두 AlreadyCurrent다.
    REQUIRE(PlumeUpgradePortCalls(doc.document, env.objects, env.allocator, results));
    REQUIRE(FindEntry(results, setValue) != nullptr);
    CHECK(FindEntry(results, setValue)->result == PlumePortUpgradeResult::AlreadyCurrent);
    REQUIRE(FindEntry(results, lowerOld) != nullptr);
    CHECK(FindEntry(results, lowerOld)->result == PlumePortUpgradeResult::AlreadyCurrent);
}

TEST(PlumeArrayPort_UpgradeBadRename) {
    (void)PlumeEnsureFixturePorts();
    PlumeSchemaEnv env;
    REQUIRE(env.ready);
    plume_compiler_test::PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);

    // 시험 포트 갱신 함수가 Retired를 없는 함수 Vanished로 바꾼다.
    CheckBadRename(env, logs, "Retired",
                   "Plume port call upgrade of {Function} renames it to {Renamed}, which the port "
                   "does not have",
                   "Function=Retired;Renamed=Vanished;");
    // Stale을 판 0 함수 Tagged로 바꾼다(판을 올리지 않는다).
    CheckBadRename(env, logs, "Stale",
                   "Plume port call upgrade of {Function} renames it to {Renamed} without raising "
                   "its version {Version}",
                   "Function=Stale;Renamed=Tagged;Version=0;");
}

} // namespace plume_array_port_upgrade_tests_file
