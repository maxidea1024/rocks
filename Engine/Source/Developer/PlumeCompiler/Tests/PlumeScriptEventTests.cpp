#include <PlumeTestFixtures/PlumeScriptTestEnv.h>

#include <Base/InitializerList.h>
#include <Core/Guid.h>
#include <PlumeVm/PlumeVmProgram.h>
#include <TestSupport/Test.h>

// PU5g2 이벤트 번역 시험이다(Docs/Design/Plume/08-Simulation/08.21-Pu5gEvents.ko.md 8.21.3절):
// Plume.WriteEvent 낮춤(데이터셋 1부터·조건 행만 남김), Plume.ReadEvent 낮춤(처리기 데이터셋 1·
// noadvance), 처리기 두 모드의 수식 속성 덮어쓰기, 오류 경우마다 하나.
namespace rocks::plume_compiler_test::script_event_test {

namespace {

constexpr usize EventRows = 4;
// 이미터 단계 컴파일에 주는 이미터 이름이다(이미터 단계는 이름이 있어야 한다).
constexpr StringView EventEmitterName = "Fountain";
constexpr float EventValue = 2.5f;
constexpr int32 EventCount = 3;
constexpr float EventReadValue = 7.0f;
constexpr float EventOtherReadValue = 11.0f;
constexpr int32 EventReadOffset = 1;
constexpr float EventPreviousIn = 1.0f;
constexpr float EventInitialIn = 2.0f;
constexpr int32 EventFlagTrue = -1;
constexpr int32 EventFlagFalse = 0;
constexpr usize EventTrueRows = 2;
constexpr uint64 EventStageHigh = 0x5E;
constexpr uint64 EventStageFirst = 1;
constexpr uint64 EventStageSecond = 2;
// 행 r의 입력 Age는 r + EventAgeFraction이다(행마다 다른 값).
constexpr float EventAgeFraction = 0.5f;
constexpr int32 EventAliveFalse = 0;
constexpr int32 EventIds[EventRows] = {5, 9, 2, 7};
constexpr int32 EventMaxId = 9;

float EventAgeIn(usize row) noexcept {
    return static_cast<float>(row) + EventAgeFraction;
}

bool EventNameIs(ScriptEnv& env, Name name, StringView text) noexcept {
    auto lease = env.names.Acquire(name);
    return lease && lease.Value().View() == text;
}

// map → WriteEvent(eventType{Value float = EventValue, Count int = EventCount}) → output.
struct EventWriteGraph {
    Guid write;
    Guid output;
};

EventWriteGraph EventWriteChain(ScriptDoc& doc, PlumeScriptRole role,
                                StringView eventType = "Hit") noexcept {
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    EventWriteGraph graph;
    graph.write =
        doc.Event(PlumeNodeKind::WriteEvent, eventType, {{"Value", "float"}, {"Count", "int"}});
    graph.output = doc.Output(role);
    doc.SetValue(graph.write, "Value", FloatBytes({EventValue}));
    doc.SetValue(graph.write, "Count", IntBytes({EventCount}));
    doc.Connect(map, "Output", graph.write, "Source");
    doc.Connect(graph.write, "Dest", graph.output, "Source");
    return graph;
}

// 처리기 문서: map → ReadEvent(eventType{Value float}) → set(Particles.Age ← Value) → output.
struct EventReadGraph {
    Guid read;
    Guid output;
};

EventReadGraph EventReadChain(ScriptDoc& doc, StringView eventType = "Hit") noexcept {
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    EventReadGraph graph;
    graph.read = doc.Event(PlumeNodeKind::ReadEvent, eventType, {{"Value", "float"}});
    const Guid set = doc.MapSet({{"Particles.Age", "float"}});
    graph.output =
        doc.Output(PlumeScriptRole::ParticleEvent, Guid{EventStageHigh, EventStageFirst});
    doc.Connect(map, "Output", graph.read, "Source");
    doc.Connect(graph.read, "Dest", set, "Source");
    doc.Connect(graph.read, "Value", set, "Particles.Age");
    doc.Connect(set, "Dest", graph.output, "Source");
    return graph;
}

// 처리기 요청 옵션을 둔다(받을 이벤트 이름 Hit).
void EventHandlerDoc(ScriptDoc& doc, bool eventSpawn, bool updateInitialValues) noexcept {
    doc.eventSpawn = eventSpawn;
    doc.updateInitialValues = updateInitialValues;
    doc.eventName = doc.env.Intern("Hit");
}

} // namespace

TEST(PlumeCompiler_ScriptEventWriteGolden) {
    // 갱신 단계 쓰기: 이벤트 데이터셋 1은 출력만이고(float 1·int32 1), 조건 기본값은 참이다.
    // 이벤트 출력은 입자 데이터셋 커밋 앞이다(8.21.3절).
    ScriptEnv env;
    ScriptDoc doc(env);
    doc.optimize = false;
    const EventWriteGraph graph = EventWriteChain(doc, PlumeScriptRole::ParticleUpdate);
    const PlumeScriptAttribute attributes[] = {{env.Intern("Particles.Age"), PlumeTypes::Float}};
    const PlumeCompiledScript compiled =
        doc.Compile(graph.output, PlumeScriptRole::ParticleUpdate, attributes);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    StringBuilder<> text(TestAllocator());
    IrText(compiled, text);
    constexpr StringView Expected = "dataset 0 in f1 i0 h0 out f1 i0 h0\n"
                                    "dataset 1 in f0 i0 h0 out f1 i1 h0\n"
                                    "%0 = bool const true\n"
                                    "%1 = float const 2.5\n"
                                    "%2 = int const 3\n"
                                    "acquireindex 1 %0\n"
                                    "output 1 float 0 %1\n"
                                    "output 1 int32 0 %2\n"
                                    "acquireindex 0 %0\n"
                                    "%7 = float input 0 float 0\n"
                                    "output 0 float 0 %7\n";
    CHECK(text.View() == Expected);

    REQUIRE(compiled.eventsWritten.Size() == 1);
    const PlumeCompiledScriptEvent& event = compiled.eventsWritten[0];
    CHECK(EventNameIs(env, event.name, "Hit"));
    CHECK(event.node == graph.write);
    CHECK(event.dataSet == 1);
    REQUIRE(event.variables.Size() == 2);
    CHECK(EventNameIs(env, event.variables[0].name, "Value"));
    CHECK(event.variables[0].type == PlumeTypes::Float);
    CHECK(EventNameIs(env, event.variables[1].name, "Count"));
    CHECK(event.variables[1].type == PlumeTypes::Int);
    CHECK(compiled.eventsRead.IsEmpty());

    ScriptRun run(compiled, EventRows);
    const PlumeVmExecutionReport report = run.Execute();
    CHECK(report.outputCount[1] == static_cast<int32>(EventRows));
    for (usize row = 0; row < EventRows; ++row) {
        CHECK(run.EventOutFloat(1, 0, row) == EventValue);
        CHECK(run.EventOutInt(1, 0, row) == EventCount);
    }
}

TEST(PlumeCompiler_ScriptEventWriteSpawn) {
    // 생성 단계도 쓴다(최적화 켬 — 실행 값은 최적화 끔과 같다).
    ScriptEnv env;
    ScriptDoc doc(env);
    const EventWriteGraph graph = EventWriteChain(doc, PlumeScriptRole::ParticleSpawn);
    const PlumeCompiledScript compiled = doc.Compile(graph.output, PlumeScriptRole::ParticleSpawn);
    REQUIRE(compiled.succeeded);
    REQUIRE(compiled.eventsWritten.Size() == 1);
    CHECK(compiled.eventsWritten[0].dataSet == 1);
    ScriptRun run(compiled, EventRows);
    const PlumeVmExecutionReport report = run.Execute();
    CHECK(report.outputCount[1] == static_cast<int32>(EventRows));
    CHECK(run.EventOutFloat(1, 0, EventRows - 1) == EventValue);
    CHECK(run.EventOutInt(1, 0, EventRows - 1) == EventCount);
}

TEST(PlumeCompiler_ScriptEventWriteCondition) {
    // 조건 핀에 연결한 Particles.Flag가 참인 행만 이벤트 행이 된다(행 0·2 → 이벤트 행 0·1).
    // payload는 그 행의 Particles.Age다.
    ScriptEnv env;
    ScriptDoc doc(env);
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid get = doc.MapGet({{"Particles.Flag", "bool"}, {"Particles.Age", "float"}});
    const Guid write = doc.Event(PlumeNodeKind::WriteEvent, "Hit", {{"Value", "float"}});
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(map, "Output", get, "Source");
    doc.Connect(map, "Output", write, "Source");
    doc.Connect(get, "Particles.Flag", write, "Condition");
    doc.Connect(get, "Particles.Age", write, "Value");
    doc.Connect(write, "Dest", output, "Source");
    const PlumeScriptAttribute attributes[] = {{env.Intern("Particles.Age"), PlumeTypes::Float},
                                               {env.Intern("Particles.Flag"), PlumeTypes::Bool}};
    const PlumeCompiledScript compiled =
        doc.Compile(output, PlumeScriptRole::ParticleUpdate, attributes);
    REQUIRE(compiled.succeeded);
    ScriptRun run(compiled, EventRows);
    for (usize row = 0; row < EventRows; ++row) {
        run.SetFloat("Particles.Age", 0, row, EventAgeIn(row));
        run.SetInt("Particles.Flag", 0, row, row % 2 == 0 ? EventFlagTrue : EventFlagFalse);
    }

    const PlumeVmExecutionReport report = run.Execute();
    REQUIRE(report.outputCount[1] == static_cast<int32>(EventTrueRows));
    CHECK(run.EventOutFloat(1, 0, 0) == EventAgeIn(0));
    CHECK(run.EventOutFloat(1, 0, 1) == EventAgeIn(2));
    // 입자는 모두 남는다(이벤트 조건은 입자 남김과 따로다).
    CHECK(report.outputCount[0] == static_cast<int32>(EventRows));
}

TEST(PlumeCompiler_ScriptEventWriteTwo) {
    // 다른 이벤트 둘은 데이터셋 1·2다(낮춘 차례).
    ScriptEnv env;
    ScriptDoc doc(env);
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid first = doc.Event(PlumeNodeKind::WriteEvent, "Hit", {{"Value", "float"}});
    const Guid second = doc.Event(PlumeNodeKind::WriteEvent, "Death", {{"Count", "int"}});
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.SetValue(first, "Value", FloatBytes({EventValue}));
    doc.SetValue(second, "Count", IntBytes({EventCount}));
    doc.Connect(map, "Output", first, "Source");
    doc.Connect(first, "Dest", second, "Source");
    doc.Connect(second, "Dest", output, "Source");
    const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::ParticleUpdate);
    REQUIRE(compiled.succeeded);
    REQUIRE(compiled.eventsWritten.Size() == 2);
    CHECK(EventNameIs(env, compiled.eventsWritten[0].name, "Hit"));
    CHECK(compiled.eventsWritten[0].dataSet == 1);
    CHECK(EventNameIs(env, compiled.eventsWritten[1].name, "Death"));
    CHECK(compiled.eventsWritten[1].dataSet == 2);
    ScriptRun run(compiled, EventRows);
    const PlumeVmExecutionReport report = run.Execute();
    CHECK(report.outputCount[1] == static_cast<int32>(EventRows));
    CHECK(report.outputCount[2] == static_cast<int32>(EventRows));
    CHECK(run.EventOutFloat(1, 0, 0) == EventValue);
    CHECK(run.EventOutInt(2, 0, 0) == EventCount);
}

TEST(PlumeCompiler_ScriptEventWriteErrors) {
    ScriptEnv env;
    {
        // 같은 이름 두 번째 쓰기는 DuplicateEventWrite다(두 번째 노드).
        ScriptDoc doc(env);
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid first = doc.Event(PlumeNodeKind::WriteEvent, "Hit", {{"Value", "float"}});
        const Guid second = doc.Event(PlumeNodeKind::WriteEvent, "Hit", {{"Value", "float"}});
        const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
        doc.Connect(map, "Output", first, "Source");
        doc.Connect(first, "Dest", second, "Source");
        doc.Connect(second, "Dest", output, "Source");
        const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::ParticleUpdate);
        REQUIRE(OnlyMessage(compiled, PlumeCompileMessageCode::DuplicateEventWrite, "Hit"));
        CHECK(compiled.messages[0].node == second);
    }

    {
        // 시스템 단계 쓰기는 InvalidEventUse다.
        ScriptDoc doc(env);
        const EventWriteGraph graph = EventWriteChain(doc, PlumeScriptRole::SystemUpdate);
        const PlumeCompiledScript compiled =
            doc.Compile(graph.output, PlumeScriptRole::SystemUpdate);
        REQUIRE(OnlyMessage(compiled, PlumeCompileMessageCode::InvalidEventUse, "Hit"));
        CHECK(compiled.messages[0].node == graph.write);
    }

    {
        // 이미터 단계 쓰기도 InvalidEventUse다(인스턴스 데이터셋 — 입자 생성·갱신만 쓴다).
        ScriptDoc doc(env);
        doc.emitterName = EventEmitterName;
        const EventWriteGraph graph = EventWriteChain(doc, PlumeScriptRole::EmitterUpdate);
        const PlumeCompiledScript compiled =
            doc.Compile(graph.output, PlumeScriptRole::EmitterUpdate);
        REQUIRE(OnlyMessage(compiled, PlumeCompileMessageCode::InvalidEventUse, "Hit"));
        CHECK(compiled.messages[0].node == graph.write);
    }

    {
        // 처리기 쓰기도 InvalidEventUse다(PUD155).
        ScriptDoc doc(env);
        EventHandlerDoc(doc, false, true);
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid write = doc.Event(PlumeNodeKind::WriteEvent, "Other", {{"Value", "float"}});
        const Guid output =
            doc.Output(PlumeScriptRole::ParticleEvent, Guid{EventStageHigh, EventStageFirst});
        doc.Connect(map, "Output", write, "Source");
        doc.Connect(write, "Dest", output, "Source");
        const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::ParticleEvent);
        CHECK(OnlyMessage(compiled, PlumeCompileMessageCode::InvalidEventUse, "Other"));
    }

    {
        // 이벤트 데이터셋이 VM 상한을 넘는 쓰기는 ScriptTooLarge다(상한 − 1개까지 된다).
        ScriptDoc doc(env);
        Guid source = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        StringView sourcePin = "Output";
        StringBuilder<> lastName(TestAllocator());
        for (uint32 index = 0; index < PlumeVmMaxDataSets; ++index) {
            lastName.Clear();
            Need(static_cast<bool>(lastName.TryAppendFormat("Event{}", index)),
                 "event name failed");
            const Guid write =
                doc.Event(PlumeNodeKind::WriteEvent, lastName.View(), {{"Value", "float"}});
            doc.Connect(source, sourcePin, write, "Source");
            source = write;
            sourcePin = "Dest";
        }

        const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
        doc.Connect(source, "Dest", output, "Source");
        const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::ParticleUpdate);
        CHECK(OnlyMessage(compiled, PlumeCompileMessageCode::ScriptTooLarge, lastName.View()));
    }

    {
        // static payload는 데이터셋 열이 될 수 없다(UnsupportedType — static이 될 수 있는 int로
        // 핀은 만들어진다. static float는 핀부터 만들 수 없다).
        ScriptDoc doc(env);
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid write = doc.Event(PlumeNodeKind::WriteEvent, "Hit", {{"Value", "int", true}});
        const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
        doc.Connect(map, "Output", write, "Source");
        doc.Connect(write, "Dest", output, "Source");
        const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::ParticleUpdate);
        CHECK(!compiled.succeeded);
        CHECK(compiled.messages.Size() == 1);
        CHECK(CountMessages(compiled, PlumeCompileMessageCode::UnsupportedType) == 1);
        if (compiled.messages.Size() != 1 ||
            compiled.messages[0].code != PlumeCompileMessageCode::UnsupportedType) {
            PrintCompileMessages(compiled.messages);
        }
    }

    {
        // 빈 eventType은 InvalidNodeProperties다.
        ScriptDoc doc(env);
        const EventWriteGraph graph = EventWriteChain(doc, PlumeScriptRole::ParticleUpdate, "");
        const PlumeCompiledScript compiled =
            doc.Compile(graph.output, PlumeScriptRole::ParticleUpdate);
        REQUIRE(OnlyMessage(compiled, PlumeCompileMessageCode::InvalidNodeProperties, ""));
        CHECK(compiled.messages[0].node == graph.write);
    }
}

TEST(PlumeCompiler_ScriptEventReadGolden) {
    // 처리기 읽기: 데이터셋 1은 입력만이고 noadvance로 읽는다(모든 행이 같은 이벤트 행).
    ScriptEnv env;
    ScriptDoc doc(env);
    doc.optimize = false;
    EventHandlerDoc(doc, false, true);
    const EventReadGraph graph = EventReadChain(doc);
    const PlumeScriptAttribute attributes[] = {{env.Intern("Particles.Age"), PlumeTypes::Float}};
    const PlumeCompiledScript compiled =
        doc.Compile(graph.output, PlumeScriptRole::ParticleEvent, attributes);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    StringBuilder<> text(TestAllocator());
    IrText(compiled, text);
    constexpr StringView Expected = "dataset 0 in f1 i0 h0 out f1 i0 h0\n"
                                    "dataset 1 in f1 i0 h0 out f0 i0 h0\n"
                                    "%0 = float input.noadvance 1 float 0\n"
                                    "%1 = bool const true\n"
                                    "acquireindex 0 %1\n"
                                    "output 0 float 0 %0\n";
    CHECK(text.View() == Expected);
    REQUIRE(compiled.eventsRead.Size() == 1);
    CHECK(EventNameIs(env, compiled.eventsRead[0].name, "Hit"));
    CHECK(compiled.eventsRead[0].node == graph.read);
    CHECK(compiled.eventsRead[0].dataSet == 1);
    REQUIRE(compiled.eventsRead[0].variables.Size() == 1);
    CHECK(compiled.eventsWritten.IsEmpty());
}

TEST(PlumeCompiler_ScriptEventReadOffset) {
    // inputOffset 행(1)만 읽힌다: 모든 입자 행의 Age가 그 이벤트 값이다.
    ScriptEnv env;
    ScriptDoc doc(env);
    EventHandlerDoc(doc, false, true);
    const EventReadGraph graph = EventReadChain(doc);
    const PlumeScriptAttribute attributes[] = {{env.Intern("Particles.Age"), PlumeTypes::Float}};
    const PlumeCompiledScript compiled =
        doc.Compile(graph.output, PlumeScriptRole::ParticleEvent, attributes);
    REQUIRE(compiled.succeeded);
    ScriptRun run(compiled, EventRows);
    run.SetEventFloat(1, 0, 0, EventOtherReadValue);
    run.SetEventFloat(1, 0, EventReadOffset, EventReadValue);
    run.Event(1).inputOffset = EventReadOffset;
    run.Execute();
    for (usize row = 0; row < EventRows; ++row) {
        CHECK(run.OutFloat("Particles.Age", 0, row) == EventReadValue);
    }
}

TEST(PlumeCompiler_ScriptEventHandlerWithoutRead) {
    // ReadEvent 없는 처리기는 데이터셋 하나다(이벤트 값을 읽지 않는 처리기 — UE도 된다).
    ScriptEnv env;
    ScriptDoc doc(env);
    EventHandlerDoc(doc, true, true);
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid set = doc.MapSet({{"Particles.Age", "float"}});
    const Guid output =
        doc.Output(PlumeScriptRole::ParticleEvent, Guid{EventStageHigh, EventStageFirst});
    doc.SetValue(set, "Particles.Age", FloatBytes({EventReadValue}));
    doc.Connect(map, "Output", set, "Source");
    doc.Connect(set, "Dest", output, "Source");
    const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::ParticleEvent);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.eventsRead.IsEmpty());
    ScriptRun run(compiled, EventRows);
    CHECK(run.program.DataSetCount() == 1);
    run.Execute();
    CHECK(run.OutFloat("Particles.Age", 0, 0) == EventReadValue);
}

TEST(PlumeCompiler_ScriptEventReadErrors) {
    ScriptEnv env;
    {
        // 처리기 밖 읽기는 InvalidEventUse다.
        ScriptDoc doc(env);
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid read = doc.Event(PlumeNodeKind::ReadEvent, "Hit", {{"Value", "float"}});
        const Guid set = doc.MapSet({{"Particles.Age", "float"}});
        const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
        doc.Connect(map, "Output", read, "Source");
        doc.Connect(read, "Dest", set, "Source");
        doc.Connect(read, "Value", set, "Particles.Age");
        doc.Connect(set, "Dest", output, "Source");
        const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::ParticleUpdate);
        REQUIRE(OnlyMessage(compiled, PlumeCompileMessageCode::InvalidEventUse, "Hit"));
        CHECK(compiled.messages[0].node == read);
    }

    {
        // 입자 생성 단계 읽기도 InvalidEventUse다(처리기만 읽는다).
        ScriptDoc doc(env);
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid read = doc.Event(PlumeNodeKind::ReadEvent, "Hit", {{"Value", "float"}});
        const Guid output = doc.Output(PlumeScriptRole::ParticleSpawn);
        doc.Connect(map, "Output", read, "Source");
        doc.Connect(read, "Dest", output, "Source");
        const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::ParticleSpawn);
        REQUIRE(OnlyMessage(compiled, PlumeCompileMessageCode::InvalidEventUse, "Hit"));
        CHECK(compiled.messages[0].node == read);
    }

    {
        // 두 번째 ReadEvent는 DuplicateEventRead다.
        ScriptDoc doc(env);
        EventHandlerDoc(doc, false, true);
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid first = doc.Event(PlumeNodeKind::ReadEvent, "Hit", {{"Value", "float"}});
        const Guid second = doc.Event(PlumeNodeKind::ReadEvent, "Hit", {{"Value", "float"}});
        const Guid output =
            doc.Output(PlumeScriptRole::ParticleEvent, Guid{EventStageHigh, EventStageFirst});
        doc.Connect(map, "Output", first, "Source");
        doc.Connect(first, "Dest", second, "Source");
        doc.Connect(second, "Dest", output, "Source");
        const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::ParticleEvent);
        REQUIRE(OnlyMessage(compiled, PlumeCompileMessageCode::DuplicateEventRead, "Hit"));
        CHECK(compiled.messages[0].node == second);
    }

    {
        // 받을 이벤트(Hit)와 다른 이름 읽기는 EventNotFound다.
        ScriptDoc doc(env);
        EventHandlerDoc(doc, false, true);
        const EventReadGraph graph = EventReadChain(doc, "Other");
        const PlumeScriptAttribute attributes[] = {
            {env.Intern("Particles.Age"), PlumeTypes::Float}};
        const PlumeCompiledScript compiled =
            doc.Compile(graph.output, PlumeScriptRole::ParticleEvent, attributes);
        REQUIRE(OnlyMessage(compiled, PlumeCompileMessageCode::EventNotFound, "Other"));
        CHECK(compiled.messages[0].node == graph.read);
    }

    {
        // 처리기 출력의 stageId가 비면 InvalidNodeProperties다(출력 노드).
        ScriptDoc doc(env);
        EventHandlerDoc(doc, false, true);
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid output = doc.Output(PlumeScriptRole::ParticleEvent);
        doc.Connect(map, "Output", output, "Source");
        const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::ParticleEvent);
        REQUIRE(OnlyMessage(compiled, PlumeCompileMessageCode::InvalidNodeProperties, ""));
        CHECK(compiled.messages[0].node == output);
    }
}

namespace {

// map → (쓰기면 WriteEvent, 읽기면 처리기 ReadEvent)(Hit{variables}) → output 문서를 컴파일한다.
PlumeCompiledScript EventPayloadCompile(ScriptEnv& env, PlumeNodeKind kind,
                                        std::initializer_list<ScriptPin> variables,
                                        Guid& node) noexcept {
    ScriptDoc doc(env);
    const bool read = kind == PlumeNodeKind::ReadEvent;
    if (read) {
        EventHandlerDoc(doc, false, true);
    }

    const PlumeScriptRole role =
        read ? PlumeScriptRole::ParticleEvent : PlumeScriptRole::ParticleUpdate;
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    node = doc.Event(kind, "Hit", variables);
    const Guid output =
        read ? doc.Output(role, Guid{EventStageHigh, EventStageFirst}) : doc.Output(role);
    doc.Connect(map, "Output", node, "Source");
    doc.Connect(node, "Dest", output, "Source");
    return doc.Compile(output, role);
}

// 메시지가 하나 이상이고 모두 code·node인지다(핀 수집과 속성 검사가 함께 알릴 수 있다).
bool EventAllMessages(const PlumeCompiledScript& compiled, PlumeCompileMessageCode code,
                      Guid node) noexcept {
    bool all = !compiled.succeeded && !compiled.messages.IsEmpty();
    for (const PlumeCompileMessage& message : compiled.messages) {
        all = all && message.code == code && message.node == node;
    }

    if (!all) {
        PrintCompileMessages(compiled.messages);
    }

    return all;
}

} // namespace

TEST(PlumeCompiler_ScriptEventPayloadErrors) {
    // payload 규칙(8.21.3절): 하나 이상, 이름은 비지 않고 겹치지 않고 고정 핀과 다르며, 타입은
    // 데이터셋 타입만이다. 쓰기·읽기가 같은 규칙이다.
    ScriptEnv env;
    for (const PlumeNodeKind kind : {PlumeNodeKind::WriteEvent, PlumeNodeKind::ReadEvent}) {
        Guid node;
        {
            // 빈 payload는 InvalidNodeProperties다(subject 이벤트 이름).
            const PlumeCompiledScript compiled = EventPayloadCompile(env, kind, {}, node);
            REQUIRE(OnlyMessage(compiled, PlumeCompileMessageCode::InvalidNodeProperties, "Hit"));
            CHECK(compiled.messages[0].node == node);
        }

        {
            // 겹친 이름·빈 이름·고정 핀 이름(Source)은 핀 목록과 어긋난다.
            const PlumeCompiledScript duplicate =
                EventPayloadCompile(env, kind, {{"Value", "float"}, {"Value", "float"}}, node);
            CHECK(
                EventAllMessages(duplicate, PlumeCompileMessageCode::InvalidNodeProperties, node));
            const PlumeCompiledScript empty = EventPayloadCompile(env, kind, {{"", "float"}}, node);
            CHECK(EventAllMessages(empty, PlumeCompileMessageCode::InvalidNodeProperties, node));
            const PlumeCompiledScript fixed =
                EventPayloadCompile(env, kind, {{"Source", "float"}}, node);
            CHECK(EventAllMessages(fixed, PlumeCompileMessageCode::InvalidNodeProperties, node));
        }

        // 객체·포트·double은 데이터셋 열이 될 수 없다(UnsupportedType 하나).
        for (const StringView type :
             {StringView("texture"), StringView("dataPort"), StringView("double")}) {
            const PlumeCompiledScript compiled =
                EventPayloadCompile(env, kind, {{"Value", type}}, node);
            CHECK(!compiled.succeeded);
            CHECK(compiled.messages.Size() == 1);
            CHECK(CountMessages(compiled, PlumeCompileMessageCode::UnsupportedType) == 1);
        }

        {
            // 데이터셋 타입(id — int32 둘)은 된다.
            const PlumeCompiledScript compiled =
                EventPayloadCompile(env, kind, {{"Value", "id"}}, node);
            CHECK(compiled.succeeded);
            CHECK(compiled.messages.IsEmpty());
        }
    }
}

TEST(PlumeCompiler_ScriptEventReadConditionName) {
    // Condition은 쓰기의 입력 고정 핀일 뿐이다: 읽기 payload 이름으로는 된다(출력 핀).
    ScriptEnv env;
    Guid node;
    const PlumeCompiledScript compiled =
        EventPayloadCompile(env, PlumeNodeKind::ReadEvent, {{"Condition", "float"}}, node);
    CHECK(compiled.succeeded);
    REQUIRE(compiled.eventsRead.Size() == 1);
    REQUIRE(compiled.eventsRead[0].variables.Size() == 1);
    CHECK(EventNameIs(env, compiled.eventsRead[0].variables[0].name, "Condition"));
}

TEST(PlumeCompiler_ScriptEventModeGoldens) {
    // 두 모드의 Previous 커밋: 생성 모드는 쓴 Age를 Previous에 커밋하고(덮어씀), 갱신 모드는
    // 저장된 Previous 열을 그대로 넘긴다(8.21.3절 — UE 처리기 SpawnedParticles·EveryParticle).
    ScriptEnv env;
    const auto matches = [&](bool eventSpawn, bool updateInitial, StringView second,
                             StringView expected) noexcept {
        ScriptDoc doc(env);
        doc.optimize = false;
        EventHandlerDoc(doc, eventSpawn, updateInitial);
        const EventReadGraph graph = EventReadChain(doc);
        const PlumeScriptAttribute attributes[] = {{env.Intern("Particles.Age"), PlumeTypes::Float},
                                                   {env.Intern(second), PlumeTypes::Float}};
        const PlumeCompiledScript compiled =
            doc.Compile(graph.output, PlumeScriptRole::ParticleEvent, attributes);
        if (!compiled.succeeded) {
            return false;
        }

        StringBuilder<> text(TestAllocator());
        IrText(compiled, text);
        return text.View() == expected;
    };

    constexpr StringView SpawnExpected = "dataset 0 in f2 i0 h0 out f2 i0 h0\n"
                                         "dataset 1 in f1 i0 h0 out f0 i0 h0\n"
                                         "%0 = float input.noadvance 1 float 0\n"
                                         "%1 = bool const true\n"
                                         "acquireindex 0 %1\n"
                                         "output 0 float 0 %0\n"
                                         "output 0 float 1 %0\n";
    CHECK(matches(true, true, "Particles.Previous.Age", SpawnExpected));
    constexpr StringView UpdateExpected = "dataset 0 in f2 i0 h0 out f2 i0 h0\n"
                                          "dataset 1 in f1 i0 h0 out f0 i0 h0\n"
                                          "%0 = float input.noadvance 1 float 0\n"
                                          "%1 = bool const true\n"
                                          "acquireindex 0 %1\n"
                                          "output 0 float 0 %0\n"
                                          "%4 = float input 0 float 1\n"
                                          "output 0 float 1 %4\n";
    CHECK(matches(false, true, "Particles.Previous.Age", UpdateExpected));
    // Initial은 생성 모드이고 updateInitialValues일 때만 덮어쓴다(같은 두 모양 — 이름 순으로
    // Particles.Initial.Age가 float 1이다).
    CHECK(matches(true, true, "Particles.Initial.Age", SpawnExpected));
    CHECK(matches(true, false, "Particles.Initial.Age", UpdateExpected));
    CHECK(matches(false, true, "Particles.Initial.Age", UpdateExpected));
}

TEST(PlumeCompiler_ScriptEventModes) {
    // 모드 × updateInitialValues: Previous는 생성 모드만, Initial은 생성 모드이고
    // updateInitialValues일 때만 쓴 Age(이벤트 값)로 덮어쓴다. 나머지는 저장된 열이다.
    ScriptEnv env;
    for (const bool eventSpawn : {false, true}) {
        for (const bool updateInitial : {false, true}) {
            ScriptDoc doc(env);
            EventHandlerDoc(doc, eventSpawn, updateInitial);
            const EventReadGraph graph = EventReadChain(doc);
            const PlumeScriptAttribute attributes[] = {
                {env.Intern("Particles.Age"), PlumeTypes::Float},
                {env.Intern("Particles.Previous.Age"), PlumeTypes::Float},
                {env.Intern("Particles.Initial.Age"), PlumeTypes::Float}};
            const PlumeCompiledScript compiled =
                doc.Compile(graph.output, PlumeScriptRole::ParticleEvent, attributes);
            REQUIRE(compiled.succeeded);
            ScriptRun run(compiled, EventRows);
            run.SetEventFloat(1, 0, 0, EventReadValue);
            for (usize row = 0; row < EventRows; ++row) {
                run.SetFloat("Particles.Previous.Age", 0, row, EventPreviousIn);
                run.SetFloat("Particles.Initial.Age", 0, row, EventInitialIn);
            }

            run.Execute();
            const float previous = eventSpawn ? EventReadValue : EventPreviousIn;
            const float initial = eventSpawn && updateInitial ? EventReadValue : EventInitialIn;
            for (usize row = 0; row < EventRows; ++row) {
                CHECK(run.OutFloat("Particles.Age", 0, row) == EventReadValue);
                CHECK(run.OutFloat("Particles.Previous.Age", 0, row) == previous);
                CHECK(run.OutFloat("Particles.Initial.Age", 0, row) == initial);
            }
        }
    }
}

TEST(PlumeCompiler_ScriptEventHandlerKillAndIds) {
    // 처리기도 입자 단계처럼 DataInstance.Alive로 행을 죽이고(acquireindex 0), 지속 ID면 남은
    // 행의 idToIndex를 출력 위치로 갱신한다(죽은 ID는 free 목록 — 8.21.3절, UE 4564–4604행).
    ScriptEnv env;
    for (const bool kill : {false, true}) {
        ScriptDoc doc(env);
        EventHandlerDoc(doc, false, true);
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid read = doc.Event(PlumeNodeKind::ReadEvent, "Hit", {{"Value", "float"}});
        const Guid set = doc.MapSet({{"DataInstance.Alive", "bool"}});
        const Guid output =
            doc.Output(PlumeScriptRole::ParticleEvent, Guid{EventStageHigh, EventStageFirst});
        doc.Connect(map, "Output", read, "Source");
        if (kill) {
            doc.SetValue(set, "DataInstance.Alive", IntBytes({EventAliveFalse}));
            doc.Connect(read, "Dest", set, "Source");
            doc.Connect(set, "Dest", output, "Source");
        } else {
            doc.Connect(read, "Dest", output, "Source");
        }

        const PlumeScriptAttribute attributes[] = {{env.Intern("Particles.ID"), PlumeTypes::Id}};
        const PlumeCompiledScript compiled =
            doc.Compile(output, PlumeScriptRole::ParticleEvent, attributes);
        REQUIRE(compiled.succeeded);
        ScriptRun run(compiled, EventRows);
        // 행의 ID는 모두 쓰는 중이다(free 목록 비움).
        run.ids.freeCount = 0;
        for (usize row = 0; row < EventRows; ++row) {
            run.SetInt("Particles.ID", 0, row, EventIds[row]);
        }

        const PlumeVmExecutionReport report = run.Execute();
        CHECK(report.outputCount[0] == (kill ? 0 : static_cast<int32>(EventRows)));
        for (usize row = 0; row < EventRows; ++row) {
            const int32 expected = kill ? -1 : static_cast<int32>(row);
            CHECK(run.ids.idToIndex[static_cast<usize>(EventIds[row])] == expected);
        }

        CHECK(run.ids.freeCount == (kill ? static_cast<int32>(EventRows) : 0));
        if (!kill) {
            CHECK(run.ids.maxUsedId == EventMaxId);
        }
    }
}

TEST(PlumeCompiler_ScriptEventDuplicateOutput) {
    // 처리기 출력은 stageId까지 같아야 겹침이다: 다른 stageId는 경고 없고, 같은 stageId는
    // DuplicateOutputNode Warning이다(08.21.2절).
    ScriptEnv env;
    for (const bool sameStage : {false, true}) {
        ScriptDoc doc(env);
        EventHandlerDoc(doc, false, true);
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid output =
            doc.Output(PlumeScriptRole::ParticleEvent, Guid{EventStageHigh, EventStageFirst});
        const Guid other =
            doc.Output(PlumeScriptRole::ParticleEvent,
                       Guid{EventStageHigh, sameStage ? EventStageFirst : EventStageSecond});
        doc.Connect(map, "Output", output, "Source");
        const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::ParticleEvent);
        if (sameStage) {
            REQUIRE(OnlyWarning(compiled, PlumeCompileMessageCode::DuplicateOutputNode,
                                "ParticleEvent"));
            CHECK(compiled.messages[0].node == other);
        } else {
            CHECK(compiled.succeeded);
            CHECK(compiled.messages.IsEmpty());
        }
    }
}

} // namespace rocks::plume_compiler_test::script_event_test
