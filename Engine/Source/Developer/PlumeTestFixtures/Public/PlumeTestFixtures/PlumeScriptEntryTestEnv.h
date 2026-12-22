#pragma once

#include <PlumeTestFixtures/PlumeScriptCallTestEnv.h>

#include <Base/InitializerList.h>
#include <PlumeCompiler/PlumeCompileVariable.h>
#include <PlumeSchema/PlumeStaticSwitchNodeProperties.h>

#include <stdio.h>

// PU4f2d1b 호출 입구 평가 시험 도움 함수다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.17-InitializeParticle.ko.md 규칙 5·PUD108). 스크립트 변수 테이블 원소, seed가 고정된 난수,
// 맵 → (앞 쓰기) → 모듈 호출 → 단계 출력 컴파일, 알려진 uniform을 채운 실행.
namespace rocks::plume_compiler_test {

inline constexpr usize EntryRows = 2;
inline constexpr uint64 EntryModuleScript = 1;
inline constexpr uint64 EntryInnerScript = 2;
inline constexpr float EntryRandomMax = 1.0f;
inline constexpr int32 EntrySeeds[] = {7, 11, 13};
inline constexpr StringView EntrySeedPins[] = {"Seed 1", "Seed 2", "Seed 3"};
// SeededRand 숫자 핀 타입을 정하는 외부 상수 입력이다(연결 없는 숫자 핀은 타입을 풀지 못한다).
inline constexpr StringView EntryMaxName = "User.Max";
inline constexpr StringView EntrySeedNames[] = {"User.SeedA", "User.SeedB", "User.SeedC"};
inline constexpr float EntryStored = 8.0f;
inline constexpr float EntryInnerStored = 7.0f;
inline constexpr float EntryOther = 2.5f;
inline constexpr float EntryUnknownStored = 3.0f;
// Particles.Lifetime 속성 기본값이다(PlumeAttributeDefaults).
inline constexpr float EntryLifetimeDefault = 5.0f;
inline constexpr float EntryBound = 4.5f;
inline constexpr float EntryLinked = 6.5f;
inline constexpr float EntryOtherLinked = 1.25f;
inline constexpr int32 EntryPickedCase = 1;
inline constexpr int32 EntrySwitchCases = 2;
inline constexpr StringView EntrySwitchPins[] = {"Value if 0", "Value if 1"};
inline constexpr StringView EntryLinkedName = "User.Linked";
inline constexpr StringView EntryOtherLinkedName = "User.Other";
inline constexpr StringView EntryEmitter = "Fountain";
// 생성 단계 속성 Binding이 읽는 uniform이다.
inline constexpr StringView EntryBoundUniform = "User.Bound";
inline constexpr StringView EntryPickName = "Constants.Fountain.Mod.Pick";

inline PlumeCompileVariable EntryVariable(ScriptEnv& env, StringView name, PlumeDefaultMode mode,
                                          StringView binding = StringView(),
                                          PlumeTypeId type = PlumeTypes::Float) noexcept {
    return PlumeCompileVariable{env.Intern(name), type, mode,
                                binding.IsEmpty() ? Name() : env.Intern(binding)};
}

inline const PlumeCompiledUniform* EntryUniform(const PlumeCompiledScript& compiled,
                                                StringView name) noexcept {
    for (const PlumeCompiledUniform& uniform : compiled.uniforms) {
        if (uniform.name.View() == name) {
            return &uniform;
        }
    }

    return nullptr;
}

// 외부 읽기 name이 있는가다: uniform이나 인스턴스 매개변수(시스템 단계 User.·인스턴스 엔진 이름 —
// PUD130).
inline bool EntryExternal(const PlumeCompiledScript& compiled, StringView name) noexcept {
    return EntryUniform(compiled, name) != nullptr || FindParameter(compiled, name) != nullptr;
}

// seed가 고정된 SeededRand Float(Max·seed는 User. 입력 — EntryRun이 EntryRandomMax·EntrySeeds로
// 채운다) 연산이다.
inline Guid EntryRandom(ScriptDoc& doc) noexcept {
    const Guid op = doc.Op("Numeric::SeededRand Float");
    doc.Connect(doc.Input(EntryMaxName, "float", PlumeInputUsage::SystemConstant), "Output", op,
                "Max");
    for (usize index = 0; index < 3; ++index) {
        doc.Connect(doc.Input(EntrySeedNames[index], "int", PlumeInputUsage::SystemConstant),
                    "Output", op, EntrySeedPins[index]);
    }

    return op;
}

// 기본값 그래프 맵 사슬 뿌리(Begin Defaults 번역기 상수 입력)다.
inline Guid EntryBeginDefaults(ScriptDoc& doc) noexcept {
    return doc.Input("Begin Defaults", "parameterMap", PlumeInputUsage::TranslatorConstant);
}

// 메시지마다 code와 subject를 stderr에 찍는다(시험이 기대와 다를 때 원인 진단용 — 시험은 메시지를
// 따로 단언한다).
inline void EntryPrintMessages(const PlumeCompiledScript& compiled) noexcept {
    for (const PlumeCompileMessage& message : compiled.messages) {
        const StringView subject = message.subject.View();
        fprintf(stderr, "entry message %u \"%.*s\"\n", static_cast<uint32>(message.code),
                static_cast<int>(subject.ByteCount()), subject.Data());
    }
}

// 시험 단계의 입자 속성(Age·Mass·Lifetime·Foo)으로 role·statics 컴파일한다.
inline PlumeCompiledScript EntryCompileDoc(ScriptEnv& env, ScriptDoc& doc, Guid output,
                                           PlumeScriptRole role,
                                           Span<const PlumeStaticValue> statics = {}) noexcept {
    const PlumeScriptAttribute attributes[] = {
        {env.Intern("Particles.Age"), PlumeTypes::Float},
        {env.Intern("Particles.Mass"), PlumeTypes::Float},
        {env.Intern("Particles.Lifetime"), PlumeTypes::Float},
        {env.Intern("Particles.Foo"), PlumeTypes::Float}};
    PlumeCompiledScript compiled = doc.Compile(output, role, attributes, statics);
    EntryPrintMessages(compiled);
    return compiled;
}

// 맵 → (frontName이 있으면 그 속성에 EntryOther를 쓰는 MapSet) → Mod(EntryModuleScript) → 출력
// 단계를 role·statics로 컴파일한다.
inline PlumeCompiledScript EntryCompile(ScriptEnv& env, ScriptLibrary& scripts,
                                        PlumeScriptRole role, StringView frontName = StringView(),
                                        Span<const PlumeStaticValue> statics = {}) noexcept {
    ScriptDoc doc(env);
    doc.scripts = &scripts;
    doc.emitterName = EntryEmitter;
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    Guid head = map;
    StringView headPin = "Output";
    if (!frontName.IsEmpty()) {
        const Guid front = doc.MapSet({{frontName, "float"}});
        doc.SetValue(front, frontName, FloatBytes({EntryOther}));
        doc.Connect(map, "Output", front, "Source");
        head = front;
        headPin = "Dest";
    }

    const Guid call = ModuleCall(doc, "Mod", CallScriptId(EntryModuleScript));
    const Guid output = doc.Output(role);
    doc.Connect(head, headPin, call, "Source");
    doc.Connect(call, "Dest", output, "Source");
    return EntryCompileDoc(env, doc, output, role, statics);
}

// 알려진 uniform(User.Linked·User.Other·User.Bound·난수 입력)을 채우고 실행한 out 출력 행 0이다.
inline float EntryRun(const PlumeCompiledScript& compiled, StringView out) noexcept {
    ScriptRun run(compiled, EntryRows);
    if (run.HasExternal(EntryLinkedName)) {
        run.SetExternal(EntryLinkedName, 0, FloatBits(EntryLinked));
    }

    if (run.HasExternal(EntryOtherLinkedName)) {
        run.SetExternal(EntryOtherLinkedName, 0, FloatBits(EntryOtherLinked));
    }

    if (run.HasExternal(EntryBoundUniform)) {
        run.SetExternal(EntryBoundUniform, 0, FloatBits(EntryBound));
    }

    if (run.HasExternal(EntryMaxName)) {
        run.SetExternal(EntryMaxName, 0, FloatBits(EntryRandomMax));
        for (usize index = 0; index < 3; ++index) {
            run.SetExternal(EntrySeedNames[index], 0, static_cast<uint32>(EntrySeeds[index]));
        }
    }

    run.Execute();
    return run.OutFloat(out, 0, 0);
}

inline bool EntryReads(const PlumeCompiledScript& compiled, Name name) noexcept {
    for (const Name read : compiled.attributesRead) {
        if (read == name) {
            return true;
        }
    }

    return false;
}

// compiled가 name을 쓴 속성(합성 layout에 드는 속성)으로 내는가.
inline bool EntryWrites(const PlumeCompiledScript& compiled, Name name) noexcept {
    for (const Name written : compiled.attributesWritten) {
        if (written == name) {
            return true;
        }
    }

    return false;
}

// 정수 StaticSwitch(경우 둘, Selector 핀)다.
inline Guid EntrySwitch(ScriptDoc& doc) noexcept {
    PlumeStaticSwitchNodeProperties properties(doc.env.allocator);
    properties.switchType = PlumeStaticSwitchType::Integer;
    properties.caseCount = EntrySwitchCases;
    properties.exposeAsPin = true;
    doc.env.Pins(properties.outputs, {{"Value", "float"}});
    return doc.Add(PlumeNodeKind::StaticSwitch, properties);
}

// 모듈 몸통: read{name}을 읽어 Local.Z에만 옮긴다(죽은 코드 — 생성 단계 속성 값은 남는다).
inline void EntryDeadReadModule(ScriptDoc& callee, StringView name, StringView type) noexcept {
    const ModuleShell shell = MakeModuleShell(callee);
    const Guid get = callee.MapGet({{name, type}});
    const Guid set = callee.MapSet({{"Local.Z", type}});
    callee.Connect(shell.map, "Output", get, "Source");
    callee.Connect(shell.map, "Output", set, "Source");
    callee.Connect(get, name, set, "Local.Z");
    callee.Connect(set, "Dest", shell.output, "Source");
}

// 모듈 몸통: (body면 먼저 seed 난수를 Particles.Mass에 쓰고) Custom Module.X(기본값 그래프 seed
// 난수)를 Particles.Age에 쓴다.
inline void EntrySeedModule(ScriptDoc& callee, bool body) noexcept {
    const ModuleShell shell = MakeModuleShell(callee);
    Guid head = shell.map;
    StringView headPin = "Output";
    if (body) {
        const Guid early = callee.MapSet({{"Particles.Mass", "float"}});
        callee.Connect(shell.map, "Output", early, "Source");
        callee.Connect(EntryRandom(callee), "Result", early, "Particles.Mass");
        head = early;
        headPin = "Dest";
    }

    const Guid get = callee.MapGet({{"Module.X", "float"}});
    const Guid set = callee.MapSet({{"Particles.Age", "float"}});
    callee.Connect(EntryRandom(callee), "Result", get, "Module.X Default");
    callee.Connect(head, headPin, get, "Source");
    callee.Connect(head, headPin, set, "Source");
    callee.Connect(get, "Module.X", set, "Particles.Age");
    callee.Connect(set, "Dest", shell.output, "Source");
}

// seed 난수 호출 번호 1의 값이다(몸체 난수 없는 EntrySeedModule의 Particles.Age — 입자 갱신 단계).
inline float EntryFirstRandom(ScriptEnv& env) noexcept {
    const PlumeCompileVariable custom[] = {
        EntryVariable(env, "Module.X", PlumeDefaultMode::Custom)};
    ScriptDoc callee(env);
    EntrySeedModule(callee, false);
    ScriptLibrary scripts;
    scripts.Add(CallScriptId(EntryModuleScript), callee, custom);
    const PlumeCompiledScript compiled =
        EntryCompile(env, scripts, PlumeScriptRole::ParticleUpdate);
    Need(compiled.succeeded && compiled.messages.IsEmpty(), "first random module failed");
    return EntryRun(compiled, "Particles.Age");
}

} // namespace rocks::plume_compiler_test
