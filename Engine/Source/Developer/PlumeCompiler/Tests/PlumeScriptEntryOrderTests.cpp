#include <PlumeTestFixtures/PlumeScriptEntryTestEnv.h>

#include <Base/InitializerList.h>
#include <TestSupport/Test.h>

// PU4f2d1b 구현 리뷰가 찾은 시험 빈틈 가운데 등록 차례 시험이다(Docs/Design/Plume/24-Revisions/
// 24.45-Pu4f2d1bImplementation.ko.md T1–T5·T13 — UE BuildParameterMapHistory 차례): 한 MapGet의
// 연결 출력 둘, 호출 값 핀, 기본값 그래프 안 Custom 읽기(중첩·재진입), 앞 호출이 등록한 이름,
// 낮추는 차례와 반대인 첫 접촉, 쓰이지 않는 기본값 그래프 안 호출·등록.
namespace rocks::plume_compiler_test {

namespace {

// 기본값 그래프·값 핀 쪽 MapGet의 저장 값이다(다른 쪽 저장 값은 EntryInnerStored — 첫 접촉 5와 7).
constexpr float OrderGraphStored = 5.0f;
constexpr StringView OrderExternalName = "User.Ext";

} // namespace

TEST(PlumeCompiler_EntryMapGetOutputOrder) {
    // 한 MapGet의 연결된 Custom 출력 둘(기본값 그래프 모두 seed 난수)은 출력 차례로 등록되어 입구가
    // 그 차례로 평가한다: 몸체가 B를 먼저 써도 첫 출력이 호출 번호 1이고, 출력 차례를 바꾸면 값도
    // 바뀐다. 앞 출력이 연결되지 않으면(저장 값) 뒤 연결 출력이 호출 번호 1이다.
    ScriptEnv env;
    const float first = EntryFirstRandom(env);
    const PlumeCompileVariable custom[] = {
        EntryVariable(env, "Local.Module.A", PlumeDefaultMode::Custom),
        EntryVariable(env, "Local.Module.B", PlumeDefaultMode::Custom)};
    const auto compile = [&env, &custom](bool aFirst, bool linkA) noexcept {
        ScriptDoc callee(env);
        const ModuleShell shell = MakeModuleShell(callee);
        const Guid get =
            aFirst ? callee.MapGet({{"Local.Module.A", "float"}, {"Local.Module.B", "float"}})
                   : callee.MapGet({{"Local.Module.B", "float"}, {"Local.Module.A", "float"}});
        if (linkA) {
            callee.Connect(EntryRandom(callee), "Result", get, "Local.Module.A Default");
        } else {
            callee.SetValue(get, "Local.Module.A Default", FloatBytes({EntryStored}));
        }

        callee.Connect(EntryRandom(callee), "Result", get, "Local.Module.B Default");
        const Guid setMass = callee.MapSet({{"Particles.Mass", "float"}});
        const Guid setAge = callee.MapSet({{"Particles.Age", "float"}});
        callee.Connect(shell.map, "Output", get, "Source");
        callee.Connect(shell.map, "Output", setMass, "Source");
        callee.Connect(get, "Local.Module.B", setMass, "Particles.Mass");
        callee.Connect(setMass, "Dest", setAge, "Source");
        callee.Connect(get, "Local.Module.A", setAge, "Particles.Age");
        callee.Connect(setAge, "Dest", shell.output, "Source");
        ScriptLibrary scripts;
        scripts.Add(CallScriptId(EntryModuleScript), callee, custom);
        return EntryCompile(env, scripts, PlumeScriptRole::ParticleUpdate);
    };

    const PlumeCompiledScript inOrder = compile(true, true);
    const PlumeCompiledScript swapped = compile(false, true);
    const PlumeCompiledScript stored = compile(true, false);
    for (const PlumeCompiledScript* compiled : {&inOrder, &swapped, &stored}) {
        REQUIRE(compiled->succeeded);
        CHECK(compiled->messages.IsEmpty());
    }

    const float second = EntryRun(inOrder, "Particles.Mass");
    CHECK(EntryRun(inOrder, "Particles.Age") == first);
    CHECK(second != first);
    CHECK(EntryRun(swapped, "Particles.Mass") == first);
    CHECK(EntryRun(swapped, "Particles.Age") == second);
    CHECK(EntryRun(stored, "Particles.Age") == EntryStored);
    CHECK(EntryRun(stored, "Particles.Mass") == first);
}

TEST(PlumeCompiler_EntryCallValuePinFirst) {
    // 호출 값 핀으로 들어온 읽기는 피호출 몸체보다 먼저 등록된다(UE 함수 호출 히스토리 — 입력 방문
    // 뒤 피호출): 깊이 1 MapGet Local.Y(저장 값 OrderGraphStored)가 값 핀으로 Inner에 들어가고
    // Inner 몸체도 Local.Y(저장 값 EntryInnerStored)를 읽으면 첫 접촉은 값 핀 쪽이라 두 읽기 모두
    // OrderGraphStored다.
    ScriptEnv env;
    ScriptDoc inner(env);
    {
        const ModuleShell shell = MakeModuleShell(inner);
        const Guid value = ExposedInput(inner, "Value", "float", true);
        const Guid get = inner.MapGet({{"Local.Y", "float"}});
        inner.SetValue(get, "Local.Y Default", FloatBytes({EntryInnerStored}));
        const Guid set = inner.MapSet({{"Particles.Age", "float"}, {"Particles.Foo", "float"}});
        inner.Connect(shell.map, "Output", get, "Source");
        inner.Connect(shell.map, "Output", set, "Source");
        inner.Connect(value, "Output", set, "Particles.Age");
        inner.Connect(get, "Local.Y", set, "Particles.Foo");
        inner.Connect(set, "Dest", shell.output, "Source");
    }

    ScriptDoc outer(env);
    {
        const ModuleShell shell = MakeModuleShell(outer);
        const Guid get = outer.MapGet({{"Local.Y", "float"}});
        outer.SetValue(get, "Local.Y Default", FloatBytes({OrderGraphStored}));
        const Guid call =
            ModuleCall(outer, "Inner", CallScriptId(EntryInnerScript), {{"Value", "float"}});
        outer.Connect(shell.map, "Output", get, "Source");
        outer.Connect(shell.map, "Output", call, "Source");
        outer.Connect(get, "Local.Y", call, "Value");
        outer.Connect(call, "Dest", shell.output, "Source");
    }

    ScriptLibrary scripts;
    scripts.Add(CallScriptId(EntryModuleScript), outer, Span<const PlumeCompileVariable>());
    scripts.Add(CallScriptId(EntryInnerScript), inner, Span<const PlumeCompileVariable>());
    const PlumeCompiledScript compiled =
        EntryCompile(env, scripts, PlumeScriptRole::ParticleUpdate);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    CHECK(EntryRun(compiled, "Particles.Age") == OrderGraphStored);
    CHECK(EntryRun(compiled, "Particles.Foo") == OrderGraphStored);
}

TEST(PlumeCompiler_EntryDefaultGraphReadsCustom) {
    // 기본값 그래프가 다른 Custom 입력을 읽으면 그 입력이 먼저 등록된다(UE는 기본값 핀을 등록 전에
    // 방문한다): A ← B ← C ← seed 난수 중첩에서 입구는 C·B·A 차례로 평가하고, 기본값 그래프를
    // 기다리면 다시 들어와 이어서 한다(기본값 그래프 맵은 Begin Defaults). 셋 모두 호출 번호 1이고
    // 몸체가 먼저 부른 난수(Particles.Foo)는 2다. 몸체가 C를 다시 읽어도 같은 값이다.
    ScriptEnv env;
    const float first = EntryFirstRandom(env);
    ScriptDoc callee(env);
    const ModuleShell shell = MakeModuleShell(callee);
    const Guid defaults = EntryBeginDefaults(callee);
    const Guid early = callee.MapSet({{"Particles.Foo", "float"}});
    const Guid getC = callee.MapGet({{"Local.Module.C", "float"}});
    const Guid getB = callee.MapGet({{"Local.Module.B", "float"}});
    const Guid getA = callee.MapGet({{"Local.Module.A", "float"}});
    const Guid againC = callee.MapGet({{"Local.Module.C", "float"}});
    const Guid set = callee.MapSet({{"Particles.Age", "float"}, {"Particles.Mass", "float"}});
    callee.Connect(shell.map, "Output", early, "Source");
    callee.Connect(EntryRandom(callee), "Result", early, "Particles.Foo");
    callee.Connect(defaults, "Output", getC, "Source");
    callee.Connect(EntryRandom(callee), "Result", getC, "Local.Module.C Default");
    callee.Connect(defaults, "Output", getB, "Source");
    callee.Connect(getC, "Local.Module.C", getB, "Local.Module.B Default");
    callee.Connect(early, "Dest", getA, "Source");
    callee.Connect(getB, "Local.Module.B", getA, "Local.Module.A Default");
    callee.Connect(early, "Dest", againC, "Source");
    callee.Connect(early, "Dest", set, "Source");
    callee.Connect(getA, "Local.Module.A", set, "Particles.Age");
    callee.Connect(againC, "Local.Module.C", set, "Particles.Mass");
    callee.Connect(set, "Dest", shell.output, "Source");
    const PlumeCompileVariable custom[] = {
        EntryVariable(env, "Local.Module.A", PlumeDefaultMode::Custom),
        EntryVariable(env, "Local.Module.B", PlumeDefaultMode::Custom),
        EntryVariable(env, "Local.Module.C", PlumeDefaultMode::Custom)};
    ScriptLibrary scripts;
    scripts.Add(CallScriptId(EntryModuleScript), callee, custom);
    const PlumeCompiledScript compiled =
        EntryCompile(env, scripts, PlumeScriptRole::ParticleUpdate);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    CHECK(EntryRun(compiled, "Particles.Age") == first);
    CHECK(EntryRun(compiled, "Particles.Mass") == first);
    CHECK(EntryRun(compiled, "Particles.Foo") != first);
}

TEST(PlumeCompiler_EntryEarlierCallName) {
    // 앞 호출(First)이 처음 등록한 별칭 없는 이름(Local.X — 저장 값 EntryStored)은 뒤 호출(Second)
    // 구간에 없어 그 입구가 평가하지 않는다: 뒤 호출의 Custom 연결(User.Linked)은 컴파일되지 않고
    // 두 읽기 모두 앞 첫 접촉 값이다.
    ScriptEnv env;
    ScriptDoc first(env);
    {
        const ModuleShell shell = MakeModuleShell(first);
        const Guid get = first.MapGet({{"Local.X", "float"}});
        first.SetValue(get, "Local.X Default", FloatBytes({EntryStored}));
        const Guid set = first.MapSet({{"Particles.Age", "float"}});
        first.Connect(shell.map, "Output", get, "Source");
        first.Connect(shell.map, "Output", set, "Source");
        first.Connect(get, "Local.X", set, "Particles.Age");
        first.Connect(set, "Dest", shell.output, "Source");
    }

    ScriptDoc second(env);
    {
        const ModuleShell shell = MakeModuleShell(second);
        const Guid get = second.MapGet({{"Local.X", "float"}});
        const Guid set = second.MapSet({{"Particles.Mass", "float"}});
        second.Connect(second.Input(EntryLinkedName, "float", PlumeInputUsage::SystemConstant),
                       "Output", get, "Local.X Default");
        second.Connect(shell.map, "Output", get, "Source");
        second.Connect(shell.map, "Output", set, "Source");
        second.Connect(get, "Local.X", set, "Particles.Mass");
        second.Connect(set, "Dest", shell.output, "Source");
    }

    const PlumeCompileVariable custom[] = {EntryVariable(env, "Local.X", PlumeDefaultMode::Custom)};
    ScriptLibrary scripts;
    scripts.Add(CallScriptId(EntryModuleScript), first, Span<const PlumeCompileVariable>());
    scripts.Add(CallScriptId(EntryInnerScript), second, custom);
    ScriptDoc doc(env);
    doc.scripts = &scripts;
    doc.emitterName = EntryEmitter;
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid firstCall = ModuleCall(doc, "First", CallScriptId(EntryModuleScript));
    const Guid secondCall = ModuleCall(doc, "Second", CallScriptId(EntryInnerScript));
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(map, "Output", firstCall, "Source");
    doc.Connect(firstCall, "Dest", secondCall, "Source");
    doc.Connect(secondCall, "Dest", output, "Source");
    const PlumeCompiledScript compiled =
        EntryCompileDoc(env, doc, output, PlumeScriptRole::ParticleUpdate);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    CHECK(EntryUniform(compiled, EntryLinkedName) == nullptr);
    CHECK(EntryRun(compiled, "Particles.Age") == EntryStored);
    CHECK(EntryRun(compiled, "Particles.Mass") == EntryStored);
}

TEST(PlumeCompiler_EntryFirstTouchAgainstLowering) {
    // 첫 접촉은 걷기 차례로 정해진다: MapGet M{Local.Module.Y(저장 값 EntryInnerStored),
    // Local.Module.A(Custom ← D의 Local.Module.Y, 저장 값 OrderGraphStored)}에서 Y가 먼저
    // 등록되므로, 낮추기는 A의 기본값 그래프(D)를 먼저 읽지만 Y·A 모두 EntryInnerStored다. M 출력
    // 차례를 바꾸면 D가 첫 접촉이라 둘 다 OrderGraphStored다(D 맵은 Begin Defaults).
    ScriptEnv env;
    const PlumeCompileVariable custom[] = {
        EntryVariable(env, "Local.Module.A", PlumeDefaultMode::Custom)};
    for (const bool yFirst : {true, false}) {
        ScriptDoc callee(env);
        const ModuleShell shell = MakeModuleShell(callee);
        const Guid get =
            yFirst ? callee.MapGet({{"Local.Module.Y", "float"}, {"Local.Module.A", "float"}})
                   : callee.MapGet({{"Local.Module.A", "float"}, {"Local.Module.Y", "float"}});
        callee.SetValue(get, "Local.Module.Y Default", FloatBytes({EntryInnerStored}));
        const Guid graph = callee.MapGet({{"Local.Module.Y", "float"}});
        callee.SetValue(graph, "Local.Module.Y Default", FloatBytes({OrderGraphStored}));
        const Guid set = callee.MapSet({{"Particles.Age", "float"}, {"Particles.Mass", "float"}});
        callee.Connect(shell.map, "Output", get, "Source");
        callee.Connect(EntryBeginDefaults(callee), "Output", graph, "Source");
        callee.Connect(graph, "Local.Module.Y", get, "Local.Module.A Default");
        callee.Connect(shell.map, "Output", set, "Source");
        callee.Connect(get, "Local.Module.Y", set, "Particles.Age");
        callee.Connect(get, "Local.Module.A", set, "Particles.Mass");
        callee.Connect(set, "Dest", shell.output, "Source");
        ScriptLibrary scripts;
        scripts.Add(CallScriptId(EntryModuleScript), callee, custom);
        const PlumeCompiledScript compiled =
            EntryCompile(env, scripts, PlumeScriptRole::ParticleUpdate);
        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        const float expected = yFirst ? EntryInnerStored : OrderGraphStored;
        CHECK(EntryRun(compiled, "Particles.Age") == expected);
        CHECK(EntryRun(compiled, "Particles.Mass") == expected);
    }
}

TEST(PlumeCompiler_EntryUnusedDefaultGraph) {
    // 쓰이지 않는 기본값 그래프(외부 이름 User.Ext의 연결 — 경고 하나)도 걷기가 낮춰 따라간다(UE
    // 히스토리는 기본값 핀을 방문한다): 그 안 MapGet(Local.Module.Y, 저장 값 OrderGraphStored)이 첫
    // 접촉이라 몸체 뒤 읽기(저장 값 EntryInnerStored)도 그 값이다. 그 그래프 안 모듈 호출(Inner —
    // Custom 연결 User.Other 읽기)은 마지막 번역이 낮추지 않아 입구도 없다(구간 없음 진단도
    // User.Other uniform도 없다).
    ScriptEnv env;
    ScriptDoc inner(env);
    {
        const ModuleShell shell = MakeModuleShell(inner);
        const Guid get = inner.MapGet({{"Module.Z", "float"}});
        const Guid set = inner.MapSet({{"Particles.Foo", "float"}});
        inner.Connect(inner.Input(EntryOtherLinkedName, "float", PlumeInputUsage::SystemConstant),
                      "Output", get, "Module.Z Default");
        inner.Connect(shell.map, "Output", get, "Source");
        inner.Connect(shell.map, "Output", set, "Source");
        inner.Connect(get, "Module.Z", set, "Particles.Foo");
        inner.Connect(set, "Dest", shell.output, "Source");
    }

    ScriptDoc callee(env);
    {
        const ModuleShell shell = MakeModuleShell(callee);
        const Guid call = ModuleCall(callee, "Inner", CallScriptId(EntryInnerScript));
        const Guid graph = callee.MapGet({{"Local.Module.Y", "float"}});
        callee.SetValue(graph, "Local.Module.Y Default", FloatBytes({OrderGraphStored}));
        const Guid external = callee.MapGet({{OrderExternalName, "float"}});
        const Guid later = callee.MapGet({{"Local.Module.Y", "float"}});
        callee.SetValue(later, "Local.Module.Y Default", FloatBytes({EntryInnerStored}));
        const Guid set = callee.MapSet({{"Particles.Mass", "float"}, {"Particles.Age", "float"}});
        callee.Connect(EntryBeginDefaults(callee), "Output", call, "Source");
        callee.Connect(call, "Dest", graph, "Source");
        callee.Connect(shell.map, "Output", external, "Source");
        callee.Connect(graph, "Local.Module.Y", external, "User.Ext Default");
        callee.Connect(shell.map, "Output", later, "Source");
        callee.Connect(shell.map, "Output", set, "Source");
        callee.Connect(external, OrderExternalName, set, "Particles.Mass");
        callee.Connect(later, "Local.Module.Y", set, "Particles.Age");
        callee.Connect(set, "Dest", shell.output, "Source");
    }

    const PlumeCompileVariable innerCustom[] = {
        EntryVariable(env, "Module.Z", PlumeDefaultMode::Custom)};
    const PlumeCompileVariable custom[] = {
        EntryVariable(env, OrderExternalName, PlumeDefaultMode::Custom)};
    ScriptLibrary scripts;
    scripts.Add(CallScriptId(EntryModuleScript), callee, custom);
    scripts.Add(CallScriptId(EntryInnerScript), inner, innerCustom);
    const PlumeCompiledScript compiled =
        EntryCompile(env, scripts, PlumeScriptRole::ParticleUpdate);
    CHECK(OnlyWarning(compiled, PlumeCompileMessageCode::DefaultPinLinkIgnored, OrderExternalName));
    CHECK(EntryUniform(compiled, EntryOtherLinkedName) == nullptr);
    CHECK(EntryRun(compiled, "Particles.Age") == OrderGraphStored);
}

} // namespace rocks::plume_compiler_test
