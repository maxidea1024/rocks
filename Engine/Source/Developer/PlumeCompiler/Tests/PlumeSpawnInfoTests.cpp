#include <PlumeTestFixtures/PlumeScriptCallTestEnv.h>
#include <PlumeTestFixtures/PlumeSystemBindTestEnv.h>
#include <PlumeTestFixtures/PlumeSystemTestEnv.h>

#include <Base/InitializerList.h>
#include <Plume/PlumeCompiledFormat.h>
#include <Plume/PlumeEngineTypes.h>
#include <Plume/PlumeTypeRegistry.h>
#include <PlumeCompiler/PlumeCompiledSystemWriter.h>
#include <TestSupport/Test.h>

// PU4f5a 생성 정보 시험이다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.23-EmitterSpawnModules.ko.md): spawnInfos 결합 규칙(이미터 이름 앞부분·layout 차례)과
// 결과 읽기의 같은 규칙, clearEachFrame 구조체의 갱신 입력 읽기 0(시스템 여러 프레임·입자 갱신·
// Initial·Previous — UE NiagaraClearEachFrame, 생성 단계는 그대로).
namespace rocks::plume_compiler_test {

namespace {

constexpr usize SpawnInstanceRows = 1;
constexpr usize SpawnInstanceRow = 0;
constexpr usize SpawnParticleRows = 3;
constexpr StringView SpawnEmitterLong = "AB";
constexpr int32 SpawnWrittenCount = 7;
constexpr float SpawnWrittenStart = 0.5f;
constexpr float SpawnWrittenInterval = 0.125f;
constexpr int32 SpawnWrittenGroup = 3;
constexpr int32 SpawnWrittenId = 5;
constexpr int32 SpawnCarriedCount = 11;
constexpr float SpawnCarriedFloat = 2.5f;
// PlumeSpawnInfo 성분 자리(종류별 차례): int Count·SpawnGroup, float InterpStartDt·IntervalDt.
constexpr uint32 SpawnCountComponent = 0;
constexpr uint32 SpawnGroupComponent = 1;
constexpr uint32 SpawnStartComponent = 0;
constexpr uint32 SpawnIntervalComponent = 1;

// PlumeSpawnInfo 값 byte다(member 차례 — Count int, InterpStartDt float, IntervalDt float,
// SpawnGroup int).
Array<uint8> SpawnInfoBytes(int32 count, float start, float interval, int32 group) noexcept {
    Array<uint8> bytes = IntBytes({count});
    const Array<uint8> floats = FloatBytes({start, interval});
    const Array<uint8> groups = IntBytes({group});
    Need(static_cast<bool>(bytes.TryAppend(floats.View())) &&
             static_cast<bool>(bytes.TryAppend(groups.View())),
         "bytes failed");
    return bytes;
}

// run의 name 출력이 PlumeSpawnInfo 값(count, start, interval, group)인가.
bool SpawnInfoIs(VmRun& run, StringView name, usize row, int32 count, float start, float interval,
                 int32 group) noexcept {
    return run.OutInt(name, SpawnCountComponent, row) == count &&
           run.OutFloat(name, SpawnStartComponent, row) == start &&
           run.OutFloat(name, SpawnIntervalComponent, row) == interval &&
           run.OutInt(name, SpawnGroupComponent, row) == group;
}

// run의 name 입력 열을 0이 아닌 값으로 채운다(읽기가 입력을 쓰면 드러난다).
void SpawnInfoFill(VmRun& run, StringView name, usize rows) noexcept {
    for (usize row = 0; row < rows; ++row) {
        run.SetInt(name, SpawnCountComponent, row, SpawnCarriedCount);
        run.SetFloat(name, SpawnStartComponent, row, SpawnCarriedFloat);
        run.SetFloat(name, SpawnIntervalComponent, row, SpawnCarriedFloat);
        run.SetInt(name, SpawnGroupComponent, row, SpawnCarriedCount);
    }
}

// map → set{names(SpawnInfo, 값 없음)} → output이다.
void SpawnWriteInfos(SystemEmitterDoc& emitter, Guid output,
                     std::initializer_list<ScriptPin> pins) noexcept {
    Guid node;
    StringView pin;
    emitter.Front(output, node, pin);
    const Guid set = emitter.doc.MapSet(pins);
    emitter.doc.Connect(node, pin, set, "Source");
    emitter.doc.Connect(set, "Dest", output, "Source");
}

// 이미터 A·B(slot 0·1)의 EmitterRef를 지나는 시스템 그래프다(SystemDoc은 A만 지난다).
struct SpawnBothSystem {
    explicit SpawnBothSystem(ScriptEnv& environment) noexcept : doc(environment) {
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid state = doc.MapSet({{"System.ExecutionState", PlumeExecutionStateTypeName}});
        doc.SetValue(state, "System.ExecutionState", IntBytes({0}));
        doc.Connect(map, "Output", state, "Source");
        spawn = doc.Output(PlumeScriptRole::SystemSpawn);
        StageChain(doc, state, "Dest",
                   {StageEmitterRef(doc, StageEmitterId(0), PlumeScriptRole::EmitterSpawn),
                    StageEmitterRef(doc, StageEmitterId(1), PlumeScriptRole::EmitterSpawn)},
                   spawn);
        update =
            StageSystem(doc, PlumeScriptRole::SystemUpdate,
                        {StageEmitterRef(doc, StageEmitterId(0), PlumeScriptRole::EmitterUpdate),
                         StageEmitterRef(doc, StageEmitterId(1), PlumeScriptRole::EmitterUpdate)});
    }

    PlumeCompiledSystem Compile(ScriptEnv& env,
                                Span<const PlumeSystemCompileEmitter> emitters) noexcept {
        doc.Canonicalize();
        PlumeSystemCompileRequest request{doc.document, env.registry};
        request.spawnOutput = spawn;
        request.updateOutput = update;
        request.emitters = emitters;
        auto compiled = CompilePlumeSystem(request);
        Need(static_cast<bool>(compiled), "CompilePlumeSystem failed");
        return Move(compiled.Value());
    }

    ScriptDoc doc;
    Guid spawn;
    Guid update;
};

// spawnInfos가 names 변수 번호와 같은 순서로 같은가.
bool SpawnInfosAre(const Array<int32>& spawnInfos, const PlumeDataSetLayout& layout,
                   std::initializer_list<StringView> names) noexcept {
    if (spawnInfos.Size() != names.size()) {
        return false;
    }

    usize index = 0;
    for (const StringView name : names) {
        auto variable = layout.FindVariable(name);
        if (!variable || spawnInfos[index++] != variable.Value()) {
            return false;
        }
    }

    return true;
}

} // namespace

TEST(PlumeCompiler_SpawnInfoBinding) {
    // 이미터 A 갱신이 Emitter.Info·Emitter.Other(생성 정보)와 Emitter.Rate(float)를, 이미터 AB
    // 갱신이 Emitter.Info를 쓴다. A의 spawnInfos는 A.Info·A.Other(layout 차례)이고 AB.Info(이름
    // 앞부분만 같은 다른 이미터)와 A.Rate(다른 타입)는 들지 않는다. 쓴 결과를 읽으면 같은 목록이다
    // (읽기가 같은 규칙으로 다시 만들어 비교한다).
    ScriptEnv env;
    SystemEmitterDoc emitterA(env);
    emitterA.Pass(emitterA.emitterSpawn);
    SpawnWriteInfos(emitterA, emitterA.emitterUpdate,
                    {{"Emitter.Info", PlumeSpawnInfoTypeName},
                     {"Emitter.Rate", "float"},
                     {"Emitter.Other", PlumeSpawnInfoTypeName}});
    emitterA.Pass(emitterA.particleSpawn);
    emitterA.Pass(emitterA.particleUpdate);
    SystemEmitterDoc emitterB(env);
    emitterB.Pass(emitterB.emitterSpawn);
    SpawnWriteInfos(emitterB, emitterB.emitterUpdate, {{"Emitter.Info", PlumeSpawnInfoTypeName}});
    emitterB.Pass(emitterB.particleSpawn);
    emitterB.Pass(emitterB.particleUpdate);
    SpawnBothSystem system(env);
    PlumeSystemCompileEmitter emitters[] = {emitterA.Entry(0, SystemEmitterA),
                                            emitterB.Entry(1, SpawnEmitterLong)};
    const PlumeCompiledSystem compiled = system.Compile(env, emitters);
    REQUIRE(compiled.succeeded);
    const PlumeDataSetLayout& layout = compiled.instanceLayout;
    auto info = layout.FindVariable("A.Info");
    auto other = layout.FindVariable("A.Other");
    REQUIRE(static_cast<bool>(info) && static_cast<bool>(other));
    const bool infoFirst = info.Value() < other.Value();
    CHECK(SpawnInfosAre(compiled.emitters[0].spawnInfos, layout,
                        {infoFirst ? StringView("A.Info") : StringView("A.Other"),
                         infoFirst ? StringView("A.Other") : StringView("A.Info")}));
    CHECK(SpawnInfosAre(compiled.emitters[1].spawnInfos, layout, {"AB.Info"}));

    Array<uint8> bytes(TestAllocator());
    REQUIRE(static_cast<bool>(WritePlumeCompiledSystemData(compiled, bytes)));
    PlumeCompiledSystemData data;
    REQUIRE(static_cast<bool>(ReadPlumeCompiledSystemData(bytes.View(), data)));
    REQUIRE(data.emitters.Size() == 2);
    CHECK(data.emitters[0].spawnInfos.Size() == 2);
    CHECK(data.emitters[0].spawnInfos[0] == compiled.emitters[0].spawnInfos[0]);
    CHECK(data.emitters[0].spawnInfos[1] == compiled.emitters[0].spawnInfos[1]);
    CHECK(data.emitters[1].spawnInfos.Size() == 1);
    CHECK(data.emitters[1].spawnInfos[0] == compiled.emitters[1].spawnInfos[0]);
}

TEST(PlumeCompiler_ClearEachFrameSystemFrames) {
    // 이미터 갱신이 Emitter.Info(생성 정보 — clearEachFrame)와 Emitter.Kept(PlumeEmitterId —
    // 마커 없음)를 읽어 probe에 옮긴 뒤 둘에 상수를 쓴다. 두 프레임 모두 Info probe는 0이다(앞
    // 프레임에 쓴 값이 입력으로 오지 않는다). Kept probe는 첫 프레임 0(시스템 생성의 미룬 기본값),
    // 둘째 프레임은 앞 프레임에 쓴 값이다. 열 값은 프레임마다 쓴 값이다.
    ScriptEnv env;
    SystemEmitterDoc emitterA(env);
    emitterA.Pass(emitterA.emitterSpawn);
    ScriptDoc& doc = emitterA.doc;
    const Guid get = doc.MapGet(
        {{"Emitter.Info", PlumeSpawnInfoTypeName}, {"Emitter.Kept", PlumeEmitterIdTypeName}});
    const Guid probe = doc.MapSet({{"Emitter.InfoProbe", PlumeSpawnInfoTypeName},
                                   {"Emitter.KeptProbe", PlumeEmitterIdTypeName}});
    const Guid write = doc.MapSet(
        {{"Emitter.Info", PlumeSpawnInfoTypeName}, {"Emitter.Kept", PlumeEmitterIdTypeName}});
    doc.Connect(emitterA.map, "Output", get, "Source");
    doc.Connect(emitterA.map, "Output", probe, "Source");
    doc.Connect(get, "Emitter.Info", probe, "Emitter.InfoProbe");
    doc.Connect(get, "Emitter.Kept", probe, "Emitter.KeptProbe");
    doc.Connect(probe, "Dest", write, "Source");
    doc.SetValue(write, "Emitter.Info",
                 SpawnInfoBytes(SpawnWrittenCount, SpawnWrittenStart, SpawnWrittenInterval,
                                SpawnWrittenGroup));
    doc.SetValue(write, "Emitter.Kept", IntBytes({SpawnWrittenId}));
    doc.Connect(write, "Dest", emitterA.emitterUpdate, "Source");
    emitterA.Pass(emitterA.particleSpawn);
    emitterA.Pass(emitterA.particleUpdate);
    SystemDoc system(env);
    PlumeSystemCompileEmitter emitters[] = {emitterA.Entry(0, SystemEmitterA)};
    const PlumeCompiledSystem compiled = system.Compile(env, emitters);
    REQUIRE(compiled.succeeded);
    CHECK(SpawnInfosAre(compiled.emitters[0].spawnInfos, compiled.instanceLayout,
                        {"A.Info", "A.InfoProbe"}) ||
          SpawnInfosAre(compiled.emitters[0].spawnInfos, compiled.instanceLayout,
                        {"A.InfoProbe", "A.Info"}));

    const PlumeDataSetLayout& layout = compiled.systemUpdate.particleLayout;
    ScriptRun systemSpawn(compiled.systemSpawn, SpawnInstanceRows);
    systemSpawn.Execute();
    ScriptRun first(compiled.systemUpdate, SpawnInstanceRows);
    VmRunCarry(systemSpawn, first, layout, SpawnInstanceRows);
    first.Execute();
    ScriptRun second(compiled.systemUpdate, SpawnInstanceRows);
    VmRunCarry(first, second, layout, SpawnInstanceRows);
    second.Execute();

    CHECK(SpawnInfoIs(first, "A.InfoProbe", SpawnInstanceRow, 0, 0.0f, 0.0f, 0));
    CHECK(SpawnInfoIs(second, "A.InfoProbe", SpawnInstanceRow, 0, 0.0f, 0.0f, 0));
    CHECK(first.OutInt("A.KeptProbe", 0, SpawnInstanceRow) == 0);
    CHECK(second.OutInt("A.KeptProbe", 0, SpawnInstanceRow) == SpawnWrittenId);
    for (VmRun* run : {static_cast<VmRun*>(&first), static_cast<VmRun*>(&second)}) {
        CHECK(SpawnInfoIs(*run, "A.Info", SpawnInstanceRow, SpawnWrittenCount, SpawnWrittenStart,
                          SpawnWrittenInterval, SpawnWrittenGroup));
        CHECK(run->OutInt("A.Kept", 0, SpawnInstanceRow) == SpawnWrittenId);
    }
}

TEST(PlumeCompiler_ClearEachFrameParticleUpdate) {
    // 입자 갱신의 생성 정보 속성 읽기(Particles.Info·Initial·Previous)는 입력 열 값과 관계없이
    // 0이다. 쓰지 않은 Particles.Info 커밋도 0이다(지나 보내는 값이 지워진 입력). 마커 없는
    // PlumeEmitterId 속성은 입력을 그대로 읽는다(비교 대상).
    ScriptEnv env;
    ScriptDoc doc(env);
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid get = doc.MapGet({{"Particles.Info", PlumeSpawnInfoTypeName},
                                 {"Particles.Initial.Info", PlumeSpawnInfoTypeName},
                                 {"Particles.Previous.Info", PlumeSpawnInfoTypeName},
                                 {"Particles.Kept", PlumeEmitterIdTypeName}});
    const Guid set = doc.MapSet({{"Particles.Probe", PlumeSpawnInfoTypeName},
                                 {"Particles.InitialProbe", PlumeSpawnInfoTypeName},
                                 {"Particles.PreviousProbe", PlumeSpawnInfoTypeName},
                                 {"Particles.KeptProbe", PlumeEmitterIdTypeName}});
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(map, "Output", get, "Source");
    doc.Connect(map, "Output", set, "Source");
    doc.Connect(get, "Particles.Info", set, "Particles.Probe");
    doc.Connect(get, "Particles.Initial.Info", set, "Particles.InitialProbe");
    doc.Connect(get, "Particles.Previous.Info", set, "Particles.PreviousProbe");
    doc.Connect(get, "Particles.Kept", set, "Particles.KeptProbe");
    doc.Connect(set, "Dest", output, "Source");
    // 갱신 Initial은 생성이 쓴 자기 열을 읽으므로 속성으로 받는다(6.12.9절).
    const PlumeTypeId spawnInfo = PlumeTypeRegistry::Find(PlumeSpawnInfoTypeName).Value();
    const PlumeScriptAttribute attributes[] = {
        {env.Intern("Particles.Info"), spawnInfo},
        {env.Intern("Particles.Initial.Info"), spawnInfo},
        {env.Intern("Particles.Kept"), PlumeTypeRegistry::Find(PlumeEmitterIdTypeName).Value()}};
    const PlumeCompiledScript compiled =
        doc.Compile(output, PlumeScriptRole::ParticleUpdate, attributes);
    REQUIRE(compiled.succeeded);
    REQUIRE(static_cast<bool>(compiled.particleLayout.FindVariable("Particles.Previous.Info")));
    ScriptRun run(compiled, SpawnParticleRows);
    SpawnInfoFill(run, "Particles.Info", SpawnParticleRows);
    SpawnInfoFill(run, "Particles.Initial.Info", SpawnParticleRows);
    for (usize row = 0; row < SpawnParticleRows; ++row) {
        run.SetInt("Particles.Kept", 0, row, SpawnWrittenId + static_cast<int32>(row));
    }

    run.Execute();
    for (usize row = 0; row < SpawnParticleRows; ++row) {
        CHECK(SpawnInfoIs(run, "Particles.Probe", row, 0, 0.0f, 0.0f, 0));
        CHECK(SpawnInfoIs(run, "Particles.InitialProbe", row, 0, 0.0f, 0.0f, 0));
        CHECK(SpawnInfoIs(run, "Particles.PreviousProbe", row, 0, 0.0f, 0.0f, 0));
        CHECK(SpawnInfoIs(run, "Particles.Info", row, 0, 0.0f, 0.0f, 0));
        CHECK(run.OutInt("Particles.KeptProbe", 0, row) ==
              SpawnWrittenId + static_cast<int32>(row));
    }
}

TEST(PlumeCompiler_ClearEachFrameParticleSpawn) {
    // 생성 단계는 입력을 읽지 않으므로 clearEachFrame이 바꾸지 않는다: 쓰기 전 Particles.Info
    // 읽기는 생성 기본값 규칙대로 MapGet 핀 기본값(0이 아닌 값)이다(UE 생성 단계도 지우지 않음).
    ScriptEnv env;
    ScriptDoc doc(env);
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid get = doc.MapGet({{"Particles.Info", PlumeSpawnInfoTypeName}});
    const Guid set = doc.MapSet({{"Particles.Probe", PlumeSpawnInfoTypeName}});
    const Guid output = doc.Output(PlumeScriptRole::ParticleSpawn);
    doc.Connect(map, "Output", get, "Source");
    doc.Connect(map, "Output", set, "Source");
    doc.Connect(get, "Particles.Info", set, "Particles.Probe");
    doc.Connect(set, "Dest", output, "Source");
    doc.SetValue(get, "Particles.Info Default",
                 SpawnInfoBytes(SpawnWrittenCount, SpawnWrittenStart, SpawnWrittenInterval,
                                SpawnWrittenGroup));
    const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::ParticleSpawn);
    REQUIRE(compiled.succeeded);
    ScriptRun run(compiled, SpawnParticleRows);
    run.Execute();
    for (usize row = 0; row < SpawnParticleRows; ++row) {
        CHECK(SpawnInfoIs(run, "Particles.Probe", row, SpawnWrittenCount, SpawnWrittenStart,
                          SpawnWrittenInterval, SpawnWrittenGroup));
    }
}

} // namespace rocks::plume_compiler_test
