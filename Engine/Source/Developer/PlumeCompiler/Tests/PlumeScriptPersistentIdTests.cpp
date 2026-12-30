#include <PlumeTestFixtures/PlumeScriptTestEnv.h>

#include <Base/InitializerList.h>
#include <TestSupport/Test.h>

// PU4e2a 영속 ID·UniqueID 시험이다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.11-Composition.ko.md 영속 ID, UE NiagaraHlslTranslator — UniqueID =
// Engine_Emitter_TotalSpawnedParticles + ExecIndex, ID = AcquireID, 갱신 단계 UpdateID): 생성 단계
// 배정·같은 값 재사용, 이미터 이름 별칭, 갱신 단계 ID 표 갱신, 영속 ID 꺼짐 오류, 타입 충돌.
namespace rocks::plume_compiler_test {

namespace {

constexpr usize PersistentRows = 4;
constexpr int32 PersistentSpawnedBefore = 100;
constexpr int32 PersistentUpdateIds[PersistentRows] = {5, 9, 2, 7};
constexpr int32 PersistentMaxUpdateId = 9;
constexpr StringView PersistentEmitter = "Fountain";

// 맵 입력 → 출력만 있는 그래프의 출력 노드다(속성은 커밋이 채운다).
Guid PersistentEmptyGraph(ScriptDoc& doc, PlumeScriptRole role) noexcept {
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid output = doc.Output(role);
    doc.Connect(map, "Output", output, "Source");
    return output;
}

// 맵 입력 → MapGet(name) → MapSet(target) → 출력 그래프의 출력 노드다.
Guid PersistentCopyGraph(ScriptDoc& doc, PlumeScriptRole role, StringView name, StringView target,
                         StringView type) noexcept {
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid get = doc.MapGet({{name, type}});
    const Guid set = doc.MapSet({{target, type}});
    const Guid output = doc.Output(role);
    doc.Connect(map, "Output", get, "Source");
    doc.Connect(map, "Output", set, "Source");
    doc.Connect(get, name, set, target);
    doc.Connect(set, "Dest", output, "Source");
    return output;
}

} // namespace

TEST(PlumeCompiler_PersistentSpawnAssigns) {
    // 생성 단계: UniqueID = TotalSpawnedParticles + 행, ID = 실행 시작 free 목록 끝부터(행 r →
    // Capacity − 1 − r), tag는 acquireTag. 받은 ID는 spawnedIds에 행 순서로 붙는다.
    ScriptEnv env;
    ScriptDoc doc(env);
    const Guid output = PersistentEmptyGraph(doc, PlumeScriptRole::ParticleSpawn);
    const PlumeScriptAttribute attributes[] = {{env.Intern("Particles.ID"), PlumeTypes::Id},
                                               {env.Intern("Particles.UniqueID"), PlumeTypes::Int}};
    const PlumeCompiledScript compiled =
        doc.Compile(output, PlumeScriptRole::ParticleSpawn, attributes);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    ScriptRun run(compiled, PersistentRows);
    run.SetUniform("Engine.Emitter.TotalSpawnedParticles", 0,
                   static_cast<uint32>(PersistentSpawnedBefore));
    run.Execute();
    for (usize row = 0; row < PersistentRows; ++row) {
        const int32 expected = static_cast<int32>(ScriptRunIdCapacity - 1 - row);
        CHECK(run.OutInt("Particles.UniqueID", 0, row) ==
              PersistentSpawnedBefore + static_cast<int32>(row));
        CHECK(run.OutInt("Particles.ID", 0, row) == expected);
        CHECK(run.OutInt("Particles.ID", 1, row) == run.ids.acquireTag);
        CHECK(run.ids.spawnedIds[row] == expected);
    }

    CHECK(run.ids.freeCount == static_cast<int32>(ScriptRunIdCapacity - PersistentRows));
    CHECK(run.ids.spawnedCount == static_cast<int32>(PersistentRows));
}

TEST(PlumeCompiler_PersistentSpawnReadsSameId) {
    // 생성 단계에서 그래프가 읽은 ID·UniqueID는 커밋 값과 같다(배정은 한 번 — free 목록은 행
    // 수만큼만 준다).
    ScriptEnv env;
    for (const bool unique : {false, true}) {
        ScriptDoc doc(env);
        const StringView name = unique ? StringView("Particles.UniqueID") : "Particles.ID";
        const StringView target = unique ? StringView("Particles.Copy") : "Particles.Owner";
        const StringView type = unique ? StringView("int") : "id";
        const Guid output =
            PersistentCopyGraph(doc, PlumeScriptRole::ParticleSpawn, name, target, type);
        const PlumeTypeId typeId = unique ? PlumeTypes::Int : PlumeTypes::Id;
        const PlumeScriptAttribute attributes[] = {
            {env.Intern("Particles.ID"), PlumeTypes::Id},
            {env.Intern("Particles.UniqueID"), PlumeTypes::Int},
            {env.Intern(target), typeId}};
        const PlumeCompiledScript compiled =
            doc.Compile(output, PlumeScriptRole::ParticleSpawn, attributes);
        REQUIRE(compiled.succeeded);
        ScriptRun run(compiled, PersistentRows);
        run.SetUniform("Engine.Emitter.TotalSpawnedParticles", 0,
                       static_cast<uint32>(PersistentSpawnedBefore));
        run.Execute();
        for (usize row = 0; row < PersistentRows; ++row) {
            CHECK(run.OutInt(target, 0, row) == run.OutInt(name, 0, row));
        }

        CHECK(run.ids.freeCount == static_cast<int32>(ScriptRunIdCapacity - PersistentRows));
    }
}

TEST(PlumeCompiler_PersistentUniqueIdEmitterAlias) {
    // 이미터 이름이 있으면 UniqueID 기준 값은 Engine.<이름>.TotalSpawnedParticles uniform이다.
    // UniqueID를 쓰지 않으면 그 uniform도 없다.
    ScriptEnv env;
    for (const bool uniqueUsed : {true, false}) {
        ScriptDoc doc(env);
        doc.emitterName = PersistentEmitter;
        const Guid output = PersistentEmptyGraph(doc, PlumeScriptRole::ParticleSpawn);
        const PlumeScriptAttribute withUnique[] = {
            {env.Intern("Particles.ID"), PlumeTypes::Id},
            {env.Intern("Particles.UniqueID"), PlumeTypes::Int}};
        const PlumeScriptAttribute idOnly[] = {{env.Intern("Particles.ID"), PlumeTypes::Id}};
        const PlumeCompiledScript compiled =
            uniqueUsed ? doc.Compile(output, PlumeScriptRole::ParticleSpawn, withUnique)
                       : doc.Compile(output, PlumeScriptRole::ParticleSpawn, idOnly);
        REQUIRE(compiled.succeeded);
        bool aliased = false;
        bool plain = false;
        for (const PlumeCompiledUniform& uniform : compiled.uniforms) {
            aliased = aliased || uniform.name.View() == "Engine.Fountain.TotalSpawnedParticles";
            plain = plain || uniform.name.View() == "Engine.Emitter.TotalSpawnedParticles";
        }

        CHECK(aliased == uniqueUsed);
        CHECK(!plain);
    }
}

TEST(PlumeCompiler_PersistentUpdateTable) {
    // 갱신 단계: 남은 행은 idToIndex[id] = 출력 위치, maxUsedId는 남은 ID 최대값이다. 배정은 없다.
    ScriptEnv env;
    ScriptDoc doc(env);
    const Guid output = PersistentEmptyGraph(doc, PlumeScriptRole::ParticleUpdate);
    const PlumeScriptAttribute attributes[] = {{env.Intern("Particles.ID"), PlumeTypes::Id}};
    const PlumeCompiledScript compiled =
        doc.Compile(output, PlumeScriptRole::ParticleUpdate, attributes);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    ScriptRun run(compiled, PersistentRows);
    for (usize row = 0; row < PersistentRows; ++row) {
        run.SetInt("Particles.ID", 0, row, PersistentUpdateIds[row]);
    }

    run.Execute();
    for (usize row = 0; row < PersistentRows; ++row) {
        CHECK(run.OutInt("Particles.ID", 0, row) == PersistentUpdateIds[row]);
        CHECK(run.ids.idToIndex[static_cast<usize>(PersistentUpdateIds[row])] ==
              static_cast<int32>(row));
    }

    CHECK(run.ids.maxUsedId == PersistentMaxUpdateId);
    CHECK(run.ids.freeCount == static_cast<int32>(ScriptRunIdCapacity));
    CHECK(run.ids.spawnedCount == 0);
}

TEST(PlumeCompiler_PersistentUpdateReturnsDeadIds) {
    // 갱신 단계에서 죽은 행(Select(Engine.ExecIndex){1: false})의 ID는 idToIndex −1이 되고 free
    // 목록 끝에 붙는다. 남은 행은 앞으로 모인 출력 위치를 받는다.
    ScriptEnv env;
    ScriptDoc doc(env);
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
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
    const PlumeScriptAttribute attributes[] = {{env.Intern("Particles.ID"), PlumeTypes::Id}};
    const PlumeCompiledScript compiled =
        doc.Compile(output, PlumeScriptRole::ParticleUpdate, attributes);
    REQUIRE(compiled.succeeded);
    ScriptRun run(compiled, PersistentRows);
    // 행의 ID는 모두 쓰는 중이다(free 목록 비움).
    run.ids.freeCount = 0;
    for (usize row = 0; row < PersistentRows; ++row) {
        run.SetInt("Particles.ID", 0, row, PersistentUpdateIds[row]);
    }

    const PlumeVmExecutionReport report = run.Execute();
    CHECK(report.outputCount[0] == PersistentRows - 1);
    CHECK(run.ids.idToIndex[static_cast<usize>(PersistentUpdateIds[0])] == 0);
    CHECK(run.ids.idToIndex[static_cast<usize>(PersistentUpdateIds[1])] == -1);
    CHECK(run.ids.idToIndex[static_cast<usize>(PersistentUpdateIds[2])] == 1);
    CHECK(run.ids.idToIndex[static_cast<usize>(PersistentUpdateIds[3])] == 2);
    REQUIRE(run.ids.freeCount == 1);
    CHECK(run.ids.freeIds[0] == PersistentUpdateIds[1]);
    CHECK(run.OutInt("Particles.ID", 0, 1) == PersistentUpdateIds[2]);
}

TEST(PlumeCompiler_PersistentIdsRequired) {
    // 속성 목록에 Particles.ID가 없으면 생성·갱신 단계의 ID 읽기와 Previous.ID 원본은
    // PersistentIdsRequired다(한 번). UniqueID는 영속 ID와 무관하게 읽는다.
    ScriptEnv env;
    for (const PlumeScriptRole role :
         {PlumeScriptRole::ParticleSpawn, PlumeScriptRole::ParticleUpdate}) {
        ScriptDoc doc(env);
        const Guid output = PersistentCopyGraph(doc, role, "Particles.ID", "Particles.Owner", "id");
        const PlumeScriptAttribute attributes[] = {{env.Intern("Particles.Owner"), PlumeTypes::Id}};
        const PlumeCompiledScript compiled = doc.Compile(output, role, attributes);
        CHECK(
            OnlyMessage(compiled, PlumeCompileMessageCode::PersistentIdsRequired, "Particles.ID"));
    }

    {
        ScriptDoc doc(env);
        const Guid output = PersistentEmptyGraph(doc, PlumeScriptRole::ParticleUpdate);
        const PlumeScriptAttribute attributes[] = {
            {env.Intern("Particles.Previous.ID"), PlumeTypes::Id}};
        const PlumeCompiledScript compiled =
            doc.Compile(output, PlumeScriptRole::ParticleUpdate, attributes);
        CHECK(
            OnlyMessage(compiled, PlumeCompileMessageCode::PersistentIdsRequired, "Particles.ID"));
    }

    ScriptDoc doc(env);
    const Guid output = PersistentCopyGraph(doc, PlumeScriptRole::ParticleSpawn,
                                            "Particles.UniqueID", "Particles.Copy", "int");
    const PlumeScriptAttribute attributes[] = {{env.Intern("Particles.Copy"), PlumeTypes::Int}};
    const PlumeCompiledScript compiled =
        doc.Compile(output, PlumeScriptRole::ParticleSpawn, attributes);
    REQUIRE(compiled.succeeded);
    ScriptRun run(compiled, PersistentRows);
    run.SetUniform("Engine.Emitter.TotalSpawnedParticles", 0,
                   static_cast<uint32>(PersistentSpawnedBefore));
    run.Execute();
    CHECK(run.OutInt("Particles.Copy", 0, PersistentRows - 1) ==
          PersistentSpawnedBefore + static_cast<int32>(PersistentRows - 1));
}

TEST(PlumeCompiler_PersistentWritesAreEngineManaged) {
    // 그래프가 ID·UniqueID를 쓰면 EngineManagedWrite다(영속 ID를 켠 생성 단계도).
    ScriptEnv env;
    for (const bool unique : {false, true}) {
        ScriptDoc doc(env);
        const StringView name = unique ? StringView("Particles.UniqueID") : "Particles.ID";
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid set = doc.MapSet({{name, unique ? StringView("int") : "id"}});
        const Guid output = doc.Output(PlumeScriptRole::ParticleSpawn);
        doc.Connect(map, "Output", set, "Source");
        doc.Connect(set, "Dest", output, "Source");
        const PlumeScriptAttribute attributes[] = {
            {env.Intern("Particles.ID"), PlumeTypes::Id},
            {env.Intern("Particles.UniqueID"), PlumeTypes::Int}};
        const PlumeCompiledScript compiled =
            doc.Compile(output, PlumeScriptRole::ParticleSpawn, attributes);
        CHECK(OnlyMessage(compiled, PlumeCompileMessageCode::EngineManagedWrite, name));
    }
}

TEST(PlumeCompiler_PersistentTypeMismatch) {
    // 생성 단계 ID는 id, UniqueID는 int여야 한다 — 다르면 TypeMismatch다.
    ScriptEnv env;
    for (const bool unique : {false, true}) {
        ScriptDoc doc(env);
        const Guid output = PersistentEmptyGraph(doc, PlumeScriptRole::ParticleSpawn);
        const StringView name = unique ? StringView("Particles.UniqueID") : "Particles.ID";
        const PlumeScriptAttribute attributes[] = {{env.Intern(name), PlumeTypes::Float}};
        const PlumeCompiledScript compiled =
            doc.Compile(output, PlumeScriptRole::ParticleSpawn, attributes);
        CHECK(OnlyMessage(compiled, PlumeCompileMessageCode::TypeMismatch, name));
    }
}

} // namespace rocks::plume_compiler_test
