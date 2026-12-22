#include <PlumeTestFixtures/PlumeScriptCallTestEnv.h>
#include <PlumeTestFixtures/PlumeSystemBindTestEnv.h>
#include <PlumeTestFixtures/PlumeSystemTestEnv.h>

#include <Base/InitializerList.h>
#include <Platform/Memory.h>
#include <Plume/PlumeEngineConstants.h>
#include <TestSupport/Test.h>

// PU4e2 시스템 실행 golden
// 시험이다(Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.11-Composition.ko.md PU4e2, 시험 목록
// 06.12.12절 첫 항목): 이미터 둘(B는 비활성)인 시스템의 시스템 생성 → 갱신 → 입자 생성 → 갱신을
// PlumeVm으로 돌린다. uniform·시스템 단계 인스턴스 매개변수는 근원 표(uniformSources·
// parameterSources)로만 채운다 — 인스턴스 열 값(A.Rate)이 입자
// 단계 uniform으로 가고, 엔진 값·User 값·즉시 상수도 근원 표를 따른다.
namespace rocks::plume_compiler_test {

namespace {

constexpr float RunUserScale = 1.5f;
constexpr float RunDeltaTime = 0.25f;
constexpr float RunGravity = 3.0f;
constexpr usize RunInstanceRows = 1;
constexpr usize RunInstanceRow = 0;
constexpr usize RunComponentBytes = sizeof(uint32);

// 엔진 상수 표 이름의 시험 값 bit다(성분 0만 — 나머지는 0).
uint32 RunEngineBits(StringView table, uint32 component) noexcept {
    if (component != 0) {
        return 0;
    }

    if (table == "Engine.DeltaTime") {
        return FloatBits(RunDeltaTime);
    }

    if (table == "Engine.Emitter.TotalSpawnedParticles") {
        return static_cast<uint32>(SystemSpawnedBefore);
    }

    return 0;
}

// script의 uniform을 근원 표로 채운다. instance는 인스턴스 열 값을 읽을 시스템 갱신 실행이다(없으면
// 인스턴스 근원이 없어야 한다).
void RunFill(ScriptRun& run, const PlumeCompiledScript& script, const PlumeCompiledSystem& compiled,
             ScriptRun* instance) noexcept {
    Need(script.uniformSources.Size() == script.uniforms.Size(), "uniform sources are missing");
    for (usize index = 0; index < script.uniforms.Size(); ++index) {
        const PlumeCompiledUniform& uniform = script.uniforms[index];
        const PlumeUniformSource& source = script.uniformSources[index];
        for (uint32 component = 0; component < uniform.slotCount; ++component) {
            uint32 bits = 0;
            switch (source.kind) {
            case PlumeUniformSourceKind::InstanceAttribute: {
                Need(instance != nullptr, "instance source without an instance run");
                const PlumeDataSetVariable variable =
                    compiled.instanceLayout.Variable(source.index);
                bits = variable.floatCount > 0
                           ? FloatBits(instance->OutFloat(variable.name, component, RunInstanceRow))
                           : static_cast<uint32>(
                                 instance->OutInt(variable.name, component, RunInstanceRow));
                break;
            }
            case PlumeUniformSourceKind::Engine:
                bits = RunEngineBits(PlumeEngineConstants()[source.index].name, component);
                break;
            case PlumeUniformSourceKind::User:
                Need(uniform.name.View() == "User.Scale", "unexpected user parameter");
                bits = FloatBits(RunUserScale);
                break;
            case PlumeUniformSourceKind::LiveConstant: {
                const PlumeLiveConstant& constant = compiled.liveConstants[source.index];
                platform::MemoryCopy(&bits, constant.value.Data() + component * RunComponentBytes,
                                     RunComponentBytes);
                break;
            }
            default:
                break;
            }

            run.SetUniform(uniform.name.View(), component, bits);
        }
    }

    // 시스템 단계 인스턴스 매개변수도 근원 표로 채운다(근원 Engine·User·Unbound — PU5a 8.15절).
    Need(script.parameterSources.Size() == script.parameters.Size(),
         "parameter sources are missing");
    for (usize index = 0; index < script.parameters.Size(); ++index) {
        const PlumeCompiledParameter& parameter = script.parameters[index];
        const PlumeUniformSource& source = script.parameterSources[index];
        const PlumeDataSetVariable column = run.parameterLayout.Variable(static_cast<int32>(index));
        for (uint32 component = 0; component < column.floatCount + column.int32Count; ++component) {
            uint32 bits = 0;
            if (source.kind == PlumeUniformSourceKind::Engine) {
                bits = RunEngineBits(PlumeEngineConstants()[source.index].name, component);
            } else if (source.kind == PlumeUniformSourceKind::User) {
                Need(parameter.name.View() == "User.Scale", "unexpected user parameter");
                bits = FloatBits(RunUserScale);
            }

            for (usize row = 0; row < run.data.rowCount; ++row) {
                run.SetParameter(parameter.name.View(), component, row, bits);
            }
        }
    }
}

} // namespace

TEST(PlumeCompiler_SystemRunsAllScripts) {
    // A의 이미터 생성이 User.Scale을 Emitter.Rate(인스턴스 A.Rate)에 쓴다. 입자 생성은
    // Emitter.Rate를 Size에, Engine.DeltaTime을 Dt에 쓰고, 입자 갱신은 즉시 상수 Gravity.Accel을
    // Age에 쓴다. 시스템 생성·갱신을 돌린 인스턴스 값이 입자 단계 uniform으로 가서 입자 값이
    // golden과 같다.
    ScriptEnv env;
    ScriptDoc accel(env);
    SystemAccelModule(accel, "float", "Particles.Age");
    ScriptLibrary scripts;
    scripts.Add(CallScriptId(1), accel);
    SystemEmitterDoc emitterA(env);
    SystemReads(emitterA, emitterA.emitterSpawn, {{"User.Scale", "float", "Emitter.Rate"}});
    emitterA.Pass(emitterA.emitterUpdate);
    SystemReads(emitterA, emitterA.particleSpawn,
                {{"Emitter.Rate", "float", "Particles.Size"},
                 {"Engine.DeltaTime", "float", "Particles.Dt"}});
    ScriptDoc& doc = emitterA.doc;
    const Guid gravity = ModuleCall(doc, "Gravity", CallScriptId(1));
    doc.Connect(emitterA.map, "Output", gravity, "Source");
    doc.Connect(gravity, "Dest", emitterA.particleUpdate, "Source");
    SystemEmitterDoc emitterB(env);
    emitterB.Pass(emitterB.emitterSpawn);
    emitterB.Pass(emitterB.emitterUpdate);
    emitterB.Pass(emitterB.particleSpawn);
    emitterB.Pass(emitterB.particleUpdate);

    SystemDoc system(env);
    system.scripts = &scripts;
    const Array<uint8> gravityValue = FloatBytes({RunGravity});
    const PlumeCompileConstant values[] = {
        {"Constants.A.Gravity.Accel", PlumeTypes::Float, gravityValue.View()}};
    system.rapidIterationValues = values;
    const PlumeUserParameterDecl users[] = {{env.Intern("User.Scale"), PlumeTypes::Float}};
    system.userParameters = users;
    PlumeSystemCompileEmitter emitters[] = {emitterA.Entry(0, SystemEmitterA),
                                            emitterB.Entry(1, SystemEmitterB)};
    emitters[1].enabled = false;
    const PlumeCompiledSystem compiled = system.Compile(env, emitters);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());

    ScriptRun systemSpawn(compiled.systemSpawn, RunInstanceRows);
    RunFill(systemSpawn, compiled.systemSpawn, compiled, nullptr);
    systemSpawn.Execute();
    ScriptRun systemUpdate(compiled.systemUpdate, RunInstanceRows);
    VmRunCarry(systemSpawn, systemUpdate, compiled.systemUpdate.particleLayout, RunInstanceRows);
    RunFill(systemUpdate, compiled.systemUpdate, compiled, nullptr);
    systemUpdate.Execute();
    CHECK(systemUpdate.OutFloat("A.Rate", 0, RunInstanceRow) == RunUserScale);
    CHECK(systemUpdate.OutInt("System.ExecutionState", 0, RunInstanceRow) == 0);
    CHECK(systemUpdate.OutInt("A.ExecutionState", 0, RunInstanceRow) == 0);

    const PlumeCompiledEmitter& a = compiled.emitters[0];
    CHECK(!compiled.emitters[1].enabled);
    ScriptRun particleSpawn(a.particleSpawn, SystemRows);
    RunFill(particleSpawn, a.particleSpawn, compiled, &systemUpdate);
    particleSpawn.Execute();
    ScriptRun particleUpdate(a.particleUpdate, SystemRows);
    VmRunCarry(particleSpawn, particleUpdate, a.particleUpdate.particleLayout, SystemRows);
    RunFill(particleUpdate, a.particleUpdate, compiled, &systemUpdate);
    particleUpdate.Execute();
    for (usize row = 0; row < SystemRows; ++row) {
        CHECK(particleUpdate.OutFloat("Particles.Size", 0, row) == RunUserScale);
        CHECK(particleUpdate.OutFloat("Particles.Dt", 0, row) == RunDeltaTime);
        CHECK(particleUpdate.OutFloat("Particles.Age", 0, row) == RunGravity);
        CHECK(particleUpdate.OutInt("Particles.UniqueID", 0, row) ==
              SystemSpawnedBefore + static_cast<int32>(row));
    }
}

TEST(PlumeCompiler_SystemSpawnReadsUpdateOnlyAttribute) {
    // A의 이미터 갱신만 쓰는 Emitter.Late(인스턴스 A.Late)를 시스템 생성이 읽으면 생성 단계
    // 규칙으로 기본값(0)이다 — 인스턴스 입력 열에 값이 있어도 읽지 않는다.
    ScriptEnv env;
    SystemEmitterDoc emitterA(env);
    emitterA.Pass(emitterA.emitterSpawn);
    emitterA.WriteFloat(emitterA.emitterUpdate, "Emitter.Late", RunGravity);
    emitterA.Pass(emitterA.particleSpawn);
    emitterA.Pass(emitterA.particleUpdate);
    SystemDoc system(env, true, "A.Late");
    PlumeSystemCompileEmitter emitters[] = {emitterA.Entry(0, SystemEmitterA)};
    const PlumeCompiledSystem compiled = system.Compile(env, emitters);
    REQUIRE(compiled.succeeded);
    REQUIRE(static_cast<bool>(compiled.instanceLayout.FindVariable("A.Late")));
    ScriptRun spawn(compiled.systemSpawn, RunInstanceRows);
    if (compiled.systemSpawn.particleLayout.FindVariable("A.Late")) {
        spawn.SetFloat("A.Late", 0, RunInstanceRow, RunUserScale);
    }

    RunFill(spawn, compiled.systemSpawn, compiled, nullptr);
    spawn.Execute();
    CHECK(spawn.OutFloat("System.Probe", 0, RunInstanceRow) == 0.0f);
}

} // namespace rocks::plume_compiler_test
