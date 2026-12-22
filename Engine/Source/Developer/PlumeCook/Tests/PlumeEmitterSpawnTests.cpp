#include "PlumeEmitterExpected.h"

#include <Base/InitializerList.h>
#include <Plume/PlumeEngineTypes.h>
#include <Plume/PlumeLibraryVisibility.h>
#include <Plume/PlumeModuleDependency.h>
#include <Plume/PlumeModuleDependencyUsage.h>
#include <Plume/PlumeScriptVersion.h>
#include <PlumeVm/PlumeVmOpcode.h>
#include <TestSupport/Test.h>

#include <stdio.h>

// PU4f5b 이미터 생성 모듈 golden이다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.23-EmitterSpawnModules.ko.md "PU4f5b 시험"): 엔진 원본 Modules/Emitter/SpawnRate·
// SpawnBurst_Instantaneous를 이미터 갱신에 부르고 시스템을 여러 프레임(BenchSystemFrames) 돌려,
// 프레임마다 SpawnInfo 열 네 성분·나머지 열·HasSpawnedThisFrame probe를 판독
// 식(PlumeEmitterExpected.h) 값과 bit로 비교한다. LoopedAge·LoopCount는 이미터 생성 사슬이 만든
// 인스턴스 속성이고 prepare가 프레임마다 입력 열을 고친다(Emitter State 대신). 엔진 스크립트
// 가져오기가 시간의 대부분이라 시험 하나는 bench를 한 번 만들어 경우마다 넘긴다.
namespace rocks::plume_cook_test {

namespace {

namespace pct = plume_compiler_test;

// 시스템 갱신 프레임 수다.
constexpr usize EsFrames = 5;
// Spawn Rate 시험의 DeltaTime이다(나머지가 드러나게 정수 배가 아닌 값).
constexpr float EsRateDelta = 0.0731f;
// Spawn Burst 시험의 DeltaTime이다(Age − dt가 float로 정확해 창 경계 t0가 정확히 0이게).
constexpr float EsBurstDelta = 0.125f;
// 엔진 값이다(TickCount는 기준 + 프레임 번호, 묶음 seed는 0이 아닌 값).
constexpr int32 EsTickBase = 0x2F1;
constexpr int32 EsEmitterSeed = 0x51D3;
// Spawn Rate 비율이다: 정수가 아닌 비율(나머지 누적), 확률 시험 비율(프레임마다 Count > 0이라
// 생성 없는 프레임은 확률에서만 나옴), 큰 비율(f2i 범위 안), 음수 비율, 아주 작은 음수 비율
// (s = −7.31e−9 → floor −1, 나머지 1.0f, 다음 프레임 InterpStartDT = rcp(R) × 0 = −0.0).
constexpr float EsFractionalRate = 13.7f;
constexpr float EsProbabilityRate = 40.0f;
constexpr float EsLargeRate = 5000.0f;
constexpr float EsNegativeRate = -7.3f;
constexpr float EsTinyNegativeRate = -1.0e-7f;
// 늘 창 안인 Burst 값이다(Spawn Time 0.25, Age 덮기 0.3).
constexpr float EsWindowTime = 0.25f;
constexpr float EsOverrideAge = 0.3f;
// 확률 시험 값이다(결정성: 대략 반이 생성, 비결정성: 늘 없음·늘 있음).
constexpr float EsHalfProbability = 0.5f;
constexpr float EsNeverProbability = -1.0f;
constexpr float EsAlwaysProbability = 2.0f;
// 비결정 난수 자리 값이다(확률 −1·2 비교는 [0, 1) 어느 값이든 같다).
constexpr float EsUnknownRandom = 0.5f;
// seed 난수의 s1이다(Spawn Rate — Get Random Info 이미터 단계 0, Spawn Burst — Seed 저장 값 −1).
constexpr int32 EsRateSeed1 = 0;
constexpr int32 EsBurstSeed1 = -1;

constexpr StringView EsRateCallName = "SpawnRate";
constexpr StringView EsBurstCallName = "SpawnBurst_Instantaneous";
constexpr StringView EsProbabilityPin = "Use Spawn Probability";
constexpr StringView EsLoopLimitPin = "UseLoopCountLimit";
constexpr StringView EsScalabilityName = "Transient.ScalabilityEmitterSpawnCountScale";
// 인스턴스 열 이름이다(이미터 A — Emitter.는 A., Module.은 호출 이름).
constexpr StringView EsRateInfo = "A.SpawnRate.SpawnOutputInfo";
constexpr StringView EsRateRemainder = "A.SpawnRate.SpawnRemainder";
constexpr StringView EsBurstInfo = "A.SpawnBurst_Instantaneous.SpawnBurst";
constexpr StringView EsRateSpawned = "A.RateSpawned";
constexpr StringView EsRateCanSpawn = "A.RateCanSpawn";
constexpr StringView EsBurstSpawned = "A.BurstSpawned";
constexpr StringView EsLoopedAge = "A.LoopedAge";
constexpr StringView EsLoopCount = "A.LoopCount";
// PlumeSpawnInfo 성분 자리(종류별 차례): int Count·SpawnGroup, float InterpStartDt·IntervalDt.
constexpr uint32 EsCountComponent = 0;
constexpr uint32 EsGroupComponent = 1;
constexpr uint32 EsStartComponent = 0;
constexpr uint32 EsIntervalComponent = 1;

// 프레임 일정이다: LoopedAge = ageStart + 프레임 × ageStep, LoopCount는 loopPerFrame이면 프레임
// 번호(아니면 0), Transient 배율은 writeScalability일 때만 사슬이 쓴다.
struct EsSchedule {
    float deltaTime = EsRateDelta;
    float ageStart = 0.0f;
    float ageStep = EsRateDelta;
    bool loopPerFrame = false;
    float engineScale = 1.0f;
    bool writeScalability = false;
    float scalability = 1.0f;
    bool determinism = true;
};

// 이미터 하나의 모듈 호출이다(Spawn Rate 다음 Spawn Burst 차례).
struct EsModules {
    bool rate = false;
    SpawnRateCall rateCall;
    bool burst = false;
    SpawnBurstCall burstCall;
};

// 경우 하나에서 기대값이 생성한 프레임 수다(확률 시험이 생성·비생성 프레임이 모두 있는지 본다).
struct EsTally {
    usize rateSpawned = 0;
    usize burstSpawned = 0;
};

EmitterFrame EsFrameOf(const EsSchedule& schedule, usize frame) noexcept {
    EmitterFrame out;
    out.deltaTime = schedule.deltaTime;
    out.loopedAge = schedule.ageStart + static_cast<float>(frame) * schedule.ageStep;
    out.loopCount = schedule.loopPerFrame ? static_cast<int32>(frame) : 0;
    out.engineScale = schedule.engineScale;
    out.scalability = schedule.writeScalability ? schedule.scalability : 1.0f;
    return out;
}

// 시험 엔진 값이다: 프레임 current의 DeltaTime·TickCount·Engine 배율과 묶음 seed.
struct EsEngine {
    const EsSchedule& schedule;
    const usize& current;

    uint32 operator()(PlumeUniformSourceKind kind, StringView name,
                      uint32 component) const noexcept {
        if (kind == PlumeUniformSourceKind::Engine && component == 0) {
            if (name == "Engine.DeltaTime") {
                return pct::FloatBits(schedule.deltaTime);
            }

            if (name == "Engine.Emitter.SpawnCountScale") {
                return pct::FloatBits(schedule.engineScale);
            }

            if (name == "Engine.System.TickCount") {
                return static_cast<uint32>(EsTickBase + static_cast<int32>(current));
            }

            if (name == "Emitter.RandomSeed") {
                return static_cast<uint32>(EsEmitterSeed);
            }
        }

        return BenchValues(kind, name, component);
    }
};

// 생성 모듈 시험 이미터다: 이미터 생성 사슬이 실행 상태·LoopedAge·LoopCount를 쓰고(인스턴스 속성),
// 이미터 갱신 사슬에 시험이 호출을 넣는다. 입자 단계는 통과.
struct EsEmitter {
    explicit EsEmitter(ModuleBench& bench) noexcept
        : emitter(bench.env), spawn(emitter.doc, emitter.map), update(emitter.doc, emitter.map) {
        spawn.Write("Emitter.ExecutionState", PlumeExecutionStateTypeName, pct::IntBytes({0}));
        spawn.Write("Emitter.LoopedAge", "float", pct::FloatBytes({0.0f}));
        spawn.Write("Emitter.LoopCount", "int", pct::IntBytes({0}));
    }

    void Finish(bool determinism) noexcept {
        spawn.End(emitter.emitterSpawn);
        update.End(emitter.emitterUpdate);
        emitter.Pass(emitter.particleSpawn);
        emitter.Pass(emitter.particleUpdate);
        entries[0] = emitter.Entry(0, pct::SystemEmitterA);
        entries[0].determinism = determinism;
    }

    Span<const PlumeSystemCompileEmitter> Emitters() const noexcept {
        return Span<const PlumeSystemCompileEmitter>(entries);
    }

    pct::SystemEmitterDoc emitter;
    BenchChain spawn;
    BenchChain update;
    PlumeSystemCompileEmitter entries[1];
};

void EsWriteFloat(BenchChain& chain, StringView name, float value, float base) noexcept {
    if (pct::FloatBits(value) != pct::FloatBits(base)) {
        chain.Write(name, "float", pct::FloatBytes({value}));
    }
}

void EsWriteInt(BenchChain& chain, StringView name, int32 value, int32 base) noexcept {
    if (value != base) {
        chain.Write(name, "int", pct::IntBytes({value}));
    }
}

// Spawn Rate 호출을 사슬에 넣는다(기본값과 다른 입력만 호출 앞 사슬 쓰기로 덮는다) — 호출 뒤
// HasSpawnedThisFrame과 Transient.SpawningbCanEverSpawn을 인스턴스 probe로 옮긴다.
void EsRate(BenchChain& update, const SpawnRateCall& call) noexcept {
    const SpawnRateCall base;
    EsWriteFloat(update, "SpawnRate.SpawnRate", call.rate, base.rate);
    EsWriteInt(update, "SpawnRate.SpawnGroup", call.group, base.group);
    EsWriteFloat(update, "SpawnRate.Spawn Probability", call.probability, base.probability);
    update.Then(BenchModuleCall(update.doc, EsRateCallName,
                                BenchEntry(PlumeEngineScriptSpawnRateId),
                                {{EsProbabilityPin, call.useProbability}}));
    update.Copy("Output.SpawnRate.HasSpawnedThisFrame", "Emitter.RateSpawned", "bool");
    update.Copy("Transient.SpawningbCanEverSpawn", "Emitter.RateCanSpawn", "bool");
}

void EsBurst(BenchChain& update, const SpawnBurstCall& call) noexcept {
    const SpawnBurstCall base;
    EsWriteInt(update, "SpawnBurst_Instantaneous.Spawn Count", call.count, base.count);
    EsWriteFloat(update, "SpawnBurst_Instantaneous.Spawn Time", call.time, base.time);
    EsWriteInt(update, "SpawnBurst_Instantaneous.Spawn Group", call.group, base.group);
    EsWriteFloat(update, "SpawnBurst_Instantaneous.Spawn Probability", call.probability,
                 base.probability);
    EsWriteInt(update, "SpawnBurst_Instantaneous.Loop Count Limit", call.loopLimit, base.loopLimit);
    if (call.overrideAge) {
        update.Write("SpawnBurst_Instantaneous.Age", "float", pct::FloatBytes({call.age}));
    }

    update.Then(BenchModuleCall(
        update.doc, EsBurstCallName, BenchEntry(PlumeEngineScriptSpawnBurst_InstantaneousId),
        {{EsProbabilityPin, call.useProbability}, {EsLoopLimitPin, call.useLoopLimit}}));
    update.Copy("Output.SpawnBurst_Instantaneous.HasSpawnedThisFrame", "Emitter.BurstSpawned",
                "bool");
}

// run의 name 열이 SpawnInfo expected와 bit로 같은가(다르면 stderr에 적는다).
bool EsInfoIs(pct::VmRun& run, StringView name, const EmitterSpawnInfo& expected,
              usize frame) noexcept {
    const int32 count = run.OutInt(name, EsCountComponent, pct::DataRunInstanceRow);
    const int32 group = run.OutInt(name, EsGroupComponent, pct::DataRunInstanceRow);
    const float start = run.OutFloat(name, EsStartComponent, pct::DataRunInstanceRow);
    const float interval = run.OutFloat(name, EsIntervalComponent, pct::DataRunInstanceRow);
    const bool same = count == expected.count && group == expected.group &&
                      pct::FloatBits(start) == pct::FloatBits(expected.interpStartDt) &&
                      pct::FloatBits(interval) == pct::FloatBits(expected.intervalDt);
    if (!same) {
        fprintf(stderr,
                "emitter spawn %.*s frame %u: (%d, %.9g, %.9g, %d) expected (%d, %.9g, %.9g, %d)\n",
                static_cast<int>(name.ByteCount()), name.Data(), static_cast<uint32>(frame), count,
                start, interval, group, expected.count, expected.interpStartDt, expected.intervalDt,
                expected.group);
    }

    return same;
}

// run의 float 열 name이 expected와 bit로 같은가(다르면 stderr에 적는다).
bool EsFloatIs(pct::VmRun& run, StringView name, float expected, usize frame) noexcept {
    const float value = run.OutFloat(name, 0, pct::DataRunInstanceRow);
    const bool same = pct::FloatBits(value) == pct::FloatBits(expected);
    if (!same) {
        fprintf(stderr, "emitter spawn %.*s frame %u: %.9g expected %.9g\n",
                static_cast<int>(name.ByteCount()), name.Data(), static_cast<uint32>(frame), value,
                expected);
    }

    return same;
}

// run의 bool 열 name이 expected인가(다르면 stderr에 적는다).
bool EsBoolIs(pct::VmRun& run, StringView name, bool expected, usize frame) noexcept {
    const int32 value = run.OutInt(name, 0, pct::DataRunInstanceRow);
    const bool same = value == (expected ? VmTrue : 0);
    if (!same) {
        fprintf(stderr, "emitter spawn %.*s frame %u: %d expected %d\n",
                static_cast<int>(name.ByteCount()), name.Data(), static_cast<uint32>(frame), value,
                expected ? VmTrue : 0);
    }

    return same;
}

// spawnInfos가 names 변수 번호를 모두 담고(수가 같음) layout 차례(번호가 는다)인가.
bool EsSpawnInfosAre(const PlumeCompiledSystemData& data,
                     std::initializer_list<StringView> names) noexcept {
    const Array<int32>& spawnInfos = BenchFirstEmitter(data).spawnInfos;
    if (spawnInfos.Size() != names.size()) {
        return false;
    }

    for (const StringView name : names) {
        auto variable = data.instanceLayout.FindVariable(name);
        if (!variable) {
            return false;
        }

        bool listed = false;
        for (const int32 index : spawnInfos) {
            listed = listed || index == variable.Value();
        }

        if (!listed) {
            return false;
        }
    }

    int32 previous = -1;
    for (const int32 index : spawnInfos) {
        if (index <= previous) {
            return false;
        }

        previous = index;
    }

    return true;
}

// run 프로그램의 VM 난수 명령(random·randomi) 수다(seed 난수는 해시 연산으로 낮춰 세지 않는다).
uint32 EsVmRandomOps(const pct::VmRun& run) noexcept {
    const Span<const uint16> code = run.program.Code();
    uint32 count = 0;
    for (const uint32 offset : run.program.InstructionOffsets()) {
        const PlumeVmOp op = static_cast<PlumeVmOp>(code[offset]);
        count += op == PlumeVmOp::Random || op == PlumeVmOp::RandomI ? 1u : 0u;
    }

    return count;
}

// 0 < count < EsFrames인가(생성·비생성 프레임이 모두 있음).
bool EsMixed(usize count) noexcept {
    return count > 0 && count < EsFrames;
}

bool EsReady(ModuleBench& bench) noexcept {
    return bench.ready && bench.ImportAll();
}

// 경우 하나를 컴파일해 EsFrames 프레임 돌리고 프레임마다 기대값과 bit로 비교한다. 결정성이면 확률
// 비교 값은 seed 난수(Spawn Rate (0, TickCount, RandomSeed), Spawn Burst (−1, TickCount,
// RandomSeed), 호출 번호는 확률을 켠 호출의 차례 — 06.12.5절 RandomCounterDeterministic)다.
// 비결정성이면 확률을 켠 호출은 VM 난수 명령을 쓰고, 결정성이거나 확률을 모두 끄면 쓰지 않는다.
// tally에 기대값이 생성한 프레임 수를 적는다.
void EsCheck(ModuleBench& bench, const EsModules& modules, const EsSchedule& schedule,
             EsTally& tally) noexcept {
    EsEmitter es(bench);
    if (schedule.writeScalability) {
        es.update.Write(EsScalabilityName, "float", pct::FloatBytes({schedule.scalability}));
    }

    if (modules.rate) {
        EsRate(es.update, modules.rateCall);
    }

    if (modules.burst) {
        EsBurst(es.update, modules.burstCall);
    }

    es.Finish(schedule.determinism);
    pct::SystemDoc system(bench.env);
    BenchCompile compiled(bench, system, es.Emitters());
    if (!compiled.succeeded || !compiled.messages.IsEmpty()) {
        compiled.PrintMessages();
    }

    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    if (modules.rate && modules.burst) {
        CHECK(EsSpawnInfosAre(compiled.data, {EsRateInfo, EsBurstInfo}));
    } else {
        CHECK(EsSpawnInfosAre(compiled.data, {modules.rate ? EsRateInfo : EsBurstInfo}));
    }

    const bool rateRandom = modules.rate && modules.rateCall.useProbability;
    const bool burstRandom = modules.burst && modules.burstCall.useProbability;
    const int32 rateCounter = 1;
    const int32 burstCounter = rateRandom ? 2 : 1;
    usize current = 0;
    const EsEngine engine{schedule, current};
    float remainder = 0.0f;
    bool same = true;
    usize visited = 0;
    uint32 randomOps = 0;
    tally = EsTally{};
    const auto prepare = [&](usize frame, pct::VmRun& run) noexcept {
        current = frame;
        const EmitterFrame values = EsFrameOf(schedule, frame);
        run.SetFloat(EsLoopedAge, 0, pct::DataRunInstanceRow, values.loopedAge);
        run.SetInt(EsLoopCount, 0, pct::DataRunInstanceRow, values.loopCount);
    };
    const auto visit = [&](usize frame, pct::VmRun& run) noexcept {
        visited = frame + 1;
        randomOps = EsVmRandomOps(run);
        EmitterFrame values = EsFrameOf(schedule, frame);
        const int32 tick = EsTickBase + static_cast<int32>(frame);
        if (modules.rate) {
            values.random = schedule.determinism
                                ? RandomExpectedFloat(
                                      {EsRateSeed1, tick, EsEmitterSeed, rateCounter}, 0.0f, 1.0f)
                                : EsUnknownRandom;
            const EmitterSpawnResult result = SpawnRateStep(modules.rateCall, values, remainder);
            tally.rateSpawned += result.spawned ? 1 : 0;
            same = EsInfoIs(run, EsRateInfo, result.info, frame) && same;
            same = EsFloatIs(run, EsRateRemainder, remainder, frame) && same;
            same = EsBoolIs(run, EsRateSpawned, result.spawned, frame) && same;
            same = EsBoolIs(run, EsRateCanSpawn, true, frame) && same;
        }

        if (modules.burst) {
            values.random = schedule.determinism
                                ? RandomExpectedFloat(
                                      {EsBurstSeed1, tick, EsEmitterSeed, burstCounter}, 0.0f, 1.0f)
                                : EsUnknownRandom;
            const EmitterSpawnResult result = SpawnBurstStep(modules.burstCall, values);
            tally.burstSpawned += result.spawned ? 1 : 0;
            same = EsInfoIs(run, EsBurstInfo, result.info, frame) && same;
            same = EsBoolIs(run, EsBurstSpawned, result.spawned, frame) && same;
        }
    };

    BenchSystemFrames(compiled.data, engine, EsFrames, prepare, visit);
    CHECK(same);
    CHECK(visited == EsFrames);
    if (schedule.determinism || (!rateRandom && !burstRandom)) {
        CHECK(randomOps == 0);
    } else {
        CHECK(randomOps > 0);
    }
}

void EsCheck(ModuleBench& bench, const EsModules& modules, const EsSchedule& schedule) noexcept {
    EsTally tally;
    EsCheck(bench, modules, schedule, tally);
}

EsModules EsRateOnly(const SpawnRateCall& call) noexcept {
    EsModules modules;
    modules.rate = true;
    modules.rateCall = call;
    return modules;
}

EsModules EsBurstOnly(const SpawnBurstCall& call) noexcept {
    EsModules modules;
    modules.burst = true;
    modules.burstCall = call;
    return modules;
}

SpawnRateCall EsRateOf(float rate) noexcept {
    SpawnRateCall call;
    call.rate = rate;
    return call;
}

// Burst 일정이다: dt 0.125, 프레임 k의 Age = (k + 1) × 0.125(창 [k × 0.125, (k + 1) × 0.125)).
EsSchedule EsBurstSchedule() noexcept {
    EsSchedule schedule;
    schedule.deltaTime = EsBurstDelta;
    schedule.ageStart = EsBurstDelta;
    schedule.ageStep = EsBurstDelta;
    return schedule;
}

// 늘 창 안인 Burst 호출이다: Age를 0.3으로 덮고 Spawn Time 0.25(t0 = 0.25 − (0.3 − 0.125) =
// 0.075 ≥ 0, 0.25 − 0.3 < 0).
SpawnBurstCall EsAlwaysInWindow() noexcept {
    SpawnBurstCall call;
    call.time = EsWindowTime;
    call.overrideAge = true;
    call.age = EsOverrideAge;
    return call;
}

// 두 모듈 확률 경우다: Spawn Rate(비율 40)·늘 창 안 Burst, 확률은 각각 rateProbability·
// burstProbability(켜면 값 probability).
EsModules EsTwoModules(bool rateProbability, bool burstProbability, float probability) noexcept {
    EsModules modules;
    modules.rate = true;
    modules.rateCall.rate = EsProbabilityRate;
    modules.rateCall.useProbability = rateProbability;
    modules.rateCall.probability = probability;
    modules.burst = true;
    modules.burstCall = EsAlwaysInWindow();
    modules.burstCall.useProbability = burstProbability;
    modules.burstCall.probability = probability;
    return modules;
}

} // namespace

// 비율 다섯: 정수가 아닌 비율(나머지 누적), 0(rcp 보호 — 간격 0), 큰 비율(f2i 범위 안), 음수(Count
// < 0·HasSpawned 거짓, 나머지는 [0, 1]), 아주 작은 음수(나머지 1.0f → 다음 프레임 InterpStartDT
// −0.0 bit).
TEST(PlumeCook_SpawnRateRates) {
    ModuleBench bench;
    REQUIRE(EsReady(bench));
    for (const float rate :
         {EsFractionalRate, 0.0f, EsLargeRate, EsNegativeRate, EsTinyNegativeRate}) {
        EsCheck(bench, EsRateOnly(EsRateOf(rate)), EsSchedule{});
    }
}

// 배율: Engine.Emitter.SpawnCountScale만(Transient 안 씀 = 1), 둘 다(Transient 씀).
TEST(PlumeCook_SpawnRateScales) {
    ModuleBench bench;
    REQUIRE(EsReady(bench));
    EsSchedule engineOnly;
    engineOnly.engineScale = 2.5f;
    EsCheck(bench, EsRateOnly(EsRateOf(EsFractionalRate)), engineOnly);

    EsSchedule both;
    both.engineScale = 0.5f;
    both.writeScalability = true;
    both.scalability = 3.0f;
    EsCheck(bench, EsRateOnly(EsRateOf(EsFractionalRate)), both);
}

// LoopedAge가 음수인 프레임(지연 중)은 생성 없이 나머지도 그대로이고, 0 이상이 되면 쌓인다. 그룹도
// 출력에 든다.
TEST(PlumeCook_SpawnRateDelayAndGroup) {
    ModuleBench bench;
    REQUIRE(EsReady(bench));
    SpawnRateCall call = EsRateOf(EsFractionalRate);
    call.group = 4;
    EsSchedule delayed;
    delayed.ageStart = -0.1f;
    EsCheck(bench, EsRateOnly(call), delayed);
}

// 확률 켬(결정성): Random Range Float → Get Random Info 이미터 단계 seed (0, TickCount,
// Emitter.RandomSeed)의 난수 ≤ 0.5인 프레임만 생성한다(생성·비생성 프레임이 모두 있다).
TEST(PlumeCook_SpawnRateProbability) {
    ModuleBench bench;
    REQUIRE(EsReady(bench));
    SpawnRateCall call = EsRateOf(EsProbabilityRate);
    call.useProbability = true;
    call.probability = EsHalfProbability;
    EsTally tally;
    EsCheck(bench, EsRateOnly(call), EsSchedule{}, tally);
    CHECK(EsMixed(tally.rateSpawned));
}

// 창 경계: Spawn Time 0.25는 Age가 0.25인 프레임(정확히 Age — 들지 않음)이 아니라 Age − dt가
// 0.25인 프레임에 t0 = 0으로 든다. 여러 Spawn Time(첫 프레임 0, 가운데 0.3, 일정 밖 2).
TEST(PlumeCook_SpawnBurstWindow) {
    ModuleBench bench;
    REQUIRE(EsReady(bench));
    for (const float time : {EsWindowTime, 0.0f, EsOverrideAge, 2.0f}) {
        SpawnBurstCall call;
        call.time = time;
        EsCheck(bench, EsBurstOnly(call), EsBurstSchedule());
    }
}

// Spawn Count: 0(nz 거짓 — 생성 없음), 음수(nz 참·max 1), 배율로 1 미만(max 1), 배율로 소수(f2i).
TEST(PlumeCook_SpawnBurstCounts) {
    ModuleBench bench;
    REQUIRE(EsReady(bench));
    SpawnBurstCall call = EsAlwaysInWindow();
    for (const int32 count : {0, -3}) {
        call.count = count;
        EsCheck(bench, EsBurstOnly(call), EsBurstSchedule());
    }

    EsSchedule small = EsBurstSchedule();
    small.writeScalability = true;
    small.scalability = 0.25f;
    call.count = 2;
    EsCheck(bench, EsBurstOnly(call), small);

    EsSchedule scaled = EsBurstSchedule();
    scaled.engineScale = 1.5f;
    call.count = 7;
    EsCheck(bench, EsBurstOnly(call), scaled);
}

// Age 덮기(Binding 대신 값 — 매 프레임 창 안)와 그룹, 반복 한도(LoopCount = 프레임 번호 < 2인
// 프레임만).
TEST(PlumeCook_SpawnBurstAgeAndLoopLimit) {
    ModuleBench bench;
    REQUIRE(EsReady(bench));
    SpawnBurstCall call = EsAlwaysInWindow();
    call.group = 3;
    EsCheck(bench, EsBurstOnly(call), EsBurstSchedule());

    call.useLoopLimit = true;
    call.loopLimit = 2;
    EsSchedule looping = EsBurstSchedule();
    looping.loopPerFrame = true;
    EsCheck(bench, EsBurstOnly(call), looping);
}

// 확률 켬(결정성): Calculate Random Range Float(Every Frame) seed (−1, TickCount,
// Emitter.RandomSeed)의 난수 ≤ 0.5인 프레임만 생성한다(생성·비생성 프레임이 모두 있다).
TEST(PlumeCook_SpawnBurstProbability) {
    ModuleBench bench;
    REQUIRE(EsReady(bench));
    SpawnBurstCall call = EsAlwaysInWindow();
    call.useProbability = true;
    call.probability = EsHalfProbability;
    EsTally tally;
    EsCheck(bench, EsBurstOnly(call), EsBurstSchedule(), tally);
    CHECK(EsMixed(tally.burstSpawned));
}

// 두 모듈을 한 이미터에: spawnInfos는 둘(layout 차례). 확률 seed 호출 번호는 확률을 켠 호출의
// 차례다 — 둘 다 켜면 1·2, Spawn Rate 확률을 끄면(static switch가 잘라 seed 호출이 없음) Burst는 1.
TEST(PlumeCook_EmitterSpawnTwoModules) {
    ModuleBench bench;
    REQUIRE(EsReady(bench));
    EsTally both;
    EsCheck(bench, EsTwoModules(true, true, EsHalfProbability), EsBurstSchedule(), both);
    CHECK(EsMixed(both.rateSpawned));
    CHECK(EsMixed(both.burstSpawned));

    EsTally burstOnly;
    EsCheck(bench, EsTwoModules(false, true, EsHalfProbability), EsBurstSchedule(), burstOnly);
    CHECK(burstOnly.rateSpawned == EsFrames);
    CHECK(EsMixed(burstOnly.burstSpawned));
}

// 비결정성(Determinism 거짓 — VM 난수 명령을 씀): 확률 −1이면 늘 생성 없음, 2면 늘 생성(값 범위만
// 보는 결정적 단언).
TEST(PlumeCook_EmitterSpawnNonDeterministic) {
    ModuleBench bench;
    REQUIRE(EsReady(bench));
    for (const float probability : {EsNeverProbability, EsAlwaysProbability}) {
        EsSchedule schedule = EsBurstSchedule();
        schedule.determinism = false;
        EsCheck(bench, EsTwoModules(true, true, probability), schedule);
    }
}

// 자산: 버전·노출·분류·설명·mask·의존(UE 그대로).
TEST(PlumeCook_EmitterSpawnAssets) {
    ModuleBench bench;
    REQUIRE(EsReady(bench));
    const PlumeScriptVersion& info = bench.VersionOf(PlumeEngineScriptGetRandomInfoId);
    CHECK(info.version.major == 1);
    CHECK(info.version.minor == 0);
    CHECK(info.libraryVisibility == PlumeLibraryVisibility::Library);
    CHECK(BenchTextIs(info.category, "Math"));
    CHECK(BenchTextIs(info.keywords, "Random"));
    CHECK(
        BenchTextIs(info.description,
                    "Calculates info needed by other RNG functions about seeds and determinism,"));
    CHECK(info.moduleUsageMask == 504);

    const PlumeScriptVersion& range = bench.VersionOf(PlumeEngineScriptRandomRangeFloatId);
    CHECK(range.version.major == 1);
    CHECK(range.version.minor == 0);
    CHECK(range.libraryVisibility == PlumeLibraryVisibility::Hidden);
    CHECK(BenchTextIs(range.category, "Math"));
    CHECK(BenchTextIs(range.keywords, "Random"));
    CHECK(BenchTextIs(
        range.description,
        "Generates uniform random numbers in an interval for floating point types.\r\n\r\nReturns "
        "values between the Min and Max values, including Min but not Max.\r\n\r\nIf \"Override "
        "Seed\" is checked, which allows a manual seed input, the user can optionally check "
        "\"Fixed Override Seed\" which will remove all additional seeding of the random number "
        "w/ Unique Particle ID or Engine.System.TickCount, allowing for a 100% stable random "
        "number based on the integer into the \"Seed\" input."));
    CHECK(range.moduleUsageMask == 504);

    const PlumeScriptVersion& rate = bench.VersionOf(PlumeEngineScriptSpawnRateId);
    CHECK(rate.version.major == 1);
    CHECK(rate.version.minor == 0);
    CHECK(rate.suggested);
    CHECK(BenchTextIs(rate.category, "Spawning"));
    CHECK(BenchTextIs(rate.description, "Spawns particles continuously at a particular rate."));
    CHECK(rate.moduleUsageMask == 1536);

    const PlumeScriptVersion& burst = bench.VersionOf(PlumeEngineScriptSpawnBurst_InstantaneousId);
    CHECK(burst.version.major == 1);
    CHECK(burst.version.minor == 1);
    CHECK(burst.suggested);
    CHECK(BenchTextIs(burst.category, "Spawning"));
    CHECK(BenchTextIs(burst.description, "Spawns a burst of particles instantaneously."));
    CHECK(burst.moduleUsageMask == 3074);
    CHECK(BenchTextIs(burst.changeNote,
                      "\r\n\r\nBurst Count defaults to 1 so particles are seen when the module "
                      "is first placed\r\n\r\nOptimized out a few comparison operations and "
                      "selects\r\n\r\nAdded a loop count limit to constrain bursting to only a "
                      "limited number of loops"));

    for (const PlumeScriptVersion* version : {&rate, &burst}) {
        CHECK(version->libraryVisibility == PlumeLibraryVisibility::Library);
        CHECK(version->providedDependencies.IsEmpty());
        REQUIRE(version->moduleDependencies.Size() == 1);
        const PlumeModuleDependency& lifeCycle = version->moduleDependencies[0];
        CHECK(lifeCycle.id == bench.env.Intern("EmitterLifeCycle"));
        CHECK(lifeCycle.type == PlumeModuleDependencyType::PreDependency);
        CHECK(lifeCycle.scriptConstraint == PlumeModuleDependencyConstraint::AllScripts);
        CHECK(lifeCycle.requiredVersion.IsEmpty());
        CHECK(lifeCycle.evaluateUsageMask == PlumeModuleDependencyAllUsages);
    }
}

} // namespace rocks::plume_cook_test
