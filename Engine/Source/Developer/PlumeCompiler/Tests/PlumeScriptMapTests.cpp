#include "PlumeScriptTestEnv.h"

#include <Base/InitializerList.h>

// 매개변수 맵 이력 시험이다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.12.4절 맵 규칙, UE
// FNiagaraParameterMapHistory·HandleParameterRead·ParameterMapSet): 읽기 규칙 1–7, 쓰기 이름공간,
// 타입 충돌, 가지 친 맵.
namespace rocks::plume_compiler_test {

namespace {

constexpr usize MapRows = 4;
constexpr float MapDeltaTime = 0.25f;
constexpr float MapLocalSpeed = 3.0f;
constexpr float MapStoredDefault = 7.0f;
constexpr float MapFirstAge = 1.0f;
constexpr float MapSecondAge = 2.0f;
constexpr float MapDefaultLifetime = 5.0f;

Guid MapInputNode(ScriptDoc& doc) noexcept {
    return doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
}

float MapAgeIn(usize row) noexcept {
    return static_cast<float>(row) + 0.5f;
}

// map → get(outputs) → set(Particles.Age ← get.pin) → output. get·set id를 돌려준다.
struct MapAgeGraph {
    Guid get;
    Guid set;
    Guid output;
};

MapAgeGraph MapReadIntoAge(ScriptDoc& doc, StringView name, StringView type,
                           PlumeScriptRole role) noexcept {
    const Guid map = MapInputNode(doc);
    MapAgeGraph graph;
    graph.get = doc.MapGet({{name, type}});
    graph.set = doc.MapSet({{"Particles.Age", "float"}});
    graph.output = doc.Output(role);
    doc.Connect(map, "Output", graph.get, "Source");
    doc.Connect(map, "Output", graph.set, "Source");
    doc.Connect(graph.get, name, graph.set, "Particles.Age");
    doc.Connect(graph.set, "Dest", graph.output, "Source");
    return graph;
}

} // namespace

TEST(PlumeCompiler_ScriptMapAttributeNotWritten) {
    // 갱신 단계가 읽는 속성은 요청했거나 어디선가 써야 한다.
    ScriptEnv env;
    ScriptDoc doc(env);
    const MapAgeGraph graph =
        MapReadIntoAge(doc, "Particles.Mass", "float", PlumeScriptRole::ParticleUpdate);
    const PlumeCompiledScript compiled = doc.Compile(graph.output, PlumeScriptRole::ParticleUpdate);
    REQUIRE(OnlyMessage(compiled, PlumeCompileMessageCode::AttributeNotWritten, "Particles.Mass"));
    CHECK(compiled.messages[0].node == graph.get);
    CHECK(compiled.messages[0].pin == env.Intern("Particles.Mass"));
}

TEST(PlumeCompiler_ScriptMapReadsAttributeWrittenLater) {
    // 요청하지 않은 Particles.Age를 읽고 쓴다: 처음 번역이 쓴 속성을 모아 layout에 넣는다.
    ScriptEnv env;
    ScriptDoc doc(env);
    const Guid map = MapInputNode(doc);
    const Guid get = doc.MapGet({{"Particles.Age", "float"}, {"Engine.DeltaTime", "float"}});
    const Guid add = doc.Op("Numeric::Add");
    const Guid set = doc.MapSet({{"Particles.Age", "float"}});
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(map, "Output", get, "Source");
    doc.Connect(map, "Output", set, "Source");
    doc.Connect(get, "Particles.Age", add, "A");
    doc.Connect(get, "Engine.DeltaTime", add, "B");
    doc.Connect(add, "Result", set, "Particles.Age");
    doc.Connect(set, "Dest", output, "Source");
    const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::ParticleUpdate);
    REQUIRE(compiled.succeeded);
    REQUIRE(compiled.particleLayout.VariableCount() == 1);
    ScriptRun run(compiled, MapRows);
    for (usize row = 0; row < MapRows; ++row) {
        run.SetFloat("Particles.Age", 0, row, MapAgeIn(row));
    }

    run.SetUniform("Engine.DeltaTime", 0, FloatBits(MapDeltaTime));
    run.Execute();
    for (usize row = 0; row < MapRows; ++row) {
        CHECK(run.OutFloat("Particles.Age", 0, row) == MapAgeIn(row) + MapDeltaTime);
    }
}

TEST(PlumeCompiler_ScriptMapWriteNamespaces) {
    // 외부 상수(Engine.·User.)·부모 이름공간(System.·Emitter.)·엔진 관리 속성은 쓸 수 없다.
    ScriptEnv env;
    ScriptDoc doc(env);
    const Guid map = MapInputNode(doc);
    const Guid set = doc.MapSet({{"Engine.DeltaTime", "float"},
                                 {"System.Speed", "float"},
                                 {"Particles.ID", "id"},
                                 {"User.Scale", "float"},
                                 {"Emitter.Rate", "float"}});
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(map, "Output", set, "Source");
    doc.Connect(set, "Dest", output, "Source");
    const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::ParticleUpdate);
    CHECK(!compiled.succeeded);
    CHECK(compiled.messages.Size() == 5);
    CHECK(CountMessages(compiled, PlumeCompileMessageCode::ExternalConstantWrite) == 2);
    CHECK(CountMessages(compiled, PlumeCompileMessageCode::InvalidWriteNamespace) == 2);
    CHECK(CountMessages(compiled, PlumeCompileMessageCode::EngineManagedWrite) == 1);
    // 막힌 쓰기는 layout에 들어가지 않는다.
    CHECK(compiled.attributesWritten.IsEmpty());
}

TEST(PlumeCompiler_ScriptMapConstantTypeMismatch) {
    // 엔진 상수 표의 타입과 다르게 읽으면 오류다(Engine.ExecIndex는 int).
    ScriptEnv env;
    {
        ScriptDoc doc(env);
        const MapAgeGraph graph =
            MapReadIntoAge(doc, "Engine.DeltaTime", "vec3", PlumeScriptRole::ParticleUpdate);
        const PlumeCompiledScript compiled =
            doc.Compile(graph.output, PlumeScriptRole::ParticleUpdate);
        CHECK(CountMessages(compiled, PlumeCompileMessageCode::ConstantTypeMismatch) == 1);
        CHECK(!compiled.succeeded);
    }

    ScriptDoc doc(env);
    const MapAgeGraph graph =
        MapReadIntoAge(doc, "Engine.ExecIndex", "float", PlumeScriptRole::ParticleUpdate);
    const PlumeCompiledScript compiled = doc.Compile(graph.output, PlumeScriptRole::ParticleUpdate);
    REQUIRE(
        OnlyMessage(compiled, PlumeCompileMessageCode::ConstantTypeMismatch, "Engine.ExecIndex"));
}

TEST(PlumeCompiler_ScriptMapRewriteTypeMismatch) {
    // 같은 이름을 다른 타입으로 다시 쓰면 오류다.
    ScriptEnv env;
    ScriptDoc doc(env);
    const Guid map = MapInputNode(doc);
    const Guid first = doc.MapSet({{"Local.Value", "float"}});
    const Guid second = doc.MapSet({{"Local.Value", "vec3"}});
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(map, "Output", first, "Source");
    doc.Connect(first, "Dest", second, "Source");
    doc.Connect(second, "Dest", output, "Source");
    const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::ParticleUpdate);
    REQUIRE(OnlyMessage(compiled, PlumeCompileMessageCode::TypeMismatch, "Local.Value"));
    CHECK(compiled.messages[0].node == second);
}

TEST(PlumeCompiler_ScriptMapReadsLocalWrite) {
    // 맵 사슬에 앞서 쓴 지역 값을 읽는다(규칙 1). 지역 값은 layout에 들어가지 않는다.
    ScriptEnv env;
    ScriptDoc doc(env);
    const Guid map = MapInputNode(doc);
    const Guid local = doc.MapSet({{"Local.Speed", "float"}});
    const Guid get = doc.MapGet({{"Local.Speed", "float"}});
    const Guid set = doc.MapSet({{"Particles.Age", "float"}});
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(map, "Output", local, "Source");
    doc.Connect(local, "Dest", get, "Source");
    doc.Connect(local, "Dest", set, "Source");
    doc.Connect(get, "Local.Speed", set, "Particles.Age");
    doc.Connect(set, "Dest", output, "Source");
    doc.SetValue(local, "Local.Speed", FloatBytes({MapLocalSpeed}));
    const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::ParticleUpdate);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.particleLayout.VariableCount() == 1);
    ScriptRun run(compiled, MapRows);
    run.Execute();
    for (usize row = 0; row < MapRows; ++row) {
        CHECK(run.OutFloat("Particles.Age", 0, row) == MapLocalSpeed);
    }
}

TEST(PlumeCompiler_ScriptMapGetDefaultPin) {
    // 맵에 없는 지역 이름은 MapGet 기본값 핀 값이고(규칙 7), 그것도 없으면 0이다.
    ScriptEnv env;
    for (const bool stored : {true, false}) {
        ScriptDoc doc(env);
        const MapAgeGraph graph =
            MapReadIntoAge(doc, "Local.Missing", "float", PlumeScriptRole::ParticleUpdate);
        if (stored) {
            doc.SetValue(graph.get, "Local.Missing Default", FloatBytes({MapStoredDefault}));
        }

        const PlumeCompiledScript compiled =
            doc.Compile(graph.output, PlumeScriptRole::ParticleUpdate);
        REQUIRE(compiled.succeeded);
        ScriptRun run(compiled, MapRows);
        run.Execute();
        CHECK(run.OutFloat("Particles.Age", 0, 0) == (stored ? MapStoredDefault : 0.0f));
    }
}

TEST(PlumeCompiler_ScriptMapSpawnReadsDefaults) {
    // 생성 단계가 아직 쓰지 않은 속성을 읽으면 속성 기본값(Particles.Lifetime = 5)이다.
    ScriptEnv env;
    ScriptDoc doc(env);
    const MapAgeGraph graph =
        MapReadIntoAge(doc, "Particles.Lifetime", "float", PlumeScriptRole::ParticleSpawn);
    const PlumeCompiledScript compiled = doc.Compile(graph.output, PlumeScriptRole::ParticleSpawn);
    REQUIRE(compiled.succeeded);
    REQUIRE(compiled.attributesRead.Size() == 1);
    ScriptRun run(compiled, MapRows);
    run.Execute();
    CHECK(run.OutFloat("Particles.Age", 0, 0) == MapDefaultLifetime);
}

TEST(PlumeCompiler_ScriptMapUnsupportedReads) {
    // Particles.Initial.·Previous. 이름공간과 생성 단계의 Particles.ID는 아직 없다(PU4c).
    ScriptEnv env;
    {
        ScriptDoc doc(env);
        const MapAgeGraph graph =
            MapReadIntoAge(doc, "Particles.Initial.Age", "float", PlumeScriptRole::ParticleUpdate);
        CHECK(OnlyMessage(doc.Compile(graph.output, PlumeScriptRole::ParticleUpdate),
                          PlumeCompileMessageCode::UnsupportedFeature, "Particles.Initial.Age"));
    }

    {
        ScriptDoc doc(env);
        const MapAgeGraph graph =
            MapReadIntoAge(doc, "Particles.Previous.Age", "float", PlumeScriptRole::ParticleUpdate);
        CHECK(OnlyMessage(doc.Compile(graph.output, PlumeScriptRole::ParticleUpdate),
                          PlumeCompileMessageCode::UnsupportedFeature, "Particles.Previous.Age"));
    }

    ScriptDoc doc(env);
    const MapAgeGraph graph =
        MapReadIntoAge(doc, "Particles.ID", "id", PlumeScriptRole::ParticleSpawn);
    const PlumeCompiledScript compiled = doc.Compile(graph.output, PlumeScriptRole::ParticleSpawn);
    CHECK(CountMessages(compiled, PlumeCompileMessageCode::UnsupportedFeature) == 1);
    CHECK(!compiled.succeeded);
}

TEST(PlumeCompiler_ScriptMapBranchesAreSeparate) {
    // set1(Age = 1)에서 갈라진 set2(Age = 2)는 출력 사슬(set1 → set3)에 없다. set3은 set2 가지의
    // 값을 MapGet으로 읽어 Mass에 쓴다.
    ScriptEnv env;
    ScriptDoc doc(env);
    const Guid map = MapInputNode(doc);
    const Guid first = doc.MapSet({{"Particles.Age", "float"}});
    const Guid branch = doc.MapSet({{"Particles.Age", "float"}});
    const Guid get = doc.MapGet({{"Particles.Age", "float"}});
    const Guid last = doc.MapSet({{"Particles.Mass", "float"}});
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(map, "Output", first, "Source");
    doc.Connect(first, "Dest", branch, "Source");
    doc.Connect(branch, "Dest", get, "Source");
    doc.Connect(first, "Dest", last, "Source");
    doc.Connect(get, "Particles.Age", last, "Particles.Mass");
    doc.Connect(last, "Dest", output, "Source");
    doc.SetValue(first, "Particles.Age", FloatBytes({MapFirstAge}));
    doc.SetValue(branch, "Particles.Age", FloatBytes({MapSecondAge}));
    const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::ParticleUpdate);
    REQUIRE(compiled.succeeded);
    ScriptRun run(compiled, MapRows);
    run.Execute();
    CHECK(run.OutFloat("Particles.Age", 0, 0) == MapFirstAge);
    CHECK(run.OutFloat("Particles.Mass", 0, 0) == MapSecondAge);
}

} // namespace rocks::plume_compiler_test
