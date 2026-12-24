#include <PlumeTestFixtures/PlumeSystemBindTestEnv.h>
#include <PlumeTestFixtures/PlumeSystemTestEnv.h>

#include <Base/InitializerList.h>
#include <TestSupport/Test.h>

// PU6a 렌더러 이전 값 합성 시험이다(Docs/Design/Plume/10-Renderers/10.12-Pu6SpriteRenderer.ko.md
// 10.12.4·10.12.8절): rendererPreviousAttributes의 Particles.Previous.X는 원본이 모은 속성에 있을
// 때만 열이 되고(다중 마디 원본 포함), 값은 지난 프레임 값이며, 다듬기를 켜도 렌더러가 묶은 열이
// 남는다. 원본이 없으면 열도 오류도 없다.
namespace rocks::plume_compiler_test {

namespace {

constexpr float PreviousSpawnAge = 1.0f;
constexpr float PreviousSpawnFoo = 2.0f;
constexpr float PreviousUpdateAge = 5.0f;

// 생성: Age·Module.Foo를 쓴다. 갱신: Age를 PreviousUpdateAge로 쓴다(아무도 Previous를 읽지 않는다).
void PreviousChains(SystemEmitterDoc& emitter) noexcept {
    emitter.Pass(emitter.emitterSpawn);
    emitter.Pass(emitter.emitterUpdate);
    ScriptDoc& doc = emitter.doc;
    const Guid spawnSet =
        doc.MapSet({{"Particles.Age", "float"}, {"Particles.Module.Foo", "float"}});
    doc.SetValue(spawnSet, "Particles.Age", FloatBytes({PreviousSpawnAge}));
    doc.SetValue(spawnSet, "Particles.Module.Foo", FloatBytes({PreviousSpawnFoo}));
    doc.Connect(emitter.map, "Output", spawnSet, "Source");
    doc.Connect(spawnSet, "Dest", emitter.particleSpawn, "Source");
    emitter.WriteFloat(emitter.particleUpdate, "Particles.Age", PreviousUpdateAge);
}

// from의 출력 행을 to 입력에 옮긴다(to layout의 모든 열).
void CopyRows(ScriptRun& from, ScriptRun& to, const PlumeDataSetLayout& layout) noexcept {
    for (int32 index = 0; index < layout.VariableCount(); ++index) {
        const PlumeDataSetVariable variable = layout.Variable(index);
        for (usize row = 0; row < SystemRows; ++row) {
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

} // namespace

TEST(PlumeCompiler_SystemRendererPreviousColumns) {
    // 원본이 있는 Previous.Age·Previous.Module.Foo는 열이 되고, 원본 없는 Previous.Missing은 열도
    // 메시지도 없다. 생성 커밋 = 원본 커밋 값, 갱신 = 시작 값(지난 프레임 값)이다(여러 프레임).
    ScriptEnv env;
    SystemEmitterDoc emitterA(env);
    PreviousChains(emitterA);
    SystemDoc system(env);
    const Name previous[] = {env.Intern("Particles.Previous.Age"),
                             env.Intern("Particles.Previous.Missing"),
                             env.Intern("Particles.Previous.Module.Foo")};
    PlumeSystemCompileEmitter emitters[] = {emitterA.Entry(0, SystemEmitterA)};
    const PlumeCompiledSystem plain = system.Compile(env, emitters);
    REQUIRE(plain.succeeded);
    CHECK(SystemLayoutIs(plain.emitters[0].particleLayout,
                         {"Particles.Age", "Particles.Module.Foo", "Particles.UniqueID"}));

    emitters[0].rendererPreviousAttributes = previous;
    const PlumeCompiledSystem compiled = system.Compile(env, emitters);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    const PlumeCompiledEmitter& a = compiled.emitters[0];
    CHECK(SystemLayoutIs(a.particleLayout,
                         {"Particles.Age", "Particles.Module.Foo", "Particles.Previous.Age",
                          "Particles.Previous.Module.Foo", "Particles.UniqueID"}));
    CHECK(a.particleSpawn.particleLayout.VariableCount() == a.particleLayout.VariableCount());
    CHECK(a.particleUpdate.particleLayout.VariableCount() == a.particleLayout.VariableCount());

    ScriptRun spawn(a.particleSpawn, SystemRows);
    spawn.SetUniform("Engine.A.TotalSpawnedParticles", 0, static_cast<uint32>(SystemSpawnedBefore));
    spawn.Execute();
    ScriptRun first(a.particleUpdate, SystemRows);
    CopyRows(spawn, first, a.particleUpdate.particleLayout);
    first.Execute();
    ScriptRun second(a.particleUpdate, SystemRows);
    CopyRows(first, second, a.particleUpdate.particleLayout);
    second.Execute();
    for (usize row = 0; row < SystemRows; ++row) {
        CHECK(spawn.OutFloat("Particles.Previous.Age", 0, row) == PreviousSpawnAge);
        CHECK(spawn.OutFloat("Particles.Previous.Module.Foo", 0, row) == PreviousSpawnFoo);
        CHECK(first.OutFloat("Particles.Age", 0, row) == PreviousUpdateAge);
        CHECK(first.OutFloat("Particles.Previous.Age", 0, row) == PreviousSpawnAge);
        CHECK(first.OutFloat("Particles.Previous.Module.Foo", 0, row) == PreviousSpawnFoo);
        CHECK(second.OutFloat("Particles.Previous.Age", 0, row) == PreviousUpdateAge);
    }
}

TEST(PlumeCompiler_SystemRendererPreviousSurvivesTrim) {
    // 다듬기를 켜도 렌더러가 묶은 Age·Previous.Age가 남고, 묶지 않은 Module.Foo와 그 Previous는
    // 버린다.
    ScriptEnv env;
    SystemEmitterDoc emitterA(env);
    PreviousChains(emitterA);
    SystemDoc system(env);
    system.trim = true;
    const Name previous[] = {env.Intern("Particles.Previous.Age"),
                             env.Intern("Particles.Previous.Module.Foo")};
    const Name bound[] = {env.Intern("Particles.Age"), env.Intern("Particles.Previous.Age")};
    PlumeSystemCompileEmitter emitters[] = {emitterA.Entry(0, SystemEmitterA)};
    emitters[0].rendererPreviousAttributes = previous;
    emitters[0].rendererAttributes = bound;
    const PlumeCompiledSystem compiled = system.Compile(env, emitters);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    CHECK(SystemLayoutIs(compiled.emitters[0].particleLayout,
                         {"Particles.Age", "Particles.Previous.Age", "Particles.UniqueID"}));
}

} // namespace rocks::plume_compiler_test
