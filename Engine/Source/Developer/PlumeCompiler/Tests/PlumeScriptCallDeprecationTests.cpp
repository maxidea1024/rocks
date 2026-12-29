#include <PlumeTestFixtures/PlumeScriptCallTestEnv.h>

#include <TestSupport/Test.h>

// 폐기 스크립트 호출 경고 시험이다(Docs/Design/Plume/09-DataPorts/
// 09.21.14-Pu8g4fEngineSourceLibrary.ko.md PUD393 — UE NiagaraNodeFunctionCall Compile의 Warning):
// 켜진 호출마다 ScriptDeprecated 하나(subject 호출 이름, detail 이유, suggestion 추천 경로)이고
// 결과는 성공이다. 꺼진 호출과 폐기 아닌 호출은 경고가 없고, 공백뿐인 이유는 없는 것으로 본다.
namespace rocks::plume_compiler_test {

namespace {

constexpr float DeprecationMass = 3.0f;
constexpr StringView DeprecationReason = "Use the faster module";
constexpr StringView DeprecationPath = "/Engine/Plume/Modules/New";

// Particles.Mass에 DeprecationMass를 쓰는 모듈이다.
void DeprecationMassModule(ScriptDoc& callee) noexcept {
    const ModuleShell shell = MakeModuleShell(callee);
    const Guid set = callee.MapSet({{"Particles.Mass", "float"}});
    callee.SetValue(set, "Particles.Mass", FloatBytes({DeprecationMass}));
    callee.Connect(shell.map, "Output", set, "Source");
    callee.Connect(set, "Dest", shell.output, "Source");
}

struct DeprecationRun {
    PlumeCompiledScript compiled;
    Guid call;
};

// map → call("Old") → output 단계를 env에서 컴파일한다(callee는 reason·path로 폐기 — deprecated가
// 거짓이면 폐기 아님, disabled면 호출 노드를 끈다).
DeprecationRun DeprecationCompile(ScriptEnv& env, bool deprecated, StringView reason,
                                  StringView path, bool disabled = false) noexcept {
    ScriptDoc callee(env);
    DeprecationMassModule(callee);
    ScriptLibrary scripts;
    scripts.Add(CallScriptId(1), callee);
    if (deprecated) {
        scripts.SetDeprecated(CallScriptId(1), reason, path);
    }

    ScriptDoc doc(env);
    doc.scripts = &scripts;
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid call = ModuleCall(doc, "Old", CallScriptId(1));
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(map, "Output", call, "Source");
    doc.Connect(call, "Dest", output, "Source");
    if (disabled) {
        doc.Disable(call);
    }

    const PlumeScriptAttribute attributes[] = {
        {doc.env.Intern("Particles.Age"), PlumeTypes::Float}};
    return DeprecationRun{doc.Compile(output, PlumeScriptRole::ParticleUpdate, attributes), call};
}

// ScriptDeprecated 메시지다(없으면 null).
const PlumeCompileMessage* DeprecationMessage(const PlumeCompiledScript& compiled) noexcept {
    for (const PlumeCompileMessage& message : compiled.messages) {
        if (message.code == PlumeCompileMessageCode::ScriptDeprecated) {
            return &message;
        }
    }

    return nullptr;
}

} // namespace

TEST(PlumeCompiler_ScriptCallDeprecatedWarning) {
    // 이유·추천은 메시지 칸으로 가고, 둘 다 없으면 빈 칸이다(문구는 FormatPlumeCompileMessage가
    // UE 넷 중 하나를 고른다 — PlumeCompileMessageFormatTests).
    ScriptEnv env;
    const DeprecationRun both = DeprecationCompile(env, true, DeprecationReason, DeprecationPath);
    REQUIRE(both.compiled.succeeded);
    CHECK(CountMessages(both.compiled, PlumeCompileMessageCode::ScriptDeprecated) == 1);
    const PlumeCompileMessage* message = DeprecationMessage(both.compiled);
    REQUIRE(message != nullptr);
    CHECK(message->severity == PlumeCompileSeverity::Warning);
    CHECK(message->node == both.call);
    CHECK(message->subject.View() == "Old");
    CHECK(message->detail.View() == DeprecationReason);
    CHECK(message->suggestion.View() == DeprecationPath);
    REQUIRE(both.compiled.particleLayout.FindVariable("Particles.Mass"));

    const DeprecationRun bare = DeprecationCompile(env, true, "", "");
    REQUIRE(bare.compiled.succeeded);
    const PlumeCompileMessage* plain = DeprecationMessage(bare.compiled);
    REQUIRE(plain != nullptr);
    CHECK(plain->detail.IsEmpty() && plain->suggestion.IsEmpty());

    // 공백뿐인 이유는 없는 것이다(UE IsEmptyOrWhitespace — ICU 공백이라 U+3000 전각 공백도 공백,
    // 줄을 묶는 U+00A0은 공백이 아니어서 이유로 남는다).
    const DeprecationRun blank =
        DeprecationCompile(env, true, " \t\n\u3000\u2028", DeprecationPath);
    const PlumeCompileMessage* trimmed = DeprecationMessage(blank.compiled);
    REQUIRE(trimmed != nullptr);
    CHECK(trimmed->detail.IsEmpty());
    CHECK(trimmed->suggestion.View() == DeprecationPath);
    const DeprecationRun glued = DeprecationCompile(env, true, "\u00a0", DeprecationPath);
    const PlumeCompileMessage* kept = DeprecationMessage(glued.compiled);
    REQUIRE(kept != nullptr);
    CHECK(kept->detail.View() == "\u00a0");
}

TEST(PlumeCompiler_ScriptCallDeprecatedQuiet) {
    // 폐기 아닌 호출과 꺼진 호출(UE IsNodeEnabled)은 경고가 없다.
    ScriptEnv env;
    const DeprecationRun current =
        DeprecationCompile(env, false, DeprecationReason, DeprecationPath);
    REQUIRE(current.compiled.succeeded);
    CHECK(current.compiled.messages.IsEmpty());
    const DeprecationRun disabled =
        DeprecationCompile(env, true, DeprecationReason, DeprecationPath, true);
    REQUIRE(disabled.compiled.succeeded);
    CHECK(DeprecationMessage(disabled.compiled) == nullptr);
}

} // namespace rocks::plume_compiler_test
