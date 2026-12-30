#include <PlumeTestFixtures/PlumeSystemTestEnv.h>

#include <Base/InitializerList.h>
#include <Core/Math/Float16.h>
#include <TestSupport/Test.h>

// PU4e2b2 속성 압축
// 시험이다(Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.11-Composition.ko.md PU4e2 압축, 시험
// 목록 06.12.12절): float 계열 저장 타입(float→half, vec2·vec3→halfVec2·3, vec4·color·quat→
// halfVec4), 예외 이름(부분 이름)·Previous 원 이름·위치·정수는 그대로, Initial은 압축, 값은 half로
// 반올림, 끄면 그대로, 스크립트 요청 저장 타입 검사.
namespace rocks::plume_compiler_test {

namespace {

// half로 정확히 나타낼 수 없는 값이다(반올림 확인).
constexpr float CompressValue = 1.1f;

// 생성: 여러 타입 속성을 쓴다. 갱신: Mass ← Previous.Lifetime, Mass2 ← Initial.Lifetime.
void CompressChains(SystemEmitterDoc& emitter) noexcept {
    emitter.Pass(emitter.emitterSpawn);
    emitter.Pass(emitter.emitterUpdate);
    ScriptDoc& doc = emitter.doc;
    const Guid spawnSet = doc.MapSet({{"Particles.Size", "float"},
                                      {"Particles.Velocity", "vec3"},
                                      {"Particles.Color", "color"},
                                      {"Particles.SpriteSize", "vec2"},
                                      {"Particles.Rot", "quat"},
                                      {"Particles.Dir", "vec4"},
                                      {"Particles.Lifetime", "float"},
                                      {"Particles.Lifetime.Scaled", "float"},
                                      {"Particles.LifetimeX", "float"},
                                      {"Particles.Count", "int"},
                                      {"Particles.Position", "position"}});
    doc.Connect(emitter.map, "Output", spawnSet, "Source");
    doc.Connect(spawnSet, "Dest", emitter.particleSpawn, "Source");

    const Guid get = doc.MapGet(
        {{"Particles.Previous.Lifetime", "float"}, {"Particles.Initial.Lifetime", "float"}});
    const Guid set = doc.MapSet({{"Particles.Mass", "float"}, {"Particles.Mass2", "float"}});
    doc.Connect(emitter.map, "Output", get, "Source");
    doc.Connect(emitter.map, "Output", set, "Source");
    doc.Connect(get, "Particles.Previous.Lifetime", set, "Particles.Mass");
    doc.Connect(get, "Particles.Initial.Lifetime", set, "Particles.Mass2");
    doc.Connect(set, "Dest", emitter.particleUpdate, "Source");
}

// layout 변수 name의 저장 타입이다.
PlumeTypeId CompressType(const PlumeDataSetLayout& layout, StringView name) noexcept {
    auto index = layout.FindVariable(name);
    Need(static_cast<bool>(index), "compress test attribute is missing");
    return layout.Variable(index.Value()).type;
}

} // namespace

TEST(PlumeCompiler_SystemCompressStorageTypes) {
    // 압축하면 float 계열은 half 계열 저장 타입이 되고, 예외 이름(Lifetime과 그 아래
    // Lifetime.Scaled)· Previous.Lifetime(원 이름 Lifetime)·UniqueID·정수·위치는 그대로다. 이름이
    // 예외로 시작하기만 하는 LifetimeX와 Initial.Lifetime(원 이름을 보지 않음)은 압축한다. 세
    // layout이 같고, 끄면 모두 float 계열이다.
    ScriptEnv env;
    SystemEmitterDoc emitterA(env);
    CompressChains(emitterA);
    SystemDoc system(env);
    PlumeSystemCompileEmitter emitters[] = {emitterA.Entry(0, SystemEmitterA)};

    const PlumeCompiledSystem plain = system.Compile(env, emitters);
    REQUIRE(plain.succeeded);
    const PlumeDataSetLayout& plainLayout = plain.emitters[0].particleLayout;
    CHECK(plainLayout.HalfComponentCount() == 0);
    CHECK(CompressType(plainLayout, "Particles.Size") == PlumeTypes::Float);
    CHECK(CompressType(plainLayout, "Particles.Color") == PlumeTypes::Color);

    system.compress = true;
    const PlumeCompiledSystem compressed = system.Compile(env, emitters);
    REQUIRE(compressed.succeeded);
    CHECK(compressed.messages.IsEmpty());
    const PlumeCompiledEmitter& a = compressed.emitters[0];
    for (const PlumeDataSetLayout* layout :
         {&a.particleLayout, &a.particleSpawn.particleLayout, &a.particleUpdate.particleLayout}) {
        CHECK(CompressType(*layout, "Particles.Size") == PlumeTypes::Half);
        CHECK(CompressType(*layout, "Particles.Velocity") == PlumeTypes::HalfVec3);
        CHECK(CompressType(*layout, "Particles.Color") == PlumeTypes::HalfVec4);
        CHECK(CompressType(*layout, "Particles.SpriteSize") == PlumeTypes::HalfVec2);
        CHECK(CompressType(*layout, "Particles.Rot") == PlumeTypes::HalfVec4);
        CHECK(CompressType(*layout, "Particles.Dir") == PlumeTypes::HalfVec4);
        CHECK(CompressType(*layout, "Particles.Lifetime") == PlumeTypes::Float);
        CHECK(CompressType(*layout, "Particles.Lifetime.Scaled") == PlumeTypes::Float);
        CHECK(CompressType(*layout, "Particles.LifetimeX") == PlumeTypes::Half);
        CHECK(CompressType(*layout, "Particles.Previous.Lifetime") == PlumeTypes::Float);
        CHECK(CompressType(*layout, "Particles.Initial.Lifetime") == PlumeTypes::Half);
        CHECK(CompressType(*layout, "Particles.Mass") == PlumeTypes::Half);
        CHECK(CompressType(*layout, "Particles.Mass2") == PlumeTypes::Half);
        CHECK(CompressType(*layout, "Particles.Count") == PlumeTypes::Int);
        CHECK(CompressType(*layout, "Particles.Position") == PlumeTypes::Position);
        CHECK(CompressType(*layout, "Particles.UniqueID") == PlumeTypes::Int);
    }
}

TEST(PlumeCompiler_SystemCompressRuns) {
    // 생성이 Size·Lifetime에 1.1을 쓰면 half 열 Size는 반올림한 bit, float 열 Lifetime은 1.1
    // 그대로다. 갱신이 두 값을 맞바꾸면 Lifetime은 half를 읽어 float로 넓힌 값, Size는 1.1을 half로
    // 쓴 bit다. 다듬기와 함께 켜도 같다(다듬기·압축 뒤 한 번 다시 컴파일).
    ScriptEnv env;
    for (const bool trim : {false, true}) {
        SystemEmitterDoc emitterA(env);
        emitterA.Pass(emitterA.emitterSpawn);
        emitterA.Pass(emitterA.emitterUpdate);
        ScriptDoc& doc = emitterA.doc;
        const Guid spawnSet =
            doc.MapSet({{"Particles.Size", "float"}, {"Particles.Lifetime", "float"}});
        doc.SetValue(spawnSet, "Particles.Size", FloatBytes({CompressValue}));
        doc.SetValue(spawnSet, "Particles.Lifetime", FloatBytes({CompressValue}));
        doc.Connect(emitterA.map, "Output", spawnSet, "Source");
        doc.Connect(spawnSet, "Dest", emitterA.particleSpawn, "Source");
        const Guid get = doc.MapGet({{"Particles.Size", "float"}, {"Particles.Lifetime", "float"}});
        const Guid set = doc.MapSet({{"Particles.Size", "float"}, {"Particles.Lifetime", "float"}});
        doc.Connect(emitterA.map, "Output", get, "Source");
        doc.Connect(emitterA.map, "Output", set, "Source");
        doc.Connect(get, "Particles.Size", set, "Particles.Lifetime");
        doc.Connect(get, "Particles.Lifetime", set, "Particles.Size");
        doc.Connect(set, "Dest", emitterA.particleUpdate, "Source");

        SystemDoc system(env);
        system.compress = true;
        system.trim = trim;
        const Name renderer[] = {env.Intern("Particles.Size"), env.Intern("Particles.Lifetime")};
        PlumeSystemCompileEmitter emitters[] = {emitterA.Entry(0, SystemEmitterA)};
        emitters[0].rendererAttributes = renderer;
        const PlumeCompiledSystem compiled = system.Compile(env, emitters);
        REQUIRE(compiled.succeeded);
        const PlumeCompiledEmitter& a = compiled.emitters[0];
        REQUIRE(a.particleLayout.HalfComponentCount() == 1);

        const uint16 halfBits = Float16::FromFloat(CompressValue).bits;
        const float widened = Float16::FromFloat(CompressValue).ToFloat();
        CHECK(widened != CompressValue);
        ScriptRun spawn(a.particleSpawn, SystemRows);
        spawn.SetUniform("Engine.A.TotalSpawnedParticles", 0,
                         static_cast<uint32>(SystemSpawnedBefore));
        spawn.Execute();
        ScriptRun update(a.particleUpdate, SystemRows);
        for (usize row = 0; row < SystemRows; ++row) {
            CHECK(spawn.OutHalf("Particles.Size", 0, row) == halfBits);
            CHECK(spawn.OutFloat("Particles.Lifetime", 0, row) == CompressValue);
            update.SetHalf("Particles.Size", 0, row, spawn.OutHalf("Particles.Size", 0, row));
            update.SetFloat("Particles.Lifetime", 0, row,
                            spawn.OutFloat("Particles.Lifetime", 0, row));
            update.SetInt("Particles.UniqueID", 0, row, spawn.OutInt("Particles.UniqueID", 0, row));
        }

        update.Execute();
        for (usize row = 0; row < SystemRows; ++row) {
            CHECK(update.OutFloat("Particles.Lifetime", 0, row) == widened);
            CHECK(update.OutHalf("Particles.Size", 0, row) == halfBits);
        }
    }
}

TEST(PlumeCompiler_ScriptStorageType) {
    // 스크립트 요청의 저장 타입: float→half는 half 열이고, 맞지 않는 짝(float→halfVec2,
    // int→half, color→halfVec3)은 UnsupportedType 메시지다(subject는 속성 이름).
    ScriptEnv env;
    ScriptDoc doc(env);
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid output = doc.Output(PlumeScriptRole::ParticleSpawn);
    const Guid set = doc.MapSet({{"Particles.Size", "float"}});
    doc.SetValue(set, "Particles.Size", FloatBytes({CompressValue}));
    doc.Connect(map, "Output", set, "Source");
    doc.Connect(set, "Dest", output, "Source");

    const Name size = env.Intern("Particles.Size");
    const PlumeScriptAttribute good[] = {{size, PlumeTypes::Float, PlumeTypes::Half}};
    const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::ParticleSpawn, good);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.particleLayout.HalfComponentCount() == 1);
    CHECK(compiled.particleLayout.FloatComponentCount() == 0);
    ScriptRun run(compiled, SystemRows);
    run.Execute();
    for (usize row = 0; row < SystemRows; ++row) {
        CHECK(run.OutHalf("Particles.Size", 0, row) == Float16::FromFloat(CompressValue).bits);
    }

    const PlumeScriptAttribute wrongWidth[] = {{size, PlumeTypes::Float, PlumeTypes::HalfVec2}};
    CHECK(OnlyMessage(doc.Compile(output, PlumeScriptRole::ParticleSpawn, wrongWidth),
                      PlumeCompileMessageCode::UnsupportedType, "Particles.Size"));
    const PlumeScriptAttribute wrongInt[] = {
        {env.Intern("Particles.Count"), PlumeTypes::Int, PlumeTypes::Half}};
    CHECK(OnlyMessage(doc.Compile(output, PlumeScriptRole::ParticleSpawn, wrongInt),
                      PlumeCompileMessageCode::UnsupportedType, "Particles.Count"));
    const PlumeScriptAttribute wrongColor[] = {
        {env.Intern("Particles.Color"), PlumeTypes::Color, PlumeTypes::HalfVec3}};
    CHECK(OnlyMessage(doc.Compile(output, PlumeScriptRole::ParticleSpawn, wrongColor),
                      PlumeCompileMessageCode::UnsupportedType, "Particles.Color"));
}

} // namespace rocks::plume_compiler_test
