#include "PlumeScriptStageTestEnv.h"

#include <Base/InitializerList.h>
#include <PlumeCompiler/PlumeSystemCompiler.h>

// PU4e2a 시스템 합성 골격 시험이다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.11-Composition.ko.md PU4e2, 시험 목록 06.12.12절): 속성 모으기(생성만·갱신만 쓰는 속성이
// 두 스크립트 layout에 이름 순으로, UniqueID 늘·영속 ID면 ID), 인스턴스 속성 모으기, 입자 생성 →
// 갱신 실행, 비활성 이미터 자리, 이미터 검사 오류(Gpu·보간 생성·이름·겹침·문서 없음), 메시지 순서.
namespace rocks::plume_compiler_test {

namespace {

constexpr usize SystemRows = 3;
constexpr float SystemSpawnAge = 1.5f;
constexpr float SystemUpdateMass = 2.0f;
constexpr float SystemEmitterRate = 4.0f;
constexpr int32 SystemSpawnedBefore = 10;
constexpr StringView SystemEmitterA = "A";
constexpr StringView SystemEmitterB = "B";

// 이미터 그래프다: map 입력과 이미터 생성·갱신·입자 생성·갱신 출력 노드 넷.
struct SystemEmitterDoc {
    explicit SystemEmitterDoc(ScriptEnv& environment) noexcept : doc(environment) {
        map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        emitterSpawn = doc.Output(PlumeScriptRole::EmitterSpawn);
        emitterUpdate = doc.Output(PlumeScriptRole::EmitterUpdate);
        particleSpawn = doc.Output(PlumeScriptRole::ParticleSpawn);
        particleUpdate = doc.Output(PlumeScriptRole::ParticleUpdate);
    }

    // map → output이다(쓰기 없음).
    void Pass(Guid output) noexcept {
        doc.Connect(map, "Output", output, "Source");
    }

    // map → set{name} → output이다(값은 set 핀 저장 값). set 노드 id다.
    Guid WriteFloat(Guid output, StringView name, float value) noexcept {
        const Guid set = doc.MapSet({{name, "float"}});
        doc.SetValue(set, name, FloatBytes({value}));
        doc.Connect(map, "Output", set, "Source");
        doc.Connect(set, "Dest", output, "Source");
        return set;
    }

    // 정규 순서로 두고 slot 원소를 만든다(문서는 원소보다 오래 산다).
    PlumeSystemCompileEmitter Entry(uint64 index, StringView name) noexcept {
        doc.Canonicalize();
        PlumeSystemCompileEmitter emitter;
        emitter.id = StageEmitterId(index);
        emitter.name = name;
        emitter.document = &doc.document;
        emitter.emitterSpawnOutput = emitterSpawn;
        emitter.emitterUpdateOutput = emitterUpdate;
        emitter.particleSpawnOutput = particleSpawn;
        emitter.particleUpdateOutput = particleUpdate;
        return emitter;
    }

    ScriptDoc doc;
    Guid map;
    Guid emitterSpawn;
    Guid emitterUpdate;
    Guid particleSpawn;
    Guid particleUpdate;
};

// 시스템 그래프다: 생성·갱신 사슬이 이미터 A의 EmitterRef를 지난다.
struct SystemDoc {
    explicit SystemDoc(ScriptEnv& environment) noexcept : doc(environment) {
        spawn =
            StageSystem(doc, PlumeScriptRole::SystemSpawn,
                        {StageEmitterRef(doc, StageEmitterId(0), PlumeScriptRole::EmitterSpawn)});
        update =
            StageSystem(doc, PlumeScriptRole::SystemUpdate,
                        {StageEmitterRef(doc, StageEmitterId(0), PlumeScriptRole::EmitterUpdate)});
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

// layout 변수 이름이 names와 같은 순서로 같은가.
bool SystemLayoutIs(const PlumeDataSetLayout& layout,
                    std::initializer_list<StringView> names) noexcept {
    if (layout.VariableCount() != static_cast<int32>(names.size())) {
        return false;
    }

    int32 index = 0;
    for (const StringView name : names) {
        if (layout.Variable(index++).name != name) {
            return false;
        }
    }

    return true;
}

// 메시지 code의 수다.
usize SystemCount(const PlumeCompiledSystem& compiled, PlumeCompileMessageCode code) noexcept {
    usize count = 0;
    for (const PlumeCompileMessage& message : compiled.messages) {
        count += message.code == code ? 1 : 0;
    }

    return count;
}

// 메시지가 code·subject 하나뿐인가.
bool SystemOnly(const PlumeCompiledSystem& compiled, PlumeCompileMessageCode code,
                StringView subject) noexcept {
    return compiled.messages.Size() == 1 && compiled.messages[0].code == code &&
           compiled.messages[0].subject.View() == subject;
}

// A 이미터 그래프의 기본 사슬이다: 이미터 생성이 Emitter.Rate를 쓰고, 입자 생성이 Age, 입자
// 갱신이 Mass를 쓴다.
void SystemDefaultChains(SystemEmitterDoc& emitter) noexcept {
    emitter.WriteFloat(emitter.emitterSpawn, "Emitter.Rate", SystemEmitterRate);
    emitter.Pass(emitter.emitterUpdate);
    emitter.WriteFloat(emitter.particleSpawn, "Particles.Age", SystemSpawnAge);
    emitter.WriteFloat(emitter.particleUpdate, "Particles.Mass", SystemUpdateMass);
}

} // namespace

TEST(PlumeCompiler_SystemGathersAndRuns) {
    // 생성만 쓰는 Age·갱신만 쓰는 Mass가 두 스크립트 layout에 이름 순으로 같고, UniqueID와 영속 ID
    // ID가 더해진다. 입자 생성 → 갱신을 돌리면 Age는 통과, Mass는 갱신 값, UniqueID는
    // Engine.A.TotalSpawnedParticles + 행이다. 비활성 B는 자리만 있다.
    ScriptEnv env;
    SystemEmitterDoc emitterA(env);
    SystemDefaultChains(emitterA);
    SystemDoc system(env);
    PlumeSystemCompileEmitter emitters[] = {emitterA.Entry(0, SystemEmitterA),
                                            PlumeSystemCompileEmitter{}};
    emitters[0].persistentIds = true;
    emitters[1].id = StageEmitterId(1);
    emitters[1].name = SystemEmitterB;
    emitters[1].enabled = false;
    const PlumeCompiledSystem compiled = system.Compile(env, emitters);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    REQUIRE(compiled.emitters.Size() == 2);
    CHECK(static_cast<bool>(compiled.instanceLayout.FindVariable("A.Rate")));
    CHECK(compiled.systemSpawn.succeeded);
    CHECK(compiled.systemUpdate.succeeded);

    const PlumeCompiledEmitter& a = compiled.emitters[0];
    CHECK(a.id == StageEmitterId(0));
    CHECK(a.name.View() == SystemEmitterA);
    CHECK(a.persistentIds);
    const std::initializer_list<StringView> expected = {"Particles.Age", "Particles.ID",
                                                        "Particles.Mass", "Particles.UniqueID"};
    CHECK(SystemLayoutIs(a.particleLayout, expected));
    CHECK(SystemLayoutIs(a.particleSpawn.particleLayout, expected));
    CHECK(SystemLayoutIs(a.particleUpdate.particleLayout, expected));
    CHECK(a.particleLayout.RequiresPersistentIds());

    const PlumeCompiledEmitter& b = compiled.emitters[1];
    CHECK(!b.enabled);
    CHECK(b.name.View() == SystemEmitterB);
    CHECK(!b.particleSpawn.succeeded);
    CHECK(!b.particleUpdate.succeeded);
    CHECK(b.particleLayout.VariableCount() == 0);

    ScriptRun spawn(a.particleSpawn, SystemRows);
    spawn.SetUniform("Engine.A.TotalSpawnedParticles", 0, static_cast<uint32>(SystemSpawnedBefore));
    spawn.Execute();
    ScriptRun update(a.particleUpdate, SystemRows);
    for (usize row = 0; row < SystemRows; ++row) {
        update.SetFloat("Particles.Age", 0, row, spawn.OutFloat("Particles.Age", 0, row));
        update.SetInt("Particles.UniqueID", 0, row, spawn.OutInt("Particles.UniqueID", 0, row));
        for (const uint32 component : {0u, 1u}) {
            update.SetInt("Particles.ID", component, row,
                          spawn.OutInt("Particles.ID", component, row));
        }
    }

    update.Execute();
    for (usize row = 0; row < SystemRows; ++row) {
        CHECK(update.OutFloat("Particles.Age", 0, row) == SystemSpawnAge);
        CHECK(update.OutFloat("Particles.Mass", 0, row) == SystemUpdateMass);
        CHECK(update.OutInt("Particles.UniqueID", 0, row) ==
              SystemSpawnedBefore + static_cast<int32>(row));
        CHECK(update.OutInt("Particles.ID", 0, row) ==
              static_cast<int32>(ScriptRunIdCapacity - 1 - row));
    }
}

TEST(PlumeCompiler_SystemGatherWithoutPersistentIds) {
    // 영속 ID가 꺼지면 Particles.ID는 없고, 아무도 쓰지 않아도 UniqueID는 있다. 갱신이 읽는
    // Previous 수식 속성도 모으기 결과대로 들어간다.
    ScriptEnv env;
    SystemEmitterDoc emitterA(env);
    emitterA.WriteFloat(emitterA.emitterSpawn, "Emitter.Rate", SystemEmitterRate);
    emitterA.Pass(emitterA.emitterUpdate);
    emitterA.WriteFloat(emitterA.particleSpawn, "Particles.Age", SystemSpawnAge);
    const Guid get = emitterA.doc.MapGet({{"Particles.Previous.Age", "float"}});
    const Guid set = emitterA.doc.MapSet({{"Particles.Mass", "float"}});
    emitterA.doc.Connect(emitterA.map, "Output", get, "Source");
    emitterA.doc.Connect(emitterA.map, "Output", set, "Source");
    emitterA.doc.Connect(get, "Particles.Previous.Age", set, "Particles.Mass");
    emitterA.doc.Connect(set, "Dest", emitterA.particleUpdate, "Source");
    SystemDoc system(env);
    const PlumeSystemCompileEmitter emitters[] = {emitterA.Entry(0, SystemEmitterA)};
    const PlumeCompiledSystem compiled = system.Compile(env, emitters);
    REQUIRE(compiled.succeeded);
    const PlumeCompiledEmitter& a = compiled.emitters[0];
    CHECK(!a.persistentIds);
    CHECK(!static_cast<bool>(a.particleLayout.FindVariable("Particles.ID")));
    CHECK(static_cast<bool>(a.particleLayout.FindVariable("Particles.UniqueID")));
    CHECK(static_cast<bool>(a.particleLayout.FindVariable("Particles.Previous.Age")));
    // 갱신의 Mass 쓰기는 생성이 쓰는 Age(Previous.Age 원본)를 알아야 모인다(되풀이 모으기).
    CHECK(SystemLayoutIs(a.particleLayout, {"Particles.Age", "Particles.Mass",
                                            "Particles.Previous.Age", "Particles.UniqueID"}));
    CHECK(a.particleSpawn.particleLayout.VariableCount() == a.particleLayout.VariableCount());
    CHECK(a.particleUpdate.particleLayout.VariableCount() == a.particleLayout.VariableCount());
}

TEST(PlumeCompiler_SystemEmitterChecks) {
    // 활성 이미터의 Gpu·보간 생성·문서 없음, 이름 꼴·겹침은 컴파일 전에 한 번씩 알리고 아무
    // 스크립트도 컴파일하지 않는다. 비활성 이미터는 대상·보간을 보지 않는다. RunUpdateScript는
    // 받는다.
    ScriptEnv env;
    SystemEmitterDoc emitterA(env);
    SystemDefaultChains(emitterA);
    SystemDoc system(env);
    const PlumeSystemCompileEmitter base = emitterA.Entry(0, SystemEmitterA);
    {
        PlumeSystemCompileEmitter emitters[] = {base, base};
        emitters[0].simTarget = PlumeSimTarget::Gpu;
        emitters[1].id = StageEmitterId(1);
        emitters[1].name = SystemEmitterB;
        emitters[1].enabled = false;
        emitters[1].simTarget = PlumeSimTarget::Gpu;
        emitters[1].interpolatedSpawn = PlumeInterpolatedSpawnMode::Interpolation;
        const PlumeCompiledSystem compiled = system.Compile(env, emitters);
        CHECK(!compiled.succeeded);
        CHECK(SystemOnly(compiled, PlumeCompileMessageCode::UnsupportedTarget, SystemEmitterA));
        CHECK(compiled.systemSpawn.messages.IsEmpty());
        CHECK(!compiled.systemSpawn.succeeded);
        CHECK(compiled.emitters.Size() == 2);
    }

    {
        PlumeSystemCompileEmitter emitters[] = {base};
        emitters[0].interpolatedSpawn = PlumeInterpolatedSpawnMode::Interpolation;
        const PlumeCompiledSystem compiled = system.Compile(env, emitters);
        CHECK(
            SystemOnly(compiled, PlumeCompileMessageCode::UnsupportedFeature, "InterpolatedSpawn"));
    }

    {
        PlumeSystemCompileEmitter emitters[] = {base};
        emitters[0].interpolatedSpawn = PlumeInterpolatedSpawnMode::RunUpdateScript;
        const PlumeCompiledSystem compiled = system.Compile(env, emitters);
        CHECK(compiled.succeeded);
    }

    {
        PlumeSystemCompileEmitter emitters[] = {base};
        emitters[0].name = "1A";
        const PlumeCompiledSystem compiled = system.Compile(env, emitters);
        CHECK(SystemOnly(compiled, PlumeCompileMessageCode::InvalidEmitterName, "1A"));
    }

    {
        PlumeSystemCompileEmitter emitters[] = {base, base};
        emitters[1].id = StageEmitterId(1);
        emitters[1].name = "a";
        emitters[1].enabled = false;
        const PlumeCompiledSystem compiled = system.Compile(env, emitters);
        CHECK(SystemOnly(compiled, PlumeCompileMessageCode::DuplicateEmitter, "a"));
    }

    PlumeSystemCompileEmitter emitters[] = {base};
    emitters[0].document = nullptr;
    const PlumeCompiledSystem compiled = system.Compile(env, emitters);
    CHECK(SystemOnly(compiled, PlumeCompileMessageCode::OutputNodeMissing, SystemEmitterA));
}

TEST(PlumeCompiler_SystemMessageOrder) {
    // 시스템 생성의 Error와 입자 갱신의 Error가 단계 순서로 모이고 succeeded는 거짓이다. 다른
    // 단계는 그대로 컴파일한다.
    ScriptEnv env;
    SystemEmitterDoc emitterA(env);
    emitterA.WriteFloat(emitterA.emitterSpawn, "Emitter.Rate", SystemEmitterRate);
    emitterA.Pass(emitterA.emitterUpdate);
    emitterA.WriteFloat(emitterA.particleSpawn, "Particles.Age", SystemSpawnAge);
    const Guid particleSet =
        emitterA.WriteFloat(emitterA.particleUpdate, "Engine.DeltaTime", SystemUpdateMass);

    ScriptDoc systemDoc(env);
    const Guid map = systemDoc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid systemSet = systemDoc.MapSet({{"Engine.DeltaTime", "float"}});
    const Guid spawnOut = systemDoc.Output(PlumeScriptRole::SystemSpawn);
    systemDoc.Connect(map, "Output", systemSet, "Source");
    StageChain(systemDoc, systemSet, "Dest",
               {StageEmitterRef(systemDoc, StageEmitterId(0), PlumeScriptRole::EmitterSpawn)},
               spawnOut);
    const Guid updateOut = StageSystem(
        systemDoc, PlumeScriptRole::SystemUpdate,
        {StageEmitterRef(systemDoc, StageEmitterId(0), PlumeScriptRole::EmitterUpdate)});
    systemDoc.Canonicalize();
    const PlumeSystemCompileEmitter emitters[] = {emitterA.Entry(0, SystemEmitterA)};
    PlumeSystemCompileRequest request{systemDoc.document, env.registry};
    request.spawnOutput = spawnOut;
    request.updateOutput = updateOut;
    request.emitters = emitters;
    auto result = CompilePlumeSystem(request);
    REQUIRE(static_cast<bool>(result));
    const PlumeCompiledSystem& compiled = result.Value();
    CHECK(!compiled.succeeded);
    REQUIRE(compiled.messages.Size() == 2);
    CHECK(SystemCount(compiled, PlumeCompileMessageCode::ExternalConstantWrite) == 2);
    CHECK(compiled.messages[0].node == systemSet);
    CHECK(compiled.messages[1].node == particleSet);
    CHECK(!compiled.systemSpawn.succeeded);
    CHECK(compiled.systemUpdate.succeeded);
    CHECK(compiled.emitters[0].particleSpawn.succeeded);
    CHECK(!compiled.emitters[0].particleUpdate.succeeded);
}

} // namespace rocks::plume_compiler_test
