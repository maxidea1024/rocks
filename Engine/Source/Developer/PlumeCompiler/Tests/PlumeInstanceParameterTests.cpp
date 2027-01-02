#include <PlumeTestFixtures/PlumeDataRunTestEnv.h>
#include <PlumeTestFixtures/PlumeSystemBindTestEnv.h>
#include <PlumeTestFixtures/PlumeSystemTestEnv.h>

#include <Base/InitializerList.h>
#include <Core/Encoding/ByteReader.h>
#include <Plume/PlumeCompiledFormat.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeEngineConstants.h>
#include <Plume/PlumeEngineTypes.h>
#include <PlumeCompiler/PlumeCompiledSystemWriter.h>
#include <PlumeVm/PlumeVmProgram.h>
#include <TestSupport/Test.h>

// PU5a 시스템 단계 인스턴스 매개변수 시험이다(Docs/Design/Plume/08-Simulation/
// 08.15-Pu5aInstanceParameters.ko.md 8.15.6절): 판정(User.·Engine.Owner.·Engine.System.·
// Engine.<f>. 읽기는 데이터셋 1 열, 전역 엔진 값·입자 단계는 uniform), 목록(대소문자만 다른 이름
// 하나·타입 다름 TypeMismatch·생성·갱신 따로), 프로그램 데이터셋 수, 묶음 실행 = 한 행씩 실행
// (bit), 이미터 틀 Engine.Emitter.X → 이미터마다 열, 결과 형식 왕복과 옛 판 Unsupported.
namespace rocks::plume_compiler_test {

namespace {

constexpr usize ParamRows = 3;
// VM chunk(128행)보다 많은 행이다(묶음 = 한 행씩 시험).
constexpr usize ParamBatchRows = 300;
constexpr float ParamDeltaTime = 0.125f;
constexpr int32 ParamEmitterBase = 100;
constexpr int32 ParamNoEmitter = -1;
constexpr usize ParamVersionOffset = 4;
constexpr uint32 ParamOldVersion = 3;

float ParamAge(usize row) noexcept {
    return static_cast<float>(row) * 0.37f + 0.1f;
}

float ParamHere(usize row) noexcept {
    return 1.5f - static_cast<float>(row) * 0.01f;
}

float ParamPosition(usize row, uint32 component) noexcept {
    return static_cast<float>(row) * 2.0f + static_cast<float>(component) + 0.25f;
}

int32 ParamState(usize row) noexcept {
    return static_cast<int32>(row % 4);
}

// 프로그램을 읽는다(실패면 시험 준비 실패).
PlumeVmProgram ParamProgram(Span<const uint8> bytecode) noexcept {
    PlumeVmProgram program;
    PlumeVmLoadRejection rejection;
    Need(static_cast<bool>(PlumeVmProgram::Load(bytecode, program, rejection)),
         "parameter test program was rejected");
    return program;
}

// 컴파일 결과 프로그램이 매개변수 목록과 맞는가(08.15.4절 일치 규칙).
bool ParamProgramFits(const PlumeCompiledScript& compiled) noexcept {
    const PlumeVmProgram program = ParamProgram(compiled.vm.bytecode.View());
    const PlumeDataSetLayout layout = VmRunParameterLayout(compiled.parameters.View());
    return ParameterProgramFits(program, layout);
}

// 판정 시험 그래프다: reads[i]를 writes[i]에 옮기는 role 단계 스크립트(읽기마다 MapGet 노드
// 하나 — 같은 이름을 다른 타입·대소문자로 읽을 수 있게). emitter가 있으면 요청의 이미터 목록에
// 두고 MapSet 뒤에 그 이미터 틀(role과 같은 생성·갱신)을 잇는다(Engine.<f>. 판정용).
PlumeCompiledScript ParamCopyScript(ScriptEnv& env, PlumeScriptRole role,
                                    std::initializer_list<ScriptPin> reads,
                                    std::initializer_list<ScriptPin> writes,
                                    const PlumeStageEmitter* emitter = nullptr) noexcept {
    ScriptDoc doc(env);
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid set = doc.MapSet(writes);
    const Guid output = doc.Output(role);
    doc.Connect(map, "Output", set, "Source");
    const ScriptPin* write = writes.begin();
    for (const ScriptPin& read : reads) {
        const Guid get = doc.MapGet({read});
        doc.Connect(map, "Output", get, "Source");
        doc.Connect(get, read.name, set, write->name);
        ++write;
    }

    if (emitter == nullptr) {
        doc.Connect(set, "Dest", output, "Source");
    } else {
        doc.emitters = Span<const PlumeStageEmitter>(emitter, 1);
        const PlumeScriptRole frame = role == PlumeScriptRole::SystemSpawn
                                          ? PlumeScriptRole::EmitterSpawn
                                          : PlumeScriptRole::EmitterUpdate;
        StageChain(doc, set, "Dest", {StageEmitterRef(doc, emitter->id, frame)}, output);
    }

    return doc.Compile(output, role);
}

// 묶음 시험 값을 행 first부터 run의 rows행에 채운다.
void ParamFillBatch(ScriptRun& run, usize first) noexcept {
    run.SetUniform("Engine.DeltaTime", 0, FloatBits(ParamDeltaTime));
    for (usize row = 0; row < run.data.rowCount; ++row) {
        const usize source = first + row;
        run.SetParameter("Engine.System.Age", 0, row, FloatBits(ParamAge(source)));
        run.SetParameter("User.Here", 0, row, FloatBits(ParamHere(source)));
        for (uint32 component = 0; component < 3; ++component) {
            run.SetParameter("Engine.Owner.Position", component, row,
                             FloatBits(ParamPosition(source, component)));
        }

        run.SetParameter("Engine.Owner.ExecutionState", 0, row,
                         static_cast<uint32>(ParamState(source)));
    }
}

// 두 이미터(A·B)를 지나는 시스템 문서다: 생성은 System.ExecutionState·System.SpawnOnly ←
// User.SpawnOnly, 갱신은 System.S ← User.Scale·System.M ← User.Missing 뒤 이미터 틀 A·B.
struct ParamSystemDoc {
    explicit ParamSystemDoc(ScriptEnv& env) noexcept : doc(env) {
        const Guid spawnMap = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        spawn = doc.Output(PlumeScriptRole::SystemSpawn);
        const Guid state = doc.MapSet({{"System.ExecutionState", PlumeExecutionStateTypeName},
                                       {"System.SpawnOnly", "float"}});
        doc.SetValue(state, "System.ExecutionState", IntBytes({0}));
        const Guid spawnGet = doc.MapGet({{"User.SpawnOnly", "float"}});
        doc.Connect(spawnMap, "Output", state, "Source");
        doc.Connect(spawnMap, "Output", spawnGet, "Source");
        doc.Connect(spawnGet, "User.SpawnOnly", state, "System.SpawnOnly");
        StageChain(doc, state, "Dest",
                   {StageEmitterRef(doc, StageEmitterId(0), PlumeScriptRole::EmitterSpawn),
                    StageEmitterRef(doc, StageEmitterId(1), PlumeScriptRole::EmitterSpawn)},
                   spawn);

        const Guid updateMap = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        update = doc.Output(PlumeScriptRole::SystemUpdate);
        const Guid get = doc.MapGet({{"User.Scale", "float"}, {"User.Missing", "float"}});
        const Guid set = doc.MapSet({{"System.S", "float"}, {"System.M", "float"}});
        doc.Connect(updateMap, "Output", get, "Source");
        doc.Connect(updateMap, "Output", set, "Source");
        doc.Connect(get, "User.Scale", set, "System.S");
        doc.Connect(get, "User.Missing", set, "System.M");
        StageChain(doc, set, "Dest",
                   {StageEmitterRef(doc, StageEmitterId(0), PlumeScriptRole::EmitterUpdate),
                    StageEmitterRef(doc, StageEmitterId(1), PlumeScriptRole::EmitterUpdate)},
                   update);
    }

    PlumeCompiledSystem Compile(ScriptEnv& env, Span<const PlumeSystemCompileEmitter> emitters,
                                Span<const PlumeUserParameterDecl> users) noexcept {
        doc.Canonicalize();
        PlumeSystemCompileRequest request{doc.document, env.registry};
        request.spawnOutput = spawn;
        request.updateOutput = update;
        request.emitters = emitters;
        request.userParameters = users;
        auto compiled = CompilePlumeSystem(request);
        Need(static_cast<bool>(compiled), "CompilePlumeSystem failed");
        return Move(compiled.Value());
    }

    ScriptDoc doc;
    Guid spawn;
    Guid update;
};

// 이미터 갱신 틀이 Engine.Emitter.NumParticles를 Emitter.Count에 쓰는 이미터다.
void ParamCountEmitter(SystemEmitterDoc& emitter) noexcept {
    emitter.Pass(emitter.emitterSpawn);
    SystemReads(emitter, emitter.emitterUpdate,
                {{"Engine.Emitter.NumParticles", "int", "Emitter.Count"}});
    emitter.Pass(emitter.particleSpawn);
    emitter.Pass(emitter.particleUpdate);
}

// script의 매개변수 name 근원이 {kind, index, emitter}인가.
bool ParamSourceIs(const PlumeCompiledScript& script, StringView name, PlumeUniformSourceKind kind,
                   int32 index, int32 emitter) noexcept {
    if (script.parameterSources.Size() != script.parameters.Size()) {
        return false;
    }

    for (usize parameter = 0; parameter < script.parameters.Size(); ++parameter) {
        if (script.parameters[parameter].name.View() == name) {
            const PlumeUniformSource& source = script.parameterSources[parameter];
            return source.kind == kind && source.index == index && source.emitter == emitter;
        }
    }

    return false;
}

int32 ParamEngineIndex(StringView name) noexcept {
    const PlumeEngineConstant* constant = FindPlumeEngineConstant(name);
    Need(constant != nullptr, "parameter test engine constant is missing");
    return static_cast<int32>(constant - PlumeEngineConstants().Data());
}

// 이미터 틀 시험의 엔진·User 값이다(행마다 다름): NumParticles는 (이미터 + 1) × 100 + 행,
// User.Scale은 0.5 + 행, User.SpawnOnly는 행 × 3.
uint32 ParamSystemValues(PlumeUniformSourceKind kind, StringView name, uint32 component,
                         int32 emitter, usize row) noexcept {
    if (component != 0) {
        return 0;
    }

    if (kind == PlumeUniformSourceKind::Engine && name == "Engine.Emitter.NumParticles") {
        return static_cast<uint32>((emitter + 1) * ParamEmitterBase + static_cast<int32>(row));
    }

    if (kind == PlumeUniformSourceKind::User && name == "User.Scale") {
        return FloatBits(0.5f + static_cast<float>(row));
    }

    if (kind == PlumeUniformSourceKind::User && name == "User.SpawnOnly") {
        return FloatBits(static_cast<float>(row) * 3.0f);
    }

    return 0;
}

} // namespace

TEST(PlumeCompiler_ParameterJudgment) {
    // 시스템 갱신: Engine.Owner.Position·Engine.System.Age·User.Here(User.HERE는 같은 이름)·
    // User.Gone·User.Flag(bool)는 매개변수(처음 읽은 차례 — 타입 그대로), 전역 Engine.DeltaTime은
    // uniform이다. 행마다 다른 매개변수 값이 그 행으로 간다. 입자 갱신의 Engine.Owner.Position은
    // uniform이고 데이터셋은 하나다.
    ScriptEnv env;
    const PlumeCompiledScript compiled = ParamCopyScript(env, PlumeScriptRole::SystemUpdate,
                                                         {{"Engine.DeltaTime", "float"},
                                                          {"Engine.Owner.Position", "position"},
                                                          {"Engine.System.Age", "float"},
                                                          {"User.Here", "float"},
                                                          {"User.HERE", "float"},
                                                          {"User.Gone", "float"},
                                                          {"User.Flag", "bool"}},
                                                         {{"System.D", "float"},
                                                          {"System.P", "position"},
                                                          {"System.A", "float"},
                                                          {"System.U", "float"},
                                                          {"System.V", "float"},
                                                          {"System.G", "float"},
                                                          {"System.F", "bool"}});
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    REQUIRE(compiled.uniforms.Size() == 1);
    CHECK(compiled.uniforms[0].name.View() == "Engine.DeltaTime");
    REQUIRE(compiled.parameters.Size() == 5);
    const auto typeOf = [&compiled](StringView name) noexcept {
        const PlumeCompiledParameter* parameter = FindParameter(compiled, name);
        return parameter != nullptr ? parameter->type : PlumeTypeId();
    };
    CHECK(typeOf("Engine.Owner.Position") == PlumeTypes::Position);
    CHECK(typeOf("Engine.System.Age") == PlumeTypes::Float);
    CHECK(typeOf("User.Here") == PlumeTypes::Float);
    CHECK(typeOf("User.Gone") == PlumeTypes::Float);
    CHECK(typeOf("User.Flag") == PlumeTypes::Bool);
    CHECK(FindParameter(compiled, "User.HERE") == nullptr);
    CHECK(ParamProgramFits(compiled));
    CHECK(compiled.parameterSources.IsEmpty());

    ScriptRun run(compiled, ParamRows);
    CHECK(run.parameterLayout.FloatComponentCount() == 6);
    CHECK(run.parameterLayout.Int32ComponentCount() == 1);
    run.SetUniform("Engine.DeltaTime", 0, FloatBits(ParamDeltaTime));
    for (usize row = 0; row < ParamRows; ++row) {
        for (uint32 component = 0; component < 3; ++component) {
            run.SetParameter("Engine.Owner.Position", component, row,
                             FloatBits(ParamPosition(row, component)));
        }

        run.SetParameter("Engine.System.Age", 0, row, FloatBits(ParamAge(row)));
        run.SetParameter("User.Here", 0, row, FloatBits(ParamHere(row)));
        run.SetParameter("User.Gone", 0, row, FloatBits(ParamAge(row) + 10.0f));
        run.SetParameter("User.Flag", 0, row, row % 2 == 1 ? 0xFFFFFFFFu : 0u);
    }

    run.Execute();
    for (usize row = 0; row < ParamRows; ++row) {
        CHECK(run.OutFloat("System.D", 0, row) == ParamDeltaTime);
        for (uint32 component = 0; component < 3; ++component) {
            CHECK(run.OutFloat("System.P", component, row) == ParamPosition(row, component));
        }

        CHECK(run.OutFloat("System.A", 0, row) == ParamAge(row));
        CHECK(run.OutFloat("System.U", 0, row) == ParamHere(row));
        CHECK(run.OutFloat("System.V", 0, row) == ParamHere(row));
        CHECK(run.OutFloat("System.G", 0, row) == ParamAge(row) + 10.0f);
        CHECK((run.OutInt("System.F", 0, row) != 0) == (row % 2 == 1));
    }

    const PlumeCompiledScript particle =
        ParamCopyScript(env, PlumeScriptRole::ParticleUpdate,
                        {{"Engine.Owner.Position", "position"}, {"User.Here", "float"}},
                        {{"Particles.P", "position"}, {"Particles.U", "float"}});
    REQUIRE(particle.succeeded);
    CHECK(particle.parameters.IsEmpty());
    CHECK(StageUniform(particle, "Engine.Owner.Position") != nullptr);
    CHECK(StageUniform(particle, "User.Here") != nullptr);
    CHECK(ParamProgramFits(particle));
}

TEST(PlumeCompiler_InputNameNewToPool) {
    // 다른 pool에서 저장한 Input 노드(패키지에서 읽은 엔진 모듈처럼)의 이름은 컴파일하는 pool에
    // 없을 수 있다. 그래도 속성 오류가 아니라 그 이름의 매개변수 읽기다(2027-01-01 Sandbox에서
    // 엔진 모듈 입력 100건이 InvalidNodeProperties였다).
    constexpr StringView unique = "User.OnlyInAuthorPool";
    ScriptEnv author;
    PlumeInputNodeProperties properties(author.allocator);
    properties.name = author.Intern(unique);
    properties.type = author.Intern("float");
    const Array<uint8> bytes = author.Save(properties);

    ScriptEnv env;
    ScriptDoc doc(env);
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid input = doc.Add(PlumeNodeKind::Input, bytes);
    const Guid set = doc.MapSet({{"System.Copy", "float"}});
    const Guid output = doc.Output(PlumeScriptRole::SystemUpdate);
    doc.Connect(map, "Output", set, "Source");
    doc.Connect(input, "Output", set, "System.Copy");
    doc.Connect(set, "Dest", output, "Source");
    // 시험의 전제: 이름은 컴파일 전까지 이 pool에 없다.
    REQUIRE(!env.names.TryFind(unique));

    const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::SystemUpdate);
    PrintCompileMessages(compiled.messages);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    const PlumeCompiledParameter* parameter = FindParameter(compiled, unique);
    REQUIRE(parameter != nullptr);
    CHECK(parameter->type == PlumeTypes::Float);
    CHECK(ParamProgramFits(compiled));
}

TEST(PlumeCompiler_ParameterLists) {
    // 같은 이름을 다른 타입으로 읽으면 TypeMismatch다(half 타입과 섞여도 — 어느 차례든). half 타입
    // User 읽기는 float 열로 넓힌 매개변수다(Docs/Design/Plume/12-GameplayIntegration/
    // 12.12-Pu11a2CollectionRuntime.ko.md 12.12.10절 PUD548). Engine.<f>.의 이미터 이름은
    // 대소문자를 가리지 않고, 없는 이미터 이름은 매개변수가 아니다.
    ScriptEnv env;
    const PlumeCompiledScript mismatch = ParamCopyScript(
        env, PlumeScriptRole::SystemSpawn, {{"User.Here", "float"}, {"User.Here", "int"}},
        {{"System.X", "float"}, {"System.Y", "int"}});
    CHECK(!mismatch.succeeded);
    CHECK(CountMessages(mismatch, PlumeCompileMessageCode::TypeMismatch) == 1);
    const PlumeCompileMessage* message =
        StageMessage(mismatch, PlumeCompileMessageCode::TypeMismatch);
    REQUIRE(message != nullptr);
    CHECK(message->subject.View() == "User.Here");

    const PlumeCompiledScript none = ParamCopyScript(
        env, PlumeScriptRole::SystemSpawn, {{"Engine.DeltaTime", "float"}, {"User.H", "half"}},
        {{"System.D", "float"}, {"System.H", "half"}});
    REQUIRE(none.succeeded);
    const PlumeCompiledParameter* widened = FindParameter(none, "User.H");
    REQUIRE(widened != nullptr);
    CHECK(widened->type == PlumeTypes::Half);
    CHECK(StageUniform(none, "User.H") == nullptr);
    CHECK(ParamProgramFits(none));

    for (const bool halfFirst : {false, true}) {
        const ScriptPin half{"User.H", "half"};
        const ScriptPin full{"User.H", "float"};
        const PlumeCompiledScript mixed = ParamCopyScript(
            env, PlumeScriptRole::SystemUpdate, {halfFirst ? half : full, halfFirst ? full : half},
            {{"System.A", halfFirst ? "half" : "float"},
             {"System.B", halfFirst ? "float" : "half"}});
        CHECK(!mixed.succeeded);
        CHECK(CountMessages(mixed, PlumeCompileMessageCode::TypeMismatch) == 1);
        const PlumeCompileMessage* mixedMessage =
            StageMessage(mixed, PlumeCompileMessageCode::TypeMismatch);
        REQUIRE(mixedMessage != nullptr);
        CHECK(mixedMessage->subject.View() == "User.H");
    }

    StageEmitterDoc emitterA(env);
    emitterA.doc.Connect(emitterA.map, "Output", emitterA.update, "Source");
    const PlumeStageEmitter emitter = emitterA.Entry(1, SystemEmitterA);
    const PlumeCompiledScript cased =
        ParamCopyScript(env, PlumeScriptRole::SystemUpdate,
                        {{"Engine.a.NumParticles", "int"}, {"Engine.Fountain.NumParticles", "int"}},
                        {{"System.N", "int"}, {"System.F", "int"}}, &emitter);
    REQUIRE(cased.succeeded);
    REQUIRE(cased.parameters.Size() == 1);
    CHECK(cased.parameters[0].name.View() == "Engine.a.NumParticles");
    CHECK(StageUniform(cased, "Engine.Fountain.NumParticles") != nullptr);
    CHECK(ParamProgramFits(cased));
}

TEST(PlumeCompiler_ParameterSourcesWithLiveConstant) {
    // 판정의 근원 쪽(8.15.6절): 시스템 갱신이 호출 G의 즉시 상수(Module.Accel → Constants.G.Accel
    // — 호출 이름 User는 예약 namespace라 못 쓴다) 뒤 Engine.DeltaTime·Engine.Owner.Position·
    // Engine.System.Age·있는 User.Accel·없는 User.Gone을 읽음 → 매개변수 넷(차례 그대로, 근원
    // Engine·Engine·User·Unbound), uniform 둘(Engine.DeltaTime — Engine, 즉시 상수 —
    // LiveConstant), ParameterNotProvided 하나.
    ScriptEnv env;
    ScriptDoc accel(env);
    SystemAccelModule(accel, "float", "System.Acc");
    ScriptLibrary scripts;
    scripts.Add(CallScriptId(1), accel);
    SystemEmitterDoc emitterA(env);
    emitterA.Pass(emitterA.emitterSpawn);
    emitterA.Pass(emitterA.emitterUpdate);
    emitterA.Pass(emitterA.particleSpawn);
    emitterA.Pass(emitterA.particleUpdate);
    SystemDoc system(env, true, StringView(), {}, true);
    system.scripts = &scripts;
    const PlumeUserParameterDecl users[] = {{env.Intern("User.Accel"), PlumeTypes::Float}};
    system.userParameters = users;
    ScriptDoc& doc = system.doc;
    const Guid call = ModuleCall(doc, "G", CallScriptId(1));
    const Guid get = doc.MapGet({{"Engine.DeltaTime", "float"},
                                 {"Engine.Owner.Position", "position"},
                                 {"Engine.System.Age", "float"},
                                 {"User.Accel", "float"},
                                 {"User.Gone", "float"}});
    const Guid set = doc.MapSet({{"System.D", "float"},
                                 {"System.P", "position"},
                                 {"System.A", "float"},
                                 {"System.U", "float"},
                                 {"System.G", "float"}});
    doc.Connect(system.updateMap, "Output", call, "Source");
    doc.Connect(call, "Dest", get, "Source");
    doc.Connect(call, "Dest", set, "Source");
    doc.Connect(get, "Engine.DeltaTime", set, "System.D");
    doc.Connect(get, "Engine.Owner.Position", set, "System.P");
    doc.Connect(get, "Engine.System.Age", set, "System.A");
    doc.Connect(get, "User.Accel", set, "System.U");
    doc.Connect(get, "User.Gone", set, "System.G");
    system.CloseUpdate(set, "Dest");
    PlumeSystemCompileEmitter emitters[] = {emitterA.Entry(0, SystemEmitterA)};
    const PlumeCompiledSystem compiled = system.Compile(env, emitters);
    REQUIRE(compiled.succeeded);
    CHECK(SystemOnly(compiled, PlumeCompileMessageCode::ParameterNotProvided, "User.Gone"));

    using Kind = PlumeUniformSourceKind;
    const PlumeCompiledScript& update = compiled.systemUpdate;
    REQUIRE(update.parameters.Size() == 4);
    CHECK(update.parameters[0].name.View() == "Engine.Owner.Position");
    CHECK(update.parameters[1].name.View() == "Engine.System.Age");
    CHECK(update.parameters[2].name.View() == "User.Accel");
    CHECK(update.parameters[3].name.View() == "User.Gone");
    CHECK(ParamSourceIs(update, "Engine.Owner.Position", Kind::Engine,
                        ParamEngineIndex("Engine.Owner.Position"), ParamNoEmitter));
    CHECK(ParamSourceIs(update, "Engine.System.Age", Kind::Engine,
                        ParamEngineIndex("Engine.System.Age"), ParamNoEmitter));
    CHECK(ParamSourceIs(update, "User.Accel", Kind::User, 0, ParamNoEmitter));
    CHECK(ParamSourceIs(update, "User.Gone", Kind::Unbound, -1, ParamNoEmitter));
    CHECK(ParamProgramFits(update));

    REQUIRE(update.uniforms.Size() == 2);
    REQUIRE(update.uniformSources.Size() == 2);
    REQUIRE(compiled.liveConstants.Size() == 1);
    const StringView live = compiled.liveConstants[0].name.View();
    CHECK(live.StartsWith("Constants.", StringComparison::CaseSensitive));
    CHECK(live.EndsWith(".G.Accel", StringComparison::CaseSensitive));
    bool deltaTime = false;
    bool liveConstant = false;
    for (usize index = 0; index < update.uniforms.Size(); ++index) {
        const StringView name = update.uniforms[index].name.View();
        const PlumeUniformSource& source = update.uniformSources[index];
        deltaTime = deltaTime || (name == "Engine.DeltaTime" && source.kind == Kind::Engine &&
                                  source.index == ParamEngineIndex("Engine.DeltaTime"));
        liveConstant = liveConstant ||
                       (name == live && source.kind == Kind::LiveConstant && source.index == 0);
    }

    CHECK(deltaTime);
    CHECK(liveConstant);
}

TEST(PlumeCompiler_ParameterBatchMatchesSingleRows) {
    // 행마다 다른 Engine.System.Age·User.Here·Engine.Owner.Position·Engine.Owner.ExecutionState로
    // ParamBatchRows행을 한 번 돌린 결과가 한 행씩 돌린 결과와 bit로 같다(폭 Scalar·Auto).
    ScriptEnv env;
    ScriptDoc doc(env);
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid get = doc.MapGet({{"Engine.System.Age", "float"},
                                 {"User.Here", "float"},
                                 {"Engine.DeltaTime", "float"},
                                 {"Engine.Owner.Position", "position"},
                                 {"Engine.Owner.ExecutionState", PlumeExecutionStateTypeName}});
    const Guid mul = doc.Op("Numeric::Mul");
    const Guid add = doc.Op("Numeric::Add");
    const Guid set = doc.MapSet({{"System.Out", "float"},
                                 {"System.P", "position"},
                                 {"System.State", PlumeExecutionStateTypeName}});
    const Guid output = doc.Output(PlumeScriptRole::SystemUpdate);
    doc.Connect(map, "Output", get, "Source");
    doc.Connect(map, "Output", set, "Source");
    doc.Connect(get, "Engine.System.Age", mul, "A");
    doc.Connect(get, "User.Here", mul, "B");
    doc.Connect(mul, "Result", add, "A");
    doc.Connect(get, "Engine.DeltaTime", add, "B");
    doc.Connect(add, "Result", set, "System.Out");
    doc.Connect(get, "Engine.Owner.Position", set, "System.P");
    doc.Connect(get, "Engine.Owner.ExecutionState", set, "System.State");
    doc.Connect(set, "Dest", output, "Source");
    const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::SystemUpdate);
    REQUIRE(compiled.succeeded);
    REQUIRE(compiled.parameters.Size() == 4);
    CHECK(ParamProgramFits(compiled));

    for (const PlumeVmWidth width : {PlumeVmWidth::Scalar, PlumeVmWidth::Auto}) {
        ScriptRun batch(compiled, ParamBatchRows);
        batch.data.width = width;
        ParamFillBatch(batch, 0);
        batch.Execute();
        bool same = true;
        for (usize row = 0; row < ParamBatchRows; ++row) {
            ScriptRun single(compiled, 1);
            single.data.width = PlumeVmWidth::Scalar;
            ParamFillBatch(single, row);
            single.Execute();
            same = same && FloatBits(batch.OutFloat("System.Out", 0, row)) ==
                               FloatBits(single.OutFloat("System.Out", 0, 0));
            for (uint32 component = 0; component < 3; ++component) {
                same = same && FloatBits(batch.OutFloat("System.P", component, row)) ==
                                   FloatBits(single.OutFloat("System.P", component, 0));
            }

            same = same &&
                   batch.OutInt("System.State", 0, row) == single.OutInt("System.State", 0, 0) &&
                   batch.OutInt("System.State", 0, row) == ParamState(row) &&
                   batch.OutFloat("System.Out", 0, row) ==
                       ParamAge(row) * ParamHere(row) + ParamDeltaTime;
        }

        CHECK(same);
    }
}

TEST(PlumeCompiler_ParameterEmitterFrames) {
    // 이미터 A·B 갱신 틀이 둘 다 Engine.Emitter.NumParticles를 읽음 → 시스템 갱신 매개변수
    // Engine.A.NumParticles·Engine.B.NumParticles(근원 Engine — 이미터 0·1). 생성·갱신 목록은
    // 따로다 (User.SpawnOnly는 생성만). 결과 형식을 읽어 행마다 다른 값을 넣으면 각 이미터 열·User
    // 열이 그 행 값이고, 근원 없는 User.Missing은 0과 ParameterNotProvided 하나다.
    ScriptEnv env;
    SystemEmitterDoc emitterA(env);
    ParamCountEmitter(emitterA);
    SystemEmitterDoc emitterB(env);
    ParamCountEmitter(emitterB);
    ParamSystemDoc system(env);
    PlumeSystemCompileEmitter emitters[] = {emitterA.Entry(0, SystemEmitterA),
                                            emitterB.Entry(1, SystemEmitterB)};
    const PlumeUserParameterDecl users[] = {{env.Intern("User.Scale"), PlumeTypes::Float},
                                            {env.Intern("User.SpawnOnly"), PlumeTypes::Float}};
    const PlumeCompiledSystem compiled = system.Compile(env, emitters, users);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.Size() == 1);
    CHECK(SystemOnly(compiled, PlumeCompileMessageCode::ParameterNotProvided, "User.Missing"));

    using Kind = PlumeUniformSourceKind;
    const int32 numParticles = ParamEngineIndex("Engine.Emitter.NumParticles");
    const PlumeCompiledScript& update = compiled.systemUpdate;
    CHECK(update.parameters.Size() == 4);
    CHECK(ParamSourceIs(update, "Engine.A.NumParticles", Kind::Engine, numParticles, 0));
    CHECK(ParamSourceIs(update, "Engine.B.NumParticles", Kind::Engine, numParticles, 1));
    CHECK(ParamSourceIs(update, "User.Scale", Kind::User, 0, ParamNoEmitter));
    CHECK(ParamSourceIs(update, "User.Missing", Kind::Unbound, -1, ParamNoEmitter));
    CHECK(FindParameter(update, "User.SpawnOnly") == nullptr);
    REQUIRE(compiled.systemSpawn.parameters.Size() == 1);
    CHECK(ParamSourceIs(compiled.systemSpawn, "User.SpawnOnly", Kind::User, 1, ParamNoEmitter));
    CHECK(ParamProgramFits(update));
    CHECK(ParamProgramFits(compiled.systemSpawn));

    Array<uint8> bytes(TestAllocator());
    REQUIRE(static_cast<bool>(WritePlumeCompiledSystemData(compiled, bytes)));
    PlumeCompiledSystemData data;
    REQUIRE(static_cast<bool>(ReadPlumeCompiledSystemData(bytes.View(), data)));
    REQUIRE(data.systemUpdate.parameters.Size() == 4);
    CHECK(ParameterProgramFits(ParamProgram(data.systemUpdate.bytecode.View()),
                               data.systemUpdate.parameterLayout));

    DataRun spawn(data.systemSpawn, data.instanceLayout, ParamRows);
    DataRunFill(spawn, data, nullptr, ParamSystemValues);
    spawn.Execute();
    DataRun run(data.systemUpdate, data.instanceLayout, ParamRows);
    DataRunFill(run, data, nullptr, ParamSystemValues);
    run.Execute();
    for (usize row = 0; row < ParamRows; ++row) {
        const int32 offset = static_cast<int32>(row);
        CHECK(spawn.OutFloat("System.SpawnOnly", 0, row) == static_cast<float>(row) * 3.0f);
        CHECK(run.OutInt("A.Count", 0, row) == ParamEmitterBase + offset);
        CHECK(run.OutInt("B.Count", 0, row) == 2 * ParamEmitterBase + offset);
        CHECK(run.OutFloat("System.S", 0, row) == 0.5f + static_cast<float>(row));
        CHECK(run.OutFloat("System.M", 0, row) == 0.0f);
    }

    // 옛 판(형식 버전 3) byte는 Unsupported다(캐시는 다시 컴파일).
    Array<uint8> old(TestAllocator());
    REQUIRE(static_cast<bool>(old.TryAppend(bytes.View())));
    old[ParamVersionOffset] = static_cast<uint8>(ParamOldVersion);
    PlumeCompiledSystemData stale;
    auto read = ReadPlumeCompiledSystemData(old.View(), stale);
    REQUIRE(!read);
    CHECK(read.Error() == ErrorCode::Unsupported);
}

} // namespace rocks::plume_compiler_test
