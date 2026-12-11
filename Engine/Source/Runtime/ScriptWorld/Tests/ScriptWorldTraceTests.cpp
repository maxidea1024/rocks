#include <Base/Endian.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/ModuleRegistration.h>
#include <Object/PropertyPath.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <ScriptRuntime/ScriptTrace.h>
#include <ScriptRuntime/Tests/ScriptRuntimeTestSupport.h>
#include <ScriptWorld/ScriptSession.h>
#include <ScriptWorld/ScriptWorldModule.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>
#include <ScriptWorld/Tests/ScriptWorldTestSupport.h>
#include <TestSupport/Test.h>
#include <TraceAnalysis/TraceStreamDecoder.h>
#include <TraceCapture/Tests/TraceCaptureTestSupport.h>
#include <TraceCapture/TraceContext.h>
#include <TraceCapture/TraceCounter.h>
#include <TraceCapture/TraceSession.h>
#include <World/Actor.generated.h>
#include <World/World.h>

// script trace 채널 시험이다(Docs/Design/ScriptRuntime/16-EI3g.ko.md 20.6절 g3b). World 프레임의
// Tick 조각이 Script.Begin·Script.End 쌍(바닥 함수·instance·결과)으로, Tick fault가 Script.Fault로
// 남고, 함수 이름 정의(Script.Function)가 trace 세션마다 한 번 나온다. 조각 동안 상관 칸의 entity가
// instance다. 카운터 script.*가 프레임 경계에서 갱신되고, 채널을 끄면 다음 프레임에 관찰을 뗀다.
using namespace rocks;
using namespace rocks::test::script_runtime;
using namespace rocks::test::script_world;
namespace script_world_trace_tests_file {

namespace {

constexpr double Frame = 1.0 / 60.0;

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{Actor}, "kind": "object", "scriptExtensible": true }
] })";

// Fail을 켜면 Tick이 0 나눗셈 fault를 낸다(Tick 계열 fault — 그 뒤 Tick이 멈춘다).
constexpr StringView Program = R"(class Walker : Actor {
    var Ticks: int = 0;
    var Zero: int = 0;
    var Fail = false;

    on Tick() {
        Ticks = Ticks + 1;
        if (Fail) {
            Ticks = Math.Div(Ticks, Zero);
        }
    }
}
)";

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Walker", "id": "00000000000000000000000000000c01", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Walker.Ticks", "id": "00000000000000000000000000000c11", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Walker.Zero", "id": "00000000000000000000000000000c12", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Walker.Fail", "id": "00000000000000000000000000000c13", "aliases": [], "retired": false }
] })json";

constexpr TypeId WalkerType{0, 0xc01};
constexpr Guid WalkerFailId{0, 0xc13};
// 모듈 경로(Main) 뒤 함수 이름이다.
constexpr StringView TickName = "Main:Walker.on Tick";

const WorldSubsystemType ScriptOnly[] = {ScriptWorldSubsystem::Type()};

// 타입·컴파일·session·World 한 벌이다. 소멸은 World Shutdown → EndWorld → World 소멸 → session
// Close → 타입 순이다.
struct Fixture {
    Fixture() noexcept
        : types(allocator), modules(types, allocator), schema(allocator), compiled(allocator),
          session(allocator), reason(allocator) {
        prepared = Prepare();
    }

    ~Fixture() {
        if (world) {
            CHECK(world->Shutdown().IsOk());
            if (session.BoundWorld() == world.Get()) {
                CHECK(session.EndWorld(*world).IsOk());
            }

            world.Reset();
        }

        CHECK(session.Close().IsOk());
        CHECK(modules.Unregister().IsOk());
    }

    bool Prepare() noexcept {
        if (!RegisterWorldTypes(modules) || !RegisterScriptWorldTypes(modules)) {
            return FailWith("register", "World types");
        }

        if (!ExpandSchema(types, Span<const NamedTypeId>(), SchemaText, schema)) {
            return FailWith("schema", schema.View());
        }

        module = compiled.Build(schema.View(), Program, "Main.spark", Manifest);
        if (module == nullptr) {
            return FailWith("compile", compiled.FirstDiagnostic());
        }

        if (!session.AddModule(*module, reason)) {
            return FailWith("module", reason.View());
        }

        WorldDesc desc;
        desc.name = "Trace";
        desc.context = {0x54524143ull, 1};
        desc.timeStep = {Frame, 0.25, 8};
        desc.subsystems = ScriptOnly;
        desc.outerSubsystems = {&FindSession, &session};
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!created) {
            return FailWith("world", "create");
        }

        world = Move(created.Value());
        if (!world->Initialize() || !world->BeginPlay()) {
            return FailWith("world", "start");
        }

        return true;
    }

    Result<void> WriteBool(ObjectHandle object, Guid id, bool flag) noexcept {
        FieldValue value(allocator);
        value.kind = ValueKind::Bool;
        value.boolean = flag;
        const PathStep step{id};
        return PathWrite(world->Objects(), world->Access(), object,
                         PropertyPath{Span<const PathStep>(&step, 1)}, value);
    }

    // object의 VM instance handle이다(없으면 0).
    uint64 VmHandle(ObjectHandle object) noexcept {
        auto vm = session.Runtime()->Host().ToVm(object);
        return vm ? vm.Value() : 0;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    StringBuilder<1024> schema;
    Compiled compiled;
    const sparks::BytecodeModule* module = nullptr;
    ScriptSession session;
    UniquePtr<World> world;
    StringBuilder<256> reason;
    bool prepared = false;
};

// 수동 writer로 기억에 쓰는 trace 세션이다(script·카운터·문맥 채널을 켠다).
struct Capture {
    explicit Capture(Allocator& allocator) noexcept : output(allocator) {
        TraceSessionSettings settings;
        settings.allocator = &allocator;
        settings.writerMode = TraceWriterMode::Manual;
        started =
            session.Start(settings).IsOk() && RegisterScriptTraceTypes(session).IsOk() &&
            session.AttachCallbackOutput(&tracetest::MemoryOutput::Write, &output).IsOk() &&
            session.SetChannelEnabled(StringView(ScriptTraceLayout::ChannelName), true).IsOk() &&
            session.SetChannelEnabled(TraceCounterChannel, true).IsOk() &&
            session.SetChannelEnabled(TraceContextChannel, true).IsOk();
    }

    bool Stop() noexcept {
        const bool unregistered = UnregisterScriptTraceTypes(session).IsOk();
        session.Stop();
        return unregistered;
    }

    tracetest::MemoryOutput output;
    TraceSession session;
    bool started = false;
};

template <typename T>
T FixedAt(const DecodedRecord& record, usize offset) noexcept {
    if (offset + sizeof(T) > record.fixed.Size()) {
        return T{};
    }

    return LoadLittleEndian<T>(record.fixed.Data() + offset);
}

StringView TextOf(Span<const uint8> bytes) noexcept {
    return StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size());
}

uint16 RecordType(const TraceStreamDecoder& decoder, const char* name) noexcept {
    const DecodedSchema* schema = decoder.FindSchema(StringView(name));
    return schema != nullptr ? schema->typeId : TraceFormat::InvalidTypeId;
}

void CollectAll(const TraceStreamDecoder& decoder, Array<DecodedRecord>& out) noexcept {
    for (const DecodedStream& stream : decoder.Streams()) {
        if (stream.id != TraceFormat::SchemaStreamId) {
            CHECK(decoder.DecodeRecords(stream.id, out));
        }
    }
}

// 카운터 name의 마지막 정수 값이다(없으면 -1).
int64 LastCounter(const TraceStreamDecoder& decoder, const Array<DecodedRecord>& records,
                  StringView name) noexcept {
    const uint16 definitionType = RecordType(decoder, TraceStandardFormat::CounterDefinitionType);
    const uint16 integerType = RecordType(decoder, TraceStandardFormat::CounterIntegerType);
    uint32 id = 0;
    for (const DecodedRecord& record : records) {
        if (record.typeId == definitionType && TextOf(record.variable[0]) == name) {
            id = FixedAt<uint32>(record, TraceStandardFormat::CounterDefinitionIdOffset);
        }
    }

    int64 last = -1;
    for (const DecodedRecord& record : records) {
        if (id != 0 && record.typeId == integerType &&
            FixedAt<uint32>(record, TraceStandardFormat::CounterValueIdOffset) == id) {
            last = FixedAt<int64>(record, TraceStandardFormat::CounterValueOffset);
        }
    }

    return last;
}

// 기록 하나의 해독이다.
struct Decoded {
    explicit Decoded(Allocator& allocator) noexcept : decoder(allocator), records(allocator) {
    }

    bool Decode(const Capture& capture) noexcept {
        if (!decoder.Decode(capture.output.bytes.View())) {
            return false;
        }

        CollectAll(decoder, records);
        functionType = RecordType(decoder, ScriptTraceLayout::FunctionType);
        beginType = RecordType(decoder, ScriptTraceLayout::BeginType);
        endType = RecordType(decoder, ScriptTraceLayout::EndType);
        faultType = RecordType(decoder, ScriptTraceLayout::FaultType);
        return true;
    }

    // (runtime, function) 정의의 이름과 정의 수다.
    usize Definitions(uint32 runtime, uint32 function, StringView& name) const noexcept {
        usize count = 0;
        for (const DecodedRecord& record : records) {
            if (record.typeId == functionType &&
                FixedAt<uint32>(record, ScriptTraceLayout::FunctionRuntimeOffset) == runtime &&
                FixedAt<uint32>(record, ScriptTraceLayout::FunctionIdOffset) == function) {
                name = TextOf(record.variable[0]);
                ++count;
            }
        }

        return count;
    }

    TraceStreamDecoder decoder;
    Array<DecodedRecord> records;
    uint16 functionType = TraceFormat::InvalidTypeId;
    uint16 beginType = TraceFormat::InvalidTypeId;
    uint16 endType = TraceFormat::InvalidTypeId;
    uint16 faultType = TraceFormat::InvalidTypeId;
};

} // namespace

// Tick 조각 쌍·fault·정의·상관·카운터, 채널 끄기, 새 trace 세션의 정의 재기록이다.
TEST(ScriptWorld_TraceChannel) {
    Fixture fixture;
    REQUIRE(fixture.prepared);
    World& world = *fixture.world;
    auto walker = world.SpawnActor(WalkerType);
    REQUIRE(walker);
    const uint64 handle = fixture.VmHandle(walker.Value());
    REQUIRE(handle != 0);
    sparks::VmSession& vm = fixture.session.Runtime()->Session();
    // 채널이 꺼져 있으면 프레임이 관찰을 두지 않는다.
    REQUIRE(world.Tick(Frame));
    CHECK(vm.TraceSink().segmentBegin == nullptr);

    Capture capture(fixture.allocator);
    REQUIRE(capture.started);
    // 두 번째 등록은 실패하고 첫 등록을 건드리지 않는다(아래 기록과 해제가 그대로 된다).
    CHECK(!RegisterScriptTraceTypes(capture.session));
    // 켠 뒤 프레임 둘은 Tick 조각 하나씩, 셋째 프레임은 fault 조각, 넷째 프레임 경계가 fault
    // 카운터를 갱신한다(Tick은 멈췄다).
    REQUIRE(world.Tick(Frame));
    CHECK(vm.TraceSink().segmentBegin != nullptr);
    REQUIRE(world.Tick(Frame));
    REQUIRE(fixture.WriteBool(walker.Value(), WalkerFailId, true));
    REQUIRE(world.Tick(Frame));
    REQUIRE(world.Tick(Frame));
    REQUIRE(capture.Stop());

    Decoded first(fixture.allocator);
    REQUIRE(first.Decode(capture));
    REQUIRE(first.beginType != TraceFormat::InvalidTypeId);
    REQUIRE(first.endType != TraceFormat::InvalidTypeId);

    // 조각은 시작·끝이 번갈아 나온다(같은 스레드). 모두 walker의 Tick 함수다.
    uint32 runtime = 0;
    uint32 tickFunction = 0;
    usize begins = 0;
    usize ends = 0;
    uint8 outcomes[8] = {};
    bool alternating = true;
    for (const DecodedRecord& record : first.records) {
        if (record.typeId == first.beginType) {
            alternating = alternating && begins == ends;
            ++begins;
            runtime = FixedAt<uint32>(record, ScriptTraceLayout::BeginRuntimeOffset);
            const uint32 function = FixedAt<uint32>(record, ScriptTraceLayout::BeginFunctionOffset);
            CHECK(tickFunction == 0 || function == tickFunction);
            tickFunction = function;
            CHECK(FixedAt<uint64>(record, ScriptTraceLayout::BeginInstanceOffset) == handle);
        } else if (record.typeId == first.endType) {
            alternating = alternating && ends + 1 == begins;
            CHECK(FixedAt<uint32>(record, ScriptTraceLayout::EndRuntimeOffset) == runtime);
            CHECK(FixedAt<uint64>(record, ScriptTraceLayout::EndStepsOffset) > 0);
            if (ends < sizeof(outcomes)) {
                outcomes[ends] = record.fixed[ScriptTraceLayout::EndOutcomeOffset];
            }

            ++ends;
        }
    }

    CHECK(alternating);
    CHECK(begins == 3);
    CHECK(ends == 3);
    CHECK(runtime != 0);
    CHECK(tickFunction != 0);
    CHECK(outcomes[0] == static_cast<uint8>(sparks::VmOutcome::Returned));
    CHECK(outcomes[1] == static_cast<uint8>(sparks::VmOutcome::Returned));
    CHECK(outcomes[2] == static_cast<uint8>(sparks::VmOutcome::Faulted));

    // Tick 함수의 이름 정의는 한 번이고 "모듈 경로:함수 이름"이다.
    StringView name;
    CHECK(first.Definitions(runtime, tickFunction, name) == 1);
    CHECK(name == TickName || FailWith("name", name));

    // fault 기록 하나(같은 함수·instance, 0 나눗셈)다.
    usize faults = 0;
    for (const DecodedRecord& record : first.records) {
        if (record.typeId == first.faultType) {
            ++faults;
            CHECK(FixedAt<uint32>(record, ScriptTraceLayout::FaultRuntimeOffset) == runtime);
            CHECK(FixedAt<uint32>(record, ScriptTraceLayout::FaultFunctionOffset) == tickFunction);
            CHECK(FixedAt<uint64>(record, ScriptTraceLayout::FaultInstanceOffset) == handle);
            CHECK(record.fixed[ScriptTraceLayout::FaultKindOffset] ==
                  static_cast<uint8>(sparks::VmFaultKind::DivideByZero));
        }
    }

    CHECK(faults == 1);

    // 조각 동안 상관 칸의 entity가 instance다(문맥 정의 기록).
    const uint16 contextType =
        RecordType(first.decoder, TraceStandardFormat::ContextDefinitionType);
    constexpr usize EntityValue = 3; // session·task·asset 다음
    bool entityContext = false;
    for (const DecodedRecord& record : first.records) {
        entityContext =
            entityContext ||
            (record.typeId == contextType &&
             FixedAt<uint64>(record, TraceStandardFormat::ContextDefinitionValuesOffset +
                                         EntityValue * sizeof(uint64)) == handle);
    }

    CHECK(entityContext);
    // 카운터는 process 합이다(이 시험의 instance 하나와 fault 하나를 포함한다).
    CHECK(LastCounter(first.decoder, first.records, "script.instances") >= 1);
    CHECK(LastCounter(first.decoder, first.records, "script.faults") >= 1);

    // 채널이 꺼진 뒤 프레임 경계가 관찰을 뗀다.
    REQUIRE(world.Tick(Frame));
    CHECK(vm.TraceSink().segmentBegin == nullptr);

    // 새 trace 세션은 이름 정의를 다시 쓴다(세션 serial). Tick이 멈춘 walker 대신 새 walker다.
    Capture second(fixture.allocator);
    REQUIRE(second.started);
    auto other = world.SpawnActor(WalkerType);
    REQUIRE(other);
    REQUIRE(world.Tick(Frame));
    REQUIRE(world.Tick(Frame));
    REQUIRE(second.Stop());
    Decoded next(fixture.allocator);
    REQUIRE(next.Decode(second));
    StringView again;
    CHECK(next.Definitions(runtime, tickFunction, again) == 1);
    CHECK(again == name);
}

} // namespace script_world_trace_tests_file
