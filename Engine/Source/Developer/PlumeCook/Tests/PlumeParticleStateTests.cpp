#include "PlumeFunctionBench.h"

#include <Base/InitializerList.h>
#include <Platform/Memory.h>
#include <Plume/PlumeLibraryVisibility.h>
#include <Plume/PlumeScriptVersion.h>
#include <PlumeCompiler/PlumeCompileTag.h>
#include <PlumeSchema/PlumeSelectNodeProperties.generated.h>
#include <TestSupport/Test.h>

#include <stdio.h>

// PU4f3c Particle State golden이다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.20-UpdateForceModules.ko.md "PU4f3c Drag·Particle State"): 엔진 원본
// Modules/Update/Lifetime/ParticleState를 입자 갱신에 부르고 여러 프레임(BenchFrames) 돌려,
// 프레임마다 살아 남은 행과 그 Particles.Age·NormalizedAge·FirstFrame 출력을 float로 같은 차례(판독
// 식)로 계산한 값과 bit로 비교한다. 행은 입자 생성이 쓴 Particles.Lifetime(행마다 다른 값 —
// Engine.ExecIndex Select)으로 구별한다. VM은 죽은 행을 지우고 남은 행을 차례대로 앞으로 모은다.
// 컴파일 태그 둘도 본다.
namespace rocks::plume_cook_test {

namespace {

namespace pct = plume_compiler_test;

// 프레임 수다(BenchDeltaTime 0.25 × 8 = 수명 셋을 모두 넘는다).
constexpr usize PsFrames = 8;
constexpr StringView PsCall = "ParticleState";
constexpr StringView PsLifetimeName = "Particles.Lifetime";
constexpr StringView PsAgeName = "Particles.Age";
constexpr StringView PsNormalizedName = "Particles.NormalizedAge";
constexpr StringView PsFirstName = "Particles.FirstProbe";
constexpr StringView PsKillPin = "Kill Particles When Lifetime Has Elapsed";
constexpr StringView PsLoopName = "ParticleState.Loop Particles Lifetime";
constexpr StringView PsLetDieName =
    "ParticleState.Let Infinitely Lived Particles Die When Emitter Deactivates";
constexpr StringView PsDeltaTimeName = "ParticleState.DeltaTime";
constexpr StringView PsLifetimeInputName = "ParticleState.Lifetime";
// 이미터 속성은 이미터 별칭 이름으로 읽는다(시험 이미터 A — 6.12.11절).
constexpr StringView PsEmitterStateName = "A.ExecutionState";
constexpr StringView PsSystemStateName = "System.ExecutionState";
constexpr StringView PsAliveName = "DataInstance.Alive";
constexpr StringView PsInfiniteTag = "bIsInfinitelyLived";
constexpr StringView PsCanDieTag = "bCanDieWhenEmitterDeactivates";
// 판독 상수다(06.12.20 Particle State 1.2).
constexpr float PsLifetimeFloor = 1.0e-5f;
constexpr float PsFirstFrameLifetime = 1.0e-6f;
constexpr float PsDeactivateMargin = 1.0e-4f;
constexpr int32 PsActive = 0;
constexpr int32 PsInactive = 1;
constexpr int32 PsComplete = 3;
// 입력 override 없음 표지다(수명·DeltaTime은 음수가 아니다).
constexpr float PsNoOverride = -1.0f;

// golden 경우다.
struct PsCase {
    // 행마다 수명이다(입자 생성이 Particles.Lifetime에 쓴다 — 행 구별에도 쓰므로 서로 다르다).
    float lifetimes[BenchRows] = {0.5f, 1.0f, 1.5f};
    // static Kill Particles When Lifetime Has Elapsed다.
    bool kill = true;
    // 거짓이면 호출 노드에 static 핀을 두지 않는다(모듈 기본값 참 — kill도 참이어야 한다).
    bool declareKill = true;
    // 입자 생성이 Particles.Age에 쓰는 값이다(0이 아니면 첫 프레임 예외가 없다).
    float spawnAge = 0.0f;
    // 갱신 사슬이 Particle State 앞에서 DataInstance.Alive를 거짓으로 쓴다(되살리지 않는다).
    bool priorDead = false;
    // 입력 Loop Particles Lifetime·Let Infinitely Lived Particles Die When Emitter
    // Deactivates다(거짓이면 쓰지 않는다 — 기본값).
    bool loop = false;
    bool letDie = false;
    // 인스턴스 실행 상태다(시스템 갱신 결과 열을 고친다). activeFrames 앞 프레임은 둘 다 Active다
    // (프레임 사이에 비활성화되는 경우).
    int32 emitterState = PsActive;
    int32 systemState = PsActive;
    usize activeFrames = 0;
    // DeltaTime·Lifetime 입력 override다(PsNoOverride면 기본값 —
    // Engine.DeltaTime·Particles.Lifetime).
    float deltaTime = PsNoOverride;
    float lifetime = PsNoOverride;
};

// 입자 하나의 기대 상태다.
struct PsParticle {
    float lifetime = 0.0f;
    float age = 0.0f;
    float normalized = 0.0f;
    bool first = false;
    bool alive = true;
};

// frame의 이미터·시스템 실행 상태다.
int32 PsEmitterState(const PsCase& test, usize frame) noexcept {
    return frame < test.activeFrames ? PsActive : test.emitterState;
}

int32 PsSystemState(const PsCase& test, usize frame) noexcept {
    return frame < test.activeFrames ? PsActive : test.systemState;
}

// 판독 식 한 프레임이다(같은 차례 — float 연산 하나씩).
void PsStep(const PsCase& test, usize frame, PsParticle& particle) noexcept {
    if (test.priorDead) {
        particle.alive = false;
    }

    const float deltaTime = test.deltaTime == PsNoOverride ? BenchDeltaTime : test.deltaTime;
    const float lifetime = test.lifetime == PsNoOverride ? particle.lifetime : test.lifetime;
    const float previous = particle.age;
    const float updated = previous + deltaTime;
    const float safe = VmMax(lifetime, PsLifetimeFloor);
    const bool firstAge = previous == 0.0f;
    if (test.kill) {
        particle.first = firstAge;
        particle.alive =
            particle.alive && ((firstAge && PsFirstFrameLifetime < lifetime) || updated < safe);
        particle.age = updated;
        particle.normalized = VmClamp(VmDiv(updated, safe), 0.0f, 1.0f);
        return;
    }

    const bool deactivating = test.letDie && (PsEmitterState(test, frame) != PsActive ||
                                              PsSystemState(test, frame) != PsActive);
    const bool looping = test.loop && !deactivating;
    particle.first = test.loop ? (safe <= updated || firstAge) : firstAge;
    particle.age = looping ? VmFmod(updated, safe) : updated;
    const float threshold = safe - PsDeactivateMargin;
    if (threshold < particle.age && deactivating) {
        particle.alive = false;
    }

    particle.normalized = VmDiv(particle.age, safe);
}

// 입자 생성 직후 상태다(행마다 수명, 나이는 spawnAge).
void PsInit(const PsCase& test, PsParticle (&particles)[BenchRows]) noexcept {
    for (usize row = 0; row < BenchRows; ++row) {
        particles[row].lifetime = test.lifetimes[row];
        particles[row].age = test.spawnAge;
    }
}

// 입자 생성: Particles.Lifetime = Select(Engine.ExecIndex){행마다 수명}, spawnAge가 0이 아니면
// Particles.Age도 쓴다.
void PsWriteLifetimes(BenchFunctionEmitter& function, const PsCase& test) noexcept {
    pct::ScriptDoc& doc = function.emitter.doc;
    PlumeSelectNodeProperties select(doc.env.allocator);
    select.selectorType = doc.env.Intern("int");
    select.caseCount = static_cast<int32>(BenchRows);
    doc.env.Pins(select.outputs, {{"Value", "float"}});
    const Guid choose = doc.Add(PlumeNodeKind::Select, select);
    const StringView cases[BenchRows] = {"Value if 0", "Value if 1", "Value if 2"};
    for (usize row = 0; row < BenchRows; ++row) {
        function.SetFloat(choose, cases[row], test.lifetimes[row]);
    }

    const Guid get = doc.MapGet({{"Engine.ExecIndex", "int"}});
    const Guid set = doc.MapSet({{PsLifetimeName, "float"}});
    doc.Connect(function.spawn.node, function.spawn.pin, get, "Source");
    doc.Connect(get, "Engine.ExecIndex", choose, "Selector");
    doc.Connect(choose, "Value", set, PsLifetimeName);
    function.spawn.Then(set);
    if (test.spawnAge != 0.0f) {
        function.spawn.Write(PsAgeName, "float", pct::FloatBytes({test.spawnAge}));
    }
}

// 입자 갱신 사슬: 입력 override → Particle State → FirstFrame 출력을 probe로.
void PsBuild(BenchFunctionEmitter& function, const PsCase& test) noexcept {
    PsWriteLifetimes(function, test);
    BenchChain& update = function.update;
    if (test.loop) {
        update.Write(PsLoopName, "bool", pct::IntBytes({VmTrue}));
    }

    if (test.letDie) {
        update.Write(PsLetDieName, "bool", pct::IntBytes({VmTrue}));
    }

    if (test.deltaTime != PsNoOverride) {
        update.Write(PsDeltaTimeName, "float", pct::FloatBytes({test.deltaTime}));
    }

    if (test.lifetime != PsNoOverride) {
        update.Write(PsLifetimeInputName, "float", pct::FloatBytes({test.lifetime}));
    }

    if (test.priorDead) {
        update.Write(PsAliveName, "bool", pct::IntBytes({0}));
    }

    if (test.declareKill) {
        const Guid call = function.Call(PsCall, PlumeEngineScriptParticleStateId,
                                        {{"Source", "parameterMap"}, {PsKillPin, "bool", true}},
                                        {{"Dest", "parameterMap"}});
        function.SetBool(call, PsKillPin, test.kill);
        update.Then(call);
    } else {
        pct::Need(test.kill, "particle state case without the static expects kill");
        update.Then(function.Call(PsCall, PlumeEngineScriptParticleStateId,
                                  {{"Source", "parameterMap"}}, {{"Dest", "parameterMap"}}));
    }

    update.Copy("Output.ParticleState.FirstFrame", PsFirstName, "bool");
}

// 컴파일 태그 tags에 name(bool)이 상수 value로 있는가.
bool PsTagConstant(const Array<PlumeCompileTag>& tags, StringView name, bool value) noexcept {
    for (const PlumeCompileTag& tag : tags) {
        if (tag.name.View() == name) {
            int32 bits = 0;
            if (tag.type != PlumeTypes::Bool || !tag.source.IsEmpty() ||
                tag.value.Size() != sizeof(bits)) {
                return false;
            }

            platform::MemoryCopy(&bits, tag.value.Data(), sizeof(bits));
            return bits == (value ? VmTrue : 0);
        }
    }

    return false;
}

// 태그와 입자 갱신 uniform을 stderr에 찍는다(태그·실행 상태 판정이 실패한 원인 진단용).
void PsPrintCompiled(const BenchCompile& compiled) noexcept {
    for (const PlumeCompileTag& tag : compiled.particleUpdateTags) {
        fprintf(stderr, "particle state tag \"%.*s\" source \"%.*s\" bytes %u\n",
                static_cast<int>(tag.name.View().ByteCount()), tag.name.View().Data(),
                static_cast<int>(tag.source.View().ByteCount()), tag.source.View().Data(),
                static_cast<uint32>(tag.value.Size()));
    }

    for (const PlumeCompiledUniformData& uniform :
         BenchFirstEmitter(compiled.data).particleUpdate.uniforms) {
        fprintf(stderr, "particle state uniform \"%.*s\" kind %u\n",
                static_cast<int>(uniform.name.View().ByteCount()), uniform.name.View().Data(),
                static_cast<uint32>(uniform.source.kind));
    }
}

// 행 row가 particle과 bit까지 같은가.
bool PsRowIs(pct::VmRun& run, usize row, const PsParticle& particle) noexcept {
    return pct::FloatBits(run.OutFloat(PsLifetimeName, 0, row)) ==
               pct::FloatBits(particle.lifetime) &&
           pct::FloatBits(run.OutFloat(PsAgeName, 0, row)) == pct::FloatBits(particle.age) &&
           pct::FloatBits(run.OutFloat(PsNormalizedName, 0, row)) ==
               pct::FloatBits(particle.normalized) &&
           run.OutInt(PsFirstName, 0, row) == (particle.first ? VmTrue : 0);
}

void PsCheck(const PsCase& test) noexcept {
    ModuleBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.ImportAll());
    BenchFunctionEmitter function(bench);
    PsBuild(function, test);
    BenchFunctionCompile compiled(function, false);
    REQUIRE(compiled.Clean());

    // 컴파일 태그(입자 갱신 단계 — 이미터 접두사 없음): 죽임 참이면 무한 아님·죽을 수 있음 상수,
    // 거짓이면 무한이고 죽을 수 있음은 Let Die 입력 값이다. bool 입력은 즉시 상수 타입이 아니라(UE
    // IsRapidIterationType) 쓰지 않으면 핀 기본값 거짓 상수다.
    const Array<PlumeCompileTag>& tags = compiled.compiled.particleUpdateTags;
    const bool tagsMatch = tags.Size() == 2 && PsTagConstant(tags, PsInfiniteTag, !test.kill) &&
                           PsTagConstant(tags, PsCanDieTag, test.kill || test.letDie);
    CHECK(tagsMatch);
    if (!tagsMatch) {
        PsPrintCompiled(compiled.compiled);
    }

    PsParticle particles[BenchRows];
    PsInit(test, particles);
    usize visited = 0;
    usize expectedFrames = 0;
    bool rowsMatch = true;
    // 실행 상태는 죽임 거짓 갈래만 읽는다: 죽임 참이면 그 uniform이 없다(static 갈래를 지운다).
    // 죽임 거짓이고 Let Die가 참이면 둘 다 있다. Let Die 거짓은 상수 bool이라 그 읽기가 접힐 수
    // 있어 있음·없음을 단언하지 않는다(값은 쓰되 결과만 본다).
    const auto prepare = [&](usize frame, pct::VmRun& instance) noexcept {
        const PlumeCompiledSystemData& data = compiled.compiled.data;
        const bool emitter =
            BenchSetInstanceInt(data, instance, PsEmitterStateName, PsEmitterState(test, frame));
        const bool system =
            BenchSetInstanceInt(data, instance, PsSystemStateName, PsSystemState(test, frame));
        const bool expected = test.kill ? !emitter && !system : !test.letDie || (emitter && system);
        CHECK(expected);
        if (!expected) {
            PsPrintCompiled(compiled.compiled);
        }
    };

    const auto visit = [&](usize frame, pct::VmRun& run, usize alive) noexcept {
        visited = frame + 1;
        usize expectedAlive = 0;
        for (PsParticle& particle : particles) {
            if (!particle.alive) {
                continue;
            }

            PsStep(test, frame, particle);
            if (particle.alive) {
                rowsMatch =
                    rowsMatch && expectedAlive < alive && PsRowIs(run, expectedAlive, particle);
                ++expectedAlive;
            }
        }

        rowsMatch = rowsMatch && expectedAlive == alive;
        if (!rowsMatch) {
            fprintf(stderr, "particle state frame %u: %u rows, expected %u\n",
                    static_cast<uint32>(frame), static_cast<uint32>(alive),
                    static_cast<uint32>(expectedAlive));
        }
    };

    BenchFrames(compiled.compiled.data, BenchValues, PsFrames, prepare, visit);
    CHECK(rowsMatch);

    // 프레임은 모두 돌거나, 마지막 입자가 죽은 프레임에서 멈춘다.
    PsParticle replay[BenchRows];
    PsInit(test, replay);
    for (usize frame = 0; frame < PsFrames; ++frame) {
        bool any = false;
        for (PsParticle& particle : replay) {
            if (particle.alive) {
                PsStep(test, frame, particle);
                any = any || particle.alive;
            }
        }

        expectedFrames = frame + 1;
        if (!any) {
            break;
        }
    }

    CHECK(visited == expectedFrames);
}

} // namespace

TEST(PlumeCook_ParticleStateKill) {
    // 죽임 참: 수명 끝 프레임에 죽는다(0.5·1·1.5 → 2·4·6번째 프레임), 정규화 나이는 saturate.
    PsCheck(PsCase{});
    // 수명 0은 첫 프레임에 죽고(Lifetime > 1e-6 아님), 2e-6은 첫 프레임만 산다(LifetimeSafe 1e-5).
    PsCase tiny;
    tiny.lifetimes[0] = 0.0f;
    tiny.lifetimes[1] = 2.0e-6f;
    tiny.lifetimes[2] = 0.75f;
    PsCheck(tiny);
    // DeltaTime·Lifetime override(모든 행 수명 0.3, 0.1씩).
    PsCase overrides;
    overrides.deltaTime = 0.1f;
    overrides.lifetime = 0.3f;
    PsCheck(overrides);
    // 죽임 참은 Let Die·실행 상태를 보지 않는다.
    PsCase deactivated;
    deactivated.letDie = true;
    deactivated.emitterState = PsInactive;
    PsCheck(deactivated);
    // 수명 정확히 1e-6은 첫 프레임 예외가 없다(Lifetime > 1e-6 — 엄격 비교).
    PsCase exact;
    exact.lifetimes[0] = PsFirstFrameLifetime;
    exact.lifetimes[1] = 2.0e-6f;
    exact.lifetimes[2] = 0.75f;
    PsCheck(exact);
    // 입자 생성이 나이를 쓰면(0 아님) 첫 프레임 예외가 없고 FirstFrame도 거짓이다.
    PsCase aged = tiny;
    aged.lifetimes[0] = 0.5f;
    aged.spawnAge = 0.1f;
    PsCheck(aged);
    // 앞 모듈이 죽인 입자는 되살리지 않는다.
    PsCase dead;
    dead.priorDead = true;
    PsCheck(dead);
    // static 핀을 두지 않은 호출은 모듈 기본값(죽임 참)이다.
    PsCase unset;
    unset.declareKill = false;
    PsCheck(unset);
}

TEST(PlumeCook_ParticleStateInfinite) {
    // 죽임 거짓: 나이는 계속 늘고 정규화 나이는 saturate가 없다(1을 넘는다).
    PsCase infinite;
    infinite.kill = false;
    PsCheck(infinite);
    // 반복: fmod(나이, 수명), FirstFrame은 한 바퀴를 넘을 때마다 참.
    PsCase loop = infinite;
    loop.loop = true;
    PsCheck(loop);
    // 반복 + Lifetime override.
    PsCase loopOverride = loop;
    loopOverride.lifetime = 0.6f;
    PsCheck(loopOverride);
    // 수명 0 근처: LifetimeSafe 1e-5로 나눈다(반복 없음·반복 — fmod(나이, 1e-5)).
    PsCase nearZero = infinite;
    nearZero.lifetimes[0] = 0.0f;
    nearZero.lifetimes[1] = 2.0e-6f;
    nearZero.lifetimes[2] = 0.5f;
    PsCheck(nearZero);
    PsCase nearZeroLoop = nearZero;
    nearZeroLoop.loop = true;
    PsCheck(nearZeroLoop);
}

TEST(PlumeCook_ParticleStateDeactivate) {
    // Let Die × 이미터·시스템 상태: 비활성화 중이면 반복을 멈추고 나이가 수명 − 1e-4를 넘으면
    // 죽는다.
    struct DeactivateCase {
        bool letDie;
        int32 emitterState;
        int32 systemState;
        bool loop;
    };

    const DeactivateCase cases[] = {
        {true, PsInactive, PsActive, true},    {true, PsActive, PsComplete, true},
        {true, PsInactive, PsInactive, false}, {true, PsActive, PsActive, true},
        {false, PsInactive, PsInactive, true}, {false, PsInactive, PsActive, false},
    };

    for (const DeactivateCase& entry : cases) {
        PsCase test;
        test.kill = false;
        test.letDie = entry.letDie;
        test.emitterState = entry.emitterState;
        test.systemState = entry.systemState;
        test.loop = entry.loop;
        PsCheck(test);
    }

    // 반복 중 비활성화: 세 프레임은 Active로 돌다가(나이 fmod) 넷째 프레임부터 이미터 Inactive —
    // 반복을 멈추고 나이가 수명 − 1e-4를 넘으면 죽는다.
    PsCase switched;
    switched.kill = false;
    switched.loop = true;
    switched.letDie = true;
    switched.emitterState = PsInactive;
    switched.activeFrames = 3;
    PsCheck(switched);
    // 죽임 거짓·아직 Active: 앞 모듈이 죽인 입자는 If 거짓 갈래(앞 Alive를 그대로)로 죽은 채 남아
    // 첫 프레임에 모두 지워진다(전환 부분까지 가지 않는다).
    PsCase dead = switched;
    dead.priorDead = true;
    PsCheck(dead);
    // 죽임 거짓·첫 프레임부터 비활성화 중: 나이가 아직 수명 − 1e-4 아래라 If 거짓 갈래이고, 앞
    // 모듈이 죽인 입자는 역시 되살아나지 않는다.
    PsCase deadDeactivating = dead;
    deadDeactivating.activeFrames = 0;
    PsCheck(deadDeactivating);
}

// 자산: 라이브러리 메타데이터, UE 버전 데이터의 changeNote·제공 의존 셋(모듈 의존 없음).
TEST(PlumeCook_ParticleStateAsset) {
    ModuleBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.ImportAll());
    const PlumeScriptVersion& state = bench.VersionOf(PlumeEngineScriptParticleStateId);
    CHECK(state.version.major == 1);
    CHECK(state.version.minor == 2);
    CHECK(state.libraryVisibility == PlumeLibraryVisibility::Library);
    CHECK(BenchTextIs(state.category, "Lifetime"));
    CHECK(state.moduleUsageMask == 160);
    CHECK(BenchTextIs(state.changeNote,
                      "FirstFrame should now be more stable and don't produce double FirstFrames"));
    CHECK(state.moduleDependencies.IsEmpty());
    const StringView provided[] = {"UpdateAge", "ParticleState", "FirstFrame"};
    REQUIRE(state.providedDependencies.Size() == sizeof(provided) / sizeof(provided[0]));
    for (usize index = 0; index < sizeof(provided) / sizeof(provided[0]); ++index) {
        CHECK(state.providedDependencies[index] == bench.env.Intern(provided[index]));
    }
}

} // namespace rocks::plume_cook_test
