#include <PlumeTestFixtures/PlumeScriptTestEnv.h>
#include <TestSupport/Test.h>

// 수식 속성(Particles.Initial.·Particles.Previous.) 시험이다(Docs/Design/Plume/
// 06-ScriptGraphAndCompile/06.12.9-OptimizeAndCode.ko.md PU4d2, 06.12.10절 PU4d2 목록, UE
// IsInitialValue·IsPreviousValue·HandlePreviousValuesForSpawn·BuildMissingDefaults).
namespace rocks::plume_compiler_test {

namespace {

constexpr usize ModifierRows = 4;
constexpr float ModifierDeltaTime = 0.25f;
constexpr float ModifierFirstAge = 1.0f;
constexpr float ModifierSecondAge = 2.0f;
constexpr float ModifierDefaultLifetime = 5.0f;
constexpr float ModifierPinDefault = 9.0f;
constexpr float ModifierOtherDefault = 3.0f;
constexpr uint32 ModifierPositionComponents = 3;
constexpr float ModifierOwner[ModifierPositionComponents] = {10.0f, 20.0f, 30.0f};

float ModifierAgeIn(usize row) noexcept {
    return static_cast<float>(row) + 0.5f;
}

bool ModifierHasName(ScriptEnv& env, Span<const Name> names, StringView text) noexcept {
    for (const Name name : names) {
        auto lease = env.names.Acquire(name);
        if (lease && lease.Value().View() == text) {
            return true;
        }
    }

    return false;
}

// map → get(name) → set(Particles.Mass ← get.name) → output.
struct ModifierReadGraph {
    Guid get;
    Guid output;
};

ModifierReadGraph ModifierReadIntoMass(ScriptDoc& doc, StringView name, StringView type,
                                       PlumeScriptRole role) noexcept {
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    ModifierReadGraph graph;
    graph.get = doc.MapGet({{name, type}});
    const Guid set = doc.MapSet({{"Particles.Mass", "float"}});
    graph.output = doc.Output(role);
    doc.Connect(map, "Output", graph.get, "Source");
    doc.Connect(map, "Output", set, "Source");
    doc.Connect(graph.get, name, set, "Particles.Mass");
    doc.Connect(set, "Dest", graph.output, "Source");
    return graph;
}

} // namespace

TEST(PlumeCompiler_ScriptModifierSpawnCommit) {
    // 생성 단계는 끝의 원본 값을 커밋한다(쓴 값 2). 중간 읽기는 그 시점 원본 값(1)이다(PUD71).
    ScriptEnv env;
    ScriptDoc doc(env);
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid first = doc.MapSet({{"Particles.Age", "float"}});
    const Guid get =
        doc.MapGet({{"Particles.Initial.Age", "float"}, {"Particles.Previous.Age", "float"}});
    const Guid middle = doc.MapSet({{"Particles.Mass", "float"}, {"Particles.Lifetime", "float"}});
    const Guid last = doc.MapSet({{"Particles.Age", "float"}});
    const Guid output = doc.Output(PlumeScriptRole::ParticleSpawn);
    doc.Connect(map, "Output", first, "Source");
    doc.Connect(first, "Dest", get, "Source");
    doc.Connect(first, "Dest", middle, "Source");
    doc.Connect(get, "Particles.Initial.Age", middle, "Particles.Mass");
    doc.Connect(get, "Particles.Previous.Age", middle, "Particles.Lifetime");
    doc.Connect(middle, "Dest", last, "Source");
    doc.Connect(last, "Dest", output, "Source");
    doc.SetValue(first, "Particles.Age", FloatBytes({ModifierFirstAge}));
    doc.SetValue(last, "Particles.Age", FloatBytes({ModifierSecondAge}));
    const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::ParticleSpawn);
    REQUIRE(compiled.succeeded);
    // 모으기가 생성 단계의 두 수식 속성을 layout에 더한다.
    CHECK(ModifierHasName(env, compiled.attributesWritten.View(), "Particles.Initial.Age"));
    CHECK(ModifierHasName(env, compiled.attributesWritten.View(), "Particles.Previous.Age"));
    ScriptRun run(compiled, ModifierRows);
    run.Execute();
    for (usize row = 0; row < ModifierRows; ++row) {
        CHECK(run.OutFloat("Particles.Mass", 0, row) == ModifierFirstAge);
        CHECK(run.OutFloat("Particles.Lifetime", 0, row) == ModifierFirstAge);
        CHECK(run.OutFloat("Particles.Initial.Age", 0, row) == ModifierSecondAge);
        CHECK(run.OutFloat("Particles.Previous.Age", 0, row) == ModifierSecondAge);
        CHECK(run.OutFloat("Particles.Age", 0, row) == ModifierSecondAge);
    }
}

TEST(PlumeCompiler_ScriptModifierSpawnDefault) {
    // attributes로 받은 수식 속성의 원본을 아무도 쓰지 않으면 원본 기본값이다(Lifetime = 5).
    // 원본은 layout 밖이어도 된다.
    ScriptEnv env;
    ScriptDoc doc(env);
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid output = doc.Output(PlumeScriptRole::ParticleSpawn);
    doc.Connect(map, "Output", output, "Source");
    const PlumeScriptAttribute attributes[] = {
        {env.Intern("Particles.Initial.Lifetime"), PlumeTypes::Float},
        {env.Intern("Particles.Previous.Lifetime"), PlumeTypes::Float}};
    const PlumeCompiledScript compiled =
        doc.Compile(output, PlumeScriptRole::ParticleSpawn, attributes);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.particleLayout.VariableCount() == 2);
    // 커밋하는 수식 속성은 attributesWritten에도 들어간다.
    CHECK(compiled.attributesWritten.Size() == 2);
    CHECK(ModifierHasName(env, compiled.attributesWritten.View(), "Particles.Initial.Lifetime"));
    CHECK(ModifierHasName(env, compiled.attributesWritten.View(), "Particles.Previous.Lifetime"));
    ScriptRun run(compiled, ModifierRows);
    run.Execute();
    CHECK(run.OutFloat("Particles.Initial.Lifetime", 0, 0) == ModifierDefaultLifetime);
    CHECK(run.OutFloat("Particles.Previous.Lifetime", 0, 0) == ModifierDefaultLifetime);
}

TEST(PlumeCompiler_ScriptModifierUpdatePrevious) {
    // 갱신 Previous는 원본의 시작 값이다: 앞서 Age를 바꿔도 Mass와 Previous.Age는 시작 값이다.
    ScriptEnv env;
    ScriptDoc doc(env);
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid ageGet = doc.MapGet({{"Particles.Age", "float"}, {"Engine.DeltaTime", "float"}});
    const Guid add = doc.Op("Numeric::Add");
    const Guid ageSet = doc.MapSet({{"Particles.Age", "float"}});
    const Guid get = doc.MapGet({{"Particles.Previous.Age", "float"}});
    const Guid set = doc.MapSet({{"Particles.Mass", "float"}});
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(map, "Output", ageGet, "Source");
    doc.Connect(map, "Output", ageSet, "Source");
    doc.Connect(ageGet, "Particles.Age", add, "A");
    doc.Connect(ageGet, "Engine.DeltaTime", add, "B");
    doc.Connect(add, "Result", ageSet, "Particles.Age");
    doc.Connect(ageSet, "Dest", get, "Source");
    doc.Connect(ageSet, "Dest", set, "Source");
    doc.Connect(get, "Particles.Previous.Age", set, "Particles.Mass");
    doc.Connect(set, "Dest", output, "Source");
    const PlumeScriptAttribute attributes[] = {{env.Intern("Particles.Age"), PlumeTypes::Float}};
    const PlumeCompiledScript compiled =
        doc.Compile(output, PlumeScriptRole::ParticleUpdate, attributes);
    REQUIRE(compiled.succeeded);
    CHECK(ModifierHasName(env, compiled.attributesWritten.View(), "Particles.Previous.Age"));
    // 수식 읽기는 원본도 읽은 것이다.
    CHECK(ModifierHasName(env, compiled.attributesRead.View(), "Particles.Previous.Age"));
    CHECK(ModifierHasName(env, compiled.attributesRead.View(), "Particles.Age"));
    ScriptRun run(compiled, ModifierRows);
    for (usize row = 0; row < ModifierRows; ++row) {
        run.SetFloat("Particles.Age", 0, row, ModifierAgeIn(row));
        run.SetFloat("Particles.Previous.Age", 0, row, -1.0f);
    }

    run.SetUniform("Engine.DeltaTime", 0, FloatBits(ModifierDeltaTime));
    run.Execute();
    for (usize row = 0; row < ModifierRows; ++row) {
        CHECK(run.OutFloat("Particles.Age", 0, row) == ModifierAgeIn(row) + ModifierDeltaTime);
        CHECK(run.OutFloat("Particles.Mass", 0, row) == ModifierAgeIn(row));
        CHECK(run.OutFloat("Particles.Previous.Age", 0, row) == ModifierAgeIn(row));
    }
}

TEST(PlumeCompiler_ScriptModifierUpdateRequestedPrevious) {
    // attributes로만 받은 Previous도 갱신 단계가 원본 시작 값으로 커밋한다. 수식어 대소문자는
    // 무시한다(UE 비교와 같다).
    ScriptEnv env;
    ScriptDoc doc(env);
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(map, "Output", output, "Source");
    const PlumeScriptAttribute attributes[] = {
        {env.Intern("Particles.Age"), PlumeTypes::Float},
        {env.Intern("Particles.previous.Age"), PlumeTypes::Float}};
    const PlumeCompiledScript compiled =
        doc.Compile(output, PlumeScriptRole::ParticleUpdate, attributes);
    REQUIRE(compiled.succeeded);
    REQUIRE(compiled.attributesWritten.Size() == 1);
    CHECK(ModifierHasName(env, compiled.attributesWritten.View(), "Particles.previous.Age"));
    ScriptRun run(compiled, ModifierRows);
    for (usize row = 0; row < ModifierRows; ++row) {
        run.SetFloat("Particles.Age", 0, row, ModifierAgeIn(row));
    }

    run.Execute();
    for (usize row = 0; row < ModifierRows; ++row) {
        CHECK(run.OutFloat("Particles.previous.Age", 0, row) == ModifierAgeIn(row));
    }
}

TEST(PlumeCompiler_ScriptModifierInputAttribute) {
    // Input 노드 Attribute 용도도 수식 이름을 가른다: 갱신 Previous는 원본 시작 값이고 모으기가
    // 수식 속성을 layout에 더한다.
    ScriptEnv env;
    ScriptDoc doc(env);
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid previous = doc.Input("Particles.Previous.Age", "float", PlumeInputUsage::Attribute);
    const Guid set = doc.MapSet({{"Particles.Mass", "float"}});
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(map, "Output", set, "Source");
    doc.Connect(previous, "Output", set, "Particles.Mass");
    doc.Connect(set, "Dest", output, "Source");
    const PlumeScriptAttribute attributes[] = {{env.Intern("Particles.Age"), PlumeTypes::Float}};
    const PlumeCompiledScript compiled =
        doc.Compile(output, PlumeScriptRole::ParticleUpdate, attributes);
    REQUIRE(compiled.succeeded);
    CHECK(static_cast<bool>(compiled.particleLayout.FindVariable("Particles.Previous.Age")));
    ScriptRun run(compiled, ModifierRows);
    for (usize row = 0; row < ModifierRows; ++row) {
        run.SetFloat("Particles.Age", 0, row, ModifierAgeIn(row));
    }

    run.Execute();
    for (usize row = 0; row < ModifierRows; ++row) {
        CHECK(run.OutFloat("Particles.Mass", 0, row) == ModifierAgeIn(row));
        CHECK(run.OutFloat("Particles.Previous.Age", 0, row) == ModifierAgeIn(row));
    }
}

TEST(PlumeCompiler_ScriptModifierSpawnDefaultPin) {
    // 생성 단계에서 쓰지 않은 원본의 수식 읽기는 원본 읽기라 읽는 핀의 기본값 입력(9)을 쓰고,
    // 그 값이 원본 이름의 떨어진 값 기록이 된다(PUD62): 뒤 원본 읽기와 수식 커밋도 9다.
    ScriptEnv env;
    ScriptDoc doc(env);
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    // 원본 읽기(plain)는 수식 읽기 뒤 사슬(mass 뒤)에 있어 순서가 정해진다.
    const Guid initial = doc.MapGet({{"Particles.Initial.Lifetime", "float"}});
    const Guid mass = doc.MapSet({{"Particles.Mass", "float"}});
    const Guid plain = doc.MapGet({{"Particles.Lifetime", "float"}});
    const Guid age = doc.MapSet({{"Particles.Age", "float"}});
    const Guid output = doc.Output(PlumeScriptRole::ParticleSpawn);
    doc.Connect(map, "Output", initial, "Source");
    doc.Connect(map, "Output", mass, "Source");
    doc.Connect(initial, "Particles.Initial.Lifetime", mass, "Particles.Mass");
    doc.Connect(mass, "Dest", plain, "Source");
    doc.Connect(mass, "Dest", age, "Source");
    doc.Connect(plain, "Particles.Lifetime", age, "Particles.Age");
    doc.Connect(age, "Dest", output, "Source");
    doc.SetValue(initial, "Particles.Initial.Lifetime Default", FloatBytes({ModifierPinDefault}));
    doc.SetValue(plain, "Particles.Lifetime Default", FloatBytes({ModifierOtherDefault}));
    const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::ParticleSpawn);
    REQUIRE(compiled.succeeded);
    ScriptRun run(compiled, ModifierRows);
    run.Execute();
    CHECK(run.OutFloat("Particles.Mass", 0, 0) == ModifierPinDefault);
    CHECK(run.OutFloat("Particles.Age", 0, 0) == ModifierPinDefault);
    CHECK(run.OutFloat("Particles.Initial.Lifetime", 0, 0) == ModifierPinDefault);
}

TEST(PlumeCompiler_ScriptModifierSpawnPosition) {
    // Initial.Position의 원본 기본값은 Engine.Emitter.SimulationPosition이다.
    ScriptEnv env;
    ScriptDoc doc(env);
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid output = doc.Output(PlumeScriptRole::ParticleSpawn);
    doc.Connect(map, "Output", output, "Source");
    const PlumeScriptAttribute attributes[] = {
        {env.Intern("Particles.Initial.Position"), PlumeTypes::Position}};
    const PlumeCompiledScript compiled =
        doc.Compile(output, PlumeScriptRole::ParticleSpawn, attributes);
    REQUIRE(compiled.succeeded);
    REQUIRE(compiled.uniforms.Size() == 1);
    ScriptRun run(compiled, ModifierRows);
    for (uint32 component = 0; component < ModifierPositionComponents; ++component) {
        run.SetUniform("Engine.Emitter.SimulationPosition", component,
                       FloatBits(ModifierOwner[component]));
    }

    run.Execute();
    for (usize row = 0; row < ModifierRows; ++row) {
        for (uint32 component = 0; component < ModifierPositionComponents; ++component) {
            CHECK(run.OutFloat("Particles.Initial.Position", component, row) ==
                  ModifierOwner[component]);
        }
    }
}

TEST(PlumeCompiler_ScriptModifierSourceWrittenHere) {
    // 원본이 이 갱신 스크립트의 쓰기로만 layout에 들어와도 Previous는 원본 시작 값이다(두 번째
    // 번역이 원본을 찾는다).
    ScriptEnv env;
    ScriptDoc doc(env);
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid get = doc.MapGet({{"Particles.Previous.Mass", "float"}});
    const Guid set = doc.MapSet({{"Particles.Mass", "float"}, {"Particles.Age", "float"}});
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(map, "Output", get, "Source");
    doc.Connect(map, "Output", set, "Source");
    doc.Connect(get, "Particles.Previous.Mass", set, "Particles.Age");
    doc.Connect(set, "Dest", output, "Source");
    doc.SetValue(set, "Particles.Mass", FloatBytes({ModifierFirstAge}));
    const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::ParticleUpdate);
    REQUIRE(compiled.succeeded);
    ScriptRun run(compiled, ModifierRows);
    for (usize row = 0; row < ModifierRows; ++row) {
        run.SetFloat("Particles.Mass", 0, row, ModifierAgeIn(row));
    }

    run.Execute();
    for (usize row = 0; row < ModifierRows; ++row) {
        CHECK(run.OutFloat("Particles.Age", 0, row) == ModifierAgeIn(row));
        CHECK(run.OutFloat("Particles.Mass", 0, row) == ModifierFirstAge);
        CHECK(run.OutFloat("Particles.Previous.Mass", 0, row) == ModifierAgeIn(row));
    }
}

TEST(PlumeCompiler_ScriptModifierUpdateInitial) {
    // 갱신 Initial은 자기 데이터셋 입력을 읽고 그대로 넘긴다.
    ScriptEnv env;
    ScriptDoc doc(env);
    const ModifierReadGraph graph = ModifierReadIntoMass(doc, "Particles.Initial.Age", "float",
                                                         PlumeScriptRole::ParticleUpdate);
    const PlumeScriptAttribute attributes[] = {
        {env.Intern("Particles.Initial.Age"), PlumeTypes::Float}};
    const PlumeCompiledScript compiled =
        doc.Compile(graph.output, PlumeScriptRole::ParticleUpdate, attributes);
    REQUIRE(compiled.succeeded);
    ScriptRun run(compiled, ModifierRows);
    for (usize row = 0; row < ModifierRows; ++row) {
        run.SetFloat("Particles.Initial.Age", 0, row, ModifierAgeIn(row));
    }

    run.Execute();
    for (usize row = 0; row < ModifierRows; ++row) {
        CHECK(run.OutFloat("Particles.Mass", 0, row) == ModifierAgeIn(row));
        CHECK(run.OutFloat("Particles.Initial.Age", 0, row) == ModifierAgeIn(row));
    }
}

TEST(PlumeCompiler_ScriptModifierPlainNames) {
    // 둘째 마디가 아닌 Initial(Particles.A.Initial)과 Particles 밖(Emitter.Previous.X)은 보통
    // 이름이다.
    ScriptEnv env;
    {
        ScriptDoc doc(env);
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid set = doc.MapSet({{"Particles.A.Initial", "float"}});
        const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
        doc.Connect(map, "Output", set, "Source");
        doc.Connect(set, "Dest", output, "Source");
        doc.SetValue(set, "Particles.A.Initial", FloatBytes({ModifierFirstAge}));
        const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::ParticleUpdate);
        REQUIRE(compiled.succeeded);
        ScriptRun run(compiled, ModifierRows);
        run.Execute();
        CHECK(run.OutFloat("Particles.A.Initial", 0, 0) == ModifierFirstAge);
    }

    ScriptDoc doc(env);
    const ModifierReadGraph graph =
        ModifierReadIntoMass(doc, "Emitter.Previous.X", "float", PlumeScriptRole::ParticleUpdate);
    const PlumeCompiledScript compiled = doc.Compile(graph.output, PlumeScriptRole::ParticleUpdate);
    REQUIRE(compiled.succeeded);
    REQUIRE(compiled.uniforms.Size() == 1);
    CHECK(compiled.uniforms[0].name.View() == "Emitter.Previous.X");
}

TEST(PlumeCompiler_ScriptModifierWrite) {
    // 수식 속성은 엔진이 커밋한다: 쓰면 EngineManagedWrite다.
    ScriptEnv env;
    for (const StringView name :
         {StringView("Particles.Initial.Age"), StringView("Particles.Previous.Age")}) {
        ScriptDoc doc(env);
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid set = doc.MapSet({{name, "float"}});
        const Guid output = doc.Output(PlumeScriptRole::ParticleSpawn);
        doc.Connect(map, "Output", set, "Source");
        doc.Connect(set, "Dest", output, "Source");
        const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::ParticleSpawn);
        CHECK(OnlyMessage(compiled, PlumeCompileMessageCode::EngineManagedWrite, name));
    }
}

TEST(PlumeCompiler_ScriptModifierTypeMismatch) {
    // 수식 속성 타입은 원본 타입이어야 한다: position 원본을 vec3로, float 원본을 int로 읽으면
    // TypeMismatch다.
    ScriptEnv env;
    {
        ScriptDoc doc(env);
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid get = doc.MapGet({{"Particles.Previous.Position", "vec3"}});
        const Guid set = doc.MapSet({{"Particles.Velocity", "vec3"}});
        const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
        doc.Connect(map, "Output", get, "Source");
        doc.Connect(map, "Output", set, "Source");
        doc.Connect(get, "Particles.Previous.Position", set, "Particles.Velocity");
        doc.Connect(set, "Dest", output, "Source");
        const PlumeScriptAttribute attributes[] = {
            {env.Intern("Particles.Position"), PlumeTypes::Position}};
        const PlumeCompiledScript compiled =
            doc.Compile(output, PlumeScriptRole::ParticleUpdate, attributes);
        REQUIRE(OnlyMessage(compiled, PlumeCompileMessageCode::TypeMismatch,
                            "Particles.Previous.Position"));
        CHECK(compiled.messages[0].node == get);
    }

    ScriptDoc doc(env);
    const ModifierReadGraph graph = ModifierReadIntoMass(doc, "Particles.Initial.Lifetime", "int",
                                                         PlumeScriptRole::ParticleSpawn);
    // 생성 단계에서 아무도 쓰지 않은 원본은 속성 기본값 표 타입(Lifetime은 float)과 견준다.
    const PlumeCompiledScript compiled = doc.Compile(graph.output, PlumeScriptRole::ParticleSpawn);
    REQUIRE(
        OnlyMessage(compiled, PlumeCompileMessageCode::TypeMismatch, "Particles.Initial.Lifetime"));
    CHECK(compiled.messages[0].node == graph.get);
}

TEST(PlumeCompiler_ScriptModifierNotWritten) {
    // 갱신 단계: Previous의 원본이 layout에 없거나, Initial 자체가 layout에 없으면
    // AttributeNotWritten이다.
    ScriptEnv env;
    {
        ScriptDoc doc(env);
        const ModifierReadGraph graph = ModifierReadIntoMass(
            doc, "Particles.Previous.Lifetime", "float", PlumeScriptRole::ParticleUpdate);
        const PlumeCompiledScript compiled =
            doc.Compile(graph.output, PlumeScriptRole::ParticleUpdate);
        REQUIRE(OnlyMessage(compiled, PlumeCompileMessageCode::AttributeNotWritten,
                            "Particles.Lifetime"));
        CHECK(compiled.messages[0].node == graph.get);
    }

    ScriptDoc doc(env);
    const ModifierReadGraph graph = ModifierReadIntoMass(doc, "Particles.Initial.Lifetime", "float",
                                                         PlumeScriptRole::ParticleUpdate);
    const PlumeCompiledScript compiled = doc.Compile(graph.output, PlumeScriptRole::ParticleUpdate);
    REQUIRE(OnlyMessage(compiled, PlumeCompileMessageCode::AttributeNotWritten,
                        "Particles.Initial.Lifetime"));
}

TEST(PlumeCompiler_ScriptModifierDouble) {
    // 이중 수식(Particles.Initial.Previous.Age)은 받지 않는다.
    ScriptEnv env;
    ScriptDoc doc(env);
    const ModifierReadGraph graph = ModifierReadIntoMass(doc, "Particles.Initial.Previous.Age",
                                                         "float", PlumeScriptRole::ParticleSpawn);
    const PlumeCompiledScript compiled = doc.Compile(graph.output, PlumeScriptRole::ParticleSpawn);
    REQUIRE(OnlyMessage(compiled, PlumeCompileMessageCode::UnsupportedFeature,
                        "Particles.Initial.Previous.Age"));
    CHECK(compiled.messages[0].node == graph.get);
}

TEST(PlumeCompiler_ScriptModifierOwnType) {
    // 원본 타입을 모를 때도 layout의 수식 속성 타입과 읽는 타입이 같아야 한다.
    ScriptEnv env;
    ScriptDoc doc(env);
    const ModifierReadGraph graph = ModifierReadIntoMass(doc, "Particles.Initial.Custom", "float",
                                                         PlumeScriptRole::ParticleSpawn);
    const PlumeScriptAttribute attributes[] = {
        {env.Intern("Particles.Initial.Custom"), PlumeTypes::Vec3}};
    const PlumeCompiledScript compiled =
        doc.Compile(graph.output, PlumeScriptRole::ParticleSpawn, attributes);
    REQUIRE(
        OnlyMessage(compiled, PlumeCompileMessageCode::TypeMismatch, "Particles.Initial.Custom"));
    CHECK(compiled.messages[0].node == graph.get);
}

TEST(PlumeCompiler_ScriptModifierCommitUnsupported) {
    // attributes로만 받은 수식도 커밋에서 읽기와 같은 검사를 한다: 이중 수식, 영속 ID가 꺼진 id
    // 원본 (PersistentIdsRequired).
    ScriptEnv env;
    {
        ScriptDoc doc(env);
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid output = doc.Output(PlumeScriptRole::ParticleSpawn);
        doc.Connect(map, "Output", output, "Source");
        const PlumeScriptAttribute attributes[] = {
            {env.Intern("Particles.Initial.Previous.Age"), PlumeTypes::Float}};
        const PlumeCompiledScript compiled =
            doc.Compile(output, PlumeScriptRole::ParticleSpawn, attributes);
        CHECK(OnlyMessage(compiled, PlumeCompileMessageCode::UnsupportedFeature,
                          "Particles.Initial.Previous.Age"));
    }

    ScriptDoc doc(env);
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid output = doc.Output(PlumeScriptRole::ParticleSpawn);
    doc.Connect(map, "Output", output, "Source");
    const PlumeScriptAttribute attributes[] = {
        {env.Intern("Particles.Previous.ID"), PlumeTypes::Id}};
    const PlumeCompiledScript compiled =
        doc.Compile(output, PlumeScriptRole::ParticleSpawn, attributes);
    CHECK(OnlyMessage(compiled, PlumeCompileMessageCode::PersistentIdsRequired, "Particles.ID"));
}

} // namespace rocks::plume_compiler_test
