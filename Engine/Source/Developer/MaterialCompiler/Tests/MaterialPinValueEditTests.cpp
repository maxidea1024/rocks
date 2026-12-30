#include "MaterialGraphFixture.h"

#include <Base/InitializerList.h>
#include <MaterialSchema/MaterialPinType.h>
#include <MaterialSchema/MaterialPinValueReject.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphPinValue.h>

// 머티리얼 schema의 입력 핀 값 편집 hook 시험이다(Docs/Design/NodeGraph 11.4.7절 GD-V57): 핀 타입별
// 편집기 종류와 기본값, MaterialPinValue Record 읽기·쓰기(리플렉션 codec과 같은 byte, 번역이
// 읽는다), 성분 수·범위 검사, 명령 만들기.
using namespace rocks;
using namespace rocks::material;
namespace material_pin_value_edit_tests_file {

using namespace material_graph_fixture;
using nodegraph::GraphPinValue;
using nodegraph::GraphPinValueInfo;
using nodegraph::GraphPinValueKind;
using nodegraph::GraphPinValueQuery;
using nodegraph::GraphPinValueReject;

// 노드 하나의 핀 질의다(정의에 없는 핀 이름이면 동적 핀처럼 타입 기준이다).
struct PinValueProbe {
    PinValueProbe(TranslatorEnv& environment, GraphFixture& graph, Guid node, StringView pin,
                  MaterialPinType type) noexcept
        : env(environment), fixture(graph) {
        query.graph = MainGraphId;
        query.node = fixture.Find(node);
        query.pin = env.Intern(pin);
        query.type = static_cast<nodegraph::PinTypeId>(type);
        query.allocator = &env.allocator;
        descriptor = nodegraph::InputPin(query.pin, query.type, pin);
        query.descriptor = &descriptor;
    }

    GraphPinValueInfo Describe() noexcept {
        GraphPinValueInfo info;
        described = env.schema.DescribePinValue(query, info).IsOk();
        return info;
    }

    Result<void> Decode(const Array<uint8>& bytes, GraphPinValue& out) noexcept {
        return env.schema.DecodePinValue(query, bytes.View(), out);
    }

    Result<void> Encode(const GraphPinValue& value, Array<uint8>& out) noexcept {
        reject = GraphPinValueReject{};
        return env.schema.EncodePinValue(query, value, out, reject);
    }

    TranslatorEnv& env;
    GraphFixture& fixture;
    nodegraph::PinDescriptor descriptor;
    GraphPinValueQuery query;
    GraphPinValueReject reject;
    bool described = false;
};

GraphPinValue PinValueOf(GraphPinValueKind kind, double x, double y = 0.0, double z = 0.0,
                         double w = 0.0) noexcept {
    GraphPinValue value;
    value.kind = kind;
    value.components[0] = x;
    value.components[1] = y;
    value.components[2] = z;
    value.components[3] = w;
    return value;
}

MaterialPinValue StoredValue(float x, float y, float z, float w, uint8 count) noexcept {
    MaterialPinValue value;
    value.x = x;
    value.y = y;
    value.z = z;
    value.w = w;
    value.componentCount = count;
    return value;
}

// 정의의 정적 핀: 핀 타입과 정의 기본값이 kind·기본값을 정한다(Numeric은 기본값 폭). 기본값이
// 없거나 HideValue면 None이다.
TEST(MaterialPinValue_DescribeStaticPins) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    const Guid multiply = fixture.Add("Material.Multiply");
    const Guid lerp = fixture.Add("Material.LinearInterpolate");
    const Guid custom3 = fixture.Add("Material.PerInstanceCustomData3");
    const Guid branch = fixture.Add("Material.DynamicBranch");
    REQUIRE(fixture.ready);

    PinValueProbe b(env, fixture, multiply, "B", MaterialPinType::Numeric);
    GraphPinValueInfo info = b.Describe();
    REQUIRE(b.described);
    CHECK(info.kind == GraphPinValueKind::Float);
    CHECK(info.defaultValue.kind == GraphPinValueKind::Float);
    CHECK(info.defaultValue.components[0] == 1.0);
    CHECK(!info.minValue);

    PinValueProbe alpha(env, fixture, lerp, "Alpha", MaterialPinType::Numeric);
    CHECK(alpha.Describe().defaultValue.components[0] == 0.5);

    PinValueProbe offset(env, fixture, OutputNodeId, "Refraction", MaterialPinType::Float3);
    info = offset.Describe();
    CHECK(info.kind == GraphPinValueKind::Vector3);
    CHECK(info.defaultValue.components[0] == 1.0);
    CHECK(info.defaultValue.components[1] == 0.0);

    PinValueProbe wide(env, fixture, custom3, "DefaultValue", MaterialPinType::Numeric);
    info = wide.Describe();
    CHECK(info.kind == GraphPinValueKind::Color && !info.useAlpha);

    // UE가 색 견본으로 보이는 결과 노드 핀이다. 알파는 없고 불투명하다. Normal은 숫자 칸이다.
    for (const StringView key :
         {StringView("BaseColor"), StringView("EmissiveColor"), StringView("SubsurfaceColor")}) {
        PinValueProbe color(env, fixture, OutputNodeId, key, MaterialPinType::Float3);
        info = color.Describe();
        CHECK(info.kind == GraphPinValueKind::Color && !info.useAlpha);
        CHECK(info.defaultValue.kind == GraphPinValueKind::Color);
        CHECK(info.defaultValue.components[3] == 1.0);
    }

    PinValueProbe normal(env, fixture, OutputNodeId, "Normal", MaterialPinType::Float3);
    CHECK(normal.Describe().kind == GraphPinValueKind::Vector3);

    PinValueProbe uv(env, fixture, OutputNodeId, "CustomizedUv0", MaterialPinType::Float2);
    CHECK(uv.Describe().kind == GraphPinValueKind::None);
    CHECK(uv.described);

    PinValueProbe condition(env, fixture, branch, "Condition", MaterialPinType::Bool);
    CHECK(condition.Describe().kind == GraphPinValueKind::None);
}

// 동적·고아 핀(정의에 없는 이름)은 핀 타입 기준이다: Int1·UInt1 → Integer(범위), Bool → Bool,
// Double2 → Vector2, Numeric → Float, 텍스처·행렬·Int2 → None. 기본값은 0이다.
TEST(MaterialPinValue_DescribeByType) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    const Guid multiply = fixture.Add("Material.Multiply");
    REQUIRE(fixture.ready);

    struct Case {
        MaterialPinType type;
        GraphPinValueKind kind;
    };

    const Case cases[] = {{MaterialPinType::Numeric, GraphPinValueKind::Float},
                          {MaterialPinType::Double1, GraphPinValueKind::Float},
                          {MaterialPinType::Float2, GraphPinValueKind::Vector2},
                          {MaterialPinType::Double2, GraphPinValueKind::Vector2},
                          {MaterialPinType::Double3, GraphPinValueKind::Vector3},
                          {MaterialPinType::Float4, GraphPinValueKind::Vector4},
                          {MaterialPinType::Int1, GraphPinValueKind::Integer},
                          {MaterialPinType::UInt1, GraphPinValueKind::Integer},
                          {MaterialPinType::Bool, GraphPinValueKind::Bool},
                          {MaterialPinType::Int2, GraphPinValueKind::None},
                          {MaterialPinType::Float4x4, GraphPinValueKind::None},
                          {MaterialPinType::Texture2D, GraphPinValueKind::None}};
    for (const Case& entry : cases) {
        PinValueProbe probe(env, fixture, multiply, "Extra", entry.type);
        const GraphPinValueInfo info = probe.Describe();
        CHECK(probe.described);
        CHECK(info.kind == entry.kind);
        CHECK(info.defaultValue.components[0] == 0.0);
        CHECK(info.defaultValue.integer == 0);
        CHECK(!info.defaultValue.boolean);
    }

    PinValueProbe integer(env, fixture, multiply, "Extra", MaterialPinType::Int1);
    const GraphPinValueInfo info = integer.Describe();
    REQUIRE(info.minValue);
    REQUIRE(info.maxValue);
    CHECK(*info.minValue == -static_cast<double>(MaterialPinIntegerLimit));
    CHECK(*info.maxValue == static_cast<double>(MaterialPinIntegerLimit));

    PinValueProbe unknownType(env, fixture, multiply, "Extra", MaterialPinType::Numeric);
    unknownType.query.type = MaterialPinTypeCount;
    CHECK(unknownType.Describe().kind == GraphPinValueKind::None);
}

// 쓰기는 리플렉션 codec(SaveStructRecord)과 같은 byte이고, 읽으면 같은 값이며, 번역이 그 값을 쓴다.
TEST(MaterialPinValue_EncodeMatchesReflection) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    REQUIRE(fixture.ready);
    PinValueProbe offset(env, fixture, OutputNodeId, "EmissiveColor", MaterialPinType::Float3);
    Array<uint8> bytes(env.allocator);
    REQUIRE(offset.Encode(PinValueOf(GraphPinValueKind::Color, 0.25, -1.0, 2.0, 1.0), bytes));
    const Array<uint8> saved = env.Save(StoredValue(0.25f, -1.0f, 2.0f, 0.0f, 3));
    REQUIRE(!saved.IsEmpty());
    REQUIRE(bytes.Size() == saved.Size());
    bool same = true;
    for (usize index = 0; index < bytes.Size(); ++index) {
        same = same && bytes[index] == saved[index];
    }

    CHECK(same);
    GraphPinValue decoded;
    REQUIRE(offset.Decode(bytes, decoded));
    CHECK(decoded.kind == GraphPinValueKind::Color && decoded.components[3] == 1.0);
    CHECK(decoded.components[0] == 0.25);
    CHECK(decoded.components[1] == -1.0);
    CHECK(decoded.components[2] == 2.0);

    nodegraph::PinValueEntry entry(env.allocator);
    entry.pin = offset.query.pin;
    REQUIRE(entry.value.bytes.TryAppend(bytes.View()));
    REQUIRE(fixture.Find(OutputNodeId)->inputDefaults.TryPushBack(Move(entry)));
    MaterialTranslation out(env.allocator);
    REQUIRE(Translate(fixture, Traits(), out));
    REQUIRE(out.succeeded);
    const float expected[] = {0.25f, -1.0f, 2.0f};
    CHECK(IsFloatResult(out, "Emissive", expected));

    // 정수·Bool은 x 하나에 담는다.
    GraphFixture other(env);
    const Guid multiply = other.Add("Material.Multiply");
    REQUIRE(other.ready);
    PinValueProbe integer(env, other, multiply, "Extra", MaterialPinType::Int1);
    GraphPinValue count;
    count.kind = GraphPinValueKind::Integer;
    count.integer = -12;
    Array<uint8> integerBytes(env.allocator);
    REQUIRE(integer.Encode(count, integerBytes));
    GraphPinValue integerBack;
    REQUIRE(integer.Decode(integerBytes, integerBack));
    CHECK(integerBack.integer == -12);
    PinValueProbe flag(env, other, multiply, "Extra", MaterialPinType::Bool);
    GraphPinValue on;
    on.kind = GraphPinValueKind::Bool;
    on.boolean = true;
    Array<uint8> flagBytes(env.allocator);
    REQUIRE(flag.Encode(on, flagBytes));
    GraphPinValue flagBack;
    REQUIRE(flag.Decode(flagBytes, flagBack));
    CHECK(flagBack.boolean);
}

// 읽기: 넓은 핀에 성분 1개는 펼치고, 그 밖의 성분 수 불일치·Numeric 핀의 여러 성분·정수 핀의 정수
// 아닌 값·비유한·손상 byte는 CorruptData다.
TEST(MaterialPinValue_DecodeMismatch) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    const Guid multiply = fixture.Add("Material.Multiply");
    REQUIRE(fixture.ready);
    PinValueProbe offset(env, fixture, OutputNodeId, "EmissiveColor", MaterialPinType::Float3);
    GraphPinValue value;
    REQUIRE(offset.Decode(env.Save(StoredValue(2.0f, 0.0f, 0.0f, 0.0f, 1)), value));
    CHECK(value.components[0] == 2.0);
    CHECK(value.components[1] == 2.0);
    CHECK(value.components[2] == 2.0);
    CHECK(value.components[3] == 1.0);
    CHECK(offset.Decode(env.Save(StoredValue(1.0f, 1.0f, 0.0f, 0.0f, 2)), value).Error() ==
          ErrorCode::CorruptData);

    PinValueProbe b(env, fixture, multiply, "B", MaterialPinType::Numeric);
    CHECK(b.Decode(env.Save(StoredValue(1.0f, 1.0f, 1.0f, 0.0f, 3)), value).Error() ==
          ErrorCode::CorruptData);
    CHECK(b.Decode(env.Save(StoredValue(1.0f / 0.0f, 0.0f, 0.0f, 0.0f, 1)), value).Error() ==
          ErrorCode::CorruptData);
    Array<uint8> junk(env.allocator);
    const uint8 bytes[] = {9, 9, 9, 9};
    REQUIRE(junk.TryAppend(Span<const uint8>(bytes, 4)));
    CHECK(b.Decode(junk, value).Error() == ErrorCode::CorruptData);

    PinValueProbe integer(env, fixture, multiply, "Extra", MaterialPinType::Int1);
    CHECK(integer.Decode(env.Save(StoredValue(1.5f, 0.0f, 0.0f, 0.0f, 1)), value).Error() ==
          ErrorCode::CorruptData);
    CHECK(integer.Decode(env.Save(StoredValue(3.0e7f, 0.0f, 0.0f, 0.0f, 1)), value).Error() ==
          ErrorCode::CorruptData);
    REQUIRE(integer.Decode(env.Save(StoredValue(7.0f, 0.0f, 0.0f, 0.0f, 1)), value));
    CHECK(value.integer == 7);
}

// 쓰기 거부: 정수 범위 밖·float 범위 밖은 사유 code와 문구, kind 불일치는 사유 없는
// InvalidArgument다.
TEST(MaterialPinValue_EncodeReject) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    const Guid multiply = fixture.Add("Material.Multiply");
    REQUIRE(fixture.ready);
    PinValueProbe integer(env, fixture, multiply, "Extra", MaterialPinType::Int1);
    GraphPinValue big;
    big.kind = GraphPinValueKind::Integer;
    big.integer = MaterialPinIntegerLimit + 1;
    Array<uint8> out(env.allocator);
    CHECK(integer.Encode(big, out).Error() == ErrorCode::InvalidArgument);
    CHECK(integer.reject.reasonCode ==
          static_cast<uint32>(MaterialPinValueReject::IntegerOutOfRange));
    CHECK(!env.schema.PinValueRejectMessage(integer.reject.reasonCode).IsEmpty());
    big.integer = MaterialPinIntegerLimit;
    CHECK(integer.Encode(big, out));

    PinValueProbe b(env, fixture, multiply, "B", MaterialPinType::Numeric);
    Array<uint8> wide(env.allocator);
    CHECK(b.Encode(PinValueOf(GraphPinValueKind::Float, 1.0e39), wide).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(b.reject.reasonCode == static_cast<uint32>(MaterialPinValueReject::FloatOutOfRange));
    CHECK(!env.schema.PinValueRejectMessage(b.reject.reasonCode).IsEmpty());
    CHECK(b.Encode(PinValueOf(GraphPinValueKind::Vector2, 1.0), wide).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(b.reject.reasonCode == 0);
    CHECK(env.schema.PinValueRejectMessage(99).IsEmpty());
}

// 명령 만들기: 정의 기본값과 같으면 명령 없음, 다르면 Set, 리플렉션 codec이 쓴 같은 저장 값이면
// 명령 없음, 기본값으로 되돌리면 Reset이다.
TEST(MaterialPinValue_BuildCommands) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    const Guid multiply = fixture.Add("Material.Multiply");
    REQUIRE(fixture.ready);
    PinValueProbe b(env, fixture, multiply, "B", MaterialPinType::Numeric);
    const GraphPinValueInfo info = b.Describe();
    nodegraph::GraphCommandList commands(env.allocator);
    GraphPinValueReject reject;
    REQUIRE(nodegraph::BuildPinValueCommands(
        env.schema, b.query, info, PinValueOf(GraphPinValueKind::Float, 1.0), commands, reject));
    CHECK(commands.Size() == 0);
    REQUIRE(nodegraph::BuildPinValueCommands(
        env.schema, b.query, info, PinValueOf(GraphPinValueKind::Float, 3.0), commands, reject));
    REQUIRE(commands.Size() == 1);
    CHECK(commands.View()[0].kind == nodegraph::GraphCommandKind::SetInputDefault);

    fixture.SetValue(multiply, "B", PinValue(3.0f, 1));
    REQUIRE(fixture.ready);
    b.query.node = fixture.Find(multiply);
    nodegraph::GraphCommandList again(env.allocator);
    REQUIRE(nodegraph::BuildPinValueCommands(
        env.schema, b.query, info, PinValueOf(GraphPinValueKind::Float, 3.0), again, reject));
    CHECK(again.Size() == 0);
    REQUIRE(nodegraph::BuildPinValueCommands(
        env.schema, b.query, info, PinValueOf(GraphPinValueKind::Float, 1.0), again, reject));
    REQUIRE(again.Size() == 1);
    CHECK(again.View()[0].kind == nodegraph::GraphCommandKind::ResetInputDefault);
}

} // namespace material_pin_value_edit_tests_file
