#include "PlumeModuleBench.h"

#include <Base/InitializerList.h>
#include <Core/Hash/Fnv1a.h>
#include <Platform/PlatformMath.h>
#include <Plume/PlumeEngineTypes.h>
#include <Plume/PlumeLibraryEnums.h>
#include <Plume/PlumeScriptRole.h>
#include <PlumeSchema/PlumeCallNodeProperties.generated.h>
#include <PlumeSchema/PlumeNodeKind.h>
#include <TestSupport/Test.h>

// PU4f2a 무작위 라이브러리 함수 golden이다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.15-ParticleSpawnModules.ko.md "PU4f2a 무작위 함수" 시험 목록): 엔진 원본
// Functions/V2/CalculateRandom*를 가져와 시험 모듈 사슬이 부르고, 결과 형식을 쓰고 읽어 돌린 값을
// 본다. seed 난수 값은 기준 구현(6.12.5절 rand3·rand4)에 s1·s2·s3·호출 번호를 명시해 넘긴 값과 bit로
// 비교한다. 기대 Translator.CallID는 절대값(FNV-1a 32(이미터 이름) + 역할 번호 × 1024 + 손으로 센
// 읽기 차례 n)이다.
namespace rocks::plume_cook_test {

namespace {

namespace pct = plume_compiler_test;

// 생성 묶음 하나의 입자 수(시험 실행 틀 id 용량)와 묶음 수 — UniqueID 1024개다.
constexpr usize RandomRows = pct::ScriptRunIdCapacity;
constexpr usize RandomBatches = 16;
// 생성 뒤 갱신 프레임 수다.
constexpr usize RandomFrames = 4;
// 묶음마다 VM 난수 seed 간격이다(생성 1 + 갱신 RandomFrames보다 크다).
constexpr usize RandomVmSeedStride = 16;
// golden 시험의 묶음 수다(행 64개 × 2).
constexpr usize RandomGoldenBatches = 2;

constexpr int32 RandomEmitterSeed = 1234567;
constexpr int32 RandomOtherEmitterSeed = 7654321;
constexpr int32 RandomSystemSeed = 2468;
constexpr int32 RandomInstanceSeed = 97531;
constexpr int32 RandomOverrideSeed = 4242;
constexpr int32 RandomInputSeed = 11;

// static 값이다(PlumeRandomnessEvaluation·PlumeRandomnessMode 차례, bool 참 −1).
constexpr int32 RandomSpawnOnly = 0;
constexpr int32 RandomEveryFrame = 1;
constexpr int32 RandomSimulationDefaults = 0;
constexpr int32 RandomDeterministic = 1;
constexpr int32 RandomNonDeterministic = 2;
constexpr int32 RandomTrue = -1;

constexpr float RandomFloatMin = -2.0f;
constexpr float RandomFloatMax = 3.0f;
constexpr int32 RandomIntegerMin = -3;
constexpr int32 RandomIntegerMax = 4;
constexpr usize RandomVectorWidth = 3;
constexpr float RandomVectorMin[RandomVectorWidth] = {-1.0f, 0.0f, 5.0f};
constexpr float RandomVectorMax[RandomVectorWidth] = {1.0f, 10.0f, 6.0f};
// Unit Vector 함수의 각 범위·z 범위다(UE 호출 핀 저장 값 6.283185, −1·1).
constexpr float RandomTwoPi = 6.283185f;
constexpr float RandomZMin = -1.0f;
constexpr float RandomZWidth = 2.0f;
constexpr float RandomUnitTolerance = 1e-5f;
// 일반 수치 시험의 범위다.
constexpr int32 RandomGenericIntMin = -5;
constexpr int32 RandomGenericIntMax = 5;
constexpr float RandomGenericFloatMin = -1.0f;
constexpr float RandomGenericFloatMax = 1.0f;

// seed 난수 기준 구현 상수다(UE NiagaraEmitterInstanceShader.usf rand3·rand4).
constexpr uint32 RandomLcgMultiplier = 1664525u;
constexpr uint32 RandomLcgIncrement = 1013904223u;
constexpr uint32 RandomRounds = 2;
constexpr uint32 RandomSeedShift = 16;
constexpr uint32 RandomMantissaShift = 8;
constexpr uint32 RandomMantissaMask = 0x00FFFFFFu;
constexpr float RandomMantissaScale = 1.0f / 16777216.0f;
constexpr usize RandomLanes = 4;
constexpr usize RandomRand3Width = 3;
// Translator.CallID 기준의 역할 간격이다(06.12.7절 PUD63).
constexpr uint32 RandomCallIdRoleStride = 1024u;

// 시험 이미터 이름이다(이미터 단계·입자 단계 CallID 기준).
constexpr StringView RandomEmitter = pct::SystemEmitterA;
// 시스템 스크립트 번역의 이미터 이름이다(이미터 단계도 시스템 스크립트 안에서 번역된다).
constexpr StringView RandomSystemTranslation = "";

float RandomUnit(uint32 value) noexcept {
    return static_cast<float>((value >> RandomMantissaShift) & RandomMantissaMask) *
           RandomMantissaScale;
}

uint32 RandomLcg(int32 seed) noexcept {
    return static_cast<uint32>(seed) * RandomLcgMultiplier + RandomLcgIncrement;
}

// seed 난수 기준 구현이다(6.12.5절): 폭 3 이하는 rand3(int3(s1, s2, c | (s3 << 16))), 4는
// rand4(int4(c, s1, s2, s3)). 정수 결과는 폭 1이다.
void RandomReference(int32 s1, int32 s2, int32 s3, int32 counter, usize width,
                     float (&out)[RandomLanes]) noexcept {
    if (width <= RandomRand3Width) {
        uint32 v[RandomRand3Width] = {
            RandomLcg(s1), RandomLcg(s2),
            RandomLcg(static_cast<int32>(static_cast<uint32>(counter) |
                                         (static_cast<uint32>(s3) << RandomSeedShift)))};
        for (uint32 round = 0; round < RandomRounds; ++round) {
            v[0] += v[1] * v[2];
            v[1] += v[2] * v[0];
            v[2] += v[0] * v[1];
        }

        for (usize lane = 0; lane < RandomRand3Width; ++lane) {
            out[lane] = RandomUnit(v[lane]);
        }

        out[RandomRand3Width] = 0.0f;
        return;
    }

    uint32 v[RandomLanes] = {RandomLcg(counter), RandomLcg(s1), RandomLcg(s2), RandomLcg(s3)};
    for (uint32 round = 0; round < RandomRounds; ++round) {
        v[0] += v[1] * v[3];
        v[1] += v[2] * v[0];
        v[2] += v[0] * v[1];
        v[3] += v[1] * v[2];
    }

    for (usize lane = 0; lane < RandomLanes; ++lane) {
        out[lane] = RandomUnit(v[lane]);
    }
}

// seed 난수 하나다.
struct RandomSeeds {
    int32 s1 = 0;
    int32 s2 = 0;
    int32 s3 = 0;
    // 번역 안 seed 난수 호출 번호(1부터 — UE RandomCounterDeterministic)다.
    int32 counter = 1;
};

// Float 함수 기대값이다: Min + r × (Max − Min)(곱 다음 덧셈 — VM 차례).
float RandomExpectedFloat(const RandomSeeds& seeds, float min, float max) noexcept {
    float lanes[RandomLanes] = {};
    RandomReference(seeds.s1, seeds.s2, seeds.s3, seeds.counter, 1, lanes);
    const float width = max - min;
    const float product = lanes[0] * width;
    return min + product;
}

// Integer 함수 기대값이다: Min + int(r × (Max − Min + 1)).
int32 RandomExpectedInteger(const RandomSeeds& seeds, int32 min, int32 max) noexcept {
    float lanes[RandomLanes] = {};
    RandomReference(seeds.s1, seeds.s2, seeds.s3, seeds.counter, 1, lanes);
    const int32 width = max - min + 1;
    const float product = lanes[0] * static_cast<float>(width);
    return min + static_cast<int32>(product);
}

// Unit Vector 3D의 z 기대값이다: Range vec2 호출의 둘째 성분 −1 + r₁ × 2.
float RandomExpectedZ(const RandomSeeds& seeds) noexcept {
    float lanes[RandomLanes] = {};
    RandomReference(seeds.s1, seeds.s2, seeds.s3, seeds.counter, 2, lanes);
    const float product = lanes[1] * RandomZWidth;
    return RandomZMin + product;
}

// Translator.CallID 절대값이다(기준 + 읽기 차례 n — uint32 감김).
int32 RandomCallId(StringView emitter, PlumeScriptRole role, uint32 n) noexcept {
    return static_cast<int32>(Fnv1a32(emitter) + static_cast<uint32>(role) * RandomCallIdRoleStride +
                              n);
}

// 입자 id다(생성 묶음 batch의 행 row — UniqueID = TotalSpawnedParticles + ExecIndex).
int32 RandomUniqueId(usize batch, usize row) noexcept {
    return static_cast<int32>(batch * RandomRows + row);
}

float RandomAbs(float value) noexcept {
    return value < 0.0f ? -value : value;
}

// 시험 엔진 값이다(DataRunFill 값 함수 — 엔진 상수 표 이름으로 받는다).
struct RandomEngine {
    int32 emitterSeed = RandomEmitterSeed;
    int32 systemSeed = RandomSystemSeed;
    int32 instanceSeed = RandomInstanceSeed;
    int32 tick = 0;
    int32 spawned = 0;

    uint32 operator()(PlumeUniformSourceKind kind, StringView name,
                      uint32 component) const noexcept {
        if (kind != PlumeUniformSourceKind::Engine || component != 0) {
            return 0;
        }

        if (name == "Emitter.RandomSeed") {
            return static_cast<uint32>(emitterSeed);
        }

        if (name == "Engine.System.RandomSeed") {
            return static_cast<uint32>(systemSeed);
        }

        if (name == "Engine.Emitter.InstanceSeed") {
            return static_cast<uint32>(instanceSeed);
        }

        if (name == "Engine.System.TickCount") {
            return static_cast<uint32>(tick);
        }

        if (name == "Engine.Emitter.TotalSpawnedParticles") {
            return static_cast<uint32>(spawned);
        }

        return BenchValues(kind, name, component);
    }
};

// 호출 노드의 공통 입력(Seed와 static 넷) 값이다.
struct RandomStatics {
    int32 evaluation = RandomSpawnOnly;
    int32 mode = RandomSimulationDefaults;
    bool overrideSeed = false;
    bool fixed = false;
    int32 seed = -1;
};

// 무작위 함수 호출 노드다: values 다음에 공통 입력 핀(Seed·static 넷)을 두고 공통 값을 쓴다.
Guid RandomCallNode(pct::ScriptDoc& doc, StringView name, AssetId function,
                    const RandomStatics& statics, std::initializer_list<pct::ScriptPin> values,
                    std::initializer_list<pct::ScriptPin> outputs) noexcept {
    const PlumeEngineScriptEntry& entry = BenchEntry(function);
    PlumeCallNodeProperties properties(doc.env.allocator);
    properties.name = doc.env.Intern(name);
    properties.script = entry.id;
    properties.scriptVersion = entry.versionId;
    doc.env.Pins(properties.inputs, values);
    doc.env.Pins(properties.inputs, {{"Seed", "int"},
                                     {"Evaluation Type", PlumeRandomnessEvaluationTypeName, true},
                                     {"Randomness Mode", PlumeRandomnessModeTypeName, true},
                                     {"Override Seed", "bool", true},
                                     {"Fixed Random Seed", "bool", true}});
    doc.env.Pins(properties.outputs, outputs);
    const Guid call = doc.Add(PlumeNodeKind::Call, properties);
    doc.SetValue(call, "Seed", pct::IntBytes({statics.seed}));
    doc.SetValue(call, "Evaluation Type", pct::IntBytes({statics.evaluation}));
    doc.SetValue(call, "Randomness Mode", pct::IntBytes({statics.mode}));
    doc.SetValue(call, "Override Seed", pct::IntBytes({statics.overrideSeed ? RandomTrue : 0}));
    doc.SetValue(call, "Fixed Random Seed", pct::IntBytes({statics.fixed ? RandomTrue : 0}));
    return call;
}

Guid RandomFloatCall(pct::ScriptDoc& doc, StringView name, const RandomStatics& statics,
                     float min = RandomFloatMin, float max = RandomFloatMax) noexcept {
    const Guid call = RandomCallNode(
        doc, name, PlumeEngineScriptCalculateRandomRangeFloatId, statics,
        {{"Float Min", "float"}, {"Float Max", "float"}},
        {{"RandomFloat", "float"}, {"IsDeterministic", "bool"}});
    doc.SetValue(call, "Float Min", pct::FloatBytes({min}));
    doc.SetValue(call, "Float Max", pct::FloatBytes({max}));
    return call;
}

Guid RandomIntegerCall(pct::ScriptDoc& doc, StringView name,
                       const RandomStatics& statics) noexcept {
    const Guid call = RandomCallNode(
        doc, name, PlumeEngineScriptCalculateRandomRangeIntegerId, statics,
        {{"Integer Min", "int"}, {"Integer Max", "int"}},
        {{"RandomValue", "int"}, {"IsDeterministic", "bool"}, {"IsFixedRandomSeed", "bool"}});
    doc.SetValue(call, "Integer Min", pct::IntBytes({RandomIntegerMin}));
    doc.SetValue(call, "Integer Max", pct::IntBytes({RandomIntegerMax}));
    return call;
}

// Range 함수를 vec3 호출 핀(저장 값 RandomVectorMin·Max)으로 부른다.
Guid RandomVectorCall(pct::ScriptDoc& doc, StringView name, const RandomStatics& statics) noexcept {
    const Guid call = RandomCallNode(
        doc, name, PlumeEngineScriptCalculateRandomRangeId, statics,
        {{"Range Min", "vec3"}, {"Range Max", "vec3"}},
        {{"RandomValue", "vec3"}, {"IsDeterministic", "bool"}});
    doc.SetValue(call, "Range Min",
                 pct::FloatBytes({RandomVectorMin[0], RandomVectorMin[1], RandomVectorMin[2]}));
    doc.SetValue(call, "Range Max",
                 pct::FloatBytes({RandomVectorMax[0], RandomVectorMax[1], RandomVectorMax[2]}));
    return call;
}

Guid RandomBoolCall(pct::ScriptDoc& doc, StringView name, const RandomStatics& statics) noexcept {
    return RandomCallNode(doc, name, PlumeEngineScriptCalculateRandomBoolId, statics, {},
                          {{"RandomBool", "bool"}});
}

Guid RandomUnitCall(pct::ScriptDoc& doc, StringView name, const RandomStatics& statics) noexcept {
    return RandomCallNode(doc, name, PlumeEngineScriptCalculateRandomUnitVectorId, statics, {},
                          {{"Unit Vector 3D", "vec3"}, {"Unit Vector 2D", "vec2"}});
}

// 호출 출력 pin(타입 type)을 사슬 맵의 target에 쓴다.
void RandomWrite(BenchChain& chain, Guid call, StringView pin, StringView type,
                 StringView target) noexcept {
    const Guid set = chain.doc.MapSet({{target, type}});
    chain.doc.Connect(call, pin, set, target);
    chain.Then(set);
}

// 무작위 함수 시험 이미터다: 입자 생성·갱신·이미터 생성 사슬(시험이 호출을 넣는다 — 이미터 생성은
// 실행 상태를 먼저 쓴다), 이미터 갱신은 통과.
struct RandomBench {
    RandomBench() noexcept
        : emitter(bench.env), spawn(emitter.doc, emitter.map), update(emitter.doc, emitter.map),
          emitterSpawn(emitter.doc, emitter.map) {
        // 가져오기는 PlumeCook_EngineScriptSources가 시험한다 — 여기서는 준비다.
        pct::Need(bench.ready && bench.ImportAll(), "random bench import failed");
        emitterSpawn.Write("Emitter.ExecutionState", PlumeExecutionStateTypeName,
                           pct::IntBytes({0}));
    }

    // 사슬을 출력에 잇고 이미터 원소를 만든다.
    void Finish(bool determinism) noexcept {
        spawn.End(emitter.particleSpawn);
        update.End(emitter.particleUpdate);
        emitterSpawn.End(emitter.emitterSpawn);
        emitter.Pass(emitter.emitterUpdate);
        entries[0] = emitter.Entry(0, RandomEmitter);
        entries[0].determinism = determinism;
    }

    Span<const PlumeSystemCompileEmitter> Emitters() const noexcept {
        return Span<const PlumeSystemCompileEmitter>(entries);
    }

    ModuleBench bench;
    pct::SystemEmitterDoc emitter;
    BenchChain spawn;
    BenchChain update;
    BenchChain emitterSpawn;
    PlumeSystemCompileEmitter entries[1];
};

// 시스템 생성 사슬에 호출을 넣는 시스템 문서다(SystemDoc과 같은 모양: 실행 상태 쓰기 → 시험 사슬 →
// EmitterRef → 출력, 갱신은 EmitterRef만).
struct RandomSystemDoc {
    explicit RandomSystemDoc(pct::ScriptEnv& env) noexcept
        : doc(env), map(doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter)),
          spawn(doc.Output(PlumeScriptRole::SystemSpawn)), chain(doc, map) {
        chain.Write("System.ExecutionState", PlumeExecutionStateTypeName, pct::IntBytes({0}));
    }

    PlumeSystemCompileRequest Request(ModuleBench& bench,
                                      Span<const PlumeSystemCompileEmitter> emitters) noexcept {
        const Guid ref =
            pct::StageEmitterRef(doc, pct::StageEmitterId(0), PlumeScriptRole::EmitterSpawn);
        doc.Connect(chain.node, chain.pin, ref, "InputMap");
        doc.Connect(ref, "OutputMap", spawn, "Source");
        const Guid update = pct::StageSystem(
            doc, PlumeScriptRole::SystemUpdate,
            {pct::StageEmitterRef(doc, pct::StageEmitterId(0), PlumeScriptRole::EmitterUpdate)});
        doc.Canonicalize();
        PlumeSystemCompileRequest request{doc.document, bench.env.registry};
        request.spawnOutput = spawn;
        request.updateOutput = update;
        request.emitters = emitters;
        request.scripts = &bench;
        return request;
    }

    pct::ScriptDoc doc;
    Guid map;
    Guid spawn;
    BenchChain chain;
};

// 시스템 생성·갱신을 한 번 돌린 실행이다(입자 단계 uniform의 인스턴스 근원).
struct RandomSystemRun {
    RandomSystemRun(const PlumeCompiledSystemData& data, const RandomEngine& engine) noexcept
        : spawn(data.systemSpawn, data.instanceLayout, BenchInstanceRows),
          update(data.systemUpdate, data.instanceLayout, BenchInstanceRows) {
        pct::DataRunFill(spawn, data, nullptr, engine);
        spawn.Execute();
        pct::VmRunCarry(spawn, update, data.instanceLayout, BenchInstanceRows);
        pct::DataRunFill(update, data, nullptr, engine);
        update.Execute();
    }

    pct::DataRun spawn;
    pct::DataRun update;
};

// VM 난수(random·randomi)의 실행 seed다 — 실행(묶음·프레임)마다 다르다(UE는 실행마다 새 난수
// 흐름이다).
uint32 RandomVmSeed(usize batch, usize frame) noexcept {
    return static_cast<uint32>(batch * RandomVmSeedStride + frame + 1);
}

// 입자 묶음 batches개를 생성(tick 0)하고 frames번 갱신(tick 1부터)한다. check(run, batch, frame)은
// 생성 뒤(frame 0)와 갱신마다(frame 1부터) 불린다.
template <typename Check>
void RandomRunParticles(const PlumeCompiledSystemData& data, RandomEngine engine, usize batches,
                        usize frames, Check&& check) noexcept {
    const PlumeCompiledEmitterData& emitter = BenchFirstEmitter(data);
    const PlumeDataSetLayout& layout = emitter.particleLayout;
    for (usize batch = 0; batch < batches; ++batch) {
        engine.tick = 0;
        engine.spawned = static_cast<int32>(batch * RandomRows);
        RandomSystemRun system(data, engine);
        pct::DataRun spawn(emitter.particleSpawn, layout, RandomRows);
        pct::DataRunFill(spawn, data, &system.update, engine);
        spawn.data.randomSeed = RandomVmSeed(batch, 0);
        spawn.Execute();
        check(spawn, batch, 0);
        pct::DataRun even(emitter.particleUpdate, layout, RandomRows);
        pct::DataRun odd(emitter.particleUpdate, layout, RandomRows);
        pct::DataRun* previous = &spawn;
        for (usize frame = 1; frame <= frames; ++frame) {
            pct::DataRun& run = frame % 2 == 0 ? even : odd;
            engine.tick = static_cast<int32>(frame);
            pct::VmRunCarry(*previous, run, layout, RandomRows);
            pct::DataRunFill(run, data, &system.update, engine);
            run.data.randomSeed = RandomVmSeed(batch, frame);
            run.Execute();
            check(run, batch, frame);
            previous = &run;
        }
    }
}

bool RandomFloatIs(pct::DataRun& run, StringView name, usize row, float expected) noexcept {
    return pct::FloatBits(run.OutFloat(name, 0, row)) == pct::FloatBits(expected);
}

// 범위 시험의 모드다.
struct RandomRangeMode {
    bool determinism = true;
    int32 mode = RandomSimulationDefaults;
    int32 evaluation = RandomSpawnOnly;
};

// 범위 시험 누적이다(Integer 양 끝·Bool 두 값이 나왔는가).
struct RandomSeen {
    bool integerMin = false;
    bool integerMax = false;
    bool boolTrue = false;
    bool boolFalse = false;
};

// 한 단계(prefix "S"·"U")의 다섯 호출을 사슬에 넣는다.
void RandomRangeCalls(BenchChain& chain, StringView prefix, const RandomStatics& statics) noexcept {
    pct::ScriptDoc& doc = chain.doc;
    const bool spawn = prefix == "S";
    RandomWrite(chain, RandomFloatCall(doc, spawn ? "SpawnFloat" : "UpdateFloat", statics),
                "RandomFloat", "float", spawn ? "Particles.SFloat" : "Particles.UFloat");
    RandomWrite(chain, RandomIntegerCall(doc, spawn ? "SpawnInteger" : "UpdateInteger", statics),
                "RandomValue", "int", spawn ? "Particles.SInteger" : "Particles.UInteger");
    RandomWrite(chain, RandomVectorCall(doc, spawn ? "SpawnVector" : "UpdateVector", statics),
                "RandomValue", "vec3", spawn ? "Particles.SVector" : "Particles.UVector");
    RandomWrite(chain, RandomBoolCall(doc, spawn ? "SpawnBool" : "UpdateBool", statics),
                "RandomBool", "bool", spawn ? "Particles.SBool" : "Particles.UBool");
    const Guid unit = RandomUnitCall(doc, spawn ? "SpawnUnit" : "UpdateUnit", statics);
    RandomWrite(chain, unit, "Unit Vector 3D", "vec3", spawn ? "Particles.SUnit3" : "Particles.UUnit3");
    RandomWrite(chain, unit, "Unit Vector 2D", "vec2", spawn ? "Particles.SUnit2" : "Particles.UUnit2");
}

// 한 단계 결과가 범위 안인가(seen에 Integer 양 끝·Bool 값을 모은다).
bool RandomRangeRow(pct::DataRun& run, bool spawn, usize row, RandomSeen& seen) noexcept {
    bool ok = true;
    const float value = run.OutFloat(spawn ? "Particles.SFloat" : "Particles.UFloat", 0, row);
    ok = ok && value >= RandomFloatMin && value < RandomFloatMax;
    const int32 integer = run.OutInt(spawn ? "Particles.SInteger" : "Particles.UInteger", 0, row);
    ok = ok && integer >= RandomIntegerMin && integer <= RandomIntegerMax;
    seen.integerMin = seen.integerMin || integer == RandomIntegerMin;
    seen.integerMax = seen.integerMax || integer == RandomIntegerMax;
    for (usize component = 0; component < RandomVectorWidth; ++component) {
        const float lane = run.OutFloat(spawn ? "Particles.SVector" : "Particles.UVector",
                                        static_cast<uint32>(component), row);
        ok = ok && lane >= RandomVectorMin[component] && lane < RandomVectorMax[component];
    }

    const int32 flag = run.OutInt(spawn ? "Particles.SBool" : "Particles.UBool", 0, row);
    ok = ok && (flag == RandomTrue || flag == 0);
    seen.boolTrue = seen.boolTrue || flag == RandomTrue;
    seen.boolFalse = seen.boolFalse || flag == 0;
    float length3 = 0.0f;
    for (uint32 component = 0; component < 3; ++component) {
        const float lane = run.OutFloat(spawn ? "Particles.SUnit3" : "Particles.UUnit3", component, row);
        length3 += lane * lane;
    }

    float length2 = 0.0f;
    for (uint32 component = 0; component < 2; ++component) {
        const float lane = run.OutFloat(spawn ? "Particles.SUnit2" : "Particles.UUnit2", component, row);
        length2 += lane * lane;
    }

    ok = ok && RandomAbs(platform::PlatformMath::Sqrt(length3) - 1.0f) <= RandomUnitTolerance;
    return ok && RandomAbs(platform::PlatformMath::Sqrt(length2) - 1.0f) <= RandomUnitTolerance;
}

void RandomRangeCheck(const RandomRangeMode& test) noexcept {
    RandomBench random;
    RandomStatics statics;
    statics.mode = test.mode;
    statics.evaluation = test.evaluation;
    RandomRangeCalls(random.spawn, "S", statics);
    RandomRangeCalls(random.update, "U", statics);
    random.Finish(test.determinism);
    pct::SystemDoc system(random.bench.env);
    BenchCompile compiled(random.bench, system, random.Emitters());
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    RandomSeen spawnSeen;
    RandomSeen updateSeen;
    bool inRange = true;
    RandomRunParticles(compiled.data, RandomEngine{}, RandomBatches, RandomFrames,
                       [&](pct::DataRun& run, usize, usize frame) {
                           // 생성 실행은 생성 호출 결과를, 갱신 실행은 갱신 호출 결과를 본다.
                           for (usize row = 0; row < RandomRows; ++row) {
                               inRange = inRange && RandomRangeRow(run, frame == 0, row,
                                                                   frame == 0 ? spawnSeen
                                                                              : updateSeen);
                           }
                       });
    CHECK(inRange);
    for (const RandomSeen* seen : {&spawnSeen, &updateSeen}) {
        CHECK(seen->integerMin);
        CHECK(seen->integerMax);
        CHECK(seen->boolTrue);
        CHECK(seen->boolFalse);
    }
}

// 입자 생성 단계 Float 호출 하나(Particles.P·결정성 Particles.D)를 넣은 이미터를 돌려 check(run,
// batch, frame)으로 본다.
template <typename Check>
void RandomSpawnFloat(const RandomStatics& statics, bool determinism, RandomEngine engine,
                      Check&& check) noexcept {
    RandomBench random;
    const Guid call = RandomFloatCall(random.emitter.doc, "Probe", statics);
    RandomWrite(random.spawn, call, "RandomFloat", "float", "Particles.P");
    RandomWrite(random.spawn, call, "IsDeterministic", "bool", "Particles.D");
    random.Finish(determinism);
    pct::SystemDoc system(random.bench.env);
    BenchCompile compiled(random.bench, system, random.Emitters());
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    RandomRunParticles(compiled.data, engine, RandomGoldenBatches, 0, check);
}

// 입자 갱신 단계 Float 호출 하나(Particles.P)를 넣은 이미터를 돌려 check(run, batch, frame)으로
// 본다.
template <typename Check>
void RandomUpdateFloat(const RandomStatics& statics, bool determinism, Check&& check) noexcept {
    RandomBench random;
    const Guid call = RandomFloatCall(random.emitter.doc, "Probe", statics);
    RandomWrite(random.update, call, "RandomFloat", "float", "Particles.P");
    random.Finish(determinism);
    pct::SystemDoc system(random.bench.env);
    BenchCompile compiled(random.bench, system, random.Emitters());
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    RandomRunParticles(compiled.data, RandomEngine{}, RandomGoldenBatches, RandomFrames, check);
}

} // namespace

// 다섯 함수의 값이 범위 안이다: 입자 1024개(64개 × 16묶음) × 생성·갱신 4프레임, 결정적·VM 난수
// × Spawn Only·Every Frame. Integer는 양 끝이 모두 나오고 Bool은 참·거짓이 모두 나오며 Unit Vector는
// 3D·2D 모두 길이 1이다.
TEST(PlumeCook_RandomRanges) {
    RandomRangeCheck({});
    RandomRangeCheck({.evaluation = RandomEveryFrame});
    RandomRangeCheck({.determinism = false});
    RandomRangeCheck({.determinism = false, .evaluation = RandomEveryFrame});
    RandomRangeCheck({.mode = RandomNonDeterministic});
}

// 결정적 Spawn Only(생성 단계): s1 = UniqueID, s2 = Translator.CallID(n = 0), s3 =
// Emitter.RandomSeed. IsDeterministic은 참이다.
TEST(PlumeCook_RandomSeededSpawnOnly) {
    const int32 callId = RandomCallId(RandomEmitter, PlumeScriptRole::ParticleSpawn, 0);
    bool golden = true;
    RandomSpawnFloat({}, true, RandomEngine{}, [&](pct::DataRun& run, usize batch, usize) {
        for (usize row = 0; row < RandomRows; ++row) {
            const RandomSeeds seeds{RandomUniqueId(batch, row), callId, RandomEmitterSeed};
            golden = golden &&
                     RandomFloatIs(run, "Particles.P", row,
                                   RandomExpectedFloat(seeds, RandomFloatMin, RandomFloatMax)) &&
                     run.OutInt("Particles.D", 0, row) == RandomTrue;
        }
    });
    CHECK(golden);
}

// 결정적 Every Frame(갱신 단계): s2 = Engine.System.TickCount라 프레임마다 값이 바뀐다.
TEST(PlumeCook_RandomSeededEveryFrame) {
    RandomStatics statics;
    statics.evaluation = RandomEveryFrame;
    bool golden = true;
    RandomUpdateFloat(statics, true, [&](pct::DataRun& run, usize batch, usize frame) {
        if (frame == 0) {
            return;
        }

        for (usize row = 0; row < RandomRows; ++row) {
            const RandomSeeds seeds{RandomUniqueId(batch, row), static_cast<int32>(frame),
                                    RandomEmitterSeed};
            golden = golden && RandomFloatIs(run, "Particles.P", row,
                                             RandomExpectedFloat(seeds, RandomFloatMin,
                                                                 RandomFloatMax));
        }
    });
    CHECK(golden);
}

// Fixed Random Seed: Override Seed 참이면 s1 = Seed, 거짓이면 s1 = Emitter.RandomSeed이고 s2 = s3 =
// 0이라 모든 입자가 같은 값이다. Override Seed 참 + Fixed 거짓이면 s1 = UniqueID, s3 = Seed다.
TEST(PlumeCook_RandomFixedAndOverride) {
    const int32 callId = RandomCallId(RandomEmitter, PlumeScriptRole::ParticleSpawn, 0);
    struct Case {
        bool overrideSeed;
        bool fixed;
    };

    for (const Case test : {Case{true, true}, Case{false, true}, Case{true, false}}) {
        RandomStatics statics;
        statics.overrideSeed = test.overrideSeed;
        statics.fixed = test.fixed;
        statics.seed = RandomOverrideSeed;
        bool golden = true;
        RandomSpawnFloat(statics, true, RandomEngine{}, [&](pct::DataRun& run, usize batch, usize) {
            for (usize row = 0; row < RandomRows; ++row) {
                RandomSeeds seeds;
                if (test.fixed) {
                    seeds.s1 = test.overrideSeed ? RandomOverrideSeed : RandomEmitterSeed;
                } else {
                    seeds = {RandomUniqueId(batch, row), callId, RandomOverrideSeed};
                }

                golden = golden && RandomFloatIs(run, "Particles.P", row,
                                                 RandomExpectedFloat(seeds, RandomFloatMin,
                                                                     RandomFloatMax));
            }
        });
        CHECK(golden);
    }
}

// 이미터 단계에서 부르면 U = Seed 입력, G = Emitter.RandomSeed다(이미터 단계는 시스템 생성 스크립트
// 안에서 번역된다 — CallID 기준은 이름 없는 SystemSpawn).
TEST(PlumeCook_RandomEmitterStage) {
    RandomBench random;
    RandomStatics statics;
    statics.seed = RandomInputSeed;
    const Guid call = RandomFloatCall(random.emitter.doc, "Probe", statics);
    RandomWrite(random.emitterSpawn, call, "RandomFloat", "float", "Emitter.P");
    RandomWrite(random.emitterSpawn, call, "IsDeterministic", "bool", "Emitter.D");
    random.spawn.End(random.emitter.particleSpawn);
    random.update.End(random.emitter.particleUpdate);
    random.emitterSpawn.End(random.emitter.emitterSpawn);
    random.emitter.Pass(random.emitter.emitterUpdate);
    random.entries[0] = random.emitter.Entry(0, RandomEmitter);
    random.entries[0].determinism = true;
    pct::SystemDoc system(random.bench.env);
    BenchCompile compiled(random.bench, system, random.Emitters());
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    RandomSystemRun run(compiled.data, RandomEngine{});
    const RandomSeeds seeds{RandomInputSeed,
                            RandomCallId(RandomSystemTranslation, PlumeScriptRole::SystemSpawn, 0),
                            RandomEmitterSeed};
    CHECK(RandomFloatIs(run.spawn, "A.P", 0,
                        RandomExpectedFloat(seeds, RandomFloatMin, RandomFloatMax)));
    CHECK(run.spawn.OutInt("A.D", 0, 0) == RandomTrue);
}

// 시스템 단계에서 부르면 Randomness Mode가 Non-Deterministic이어도 seed 난수다(U = Seed 입력, G =
// Engine.System.RandomSeed). IsDeterministic은 참이다.
TEST(PlumeCook_RandomSystemStage) {
    ModuleBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.ImportAll());
    plume_compiler_test::SystemEmitterDoc emitter(bench.env);
    emitter.Pass(emitter.emitterSpawn);
    emitter.Pass(emitter.emitterUpdate);
    emitter.Pass(emitter.particleSpawn);
    emitter.Pass(emitter.particleUpdate);
    RandomSystemDoc system(bench.env);
    RandomStatics statics;
    statics.seed = RandomInputSeed;
    statics.mode = RandomNonDeterministic;
    const Guid call = RandomFloatCall(system.doc, "Probe", statics);
    RandomWrite(system.chain, call, "RandomFloat", "float", "System.P");
    RandomWrite(system.chain, call, "IsDeterministic", "bool", "System.D");
    const PlumeSystemCompileEmitter emitters[] = {emitter.Entry(0, RandomEmitter)};
    BenchCompile compiled(bench, system.Request(bench, emitters));
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    RandomSystemRun run(compiled.data, RandomEngine{});
    const RandomSeeds seeds{RandomInputSeed,
                            RandomCallId(RandomSystemTranslation, PlumeScriptRole::SystemSpawn, 0),
                            RandomSystemSeed};
    CHECK(RandomFloatIs(run.spawn, "System.P", 0,
                        RandomExpectedFloat(seeds, RandomFloatMin, RandomFloatMax)));
    CHECK(run.spawn.OutInt("System.D", 0, 0) == RandomTrue);
}

// 한 단계의 여러 호출: 호출마다 Translator.CallID가 읽기 차례대로 하나씩 늘고 seed 난수 호출 번호도
// 는다(같은 함수 두 번).
TEST(PlumeCook_RandomCallIdsIncrease) {
    RandomBench random;
    RandomWrite(random.spawn, RandomFloatCall(random.emitter.doc, "First", {}), "RandomFloat",
                "float", "Particles.P");
    RandomWrite(random.spawn, RandomFloatCall(random.emitter.doc, "Second", {}), "RandomFloat",
                "float", "Particles.Q");
    random.Finish(true);
    pct::SystemDoc system(random.bench.env);
    BenchCompile compiled(random.bench, system, random.Emitters());
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    bool golden = true;
    RandomRunParticles(compiled.data, RandomEngine{}, RandomGoldenBatches, 0,
                       [&](pct::DataRun& run, usize batch, usize) {
                           for (usize row = 0; row < RandomRows; ++row) {
                               const int32 id = RandomUniqueId(batch, row);
                               const RandomSeeds first{
                                   id, RandomCallId(RandomEmitter, PlumeScriptRole::ParticleSpawn, 0),
                                   RandomEmitterSeed, 1};
                               const RandomSeeds second{
                                   id, RandomCallId(RandomEmitter, PlumeScriptRole::ParticleSpawn, 1),
                                   RandomEmitterSeed, 2};
                               golden = golden &&
                                        RandomFloatIs(run, "Particles.P", row,
                                                      RandomExpectedFloat(first, RandomFloatMin,
                                                                          RandomFloatMax)) &&
                                        RandomFloatIs(run, "Particles.Q", row,
                                                      RandomExpectedFloat(second, RandomFloatMin,
                                                                          RandomFloatMax));
                           }
                       });
    CHECK(golden);
}

// Bool은 안쪽 Integer(0, 1) 호출 값을 bool로 바꾼다(참은 정규 mask −1): 기대값은 Integer 기준 값 >
// 0. Bool이 받은 static 넷이 안쪽 호출을 고른다 — Deterministic + Fixed + Override면 모든 입자가
// 같은 값이다.
TEST(PlumeCook_RandomBoolNested) {
    const int32 callId = RandomCallId(RandomEmitter, PlumeScriptRole::ParticleSpawn, 0);
    for (const bool fixed : {false, true}) {
        RandomBench random;
        RandomStatics statics;
        statics.mode = RandomDeterministic;
        statics.overrideSeed = fixed;
        statics.fixed = fixed;
        statics.seed = RandomOverrideSeed;
        RandomWrite(random.spawn, RandomBoolCall(random.emitter.doc, "Probe", statics),
                    "RandomBool", "bool", "Particles.B");
        // 비결정 이미터여도 Deterministic 모드가 안쪽 호출로 전파된다.
        random.Finish(false);
        pct::SystemDoc system(random.bench.env);
        BenchCompile compiled(random.bench, system, random.Emitters());
        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        bool golden = true;
        RandomRunParticles(compiled.data, RandomEngine{}, RandomGoldenBatches, 0,
                           [&](pct::DataRun& run, usize batch, usize) {
                               for (usize row = 0; row < RandomRows; ++row) {
                                   RandomSeeds seeds{RandomUniqueId(batch, row), callId,
                                                     RandomEmitterSeed};
                                   if (fixed) {
                                       seeds = {RandomOverrideSeed, 0, 0};
                                   }

                                   const int32 value = RandomExpectedInteger(seeds, 0, 1);
                                   golden = golden && run.OutInt("Particles.B", 0, row) ==
                                                          (value > 0 ? RandomTrue : 0);
                               }
                           });
        CHECK(golden);
    }
}

// Unit Vector: 3D의 z는 Range vec2 호출(n = 0, 호출 번호 1)의 −1 + r₁ × 2이고 2D는 Float 호출(n =
// 1, 호출 번호 2)의 각이다. 생성 단계에서는 Every Frame이어도 s2가 CallID다(UE 저장 값 Spawn Only
// — 전파 없음). Override 거짓 + Fixed 참은 Fixed를 무시하고(입자마다 다름), Override 참 + Fixed 참은
// 모든 입자가 같은 벡터다.
TEST(PlumeCook_RandomUnitVectorPropagation) {
    struct Case {
        bool overrideSeed;
        bool fixed;
        int32 evaluation;
    };

    const int32 rangeId = RandomCallId(RandomEmitter, PlumeScriptRole::ParticleSpawn, 0);
    const int32 floatId = RandomCallId(RandomEmitter, PlumeScriptRole::ParticleSpawn, 1);
    for (const Case test : {Case{false, false, RandomEveryFrame}, Case{false, true, RandomSpawnOnly},
                            Case{true, true, RandomSpawnOnly}}) {
        RandomBench random;
        RandomStatics statics;
        statics.mode = RandomDeterministic;
        statics.overrideSeed = test.overrideSeed;
        statics.fixed = test.fixed;
        statics.evaluation = test.evaluation;
        statics.seed = RandomOverrideSeed;
        const Guid unit = RandomUnitCall(random.emitter.doc, "Probe", statics);
        RandomWrite(random.spawn, unit, "Unit Vector 3D", "vec3", "Particles.V3");
        RandomWrite(random.spawn, unit, "Unit Vector 2D", "vec2", "Particles.V2");
        random.Finish(true);
        pct::SystemDoc system(random.bench.env);
        BenchCompile compiled(random.bench, system, random.Emitters());
        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        bool golden = true;
        bool differs = false;
        float first = 0.0f;
        RandomRunParticles(
            compiled.data, RandomEngine{}, RandomGoldenBatches, 0,
            [&](pct::DataRun& run, usize batch, usize) {
                for (usize row = 0; row < RandomRows; ++row) {
                    const int32 id = RandomUniqueId(batch, row);
                    const bool fixed = test.overrideSeed && test.fixed;
                    const RandomSeeds z = fixed ? RandomSeeds{RandomOverrideSeed, 0, 0, 1}
                                                : RandomSeeds{id, rangeId, RandomEmitterSeed, 1};
                    const RandomSeeds angle = fixed
                                                  ? RandomSeeds{RandomOverrideSeed, 0, 0, 2}
                                                  : RandomSeeds{id, floatId, RandomEmitterSeed, 2};
                    golden = golden && pct::FloatBits(run.OutFloat("Particles.V3", 2, row)) ==
                                           pct::FloatBits(RandomExpectedZ(z));
                    const float theta = RandomExpectedFloat(angle, 0.0f, RandomTwoPi);
                    golden = golden &&
                             RandomAbs(run.OutFloat("Particles.V2", 0, row) -
                                       platform::PlatformMath::Cos(theta)) <= RandomUnitTolerance &&
                             RandomAbs(run.OutFloat("Particles.V2", 1, row) -
                                       platform::PlatformMath::Sin(theta)) <= RandomUnitTolerance;
                    const float value = run.OutFloat("Particles.V3", 2, row);
                    if (batch == 0 && row == 0) {
                        first = value;
                    }

                    differs = differs || pct::FloatBits(value) != pct::FloatBits(first);
                }
            });
        CHECK(golden);
        CHECK(differs == !(test.overrideSeed && test.fixed));
    }
}

// Emitter.RandomSeed를 바꾸면 값이 바뀌고 같은 seed면 두 번 실행이 bit까지 같다.
TEST(PlumeCook_RandomEmitterSeedChanges) {
    float values[3][RandomRows] = {};
    const int32 seeds[] = {RandomEmitterSeed, RandomEmitterSeed, RandomOtherEmitterSeed};
    for (usize pass = 0; pass < 3; ++pass) {
        RandomEngine engine;
        engine.emitterSeed = seeds[pass];
        RandomSpawnFloat({}, true, engine, [&](pct::DataRun& run, usize batch, usize) {
            if (batch != 0) {
                return;
            }

            for (usize row = 0; row < RandomRows; ++row) {
                values[pass][row] = run.OutFloat("Particles.P", 0, row);
            }
        });
    }

    bool same = true;
    bool changed = false;
    for (usize row = 0; row < RandomRows; ++row) {
        same = same && pct::FloatBits(values[0][row]) == pct::FloatBits(values[1][row]);
        changed = changed || pct::FloatBits(values[0][row]) != pct::FloatBits(values[2][row]);
    }

    CHECK(same);
    CHECK(changed);
}

// 비결정(이미터 determinism 거짓): 갱신 단계 Spawn Only는 SeededRand(UniqueID, CallID,
// Engine.Emitter.InstanceSeed)라 입자마다 프레임 사이 같은 값이고, Every Frame은 VM 난수라 프레임마다
// 바뀐다. IsDeterministic은 거짓이다.
TEST(PlumeCook_RandomNonDeterministic) {
    const int32 callId = RandomCallId(RandomEmitter, PlumeScriptRole::ParticleUpdate, 0);
    bool golden = true;
    RandomUpdateFloat({}, false, [&](pct::DataRun& run, usize batch, usize frame) {
        if (frame == 0) {
            return;
        }

        for (usize row = 0; row < RandomRows; ++row) {
            const RandomSeeds seeds{RandomUniqueId(batch, row), callId, RandomInstanceSeed};
            golden = golden && RandomFloatIs(run, "Particles.P", row,
                                             RandomExpectedFloat(seeds, RandomFloatMin,
                                                                 RandomFloatMax));
        }
    });
    CHECK(golden);
    RandomStatics statics;
    statics.evaluation = RandomEveryFrame;
    float previous[RandomRows] = {};
    bool changed = false;
    RandomUpdateFloat(statics, false, [&](pct::DataRun& run, usize batch, usize frame) {
        if (batch != 0 || frame == 0) {
            return;
        }

        for (usize row = 0; row < RandomRows; ++row) {
            const float value = run.OutFloat("Particles.P", 0, row);
            changed = changed || (frame > 1 && pct::FloatBits(value) != pct::FloatBits(previous[row]));
            previous[row] = value;
        }
    });
    CHECK(changed);
}

// IsDeterministic: Randomness Mode 셋 × 이미터 determinism. Simulation Defaults는 이미터 표지,
// Deterministic은 참, Non-Deterministic은 거짓이다(시스템 단계는 PlumeCook_RandomSystemStage).
TEST(PlumeCook_RandomModeSelection) {
    for (const int32 mode : {RandomSimulationDefaults, RandomDeterministic, RandomNonDeterministic}) {
        for (const bool determinism : {false, true}) {
            RandomStatics statics;
            statics.mode = mode;
            const bool expected = mode == RandomDeterministic ||
                                  (mode == RandomSimulationDefaults && determinism);
            bool ok = true;
            RandomSpawnFloat(statics, determinism, RandomEngine{},
                             [&](pct::DataRun& run, usize, usize) {
                                 for (usize row = 0; row < RandomRows; ++row) {
                                     ok = ok && run.OutInt("Particles.D", 0, row) ==
                                                    (expected ? RandomTrue : 0);
                                 }
                             });
            CHECK(ok);
        }
    }
}

// 일반 수치: Calculate Random Range의 입력에 float·vec2·vec3·vec4·int를 이으면 결과가 그 타입이다
// (같은 타입 속성에 쓴다 — 타입이 다르면 컴파일 오류). 연결이 없으면 UnresolvedNumeric이고, 구체
// 타입 출력 핀이 피호출이 정한 타입과 다르면 CallInterfaceMismatch다.
TEST(PlumeCook_RandomRangeGenericNumeric) {
    struct Case {
        StringView type;
        uint32 floats;
        bool integer;
    };

    for (const Case test : {Case{"float", 1, false}, Case{"vec2", 2, false}, Case{"vec3", 3, false},
                            Case{"vec4", 4, false}, Case{"int", 0, true}}) {
        RandomBench random;
        pct::ScriptDoc& doc = random.emitter.doc;
        const Guid call = RandomCallNode(doc, "Probe", PlumeEngineScriptCalculateRandomRangeId,
                                         RandomStatics{},
                                         {{"Range Min", "genericNumeric"},
                                          {"Range Max", "genericNumeric"}},
                                         {{"RandomValue", "genericNumeric"}});
        const Guid get = doc.MapGet({{"Local.Min", test.type}, {"Local.Max", test.type}});
        // 기본값 byte는 타입 layout 크기다(float 성분 수만큼, int는 하나).
        Array<uint8> minimum = pct::IntBytes({RandomGenericIntMin});
        Array<uint8> maximum = pct::IntBytes({RandomGenericIntMax});
        if (!test.integer) {
            minimum.Clear();
            maximum.Clear();
            for (uint32 component = 0; component < test.floats; ++component) {
                const Array<uint8> low = pct::FloatBytes({RandomGenericFloatMin});
                const Array<uint8> high = pct::FloatBytes({RandomGenericFloatMax});
                pct::Need(minimum.TryAppend(low.View()).IsOk() &&
                              maximum.TryAppend(high.View()).IsOk(),
                          "generic bytes failed");
            }
        }

        doc.SetValue(get, "Local.Min Default", minimum);
        doc.SetValue(get, "Local.Max Default", maximum);

        doc.Connect(random.spawn.node, random.spawn.pin, get, "Source");
        doc.Connect(get, "Local.Min", call, "Range Min");
        doc.Connect(get, "Local.Max", call, "Range Max");
        RandomWrite(random.spawn, call, "RandomValue", test.type, "Particles.R");
        random.Finish(true);
        pct::SystemDoc system(random.bench.env);
        BenchCompile compiled(random.bench, system, random.Emitters());
        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        bool inRange = true;
        RandomRunParticles(compiled.data, RandomEngine{}, 1, 0, [&](pct::DataRun& run, usize, usize) {
            for (usize row = 0; row < RandomRows; ++row) {
                if (test.integer) {
                    const int32 value = run.OutInt("Particles.R", 0, row);
                    inRange = inRange && value >= RandomGenericIntMin && value <= RandomGenericIntMax;
                    continue;
                }

                for (uint32 component = 0; component < test.floats; ++component) {
                    const float value = run.OutFloat("Particles.R", component, row);
                    inRange = inRange && value >= RandomGenericFloatMin && value < RandomGenericFloatMax;
                }
            }
        });
        CHECK(inRange);
    }

    {
        RandomBench random;
        const Guid call = RandomCallNode(random.emitter.doc, "Probe",
                                         PlumeEngineScriptCalculateRandomRangeId, RandomStatics{},
                                         {{"Range Min", "genericNumeric"},
                                          {"Range Max", "genericNumeric"}},
                                         {{"RandomValue", "genericNumeric"}});
        RandomWrite(random.spawn, call, "RandomValue", "float", "Particles.R");
        random.Finish(true);
        pct::SystemDoc system(random.bench.env);
        BenchCompile compiled(random.bench, system, random.Emitters());
        CHECK(!compiled.succeeded);
        CHECK(compiled.Has(PlumeCompileMessageCode::UnresolvedNumeric));
    }

    {
        RandomBench random;
        const Guid call = RandomCallNode(random.emitter.doc, "Probe",
                                         PlumeEngineScriptCalculateRandomRangeId, RandomStatics{},
                                         {{"Range Min", "vec2"}, {"Range Max", "vec2"}},
                                         {{"RandomValue", "vec3"}});
        random.emitter.doc.SetValue(call, "Range Min", pct::FloatBytes({0.0f, 0.0f}));
        random.emitter.doc.SetValue(call, "Range Max", pct::FloatBytes({1.0f, 1.0f}));
        RandomWrite(random.spawn, call, "RandomValue", "vec3", "Particles.R");
        random.Finish(true);
        pct::SystemDoc system(random.bench.env);
        BenchCompile compiled(random.bench, system, random.Emitters());
        CHECK(!compiled.succeeded);
        CHECK(compiled.Has(PlumeCompileMessageCode::CallInterfaceMismatch));
    }
}

} // namespace rocks::plume_cook_test
