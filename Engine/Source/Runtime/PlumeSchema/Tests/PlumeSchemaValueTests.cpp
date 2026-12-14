#include "PlumeSchemaTestEnv.h"

#include <Base/InitializerList.h>

#include <Core/Math/Float16.h>
#include <NodeGraph/GraphPassThrough.h>
#include <NodeGraph/NodePropertyReader.h>
#include <Platform/Memory.h>
#include <PlumeSchema/PlumeCallNodeProperties.generated.h>
#include <PlumeSchema/PlumeEmitterRefNodeProperties.generated.h>
#include <PlumeSchema/PlumeInputNodeProperties.generated.h>
#include <PlumeSchema/PlumeOpDefault.h>
#include <PlumeSchema/PlumeOpNodeProperties.generated.h>
#include <PlumeSchema/PlumePinListProperties.generated.h>
#include <PlumeSchema/PlumePinValue.generated.h>

// PU4b 그래프 앞단이 쓰는 PlumeSchema 값 도움
// 시험이다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.12.4절): 연산 표 기본값
// 문자열(PUD54), 핀 값 Record의 byte 필드 읽기, 비활성 노드 통과 쌍.
namespace plume_schema_value_tests_file {

using namespace rocks;
using namespace plume_schema_test_env;

namespace {

constexpr int32 ValueBoolTrue = -1;

float ValueFloatAt(const Array<uint8>& bytes, usize index) noexcept {
    float value = 0.0f;
    platform::MemoryCopy(&value, bytes.Data() + index * sizeof(float), sizeof(value));
    return value;
}

int32 ValueIntAt(const Array<uint8>& bytes, usize index) noexcept {
    int32 value = 0;
    platform::MemoryCopy(&value, bytes.Data() + index * sizeof(int32), sizeof(value));
    return value;
}

// node의 통과 쌍을 찾는다. 있으면 input·output 핀 글을 비교한다.
bool ValuePassThrough(PlumeSchemaDocument& doc, Guid node, StringView input,
                      StringView output) noexcept {
    const nodegraph::GraphReadView view(doc.document, doc.env.registry);
    nodegraph::PassThroughPair pair;
    auto found = doc.env.catalog.Schema().FindPassThroughPins(view, doc.Main(), *doc.Find(node),
                                                              doc.env.allocator, pair);
    if (!found) {
        return false;
    }

    if (input.IsEmpty()) {
        return !found.Value();
    }

    return found.Value() && pair.input == doc.env.Intern(input) &&
           pair.output == doc.env.Intern(output);
}

} // namespace

TEST(PlumeSchema_OpDefaultScalarsAndVectors) {
    SystemAllocator allocator;
    Array<uint8> bytes(allocator);
    REQUIRE(ParsePlumeOpDefault(PlumeTypes::Float, "1.5", bytes));
    REQUIRE(bytes.Size() == sizeof(float));
    CHECK(ValueFloatAt(bytes, 0) == 1.5f);

    REQUIRE(ParsePlumeOpDefault(PlumeTypes::Vec3, "1.0,-2.0,0.25", bytes));
    REQUIRE(bytes.Size() == 3 * sizeof(float));
    CHECK(ValueFloatAt(bytes, 0) == 1.0f);
    CHECK(ValueFloatAt(bytes, 1) == -2.0f);
    CHECK(ValueFloatAt(bytes, 2) == 0.25f);

    REQUIRE(ParsePlumeOpDefault(PlumeTypes::Int, "-7", bytes));
    REQUIRE(bytes.Size() == sizeof(int32));
    CHECK(ValueIntAt(bytes, 0) == -7);

    // bool 참은 −1이다(UE FNiagaraBool True).
    REQUIRE(ParsePlumeOpDefault(PlumeTypes::Bool, "true", bytes));
    CHECK(ValueIntAt(bytes, 0) == ValueBoolTrue);
    REQUIRE(ParsePlumeOpDefault(PlumeTypes::Bool, "false", bytes));
    CHECK(ValueIntAt(bytes, 0) == 0);

    // half는 binary16 bit다.
    REQUIRE(ParsePlumeOpDefault(PlumeTypes::Half, "0.5", bytes));
    REQUIRE(bytes.Size() == sizeof(uint16));
    uint16 bits = 0;
    platform::MemoryCopy(&bits, bytes.Data(), sizeof(bits));
    CHECK(Float16::FromBits(bits).ToFloat() == 0.5f);

    // 빈 글은 모든 성분 0이다.
    REQUIRE(ParsePlumeOpDefault(PlumeTypes::Color, "", bytes));
    REQUIRE(bytes.Size() == 4 * sizeof(float));
    for (usize index = 0; index < 4; ++index) {
        CHECK(ValueFloatAt(bytes, index) == 0.0f);
    }
}

TEST(PlumeSchema_OpDefaultRejects) {
    SystemAllocator allocator;
    Array<uint8> bytes(allocator);
    // 성분 수가 다름·숫자가 아님·bool 밖 글·값 layout 없는 타입.
    CHECK(ParsePlumeOpDefault(PlumeTypes::Vec3, "1.0,2.0", bytes).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(ParsePlumeOpDefault(PlumeTypes::Float, "1.0,2.0", bytes).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(ParsePlumeOpDefault(PlumeTypes::Float, "abc", bytes).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(ParsePlumeOpDefault(PlumeTypes::Bool, "yes", bytes).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(ParsePlumeOpDefault(PlumeTypes::GenericNumeric, "0.0", bytes).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(ParsePlumeOpDefault(PlumeTypes::ParameterMap, "", bytes).Error() ==
          ErrorCode::InvalidArgument);
}

TEST(PlumeSchema_PinValueReadBytes) {
    // 핀 값 Record의 byte 필드를 그대로 읽는다(빌린 Span). byte 필드가 아니면 TypeMismatch다.
    PlumeSchemaEnv env;
    REQUIRE(env.ready);
    PlumePinValue value(env.allocator);
    const uint8 raw[] = {1, 2, 3, 250};
    REQUIRE(value.value.TryAppend(Span<const uint8>(raw)));
    const Array<uint8> record = env.Save(value);
    auto reader = nodegraph::NodePropertyReader::Open(env.allocator, record.View(),
                                                      GeneratedType<PlumePinValue>::Schema());
    REQUIRE(reader);
    auto bytes = reader.Value().ReadBytes("value");
    REQUIRE(bytes);
    REQUIRE(bytes.Value().Size() == sizeof(raw));
    for (usize index = 0; index < sizeof(raw); ++index) {
        CHECK(bytes.Value()[index] == raw[index]);
    }

    PlumeInputNodeProperties input(env.allocator);
    input.name = env.Intern("Engine.DeltaTime");
    const Array<uint8> inputRecord = env.Save(input);
    auto inputReader = nodegraph::NodePropertyReader::Open(
        env.allocator, inputRecord.View(), GeneratedType<PlumeInputNodeProperties>::Schema());
    REQUIRE(inputReader);
    CHECK(inputReader.Value().ReadBytes("name").Error() == ErrorCode::TypeMismatch);
    // 비어 있는 byte 필드는 빈 Span이다.
    auto empty = inputReader.Value().ReadBytes("defaultValue");
    REQUIRE(empty);
    CHECK(empty.Value().IsEmpty());
}

TEST(PlumeSchema_PassThroughPins) {
    // 비활성 노드 통과 쌍(UE UEdGraphNode::GetPassThroughPin): 맵을 받는 노드는 맵 입력 → 맵 출력,
    // 그 밖은 기본 규칙(재경유·Flow 한 쌍 — Plume 핀에는 Flow가 없어 없음)이다.
    PlumeSchemaEnv env;
    REQUIRE(env.ready);
    PlumeSchemaDocument doc(env);
    REQUIRE(doc.ready);
    PlumePinListProperties set(env.allocator);
    REQUIRE(set.inputs.TryPushBack(env.Pin("Particles.Age", "float")));
    const Guid mapSet = doc.Add(PlumeNodeKind::MapSet, set);
    const Guid mapFor = doc.Add(PlumeNodeKind::MapFor, PlumePinListProperties(env.allocator));
    const Guid emitter = doc.Add(PlumeNodeKind::EmitterRef, PlumeEmitterRefNodeProperties());
    PlumeCallNodeProperties call(env.allocator);
    REQUIRE(call.inputs.TryPushBack(env.Pin("X", "float")));
    REQUIRE(call.inputs.TryPushBack(env.Pin("Map", "parameterMap")));
    REQUIRE(call.outputs.TryPushBack(env.Pin("Y", "float")));
    REQUIRE(call.outputs.TryPushBack(env.Pin("MapOut", "parameterMap")));
    const Guid callNode = doc.Add(PlumeNodeKind::Call, call);
    PlumeOpNodeProperties op(env.allocator);
    op.op = env.Intern("Numeric::Add");
    const Guid add = doc.Add(PlumeNodeKind::Op, op);
    REQUIRE(doc.ready);

    CHECK(ValuePassThrough(doc, mapSet, "Source", "Dest"));
    CHECK(ValuePassThrough(doc, mapFor, "Source", "Dest"));
    CHECK(ValuePassThrough(doc, emitter, "InputMap", "OutputMap"));
    // 호출은 처음 맵 입력·처음 맵 출력이다(위치와 무관).
    CHECK(ValuePassThrough(doc, callNode, "Map", "MapOut"));
    CHECK(ValuePassThrough(doc, add, "", ""));
}

} // namespace plume_schema_value_tests_file
