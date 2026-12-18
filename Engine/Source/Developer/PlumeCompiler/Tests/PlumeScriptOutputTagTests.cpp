#include <PlumeTestFixtures/PlumeScriptCallTestEnv.h>

#include <Base/InitializerList.h>
#include <PlumeCompiler/PlumeCompileTag.h>
#include <PlumeSchema/PlumeOutputTagNodeProperties.generated.h>
#include <TestSupport/Test.h>

// PU4f3a 시험이다(Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.20-UpdateForceModules.ko.md
// PUD118): Plume.OutputTag의 컴파일 태그(상수 byte·uniform 이름), 상수가 아닌 값의
// OutputTagNotConstant(노드 수준)와 조용한 경우, 같은 이름·타입 마지막 값, editorOnly 목록,
// 비활성 노드, 이미터 단계 이름 접두, 맵 통과(UE UNiagaraNodeOutputTag::Compile·WriteCompilerTag).
namespace rocks::plume_compiler_test {

namespace {

constexpr float TagSpeed = 2.5f;
constexpr float TagOffset[] = {1.0f, 2.0f, 3.0f};
constexpr int32 TagTrue = -1;
constexpr float TagScaleDefault = 4.0f;
constexpr float TagScaleBaked = 7.0f;
constexpr float TagFirst = 1.0f;
constexpr float TagSecond = 2.0f;
constexpr int32 TagInteger = 5;
constexpr float TagAge = 6.0f;
constexpr StringView TagEmitter = "Fountain";

struct TagOptions {
    bool editorOnly = false;
    bool emitMessageOnFailure = true;
    PlumeCompileSeverity failureSeverity = PlumeCompileSeverity::Display;
};

Guid TagNode(ScriptDoc& doc, std::initializer_list<ScriptPin> pins,
             TagOptions options = TagOptions()) noexcept {
    PlumeOutputTagNodeProperties properties(doc.env.allocator);
    properties.editorOnly = options.editorOnly;
    properties.emitMessageOnFailure = options.emitMessageOnFailure;
    properties.failureSeverity = options.failureSeverity;
    doc.env.Pins(properties.inputs, pins);
    return doc.Add(PlumeNodeKind::OutputTag, properties);
}

Guid TagMap(ScriptDoc& doc) noexcept {
    return doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
}

// map → tags… → output 사슬이다(tags 차례대로).
Guid TagChain(ScriptDoc& doc, Guid map, std::initializer_list<Guid> tags,
              PlumeScriptRole role = PlumeScriptRole::ParticleUpdate) noexcept {
    const Guid output = doc.Output(role);
    Guid previous = map;
    StringView previousPin = "Output";
    for (const Guid tag : tags) {
        doc.Connect(previous, previousPin, tag, "Source");
        previous = tag;
        previousPin = "Dest";
    }

    doc.Connect(previous, previousPin, output, "Source");
    return output;
}

PlumeCompiledScript TagCompile(ScriptDoc& doc, Guid output,
                               PlumeScriptRole role = PlumeScriptRole::ParticleUpdate,
                               Span<const PlumeStaticValue> statics = {}) noexcept {
    const PlumeScriptAttribute attributes[] = {
        {doc.env.Intern("Particles.Age"), PlumeTypes::Float}};
    return doc.Compile(output, role, attributes, statics);
}

const PlumeCompileTag* TagFind(const Array<PlumeCompileTag>& tags, StringView name,
                               PlumeTypeId type) noexcept {
    for (const PlumeCompileTag& tag : tags) {
        if (tag.name.View() == name && tag.type == type) {
            return &tag;
        }
    }

    return nullptr;
}

bool TagBytesAre(const Array<uint8>& actual, const Array<uint8>& expected) noexcept {
    if (actual.Size() != expected.Size()) {
        return false;
    }

    for (usize index = 0; index < actual.Size(); ++index) {
        if (actual[index] != expected[index]) {
            return false;
        }
    }

    return true;
}

// 상수 태그인가(이름·타입·byte, source 없음).
bool TagConstant(const Array<PlumeCompileTag>& tags, StringView name, PlumeTypeId type,
                 const Array<uint8>& bytes) noexcept {
    const PlumeCompileTag* tag = TagFind(tags, name, type);
    return tag != nullptr && tag->source.IsEmpty() && TagBytesAre(tag->value, bytes);
}

// uniform 이름 태그인가(값 byte 없음).
bool TagSource(const Array<PlumeCompileTag>& tags, StringView name, PlumeTypeId type,
               StringView source) noexcept {
    const PlumeCompileTag* tag = TagFind(tags, name, type);
    return tag != nullptr && tag->value.IsEmpty() && tag->source.View() == source;
}

} // namespace

TEST(PlumeCompiler_OutputTagConstants) {
    // 모든 성분이 상수면 그 byte다: 핀 저장 값(float·vec3·bool), 값 없는 핀(타입 0), static 값
    // (bool −1·0).
    ScriptEnv env;
    for (const int32 flag : {1, 0}) {
        ScriptDoc doc(env);
        const Guid tag = TagNode(doc, {{"Speed", "float"},
                                       {"Offset", "vec3"},
                                       {"Enabled", "bool"},
                                       {"Count", "int"},
                                       {"Infinite", "bool", true}});
        doc.SetValue(tag, "Speed", FloatBytes({TagSpeed}));
        doc.SetValue(tag, "Offset", FloatBytes({TagOffset[0], TagOffset[1], TagOffset[2]}));
        doc.SetValue(tag, "Enabled", IntBytes({TagTrue}));
        const Guid flagInput = doc.Input("Flag", "bool", PlumeInputUsage::Parameter, true);
        doc.Connect(flagInput, "Output", tag, "Infinite");
        const Guid output = TagChain(doc, TagMap(doc), {tag});
        const PlumeStaticValue statics[] = {{env.Intern("Flag"), flag}};
        const PlumeCompiledScript compiled =
            TagCompile(doc, output, PlumeScriptRole::ParticleUpdate, statics);
        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        CHECK(compiled.compileTags.Size() == 5);
        CHECK(compiled.compileTagsEditorOnly.IsEmpty());
        CHECK(
            TagConstant(compiled.compileTags, "Speed", PlumeTypes::Float, FloatBytes({TagSpeed})));
        CHECK(TagConstant(compiled.compileTags, "Offset", PlumeTypes::Vec3,
                          FloatBytes({TagOffset[0], TagOffset[1], TagOffset[2]})));
        CHECK(TagConstant(compiled.compileTags, "Enabled", PlumeTypes::Bool, IntBytes({TagTrue})));
        CHECK(TagConstant(compiled.compileTags, "Count", PlumeTypes::Int, IntBytes({0})));
        CHECK(TagConstant(compiled.compileTags, "Infinite", PlumeTypes::Bool,
                          IntBytes({flag != 0 ? TagTrue : 0})));
    }
}

TEST(PlumeCompiler_OutputTagUniforms) {
    // 즉시 상수 uniform(rapidIteration 참)과 외부 상수를 그대로 읽은 값은 그 이름이다. 굽는
    // 즉시 상수(거짓)는 상수 byte다.
    ScriptEnv env;
    const Array<uint8> scaleDefault = FloatBytes({TagScaleDefault});
    const Array<uint8> baked = FloatBytes({TagScaleBaked});
    const PlumeCompileConstant values[] = {{"Scale", PlumeTypes::Float, baked.View()}};
    for (const bool rapid : {true, false}) {
        ScriptDoc doc(env);
        doc.rapidIteration = rapid;
        if (!rapid) {
            doc.rapidIterationValues = values;
        }

        const Guid scale = doc.Input("Scale", "float", PlumeInputUsage::RapidIterationParameter,
                                     false, &scaleDefault);
        const Guid get = doc.MapGet({{"Engine.DeltaTime", "float"}});
        const Guid tag = TagNode(doc, {{"Scale", "float"}, {"Step", "float"}});
        doc.Connect(scale, "Output", tag, "Scale");
        doc.Connect(get, "Engine.DeltaTime", tag, "Step");
        const Guid map = TagMap(doc);
        doc.Connect(map, "Output", get, "Source");
        const Guid output = TagChain(doc, map, {tag});
        const PlumeCompiledScript compiled = TagCompile(doc, output);
        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        CHECK(compiled.compileTags.Size() == 2);
        CHECK(TagSource(compiled.compileTags, "Step", PlumeTypes::Float, "Engine.DeltaTime"));
        if (rapid) {
            CHECK(TagSource(compiled.compileTags, "Scale", PlumeTypes::Float, "Scale"));
        } else {
            CHECK(TagConstant(compiled.compileTags, "Scale", PlumeTypes::Float, baked));
        }
    }
}

TEST(PlumeCompiler_OutputTagModuleInputs) {
    // Particle State 꼴: 모듈 안 MapGet 모듈 입력이 태그로 간다. 즉시 상수 후보(float — rapid 참)는
    // 그 uniform 이름(Constants.<이미터>.<호출>.<입력>)이고, 거짓이면 굽은 byte다. 즉시 상수 타입이
    // 아닌 bool(UE IsRapidIterationType)은 핀 저장 값 byte다.
    ScriptEnv env;
    ScriptDoc callee(env);
    {
        const ModuleShell shell = MakeModuleShell(callee);
        const Guid get = callee.MapGet({{"Module.Rate", "float"}, {"Module.Let", "bool"}});
        callee.SetValue(get, "Module.Rate Default", FloatBytes({TagScaleDefault}));
        callee.SetValue(get, "Module.Let Default", IntBytes({TagTrue}));
        const Guid tag = TagNode(callee, {{"Rate", "float"}, {"Let", "bool"}});
        callee.Connect(shell.map, "Output", get, "Source");
        callee.Connect(shell.map, "Output", tag, "Source");
        callee.Connect(get, "Module.Rate", tag, "Rate");
        callee.Connect(get, "Module.Let", tag, "Let");
        callee.Connect(tag, "Dest", shell.output, "Source");
    }

    ScriptLibrary scripts;
    scripts.Add(CallScriptId(1), callee);
    for (const bool rapid : {true, false}) {
        ScriptDoc doc(env);
        doc.scripts = &scripts;
        doc.emitterName = TagEmitter;
        doc.rapidIteration = rapid;
        const Guid call = ModuleCall(doc, "State", CallScriptId(1));
        const Guid map = TagMap(doc);
        const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
        doc.Connect(map, "Output", call, "Source");
        doc.Connect(call, "Dest", output, "Source");
        const PlumeCompiledScript compiled = TagCompile(doc, output);
        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        CHECK(compiled.compileTags.Size() == 2);
        CHECK(TagConstant(compiled.compileTags, "Let", PlumeTypes::Bool, IntBytes({TagTrue})));
        if (rapid) {
            CHECK(TagSource(compiled.compileTags, "Rate", PlumeTypes::Float,
                            "Constants.Fountain.State.Rate"));
        } else {
            CHECK(TagConstant(compiled.compileTags, "Rate", PlumeTypes::Float,
                              FloatBytes({TagScaleDefault})));
        }
    }
}

TEST(PlumeCompiler_OutputTagNotConstant) {
    // 데이터셋 값은 태그가 없다. emitMessageOnFailure 참이면 노드 수준의 OutputTagNotConstant
    // (subject 핀 이름)이고, 거짓이면 조용하다(UE는 HLSL 식 태그 — 차이).
    ScriptEnv env;
    const PlumeCompileSeverity severities[] = {
        PlumeCompileSeverity::Log, PlumeCompileSeverity::Display, PlumeCompileSeverity::Warning,
        PlumeCompileSeverity::Error};
    for (const PlumeCompileSeverity severity : severities) {
        for (const bool emit : {true, false}) {
            ScriptDoc doc(env);
            const Guid get = doc.MapGet({{"Particles.Age", "float"}});
            const Guid tag = TagNode(doc, {{"Age", "float"}}, TagOptions{false, emit, severity});
            doc.Connect(get, "Particles.Age", tag, "Age");
            const Guid map = TagMap(doc);
            doc.Connect(map, "Output", get, "Source");
            const Guid output = TagChain(doc, map, {tag});
            const PlumeCompiledScript compiled = TagCompile(doc, output);
            CHECK(compiled.compileTags.IsEmpty());
            CHECK(compiled.compileTagsEditorOnly.IsEmpty());
            if (!emit) {
                CHECK(compiled.succeeded);
                CHECK(compiled.messages.IsEmpty());
                continue;
            }

            REQUIRE(compiled.messages.Size() == 1);
            const PlumeCompileMessage& message = compiled.messages[0];
            CHECK(message.code == PlumeCompileMessageCode::OutputTagNotConstant);
            CHECK(message.severity == severity);
            CHECK(message.subject.View() == "Age");
            CHECK(message.pin == env.Intern("Age"));
            CHECK(compiled.succeeded == (severity != PlumeCompileSeverity::Error));
        }
    }
}

TEST(PlumeCompiler_OutputTagLatestValue) {
    // 같은 이름·타입은 마지막 값이 이기고, 같은 이름 다른 타입은 따로다.
    ScriptEnv env;
    ScriptDoc doc(env);
    const Guid first = TagNode(doc, {{"Tag", "float"}});
    const Guid second = TagNode(doc, {{"Tag", "float"}});
    const Guid other = TagNode(doc, {{"Tag", "int"}});
    doc.SetValue(first, "Tag", FloatBytes({TagFirst}));
    doc.SetValue(second, "Tag", FloatBytes({TagSecond}));
    doc.SetValue(other, "Tag", IntBytes({TagInteger}));
    const PlumeCompiledScript compiled =
        TagCompile(doc, TagChain(doc, TagMap(doc), {first, second, other}));
    REQUIRE(compiled.succeeded);
    CHECK(compiled.compileTags.Size() == 2);
    CHECK(TagConstant(compiled.compileTags, "Tag", PlumeTypes::Float, FloatBytes({TagSecond})));
    CHECK(TagConstant(compiled.compileTags, "Tag", PlumeTypes::Int, IntBytes({TagInteger})));
}

TEST(PlumeCompiler_OutputTagEditorOnlyDisabledPass) {
    // editorOnly 노드는 따로 목록이다. 비활성 노드는 맵만 넘긴다(태그 없음). 맵은 태그 노드를
    // 지나 앞 쓰기가 그대로 커밋된다.
    ScriptEnv env;
    for (const bool disabled : {false, true}) {
        ScriptDoc doc(env);
        const Guid set = doc.MapSet({{"Particles.Age", "float"}});
        doc.SetValue(set, "Particles.Age", FloatBytes({TagAge}));
        const Guid editor = TagNode(doc, {{"Debug", "float"}}, TagOptions{true});
        const Guid plain = TagNode(doc, {{"Shown", "float"}});
        if (disabled) {
            doc.Disable(editor);
            doc.Disable(plain);
        }

        const Guid output = TagChain(doc, TagMap(doc), {set, editor, plain});
        const PlumeCompiledScript compiled = TagCompile(doc, output);
        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        CHECK(compiled.attributesWritten.Size() == 1);
        CHECK(compiled.compileTags.Size() == (disabled ? 0u : 1u));
        CHECK(compiled.compileTagsEditorOnly.Size() == (disabled ? 0u : 1u));
        if (!disabled) {
            CHECK(
                TagConstant(compiled.compileTags, "Shown", PlumeTypes::Float, FloatBytes({0.0f})));
            CHECK(TagConstant(compiled.compileTagsEditorOnly, "Debug", PlumeTypes::Float,
                              FloatBytes({0.0f})));
        }

        ScriptRun run(compiled, 1);
        run.Execute();
        CHECK(run.OutFloat("Particles.Age", 0, 0) == TagAge);
    }
}

TEST(PlumeCompiler_OutputTagEmitterPrefix) {
    // 이미터 단계는 "<이미터>.<핀>"이고, 시스템 단계(이미터 틀 밖)와 입자 단계는 핀 이름이다.
    ScriptEnv env;
    struct PrefixCase {
        PlumeScriptRole role;
        StringView emitter;
        StringView name;
    };

    const PrefixCase cases[] = {{PlumeScriptRole::EmitterUpdate, TagEmitter, "Fountain.Tag"},
                                {PlumeScriptRole::SystemUpdate, StringView(), "Tag"},
                                {PlumeScriptRole::ParticleUpdate, TagEmitter, "Tag"}};
    for (const PrefixCase& entry : cases) {
        ScriptDoc doc(env);
        doc.emitterName = entry.emitter;
        const Guid tag = TagNode(doc, {{"Tag", "float"}});
        doc.SetValue(tag, "Tag", FloatBytes({TagFirst}));
        const PlumeCompiledScript compiled =
            doc.Compile(TagChain(doc, TagMap(doc), {tag}, entry.role), entry.role);
        REQUIRE(compiled.succeeded);
        CHECK(compiled.compileTags.Size() == 1);
        CHECK(TagConstant(compiled.compileTags, entry.name, PlumeTypes::Float,
                          FloatBytes({TagFirst})));
    }
}

} // namespace rocks::plume_compiler_test
