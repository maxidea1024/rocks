#include <PlumeTestFixtures/PlumeScriptEntryTestEnv.h>
#include <PlumeTestFixtures/PlumeScriptStageTestEnv.h>

#include <Base/InitializerList.h>
#include <PlumeSchema/PlumeAssignmentNodeProperties.generated.h>
#include <TestSupport/Test.h>

// PU4f2d1b 구현 리뷰가 찾은 시험 빈틈 가운데 거르기·틀·메시지 시험이다(Docs/Design/Plume/
// 24-Revisions/24.45-Pu4f2d1bImplementation.ko.md T6–T8·T11·T12·T14 — UE NiagaraHlslTranslator
// 9378–9470): static 입력, 입구의 FailIfPreviouslyNotSet, 속성 아닌 Binding과 bound 이름 등록,
// 시스템 스크립트 이미터 틀 모듈과 인스턴스 생성 속성, 메시지 합침·깊은 연결 핀, 모으기 반복,
// 구간 없음 진단, 생성 단계 Custom 속성, Assignment 쓰기 접촉.
namespace rocks::plume_compiler_test {

namespace {

constexpr StringView FilterEmitterName = "A";
constexpr uint64 FilterEmitterIndex = 1;
// 히스토리 테이블에 호출 구간이 없을 때의 InternalError 주제다(PlumeScriptTranslatorEntry.cpp).
constexpr StringView FilterMissingRange = "history range missing for call";
constexpr float FilterCodeWritten = 1.0f;
// binding 안쪽 읽기가 생성 단계에서 쓰지 않은 속성에 주는 값이다(UE GetConstant — 속성 기본값
// 테이블을 쓰지 않는다).
constexpr float FilterUnwrittenBound = 0.0f;
// Assignment binding은 대상과 같은 타입의 엔진 상수다(PUD64).
constexpr StringView FilterAssignmentBinding = "Engine.DeltaTime";

// 모듈 몸통: static int pick(기본값 핀 pickDefault 저장 값 EntryPickedCase)이 고른 경우(0 —
// User.Linked, 1 — User.Other)를 Particles.Age에 쓴다.
void FilterPickModule(ScriptDoc& callee, StringView pick, StringView pickDefault) noexcept {
    const ModuleShell shell = MakeModuleShell(callee);
    const Guid get = callee.MapGet({{pick, "int", true}});
    callee.SetValue(get, pickDefault, IntBytes({EntryPickedCase}));
    const Guid choose = EntrySwitch(callee);
    const Guid set = callee.MapSet({{"Particles.Age", "float"}});
    callee.Connect(callee.Input(EntryLinkedName, "float", PlumeInputUsage::SystemConstant),
                   "Output", choose, EntrySwitchPins[0]);
    callee.Connect(callee.Input(EntryOtherLinkedName, "float", PlumeInputUsage::SystemConstant),
                   "Output", choose, EntrySwitchPins[1]);
    callee.Connect(shell.map, "Output", get, "Source");
    callee.Connect(shell.map, "Output", set, "Source");
    callee.Connect(get, pick, choose, "Selector");
    callee.Connect(choose, "Value", set, "Particles.Age");
    callee.Connect(set, "Dest", shell.output, "Source");
}

// 모듈 몸통: 맵을 그대로 넘기는 호출(Inner — innerScript) 하나다. 호출 노드 id다.
Guid FilterPassModule(ScriptDoc& callee, uint64 innerScript) noexcept {
    const ModuleShell shell = MakeModuleShell(callee);
    const Guid call = ModuleCall(callee, "Inner", CallScriptId(innerScript));
    callee.Connect(shell.map, "Output", call, "Source");
    callee.Connect(call, "Dest", shell.output, "Source");
    return call;
}

// 모듈 몸통: read(기본값 핀 readDefault — 연결은 User.Linked)를 target에 쓴다. MapGet id다.
Guid FilterLinkedReadModule(ScriptDoc& callee, StringView read, StringView readDefault,
                            StringView target) noexcept {
    const ModuleShell shell = MakeModuleShell(callee);
    const Guid get = callee.MapGet({{read, "float"}});
    const Guid set = callee.MapSet({{target, "float"}});
    callee.Connect(callee.Input(EntryLinkedName, "float", PlumeInputUsage::SystemConstant),
                   "Output", get, readDefault);
    callee.Connect(shell.map, "Output", get, "Source");
    callee.Connect(shell.map, "Output", set, "Source");
    callee.Connect(get, read, set, target);
    callee.Connect(set, "Dest", shell.output, "Source");
    return get;
}

// 시스템 단계(role) → 이미터 A 단계 → 모듈 M: (body면 먼저 seed 난수를 Emitter.Mass에 쓰고) read
// (기본값 핀 readDefault — 연결은 seed 난수)를 Emitter.Out에 쓴다. 인스턴스 속성은 A.Foo·A.Out·
// A.Mass다.
PlumeCompiledScript FilterEmitterCompile(ScriptEnv& env, PlumeScriptRole role, StringView read,
                                         StringView readDefault,
                                         Span<const PlumeCompileVariable> variables,
                                         bool body) noexcept {
    ScriptDoc module(env);
    {
        const ModuleShell shell = MakeModuleShell(module);
        Guid head = shell.map;
        StringView headPin = "Output";
        if (body) {
            const Guid early = module.MapSet({{"Emitter.Mass", "float"}});
            module.Connect(shell.map, "Output", early, "Source");
            module.Connect(EntryRandom(module), "Result", early, "Emitter.Mass");
            head = early;
            headPin = "Dest";
        }

        const Guid get = module.MapGet({{read, "float"}});
        const Guid set = module.MapSet({{"Emitter.Out", "float"}});
        module.Connect(EntryRandom(module), "Result", get, readDefault);
        module.Connect(head, headPin, get, "Source");
        module.Connect(head, headPin, set, "Source");
        module.Connect(get, read, set, "Emitter.Out");
        module.Connect(set, "Dest", shell.output, "Source");
    }

    ScriptLibrary scripts;
    scripts.Add(CallScriptId(EntryModuleScript), module, variables);
    const bool spawn = role == PlumeScriptRole::SystemSpawn;
    StageEmitterDoc emitterA(env);
    const Guid emitterOutput = spawn ? emitterA.spawn : emitterA.update;
    const Guid call = ModuleCall(emitterA.doc, "M", CallScriptId(EntryModuleScript));
    emitterA.doc.Connect(emitterA.map, "Output", call, "Source");
    emitterA.doc.Connect(call, "Dest", emitterOutput, "Source");
    const PlumeStageEmitter emitters[] = {emitterA.Entry(FilterEmitterIndex, FilterEmitterName)};
    ScriptDoc doc(env);
    doc.scripts = &scripts;
    doc.emitters = emitters;
    const Guid ref =
        StageEmitterRef(doc, StageEmitterId(FilterEmitterIndex),
                        spawn ? PlumeScriptRole::EmitterSpawn : PlumeScriptRole::EmitterUpdate);
    const Guid output = StageSystem(doc, role, {ref});
    const PlumeScriptAttribute attributes[] = {{env.Intern("A.Foo"), PlumeTypes::Float},
                                               {env.Intern("A.Out"), PlumeTypes::Float},
                                               {env.Intern("A.Mass"), PlumeTypes::Float}};
    return doc.Compile(output, role, attributes);
}

} // namespace

TEST(PlumeCompiler_EntrySkipsStatic) {
    // static 입력은 입구가 평가하지 않는다(규칙 5 — static은 컴파일 값이다): 깊이 1 Module.Pick
    // (피호출 MapGet 자리)도, 깊이 2 Inner가 처음 읽는 별칭 없는 Local.Pick(더 깊은 틀 — 평가했다면
    // static 아닌 읽기로 기록된다)도 저장 값(EntryPickedCase)으로 고르고 메시지가 없다.
    ScriptEnv env;
    for (const bool deep : {false, true}) {
        ScriptDoc callee(env);
        ScriptDoc inner(env);
        ScriptLibrary scripts;
        if (deep) {
            FilterPickModule(inner, "Local.Pick", "Local.Pick Default");
            FilterPassModule(callee, EntryInnerScript);
            scripts.Add(CallScriptId(EntryInnerScript), inner);
        } else {
            FilterPickModule(callee, "Module.Pick", "Module.Pick Default");
        }

        scripts.Add(CallScriptId(EntryModuleScript), callee);
        const PlumeCompiledScript compiled =
            EntryCompile(env, scripts, PlumeScriptRole::ParticleUpdate);
        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        CHECK(EntryUniform(compiled, EntryLinkedName) == nullptr);
        CHECK(EntryRun(compiled, "Particles.Age") == EntryOtherLinked);
    }
}

TEST(PlumeCompiler_EntryFailIfPreviouslyNotSetOnce) {
    // 입구는 FailIfPreviouslyNotSet 읽기를 진단 없이 평가하고(UE bIgnoreDefaultSetFirst — 리뷰 N4),
    // 진단은 읽는 자리 하나다: 쓰지 않은 bool 모듈 입력(즉시 상수 후보 아님)은 피호출 MapGet 자리의
    // UnsupportedFeature 하나다.
    ScriptEnv env;
    ScriptDoc callee(env);
    const ModuleShell shell = MakeModuleShell(callee);
    const Guid get = callee.MapGet({{"Module.Flag", "bool"}});
    const Guid set = callee.MapSet({{"Particles.Flag", "bool"}});
    callee.Connect(shell.map, "Output", get, "Source");
    callee.Connect(shell.map, "Output", set, "Source");
    callee.Connect(get, "Module.Flag", set, "Particles.Flag");
    callee.Connect(set, "Dest", shell.output, "Source");
    const PlumeCompileVariable fail[] = {EntryVariable(env, "Module.Flag",
                                                       PlumeDefaultMode::FailIfPreviouslyNotSet,
                                                       StringView(), PlumeTypes::Bool)};
    ScriptLibrary scripts;
    scripts.Add(CallScriptId(EntryModuleScript), callee, fail);
    const PlumeCompiledScript compiled =
        EntryCompile(env, scripts, PlumeScriptRole::ParticleUpdate);
    REQUIRE(OnlyMessage(compiled, PlumeCompileMessageCode::UnsupportedFeature, "Module.Flag"));
    CHECK(compiled.messages[0].node == get);
    CHECK(compiled.messages[0].callPath.Size() == 1);
}

TEST(PlumeCompiler_EntryBindingRegistersBound) {
    // 속성 아닌 Binding(Module.X → Particles.Lifetime)은 입구가 bound 값을 읽고, bound 이름도 앞
    // 쓰기 없는 읽기로 핀 없이 등록된다(UE 1821–1846). 그래서 등록 차례가 두 값을 정한다:
    // Module.X가 먼저면 bound 이름이 먼저 등록되어 생성 단계에서 쓰지 않은 속성의 안쪽 읽기 값(0 —
    // UE GetConstant)이 뒤 MapGet Particles.Lifetime(저장 값 EntryStored) 읽기의 값이고, 그
    // MapGet이 먼저면 그 저장 값이 binding 값이다.
    ScriptEnv env;
    const PlumeCompileVariable bound[] = {
        EntryVariable(env, "Module.X", PlumeDefaultMode::Binding, "Particles.Lifetime")};
    for (const bool boundFirst : {true, false}) {
        ScriptDoc callee(env);
        const ModuleShell shell = MakeModuleShell(callee);
        const Guid get = callee.MapGet({{"Module.X", "float"}});
        const Guid late = callee.MapGet({{"Particles.Lifetime", "float"}});
        callee.SetValue(late, "Particles.Lifetime Default", FloatBytes({EntryStored}));
        // 걷기는 MapSet 핀 차례다(Age 먼저).
        const Guid set = callee.MapSet({{"Particles.Age", "float"}, {"Particles.Mass", "float"}});
        callee.Connect(shell.map, "Output", get, "Source");
        callee.Connect(shell.map, "Output", late, "Source");
        callee.Connect(shell.map, "Output", set, "Source");
        callee.Connect(boundFirst ? get : late, boundFirst ? "Module.X" : "Particles.Lifetime", set,
                       "Particles.Age");
        callee.Connect(boundFirst ? late : get, boundFirst ? "Particles.Lifetime" : "Module.X", set,
                       "Particles.Mass");
        callee.Connect(set, "Dest", shell.output, "Source");
        ScriptLibrary scripts;
        scripts.Add(CallScriptId(EntryModuleScript), callee, bound);
        const PlumeCompiledScript compiled =
            EntryCompile(env, scripts, PlumeScriptRole::ParticleSpawn);
        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        const float expected = boundFirst ? FilterUnwrittenBound : EntryStored;
        CHECK(EntryRun(compiled, "Particles.Age") == expected);
        CHECK(EntryRun(compiled, "Particles.Mass") == expected);
    }
}

TEST(PlumeCompiler_EntryEmitterFrameModule) {
    // 시스템 스크립트 이미터 틀이 부른 모듈(깊이 1)도 입구가 평가한다: 몸체가 먼저 seed 난수를
    // 써도 Custom 입력(기본값 그래프 seed 난수)은 몸체 난수 없는 같은 시스템의 값(호출 번호 1)이다.
    // 갱신 단계 모듈 입력(Module.X → A.M.X)과 시스템 생성 단계 인스턴스 속성(Emitter.Foo → A.Foo)
    // 모두 같다.
    ScriptEnv env;
    const PlumeCompileVariable custom[] = {
        EntryVariable(env, "Module.X", PlumeDefaultMode::Custom),
        EntryVariable(env, "Emitter.Foo", PlumeDefaultMode::Custom)};
    struct Case {
        PlumeScriptRole role;
        StringView read;
        StringView readDefault;
    };

    for (const Case& entry :
         {Case{PlumeScriptRole::SystemUpdate, "Module.X", "Module.X Default"},
          Case{PlumeScriptRole::SystemSpawn, "Emitter.Foo", "Emitter.Foo Default"}}) {
        const PlumeCompiledScript alone =
            FilterEmitterCompile(env, entry.role, entry.read, entry.readDefault, custom, false);
        const PlumeCompiledScript both =
            FilterEmitterCompile(env, entry.role, entry.read, entry.readDefault, custom, true);
        REQUIRE(alone.succeeded);
        REQUIRE(both.succeeded);
        CHECK(alone.messages.IsEmpty());
        CHECK(both.messages.IsEmpty());
        const float first = EntryRun(alone, "A.Out");
        CHECK(EntryRun(both, "A.Out") == first);
        CHECK(EntryRun(both, "A.Mass") != first);
        // 인스턴스 이름의 Custom 연결 값은 쓴 속성이 아니다(PUD108 쓴 속성은 입자 속성만 —
        // 인스턴스 이름은 PU4e1 규칙 6).
        if (entry.role == PlumeScriptRole::SystemSpawn) {
            CHECK(!EntryWrites(alone, env.Intern("A.Foo")));
            CHECK(!EntryWrites(both, env.Intern("A.Foo")));
        }
    }
}

TEST(PlumeCompiler_EntryMessagesMerge) {
    // 입구가 피호출 MapGet을 읽으며 낸 메시지는 읽는 자리 메시지와 같은 자리(피호출 틀)라 하나로
    // 합쳐진다: 깨진 저장 값(Local.Module.X)은 그 MapGet의 InvalidPinValue 하나다. 더 깊은 틀의
    // 연결된 첫 접촉 핀(깊이 2 Inner의 별칭 없는 Local.X)은 입구가 값을 정하지 않고 읽는 자리가
    // UnsupportedFeature 하나를 낸다.
    ScriptEnv env;
    {
        ScriptDoc callee(env);
        const ModuleShell shell = MakeModuleShell(callee);
        const Guid get = callee.MapGet({{"Local.Module.X", "float"}});
        callee.SetRawValue(get, "Local.Module.X Default", {1, 2});
        const Guid set = callee.MapSet({{"Particles.Age", "float"}});
        callee.Connect(shell.map, "Output", get, "Source");
        callee.Connect(shell.map, "Output", set, "Source");
        callee.Connect(get, "Local.Module.X", set, "Particles.Age");
        callee.Connect(set, "Dest", shell.output, "Source");
        ScriptLibrary scripts;
        scripts.Add(CallScriptId(EntryModuleScript), callee);
        const PlumeCompiledScript compiled =
            EntryCompile(env, scripts, PlumeScriptRole::ParticleUpdate);
        CHECK(!compiled.succeeded);
        REQUIRE(compiled.messages.Size() == 1);
        CHECK(compiled.messages[0].code == PlumeCompileMessageCode::InvalidPinValue);
        CHECK(compiled.messages[0].node == get);
    }

    {
        ScriptDoc inner(env);
        FilterLinkedReadModule(inner, "Local.X", "Local.X Default", "Particles.Age");
        ScriptDoc callee(env);
        FilterPassModule(callee, EntryInnerScript);
        const PlumeCompileVariable custom[] = {
            EntryVariable(env, "Local.X", PlumeDefaultMode::Custom)};
        ScriptLibrary scripts;
        scripts.Add(CallScriptId(EntryModuleScript), callee);
        scripts.Add(CallScriptId(EntryInnerScript), inner, custom);
        CHECK(OnlyMessage(EntryCompile(env, scripts, PlumeScriptRole::ParticleUpdate),
                          PlumeCompileMessageCode::UnsupportedFeature, "Local.X"));
    }
}

TEST(PlumeCompiler_EntryGatherRepeat) {
    // 모으기를 되풀이해도(코드 노드가 먼저 쓴 Local.X의 타입을 뒤 MapGet이 알려 준다) 마지막 모으기
    // 번역의 히스토리가 마지막 번역과 맞는다: 메시지가 없고 입구가 Custom 입력(기본값 그래프 seed
    // 난수)을 호출 번호 1로 정한다.
    ScriptEnv env;
    const float first = EntryFirstRandom(env);
    ScriptDoc callee(env);
    const ModuleShell shell = MakeModuleShell(callee);
    const Guid code =
        ScriptCodeNode(env, callee, "Local.X = 1; Out = Local.X;", "float", "Map", false, "MapOut");
    const Guid get = callee.MapGet({{"Local.X", "float"}, {"Module.R", "float"}});
    const Guid set = callee.MapSet(
        {{"Particles.Age", "float"}, {"Particles.Mass", "float"}, {"Particles.Foo", "float"}});
    callee.Connect(shell.map, "Output", code, "Map");
    callee.Connect(code, "MapOut", get, "Source");
    callee.Connect(EntryRandom(callee), "Result", get, "Module.R Default");
    callee.Connect(code, "MapOut", set, "Source");
    callee.Connect(code, "Out", set, "Particles.Age");
    callee.Connect(get, "Module.R", set, "Particles.Mass");
    callee.Connect(get, "Local.X", set, "Particles.Foo");
    callee.Connect(set, "Dest", shell.output, "Source");
    const PlumeCompileVariable custom[] = {
        EntryVariable(env, "Module.R", PlumeDefaultMode::Custom)};
    ScriptLibrary scripts;
    scripts.Add(CallScriptId(EntryModuleScript), callee, custom);
    const PlumeCompiledScript compiled =
        EntryCompile(env, scripts, PlumeScriptRole::ParticleUpdate);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    CHECK(EntryRun(compiled, "Particles.Age") == FilterCodeWritten);
    CHECK(EntryRun(compiled, "Particles.Foo") == FilterCodeWritten);
    CHECK(EntryRun(compiled, "Particles.Mass") == first);
}

TEST(PlumeCompiler_EntryMissingRangeReported) {
    // 모으기 번역과 마지막 번역이 다른 그래프를 받아(해석기 계약 위반) 마지막 번역의 맵 연결 호출에
    // 히스토리 구간이 없으면 입구를 조용히 건너뛰지 않고 그 호출 자리의 InternalError다(리뷰 L2).
    ScriptEnv env;
    ScriptDoc gathered(env);
    FilterPassModule(gathered, EntryInnerScript);
    ScriptDoc last(env);
    // 노드 하나를 먼저 두어 Inner 호출 노드 id가 다르다.
    last.AddReroute();
    const Guid finalCall = FilterPassModule(last, EntryInnerScript);
    ScriptDoc inner(env);
    {
        const ModuleShell shell = MakeModuleShell(inner);
        inner.Connect(shell.map, "Output", shell.output, "Source");
    }

    ScriptLibrary scripts;
    scripts.AddAlternating(CallScriptId(EntryModuleScript), gathered, last);
    scripts.Add(CallScriptId(EntryInnerScript), inner);
    ScriptDoc doc(env);
    doc.scripts = &scripts;
    doc.optimize = false;
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid call = ModuleCall(doc, "Mod", CallScriptId(EntryModuleScript));
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(map, "Output", call, "Source");
    doc.Connect(call, "Dest", output, "Source");
    const PlumeCompiledScript compiled =
        EntryCompileDoc(env, doc, output, PlumeScriptRole::ParticleUpdate);
    REQUIRE(OnlyMessage(compiled, PlumeCompileMessageCode::InternalError, FilterMissingRange));
    CHECK(compiled.messages[0].node == finalCall);
}

TEST(PlumeCompiler_EntrySpawnCustomAttribute) {
    // 생성 단계 속성(Particles.Foo)의 Custom 연결을 호출 입구가 정한다(PUD108 — 기본값 핀 시험의
    // 것은 단계 틀): 죽은 코드여도 연결 값(User.Linked)이 데이터셋 값이고 읽은 속성이다.
    ScriptEnv env;
    ScriptDoc callee(env);
    FilterLinkedReadModule(callee, "Particles.Foo", "Particles.Foo Default", "Local.Z");
    const PlumeCompileVariable custom[] = {
        EntryVariable(env, "Particles.Foo", PlumeDefaultMode::Custom)};
    ScriptLibrary scripts;
    scripts.Add(CallScriptId(EntryModuleScript), callee, custom);
    const PlumeCompiledScript compiled = EntryCompile(env, scripts, PlumeScriptRole::ParticleSpawn);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    CHECK(EntryUniform(compiled, EntryLinkedName) != nullptr);
    CHECK(EntryReads(compiled, env.Intern("Particles.Foo")));
    // 정해진 값은 생성 값이라 쓴 속성이기도 하다(시스템 합성 layout에 든다).
    CHECK(EntryWrites(compiled, env.Intern("Particles.Foo")));
    CHECK(EntryRun(compiled, "Particles.Foo") == EntryLinked);
}

TEST(PlumeCompiler_EntryAssignmentWriteTouch) {
    // Assignment는 읽기(bound 기본값 Engine.DeltaTime) 뒤 대상 쓰기를 등록한다(UE Assignment
    // 그래프는 MapGet 다음 MapSet): 뒤 모듈의 Particles.Foo 읽기는 앞 쓰기가 있는 읽기라 입구가
    // 평가하지 않고(Custom 연결 User.Linked는 컴파일되지 않는다) 값은 Assignment가 쓴 bound 값이다.
    ScriptEnv env;
    ScriptDoc callee(env);
    FilterLinkedReadModule(callee, "Particles.Foo", "Particles.Foo Default", "Particles.Mass");
    const PlumeCompileVariable custom[] = {
        EntryVariable(env, "Particles.Foo", PlumeDefaultMode::Custom)};
    ScriptLibrary scripts;
    scripts.Add(CallScriptId(EntryModuleScript), callee, custom);
    ScriptDoc doc(env);
    doc.scripts = &scripts;
    doc.emitterName = EntryEmitter;
    PlumeAssignmentNodeProperties properties(env.allocator);
    properties.name = env.Intern("Set");
    env.Pins(properties.targets, {{"Particles.Foo", "float"}});
    // binding은 값과 함께 둘 수 없다(값 byte는 비운다).
    PlumeAssignmentDefault fallback(env.allocator);
    fallback.binding = env.Intern(FilterAssignmentBinding);
    Need(properties.defaults.TryPushBack(Move(fallback)).IsOk(), "default failed");
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid assignment = doc.Add(PlumeNodeKind::Assignment, properties);
    const Guid call = ModuleCall(doc, "Mod", CallScriptId(EntryModuleScript));
    const Guid output = doc.Output(PlumeScriptRole::ParticleSpawn);
    doc.Connect(map, "Output", assignment, "Source");
    doc.Connect(assignment, "Dest", call, "Source");
    doc.Connect(call, "Dest", output, "Source");
    const PlumeCompiledScript compiled =
        EntryCompileDoc(env, doc, output, PlumeScriptRole::ParticleSpawn);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    CHECK(EntryUniform(compiled, EntryLinkedName) == nullptr);
    REQUIRE(EntryUniform(compiled, FilterAssignmentBinding) != nullptr);
    ScriptRun run(compiled, EntryRows);
    run.SetUniform(FilterAssignmentBinding, 0, FloatBits(EntryBound));
    run.Execute();
    CHECK(run.OutFloat("Particles.Foo", 0, 0) == EntryBound);
    CHECK(run.OutFloat("Particles.Mass", 0, 0) == EntryBound);
}

} // namespace rocks::plume_compiler_test
