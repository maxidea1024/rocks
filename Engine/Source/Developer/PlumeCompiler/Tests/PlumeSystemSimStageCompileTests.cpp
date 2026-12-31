#include <PlumeTestFixtures/PlumeCompilerTestLogs.h>
#include <PlumeTestFixtures/PlumeSystemTestEnv.h>

#include <Base/InitializerList.h>
#include <Core/Guid.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Plume/PlumeCompiledFormat.h>
#include <Plume/PlumeCompiledSections.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeDataSetLayout.h>
#include <Plume/PlumeGpuThreadValue.h>
#include <Plume/PlumeParameterBindings.h>
#include <Plume/PlumeSimStageLoop.h>
#include <Plume/PlumeSimulationStage.h>
#include <PlumeCompiler/PlumeCompiledSystemWriter.h>
#include <TestSupport/Test.h>

// PU10a2a 시뮬레이션 단계 시스템 합성 시험이다(Docs/Design/Plume/08-Simulation/
// 08.32-Pu10aSimulationStages.ko.md 8.32.4절 7·8항, 8.32.6절, 8.32.8절): 켜진 GPU 단계마다 단계
// 스크립트와 단계 결과 정보(쓰기·부분 쓰기·쓴 속성 layout 번호 오름차순·남김 mask, dispatch 차원과
// thread 수, 상태 반복 열·범위), DirectSet thread 수 검사와 static
// binding(StageStaticBindingNotFound), 상태 속성 없음·상태 반복과 맞지 않는 단계, 다듬기가 상태
// 속성을 남김, DirectSet 단계 스크립트 오류, 실행 조건·반복 수·원소 수 binding(정규 꼴)과 묶음
// 구간(PU10a2c). 검사를 지난 단계는 성공한다(경고 GpuSimulationNotAvailable 하나).
namespace rocks::plume_compiler_test::sim_stage_compile_test {

namespace {

constexpr uint64 StageInfoIdHigh = 0x51A7;
constexpr uint64 StageInfoIdLow = 0x8001;
constexpr usize StageInfoMaxStages = 8;
constexpr int32 StageInfoGridX = 32;
constexpr int32 StageInfoFlagTrue = -1;
constexpr float StageInfoMass = 3.0f;
constexpr float StageInfoAge = 0.5f;
constexpr int32 StageInfoAliveFalse = 0;
constexpr int32 StageInfoPhase = 2;
constexpr int32 StageInfoStateMin = 2;
constexpr int32 StageInfoStateMax = 5;
constexpr uint32 StageInfoOneD = 64;
constexpr uint32 StageInfoTwoD = 8;
constexpr uint32 StageInfoThreeD = 4;

// 단계 그래프 꼴이다: 맵 통과, Mass 쓰기, Mass·Age 쓰기, 남김 mask 거짓 쓰기, 반복 번호(엔진 상수
// Engine.SimulationStage.IterationIndex)를 Phase에 쓰기.
enum class StageInfoGraph : uint8 {
    Pass,
    Mass,
    MassAge,
    Kill,
    Iteration
};

// 이미터 A(GPU)와 시스템이다. 이미터 생성은 static Emitter.GridX(int 32)·Emitter.GridFlag(bool)를
// 쓰고(합친 이름 A.GridX·A.GridFlag), 입자 생성은 Age와 int Phase를, 입자 갱신은 Mass를 쓴다.
// Add가 단계 출력과 그래프를 더한다(Compile 전에 모두 더한다).
struct StageInfoScene {
    explicit StageInfoScene(ScriptEnv& envValue) noexcept
        : env(envValue), emitter(envValue), system(envValue), stages(envValue.allocator) {
        Guid node;
        StringView pin;
        emitter.Front(emitter.emitterSpawn, node, pin);
        const Guid statics = emitter.doc.MapSet(
            {{"Emitter.GridX", "int", true}, {"Emitter.GridFlag", "bool", true}});
        emitter.doc.SetValue(statics, "Emitter.GridX", IntBytes({StageInfoGridX}));
        emitter.doc.SetValue(statics, "Emitter.GridFlag", IntBytes({StageInfoFlagTrue}));
        emitter.doc.Connect(node, pin, statics, "Source");
        emitter.doc.Connect(statics, "Dest", emitter.emitterSpawn, "Source");
        emitter.Pass(emitter.emitterUpdate);
        emitter.Front(emitter.particleSpawn, node, pin);
        const Guid spawn =
            emitter.doc.MapSet({{"Particles.Age", "float"}, {"Particles.Phase", "int"}});
        emitter.doc.SetValue(spawn, "Particles.Age", FloatBytes({StageInfoAge}));
        emitter.doc.SetValue(spawn, "Particles.Phase", IntBytes({StageInfoPhase}));
        emitter.doc.Connect(node, pin, spawn, "Source");
        emitter.doc.Connect(spawn, "Dest", emitter.particleSpawn, "Source");
        emitter.WriteFloat(emitter.particleUpdate, "Particles.Mass", StageInfoMass);
    }

    // 이름 name, 그래프 graph인 단계를 더한다. 단계 값이다(Compile 전까지 고칠 수 있다).
    PlumeSimulationStage& Add(StringView name, StageInfoGraph graph) noexcept {
        Need(count < StageInfoMaxStages, "too many test stages");
        PlumeSimulationStage stage(env.allocator);
        stage.id = Guid{StageInfoIdHigh, StageInfoIdLow + count};
        stage.name = env.Intern(name);
        const Guid output = emitter.doc.Output(PlumeScriptRole::ParticleSimulationStage, stage.id);
        Guid node;
        StringView pin;
        emitter.Front(output, node, pin);
        if (graph == StageInfoGraph::Pass) {
            emitter.doc.Connect(node, pin, output, "Source");
        } else if (graph == StageInfoGraph::Iteration) {
            const StringView engine = "Engine.SimulationStage.IterationIndex";
            const Guid get = emitter.doc.MapGet({{engine, "int"}});
            const Guid set = emitter.doc.MapSet({{"Particles.Phase", "int"}});
            emitter.doc.Connect(node, pin, get, "Source");
            emitter.doc.Connect(node, pin, set, "Source");
            emitter.doc.Connect(get, engine, set, "Particles.Phase");
            emitter.doc.Connect(set, "Dest", output, "Source");
        } else if (graph == StageInfoGraph::Kill) {
            const Guid set = emitter.doc.MapSet({{"DataInstance.Alive", "bool"}});
            emitter.doc.SetValue(set, "DataInstance.Alive", IntBytes({StageInfoAliveFalse}));
            emitter.doc.Connect(node, pin, set, "Source");
            emitter.doc.Connect(set, "Dest", output, "Source");
        } else {
            const bool both = graph == StageInfoGraph::MassAge;
            const Guid set =
                both ? emitter.doc.MapSet({{"Particles.Mass", "float"}, {"Particles.Age", "float"}})
                     : emitter.doc.MapSet({{"Particles.Mass", "float"}});
            emitter.doc.SetValue(set, "Particles.Mass", FloatBytes({StageInfoMass}));
            if (both) {
                emitter.doc.SetValue(set, "Particles.Age", FloatBytes({StageInfoAge}));
            }

            emitter.doc.Connect(node, pin, set, "Source");
            emitter.doc.Connect(set, "Dest", output, "Source");
        }

        outputs[count++] = output;
        Need(stages.TryPushBack(Move(stage)).IsOk(), "stage push failed");
        return stages[stages.Size() - 1];
    }

    PlumeCompiledSystem Compile() noexcept {
        for (usize index = 0; index < count; ++index) {
            entries[index].stage = &stages[index];
            entries[index].output = outputs[index];
        }

        PlumeSystemCompileEmitter emitters[] = {emitter.Entry(0, SystemEmitterA)};
        emitters[0].simTarget = PlumeSimTarget::Gpu;
        emitters[0].simStages = Span<const PlumeSystemCompileSimStage>(entries, count);
        emitters[0].simStageLoops = loops;
        return system.Compile(env, emitters);
    }

    ScriptEnv& env;
    SystemEmitterDoc emitter;
    SystemDoc system;
    Array<PlumeSimulationStage> stages;
    usize count = 0;
    Guid outputs[StageInfoMaxStages];
    PlumeSystemCompileSimStage entries[StageInfoMaxStages];
    Span<const PlumeSimStageLoop> loops;
};

// code·subject인 메시지 수다.
usize StageInfoCount(const PlumeCompiledSystem& compiled, PlumeCompileMessageCode code,
                     StringView subject) noexcept {
    usize count = 0;
    for (const PlumeCompileMessage& message : compiled.messages) {
        count += message.code == code && message.subject.View() == subject ? 1 : 0;
    }

    return count;
}

// 결합 앞 단계 결과 정보 (가)의 code인가(그 오류가 있으면 kernel이 없어 GpuSimulationNotAvailable
// 경고도 없다 — 8.32.7절 PUD514). thread 수 (나)의 오류는 kernel 뒤라 경고가 있다.
bool StageInfoBeforeKernel(PlumeCompileMessageCode code) noexcept {
    return code == PlumeCompileMessageCode::ParticleStateAttributeMissing ||
           code == PlumeCompileMessageCode::ParticleStateIterationInvalid ||
           code == PlumeCompileMessageCode::InternalError;
}

// 성공 결과인가(메시지는 GpuSimulationNotAvailable 경고 하나 — PU10a2c부터 단계 메시지가 없다).
bool StageInfoSucceeded(const PlumeCompiledSystem& compiled) noexcept {
    return compiled.succeeded && compiled.messages.Size() == 1 &&
           SystemCount(compiled, PlumeCompileMessageCode::GpuSimulationNotAvailable) == 1;
}

// 단계 결과 정보 메시지(GpuSimulationNotAvailable 경고 말고)가 code·subject 하나뿐이고 role이
// ParticleSimulationStage인가(경고는 (나) 오류일 때만 하나).
bool StageInfoOnly(const PlumeCompiledSystem& compiled, PlumeCompileMessageCode code,
                   StringView subject) noexcept {
    usize others = 0;
    bool matched = false;
    for (const PlumeCompileMessage& message : compiled.messages) {
        if (message.code == PlumeCompileMessageCode::GpuSimulationNotAvailable) {
            continue;
        }

        ++others;
        matched = message.code == code && message.subject.View() == subject &&
                  message.role == PlumeScriptRole::ParticleSimulationStage;
    }

    const usize warnings = StageInfoBeforeKernel(code) ? 0 : 1;
    return !compiled.succeeded && others == 1 && matched &&
           SystemCount(compiled, PlumeCompileMessageCode::GpuSimulationNotAvailable) == warnings;
}

// 입자 layout에서 name의 변수 번호다.
uint16 StageInfoIndex(const PlumeCompiledSystem& compiled, StringView name) noexcept {
    auto found = compiled.emitters[0].particleLayout.FindVariable(name);
    Need(static_cast<bool>(found), "layout variable missing");
    return static_cast<uint16>(found.Value());
}

// 첫 단계 결과 정보의 dispatch 차원·thread 수가 맞고, 단계가 검사를 지났는가.
bool StageInfoThreads(const PlumeCompiledSystem& compiled, PlumeGpuDispatchType type, uint32 x,
                      uint32 y, uint32 z) noexcept {
    if (compiled.emitters[0].simStageInfos.Size() != 1) {
        return false;
    }

    const PlumeCompiledSimStageInfo& info = compiled.emitters[0].simStageInfos[0];
    return info.dispatchType == type && info.threadX == x && info.threadY == y &&
           info.threadZ == z && StageInfoSucceeded(compiled);
}

void StageInfoSetInt(PlumeParameterBindingWithValue& binding, int32 value) noexcept {
    Need(static_cast<bool>(PlumeSetBindingInt(binding, value)), "binding value failed");
}

void StageInfoSetText(String& text, StringView value) noexcept {
    Need(text.TryAssign(value).IsOk(), "text assign failed");
}

// thread 수 override 셋을 둔다.
void StageInfoOverride(PlumeSimulationStage& stage, int32 x, int32 y, int32 z) noexcept {
    stage.overrideGpuDispatchNumThreads = true;
    StageInfoSetInt(stage.overrideGpuDispatchNumThreadsX, x);
    StageInfoSetInt(stage.overrideGpuDispatchNumThreadsY, y);
    StageInfoSetInt(stage.overrideGpuDispatchNumThreadsZ, z);
}

} // namespace

TEST(PlumeCompiler_SimStageInfoWrites) {
    // 꺼진 단계는 스크립트·결과 정보가 없다. 통과 단계는 쓰지 않고, Mass 쓰기는 부분 쓰기(쓴 속성
    // Mass 번호), Mass·Age 쓰기는 번호 오름차순, 부분 쓰기 끔은 쓰되 부분 쓰기가 아니고, 남김 mask
    // 쓰기는 writesAlive라 부분 쓰기가 아니다. dispatch는 Particles 원천의 OneD 64·1·1이다.
    ScriptEnv env;
    StageInfoScene scene(env);
    scene.Add("Pass", StageInfoGraph::Pass);
    scene.Add("Off", StageInfoGraph::Mass).enabled = false;
    scene.Add("Mass", StageInfoGraph::Mass);
    scene.Add("Both", StageInfoGraph::MassAge);
    scene.Add("Whole", StageInfoGraph::Mass).disablePartialParticleUpdate = true;
    scene.Add("Kill", StageInfoGraph::Kill).executeBehavior =
        PlumeSimStageExecuteBehavior::OnSimulationReset;
    const PlumeCompiledSystem compiled = scene.Compile();
    const PlumeCompiledEmitter& slot = compiled.emitters[0];
    REQUIRE(slot.simStageScripts.Size() == 5);
    REQUIRE(slot.simStageInfos.Size() == 5);
    for (const PlumeCompiledScript& script : slot.simStageScripts) {
        CHECK(script.succeeded);
        CHECK(script.role == PlumeScriptRole::ParticleSimulationStage);
    }

    // 성공하고 메시지는 경고 하나다(PU10a2c). 묶음이 없으면 구간은 단계 0부터 끝까지 하나다.
    CHECK(StageInfoSucceeded(compiled));
    REQUIRE(slot.simStageLoops.Size() == 1);
    CHECK(slot.simStageLoops[0].numLoops == 1);
    CHECK(slot.simStageLoops[0].numLoopsBinding.IsEmpty());
    CHECK(slot.simStageLoops[0].start == 0);
    CHECK(slot.simStageLoops[0].end == 5);

    const uint16 mass = StageInfoIndex(compiled, "Particles.Mass");
    const uint16 age = StageInfoIndex(compiled, "Particles.Age");
    const PlumeCompiledSimStageInfo& pass = slot.simStageInfos[0];
    CHECK(pass.id == scene.stages[0].id);
    CHECK(pass.name.View() == "Pass");
    CHECK(pass.source == PlumeIterationSource::Particles);
    CHECK(pass.executeBehavior == PlumeSimStageExecuteBehavior::Always);
    CHECK(pass.dispatchType == PlumeGpuDispatchType::OneD);
    CHECK(pass.elementType == PlumeDirectDispatchElementType::NumThreads);
    CHECK(pass.threadX == StageInfoOneD);
    CHECK(pass.threadY == 1);
    CHECK(pass.threadZ == 1);
    CHECK(!pass.writesParticles);
    CHECK(!pass.writesAlive);
    CHECK(!pass.partialParticleUpdate);
    CHECK(pass.setAttributes.IsEmpty());
    CHECK(!pass.stateIteration);
    CHECK(pass.stateComponent == -1);
    // Particles 단계의 원소 수는 정규 꼴 1·빈 글, 반복 수는 기본 1, binding은 묶이지 않음.
    CHECK(pass.numIterations == 1);
    CHECK(pass.numIterationsBinding.IsEmpty());
    CHECK(pass.enabledBinding.IsEmpty());
    CHECK(pass.elementCountX == 1);
    CHECK(pass.elementCountY == 1);
    CHECK(pass.elementCountZ == 1);
    CHECK(pass.elementCountBindingX.IsEmpty());
    CHECK(pass.iterationPort.IsEmpty());

    const PlumeCompiledSimStageInfo& single = slot.simStageInfos[1];
    CHECK(single.name.View() == "Mass");
    CHECK(single.writesParticles);
    CHECK(single.partialParticleUpdate);
    REQUIRE(single.setAttributes.Size() == 1);
    CHECK(single.setAttributes[0] == mass);

    const PlumeCompiledSimStageInfo& both = slot.simStageInfos[2];
    CHECK(both.partialParticleUpdate);
    REQUIRE(both.setAttributes.Size() == 2);
    CHECK(both.setAttributes[0] == (mass < age ? mass : age));
    CHECK(both.setAttributes[1] == (mass < age ? age : mass));

    const PlumeCompiledSimStageInfo& whole = slot.simStageInfos[3];
    CHECK(whole.writesParticles);
    CHECK(!whole.partialParticleUpdate);
    CHECK(whole.setAttributes.IsEmpty());

    const PlumeCompiledSimStageInfo& kill = slot.simStageInfos[4];
    CHECK(kill.executeBehavior == PlumeSimStageExecuteBehavior::OnSimulationReset);
    CHECK(kill.writesAlive);
    CHECK(kill.writesParticles);
    CHECK(!kill.partialParticleUpdate);
    CHECK(kill.setAttributes.IsEmpty());
}

TEST(PlumeCompiler_SimStageKernel) {
    // 단계가 있는 GPU 이미터의 kernel(PU10a2b — 08.32.7절): 단계 함수가 단계 차례로 있고, 단계
    // thread 표(반복 번호를 고름)·단계 uniform slot 수가 단계 차례이며, 부분 쓰기 행 자리가 쓴
    // 속성의 layout 성분이고, 죽이는 단계는 압축과 버린 행 ID 지우기를 부른다.
    ScriptEnv env;
    StageInfoScene scene(env);
    scene.Add("Pass", StageInfoGraph::Pass);
    scene.Add("Mass", StageInfoGraph::Mass);
    scene.Add("Iteration", StageInfoGraph::Iteration);
    scene.Add("Kill", StageInfoGraph::Kill);
    const PlumeCompiledSystem compiled = scene.Compile();
    const PlumeCompiledEmitter& slot = compiled.emitters[0];
    CHECK(StageInfoSucceeded(compiled));
    CHECK(SystemCount(compiled, PlumeCompileMessageCode::InternalError) == 0);
    CHECK(SystemCount(compiled, PlumeCompileMessageCode::UnsupportedTarget) == 0);
    REQUIRE(slot.hasGpuKernel);
    REQUIRE(slot.simStageScripts.Size() == 4);
    REQUIRE(slot.gpuStageThreads.Size() == 4);
    REQUIRE(slot.gpuKernel.stageUniformSlots.Size() == 4);
    for (usize index = 0; index < 4; ++index) {
        CHECK(slot.gpuKernel.stageUniformSlots[index] ==
              slot.simStageScripts[index].ir.Uniforms().Size());
    }

    // 반복 번호 단계만 thread 값(StageIteration) 하나를 고른다.
    CHECK(slot.gpuStageThreads[0].IsEmpty());
    CHECK(slot.gpuStageThreads[1].IsEmpty());
    REQUIRE(slot.gpuStageThreads[2].Size() == 1);
    CHECK(slot.gpuStageThreads[2][0].value == PlumeGpuThreadValue::StageIteration);
    CHECK(slot.gpuStageThreads[3].IsEmpty());

    const PlumeDataSetLayout& layout = slot.particleLayout;
    const PlumeDataSetVariable mass = layout.Variable(StageInfoIndex(compiled, "Particles.Mass"));
    const PlumeDataSetVariable phase = layout.Variable(StageInfoIndex(compiled, "Particles.Phase"));
    StringBuilder<> massStore(TestAllocator());
    StringBuilder<> phaseStore(TestAllocator());
    REQUIRE(static_cast<bool>(massStore.TryAppendFormat(
        "        PlumeStoreFloat({}u, i, row.values[{}]);\n", mass.floatStart, mass.floatStart)));
    REQUIRE(static_cast<bool>(phaseStore.TryAppendFormat(
        "        PlumeStoreInt({}u, i, row.values[{}]);\n", phase.int32Start,
        layout.FloatComponentCount() + phase.int32Start)));
    const StringView source = slot.gpuKernel.source.View();
    CHECK(source.Contains("#define PLUME_STAGE_COUNT 4\n"));
    for (const StringView head : {"#if PLUME_SIMULATION_STAGE == 1\nvoid PlumeStage1(",
                                  "#if PLUME_SIMULATION_STAGE == 2\nvoid PlumeStage2(",
                                  "#if PLUME_SIMULATION_STAGE == 3\nvoid PlumeStage3(",
                                  "#if PLUME_SIMULATION_STAGE == 4\nvoid PlumeStage4("}) {
        CHECK(source.Contains(head));
    }

    CHECK(source.Contains(massStore.View()));
    CHECK(source.Contains(phaseStore.View()));
    CHECK(source.Contains(" = PlumeStageIterationIndex();\n"));
    CHECK(source.Contains("    PlumeClearDroppedId(i, count, row);\n"));
    // 죽이는 단계만 압축한다(단계 0은 압축 없음 — 남김 mask가 상수 참).
    CHECK(source.Contains("#elif PLUME_SIMULATION_STAGE == 4\n#define PLUME_NO_COMPACTION 0\n"));
    CHECK(source.Contains("#elif PLUME_SIMULATION_STAGE == 2\n#define PLUME_NO_COMPACTION 1\n"
                          "#define PLUME_PARTICLE_PARTIAL 1\n"));
}

TEST(PlumeCompiler_SimStageInfoDirectSetThreads) {
    // DirectSet 단계의 dispatch 차원과 thread 수(override 없으면 차원 기본, 있으면 값 — 8.32.4절
    // 7항·8.32.8절). 받지 못하는 수는 InvalidNodeProperties(subject 단계 이름)이고
    // UnsupportedFeature는 나지 않는다.
    ScriptEnv env;
    StageInfoScene scene(env);
    PlumeSimulationStage& grid = scene.Add("Grid", StageInfoGraph::Pass);
    const auto reset = [&]() noexcept {
        PlumeSimulationStage fresh(env.allocator);
        fresh.id = grid.id;
        fresh.name = grid.name;
        fresh.iterationSource = PlumeIterationSource::DirectSet;
        grid = Move(fresh);
    };
    reset();

    {
        const PlumeCompiledSystem compiled = scene.Compile();
        CHECK(StageInfoThreads(compiled, PlumeGpuDispatchType::OneD, StageInfoOneD, 1, 1));
        CHECK(compiled.emitters[0].simStageInfos[0].source == PlumeIterationSource::DirectSet);
    }

    {
        grid.directDispatchType = PlumeGpuDispatchType::TwoD;
        grid.directDispatchElementType = PlumeDirectDispatchElementType::NumGroups;
        const PlumeCompiledSystem compiled = scene.Compile();
        CHECK(StageInfoThreads(compiled, PlumeGpuDispatchType::TwoD, StageInfoTwoD, StageInfoTwoD,
                               1));
        CHECK(compiled.emitters[0].simStageInfos[0].elementType ==
              PlumeDirectDispatchElementType::NumGroups);
        reset();
    }

    {
        grid.directDispatchType = PlumeGpuDispatchType::ThreeD;
        const PlumeCompiledSystem compiled = scene.Compile();
        CHECK(StageInfoThreads(compiled, PlumeGpuDispatchType::ThreeD, StageInfoThreeD,
                               StageInfoThreeD, StageInfoThreeD));
        reset();
    }

    // 실행 조건·반복 수·원소 수 binding(8.32.9.2절): Emitter.는 이미터 고유 이름으로 풀고, 원소
    // 수는 차원이 쓰는 칸만 싣는다(2D의 Z는 값·binding이 있어도 1·빈 글).
    {
        grid.directDispatchType = PlumeGpuDispatchType::TwoD;
        StageInfoSetText(grid.enabledBinding.name, "Emitter.StageOn");
        StageInfoSetInt(grid.numIterations, 3);
        StageInfoSetText(grid.numIterations.binding.name, "User.Passes");
        StageInfoSetInt(grid.elementCountX, StageInfoGridX);
        StageInfoSetText(grid.elementCountX.binding.name, "Emitter.Width");
        StageInfoSetInt(grid.elementCountY, 8);
        StageInfoSetInt(grid.elementCountZ, 5);
        StageInfoSetText(grid.elementCountZ.binding.name, "User.Depth");
        const PlumeCompiledSystem compiled = scene.Compile();
        CHECK(StageInfoThreads(compiled, PlumeGpuDispatchType::TwoD, StageInfoTwoD, StageInfoTwoD,
                               1));
        const PlumeCompiledSimStageInfo& info = compiled.emitters[0].simStageInfos[0];
        CHECK(info.enabledBinding.View() == "A.StageOn");
        CHECK(info.numIterations == 3);
        CHECK(info.numIterationsBinding.View() == "User.Passes");
        CHECK(info.elementCountX == StageInfoGridX);
        CHECK(info.elementCountBindingX.View() == "A.Width");
        CHECK(info.elementCountY == 8);
        CHECK(info.elementCountBindingY.IsEmpty());
        CHECK(info.elementCountZ == 1);
        CHECK(info.elementCountBindingZ.IsEmpty());
        reset();
    }

    // 1D는 X만 싣는다.
    {
        StageInfoSetInt(grid.elementCountX, 0);
        StageInfoSetInt(grid.elementCountY, 7);
        const PlumeCompiledSystem compiled = scene.Compile();
        CHECK(StageInfoThreads(compiled, PlumeGpuDispatchType::OneD, StageInfoOneD, 1, 1));
        const PlumeCompiledSimStageInfo& info = compiled.emitters[0].simStageInfos[0];
        CHECK(info.elementCountX == 0);
        CHECK(info.elementCountY == 1);
        CHECK(info.elementCountZ == 1);
        reset();
    }

    // override 기본값(64·1·1)은 2D에서도 그 값이다.
    {
        grid.directDispatchType = PlumeGpuDispatchType::TwoD;
        grid.overrideGpuDispatchNumThreads = true;
        const PlumeCompiledSystem compiled = scene.Compile();
        CHECK(StageInfoThreads(compiled, PlumeGpuDispatchType::TwoD, StageInfoOneD, 1, 1));
        reset();
    }

    // 받는 값: 2D 16·16·1, 3D 8·8·16(곱 1024), 3D 1·1·64, 1D 1024.
    struct Accepted {
        PlumeGpuDispatchType type;
        int32 x;
        int32 y;
        int32 z;
    };
    for (const Accepted& entry : {Accepted{PlumeGpuDispatchType::TwoD, 16, 16, 1},
                                  Accepted{PlumeGpuDispatchType::ThreeD, 8, 8, 16},
                                  Accepted{PlumeGpuDispatchType::ThreeD, 1, 1, 64},
                                  Accepted{PlumeGpuDispatchType::OneD, 1024, 1, 1}}) {
        grid.directDispatchType = entry.type;
        StageInfoOverride(grid, entry.x, entry.y, entry.z);
        const PlumeCompiledSystem compiled = scene.Compile();
        CHECK(StageInfoThreads(compiled, entry.type, static_cast<uint32>(entry.x),
                               static_cast<uint32>(entry.y), static_cast<uint32>(entry.z)));
        reset();
    }

    // 받지 못하는 값: 2D Z 2, 1D Y 2, X 0, 음수, X 1025, 곱 2048, Z 65.
    for (const Accepted& entry : {Accepted{PlumeGpuDispatchType::TwoD, 8, 8, 2},
                                  Accepted{PlumeGpuDispatchType::OneD, 64, 2, 1},
                                  Accepted{PlumeGpuDispatchType::OneD, 0, 1, 1},
                                  Accepted{PlumeGpuDispatchType::TwoD, 8, -1, 1},
                                  Accepted{PlumeGpuDispatchType::OneD, 1025, 1, 1},
                                  Accepted{PlumeGpuDispatchType::TwoD, 32, 64, 1},
                                  Accepted{PlumeGpuDispatchType::ThreeD, 1, 1, 65}}) {
        grid.directDispatchType = entry.type;
        StageInfoOverride(grid, entry.x, entry.y, entry.z);
        const PlumeCompiledSystem compiled = scene.Compile();
        CHECK(StageInfoOnly(compiled, PlumeCompileMessageCode::InvalidNodeProperties, "Grid"));
        CHECK(compiled.emitters[0].simStageInfos.Size() == 1);
        reset();
    }

    // static binding: Emitter.GridX는 A.GridX(32)로 풀린다(이름 비교는 대소문자 무시).
    {
        grid.directDispatchType = PlumeGpuDispatchType::TwoD;
        StageInfoOverride(grid, 1, 2, 1);
        StageInfoSetText(grid.overrideGpuDispatchNumThreadsX.binding.name, "Emitter.GridX");
        const PlumeCompiledSystem compiled = scene.Compile();
        CHECK(StageInfoThreads(compiled, PlumeGpuDispatchType::TwoD,
                               static_cast<uint32>(StageInfoGridX), 2, 1));
        reset();
    }

    // static 변수가 없으면 StageStaticBindingNotFound(subject 풀린 이름 — 기본값으로 대신하지
    // 않음), int가 아니면 InvalidNodeProperties다.
    {
        StageInfoOverride(grid, 1, 1, 1);
        StageInfoSetText(grid.overrideGpuDispatchNumThreadsX.binding.name, "Emitter.Missing");
        const PlumeCompiledSystem compiled = scene.Compile();
        CHECK(StageInfoOnly(compiled, PlumeCompileMessageCode::StageStaticBindingNotFound,
                            "A.Missing"));
        reset();
    }

    {
        StageInfoOverride(grid, 1, 1, 1);
        StageInfoSetText(grid.overrideGpuDispatchNumThreadsY.binding.name, "Emitter.GridFlag");
        const PlumeCompiledSystem compiled = scene.Compile();
        CHECK(StageInfoOnly(compiled, PlumeCompileMessageCode::InvalidNodeProperties, "Grid"));
        reset();
    }

    // binding 꼴(입자 이름·타입 다름)은 요청 검사가 막는다(role SystemSpawn, 컴파일 전에 멈춤).
    for (const StringView type : {StringView("int"), StringView("float")}) {
        StageInfoOverride(grid, 1, 1, 1);
        StageInfoSetText(grid.overrideGpuDispatchNumThreadsZ.binding.type, type);
        if (type == "int") {
            StageInfoSetText(grid.overrideGpuDispatchNumThreadsZ.binding.name, "Particles.Threads");
        }

        const PlumeCompiledSystem compiled = scene.Compile();
        CHECK(!compiled.succeeded);
        CHECK(SystemOnly(compiled, PlumeCompileMessageCode::InvalidNodeProperties, "Grid"));
        CHECK(compiled.messages[0].role == PlumeScriptRole::SystemSpawn);
        CHECK(compiled.emitters[0].simStageScripts.IsEmpty());
        reset();
    }

    // Particles 단계는 override를 보지 않는다(받지 못하는 값·잘못된 binding이어도 OneD 64·1·1).
    {
        grid.iterationSource = PlumeIterationSource::Particles;
        StageInfoOverride(grid, 2000, 3, 3);
        StageInfoSetText(grid.overrideGpuDispatchNumThreadsX.binding.name, "Particles.Threads");
        const PlumeCompiledSystem compiled = scene.Compile();
        CHECK(StageInfoThreads(compiled, PlumeGpuDispatchType::OneD, StageInfoOneD, 1, 1));
        reset();
    }
}

TEST(PlumeCompiler_SimStageInfoState) {
    // 상태 반복 단계: int 입자 속성의 int32 열과 범위를 담는다. 쓰지 않거나 부분 쓰기인 단계는
    // 받고, 부분 쓰기 끔·남김 mask 쓰기는 ParticleStateIterationInvalid(subject 단계 이름)다.
    ScriptEnv env;
    StageInfoScene scene(env);
    const auto state = [&](PlumeSimulationStage& stage, StringView root) noexcept {
        stage.particleIterationStateEnabled = true;
        StageInfoSetText(stage.particleIterationStateBinding.rootName, root);
        stage.particleIterationStateRange = IntVec2(StageInfoStateMin, StageInfoStateMax);
    };
    state(scene.Add("Read", StageInfoGraph::Pass), "Phase");
    state(scene.Add("Partial", StageInfoGraph::Mass), "Phase");
    PlumeSimulationStage& whole = scene.Add("Whole", StageInfoGraph::Mass);
    state(whole, "Phase");
    whole.disablePartialParticleUpdate = true;
    state(scene.Add("Kill", StageInfoGraph::Kill), "Phase");
    {
        const PlumeCompiledSystem compiled = scene.Compile();
        const PlumeCompiledEmitter& slot = compiled.emitters[0];
        REQUIRE(slot.simStageInfos.Size() == 4);
        const auto phase = slot.particleLayout.FindVariable("Particles.Phase");
        REQUIRE(static_cast<bool>(phase));
        const int32 column =
            static_cast<int32>(slot.particleLayout.Variable(phase.Value()).int32Start);
        for (const PlumeCompiledSimStageInfo& info : slot.simStageInfos) {
            CHECK(info.stateIteration);
            CHECK(info.stateComponent == column);
            CHECK(info.stateMin == StageInfoStateMin);
            CHECK(info.stateMax == StageInfoStateMax);
        }

        CHECK(SystemCount(compiled, PlumeCompileMessageCode::UnsupportedFeature) == 0);
        CHECK(StageInfoCount(compiled, PlumeCompileMessageCode::ParticleStateIterationInvalid,
                             "Whole") == 1);
        CHECK(StageInfoCount(compiled, PlumeCompileMessageCode::ParticleStateIterationInvalid,
                             "Kill") == 1);
        // (가) 오류라 kernel·경고가 없다(지난 단계는 메시지가 없다 — PU10a2c).
        CHECK(SystemCount(compiled, PlumeCompileMessageCode::GpuSimulationNotAvailable) == 0);
        CHECK(!compiled.emitters[0].hasGpuKernel);
        CHECK(compiled.messages.Size() == 2);
    }

    // 다듬기가 켜져도 상태 속성은 남는다(Phase를 읽는 스크립트가 없어도 — 단계 kernel이 읽는다).
    scene.system.trim = true;
    {
        const PlumeCompiledSystem compiled = scene.Compile();
        CHECK(compiled.emitters[0].particleLayout.FindVariable("Particles.Phase").IsOk());
        CHECK(SystemCount(compiled, PlumeCompileMessageCode::ParticleStateAttributeMissing) == 0);
        CHECK(compiled.emitters[0].simStageInfos.Size() == 4);
    }
}

TEST(PlumeCompiler_SimStageInfoStateAttribute) {
    // 상태 속성이 layout에 없거나(StateIndex 기본 이름) float면
    // ParticleStateAttributeMissing(subject 푼 속성 이름)이다.
    ScriptEnv env;
    for (const StringView root : {StringView("StateIndex"), StringView("Mass")}) {
        StageInfoScene scene(env);
        PlumeSimulationStage& stage = scene.Add("Read", StageInfoGraph::Pass);
        stage.particleIterationStateEnabled = true;
        if (root != "StateIndex") {
            StageInfoSetText(stage.particleIterationStateBinding.rootName, root);
        }

        const PlumeCompiledSystem compiled = scene.Compile();
        CHECK(StageInfoOnly(compiled, PlumeCompileMessageCode::ParticleStateAttributeMissing,
                            root == "Mass" ? StringView("Particles.Mass")
                                           : StringView("Particles.StateIndex")));
    }
}

TEST(PlumeCompiler_SimStageInfoScriptErrors) {
    // DirectSet 단계가 입자 속성을 쓰면 단계 스크립트 오류(UnsupportedFeature, subject 속성 이름,
    // role ParticleSimulationStage)이고, 스크립트가 실패한 이미터는 단계 결과 정보와 GPU kernel이
    // 없다.
    ScriptEnv env;
    StageInfoScene scene(env);
    scene.Add("Grid", StageInfoGraph::Mass).iterationSource = PlumeIterationSource::DirectSet;
    const PlumeCompiledSystem compiled = scene.Compile();
    CHECK(!compiled.succeeded);
    CHECK(StageInfoCount(compiled, PlumeCompileMessageCode::UnsupportedFeature, "Particles.Mass") ==
          1);
    CHECK(SystemCount(compiled, PlumeCompileMessageCode::GpuSimulationNotAvailable) == 0);
    for (const PlumeCompileMessage& message : compiled.messages) {
        CHECK(message.role == PlumeScriptRole::ParticleSimulationStage);
        CHECK(message.subject.View() != "Grid");
    }

    REQUIRE(compiled.emitters[0].simStageScripts.Size() == 1);
    CHECK(!compiled.emitters[0].simStageScripts[0].succeeded);
    CHECK(compiled.emitters[0].simStageInfos.IsEmpty());
    CHECK(!compiled.emitters[0].hasGpuKernel);
}

namespace {

constexpr StringView StageFormatCorrupt =
    "Compiled Plume system data is corrupt in {Section}: {Cause}";
constexpr StringView StageFormatNotWritten = "Plume compiled system was not written: {Cause}";
constexpr usize StageFormatMaxStages = 8;
constexpr usize StageFormatMaxLoops = 8;
constexpr usize StageFormatTextAlignment = 4;
constexpr usize StageFormatCodeAlignment = 8;
constexpr uint32 StageFormatTooManyStages = 101;
// GpuKernels kernel 머리 길이다(이미터·성분 셋·표지·slot 둘 — 8.27.3절, 구역 kernel 수 뒤).
constexpr usize StageFormatKernelHead = 20;
// 포트 칸 byte다(쪽·예약·slot·base·words·예약 — 8.28.6절).
constexpr usize StageFormatPortEntry = 10;
constexpr usize StageFormatThreadEntry = 4;
constexpr int32 StageFormatLoops = 3;
constexpr int32 StageFormatPasses = 3;
constexpr int32 StageFormatGridY = 8;

uint32 StageFormatGetU32(const Array<uint8>& bytes, usize at) noexcept {
    Need(at + 4 <= bytes.Size(), "stage format offset is out of range");
    uint32 value = 0;
    for (usize index = 0; index < 4; ++index) {
        value |= static_cast<uint32>(bytes[at + index]) << (index * 8);
    }

    return value;
}

void StageFormatPutU32(Array<uint8>& bytes, usize at, uint32 value) noexcept {
    Need(at + 4 <= bytes.Size(), "stage format offset is out of range");
    for (usize index = 0; index < 4; ++index) {
        bytes[at + index] = static_cast<uint8>(value >> (index * 8));
    }
}

Array<uint8> StageFormatCopy(const Array<uint8>& bytes) noexcept {
    Array<uint8> copy(TestAllocator());
    Need(static_cast<bool>(copy.TryAppend(bytes.View())), "stage format copy failed");
    return copy;
}

// 단계 하나의 칸 자리다(GpuKernels 구역 안 — 8.32.9.3절 차례).
struct StageFormatStageAt {
    usize id = 0;
    usize name = 0;
    usize source = 0;
    usize flags = 0;
    usize threadX = 0;
    usize enabled = 0;
    usize iterations = 0;
    usize iterationsBinding = 0;
    usize elementX = 0;
    usize elementZ = 0;
    usize port = 0;
    usize state = 0;
    usize uniformSlots = 0;
    usize threads = 0;
    usize attributes = 0;
    usize end = 0;
};

// kernel 하나인 GpuKernels 구역의 단계·묶음 구역 칸 자리다.
struct StageFormatAt {
    usize stageCount = 0;
    usize stages = 0;
    StageFormatStageAt stage[StageFormatMaxStages];
    usize loopCount = 0;
    usize loops = 0;
    usize loopNum[StageFormatMaxLoops] = {};
    usize loopBinding[StageFormatMaxLoops] = {};
    usize loopStart[StageFormatMaxLoops] = {};
    usize text = 0;
};

// 구역 byte를 걷는다(글은 uint32 길이 + byte, 구역 처음부터 4 byte 정렬).
struct StageFormatWalk {
    explicit StageFormatWalk(const Array<uint8>& bytesIn) noexcept : bytes(bytesIn) {
    }

    uint32 U32() noexcept {
        const uint32 value = StageFormatGetU32(bytes, at);
        at += 4;
        return value;
    }

    usize Text() noexcept {
        const usize start = at;
        at += U32();
        at += (StageFormatTextAlignment - at % StageFormatTextAlignment) % StageFormatTextAlignment;
        return start;
    }

    const Array<uint8>& bytes;
    usize at = 0;
};

StageFormatAt StageFormatLocate(const Array<uint8>& section) noexcept {
    StageFormatAt out;
    StageFormatWalk walk(section);
    Need(walk.U32() == 1, "stage format test expects one kernel");
    walk.at += StageFormatKernelHead;
    walk.at += walk.U32() * StageFormatThreadEntry;
    walk.at += walk.U32() * StageFormatThreadEntry;
    walk.U32();
    walk.at += walk.U32() * StageFormatPortEntry;
    out.stageCount = walk.at;
    out.stages = walk.U32();
    Need(out.stages <= StageFormatMaxStages, "stage format test has too many stages");
    for (usize index = 0; index < out.stages; ++index) {
        StageFormatStageAt& stage = out.stage[index];
        stage.id = walk.at;
        walk.at += 16;
        stage.name = walk.Text();
        stage.source = walk.at;
        stage.flags = walk.at + 4;
        walk.at += 8;
        stage.threadX = walk.at;
        walk.at += 12;
        stage.enabled = walk.Text();
        stage.iterations = walk.at;
        walk.at += 4;
        stage.iterationsBinding = walk.Text();
        stage.elementX = walk.at;
        walk.at += 4;
        walk.Text();
        walk.at += 4;
        walk.Text();
        stage.elementZ = walk.at;
        walk.at += 4;
        walk.Text();
        stage.port = walk.Text();
        stage.state = walk.at;
        walk.at += 12;
        stage.uniformSlots = walk.at;
        walk.at += 4;
        stage.threads = walk.at;
        walk.at += walk.U32() * StageFormatThreadEntry;
        stage.attributes = walk.at;
        const uint32 attributes = walk.U32();
        walk.at += (attributes + attributes % 2) * sizeof(uint16);
        stage.end = walk.at;
    }

    out.loopCount = walk.at;
    out.loops = walk.U32();
    Need(out.loops <= StageFormatMaxLoops, "stage format test has too many loops");
    for (usize index = 0; index < out.loops; ++index) {
        out.loopNum[index] = walk.at;
        walk.at += 4;
        out.loopBinding[index] = walk.Text();
        out.loopStart[index] = walk.at;
        walk.at += 8;
    }

    out.text = walk.at;
    return out;
}

// EmitterScripts 구역(이미터 하나)의 단계 스크립트 수 칸 자리다(머리 id·이름·표지·스크립트 수,
// 스크립트마다 역할·길이·byte·8 정렬 — 08.32.9.1절).
usize StageFormatStageScriptsAt(const Array<uint8>& section) noexcept {
    StageFormatWalk walk(section);
    Need(walk.U32() == 1, "stage format test expects one emitter");
    walk.at += 16;
    walk.Text();
    walk.U32();
    const uint32 scripts = walk.U32();
    for (uint32 index = 0; index < scripts; ++index) {
        walk.U32();
        walk.at += walk.U32();
        walk.at += (StageFormatCodeAlignment - walk.at % StageFormatCodeAlignment) %
                   StageFormatCodeAlignment;
    }

    return walk.at;
}

// section의 at 자리 글을 text로 바꾼 구역이다(뒤 칸은 정렬이 같아 그대로 잇는다).
Array<uint8> StageFormatReplaceText(const Array<uint8>& section, usize at,
                                    StringView text) noexcept {
    StageFormatWalk walk(section);
    walk.at = at;
    walk.Text();
    Array<uint8> out(TestAllocator());
    Need(static_cast<bool>(out.TryAppend(section.View().Left(at))), "stage format splice failed");
    Need(static_cast<bool>(out.TryResize(at + 4)), "stage format splice failed");
    StageFormatPutU32(out, at, static_cast<uint32>(text.ByteCount()));
    Need(static_cast<bool>(out.TryAppend(
             Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount()))),
         "stage format splice failed");
    while (out.Size() % StageFormatTextAlignment != 0) {
        Need(out.TryPushBack(uint8{0}).IsOk(), "stage format splice failed");
    }

    Need(static_cast<bool>(out.TryAppend(section.View().RightChop(walk.at))),
         "stage format splice failed");
    return out;
}

// section의 [at, at + count) byte를 뺀 구역이다.
Array<uint8> StageFormatCut(const Array<uint8>& section, usize at, usize count) noexcept {
    Array<uint8> out(TestAllocator());
    Need(static_cast<bool>(out.TryAppend(section.View().Left(at))) &&
             static_cast<bool>(out.TryAppend(section.View().RightChop(at + count))),
         "stage format cut failed");
    return out;
}

Array<uint8> StageFormatSection(const Array<uint8>& valid, PlumeCompiledSection kind) noexcept {
    PlumeCompiledSections sections;
    Need(static_cast<bool>(ReadPlumeCompiledSystem(valid.View(), sections)),
         "stage format bytes did not frame");
    Array<uint8> section(TestAllocator());
    Need(static_cast<bool>(section.TryAppend(sections.Get(kind))), "stage format copy failed");
    return section;
}

// valid의 kind 구역을 section으로 바꾼 형식 byte다(빈 배열이면 구역이 없다).
Array<uint8> StageFormatRebuild(const Array<uint8>& valid, PlumeCompiledSection kind,
                                const Array<uint8>& section) noexcept {
    PlumeCompiledSections sections;
    Need(static_cast<bool>(ReadPlumeCompiledSystem(valid.View(), sections)),
         "stage format bytes did not frame");
    PlumeCompiledSectionView views[PlumeCompiledSectionCount];
    usize count = 0;
    for (uint32 value = 1; value <= PlumeCompiledSectionCount; ++value) {
        const auto sectionKind = static_cast<PlumeCompiledSection>(value);
        const Span<const uint8> bytes =
            sectionKind == kind ? section.View() : sections.Get(sectionKind);
        if (!bytes.IsEmpty()) {
            views[count++] = PlumeCompiledSectionView{sectionKind, bytes};
        }
    }

    Array<uint8> bytes(TestAllocator());
    Need(static_cast<bool>(
             WritePlumeCompiledSystem(Span<const PlumeCompiledSectionView>(views, count), bytes)),
         "stage format bytes were not framed");
    return bytes;
}

// kind 구역을 section으로 바꾼 byte가 name 구역의 cause로 거절되고 out이 그대로인가.
bool StageFormatRejects(const Array<uint8>& valid, PlumeCompiledSection kind,
                        const Array<uint8>& section, StringView name, StringView cause) noexcept {
    const Array<uint8> bytes = StageFormatRebuild(valid, kind, section);
    PlumeCompiledSystemData data;
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    auto read = ReadPlumeCompiledSystemData(bytes.View(), data);
    String expected(TestAllocator());
    Need(expected.TryAppend("Section=") && expected.TryAppend(name) &&
             expected.TryAppend(";Cause=") && expected.TryAppend(cause) && expected.TryAppend(";"),
         "stage format text failed");
    return !read && read.Error() == ErrorCode::CorruptData && data.emitters.IsEmpty() &&
           logs.CountWith(LogLevel::Error, StageFormatCorrupt, expected.View()) == 1;
}

bool StageFormatKernelRejects(const Array<uint8>& valid, const Array<uint8>& section,
                              StringView cause) noexcept {
    return StageFormatRejects(valid, PlumeCompiledSection::GpuKernels, section, "GpuKernels",
                              cause);
}

// 단계 다섯(Read 상태 반복, Mass 부분 쓰기, Iteration 반복 번호, Kill 죽임, Grid DirectSet 2D와
// binding)과 Mass–Iteration 묶음(수 3, binding User.Loops)인 GPU 이미터다.
struct StageFormatScene {
    explicit StageFormatScene(ScriptEnv& env) noexcept : scene(env), loop() {
        PlumeSimulationStage& read = scene.Add("Read", StageInfoGraph::Pass);
        read.particleIterationStateEnabled = true;
        StageInfoSetText(read.particleIterationStateBinding.rootName, "Phase");
        read.particleIterationStateRange = IntVec2(StageInfoStateMin, StageInfoStateMax);
        scene.Add("Mass", StageInfoGraph::Mass);
        scene.Add("Iteration", StageInfoGraph::Iteration);
        scene.Add("Kill", StageInfoGraph::Kill);
        PlumeSimulationStage& grid = scene.Add("Grid", StageInfoGraph::Pass);
        grid.iterationSource = PlumeIterationSource::DirectSet;
        grid.directDispatchType = PlumeGpuDispatchType::TwoD;
        StageInfoSetText(grid.enabledBinding.name, "Emitter.StageOn");
        StageInfoSetInt(grid.numIterations, StageFormatPasses);
        StageInfoSetText(grid.numIterations.binding.name, "User.Passes");
        StageInfoSetInt(grid.elementCountX, StageInfoGridX);
        StageInfoSetText(grid.elementCountX.binding.name, "Emitter.Width");
        StageInfoSetInt(grid.elementCountY, StageFormatGridY);
        loop.stageNameStart = env.Intern("Mass");
        loop.stageNameEnd = env.Intern("Iteration");
        loop.numLoops = StageFormatLoops;
        loop.numLoopsBinding = env.Intern("User.Loops");
        scene.loops = Span<const PlumeSimStageLoop>(&loop, 1);
    }

    StageInfoScene scene;
    PlumeSimStageLoop loop;
};

// 읽은 단계가 쓴 결과 정보·thread 표·uniform slot 수와 같은가.
bool StageFormatSameStage(const PlumeCompiledSimStageData& read,
                          const PlumeCompiledSimStageInfo& info,
                          Span<const PlumeGpuThreadUniform> threads, uint32 uniformSlots) noexcept {
    bool same =
        read.id == info.id && read.name.View() == info.name.View() && read.source == info.source &&
        read.executeBehavior == info.executeBehavior && read.dispatchType == info.dispatchType &&
        read.elementType == info.elementType && read.threadX == info.threadX &&
        read.threadY == info.threadY && read.threadZ == info.threadZ &&
        read.writesParticles == info.writesParticles &&
        read.partialParticleUpdate == info.partialParticleUpdate &&
        read.writesAlive == info.writesAlive && read.stateIteration == info.stateIteration &&
        read.stateComponent == info.stateComponent && read.stateMin == info.stateMin &&
        read.stateMax == info.stateMax &&
        read.enabledBinding.View() == info.enabledBinding.View() &&
        read.numIterations == info.numIterations &&
        read.numIterationsBinding.View() == info.numIterationsBinding.View() &&
        read.elementCountX == info.elementCountX && read.elementCountY == info.elementCountY &&
        read.elementCountZ == info.elementCountZ &&
        read.elementCountBindingX.View() == info.elementCountBindingX.View() &&
        read.elementCountBindingY.View() == info.elementCountBindingY.View() &&
        read.elementCountBindingZ.View() == info.elementCountBindingZ.View() &&
        read.iterationPort.View() == info.iterationPort.View() &&
        read.uniformSlots == uniformSlots && read.threadUniforms.Size() == threads.Size() &&
        read.setAttributes.Size() == info.setAttributes.Size();
    for (usize index = 0; same && index < threads.Size(); ++index) {
        same = read.threadUniforms[index].slot == threads[index].slot &&
               read.threadUniforms[index].value == threads[index].value;
    }

    for (usize index = 0; same && index < info.setAttributes.Size(); ++index) {
        same = read.setAttributes[index] == info.setAttributes[index];
    }

    return same;
}

} // namespace

TEST(PlumeCompiler_SimStageFormatRoundTrip) {
    // 단계가 있는 GPU 이미터의 형식 왕복(08.32.9절): 단계 스크립트(role·차례 — 스크립트 차례는
    // 처리기 뒤), 단계 값 모든 칸, thread 표, 부분 쓰기 변수(홀수 개 여백), 묶음 구간.
    ScriptEnv env;
    StageFormatScene format(env);
    const PlumeCompiledSystem compiled = format.scene.Compile();
    REQUIRE(StageInfoSucceeded(compiled));
    const PlumeCompiledEmitter& written = compiled.emitters[0];
    REQUIRE(written.simStageInfos.Size() == 5);
    REQUIRE(written.simStageLoops.Size() == 3);
    CHECK(written.simStageLoops[1].numLoops == StageFormatLoops);
    CHECK(written.simStageLoops[1].numLoopsBinding.View() == "User.Loops");
    CHECK(written.simStageLoops[1].start == 2);
    CHECK(written.simStageLoops[1].end == 3);
    Array<uint8> bytes(TestAllocator());
    REQUIRE(static_cast<bool>(WritePlumeCompiledSystemData(compiled, bytes)));
    PlumeCompiledSystemData data;
    REQUIRE(static_cast<bool>(ReadPlumeCompiledSystemData(bytes.View(), data)));
    const PlumeCompiledEmitterData& read = data.emitters[0];
    REQUIRE(read.hasGpuKernel);
    REQUIRE(read.simStageScripts.Size() == 5);
    for (usize index = 0; index < read.simStageScripts.Size(); ++index) {
        CHECK(read.simStageScripts[index].role == PlumeScriptRole::ParticleSimulationStage);
        CHECK(read.simStageScripts[index].stats.uniformCount ==
              written.simStageScripts[index].vm.uniformCount);
        // 스크립트 차례: 시스템 둘, 입자 생성·갱신 뒤 단계.
        CHECK(PlumeCompiledScriptAt(data, static_cast<int32>(4 + index)) ==
              &read.simStageScripts[index]);
    }

    CHECK(PlumeCompiledScriptAt(data, 9) == nullptr);
    const PlumeCompiledGpuKernelData& kernel = read.gpuKernel;
    REQUIRE(kernel.stages.Size() == 5);
    for (usize index = 0; index < kernel.stages.Size(); ++index) {
        CHECK(StageFormatSameStage(kernel.stages[index], written.simStageInfos[index],
                                   written.gpuStageThreads[index].View(),
                                   written.gpuKernel.stageUniformSlots[index]));
    }

    CHECK(kernel.stages[0].stateIteration);
    CHECK(kernel.stages[1].setAttributes.Size() == 1);
    REQUIRE(kernel.stages[2].threadUniforms.Size() == 1);
    CHECK(kernel.stages[2].threadUniforms[0].value == PlumeGpuThreadValue::StageIteration);
    CHECK(kernel.stages[3].writesAlive);
    CHECK(kernel.stages[4].enabledBinding.View() == "A.StageOn");
    CHECK(kernel.stages[4].elementCountBindingX.View() == "A.Width");
    CHECK(kernel.stages[4].elementCountZ == 1);
    REQUIRE(kernel.loops.Size() == 3);
    for (usize index = 0; index < kernel.loops.Size(); ++index) {
        CHECK(kernel.loops[index].numLoops == written.simStageLoops[index].numLoops);
        CHECK(kernel.loops[index].numLoopsBinding.View() ==
              written.simStageLoops[index].numLoopsBinding.View());
        CHECK(kernel.loops[index].start == written.simStageLoops[index].start);
        CHECK(kernel.loops[index].end == written.simStageLoops[index].end);
    }
}

TEST(PlumeCompiler_SimStageFormatRejects) {
    // 단계·묶음 구역의 손상 byte는 CorruptData와 이유 로그이고 out은 그대로다(8.32.9.4절).
    ScriptEnv env;
    StageFormatScene format(env);
    const PlumeCompiledSystem compiled = format.scene.Compile();
    REQUIRE(StageInfoSucceeded(compiled));
    Array<uint8> valid(TestAllocator());
    REQUIRE(static_cast<bool>(WritePlumeCompiledSystemData(compiled, valid)));
    const Array<uint8> base = StageFormatSection(valid, PlumeCompiledSection::GpuKernels);
    const StageFormatAt at = StageFormatLocate(base);
    REQUIRE(at.stages == 5);
    REQUIRE(at.loops == 3);
    const StageFormatStageAt& read = at.stage[0];
    const StageFormatStageAt& mass = at.stage[1];
    const StageFormatStageAt& iteration = at.stage[2];
    const StageFormatStageAt& kill = at.stage[3];
    const StageFormatStageAt& grid = at.stage[4];
    // 걷기 틀이 맞는가(원문 길이가 구역 끝까지).
    REQUIRE(at.text + 4 + StageFormatGetU32(base, at.text) <= base.Size());

    struct ByteEdit {
        usize at;
        uint8 value;
        StringView cause;
    };

    constexpr StringView Unknown = "a simulation stage value is unknown";
    constexpr StringView Contradict = "simulation stage write flags contradict each other";
    constexpr StringView Dispatch = "a simulation stage dispatch is not valid";
    const ByteEdit bytes[] = {
        {read.source, 1, Unknown},     // DataPort(판 14는 싣지 않음)
        {read.source, 3, Unknown},     // 원천 밖
        {read.source + 1, 3, Unknown}, // 실행 조건 밖
        {grid.source + 2, 4, Unknown}, // 차원 밖
        {grid.source + 3, 3, Unknown}, // 원소 뜻 밖
        {read.flags, 1u << 4, "simulation stage flags have unknown bits"},
        {read.flags + 1, 1, "a reserved field is not zero"},
        {read.flags + 2, 1, "a reserved field is not zero"},
        {read.flags, 1u << 3 | 1u << 1, Contradict},           // partial인데 쓰지 않음
        {kill.flags, 1u << 2, Contradict},                     // 죽이는데 쓰지 않음
        {mass.flags, 1u << 0 | 1u << 1 | 1u << 2, Contradict}, // partial + 죽임
        {grid.flags, 1u << 0, Contradict},                     // DirectSet 쓰기
        {grid.flags, 1u << 3, Contradict},                     // DirectSet 상태 반복
        {read.flags, 1u << 3 | 1u << 0, Contradict},           // 상태 반복 + partial 아닌 쓰기
        {grid.source + 2, 3, Dispatch},                        // DirectSet Custom
        // 반복 번호 칸의 값을 실행 수로(같은 slot이 단계 값으로 골라져야 한다).
        {iteration.threads + 6, static_cast<uint8>(PlumeGpuThreadValue::ExecutionCount),
         "a GPU thread uniform table misses a thread value"},
        {iteration.threads + 7, 1, "a reserved field is not zero"},
    };
    for (const ByteEdit& edit : bytes) {
        Array<uint8> section = StageFormatCopy(base);
        section[edit.at] = edit.value;
        CHECK(StageFormatKernelRejects(valid, section, edit.cause));
    }

    struct WordEdit {
        usize at;
        uint32 value;
        StringView cause;
    };

    constexpr StringView Count = "a simulation stage count is out of range";
    constexpr StringView Unused = "an unused simulation stage element count is set";
    constexpr StringView State = "a simulation stage state iteration is not valid";
    constexpr StringView Loop = "a simulation stage loop range is not valid";
    const WordEdit words[] = {
        {at.stageCount, 6, "GPU kernel stages do not match the simulation stage scripts"},
        {read.threadX, 32, Dispatch},      // Particles는 64·1·1
        {grid.threadX, 0, Dispatch},       // 0
        {grid.threadX, 2048, Dispatch},    // X > 1024
        {grid.threadX + 8, 2, Dispatch},   // 2D의 Z
        {grid.threadX + 4, 200, Dispatch}, // 곱 > 1024
        {read.iterations, static_cast<uint32>(-1), Count},
        {read.iterations, 32768, Count},
        {grid.elementX, static_cast<uint32>(-1), Count},
        {grid.elementZ, 5, Unused}, // 2D의 Z
        {read.elementX, 0, Unused}, // Particles 단계의 X
        {read.state, 99, State},    // int 하나 변수의 성분이 아님
        {mass.state, 0, State},     // 상태 반복이 아닌데 성분
        {read.uniformSlots, 99, "simulation stage uniform slots do not match the stage script"},
        {mass.attributes + 4, 999,
         "simulation stage partial write variables are out of range or "
         "out of order"},
        {mass.attributes + 4, 1u << 16, "a reserved field is not zero"}, // 여백
        {at.loopCount, 0, "a GPU kernel loop range count is not valid"},
        {at.loopCount, 7, "a GPU kernel loop range count is not valid"},
        {at.loopNum[0], 2, "the spawn and update stage is in a loop"},
        {at.loopNum[1], static_cast<uint32>(-1), Loop},
        {at.loopStart[1], 3, Loop}, // 빈틈
        {at.loopStart[2] + 4, 4, "simulation stage loop ranges do not reach the last stage"},
    };
    for (const WordEdit& edit : words) {
        Array<uint8> section = StageFormatCopy(base);
        StageFormatPutU32(section, edit.at, edit.value);
        CHECK(StageFormatKernelRejects(valid, section, edit.cause));
    }

    // 빈 id·겹친 id.
    {
        Array<uint8> section = StageFormatCopy(base);
        for (usize index = 0; index < 16; ++index) {
            section[read.id + index] = 0;
        }

        CHECK(StageFormatKernelRejects(valid, section, "a simulation stage id is empty"));
        for (usize index = 0; index < 16; ++index) {
            section[mass.id + index] = base[read.id + index];
            section[read.id + index] = base[read.id + index];
        }

        CHECK(StageFormatKernelRejects(valid, section, "a simulation stage id appears twice"));
    }

    // 글 칸: 단계 0 이름, 풀리지 않은 binding 이름, 반복 포트 이름.
    constexpr StringView Unresolved = "a binding name is not resolved";
    CHECK(StageFormatKernelRejects(valid,
                                   StageFormatReplaceText(base, read.name, "particlespawnupdate"),
                                   "a simulation stage uses the spawn and update stage name"));
    CHECK(StageFormatKernelRejects(
        valid, StageFormatReplaceText(base, grid.iterationsBinding, "Emitter.Passes"), Unresolved));
    CHECK(StageFormatKernelRejects(
        valid, StageFormatReplaceText(base, grid.enabled, "Particles.On"), Unresolved));
    CHECK(StageFormatKernelRejects(
        valid, StageFormatReplaceText(base, at.loopBinding[1], "particles.Loops"), Unresolved));
    CHECK(StageFormatKernelRejects(valid, StageFormatReplaceText(base, read.port, "User.Grid"),
                                   "a simulation stage names an iteration port"));

    // 부분 쓰기 변수를 비우면(수 0, 변수·여백 byte 지움) 표지와 어긋난다.
    {
        Array<uint8> section = StageFormatCut(base, mass.attributes + 4, 4);
        StageFormatPutU32(section, mass.attributes, 0);
        CHECK(StageFormatKernelRejects(
            valid, section, "simulation stage partial write variables do not match its flags"));
    }

    // 반복 번호 단계의 thread 칸을 빼면 고른 칸이 빠진다.
    {
        Array<uint8> section = StageFormatCut(base, iteration.threads + 4, StageFormatThreadEntry);
        StageFormatPutU32(section, iteration.threads, 0);
        CHECK(StageFormatKernelRejects(valid, section,
                                       "a GPU thread uniform table misses a thread value"));
    }

    // EmitterScripts의 단계 스크립트: 수 상한(UE SimulationStageBodyMax 100)과 role.
    {
        const Array<uint8> scripts =
            StageFormatSection(valid, PlumeCompiledSection::EmitterScripts);
        const usize stageCount = StageFormatStageScriptsAt(scripts);
        REQUIRE(StageFormatGetU32(scripts, stageCount) == 5);
        REQUIRE(StageFormatGetU32(scripts, stageCount + 4) ==
                static_cast<uint32>(PlumeScriptRole::ParticleSimulationStage));
        Array<uint8> section = StageFormatCopy(scripts);
        StageFormatPutU32(section, stageCount, StageFormatTooManyStages);
        CHECK(StageFormatRejects(valid, PlumeCompiledSection::EmitterScripts, section,
                                 "EmitterScripts", "an emitter has too many simulation stages"));
        section = StageFormatCopy(scripts);
        StageFormatPutU32(section, stageCount + 4,
                          static_cast<uint32>(PlumeScriptRole::ParticleEvent));
        CHECK(StageFormatRejects(valid, PlumeCompiledSection::EmitterScripts, section,
                                 "EmitterScripts", "script roles are out of order"));
    }

    // GpuKernels 구역이 없으면 단계 스크립트가 kernel 없는 이미터에 남는다(CPU 이미터의 단계 거부).
    CHECK(StageFormatRejects(valid, PlumeCompiledSection::GpuKernels, Array<uint8>(TestAllocator()),
                             "EmitterScripts",
                             "simulation stage scripts belong to an emitter without a GPU kernel"));

    // 손대지 않은 구역은 읽힌다(바꿔 쓰기 틀 자체의 확인).
    PlumeCompiledSystemData data;
    const Array<uint8> same = StageFormatRebuild(valid, PlumeCompiledSection::GpuKernels, base);
    CHECK(static_cast<bool>(ReadPlumeCompiledSystemData(same.View(), data)));
}

TEST(PlumeCompiler_SimStageFormatWriterRejects) {
    // writer는 읽기가 거절할 단계 꼴을 쓰지 않는다(8.32.9.3절): 결과 정보 수 어긋남, 빈 묶음 구간,
    // uniform slot 어긋남, kernel 없는 단계 스크립트.
    ScriptEnv env;
    StageFormatScene format(env);
    PlumeCompiledSystem compiled = format.scene.Compile();
    REQUIRE(StageInfoSucceeded(compiled));
    PlumeCompiledEmitter& emitter = compiled.emitters[0];
    const auto rejects = [&](StringView cause) noexcept {
        PlumeCompilerTestLogs logs;
        LogInstallScope installed(logs.logs);
        Array<uint8> bytes(TestAllocator());
        auto written = WritePlumeCompiledSystemData(compiled, bytes);
        String expected(TestAllocator());
        Need(expected.TryAppend("Cause=") && expected.TryAppend(cause) && expected.TryAppend(";"),
             "stage format text failed");
        return !written && written.Error() == ErrorCode::InvalidArgument &&
               logs.CountWith(LogLevel::Error, StageFormatNotWritten, expected.View()) == 1;
    };

    {
        auto moved = emitter.simStageInfos.TryPopBack();
        REQUIRE(static_cast<bool>(moved));
        CHECK(rejects("simulation stage results do not match the stage scripts"));
        REQUIRE(emitter.simStageInfos.TryPushBack(Move(moved.Value())).IsOk());
    }

    {
        Array<PlumeCompiledSimStageLoop> loops = Move(emitter.simStageLoops);
        emitter.simStageLoops = Array<PlumeCompiledSimStageLoop>(TestAllocator());
        CHECK(rejects("a GPU kernel has no simulation stage loop ranges"));
        emitter.simStageLoops = Move(loops);
    }

    {
        emitter.gpuKernel.stageUniformSlots[0] += 1;
        CHECK(rejects("simulation stage uniform slots do not match the stage script"));
        emitter.gpuKernel.stageUniformSlots[0] -= 1;
    }

    {
        emitter.hasGpuKernel = false;
        CHECK(rejects("simulation stage scripts belong to an emitter without a GPU kernel"));
        emitter.hasGpuKernel = true;
    }

    Array<uint8> bytes(TestAllocator());
    CHECK(static_cast<bool>(WritePlumeCompiledSystemData(compiled, bytes)));
}

} // namespace rocks::plume_compiler_test::sim_stage_compile_test
