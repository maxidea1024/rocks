#include "PlumeCurveModuleRig.h"
#include "PlumeEmitterStateExpected.h"

#include <Base/InitializerList.h>
#include <Plume/PlumeEngineTypes.h>
#include <Plume/PlumeLibraryEnums.h>
#include <Plume/PlumeLibraryVisibility.h>
#include <Plume/PlumeModuleDependency.h>
#include <Plume/PlumeModuleDependencyUsage.h>
#include <Plume/PlumePortSourceKind.h>
#include <Plume/PlumeScriptVersion.h>
#include <Plume/PlumeTypeRegistry.h>
#include <TestSupport/Test.h>

#include <stdio.h>

// PU4f5c 이미터 상태 golden이다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.24-EmitterState.ko.md "PU4f5c 시험"). Emitter Change State는 상태·출처·입력 800행을 시스템
// 갱신 800프레임으로 돌려(행 하나 — prepare가 프레임마다 입력 열을 고친다) 판독 식과 비교한다.
// Emitter State는 이미터 갱신에 부르고 시스템을 여러 프레임(BenchSystemFrames) 돌려, 프레임마다
// Emitter. 값과 probe(Transient·Local)를 기대 함수(PlumeEmitterStateExpected.h) 값과 bit로
// 비교한다. System. 값은 시스템 생성이 0으로 써 인스턴스 속성으로 만들고 prepare가 프레임마다
// 고친다(System State 대신 — PU4f5d).
namespace rocks::plume_cook_test {

namespace {

namespace pct = plume_compiler_test;

// ---- Emitter Change State 전수 ----

// 불일치를 stderr에 적는 행 수 상한이다.
constexpr usize EstReportLimit = 16;

constexpr StringView EstChangeCallName = "EmitterChangeState";
// 인스턴스 열 이름이다(이미터 A — Emitter.는 A.).
constexpr StringView EstStateName = "A.ExecutionState";
constexpr StringView EstSourceName = "A.ExecutionStateSource";
constexpr StringView EstNewStateName = "A.TestNewState";
constexpr StringView EstConditionName = "A.TestCondition";
constexpr StringView EstNewSourceName = "A.TestNewSource";

// Emitter Change State 전수 이미터다: 이미터 생성이 실행 상태·출처와 시험 입력 셋을 써 인스턴스
// 속성으로 만들고, 이미터 갱신이 시험 입력을 읽어 함수 호출 핀에 잇는다. 입자 단계는 통과.
struct EstChangeEmitter {
    explicit EstChangeEmitter(ModuleBench& bench) noexcept
        : emitter(bench.env), spawn(emitter.doc, emitter.map), update(emitter.doc, emitter.map) {
        spawn.Write("Emitter.ExecutionState", PlumeExecutionStateTypeName, pct::IntBytes({0}));
        spawn.Write("Emitter.ExecutionStateSource", PlumeExecutionStateSourceTypeName,
                    pct::IntBytes({0}));
        spawn.Write("Emitter.TestNewState", PlumeExecutionStateTypeName, pct::IntBytes({0}));
        spawn.Write("Emitter.TestCondition", "bool", pct::IntBytes({0}));
        spawn.Write("Emitter.TestNewSource", PlumeExecutionStateSourceTypeName, pct::IntBytes({0}));

        pct::ScriptDoc& doc = emitter.doc;
        const PlumeEngineScriptEntry& entry = BenchEntry(PlumeEngineScriptEmitterChangeStateId);
        PlumeCallNodeProperties properties(doc.env.allocator);
        properties.name = doc.env.Intern(EstChangeCallName);
        properties.script = entry.id;
        properties.scriptVersion = entry.versionId;
        doc.env.Pins(properties.inputs, {{"Source", "parameterMap"},
                                         {"NewState", PlumeExecutionStateTypeName},
                                         {"Condition", "bool"},
                                         {"NewStateSource", PlumeExecutionStateSourceTypeName}});
        doc.env.Pins(properties.outputs, {{"OutputMap", "parameterMap"}});
        const Guid call = doc.Add(PlumeNodeKind::Call, properties);
        const Guid get = doc.MapGet({{"Emitter.TestNewState", PlumeExecutionStateTypeName},
                                     {"Emitter.TestCondition", "bool"},
                                     {"Emitter.TestNewSource", PlumeExecutionStateSourceTypeName}});
        doc.Connect(update.node, update.pin, get, "Source");
        doc.Connect(get, "Emitter.TestNewState", call, "NewState");
        doc.Connect(get, "Emitter.TestCondition", call, "Condition");
        doc.Connect(get, "Emitter.TestNewSource", call, "NewStateSource");
        doc.Connect(update.node, update.pin, call, "Source");
        update.node = call;
        update.pin = "OutputMap";

        spawn.End(emitter.emitterSpawn);
        update.End(emitter.emitterUpdate);
        emitter.Pass(emitter.particleSpawn);
        emitter.Pass(emitter.particleUpdate);
        entries[0] = emitter.Entry(0, pct::SystemEmitterA);
    }

    Span<const PlumeSystemCompileEmitter> Emitters() const noexcept {
        return Span<const PlumeSystemCompileEmitter>(entries);
    }

    pct::SystemEmitterDoc emitter;
    BenchChain spawn;
    BenchChain update;
    PlumeSystemCompileEmitter entries[1];
};

// ---- Emitter State 여러 프레임 ----

// 불일치 stderr 줄의 시험 이름이다.
constexpr StringView EstLabel = "emitter state";
constexpr usize EstMaxFrames = 12;
constexpr usize EstDefaultFrames = 8;
constexpr usize EstStaticCount = 9;
constexpr StringView EstCallName = "EmitterState";
// 기본 프레임 값이다: DeltaTime은 길이의 정수 배가 아닌 값, 입자 하나, 속도는 성분이 모두 0이
// 아닌 값(이동 거리 length·fmod).
constexpr float EstDeltaTime = 0.0731f;
constexpr int32 EstParticles = 1;
constexpr float EstVelocityX = 30.5f;
constexpr float EstVelocityY = -40.25f;
constexpr float EstVelocityZ = 12.0f;
// 시험 길이·지연·거리 값이다.
constexpr float EstShortLoop = 0.25f;
constexpr float EstLoopDelay = 0.1f;
constexpr float EstNearDistance = 100.0f;
constexpr float EstFarDistance = 6000.0f;
constexpr float EstMiddleDistance = 3000.0f;
constexpr float EstMinDistance = 500.0f;

// 인스턴스 열 이름이다(이미터 A).
constexpr StringView EstAgeName = "A.Age";
constexpr StringView EstLoopedAgeName = "A.LoopedAge";
constexpr StringView EstNormalizedName = "A.NormalizedLoopAge";
constexpr StringView EstLoopCountName = "A.LoopCount";
constexpr StringView EstDurationName = "A.CurrentLoopDuration";
constexpr StringView EstDelayName = "A.CurrentLoopDelay";
constexpr StringView EstFractionName = "A.Scalability.DistanceFraction";
constexpr StringView EstTraveledName = "A.DistanceTraveled";
constexpr StringView EstLoopDurationInput = "A.TestLoopDuration";
constexpr StringView EstFirstFrameProbe = "A.ProbeFirstFrame";
constexpr StringView EstScalabilityProbe = "A.ProbeScalabilityState";
constexpr StringView EstSpawnScaleProbe = "A.ProbeSpawnScale";
constexpr StringView EstIncreasedProbe = "A.ProbeLoopIncreased";

// 한 프레임 입력이다(엔진 값·System. 값·Loop Duration — varyLoopDuration일 때만 읽음).
struct EstFrame {
    EmitterStateEngine engine;
    EmitterStateSystem system;
    float loopDuration = 0.0f;
};

// 경우 하나다.
struct EstCase {
    EmitterStateCall call;
    usize frames = EstDefaultFrames;
    EstFrame frame[EstMaxFrames];
    // 프레임마다 Loop Duration 입력을 바꾸는가(다시 계산 시험 — prepare가 고치는 인스턴스 속성을
    // 덮기 쓰기의 값으로 잇는다).
    bool varyLoopDuration = false;
    // static 핀 아홉을 저장 값 없이 두는가(피호출 static 기본값 — 기본 호출 시험).
    bool defaultStatics = false;
};

// call의 경우다: 모든 프레임이 기본 엔진 값, System은 Active·Scalability와 0이다.
EstCase EstCaseOf(const EmitterStateCall& call) noexcept {
    EstCase test;
    test.call = call;
    for (EstFrame& frame : test.frame) {
        frame.engine.deltaTime = EstDeltaTime;
        frame.engine.numParticles = EstParticles;
        frame.engine.velocity = VmVec3{{EstVelocityX, EstVelocityY, EstVelocityZ}};
        frame.loopDuration = call.loopDuration;
    }

    return test;
}

// 프레임 first부터 끝까지 System 실행 상태를 execution으로 둔다.
void EstSystemFrom(EstCase& test, usize first, int32 state, int32 source) noexcept {
    for (usize frame = first; frame < EstMaxFrames; ++frame) {
        test.frame[frame].system.execution.state = state;
        test.frame[frame].system.execution.source = source;
    }
}

// 프레임 first부터 끝까지 입자 수를 count로 둔다.
void EstParticlesFrom(EstCase& test, usize first, int32 count) noexcept {
    for (usize frame = first; frame < EstMaxFrames; ++frame) {
        test.frame[frame].engine.numParticles = count;
    }
}

// 프레임마다 LODDistance를 distances 차례로 둔다(남은 프레임은 마지막 값).
void EstDistances(EstCase& test, std::initializer_list<float> distances) noexcept {
    pct::Need(distances.size() <= EstMaxFrames, "emitter state case has too many distances");
    usize frame = 0;
    float last = 0.0f;
    for (const float distance : distances) {
        last = distance;
        test.frame[frame++].engine.lodDistance = distance;
    }

    for (; frame < EstMaxFrames; ++frame) {
        test.frame[frame].engine.lodDistance = last;
    }
}

constexpr int32 EstState(PlumeExecutionState state) noexcept {
    return static_cast<int32>(state);
}

constexpr int32 EstSource(PlumeExecutionStateSource source) noexcept {
    return static_cast<int32>(source);
}

constexpr int32 EstResponse(PlumeExecutionStateManagement response) noexcept {
    return static_cast<int32>(response);
}

// 시험 엔진 값이다: 프레임 current의 엔진 값(DeltaTime·입자 수·소유자 거리·렌더 뒤 시간·속도).
struct EstEngine {
    const EstCase& test;
    const usize& current;

    uint32 operator()(PlumeUniformSourceKind kind, StringView name,
                      uint32 component) const noexcept {
        const EmitterStateEngine& engine = test.frame[current].engine;
        if (kind == PlumeUniformSourceKind::Engine) {
            if (name == "Engine.Owner.Velocity" && component < VmVector3) {
                return pct::FloatBits(engine.velocity.v[component]);
            }

            if (component == 0) {
                if (name == "Engine.DeltaTime") {
                    return pct::FloatBits(engine.deltaTime);
                }

                if (name == "Engine.Emitter.NumParticles") {
                    return static_cast<uint32>(engine.numParticles);
                }

                if (name == "Engine.Owner.LODDistance") {
                    return pct::FloatBits(engine.lodDistance);
                }

                if (name == "Engine.Owner.LODDistanceFraction") {
                    return pct::FloatBits(engine.lodDistanceFraction);
                }

                if (name == "Engine.Owner.TimeSinceRendered") {
                    return pct::FloatBits(engine.timeSinceRendered);
                }
            }
        }

        return BenchValues(kind, name, component);
    }
};

// 규모 판정 상태 probe를 옮기는가: 규모 판정 System, 또는 Self에서 거리·가시성 판정이 켜진 길
// (그 밖에는 모듈이 Transient를 쓰지 않을 수 있어 읽기가 기본값 경고가 된다).
bool EstProbesScalability(const EmitterStateCall& call) noexcept {
    return !call.scalabilitySelf || call.distanceCulling || call.visibilityCulling;
}

// Transient 생성 수 배율을 모듈이 쓰는가(Self ∧ 거리 판정 — 판독 7).
bool EstWritesSpawnScale(const EmitterStateCall& call) noexcept {
    return call.scalabilitySelf && call.distanceCulling;
}

// 모듈 입력 덮기다: 기본값과 다른 입력만 호출 앞 사슬 쓰기로 덮는다(Module.X는 호출 이름 별칭
// EmitterState.X). varyLoopDuration이면 Loop Duration은 인스턴스 속성을 옮긴다.
void EstOverrides(BenchChain& update, const EstCase& test) noexcept {
    const EmitterStateCall& call = test.call;
    const EmitterStateCall base;
    const StringView management = PlumeExecutionStateManagementTypeName;
    if (test.varyLoopDuration) {
        update.Copy("Emitter.TestLoopDuration", "EmitterState.Loop Duration", "float");
    } else {
        BenchWriteFloatIfChanged(update, "EmitterState.Loop Duration", call.loopDuration,
                                 base.loopDuration);
    }

    BenchWriteIntIfChanged(update, "EmitterState.Loop Count", "int", call.loopCount,
                           base.loopCount);
    BenchWriteFloatIfChanged(update, "EmitterState.Loop Delay", call.loopDelay, base.loopDelay);
    BenchWriteBoolIfChanged(update, "EmitterState.Delay First Loop Only", call.delayFirstLoopOnly,
                            base.delayFirstLoopOnly);
    BenchWriteBoolIfChanged(update, "EmitterState.Recalculate Duration Each Loop",
                            call.recalculateDuration, base.recalculateDuration);
    BenchWriteBoolIfChanged(update, "EmitterState.Reset Age On Awaken", call.resetAgeOnAwaken,
                            base.resetAgeOnAwaken);
    BenchWriteBoolIfChanged(update, "EmitterState.bUseMinDistance", call.useMinDistance,
                            base.useMinDistance);
    BenchWriteFloatIfChanged(update, "EmitterState.MinDistance", call.minDistance,
                             base.minDistance);
    BenchWriteBoolIfChanged(update, "EmitterState.bUseMaxDistance", call.useMaxDistance,
                            base.useMaxDistance);
    BenchWriteFloatIfChanged(update, "EmitterState.MaxDistance", call.maxDistance,
                             base.maxDistance);
    BenchWriteIntIfChanged(update, "EmitterState.Min Distance Response", management,
                           call.minResponse, base.minResponse);
    BenchWriteIntIfChanged(update, "EmitterState.Max Distance Response", management,
                           call.maxResponse, base.maxResponse);
    BenchWriteIntIfChanged(update, "EmitterState.Visibility Cull Response", management,
                           call.visibilityResponse, base.visibilityResponse);
    BenchWriteFloatIfChanged(update, "EmitterState.Visibility Cull Delay", call.visibilityDelay,
                             base.visibilityDelay);
    BenchWriteFloatIfChanged(update, "EmitterState.Spawn Count Scale", call.spawnCountScale,
                             base.spawnCountScale);
    BenchWriteBoolIfChanged(update, "EmitterState.bApplySpawnCountScaleByDistance",
                            call.applyByDistance, base.applyByDistance);
}

// static 핀 아홉이다(defaultStatics면 저장 값 없음).
void EstStatics(const EstCase& test, BenchStaticValue (&out)[EstStaticCount]) noexcept {
    const EmitterStateCall& call = test.call;
    const bool stored = !test.defaultStatics;
    out[0] = {"Life Cycle Mode", PlumeEmitterLifeCycleModeTypeName, call.lifeCycleSelf ? 1 : 0,
              stored};
    out[1] = {"Scalability Mode", PlumeEmitterScalabilityModeLimitedTypeName,
              call.scalabilitySelf ? 1 : 0, stored};
    out[2] = {"Loop Behavior", PlumeEmitterStateOptionsTypeName, call.loopBehavior, stored};
    out[3] = {"Loop Duration Mode", PlumeInfiniteLoopDurationTypeName,
              call.infiniteDuration ? 1 : 0, stored};
    out[4] = {"Inactive Response", PlumeInactiveModeTypeName, call.inactiveResponse, stored};
    out[5] = {"UseLoopDelay", "bool", BenchBool(call.useLoopDelay), stored};
    out[6] = {"Enable Distance Culling", "bool", BenchBool(call.distanceCulling), stored};
    out[7] = {"Enable Visibility Culling", "bool", BenchBool(call.visibilityCulling), stored};
    out[8] = {"Scale Spawn Count", "bool", BenchBool(call.scaleSpawnCount), stored};
}

// Emitter State 시험 이미터다: 이미터 갱신 사슬이 덮기 → 모듈 호출 → probe 옮기기 차례다. 이미터
// 생성은 통과(varyLoopDuration이면 Loop Duration 인스턴스 속성을 0으로 씀) — 모듈이 쓰는 Emitter.
// 속성의 첫 프레임 값은 생성 커밋 기본값 0이다(06.12.24절).
struct EstStateEmitter {
    EstStateEmitter(ModuleBench& bench, const EstCase& test) noexcept
        : emitter(bench.env), spawn(emitter.doc, emitter.map), update(emitter.doc, emitter.map) {
        if (test.varyLoopDuration) {
            spawn.Write("Emitter.TestLoopDuration", "float", pct::FloatBytes({0.0f}));
        }

        EstOverrides(update, test);
        BenchStaticValue statics[EstStaticCount];
        EstStatics(test, statics);
        call = BenchModuleCallStatics(emitter.doc, EstCallName,
                                      BenchEntry(PlumeEngineScriptEmitterStateId),
                                      Span<const BenchStaticValue>(statics));
        update.Then(call);
        update.Copy("Transient.FirstFrame", "Emitter.ProbeFirstFrame", "bool");
        if (EstProbesScalability(test.call)) {
            update.Copy("Transient.ScalabilityEmitterExecutionState",
                        "Emitter.ProbeScalabilityState", PlumeExecutionStateTypeName);
        }

        if (EstWritesSpawnScale(test.call)) {
            update.Copy("Transient.ScalabilityEmitterSpawnCountScale", "Emitter.ProbeSpawnScale",
                        "float");
        }

        if (test.call.lifeCycleSelf) {
            update.Copy("Local.EmitterState.LoopCountIncreased", "Emitter.ProbeLoopIncreased",
                        "bool");
        }

        spawn.End(emitter.emitterSpawn);
        update.End(emitter.emitterUpdate);
        emitter.Pass(emitter.particleSpawn);
        emitter.Pass(emitter.particleUpdate);
        entries[0] = emitter.Entry(0, pct::SystemEmitterA);
    }

    Span<const PlumeSystemCompileEmitter> Emitters() const noexcept {
        return Span<const PlumeSystemCompileEmitter>(entries);
    }

    pct::SystemEmitterDoc emitter;
    BenchChain spawn;
    BenchChain update;
    Guid call;
    PlumeSystemCompileEmitter entries[1];
};

// 시스템 생성이 0으로 써 인스턴스 속성으로 만드는 System. 값이다(System.ExecutionState는
// SystemDoc이 쓴다).
pct::SystemDoc EstSystem(ModuleBench& bench) noexcept {
    return pct::SystemDoc(bench.env, true, StringView(),
                          {{"System.ExecutionStateSource", PlumeExecutionStateSourceTypeName},
                           {"System.Age", "float"},
                           {"System.LoopedAge", "float"},
                           {"System.NormalizedLoopAge", "float"},
                           {"System.LoopCount", "int"},
                           {"System.CurrentLoopDelay", "float"},
                           {"System.CurrentLoopDuration", "float"},
                           {"System.bCompleteOnInactive", "bool"}});
}

// 프레임마다 본 실행 상태 결과다(경우가 의도한 전이를 지났는지 시험이 확인한다).
struct EstTrace {
    int32 states[EstMaxFrames] = {};
    int32 sources[EstMaxFrames] = {};
    float ages[EstMaxFrames] = {};
};

// 경우 하나를 컴파일해 프레임마다 기대값과 bit로 비교한다. trace에 기대 실행 상태·출처·나이를
// 적는다.
void EstCheck(ModuleBench& bench, const EstCase& test, EstTrace& trace) noexcept {
    pct::Need(test.frames <= EstMaxFrames, "emitter state case has too many frames");
    EstStateEmitter es(bench, test);
    pct::SystemDoc system = EstSystem(bench);
    BenchCompile compiled(bench, system, es.Emitters());
    if (!compiled.succeeded || !compiled.messages.IsEmpty()) {
        compiled.PrintMessages();
    }

    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());

    const EmitterStateCall& call = test.call;
    usize current = 0;
    const EstEngine engine{test, current};
    EmitterStateValues values;
    bool same = true;
    usize visited = 0;
    const auto prepare = [&](usize frame, pct::VmRun& run) noexcept {
        current = frame;
        const EmitterStateSystem& state = test.frame[frame].system;
        const usize row = pct::DataRunInstanceRow;
        run.SetInt("System.ExecutionState", 0, row, state.execution.state);
        run.SetInt("System.ExecutionStateSource", 0, row, state.execution.source);
        run.SetFloat("System.Age", 0, row, state.age);
        run.SetFloat("System.LoopedAge", 0, row, state.loopedAge);
        run.SetFloat("System.NormalizedLoopAge", 0, row, state.normalizedLoopAge);
        run.SetInt("System.LoopCount", 0, row, state.loopCount);
        run.SetFloat("System.CurrentLoopDelay", 0, row, state.currentLoopDelay);
        run.SetFloat("System.CurrentLoopDuration", 0, row, state.currentLoopDuration);
        run.SetInt("System.bCompleteOnInactive", 0, row, BenchBool(state.completeOnInactive));
        if (test.varyLoopDuration) {
            run.SetFloat(EstLoopDurationInput, 0, row, test.frame[frame].loopDuration);
        }
    };
    const auto visit = [&](usize frame, pct::VmRun& run) noexcept {
        visited = frame + 1;
        const EstFrame& input = test.frame[frame];
        EmitterStateCall frameCall = call;
        if (test.varyLoopDuration) {
            frameCall.loopDuration = input.loopDuration;
        }

        const EmitterStateProbe probe =
            EmitterStateStep(frameCall, input.system, input.engine, values);
        trace.states[frame] = values.execution.state;
        trace.sources[frame] = values.execution.source;
        trace.ages[frame] = values.age;
        same = BenchColumnFloatIs(run, EstLabel, EstAgeName, values.age, frame) && same;
        same = BenchColumnFloatIs(run, EstLabel, EstLoopedAgeName, values.loopedAge, frame) && same;
        same =
            BenchColumnFloatIs(run, EstLabel, EstNormalizedName, values.normalizedLoopAge, frame) &&
            same;
        same = BenchColumnIntIs(run, EstLabel, EstLoopCountName, values.loopCount, frame) && same;
        same =
            BenchColumnFloatIs(run, EstLabel, EstDurationName, values.currentLoopDuration, frame) &&
            same;
        same = BenchColumnFloatIs(run, EstLabel, EstDelayName, values.currentLoopDelay, frame,
                                  !call.lifeCycleSelf || call.useLoopDelay) &&
               same;
        same = BenchColumnFloatIs(run, EstLabel, EstFractionName, values.distanceFraction, frame,
                                  !call.scalabilitySelf || call.distanceCulling) &&
               same;
        same = BenchColumnFloatIs(run, EstLabel, EstTraveledName, values.distanceTraveled, frame) &&
               same;
        same = BenchColumnIntIs(run, EstLabel, EstStateName, values.execution.state, frame) && same;
        same =
            BenchColumnIntIs(run, EstLabel, EstSourceName, values.execution.source, frame) && same;
        same = BenchColumnIntIs(run, EstLabel, EstFirstFrameProbe, BenchBool(probe.firstFrame),
                                frame) &&
               same;
        if (EstProbesScalability(call)) {
            same = BenchColumnIntIs(run, EstLabel, EstScalabilityProbe, probe.scalabilityState,
                                    frame) &&
                   same;
        }

        if (EstWritesSpawnScale(call)) {
            same = BenchColumnFloatIs(run, EstLabel, EstSpawnScaleProbe, probe.spawnCountScale,
                                      frame) &&
                   same;
        }

        if (call.lifeCycleSelf) {
            same = BenchColumnIntIs(run, EstLabel, EstIncreasedProbe,
                                    BenchBool(probe.loopCountIncreased), frame) &&
                   same;
        }
    };

    BenchSystemFrames(compiled.data, engine, test.frames, prepare, visit);
    CHECK(same);
    CHECK(visited == test.frames);
}

void EstCheck(ModuleBench& bench, const EstCase& test) noexcept {
    EstTrace trace;
    EstCheck(bench, test, trace);
}

// trace의 실행 상태가 프레임 frame에 state인가.
bool EstStateAt(const EstTrace& trace, usize frame, PlumeExecutionState state) noexcept {
    return trace.states[frame] == EstState(state);
}

// Self 수명 주기 호출이다(반복 behavior, 길이 duration).
EmitterStateCall EstSelf(int32 behavior, float duration) noexcept {
    EmitterStateCall call;
    call.lifeCycleSelf = true;
    call.loopBehavior = behavior;
    call.loopDuration = duration;
    return call;
}

// 규모 판정 Self·거리 판정 호출이다(수명 주기 Self Infinite, 최대 거리 판정 켬 — 5000).
EmitterStateCall EstDistanceCall() noexcept {
    EmitterStateCall call = EstSelf(EmitterLoopInfinite, EstShortLoop);
    call.scalabilitySelf = true;
    call.distanceCulling = true;
    call.useMaxDistance = true;
    return call;
}

bool EstReady(ModuleBench& bench) noexcept {
    return bench.ready && bench.ImportAll();
}

} // namespace

// 800행 전수: 끝난 상태(Complete·Disabled)는 그대로, 지금 출처보다 낮은 출처는 바꾸지 못함, 잠든
// 상태에 InactiveClear면 Inactive, 조건 거짓이면 그대로.
TEST(PlumeCook_EmitterChangeStateExhaustive) {
    ModuleBench bench;
    REQUIRE(EstReady(bench));
    EstChangeEmitter es(bench);
    pct::SystemDoc system(bench.env);
    BenchCompile compiled(bench, system, es.Emitters());
    if (!compiled.succeeded || !compiled.messages.IsEmpty()) {
        compiled.PrintMessages();
    }

    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());

    usize mismatches = 0;
    usize visited = 0;
    usize changed = 0;
    const auto prepare = [&](usize frame, pct::VmRun& run) noexcept {
        const ExecutionChangeRow row = ExecutionChangeRowOf(frame);
        const usize at = pct::DataRunInstanceRow;
        run.SetInt(EstStateName, 0, at, row.current.state);
        run.SetInt(EstSourceName, 0, at, row.current.source);
        run.SetInt(EstNewStateName, 0, at, row.newState);
        run.SetInt(EstConditionName, 0, at, BenchBool(row.condition));
        run.SetInt(EstNewSourceName, 0, at, row.newSource);
    };
    const auto visit = [&](usize frame, pct::VmRun& run) noexcept {
        visited = frame + 1;
        const ExecutionChangeRow row = ExecutionChangeRowOf(frame);
        const EmitterExecution expected =
            EmitterChangeStateStep(row.current, row.newState, row.condition, row.newSource);
        const bool moved =
            expected.state != row.current.state || expected.source != row.current.source;
        changed += moved ? 1 : 0;
        const int32 state = run.OutInt(EstStateName, 0, pct::DataRunInstanceRow);
        const int32 source = run.OutInt(EstSourceName, 0, pct::DataRunInstanceRow);
        if (state == expected.state && source == expected.source) {
            return;
        }

        if (mismatches < EstReportLimit) {
            fprintf(stderr,
                    "emitter change state row %u (state %d, source %d, new %d, condition %d, new "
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
}

// 기본 호출(static 핀 아홉에 저장 값 없음 — 피호출 기본값 System·System·Infinite·Fixed·Complete와
// bool 거짓, 모듈 입력 덮기 없음): System 값 복사, 규모 판정 System의 거리 비율 clamp(음수·1.0001
// 넘음·안쪽), System이 규모 판정으로 잠들면 따라감.
TEST(PlumeCook_EmitterStateDefaultCall) {
    ModuleBench bench;
    REQUIRE(EstReady(bench));
    EstCase test = EstCaseOf(EmitterStateCall{});
    test.defaultStatics = true;
    const float fractions[EstDefaultFrames] = {-0.5f, 0.25f, 1.0f, 1.00005f,
                                               1.5f,  0.75f, 0.0f, 2.0f};
    for (usize frame = 0; frame < EstDefaultFrames; ++frame) {
        EmitterStateSystem& system = test.frame[frame].system;
        system.age = static_cast<float>(frame + 1) * EstDeltaTime;
        system.loopedAge = system.age - static_cast<float>(frame / 3) * EstShortLoop;
        system.normalizedLoopAge = system.loopedAge / EstShortLoop;
        system.loopCount = static_cast<int32>(frame / 3);
        system.currentLoopDelay = 0.05f;
        system.currentLoopDuration = EstShortLoop;
        // 거짓이면 1.0 결함으로 잠들자마자 Complete다(System 수명 주기 시험이 본다).
        system.completeOnInactive = true;
        test.frame[frame].engine.lodDistanceFraction = fractions[frame];
    }

    EstSystemFrom(test, 4, EstState(PlumeExecutionState::Inactive),
                  EstSource(PlumeExecutionStateSource::Scalability));
    EstSystemFrom(test, 6, EstState(PlumeExecutionState::Active),
                  EstSource(PlumeExecutionStateSource::Scalability));
    EstTrace trace;
    EstCheck(bench, test, trace);
    CHECK(EstStateAt(trace, 4, PlumeExecutionState::Inactive));
    CHECK(EstStateAt(trace, 6, PlumeExecutionState::Active));
}

// Self 반복: Infinite(지연 없음·지연·첫 반복만 지연), Multiple(3번째 반복에서 Inactive, 입자 0이
// 되면 Complete), Once(Fixed 지연 없음 — a ≥ C 프레임에 Inactive·LoopedAge 0, Fixed 지연, Infinite
// 길이 — 65500·NormalizedLoopAge 0·Inactive 없음), 한 프레임에 두 반복(n = 2), 길이 하한, 속도 0.
TEST(PlumeCook_EmitterStateSelfLoops) {
    ModuleBench bench;
    REQUIRE(EstReady(bench));
    EstCheck(bench, EstCaseOf(EstSelf(EmitterLoopInfinite, EstShortLoop)));

    for (const bool firstOnly : {false, true}) {
        EmitterStateCall delayed = EstSelf(EmitterLoopInfinite, EstShortLoop);
        delayed.useLoopDelay = true;
        delayed.loopDelay = EstLoopDelay;
        delayed.delayFirstLoopOnly = firstOnly;
        EstCase test = EstCaseOf(delayed);
        test.frames = EstMaxFrames;
        EstCheck(bench, test);
    }

    EmitterStateCall multiple = EstSelf(EmitterLoopMultiple, 0.15f);
    multiple.loopCount = 3;
    EstCase repeated = EstCaseOf(multiple);
    repeated.frames = EstMaxFrames;
    EstParticlesFrom(repeated, 9, 0);
    EstTrace trace;
    EstCheck(bench, repeated, trace);
    CHECK(EstStateAt(trace, 0, PlumeExecutionState::Active));
    // 세 번째 반복은 프레임 6이다(나이 0.0731 × 7 = 0.5117 ≥ 0.15 × 3 — 프레임 5는 0.4386).
    CHECK(EstStateAt(trace, 5, PlumeExecutionState::Active));
    CHECK(EstStateAt(trace, 6, PlumeExecutionState::Inactive));
    CHECK(EstStateAt(trace, 8, PlumeExecutionState::Inactive));
    CHECK(EstStateAt(trace, 9, PlumeExecutionState::Complete));

    EstTrace once;
    EstCheck(bench, EstCaseOf(EstSelf(EmitterLoopOnce, 0.2f)), once);
    CHECK(EstStateAt(once, 1, PlumeExecutionState::Active));
    CHECK(EstStateAt(once, 2, PlumeExecutionState::Inactive));

    EmitterStateCall onceDelayed = EstSelf(EmitterLoopOnce, 0.2f);
    onceDelayed.useLoopDelay = true;
    onceDelayed.loopDelay = EstLoopDelay;
    EstCheck(bench, EstCaseOf(onceDelayed));

    EmitterStateCall onceInfinite = EstSelf(EmitterLoopOnce, 0.2f);
    onceInfinite.infiniteDuration = true;
    EstTrace endless;
    EstCheck(bench, EstCaseOf(onceInfinite), endless);
    CHECK(EstStateAt(endless, EstDefaultFrames - 1, PlumeExecutionState::Active));

    EstCase fast = EstCaseOf(EstSelf(EmitterLoopInfinite, EstShortLoop));
    for (EstFrame& frame : fast.frame) {
        frame.engine.deltaTime = 0.55f;
    }

    EstCheck(bench, fast);

    EstCase tiny = EstCaseOf(EstSelf(EmitterLoopInfinite, 0.001f));
    for (EstFrame& frame : tiny.frame) {
        frame.engine.velocity = VmVec3{};
    }

    EstCheck(bench, tiny);
}

// 다시 계산: 반복 사이에 Loop Duration을 바꾼다(0.2 → 0.35). 참이면 반복 뒤 길이가 바뀌고 거짓이면
// 첫 값을 지킨다(지연 있음·없음).
TEST(PlumeCook_EmitterStateRecalculate) {
    ModuleBench bench;
    REQUIRE(EstReady(bench));
    for (const bool recalculate : {false, true}) {
        for (const bool delay : {false, true}) {
            EmitterStateCall call = EstSelf(EmitterLoopInfinite, 0.2f);
            call.recalculateDuration = recalculate;
            call.useLoopDelay = delay;
            call.loopDelay = delay ? 0.05f : 0.0f;
            EstCase test = EstCaseOf(call);
            test.frames = EstMaxFrames;
            test.varyLoopDuration = true;
            for (usize frame = 3; frame < EstMaxFrames; ++frame) {
                test.frame[frame].loopDuration = 0.35f;
            }

            EstCheck(bench, test);
        }
    }
}

// 완료 반응(Self Infinite): 프레임 3부터 소유자 비활성(System Inactive·Owner), 프레임 6부터 입자 0.
// Complete는 입자가 0이 된 프레임에, Kill은 바로, Continue는 출처 Owner일 때만 Complete다. 소유자가
// 아닌 출처(Internal)로 System이 잠들면 Self 이미터는 깨어 있다. 이미터가 스스로 잠들면(Once,
// System Active) Kill은 Complete, Continue는 Inactive로 남는다. 규모 판정 Self + System Owner·
// Active면 첫 호출이 출처를 Owner로 올려 Once·Multiple의 Internal 바꾸기가 막힌다.
TEST(PlumeCook_EmitterStateInactiveResponse) {
    ModuleBench bench;
    REQUIRE(EstReady(bench));
    const int32 inactive = EstState(PlumeExecutionState::Inactive);
    const int32 owner = EstSource(PlumeExecutionStateSource::Owner);
    for (const int32 response :
         {EmitterInactiveComplete, EmitterInactiveKill, EmitterInactiveContinue}) {
        EmitterStateCall call = EstSelf(EmitterLoopInfinite, EstShortLoop);
        call.inactiveResponse = response;
        EstCase test = EstCaseOf(call);
        EstSystemFrom(test, 3, inactive, owner);
        EstParticlesFrom(test, 6, 0);
        EstTrace trace;
        EstCheck(bench, test, trace);
        CHECK(EstStateAt(trace, 2, PlumeExecutionState::Active));
        CHECK(EstStateAt(trace, 3,
                         response == EmitterInactiveComplete ? PlumeExecutionState::Inactive
                                                             : PlumeExecutionState::Complete));
        CHECK(EstStateAt(trace, 6, PlumeExecutionState::Complete));
    }

    EmitterStateCall internal = EstSelf(EmitterLoopInfinite, EstShortLoop);
    EstCase asleep = EstCaseOf(internal);
    EstSystemFrom(asleep, 3, inactive, EstSource(PlumeExecutionStateSource::Internal));
    EstTrace awake;
    EstCheck(bench, asleep, awake);
    CHECK(EstStateAt(awake, EstDefaultFrames - 1, PlumeExecutionState::Active));

    // 이미터가 스스로(Once — 프레임 2, 출처 Internal) 잠들고 System은 Active·Scalability다: Kill은
    // 바로 Complete, Continue는 출처가 Owner가 아니라 Inactive로 남는다(입자는 남아 있음).
    for (const int32 response : {EmitterInactiveKill, EmitterInactiveContinue}) {
        EmitterStateCall once = EstSelf(EmitterLoopOnce, 0.2f);
        once.inactiveResponse = response;
        EstTrace self;
        EstCheck(bench, EstCaseOf(once), self);
        CHECK(EstStateAt(self, 1, PlumeExecutionState::Active));
        const PlumeExecutionState after = response == EmitterInactiveKill
                                              ? PlumeExecutionState::Complete
                                              : PlumeExecutionState::Inactive;
        CHECK(EstStateAt(self, 2, after));
        CHECK(EstStateAt(self, EstDefaultFrames - 1, after));
    }

    for (const int32 behavior : {EmitterLoopOnce, EmitterLoopMultiple}) {
        EmitterStateCall held = EstSelf(behavior, 0.2f);
        held.scalabilitySelf = true;
        EstCase owned = EstCaseOf(held);
        EstSystemFrom(owned, 0, EstState(PlumeExecutionState::Active), owner);
        EstTrace blocked;
        EstCheck(bench, owned, blocked);
        CHECK(EstStateAt(blocked, EstDefaultFrames - 1, PlumeExecutionState::Active));
        CHECK(blocked.sources[EstDefaultFrames - 1] == owner);
    }
}

// System 수명 주기: System 값 복사와 bCompleteOnInactive 거짓·참 × 소유자 비활성(프레임 3)·입자
// 0(프레임 5), 시스템 규모 판정(출처 Scalability — 규모 판정 System이 따라감)과 1.0 결함(규모
// 판정으로 잠들고 bCompleteOnInactive 거짓이면 Complete).
TEST(PlumeCook_EmitterStateSystemLifeCycle) {
    ModuleBench bench;
    REQUIRE(EstReady(bench));
    const int32 inactive = EstState(PlumeExecutionState::Inactive);
    for (const bool completeOnInactive : {false, true}) {
        for (const bool scalability : {false, true}) {
            EstCase test = EstCaseOf(EmitterStateCall{});
            for (usize frame = 0; frame < EstMaxFrames; ++frame) {
                EmitterStateSystem& system = test.frame[frame].system;
                system.age = static_cast<float>(frame) * 0.1f;
                system.loopedAge = system.age - 0.05f;
                system.normalizedLoopAge = 0.5f;
                system.loopCount = static_cast<int32>(frame / 2);
                system.currentLoopDuration = 0.3f;
                system.completeOnInactive = completeOnInactive;
            }

            EstSystemFrom(test, 3, inactive,
                          scalability ? EstSource(PlumeExecutionStateSource::Scalability)
                                      : EstSource(PlumeExecutionStateSource::Owner));
            EstParticlesFrom(test, 5, 0);
            EstTrace trace;
            EstCheck(bench, test, trace);
            CHECK(EstStateAt(trace, 2, PlumeExecutionState::Active));
            if (!completeOnInactive) {
                CHECK(EstStateAt(trace, 3, PlumeExecutionState::Complete));
            } else if (scalability) {
                CHECK(EstStateAt(trace, EstDefaultFrames - 1, PlumeExecutionState::Inactive));
            } else {
                CHECK(EstStateAt(trace, 4, PlumeExecutionState::Inactive));
                CHECK(EstStateAt(trace, 5, PlumeExecutionState::Complete));
            }
        }
    }
}

// 규모 판정 Self 거리: 최대 판정(기본 반응 SleepAndLetParticlesFinish — 멀면 Inactive, 돌아오면
// Awaken), 최소 판정만(기본 반응 Awaken, bUseMaxDistance 기본 거짓 → M = 999999995904 — 반응
// SleepAndLetParticlesFinish면 최소 거리 안쪽에서 Inactive·밖으로 나가면 Active), 반응
// KillImmediately(→ Complete, 돌아와도 Complete), KillAfterParticlesFinish(입자 남으면
// Inactive·0이면 Complete), 걸리지 않은 쪽 반응이 KillAfterParticlesFinish여도 KillOnComplete 참,
// SleepAndClear Particles(그 프레임 InactiveClear — 다음 프레임 Inactive), System 출처가
// Scalability가 아니면 시스템 상태를 먼저 따라 규모 판정 바꾸기가 막힘. 생성 수 배율 probe는
// 1이다(Scale Spawn Count 거짓).
TEST(PlumeCook_EmitterStateDistance) {
    ModuleBench bench;
    REQUIRE(EstReady(bench));
    const std::initializer_list<float> away = {EstNearDistance, EstFarDistance, EstFarDistance,
                                               EstMiddleDistance, EstNearDistance};
    EstCase sleep = EstCaseOf(EstDistanceCall());
    EstDistances(sleep, away);
    EstTrace slept;
    EstCheck(bench, sleep, slept);
    CHECK(EstStateAt(slept, 1, PlumeExecutionState::Inactive));
    CHECK(EstStateAt(slept, 3, PlumeExecutionState::Active));

    EmitterStateCall nearOnly = EstDistanceCall();
    nearOnly.useMaxDistance = false;
    nearOnly.useMinDistance = true;
    nearOnly.minDistance = EstMinDistance;
    EstCase near = EstCaseOf(nearOnly);
    EstDistances(near, away);
    EstTrace awakened;
    EstCheck(bench, near, awakened);
    CHECK(EstStateAt(awakened, 0, PlumeExecutionState::Active));

    // 최소 판정 반응 SleepAndLetParticlesFinish: 최소 거리 안쪽(f < 0)이면 Inactive, 밖으로 나가면
    // Awaken이다.
    nearOnly.minResponse = EstResponse(PlumeExecutionStateManagement::SleepAndLetParticlesFinish);
    EstCase inside = EstCaseOf(nearOnly);
    EstDistances(inside, {EstMiddleDistance, EstNearDistance, EstNearDistance, EstMiddleDistance});
    EstTrace minSlept;
    EstCheck(bench, inside, minSlept);
    CHECK(EstStateAt(minSlept, 0, PlumeExecutionState::Active));
    CHECK(EstStateAt(minSlept, 1, PlumeExecutionState::Inactive));
    CHECK(EstStateAt(minSlept, 2, PlumeExecutionState::Inactive));
    CHECK(EstStateAt(minSlept, 3, PlumeExecutionState::Active));

    EmitterStateCall kill = EstDistanceCall();
    kill.maxResponse = EstResponse(PlumeExecutionStateManagement::KillImmediately);
    EstCase killed = EstCaseOf(kill);
    EstDistances(killed, away);
    EstTrace dead;
    EstCheck(bench, killed, dead);
    CHECK(EstStateAt(dead, 1, PlumeExecutionState::Complete));
    CHECK(EstStateAt(dead, 4, PlumeExecutionState::Complete));

    EmitterStateCall finish = EstDistanceCall();
    finish.maxResponse = EstResponse(PlumeExecutionStateManagement::KillAfterParticlesFinish);
    EstCase finishing = EstCaseOf(finish);
    EstDistances(finishing, {EstNearDistance, EstFarDistance});
    EstParticlesFrom(finishing, 3, 0);
    EstTrace finished;
    EstCheck(bench, finishing, finished);
    CHECK(EstStateAt(finished, 1, PlumeExecutionState::Inactive));
    CHECK(EstStateAt(finished, 3, PlumeExecutionState::Complete));

    EmitterStateCall otherSide = EstDistanceCall();
    otherSide.useMinDistance = true;
    otherSide.minDistance = EstMinDistance;
    otherSide.minResponse = EstResponse(PlumeExecutionStateManagement::KillAfterParticlesFinish);
    otherSide.maxResponse = EstResponse(PlumeExecutionStateManagement::KillImmediately);
    EstCase other = EstCaseOf(otherSide);
    EstDistances(other, {EstMiddleDistance, EstFarDistance});
    EstTrace kept;
    EstCheck(bench, other, kept);
    CHECK(EstStateAt(kept, 1, PlumeExecutionState::Inactive));

    EmitterStateCall clear = EstDistanceCall();
    clear.maxResponse = EstResponse(PlumeExecutionStateManagement::SleepAndClearParticles);
    EstCase clearing = EstCaseOf(clear);
    EstDistances(clearing, {EstNearDistance, EstFarDistance});
    EstTrace cleared;
    EstCheck(bench, clearing, cleared);
    CHECK(EstStateAt(cleared, 1, PlumeExecutionState::InactiveClear));
    CHECK(EstStateAt(cleared, 2, PlumeExecutionState::Inactive));

    EstCase follow = EstCaseOf(EstDistanceCall());
    EstDistances(follow, {EstNearDistance, EstNearDistance, EstFarDistance, EstNearDistance});
    EstSystemFrom(follow, 1, EstState(PlumeExecutionState::Inactive),
                  EstSource(PlumeExecutionStateSource::Owner));
    EstTrace followed;
    EstCheck(bench, follow, followed);
    CHECK(EstStateAt(followed, 3, PlumeExecutionState::Inactive));
    CHECK(followed.sources[3] == EstSource(PlumeExecutionStateSource::Owner));
}

// 가시성: 지연 경계(TimeSinceRendered = 지연은 걸리지 않음, 큼은 걸림), 같은 프레임에 거리 판정과
// 함께 걸리면 가시성이 덮음, 반응 KillAfterParticlesFinish는 KillOnComplete에 들지 않아 입자가
// 남아도 바로 Complete.
TEST(PlumeCook_EmitterStateVisibility) {
    ModuleBench bench;
    REQUIRE(EstReady(bench));
    const float rendered[EstDefaultFrames] = {0.5f, 1.0f, 1.5f, 2.0f, 0.2f, 0.2f, 3.0f, 0.0f};
    EmitterStateCall visible = EstSelf(EmitterLoopInfinite, EstShortLoop);
    visible.scalabilitySelf = true;
    visible.visibilityCulling = true;
    EstCase test = EstCaseOf(visible);
    for (usize frame = 0; frame < EstDefaultFrames; ++frame) {
        test.frame[frame].engine.timeSinceRendered = rendered[frame];
    }

    EstTrace trace;
    EstCheck(bench, test, trace);
    CHECK(EstStateAt(trace, 1, PlumeExecutionState::Active));
    CHECK(EstStateAt(trace, 2, PlumeExecutionState::Inactive));
    CHECK(EstStateAt(trace, 4, PlumeExecutionState::Active));

    EmitterStateCall both = visible;
    both.distanceCulling = true;
    both.useMaxDistance = true;
    both.maxResponse = EstResponse(PlumeExecutionStateManagement::KillImmediately);
    EstCase overlap = EstCaseOf(both);
    EstDistances(overlap, {EstNearDistance, EstFarDistance});
    for (EstFrame& frame : overlap.frame) {
        frame.engine.timeSinceRendered = 2.0f;
    }

    EstTrace covered;
    EstCheck(bench, overlap, covered);
    CHECK(EstStateAt(covered, 1, PlumeExecutionState::Inactive));

    EmitterStateCall finish = visible;
    finish.visibilityResponse =
        EstResponse(PlumeExecutionStateManagement::KillAfterParticlesFinish);
    EstCase finishing = EstCaseOf(finish);
    for (usize frame = 0; frame < EstDefaultFrames; ++frame) {
        finishing.frame[frame].engine.timeSinceRendered = rendered[frame];
    }

    EstTrace killed;
    EstCheck(bench, finishing, killed);
    CHECK(EstStateAt(killed, 2, PlumeExecutionState::Complete));
}

// 다시 깨우기(Self 반복·지연, 최대 거리 판정): 프레임 2–3 멀어 잠들고 4에 깨어난다. Reset Age On
// Awaken 참이면 4에 나이 0이고 5는 첫 프레임처럼(FirstFrame 참, 길이 다시 계산, LoopedAge = −지연),
// 거짓이면 나이가 이어진다. 소유자(Owner)가 재웠다 깨우면 출처가 Scalability가 아니라 되돌리지
// 않는다.
TEST(PlumeCook_EmitterStateAwaken) {
    ModuleBench bench;
    REQUIRE(EstReady(bench));
    const std::initializer_list<float> trip = {EstNearDistance, EstNearDistance, EstFarDistance,
                                               EstFarDistance, EstNearDistance};
    for (const bool reset : {false, true}) {
        EmitterStateCall call = EstDistanceCall();
        call.useLoopDelay = true;
        call.loopDelay = 0.05f;
        call.resetAgeOnAwaken = reset;
        EstCase test = EstCaseOf(call);
        EstDistances(test, trip);
        EstTrace trace;
        EstCheck(bench, test, trace);
        CHECK(EstStateAt(trace, 2, PlumeExecutionState::Inactive));
        CHECK(EstStateAt(trace, 4, PlumeExecutionState::Active));
        CHECK((trace.ages[4] == 0.0f) == reset);
    }

    EmitterStateCall owned = EstDistanceCall();
    owned.resetAgeOnAwaken = true;
    EstCase test = EstCaseOf(owned);
    const int32 owner = EstSource(PlumeExecutionStateSource::Owner);
    EstSystemFrom(test, 2, EstState(PlumeExecutionState::Inactive), owner);
    EstSystemFrom(test, 4, EstState(PlumeExecutionState::Active), owner);
    EstTrace trace;
    EstCheck(bench, test, trace);
    CHECK(EstStateAt(trace, 2, PlumeExecutionState::Inactive));
    CHECK(EstStateAt(trace, 4, PlumeExecutionState::Active));
    CHECK(trace.ages[4] != 0.0f);
}

// Scale Spawn Count 참(거리 판정 켬)은 PU8e3부터 컴파일된다(09.11.12절 — 엔진 원본 portType이
// 등록된 포트 class다): 메시지가 없고 포트 근원은 ScaleSpawnCountCurve의 CurvePort 하나다(값
// golden은 PU8e3b PlumeCurveModule_*).
TEST(PlumeCook_EmitterStateScaleSpawnCountCompiles) {
    ModuleBench bench;
    REQUIRE(EstReady(bench));
    EmitterStateCall call = EstDistanceCall();
    call.scaleSpawnCount = true;
    const EstCase test = EstCaseOf(call);
    EstStateEmitter es(bench, test);
    pct::SystemDoc system = EstSystem(bench);
    auto compiled = CompilePlumeSystem(BenchCompile::BenchRequest(bench, system, es.Emitters()));
    REQUIRE(static_cast<bool>(compiled));
    if (!compiled.Value().succeeded || !compiled.Value().messages.IsEmpty()) {
        for (const PlumeCompileMessage& message : compiled.Value().messages) {
            fprintf(stderr, "emitter state message %u: %.*s\n", static_cast<uint32>(message.code),
                    static_cast<int>(message.subject.View().ByteCount()),
                    message.subject.View().Data());
        }
    }

    CHECK(compiled.Value().succeeded);
    CHECK(compiled.Value().messages.IsEmpty());
    REQUIRE(compiled.Value().portSources.Size() == 1);
    CHECK(compiled.Value().portSources[0].kind == PlumePortSourceKind::Object);
    CHECK(PlumeTypeRegistry::Name(compiled.Value().portSources[0].type) == "CurvePort");
}

// PU8e3b Emitter State `Scale Spawn Count`(06.12.24절 판독 7): Self ∧ 거리 판정 ∧ Scale Spawn
// Count면 Transient.ScalabilityEmitterSpawnCountScale = Spawn Count Scale ×
// (bApplySpawnCountScaleByDistance ? SampleCurve(Spawn Count Scale By Distance, f) : 1)이다.
// 호스트는 소유자 LOD 거리를 0으로 주므로(엔진 프레임 기본값) f = (0 − Min) / (Max − Min)이고,
// 경우마다 Min·Max로 f를 정한다(0.8·0.9 — 엔진 기본 커브는 약 0.75까지 1이라 그 뒤의 기운 구간,
// 그리고 곱하지 않는 경우). 곱하는 경우는 표본이 1이 아님을 단언한다(곱하지 않는 경우와 구별).
// 두 프레임 뒤 인스턴스 값 A.Scalability.DistanceFraction과 probe A.ProbeSpawnScale을 기대 함수
// 값과 bit로 비교한다.
TEST(PlumeCurveModule_EmitterStateScaleSpawnCount) {
    struct Case {
        float minDistance;
        float maxDistance;
        bool apply;
    };

    constexpr float spawnScale = 1.7f;
    constexpr float noCurveScale = 1.0f;
    // f = (0 − Min) / (Max − Min) = 0.9·0.8이다.
    const Case cases[] = {
        {-9000.0f, 1000.0f, true}, {-4000.0f, 1000.0f, true}, {-4000.0f, 1000.0f, false}};
    ModuleBench bench;
    REQUIRE(EstReady(bench));
    for (const Case& item : cases) {
        EmitterStateCall call = EstDistanceCall();
        call.scaleSpawnCount = true;
        call.useMinDistance = true;
        call.minDistance = item.minDistance;
        call.maxDistance = item.maxDistance;
        call.applyByDistance = item.apply;
        call.spawnCountScale = spawnScale;
        const EstCase test = EstCaseOf(call);
        EstStateEmitter es(bench, test);
        pct::SystemDoc system = EstSystem(bench);
        BenchCompile compiled(bench, system, es.Emitters());
        CurveRig rig(bench, compiled.data);
        PlumeCurveLut reference(bench.env.allocator);
        REQUIRE(CurveRigPrepare<CurvePort>(bench, compiled, rig, PlumeEngineScriptEmitterStateId,
                                           "CurvePort", reference));
        REQUIRE(rig.Run());
        EmitterStateEngine engine;
        const float fraction =
            VmDiv(engine.lodDistance - item.minDistance, item.maxDistance - item.minDistance);
        call.distanceScale = PlumeSampleCurveLut(reference, CurveRigScalarComponents,
                                                 CurveRigFirstComponent, fraction);
        if (item.apply) {
            CHECK(call.distanceScale != noCurveScale);
        }

        EmitterStateValues values;
        EmitterStateProbe probe;
        EmitterScalability(call, engine, values, probe);
        CHECK(pct::FloatBits(rig.InstanceFloat(EstFractionName)) == pct::FloatBits(fraction));
        CHECK(pct::FloatBits(values.distanceFraction) == pct::FloatBits(fraction));
        const float actual = rig.InstanceFloat(EstSpawnScaleProbe);
        if (pct::FloatBits(actual) != pct::FloatBits(probe.spawnCountScale)) {
            fprintf(stderr, "emitter state spawn scale %.9g, expected %.9g\n", actual,
                    probe.spawnCountScale);
        }

        CHECK(pct::FloatBits(actual) == pct::FloatBits(probe.spawnCountScale));
    }
}

// 자산: 버전·노출·분류·설명·mask·의존(UE 그대로 — Emitter State는 제공 셋·필요 SystemState).
TEST(PlumeCook_EmitterStateAssets) {
    ModuleBench bench;
    REQUIRE(EstReady(bench));
    const PlumeScriptVersion& change = bench.VersionOf(PlumeEngineScriptEmitterChangeStateId);
    CHECK(change.version.major == 1);
    CHECK(change.version.minor == 0);
    CHECK(BenchTextIs(change.description,
                      "Changes the Execution State of an emitter and checks for invalid state "
                      "changes."));
    CHECK(change.moduleUsageMask == 771);
    CHECK(change.providedDependencies.IsEmpty());
    CHECK(change.moduleDependencies.IsEmpty());

    const PlumeScriptVersion& state = bench.VersionOf(PlumeEngineScriptEmitterStateId);
    CHECK(state.version.major == 1);
    CHECK(state.version.minor == 0);
    CHECK(BenchTextIs(state.description, "Manages the Life Cycle behavior "));
    CHECK(state.moduleUsageMask == 1024);
    REQUIRE(state.providedDependencies.Size() == 3);
    CHECK(state.providedDependencies[0] == bench.env.Intern("EmitterLifeCycle"));
    CHECK(state.providedDependencies[1] == bench.env.Intern("EmitterState"));
    CHECK(state.providedDependencies[2] == bench.env.Intern("FirstFrame"));
    REQUIRE(state.moduleDependencies.Size() == 1);
    const PlumeModuleDependency& system = state.moduleDependencies[0];
    CHECK(system.id == bench.env.Intern("SystemState"));
    CHECK(system.type == PlumeModuleDependencyType::PreDependency);
    CHECK(system.scriptConstraint == PlumeModuleDependencyConstraint::AllScripts);
    CHECK(system.requiredVersion.IsEmpty());
    CHECK(system.evaluateUsageMask == PlumeModuleDependencyAllUsages);

    for (const PlumeScriptVersion* version : {&change, &state}) {
        CHECK(version->libraryVisibility == PlumeLibraryVisibility::Library);
        CHECK(!version->suggested);
        CHECK(BenchTextIs(version->category, "Emitter"));
        CHECK(version->keywords.IsEmpty());
    }
}

} // namespace rocks::plume_cook_test
