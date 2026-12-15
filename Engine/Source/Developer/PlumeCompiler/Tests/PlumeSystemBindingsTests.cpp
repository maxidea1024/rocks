#include "../Private/PlumeSystemBindings.h"
#include "PlumeScriptCallTestEnv.h"
#include "PlumeSystemTestEnv.h"

#include <Base/InitializerList.h>
#include <Plume/PlumeEngineConstants.h>

// PU4e2c 결합 시험이다(Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.11-Composition.ko.md PU4e2
// uniform 근원 결합·즉시 상수 값·이미터 제어 결합, 시험 목록 06.12.12절): 인스턴스 열, 엔진
// 값(시스템 값·이미터 별칭 Engine.<f>.X·<f>.X), User(있음·타입 다름·없음), 근원 없음
// ParameterNotProvided(시스템 틀 이미터 값 포함), 즉시 상수(처음 나온 순서·요청 값·기본값·이름만
// 같은 값·같은 이름 다른 타입·굽기), 실행 상태 열과 Warning.
namespace rocks::plume_compiler_test {

namespace {

constexpr float BindDefault = 2.0f;
constexpr float BindValue = 3.0f;
constexpr int32 BindIntValue = 4;

// 읽기 하나 → 쓰기 하나다.
struct BindRead {
    StringView read;
    StringView type;
    StringView write;
};

// output 사슬 앞(이미터 생성이면 실행 상태 쓰기) → set{write ← get(read)} → output이다.
void BindReads(SystemEmitterDoc& emitter, Guid output,
               std::initializer_list<BindRead> reads) noexcept {
    ScriptDoc& doc = emitter.doc;
    Guid node;
    StringView pin;
    emitter.Front(output, node, pin);
    Guid previous = node;
    StringView previousPin = pin;
    for (const BindRead& entry : reads) {
        const Guid get = doc.MapGet({{entry.read, entry.type}});
        const Guid set = doc.MapSet({{entry.write, entry.type}});
        doc.Connect(emitter.map, "Output", get, "Source");
        doc.Connect(previous, previousPin, set, "Source");
        doc.Connect(get, entry.read, set, entry.write);
        previous = set;
        previousPin = "Dest";
    }

    doc.Connect(previous, previousPin, output, "Source");
}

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

bool BindSameBytes(const Array<uint8>& bytes, const Array<uint8>& expected) noexcept {
    if (bytes.Size() != expected.Size()) {
        return false;
    }

    for (usize index = 0; index < bytes.Size(); ++index) {
        if (bytes[index] != expected[index]) {
            return false;
        }
    }

    return true;
}

// Module.Accel(타입 type, float면 기본값 BindDefault)을 Particles.<write>에 쓰는 모듈이다.
void BindAccelModule(ScriptDoc& callee, StringView type, StringView write) noexcept {
    const ModuleShell shell = MakeModuleShell(callee);
    const Guid get = callee.MapGet({{"Module.Accel", type}});
    const Guid set = callee.MapSet({{write, type}});
    if (type == "float") {
        callee.SetValue(get, "Module.Accel Default", FloatBytes({BindDefault}));
    }

    callee.Connect(shell.map, "Output", get, "Source");
    callee.Connect(shell.map, "Output", set, "Source");
    callee.Connect(get, "Module.Accel", set, write);
    callee.Connect(set, "Dest", shell.output, "Source");
}

} // namespace

TEST(PlumeCompiler_SystemUniformSources) {
    // 이미터 틀(시스템 스크립트)과 입자 단계가 읽는 이름마다 근원을 정한다. 근원이 없는
    // User.Missing과 시스템 틀의 이미터 값 Engine.Emitter.SpawnCountScale은 Unbound와
    // ParameterNotProvided Warning이고 컴파일은 성공한다.
    ScriptEnv env;
    SystemEmitterDoc emitterA(env);
    BindReads(emitterA, emitterA.emitterSpawn,
              {{"Engine.DeltaTime", "float", "Emitter.P1"},
               {"Engine.Emitter.NumParticles", "int", "Emitter.P2"},
               {"Emitter.Age", "float", "Emitter.P3"},
               {"User.Scale", "float", "Emitter.P4"},
               {"User.Missing", "float", "Emitter.P5"}});
    emitterA.Pass(emitterA.emitterUpdate);
    BindReads(emitterA, emitterA.particleSpawn, {{"Engine.DeltaTime", "float", "Particles.Q1"}});
    BindReads(emitterA, emitterA.particleUpdate,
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
    CHECK(BindSourceIs(spawn, "Engine.A.NumParticles", Kind::Engine,
                       BindEngineIndex("Engine.Emitter.NumParticles"), 0));
    CHECK(BindSourceIs(spawn, "A.Age", Kind::Engine, BindEngineIndex("Emitter.Age"), 0));
    CHECK(BindSourceIs(spawn, "User.Scale", Kind::User, 0, -1));
    CHECK(BindSourceIs(spawn, "User.Missing", Kind::Unbound, -1, -1));
    CHECK(BindSourceIs(spawn, "Engine.Emitter.SpawnCountScale", Kind::Unbound, -1, -1));
    CHECK(compiled.systemUpdate.uniformSources.Size() == compiled.systemUpdate.uniforms.Size());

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

TEST(PlumeCompiler_SystemUniformTypeMismatch) {
    // User 매개변수 타입이 읽기와 다르거나(User.Typed int ← float 읽기) 인스턴스 열 타입이 입자
    // 단계 읽기와 다르면(A.P1 float ← int 읽기) TypeMismatch 오류다(UE는 조용히 0).
    ScriptEnv env;
    SystemEmitterDoc emitterA(env);
    BindReads(emitterA, emitterA.emitterSpawn,
              {{"Engine.DeltaTime", "float", "Emitter.P1"}, {"User.Typed", "float", "Emitter.P2"}});
    emitterA.Pass(emitterA.emitterUpdate);
    emitterA.Pass(emitterA.particleSpawn);
    BindReads(emitterA, emitterA.particleUpdate, {{"Emitter.P1", "int", "Particles.Q1"}});
    SystemDoc system(env);
    const PlumeUserParameterDecl users[] = {{env.Intern("User.Typed"), PlumeTypes::Int}};
    system.userParameters = users;
    PlumeSystemCompileEmitter emitters[] = {emitterA.Entry(0, SystemEmitterA)};
    const PlumeCompiledSystem compiled = system.Compile(env, emitters);
    CHECK(!compiled.succeeded);
    CHECK(compiled.messages.Size() == 2);
    CHECK(BindHas(compiled, PlumeCompileMessageCode::TypeMismatch, "User.Typed"));
    CHECK(BindHas(compiled, PlumeCompileMessageCode::TypeMismatch, "A.P1"));
    CHECK(
        BindSourceIs(compiled.systemSpawn, "User.Typed", PlumeUniformSourceKind::Unbound, -1, -1));
}

TEST(PlumeCompiler_SystemLiveConstants) {
    // 호출 노드 Gravity를 입자 생성·갱신이 함께 쓰고(이름은 그래프에서 하나 — 두 스크립트에 같은
    // 즉시 상수), 갱신은 Drag를 더 부른다. 처음 나온 순서로 하나씩 모은다(같은 이름은 같은 번호).
    // Gravity는 요청 값, Drag는 이름만 같은 int 값이라 기본값과 LiveConstantTypeMismatch
    // Warning이다. 굽기면 비어 있다.
    ScriptEnv env;
    ScriptDoc accel(env);
    BindAccelModule(accel, "float", "Particles.Age");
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
        const Array<uint8> defaultBytes = FloatBytes({BindDefault});
        const PlumeLiveConstant& first = compiled.liveConstants[0];
        CHECK(first.name.View() == "Constants.A.Gravity.Accel");
        CHECK(first.type == PlumeTypes::Float);
        CHECK(BindSameBytes(first.defaultValue, defaultBytes));
        CHECK(BindSameBytes(first.value, value));
        const PlumeLiveConstant& second = compiled.liveConstants[1];
        CHECK(second.name.View() == "Constants.A.Drag.Accel");
        CHECK(BindSameBytes(second.defaultValue, defaultBytes));
        CHECK(BindSameBytes(second.value, defaultBytes));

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
    const Array<uint8> floatDefault = FloatBytes({BindDefault});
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
    CHECK(BindSameBytes(compiled.liveConstants[0].value, floatDefault));
    CHECK(BindSourceIs(compiled.systemSpawn, "Constants.X", PlumeUniformSourceKind::LiveConstant, 0,
                       -1));
    CHECK(BindSourceIs(compiled.systemUpdate, "Constants.X", PlumeUniformSourceKind::Unbound, -1,
                       -1));
}

TEST(PlumeCompiler_SystemExecutionStateColumns) {
    // 시스템·활성 이미터의 실행 상태 열 번호다. 쓰지 않으면 -1과 SystemStateNotWritten·
    // EmitterStateNotWritten Warning이다(비활성 이미터는 -1이고 알리지 않는다). 생성 정보 타입이
    // 아직 없어 spawnInfos는 비어 있다.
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

} // namespace rocks::plume_compiler_test
