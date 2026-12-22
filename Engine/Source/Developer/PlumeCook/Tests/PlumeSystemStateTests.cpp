#include "PlumeEmitterExpected.h"
#include "PlumeSystemStateExpected.h"

#include <Base/InitializerList.h>
#include <Plume/PlumeEngineTypes.h>
#include <Plume/PlumeLibraryEnums.h>
#include <Plume/PlumeLibraryVisibility.h>
#include <Plume/PlumeScriptVersion.h>
#include <TestSupport/Test.h>

#include <stdio.h>

// PU4f5d 시스템 상태 golden이다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.25-SystemState.ko.md "PU4f5d 시험"). 시스템 갱신 사슬(SystemDoc openUpdate)에 모듈·함수를
// 부르고 시스템을 여러 프레임(BenchSystemFrames) 돌려, 프레임마다 System. 값과 probe(Transient·
// Local)를 기대 함수(PlumeSystemStateExpected.h) 값과 bit로 비교한다. System Change State는
// 상태·출처·입력 800행을 800프레임으로 돈다(prepare가 프레임마다 입력 열을 고친다). 사슬 golden은
// 이미터 갱신에 Emitter State(System 수명 주기)와 Spawn Burst Instantaneous를 둔다.
namespace rocks::plume_cook_test {

namespace {

namespace pct = plume_compiler_test;

// ---- System Change State 전수 ----

// 불일치를 stderr에 적는 행 수 상한이다.
constexpr usize SstReportLimit = 16;

constexpr StringView SstChangeCallName = "SystemChangeState";
// 인스턴스 열 이름이다.
constexpr StringView SstStateName = "System.ExecutionState";
constexpr StringView SstSourceName = "System.ExecutionStateSource";
constexpr StringView SstNewStateName = "System.TestNewState";
constexpr StringView SstConditionName = "System.TestCondition";
constexpr StringView SstNewSourceName = "System.TestNewSource";

// 통과 이미터다(이미터 생성은 Emitter.ExecutionState를 씀 — EmitterStateNotWritten 없음).
struct SstPassEmitter {
    explicit SstPassEmitter(ModuleBench& bench) noexcept : emitter(bench.env) {
        emitter.Pass(emitter.emitterSpawn);
        emitter.Pass(emitter.emitterUpdate);
        emitter.Pass(emitter.particleSpawn);
        emitter.Pass(emitter.particleUpdate);
        entries[0] = emitter.Entry(0, pct::SystemEmitterA);
    }

    Span<const PlumeSystemCompileEmitter> Emitters() const noexcept {
        return Span<const PlumeSystemCompileEmitter>(entries);
    }

    pct::SystemEmitterDoc emitter;
    PlumeSystemCompileEmitter entries[1];
};

// System Change State 전수 시스템이다: 시스템 생성이 실행 상태(SystemDoc)·출처와 시험 입력 셋을 써
// 인스턴스 속성으로 만들고, 시스템 갱신이 시험 입력을 읽어 함수 호출 핀에 잇는다.
struct SstChangeSystem {
    explicit SstChangeSystem(ModuleBench& bench) noexcept
        : system(bench.env, true, StringView(),
                 {{SstSourceName, PlumeExecutionStateSourceTypeName},
                  {SstNewStateName, PlumeExecutionStateTypeName},
                  {SstConditionName, "bool"},
                  {SstNewSourceName, PlumeExecutionStateSourceTypeName}},
                 true) {
        pct::ScriptDoc& doc = system.doc;
        const PlumeEngineScriptEntry& entry = BenchEntry(PlumeEngineScriptSystemChangeStateId);
        PlumeCallNodeProperties properties(doc.env.allocator);
        properties.name = doc.env.Intern(SstChangeCallName);
        properties.script = entry.id;
        properties.scriptVersion = entry.versionId;
        doc.env.Pins(properties.inputs, {{"Source", "parameterMap"},
                                         {"NewState", PlumeExecutionStateTypeName},
                                         {"Condition", "bool"},
                                         {"NewStateSource", PlumeExecutionStateSourceTypeName}});
        doc.env.Pins(properties.outputs, {{"OutputMap", "parameterMap"}});
        const Guid call = doc.Add(PlumeNodeKind::Call, properties);
        const Guid get = doc.MapGet({{SstNewStateName, PlumeExecutionStateTypeName},
                                     {SstConditionName, "bool"},
                                     {SstNewSourceName, PlumeExecutionStateSourceTypeName}});
        doc.Connect(system.updateMap, "Output", get, "Source");
        doc.Connect(get, SstNewStateName, call, "NewState");
        doc.Connect(get, SstConditionName, call, "Condition");
        doc.Connect(get, SstNewSourceName, call, "NewStateSource");
        doc.Connect(system.updateMap, "Output", call, "Source");
        system.CloseUpdate(call, "OutputMap");
    }

    pct::SystemDoc system;
};

// ---- System State 여러 프레임 ----

// 불일치 stderr 줄의 시험 이름이다.
constexpr StringView SstLabel = "system state";
constexpr usize SstMaxFrames = 20;
constexpr usize SstDefaultFrames = 10;
constexpr usize SstStaticCount = 3;
constexpr StringView SstCallName = "SystemState";
// 기본 프레임 값이다: DeltaTime은 길이의 정수 배가 아닌 값이다.
constexpr float SstDeltaTime = 0.0731f;
// 시험 길이·지연 값이다.
constexpr float SstShortLoop = 0.25f;
constexpr float SstLoopDelay = 0.1f;
// 죽은 가지 시험의 살아 있는 이미터 수다.
constexpr int32 SstEmittersAlive = 3;
// 여러 행 시험의 인스턴스 행 수와 행마다 줄 소유자 요청 상태 수(Active·Inactive·InactiveClear·
// Complete 값 차례)다.
constexpr usize SstOwnerRows = 4;
constexpr usize SstOwnerStates = 4;

// 인스턴스 열 이름이다.
constexpr StringView SstAgeName = "System.Age";
constexpr StringView SstLoopedAgeName = "System.LoopedAge";
constexpr StringView SstNormalizedName = "System.NormalizedLoopAge";
constexpr StringView SstLoopCountName = "System.LoopCount";
constexpr StringView SstDurationName = "System.CurrentLoopDuration";
constexpr StringView SstDelayName = "System.CurrentLoopDelay";
constexpr StringView SstCompleteName = "System.bCompleteOnInactive";
constexpr StringView SstLoopDurationInput = "System.TestLoopDuration";
constexpr StringView SstScalabilityInput = "System.TestScalability";
constexpr StringView SstFirstFrameProbe = "System.ProbeFirstFrame";
constexpr StringView SstIncreasedProbe = "System.ProbeLoopIncreased";

// 한 프레임 입력이다(엔진 값·살아 있는 이미터 수·Loop Duration — varyLoopDuration일 때만 읽음).
struct SstFrame {
    SystemStateEngine engine;
    int32 emittersAlive = 0;
    float loopDuration = 0.0f;
};

// 경우 하나다.
struct SstCase {
    SystemStateCall call;
    usize frames = SstDefaultFrames;
    SstFrame frame[SstMaxFrames];
    // 프레임마다 Loop Duration 입력을 바꾸는가(다시 계산 시험 — prepare가 고치는 인스턴스 속성을
    // 덮기 쓰기의 값으로 잇는다).
    bool varyLoopDuration = false;
    // static 핀 셋을 저장 값 없이 두는가(피호출 static 기본값 — 기본 호출 시험).
    bool defaultStatics = false;
    // 호출 앞 사슬이 Transient.ScalabilityExecutionState를 쓰는가(System Scalability 대역 —
    // prepare가 고치는 인스턴스 속성을 옮긴다). 거짓이면 쓰지 않아 읽기 기본값 Active다.
    bool writeScalability = false;
};

// call의 경우다: 모든 프레임이 기본 DeltaTime·소유자 Active다.
SstCase SstCaseOf(const SystemStateCall& call) noexcept {
    SstCase test;
    test.call = call;
    for (SstFrame& frame : test.frame) {
        frame.engine.deltaTime = SstDeltaTime;
        frame.loopDuration = call.loopDuration;
    }

    return test;
}

// 프레임 first부터 끝까지 소유자 요청 상태를 state로 둔다.
void SstOwnerFrom(SstCase& test, usize first, PlumeExecutionState state) noexcept {
    for (usize frame = first; frame < SstMaxFrames; ++frame) {
        test.frame[frame].engine.ownerState = static_cast<int32>(state);
    }
}

// 프레임 first부터 끝까지 규모 판정 상태를 state로 둔다(writeScalability 경우).
void SstScalabilityFrom(SstCase& test, usize first, PlumeExecutionState state) noexcept {
    test.writeScalability = true;
    for (usize frame = first; frame < SstMaxFrames; ++frame) {
        test.frame[frame].engine.scalabilityState = static_cast<int32>(state);
    }
}

// 반복 behavior·길이 duration·완료 반응 response 호출이다.
SystemStateCall SstCall(int32 behavior, float duration,
                        int32 response = SystemInactiveComplete) noexcept {
    SystemStateCall call;
    call.loopBehavior = behavior;
    call.loopDuration = duration;
    call.inactiveResponse = response;
    return call;
}

// 시험 엔진 값이다: 프레임 current의 DeltaTime·소유자 요청 상태·살아 있는 이미터 수, 사슬 golden
// 이미터의 입자 수(numParticles), 이미터 생성 수 배율 1.
struct SstEngine {
    const SstFrame* frames;
    const usize& current;
    const int32* numParticles = nullptr;

    uint32 operator()(PlumeUniformSourceKind kind, StringView name,
                      uint32 component) const noexcept {
        const SstFrame& frame = frames[current];
        if (kind == PlumeUniformSourceKind::Engine && component == 0) {
            if (name == "Engine.DeltaTime") {
                return pct::FloatBits(frame.engine.deltaTime);
            }

            if (name == "Engine.Owner.ExecutionState") {
                return static_cast<uint32>(frame.engine.ownerState);
            }

            if (name == "Engine.System.NumEmittersAlive") {
                return static_cast<uint32>(frame.emittersAlive);
            }

            if (name == "Engine.Emitter.NumParticles" && numParticles != nullptr) {
                return static_cast<uint32>(numParticles[current]);
            }

            if (name == "Engine.Emitter.SpawnCountScale") {
                return pct::FloatBits(1.0f);
            }
        }

        return BenchValues(kind, name, component);
    }
};

// 모듈 입력 덮기다: 기본값과 다른 입력만 호출 앞 사슬 쓰기로 덮는다(Module.X는 호출 이름 별칭
// SystemState.X). varyLoopDuration이면 Loop Duration은 인스턴스 속성을 옮긴다.
void SstOverrides(BenchChain& update, const SstCase& test) noexcept {
    const SystemStateCall& call = test.call;
    const SystemStateCall base;
    if (test.varyLoopDuration) {
        update.Copy(SstLoopDurationInput, "SystemState.Loop Duration", "float");
    } else {
        BenchWriteFloatIfChanged(update, "SystemState.Loop Duration", call.loopDuration,
                                 base.loopDuration);
    }

    BenchWriteIntIfChanged(update, "SystemState.Loop Count", "int", call.loopCount, base.loopCount);
    BenchWriteFloatIfChanged(update, "SystemState.Loop Delay", call.loopDelay, base.loopDelay);
    BenchWriteBoolIfChanged(update, "SystemState.Delay First Loop Only", call.delayFirstLoopOnly,
                            base.delayFirstLoopOnly);
    BenchWriteBoolIfChanged(update, "SystemState.Recalculate Duration Each Loop",
                            call.recalculateDuration, base.recalculateDuration);
}

// static 핀 셋이다(defaultStatics면 저장 값 없음).
void SstStatics(const SstCase& test, BenchStaticValue (&out)[SstStaticCount]) noexcept {
    const SystemStateCall& call = test.call;
    const bool stored = !test.defaultStatics;
    out[0] = {"Loop Behavior", PlumeEmitterStateOptionsTypeName, call.loopBehavior, stored};
    out[1] = {"Inactive Response", PlumeSystemInactiveModeTypeName, call.inactiveResponse, stored};
    out[2] = {"UseLoopDelay", "bool", BenchBool(call.useLoopDelay), stored};
}

// 시스템 갱신 사슬에 System State(규모 판정 대역 → 덮기 → 호출 → probe 옮기기)를 넣는다.
void SstStateChain(BenchChain& update, const SstCase& test) noexcept {
    if (test.writeScalability) {
        update.Copy(SstScalabilityInput, "Transient.ScalabilityExecutionState",
                    PlumeExecutionStateTypeName);
    }

    SstOverrides(update, test);
    BenchStaticValue statics[SstStaticCount];
    SstStatics(test, statics);
    update.Then(BenchModuleCallStatics(update.doc, SstCallName,
                                       BenchEntry(PlumeEngineScriptSystemStateId),
                                       Span<const BenchStaticValue>(statics)));
    update.Copy("Transient.FirstFrame", SstFirstFrameProbe, "bool");
    update.Copy("Local.SystemState.LoopCountIncreased", SstIncreasedProbe, "bool");
}

// System State 시험 시스템이다: 시스템 생성은 실행 상태와 시험 입력 둘(Loop Duration·규모 판정
// 상태 — 경우가 쓰지 않으면 읽히지 않음)을 0으로 써 인스턴스 속성으로 만들고, 시스템 갱신은 System
// State 사슬 → EmitterRef다. System State가 쓰는 System. 속성의 첫 프레임 값은 생성 커밋 기본값
// 0이다(06.12.25절).
struct SstStateSystem {
    SstStateSystem(ModuleBench& bench, const SstCase& test) noexcept
        : system(
              bench.env, true, StringView(),
              {{SstLoopDurationInput, "float"}, {SstScalabilityInput, PlumeExecutionStateTypeName}},
              true),
          update(system.doc, system.updateMap) {
        SstStateChain(update, test);
        system.CloseUpdate(update.node, update.pin);
    }

    pct::SystemDoc system;
    BenchChain update;
};

// 프레임마다 본 실행 상태 결과다(경우가 의도한 전이를 지났는지 시험이 확인한다).
struct SstTrace {
    int32 states[SstMaxFrames] = {};
    int32 sources[SstMaxFrames] = {};
    int32 loopCounts[SstMaxFrames] = {};
    float durations[SstMaxFrames] = {};
    float loopedAges[SstMaxFrames] = {};
    float normalized[SstMaxFrames] = {};
    bool increased[SstMaxFrames] = {};
};

// 한 프레임의 System State 기대값을 run과 bit로 비교한다. values·trace를 이 프레임 값으로 둔다.
bool SstCompareFrame(pct::VmRun& run, const SstCase& test, usize frame, SystemStateValues& values,
                     SstTrace& trace) noexcept {
    const SstFrame& input = test.frame[frame];
    SystemStateCall frameCall = test.call;
    if (test.varyLoopDuration) {
        frameCall.loopDuration = input.loopDuration;
    }

    const SystemStateProbe probe = SystemStateStep(frameCall, input.engine, values);
    trace.states[frame] = values.execution.state;
    trace.sources[frame] = values.execution.source;
    trace.loopCounts[frame] = values.loopCount;
    trace.durations[frame] = values.currentLoopDuration;
    trace.loopedAges[frame] = values.loopedAge;
    trace.normalized[frame] = values.normalizedLoopAge;
    trace.increased[frame] = probe.loopCountIncreased;
    bool same = BenchColumnFloatIs(run, SstLabel, SstAgeName, values.age, frame);
    same = BenchColumnFloatIs(run, SstLabel, SstLoopedAgeName, values.loopedAge, frame) && same;
    same = BenchColumnFloatIs(run, SstLabel, SstNormalizedName, values.normalizedLoopAge, frame) &&
           same;
    same = BenchColumnIntIs(run, SstLabel, SstLoopCountName, values.loopCount, frame) && same;
    same = BenchColumnFloatIs(run, SstLabel, SstDurationName, values.currentLoopDuration, frame) &&
           same;
    same = BenchColumnFloatIs(run, SstLabel, SstDelayName, values.currentLoopDelay, frame,
                              test.call.useLoopDelay) &&
           same;
    same = BenchColumnIntIs(run, SstLabel, SstStateName, values.execution.state, frame) && same;
    same = BenchColumnIntIs(run, SstLabel, SstSourceName, values.execution.source, frame) && same;
    same = BenchColumnIntIs(run, SstLabel, SstCompleteName, BenchBool(values.completeOnInactive),
                            frame) &&
           same;
    same =
        BenchColumnIntIs(run, SstLabel, SstFirstFrameProbe, BenchBool(probe.firstFrame), frame) &&
        same;
    same = BenchColumnIntIs(run, SstLabel, SstIncreasedProbe, BenchBool(probe.loopCountIncreased),
                            frame) &&
           same;
    return same;
}

// 프레임 frame의 시험 입력 열을 고친다(Loop Duration·규모 판정 상태 — 경우가 읽는 것만).
void SstPrepare(const SstCase& test, usize frame, pct::VmRun& run) noexcept {
    const usize row = pct::DataRunInstanceRow;
    if (test.varyLoopDuration) {
        run.SetFloat(SstLoopDurationInput, 0, row, test.frame[frame].loopDuration);
    }

    if (test.writeScalability) {
        run.SetInt(SstScalabilityInput, 0, row, test.frame[frame].engine.scalabilityState);
    }
}

// 경우 하나를 컴파일해 프레임마다 기대값과 bit로 비교한다. trace에 기대 실행 상태·출처를 적는다.
void SstCheck(ModuleBench& bench, const SstCase& test, SstTrace& trace) noexcept {
    pct::Need(test.frames <= SstMaxFrames, "system state case has too many frames");
    SstStateSystem ss(bench, test);
    SstPassEmitter emitter(bench);
    BenchCompile compiled(bench, ss.system, emitter.Emitters());
    if (!compiled.succeeded || !compiled.messages.IsEmpty()) {
        compiled.PrintMessages();
    }

    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());

    usize current = 0;
    const SstEngine engine{test.frame, current};
    SystemStateValues values;
    bool same = true;
    usize visited = 0;
    const auto prepare = [&](usize frame, pct::VmRun& run) noexcept {
        current = frame;
        SstPrepare(test, frame, run);
    };
    const auto visit = [&](usize frame, pct::VmRun& run) noexcept {
        visited = frame + 1;
        same = SstCompareFrame(run, test, frame, values, trace) && same;
    };

    BenchSystemFrames(compiled.data, engine, test.frames, prepare, visit);
    CHECK(same);
    CHECK(visited == test.frames);
}

void SstCheck(ModuleBench& bench, const SstCase& test) noexcept {
    SstTrace trace;
    SstCheck(bench, test, trace);
}

// trace의 실행 상태가 프레임 frame에 state(출처 source)인가.
bool SstAt(const SstTrace& trace, usize frame, PlumeExecutionState state,
           PlumeExecutionStateSource source) noexcept {
    return trace.states[frame] == static_cast<int32>(state) &&
           trace.sources[frame] == static_cast<int32>(source);
}

// ---- 사슬 golden ----

// 사슬 golden의 이미터 값이다: Spawn Burst(Spawn Time 0.5·Spawn Count 4), dt 1/8(Age − dt가
// float로 정확해 창 경계가 정확하다).
constexpr float SstChainDelta = 0.125f;
// 사슬 지연 경우의 Loop Delay다(dt의 정수 배 — 창 경계가 정확하다).
constexpr float SstChainDelay = 0.25f;
constexpr float SstBurstTime = 0.5f;
constexpr int32 SstBurstCount = 4;
constexpr usize SstEmitterStaticCount = 9;
constexpr StringView SstBurstInfo = "A.SpawnBurst_Instantaneous.SpawnBurst";
constexpr StringView SstEmitterFirstFrame = "A.ProbeFirstFrame";
constexpr uint32 SstInfoCount = 0;
constexpr uint32 SstInfoStart = 0;

// 사슬 golden 이미터다: 이미터 갱신이 Emitter State(static 아홉 기본 — System 수명 주기·규모
// 판정) → FirstFrame probe → Spawn Burst Instantaneous 차례다.
struct SstChainEmitter {
    explicit SstChainEmitter(ModuleBench& bench) noexcept
        : emitter(bench.env), update(emitter.doc, emitter.map) {
        BenchStaticValue statics[SstEmitterStaticCount] = {
            {"Life Cycle Mode", PlumeEmitterLifeCycleModeTypeName, 0, false},
            {"Scalability Mode", PlumeEmitterScalabilityModeLimitedTypeName, 0, false},
            {"Loop Behavior", PlumeEmitterStateOptionsTypeName, 0, false},
            {"Loop Duration Mode", PlumeInfiniteLoopDurationTypeName, 0, false},
            {"Inactive Response", PlumeInactiveModeTypeName, 0, false},
            {"UseLoopDelay", "bool", 0, false},
            {"Enable Distance Culling", "bool", 0, false},
            {"Enable Visibility Culling", "bool", 0, false},
            {"Scale Spawn Count", "bool", 0, false}};
        update.Then(BenchModuleCallStatics(emitter.doc, "EmitterState",
                                           BenchEntry(PlumeEngineScriptEmitterStateId),
                                           Span<const BenchStaticValue>(statics)));
        update.Copy("Transient.FirstFrame", "Emitter.ProbeFirstFrame", "bool");
        update.Write("SpawnBurst_Instantaneous.Spawn Count", "int", pct::IntBytes({SstBurstCount}));
        update.Write("SpawnBurst_Instantaneous.Spawn Time", "float",
                     pct::FloatBytes({SstBurstTime}));
        update.Then(
            BenchModuleCall(emitter.doc, "SpawnBurst_Instantaneous",
                            BenchEntry(PlumeEngineScriptSpawnBurst_InstantaneousId),
                            {{"Use Spawn Probability", false}, {"UseLoopCountLimit", false}}));
        emitter.Pass(emitter.emitterSpawn);
        update.End(emitter.emitterUpdate);
        emitter.Pass(emitter.particleSpawn);
        emitter.Pass(emitter.particleUpdate);
        entries[0] = emitter.Entry(0, pct::SystemEmitterA);
    }

    Span<const PlumeSystemCompileEmitter> Emitters() const noexcept {
        return Span<const PlumeSystemCompileEmitter>(entries);
    }

    pct::SystemEmitterDoc emitter;
    BenchChain update;
    PlumeSystemCompileEmitter entries[1];
};

// 사슬 golden 결과다(프레임마다 이미터 실행 상태와 버스트 수).
struct SstChainTrace {
    int32 emitterStates[SstMaxFrames] = {};
    int32 emitterSources[SstMaxFrames] = {};
    int32 bursts[SstMaxFrames] = {};
};

// 사슬의 이미터 값 a가 System 값 b와 bit로 같은가. 다르면 stderr에 적는다.
bool SstSameBits(float a, float b, const char* name, usize frame) noexcept {
    if (pct::FloatBits(a) == pct::FloatBits(b)) {
        return true;
    }

    fprintf(stderr, "system state chain %s frame %u: emitter %.9g system %.9g\n", name,
            static_cast<uint32>(frame), a, b);
    return false;
}

// 사슬 한 경우다: 시스템은 test(System State), 이미터 입자 수는 프레임마다 particles.
void SstChainCheck(ModuleBench& bench, const SstCase& test, const int32 (&particles)[SstMaxFrames],
                   SstChainTrace& chain) noexcept {
    pct::Need(test.frames <= SstMaxFrames, "system state chain has too many frames");
    SstStateSystem ss(bench, test);
    SstChainEmitter emitter(bench);
    BenchCompile compiled(bench, ss.system, emitter.Emitters());
    // 지연 없는 System State는 System.CurrentLoopDelay를 쓰지 않는데 Emitter State(System 수명
    // 주기)가 읽는다 — 근원 없는 읽기 Warning 하나다(PUD83, UE는 0으로 조용히 읽음). 지연을 쓰면
    // 메시지가 없다.
    CHECK(PlumeCompileMessageSeverity(PlumeCompileMessageCode::ParameterNotProvided) ==
          PlumeCompileSeverity::Warning);
    const bool expected =
        test.call.useLoopDelay
            ? compiled.messages.IsEmpty()
            : compiled.messages.Size() == 1 &&
                  compiled.messages[0] == PlumeCompileMessageCode::ParameterNotProvided &&
                  compiled.subjects[0].View() == SstDelayName;
    if (!compiled.succeeded || !expected) {
        compiled.PrintMessages();
    }

    REQUIRE(compiled.succeeded);
    CHECK(expected);

    usize current = 0;
    const SstEngine engine{test.frame, current, particles};
    SystemStateValues values;
    EmitterStateValues emitterValues;
    SstTrace trace;
    bool same = true;
    usize visited = 0;
    const auto prepare = [&](usize frame, pct::VmRun& run) noexcept {
        current = frame;
        SstPrepare(test, frame, run);
    };
    const auto visit = [&](usize frame, pct::VmRun& run) noexcept {
        visited = frame + 1;
        same = SstCompareFrame(run, test, frame, values, trace) && same;
        EmitterStateEngine emitterEngine;
        emitterEngine.deltaTime = test.frame[frame].engine.deltaTime;
        emitterEngine.numParticles = particles[frame];
        const EmitterStateProbe probe = EmitterStateStep(
            EmitterStateCall{}, SystemStateForEmitter(values), emitterEngine, emitterValues);
        chain.emitterStates[frame] = emitterValues.execution.state;
        chain.emitterSources[frame] = emitterValues.execution.source;
        // 이미터 값은 같은 프레임 System 값과 bit로 같다(System 수명 주기 — 지연은 쓰지 않으면 0).
        same = SstSameBits(emitterValues.age, values.age, "Age", frame) && same;
        same = SstSameBits(emitterValues.loopedAge, values.loopedAge, "LoopedAge", frame) && same;
        same = SstSameBits(emitterValues.normalizedLoopAge, values.normalizedLoopAge,
                           "NormalizedLoopAge", frame) &&
               same;
        same = SstSameBits(emitterValues.currentLoopDuration, values.currentLoopDuration,
                           "CurrentLoopDuration", frame) &&
               same;
        same = SstSameBits(emitterValues.currentLoopDelay, values.currentLoopDelay,
                           "CurrentLoopDelay", frame) &&
               same;
        if (emitterValues.loopCount != values.loopCount) {
            fprintf(stderr, "system state chain LoopCount frame %u: emitter %d system %d\n",
                    static_cast<uint32>(frame), emitterValues.loopCount, values.loopCount);
            same = false;
        }

        same = BenchInstanceFloatIs(run, SstLabel, "A.Age", emitterValues.age, frame) && same;
        same = BenchInstanceFloatIs(run, SstLabel, "A.LoopedAge", emitterValues.loopedAge, frame) &&
               same;
        same = BenchInstanceFloatIs(run, SstLabel, "A.NormalizedLoopAge",
                                    emitterValues.normalizedLoopAge, frame) &&
               same;
        same = BenchInstanceIntIs(run, SstLabel, "A.LoopCount", emitterValues.loopCount, frame) &&
               same;
        same = BenchInstanceFloatIs(run, SstLabel, "A.CurrentLoopDuration",
                                    emitterValues.currentLoopDuration, frame) &&
               same;
        same = BenchInstanceFloatIs(run, SstLabel, "A.CurrentLoopDelay",
                                    emitterValues.currentLoopDelay, frame) &&
               same;
        same = BenchInstanceIntIs(run, SstLabel, "A.ExecutionState", emitterValues.execution.state,
                                  frame) &&
               same;
        same = BenchInstanceIntIs(run, SstLabel, "A.ExecutionStateSource",
                                  emitterValues.execution.source, frame) &&
               same;
        same = BenchInstanceIntIs(run, SstLabel, SstEmitterFirstFrame, BenchBool(probe.firstFrame),
                                  frame) &&
               same;

        EmitterFrame spawnFrame;
        spawnFrame.deltaTime = emitterEngine.deltaTime;
        spawnFrame.loopedAge = emitterValues.loopedAge;
        spawnFrame.loopCount = emitterValues.loopCount;
        SpawnBurstCall burst;
        burst.count = SstBurstCount;
        burst.time = SstBurstTime;
        const EmitterSpawnResult result = SpawnBurstStep(burst, spawnFrame);
        chain.bursts[frame] = result.info.count;
        const int32 count = run.OutInt(SstBurstInfo, SstInfoCount, pct::DataRunInstanceRow);
        const float start = run.OutFloat(SstBurstInfo, SstInfoStart, pct::DataRunInstanceRow);
        if (count != result.info.count ||
            pct::FloatBits(start) != pct::FloatBits(result.info.interpStartDt)) {
            fprintf(stderr, "system state chain burst frame %u: (%d, %.9g) expected (%d, %.9g)\n",
                    static_cast<uint32>(frame), count, start, result.info.count,
                    result.info.interpStartDt);
            same = false;
        }
    };

    BenchSystemFrames(compiled.data, engine, test.frames, prepare, visit);
    CHECK(same);
    CHECK(visited == test.frames);
}

// 사슬 경우다: dt 1/8, 입자 하나.
SstCase SstChainCase(const SystemStateCall& call, usize frames) noexcept {
    SstCase test = SstCaseOf(call);
    test.frames = frames;
    for (SstFrame& frame : test.frame) {
        frame.engine.deltaTime = SstChainDelta;
    }

    return test;
}

// 모든 프레임 입자 수 count다.
void SstParticles(int32 (&particles)[SstMaxFrames], int32 count, usize first = 0) noexcept {
    for (usize frame = first; frame < SstMaxFrames; ++frame) {
        particles[frame] = count;
    }
}

} // namespace

// 800행 전수: 지금 출처보다 낮은 출처는 바꾸지 못하고, 조건 거짓이면 그대로다. 끝난 상태
// (Complete·Disabled)도 출처만 맞으면 바뀌고 InactiveClear는 줄이지 않는다(Emitter Change State와
// 다름 — 그 행이 Emitter 식과 달라야 한다).
TEST(PlumeCook_SystemChangeStateExhaustive) {
    ModuleBench bench;
    REQUIRE(bench.ready && bench.ImportAll());
    SstChangeSystem ss(bench);
    SstPassEmitter emitter(bench);
    BenchCompile compiled(bench, ss.system, emitter.Emitters());
    if (!compiled.succeeded || !compiled.messages.IsEmpty()) {
        compiled.PrintMessages();
    }

    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());

    usize mismatches = 0;
    usize visited = 0;
    usize changed = 0;
    // Emitter 식과 다른 행의 두 범주다: 끝난 상태(Complete·Disabled)를 막지 않음, 잠든 상태에
    // InactiveClear를 Inactive로 줄이지 않음.
    usize endedOpen = 0;
    usize clearKept = 0;
    const auto prepare = [&](usize frame, pct::VmRun& run) noexcept {
        const ExecutionChangeRow row = ExecutionChangeRowOf(frame);
        const usize at = pct::DataRunInstanceRow;
        run.SetInt(SstStateName, 0, at, row.current.state);
        run.SetInt(SstSourceName, 0, at, row.current.source);
        run.SetInt(SstNewStateName, 0, at, row.newState);
        run.SetInt(SstConditionName, 0, at, BenchBool(row.condition));
        run.SetInt(SstNewSourceName, 0, at, row.newSource);
    };
    const auto visit = [&](usize frame, pct::VmRun& run) noexcept {
        visited = frame + 1;
        const ExecutionChangeRow row = ExecutionChangeRowOf(frame);
        const EmitterExecution expected =
            SystemChangeStateStep(row.current, row.newState, row.condition, row.newSource);
        const EmitterExecution emitterRule =
            EmitterChangeStateStep(row.current, row.newState, row.condition, row.newSource);
        const bool moved =
            expected.state != row.current.state || expected.source != row.current.source;
        changed += moved ? 1 : 0;
        const bool differs =
            expected.state != emitterRule.state || expected.source != emitterRule.source;
        const bool ended = row.current.state == static_cast<int32>(PlumeExecutionState::Complete) ||
                           row.current.state == static_cast<int32>(PlumeExecutionState::Disabled);
        endedOpen += differs && ended ? 1 : 0;
        clearKept +=
            differs && !ended &&
                    expected.state == static_cast<int32>(PlumeExecutionState::InactiveClear)
                ? 1
                : 0;
        const int32 state = run.OutInt(SstStateName, 0, pct::DataRunInstanceRow);
        const int32 source = run.OutInt(SstSourceName, 0, pct::DataRunInstanceRow);
        if (state == expected.state && source == expected.source) {
            return;
        }

        if (mismatches < SstReportLimit) {
            fprintf(stderr,
                    "system change state row %u (state %d, source %d, new %d, condition %d, new "
                    "source %d): (%d, %d) expected (%d, %d)\n",
                    static_cast<uint32>(frame), row.current.state, row.current.source, row.newState,
                    row.condition ? 1 : 0, row.newSource, state, source, expected.state,
                    expected.source);
        }

        ++mismatches;
    };

    BenchSystemFrames(compiled.data, BenchValues, ExecutionChangeRows, prepare, visit);
    CHECK(visited == ExecutionChangeRows);
    CHECK(mismatches == 0);
    CHECK(changed > 0);
    CHECK(changed < ExecutionChangeRows);
    CHECK(endedOpen > 0);
    CHECK(clearKept > 0);
}

// 800행 한 번 실행(PU5a 8.15.6절 배포 모듈 증명): 전수 행을 인스턴스 행으로 펼치고 행마다 다른
// Engine.Owner.ExecutionState(인스턴스 매개변수)를 준다. 행마다 전수 시험과 같은 기대 결과다.
TEST(PlumeCook_SystemChangeStateOneBatch) {
    ModuleBench bench;
    REQUIRE(bench.ready && bench.ImportAll());
    SstChangeSystem ss(bench);
    SstPassEmitter emitter(bench);
    BenchCompile compiled(bench, ss.system, emitter.Emitters());
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());

    const PlumeCompiledSystemData& data = compiled.data;
    const auto values = [](PlumeUniformSourceKind kind, StringView name, uint32 component, int32,
                           usize row) noexcept -> uint32 {
        if (kind == PlumeUniformSourceKind::Engine && component == 0 &&
            name == "Engine.Owner.ExecutionState") {
            return static_cast<uint32>(row % SstOwnerStates);
        }

        return BenchValues(kind, name, component);
    };
    pct::DataRun spawn(data.systemSpawn, data.instanceLayout, ExecutionChangeRows);
    pct::DataRunFill(spawn, data, nullptr, values);
    spawn.Execute();
    pct::DataRun run(data.systemUpdate, data.instanceLayout, ExecutionChangeRows);
    pct::VmRunCarry(spawn, run, data.instanceLayout, ExecutionChangeRows);
    for (usize at = 0; at < ExecutionChangeRows; ++at) {
        const ExecutionChangeRow row = ExecutionChangeRowOf(at);
        run.SetInt(SstStateName, 0, at, row.current.state);
        run.SetInt(SstSourceName, 0, at, row.current.source);
        run.SetInt(SstNewStateName, 0, at, row.newState);
        run.SetInt(SstConditionName, 0, at, BenchBool(row.condition));
        run.SetInt(SstNewSourceName, 0, at, row.newSource);
    }

    pct::DataRunFill(run, data, nullptr, values);
    run.Execute();
    usize mismatches = 0;
    for (usize at = 0; at < ExecutionChangeRows; ++at) {
        const ExecutionChangeRow row = ExecutionChangeRowOf(at);
        const EmitterExecution expected =
            SystemChangeStateStep(row.current, row.newState, row.condition, row.newSource);
        const int32 state = run.OutInt(SstStateName, 0, at);
        const int32 source = run.OutInt(SstSourceName, 0, at);
        if (state == expected.state && source == expected.source) {
            continue;
        }

        if (mismatches < SstReportLimit) {
            fprintf(stderr, "system change state batch row %u: (%d, %d) expected (%d, %d)\n",
                    static_cast<uint32>(at), state, source, expected.state, expected.source);
        }

        ++mismatches;
    }

    CHECK(mismatches == 0);
}

// 여러 행 여러 프레임(PU5a 8.15.6절): 행마다 소유자 요청 상태가 다른 System State(Infinite·짧은
// 길이·Kill)를 한 실행으로 돌린다. 행마다 6.12.25절 기대 함수와 bit로 같다(실행 상태·출처·나이·
// 반복 나이·반복 수).
TEST(PlumeCook_SystemStateRowsOwner) {
    ModuleBench bench;
    REQUIRE(bench.ready && bench.ImportAll());
    SstCase cases[SstOwnerRows];
    for (usize row = 0; row < SstOwnerRows; ++row) {
        cases[row] = SstCaseOf(SstCall(EmitterLoopInfinite, SstShortLoop, SystemInactiveKill));
    }

    SstOwnerFrom(cases[1], 3, PlumeExecutionState::Inactive);
    SstOwnerFrom(cases[2], 2, PlumeExecutionState::InactiveClear);
    SstOwnerFrom(cases[3], 5, PlumeExecutionState::Inactive);
    SstOwnerFrom(cases[3], 7, PlumeExecutionState::Active);
    SstStateSystem ss(bench, cases[0]);
    SstPassEmitter emitter(bench);
    BenchCompile compiled(bench, ss.system, emitter.Emitters());
    if (!compiled.succeeded || !compiled.messages.IsEmpty()) {
        compiled.PrintMessages();
    }

    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());

    const PlumeCompiledSystemData& data = compiled.data;
    usize current = 0;
    const auto values = [&cases, &current](PlumeUniformSourceKind kind, StringView name,
                                           uint32 component, int32, usize row) noexcept {
        const SstEngine engine{cases[row].frame, current};
        return engine(kind, name, component);
    };
    pct::DataRun spawn(data.systemSpawn, data.instanceLayout, SstOwnerRows);
    pct::DataRunFill(spawn, data, nullptr, values);
    spawn.Execute();
    pct::DataRun even(data.systemUpdate, data.instanceLayout, SstOwnerRows);
    pct::DataRun odd(data.systemUpdate, data.instanceLayout, SstOwnerRows);
    pct::VmRun* previous = &spawn;
    SystemStateValues expected[SstOwnerRows];
    bool same = true;
    bool ownerSeen = false;
    for (usize frame = 0; frame < SstDefaultFrames; ++frame) {
        current = frame;
        pct::DataRun& run = frame % 2 == 0 ? even : odd;
        pct::VmRunCarry(*previous, run, data.instanceLayout, SstOwnerRows);
        pct::DataRunFill(run, data, nullptr, values);
        run.Execute();
        for (usize row = 0; row < SstOwnerRows; ++row) {
            SystemStateStep(cases[row].call, cases[row].frame[frame].engine, expected[row]);
            const SystemStateValues& want = expected[row];
            const bool rowSame =
                run.OutInt(SstStateName, 0, row) == want.execution.state &&
                run.OutInt(SstSourceName, 0, row) == want.execution.source &&
                run.OutInt(SstLoopCountName, 0, row) == want.loopCount &&
                pct::FloatBits(run.OutFloat(SstAgeName, 0, row)) == pct::FloatBits(want.age) &&
                pct::FloatBits(run.OutFloat(SstLoopedAgeName, 0, row)) ==
                    pct::FloatBits(want.loopedAge);
            if (!rowSame) {
                fprintf(stderr,
                        "system state rows frame %u row %u: state %d source %d expected %d %d\n",
                        static_cast<uint32>(frame), static_cast<uint32>(row),
                        run.OutInt(SstStateName, 0, row), run.OutInt(SstSourceName, 0, row),
                        want.execution.state, want.execution.source);
            }

            same = same && rowSame;
            ownerSeen = ownerSeen || want.execution.source ==
                                         static_cast<int32>(PlumeExecutionStateSource::Owner);
        }

        previous = &run;
    }

    CHECK(same);
    // 행마다 결과가 갈렸다(소유자 출처가 한 행 이상, 행 0은 끝까지 Active).
    CHECK(ownerSeen);
    CHECK(expected[0].execution.state == static_cast<int32>(PlumeExecutionState::Active));
    CHECK(expected[1].execution.state != expected[0].execution.state);
}

// 기본 호출(static 셋에 저장 값 없음 — 피호출 기본값 Infinite·Complete·지연 없음, 모듈 입력 덮기
// 없음): 첫 프레임 C = Loop Duration 기본값 5, 나이만 늘고 Active·Scalability, bCompleteOnInactive
// 참.
TEST(PlumeCook_SystemStateDefaultCall) {
    ModuleBench bench;
    REQUIRE(bench.ready && bench.ImportAll());
    SstCase test = SstCaseOf(SystemStateCall{});
    test.defaultStatics = true;
    SstTrace trace;
    SstCheck(bench, test, trace);
    CHECK(trace.durations[0] == SystemStateCall{}.loopDuration);
    CHECK(SstAt(trace, SstDefaultFrames - 1, PlumeExecutionState::Active,
                PlumeExecutionStateSource::Scalability));
}

// 반복: Infinite(지연 없음·지연·첫 반복만 지연), Multiple(Loop Count 3 — 세 번째 반복 프레임에
// Inactive, 그 앞은 Active), Once 지연 없음(a ≥ C 프레임에 Inactive·LoopedAge 0·LoopCount 0), Once
// 지연(반복 식 — LoopCount 1·Inactive), 한 프레임에 두 반복(n = 2), 첫 프레임 길이 하한.
TEST(PlumeCook_SystemStateLoops) {
    ModuleBench bench;
    REQUIRE(bench.ready && bench.ImportAll());
    SstCheck(bench, SstCaseOf(SstCall(EmitterLoopInfinite, SstShortLoop)));

    for (const bool firstOnly : {false, true}) {
        SystemStateCall delayed = SstCall(EmitterLoopInfinite, SstShortLoop);
        delayed.useLoopDelay = true;
        delayed.loopDelay = SstLoopDelay;
        delayed.delayFirstLoopOnly = firstOnly;
        SstCase test = SstCaseOf(delayed);
        test.frames = SstMaxFrames;
        SstTrace waited;
        SstCheck(bench, test, waited);
        // 지연 중(프레임 0 — LoopedAge = −0.1 + 0.0731)에는 NormalizedLoopAge가 음수다. 두 번째
        // 반복이 시작하는 프레임의 LoopedAge는 지연을 다시 빼면 음수, 첫 반복만 지연이면 0
        // 이상이다.
        CHECK(waited.normalized[0] < 0.0f);
        usize next = 0;
        while (next < test.frames && !waited.increased[next]) {
            ++next;
        }

        REQUIRE(next < test.frames);
        CHECK(firstOnly ? waited.loopedAges[next] >= 0.0f : waited.loopedAges[next] < 0.0f);
    }

    SystemStateCall multiple = SstCall(EmitterLoopMultiple, 0.15f);
    multiple.loopCount = 3;
    SstCase repeated = SstCaseOf(multiple);
    repeated.frames = SstMaxFrames;
    SstTrace trace;
    SstCheck(bench, repeated, trace);
    usize third = 0;
    while (third < repeated.frames && trace.loopCounts[third] < multiple.loopCount) {
        ++third;
    }

    REQUIRE(third > 0);
    REQUIRE(third < repeated.frames);
    CHECK(SstAt(trace, third - 1, PlumeExecutionState::Active,
                PlumeExecutionStateSource::Scalability));
    CHECK(SstAt(trace, third, PlumeExecutionState::Inactive, PlumeExecutionStateSource::Internal));

    SstTrace once;
    SstCheck(bench, SstCaseOf(SstCall(EmitterLoopOnce, 0.2f)), once);
    CHECK(SstAt(once, 1, PlumeExecutionState::Active, PlumeExecutionStateSource::Scalability));
    CHECK(SstAt(once, 2, PlumeExecutionState::Inactive, PlumeExecutionStateSource::Internal));
    CHECK(once.loopCounts[2] == 0);

    SystemStateCall onceDelayed = SstCall(EmitterLoopOnce, 0.2f);
    onceDelayed.useLoopDelay = true;
    onceDelayed.loopDelay = SstLoopDelay;
    SstTrace delayedOnce;
    SstCheck(bench, SstCaseOf(onceDelayed), delayedOnce);
    // a = −0.1 + 0.0731 × (k + 1)이 0.2를 넘는 프레임 4에 첫 반복이 끝난다(뒤에도 반복 식은 돈다).
    CHECK(delayedOnce.loopCounts[3] == 0);
    CHECK(
        SstAt(delayedOnce, 3, PlumeExecutionState::Active, PlumeExecutionStateSource::Scalability));
    CHECK(delayedOnce.loopCounts[4] == 1);
    CHECK(
        SstAt(delayedOnce, 4, PlumeExecutionState::Inactive, PlumeExecutionStateSource::Internal));

    SystemStateCall multipleDelayed = SstCall(EmitterLoopMultiple, 0.15f);
    multipleDelayed.loopCount = 2;
    multipleDelayed.useLoopDelay = true;
    multipleDelayed.loopDelay = SstLoopDelay;
    SstCase delayedRepeat = SstCaseOf(multipleDelayed);
    delayedRepeat.frames = SstMaxFrames;
    SstTrace delayedMultiple;
    SstCheck(bench, delayedRepeat, delayedMultiple);
    CHECK(SstAt(delayedMultiple, SstMaxFrames - 1, PlumeExecutionState::Inactive,
                PlumeExecutionStateSource::Internal));

    // Once ∧ Loop Duration 0: 첫 프레임(dt 0.01 — a < 0.016667)의 C는 하한이고 반복이 없다. 첫
    // 반복(프레임 1) 뒤 C = 0이라 그 뒤 프레임마다 a ≥ 0이 참이다.
    SstCase zeroLength = SstCaseOf(SstCall(EmitterLoopOnce, 0.0f));
    zeroLength.frame[0].engine.deltaTime = 0.01f;
    SstTrace zero;
    SstCheck(bench, zeroLength, zero);
    CHECK(zero.durations[0] == EmitterMinLoopDuration);
    CHECK(!zero.increased[0]);
    CHECK(zero.increased[1]);
    CHECK(zero.durations[1] == 0.0f);
    CHECK(zero.increased[SstDefaultFrames - 1]);

    SstCase twice = SstCaseOf(SstCall(EmitterLoopInfinite, 0.03f));
    SstTrace jumps;
    SstCheck(bench, twice, jumps);
    CHECK(jumps.loopCounts[0] == 2);

    SstTrace floor;
    SstCheck(bench, SstCaseOf(SstCall(EmitterLoopInfinite, 0.001f)), floor);
    CHECK(floor.durations[0] == EmitterMinLoopDuration);
}

// 다시 계산: Recalculate Duration Each Loop 참·거짓 × 지연 없음·지연에 프레임 3부터 Loop Duration
// 0.35. 참이면 하한 0.016667 아래 값(0.01)도 그대로 C가 된다(첫 프레임만 하한 — Emitter State와
// 다름).
TEST(PlumeCook_SystemStateRecalculate) {
    ModuleBench bench;
    REQUIRE(bench.ready && bench.ImportAll());
    for (const bool recalculate : {false, true}) {
        for (const bool delay : {false, true}) {
            SystemStateCall call = SstCall(EmitterLoopInfinite, 0.2f);
            call.recalculateDuration = recalculate;
            call.useLoopDelay = delay;
            call.loopDelay = delay ? 0.05f : 0.0f;
            SstCase test = SstCaseOf(call);
            test.frames = SstMaxFrames;
            test.varyLoopDuration = true;
            for (usize frame = 3; frame < SstMaxFrames; ++frame) {
                test.frame[frame].loopDuration = 0.35f;
            }

            SstTrace trace;
            SstCheck(bench, test, trace);
            CHECK(trace.durations[SstMaxFrames - 1] == (recalculate ? 0.35f : 0.2f));
        }
    }

    SystemStateCall tiny = SstCall(EmitterLoopInfinite, 0.1f);
    tiny.recalculateDuration = true;
    SstCase shrink = SstCaseOf(tiny);
    shrink.varyLoopDuration = true;
    for (usize frame = 1; frame < SstMaxFrames; ++frame) {
        shrink.frame[frame].loopDuration = 0.01f;
    }

    SstTrace trace;
    SstCheck(bench, shrink, trace);
    CHECK(trace.durations[0] == 0.1f);
    CHECK(trace.durations[shrink.frames - 1] == 0.01f);

    // Once는 플래그를 보지 않는다: 거짓이어도 반복(프레임 2 — a ≥ 0.2) 뒤 C가 새 값 0.01이다.
    SstCase once = SstCaseOf(SstCall(EmitterLoopOnce, 0.2f));
    once.varyLoopDuration = true;
    for (usize frame = 1; frame < SstMaxFrames; ++frame) {
        once.frame[frame].loopDuration = 0.01f;
    }

    SstTrace onceTrace;
    SstCheck(bench, once, onceTrace);
    CHECK(onceTrace.durations[1] == 0.2f);
    CHECK(onceTrace.durations[2] == 0.01f);
}

// 완료 반응: Complete는 Once가 끝난 뒤 여러 프레임 Inactive(Internal)로 남고 bCompleteOnInactive
// 참, Kill은 끝나는 프레임에 바로 Complete(InternalCompletion)·bCompleteOnInactive 거짓. Multiple
// Kill도 같은 프레임에 Complete.
TEST(PlumeCook_SystemStateInactiveResponse) {
    ModuleBench bench;
    REQUIRE(bench.ready && bench.ImportAll());
    SstTrace complete;
    SstCheck(bench, SstCaseOf(SstCall(EmitterLoopOnce, 0.2f, SystemInactiveComplete)), complete);
    CHECK(SstAt(complete, 2, PlumeExecutionState::Inactive, PlumeExecutionStateSource::Internal));
    CHECK(SstAt(complete, SstDefaultFrames - 1, PlumeExecutionState::Inactive,
                PlumeExecutionStateSource::Internal));

    SstTrace kill;
    SstCheck(bench, SstCaseOf(SstCall(EmitterLoopOnce, 0.2f, SystemInactiveKill)), kill);
    CHECK(SstAt(kill, 1, PlumeExecutionState::Active, PlumeExecutionStateSource::Scalability));
    CHECK(SstAt(kill, 2, PlumeExecutionState::Complete,
                PlumeExecutionStateSource::InternalCompletion));

    SystemStateCall multiple = SstCall(EmitterLoopMultiple, 0.15f, SystemInactiveKill);
    multiple.loopCount = 2;
    SstTrace multipleKill;
    SstCheck(bench, SstCaseOf(multiple), multipleKill);
    // 반복은 프레임 2·4(a = 0.0731 × 3 ≥ 0.15, 0.0693 + 0.0731 × 2 ≥ 0.15)다.
    CHECK(multipleKill.loopCounts[2] == 1);
    CHECK(SstAt(multipleKill, 3, PlumeExecutionState::Active,
                PlumeExecutionStateSource::Scalability));
    CHECK(SstAt(multipleKill, 4, PlumeExecutionState::Complete,
                PlumeExecutionStateSource::InternalCompletion));
}

// 소유자: 프레임 3부터 소유자 Inactive → 3에 Inactive(Owner), Kill이면 4에 Complete, Complete
// 반응이면 Inactive로 남음. 프레임 6부터 소유자가 다시 Active여도 Inactive(Owner)로 남는다(규모
// 판정 호출도 막힘). InactiveClear → InactiveClear(Owner). Kill로 Complete가 된 뒤(Once — 프레임
// 2)의 소유자 Inactive는 막힘.
TEST(PlumeCook_SystemStateOwner) {
    ModuleBench bench;
    REQUIRE(bench.ready && bench.ImportAll());
    for (const int32 response : {SystemInactiveComplete, SystemInactiveKill}) {
        SstCase test = SstCaseOf(SstCall(EmitterLoopInfinite, SstShortLoop, response));
        SstOwnerFrom(test, 3, PlumeExecutionState::Inactive);
        SstOwnerFrom(test, 6, PlumeExecutionState::Active);
        SstTrace trace;
        SstCheck(bench, test, trace);
        CHECK(SstAt(trace, 2, PlumeExecutionState::Active, PlumeExecutionStateSource::Scalability));
        CHECK(SstAt(trace, 3, PlumeExecutionState::Inactive, PlumeExecutionStateSource::Owner));
        if (response == SystemInactiveKill) {
            CHECK(SstAt(trace, 4, PlumeExecutionState::Complete,
                        PlumeExecutionStateSource::InternalCompletion));
        } else {
            CHECK(SstAt(trace, SstDefaultFrames - 1, PlumeExecutionState::Inactive,
                        PlumeExecutionStateSource::Owner));
        }
    }

    SstCase clear = SstCaseOf(SstCall(EmitterLoopInfinite, SstShortLoop));
    SstOwnerFrom(clear, 3, PlumeExecutionState::InactiveClear);
    SstTrace cleared;
    SstCheck(bench, clear, cleared);
    CHECK(SstAt(cleared, 3, PlumeExecutionState::InactiveClear, PlumeExecutionStateSource::Owner));

    SstCase late = SstCaseOf(SstCall(EmitterLoopOnce, 0.2f, SystemInactiveKill));
    SstOwnerFrom(late, 4, PlumeExecutionState::Inactive);
    SstTrace blocked;
    SstCheck(bench, late, blocked);
    CHECK(SstAt(blocked, SstDefaultFrames - 1, PlumeExecutionState::Complete,
                PlumeExecutionStateSource::InternalCompletion));
}

// 규모 판정(System Scalability 대역 — 호출 앞 사슬이 Transient.ScalabilityExecutionState를 씀):
// 프레임 2–4 Inactive면 Inactive(Scalability)이고 Kill이어도 Complete가 아니며, 5부터 Active면
// 돌아온다. 그 사이 소유자 Inactive(프레임 3)가 오면 Owner가 이기고 돌아오지 않는다. Once
// 끝(프레임 2 — Internal) 뒤의 규모 판정 Inactive·Active는 막힌다.
TEST(PlumeCook_SystemStateScalability) {
    ModuleBench bench;
    REQUIRE(bench.ready && bench.ImportAll());
    SstCase sleep = SstCaseOf(SstCall(EmitterLoopInfinite, SstShortLoop, SystemInactiveKill));
    SstScalabilityFrom(sleep, 2, PlumeExecutionState::Inactive);
    SstScalabilityFrom(sleep, 5, PlumeExecutionState::Active);
    SstTrace slept;
    SstCheck(bench, sleep, slept);
    CHECK(SstAt(slept, 1, PlumeExecutionState::Active, PlumeExecutionStateSource::Scalability));
    CHECK(SstAt(slept, 2, PlumeExecutionState::Inactive, PlumeExecutionStateSource::Scalability));
    CHECK(SstAt(slept, 4, PlumeExecutionState::Inactive, PlumeExecutionStateSource::Scalability));
    CHECK(SstAt(slept, 5, PlumeExecutionState::Active, PlumeExecutionStateSource::Scalability));

    SstCase owned = SstCaseOf(SstCall(EmitterLoopInfinite, SstShortLoop));
    SstScalabilityFrom(owned, 2, PlumeExecutionState::Inactive);
    SstScalabilityFrom(owned, 5, PlumeExecutionState::Active);
    SstOwnerFrom(owned, 3, PlumeExecutionState::Inactive);
    SstTrace ownerWins;
    SstCheck(bench, owned, ownerWins);
    CHECK(SstAt(ownerWins, 3, PlumeExecutionState::Inactive, PlumeExecutionStateSource::Owner));
    CHECK(SstAt(ownerWins, SstDefaultFrames - 1, PlumeExecutionState::Inactive,
                PlumeExecutionStateSource::Owner));

    // 규모 판정으로 잠든 동안(프레임 1부터) Once가 끝나면(프레임 2) 출처가 Internal로 올라가고, 그
    // 뒤 규모 판정 Active(프레임 5부터)는 막힌다. Kill이면 그 프레임에 Complete다.
    for (const int32 response : {SystemInactiveComplete, SystemInactiveKill}) {
        SstCase ended = SstCaseOf(SstCall(EmitterLoopOnce, 0.2f, response));
        SstScalabilityFrom(ended, 1, PlumeExecutionState::Inactive);
        SstScalabilityFrom(ended, 5, PlumeExecutionState::Active);
        SstTrace internal;
        SstCheck(bench, ended, internal);
        CHECK(SstAt(internal, 1, PlumeExecutionState::Inactive,
                    PlumeExecutionStateSource::Scalability));
        if (response == SystemInactiveKill) {
            CHECK(SstAt(internal, 2, PlumeExecutionState::Complete,
                        PlumeExecutionStateSource::InternalCompletion));
        } else {
            CHECK(SstAt(internal, 2, PlumeExecutionState::Inactive,
                        PlumeExecutionStateSource::Internal));
            CHECK(SstAt(internal, SstDefaultFrames - 1, PlumeExecutionState::Inactive,
                        PlumeExecutionStateSource::Internal));
        }
    }
}

// 죽은 가지: Engine.System.NumEmittersAlive를 프레임마다 0·3으로 바꿔도 결과가 그 값을 받지 않는
// 기대 함수와 같다(Kill — 완료 조건 쪽 LogicAnd가 이어지지 않음).
TEST(PlumeCook_SystemStateDeadBranch) {
    ModuleBench bench;
    REQUIRE(bench.ready && bench.ImportAll());
    SstCase test = SstCaseOf(SstCall(EmitterLoopInfinite, SstShortLoop, SystemInactiveKill));
    for (usize frame = 0; frame < SstMaxFrames; ++frame) {
        test.frame[frame].emittersAlive = frame % 2 == 0 ? 0 : SstEmittersAlive;
    }

    SstOwnerFrom(test, 5, PlumeExecutionState::Inactive);
    SstCheck(bench, test);
}

// 사슬 golden: System State(Infinite·Loop Duration 1) + Emitter State(System 수명 주기) + Spawn
// Burst(Spawn Time 0.5·Count 4) — 이미터 값이 같은 프레임 System 값과 같고, FirstFrame은 0
// 프레임만, 버스트는 반복마다 한 번(LoopedAge 0.625 — 프레임 4·12, 20프레임에 두 번). 소유자
// 비활성(프레임 13): Kill이면 이미터도 13에 Complete, Complete 반응이면 입자가 0이 되는
// 프레임(16)에 Complete. Multiple(Loop Count 2)·Kill이면 시스템과 이미터가 두 번째 반복 프레임에
// 함께 Complete.
TEST(PlumeCook_SystemStateEmitterChain) {
    ModuleBench bench;
    REQUIRE(bench.ready && bench.ImportAll());
    int32 particles[SstMaxFrames] = {};
    SstParticles(particles, 1);
    SstChainTrace loops;
    SstChainCheck(bench, SstChainCase(SstCall(EmitterLoopInfinite, 1.0f), SstMaxFrames), particles,
                  loops);
    usize bursts = 0;
    for (usize frame = 0; frame < SstMaxFrames; ++frame) {
        bursts += loops.bursts[frame] == SstBurstCount ? 1 : 0;
    }

    CHECK(loops.bursts[4] == SstBurstCount);
    CHECK(loops.bursts[12] == SstBurstCount);
    CHECK(bursts == 2);

    // 지연(Loop Delay 0.25, 반복마다): LoopedAge = 0.125 × (k − 1)이라 버스트가 프레임 6,
    // 반복(프레임 9 — a = 1.0) 뒤 지연을 다시 빼 프레임 16이다. 이미터의 CurrentLoopDelay도 System
    // 값과 같다.
    SystemStateCall delayed = SstCall(EmitterLoopInfinite, 1.0f);
    delayed.useLoopDelay = true;
    delayed.loopDelay = SstChainDelay;
    SstChainTrace waited;
    SstChainCheck(bench, SstChainCase(delayed, SstMaxFrames), particles, waited);
    usize delayedBursts = 0;
    for (usize frame = 0; frame < SstMaxFrames; ++frame) {
        delayedBursts += waited.bursts[frame] == SstBurstCount ? 1 : 0;
    }

    CHECK(waited.bursts[6] == SstBurstCount);
    CHECK(waited.bursts[16] == SstBurstCount);
    CHECK(delayedBursts == 2);

    for (const int32 response : {SystemInactiveKill, SystemInactiveComplete}) {
        SstCase owner = SstChainCase(SstCall(EmitterLoopInfinite, 1.0f, response), SstMaxFrames);
        SstOwnerFrom(owner, 13, PlumeExecutionState::Inactive);
        int32 fading[SstMaxFrames] = {};
        SstParticles(fading, 1);
        SstParticles(fading, 0, 16);
        SstChainTrace trace;
        SstChainCheck(bench, owner, fading, trace);
        const int32 complete = static_cast<int32>(PlumeExecutionState::Complete);
        const int32 inactive = static_cast<int32>(PlumeExecutionState::Inactive);
        CHECK(trace.emitterStates[12] == static_cast<int32>(PlumeExecutionState::Active));
        if (response == SystemInactiveKill) {
            CHECK(trace.emitterStates[13] == complete);
        } else {
            CHECK(trace.emitterStates[15] == inactive);
            CHECK(trace.emitterStates[16] == complete);
        }
    }

    // 규모 판정으로 잠든 시스템(프레임 5부터): Kill이면 이미터가 같은 프레임에 Complete(Emitter
    // State 1.0 결함), Complete 반응이면 Inactive(Scalability)로 남는다.
    for (const int32 response : {SystemInactiveKill, SystemInactiveComplete}) {
        SstCase culled =
            SstChainCase(SstCall(EmitterLoopInfinite, 1.0f, response), SstDefaultFrames);
        SstScalabilityFrom(culled, 5, PlumeExecutionState::Inactive);
        SstChainTrace trace;
        SstChainCheck(bench, culled, particles, trace);
        CHECK(trace.emitterStates[4] == static_cast<int32>(PlumeExecutionState::Active));
        if (response == SystemInactiveKill) {
            CHECK(trace.emitterStates[5] == static_cast<int32>(PlumeExecutionState::Complete));
        } else {
            CHECK(trace.emitterStates[SstDefaultFrames - 1] ==
                  static_cast<int32>(PlumeExecutionState::Inactive));
            CHECK(trace.emitterSources[SstDefaultFrames - 1] ==
                  static_cast<int32>(PlumeExecutionStateSource::Scalability));
        }
    }

    SystemStateCall multiple = SstCall(EmitterLoopMultiple, 0.5f, SystemInactiveKill);
    multiple.loopCount = 2;
    SstChainTrace ended;
    SstChainCheck(bench, SstChainCase(multiple, SstDefaultFrames), particles, ended);
    // dt 1/8·길이 0.5: 두 번째 반복은 프레임 7(Age 1.0)에 끝난다.
    CHECK(ended.emitterStates[6] == static_cast<int32>(PlumeExecutionState::Active));
    CHECK(ended.emitterStates[7] == static_cast<int32>(PlumeExecutionState::Complete));
}

// 자산: 버전 메타·mask·분류·제공 의존·설명·공개 범위.
TEST(PlumeCook_SystemStateAssets) {
    ModuleBench bench;
    REQUIRE(bench.ready && bench.ImportAll());
    const PlumeScriptVersion& change = bench.VersionOf(PlumeEngineScriptSystemChangeStateId);
    CHECK(change.version.major == 1);
    CHECK(change.version.minor == 0);
    CHECK(BenchTextIs(change.description,
                      "Changes the Execution State of a system and checks for invalid state "
                      "changes."));
    CHECK(change.moduleUsageMask == 3075);
    CHECK(BenchTextIs(change.category, "System"));
    CHECK(change.providedDependencies.IsEmpty());
    CHECK(change.moduleDependencies.IsEmpty());

    const PlumeScriptVersion& state = bench.VersionOf(PlumeEngineScriptSystemStateId);
    CHECK(state.version.major == 1);
    CHECK(state.version.minor == 0);
    CHECK(BenchTextIs(state.description,
                      "Manages the System.Age value as well as the System.ExecutionState as the "
                      "child emitters update their states."));
    CHECK(state.moduleUsageMask == 4096);
    CHECK(BenchTextIs(state.category, "Lifetime"));
    REQUIRE(state.providedDependencies.Size() == 3);
    CHECK(state.providedDependencies[0] == bench.env.Intern("SystemLifeCycle"));
    CHECK(state.providedDependencies[1] == bench.env.Intern("SystemState"));
    CHECK(state.providedDependencies[2] == bench.env.Intern("FirstFrame"));
    CHECK(state.moduleDependencies.IsEmpty());

    for (const PlumeScriptVersion* version : {&change, &state}) {
        CHECK(version->libraryVisibility == PlumeLibraryVisibility::Library);
        CHECK(!version->suggested);
        CHECK(version->keywords.IsEmpty());
    }
}

} // namespace rocks::plume_cook_test
