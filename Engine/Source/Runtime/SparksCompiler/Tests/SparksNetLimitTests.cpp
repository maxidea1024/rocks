#include <Core/Containers/OrderedMap.h>
#include <Core/Containers/OrderedSet.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <NetReplication/NetSchema.h>
#include <Object/ContainerValueOps.h>
#include <Object/NetContainers.h>
#include <Platform/Fatal.h>
#include <SparksCompiler/Compilation.h>
#include <SparksCompiler/Diagnostic.h>
#include <SparksCompiler/Source.h>
#include <SparksVm/Bytecode.h>
#include <TestSupport/Test.h>

// 컴파일러의 `@net` 크기 계산을 엔진과 대조하는 시험이다(Docs/Design/ScriptRuntime/56-EI7b.ko.md
// 7b-D4). 원소 타입마다 엔진 NetSchema가 받는 가장 큰 MaxCount를 구하고, 컴파일러가 그 값을 받고
// 하나 큰 값에 S1012를 내는지 본다. 한쪽의 상수나 식이 바뀌면 여기서 실패한다.
using namespace rocks;
using namespace rocks::sparks;
namespace sparks_net_limit_tests_file {

namespace {

constexpr StringView Schema =
    R"({ "format": 1, "package": "Rocks", "module": "Engine", "types": [
{ "name": "Actor", "id": "5a7e0000000000000000000000000001", "kind": "object", "scriptExtensible": true },
{ "name": "DataAsset", "id": "5a7e0000000000000000000000000005", "kind": "asset" }
] })";

// program을 검사한 진단 수와 그 가운데 code의 수다.
struct Outcome {
    usize all = 0;
    usize matching = 0;
};

Outcome Check(StringView program, DiagnosticCode code, bool print = false) noexcept {
    SystemAllocator allocator;
    SourceSet sources(allocator);
    DiagnosticList diagnostics(allocator);
    Compilation compilation(allocator, sources);
    auto manifest = sources.TryAdd("Game/SparksPackage.json5",
                                   R"({ name: "Game", sparks: 1, profile: "full" })", diagnostics);
    auto schema = sources.TryAdd("Schema/Engine.sparkbind.json", Schema, diagnostics);
    auto source = sources.TryAdd("Game/Main.spark", program, diagnostics);
    Outcome outcome{~usize{0}, ~usize{0}};
    if (!manifest || !schema || !source || !compilation.AddBindingSchema(schema.Value())) {
        return outcome;
    }

    auto package = compilation.AddPackage(manifest.Value());
    if (!package || !compilation.AddModule(package.Value(), source.Value(), "Main.spark") ||
        !compilation.Check(diagnostics)) {
        return outcome;
    }

    outcome = Outcome{};
    outcome.all = diagnostics.Count();
    for (usize index = 0; index < diagnostics.Count(); ++index) {
        outcome.matching += diagnostics[index].Code() == code ? 1 : 0;
    }

    if (print && outcome.all != 0) {
        StringBuilder<4096> out(allocator);
        static_cast<void>(AppendDiagnostics(out, sources, diagnostics));
        platform::WriteDiagnostic(out.View().Data(), out.ByteCount());
    }

    return outcome;
}

void* Same(void* value) noexcept {
    return value;
}

// 원소가 element인 컨테이너의 엔진 schema가 maxCount를 받는지다.
bool EngineAccepts(net::NetValueShape shape, uint32 maxCount, uint32 maxElementBytes,
                   bool predicted) noexcept {
    const FieldNetMeta meta{
        .predicted = predicted, .maxCount = maxCount, .maxElementBytes = maxElementBytes};
    shape.net = &meta;
    return net::NetSchema::TryMake(
               {.name = "A", .fields = Span<const net::NetValueShape>(&shape, 1)})
        .IsOk();
}

uint32 LargestAccepted(const net::NetValueShape& shape, uint32 maxElementBytes,
                       bool predicted) noexcept {
    uint32 low = 0; // 받는다고 본다(0은 시험하지 않는다)
    uint32 high = net::NetMaxElementCount + 1;
    while (low + 1 < high) {
        const uint32 middle = low + (high - low) / 2;
        if (EngineAccepts(shape, middle, maxElementBytes, predicted)) {
            low = middle;
        } else {
            high = middle;
        }
    }

    return low;
}

struct Case {
    StringView type;
    ValueKind container = ValueKind::Array;
    Span<const net::NetValueShape> parts{};
    uint32 maxElementBytes = 0;
    bool predicted = false;
};

const RuntimeContainerOps* OpsOf(const Case& entry) noexcept {
    // 원소마다 복제하는 컨테이너는 이름이 `Net`으로 시작한다.
    if (entry.type.StartsWith("NetArray<")) {
        return rocks::detail::ContainerOpsOf<NetArray<int32>>();
    }

    if (entry.type.StartsWith("NetList<")) {
        return rocks::detail::ContainerOpsOf<NetList<int32>>();
    }

    if (entry.type.StartsWith("NetMap<")) {
        return rocks::detail::ContainerOpsOf<NetMap<int32, int32>>();
    }

    if (entry.type.StartsWith("NetSet<")) {
        return rocks::detail::ContainerOpsOf<NetSet<int32>>();
    }

    switch (entry.container) {
    case ValueKind::Set:
        return rocks::detail::ContainerOpsOf<OrderedSet<int32>>();
    case ValueKind::Map:
        return rocks::detail::ContainerOpsOf<OrderedMap<int32, int32>>();
    default:
        return rocks::detail::ContainerOpsOf<Array<int32>>();
    }
}

constexpr net::NetValueShape Plain(ValueKind kind) noexcept {
    return {.kind = kind};
}

constexpr net::NetValueShape Member(ValueKind kind, uint64 id,
                                    const FieldNetMeta* net = nullptr) noexcept {
    return {.id = {9, id}, .name = "m", .kind = kind, .net = net, .address = &Same};
}

// 컴파일러가 count를 받고(진단 0) count + 1에 S1012 하나를 내는지다.
void CheckBoundary(const Case& entry, uint32 count) noexcept {
    SystemAllocator allocator;
    for (uint32 extra = 0; extra < 2; ++extra) {
        StringBuilder<1024> program(allocator);
        program.Append(
            "struct Item { var Count: int32 = 0; var Ratio: float32 = 0.0; "
            "@net(MaxCount: 12) var Name: string = \"\"; "
            "@net(Min: 0, Max: 100) var Part: int = 0; "
            "@net(Min: 0, Max: 1, Precision: 0.1) var Fill: float = 0.0; "
            "var Extra: int32? = null; }\n"
            "struct Small { @net(Min: 0, Max: 1, Precision: 0.01) var Real: float = 0.0; "
            "@net(Min: 0, Max: 1, Precision: 0.01) var Half: float32 = 0.0; "
            "@net(Precision: 0.5) var Step: float32 = 0.0; }\n"
            "class A : Actor { @net(");
        program.AppendFormat("{}MaxCount: {}", entry.predicted ? "Predicted, " : "", count + extra);
        if (entry.maxElementBytes != 0) {
            program.AppendFormat(", MaxElementBytes: {}", entry.maxElementBytes);
        }

        if (entry.type.StartsWith("Net")) {
            program.AppendFormat(") let X = {}(); }}\n", entry.type);
        } else {
            program.AppendFormat(") var X: {} = []; }}\n", entry.type);
        }

        REQUIRE(!program.HasFailed());
        const Outcome outcome = Check(program.View(), DiagnosticCode::NetSchemaLimit, extra == 0);
        CHECK(outcome.all == extra);
        CHECK(outcome.matching == extra);
        if (outcome.all != extra || outcome.matching != extra) {
            StringBuilder<256> note(allocator);
            note.AppendFormat("{} with MaxCount {}\n", entry.type, count + extra);
            platform::WriteDiagnostic(note.View().Data(), note.ByteCount());
        }
    }
}

} // namespace

TEST(SparksNetLimits_ContainersMatchTheEngine) {
    const net::NetValueShape boolean = Plain(ValueKind::Bool);
    const net::NetValueShape int8Shape = Plain(ValueKind::Int8);
    const net::NetValueShape int16Shape = Plain(ValueKind::UInt16);
    const net::NetValueShape int32Shape = Plain(ValueKind::Int32);
    const net::NetValueShape int64Shape = Plain(ValueKind::Int64);
    const net::NetValueShape float32Shape = Plain(ValueKind::Float32);
    const net::NetValueShape float64Shape = Plain(ValueKind::Float64);
    const net::NetValueShape text = Plain(ValueKind::Utf8String);
    const net::NetValueShape object = Plain(ValueKind::WeakObjectReference);
    const net::NetValueShape classes = Plain(ValueKind::ClassReference);
    const net::NetValueShape soft = Plain(ValueKind::SoftObjectReference);
    const net::NetValueShape vector{.kind = ValueKind::Struct, .math = net::NetMathType::Vec3d};
    const net::NetValueShape components[] = {
        Member(ValueKind::Float64, 1), Member(ValueKind::Float64, 2), Member(ValueKind::Float64, 3),
        Member(ValueKind::Float64, 4)};
    const net::NetValueShape vector2{.kind = ValueKind::Struct,
                                     .children = Span<const net::NetValueShape>(components, 2)};
    const net::NetValueShape vector4{.kind = ValueKind::Struct,
                                     .children = Span<const net::NetValueShape>(components, 4)};
    const FieldNetMeta name{.maxCount = 12};
    const FieldNetMeta part{.hasRange = true, .integerSpan = 100};
    const FieldNetMeta fill{.hasRange = true, .realMaximum = 1.0, .precision = 0.1};
    net::NetValueShape maybe = Member(ValueKind::Optional, 6);
    maybe.container = rocks::detail::ContainerOpsOf<Optional<int32>>();
    maybe.children = Span<const net::NetValueShape>(&int32Shape, 1);
    const net::NetValueShape members[] = {Member(ValueKind::Int32, 1),
                                          Member(ValueKind::Float32, 2),
                                          Member(ValueKind::Utf8String, 3, &name),
                                          Member(ValueKind::Int64, 4, &part),
                                          Member(ValueKind::Float64, 5, &fill),
                                          maybe};
    const net::NetValueShape item{.kind = ValueKind::Struct, .children = members};
    // 예측 필드의 실수는 범위로 줄인 크기가 아니라 온전한 크기로 센다.
    const FieldNetMeta hundredth{.hasRange = true, .realMaximum = 1.0, .precision = 0.01};
    const FieldNetMeta half{.precision = 0.5};
    const net::NetValueShape smallMembers[] = {Member(ValueKind::Float64, 1, &hundredth),
                                               Member(ValueKind::Float32, 2, &hundredth),
                                               Member(ValueKind::Float32, 3, &half)};
    const net::NetValueShape small{.kind = ValueKind::Struct, .children = smallMembers};
    const net::NetValueShape textToInt[] = {text, int64Shape};
    const net::NetValueShape intToText[] = {int32Shape, text};
    const auto one = [](const net::NetValueShape& shape) noexcept {
        return Span<const net::NetValueShape>(&shape, 1);
    };
    const Case cases[] = {{"Array<bool>", ValueKind::Array, one(boolean)},
                          {"Array<int8>", ValueKind::Array, one(int8Shape)},
                          {"Array<uint16>", ValueKind::Array, one(int16Shape)},
                          {"Array<int32>", ValueKind::Array, one(int32Shape)},
                          {"Array<int>", ValueKind::Array, one(int64Shape)},
                          {"Array<float32>", ValueKind::Array, one(float32Shape)},
                          {"Array<float>", ValueKind::Array, one(float64Shape)},
                          {"Array<string>", ValueKind::Array, one(text), 24},
                          {"Array<string>", ValueKind::Array, one(text)},
                          {"Array<Actor>", ValueKind::Array, one(object)},
                          {"Array<Class<Actor>>", ValueKind::Array, one(classes)},
                          {"Array<Soft<DataAsset>>", ValueKind::Array, one(soft)},
                          {"Array<vec2>", ValueKind::Array, one(vector2)},
                          {"Array<vec3>", ValueKind::Array, one(vector)},
                          {"Array<vec4>", ValueKind::Array, one(vector4)},
                          {"Array<Item>", ValueKind::Array, one(item)},
                          {"Array<Small>", ValueKind::Array, one(small)},
                          {"Array<Small>", ValueKind::Array, one(small), 0, true},
                          {"Array<Item>", ValueKind::Array, one(item), 0, true},
                          {"Array<vec3>", ValueKind::Array, one(vector), 0, true},
                          {"Set<int32>", ValueKind::Set, one(int32Shape)},
                          {"Set<string>", ValueKind::Set, one(text), 40},
                          {"Map<string, int>", ValueKind::Map, textToInt, 24},
                          {"Map<int32, string>", ValueKind::Map, intToText, 100},
                          {"NetArray<bool>", ValueKind::Array, one(boolean)},
                          {"NetArray<int32>", ValueKind::Array, one(int32Shape)},
                          {"NetArray<string>", ValueKind::Array, one(text)},
                          {"NetArray<string>", ValueKind::Array, one(text), 24},
                          {"NetArray<Item>", ValueKind::Array, one(item)},
                          {"NetList<vec3>", ValueKind::Array, one(vector)},
                          {"NetList<Actor>", ValueKind::Array, one(object)},
                          {"NetSet<int>", ValueKind::Set, one(int64Shape)},
                          {"NetSet<string>", ValueKind::Set, one(text), 40},
                          {"NetMap<string, int>", ValueKind::Map, textToInt, 24},
                          {"NetMap<int32, string>", ValueKind::Map, intToText, 100}};
    for (const Case& entry : cases) {
        const net::NetValueShape shape{.id = {1, 1},
                                       .name = "X",
                                       .kind = entry.container,
                                       .container = OpsOf(entry),
                                       .children = entry.parts};
        const uint32 count = LargestAccepted(shape, entry.maxElementBytes, entry.predicted);
        if (count == 0 || count >= net::NetMaxElementCount) {
            platform::WriteDiagnostic(entry.type.Data(), entry.type.ByteCount());
        }

        REQUIRE(count > 0 && count < net::NetMaxElementCount);
        CheckBoundary(entry, count);
    }
}

// 표준 복제 컨테이너의 기록 하나에 담는 문자열의 상한이 엔진과 같다.
TEST(SparksNetLimits_NetElementTextMatchesTheEngine) {
    SystemAllocator allocator;
    const net::NetValueShape text = Plain(ValueKind::Utf8String);
    const net::NetValueShape textToText[] = {text, text};
    const Case cases[] = {
        {"NetArray<string>", ValueKind::Array, Span<const net::NetValueShape>(&text, 1)},
        {"NetSet<string>", ValueKind::Set, Span<const net::NetValueShape>(&text, 1)},
        {"NetMap<string, string>", ValueKind::Map, textToText}};
    for (const Case& entry : cases) {
        const net::NetValueShape shape{.id = {1, 1},
                                       .name = "X",
                                       .kind = entry.container,
                                       .container = OpsOf(entry),
                                       .children = entry.parts};
        uint32 low = 0;
        uint32 high = net::NetMaxElementCount + 1;
        while (low + 1 < high) {
            const uint32 middle = low + (high - low) / 2;
            (EngineAccepts(shape, 1, middle, false) ? low : high) = middle;
        }

        REQUIRE(low > 0 && low < net::NetMaxElementCount);
        for (uint32 extra = 0; extra < 2; ++extra) {
            StringBuilder<256> program(allocator);
            program.AppendFormat("class A : Actor {{ @net(MaxCount: 1, MaxElementBytes: {}) let X "
                                 "= {}(); }}\n",
                                 low + extra, entry.type);
            const Outcome outcome =
                Check(program.View(), DiagnosticCode::NetSchemaLimit, extra == 0);
            CHECK(outcome.all == extra && outcome.matching == extra);
        }
    }
}

// MaxCount를 생략한 표준 복제 컨테이너의 기본값이 엔진과 같다.
TEST(SparksNetLimits_NetDefaultCountMatchesTheEngine) {
    const net::NetValueShape number = Plain(ValueKind::Int32);
    const Case entry{"NetArray<int32>", ValueKind::Array,
                     Span<const net::NetValueShape>(&number, 1)};
    const net::NetValueShape shape{.id = {1, 1},
                                   .name = "X",
                                   .kind = entry.container,
                                   .container = OpsOf(entry),
                                   .children = entry.parts};
    const auto made =
        net::NetSchema::TryMake({.name = "A", .fields = Span<const net::NetValueShape>(&shape, 1)});
    REQUIRE(made);
    CHECK(made.Value()->FieldNode(0).maxCount == BytecodeNetContainerDefaultCount);
}

// 실수 범위의 칸 수와 받는 범위가 엔진과 같다. 나누어떨어지는 범위가 계산 오차로 한 칸 늘지 않는
// 것도 같아야 한다.
TEST(SparksNetLimits_RangeStepsMatchTheEngine) {
    struct Range {
        double minimum;
        double maximum;
        double precision;
    };
    const Range ranges[] = {
        {0.0, 1.0, 0.1},           {0.0, 0.3, 0.1},          {-1.0, 1.0, 0.01},
        {0.0, 1.0, 0.3},           {0.0, 100.0, 1.0},        {0.0, 0.05, 0.1},
        {1.0e9, 1.0e9 + 1.0, 0.1}, {0.0, 4294967295.0, 1.0}, {0.0, 4294967296.0, 1.0},
        {0.0, 1.0, 1.0e-12},       {-1.0e308, 1.0e308, 1.0}, {1.0, 1.0, 0.1}};
    const auto bitsOf = [](uint64 value) noexcept {
        uint64 bits = 0;
        for (; value != 0; value >>= 1) {
            ++bits;
        }

        return bits;
    };
    for (const Range& range : ranges) {
        const FieldNetMeta meta{.hasRange = true,
                                .realMinimum = range.minimum,
                                .realMaximum = range.maximum,
                                .precision = range.precision};
        const net::NetValueShape shape{
            .id = {1, 1}, .name = "X", .kind = ValueKind::Float64, .net = &meta};
        const auto made = net::NetSchema::TryMake(
            {.name = "A", .fields = Span<const net::NetValueShape>(&shape, 1)});
        const bool fits = BytecodeNetRangeFits(range.minimum, range.maximum, range.precision);
        CHECK(made.IsOk() == fits);
        if (made && fits) {
            const uint64 steps =
                BytecodeNetRangeSteps(range.minimum, range.maximum, range.precision);
            CHECK(made.Value()->FieldNode(0).maxBits == bitsOf(steps));
        }
    }

    CHECK(BytecodeNetRangeSteps(0.0, 1.0, 0.1) == 10);
    CHECK(BytecodeNetRangeSteps(0.0, 0.3, 0.1) == 3);
    CHECK(BytecodeNetRangeSteps(0.0, 1.0, 0.3) == 4);
    CHECK(BytecodeNetMaxCount == net::NetMaxElementCount);
}

// 필드 수와 그룹 수의 상한은 기반 클래스를 더해 센다. 넘은 클래스에서 한 번만 알린다.
TEST(SparksNetLimits_FieldsAndGroups) {
    SystemAllocator allocator;
    const auto fieldsIn = [&](usize base, usize derived) noexcept {
        StringBuilder<32768> program(allocator);
        program.Append("open class B : Actor {\n");
        for (usize index = 0; index < base; ++index) {
            program.AppendFormat("    @net var B{} = 0;\n", index);
        }

        program.Append("}\n\nclass D : B {\n");
        for (usize index = 0; index < derived; ++index) {
            program.AppendFormat("    @net var D{} = 0;\n", index);
        }

        program.Append("}\n");
        CHECK(!program.HasFailed());
        return Check(program.View(), DiagnosticCode::NetSchemaLimit);
    };
    CHECK(fieldsIn(200, net::NetMaxSchemaFields - 200).all == 0);
    const Outcome over = fieldsIn(200, net::NetMaxSchemaFields - 200 + 3);
    CHECK(over.all == 1 && over.matching == 1);
    // 기반이 이미 넘었으면 기반에서만 알린다.
    const Outcome base = fieldsIn(net::NetMaxSchemaFields + 1, 2);
    CHECK(base.all == 1 && base.matching == 1);

    const auto groupsIn = [&](usize count) noexcept {
        StringBuilder<4096> program(allocator);
        program.Append("open class B : Actor {\n");
        for (usize index = 0; index < count; ++index) {
            if (index == 4) {
                program.Append("}\n\nclass D : B {\n");
            }

            program.AppendFormat("    @net(Group: \"G{}\") var G{} = 0;\n", index, index);
        }

        program.Append("    @net(Group: \"G0\") var Again = 0;\n}\n");
        CHECK(!program.HasFailed());
        return Check(program.View(), DiagnosticCode::NetSchemaLimit);
    };
    CHECK(groupsIn(net::NetMaxSchemaGroups).all == 0);
    const Outcome groups = groupsIn(net::NetMaxSchemaGroups + 2);
    CHECK(groups.all == 1 && groups.matching == 1);
}

// RPC 인자에 든 컨테이너의 상한이 엔진과 같다. 컨테이너마다 재므로 struct 안의 둘은 합치지 않는다.
TEST(SparksNetLimits_RpcArgumentsMatchTheEngine) {
    SystemAllocator allocator;
    const auto accepts = [](uint32 bytes) noexcept {
        const FieldNetMeta text{.maxCount = bytes};
        const net::NetValueShape line = Member(ValueKind::Utf8String, 1, &text);
        const net::NetValueShape item{.kind = ValueKind::Struct,
                                      .children = Span<const net::NetValueShape>(&line, 1)};
        const net::NetValueShape lines{.id = {1, 1},
                                       .name = "lines",
                                       .kind = ValueKind::Array,
                                       .container = rocks::detail::ContainerOpsOf<Array<int32>>(),
                                       .children = Span<const net::NetValueShape>(&item, 1)};
        return net::NetSchema::TryMake({.name = "Send",
                                        .fields = Span<const net::NetValueShape>(&lines, 1),
                                        .arguments = true})
            .IsOk();
    };
    uint32 low = 0;
    uint32 high = net::NetMaxElementCount + 1;
    while (low + 1 < high) {
        const uint32 middle = low + (high - low) / 2;
        (accepts(middle) ? low : high) = middle;
    }

    REQUIRE(low > 0 && low < net::NetMaxElementCount);
    constexpr StringView Parameters[] = {"lines: Array<Line>", "pages: Pages"};
    for (const StringView parameter : Parameters) {
        for (uint32 extra = 0; extra < 2; ++extra) {
            StringBuilder<512> program(allocator);
            program.AppendFormat("struct Line {{ @net(MaxCount: {}) var Label: string = \"\"; }}\n"
                                 "struct Pages {{ var Left: Array<Line> = []; "
                                 "var Right: Array<Line> = []; }}\n"
                                 "class A : Actor {{ @rpc(Server) fn Send({}) {{ _ = {}; }} }}\n",
                                 low + extra, parameter, parameter.SliceBytes(0, 5));
            REQUIRE(!program.HasFailed());
            const Outcome outcome =
                Check(program.View(), DiagnosticCode::NetSchemaLimit, extra == 0);
            CHECK(outcome.all == extra && outcome.matching == extra);
        }
    }
}

// RPC 수의 상한은 기반 클래스를 더해 센다. 재정의는 번호가 늘지 않는다.
TEST(SparksNetLimits_RpcCount) {
    constexpr usize MaxRpcs = 256;
    SystemAllocator allocator;
    const auto rpcsIn = [&](usize base, usize derived) noexcept {
        StringBuilder<32768> program(allocator);
        program.Append("open class B : Actor {\n    @rpc(Server) open fn First() {\n    }\n");
        for (usize index = 1; index < base; ++index) {
            program.AppendFormat("    @rpc(Server) fn B{}() {{\n    }}\n", index);
        }

        program.Append("}\n\nclass D : B {\n    override fn First() {\n    }\n");
        for (usize index = 0; index < derived; ++index) {
            program.AppendFormat("    @rpc(OwnerClient) fn D{}() {{\n    }}\n", index);
        }

        program.Append("}\n");
        CHECK(!program.HasFailed());
        return Check(program.View(), DiagnosticCode::NetSchemaLimit);
    };
    CHECK(rpcsIn(200, MaxRpcs - 200).all == 0);
    const Outcome over = rpcsIn(200, MaxRpcs - 200 + 3);
    CHECK(over.all == 1 && over.matching == 1);
    const Outcome base = rpcsIn(MaxRpcs + 1, 2);
    CHECK(base.all == 1 && base.matching == 1);
}

} // namespace sparks_net_limit_tests_file
