#include "PlumeScriptTestEnv.h"

// 단계 스크립트 컴파일 시험이다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.12.4·6.12.6절):
// 그래프 → IR → VM 실행 값, 데이터셋 layout 순서, 남김 mask, uniform 재사용, 요청 오류, IR golden.
namespace rocks::plume_compiler_test {

namespace {

constexpr usize CompileRows = 5;
constexpr float CompileDeltaTime = 0.5f;
constexpr float CompileLifetime = 2.0f;
constexpr float CompileOwnerX = 10.0f;
constexpr float CompileOwnerY = 20.0f;
constexpr float CompileOwnerZ = 30.0f;
constexpr float CompileDefaultSpriteSize = 50.0f;
constexpr float CompileZetaValue = 1.0f;
constexpr float CompileAlphaValue = 2.0f;
constexpr uint64 CompileMissingNode = 0xDEADull;

float CompilePositionIn(usize row, uint32 component) noexcept {
    return static_cast<float>(row) * 2.0f + static_cast<float>(component);
}

float CompileVelocityIn(usize row, uint32 component) noexcept {
    return 1.0f - static_cast<float>(row) + static_cast<float>(component) * 0.25f;
}

Guid CompileMapInput(ScriptDoc& doc) noexcept {
    return doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
}

bool CompileNameIs(ScriptEnv& env, Name name, StringView text) noexcept {
    auto lease = env.names.Acquire(name);
    return lease && lease.Value().View() == text;
}

} // namespace

TEST(PlumeCompiler_ScriptUpdateIntegratesVelocity) {
    // Particles.Position += Particles.Velocity × Engine.DeltaTime (UE SolveForcesAndVelocity 축소).
    ScriptEnv env;
    ScriptDoc doc(env);
    const Guid map = CompileMapInput(doc);
    const Guid get = doc.MapGet({{"Particles.Position", "position"},
                                 {"Particles.Velocity", "vec3"},
                                 {"Engine.DeltaTime", "float"}});
    const Guid mul = doc.Op("Numeric::Mul");
    const Guid add = doc.Op("Numeric::Add");
    const Guid set = doc.MapSet({{"Particles.Position", "position"}});
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(map, "Output", get, "Source");
    doc.Connect(map, "Output", set, "Source");
    doc.Connect(get, "Particles.Velocity", mul, "A");
    doc.Connect(get, "Engine.DeltaTime", mul, "B");
    doc.Connect(get, "Particles.Position", add, "A");
    doc.Connect(mul, "Result", add, "B");
    doc.Connect(add, "Result", set, "Particles.Position");
    doc.Connect(set, "Dest", output, "Source");
    const PlumeScriptAttribute attributes[] = {
        {env.Intern("Particles.Position"), PlumeTypes::Position},
        {env.Intern("Particles.Velocity"), PlumeTypes::Vec3}};
    const PlumeCompiledScript compiled =
        doc.Compile(output, PlumeScriptRole::ParticleUpdate, attributes);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    REQUIRE(compiled.uniforms.Size() == 1);
    CHECK(compiled.uniforms[0].name.View() == "Engine.DeltaTime");
    CHECK(compiled.uniforms[0].type == PlumeTypes::Float);
    CHECK(compiled.uniforms[0].slotCount == 1);
    REQUIRE(compiled.attributesRead.Size() == 2);
    CHECK(CompileNameIs(env, compiled.attributesRead[0], "Particles.Position"));
    CHECK(CompileNameIs(env, compiled.attributesRead[1], "Particles.Velocity"));
    REQUIRE(compiled.attributesWritten.Size() == 1);
    CHECK(CompileNameIs(env, compiled.attributesWritten[0], "Particles.Position"));
    CHECK(compiled.particleLayout.VariableCount() == 2);

    ScriptRun run(compiled, CompileRows);
    for (usize row = 0; row < CompileRows; ++row) {
        for (uint32 component = 0; component < 3; ++component) {
            run.SetFloat("Particles.Position", component, row, CompilePositionIn(row, component));
            run.SetFloat("Particles.Velocity", component, row, CompileVelocityIn(row, component));
        }
    }

    run.SetUniform("Engine.DeltaTime", 0, FloatBits(CompileDeltaTime));
    const PlumeVmExecutionReport report = run.Execute();
    CHECK(report.outputCount[0] == static_cast<int32>(CompileRows));
    for (usize row = 0; row < CompileRows; ++row) {
        for (uint32 component = 0; component < 3; ++component) {
            CHECK(run.OutFloat("Particles.Position", component, row) ==
                  CompilePositionIn(row, component) +
                      CompileVelocityIn(row, component) * CompileDeltaTime);
            // 쓰지 않은 속성은 입력 그대로다.
            CHECK(run.OutFloat("Particles.Velocity", component, row) ==
                  CompileVelocityIn(row, component));
        }
    }
}

TEST(PlumeCompiler_ScriptSpawnWritesDefaults) {
    // 생성 단계: 쓰지 않은 속성은 기본값 표(UE 속성 기본값), 위치는
    // Engine.Emitter.SimulationPosition.
    ScriptEnv env;
    ScriptDoc doc(env);
    const Guid map = CompileMapInput(doc);
    const Guid set = doc.MapSet({{"Particles.Lifetime", "float"}});
    const Guid output = doc.Output(PlumeScriptRole::ParticleSpawn);
    doc.Connect(map, "Output", set, "Source");
    doc.Connect(set, "Dest", output, "Source");
    doc.SetValue(set, "Particles.Lifetime", FloatBytes({CompileLifetime}));
    const PlumeScriptAttribute attributes[] = {
        {env.Intern("Particles.Position"), PlumeTypes::Position},
        {env.Intern("Particles.Color"), PlumeTypes::Color},
        {env.Intern("Particles.SpriteSize"), PlumeTypes::Vec2}};
    const PlumeCompiledScript compiled =
        doc.Compile(output, PlumeScriptRole::ParticleSpawn, attributes);
    REQUIRE(compiled.succeeded);
    REQUIRE(compiled.uniforms.Size() == 1);
    CHECK(compiled.uniforms[0].name.View() == "Engine.Emitter.SimulationPosition");
    CHECK(compiled.uniforms[0].slotCount == 3);
    // 쓴 새 속성은 요청 속성 뒤다.
    REQUIRE(compiled.particleLayout.VariableCount() == 4);
    CHECK(compiled.particleLayout.Variable(3).name == "Particles.Lifetime");
    CHECK(compiled.attributesRead.IsEmpty());

    ScriptRun run(compiled, CompileRows);
    run.SetUniform("Engine.Emitter.SimulationPosition", 0, FloatBits(CompileOwnerX));
    run.SetUniform("Engine.Emitter.SimulationPosition", 1, FloatBits(CompileOwnerY));
    run.SetUniform("Engine.Emitter.SimulationPosition", 2, FloatBits(CompileOwnerZ));
    const PlumeVmExecutionReport report = run.Execute();
    CHECK(report.outputCount[0] == static_cast<int32>(CompileRows));
    for (usize row = 0; row < CompileRows; ++row) {
        CHECK(run.OutFloat("Particles.Position", 0, row) == CompileOwnerX);
        CHECK(run.OutFloat("Particles.Position", 1, row) == CompileOwnerY);
        CHECK(run.OutFloat("Particles.Position", 2, row) == CompileOwnerZ);
        for (uint32 component = 0; component < 4; ++component) {
            CHECK(run.OutFloat("Particles.Color", component, row) == 1.0f);
        }

        CHECK(run.OutFloat("Particles.SpriteSize", 0, row) == CompileDefaultSpriteSize);
        CHECK(run.OutFloat("Particles.SpriteSize", 1, row) == CompileDefaultSpriteSize);
        CHECK(run.OutFloat("Particles.Lifetime", 0, row) == CompileLifetime);
    }
}

TEST(PlumeCompiler_ScriptLayoutAppendsWrittenByName) {
    // 요청하지 않은 쓴 속성은 이름 byte 순으로 요청 속성 뒤에 붙는다(쓴 순서와 무관).
    ScriptEnv env;
    ScriptDoc doc(env);
    const Guid map = CompileMapInput(doc);
    const Guid set = doc.MapSet({{"Particles.Zeta", "float"}, {"Particles.Alpha", "float"}});
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(map, "Output", set, "Source");
    doc.Connect(set, "Dest", output, "Source");
    doc.SetValue(set, "Particles.Zeta", FloatBytes({CompileZetaValue}));
    doc.SetValue(set, "Particles.Alpha", FloatBytes({CompileAlphaValue}));
    const PlumeScriptAttribute attributes[] = {
        {env.Intern("Particles.Position"), PlumeTypes::Position}};
    const PlumeCompiledScript compiled =
        doc.Compile(output, PlumeScriptRole::ParticleUpdate, attributes);
    REQUIRE(compiled.succeeded);
    REQUIRE(compiled.particleLayout.VariableCount() == 3);
    CHECK(compiled.particleLayout.Variable(0).name == "Particles.Position");
    CHECK(compiled.particleLayout.Variable(1).name == "Particles.Alpha");
    CHECK(compiled.particleLayout.Variable(2).name == "Particles.Zeta");
    REQUIRE(compiled.attributesWritten.Size() == 2);
    CHECK(CompileNameIs(env, compiled.attributesWritten[0], "Particles.Alpha"));
    CHECK(CompileNameIs(env, compiled.attributesWritten[1], "Particles.Zeta"));

    ScriptRun run(compiled, CompileRows);
    for (usize row = 0; row < CompileRows; ++row) {
        run.SetFloat("Particles.Position", 1, row, CompilePositionIn(row, 1));
    }

    run.Execute();
    for (usize row = 0; row < CompileRows; ++row) {
        CHECK(run.OutFloat("Particles.Position", 1, row) == CompilePositionIn(row, 1));
        CHECK(run.OutFloat("Particles.Alpha", 0, row) == CompileAlphaValue);
        CHECK(run.OutFloat("Particles.Zeta", 0, row) == CompileZetaValue);
    }
}

TEST(PlumeCompiler_ScriptAliveSelectKillsRows) {
    // DataInstance.Alive = Select(Engine.ExecIndex){0: true, 1: false} — 맞는 경우가 없는 행(2
    // 이상)은 첫 경우(true)다(UE). 1행만 죽고 남은 행은 앞으로 모인다.
    ScriptEnv env;
    ScriptDoc doc(env);
    const Guid map = CompileMapInput(doc);
    const Guid get = doc.MapGet({{"Engine.ExecIndex", "int"}});
    PlumeSelectNodeProperties select(env.allocator);
    env.Pins(select.outputs, {{"Value", "bool"}});
    const Guid choose = doc.Add(PlumeNodeKind::Select, select);
    const Guid set = doc.MapSet({{"DataInstance.Alive", "bool"}});
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(map, "Output", get, "Source");
    doc.Connect(map, "Output", set, "Source");
    doc.Connect(get, "Engine.ExecIndex", choose, "Selector");
    doc.Connect(choose, "Value", set, "DataInstance.Alive");
    doc.Connect(set, "Dest", output, "Source");
    doc.SetValue(choose, "Value if 0", IntBytes({1}));
    doc.SetValue(choose, "Value if 1", IntBytes({0}));
    const PlumeScriptAttribute attributes[] = {
        {env.Intern("Particles.Position"), PlumeTypes::Position}};
    const PlumeCompiledScript compiled =
        doc.Compile(output, PlumeScriptRole::ParticleUpdate, attributes);
    REQUIRE(compiled.succeeded);
    // DataInstance.Alive는 입자 속성이 아니다(layout에 없다).
    CHECK(compiled.particleLayout.VariableCount() == 1);

    ScriptRun run(compiled, CompileRows);
    for (usize row = 0; row < CompileRows; ++row) {
        run.SetFloat("Particles.Position", 0, row, static_cast<float>(row));
    }

    const PlumeVmExecutionReport report = run.Execute();
    REQUIRE(report.outputCount[0] == static_cast<int32>(CompileRows - 1));
    for (usize row = 0; row + 1 < CompileRows; ++row) {
        const usize source = row == 0 ? 0 : row + 1;
        CHECK(run.OutFloat("Particles.Position", 0, row) == static_cast<float>(source));
    }
}

TEST(PlumeCompiler_ScriptAliveFalseKillsAll) {
    ScriptEnv env;
    ScriptDoc doc(env);
    const Guid map = CompileMapInput(doc);
    const Guid set = doc.MapSet({{"DataInstance.Alive", "bool"}});
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(map, "Output", set, "Source");
    doc.Connect(set, "Dest", output, "Source");
    doc.SetValue(set, "DataInstance.Alive", IntBytes({0}));
    const PlumeScriptAttribute attributes[] = {{env.Intern("Particles.Age"), PlumeTypes::Float}};
    const PlumeCompiledScript compiled =
        doc.Compile(output, PlumeScriptRole::ParticleUpdate, attributes);
    REQUIRE(compiled.succeeded);
    ScriptRun run(compiled, CompileRows);
    CHECK(run.Execute().outputCount[0] == 0);
}

TEST(PlumeCompiler_ScriptUniformReuse) {
    // 같은 외부 상수를 두 노드가 읽어도 uniform은 하나다.
    ScriptEnv env;
    ScriptDoc doc(env);
    const Guid map = CompileMapInput(doc);
    const Guid first = doc.MapGet({{"Engine.DeltaTime", "float"}});
    const Guid second = doc.Input("Engine.DeltaTime", "float", PlumeInputUsage::Parameter);
    const Guid add = doc.Op("Numeric::Add");
    const Guid set = doc.MapSet({{"Particles.Age", "float"}});
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(map, "Output", first, "Source");
    doc.Connect(map, "Output", set, "Source");
    doc.Connect(first, "Engine.DeltaTime", add, "A");
    doc.Connect(second, "Output", add, "B");
    doc.Connect(add, "Result", set, "Particles.Age");
    doc.Connect(set, "Dest", output, "Source");
    const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::ParticleUpdate);
    REQUIRE(compiled.succeeded);
    REQUIRE(compiled.uniforms.Size() == 1);
    ScriptRun run(compiled, CompileRows);
    run.SetUniform("Engine.DeltaTime", 0, FloatBits(CompileDeltaTime));
    run.Execute();
    for (usize row = 0; row < CompileRows; ++row) {
        CHECK(run.OutFloat("Particles.Age", 0, row) == CompileDeltaTime * 2.0f);
    }
}

TEST(PlumeCompiler_ScriptRequestErrors) {
    ScriptEnv env;
    ScriptDoc doc(env);
    const Guid map = CompileMapInput(doc);
    const Guid set = doc.MapSet({{"Particles.Age", "float"}});
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(map, "Output", set, "Source");
    doc.Connect(set, "Dest", output, "Source");
    // 입자 생성·갱신 밖 역할, CPU 밖 대상은 그래프를 보지 않는다.
    CHECK(OnlyMessage(doc.Compile(output, PlumeScriptRole::Module),
                      PlumeCompileMessageCode::UnsupportedRole, ""));
    CHECK(OnlyMessage(
        doc.Compile(output, PlumeScriptRole::ParticleUpdate, {}, {}, PlumeSimTarget::Gpu),
        PlumeCompileMessageCode::UnsupportedTarget, ""));
    // 없는 노드·출력 노드가 아닌 노드.
    CHECK(OnlyMessage(
        doc.Compile(Guid{ScriptNodeIdHigh, CompileMissingNode}, PlumeScriptRole::ParticleUpdate),
        PlumeCompileMessageCode::OutputNodeMissing, ""));
    CHECK(OnlyMessage(doc.Compile(set, PlumeScriptRole::ParticleUpdate),
                      PlumeCompileMessageCode::OutputNodeMissing, ""));
    // 출력 노드 역할이 요청 역할과 다르다(갱신 출력 노드로 생성 단계를 컴파일).
    CHECK(OnlyMessage(doc.Compile(output, PlumeScriptRole::ParticleSpawn),
                      PlumeCompileMessageCode::OutputNodeMissing, ""));
    // 같은 이름 요청 속성 둘.
    const PlumeScriptAttribute duplicate[] = {{env.Intern("Particles.Age"), PlumeTypes::Float},
                                              {env.Intern("Particles.Age"), PlumeTypes::Vec3}};
    CHECK(OnlyMessage(doc.Compile(output, PlumeScriptRole::ParticleUpdate, duplicate),
                      PlumeCompileMessageCode::TypeMismatch, "Particles.Age"));
}

TEST(PlumeCompiler_ScriptAttributeTypeConflicts) {
    // 요청 속성 타입과 다른 타입으로 쓰거나 읽으면 TypeMismatch다(요청 속성은 vec3).
    ScriptEnv env;
    const PlumeScriptAttribute attributes[] = {{env.Intern("Particles.Age"), PlumeTypes::Vec3}};
    {
        ScriptDoc doc(env);
        const Guid map = CompileMapInput(doc);
        const Guid set = doc.MapSet({{"Particles.Age", "float"}});
        const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
        doc.Connect(map, "Output", set, "Source");
        doc.Connect(set, "Dest", output, "Source");
        const PlumeCompiledScript compiled =
            doc.Compile(output, PlumeScriptRole::ParticleUpdate, attributes);
        REQUIRE(OnlyMessage(compiled, PlumeCompileMessageCode::TypeMismatch, "Particles.Age"));
        CHECK(compiled.messages[0].node == set);
    }

    ScriptDoc doc(env);
    const Guid map = CompileMapInput(doc);
    const Guid get = doc.MapGet({{"Particles.Age", "float"}});
    const Guid set = doc.MapSet({{"Particles.Mass", "float"}});
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(map, "Output", get, "Source");
    doc.Connect(map, "Output", set, "Source");
    doc.Connect(get, "Particles.Age", set, "Particles.Mass");
    doc.Connect(set, "Dest", output, "Source");
    const PlumeCompiledScript compiled =
        doc.Compile(output, PlumeScriptRole::ParticleUpdate, attributes);
    REQUIRE(OnlyMessage(compiled, PlumeCompileMessageCode::TypeMismatch, "Particles.Age"));
    CHECK(compiled.messages[0].node == get);
}

TEST(PlumeCompiler_ScriptAliveRequiresBool) {
    // DataInstance.Alive에는 bool만 쓴다.
    ScriptEnv env;
    ScriptDoc doc(env);
    const Guid map = CompileMapInput(doc);
    const Guid set = doc.MapSet({{"DataInstance.Alive", "int"}});
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(map, "Output", set, "Source");
    doc.Connect(set, "Dest", output, "Source");
    const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::ParticleUpdate);
    REQUIRE(OnlyMessage(compiled, PlumeCompileMessageCode::TypeMismatch, "DataInstance.Alive"));
    CHECK(compiled.messages[0].node == set);
}

TEST(PlumeCompiler_ScriptSpawnIdNotYet) {
    // 생성 단계의 입자 id 배정은 합성(PU4e)이다 — 그 전에는 UnsupportedFeature다.
    ScriptEnv env;
    ScriptDoc doc(env);
    const Guid map = CompileMapInput(doc);
    const Guid output = doc.Output(PlumeScriptRole::ParticleSpawn);
    doc.Connect(map, "Output", output, "Source");
    const PlumeScriptAttribute attributes[] = {{env.Intern("Particles.ID"), PlumeTypes::Id}};
    const PlumeCompiledScript compiled =
        doc.Compile(output, PlumeScriptRole::ParticleSpawn, attributes);
    REQUIRE(OnlyMessage(compiled, PlumeCompileMessageCode::UnsupportedFeature, "Particles.ID"));
    CHECK(compiled.messages[0].node == output);
}

TEST(PlumeCompiler_ScriptIrGolden) {
    // 작은 갱신 단계의 IR 글 전체다(입력 → 덧셈 → 출력, 남김 mask 상수 참).
    ScriptEnv env;
    ScriptDoc doc(env);
    // 번역 golden은 최적화하지 않는다(6.12.10절 PU4d1).
    doc.optimize = false;
    const Guid map = CompileMapInput(doc);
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
    const PlumeScriptAttribute attributes[] = {{env.Intern("Particles.Age"), PlumeTypes::Float}};
    const PlumeCompiledScript compiled =
        doc.Compile(output, PlumeScriptRole::ParticleUpdate, attributes);
    REQUIRE(compiled.succeeded);
    StringBuilder<> text(TestAllocator());
    IrText(compiled, text);
    constexpr StringView Expected = "dataset 0 in f1 i0 h0 out f1 i0 h0\n"
                                    "uniform 0 float\n"
                                    "%0 = float input 0 float 0\n"
                                    "%1 = float uniform 0\n"
                                    "%2 = float add %0 %1\n"
                                    "%3 = bool const true\n"
                                    "acquireindex 0 %3\n"
                                    "output 0 float 0 %2\n";
    CHECK(text.View() == Expected);
}

TEST(PlumeCompiler_ScriptOptimizeFolds) {
    // 구운 즉시 상수 둘의 곱은 접히고(6.12.9절 PU4d1) optimize 거짓은 곱을 남긴다. 실행 값은
    // 같다(ScriptDoc::Compile이 거짓으로도 컴파일해 맞춰 본다).
    const Array<uint8> two = FloatBytes({2.0f});
    const Array<uint8> three = FloatBytes({3.0f});
    const auto build = [&two, &three](ScriptEnv& env, ScriptDoc& doc) {
        doc.rapidIteration = false;
        const Guid map = CompileMapInput(doc);
        const Guid get = doc.MapGet({{"Particles.Age", "float"}});
        const Guid scale =
            doc.Input("Scale", "float", PlumeInputUsage::RapidIterationParameter, false, &two);
        const Guid factor =
            doc.Input("Factor", "float", PlumeInputUsage::RapidIterationParameter, false, &three);
        const Guid product = doc.Op("Numeric::Mul");
        doc.Connect(scale, "Output", product, "A");
        doc.Connect(factor, "Output", product, "B");
        const Guid add = doc.Op("Numeric::Add");
        const Guid set = doc.MapSet({{"Particles.Age", "float"}});
        const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
        doc.Connect(map, "Output", get, "Source");
        doc.Connect(map, "Output", set, "Source");
        doc.Connect(get, "Particles.Age", add, "A");
        doc.Connect(product, "Result", add, "B");
        doc.Connect(add, "Result", set, "Particles.Age");
        doc.Connect(set, "Dest", output, "Source");
        const PlumeScriptAttribute attributes[] = {
            {env.Intern("Particles.Age"), PlumeTypes::Float}};
        return doc.Compile(output, PlumeScriptRole::ParticleUpdate, attributes);
    };

    ScriptEnv env;
    ScriptDoc optimizedDoc(env);
    const PlumeCompiledScript optimized = build(env, optimizedDoc);
    REQUIRE(optimized.succeeded);
    CHECK(optimized.optimizeStats.foldedValues == 1);
    CHECK(optimized.optimizeStats.foldRuns == 1);
    StringBuilder<> text(TestAllocator());
    IrText(optimized, text);
    constexpr StringView Expected = "dataset 0 in f1 i0 h0 out f1 i0 h0\n"
                                    "%0 = float input 0 float 0\n"
                                    "%1 = float const 6\n"
                                    "%2 = float add %0 %1\n"
                                    "%3 = bool const true\n"
                                    "acquireindex 0 %3\n"
                                    "output 0 float 0 %2\n";
    CHECK(text.View() == Expected);

    ScriptDoc plainDoc(env);
    plainDoc.optimize = false;
    const PlumeCompiledScript plain = build(env, plainDoc);
    REQUIRE(plain.succeeded);
    CHECK(plain.optimizeStats.foldedValues == 0);
    CHECK(plain.ir.Instructions().Size() > optimized.ir.Instructions().Size());
}

} // namespace rocks::plume_compiler_test
