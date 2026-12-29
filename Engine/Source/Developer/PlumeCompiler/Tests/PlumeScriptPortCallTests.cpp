#include <PlumeTestFixtures/PlumeScriptPortTestEnv.h>
#include <PlumeTestFixtures/PlumeScriptStageTestEnv.h>

#include <Base/InitializerList.h>
#include <Core/Text/StringBuilder.h>
#include <PlumeCompiler/PlumeIrInstruction.h>
#include <PlumeCompiler/PlumeIrKind.h>
#include <PlumeVm/PlumeVmProgram.h>
#include <TestSupport/Test.h>

// PU8b1 포트 함수 호출 시험이다(Docs/Design/Plume/09-DataPorts/09.8-Pu8bPortCompile.ko.md 9.8.5·
// 9.8.6·9.8.11절): 원소·선언·IR 외부 함수·실행 값, exec 사슬, specifier, 같은 이름 입출력, 선언
// 합치기, 최적화 전후 테이블, 메시지 code마다 음성 하나, 행 난수 카운터 flag(09.20.6절).
namespace rocks::plume_call_port_test {

using namespace plume_compiler_test;

namespace {

constexpr usize PortCallRows = 4;
constexpr float PortCallStored = 5.0f;
constexpr float PortCallDescriptorDefault = 2.0f;
constexpr int32 PortCallSecondCount = 4;
// 속성 Record header로 읽히지 않는 byte다(속성 읽기 실패 시험).
constexpr uint8 PortCallCorruptByte = 0xFF;

float PortCallY(usize row) noexcept {
    return static_cast<float>(row) + 1.0f;
}

// 입자 갱신 단계: map → set{Particles.X·Particles.Y·Particles.V·Particles.W} → 출력. 시험이 set
// 핀에 값을 잇는다. port는 단계 틀 포트 Input("Port")이다.
struct PortCallStage {
    explicit PortCallStage(PortScriptEnv& environment) noexcept
        : env(environment), doc(environment) {
        map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        port = PortInput(doc, "Port");
        get = doc.MapGet({{"Particles.Y", "float"}});
        set = doc.MapSet({{"Particles.X", "float"}});
        output = doc.Output(PlumeScriptRole::ParticleUpdate);
        doc.Connect(map, "Output", get, "Source");
        doc.Connect(map, "Output", set, "Source");
        doc.Connect(set, "Dest", output, "Source");
    }

    // call의 멤버 핀을 port에 잇고 출력 out을 Particles.X에 잇는다.
    void Use(Guid call, StringView out) noexcept {
        doc.Connect(port, "Output", call, "Fixture");
        doc.Connect(call, out, set, "Particles.X");
    }

    // call의 멤버 핀을 port에 잇고 vec3 출력 out을 사슬 끝 MapSet의 Particles.V에 잇는다(set 뒤에
    // MapSet을 하나 더 두고 출력 노드를 그쪽으로 옮긴다 — Particles.V도 속성이 된다).
    void UseVector(Guid call, StringView out) noexcept {
        const Guid vectors = doc.MapSet({{"Particles.V", "vec3"}});
        doc.Connect(port, "Output", call, "Fixture");
        doc.Connect(get, "Particles.Y", set, "Particles.X");
        doc.Connect(set, "Dest", vectors, "Source");
        doc.Connect(call, out, vectors, "Particles.V");
        for (nodegraph::GraphEdge& edge : doc.Main().edges) {
            if (edge.toNode == output) {
                edge.fromNode = vectors;
            }
        }

        vector = true;
    }

    PlumeCompiledScript Compile(PlumeScriptRole role = PlumeScriptRole::ParticleUpdate) noexcept {
        const PlumeScriptAttribute attributes[] = {{env.Intern("Particles.X"), PlumeTypes::Float},
                                                   {env.Intern("Particles.Y"), PlumeTypes::Float},
                                                   {env.Intern("Particles.V"), PlumeTypes::Vec3}};
        constexpr usize scalarAttributes = 2;
        return doc.Compile(output, role,
                           Span<const PlumeScriptAttribute>(
                               attributes, vector ? scalarAttributes + 1 : scalarAttributes));
    }

    PortScriptEnv& env;
    ScriptDoc doc;
    Guid map;
    Guid port;
    Guid get;
    Guid set;
    Guid output;
    // UseVector가 Particles.V를 속성에 더했는가다.
    bool vector = false;
};

// 결과를 결합 함수와 함께 실행한 Particles.X다(Particles.Y = PortCallY(row)).
float PortCallRunX(PortScriptEnv& env, const PlumeCompiledScript& compiled, usize row,
                   PortEmitLog* log = nullptr) noexcept {
    ScriptRun run(compiled, PortCallRows);
    PortBindings bindings(env, compiled);
    run.data.externals = bindings.bound.View();
    for (usize index = 0; index < PortCallRows; ++index) {
        run.SetFloat("Particles.Y", 0, index, PortCallY(index));
    }

    run.Execute();
    if (log != nullptr) {
        *log = bindings.emit;
    }

    return run.OutFloat("Particles.X", 0, row);
}

void PortCallSetStored(ScriptDoc& doc, Guid call, StringView pin,
                       const Array<uint8>& bytes) noexcept {
    doc.Find(call).inputDefaults.Clear();
    doc.SetValue(call, pin, bytes);
}

} // namespace

TEST(PlumeCompiler_PortCall) {
    PortScriptEnv env;
    // 연결된 value: 원소 하나(Node·Request·노드 id·이름), 선언 하나(Scale·순수·portSlot 0).
    {
        PortCallStage stage(env);
        const Guid scale = PortCall(stage.doc, env.ports.port, "Scale");
        stage.Use(scale, "result");
        stage.doc.Connect(stage.get, "Particles.Y", scale, "value");
        const PlumeCompiledScript compiled = stage.Compile();
        REQUIRE(compiled.succeeded);
        REQUIRE(compiled.ports.Size() == 1);
        const PlumeCompiledPort& port = compiled.ports[0];
        CHECK(env.Text(port.name) == "Port");
        CHECK(port.type == env.ports.port);
        CHECK(port.kind == PlumeCompiledPortKind::Node);
        CHECK(port.owner == PlumePortOwnerKind::Request);
        CHECK(port.node == stage.port);
        CHECK(port.emitter == -1);
        CHECK(port.mapRead.IsNone() && port.mapWrites.IsEmpty() && port.sourceEmitter.IsNone());
        REQUIRE(compiled.externals.Size() == 1);
        CHECK(compiled.externals[0].port == 0);
        CHECK(env.Text(compiled.externals[0].function) == "Scale");
        CHECK(compiled.externals[0].functionVersion == 1);
        CHECK(compiled.externals[0].specifiers.IsEmpty());
        REQUIRE(compiled.ir.ExternalCount() == 1);
        const PlumeIrExternal external = compiled.ir.External(0);
        CHECK(external.portSlot == 0 && external.name == "Scale");
        CHECK(external.flags == PlumeVmExternalPure);
        CHECK(external.inputs.Size() == 1 && external.inputs[0] == PlumeIrType::Float);
        CHECK(external.outputs.Size() == 1 && external.outputs[0] == PlumeIrType::Float);
        StringBuilder<> text(env.allocator);
        IrText(compiled, text);
        CHECK(text.View().Contains("external 0 slot 0 \"Scale\"", StringComparison::CaseSensitive));
        for (usize row = 0; row < PortCallRows; ++row) {
            CHECK(PortCallRunX(env, compiled, row) == PortCallY(row) * PortRunScaleFactor);
        }

        // optimize 거짓도 같은 테이블이다.
        stage.doc.optimize = false;
        const PlumeCompiledScript plain = stage.Compile();
        CHECK(plain.succeeded && PortTablesSame(compiled, plain));
    }

    // 연결 없음: 노드 저장 값 → 서술 기본값(저장 값 없음).
    {
        PortCallStage stage(env);
        const Guid scale = PortCall(stage.doc, env.ports.port, "Scale");
        stage.Use(scale, "result");
        PortCallSetStored(stage.doc, scale, "value", FloatBytes({PortCallStored}));
        const PlumeCompiledScript stored = stage.Compile();
        REQUIRE(stored.succeeded);
        CHECK(PortCallRunX(env, stored, 0) == PortCallStored * PortRunScaleFactor);
        stage.doc.Find(scale).inputDefaults.Clear();
        const PlumeCompiledScript described = stage.Compile();
        REQUIRE(described.succeeded);
        CHECK(PortCallRunX(env, described, 0) == PortCallDescriptorDefault * PortRunScaleFactor);
    }

    // exec 핀(Emit): Source → Dest 사슬, 선언 직렬·순수 아님, 실행 기록 차례. 같은 선언 하나.
    {
        PortCallStage stage(env);
        const Guid first = PortCall(stage.doc, env.ports.port, "Emit");
        const Guid second = PortCall(stage.doc, env.ports.port, "Emit");
        PortCallSetStored(stage.doc, second, "count", IntBytes({PortCallSecondCount}));
        stage.doc.Connect(stage.port, "Output", first, "Fixture");
        stage.doc.Connect(stage.port, "Output", second, "Fixture");
        stage.doc.Connect(stage.map, "Output", first, "Source");
        stage.doc.Connect(first, "Dest", second, "Source");
        // set의 맵을 second Dest로 바꾼다(map → first → second → set).
        Array<nodegraph::GraphEdge>& edges = stage.doc.Main().edges;
        for (nodegraph::GraphEdge& edge : edges) {
            if (edge.toNode == stage.set && env.Text(edge.toPin) == "Source") {
                edge.fromNode = second;
                edge.fromPin = env.Intern("Dest");
            }
        }

        stage.doc.Connect(stage.get, "Particles.Y", stage.set, "Particles.X");
        const PlumeCompiledScript compiled = stage.Compile();
        REQUIRE(compiled.succeeded);
        REQUIRE(compiled.externals.Size() == 1);
        REQUIRE(compiled.ir.ExternalCount() == 1);
        CHECK(compiled.ir.External(0).flags == PlumeVmExternalRequiresSerial);
        PortEmitLog log;
        CHECK(PortCallRunX(env, compiled, 0, &log) == PortCallY(0));
        CHECK(log.calls == 2);
        CHECK(log.counts[0] == 1 && log.counts[1] == PortCallSecondCount);
        CHECK(log.total == static_cast<int32>(PortCallRows) * (1 + PortCallSecondCount));
    }

    // exec Source 연결 없음은 빈 맵이다. Dest를 아무도 따르지 않으면 호출이 없다.
    {
        PortCallStage stage(env);
        const Guid emit = PortCall(stage.doc, env.ports.port, "Emit");
        stage.doc.Connect(stage.port, "Output", emit, "Fixture");
        const Guid tail = stage.doc.MapSet({{"Particles.X", "float"}});
        stage.doc.Connect(emit, "Dest", tail, "Source");
        stage.doc.Connect(stage.get, "Particles.Y", tail, "Particles.X");
        const Guid output = stage.output;
        Array<nodegraph::GraphEdge>& edges = stage.doc.Main().edges;
        for (nodegraph::GraphEdge& edge : edges) {
            if (edge.toNode == output) {
                edge.fromNode = tail;
            }
        }

        const PlumeCompiledScript compiled = stage.Compile();
        REQUIRE(compiled.succeeded);
        CHECK(compiled.externals.Size() == 1);
        PortEmitLog log;
        CHECK(PortCallRunX(env, compiled, 1, &log) == PortCallY(1));
        CHECK(log.calls == 1 && log.total == static_cast<int32>(PortCallRows));
    }

    {
        PortCallStage stage(env);
        const Guid emit = PortCall(stage.doc, env.ports.port, "Emit");
        stage.doc.Connect(stage.port, "Output", emit, "Fixture");
        stage.doc.Connect(stage.map, "Output", emit, "Source");
        stage.doc.Connect(stage.get, "Particles.Y", stage.set, "Particles.X");
        const PlumeCompiledScript compiled = stage.Compile();
        REQUIRE(compiled.succeeded);
        CHECK(compiled.externals.IsEmpty() && compiled.ir.ExternalCount() == 0);
        CHECK(compiled.ports.IsEmpty());
    }

    // specifier: 없음 → Mode=Linear, Mode=Cubic 노드는 따로 선언(같은 portSlot). vec3 성분 셋.
    {
        PortCallStage stage(env);
        const Guid linear = PortCall(stage.doc, env.ports.port, "Tagged");
        const Guid cubic = PortCall(stage.doc, env.ports.port, "Tagged", {{"Mode", "Cubic"}});
        const Guid vectors = stage.doc.MapSet({{"Particles.V", "vec3"}, {"Particles.W", "vec3"}});
        stage.doc.Connect(stage.port, "Output", linear, "Fixture");
        stage.doc.Connect(stage.port, "Output", cubic, "Fixture");
        stage.doc.Connect(stage.set, "Dest", vectors, "Source");
        stage.doc.Connect(linear, "result", vectors, "Particles.V");
        stage.doc.Connect(cubic, "result", vectors, "Particles.W");
        stage.doc.Connect(stage.get, "Particles.Y", stage.set, "Particles.X");
        Array<nodegraph::GraphEdge>& edges = stage.doc.Main().edges;
        for (nodegraph::GraphEdge& edge : edges) {
            if (edge.toNode == stage.output) {
                edge.fromNode = vectors;
            }
        }

        const PlumeScriptAttribute attributes[] = {{env.Intern("Particles.X"), PlumeTypes::Float},
                                                   {env.Intern("Particles.Y"), PlumeTypes::Float},
                                                   {env.Intern("Particles.V"), PlumeTypes::Vec3},
                                                   {env.Intern("Particles.W"), PlumeTypes::Vec3}};
        const PlumeCompiledScript compiled =
            stage.doc.Compile(stage.output, PlumeScriptRole::ParticleUpdate, attributes);
        REQUIRE(compiled.succeeded);
        REQUIRE(compiled.externals.Size() == 2);
        CHECK(compiled.externals[0].port == 0 && compiled.externals[1].port == 0);
        for (const PlumeCompiledExternal& external : compiled.externals) {
            REQUIRE(external.specifiers.Size() == 1);
            CHECK(env.Text(external.specifiers[0].key) == "Mode");
        }

        const StringView first = env.Text(compiled.externals[0].specifiers[0].value);
        const StringView second = env.Text(compiled.externals[1].specifiers[0].value);
        CHECK((first == "Linear" && second == "Cubic") || (first == "Cubic" && second == "Linear"));
        ScriptRun run(compiled, PortCallRows);
        PortBindings bindings(env, compiled);
        run.data.externals = bindings.bound.View();
        run.Execute();
        for (uint32 component = 0; component < 3; ++component) {
            CHECK(run.OutFloat("Particles.V", component, 0) == PortRunLinear[component]);
            CHECK(run.OutFloat("Particles.W", component, 0) == PortRunCubic[component]);
        }
    }

    // 같은 이름 입출력(Echo — value#Out).
    {
        PortCallStage stage(env);
        const Guid echo = PortCall(stage.doc, env.ports.port, "Echo");
        stage.Use(echo, "value#Out");
        stage.doc.Connect(stage.get, "Particles.Y", echo, "value");
        const PlumeCompiledScript compiled = stage.Compile();
        REQUIRE(compiled.succeeded);
        CHECK(PortCallRunX(env, compiled, 2) == PortCallY(2));
    }

    // 대소문자만 다른 입출력(CaseEcho: 입력 Value, 출력 value)도 출력 key가 "value#Out"이다(노드
    // key 규칙과 같이 대소문자 무시 — PUD100). 컴파일러가 입력 핀을 출력으로 잘못 찾지 않는다.
    {
        PortCallStage stage(env);
        const Guid echo = PortCall(stage.doc, env.ports.port, "CaseEcho");
        stage.Use(echo, "value#Out");
        stage.doc.Connect(stage.get, "Particles.Y", echo, "Value");
        const PlumeCompiledScript compiled = stage.Compile();
        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        CHECK(PortCallRunX(env, compiled, 3) == PortCallY(3));
    }

    // 같은 포트·함수·specifier 두 호출은 선언 하나, 다른 포트 둘은 원소 둘·선언 둘.
    {
        PortCallStage stage(env);
        const Guid inner = PortCall(stage.doc, env.ports.port, "Scale");
        const Guid outer = PortCall(stage.doc, env.ports.port, "Scale");
        stage.doc.Connect(stage.port, "Output", inner, "Fixture");
        stage.Use(outer, "result");
        stage.doc.Connect(stage.get, "Particles.Y", inner, "value");
        stage.doc.Connect(inner, "result", outer, "value");
        const PlumeCompiledScript same = stage.Compile();
        REQUIRE(same.succeeded);
        CHECK(same.ports.Size() == 1 && same.externals.Size() == 1);
        CHECK(PortCallRunX(env, same, 0) == PortCallY(0) * PortRunScaleFactor * PortRunScaleFactor);
    }

    {
        PortCallStage stage(env);
        const Guid other = PortInput(stage.doc, "Second");
        const Guid inner = PortCall(stage.doc, env.ports.port, "Scale");
        const Guid outer = PortCall(stage.doc, env.ports.port, "Scale");
        stage.doc.Connect(other, "Output", inner, "Fixture");
        stage.Use(outer, "result");
        stage.doc.Connect(stage.get, "Particles.Y", inner, "value");
        stage.doc.Connect(inner, "result", outer, "value");
        const PlumeCompiledScript two = stage.Compile();
        REQUIRE(two.succeeded);
        REQUIRE(two.ports.Size() == 2);
        CHECK(two.externals.Size() == 2);
        CHECK(two.externals[0].port != two.externals[1].port);
    }

    // 실패한 컴파일은 ports·externals가 빈다.
    {
        PortCallStage stage(env);
        const Guid scale = PortCall(stage.doc, env.ports.port, "Scale");
        stage.doc.Connect(scale, "result", stage.set, "Particles.X");
        const PlumeCompiledScript failed = stage.Compile();
        CHECK(!failed.succeeded);
        CHECK(failed.ports.IsEmpty() && failed.externals.IsEmpty());
    }
}

namespace {

// IR 외부 함수 선언 name의 번호다(없으면 −1).
int32 ExternalIndex(const PlumeCompiledScript& compiled, StringView name) noexcept {
    for (uint32 index = 0; index < compiled.ir.ExternalCount(); ++index) {
        if (compiled.ir.External(index).name == name) {
            return static_cast<int32>(index);
        }
    }

    return -1;
}

// 선언 형 목록이 float 셋 뒤 int 하나(struct PlumeMeshTriCoordinate — BaryCoord 0–2, Tri 3)인가다.
bool IsCoordSlots(Span<const PlumeIrType> types) noexcept {
    return types.Size() == 4 && types[0] == PlumeIrType::Float && types[1] == PlumeIrType::Float &&
           types[2] == PlumeIrType::Float && types[3] == PlumeIrType::Int;
}

} // namespace

// 포트 함수 struct 출력 → 포트 함수 struct 입력(PU8g4c 리뷰 R — 09.21.6절 Coord 핀 연결):
// MakeCoord.Coord를 ReadCoord.Coord에 바로 잇는다. 두 선언의 struct 성분은 float 먼저(BaryCoord
// slot 0–2), int 나중(Tri slot 3)이고, 성분마다 다른 무게로 접은 값이 행마다 맞다(성분이 섞이거나
// 빠지면 값이 어긋난다). optimize 거짓도 같은 테이블·값이다.
TEST(PlumeCompiler_PortCallStructPins) {
    PortScriptEnv env;
    PortCallStage stage(env);
    const Guid make = PortCall(stage.doc, env.ports.port, "MakeCoord");
    const Guid read = PortCall(stage.doc, env.ports.port, "ReadCoord");
    stage.doc.Connect(stage.port, "Output", make, "Fixture");
    stage.Use(read, "result");
    stage.doc.Connect(stage.get, "Particles.Y", make, "value");
    stage.doc.Connect(make, "Coord", read, "Coord");
    const PlumeCompiledScript compiled = stage.Compile();
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    CHECK(compiled.ports.Size() == 1);
    REQUIRE(compiled.externals.Size() == 2);
    const int32 makeIndex = ExternalIndex(compiled, "MakeCoord");
    const int32 readIndex = ExternalIndex(compiled, "ReadCoord");
    REQUIRE(makeIndex >= 0);
    REQUIRE(readIndex >= 0);
    const PlumeIrExternal made = compiled.ir.External(static_cast<uint32>(makeIndex));
    const PlumeIrExternal folded = compiled.ir.External(static_cast<uint32>(readIndex));
    CHECK(made.inputs.Size() == 1 && made.inputs[0] == PlumeIrType::Float);
    CHECK(IsCoordSlots(made.outputs));
    CHECK(IsCoordSlots(folded.inputs));
    CHECK(folded.outputs.Size() == 1 && folded.outputs[0] == PlumeIrType::Float);
    const auto expected = [](usize row) noexcept {
        const float y = PortCallY(row);
        float sum = static_cast<float>(PortRunCoordTri) * PortRunCoordWeights[3];
        for (uint32 component = 0; component < 3; ++component) {
            sum += y * static_cast<float>(component + 1) * PortRunCoordWeights[component];
        }

        return sum;
    };
    for (usize row = 0; row < PortCallRows; ++row) {
        CHECK(PortCallRunX(env, compiled, row) == expected(row));
    }

    stage.doc.optimize = false;
    const PlumeCompiledScript plain = stage.Compile();
    REQUIRE(plain.succeeded);
    CHECK(PortTablesSame(compiled, plain));
    for (usize row = 0; row < PortCallRows; ++row) {
        CHECK(PortCallRunX(env, plain, row) == expected(row));
    }
}

namespace {

usize ExternalCallCount(const PlumeCompiledScript& compiled) noexcept {
    usize calls = 0;
    for (const PlumeIrInstruction& instruction : compiled.ir.Instructions()) {
        calls += instruction.kind == PlumeIrKind::ExternalCall ? 1 : 0;
    }

    return calls;
}

} // namespace

// 행 난수 카운터(09-DataPorts/09.20-Pu8g3StaticMeshPort.ko.md 9.20.6절): 서술 flag
// UsesRandomCounter는 외부 함수 선언 flag PlumeVmExternalUsesRandomCounter가 된다(exec 핀이 없어
// Pure도). 출력을 읽지 않는 호출은 다듬기에서 빠져 카운터를 쓰지 않는다.
TEST(PlumeCompiler_PortCallRandomCounter) {
    PortScriptEnv env;
    for (const bool unusedCall : {false, true}) {
        PortCallStage stage(env);
        if (unusedCall) {
            const Guid unused = PortCall(stage.doc, env.ports.port, "Counter");
            stage.doc.Connect(stage.port, "Output", unused, "Fixture");
        }

        const Guid counter = PortCall(stage.doc, env.ports.port, "Counter");
        stage.Use(counter, "result");
        const PlumeCompiledScript compiled = stage.Compile();
        REQUIRE(compiled.succeeded);
        REQUIRE(compiled.ir.ExternalCount() == 1);
        CHECK(compiled.ir.External(0).flags ==
              (PlumeVmExternalPure | PlumeVmExternalUsesRandomCounter));
        CHECK(ExternalCallCount(compiled) == 1);
        for (usize row = 0; row < PortCallRows; ++row) {
            CHECK(PortCallRunX(env, compiled, row) == 0.0f);
        }
    }
}

TEST(PlumeCompiler_PortCallErrors) {
    PortScriptEnv env;
    using Code = PlumeCompileMessageCode;
    const auto expect = [&](Guid (*make)(PortScriptEnv&, PortCallStage&), Code code,
                            StringView subject,
                            PlumeScriptRole role = PlumeScriptRole::ParticleUpdate) noexcept {
        PortCallStage stage(env);
        make(env, stage);
        const PlumeCompiledScript compiled = stage.Compile(role);
        return OnlyMessage(compiled, code, subject) && compiled.ports.IsEmpty();
    };

    // 모르는 포트 타입·포트 아닌 타입은 PortTypeUnknown, 내장 dataPort는 UnsupportedFeature.
    CHECK(expect(
        [](PortScriptEnv& context, PortCallStage& stage) noexcept {
            const Guid call =
                PortCallAs(stage.doc, context.ports.port, "Scale", "PlumeNoSuchPort", StringView());
            stage.Use(call, "result");
            return call;
        },
        Code::PortTypeUnknown, "PlumeNoSuchPort"));
    CHECK(expect(
        [](PortScriptEnv& context, PortCallStage& stage) noexcept {
            const Guid call =
                PortCallAs(stage.doc, context.ports.port, "Scale", "float", StringView());
            stage.Use(call, "result");
            return call;
        },
        Code::PortTypeUnknown, "float"));
    CHECK(expect(
        [](PortScriptEnv& context, PortCallStage& stage) noexcept {
            const Guid call =
                PortCallAs(stage.doc, context.ports.port, "Scale",
                           PlumeTypeRegistry::Name(PlumeTypes::DataPort), StringView());
            stage.Use(call, "result");
            return call;
        },
        Code::UnsupportedFeature, "Scale"));
    // 모르는 함수(대소문자만 다름 포함 — PUD245).
    CHECK(expect(
        [](PortScriptEnv& context, PortCallStage& stage) noexcept {
            const Guid call =
                PortCallAs(stage.doc, context.ports.port, "Scale", StringView(), "NoSuchFunction");
            stage.Use(call, "result");
            return call;
        },
        Code::PortFunctionUnknown, "NoSuchFunction"));
    CHECK(expect(
        [](PortScriptEnv& context, PortCallStage& stage) noexcept {
            const Guid call =
                PortCallAs(stage.doc, context.ports.port, "Scale", StringView(), "scale");
            stage.Use(call, "result");
            return call;
        },
        Code::PortFunctionUnknown, "scale"));
    // 판 낮음·높음(컴파일은 갱신하지 않는다 — PUD255).
    CHECK(expect(
        [](PortScriptEnv& context, PortCallStage& stage) noexcept {
            const Guid call = PortCall(stage.doc, context.ports.port, "Scale", {}, 0);
            stage.Use(call, "result");
            return call;
        },
        Code::PortFunctionVersionMismatch, "Scale"));
    CHECK(expect(
        [](PortScriptEnv& context, PortCallStage& stage) noexcept {
            const Guid call = PortCall(stage.doc, context.ports.port, "Scale", {}, 2);
            stage.Use(call, "result");
            return call;
        },
        Code::PortFunctionVersionNewer, "Scale"));
    // 대상(GPU만 도는 함수를 CPU 요청에서).
    CHECK(expect(
        [](PortScriptEnv& context, PortCallStage& stage) noexcept {
            const Guid call = PortCall(stage.doc, context.ports.port, "GpuOnly");
            stage.Use(call, "result");
            return call;
        },
        Code::PortFunctionTargetUnsupported, "GpuOnly"));
    // 모르는 specifier·겹친 specifier.
    CHECK(expect(
        [](PortScriptEnv& context, PortCallStage& stage) noexcept {
            const Guid call = PortCall(stage.doc, context.ports.port, "Tagged", {{"Nope", "x"}});
            stage.UseVector(call, "result");
            return call;
        },
        Code::PortSpecifierInvalid, "Nope"));
    CHECK(expect(
        [](PortScriptEnv& context, PortCallStage& stage) noexcept {
            const Guid call = PortCall(stage.doc, context.ports.port, "Tagged",
                                       {{"Mode", "Linear"}, {"Mode", "Cubic"}});
            stage.UseVector(call, "result");
            return call;
        },
        Code::PortSpecifierInvalid, "Mode"));
    // 핀 대조: 빠진 핀·남는 핀·타입 다름·값 남은 고아 핀.
    CHECK(expect(
        [](PortScriptEnv& context, PortCallStage& stage) noexcept {
            const Guid call =
                PortCallPins(stage.doc, context.ports.port, "Scale",
                             {{"Fixture", "PlumeFixturePort"}}, {{"result", "float"}});
            stage.Use(call, "result");
            return call;
        },
        Code::CallInterfaceMismatch, "value"));
    CHECK(expect(
        [](PortScriptEnv& context, PortCallStage& stage) noexcept {
            const Guid call = PortCallPins(
                stage.doc, context.ports.port, "Scale",
                {{"Fixture", "PlumeFixturePort"}, {"value", "float"}, {"bonus", "float"}},
                {{"result", "float"}});
            stage.Use(call, "result");
            return call;
        },
        Code::CallInterfaceMismatch, "bonus"));
    CHECK(expect(
        [](PortScriptEnv& context, PortCallStage& stage) noexcept {
            const Guid call = PortCallPins(stage.doc, context.ports.port, "Scale",
                                           {{"Fixture", "PlumeFixturePort"}, {"value", "int"}},
                                           {{"result", "float"}});
            stage.Use(call, "result");
            return call;
        },
        Code::CallInterfaceMismatch, "value"));
    CHECK(expect(
        [](PortScriptEnv& context, PortCallStage& stage) noexcept {
            const Guid call = PortCall(stage.doc, context.ports.port, "Scale");
            stage.Use(call, "result");
            nodegraph::RetainedPin retained(context.allocator);
            retained.key = context.Intern("in");
            retained.direction = nodegraph::PinDirection::Input;
            Need(retained.value.bytes.TryAppend(FloatBytes({1.0f}).View()).IsOk() &&
                     stage.doc.Find(call).retainedPins.TryPushBack(Move(retained)).IsOk(),
                 "retained pin failed");
            return call;
        },
        Code::CallInterfaceMismatch, "in"));
    // 멤버 핀 연결 없음(UE FunctionCallDataInterfaceMissingRegistration).
    CHECK(expect(
        [](PortScriptEnv& context, PortCallStage& stage) noexcept {
            const Guid call = PortCall(stage.doc, context.ports.port, "Scale");
            stage.doc.Connect(call, "result", stage.set, "Particles.X");
            return call;
        },
        Code::PortCallUnbound, "Fixture"));
    // 속성 byte가 깨지면 메시지는 모두 그 노드의 InvalidNodeProperties다(9.8.5절 1). 호출 속성
    // 읽기(LowerCall)·핀 모으기·출력 찾기가 저마다 알린다 — 번역기의 깨진 노드 규칙(포트 호출에
    // 이르기 전, 6.12.4절)이라 수는 단언하지 않는다.
    {
        PortCallStage stage(env);
        const Guid call = PortCall(stage.doc, env.ports.port, "Scale");
        stage.Use(call, "result");
        stage.doc.Connect(stage.get, "Particles.Y", call, "value");
        Array<uint8>& bytes = stage.doc.Find(call).properties.bytes;
        bytes.Clear();
        Need(bytes.TryPushBack(PortCallCorruptByte).IsOk(), "corrupt byte failed");
        const PlumeCompiledScript compiled = stage.Compile();
        bool onlyCall = !compiled.messages.IsEmpty();
        for (const PlumeCompileMessage& message : compiled.messages) {
            onlyCall =
                onlyCall && message.code == Code::InvalidNodeProperties && message.node == call;
        }

        if (!onlyCall) {
            PrintCompileMessages(compiled.messages);
        }

        CHECK(onlyCall);
        CHECK(!compiled.succeeded);
        CHECK(compiled.ports.IsEmpty());
    }

    // script가 있는 포트 호출은 InvalidNodeProperties(subject 함수 이름).
    CHECK(expect(
        [](PortScriptEnv& context, PortCallStage& stage) noexcept {
            const Guid call = PortCallAs(stage.doc, context.ports.port, "Scale", StringView(),
                                         StringView(), CallScriptId(1));
            stage.Use(call, "result");
            return call;
        },
        Code::InvalidNodeProperties, "Scale"));
    // 꺼진 포트 호출을 쓰면 DisabledNodeUsed다.
    {
        PortCallStage stage(env);
        const Guid call = PortCall(stage.doc, env.ports.port, "Scale");
        stage.Use(call, "result");
        stage.doc.Disable(call);
        const PlumeCompiledScript compiled = stage.Compile();
        CHECK(CountMessages(compiled, Code::DisabledNodeUsed) == 1 && !compiled.succeeded);
    }

    // 역할: Emit(입자 생성·갱신)을 시스템 갱신에서. 시스템 갱신 안 이미터 틀의 EmitterOnly도 맞지
    // 않고(번역 단계 역할 — PUD257) 같은 자리의 SystemOnly는 양성이다.
    {
        ScriptDoc doc(env);
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid port = PortInput(doc, "Port");
        const Guid emit = PortCall(doc, env.ports.port, "Emit");
        const Guid output = doc.Output(PlumeScriptRole::SystemUpdate);
        doc.Connect(port, "Output", emit, "Fixture");
        doc.Connect(map, "Output", emit, "Source");
        doc.Connect(emit, "Dest", output, "Source");
        const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::SystemUpdate);
        CHECK(OnlyMessage(compiled, Code::PortFunctionRoleUnsupported, "Emit"));
    }

    for (const StringView function : {StringView("EmitterOnly"), StringView("SystemOnly")}) {
        StageEmitterDoc emitter(env);
        const Guid port = PortInput(emitter.doc, "Port");
        const Guid call = PortCall(emitter.doc, env.ports.port, function);
        const Guid set = emitter.doc.MapSet({{"Emitter.X", "float"}});
        emitter.doc.Connect(port, "Output", call, "Fixture");
        emitter.doc.Connect(emitter.map, "Output", set, "Source");
        emitter.doc.Connect(call, "result", set, "Emitter.X");
        emitter.doc.Connect(set, "Dest", emitter.update, "Source");
        emitter.doc.Connect(emitter.map, "Output", emitter.spawn, "Source");
        const PlumeStageEmitter emitters[] = {emitter.Entry(1, "Fire")};
        ScriptDoc system(env);
        const Guid ref = StageEmitterRef(system, StageEmitterId(1), PlumeScriptRole::EmitterUpdate);
        const Guid output = StageSystem(system, PlumeScriptRole::SystemUpdate, {ref});
        system.emitters = emitters;
        const PlumeScriptAttribute attributes[] = {{env.Intern("Fire.X"), PlumeTypes::Float}};
        const PlumeCompiledScript compiled =
            system.Compile(output, PlumeScriptRole::SystemUpdate, attributes);
        if (function == "EmitterOnly") {
            CHECK(OnlyMessage(compiled, Code::PortFunctionRoleUnsupported, "EmitterOnly"));
        } else {
            CHECK(compiled.succeeded);
            REQUIRE(compiled.ports.Size() == 1);
            CHECK(compiled.ports[0].owner == PlumePortOwnerKind::StageEmitter);
            CHECK(compiled.ports[0].emitter == 0);
            CHECK(env.Text(compiled.ports[0].name) == "Fire.Port");
            CHECK(env.Text(compiled.ports[0].sourceEmitter) == "Fire");
        }
    }
}

} // namespace rocks::plume_call_port_test
