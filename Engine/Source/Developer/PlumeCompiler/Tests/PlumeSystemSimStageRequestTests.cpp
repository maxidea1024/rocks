#include <PlumeTestFixtures/PlumeSystemTestEnv.h>

#include <Base/InitializerList.h>
#include <Core/Guid.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Plume/PlumeParameterBindings.h>
#include <Plume/PlumeSimStageLoop.h>
#include <Plume/PlumeSimulationStage.h>
#include <PlumeCompiler/PlumeSystemCompileKey.h>
#include <TestSupport/Test.h>

// PU10a1 시뮬레이션 단계 요청 검사 시험이다(Docs/Design/Plume/08-Simulation/
// 08.32-Pu10aSimulationStages.ko.md 8.32.4·8.32.5·8.32.10절): CPU 이미터의 켜진 단계는
// SimulationStagesNotSupportedOnCpu, 빈·겹친 id·출력 없음·정의 밖 enum·DirectSet Custom·단계 0
// 이름·binding·수 범위·상태 반복 + DirectSet은 오류, DataPort는 IterationPortMissing·
// IterationPortUnsupported, 101개는 TooManySimulationStages, 맞는 묶음 반복은 지나고
// 잘못된 묶음 InvalidSimStageLoop, 키는 켜진 단계 값만 본다. 검사 오류는 컴파일 전에 멈춰 그
// 메시지만 남고, 검사를 지난 GPU 단계는 스크립트를 컴파일해 단계 결과 정보까지 가며
// GpuSimulationNotAvailable 경고만 남기고 성공한다(PU10a2c — 8.32.9절).
namespace rocks::plume_compiler_test::sim_stage_request_test {

namespace {

constexpr uint64 SimRequestHigh = 0x51A6;
constexpr uint64 SimRequestFirstLow = 0x6001;
constexpr uint64 SimRequestMissingLow = 0x6099;
constexpr uint64 SimRequestManyLow = 0x7000;
constexpr usize SimRequestStageCount = 3;
constexpr StringView SimRequestNames[SimRequestStageCount] = {"Pressure", "Divergence", "Advect"};
// 켜진 단계 상한(UE SimulationStageBodyMax)과 반복·묶음 수 상한(PUD512)이다.
constexpr usize SimRequestMaxStages = 100;
constexpr int32 SimRequestMaxCount = 32767;
constexpr int32 SimRequestLoops = 4;
constexpr uint8 SimRequestBadEnum = 9;
constexpr int32 SimRequestOtherIterations = 2;

Guid SimRequestId(uint64 low) noexcept {
    return Guid{SimRequestHigh, low};
}

// id의 메시지 subject 글(RFC 9562 꼴)이다.
String SimRequestIdText(Guid id) noexcept {
    auto text = TryFormat(TestAllocator(), "{}", id);
    Need(static_cast<bool>(text), "id text failed");
    return Move(text.Value());
}

// 이미터 그래프에 ParticleSimulationStage 역할 출력 노드를 더한다(stageId = stage). 노드 id다.
Guid SimRequestOutput(ScriptEnv& env, SystemEmitterDoc& emitter, Guid stage) noexcept {
    PlumeOutputNodeProperties properties(env.allocator);
    properties.role = PlumeScriptRole::ParticleSimulationStage;
    properties.stageId = stage;
    return emitter.doc.Add(PlumeNodeKind::Output, properties);
}

// code·subject인 메시지 수다.
usize SimRequestCount(const PlumeCompiledSystem& compiled, PlumeCompileMessageCode code,
                      StringView subject) noexcept {
    usize count = 0;
    for (const PlumeCompileMessage& message : compiled.messages) {
        count += message.code == code && message.subject.View() == subject ? 1 : 0;
    }

    return count;
}

// 메시지가 하나뿐이고 code·subject·심각도·role·이미터가 맞는가.
bool SimRequestOnly(const PlumeCompiledSystem& compiled, PlumeCompileMessageCode code,
                    StringView subject, Guid emitter) noexcept {
    return SystemOnly(compiled, code, subject) && compiled.messages[0].emitter == emitter &&
           compiled.messages[0].role == PlumeScriptRole::SystemSpawn &&
           compiled.messages[0].severity == PlumeCompileMessageSeverity(code);
}

// 검사를 지난 GPU 결과인가: 메시지가 GpuSimulationNotAvailable 경고(kernel이면 하나, 아니면 없음 —
// 결합 앞 단계 결과 정보 오류가 kernel을 막는다, 8.32.7절 PUD514, subject 이미터 이름)와 단계 결과
// 정보 메시지 count개(code, role ParticleSimulationStage, 그 이미터)뿐이다. subject가 비지 않으면
// 단계 결과 정보 메시지의 subject가 모두 그 글이다. 단계 결과 정보 메시지가 있으면 실패다(모두
// Error다).
bool SimRequestComposed(const PlumeCompiledSystem& compiled, Guid emitter, usize count,
                        PlumeCompileMessageCode code, StringView subject = StringView(),
                        bool kernel = true) noexcept {
    usize warnings = 0;
    for (const PlumeCompileMessage& message : compiled.messages) {
        if (message.emitter != emitter) {
            return false;
        }

        if (message.code == PlumeCompileMessageCode::GpuSimulationNotAvailable) {
            warnings += message.subject.View() == SystemEmitterA &&
                                message.severity == PlumeCompileSeverity::Warning
                            ? 1
                            : 0;
            continue;
        }

        if (message.code != code || message.role != PlumeScriptRole::ParticleSimulationStage ||
            (!subject.IsEmpty() && message.subject.View() != subject)) {
            return false;
        }
    }

    const usize expected = kernel ? 1 : 0;
    return warnings == expected && compiled.messages.Size() == count + expected &&
           compiled.succeeded == (count == 0);
}

// 검사를 지나 켜진 단계 count개가 단계 결과 정보까지 간 성공 결과인가(경고 하나뿐 — PU10a2c부터
// 단계 메시지가 없다). 이미터 emitter의 결과 정보 수가 count다.
bool SimRequestPassed(const PlumeCompiledSystem& compiled, Guid emitter, usize count) noexcept {
    if (!SimRequestComposed(compiled, emitter, 0, PlumeCompileMessageCode::UnsupportedFeature)) {
        return false;
    }

    for (const PlumeCompiledEmitter& slot : compiled.emitters) {
        if (slot.id == emitter) {
            return slot.simStageInfos.Size() == count && slot.simStageScripts.Size() == count;
        }
    }

    return false;
}

// 묶음 구간 기대값이다(8.32.9.2절).
struct SimRequestRange {
    int32 numLoops;
    StringView binding;
    uint32 start;
    uint32 end;
};

// 이미터 slot 0의 묶음 구간이 expected와 같은가.
bool SimRequestRanges(const PlumeCompiledSystem& compiled,
                      Span<const SimRequestRange> expected) noexcept {
    const Array<PlumeCompiledSimStageLoop>& loops = compiled.emitters[0].simStageLoops;
    bool same = loops.Size() == expected.Size();
    for (usize index = 0; same && index < loops.Size(); ++index) {
        same = loops[index].numLoops == expected[index].numLoops &&
               loops[index].numLoopsBinding.View() == expected[index].binding &&
               loops[index].start == expected[index].start &&
               loops[index].end == expected[index].end;
    }

    return same;
}

void SimRequestSetText(String& text, StringView value) noexcept {
    Need(text.TryAssign(value).IsOk(), "text assign failed");
}

void SimRequestSetInt(PlumeParameterBindingWithValue& binding, int32 value) noexcept {
    Need(static_cast<bool>(PlumeSetBindingInt(binding, value)), "binding value failed");
}

// 단계 셋(Pressure·Divergence·Advect — 각자 출력 노드, 맵을 그대로 넘긴다)을 가진 GPU 이미터 A다.
// Reset이 단계 값을 처음으로 되돌린다.
struct SimRequestScene {
    explicit SimRequestScene(ScriptEnv& envValue) noexcept
        : env(envValue), emitter(envValue), system(envValue), stages(envValue.allocator) {
        SystemDefaultChains(emitter);
        for (usize index = 0; index < SimRequestStageCount; ++index) {
            ids[index] = SimRequestId(SimRequestFirstLow + index);
            nodes[index] = SimRequestOutput(env, emitter, ids[index]);
            emitter.Pass(nodes[index]);
        }

        base = emitter.Entry(0, SystemEmitterA);
        base.simTarget = PlumeSimTarget::Gpu;
        Reset();
    }

    void Reset() noexcept {
        stages.Clear();
        for (usize index = 0; index < SimRequestStageCount; ++index) {
            PlumeSimulationStage stage(env.allocator);
            stage.id = ids[index];
            stage.name = env.Intern(SimRequestNames[index]);
            Need(stages.TryPushBack(Move(stage)).IsOk(), "stage push failed");
            outputs[index] = nodes[index];
        }
    }

    // 앞 count개 단계 칸이다(단계 값은 stages를 가리킨다).
    void Entries(usize count) noexcept {
        for (usize index = 0; index < count; ++index) {
            entries[index].stage = &stages[index];
            entries[index].output = outputs[index];
        }

        entry = base;
        entry.simStages = Span<const PlumeSystemCompileSimStage>(entries, count);
        entry.simStageLoops = loops;
        entry.eventHandlers = handlers;
    }

    PlumeCompiledSystem Compile(usize count) noexcept {
        Entries(count);
        const PlumeSystemCompileEmitter emitters[] = {entry};
        return system.Compile(env, emitters);
    }

    ContentHash Key(usize count) noexcept {
        Entries(count);
        const PlumeSystemCompileEmitter emitters[] = {entry};
        auto key = ComputePlumeSystemCompileKey(system.Request(env, emitters));
        Need(static_cast<bool>(key), "compile key failed");
        return key.Value();
    }

    // 묶음 반복 검사를 지나는가(켜진 단계가 모두 단계 결과 정보까지 간다 — 구간 값은
    // SimRequestRanges가 본다).
    bool LoopsPass(usize count) noexcept {
        const PlumeCompiledSystem compiled = Compile(count);
        usize enabled = 0;
        for (usize index = 0; index < count; ++index) {
            enabled += stages[index].enabled ? 1 : 0;
        }

        return SimRequestPassed(compiled, base.id, enabled);
    }

    ScriptEnv& env;
    SystemEmitterDoc emitter;
    SystemDoc system;
    Array<PlumeSimulationStage> stages;
    Guid ids[SimRequestStageCount];
    Guid nodes[SimRequestStageCount];
    Guid outputs[SimRequestStageCount];
    PlumeSystemCompileSimStage entries[SimRequestStageCount];
    PlumeSystemCompileEmitter base;
    PlumeSystemCompileEmitter entry;
    Span<const PlumeSimStageLoop> loops;
    Span<const PlumeSystemCompileEventHandler> handlers;
};

bool SimRequestKeySame(const ContentHash& left, const ContentHash& right) noexcept {
    for (usize index = 0; index < ContentHash::Bytes; ++index) {
        if (left.bytes[index] != right.bytes[index]) {
            return false;
        }
    }

    return true;
}

// 묶음 반복 하나다.
PlumeSimStageLoop SimRequestLoop(ScriptEnv& env, StringView start, StringView end,
                                 int32 numLoops) noexcept {
    PlumeSimStageLoop loop;
    loop.stageNameStart = env.Intern(start);
    loop.stageNameEnd = env.Intern(end);
    loop.numLoops = numLoops;
    return loop;
}

// 메시지가 InvalidSimStageLoop 하나(subject start, detail reason)뿐인가(검사 오류라 컴파일 전에
// 멈춘다).
bool SimRequestLoopError(const PlumeCompiledSystem& compiled, StringView start,
                         StringView reason) noexcept {
    usize loopErrors = 0;
    for (const PlumeCompileMessage& message : compiled.messages) {
        if (message.code == PlumeCompileMessageCode::InvalidSimStageLoop) {
            loopErrors +=
                message.subject.View() == start && message.detail.View() == reason ? 1 : 0;
        } else {
            return false;
        }
    }

    return !compiled.succeeded && loopErrors == 1 &&
           SystemCount(compiled, PlumeCompileMessageCode::InvalidSimStageLoop) == 1;
}

} // namespace

TEST(PlumeCompiler_SimStageCpuAndValid) {
    ScriptEnv env;
    SimRequestScene scene(env);
    const Guid emitterId = scene.base.id;

    // GPU 이미터의 맞는 단계는 성공한다(PU10a2c — 결과 정보 이름은 단계 이름 글).
    {
        const PlumeCompiledSystem compiled = scene.Compile(1);
        CHECK(SimRequestPassed(compiled, emitterId, 1));
        CHECK(compiled.emitters[0].simStageInfos[0].name.View() == "Pressure");
        CHECK(compiled.emitters[0].simStageInfos[0].id == scene.ids[0]);
    }

    // 이름이 빈 단계의 결과 정보 이름은 빈 글이다(형식도 빈 글 — id로 가린다).
    {
        scene.stages[0].name = Name();
        const PlumeCompiledSystem compiled = scene.Compile(1);
        CHECK(SimRequestPassed(compiled, emitterId, 1));
        CHECK(compiled.emitters[0].simStageInfos[0].name.IsEmpty());
        scene.Reset();
    }

    // CPU 이미터: 켜진 단계마다 SimulationStagesNotSupportedOnCpu 하나(다른 검사는 하지 않는다 —
    // 출력이 없어도 같다), 꺼진 단계만이면 메시지 없이 지난다.
    scene.base.simTarget = PlumeSimTarget::Cpu;
    {
        scene.outputs[0] = SimRequestId(SimRequestMissingLow);
        const PlumeCompiledSystem compiled = scene.Compile(1);
        CHECK(!compiled.succeeded);
        CHECK(SimRequestOnly(compiled, PlumeCompileMessageCode::SimulationStagesNotSupportedOnCpu,
                             "Pressure", emitterId));
        scene.Reset();
    }

    {
        scene.stages[1].enabled = false;
        const PlumeCompiledSystem compiled = scene.Compile(SimRequestStageCount);
        CHECK(SystemCount(compiled, PlumeCompileMessageCode::SimulationStagesNotSupportedOnCpu) ==
              2);
        CHECK(compiled.messages.Size() == 2);
        CHECK(SimRequestCount(compiled, PlumeCompileMessageCode::SimulationStagesNotSupportedOnCpu,
                              "Divergence") == 0);
        scene.Reset();
    }

    {
        for (PlumeSimulationStage& stage : scene.stages) {
            stage.enabled = false;
        }

        const PlumeCompiledSystem compiled = scene.Compile(SimRequestStageCount);
        CHECK(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        scene.Reset();
    }

    // GPU 이미터의 꺼진 단계는 보지 않는다(값이 잘못돼도 — 출력 노드도 없어도). 경고만 남는다.
    scene.base.simTarget = PlumeSimTarget::Gpu;
    {
        scene.stages[0].enabled = false;
        scene.stages[0].iterationSource = static_cast<PlumeIterationSource>(SimRequestBadEnum);
        scene.outputs[0] = Guid();
        const PlumeCompiledSystem compiled = scene.Compile(1);
        CHECK(SimRequestPassed(compiled, emitterId, 0));
        CHECK(compiled.emitters[0].simStageScripts.IsEmpty());
        CHECK(compiled.emitters[0].simStageInfos.IsEmpty());
    }
}

TEST(PlumeCompiler_SimStageIdAndOutput) {
    ScriptEnv env;
    SimRequestScene scene(env);
    const Guid emitterId = scene.base.id;

    // 빈 id → InvalidNodeProperties(subject id 글 — 나머지 검사는 건너뛰어 출력 짝 오류가 함께
    // 나지 않는다).
    {
        scene.stages[0].id = Guid();
        const PlumeCompiledSystem compiled = scene.Compile(1);
        CHECK(!compiled.succeeded);
        CHECK(SimRequestOnly(compiled, PlumeCompileMessageCode::InvalidNodeProperties,
                             SimRequestIdText(Guid()).View(), emitterId));
        scene.Reset();
    }

    // 앞 단계와 겹친 id → 뒤 단계만 InvalidNodeProperties(검사 오류라 앞 단계는 컴파일하지 않는다).
    {
        scene.stages[1].id = scene.ids[0];
        const PlumeCompiledSystem compiled = scene.Compile(2);
        CHECK(!compiled.succeeded);
        CHECK(SimRequestOnly(compiled, PlumeCompileMessageCode::InvalidNodeProperties,
                             SimRequestIdText(scene.ids[0]).View(), emitterId));
        scene.Reset();
    }

    // 꺼진 앞 단계와 겹쳐도 오류다(꺼진 단계도 출력 노드를 가진다).
    {
        scene.stages[0].enabled = false;
        scene.stages[1].id = scene.ids[0];
        const PlumeCompiledSystem compiled = scene.Compile(2);
        CHECK(SimRequestOnly(compiled, PlumeCompileMessageCode::InvalidNodeProperties,
                             SimRequestIdText(scene.ids[0]).View(), emitterId));
        scene.Reset();
    }

    // 처리기와 겹친 id → InvalidNodeProperties(처리기 검사는 처리기 자기 출력 없음을 따로 낸다).
    {
        PlumeSystemCompileEventHandler handler;
        handler.id = scene.ids[0];
        handler.mode = PlumeScriptExecutionMode::EveryParticle;
        const PlumeSystemCompileEventHandler handlers[] = {handler};
        scene.handlers = handlers;
        const PlumeCompiledSystem compiled = scene.Compile(1);
        CHECK(!compiled.succeeded);
        CHECK(SimRequestCount(compiled, PlumeCompileMessageCode::InvalidNodeProperties,
                              SimRequestIdText(scene.ids[0]).View()) == 1);
        CHECK(SystemCount(compiled, PlumeCompileMessageCode::InvalidNodeProperties) == 1);
        CHECK(SystemCount(compiled, PlumeCompileMessageCode::UnsupportedFeature) == 0);
        scene.handlers = Span<const PlumeSystemCompileEventHandler>();
    }

    // 출력이 없음·역할이 다름(입자 갱신 출력)·stageId가 다름(다른 단계의 출력) → OutputNodeMissing
    // 하나(subject 단계 이름 — UnsupportedFeature는 나지 않는다).
    for (const Guid output :
         {SimRequestId(SimRequestMissingLow), scene.base.particleUpdateOutput, scene.nodes[1]}) {
        scene.outputs[0] = output;
        const PlumeCompiledSystem compiled = scene.Compile(1);
        CHECK(!compiled.succeeded);
        CHECK(SimRequestOnly(compiled, PlumeCompileMessageCode::OutputNodeMissing, "Pressure",
                             emitterId));
        scene.Reset();
    }
}

TEST(PlumeCompiler_SimStageTooMany) {
    // 켜진 단계 101개 → TooManySimulationStages 하나(subject 이미터 이름 — 검사 오류라 컴파일 전에
    // 멈춘다), 100개(101째가 꺼짐)는 지나 단계 결과 정보까지 간다. 단계는 이름이 없어 subject가 id
    // 글이다.
    ScriptEnv env;
    SystemEmitterDoc emitter(env);
    SystemDefaultChains(emitter);
    SystemDoc system(env);
    constexpr usize count = SimRequestMaxStages + 1;
    Array<PlumeSimulationStage> stages(env.allocator);
    Guid outputs[count];
    for (usize index = 0; index < count; ++index) {
        PlumeSimulationStage stage(env.allocator);
        stage.id = SimRequestId(SimRequestManyLow + index);
        outputs[index] = SimRequestOutput(env, emitter, stage.id);
        emitter.Pass(outputs[index]);
        REQUIRE(stages.TryPushBack(Move(stage)).IsOk());
    }

    PlumeSystemCompileSimStage entries[count];
    for (usize index = 0; index < count; ++index) {
        entries[index].stage = &stages[index];
        entries[index].output = outputs[index];
    }

    PlumeSystemCompileEmitter emitters[] = {emitter.Entry(0, SystemEmitterA)};
    emitters[0].simTarget = PlumeSimTarget::Gpu;
    emitters[0].simStages = entries;
    {
        const PlumeCompiledSystem compiled = system.Compile(env, emitters);
        CHECK(!compiled.succeeded);
        CHECK(SimRequestCount(compiled, PlumeCompileMessageCode::TooManySimulationStages,
                              SystemEmitterA) == 1);
        CHECK(compiled.messages.Size() == 1);
    }

    stages[count - 1].enabled = false;
    {
        const PlumeCompiledSystem compiled = system.Compile(env, emitters);
        CHECK(SimRequestPassed(compiled, emitters[0].id, SimRequestMaxStages));
        CHECK(compiled.emitters[0].simStageScripts.Size() == SimRequestMaxStages);
        CHECK(compiled.emitters[0].simStageInfos.Size() == SimRequestMaxStages);
    }
}

TEST(PlumeCompiler_SimStageValues) {
    ScriptEnv env;
    SimRequestScene scene(env);
    const Guid emitterId = scene.base.id;

    // 단계 0을 바꾼 뒤 검사한 결과가 code·subject 메시지 하나뿐인가(그 뒤 되돌린다).
    const auto only = [&](auto mutate, PlumeCompileMessageCode code, StringView subject) noexcept {
        mutate(scene.stages[0]);
        const PlumeCompiledSystem compiled = scene.Compile(1);
        const bool matched =
            !compiled.succeeded && SimRequestOnly(compiled, code, subject, emitterId);
        scene.Reset();
        return matched;
    };
    const auto invalid = [&](auto mutate) noexcept {
        return only(mutate, PlumeCompileMessageCode::InvalidNodeProperties, "Pressure");
    };
    // 검사를 지나 단계 결과 정보에서 code·subject 메시지 하나를 내는가.
    const auto composed = [&](auto mutate, PlumeCompileMessageCode code, StringView subject,
                              bool kernel) noexcept {
        mutate(scene.stages[0]);
        const PlumeCompiledSystem compiled = scene.Compile(1);
        const bool matched = SimRequestComposed(compiled, emitterId, 1, code, subject, kernel);
        scene.Reset();
        return matched;
    };
    const auto passes = [&](auto mutate) noexcept {
        mutate(scene.stages[0]);
        const PlumeCompiledSystem compiled = scene.Compile(1);
        const bool matched = SimRequestPassed(compiled, emitterId, 1);
        scene.Reset();
        return matched;
    };

    // 정의 밖 enum 넷.
    CHECK(invalid([](PlumeSimulationStage& stage) noexcept {
        stage.iterationSource = static_cast<PlumeIterationSource>(SimRequestBadEnum);
    }));
    CHECK(invalid([](PlumeSimulationStage& stage) noexcept {
        stage.executeBehavior = static_cast<PlumeSimStageExecuteBehavior>(SimRequestBadEnum);
    }));
    CHECK(invalid([](PlumeSimulationStage& stage) noexcept {
        stage.directDispatchType = static_cast<PlumeGpuDispatchType>(SimRequestBadEnum);
    }));
    CHECK(invalid([](PlumeSimulationStage& stage) noexcept {
        stage.directDispatchElementType =
            static_cast<PlumeDirectDispatchElementType>(SimRequestBadEnum);
    }));

    // DirectSet + Custom은 override가 있어도 오류(UE 실행기 Fatal), DirectSet + TwoD는 지난다.
    CHECK(invalid([](PlumeSimulationStage& stage) noexcept {
        stage.iterationSource = PlumeIterationSource::DirectSet;
        stage.directDispatchType = PlumeGpuDispatchType::Custom;
    }));
    CHECK(invalid([](PlumeSimulationStage& stage) noexcept {
        stage.iterationSource = PlumeIterationSource::DirectSet;
        stage.directDispatchType = PlumeGpuDispatchType::Custom;
        stage.overrideGpuDispatchNumThreads = true;
    }));
    CHECK(passes([](PlumeSimulationStage& stage) noexcept {
        stage.iterationSource = PlumeIterationSource::DirectSet;
        stage.directDispatchType = PlumeGpuDispatchType::TwoD;
    }));
    // Particles 단계의 Custom은 받는다(dispatch 꼴은 DirectSet만 쓴다).
    CHECK(passes([](PlumeSimulationStage& stage) noexcept {
        stage.directDispatchType = PlumeGpuDispatchType::Custom;
    }));

    // 단계 0 이름(대소문자 무시) → subject는 그 이름이다.
    CHECK(only(
        [&](PlumeSimulationStage& stage) noexcept {
            stage.name = env.Intern("ParticleSpawnUpdate");
        },
        PlumeCompileMessageCode::InvalidNodeProperties, "ParticleSpawnUpdate"));
    CHECK(only(
        [&](PlumeSimulationStage& stage) noexcept {
            stage.name = env.Intern("particlespawnupdate");
        },
        PlumeCompileMessageCode::InvalidNodeProperties, "particlespawnupdate"));

    // DataPort: 빈 이름 → IterationPortMissing(subject 단계), 이름 → IterationPortUnsupported
    // (subject 포트 이름 — 반복 포트는 PU10c).
    CHECK(only(
        [](PlumeSimulationStage& stage) noexcept {
            stage.iterationSource = PlumeIterationSource::DataPort;
        },
        PlumeCompileMessageCode::IterationPortMissing, "Pressure"));
    CHECK(only(
        [](PlumeSimulationStage& stage) noexcept {
            stage.iterationSource = PlumeIterationSource::DataPort;
            SimRequestSetText(stage.dataPort, "Grid");
        },
        PlumeCompileMessageCode::IterationPortUnsupported, "Grid"));

    // 켜짐 binding: Particles 이름·타입 다름은 오류, User 이름은 지난다.
    CHECK(invalid([](PlumeSimulationStage& stage) noexcept {
        SimRequestSetText(stage.enabledBinding.name, "Particles.Enabled");
    }));
    CHECK(invalid([](PlumeSimulationStage& stage) noexcept {
        SimRequestSetText(stage.enabledBinding.type, "int");
    }));
    CHECK(passes([](PlumeSimulationStage& stage) noexcept {
        SimRequestSetText(stage.enabledBinding.name, "User.StageEnabled");
    }));

    // 반복 수: 0·32767은 지나고 −1·32768·Particles 이름·값 byte 크기 다름은 오류.
    CHECK(passes(
        [](PlumeSimulationStage& stage) noexcept { SimRequestSetInt(stage.numIterations, 0); }));
    CHECK(passes([](PlumeSimulationStage& stage) noexcept {
        SimRequestSetInt(stage.numIterations, SimRequestMaxCount);
    }));
    CHECK(invalid(
        [](PlumeSimulationStage& stage) noexcept { SimRequestSetInt(stage.numIterations, -1); }));
    CHECK(invalid([](PlumeSimulationStage& stage) noexcept {
        SimRequestSetInt(stage.numIterations, SimRequestMaxCount + 1);
    }));
    CHECK(invalid([](PlumeSimulationStage& stage) noexcept {
        SimRequestSetText(stage.numIterations.binding.name, "Particles.Iterations");
    }));
    CHECK(invalid([](PlumeSimulationStage& stage) noexcept {
        Need(stage.numIterations.value.TryPushBack(0).IsOk(), "value push failed");
    }));

    // 원소 수: −1은 오류(0은 기본값으로 이미 지난다).
    CHECK(invalid(
        [](PlumeSimulationStage& stage) noexcept { SimRequestSetInt(stage.elementCountX, -1); }));
    CHECK(invalid(
        [](PlumeSimulationStage& stage) noexcept { SimRequestSetInt(stage.elementCountZ, -1); }));

    // 상태 반복: Particles 원천의 int 입자 속성 binding은 검사를 지나고(이 이미터에 그 속성이 없어
    // 단계 결과 정보가 ParticleStateAttributeMissing을 낸다 — subject 푼 속성 이름), DirectSet
    // 원천·타입 다름은 오류.
    CHECK(composed(
        [](PlumeSimulationStage& stage) noexcept { stage.particleIterationStateEnabled = true; },
        PlumeCompileMessageCode::ParticleStateAttributeMissing, "Particles.StateIndex", false));
    CHECK(invalid([](PlumeSimulationStage& stage) noexcept {
        stage.particleIterationStateEnabled = true;
        stage.iterationSource = PlumeIterationSource::DirectSet;
    }));
    CHECK(invalid([](PlumeSimulationStage& stage) noexcept {
        stage.particleIterationStateEnabled = true;
        SimRequestSetText(stage.particleIterationStateBinding.type, "float");
    }));
    // 상태 반복이 꺼져 있으면 binding을 보지 않는다.
    CHECK(passes([](PlumeSimulationStage& stage) noexcept {
        SimRequestSetText(stage.particleIterationStateBinding.type, "float");
    }));
}

TEST(PlumeCompiler_SimStageLoops) {
    ScriptEnv env;
    SimRequestScene scene(env);

    // 묶음 없음·단계 1–2 묶음(3은 밖, 묶음 수 binding 있음)·꺼진 단계 뒤 단계의 묶음(꺼진 단계는
    // 번호를 세지 않는다)·묶음 수 0은 지난다. 결과 구간은 단계 0부터 빈틈없이 잇는다(PU10a2c).
    CHECK(scene.LoopsPass(SimRequestStageCount));
    {
        const SimRequestRange expected[] = {{1, StringView(), 0, 3}};
        CHECK(SimRequestRanges(scene.Compile(SimRequestStageCount), expected));
    }

    {
        PlumeSimStageLoop loops[] = {
            SimRequestLoop(env, "Pressure", "Divergence", SimRequestLoops)};
        loops[0].numLoopsBinding = env.Intern("User.Loops");
        scene.loops = loops;
        CHECK(scene.LoopsPass(SimRequestStageCount));
        const SimRequestRange expected[] = {{1, StringView(), 0, 0},
                                            {SimRequestLoops, "User.Loops", 1, 2},
                                            {1, StringView(), 3, 3}};
        CHECK(SimRequestRanges(scene.Compile(SimRequestStageCount), expected));
    }

    // 묶음 수 binding의 Emitter.는 이미터 고유 이름으로 푼다.
    {
        PlumeSimStageLoop loops[] = {SimRequestLoop(env, "Divergence", "Advect", 2)};
        loops[0].numLoopsBinding = env.Intern("Emitter.Loops");
        scene.loops = loops;
        const SimRequestRange expected[] = {{1, StringView(), 0, 1}, {2, "A.Loops", 2, 3}};
        CHECK(SimRequestRanges(scene.Compile(SimRequestStageCount), expected));
    }

    // 값이 같은 이웃 구간(수 1·binding 없는 묶음 + 묶음 밖)도 합치지 않는다.
    {
        const PlumeSimStageLoop loops[] = {SimRequestLoop(env, "Pressure", "Pressure", 1)};
        scene.loops = loops;
        const SimRequestRange expected[] = {
            {1, StringView(), 0, 0}, {1, StringView(), 1, 1}, {1, StringView(), 2, 3}};
        CHECK(SimRequestRanges(scene.Compile(SimRequestStageCount), expected));
    }

    {
        const PlumeSimStageLoop loops[] = {SimRequestLoop(env, "Advect", "Advect", 0)};
        scene.loops = loops;
        scene.stages[1].enabled = false;
        CHECK(scene.LoopsPass(SimRequestStageCount));
        const SimRequestRange expected[] = {{1, StringView(), 0, 1}, {0, StringView(), 2, 2}};
        CHECK(SimRequestRanges(scene.Compile(SimRequestStageCount), expected));
        scene.Reset();
    }

    // 단계가 없는 GPU 이미터도 구간 하나를 가진다.
    {
        scene.loops = Span<const PlumeSimStageLoop>();
        const SimRequestRange expected[] = {{1, StringView(), 0, 0}};
        CHECK(SimRequestRanges(scene.Compile(0), expected));
    }

    // 꺼진 묶음·이름이 빈 묶음은 건너뛴다(잘못된 이름이어도).
    {
        PlumeSimStageLoop loops[] = {SimRequestLoop(env, "Missing", "Missing", 1),
                                     SimRequestLoop(env, "Missing", "Missing", 1)};
        loops[0].enabled = false;
        loops[1].stageNameEnd = Name();
        scene.loops = loops;
        CHECK(scene.LoopsPass(SimRequestStageCount));
    }

    // 잘못된 묶음 하나씩 → InvalidSimStageLoop(subject 시작 이름, detail 이유).
    const auto loopError = [&](PlumeSimStageLoop first, StringView start,
                               StringView reason) noexcept {
        const PlumeSimStageLoop loops[] = {first};
        scene.loops = loops;
        const PlumeCompiledSystem compiled = scene.Compile(SimRequestStageCount);
        scene.loops = Span<const PlumeSimStageLoop>();
        return SimRequestLoopError(compiled, start, reason);
    };
    CHECK(loopError(SimRequestLoop(env, "Missing", "Advect", 1), "Missing", "not found"));
    CHECK(loopError(SimRequestLoop(env, "ParticleSpawnUpdate", "Advect", 1), "ParticleSpawnUpdate",
                    "not found"));
    CHECK(loopError(SimRequestLoop(env, "Advect", "Pressure", 1), "Advect", "end before start"));
    CHECK(loopError(SimRequestLoop(env, "Pressure", "Advect", -1), "Pressure", "loop count"));
    CHECK(loopError(SimRequestLoop(env, "Pressure", "Advect", SimRequestMaxCount + 1), "Pressure",
                    "loop count"));
    // 묶음 수 binding은 입자 속성이 아니다(PU10a2c — 8.32.9.2절).
    {
        PlumeSimStageLoop bad = SimRequestLoop(env, "Divergence", "Advect", 1);
        bad.numLoopsBinding = env.Intern("Particles.Loops");
        CHECK(loopError(bad, "Divergence", "binding"));
    }
    // 묶음 수 32767은 받는다.
    {
        const PlumeSimStageLoop loops[] = {
            SimRequestLoop(env, "Pressure", "Advect", SimRequestMaxCount)};
        scene.loops = loops;
        CHECK(scene.LoopsPass(SimRequestStageCount));
        scene.loops = Span<const PlumeSimStageLoop>();
    }

    // 꺼진 단계 이름은 찾지 않는다.
    {
        scene.stages[0].enabled = false;
        CHECK(loopError(SimRequestLoop(env, "Pressure", "Advect", 1), "Pressure", "not found"));
        scene.Reset();
    }

    // 겹친 이름은 모호함이다(UE는 첫째를 고름 — PUD502).
    {
        scene.stages[2].name = env.Intern("Pressure");
        CHECK(
            loopError(SimRequestLoop(env, "Divergence", "Pressure", 1), "Divergence", "ambiguous"));
        scene.Reset();
    }

    // 겹친 묶음 → 뒤 묶음이 overlap이다(첫 잘못에서 멈춰 메시지 하나).
    {
        const PlumeSimStageLoop loops[] = {SimRequestLoop(env, "Pressure", "Divergence", 1),
                                           SimRequestLoop(env, "Divergence", "Advect", 1),
                                           SimRequestLoop(env, "Missing", "Missing", 1)};
        scene.loops = loops;
        const PlumeCompiledSystem compiled = scene.Compile(SimRequestStageCount);
        CHECK(SimRequestLoopError(compiled, "Divergence", "overlap"));
        scene.loops = Span<const PlumeSimStageLoop>();
    }
}

TEST(PlumeCompiler_SimStageKey) {
    // 켜진 단계의 칸·묶음 반복이 바뀌면 키가 바뀌고, 꺼진 단계의 값만 바뀌면 키가 같다.
    ScriptEnv env;
    SimRequestScene scene(env);
    const ContentHash base = scene.Key(SimRequestStageCount);
    CHECK(SimRequestKeySame(base, scene.Key(SimRequestStageCount)));

    const auto changes = [&](auto mutate) noexcept {
        mutate(scene);
        const bool changed = !SimRequestKeySame(base, scene.Key(SimRequestStageCount));
        scene.Reset();
        return changed;
    };
    CHECK(changes([](SimRequestScene& value) noexcept {
        SimRequestSetInt(value.stages[0].numIterations, SimRequestOtherIterations);
    }));
    CHECK(changes([](SimRequestScene& value) noexcept {
        value.stages[1].iterationSource = PlumeIterationSource::DirectSet;
    }));
    CHECK(changes([](SimRequestScene& value) noexcept {
        value.stages[2].disablePartialParticleUpdate = true;
    }));
    CHECK(changes(
        [&](SimRequestScene& value) noexcept { value.stages[0].name = env.Intern("Velocity"); }));
    CHECK(changes([](SimRequestScene& value) noexcept {
        SimRequestSetText(value.stages[0].enabledBinding.name, "User.StageEnabled");
    }));
    CHECK(changes([](SimRequestScene& value) noexcept {
        value.stages[0].particleIterationStateRange.x = 1;
    }));
    CHECK(changes([](SimRequestScene& value) noexcept { value.stages[1].enabled = false; }));
    CHECK(changes([](SimRequestScene& value) noexcept { value.outputs[0] = value.nodes[1]; }));

    // 단계 차례도 키에 든다.
    {
        const ContentHash fewer = scene.Key(2);
        CHECK(!SimRequestKeySame(base, fewer));
    }

    const PlumeSimStageLoop loops[] = {SimRequestLoop(env, "Pressure", "Divergence", 1)};
    scene.loops = loops;
    CHECK(!SimRequestKeySame(base, scene.Key(SimRequestStageCount)));
    scene.loops = Span<const PlumeSimStageLoop>();

    // 꺼진 단계는 값을 바꿔도 같은 키다(꺼짐 자체는 키를 바꾼다 — 위).
    scene.stages[1].enabled = false;
    const ContentHash disabled = scene.Key(SimRequestStageCount);
    SimRequestSetInt(scene.stages[1].numIterations, SimRequestOtherIterations);
    scene.stages[1].iterationSource = PlumeIterationSource::DirectSet;
    scene.stages[1].name = env.Intern("Velocity");
    SimRequestSetInt(scene.stages[1].elementCountX, SimRequestLoops);
    CHECK(SimRequestKeySame(disabled, scene.Key(SimRequestStageCount)));
}

} // namespace rocks::plume_compiler_test::sim_stage_request_test
