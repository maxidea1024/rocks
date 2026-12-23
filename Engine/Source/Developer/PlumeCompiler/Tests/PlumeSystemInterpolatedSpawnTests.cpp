#include <PlumeTestFixtures/PlumeSystemTestEnv.h>

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Plume/PlumePreviousUniform.h>
#include <TestSupport/Test.h>

// PU5d1 보간 생성 link 시험이다(Docs/Design/Plume/08-Simulation/08.18-Pu5dSpawnDetails.ko.md
// 8.18.3절, 시험 목록 8.18.6절): link 결과 역할·uniform(이전 값 PREV_·근원 previous), 행 값
// (Interpolation·RunUpdateScript), 보간 대상 고르기(제외 이름·타입·이미터 이름 별칭), quat slerp,
// Interpolation.* 읽기, 갱신의 DataInstance.Alive 처음 값 = 생성 마스크, 독립 입자 갱신은
// NoInterpolation과 같음, 다듬기 뒤 다시 컴파일한 이미터의 link.
namespace rocks::plume_compiler_test {

namespace {

constexpr usize InterpRows = 3;
constexpr float InterpDeltaTime = 0.5f;
constexpr float InterpInverseDeltaTime = 2.0f;
constexpr float InterpInterval = 0.125f;
constexpr float InterpStartDt = 0.0625f;
constexpr float InterpTimeNow = 10.0f;
constexpr float InterpTimeBefore = 6.0f;
constexpr int32 InterpSpawnGroup = 7;
constexpr float InterpQuatTolerance = 1.0e-5f;
constexpr uint32 InterpQuatComponents = 4;
// z축 90° quat 성분(cos 45° = sin 45°)과 z축 90°의 반각(라디안 π/4)이다.
constexpr float InterpHalfSqrt2 = 0.70710678f;
constexpr float InterpQuarterPi = 0.78539816f;
constexpr int32 InterpRandomSeeds[3] = {7, -11, 13};

// map → get{from} → set{to} → output이다(앞 사슬 노드 front·pin 뒤에 잇는다). set 노드다.
Guid InterpCopy(SystemEmitterDoc& emitter, Guid front, StringView frontPin, StringView from,
                StringView to, StringView type) noexcept {
    const Guid get = emitter.doc.MapGet({{from, type}});
    const Guid set = emitter.doc.MapSet({{to, type}});
    emitter.doc.Connect(emitter.map, "Output", get, "Source");
    emitter.doc.Connect(front, frontPin, set, "Source");
    emitter.doc.Connect(get, from, set, to);
    return set;
}

// 이미터 생성·갱신 기본 사슬이다(Emitter.Rate 쓰기·통과).
void InterpEmitterChains(SystemEmitterDoc& emitter) noexcept {
    emitter.WriteFloat(emitter.emitterSpawn, "Emitter.Rate", SystemEmitterRate);
    emitter.Pass(emitter.emitterUpdate);
}

// 생성이 Engine.Time을 Age에, 갱신이 Engine.DeltaTime을 Mass에 쓰는 이미터다.
void InterpTimeChains(SystemEmitterDoc& emitter) noexcept {
    InterpEmitterChains(emitter);
    const Guid spawn =
        InterpCopy(emitter, emitter.map, "Output", "Engine.Time", "Particles.Age", "float");
    emitter.doc.Connect(spawn, "Dest", emitter.particleSpawn, "Source");
    const Guid update =
        InterpCopy(emitter, emitter.map, "Output", "Engine.DeltaTime", "Particles.Mass", "float");
    emitter.doc.Connect(update, "Dest", emitter.particleUpdate, "Source");
}

const PlumeCompiledUniform* InterpUniform(const PlumeCompiledScript& script,
                                          StringView name) noexcept {
    for (const PlumeCompiledUniform& uniform : script.uniforms) {
        if (uniform.name.View() == name) {
            return &uniform;
        }
    }

    return nullptr;
}

const PlumeUniformSource* InterpSource(const PlumeCompiledScript& script,
                                       StringView name) noexcept {
    for (usize index = 0; index < script.uniforms.Size(); ++index) {
        if (script.uniforms[index].name.View() == name) {
            return &script.uniformSources[index];
        }
    }

    return nullptr;
}

// 행 값 uniform을 채운다.
void InterpSetRow(ScriptRun& run) noexcept {
    run.SetUniform("Engine.DeltaTime", 0, FloatBits(InterpDeltaTime));
    run.SetUniform("Engine.InverseDeltaTime", 0, FloatBits(InterpInverseDeltaTime));
    run.SetUniform("Emitter.SpawnInterval", 0, FloatBits(InterpInterval));
    run.SetUniform("Emitter.InterpSpawnStartDt", 0, FloatBits(InterpStartDt));
    run.SetUniform("Emitter.SpawnGroup", 0, static_cast<uint32>(InterpSpawnGroup));
}

// 행 row의 생성 시각이다(8.18.1절 표 — 곱과 더하기는 따로).
float InterpSpawnTime(PlumeInterpolatedSpawnMode mode, usize row) noexcept {
    if (mode == PlumeInterpolatedSpawnMode::RunUpdateScript) {
        return InterpDeltaTime - InterpStartDt;
    }

    const float offset = InterpInterval * static_cast<float>(row);
    return InterpStartDt + offset;
}

// VM lerp(a, b, t) = b × t + a × (1 − t)다.
float InterpLerp(float before, float now, float t) noexcept {
    const float rest = 1.0f - t;
    const float right = now * t;
    const float left = before * rest;
    return right + left;
}

PlumeCompiledSystem InterpCompile(ScriptEnv& env, SystemEmitterDoc& emitter,
                                  PlumeInterpolatedSpawnMode mode, bool trim = false) noexcept {
    SystemDoc system(env);
    system.trim = trim;
    PlumeSystemCompileEmitter emitters[] = {emitter.Entry(0, SystemEmitterA)};
    emitters[0].interpolatedSpawn = mode;
    return system.Compile(env, emitters);
}

void InterpCheckTimeRun(PlumeInterpolatedSpawnMode mode) noexcept {
    ScriptEnv env;
    SystemEmitterDoc emitter(env);
    InterpTimeChains(emitter);
    const PlumeCompiledSystem compiled = InterpCompile(env, emitter, mode);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    const PlumeCompiledEmitter& a = compiled.emitters[0];
    CHECK(a.particleSpawn.role == PlumeScriptRole::ParticleSpawnInterpolated);
    CHECK(a.particleUpdate.role == PlumeScriptRole::ParticleUpdate);
    CHECK(a.particleSpawn.linkSlots.IsEmpty());
    CHECK(a.particleSpawn.uniformSources.Size() == a.particleSpawn.uniforms.Size());

    // Engine.Time은 이전 값 짝(같은 근원 + previous)이 있고, 제외 이름 Engine.DeltaTime은 없다.
    const PlumeUniformSource* now = InterpSource(a.particleSpawn, "Engine.Time");
    const PlumeUniformSource* before = InterpSource(a.particleSpawn, "PREV_Engine.Time");
    REQUIRE(now != nullptr);
    REQUIRE(before != nullptr);
    CHECK(now->kind == PlumeUniformSourceKind::Engine && !now->previous);
    CHECK(before->kind == now->kind && before->index == now->index &&
          before->emitter == now->emitter && before->previous);
    CHECK(InterpUniform(a.particleSpawn, "PREV_Engine.DeltaTime") == nullptr);
    CHECK(InterpUniform(a.particleSpawn, "PREV_Engine.InverseDeltaTime") == nullptr);

    ScriptRun run(a.particleSpawn, InterpRows);
    InterpSetRow(run);
    run.SetUniform("Engine.Time", 0, FloatBits(InterpTimeNow));
    run.SetUniform("PREV_Engine.Time", 0, FloatBits(InterpTimeBefore));
    run.SetUniform("Engine.A.TotalSpawnedParticles", 0, static_cast<uint32>(SystemSpawnedBefore));
    const PlumeVmExecutionReport report = run.Execute();
    CHECK(report.outputCount[0] == static_cast<int32>(InterpRows));
    for (usize row = 0; row < InterpRows; ++row) {
        const float spawnTime = InterpSpawnTime(mode, row);
        const float interp = spawnTime * InterpInverseDeltaTime;
        CHECK(run.OutFloat("Particles.Age", 0, row) ==
              InterpLerp(InterpTimeBefore, InterpTimeNow, interp));
        CHECK(run.OutFloat("Particles.Mass", 0, row) == InterpDeltaTime - spawnTime);
        CHECK(run.OutInt("Particles.UniqueID", 0, row) ==
              SystemSpawnedBefore + static_cast<int32>(row));
    }
}

// quat 하나를 Engine.Owner.Rotation 이전·지금 값으로 넣고 행 0의 Particles.Rotation을 읽는다.
void InterpQuatRun(const float (&before)[InterpQuatComponents],
                   const float (&now)[InterpQuatComponents],
                   float (&out)[InterpQuatComponents]) noexcept {
    ScriptEnv env;
    SystemEmitterDoc emitter(env);
    InterpEmitterChains(emitter);
    const Guid spawn = InterpCopy(emitter, emitter.map, "Output", "Engine.Owner.Rotation",
                                  "Particles.Rotation", "quat");
    emitter.doc.Connect(spawn, "Dest", emitter.particleSpawn, "Source");
    emitter.Pass(emitter.particleUpdate);
    const PlumeCompiledSystem compiled =
        InterpCompile(env, emitter, PlumeInterpolatedSpawnMode::Interpolation);
    REQUIRE(compiled.succeeded);
    const PlumeCompiledScript& script = compiled.emitters[0].particleSpawn;
    REQUIRE(InterpUniform(script, "PREV_Engine.Owner.Rotation") != nullptr);
    ScriptRun run(script, 1);
    InterpSetRow(run);
    for (uint32 component = 0; component < InterpQuatComponents; ++component) {
        run.SetUniform("Engine.Owner.Rotation", component, FloatBits(now[component]));
        run.SetUniform("PREV_Engine.Owner.Rotation", component, FloatBits(before[component]));
    }

    run.Execute();
    for (uint32 component = 0; component < InterpQuatComponents; ++component) {
        out[component] = run.OutFloat("Particles.Rotation", component, 0);
    }
}

// seed 난수 연산(Numeric::SeededRand Float — Max 1, seed 셋 저장 값)이 target에 쓰는 사슬이다(map
// → set → stage 출력).
void InterpSeededRand(SystemEmitterDoc& emitter, StringView target, Guid stage) noexcept {
    PlumeOpNodeProperties properties(emitter.doc.env.allocator);
    properties.op = emitter.doc.env.Intern("Numeric::SeededRand Float");
    // Max만 일반 수치 핀이다(pinTypes는 그 핀만 — 6.11.3절).
    Need(properties.pinTypes.TryPushBack(emitter.doc.env.Pin({"Max", "float"})).IsOk(),
         "interpolated random pin failed");

    const Guid op = emitter.doc.Add(PlumeNodeKind::Op, properties);
    emitter.doc.SetValue(op, "Max", FloatBytes({1.0f}));
    emitter.doc.SetValue(op, "Seed 1", IntBytes({InterpRandomSeeds[0]}));
    emitter.doc.SetValue(op, "Seed 2", IntBytes({InterpRandomSeeds[1]}));
    emitter.doc.SetValue(op, "Seed 3", IntBytes({InterpRandomSeeds[2]}));
    const Guid set = emitter.doc.MapSet({{target, "float"}});
    emitter.doc.Connect(emitter.map, "Output", set, "Source");
    emitter.doc.Connect(op, "Result", set, target);
    emitter.doc.Connect(set, "Dest", stage, "Source");
}

} // namespace

TEST(PlumeCompiler_InterpolatedSpawnRuns) {
    // Interpolation: 행 r의 생성 시각 = StartDt + Interval × r, 생성 Engine.Time은 이전 → 지금
    // lerp(시각 × InverseDeltaTime), 갱신 Engine.DeltaTime = DeltaTime − 생성 시각, UniqueID는
    // 생성 값이 갱신 부분으로 넘어간다.
    InterpCheckTimeRun(PlumeInterpolatedSpawnMode::Interpolation);
}

TEST(PlumeCompiler_InterpolatedSpawnRunUpdateScript) {
    // RunUpdateScript: 모든 행의 생성 시각 = DeltaTime − StartDt(Index 0), 같은 보간·갱신 dt다.
    InterpCheckTimeRun(PlumeInterpolatedSpawnMode::RunUpdateScript);
}

TEST(PlumeCompiler_InterpolatedSpawnTargets) {
    // 보간 대상: float 계열 Engine 값(Owner.Velocity)과 이미터 이름으로 푼 이미터 매개변수
    // (A.SpawnRate — 제외 이름 Emitter.SpawnRate와 글이 달라 보간, PUD144)는 PREV_ 짝이 있다. 제외
    // 이름(Engine.DeltaTime)·int 값(Engine.QualityLevel)은 없다.
    ScriptEnv env;
    SystemEmitterDoc emitter(env);
    emitter.WriteFloat(emitter.emitterSpawn, "Emitter.SpawnRate", SystemEmitterRate);
    emitter.Pass(emitter.emitterUpdate);
    Guid front = emitter.map;
    StringView pin = "Output";
    const struct {
        StringView from;
        StringView to;
        StringView type;
    } copies[] = {
        {"Engine.DeltaTime", "Particles.Dt", "float"},
        {"Engine.QualityLevel", "Particles.Quality", "int"},
        {"Emitter.SpawnRate", "Particles.Rate", "float"},
        {"Engine.Owner.Velocity", "Particles.Velocity", "vec3"},
    };
    for (const auto& copy : copies) {
        front = InterpCopy(emitter, front, pin, copy.from, copy.to, copy.type);
        pin = "Dest";
    }

    emitter.doc.Connect(front, pin, emitter.particleSpawn, "Source");
    emitter.Pass(emitter.particleUpdate);
    const PlumeCompiledSystem compiled =
        InterpCompile(env, emitter, PlumeInterpolatedSpawnMode::Interpolation);
    REQUIRE(compiled.succeeded);
    const PlumeCompiledScript& script = compiled.emitters[0].particleSpawn;
    CHECK(InterpUniform(script, "PREV_Engine.Owner.Velocity") != nullptr);
    CHECK(InterpUniform(script, "PREV_Engine.DeltaTime") == nullptr);
    CHECK(InterpUniform(script, "PREV_Engine.QualityLevel") == nullptr);
    usize rates = 0;
    usize previousRates = 0;
    for (usize index = 0; index < script.uniforms.Size(); ++index) {
        const StringView name = script.uniforms[index].name.View();
        if (!name.EndsWith("SpawnRate")) {
            continue;
        }

        const bool previous = name.StartsWith(PlumePreviousUniformPrefix);
        rates += previous ? 0 : 1;
        previousRates += previous ? 1 : 0;
        CHECK(script.uniformSources[index].previous == previous);
        CHECK(script.uniformSources[index].kind == PlumeUniformSourceKind::InstanceAttribute);
    }

    CHECK(rates == 1);
    CHECK(previousRates == 1);
    const PlumeCompiledUniform* velocity = InterpUniform(script, "PREV_Engine.Owner.Velocity");
    REQUIRE(velocity != nullptr);
    CHECK(velocity->slotCount == 3);
    CHECK(velocity->defaultValue.IsEmpty());
}

TEST(PlumeCompiler_InterpolatedSpawnQuatSlerp) {
    // quat은 UE NiagaraQuatSLerp다: 가까운 두 quat(cos ≥ 0.9999)은 (1 − t)·t 섞기, 반대 부호
    // (RawCosom < 0)는 Scale1 부호를 바꾼다, 먼 두 quat은 sin 가중 slerp다(행 0 t = StartDt × 2).
    const float t = InterpStartDt * InterpInverseDeltaTime;
    const float rest = 1.0f - t;
    {
        const float same[InterpQuatComponents] = {0.0f, 0.0f, 0.6f, 0.8f};
        float out[InterpQuatComponents] = {};
        InterpQuatRun(same, same, out);
        for (uint32 component = 0; component < InterpQuatComponents; ++component) {
            const float left = rest * same[component];
            const float right = t * same[component];
            CHECK(out[component] == left + right);
        }
    }

    {
        const float before[InterpQuatComponents] = {0.0f, 0.0f, 0.0f, 1.0f};
        const float now[InterpQuatComponents] = {0.0f, 0.0f, 0.0f, -1.0f};
        float out[InterpQuatComponents] = {};
        InterpQuatRun(before, now, out);
        const float left = rest * before[3];
        const float negative = -t;
        const float right = negative * now[3];
        CHECK(out[3] == left + right);
        CHECK(out[0] == 0.0f && out[1] == 0.0f && out[2] == 0.0f);
    }

    {
        // z축 0° → 90°: slerp(t)는 z축 90° × t 회전이다.
        const float before[InterpQuatComponents] = {0.0f, 0.0f, 0.0f, 1.0f};
        const float now[InterpQuatComponents] = {0.0f, 0.0f, InterpHalfSqrt2, InterpHalfSqrt2};
        float out[InterpQuatComponents] = {};
        InterpQuatRun(before, now, out);
        const float angle = InterpQuarterPi * t;
        CHECK(math::Abs(out[2] - math::Sin(angle)) < InterpQuatTolerance);
        CHECK(math::Abs(out[3] - math::Cos(angle)) < InterpQuatTolerance);
        CHECK(out[0] == 0.0f && out[1] == 0.0f);
    }
}

TEST(PlumeCompiler_InterpolatedSpawnSlotReads) {
    // 생성 맵 Interpolation.* 읽기는 행 값이다: InterpSpawn_Index = 행, SpawnInterp = 생성 시각 ×
    // InverseDeltaTime, Emitter_SpawnGroup = 실행 값. 타입이 다르면 TypeMismatch다.
    ScriptEnv env;
    SystemEmitterDoc emitter(env);
    InterpEmitterChains(emitter);
    Guid front = emitter.map;
    StringView pin = "Output";
    const struct {
        StringView from;
        StringView to;
        StringView type;
    } copies[] = {
        {"Interpolation.InterpSpawn_Index", "Particles.Index", "int"},
        {"Interpolation.SpawnInterp", "Particles.Interp", "float"},
        {"Interpolation.Emitter_SpawnGroup", "Particles.Group", "int"},
    };
    for (const auto& copy : copies) {
        front = InterpCopy(emitter, front, pin, copy.from, copy.to, copy.type);
        pin = "Dest";
    }

    emitter.doc.Connect(front, pin, emitter.particleSpawn, "Source");
    emitter.Pass(emitter.particleUpdate);
    const PlumeCompiledSystem compiled =
        InterpCompile(env, emitter, PlumeInterpolatedSpawnMode::Interpolation);
    REQUIRE(compiled.succeeded);
    ScriptRun run(compiled.emitters[0].particleSpawn, InterpRows);
    InterpSetRow(run);
    run.Execute();
    for (usize row = 0; row < InterpRows; ++row) {
        const float interp = InterpSpawnTime(PlumeInterpolatedSpawnMode::Interpolation, row) *
                             InterpInverseDeltaTime;
        CHECK(run.OutInt("Particles.Index", 0, row) == static_cast<int32>(row));
        CHECK(run.OutFloat("Particles.Interp", 0, row) == interp);
        CHECK(run.OutInt("Particles.Group", 0, row) == InterpSpawnGroup);
    }

    ScriptEnv wrongEnv;
    SystemEmitterDoc wrong(wrongEnv);
    InterpEmitterChains(wrong);
    const Guid set = InterpCopy(wrong, wrong.map, "Output", "Interpolation.InterpSpawn_Index",
                                "Particles.Index", "float");
    wrong.doc.Connect(set, "Dest", wrong.particleSpawn, "Source");
    wrong.Pass(wrong.particleUpdate);
    const PlumeCompiledSystem mismatched =
        InterpCompile(wrongEnv, wrong, PlumeInterpolatedSpawnMode::Interpolation);
    CHECK(!mismatched.succeeded);
    CHECK(SystemCount(mismatched, PlumeCompileMessageCode::TypeMismatch) == 1);
}

TEST(PlumeCompiler_InterpolatedSpawnAliveMask) {
    // 갱신 부분의 DataInstance.Alive 처음 값은 생성 압축 마스크다: 생성이 모든 행을 죽이면 갱신이
    // Alive를 쓰지 않는 한 남는 행이 없다.
    for (const bool alive : {true, false}) {
        ScriptEnv env;
        SystemEmitterDoc emitter(env);
        InterpEmitterChains(emitter);
        const Guid set = emitter.doc.MapSet({{"DataInstance.Alive", "bool"}});
        emitter.doc.SetValue(set, "DataInstance.Alive", IntBytes({alive ? -1 : 0}));
        emitter.doc.Connect(emitter.map, "Output", set, "Source");
        emitter.doc.Connect(set, "Dest", emitter.particleSpawn, "Source");
        emitter.WriteFloat(emitter.particleUpdate, "Particles.Mass", SystemUpdateMass);
        const PlumeCompiledSystem compiled =
            InterpCompile(env, emitter, PlumeInterpolatedSpawnMode::Interpolation);
        REQUIRE(compiled.succeeded);
        ScriptRun run(compiled.emitters[0].particleSpawn, InterpRows);
        InterpSetRow(run);
        const PlumeVmExecutionReport report = run.Execute();
        CHECK(report.outputCount[0] == (alive ? static_cast<int32>(InterpRows) : 0));
    }
}

TEST(PlumeCompiler_InterpolatedSpawnUpdateUnchanged) {
    // 독립 입자 갱신은 NoInterpolation 컴파일과 byte가 같다(link 문맥이 섞이지 않는다). 다듬기 뒤
    // 다시 컴파일한 이미터도 link 결과의 layout이 slot layout이다.
    ScriptEnv env;
    SystemEmitterDoc emitter(env);
    InterpTimeChains(emitter);
    const PlumeCompiledSystem plain =
        InterpCompile(env, emitter, PlumeInterpolatedSpawnMode::NoInterpolation);
    const PlumeCompiledSystem linked =
        InterpCompile(env, emitter, PlumeInterpolatedSpawnMode::Interpolation);
    REQUIRE(plain.succeeded);
    REQUIRE(linked.succeeded);
    CHECK(plain.emitters[0].particleSpawn.role == PlumeScriptRole::ParticleSpawn);
    const Span<const uint8> left = plain.emitters[0].particleUpdate.vm.bytecode.View();
    const Span<const uint8> right = linked.emitters[0].particleUpdate.vm.bytecode.View();
    REQUIRE(left.Size() == right.Size());
    bool same = true;
    for (usize index = 0; index < left.Size(); ++index) {
        same = same && left[index] == right[index];
    }

    CHECK(same);

    const PlumeCompiledSystem trimmed =
        InterpCompile(env, emitter, PlumeInterpolatedSpawnMode::Interpolation, true);
    REQUIRE(trimmed.succeeded);
    const PlumeCompiledEmitter& a = trimmed.emitters[0];
    CHECK(!a.trimmedAttributes.IsEmpty());
    CHECK(a.particleSpawn.role == PlumeScriptRole::ParticleSpawnInterpolated);
    CHECK(a.particleSpawn.particleLayout.VariableCount() == a.particleLayout.VariableCount());
    ScriptRun run(a.particleSpawn, InterpRows);
    InterpSetRow(run);
    run.SetUniform("Engine.A.TotalSpawnedParticles", 0, static_cast<uint32>(SystemSpawnedBefore));
    run.Execute();
    for (usize row = 0; row < InterpRows; ++row) {
        CHECK(run.OutInt("Particles.UniqueID", 0, row) ==
              SystemSpawnedBefore + static_cast<int32>(row));
    }
}

TEST(PlumeCompiler_InterpolatedSpawnSeededRandom) {
    // 결정적 난수 계수기는 단계마다 처음부터다(8.18.1절 — UE 갱신 단계 앞 되돌림): 생성 부분과 갱신
    // 부분의 같은 seed 첫 호출은 같은 값이고, 독립 입자 갱신(NoInterpolation 컴파일)의 값과도 같다.
    ScriptEnv env;
    SystemEmitterDoc emitter(env);
    InterpEmitterChains(emitter);
    InterpSeededRand(emitter, "Particles.R", emitter.particleSpawn);
    InterpSeededRand(emitter, "Particles.S", emitter.particleUpdate);
    const PlumeCompiledSystem linked =
        InterpCompile(env, emitter, PlumeInterpolatedSpawnMode::Interpolation);
    const PlumeCompiledSystem plain =
        InterpCompile(env, emitter, PlumeInterpolatedSpawnMode::NoInterpolation);
    REQUIRE(linked.succeeded);
    REQUIRE(plain.succeeded);
    ScriptRun spawn(linked.emitters[0].particleSpawn, InterpRows);
    InterpSetRow(spawn);
    spawn.Execute();
    ScriptRun update(plain.emitters[0].particleUpdate, InterpRows);
    update.Execute();
    for (usize row = 0; row < InterpRows; ++row) {
        const float spawned = spawn.OutFloat("Particles.R", 0, row);
        CHECK(FloatBits(spawn.OutFloat("Particles.S", 0, row)) == FloatBits(spawned));
        CHECK(FloatBits(update.OutFloat("Particles.S", 0, row)) == FloatBits(spawned));
        CHECK(spawned >= 0.0f && spawned < 1.0f);
    }
}

} // namespace rocks::plume_compiler_test
