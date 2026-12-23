#include <PlumeTestFixtures/PlumeScriptCallTestEnv.h>

#include <Base/InitializerList.h>
#include <PlumeSchema/PlumeCallPinKey.h>
#include <PlumeSchema/PlumeInputNodeProperties.generated.h>
#include <PlumeSchema/PlumePinListProperties.generated.h>
#include <TestSupport/Test.h>

// 호출 틀의 컴파일 상수와 같은 이름 입력·출력 호출 시험이다(Docs/Design/Plume/
// 06-ScriptGraphAndCompile/06.12.11-Composition.ko.md 컴파일 상수, 06.12.7·6.11.3절 핀 세부 —
// PUD100, 리뷰 24.36절): 함수 안 Parameter·SystemConstant Input은 어느 틀이든 상수를 먼저 보고
// (노출 매개변수도 호출 핀보다 먼저), 아는 이름(엔진 상수·속성 기본값 표)인 노출 매개변수는 호출
// 핀을 보지 않고(PUD103, 리뷰 24.37절), 출력 키 "<이름>#Out"은 목록 이름으로 짝 짓는다.
namespace rocks::plume_compiler_test {
namespace {

constexpr usize CallConstantRows = 4;
constexpr float CallConstantTrue = 1.0f;
constexpr float CallConstantFalse = 0.0f;
constexpr float CallSharedStored = 13.0f;
constexpr uint32 CallKnownPositionComponents = 3;

// 함수 상수 Input 한 꼴이다.
enum class CallConstantForm {
    SystemConstant,
    HiddenParameter,
    ExposedParameter,
};

// Input(form, name bool) → If(참 1·거짓 0) → 출력 Value(float) 함수다.
void CallConstantFunction(ScriptDoc& callee, CallConstantForm form, StringView name) noexcept {
    PlumeInputNodeProperties properties(callee.env.allocator);
    properties.name = callee.env.Intern(name);
    properties.type = callee.env.Intern("bool");
    properties.usage = form == CallConstantForm::SystemConstant ? PlumeInputUsage::SystemConstant
                                                                : PlumeInputUsage::Parameter;
    properties.exposed = form == CallConstantForm::ExposedParameter;
    const Guid input = callee.Add(PlumeNodeKind::Input, properties);
    PlumePinListProperties branchProperties(callee.env.allocator);
    callee.env.Pins(branchProperties.outputs, {{"Value", "float"}});
    const Guid branch = callee.Add(PlumeNodeKind::If, branchProperties);
    callee.SetValue(branch, "Value if True", FloatBytes({CallConstantTrue}));
    callee.SetValue(branch, "Value if False", FloatBytes({CallConstantFalse}));
    const Guid out = FunctionOutput(callee, PlumeScriptRole::Function, {{"Value", "float"}});
    callee.Connect(input, "Output", branch, "Condition");
    callee.Connect(branch, "Value", out, "Value");
}

// 함수를 입자 갱신에서 불러 Particles.Age에 쓴 결과다(uniform이 있으면 실패 — 상수로 접혔다).
// 노출 매개변수 꼴은 호출 핀에 상수(constant)와 반대 값을 저장해 둔다(상수가 이겨야 한다).
float CallConstantRun(CallConstantForm form, StringView name, bool localSpace, bool determinism,
                      bool constant) noexcept {
    ScriptEnv env;
    ScriptDoc callee(env);
    CallConstantFunction(callee, form, name);
    ScriptLibrary scripts;
    scripts.Add(CallScriptId(1), callee);
    ScriptDoc doc(env);
    doc.scripts = &scripts;
    doc.localSpace = localSpace;
    doc.determinism = determinism;
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid call =
        form == CallConstantForm::ExposedParameter
            ? CallNode(doc, "Fn", CallScriptId(1), {{name, "bool"}}, {{"Value", "float"}})
            : CallNode(doc, "Fn", CallScriptId(1), {}, {{"Value", "float"}});
    if (form == CallConstantForm::ExposedParameter) {
        doc.SetValue(call, name, IntBytes({constant ? 0 : -1}));
    }

    const Guid set = doc.MapSet({{"Particles.Age", "float"}});
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(map, "Output", set, "Source");
    doc.Connect(call, "Value", set, "Particles.Age");
    doc.Connect(set, "Dest", output, "Source");
    const PlumeScriptAttribute attributes[] = {
        {doc.env.Intern("Particles.Age"), PlumeTypes::Float}};
    const PlumeCompiledScript compiled =
        doc.Compile(output, PlumeScriptRole::ParticleUpdate, attributes);
    Need(compiled.succeeded && compiled.messages.IsEmpty() && compiled.uniforms.IsEmpty(),
         "function constant was not folded");
    ScriptRun run(compiled, CallConstantRows);
    run.Execute();
    return run.OutFloat("Particles.Age", 0, 0);
}

// 노출 입력 name(type) → 출력 Value 함수를 입자 갱신에서 불러(호출 핀에 CallSharedStored를 저장)
// Particles.Probe에 쓴 스크립트다(attributes: Particles.Probe·Particles.Lifetime·
// Particles.LightExponent).
PlumeCompiledScript CallKnownNameCompile(StringView name, StringView type,
                                         const Array<uint8>& stored) noexcept {
    ScriptEnv env;
    ScriptDoc callee(env);
    const Guid value = ExposedInput(callee, name, type, true);
    const Guid out = FunctionOutput(callee, PlumeScriptRole::Function, {{"Value", type}});
    callee.Connect(value, "Output", out, "Value");
    ScriptLibrary scripts;
    scripts.Add(CallScriptId(1), callee);
    ScriptDoc doc(env);
    doc.scripts = &scripts;
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid call = CallNode(doc, "Fn", CallScriptId(1), {{name, type}}, {{"Value", type}});
    doc.SetValue(call, name, stored);
    const Guid set = doc.MapSet({{"Particles.Probe", type}});
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(map, "Output", set, "Source");
    doc.Connect(call, "Value", set, "Particles.Probe");
    doc.Connect(set, "Dest", output, "Source");
    const PlumeTypeId probeType = type == "position" ? PlumeTypes::Position
                                  : type == "bool"   ? PlumeTypes::Bool
                                                     : PlumeTypes::Float;
    const PlumeScriptAttribute attributes[] = {
        {env.Intern("Particles.Probe"), probeType},
        {env.Intern("Particles.Lifetime"), PlumeTypes::Float},
        {env.Intern("Particles.LightExponent"), PlumeTypes::Float}};
    return doc.Compile(output, PlumeScriptRole::ParticleUpdate, attributes);
}

// 입력 Value·출력 Value(같은 이름) 함수: 출력 = 입력.
void CallSharedFunction(ScriptDoc& callee) noexcept {
    const Guid value = ExposedInput(callee, "Value", "float", true);
    const Guid out = FunctionOutput(callee, PlumeScriptRole::Function, {{"Value", "float"}});
    callee.Connect(value, "Output", out, "Value");
}

} // namespace

TEST(PlumeCompiler_ScriptCallFunctionConstants) {
    // 외부 상수·노출 안 된 매개변수·노출 매개변수 꼴 모두 상수다(UE GetParameter). 이름은
    // 대소문자를 가리지 않는다(UE 철자 Emitter.Localspace).
    for (const CallConstantForm form :
         {CallConstantForm::SystemConstant, CallConstantForm::HiddenParameter,
          CallConstantForm::ExposedParameter}) {
        for (const bool value : {true, false}) {
            const float expected = value ? CallConstantTrue : CallConstantFalse;
            CHECK(CallConstantRun(form, "Emitter.LocalSpace", value, false, value) == expected);
            CHECK(CallConstantRun(form, "Emitter.Localspace", value, false, value) == expected);
            CHECK(CallConstantRun(form, "Emitter.Determinism", false, value, value) == expected);
        }
    }
}

TEST(PlumeCompiler_ScriptCallFunctionConstantTypeMismatch) {
    // 함수 안 int Emitter.LocalSpace 외부 상수는 엔진 표 타입(bool)과 달라 ConstantTypeMismatch다.
    ScriptEnv env;
    ScriptDoc callee(env);
    const Guid input = callee.Input("Emitter.LocalSpace", "int", PlumeInputUsage::SystemConstant);
    const Guid out = FunctionOutput(callee, PlumeScriptRole::Function, {{"Value", "int"}});
    callee.Connect(input, "Output", out, "Value");
    ScriptLibrary scripts;
    scripts.Add(CallScriptId(1), callee);
    ScriptDoc doc(env);
    doc.scripts = &scripts;
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid call = CallNode(doc, "Fn", CallScriptId(1), {}, {{"Value", "int"}});
    const Guid set = doc.MapSet({{"Particles.Flag", "int"}});
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(map, "Output", set, "Source");
    doc.Connect(call, "Value", set, "Particles.Flag");
    doc.Connect(set, "Dest", output, "Source");
    const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::ParticleUpdate);
    CHECK(
        OnlyMessage(compiled, PlumeCompileMessageCode::ConstantTypeMismatch, "Emitter.LocalSpace"));
}

TEST(PlumeCompiler_ScriptCallKnownNameParameter) {
    // 노출 매개변수라도 이름이 아는 변수(엔진 상수·흔한 입자 속성 — byte 비교)면 호출 핀 저장
    // 값을 쓰지 않는다(UE GetKnownConstant, PUD103). 그 뒤 읽기는 Rocks Input 규칙이다: 엔진
    // 상수(Engine.Owner.Position)는 외부 상수 uniform, 흔한 입자 속성(Particles.Lifetime)은 속성,
    // DataInstance.Alive는 남김 mask(참 — UE는 Emitter. uniform 기본값, 06.12.11절 차이)다.
    // 기본값 표에만 있는 이름(Particles.LightExponent)과 철자가 다른 이름
    // (engine.owner.position — Rocks 매개변수 이름은 대소문자를 구별, UE와 다름)은 아는 이름이
    // 아니라 호출 핀 값이다.
    constexpr float position[] = {1.5f, -2.0f, 4.25f};
    constexpr float lifetime = 0.75f;
    {
        const PlumeCompiledScript compiled = CallKnownNameCompile(
            "Engine.Owner.Position", "position", FloatBytes({CallSharedStored, 0.0f, 0.0f}));
        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        ScriptRun run(compiled, CallConstantRows);
        for (uint32 component = 0; component < CallKnownPositionComponents; ++component) {
            run.SetUniform("Engine.Owner.Position", component, FloatBits(position[component]));
        }

        run.Execute();
        for (uint32 component = 0; component < CallKnownPositionComponents; ++component) {
            CHECK(run.OutFloat("Particles.Probe", component, 0) == position[component]);
        }
    }

    {
        const PlumeCompiledScript compiled = CallKnownNameCompile(
            "engine.owner.position", "position", FloatBytes({CallSharedStored, 0.0f, 0.0f}));
        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        CHECK(compiled.uniforms.IsEmpty());
        CHECK(compiled.parameters.IsEmpty());
        ScriptRun run(compiled, CallConstantRows);
        run.Execute();
        CHECK(run.OutFloat("Particles.Probe", 0, 0) == CallSharedStored);
    }

    {
        const PlumeCompiledScript compiled =
            CallKnownNameCompile("Particles.Lifetime", "float", FloatBytes({CallSharedStored}));
        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        CHECK(compiled.uniforms.IsEmpty());
        CHECK(compiled.parameters.IsEmpty());
        ScriptRun run(compiled, CallConstantRows);
        for (usize row = 0; row < CallConstantRows; ++row) {
            run.SetFloat("Particles.Lifetime", 0, row, lifetime);
        }

        run.Execute();
        CHECK(run.OutFloat("Particles.Probe", 0, 0) == lifetime);
    }

    {
        const PlumeCompiledScript compiled =
            CallKnownNameCompile("DataInstance.Alive", "bool", IntBytes({0}));
        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        ScriptRun run(compiled, CallConstantRows);
        run.Execute();
        CHECK(run.OutInt("Particles.Probe", 0, 0) == -1);
    }

    {
        const PlumeCompiledScript compiled = CallKnownNameCompile(
            "Particles.LightExponent", "float", FloatBytes({CallSharedStored}));
        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        ScriptRun run(compiled, CallConstantRows);
        run.Execute();
        CHECK(run.OutFloat("Particles.Probe", 0, 0) == CallSharedStored);
    }
}

TEST(PlumeCompiler_ScriptCallSharedNameOutput) {
    ScriptEnv env;
    ScriptDoc callee(env);
    CallSharedFunction(callee);
    ScriptLibrary scripts;
    scripts.Add(CallScriptId(1), callee);
    const PlumeScriptAttribute attributes[] = {{env.Intern("Particles.Age"), PlumeTypes::Float}};

    // 출력 키는 helper가 정한 "Value#Out"이고 값은 피호출 출력 Value다.
    {
        ScriptDoc doc(env);
        doc.scripts = &scripts;
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        PlumeCallNodeProperties properties(doc.env.allocator);
        properties.name = doc.env.Intern("Fn");
        properties.script = CallScriptId(1);
        doc.env.Pins(properties.inputs, {{"Value", "float"}});
        doc.env.Pins(properties.outputs, {{"Value", "float"}});
        auto key =
            PlumeCallOutputPinKey(env.names, properties.inputs.View(), properties.outputs[0].name);
        REQUIRE(key);
        const Guid call = doc.Add(PlumeNodeKind::Call, properties);
        doc.SetValue(call, "Value", FloatBytes({CallSharedStored}));
        const Guid set = doc.MapSet({{"Particles.Age", "float"}});
        const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
        doc.Connect(map, "Output", set, "Source");
        doc.Connect(call, "Value#Out", set, "Particles.Age");
        doc.Connect(set, "Dest", output, "Source");
        CHECK(key.Value() == env.Intern("Value#Out"));
        const PlumeCompiledScript compiled =
            doc.Compile(output, PlumeScriptRole::ParticleUpdate, attributes);
        REQUIRE(compiled.succeeded);
        ScriptRun run(compiled, CallConstantRows);
        run.Execute();
        CHECK(run.OutFloat("Particles.Age", 0, 0) == CallSharedStored);
    }

    // 같은 이름 출력의 짝 실패: 타입이 다르면(int) subject는 목록 이름 Value, 피호출에 없는
    // 이름(Extra — 입력에도 있어 키 Extra#Out)이면 subject Extra다.
    for (const bool wrongType : {true, false}) {
        ScriptDoc doc(env);
        doc.scripts = &scripts;
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid call =
            wrongType
                ? CallNode(doc, "Fn", CallScriptId(1), {{"Value", "float"}}, {{"Value", "int"}})
                : CallNode(doc, "Fn", CallScriptId(1), {{"Value", "float"}, {"Extra", "float"}},
                           {{"Extra", "float"}});
        const Guid set = doc.MapSet({{"Particles.Age", "float"}});
        const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
        doc.Connect(map, "Output", set, "Source");
        doc.Connect(call, wrongType ? "Value#Out" : "Extra#Out", set, "Particles.Age");
        doc.Connect(set, "Dest", output, "Source");
        const PlumeCompiledScript compiled =
            doc.Compile(output, PlumeScriptRole::ParticleUpdate, attributes);
        CHECK(!compiled.succeeded);
        CHECK(CountMessages(compiled, PlumeCompileMessageCode::CallInterfaceMismatch) == 1);
        for (const PlumeCompileMessage& message : compiled.messages) {
            if (message.code == PlumeCompileMessageCode::CallInterfaceMismatch) {
                CHECK(message.subject.View() == (wrongType ? "Value" : "Extra"));
            }
        }
    }
}

} // namespace rocks::plume_compiler_test
