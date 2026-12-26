#include <PlumeTestFixtures/PlumeScriptPortTestEnv.h>
#include <PlumeTestFixtures/PlumeScriptStageTestEnv.h>

#include <Base/InitializerList.h>
#include <Core/Text/StringBuilder.h>
#include <Plume/PlumePortLimits.h>
#include <PlumeVm/PlumeVmOpcode.h>
#include <PlumeVm/PlumeVmProgram.h>
#include <TestSupport/Test.h>

// PU8b1 포트 틀·처리기·다듬기·상한 시험이다(9.8.3·9.8.11절 —
// Docs/Design/Plume/09-DataPorts/09.8-Pu8bPortCompile.ko.md): 피호출 포트 매개변수, owner·이름·같은
// 근원, 이미터 틀, 처리기 스크립트 역할, 다듬기, 포트·선언 상한.
namespace rocks::plume_frame_port_test {

using namespace plume_compiler_test;

namespace {

using Code = PlumeCompileMessageCode;

// 상한 시험 MapSet 하나의 값 핀 수다(사슬 깊이 = 원소 수 / 이 수).
constexpr usize PortLimitPins = 32;
// 처리기 출력의 stageId다(처리기 출력은 빈 stageId면 쓸 수 없다 — 08.21.2절).
constexpr uint64 PortEventStageHigh = 0x9E;
constexpr uint64 PortEventStageLow = 1;

// 상한 시험 index번째 값 핀 이름이다(Transient.V<index> — 글 수명은 env).
StringView PortLimitPin(PortScriptEnv& env, usize index) noexcept {
    StringBuilder name(env.allocator);
    Need(name.TryAppendFormat("Transient.V{}", index).IsOk(), "pin name failed");
    return env.Text(env.Intern(name.View()));
}

// 피호출 함수다: 노출 포트 매개변수 name → Scale → 출력 Out(float).
struct PortFunctionDoc {
    PortFunctionDoc(PortScriptEnv& environment, StringView name) noexcept : doc(environment) {
        input = PortInput(doc, name);
        const Guid scale = PortCall(doc, environment.ports.port, "Scale");
        const Guid out = FunctionOutput(doc, PlumeScriptRole::Function, {{"Out", "float"}});
        doc.Connect(input, "Output", scale, "Fixture");
        doc.Connect(scale, "result", out, "Out");
    }

    ScriptDoc doc;
    Guid input;
};

// 부르는 쪽 함수 호출 노드다(포트 매개변수 핀 pin, 출력 Out). version은 호출이 고른 판이다.
Guid PortFunctionCall(ScriptDoc& doc, StringView name, AssetId script, StringView pin,
                      Guid version = Guid()) noexcept {
    PlumeCallNodeProperties properties(doc.env.allocator);
    properties.name = doc.env.Intern(name);
    properties.script = script;
    properties.scriptVersion = version;
    doc.env.Pins(properties.inputs, {{pin, "PlumeFixturePort"}});
    doc.env.Pins(properties.outputs, {{"Out", "float"}});
    return doc.Add(PlumeNodeKind::Call, properties);
}

// 입자 갱신 단계: map → set{Particles.X·Particles.Y} → 출력. 시험이 값 핀을 잇는다.
struct PortFrameStage {
    explicit PortFrameStage(PortScriptEnv& environment) noexcept
        : env(environment), doc(environment) {
        map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        set = doc.MapSet({{"Particles.X", "float"}, {"Particles.Y", "float"}});
        output = doc.Output(PlumeScriptRole::ParticleUpdate);
        doc.Connect(map, "Output", set, "Source");
        doc.Connect(set, "Dest", output, "Source");
    }

    PlumeCompiledScript Compile(PlumeScriptRole role = PlumeScriptRole::ParticleUpdate) noexcept {
        const PlumeScriptAttribute attributes[] = {{env.Intern("Particles.X"), PlumeTypes::Float},
                                                   {env.Intern("Particles.Y"), PlumeTypes::Float}};
        return doc.Compile(output, role, attributes);
    }

    PortScriptEnv& env;
    ScriptDoc doc;
    Guid map;
    Guid set;
    Guid output;
};

bool PortNames(PortScriptEnv& env, const PlumeCompiledScript& compiled,
               std::initializer_list<StringView> names) noexcept {
    if (compiled.ports.Size() != names.size()) {
        return false;
    }

    usize index = 0;
    for (const StringView name : names) {
        if (env.Text(compiled.ports[index].name) != name) {
            return false;
        }

        ++index;
    }

    return true;
}

// 이미터 그래프: map → call(Fn, 포트 매개변수 연결 없음) → set{Emitter.X} → 이미터 갱신 출력.
struct PortFrameEmitter {
    PortFrameEmitter(PortScriptEnv& env, const ScriptLibrary& scripts) noexcept : emitter(env) {
        emitter.doc.scripts = &scripts;
        const Guid call = PortFunctionCall(emitter.doc, "Fn", CallScriptId(1), "P");
        const Guid set = emitter.doc.MapSet({{"Emitter.X", "float"}});
        emitter.doc.Connect(emitter.map, "Output", set, "Source");
        emitter.doc.Connect(call, "Out", set, "Emitter.X");
        emitter.doc.Connect(set, "Dest", emitter.update, "Source");
        emitter.doc.Connect(emitter.map, "Output", emitter.spawn, "Source");
    }

    StageEmitterDoc emitter;
};

} // namespace

TEST(PlumeCompiler_PortFrames) {
    PortScriptEnv env;
    // 연결된 노출 포트 매개변수 → 부른 쪽 원소를 그대로 받는다(새 원소 없음).
    {
        PortFunctionDoc callee(env, "P");
        ScriptLibrary scripts;
        scripts.Add(CallScriptId(1), callee.doc);
        PortFrameStage stage(env);
        stage.doc.scripts = &scripts;
        const Guid port = PortInput(stage.doc, "Port");
        const Guid call = PortFunctionCall(stage.doc, "Fn", CallScriptId(1), "P");
        stage.doc.Connect(port, "Output", call, "P");
        stage.doc.Connect(call, "Out", stage.set, "Particles.X");
        const PlumeCompiledScript compiled = stage.Compile();
        CHECK(compiled.succeeded);
        REQUIRE(compiled.ports.Size() == 1);
        CHECK(compiled.ports[0].node == port);
        CHECK(compiled.ports[0].owner == PlumePortOwnerKind::Request);
        CHECK(env.Text(compiled.ports[0].name) == "Port");
    }

    // 연결 없음 → Node·owner Script(script·푼 판·피호출 Input id). 빈 판 호출과 노출 판 명시 호출,
    // 같은 함수 두 호출은 원소 하나다. 메시지가 없다.
    {
        PortFunctionDoc callee(env, "P");
        ScriptLibrary scripts;
        scripts.Add(CallScriptId(1), callee.doc);
        PortFrameStage stage(env);
        stage.doc.scripts = &scripts;
        const Guid first = PortFunctionCall(stage.doc, "Fn", CallScriptId(1), "P");
        const Guid second = PortFunctionCall(stage.doc, "Fn2", CallScriptId(1), "P",
                                             scripts.ExposedVersion(CallScriptId(1)));
        stage.doc.Connect(first, "Out", stage.set, "Particles.X");
        stage.doc.Connect(second, "Out", stage.set, "Particles.Y");
        const PlumeCompiledScript compiled = stage.Compile();
        CHECK(compiled.succeeded && compiled.messages.IsEmpty());
        REQUIRE(compiled.ports.Size() == 1);
        const PlumeCompiledPort& port = compiled.ports[0];
        CHECK(port.kind == PlumeCompiledPortKind::Node);
        CHECK(port.owner == PlumePortOwnerKind::Script);
        CHECK(port.script == CallScriptId(1));
        CHECK(port.scriptVersion == scripts.ExposedVersion(CallScriptId(1)));
        CHECK(port.node == callee.input);
        CHECK(env.Text(port.name) == "P");
        CHECK(port.sourceEmitter.IsNone());
        // 선언은 같은 포트 원소·같은 함수라 하나다.
        CHECK(compiled.externals.Size() == 1);
    }

    // 다른 함수의 같은 이름 Input → 원소 둘이고 뒤 이름 #2. 대소문자만 다른 이름도 #2.
    for (const StringView secondName : {StringView("P"), StringView("p")}) {
        PortFunctionDoc a(env, "P");
        PortFunctionDoc b(env, secondName);
        ScriptLibrary scripts;
        scripts.Add(CallScriptId(1), a.doc);
        scripts.Add(CallScriptId(2), b.doc);
        PortFrameStage stage(env);
        stage.doc.scripts = &scripts;
        const Guid first = PortFunctionCall(stage.doc, "A", CallScriptId(1), "P");
        const Guid second = PortFunctionCall(stage.doc, "B", CallScriptId(2), secondName);
        stage.doc.Connect(first, "Out", stage.set, "Particles.X");
        stage.doc.Connect(second, "Out", stage.set, "Particles.Y");
        const PlumeCompiledScript compiled = stage.Compile();
        CHECK(compiled.succeeded);
        StringBuilder expected(env.allocator);
        Need(expected.TryAppend(secondName).IsOk() && expected.TryAppend("#2").IsOk(),
             "expected name failed");
        CHECK(PortNames(env, compiled, {"P", expected.View()}));
        CHECK(compiled.externals.Size() == 2);
    }

    // Node·Parameter 이름 충돌도 #2다(낮추는 차례 — set 핀 차례 X 다음 Y).
    {
        PortFrameStage stage(env);
        const Guid port = PortInput(stage.doc, "User.Fx");
        const Guid get = stage.doc.MapGet({{"User.Fx", "PlumeFixturePort"}});
        const Guid a = PortCall(stage.doc, env.ports.port, "Scale");
        const Guid b = PortCall(stage.doc, env.ports.port, "Scale");
        stage.doc.Connect(stage.map, "Output", get, "Source");
        stage.doc.Connect(port, "Output", a, "Fixture");
        stage.doc.Connect(get, "User.Fx", b, "Fixture");
        stage.doc.Connect(a, "result", stage.set, "Particles.X");
        stage.doc.Connect(b, "result", stage.set, "Particles.Y");
        const PlumeCompiledScript compiled = stage.Compile();
        CHECK(compiled.succeeded);
        CHECK(PortNames(env, compiled, {"User.Fx", "User.Fx#2"}));
        REQUIRE(compiled.ports.Size() == 2);
        CHECK(compiled.ports[0].kind == PlumeCompiledPortKind::Node);
        CHECK(compiled.ports[1].kind == PlumeCompiledPortKind::Parameter);
        CHECK(env.Text(compiled.ports[1].mapRead) == "User.Fx");
    }

    // 피호출 안 노출 안 된 포트 Input → owner Script 원소다.
    {
        ScriptDoc callee(env);
        const Guid hidden = PortInput(callee, "Hidden", "PlumeFixturePort", false);
        const Guid scale = PortCall(callee, env.ports.port, "Scale");
        const Guid out = FunctionOutput(callee, PlumeScriptRole::Function, {{"Out", "float"}});
        callee.Connect(hidden, "Output", scale, "Fixture");
        callee.Connect(scale, "result", out, "Out");
        ScriptLibrary scripts;
        scripts.Add(CallScriptId(1), callee);
        PortFrameStage stage(env);
        stage.doc.scripts = &scripts;
        const Guid call = CallNode(stage.doc, "Fn", CallScriptId(1), {}, {{"Out", "float"}});
        stage.doc.Connect(call, "Out", stage.set, "Particles.X");
        const PlumeCompiledScript compiled = stage.Compile();
        CHECK(compiled.succeeded);
        REQUIRE(compiled.ports.Size() == 1);
        CHECK(compiled.ports[0].owner == PlumePortOwnerKind::Script);
        CHECK(compiled.ports[0].node == hidden);
        CHECK(env.Text(compiled.ports[0].name) == "Hidden");
    }

    // 이미터 스크립트의 Node 이름은 <이미터>. 접두, Emitter. 이름은 별칭을 푼 이름이다.
    for (const StringView name : {StringView("Fx"), StringView("Emitter.Fx")}) {
        PortFrameStage stage(env);
        stage.doc.emitterName = "Fire";
        const Guid port = PortInput(stage.doc, name);
        const Guid scale = PortCall(stage.doc, env.ports.port, "Scale");
        stage.doc.Connect(port, "Output", scale, "Fixture");
        stage.doc.Connect(scale, "result", stage.set, "Particles.X");
        const PlumeCompiledScript compiled = stage.Compile();
        CHECK(compiled.succeeded);
        REQUIRE(compiled.ports.Size() == 1);
        CHECK(compiled.ports[0].owner == PlumePortOwnerKind::Request);
        CHECK(env.Text(compiled.ports[0].name) == "Fire.Fx");
        CHECK(env.Text(compiled.ports[0].sourceEmitter) == "Fire");
    }

    // 피호출 틀의 sourceEmitter는 감싼 단계 틀의 이미터 이름이다(이름 접두도 같다).
    {
        PortFunctionDoc callee(env, "P");
        ScriptLibrary scripts;
        scripts.Add(CallScriptId(1), callee.doc);
        PortFrameStage stage(env);
        stage.doc.scripts = &scripts;
        stage.doc.emitterName = "Fire";
        const Guid call = PortFunctionCall(stage.doc, "Fn", CallScriptId(1), "P");
        stage.doc.Connect(call, "Out", stage.set, "Particles.X");
        const PlumeCompiledScript compiled = stage.Compile();
        CHECK(compiled.succeeded);
        REQUIRE(compiled.ports.Size() == 1);
        CHECK(compiled.ports[0].owner == PlumePortOwnerKind::Script);
        CHECK(env.Text(compiled.ports[0].name) == "Fire.P");
        CHECK(env.Text(compiled.ports[0].sourceEmitter) == "Fire");
    }

    // 시스템 스크립트에서 같은 함수를 이미터 A 틀과 B 틀에서 부름 → 원소 둘(A.·B. 접두).
    {
        PortFunctionDoc callee(env, "P");
        ScriptLibrary scripts;
        scripts.Add(CallScriptId(1), callee.doc);
        PortFrameEmitter a(env, scripts);
        PortFrameEmitter b(env, scripts);
        const PlumeStageEmitter emitters[] = {a.emitter.Entry(1, "A"), b.emitter.Entry(2, "B")};
        ScriptDoc system(env);
        system.scripts = &scripts;
        const Guid refA =
            StageEmitterRef(system, StageEmitterId(1), PlumeScriptRole::EmitterUpdate);
        const Guid refB =
            StageEmitterRef(system, StageEmitterId(2), PlumeScriptRole::EmitterUpdate);
        const Guid output = StageSystem(system, PlumeScriptRole::SystemUpdate, {refA, refB});
        system.emitters = emitters;
        const PlumeScriptAttribute attributes[] = {{env.Intern("A.X"), PlumeTypes::Float},
                                                   {env.Intern("B.X"), PlumeTypes::Float}};
        const PlumeCompiledScript compiled =
            system.Compile(output, PlumeScriptRole::SystemUpdate, attributes);
        CHECK(compiled.succeeded);
        CHECK(PortNames(env, compiled, {"A.P", "B.P"}));
        REQUIRE(compiled.ports.Size() == 2);
        CHECK(compiled.ports[0].owner == PlumePortOwnerKind::Script);
        CHECK(env.Text(compiled.ports[0].sourceEmitter) == "A");
        CHECK(env.Text(compiled.ports[1].sourceEmitter) == "B");
        CHECK(compiled.ports[0].node == callee.input && compiled.ports[1].node == callee.input);
    }

    // 시스템 스크립트 안 이미터 틀의 Input → owner StageEmitter(요청 emitters 번호).
    {
        StageEmitterDoc first(env);
        StageEmitterDoc second(env);
        first.doc.Connect(first.map, "Output", first.update, "Source");
        first.doc.Connect(first.map, "Output", first.spawn, "Source");
        const Guid port = PortInput(second.doc, "Curve");
        const Guid scale = PortCall(second.doc, env.ports.port, "Scale");
        const Guid set = second.doc.MapSet({{"Emitter.X", "float"}});
        second.doc.Connect(port, "Output", scale, "Fixture");
        second.doc.Connect(second.map, "Output", set, "Source");
        second.doc.Connect(scale, "result", set, "Emitter.X");
        second.doc.Connect(set, "Dest", second.update, "Source");
        second.doc.Connect(second.map, "Output", second.spawn, "Source");
        const PlumeStageEmitter emitters[] = {first.Entry(1, "Smoke"), second.Entry(2, "Fire")};
        ScriptDoc system(env);
        const Guid refA =
            StageEmitterRef(system, StageEmitterId(1), PlumeScriptRole::EmitterUpdate);
        const Guid refB =
            StageEmitterRef(system, StageEmitterId(2), PlumeScriptRole::EmitterUpdate);
        const Guid output = StageSystem(system, PlumeScriptRole::SystemUpdate, {refA, refB});
        system.emitters = emitters;
        const PlumeScriptAttribute attributes[] = {{env.Intern("Fire.X"), PlumeTypes::Float}};
        const PlumeCompiledScript compiled =
            system.Compile(output, PlumeScriptRole::SystemUpdate, attributes);
        CHECK(compiled.succeeded);
        REQUIRE(compiled.ports.Size() == 1);
        CHECK(compiled.ports[0].owner == PlumePortOwnerKind::StageEmitter);
        CHECK(compiled.ports[0].emitter == 1);
        CHECK(compiled.ports[0].node == port);
        CHECK(env.Text(compiled.ports[0].name) == "Fire.Curve");
        CHECK(env.Text(compiled.ports[0].sourceEmitter) == "Fire");
    }

    // 해석기가 빈 판을 돌려주면 ScriptNotFound다(해석기 계약 — 9.8.7절).
    {
        PortFunctionDoc callee(env, "P");
        ScriptLibrary scripts;
        scripts.Add(CallScriptId(1), callee.doc);
        scripts.emptyVersion = true;
        PortFrameStage stage(env);
        stage.doc.scripts = &scripts;
        const Guid call = PortFunctionCall(stage.doc, "Fn", CallScriptId(1), "P");
        stage.doc.Connect(call, "Out", stage.set, "Particles.X");
        const PlumeCompiledScript compiled = stage.Compile();
        CHECK(CountMessages(compiled, Code::ScriptNotFound) == 1 && !compiled.succeeded);
    }
}

TEST(PlumeCompiler_PortEvents) {
    PortScriptEnv env;
    // 처리기(ParticleEvent) 스크립트의 포트 호출: roles 0인 Scale과 roles = 처리기인 EventOnly는
    // 양성, roles = 입자 생성·갱신인 Emit은 PortFunctionRoleUnsupported다(9.8.5절 7 — 요청 역할).
    for (const StringView function :
         {StringView("Scale"), StringView("EventOnly"), StringView("Emit")}) {
        ScriptDoc doc(env);
        doc.eventName = env.Intern("Hit");
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid port = PortInput(doc, "Port");
        const Guid call = PortCall(doc, env.ports.port, function);
        const Guid set = doc.MapSet({{"Particles.X", "float"}});
        const Guid output =
            doc.Output(PlumeScriptRole::ParticleEvent, Guid{PortEventStageHigh, PortEventStageLow});
        doc.Connect(port, "Output", call, "Fixture");
        if (function == "Emit") {
            doc.Connect(map, "Output", call, "Source");
            doc.Connect(call, "Dest", set, "Source");
        } else {
            doc.Connect(map, "Output", set, "Source");
            doc.Connect(call, "result", set, "Particles.X");
        }

        doc.Connect(set, "Dest", output, "Source");
        const PlumeScriptAttribute attributes[] = {{env.Intern("Particles.X"), PlumeTypes::Float}};
        const PlumeCompiledScript compiled =
            doc.Compile(output, PlumeScriptRole::ParticleEvent, attributes);
        if (function == "Emit") {
            CHECK(OnlyMessage(compiled, Code::PortFunctionRoleUnsupported, "Emit"));
        } else {
            CHECK(compiled.succeeded);
            CHECK(compiled.externals.Size() == 1);
        }
    }

    // EventOnly를 입자 갱신에서 부르면 역할이 맞지 않는다.
    {
        PortFrameStage stage(env);
        const Guid port = PortInput(stage.doc, "Port");
        const Guid call = PortCall(stage.doc, env.ports.port, "EventOnly");
        stage.doc.Connect(port, "Output", call, "Fixture");
        stage.doc.Connect(call, "result", stage.set, "Particles.X");
        CHECK(OnlyMessage(stage.Compile(), Code::PortFunctionRoleUnsupported, "EventOnly"));
    }
}

TEST(PlumeCompiler_PortTrim) {
    PortScriptEnv env;
    // 다듬기가 버린 속성(discardedAttributes — 06.12.11 PU4e2b): 순수 Scale 결과만 버린 속성
    // Particles.Unused에 쓰면 그 쓰기(Output)가 사라진다. 외부 호출은 결과가 죽어도 VM 프로그램에
    // 남는다(06.12.2절 1 — UE VectorVM 최적화도 외부 함수 호출을 지우지 않는다). Emit도 남는다.
    // 포트·선언 테이블은 다듬기 전후가 같다(선언 번호가 결합 계약이라 지운 호출의 선언도 남는다).
    const auto compile = [&env](bool discard) noexcept {
        ScriptDoc doc(env);
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid port = PortInput(doc, "Port");
        const Guid scale = PortCall(doc, env.ports.port, "Scale");
        const Guid emit = PortCall(doc, env.ports.port, "Emit");
        const Guid set = doc.MapSet({{"Particles.Unused", "float"}});
        const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
        doc.Connect(port, "Output", scale, "Fixture");
        doc.Connect(port, "Output", emit, "Fixture");
        doc.Connect(map, "Output", emit, "Source");
        doc.Connect(emit, "Dest", set, "Source");
        doc.Connect(scale, "result", set, "Particles.Unused");
        doc.Connect(set, "Dest", output, "Source");
        const PlumeScriptAttribute unused[] = {{env.Intern("Particles.Unused"), PlumeTypes::Float}};
        const Span<const PlumeScriptAttribute> attributes =
            discard ? Span<const PlumeScriptAttribute>() : Span<const PlumeScriptAttribute>(unused);
        doc.discardedAttributes =
            discard ? Span<const PlumeScriptAttribute>(unused) : Span<const PlumeScriptAttribute>();
        return doc.Compile(output, PlumeScriptRole::ParticleUpdate, attributes);
    };

    // VM 프로그램의 function 호출 명령 수다.
    const auto calls = [](const PlumeCompiledScript& compiled, StringView function,
                          PortScriptEnv& context) noexcept {
        PlumeVmProgram program;
        PlumeVmLoadRejection rejection{};
        Need(static_cast<bool>(
                 PlumeVmProgram::Load(compiled.vm.bytecode.View(), program, rejection)),
             "port trim program did not load");
        const Span<const uint16> code = program.Code();
        usize count = 0;
        for (const uint32 offset : program.InstructionOffsets()) {
            if (static_cast<PlumeVmOp>(code[offset]) == PlumeVmOp::ExternalFuncCall &&
                context.Text(compiled.externals[code[offset + 1]].function) == function) {
                ++count;
            }
        }

        return count;
    };

    const PlumeCompiledScript plain = compile(false);
    const PlumeCompiledScript trimmed = compile(true);
    REQUIRE(plain.succeeded && trimmed.succeeded);
    CHECK(calls(plain, "Scale", env) == 1 && calls(plain, "Emit", env) == 1);
    CHECK(calls(trimmed, "Scale", env) == 1 && calls(trimmed, "Emit", env) == 1);
    // 입자 데이터셋 쓰기는 다듬기 전에만 있다(버린 속성 쓰기는 커밋하지 않는다).
    const auto particleOutputs = [](const PlumeCompiledScript& compiled) noexcept {
        usize count = 0;
        for (const PlumeIrInstruction& instruction : compiled.ir.Instructions()) {
            count += instruction.kind == PlumeIrKind::Output && instruction.dataSet == 0 ? 1 : 0;
        }

        return count;
    };
    CHECK(particleOutputs(plain) == 1);
    CHECK(particleOutputs(trimmed) == 0);
    CHECK(PortTablesSame(plain, trimmed));
}

TEST(PlumeCompiler_PortLimits) {
    PortScriptEnv env;
    // 포트 1024는 성공, 1025는 ScriptTooLarge(ports) 하나다. 원소마다 Scale 호출 하나를
    // Transient. 이름에 쓴다(MapSet 하나에 PortLimitPins 핀 — 사슬 깊이를 낮게 둔다). 1025번째
    // 원소가 실패하면 그 호출은 선언을 만들지 않아 externals 메시지가 나지 않는다.
    const auto stage = [&env](ScriptDoc& doc, usize count, auto&& value) noexcept {
        doc.optimize = false;
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
        Guid head = map;
        StringView headPin = "Output";
        for (usize first = 0; first < count; first += PortLimitPins) {
            const usize last = first + PortLimitPins < count ? first + PortLimitPins : count;
            // MapSet 핀 목록은 값 핀만이다(Source·Dest는 노드 서술이 더한다).
            PlumePinListProperties properties(env.allocator);
            for (usize index = first; index < last; ++index) {
                env.Pins(properties.inputs, {{PortLimitPin(env, index), value.type}});
            }

            const Guid set = doc.Add(PlumeNodeKind::MapSet, properties);
            doc.Connect(head, headPin, set, "Source");
            for (usize index = first; index < last; ++index) {
                doc.Connect(value.Make(doc, index), value.pin, set, PortLimitPin(env, index));
            }

            head = set;
            headPin = "Dest";
        }

        doc.Connect(head, headPin, output, "Source");
        return doc.Compile(output, PlumeScriptRole::ParticleUpdate);
    };

    struct ScaleValue {
        StringView type = "float";
        StringView pin = "result";
        PortScriptEnv& env;

        Guid Make(ScriptDoc& doc, usize index) noexcept {
            StringBuilder name(env.allocator);
            Need(name.TryAppendFormat("Port{}", index).IsOk(), "port name failed");
            const Guid port = PortInput(doc, name.View());
            const Guid scale = PortCall(doc, env.ports.port, "Scale");
            doc.Connect(port, "Output", scale, "Fixture");
            return scale;
        }
    };

    for (const usize count :
         {static_cast<usize>(PlumeMaxScriptPorts), static_cast<usize>(PlumeMaxScriptPorts) + 1}) {
        ScriptDoc doc(env);
        const PlumeCompiledScript compiled =
            stage(doc, count, ScaleValue{.type = "float", .pin = "result", .env = env});
        if (count == PlumeMaxScriptPorts) {
            CHECK(compiled.succeeded);
            CHECK(compiled.ports.Size() == PlumeMaxScriptPorts);
            CHECK(compiled.externals.Size() == PlumeMaxScriptPorts);
        } else {
            CHECK(OnlyMessage(compiled, Code::ScriptTooLarge, "ports"));
            CHECK(compiled.ports.IsEmpty() && compiled.externals.IsEmpty());
        }
    }

    // 선언 상한: 원소 하나에 specifier 값만 다른 Tagged 선언 1024개 → 성공, 1025개 → ScriptTooLarge
    // (externals) 하나다. specifier 값 글은 컴파일이 검사하지 않는다(key만 — 9.8.5절 검사 8).
    struct TaggedValue {
        StringView type = "vec3";
        StringView pin = "result";
        PortScriptEnv& env;
        Guid port;

        Guid Make(ScriptDoc& doc, usize index) noexcept {
            if (port == Guid()) {
                port = PortInput(doc, "Port");
            }

            StringBuilder mode(env.allocator);
            Need(mode.TryAppendFormat("Mode{}", index).IsOk(), "mode failed");
            const Guid tagged = PortCall(doc, env.ports.port, "Tagged", {{"Mode", mode.View()}});
            doc.Connect(port, "Output", tagged, "Fixture");
            return tagged;
        }
    };

    for (const usize count :
         {static_cast<usize>(PlumeVmMaxExternals), static_cast<usize>(PlumeVmMaxExternals) + 1}) {
        ScriptDoc doc(env);
        const PlumeCompiledScript compiled = stage(
            doc, count, TaggedValue{.type = "vec3", .pin = "result", .env = env, .port = Guid()});
        if (count == PlumeVmMaxExternals) {
            CHECK(compiled.succeeded);
            CHECK(compiled.ports.Size() == 1);
            CHECK(compiled.externals.Size() == PlumeVmMaxExternals);
        } else {
            CHECK(OnlyMessage(compiled, Code::ScriptTooLarge, "externals"));
            CHECK(compiled.ports.IsEmpty() && compiled.externals.IsEmpty());
        }
    }
}

} // namespace rocks::plume_frame_port_test
