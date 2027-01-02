#include "../Private/PlumeSystemBindings.h"
#include <PlumeTestFixtures/PlumeScriptCallTestEnv.h>
#include <PlumeTestFixtures/PlumeSystemBindTestEnv.h>
#include <PlumeTestFixtures/PlumeSystemTestEnv.h>

#include <Base/InitializerList.h>
#include <Plume/PlumeEngineConstants.h>
#include <TestSupport/Test.h>

// PU4e2c 결합 시험이다(Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.11-Composition.ko.md PU4e2
// uniform 근원 결합·즉시 상수 값·이미터 제어 결합, 시험 목록 06.12.12절): 인스턴스 열, 엔진
// 값(시스템 값·이미터 별칭 Engine.<f>.X·<f>.X), User(있음·타입 다름·없음), 근원 없음
// ParameterNotProvided(시스템 틀 이미터 값 포함), 즉시 상수(처음 나온 순서·요청 값·기본값·이름만
// 같은 값·같은 이름 다른 타입·굽기), 실행 상태 열과 Warning.
namespace rocks::plume_compiler_test {

namespace {

constexpr float BindValue = 3.0f;
constexpr int32 BindIntValue = 4;

int32 BindEngineIndex(StringView name) noexcept {
    const PlumeEngineConstant* constant = FindPlumeEngineConstant(name);
    Need(constant != nullptr, "engine constant is missing");
    return static_cast<int32>(constant - PlumeEngineConstants().Data());
}

// script의 uniform name 근원이 {kind, index, emitter}인가.
bool BindSourceIs(const PlumeCompiledScript& script, StringView name, PlumeUniformSourceKind kind,
                  int32 index, int32 emitter) noexcept {
    if (script.uniformSources.Size() != script.uniforms.Size()) {
        return false;
    }

    for (usize uniform = 0; uniform < script.uniforms.Size(); ++uniform) {
        if (script.uniforms[uniform].name.View() == name) {
            const PlumeUniformSource& source = script.uniformSources[uniform];
            return source.kind == kind && source.index == index && source.emitter == emitter;
        }
    }

    return false;
}

// script의 인스턴스 매개변수 name 근원이 {kind, index, emitter}인가(시스템 단계 — PU5a 8.15절).
bool BindParameterIs(const PlumeCompiledScript& script, StringView name,
                     PlumeUniformSourceKind kind, int32 index, int32 emitter) noexcept {
    if (script.parameterSources.Size() != script.parameters.Size() ||
        StageUniform(script, name) != nullptr) {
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

// 메시지 code·subject가 있는가.
bool BindHas(const PlumeCompiledSystem& compiled, PlumeCompileMessageCode code,
             StringView subject) noexcept {
    for (const PlumeCompileMessage& message : compiled.messages) {
        if (message.code == code && message.subject.View() == subject) {
            return true;
        }
    }

    return false;
}

int32 BindVariable(const PlumeDataSetLayout& layout, StringView name) noexcept {
    auto index = layout.FindVariable(name);
    Need(static_cast<bool>(index), "bind test variable is missing");
    return index.Value();
}

} // namespace

TEST(PlumeCompiler_SystemUniformSources) {
    // 이미터 틀(시스템 스크립트)과 입자 단계가 읽는 이름마다 근원을 정한다. 근원이 없는
    // User.Missing과 시스템 틀의 이미터 값 Engine.Emitter.SpawnCountScale은 Unbound와
    // ParameterNotProvided Warning이고 컴파일은 성공한다.
    ScriptEnv env;
    SystemEmitterDoc emitterA(env);
    SystemReads(emitterA, emitterA.emitterSpawn,
                {{"Engine.DeltaTime", "float", "Emitter.P1"},
                 {"Engine.Emitter.NumParticles", "int", "Emitter.P2"},
                 {"Emitter.Age", "float", "Emitter.P3"},
                 {"User.Scale", "float", "Emitter.P4"},
                 {"User.Missing", "float", "Emitter.P5"}});
    emitterA.Pass(emitterA.emitterUpdate);
    SystemReads(emitterA, emitterA.particleSpawn, {{"Engine.DeltaTime", "float", "Particles.Q1"}});
    SystemReads(emitterA, emitterA.particleUpdate,
                {{"Emitter.P1", "float", "Particles.Q2"},
                 {"User.Scale", "float", "Particles.Q3"},
                 {"Emitter.Age", "float", "Particles.Q4"}});
    SystemDoc system(env, true, "Engine.Emitter.SpawnCountScale");
    const PlumeUserParameterDecl users[] = {{env.Intern("User.Scale"), PlumeTypes::Float}};
    system.userParameters = users;
    PlumeSystemCompileEmitter emitters[] = {emitterA.Entry(0, SystemEmitterA)};
    const PlumeCompiledSystem compiled = system.Compile(env, emitters);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.Size() == 2);
    CHECK(SystemCount(compiled, PlumeCompileMessageCode::ParameterNotProvided) == 2);
    CHECK(BindHas(compiled, PlumeCompileMessageCode::ParameterNotProvided, "User.Missing"));
    CHECK(BindHas(compiled, PlumeCompileMessageCode::ParameterNotProvided,
                  "Engine.Emitter.SpawnCountScale"));
    CHECK(compiled.liveConstants.IsEmpty());

    using Kind = PlumeUniformSourceKind;
    const PlumeCompiledScript& spawn = compiled.systemSpawn;
    CHECK(BindSourceIs(spawn, "Engine.DeltaTime", Kind::Engine, BindEngineIndex("Engine.DeltaTime"),
                       -1));
    // 시스템 단계의 Engine.<f>.·User.·Engine.Emitter. 읽기는 인스턴스 매개변수다(PU5a — 전역
    // 엔진 값 Engine.DeltaTime과 <f>.X는 uniform 그대로).
    CHECK(BindParameterIs(spawn, "Engine.A.NumParticles", Kind::Engine,
                          BindEngineIndex("Engine.Emitter.NumParticles"), 0));
    CHECK(BindSourceIs(spawn, "A.Age", Kind::Engine, BindEngineIndex("Emitter.Age"), 0));
    CHECK(BindParameterIs(spawn, "User.Scale", Kind::User, 0, -1));
    CHECK(BindParameterIs(spawn, "User.Missing", Kind::Unbound, -1, -1));
    CHECK(BindParameterIs(spawn, "Engine.Emitter.SpawnCountScale", Kind::Unbound, -1, -1));
    CHECK(compiled.systemUpdate.uniformSources.Size() == compiled.systemUpdate.uniforms.Size());
    CHECK(compiled.systemUpdate.parameterSources.Size() == compiled.systemUpdate.parameters.Size());

    const PlumeCompiledEmitter& a = compiled.emitters[0];
    CHECK(BindSourceIs(a.particleSpawn, "Engine.DeltaTime", Kind::Engine,
                       BindEngineIndex("Engine.DeltaTime"), 0));
    CHECK(BindSourceIs(a.particleSpawn, "Engine.A.TotalSpawnedParticles", Kind::Engine,
                       BindEngineIndex("Engine.Emitter.TotalSpawnedParticles"), 0));
    CHECK(BindSourceIs(a.particleUpdate, "A.P1", Kind::InstanceAttribute,
                       BindVariable(compiled.instanceLayout, "A.P1"), 0));
    CHECK(BindSourceIs(a.particleUpdate, "User.Scale", Kind::User, 0, 0));
    CHECK(BindSourceIs(a.particleUpdate, "A.Age", Kind::Engine, BindEngineIndex("Emitter.Age"), 0));
}

TEST(PlumeCompiler_SystemOwnAttributeReads) {
    // 시스템 단계가 읽는데 아무 스크립트도 쓰지 않는 자기 인스턴스 속성(System.·이미터 이름
    // 이름공간)은 처음 값 0(Unbound)이고 메시지가 없다(06.12.11 uniform 근원 4a, PUD553). 시스템 틀
    // 읽기(System.·A.), 이미터 틀 읽기(System.·별칭 Emitter. → A.)가 그 경우다.
    using Kind = PlumeUniformSourceKind;
    {
        ScriptEnv env;
        SystemEmitterDoc emitterA(env);
        SystemReads(emitterA, emitterA.emitterSpawn,
                    {{"System.Unwritten", "float", "Emitter.P1"},
                     {"Emitter.Unwritten", "float", "Emitter.P2"}});
        emitterA.Pass(emitterA.emitterUpdate);
        emitterA.Pass(emitterA.particleSpawn);
        emitterA.Pass(emitterA.particleUpdate);
        SystemDoc system(env, true, "System.Silent");
        PlumeSystemCompileEmitter emitters[] = {emitterA.Entry(0, SystemEmitterA)};
        const PlumeCompiledSystem compiled = system.Compile(env, emitters);
        REQUIRE(compiled.succeeded);
        if (!compiled.messages.IsEmpty()) {
            PrintCompileMessages(compiled.messages);
        }

        CHECK(compiled.messages.IsEmpty());
        const PlumeCompiledScript& spawn = compiled.systemSpawn;
        CHECK(BindSourceIs(spawn, "System.Silent", Kind::Unbound, -1, -1));
        CHECK(BindSourceIs(spawn, "System.Unwritten", Kind::Unbound, -1, -1));
        CHECK(BindSourceIs(spawn, "A.Unwritten", Kind::Unbound, -1, -1));
    }

    {
        // 시스템 틀이 직접 읽는 이미터 이름공간 A.X도 같다.
        ScriptEnv env;
        SystemEmitterDoc emitterA(env);
        emitterA.Pass(emitterA.emitterSpawn);
        emitterA.Pass(emitterA.emitterUpdate);
        emitterA.Pass(emitterA.particleSpawn);
        emitterA.Pass(emitterA.particleUpdate);
        SystemDoc system(env, true, "A.Unwritten");
        PlumeSystemCompileEmitter emitters[] = {emitterA.Entry(0, SystemEmitterA)};
        const PlumeCompiledSystem compiled = system.Compile(env, emitters);
        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        CHECK(BindSourceIs(compiled.systemSpawn, "A.Unwritten", Kind::Unbound, -1, -1));
    }
}

TEST(PlumeCompiler_SystemOwnAttributeReadsStillWarn) {
    // 4a에 걸리지 않는 읽기는 그대로 ParameterNotProvided다: 시스템 틀의 별칭 없는 Emitter.X(아무도
    // 쓸 수 없는 이름), 입자 단계가 읽는 System.X·Emitter.X(외부 상수).
    {
        ScriptEnv env;
        SystemEmitterDoc emitterA(env);
        emitterA.Pass(emitterA.emitterSpawn);
        emitterA.Pass(emitterA.emitterUpdate);
        emitterA.Pass(emitterA.particleSpawn);
        emitterA.Pass(emitterA.particleUpdate);
        SystemDoc system(env, true, "Emitter.Unwritten");
        PlumeSystemCompileEmitter emitters[] = {emitterA.Entry(0, SystemEmitterA)};
        const PlumeCompiledSystem compiled = system.Compile(env, emitters);
        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.Size() == 1);
        CHECK(
            BindHas(compiled, PlumeCompileMessageCode::ParameterNotProvided, "Emitter.Unwritten"));
    }

    {
        ScriptEnv env;
        SystemEmitterDoc emitterA(env);
        emitterA.Pass(emitterA.emitterSpawn);
        emitterA.Pass(emitterA.emitterUpdate);
        SystemReads(emitterA, emitterA.particleSpawn,
                    {{"System.Unwritten", "float", "Particles.Q1"},
                     {"Emitter.Unwritten", "float", "Particles.Q2"}});
        emitterA.Pass(emitterA.particleUpdate);
        SystemDoc system(env);
        PlumeSystemCompileEmitter emitters[] = {emitterA.Entry(0, SystemEmitterA)};
        const PlumeCompiledSystem compiled = system.Compile(env, emitters);
        REQUIRE(compiled.succeeded);
        if (compiled.messages.Size() != 2) {
            PrintCompileMessages(compiled.messages);
        }

        CHECK(compiled.messages.Size() == 2);
        CHECK(BindHas(compiled, PlumeCompileMessageCode::ParameterNotProvided, "System.Unwritten"));
        CHECK(BindHas(compiled, PlumeCompileMessageCode::ParameterNotProvided, "A.Unwritten"));
    }
}

TEST(PlumeCompiler_SystemHandlerUniformSources) {
    // 처리기 스크립트도 자기 uniform 근원을 가진다(08.21.3절): Engine.ExecutionCount(실행마다
    // 바꾸는 값)·이미터 별칭 Emitter.SpawnGroup(처리기에서 런타임이 0을 넣는다)·User 값은 갱신과
    // 같은 근원 규칙이다.
    constexpr uint64 HandlerHigh = 0xB1D0;
    constexpr uint64 HandlerLow = 1;
    ScriptEnv env;
    SystemEmitterDoc emitterA(env);
    SystemEventChains(emitterA, "Hit", BindValue);
    const Guid handlerId{HandlerHigh, HandlerLow};
    const Guid output = emitterA.doc.Output(PlumeScriptRole::ParticleEvent, handlerId);
    SystemReads(emitterA, output,
                {{"Engine.ExecutionCount", "int", "Particles.R1"},
                 {"Emitter.SpawnGroup", "int", "Particles.R2"},
                 {"User.Scale", "float", "Particles.R3"}});
    PlumeSystemCompileEventHandler handlers[1];
    handlers[0].id = handlerId;
    handlers[0].output = output;
    handlers[0].sourceEventName = env.Intern("Hit");
    SystemDoc system(env);
    const PlumeUserParameterDecl users[] = {{env.Intern("User.Scale"), PlumeTypes::Float}};
    system.userParameters = users;
    PlumeSystemCompileEmitter emitters[] = {emitterA.Entry(0, SystemEmitterA)};
    emitters[0].eventHandlers = handlers;
    const PlumeCompiledSystem compiled = system.Compile(env, emitters);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    REQUIRE(compiled.emitters[0].eventHandlerScripts.Size() == 1);
    const PlumeCompiledScript& handler = compiled.emitters[0].eventHandlerScripts[0];
    using Kind = PlumeUniformSourceKind;
    CHECK(BindSourceIs(handler, "Engine.ExecutionCount", Kind::Engine,
                       BindEngineIndex("Engine.ExecutionCount"), 0));
    CHECK(BindSourceIs(handler, "A.SpawnGroup", Kind::Engine, BindEngineIndex("Emitter.SpawnGroup"),
                       0));
    CHECK(BindSourceIs(handler, "User.Scale", Kind::User, 0, 0));
}

TEST(PlumeCompiler_SystemUniformTypeMismatch) {
    // User 매개변수 타입이 읽기와 다르거나(User.Typed int ← float 읽기) 인스턴스 열 타입이 입자
    // 단계 읽기와 다르면(A.P1 float ← int 읽기) TypeMismatch 오류다(UE는 조용히 0).
    ScriptEnv env;
    SystemEmitterDoc emitterA(env);
    SystemReads(
        emitterA, emitterA.emitterSpawn,
        {{"Engine.DeltaTime", "float", "Emitter.P1"}, {"User.Typed", "float", "Emitter.P2"}});
    emitterA.Pass(emitterA.emitterUpdate);
    emitterA.Pass(emitterA.particleSpawn);
    SystemReads(emitterA, emitterA.particleUpdate, {{"Emitter.P1", "int", "Particles.Q1"}});
    SystemDoc system(env);
    const PlumeUserParameterDecl users[] = {{env.Intern("User.Typed"), PlumeTypes::Int}};
    system.userParameters = users;
    PlumeSystemCompileEmitter emitters[] = {emitterA.Entry(0, SystemEmitterA)};
    const PlumeCompiledSystem compiled = system.Compile(env, emitters);
    CHECK(!compiled.succeeded);
    CHECK(compiled.messages.Size() == 2);
    CHECK(BindHas(compiled, PlumeCompileMessageCode::TypeMismatch, "User.Typed"));
    CHECK(BindHas(compiled, PlumeCompileMessageCode::TypeMismatch, "A.P1"));
    CHECK(BindParameterIs(compiled.systemSpawn, "User.Typed", PlumeUniformSourceKind::Unbound, -1,
                          -1));
}

TEST(PlumeCompiler_SystemLiveConstants) {
    // 호출 노드 Gravity를 입자 생성·갱신이 함께 쓰고(이름은 그래프에서 하나 — 두 스크립트에 같은
    // 즉시 상수), 갱신은 Drag를 더 부른다. 처음 나온 순서로 하나씩 모은다(같은 이름은 같은 번호).
    // Gravity는 요청 값, Drag는 이름만 같은 int 값이라 기본값과 LiveConstantTypeMismatch
    // Warning이다. 굽기면 비어 있다.
    ScriptEnv env;
    ScriptDoc accel(env);
    SystemAccelModule(accel, "float", "Particles.Age");
    ScriptLibrary scripts;
    scripts.Add(CallScriptId(1), accel);
    const Array<uint8> value = FloatBytes({BindValue});
    const Array<uint8> intValue = IntBytes({BindIntValue});
    const PlumeCompileConstant values[] = {
        {"Constants.A.Gravity.Accel", PlumeTypes::Float, value.View()},
        {"Constants.A.Drag.Accel", PlumeTypes::Int, intValue.View()}};
    for (const bool rapid : {true, false}) {
        SystemEmitterDoc emitterA(env);
        emitterA.Pass(emitterA.emitterSpawn);
        emitterA.Pass(emitterA.emitterUpdate);
        ScriptDoc& doc = emitterA.doc;
        const Guid gravity = ModuleCall(doc, "Gravity", CallScriptId(1));
        const Guid drag = ModuleCall(doc, "Drag", CallScriptId(1));
        doc.Connect(emitterA.map, "Output", gravity, "Source");
        doc.Connect(gravity, "Dest", emitterA.particleSpawn, "Source");
        doc.Connect(gravity, "Dest", drag, "Source");
        doc.Connect(drag, "Dest", emitterA.particleUpdate, "Source");
        SystemDoc system(env);
        system.scripts = &scripts;
        system.rapidIteration = rapid;
        system.rapidIterationValues = values;
        PlumeSystemCompileEmitter emitters[] = {emitterA.Entry(0, SystemEmitterA)};
        const PlumeCompiledSystem compiled = system.Compile(env, emitters);
        REQUIRE(compiled.succeeded);
        if (!rapid) {
            CHECK(compiled.liveConstants.IsEmpty());
            CHECK(compiled.messages.IsEmpty());
            continue;
        }

        CHECK(compiled.messages.Size() == 1);
        CHECK(BindHas(compiled, PlumeCompileMessageCode::LiveConstantTypeMismatch,
                      "Constants.A.Drag.Accel"));
        REQUIRE(compiled.liveConstants.Size() == 2);
        const Array<uint8> defaultBytes = FloatBytes({SystemAccelDefault});
        const PlumeLiveConstant& first = compiled.liveConstants[0];
        CHECK(first.name.View() == "Constants.A.Gravity.Accel");
        CHECK(first.type == PlumeTypes::Float);
        CHECK(SystemSameBytes(first.defaultValue, defaultBytes));
        CHECK(SystemSameBytes(first.value, value));
        const PlumeLiveConstant& second = compiled.liveConstants[1];
        CHECK(second.name.View() == "Constants.A.Drag.Accel");
        CHECK(SystemSameBytes(second.defaultValue, defaultBytes));
        CHECK(SystemSameBytes(second.value, defaultBytes));

        using Kind = PlumeUniformSourceKind;
        const PlumeCompiledEmitter& a = compiled.emitters[0];
        CHECK(BindSourceIs(a.particleSpawn, "Constants.A.Gravity.Accel", Kind::LiveConstant, 0, 0));
        CHECK(
            BindSourceIs(a.particleUpdate, "Constants.A.Gravity.Accel", Kind::LiveConstant, 0, 0));
        CHECK(BindSourceIs(a.particleUpdate, "Constants.A.Drag.Accel", Kind::LiveConstant, 1, 0));
    }
}

TEST(PlumeCompiler_SystemLiveConstantTypeConflict) {
    // 같은 즉시 상수 이름을 시스템 생성은 float, 갱신은 int로 읽으면 TypeMismatch 오류다. 호출
    // 이름이 그래프에서 하나라 그래프로는 만들 수 없는 결과이므로 결합 단계를 직접 부른다(방어
    // 검사). 크기가 다른 같은 타입 요청 값은 InvalidPinValue와 기본값이다.
    ScriptEnv env;
    ScriptDoc doc(env);
    PlumeSystemCompileRequest request{doc.document, env.registry};
    const Array<uint8> shortValue = IntBytes({BindIntValue, BindIntValue});
    const PlumeCompileConstant values[] = {{"Constants.X", PlumeTypes::Float, shortValue.View()}};
    request.rapidIterationValues = values;
    PlumeCompiledSystem compiled;
    const Array<uint8> floatDefault = FloatBytes({SystemAccelDefault});
    const Array<uint8> intDefault = IntBytes({BindIntValue});
    for (const bool spawn : {true, false}) {
        PlumeCompiledUniform uniform(TestAllocator());
        uniform.type = spawn ? PlumeTypes::Float : PlumeTypes::Int;
        uniform.slotCount = 1;
        REQUIRE(static_cast<bool>(uniform.name.TryAppend("Constants.X")));
        REQUIRE(static_cast<bool>(
            uniform.defaultValue.TryAppend((spawn ? floatDefault : intDefault).View())));
        PlumeCompiledScript& script = spawn ? compiled.systemSpawn : compiled.systemUpdate;
        REQUIRE(static_cast<bool>(script.uniforms.TryPushBack(Move(uniform))));
    }

    REQUIRE(static_cast<bool>(plume_compiler_detail::BindPlumeSystem(request, compiled)));
    CHECK(BindHas(compiled, PlumeCompileMessageCode::InvalidPinValue, "Constants.X"));
    CHECK(BindHas(compiled, PlumeCompileMessageCode::TypeMismatch, "Constants.X"));
    CHECK(
        BindHas(compiled, PlumeCompileMessageCode::SystemStateNotWritten, "System.ExecutionState"));
    CHECK(compiled.messages.Size() == 3);
    REQUIRE(compiled.liveConstants.Size() == 1);
    CHECK(SystemSameBytes(compiled.liveConstants[0].value, floatDefault));
    CHECK(BindSourceIs(compiled.systemSpawn, "Constants.X", PlumeUniformSourceKind::LiveConstant, 0,
                       -1));
    CHECK(BindSourceIs(compiled.systemUpdate, "Constants.X", PlumeUniformSourceKind::Unbound, -1,
                       -1));
}

TEST(PlumeCompiler_SystemExecutionStateColumns) {
    // 시스템·활성 이미터의 실행 상태 열 번호다. 쓰지 않으면 -1과 SystemStateNotWritten·
    // EmitterStateNotWritten Warning이다(비활성 이미터는 -1이고 알리지 않는다). 기본 사슬은
    // 생성 정보를 쓰지 않아 spawnInfos는 비어 있다.
    ScriptEnv env;
    for (const bool written : {true, false}) {
        SystemEmitterDoc emitterA(env);
        emitterA.writeState = written;
        SystemDefaultChains(emitterA);
        SystemDoc system(env, written);
        PlumeSystemCompileEmitter emitters[] = {emitterA.Entry(0, SystemEmitterA),
                                                PlumeSystemCompileEmitter{}};
        emitters[1].id = StageEmitterId(1);
        emitters[1].name = SystemEmitterB;
        emitters[1].enabled = false;
        const PlumeCompiledSystem compiled = system.Compile(env, emitters);
        REQUIRE(compiled.succeeded);
        const PlumeCompiledEmitter& a = compiled.emitters[0];
        CHECK(a.spawnInfos.IsEmpty());
        CHECK(compiled.emitters[1].executionState == -1);
        if (written) {
            CHECK(compiled.messages.IsEmpty());
            CHECK(compiled.systemExecutionState ==
                  BindVariable(compiled.instanceLayout, "System.ExecutionState"));
            CHECK(a.executionState == BindVariable(compiled.instanceLayout, "A.ExecutionState"));
            continue;
        }

        CHECK(compiled.messages.Size() == 2);
        CHECK(BindHas(compiled, PlumeCompileMessageCode::SystemStateNotWritten,
                      "System.ExecutionState"));
        CHECK(BindHas(compiled, PlumeCompileMessageCode::EmitterStateNotWritten, SystemEmitterA));
        CHECK(compiled.systemExecutionState == -1);
        CHECK(a.executionState == -1);
    }
}

TEST(PlumeCompiler_SystemParticleUserTypeMismatch) {
    // 입자 단계가 User 매개변수를 선언과 다른 타입으로 읽으면(User.Typed int ← float 읽기)
    // TypeMismatch 오류다.
    ScriptEnv env;
    SystemEmitterDoc emitterA(env);
    emitterA.Pass(emitterA.emitterSpawn);
    emitterA.Pass(emitterA.emitterUpdate);
    emitterA.Pass(emitterA.particleSpawn);
    SystemReads(emitterA, emitterA.particleUpdate, {{"User.Typed", "float", "Particles.Q1"}});
    SystemDoc system(env);
    const PlumeUserParameterDecl users[] = {{env.Intern("User.Typed"), PlumeTypes::Int}};
    system.userParameters = users;
    PlumeSystemCompileEmitter emitters[] = {emitterA.Entry(0, SystemEmitterA)};
    const PlumeCompiledSystem compiled = system.Compile(env, emitters);
    CHECK(!compiled.succeeded);
    CHECK(compiled.messages.Size() == 1);
    CHECK(BindHas(compiled, PlumeCompileMessageCode::TypeMismatch, "User.Typed"));
}

TEST(PlumeCompiler_SystemExecutionStateWrongType) {
    // 이미터 생성이 Emitter.ExecutionState를 실행 상태 타입이 아닌 float로 쓰면 A.ExecutionState
    // 열은 결합하지 않는다(-1과 EmitterStateNotWritten Warning — 컴파일은 성공).
    ScriptEnv env;
    SystemEmitterDoc emitterA(env);
    emitterA.writeState = false;
    emitterA.WriteFloat(emitterA.emitterSpawn, "Emitter.ExecutionState", 0.0f);
    emitterA.Pass(emitterA.emitterUpdate);
    emitterA.Pass(emitterA.particleSpawn);
    emitterA.Pass(emitterA.particleUpdate);
    SystemDoc system(env);
    PlumeSystemCompileEmitter emitters[] = {emitterA.Entry(0, SystemEmitterA)};
    const PlumeCompiledSystem compiled = system.Compile(env, emitters);
    REQUIRE(compiled.succeeded);
    CHECK(static_cast<bool>(compiled.instanceLayout.FindVariable("A.ExecutionState")));
    CHECK(compiled.emitters[0].executionState == -1);
    CHECK(compiled.messages.Size() == 1);
    CHECK(BindHas(compiled, PlumeCompileMessageCode::EmitterStateNotWritten, SystemEmitterA));
}

} // namespace rocks::plume_compiler_test
