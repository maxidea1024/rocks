#include "../Private/PlumeInterpolatedSpawnLink.h"

#include <PlumeTestFixtures/PlumeCollectionTestTable.h>
#include <PlumeTestFixtures/PlumeSystemTestEnv.h>

#include <Base/InitializerList.h>
#include <Core/Text/StringBuilder.h>
#include <Plume/PlumeEngineTypes.h>
#include <Plume/PlumePreviousUniform.h>
#include <PlumeCompiler/PlumeIrText.h>
#include <TestSupport/Test.h>

#include <stdio.h>

// PU5d1 보간 생성 link 둘째 묶음이다(Docs/Design/Plume/08-Simulation/08.18-Pu5dSpawnDetails.ko.md
// 8.18.3절, 시험 목록 8.18.6절): 갱신 부분의 Particles.Previous.X·Particles.Initial.X = 생성 끝
// 값, clearEachFrame(SpawnInfo) 갱신 읽기, 근원 종류별 이전 값(User·Unbound), None 문맥
// Interpolation.* 읽기, 영속 ID(생성 부분 AcquireId → 갱신 부분 UpdateId, 두 부분의 죽음), link
// 입력 결함, link IR 글 golden.
namespace rocks::plume_compiler_test {

namespace {

constexpr usize LkRows = 3;
constexpr float LkDeltaTime = 0.5f;
constexpr float LkInverseDeltaTime = 2.0f;
constexpr float LkInterval = 0.125f;
constexpr float LkStartDt = 0.0625f;
constexpr float LkTimeNow = 10.0f;
constexpr float LkTimeBefore = 6.0f;
constexpr int32 LkSpawnGroup = 7;
// 생성이 죽이는 행과 갱신 부분이 죽이는 행(Particles.Tag = 생성 ExecIndex)이다.
constexpr int32 LkSpawnKilledRow = 1;
constexpr int32 LkUpdateKilledTag = 0;
// 생성이 쓰는 SpawnInfo 값과 종류별 성분 자리(int Count·SpawnGroup, float InterpStartDt·
// IntervalDt)다.
constexpr int32 LkInfoCount = 7;
constexpr float LkInfoStart = 0.5f;
constexpr float LkInfoInterval = 0.125f;
constexpr int32 LkInfoGroup = 3;
constexpr uint32 LkInfoCountComponent = 0;
constexpr uint32 LkInfoGroupComponent = 1;
constexpr uint32 LkInfoStartComponent = 0;
constexpr uint32 LkInfoIntervalComponent = 1;

// map → get{from} → set{to}를 front 뒤에 잇는다. set 노드다.
Guid LkCopy(SystemEmitterDoc& emitter, Guid front, StringView frontPin, StringView from,
            StringView to, StringView type) noexcept {
    const Guid get = emitter.doc.MapGet({{from, type}});
    const Guid set = emitter.doc.MapSet({{to, type}});
    emitter.doc.Connect(emitter.map, "Output", get, "Source");
    emitter.doc.Connect(front, frontPin, set, "Source");
    emitter.doc.Connect(get, from, set, to);
    return set;
}

void LkEmitterChains(SystemEmitterDoc& emitter) noexcept {
    emitter.WriteFloat(emitter.emitterSpawn, "Emitter.Rate", SystemEmitterRate);
    emitter.Pass(emitter.emitterUpdate);
}

// 행 값 uniform을 채운다.
void LkSetRow(ScriptRun& run) noexcept {
    run.SetUniform("Engine.DeltaTime", 0, FloatBits(LkDeltaTime));
    run.SetUniform("Engine.InverseDeltaTime", 0, FloatBits(LkInverseDeltaTime));
    run.SetUniform("Emitter.SpawnInterval", 0, FloatBits(LkInterval));
    run.SetUniform("Emitter.InterpSpawnStartDt", 0, FloatBits(LkStartDt));
    run.SetUniform("Emitter.SpawnGroup", 0, static_cast<uint32>(LkSpawnGroup));
}

// VM lerp(a, b, t) = b × t + a × (1 − t)다(곱과 더하기는 따로).
float LkLerp(float before, float now, float t) noexcept {
    const float rest = 1.0f - t;
    const float right = now * t;
    const float left = before * rest;
    return right + left;
}

// Interpolation 행 row의 보간 계수다(생성 시각 = StartDt + Interval × row).
float LkInterp(usize row) noexcept {
    const float offset = LkInterval * static_cast<float>(row);
    const float spawnTime = LkStartDt + offset;
    return spawnTime * LkInverseDeltaTime;
}

const PlumeCompiledUniform* LkUniform(const PlumeCompiledScript& script, StringView name) noexcept {
    for (const PlumeCompiledUniform& uniform : script.uniforms) {
        if (uniform.name.View() == name) {
            return &uniform;
        }
    }

    return nullptr;
}

const PlumeUniformSource* LkSource(const PlumeCompiledScript& script, StringView name) noexcept {
    for (usize index = 0; index < script.uniforms.Size(); ++index) {
        if (script.uniforms[index].name.View() == name) {
            return &script.uniformSources[index];
        }
    }

    return nullptr;
}

// 컴파일 선택이다.
struct LkOptions {
    PlumeInterpolatedSpawnMode mode = PlumeInterpolatedSpawnMode::Interpolation;
    bool persistentIds = false;
    Span<const PlumeUserParameterDecl> users;
    const PlumeCollectionResolver* collections = nullptr;
};

PlumeCompiledSystem LkCompile(ScriptEnv& env, SystemEmitterDoc& emitter,
                              const LkOptions& options) noexcept {
    SystemDoc system(env);
    system.userParameters = options.users;
    system.collections = options.collections;
    PlumeSystemCompileEmitter emitters[] = {emitter.Entry(0, SystemEmitterA)};
    emitters[0].interpolatedSpawn = options.mode;
    emitters[0].persistentIds = options.persistentIds;
    return system.Compile(env, emitters);
}

// 일반 수치 핀 A·B를 int로 둔 비교 연산 A != B(B는 저장 값 right)다.
Guid LkNotEqual(ScriptDoc& doc, int32 right) noexcept {
    PlumeOpNodeProperties properties(doc.env.allocator);
    properties.op = doc.env.Intern("Numeric::CmpNEQ");
    Need(properties.pinTypes.TryPushBack(doc.env.Pin({"A", "int"})).IsOk() &&
             properties.pinTypes.TryPushBack(doc.env.Pin({"B", "int"})).IsOk(),
         "link test compare pins failed");
    const Guid op = doc.Add(PlumeNodeKind::Op, properties);
    doc.SetValue(op, "B", IntBytes({right}));
    return op;
}

// 생성: Particles.Tag = ExecIndex, DataInstance.Alive = ExecIndex != LkSpawnKilledRow. 갱신:
// DataInstance.Alive = Alive ∧ Tag != LkUpdateKilledTag(생성 마스크를 지킨다).
void LkKillingChains(SystemEmitterDoc& emitter) noexcept {
    LkEmitterChains(emitter);
    ScriptDoc& doc = emitter.doc;
    const Guid index = doc.MapGet({{"Engine.ExecIndex", "int"}});
    doc.Connect(emitter.map, "Output", index, "Source");
    const Guid spawnCompare = LkNotEqual(doc, LkSpawnKilledRow);
    doc.Connect(index, "Engine.ExecIndex", spawnCompare, "A");
    const Guid spawnSet = doc.MapSet({{"Particles.Tag", "int"}, {"DataInstance.Alive", "bool"}});
    doc.Connect(emitter.map, "Output", spawnSet, "Source");
    doc.Connect(index, "Engine.ExecIndex", spawnSet, "Particles.Tag");
    doc.Connect(spawnCompare, "Result", spawnSet, "DataInstance.Alive");
    doc.Connect(spawnSet, "Dest", emitter.particleSpawn, "Source");

    const Guid read = doc.MapGet({{"Particles.Tag", "int"}, {"DataInstance.Alive", "bool"}});
    doc.Connect(emitter.map, "Output", read, "Source");
    const Guid updateCompare = LkNotEqual(doc, LkUpdateKilledTag);
    doc.Connect(read, "Particles.Tag", updateCompare, "A");
    PlumeOpNodeProperties both(doc.env.allocator);
    both.op = doc.env.Intern("Boolean::LogicAnd");
    const Guid alive = doc.Add(PlumeNodeKind::Op, both);
    doc.Connect(read, "DataInstance.Alive", alive, "A");
    doc.Connect(updateCompare, "Result", alive, "B");
    const Guid updateSet = doc.MapSet({{"DataInstance.Alive", "bool"}});
    doc.Connect(emitter.map, "Output", updateSet, "Source");
    doc.Connect(alive, "Result", updateSet, "DataInstance.Alive");
    doc.Connect(updateSet, "Dest", emitter.particleUpdate, "Source");
}

// link 입력 하나를 컴파일한다: 생성은 Particles.Mass = 2, 갱신은 Particles.Mass를 Particles.Age에
// 옮긴다. 속성은 attributes다.
PlumeCompiledScript LkLinkInput(ScriptEnv& env, PlumeSpawnLink link, PlumeScriptRole role,
                                Span<const PlumeScriptAttribute> attributes) noexcept {
    ScriptDoc doc(env);
    doc.spawnLink = link;
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid output = doc.Output(role);
    if (role == PlumeScriptRole::ParticleSpawn) {
        const Guid set = doc.MapSet({{"Particles.Mass", "float"}});
        doc.SetValue(set, "Particles.Mass", FloatBytes({2.0f}));
        doc.Connect(map, "Output", set, "Source");
        doc.Connect(set, "Dest", output, "Source");
    } else {
        const Guid get = doc.MapGet({{"Particles.Mass", "float"}});
        const Guid set = doc.MapSet({{"Particles.Age", "float"}});
        doc.Connect(map, "Output", get, "Source");
        doc.Connect(map, "Output", set, "Source");
        doc.Connect(get, "Particles.Mass", set, "Particles.Age");
        doc.Connect(set, "Dest", output, "Source");
    }

    PlumeCompiledScript compiled = doc.Compile(output, role, attributes);
    // 시스템 결합 대신 근원을 모두 Unbound로 둔다(link는 근원 수 = uniform 수를 요구한다 — 이
    // 그래프의 uniform은 link 자리뿐이다).
    for (usize index = compiled.uniformSources.Size(); index < compiled.uniforms.Size(); ++index) {
        const PlumeUniformSource unbound{PlumeUniformSourceKind::Unbound, -1, -1, false};
        Need(compiled.uniformSources.TryPushBack(unbound).IsOk(), "link test source failed");
    }

    return compiled;
}

// link IR 글 golden이다(LkLinkInput 둘 — 생성 Mass = 2, 갱신 Age = Mass — 최적화 끔).
constexpr StringView LkInterpolationGolden = "dataset 0 in f0 i0 h0 out f2 i0 h0\n"
                                             "uniform 0 float\n"
                                             "uniform 1 float\n"
                                             "uniform 2 float\n"
                                             "uniform 3 float\n"
                                             "uniform 4 int\n"
                                             "%0 = float uniform 0\n"
                                             "%1 = float uniform 1\n"
                                             "%2 = float uniform 2\n"
                                             "%3 = float uniform 3\n"
                                             "%4 = int uniform 4\n"
                                             "%5 = float const 1\n"
                                             "%6 = int execindex\n"
                                             "%7 = float i2f %6\n"
                                             "%8 = float mul %2 %7\n"
                                             "%9 = float add %3 %8\n"
                                             "%10 = float sub %0 %9\n"
                                             "%11 = float div %5 %9\n"
                                             "%12 = float div %5 %10\n"
                                             "%13 = float mul %9 %1\n"
                                             "%14 = bool const true\n"
                                             "%15 = float const 2\n"
                                             "%16 = float const 0\n"
                                             "acquireindex 0 %14\n"
                                             "output 0 float 0 %15\n"
                                             "output 0 float 1 %15\n";
constexpr StringView LkRunUpdateGolden = "dataset 0 in f0 i0 h0 out f2 i0 h0\n"
                                         "uniform 0 float\n"
                                         "uniform 1 float\n"
                                         "uniform 2 float\n"
                                         "uniform 3 float\n"
                                         "uniform 4 int\n"
                                         "%0 = float uniform 0\n"
                                         "%1 = float uniform 1\n"
                                         "%2 = float uniform 2\n"
                                         "%3 = float uniform 3\n"
                                         "%4 = int uniform 4\n"
                                         "%5 = float const 1\n"
                                         "%6 = int const 0\n"
                                         "%7 = float sub %0 %3\n"
                                         "%8 = float sub %0 %7\n"
                                         "%9 = float div %5 %7\n"
                                         "%10 = float div %5 %8\n"
                                         "%11 = float mul %7 %1\n"
                                         "%12 = bool const true\n"
                                         "%13 = float const 2\n"
                                         "%14 = float const 0\n"
                                         "acquireindex 0 %12\n"
                                         "output 0 float 0 %13\n"
                                         "output 0 float 1 %13\n";

} // namespace

TEST(PlumeCompiler_InterpolatedSpawnPreviousInitial) {
    // 갱신 부분의 Particles.Previous.Mass·Particles.Initial.Mass는 생성 끝 Mass(행마다 보간한
    // Engine.Time)다. 갱신 부분이 Mass를 다시 써도 Previous는 생성 끝 값이다.
    ScriptEnv env;
    SystemEmitterDoc emitter(env);
    LkEmitterChains(emitter);
    const Guid spawn =
        LkCopy(emitter, emitter.map, "Output", "Engine.Time", "Particles.Mass", "float");
    emitter.doc.Connect(spawn, "Dest", emitter.particleSpawn, "Source");
    Guid front =
        LkCopy(emitter, emitter.map, "Output", "Particles.Previous.Mass", "Particles.Age", "float");
    front = LkCopy(emitter, front, "Dest", "Particles.Initial.Mass", "Particles.Lifetime", "float");
    front = LkCopy(emitter, front, "Dest", "Engine.DeltaTime", "Particles.Mass", "float");
    emitter.doc.Connect(front, "Dest", emitter.particleUpdate, "Source");
    const PlumeCompiledSystem compiled = LkCompile(env, emitter, LkOptions{});
    REQUIRE(compiled.succeeded);
    ScriptRun run(compiled.emitters[0].particleSpawn, LkRows);
    LkSetRow(run);
    run.SetUniform("Engine.Time", 0, FloatBits(LkTimeNow));
    run.SetUniform("PREV_Engine.Time", 0, FloatBits(LkTimeBefore));
    run.Execute();
    for (usize row = 0; row < LkRows; ++row) {
        const float spawned = LkLerp(LkTimeBefore, LkTimeNow, LkInterp(row));
        CHECK(FloatBits(run.OutFloat("Particles.Age", 0, row)) == FloatBits(spawned));
        CHECK(FloatBits(run.OutFloat("Particles.Lifetime", 0, row)) == FloatBits(spawned));
        CHECK(FloatBits(run.OutFloat("Particles.Previous.Mass", 0, row)) == FloatBits(spawned));
        CHECK(FloatBits(run.OutFloat("Particles.Initial.Mass", 0, row)) == FloatBits(spawned));
    }
}

TEST(PlumeCompiler_InterpolatedSpawnClearEachFrame) {
    // clearEachFrame 구조체(SpawnInfo)의 갱신 부분 읽기는 생성 끝 값이다(Update 문맥은 입력 열을
    // 읽고 link가 생성 출력 값으로 바꾼다 — 독립 갱신의 0과 다르다, 08.18.2절).
    ScriptEnv env;
    SystemEmitterDoc emitter(env);
    LkEmitterChains(emitter);
    const Guid write = emitter.doc.MapSet({{"Particles.Info", PlumeSpawnInfoTypeName}});
    Array<uint8> bytes = IntBytes({LkInfoCount});
    Need(bytes.TryAppend(FloatBytes({LkInfoStart, LkInfoInterval}).View()).IsOk() &&
             bytes.TryAppend(IntBytes({LkInfoGroup}).View()).IsOk(),
         "link test spawn info bytes failed");
    emitter.doc.SetValue(write, "Particles.Info", bytes);
    emitter.doc.Connect(emitter.map, "Output", write, "Source");
    emitter.doc.Connect(write, "Dest", emitter.particleSpawn, "Source");
    const Guid probe = LkCopy(emitter, emitter.map, "Output", "Particles.Info", "Particles.Probe",
                              PlumeSpawnInfoTypeName);
    emitter.doc.Connect(probe, "Dest", emitter.particleUpdate, "Source");
    const PlumeCompiledSystem compiled = LkCompile(env, emitter, LkOptions{});
    REQUIRE(compiled.succeeded);
    ScriptRun run(compiled.emitters[0].particleSpawn, LkRows);
    LkSetRow(run);
    run.Execute();
    for (usize row = 0; row < LkRows; ++row) {
        CHECK(run.OutInt("Particles.Probe", LkInfoCountComponent, row) == LkInfoCount);
        CHECK(run.OutInt("Particles.Probe", LkInfoGroupComponent, row) == LkInfoGroup);
        CHECK(FloatBits(run.OutFloat("Particles.Probe", LkInfoStartComponent, row)) ==
              FloatBits(LkInfoStart));
        CHECK(FloatBits(run.OutFloat("Particles.Probe", LkInfoIntervalComponent, row)) ==
              FloatBits(LkInfoInterval));
    }
}

TEST(PlumeCompiler_InterpolatedSpawnSourceKinds) {
    // 근원 종류별 이전 값: 선언한 User 값(User.Speed)은 PREV_ 짝(근원 User + previous)이 있고,
    // 선언하지 않은 User 값(Unbound)은 없다.
    ScriptEnv env;
    SystemEmitterDoc emitter(env);
    LkEmitterChains(emitter);
    Guid front = LkCopy(emitter, emitter.map, "Output", "User.Speed", "Particles.Speed", "float");
    front = LkCopy(emitter, front, "Dest", "User.Missing", "Particles.Mass", "float");
    emitter.doc.Connect(front, "Dest", emitter.particleSpawn, "Source");
    emitter.Pass(emitter.particleUpdate);
    const PlumeUserParameterDecl users[] = {{env.Intern("User.Speed"), PlumeTypes::Float}};
    LkOptions options;
    options.users = Span<const PlumeUserParameterDecl>(users);
    const PlumeCompiledSystem compiled = LkCompile(env, emitter, options);
    REQUIRE(compiled.succeeded);
    const PlumeCompiledScript& script = compiled.emitters[0].particleSpawn;
    const PlumeUniformSource* speed = LkSource(script, "User.Speed");
    const PlumeUniformSource* before = LkSource(script, "PREV_User.Speed");
    REQUIRE(speed != nullptr);
    REQUIRE(before != nullptr);
    CHECK(speed->kind == PlumeUniformSourceKind::User && !speed->previous);
    CHECK(before->kind == PlumeUniformSourceKind::User && before->index == speed->index &&
          before->previous);
    const PlumeUniformSource* missing = LkSource(script, "User.Missing");
    REQUIRE(missing != nullptr);
    CHECK(missing->kind == PlumeUniformSourceKind::Unbound);
    CHECK(LkUniform(script, "PREV_User.Missing") == nullptr);
}

TEST(PlumeCompiler_InterpolatedSpawnCollectionPrevious) {
    // 컬렉션 uniform도 보간 생성의 이전 값 대상이다(PUD532, UE ShouldInterpolateParameter):
    // NPC.Wind.Speed의 PREV_ 짝은 같은 Collection 근원 번호에 previous다.
    ScriptEnv env;
    SystemEmitterDoc emitter(env);
    LkEmitterChains(emitter);
    const Guid front =
        LkCopy(emitter, emitter.map, "Output", "NPC.Wind.Speed", "Particles.Speed", "float");
    emitter.doc.Connect(front, "Dest", emitter.particleSpawn, "Source");
    emitter.Pass(emitter.particleUpdate);
    const PlumeUserParameterDecl wind[] = {{env.Intern("NPC.Wind.Speed"), PlumeTypes::Float}};
    CollectionTestTable table;
    table.Add("wind", CollectionTestAsset(1), env.Intern("Wind"), wind);
    LkOptions options;
    options.collections = &table;
    const PlumeCompiledSystem compiled = LkCompile(env, emitter, options);
    REQUIRE(compiled.succeeded);
    const PlumeCompiledScript& script = compiled.emitters[0].particleSpawn;
    const PlumeUniformSource* speed = LkSource(script, "NPC.Wind.Speed");
    const PlumeUniformSource* before = LkSource(script, "PREV_NPC.Wind.Speed");
    REQUIRE(speed != nullptr);
    REQUIRE(before != nullptr);
    CHECK(speed->kind == PlumeUniformSourceKind::Collection && !speed->previous);
    CHECK(before->kind == PlumeUniformSourceKind::Collection && before->index == speed->index &&
          before->previous);
}

TEST(PlumeCompiler_InterpolatedSpawnNoneContextReads) {
    // 보간이 아닌 생성의 Interpolation.* 읽기는 기본값 0이다(자리 값은 Spawn 문맥에서만).
    ScriptEnv env;
    SystemEmitterDoc emitter(env);
    LkEmitterChains(emitter);
    Guid front = LkCopy(emitter, emitter.map, "Output", "Interpolation.SpawnInterp",
                        "Particles.Interp", "float");
    front =
        LkCopy(emitter, front, "Dest", "Interpolation.InterpSpawn_Index", "Particles.Index", "int");
    emitter.doc.Connect(front, "Dest", emitter.particleSpawn, "Source");
    emitter.Pass(emitter.particleUpdate);
    LkOptions options;
    options.mode = PlumeInterpolatedSpawnMode::NoInterpolation;
    const PlumeCompiledSystem compiled = LkCompile(env, emitter, options);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.emitters[0].particleSpawn.role == PlumeScriptRole::ParticleSpawn);
    ScriptRun run(compiled.emitters[0].particleSpawn, LkRows);
    run.Execute();
    for (usize row = 0; row < LkRows; ++row) {
        CHECK(FloatBits(run.OutFloat("Particles.Interp", 0, row)) == FloatBits(0.0f));
        CHECK(run.OutInt("Particles.Index", 0, row) == 0);
    }
}

TEST(PlumeCompiler_InterpolatedSpawnPersistentIds) {
    // 영속 ID: 생성 부분 AcquireId가 행마다 ID를 받고(행 r → Capacity − 1 − r), 생성 부분 죽음
    // (행 1)·갱신 부분 죽음(Tag 0)의 ID는 같은 실행의 갱신 부분 UpdateId가 free 목록에 돌려준다.
    // 남은 행(행 2)만 idToIndex에 있다.
    ScriptEnv env;
    SystemEmitterDoc emitter(env);
    LkKillingChains(emitter);
    LkOptions options;
    options.persistentIds = true;
    const PlumeCompiledSystem compiled = LkCompile(env, emitter, options);
    REQUIRE(compiled.succeeded);
    ScriptRun run(compiled.emitters[0].particleSpawn, LkRows);
    LkSetRow(run);
    const PlumeVmExecutionReport report = run.Execute();
    REQUIRE(report.outputCount[0] == 1);
    const int32 capacity = static_cast<int32>(ScriptRunIdCapacity);
    const int32 survivor = capacity - 1 - 2;
    CHECK(run.OutInt("Particles.Tag", 0, 0) == 2);
    CHECK(run.OutInt("Particles.ID", 0, 0) == survivor);
    CHECK(run.OutInt("Particles.ID", 1, 0) == run.ids.acquireTag);
    CHECK(run.ids.spawnedCount == static_cast<int32>(LkRows));
    CHECK(run.ids.freeCount == capacity - 1);
    CHECK(run.idToIndex[static_cast<usize>(survivor)] == 0);
    CHECK(run.idToIndex[static_cast<usize>(capacity - 1)] == -1);
    CHECK(run.idToIndex[static_cast<usize>(capacity - 2)] == -1);
    // 돌려준 두 ID가 free 목록 끝(다음 AcquireId가 먼저 꺼내는 자리)에 있다.
    const int32 top = run.freeIds[static_cast<usize>(capacity - 2)];
    const int32 next = run.freeIds[static_cast<usize>(capacity - 3)];
    CHECK((top == capacity - 1 && next == capacity - 2) ||
          (top == capacity - 2 && next == capacity - 1));
}

TEST(PlumeCompiler_InterpolatedSpawnLinkDefects) {
    // link 입력 결함: 갱신이 생성에 없는 열을 읽으면(속성 목록이 다름)·생성 자리에 입력 열을 읽는
    // 스크립트가 오면·모드가 NoInterpolation이면 InvalidArgument이고 생성은 바뀌지 않는다. 맞는
    // 짝은 link되어 역할이 ParticleSpawnInterpolated다.
    ScriptEnv env;
    const PlumeScriptAttribute both[] = {{env.Intern("Particles.Mass"), PlumeTypes::Float},
                                         {env.Intern("Particles.Age"), PlumeTypes::Float}};
    const PlumeScriptAttribute massOnly[] = {{env.Intern("Particles.Mass"), PlumeTypes::Float}};
    using plume_compiler_detail::PlumeLinkInterpolatedSpawn;
    const PlumeInterpolatedSpawnMode mode = PlumeInterpolatedSpawnMode::Interpolation;
    const PlumeCompiledScript update =
        LkLinkInput(env, PlumeSpawnLink::Update, PlumeScriptRole::ParticleUpdate, both);
    REQUIRE(update.succeeded);
    {
        PlumeCompiledScript spawn =
            LkLinkInput(env, PlumeSpawnLink::Spawn, PlumeScriptRole::ParticleSpawn, massOnly);
        REQUIRE(spawn.succeeded);
        const usize bytes = spawn.vm.bytecode.Size();
        auto linked = PlumeLinkInterpolatedSpawn(spawn, update, mode, 0, false, env.names);
        CHECK(!linked && linked.Error() == ErrorCode::InvalidArgument);
        CHECK(spawn.role == PlumeScriptRole::ParticleSpawn);
        CHECK(spawn.vm.bytecode.Size() == bytes);
    }

    {
        PlumeCompiledScript wrong =
            LkLinkInput(env, PlumeSpawnLink::Update, PlumeScriptRole::ParticleUpdate, both);
        REQUIRE(wrong.succeeded);
        auto linked = PlumeLinkInterpolatedSpawn(wrong, update, mode, 0, false, env.names);
        CHECK(!linked && linked.Error() == ErrorCode::InvalidArgument);
    }

    PlumeCompiledScript spawn =
        LkLinkInput(env, PlumeSpawnLink::Spawn, PlumeScriptRole::ParticleSpawn, both);
    REQUIRE(spawn.succeeded);
    {
        auto linked = PlumeLinkInterpolatedSpawn(
            spawn, update, PlumeInterpolatedSpawnMode::NoInterpolation, 0, false, env.names);
        CHECK(!linked && linked.Error() == ErrorCode::InvalidArgument);
        CHECK(spawn.role == PlumeScriptRole::ParticleSpawn);
    }

    REQUIRE(
        static_cast<bool>(PlumeLinkInterpolatedSpawn(spawn, update, mode, 0, false, env.names)));
    CHECK(spawn.role == PlumeScriptRole::ParticleSpawnInterpolated);
    CHECK(spawn.linkSlots.IsEmpty());
}

TEST(PlumeCompiler_InterpolatedSpawnLinkIrText) {
    // link IR 글 golden(두 모드, 최적화 끔): 행 값 → 생성 부분 → 갱신 부분(Input은 생성 출력 값,
    // DeltaTime은 남은 시간) → 압축·쓰기 차례다.
    ScriptEnv env;
    const PlumeScriptAttribute both[] = {{env.Intern("Particles.Mass"), PlumeTypes::Float},
                                         {env.Intern("Particles.Age"), PlumeTypes::Float}};
    const PlumeCompiledScript update =
        LkLinkInput(env, PlumeSpawnLink::Update, PlumeScriptRole::ParticleUpdate, both);
    REQUIRE(update.succeeded);
    const struct {
        PlumeInterpolatedSpawnMode mode;
        StringView golden;
    } cases[] = {{PlumeInterpolatedSpawnMode::Interpolation, LkInterpolationGolden},
                 {PlumeInterpolatedSpawnMode::RunUpdateScript, LkRunUpdateGolden}};
    for (const auto& item : cases) {
        PlumeCompiledScript spawn =
            LkLinkInput(env, PlumeSpawnLink::Spawn, PlumeScriptRole::ParticleSpawn, both);
        REQUIRE(spawn.succeeded);
        REQUIRE(static_cast<bool>(plume_compiler_detail::PlumeLinkInterpolatedSpawn(
            spawn, update, item.mode, 0, false, env.names)));
        StringBuilder<> text(TestAllocator());
        REQUIRE(static_cast<bool>(WritePlumeIrText(spawn.ir, text)));
        const bool same = text.View() == item.golden;
        if (!same) {
            fprintf(stderr, "link IR text (mode %d):\n%.*s\n", static_cast<int32>(item.mode),
                    static_cast<int32>(text.View().ByteCount()), text.View().Data());
        }

        CHECK(same);
    }
}

} // namespace rocks::plume_compiler_test
