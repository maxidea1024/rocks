#include "NodeGraphTestSupport.h"

#include <Base/NumericLimits.h>
#include <CoreTypeBindings/CoreValueTypes.generated.h>
#include <CoreTypeBindings/CoreValueTypes.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphDocument.generated.h>
#include <NodeGraph/GraphPinValue.h>
#include <NodeGraph/GraphSchema.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodePropertyWriter.h>

// 값 struct Record 쓰기(NodePropertyWriter)와 핀 값 명령 만들기(BuildPinValueCommands)의
// 시험이다(Docs/Design/NodeGraph 11.4.7절 NG5e2 GD-V51).
using namespace rocks;
namespace node_graph_pin_value_tests_file {

using namespace rocks::nodegraph;
using namespace rocks::nodegraph_test;

// 시험 schema가 거부하는 성분 상한과 그 사유다.
constexpr double PinValueTestLimit = 100.0;
constexpr uint32 PinValueTestReason = 5;
constexpr StringView PinValueTestMessage = "Test values stay below 100";
constexpr StringView PinValueTestFields[4] = {"x", "y", "z", "w"};

// Float 핀 값을 Vec4 Record(x만)로 담는 시험 schema다. 기본값은 0.5다.
class PinValueSchema final : public GraphSchema {
public:
    Name Domain() const noexcept override {
        return domain;
    }

    const PinTypeTable& PinTypes() const noexcept override {
        return table;
    }

    Result<void> DescribePinValue(const GraphPinValueQuery& query,
                                  GraphPinValueInfo& out) const noexcept override {
        if (query.type != TestFloatType) {
            return Result<void>::Success();
        }

        out.kind = GraphPinValueKind::Float;
        out.defaultValue.kind = GraphPinValueKind::Float;
        out.defaultValue.components[0] = 0.5;
        return Result<void>::Success();
    }

    Result<void> DecodePinValue(const GraphPinValueQuery& query, Span<const uint8> record,
                                GraphPinValue& out) const noexcept override {
        auto reader =
            NodePropertyReader::Open(*query.allocator, record, GeneratedType<Vec4>::Schema());
        if (!reader) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        auto x = reader.Value().ReadFloat("x", 0.0f);
        if (!x) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        out.kind = GraphPinValueKind::Float;
        out.components[0] = static_cast<double>(x.Value());
        return Result<void>::Success();
    }

    Result<void> EncodePinValue(const GraphPinValueQuery& query, const GraphPinValue& value,
                                Array<uint8>& out,
                                GraphPinValueReject& reject) const noexcept override {
        ++encodeCalls;
        if (value.components[0] > PinValueTestLimit) {
            reject.reasonCode = PinValueTestReason;
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        NodePropertyWriter writer(*query.allocator, GeneratedType<Vec4>::Schema());
        for (usize index = 0; index < 4; ++index) {
            const float component = index == 0 ? static_cast<float>(value.components[0]) : 0.0f;
            if (auto written = writer.WriteFloat(PinValueTestFields[index], component); !written) {
                return written;
            }
        }

        auto bytes = writer.Finish();
        if (!bytes) {
            return Result<void>::Failure(bytes.Error());
        }

        return out.TryAppend(bytes.Value().View());
    }

    StringView PinValueRejectMessage(uint32 reasonCode) const noexcept override {
        return reasonCode == PinValueTestReason ? PinValueTestMessage : StringView();
    }

    Name domain;
    PinTypeTable table{Span<const PinTypeInfo>(TestPinTypeInfos, TestPinTypeCount)};
    mutable uint32 encodeCalls = 0;
};

// Float 값 x 하나의 Vec4 Record다(x만 쓰거나 네 성분 모두 쓴다).
Array<uint8> PinValueTestRecord(Allocator& allocator, float x, bool onlyX) noexcept {
    NodePropertyWriter writer(allocator, GeneratedType<Vec4>::Schema());
    bool ok = static_cast<bool>(writer.WriteFloat("x", x));
    if (!onlyX) {
        ok = writer.WriteFloat("y", 0.0f) && writer.WriteFloat("z", 0.0f) &&
             writer.WriteFloat("w", 0.0f) && ok;
    }

    auto bytes = writer.Finish();
    return ok && bytes ? Move(bytes.Value()) : Array<uint8>(allocator);
}

// 핀 값 시험 문맥: Test.Add 노드 하나와 입력 A의 질의다.
struct PinValueFixture {
    explicit PinValueFixture(TestEnv& env) noexcept
        : env(env), node(MakeNode(env, Id(1), env.typeAdd)), commands(env.allocator),
          descriptor(InputPin(env.pinA, TestFloatType, "A")) {
        schema.domain = env.domain;
        query.graph = Id(100);
        query.node = &node;
        query.pin = env.pinA;
        query.descriptor = &descriptor;
        query.type = TestFloatType;
        query.allocator = &env.allocator;
        static_cast<void>(schema.DescribePinValue(query, info));
    }

    // 입력 A에 저장 값 bytes를 둔다.
    bool Store(Array<uint8> bytes) noexcept {
        PinValueEntry entry(env.allocator);
        entry.pin = env.pinA;
        return !bytes.IsEmpty() && entry.value.bytes.TryAppend(bytes.View()) &&
               node.inputDefaults.TryPushBack(Move(entry));
    }

    Result<void> Build(double x) noexcept {
        GraphPinValue value;
        value.kind = GraphPinValueKind::Float;
        value.components[0] = x;
        return BuildPinValueCommands(schema, query, info, value, commands, reject);
    }

    TestEnv& env;
    PinValueSchema schema;
    GraphNode node;
    GraphCommandList commands;
    PinDescriptor descriptor;
    GraphPinValueQuery query;
    GraphPinValueInfo info;
    GraphPinValueReject reject;
};

// 쓴 필드는 reader가 그대로 읽고, 부른 순서와 무관하게 같은 byte다. 쓰지 않은 필드는 기본값이다.
TEST(NodeGraph_PinValueWriterRoundTrip) {
    SystemAllocator allocator;
    NodePropertyWriter forward(allocator, GeneratedType<Vec4>::Schema());
    REQUIRE(forward.WriteFloat("x", 1.5f));
    REQUIRE(forward.WriteFloat("y", -2.0f));
    NodePropertyWriter backward(allocator, GeneratedType<Vec4>::Schema());
    REQUIRE(backward.WriteFloat("y", -2.0f));
    REQUIRE(backward.WriteFloat("x", 1.5f));
    auto first = forward.Finish();
    auto second = backward.Finish();
    REQUIRE(first);
    REQUIRE(second);
    CHECK(SameBytes(first.Value(), second.Value()));
    auto again = forward.Finish();
    REQUIRE(again);
    CHECK(SameBytes(first.Value(), again.Value()));

    auto reader =
        NodePropertyReader::Open(allocator, first.Value().View(), GeneratedType<Vec4>::Schema());
    REQUIRE(reader);
    CHECK(reader.Value().ReadFloat("x", 0.0f).Value() == 1.5f);
    CHECK(reader.Value().ReadFloat("y", 0.0f).Value() == -2.0f);
    CHECK(reader.Value().ReadFloat("z", 7.0f).Value() == 7.0f);

    // 필드 없는 Record도 열린다(모든 필드 기본값).
    NodePropertyWriter empty(allocator, GeneratedType<Vec4>::Schema());
    auto none = empty.Finish();
    REQUIRE(none);
    CHECK(!none.Value().IsEmpty());
    auto emptyReader =
        NodePropertyReader::Open(allocator, none.Value().View(), GeneratedType<Vec4>::Schema());
    REQUIRE(emptyReader);
    CHECK(emptyReader.Value().ReadFloat("w", 3.0f).Value() == 3.0f);
}

// 이름·종류·중복 오류다. 실패한 쓰기는 담긴 필드를 바꾸지 않는다.
TEST(NodeGraph_PinValueWriterErrors) {
    SystemAllocator allocator;
    NodePropertyWriter writer(allocator, GeneratedType<Vec4>::Schema());
    CHECK(writer.WriteFloat("q", 1.0f).Error() == ErrorCode::NotFound);
    CHECK(writer.WriteDouble("x", 1.0).Error() == ErrorCode::TypeMismatch);
    CHECK(writer.WriteInteger("x", 1).Error() == ErrorCode::TypeMismatch);
    CHECK(writer.WriteBool("x", true).Error() == ErrorCode::TypeMismatch);
    CHECK(writer.WriteText("x", "1").Error() == ErrorCode::TypeMismatch);
    REQUIRE(writer.WriteFloat("x", 2.0f));
    CHECK(writer.WriteFloat("x", 3.0f).Error() == ErrorCode::AlreadyExists);
    auto bytes = writer.Finish();
    REQUIRE(bytes);
    auto reader =
        NodePropertyReader::Open(allocator, bytes.Value().View(), GeneratedType<Vec4>::Schema());
    REQUIRE(reader);
    CHECK(reader.Value().ReadFloat("x", 0.0f).Value() == 2.0f);

    NodePropertyWriter doubles(allocator, GeneratedType<Vec4d>::Schema());
    CHECK(doubles.WriteFloat("x", 1.0f).Error() == ErrorCode::TypeMismatch);
    REQUIRE(doubles.WriteDouble("x", 0.25));
    auto doubleBytes = doubles.Finish();
    REQUIRE(doubleBytes);
    auto doubleReader = NodePropertyReader::Open(allocator, doubleBytes.Value().View(),
                                                 GeneratedType<Vec4d>::Schema());
    REQUIRE(doubleReader);
    CHECK(doubleReader.Value().ReadDouble("x", 0.0).Value() == 0.25);
}

// 정수 폭 한도(부호 없는 필드의 음수 포함)·Guid·Name·Bool 필드와 맞지 않는 종류다.
TEST(NodeGraph_PinValueWriterFieldKinds) {
    TestEnv env;
    REQUIRE(env.ready);
    NodePropertyWriter node(env.allocator, GeneratedType<GraphNode>::Schema());
    CHECK(node.WriteInteger("typeSchemaVersion", -1).Error() == ErrorCode::Overflow);
    CHECK(node.WriteInteger("typeSchemaVersion", int64{1} << 32).Error() == ErrorCode::Overflow);
    REQUIRE(node.WriteInteger("typeSchemaVersion", 7));
    REQUIRE(node.WriteGuid("id", Id(9)));
    REQUIRE(node.WriteText("type", "Test.Add"));
    CHECK(node.WriteInteger("enableState", 1).Error() == ErrorCode::TypeMismatch);
    CHECK(node.WriteText("properties", "").Error() == ErrorCode::TypeMismatch);
    const double numbers[] = {1.0};
    CHECK(node.WriteDoubleArray("properties", numbers).Error() == ErrorCode::TypeMismatch);
    CHECK(node.WriteDoubleArray("inputDefaults", numbers).Error() == ErrorCode::TypeMismatch);
    CHECK(node.WriteGuid("inputDefaults", Id(1)).Error() == ErrorCode::TypeMismatch);
    auto bytes = node.Finish();
    REQUIRE(bytes);
    auto reader = NodePropertyReader::Open(env.allocator, bytes.Value().View(),
                                           GeneratedType<GraphNode>::Schema());
    REQUIRE(reader);
    CHECK(reader.Value().ReadInteger("typeSchemaVersion", 0).Value() == 7);
    CHECK(reader.Value().ReadGuid("id", Guid{}).Value() == Id(9));
    CHECK(reader.Value().ReadText("type").Value() == "Test.Add");

    NodePropertyWriter layout(env.allocator, GeneratedType<NodeLayout>::Schema());
    REQUIRE(layout.WriteBool("bubbleVisible", true));
    REQUIRE(layout.WriteText("bubble", "note"));
    auto layoutBytes = layout.Finish();
    REQUIRE(layoutBytes);
    auto layoutReader = NodePropertyReader::Open(env.allocator, layoutBytes.Value().View(),
                                                 GeneratedType<NodeLayout>::Schema());
    REQUIRE(layoutReader);
    CHECK(layoutReader.Value().ReadBool("bubbleVisible", false).Value());
    CHECK(layoutReader.Value().ReadText("bubble").Value() == "note");
}

// struct 배열: 원소의 Record가 순서대로 읽히고, 리플렉션 codec이 쓴 원소 형식과 같다. 원소 타입이나
// 원소의 Record가 다르면 담기지 않는다.
TEST(NodeGraph_PropertyWriterRecordArray) {
    TestEnv env;
    REQUIRE(env.ready);
    const TypeSchema& element = GeneratedType<PinValueEntry>::Schema();
    const StringView names[] = {"A", "B"};
    Array<Array<uint8>> records(env.allocator);
    for (const StringView name : names) {
        NodePropertyWriter entry(env.allocator, element);
        REQUIRE(entry.WriteText("pin", name));
        auto bytes = entry.Finish();
        REQUIRE(bytes);
        REQUIRE(records.TryPushBack(Move(bytes.Value())));
    }

    NodePropertyWriter node(env.allocator, GeneratedType<GraphNode>::Schema());
    CHECK(node.WriteRecordArray("missing", element, records.View()).Error() == ErrorCode::NotFound);
    CHECK(node.WriteRecordArray("id", element, records.View()).Error() == ErrorCode::TypeMismatch);
    CHECK(node.WriteRecordArray("inputDefaults", GeneratedType<Vec4>::Schema(), records.View())
              .Error() == ErrorCode::TypeMismatch);
    Array<Array<uint8>> foreign(env.allocator);
    REQUIRE(foreign.TryPushBack(PinValueTestRecord(env.allocator, 1.0f, true)));
    CHECK(node.WriteRecordArray("inputDefaults", element, foreign.View()).Error() ==
          ErrorCode::InvalidArgument);
    // 실패한 쓰기는 필드를 담지 않으므로 다시 쓸 수 있다.
    REQUIRE(node.WriteRecordArray("inputDefaults", element, records.View()));
    CHECK(node.WriteRecordArray("inputDefaults", element, records.View()).Error() ==
          ErrorCode::AlreadyExists);
    auto bytes = node.Finish();
    REQUIRE(bytes);
    auto reader = NodePropertyReader::Open(env.allocator, bytes.Value().View(),
                                           GeneratedType<GraphNode>::Schema());
    REQUIRE(reader);
    auto list = reader.Value().OpenStructArray("inputDefaults", element);
    REQUIRE(list);
    REQUIRE(list.Value().Count() == 2);
    for (usize index = 0; index < 2; ++index) {
        auto entry = list.Value().Element(index);
        REQUIRE(entry);
        CHECK(entry.Value().ReadText("pin").Value() == names[index]);
    }

    NodePropertyWriter empty(env.allocator, GeneratedType<GraphNode>::Schema());
    REQUIRE(empty.WriteRecordArray("inputDefaults", element, {}));
    auto emptyBytes = empty.Finish();
    REQUIRE(emptyBytes);
    auto emptyReader = NodePropertyReader::Open(env.allocator, emptyBytes.Value().View(),
                                                GeneratedType<GraphNode>::Schema());
    REQUIRE(emptyReader);
    auto emptyList = emptyReader.Value().OpenStructArray("inputDefaults", element);
    REQUIRE(emptyList);
    CHECK(emptyList.Value().Count() == 0);
}

// enum은 필드의 enum 타입으로만, struct 배열은 필드의 원소 타입으로만 쓴다. 다른 Record의 필드를
// 그대로 옮길 수 있다.
TEST(NodeGraph_PinValueWriterEnumArrayCopy) {
    TestEnv env;
    REQUIRE(env.ready);
    const TypeSchema& nodeSchema = GeneratedType<GraphNode>::Schema();
    const TypeSchema& entrySchema = GeneratedType<PinValueEntry>::Schema();
    NodePropertyWriter entry(env.allocator, entrySchema);
    REQUIRE(entry.WriteText("pin", "A"));
    auto entryBytes = entry.Finish();
    REQUIRE(entryBytes);
    const Span<const Array<uint8>> items(&entryBytes.Value(), 1);

    NodePropertyWriter node(env.allocator, nodeSchema);
    CHECK(node.WriteEnum("enableState", PinDirection::Output).Error() == ErrorCode::TypeMismatch);
    CHECK(node.WriteEnum("typeSchemaVersion", NodeEnableState::Disabled).Error() ==
          ErrorCode::TypeMismatch);
    CHECK(node.WriteRecordArray("inputDefaults", nodeSchema, items).Error() ==
          ErrorCode::TypeMismatch);
    CHECK(node.WriteRecordArray("type", entrySchema, items).Error() == ErrorCode::TypeMismatch);
    CHECK(node.WriteTextArray("inputDefaults", {}).Error() == ErrorCode::TypeMismatch);
    CHECK(node.WriteGuidArray("inputDefaults", {}).Error() == ErrorCode::TypeMismatch);
    CHECK(node.WriteGuidArray("id", {}).Error() == ErrorCode::TypeMismatch);
    CHECK(node.WriteGuidArray("missing", {}).Error() == ErrorCode::NotFound);
    // 원소가 그 schema의 Record가 아니다.
    const Array<uint8> broken(env.allocator);
    CHECK(node.WriteRecordArray("inputDefaults", entrySchema, Span<const Array<uint8>>(&broken, 1))
              .Error() == ErrorCode::InvalidArgument);
    REQUIRE(node.WriteEnum("enableState", NodeEnableState::Disabled));
    REQUIRE(node.WriteRecordArray("inputDefaults", entrySchema, items));
    CHECK(node.WriteRecordArray("inputDefaults", entrySchema, items).Error() ==
          ErrorCode::AlreadyExists);
    auto bytes = node.Finish();
    REQUIRE(bytes);

    auto reader = NodePropertyReader::Open(env.allocator, bytes.Value().View(), nodeSchema);
    REQUIRE(reader);
    CHECK(reader.Value().ReadInteger("enableState", -1).Value() ==
          static_cast<int64>(NodeEnableState::Disabled));
    auto list = reader.Value().OpenStructArray("inputDefaults", entrySchema);
    REQUIRE(list);
    CHECK(list.Value().Count() == 1);

    // 두 필드를 옮기면 같은 byte다. 기록되지 않은 필드는 쓰지 않는다.
    NodePropertyWriter copy(env.allocator, nodeSchema);
    REQUIRE(copy.CopyField("inputDefaults", reader.Value()));
    REQUIRE(copy.CopyField("enableState", reader.Value()));
    REQUIRE(copy.CopyField("id", reader.Value()));
    CHECK(copy.CopyField("missing", reader.Value()).Error() == ErrorCode::NotFound);
    auto copied = copy.Finish();
    REQUIRE(copied);
    CHECK(SameBytes(copied.Value(), bytes.Value()));
    NodePropertyWriter other(env.allocator, entrySchema);
    CHECK(other.CopyField("pin", reader.Value()).Error() == ErrorCode::TypeMismatch);
}

// 값 struct 필드 하나를 Record로 쓰고, 몇 필드만 뺀 나머지를 옮긴다.
TEST(NodeGraph_PinValueWriterRecordAndExcept) {
    TestEnv env;
    REQUIRE(env.ready);
    const TypeSchema& entrySchema = GeneratedType<PinValueEntry>::Schema();
    const TypeSchema& valueSchema = GeneratedType<PropertyRecord>::Schema();
    NodePropertyWriter value(env.allocator, valueSchema);
    auto valueBytes = value.Finish();
    REQUIRE(valueBytes);

    NodePropertyWriter entry(env.allocator, entrySchema);
    CHECK(entry.WriteRecord("pin", valueSchema, valueBytes.Value().View()).Error() ==
          ErrorCode::TypeMismatch);
    CHECK(entry.WriteRecord("value", entrySchema, valueBytes.Value().View()).Error() ==
          ErrorCode::TypeMismatch);
    CHECK(entry.WriteRecord("value", valueSchema, {}).Error() == ErrorCode::InvalidArgument);
    CHECK(entry.WriteRecord("missing", valueSchema, valueBytes.Value().View()).Error() ==
          ErrorCode::NotFound);
    REQUIRE(entry.WriteText("pin", "A"));
    REQUIRE(entry.WriteRecord("value", valueSchema, valueBytes.Value().View()));
    CHECK(entry.WriteRecord("value", valueSchema, valueBytes.Value().View()).Error() ==
          ErrorCode::AlreadyExists);
    auto bytes = entry.Finish();
    REQUIRE(bytes);
    auto reader = NodePropertyReader::Open(env.allocator, bytes.Value().View(), entrySchema);
    REQUIRE(reader);
    CHECK(reader.Value().OpenStruct("value", valueSchema));

    // 아무것도 빼지 않으면 같은 byte다. 뺀 필드는 새 값을 쓴다.
    NodePropertyWriter all(env.allocator, entrySchema);
    REQUIRE(all.CopyFieldsExcept(reader.Value(), {}));
    auto allBytes = all.Finish();
    REQUIRE(allBytes);
    CHECK(SameBytes(allBytes.Value(), bytes.Value()));

    const StringView renamed[] = {"pin"};
    NodePropertyWriter changed(env.allocator, entrySchema);
    REQUIRE(changed.CopyFieldsExcept(reader.Value(), renamed));
    REQUIRE(changed.WriteText("pin", "B"));
    auto changedBytes = changed.Finish();
    REQUIRE(changedBytes);
    auto changedReader =
        NodePropertyReader::Open(env.allocator, changedBytes.Value().View(), entrySchema);
    REQUIRE(changedReader);
    CHECK(changedReader.Value().ReadText("pin").Value() == "B");
    CHECK(changedReader.Value().OpenStruct("value", valueSchema));

    // 새 값을 먼저 쓰고 나머지를 옮겨도 같다.
    NodePropertyWriter first(env.allocator, entrySchema);
    REQUIRE(first.WriteText("pin", "B"));
    REQUIRE(first.CopyFieldsExcept(reader.Value(), renamed));
    auto firstBytes = first.Finish();
    REQUIRE(firstBytes);
    CHECK(SameBytes(firstBytes.Value(), changedBytes.Value()));
    // 빼지 않은 필드를 이미 썼으면 겹친다.
    NodePropertyWriter twice(env.allocator, entrySchema);
    REQUIRE(twice.WriteText("pin", "B"));
    CHECK(twice.CopyFieldsExcept(reader.Value(), {}).Error() == ErrorCode::AlreadyExists);

    const StringView unknown[] = {"missing"};
    NodePropertyWriter refused(env.allocator, entrySchema);
    CHECK(refused.CopyFieldsExcept(reader.Value(), unknown).Error() == ErrorCode::NotFound);
}

// 다른 종류의 Record에서는 이름과 형이 같은 필드만 온다. 이미 쓴 필드와 뺀 필드는 그대로다.
TEST(NodeGraph_PinValueWriterMatchingFields) {
    TestEnv env;
    REQUIRE(env.ready);
    const TypeSchema& retainedSchema = GeneratedType<RetainedPin>::Schema();
    const TypeSchema& entrySchema = GeneratedType<PinValueEntry>::Schema();
    const TypeSchema& valueSchema = GeneratedType<PropertyRecord>::Schema();
    NodePropertyWriter value(env.allocator, valueSchema);
    auto valueBytes = value.Finish();
    REQUIRE(valueBytes);

    NodePropertyWriter retained(env.allocator, retainedSchema);
    REQUIRE(retained.WriteInteger("lastType", 7));
    REQUIRE(retained.WriteRecord("value", valueSchema, valueBytes.Value().View()));
    auto bytes = retained.Finish();
    REQUIRE(bytes);
    auto source = NodePropertyReader::Open(env.allocator, bytes.Value().View(), retainedSchema);
    REQUIRE(source);

    NodePropertyWriter entry(env.allocator, entrySchema);
    REQUIRE(entry.WriteText("pin", "A"));
    REQUIRE(entry.CopyMatchingFields(source.Value(), {}));
    auto entryBytes = entry.Finish();
    REQUIRE(entryBytes);
    auto shown = NodePropertyReader::Open(env.allocator, entryBytes.Value().View(), entrySchema);
    REQUIRE(shown);
    CHECK(shown.Value().ReadText("pin").Value() == "A");
    auto copied = shown.Value().Find("value");
    CHECK(copied && copied.Value());

    // 뺀 필드와 이미 쓴 필드는 옮기지 않는다. 없는 이름을 빼도 된다.
    const StringView except[] = {"value", "missing"};
    NodePropertyWriter without(env.allocator, entrySchema);
    REQUIRE(without.CopyMatchingFields(source.Value(), except));
    auto withoutBytes = without.Finish();
    REQUIRE(withoutBytes);
    auto empty = NodePropertyReader::Open(env.allocator, withoutBytes.Value().View(), entrySchema);
    REQUIRE(empty);
    auto left = empty.Value().Find("value");
    CHECK(left && !left.Value());

    NodePropertyWriter twice(env.allocator, entrySchema);
    REQUIRE(twice.WriteRecord("value", valueSchema, valueBytes.Value().View()));
    CHECK(twice.CopyMatchingFields(source.Value(), {}));
}

// 목록을 이어 붙이면 순서가 그대로고 옮긴 쪽은 빈다. 자신은 붙이지 못한다.
TEST(NodeGraph_CommandListAppend) {
    TestEnv env;
    REQUIRE(env.ready);
    GraphCommandList first(env.allocator);
    GraphCommandList second(env.allocator);
    REQUIRE(first.ClearBookmark(Id(1), 1));
    REQUIRE(second.ClearBookmark(Id(1), 2));
    REQUIRE(second.ClearBookmark(Id(1), 3));
    REQUIRE(first.Append(second));
    CHECK(second.Size() == 0);
    REQUIRE(first.Size() == 3);
    for (usize index = 0; index < 3; ++index) {
        CHECK(first.View()[index].bookmark.number == index + 1);
    }

    REQUIRE(first.Append(second));
    CHECK(first.Size() == 3);
    CHECK(first.Append(first).Error() == ErrorCode::InvalidArgument);
    CHECK(first.Size() == 3);
}

// 기본값과 같으면 저장 값이 없을 때 명령 없음, 있으면 Reset이다. 다르면 Set(Encode byte)이다.
TEST(NodeGraph_PinValueCommandsDefault) {
    TestEnv env;
    REQUIRE(env.ready);
    PinValueFixture fixture(env);
    REQUIRE(fixture.info.kind == GraphPinValueKind::Float);
    REQUIRE(fixture.Build(0.5));
    CHECK(fixture.commands.Size() == 0);

    REQUIRE(fixture.Build(2.0));
    REQUIRE(fixture.commands.Size() == 1);
    const GraphCommand& set = fixture.commands.View()[0];
    CHECK(set.kind == GraphCommandKind::SetInputDefault);
    CHECK(set.graph == Id(100));
    CHECK(set.node == Id(1));
    CHECK(set.pin == env.pinA);
    CHECK(SameBytes(set.bytes, PinValueTestRecord(env.allocator, 2.0f, false)));

    PinValueFixture stored(env);
    REQUIRE(stored.Store(PinValueTestRecord(env.allocator, 2.0f, false)));
    REQUIRE(stored.Build(0.5));
    REQUIRE(stored.commands.Size() == 1);
    CHECK(stored.commands.View()[0].kind == GraphCommandKind::ResetInputDefault);
    CHECK(stored.commands.View()[0].pin == env.pinA);
}

// 저장 값과 같은 값은 명령이 없다: 다른 writer가 쓴 같은 값(x만 쓴 Record)과 double 0.1이 float으로
// 왕복한 값도 같다.
TEST(NodeGraph_PinValueCommandsSameAsStored) {
    TestEnv env;
    REQUIRE(env.ready);
    PinValueFixture partial(env);
    REQUIRE(partial.Store(PinValueTestRecord(env.allocator, 3.0f, true)));
    REQUIRE(partial.Build(3.0));
    CHECK(partial.commands.Size() == 0);
    REQUIRE(partial.Build(4.0));
    CHECK(partial.commands.Size() == 1);

    PinValueFixture tenth(env);
    REQUIRE(tenth.Store(PinValueTestRecord(env.allocator, 0.1f, false)));
    GraphPinValue shown;
    REQUIRE(tenth.schema.DecodePinValue(tenth.query, tenth.node.inputDefaults[0].value.bytes.View(),
                                        shown));
    CHECK(shown.components[0] != 0.1);
    REQUIRE(tenth.Build(shown.components[0]));
    CHECK(tenth.commands.Size() == 0);
    REQUIRE(tenth.Build(0.1));
    CHECK(tenth.commands.Size() == 0);
}

// 저장 값이 손상이면 새 값이 덮는다(Set). 기본값과 같은 새 값은 Reset이다.
TEST(NodeGraph_PinValueCommandsCorruptStored) {
    TestEnv env;
    REQUIRE(env.ready);
    PinValueFixture fixture(env);
    Array<uint8> garbage(env.allocator);
    const uint8 junk[] = {1, 2, 3};
    REQUIRE(garbage.TryAppend(Span<const uint8>(junk, 3)));
    REQUIRE(fixture.Store(Move(garbage)));
    REQUIRE(fixture.Build(2.0));
    REQUIRE(fixture.commands.Size() == 1);
    CHECK(fixture.commands.View()[0].kind == GraphCommandKind::SetInputDefault);
    REQUIRE(fixture.Build(0.5));
    REQUIRE(fixture.commands.Size() == 2);
    CHECK(fixture.commands.View()[1].kind == GraphCommandKind::ResetInputDefault);
}

// 거부: 비유한 성분은 schema 전에 공용 사유, schema 거부는 사유 code, 고아 핀(서술 없음)·kind
// 불일치·allocator 없음은 사유 없는 InvalidArgument다. 거부는 명령을 더하지 않는다.
TEST(NodeGraph_PinValueCommandsReject) {
    TestEnv env;
    REQUIRE(env.ready);
    PinValueFixture fixture(env);
    const uint32 before = fixture.schema.encodeCalls;
    volatile double huge = NumericLimits<double>::Max();
    const double infinity = huge * 2.0;
    auto infinite = fixture.Build(infinity);
    CHECK(infinite.Error() == ErrorCode::InvalidArgument);
    CHECK(fixture.reject.nonFinite);
    CHECK(fixture.schema.encodeCalls == before);
    auto nan = fixture.Build(infinity - infinity);
    CHECK(nan.Error() == ErrorCode::InvalidArgument);
    CHECK(fixture.reject.nonFinite);

    auto large = fixture.Build(PinValueTestLimit + 1.0);
    CHECK(large.Error() == ErrorCode::InvalidArgument);
    CHECK(!fixture.reject.nonFinite);
    CHECK(fixture.reject.reasonCode == PinValueTestReason);
    CHECK(fixture.schema.PinValueRejectMessage(fixture.reject.reasonCode) == PinValueTestMessage);

    fixture.query.descriptor = nullptr;
    CHECK(fixture.Build(2.0).Error() == ErrorCode::InvalidArgument);
    CHECK(fixture.reject.reasonCode == 0);
    fixture.query.descriptor = &fixture.descriptor;
    fixture.query.allocator = nullptr;
    CHECK(fixture.Build(2.0).Error() == ErrorCode::InvalidArgument);
    fixture.query.allocator = &env.allocator;

    GraphPinValue wrong;
    wrong.kind = GraphPinValueKind::Vector2;
    CHECK(BuildPinValueCommands(fixture.schema, fixture.query, fixture.info, wrong,
                                fixture.commands, fixture.reject)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(fixture.commands.Size() == 0);
}

// schema 기본 hook: 서술 None, 읽기·쓰기 Unsupported, 사유 문구 없음. FindInputDefault는 그 핀의
// 저장 값만 찾는다.
TEST(NodeGraph_PinValueSchemaDefaults) {
    TestEnv env;
    REQUIRE(env.ready);
    PinValueFixture fixture(env);
    GraphPinValueInfo info;
    info.kind = GraphPinValueKind::Float;
    REQUIRE(env.schema.DescribePinValue(fixture.query, info));
    CHECK(info.kind == GraphPinValueKind::None);
    GraphPinValue value;
    CHECK(env.schema.DecodePinValue(fixture.query, Span<const uint8>(), value).Error() ==
          ErrorCode::Unsupported);
    Array<uint8> out(env.allocator);
    GraphPinValueReject reject;
    CHECK(env.schema.EncodePinValue(fixture.query, value, out, reject).Error() ==
          ErrorCode::Unsupported);
    CHECK(env.schema.PinValueRejectMessage(1).IsEmpty());

    CHECK(FindInputDefault(fixture.node, env.pinA) == nullptr);
    REQUIRE(fixture.Store(PinValueTestRecord(env.allocator, 1.0f, false)));
    CHECK(FindInputDefault(fixture.node, env.pinA) == &fixture.node.inputDefaults[0]);
    CHECK(FindInputDefault(fixture.node, env.pinB) == nullptr);
    CHECK(GraphPinValueComponentCount(GraphPinValueKind::Color) == 4);
    CHECK(GraphPinValueComponentCount(GraphPinValueKind::Vector3) == 3);
    CHECK(GraphPinValueComponentCount(GraphPinValueKind::Integer) == 0);
}

// 값이 있거나 없는 Optional은 그 필드가 있는 ControlRig의 곡선 노드 시험이 읽는다.
TEST(NodeGraph_OptionalFloatRefusesOtherFields) {
    TestEnv env;
    REQUIRE(env.ready);
    const Array<uint8> bytes = PinValueTestRecord(env.allocator, 1.0f, false);
    auto reader =
        NodePropertyReader::Open(env.allocator, bytes.View(), GeneratedType<Vec4>::Schema());
    REQUIRE(reader);
    CHECK(reader.Value().ReadOptionalFloat("x").Error() == ErrorCode::TypeMismatch);
    CHECK(reader.Value().ReadOptionalFloat("missing").Error() == ErrorCode::NotFound);
}

} // namespace node_graph_pin_value_tests_file
