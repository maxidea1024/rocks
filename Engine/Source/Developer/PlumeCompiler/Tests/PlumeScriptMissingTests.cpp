#include "PlumeSystemTestEnv.h"

#include <Base/InitializerList.h>
#include <PlumeCompiler/PlumeCompilerVersion.h>
#include <PlumeCompiler/PlumeMissingAttribute.h>

// PU4f1b 시험이다(Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.14-Pu4fTests.ko.md): 갱신 단계만
// 읽는 입자 속성(UE BuildMissingDefaults) — 단일 컴파일의 미루기(attributesMissing·기본값 byte),
// 기본값 규칙(저장 값·연결 저장 값·계산 값 Warning·처음 읽기·타입 다름), 입자 생성 커밋의
// missingDefaults, 합성 golden(속성으로 모으고 입자 생성이 기본값을 씀)과 Warning 전달, 컴파일러
// 버전.
namespace rocks::plume_compiler_test {

namespace {

constexpr usize MissingRows = 2;
constexpr float MissingMassDefault = 1.0f;
constexpr float MissingOtherDefault = 3.0f;
constexpr float MissingSpawnReadDefault = 4.0f;
constexpr float MissingSpawnMass = 2.0f;
constexpr float MissingGivenMass = 7.0f;
constexpr float MissingSpriteSize = 50.0f;
constexpr uint32 MissingVec2Components = 2;
// PU4f1b가 올린 컴파일러 판이다(합성 결과가 바뀜 — 캐시·쿠킹 키가 옛 결과를 쓰지 않는다).
constexpr uint32 MissingCompilerVersion = 3;
constexpr StringView MissingMass = "Particles.Mass";
constexpr StringView MissingMassDefaultPin = "Particles.Mass Default";

// map → get{name} → set{target} → output 그래프다(stored면 get 기본값 핀 저장 값).
struct MissingGraph {
    Guid map;
    Guid get;
    Guid set;
    Guid output;
};

MissingGraph MissingReadInto(ScriptDoc& doc, StringView name, StringView type, StringView target,
                             PlumeScriptRole role, StringView defaultPin = StringView(),
                             const Array<uint8>* stored = nullptr) noexcept {
    MissingGraph graph;
    graph.map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    graph.get = doc.MapGet({{name, type}});
    graph.set = doc.MapSet({{target, type}});
    graph.output = doc.Output(role);
    doc.Connect(graph.map, "Output", graph.get, "Source");
    doc.Connect(graph.map, "Output", graph.set, "Source");
    doc.Connect(graph.get, name, graph.set, target);
    doc.Connect(graph.set, "Dest", graph.output, "Source");
    if (stored != nullptr) {
        doc.SetValue(graph.get, defaultPin, *stored);
    }

    return graph;
}

bool MissingBytesAre(const Array<uint8>& actual, const Array<uint8>& expected) noexcept {
    if (actual.Size() != expected.Size()) {
        return false;
    }

    for (usize index = 0; index < actual.Size(); ++index) {
        if (actual[index] != expected[index]) {
            return false;
        }
    }

    return true;
}

// Plume 메시지 code의 첫 메시지다(없으면 null).
const PlumeCompileMessage* MissingMessage(Span<const PlumeCompileMessage> messages,
                                          PlumeCompileMessageCode code) noexcept {
    for (const PlumeCompileMessage& message : messages) {
        if (message.code == code) {
            return &message;
        }
    }

    return nullptr;
}

// 이름·타입·byte로 기본값 원소를 만든다.
PlumeMissingAttribute MissingEntry(ScriptEnv& env, StringView name, PlumeTypeId type,
                                   const Array<uint8>& bytes) noexcept {
    PlumeMissingAttribute missing(TestAllocator());
    missing.name = env.Intern(name);
    missing.type = type;
    Need(static_cast<bool>(missing.defaultValue.TryAppend(bytes.View())), "missing bytes failed");
    return missing;
}

// 입자 생성 실행 출력 열을 갱신 실행 입력 열로 옮긴다(갱신 layout의 float·int 변수마다).
void MissingCarry(ScriptRun& from, ScriptRun& to, const PlumeDataSetLayout& layout) noexcept {
    for (int32 index = 0; index < layout.VariableCount(); ++index) {
        const PlumeDataSetVariable variable = layout.Variable(index);
        for (usize row = 0; row < MissingRows; ++row) {
            for (uint32 component = 0; component < variable.floatCount; ++component) {
                to.SetFloat(variable.name, component, row,
                            from.OutFloat(variable.name, component, row));
            }

            for (uint32 component = 0; component < variable.int32Count; ++component) {
                to.SetInt(variable.name, component, row,
                          from.OutInt(variable.name, component, row));
            }
        }
    }
}

// 합성 시험 이미터다: 이미터 단계·입자 생성은 통과(spawnMass면 입자 생성이 Mass를 씀,
// spawnRead면 입자 생성이 Mass를 기본값 4로 읽어 Particles.Seen에 씀), 입자 갱신은 Mass(저장
// 기본값 1 — linked면 Engine.DeltaTime 연결)·SpriteSize(기본값 없음)·Custom(기본값 없음, 표에도
// 없음)을 읽어 Age·Probe·Copy에 쓴다. 갱신 get 노드 id다.
enum class MissingSpawn : uint8 {
    Pass,
    WritesMass,
    ReadsMass
};

Guid MissingEmitter(SystemEmitterDoc& emitter, MissingSpawn spawn, bool linked) noexcept {
    emitter.Pass(emitter.emitterSpawn);
    emitter.Pass(emitter.emitterUpdate);
    ScriptDoc& doc = emitter.doc;
    if (spawn == MissingSpawn::WritesMass) {
        emitter.WriteFloat(emitter.particleSpawn, MissingMass, MissingSpawnMass);
    } else if (spawn == MissingSpawn::ReadsMass) {
        const Guid read = doc.MapGet({{MissingMass, "float"}});
        doc.SetValue(read, MissingMassDefaultPin, FloatBytes({MissingSpawnReadDefault}));
        const Guid seen = doc.MapSet({{"Particles.Seen", "float"}});
        doc.Connect(emitter.map, "Output", read, "Source");
        doc.Connect(emitter.map, "Output", seen, "Source");
        doc.Connect(read, MissingMass, seen, "Particles.Seen");
        doc.Connect(seen, "Dest", emitter.particleSpawn, "Source");
    } else {
        emitter.Pass(emitter.particleSpawn);
    }

    const Guid get = doc.MapGet(
        {{MissingMass, "float"}, {"Particles.SpriteSize", "vec2"}, {"Particles.Custom", "float"}});
    if (linked) {
        const Guid engine = doc.MapGet({{"Engine.DeltaTime", "float"}});
        doc.Connect(emitter.map, "Output", engine, "Source");
        doc.Connect(engine, "Engine.DeltaTime", get, MissingMassDefaultPin);
    } else {
        doc.SetValue(get, MissingMassDefaultPin, FloatBytes({MissingMassDefault}));
    }

    const Guid set = doc.MapSet(
        {{"Particles.Age", "float"}, {"Particles.Probe", "vec2"}, {"Particles.Copy", "float"}});
    doc.Connect(emitter.map, "Output", get, "Source");
    doc.Connect(emitter.map, "Output", set, "Source");
    doc.Connect(get, MissingMass, set, "Particles.Age");
    doc.Connect(get, "Particles.SpriteSize", set, "Particles.Probe");
    doc.Connect(get, "Particles.Custom", set, "Particles.Copy");
    doc.Connect(set, "Dest", emitter.particleUpdate, "Source");
    return get;
}

} // namespace

TEST(PlumeCompiler_ScriptDefersMissingAttribute) {
    // 미루지 않으면 지금 규칙(AttributeNotWritten), 미루면 attributesMissing에 이름·타입·저장
    // 기본값 byte를 남기고 읽기는 그 기본값이다. 핀 기본값이 없으면 빈 byte이고 읽기는 표
    // 기본값(SpriteSize (50,50))이다. 생성 단계는 미루기 요청을 쓰지 않는다.
    ScriptEnv env;
    const Array<uint8> mass = FloatBytes({MissingMassDefault});
    {
        ScriptDoc doc(env);
        const MissingGraph graph =
            MissingReadInto(doc, MissingMass, "float", "Particles.Age",
                            PlumeScriptRole::ParticleUpdate, MissingMassDefaultPin, &mass);
        const PlumeCompiledScript compiled =
            doc.Compile(graph.output, PlumeScriptRole::ParticleUpdate);
        CHECK(CountMessages(compiled, PlumeCompileMessageCode::AttributeNotWritten) == 1);
        CHECK(!compiled.succeeded);
        CHECK(compiled.attributesMissing.IsEmpty());
    }

    {
        ScriptDoc doc(env);
        doc.deferMissingAttributes = true;
        const MissingGraph graph =
            MissingReadInto(doc, MissingMass, "float", "Particles.Age",
                            PlumeScriptRole::ParticleUpdate, MissingMassDefaultPin, &mass);
        const PlumeCompiledScript compiled =
            doc.Compile(graph.output, PlumeScriptRole::ParticleUpdate);
        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        REQUIRE(compiled.attributesMissing.Size() == 1);
        CHECK(compiled.attributesMissing[0].name == env.Intern(MissingMass));
        CHECK(compiled.attributesMissing[0].type == PlumeTypes::Float);
        CHECK(MissingBytesAre(compiled.attributesMissing[0].defaultValue, mass));
        CHECK(!compiled.particleLayout.FindVariable(MissingMass));
        ScriptRun run(compiled, MissingRows);
        run.Execute();
        CHECK(run.OutFloat("Particles.Age", 0, 0) == MissingMassDefault);
    }

    {
        ScriptDoc doc(env);
        doc.deferMissingAttributes = true;
        const MissingGraph graph =
            MissingReadInto(doc, "Particles.SpriteSize", "vec2", "Particles.Probe",
                            PlumeScriptRole::ParticleUpdate);
        const PlumeCompiledScript compiled =
            doc.Compile(graph.output, PlumeScriptRole::ParticleUpdate);
        REQUIRE(compiled.succeeded);
        REQUIRE(compiled.attributesMissing.Size() == 1);
        CHECK(compiled.attributesMissing[0].type == PlumeTypes::Vec2);
        CHECK(compiled.attributesMissing[0].defaultValue.IsEmpty());
        ScriptRun run(compiled, MissingRows);
        run.Execute();
        for (uint32 component = 0; component < MissingVec2Components; ++component) {
            CHECK(run.OutFloat("Particles.Probe", component, 0) == MissingSpriteSize);
        }
    }

    {
        ScriptDoc doc(env);
        doc.deferMissingAttributes = true;
        const MissingGraph graph =
            MissingReadInto(doc, MissingMass, "float", "Particles.Age",
                            PlumeScriptRole::ParticleSpawn, MissingMassDefaultPin, &mass);
        const PlumeCompiledScript compiled =
            doc.Compile(graph.output, PlumeScriptRole::ParticleSpawn);
        REQUIRE(compiled.succeeded);
        CHECK(compiled.attributesMissing.IsEmpty());
    }
}

TEST(PlumeCompiler_ScriptMissingDefaultRules) {
    // 연결로 온 저장 값은 그 byte(Warning 없음), 계산 값(외부 상수)은 AttributeDefaultNotConstant
    // Warning(자리 = 읽는 노드)과 빈 byte, 같은 이름 두 읽기는 처음 낮춘 읽기의 byte, 타입이 다른
    // 두 읽기는 TypeMismatch다.
    ScriptEnv env;
    {
        ScriptDoc doc(env);
        doc.deferMissingAttributes = true;
        const MissingGraph graph = MissingReadInto(doc, MissingMass, "float", "Particles.Age",
                                                   PlumeScriptRole::ParticleUpdate);
        const Guid local = doc.MapGet({{"Local.Value", "float"}});
        doc.SetValue(local, "Local.Value Default", FloatBytes({MissingOtherDefault}));
        doc.Connect(graph.map, "Output", local, "Source");
        doc.Connect(local, "Local.Value", graph.get, MissingMassDefaultPin);
        const PlumeCompiledScript compiled =
            doc.Compile(graph.output, PlumeScriptRole::ParticleUpdate);
        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        REQUIRE(compiled.attributesMissing.Size() == 1);
        CHECK(MissingBytesAre(compiled.attributesMissing[0].defaultValue,
                              FloatBytes({MissingOtherDefault})));
    }

    {
        ScriptDoc doc(env);
        doc.deferMissingAttributes = true;
        const MissingGraph graph = MissingReadInto(doc, MissingMass, "float", "Particles.Age",
                                                   PlumeScriptRole::ParticleUpdate);
        const Guid engine = doc.MapGet({{"Engine.DeltaTime", "float"}});
        doc.Connect(graph.map, "Output", engine, "Source");
        doc.Connect(engine, "Engine.DeltaTime", graph.get, MissingMassDefaultPin);
        const PlumeCompiledScript compiled =
            doc.Compile(graph.output, PlumeScriptRole::ParticleUpdate);
        REQUIRE(compiled.succeeded);
        CHECK(CountMessages(compiled, PlumeCompileMessageCode::AttributeDefaultNotConstant) == 1);
        const PlumeCompileMessage* warning = MissingMessage(
            compiled.messages.View(), PlumeCompileMessageCode::AttributeDefaultNotConstant);
        REQUIRE(warning != nullptr);
        CHECK(warning->severity == PlumeCompileSeverity::Warning);
        CHECK(warning->node == graph.get);
        CHECK(warning->subject.View() == MissingMass);
        REQUIRE(compiled.attributesMissing.Size() == 1);
        CHECK(compiled.attributesMissing[0].defaultValue.IsEmpty());
        ScriptRun run(compiled, MissingRows);
        run.Execute();
        CHECK(run.OutFloat("Particles.Age", 0, 0) == 0.0f);
    }

    // first → set1(Age) → second(같은 이름, 다른 기본값) → set2(Size): first가 먼저 낮춰진다
    // (second의 맵 입력이 set1이다).
    const auto twoReads = [&](StringView secondType) noexcept {
        ScriptDoc doc(env);
        doc.deferMissingAttributes = true;
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid first = doc.MapGet({{MissingMass, "float"}});
        doc.SetValue(first, MissingMassDefaultPin, FloatBytes({MissingMassDefault}));
        const Guid age = doc.MapSet({{"Particles.Age", "float"}});
        const Guid second = doc.MapGet({{MissingMass, secondType}});
        const Guid size = doc.MapSet({{"Particles.Size", secondType}});
        const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
        doc.Connect(map, "Output", first, "Source");
        doc.Connect(map, "Output", age, "Source");
        doc.Connect(first, MissingMass, age, "Particles.Age");
        doc.Connect(age, "Dest", second, "Source");
        doc.Connect(age, "Dest", size, "Source");
        doc.Connect(second, MissingMass, size, "Particles.Size");
        doc.Connect(size, "Dest", output, "Source");
        if (secondType == "float") {
            doc.SetValue(second, MissingMassDefaultPin, FloatBytes({MissingOtherDefault}));
        }

        return doc.Compile(output, PlumeScriptRole::ParticleUpdate);
    };

    {
        const PlumeCompiledScript compiled = twoReads("float");
        REQUIRE(compiled.succeeded);
        REQUIRE(compiled.attributesMissing.Size() == 1);
        CHECK(MissingBytesAre(compiled.attributesMissing[0].defaultValue,
                              FloatBytes({MissingMassDefault})));
    }

    {
        const PlumeCompiledScript compiled = twoReads("int");
        CHECK(!compiled.succeeded);
        CHECK(CountMessages(compiled, PlumeCompileMessageCode::TypeMismatch) >= 1);
    }
}

TEST(PlumeCompiler_ScriptSpawnCommitsMissingDefaults) {
    // 입자 생성 커밋: 쓰지 않은 속성은 missingDefaults의 byte, 떨어진 값 기록(앞선 읽기)이 먼저,
    // 빈 byte는 읽기 규칙 5 기본값(Mass 0·SpriteSize (50,50)), 타입 다름 TypeMismatch, 크기 다름
    // InvalidPinValue다.
    ScriptEnv env;
    const PlumeScriptAttribute attributes[] = {
        {env.Intern(MissingMass), PlumeTypes::Float},
        {env.Intern("Particles.SpriteSize"), PlumeTypes::Vec2}};
    const auto pass = [&](Span<const PlumeMissingAttribute> missing) noexcept {
        ScriptDoc doc(env);
        doc.missingDefaults = missing;
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid output = doc.Output(PlumeScriptRole::ParticleSpawn);
        doc.Connect(map, "Output", output, "Source");
        return doc.Compile(output, PlumeScriptRole::ParticleSpawn, attributes);
    };

    {
        const PlumeMissingAttribute given[] = {
            MissingEntry(env, MissingMass, PlumeTypes::Float, FloatBytes({MissingGivenMass})),
            MissingEntry(env, "Particles.SpriteSize", PlumeTypes::Vec2,
                         Array<uint8>(TestAllocator()))};
        const PlumeCompiledScript compiled = pass(given);
        REQUIRE(compiled.succeeded);
        ScriptRun run(compiled, MissingRows);
        run.Execute();
        CHECK(run.OutFloat(MissingMass, 0, 0) == MissingGivenMass);
        CHECK(run.OutFloat("Particles.SpriteSize", 1, 0) == MissingSpriteSize);
    }

    {
        const PlumeCompiledScript compiled = pass(Span<const PlumeMissingAttribute>());
        REQUIRE(compiled.succeeded);
        ScriptRun run(compiled, MissingRows);
        run.Execute();
        CHECK(run.OutFloat(MissingMass, 0, 0) == 0.0f);
    }

    {
        const PlumeMissingAttribute given[] = {
            MissingEntry(env, MissingMass, PlumeTypes::Float, FloatBytes({MissingGivenMass}))};
        ScriptDoc doc(env);
        doc.missingDefaults = given;
        const Array<uint8> stored = FloatBytes({MissingSpawnReadDefault});
        const MissingGraph graph =
            MissingReadInto(doc, MissingMass, "float", "Particles.Age",
                            PlumeScriptRole::ParticleSpawn, MissingMassDefaultPin, &stored);
        const PlumeScriptAttribute withAge[] = {{env.Intern(MissingMass), PlumeTypes::Float},
                                                {env.Intern("Particles.Age"), PlumeTypes::Float}};
        const PlumeCompiledScript compiled =
            doc.Compile(graph.output, PlumeScriptRole::ParticleSpawn, withAge);
        REQUIRE(compiled.succeeded);
        ScriptRun run(compiled, MissingRows);
        run.Execute();
        CHECK(run.OutFloat(MissingMass, 0, 0) == MissingSpawnReadDefault);
        CHECK(run.OutFloat("Particles.Age", 0, 0) == MissingSpawnReadDefault);
    }

    {
        const PlumeMissingAttribute given[] = {
            MissingEntry(env, MissingMass, PlumeTypes::Int, IntBytes({1}))};
        const PlumeCompiledScript compiled = pass(given);
        CHECK(!compiled.succeeded);
        CHECK(CountMessages(compiled, PlumeCompileMessageCode::TypeMismatch) == 1);
    }

    {
        const PlumeMissingAttribute given[] = {MissingEntry(
            env, MissingMass, PlumeTypes::Float, FloatBytes({MissingGivenMass, MissingGivenMass}))};
        const PlumeCompiledScript compiled = pass(given);
        CHECK(!compiled.succeeded);
        CHECK(CountMessages(compiled, PlumeCompileMessageCode::InvalidPinValue) == 1);
    }
}

TEST(PlumeCompiler_SystemGathersUpdateOnlyAttributes) {
    // 합성 golden: 갱신만 읽는 Mass(저장 기본값 1)·SpriteSize(표 (50,50))·Custom(0)이 속성이 되고
    // 입자 생성이 그 값을 쓰며 갱신이 데이터셋에서 읽는다(갱신 쓰기 Age·Probe·Copy도 같은 바퀴에
    // 모인다). 입자 생성이 Mass를 쓰면 생성 값, 입자 생성이 Mass를 읽으면(기본값 4) 떨어진 값
    // 기록이 먼저다.
    const auto run = [](MissingSpawn spawn, float expectedMass) noexcept {
        ScriptEnv env;
        SystemEmitterDoc emitter(env);
        MissingEmitter(emitter, spawn, false);
        SystemDoc system(env);
        PlumeSystemCompileEmitter emitters[] = {emitter.Entry(0, SystemEmitterA)};
        const PlumeCompiledSystem compiled = system.Compile(env, emitters);
        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        const PlumeCompiledEmitter& slot = compiled.emitters[0];
        for (const StringView name :
             {MissingMass, StringView("Particles.SpriteSize"), StringView("Particles.Custom")}) {
            CHECK(static_cast<bool>(slot.particleSpawn.particleLayout.FindVariable(name)));
            CHECK(static_cast<bool>(slot.particleUpdate.particleLayout.FindVariable(name)));
        }

        CHECK(slot.particleUpdate.attributesMissing.IsEmpty());
        ScriptRun particleSpawn(slot.particleSpawn, MissingRows);
        particleSpawn.Execute();
        ScriptRun particleUpdate(slot.particleUpdate, MissingRows);
        MissingCarry(particleSpawn, particleUpdate, slot.particleUpdate.particleLayout);
        particleUpdate.Execute();
        for (usize row = 0; row < MissingRows; ++row) {
            CHECK(particleSpawn.OutFloat(MissingMass, 0, row) == expectedMass);
            CHECK(particleUpdate.OutFloat("Particles.Age", 0, row) == expectedMass);
            for (uint32 component = 0; component < MissingVec2Components; ++component) {
                CHECK(particleUpdate.OutFloat("Particles.Probe", component, row) ==
                      MissingSpriteSize);
            }

            CHECK(particleUpdate.OutFloat("Particles.Copy", 0, row) == 0.0f);
        }
    };

    run(MissingSpawn::Pass, MissingMassDefault);
    run(MissingSpawn::WritesMass, MissingSpawnMass);
    run(MissingSpawn::ReadsMass, MissingSpawnReadDefault);
}

TEST(PlumeCompiler_SystemMissingDefaultWarning) {
    // 갱신만 읽는 Mass의 기본값 입력이 계산 값이면 합성 결과에 AttributeDefaultNotConstant
    // Warning이 한 번(이미터 id·갱신 단계·자리 = 읽는 노드) 있고 결과는 성공, 입자 생성은 표
    // 기본값(0)을 쓴다.
    ScriptEnv env;
    SystemEmitterDoc emitter(env);
    const Guid get = MissingEmitter(emitter, MissingSpawn::Pass, true);
    SystemDoc system(env);
    PlumeSystemCompileEmitter emitters[] = {emitter.Entry(0, SystemEmitterA)};
    const PlumeCompiledSystem compiled = system.Compile(env, emitters);
    REQUIRE(compiled.succeeded);
    CHECK(SystemOnly(compiled, PlumeCompileMessageCode::AttributeDefaultNotConstant, MissingMass));
    const PlumeCompileMessage* warning = MissingMessage(
        compiled.messages.View(), PlumeCompileMessageCode::AttributeDefaultNotConstant);
    REQUIRE(warning != nullptr);
    CHECK(warning->emitter == StageEmitterId(0));
    CHECK(warning->role == PlumeScriptRole::ParticleUpdate);
    CHECK(warning->node == get);
    ScriptRun particleSpawn(compiled.emitters[0].particleSpawn, MissingRows);
    particleSpawn.Execute();
    CHECK(particleSpawn.OutFloat(MissingMass, 0, 0) == 0.0f);
}

TEST(PlumeCompiler_CompilerVersionFollowsMissingDefaults) {
    // 합성 결과가 바뀌어 컴파일러 판을 올렸다(컴파일 키에 들어간다 — PlumeSystemCompileKeyTests).
    CHECK(PlumeCompilerVersion == MissingCompilerVersion);
}

} // namespace rocks::plume_compiler_test
