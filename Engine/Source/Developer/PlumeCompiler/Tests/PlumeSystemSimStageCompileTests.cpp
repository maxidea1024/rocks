#include <PlumeTestFixtures/PlumeSystemTestEnv.h>

#include <Base/InitializerList.h>
#include <Core/Guid.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Plume/PlumeDataSetLayout.h>
#include <Plume/PlumeGpuThreadValue.h>
#include <Plume/PlumeParameterBindings.h>
#include <Plume/PlumeSimulationStage.h>
#include <TestSupport/Test.h>

// PU10a2a 시뮬레이션 단계 시스템 합성 시험이다(Docs/Design/Plume/08-Simulation/
// 08.32-Pu10aSimulationStages.ko.md 8.32.4절 7·8항, 8.32.6절, 8.32.8절): 켜진 GPU 단계마다 단계
// 스크립트와 단계 결과 정보(쓰기·부분 쓰기·쓴 속성 layout 번호 오름차순·남김 mask, dispatch 차원과
// thread 수, 상태 반복 열·범위), DirectSet thread 수 검사와 static
// binding(StageStaticBindingNotFound), 상태 속성 없음·상태 반복과 맞지 않는 단계, 다듬기가 상태
// 속성을 남김, DirectSet 단계 스크립트 오류. 검사를 지난 단계는 PU10a2c 전이라
// UnsupportedFeature다.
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
        return system.Compile(env, emitters);
    }

    ScriptEnv& env;
    SystemEmitterDoc emitter;
    SystemDoc system;
    Array<PlumeSimulationStage> stages;
    usize count = 0;
    Guid outputs[StageInfoMaxStages];
    PlumeSystemCompileSimStage entries[StageInfoMaxStages];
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

// 단계 결과 정보 메시지(GpuSimulationNotAvailable 경고 말고)가 code·subject 하나뿐이고 role이
// ParticleSimulationStage인가(경고는 (나)·UnsupportedFeature일 때만 하나).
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
           info.threadZ == z &&
           StageInfoOnly(compiled, PlumeCompileMessageCode::UnsupportedFeature, "Grid");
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

    // 메시지는 경고 하나와 단계마다 UnsupportedFeature(꺼진 단계는 없다).
    CHECK(!compiled.succeeded);
    CHECK(compiled.messages.Size() == 6);
    CHECK(SystemCount(compiled, PlumeCompileMessageCode::GpuSimulationNotAvailable) == 1);
    for (const StringView name : {"Pass", "Mass", "Both", "Whole", "Kill"}) {
        CHECK(StageInfoCount(compiled, PlumeCompileMessageCode::UnsupportedFeature, name) == 1);
    }

    CHECK(StageInfoCount(compiled, PlumeCompileMessageCode::UnsupportedFeature, "Off") == 0);

    const uint16 mass = StageInfoIndex(compiled, "Particles.Mass");
    const uint16 age = StageInfoIndex(compiled, "Particles.Age");
    const PlumeCompiledSimStageInfo& pass = slot.simStageInfos[0];
    CHECK(pass.id == scene.stages[0].id);
    CHECK(pass.name == env.Intern("Pass"));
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

    const PlumeCompiledSimStageInfo& single = slot.simStageInfos[1];
    CHECK(single.name == env.Intern("Mass"));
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
    CHECK(SystemCount(compiled, PlumeCompileMessageCode::GpuSimulationNotAvailable) == 1);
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

        CHECK(StageInfoCount(compiled, PlumeCompileMessageCode::UnsupportedFeature, "Read") == 1);
        CHECK(StageInfoCount(compiled, PlumeCompileMessageCode::UnsupportedFeature, "Partial") ==
              1);
        CHECK(StageInfoCount(compiled, PlumeCompileMessageCode::ParticleStateIterationInvalid,
                             "Whole") == 1);
        CHECK(StageInfoCount(compiled, PlumeCompileMessageCode::ParticleStateIterationInvalid,
                             "Kill") == 1);
        // (가) 오류라 kernel·경고가 없다. 지난 단계의 UnsupportedFeature는 (나)가 낸다.
        CHECK(SystemCount(compiled, PlumeCompileMessageCode::GpuSimulationNotAvailable) == 0);
        CHECK(!compiled.emitters[0].hasGpuKernel);
        CHECK(compiled.messages.Size() == 4);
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

} // namespace rocks::plume_compiler_test::sim_stage_compile_test
