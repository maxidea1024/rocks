#include <PlumeTestFixtures/PlumeScriptTestEnv.h>

#include <Base/InitializerList.h>
#include <PlumeSchema/PlumeCustomCodeNodeProperties.generated.h>
#include <TestSupport/Test.h>

// PU10a2a 시뮬레이션 단계 스크립트 번역 시험이다(Docs/Design/Plume/08-Simulation/
// 08.32-Pu10aSimulationStages.ko.md 8.32.6절): ParticleSimulationStage 역할(GPU만 — CPU는
// UnsupportedTarget), 수식 열은 저장된 값 그대로(갱신의 Previous 바꿈 없음), 남김 mask 쓰기의
// writesAlive, DirectSet 원천의 입자 읽기·쓰기·남김 mask 쓰기 UnsupportedFeature(PUD507), 단계 반복
// 정보 엔진 상수와 코드 함수 일곱(정규화 n ≤ 1 → 0 — PUD505), 단계 밖 읽기 UnsupportedFeature
// (PUD513).
namespace rocks::plume_compiler_test::script_sim_stage_test {

namespace {

constexpr uint64 StageScriptIdHigh = 0x5354;
constexpr uint64 StageScriptIdLow = 0x0A01;
constexpr usize StageScriptRows = 2;
constexpr float StageScriptAge = 1.0f;
constexpr float StageScriptPreviousAge = 7.0f;
constexpr float StageScriptMass = 2.5f;
constexpr int32 StageScriptAliveFalse = 0;

Guid StageScriptId() noexcept {
    return Guid{StageScriptIdHigh, StageScriptIdLow};
}

uint32 StageScriptIntBits(int32 value) noexcept {
    return static_cast<uint32>(value);
}

// 단계 출력(stageId) 앞에 map → set{name: type = bytes}를 둔 그래프다. set 노드 id다.
Guid StageScriptWrite(ScriptDoc& doc, Guid map, Guid output, StringView name, StringView type,
                      const Array<uint8>& bytes) noexcept {
    const Guid set = doc.MapSet({{name, type}});
    doc.SetValue(set, name, bytes);
    doc.Connect(map, "Output", set, "Source");
    doc.Connect(set, "Dest", output, "Source");
    return set;
}

// map → get{readName} → set{Particles.Out ← 읽은 값} → output이다.
void StageScriptCopy(ScriptDoc& doc, Guid map, Guid output, StringView readName,
                     StringView type) noexcept {
    const Guid get = doc.MapGet({{readName, type}});
    doc.Connect(map, "Output", get, "Source");
    const Guid set = doc.MapSet({{"Particles.Out", type}});
    doc.Connect(map, "Output", set, "Source");
    doc.Connect(get, readName, set, "Particles.Out");
    doc.Connect(set, "Dest", output, "Source");
}

// 입자 속성 Age·Previous.Age·Mass·Out이다.
constexpr usize StageScriptAttributeCount = 4;

struct StageScriptAttributes {
    explicit StageScriptAttributes(ScriptEnv& env) noexcept
        : values{{env.Intern("Particles.Age"), PlumeTypes::Float},
                 {env.Intern("Particles.Previous.Age"), PlumeTypes::Float},
                 {env.Intern("Particles.Mass"), PlumeTypes::Float},
                 {env.Intern("Particles.Out"), PlumeTypes::Float}} {
    }

    PlumeScriptAttribute values[StageScriptAttributeCount];
};

// 메시지가 code·subject 하나뿐인가.
bool StageScriptOnly(const PlumeCompiledScript& compiled, PlumeCompileMessageCode code,
                     StringView subject) noexcept {
    return !compiled.succeeded && compiled.messages.Size() == 1 &&
           compiled.messages[0].code == code && compiled.messages[0].subject.View() == subject;
}

// map → 코드 노드(code, 출력 float Out) → set{Particles.Out} → role 출력을 GPU로 컴파일한다.
PlumeCompiledScript StageScriptCode(ScriptEnv& env, StringView code,
                                    PlumeScriptRole role) noexcept {
    ScriptDoc doc(env);
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid node = ScriptCodeNode(env, doc, code, "float", "Map");
    doc.Connect(map, "Output", node, "Map");
    const Guid set = doc.MapSet({{"Particles.Out", "float"}});
    const Guid output = doc.Output(
        role, role == PlumeScriptRole::ParticleSimulationStage ? StageScriptId() : Guid());
    doc.Connect(map, "Output", set, "Source");
    doc.Connect(node, "Out", set, "Particles.Out");
    doc.Connect(set, "Dest", output, "Source");
    const StageScriptAttributes attributes(env);
    return doc.Compile(output, role, attributes.values, {}, PlumeSimTarget::Gpu);
}

// 단계 반복 정보 uniform(있는 것만)을 채워 실행한 Particles.Out 행 0이다.
float StageScriptRunInfo(const PlumeCompiledScript& compiled, int32 iteration, int32 iterations,
                         int32 loop, int32 loops, int32 count) noexcept {
    ScriptRun run(compiled, StageScriptRows);
    const struct {
        StringView name;
        int32 value;
    } values[] = {{"Engine.SimulationStage.IterationIndex", iteration},
                  {"Engine.SimulationStage.NumIterations", iterations},
                  {"Engine.SimulationStage.LoopIndex", loop},
                  {"Engine.SimulationStage.NumLoops", loops},
                  {"Engine.ExecutionCount", count}};
    for (const auto& value : values) {
        if (run.HasExternal(value.name)) {
            run.SetExternal(value.name, 0, StageScriptIntBits(value.value));
        }
    }

    run.Execute();
    return run.OutFloat("Particles.Out", 0, 0);
}

} // namespace

TEST(PlumeCompiler_SimStageScriptRole) {
    // GPU 단계는 갱신처럼 번역되고 쓴 속성이 attributesWritten에 든다. CPU 대상은 UnsupportedTarget
    // 하나다.
    ScriptEnv env;
    const StageScriptAttributes attributes(env);
    ScriptDoc doc(env);
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid output = doc.Output(PlumeScriptRole::ParticleSimulationStage, StageScriptId());
    StageScriptWrite(doc, map, output, "Particles.Mass", "float", FloatBytes({StageScriptMass}));
    const PlumeCompiledScript gpu = doc.Compile(output, PlumeScriptRole::ParticleSimulationStage,
                                                attributes.values, {}, PlumeSimTarget::Gpu);
    CHECK(gpu.succeeded);
    CHECK(gpu.messages.IsEmpty());
    CHECK(!gpu.writesAlive);
    REQUIRE(gpu.attributesWritten.Size() == 1);
    CHECK(gpu.attributesWritten[0] == env.Intern("Particles.Mass"));

    const PlumeCompiledScript cpu = doc.Compile(output, PlumeScriptRole::ParticleSimulationStage,
                                                attributes.values, {}, PlumeSimTarget::Cpu);
    CHECK(!cpu.succeeded);
    REQUIRE(cpu.messages.Size() == 1);
    CHECK(cpu.messages[0].code == PlumeCompileMessageCode::UnsupportedTarget);
}

TEST(PlumeCompiler_SimStageScriptModifiers) {
    // 단계의 Particles.Previous.Age는 저장된 열 그대로다(갱신은 원본 Age 입력 — 08.32.6절, UE
    // bCopyPreviousParams 거짓). 단계는 수식 열을 커밋하지 않는다.
    ScriptEnv env;
    const StageScriptAttributes attributes(env);
    const auto run = [&](PlumeScriptRole role, bool& previousWritten) noexcept {
        ScriptDoc doc(env);
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid output = doc.Output(
            role, role == PlumeScriptRole::ParticleSimulationStage ? StageScriptId() : Guid());
        StageScriptCopy(doc, map, output, "Particles.Previous.Age", "float");
        const PlumeCompiledScript compiled =
            doc.Compile(output, role, attributes.values, {}, PlumeSimTarget::Gpu);
        Need(compiled.succeeded, "stage modifier compile failed");
        previousWritten = false;
        for (const Name name : compiled.attributesWritten) {
            previousWritten = previousWritten || name == env.Intern("Particles.Previous.Age");
        }

        ScriptRun vm(compiled, StageScriptRows);
        vm.SetFloat("Particles.Age", 0, 0, StageScriptAge);
        vm.SetFloat("Particles.Previous.Age", 0, 0, StageScriptPreviousAge);
        vm.Execute();
        return vm.OutFloat("Particles.Out", 0, 0);
    };

    bool stagePrevious = true;
    CHECK(run(PlumeScriptRole::ParticleSimulationStage, stagePrevious) == StageScriptPreviousAge);
    CHECK(!stagePrevious);
    bool updatePrevious = false;
    CHECK(run(PlumeScriptRole::ParticleUpdate, updatePrevious) == StageScriptAge);
    CHECK(updatePrevious);
}

TEST(PlumeCompiler_SimStageScriptAlive) {
    // 남김 mask를 쓰면 writesAlive다(쓴 속성이 없어도 — 단계 결과 정보 writesParticles의 근원).
    ScriptEnv env;
    const StageScriptAttributes attributes(env);
    ScriptDoc doc(env);
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid output = doc.Output(PlumeScriptRole::ParticleSimulationStage, StageScriptId());
    StageScriptWrite(doc, map, output, "DataInstance.Alive", "bool",
                     IntBytes({StageScriptAliveFalse}));
    const PlumeCompiledScript compiled =
        doc.Compile(output, PlumeScriptRole::ParticleSimulationStage, attributes.values, {},
                    PlumeSimTarget::Gpu);
    CHECK(compiled.succeeded);
    CHECK(compiled.writesAlive);
    CHECK(compiled.attributesWritten.IsEmpty());
}

TEST(PlumeCompiler_SimStageScriptDirectSet) {
    // DirectSet 단계는 입자 속성 읽기·쓰기와 남김 mask 쓰기가 UnsupportedFeature(subject 이름)이고
    // 입자에 닿지 않으면 지난다(PUD507).
    ScriptEnv env;
    const StageScriptAttributes attributes(env);
    const auto compile = [&](auto build) noexcept {
        ScriptDoc doc(env);
        doc.stageSource = PlumeIterationSource::DirectSet;
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid output = doc.Output(PlumeScriptRole::ParticleSimulationStage, StageScriptId());
        build(doc, map, output);
        return doc.Compile(output, PlumeScriptRole::ParticleSimulationStage, attributes.values, {},
                           PlumeSimTarget::Gpu);
    };

    CHECK(StageScriptOnly(compile([](ScriptDoc& doc, Guid map, Guid output) noexcept {
                              StageScriptWrite(doc, map, output, "Particles.Mass", "float",
                                               FloatBytes({StageScriptMass}));
                          }),
                          PlumeCompileMessageCode::UnsupportedFeature, "Particles.Mass"));
    CHECK(StageScriptOnly(compile([](ScriptDoc& doc, Guid map, Guid output) noexcept {
                              StageScriptWrite(doc, map, output, "DataInstance.Alive", "bool",
                                               IntBytes({StageScriptAliveFalse}));
                          }),
                          PlumeCompileMessageCode::UnsupportedFeature, "DataInstance.Alive"));
    {
        const PlumeCompiledScript compiled =
            compile([](ScriptDoc& doc, Guid map, Guid output) noexcept {
                StageScriptCopy(doc, map, output, "Particles.Age", "float");
            });
        CHECK(!compiled.succeeded);
        bool ageReported = false;
        for (const PlumeCompileMessage& message : compiled.messages) {
            ageReported =
                ageReported || (message.code == PlumeCompileMessageCode::UnsupportedFeature &&
                                message.subject.View() == "Particles.Age");
        }

        CHECK(ageReported);
    }

    // Input 노드 Attribute 용도(수식 이름 포함)도 막는다(맵 읽기를 거치지 않는 길).
    for (const StringView name :
         {StringView("Particles.Age"), StringView("Particles.Previous.Age")}) {
        const PlumeCompiledScript compiled =
            compile([&](ScriptDoc& doc, Guid map, Guid output) noexcept {
                const Guid input = doc.Input(name, "float", PlumeInputUsage::Attribute);
                const Guid set = doc.MapSet({{"Particles.Out", "float"}});
                doc.Connect(map, "Output", set, "Source");
                doc.Connect(input, "Output", set, "Particles.Out");
                doc.Connect(set, "Dest", output, "Source");
            });
        CHECK(!compiled.succeeded);
        usize inputReported = 0;
        for (const PlumeCompileMessage& message : compiled.messages) {
            inputReported += message.code == PlumeCompileMessageCode::UnsupportedFeature &&
                                     message.subject.View() == name
                                 ? 1
                                 : 0;
        }

        CHECK(inputReported == 1);
    }

    {
        const PlumeCompiledScript compiled =
            compile([](ScriptDoc& doc, Guid map, Guid output) noexcept {
                doc.Connect(map, "Output", output, "Source");
            });
        CHECK(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        CHECK(compiled.attributesWritten.IsEmpty());
    }
}

TEST(PlumeCompiler_SimStageScriptIterationInfo) {
    // 코드 함수 일곱은 단계 반복 정보 엔진 상수·실행 수를 읽는다. 정규화는 n ≥ 2면 i / (n − 1),
    // n ≤ 1이면 0이다(PUD505). 단계 밖에서 부르거나 엔진 상수를 읽으면 UnsupportedFeature다.
    ScriptEnv env;
    const auto stage = [&](StringView code) noexcept {
        return StageScriptCode(env, code, PlumeScriptRole::ParticleSimulationStage);
    };
    const auto value = [&](StringView code, int32 iteration, int32 iterations, int32 loop,
                           int32 loops, int32 count) noexcept {
        const PlumeCompiledScript compiled = stage(code);
        if (!compiled.succeeded) {
            return -1.0f;
        }

        return StageScriptRunInfo(compiled, iteration, iterations, loop, loops, count);
    };

    CHECK(value("Out = SimulationStage_GetIterationIndex();", 3, 8, 0, 1, 0) == 3.0f);
    CHECK(value("Out = SimulationStage_GetNumIterations();", 3, 8, 0, 1, 0) == 8.0f);
    CHECK(value("Out = SimulationStage_GetLoopIndex();", 0, 1, 2, 5, 0) == 2.0f);
    CHECK(value("Out = SimulationStage_GetNumLoops();", 0, 1, 2, 5, 0) == 5.0f);
    CHECK(value("Out = SimulationStage_GetInstanceCount();", 0, 1, 0, 1, 42) == 42.0f);
    CHECK(value("Out = SimulationStage_GetNormalizedIterationIndex();", 1, 3, 0, 1, 0) == 0.5f);
    CHECK(value("Out = SimulationStage_GetNormalizedIterationIndex();", 2, 3, 0, 1, 0) == 1.0f);
    CHECK(value("Out = SimulationStage_GetNormalizedIterationIndex();", 0, 1, 0, 1, 0) == 0.0f);
    CHECK(value("Out = SimulationStage_GetNormalizedIterationIndex();", 0, 0, 0, 1, 0) == 0.0f);
    CHECK(value("Out = SimulationStage_GetNormalizedLoopIndex();", 0, 1, 3, 4, 0) == 1.0f);
    CHECK(value("Out = SimulationStage_GetNormalizedLoopIndex();", 0, 1, 0, 1, 0) == 0.0f);

    // 단계 밖(갱신)의 함수 호출·엔진 상수 읽기.
    {
        const PlumeCompiledScript compiled = StageScriptCode(
            env, "Out = SimulationStage_GetNumIterations();", PlumeScriptRole::ParticleUpdate);
        CHECK(StageScriptOnly(compiled, PlumeCompileMessageCode::UnsupportedFeature,
                              "SimulationStage_GetNumIterations"));
    }

    {
        const StageScriptAttributes attributes(env);
        ScriptDoc doc(env);
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
        StageScriptCopy(doc, map, output, "Engine.SimulationStage.LoopIndex", "int");
        const PlumeCompiledScript compiled = doc.Compile(
            output, PlumeScriptRole::ParticleUpdate, attributes.values, {}, PlumeSimTarget::Gpu);
        bool reported = false;
        for (const PlumeCompileMessage& message : compiled.messages) {
            reported = reported || (message.code == PlumeCompileMessageCode::UnsupportedFeature &&
                                    message.subject.View() == "Engine.SimulationStage.LoopIndex");
        }

        CHECK(!compiled.succeeded);
        CHECK(reported);
    }
}

} // namespace rocks::plume_compiler_test::script_sim_stage_test
