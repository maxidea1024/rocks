#include "../Private/PlumeInterpolatedSpawnLink.h"

#include <PlumeTestFixtures/PlumeScriptCallTestEnv.h>
#include <PlumeTestFixtures/PlumeScriptPortTestEnv.h>

#include <Base/InitializerList.h>
#include <Core/Text/StringBuilder.h>
#include <Plume/PlumeCompileTagLookup.h>
#include <PlumeCompiler/PlumeCompileTag.h>
#include <PlumeSchema/PlumeOutputTagNodeProperties.generated.h>
#include <TestSupport/Test.h>

// PU8g2 컴파일 태그 생성 번역 시험이다(Docs/Design/Plume/09-DataPorts/
// 09.19-Pu8g2DebugDrawPort.ko.md 9.19.3·9.19.11절 "번역"): 시험 포트 Mark(flag
// CompileTagGenerator, specifier Identifier)를 부르는 단계·모듈(깊이 1·2)·이미터 단계 스크립트의
// CompilerTagKey와 입력마다 태그(상수·서술 기본값·uniform 근원·즉시 상수 근원·계산 값 없음), 핀
// 대소문자, 접두 없음·CompilerTagKey 직접 줌, 선언 열쇠, 계산 값 지우기(Plume.OutputTag 포함),
// 보간 생성 link 합치기.
namespace rocks::plume_tag_generator_test {

using namespace plume_compiler_test;

namespace {

using Code = PlumeCompileMessageCode;

constexpr StringView MarkFunction = "Mark";
constexpr StringView DrawIdentifier = "Draw";
constexpr StringView OtherIdentifier = "Other";
constexpr StringView StageKey = "Module.Draw";
constexpr StringView TagEmitter = "Fountain";
constexpr float CenterValue[] = {1.0f, 2.0f, 3.0f};
constexpr float RadiusDefault = 10.0f;
constexpr float RadiusStored = 5.0f;
constexpr float RateDefault = 4.0f;
constexpr int32 BoolFalse = 0;
// 보간 link 시험의 생성·갱신 태그 값이다.
constexpr float SpawnFirst = 1.0f;
constexpr float SpawnSecond = 2.0f;
constexpr float SpawnThird = 3.0f;
constexpr float UpdateFirst = 10.0f;
constexpr float UpdateFourth = 4.0f;
constexpr int32 LinkEmitterSlot = 0;

// map → Mark… → 출력 사슬의 단계 스크립트다. 포트는 단계 틀 포트 Input("Port")이다.
struct MarkDoc {
    explicit MarkDoc(PortScriptEnv& environment,
                     PlumeScriptRole stageRole = PlumeScriptRole::ParticleUpdate) noexcept
        : env(environment), doc(environment), role(stageRole) {
        map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        port = PortInput(doc, "Port");
        output = doc.Output(role);
        front = map;
    }

    // Mark 호출 하나를 사슬 끝에 잇는다(identifier가 비면 specifier를 두지 않는다).
    Guid Add(StringView identifier) noexcept {
        const Guid mark = identifier.IsEmpty() ? PortCall(doc, env.ports.port, MarkFunction)
                                               : PortCall(doc, env.ports.port, MarkFunction,
                                                          {{"Identifier", identifier}});
        return Chain(mark);
    }

    Guid Chain(Guid mark) noexcept {
        doc.Connect(port, "Output", mark, "Fixture");
        doc.Connect(front, frontPin, mark, "Source");
        front = mark;
        frontPin = "Dest";
        return mark;
    }

    // map에서 name(type)을 읽는 MapGet이다.
    Guid Read(StringView name, StringView type) noexcept {
        const Guid get = doc.MapGet({{name, type}});
        doc.Connect(map, "Output", get, "Source");
        return get;
    }

    PlumeCompiledScript Compile() noexcept {
        doc.Connect(front, frontPin, output, "Source");
        const PlumeScriptAttribute attributes[] = {
            {env.Intern("Particles.Age"), PlumeTypes::Float}};
        const bool particle =
            role == PlumeScriptRole::ParticleUpdate || role == PlumeScriptRole::ParticleSpawn;
        return doc.Compile(output, role,
                           particle ? Span<const PlumeScriptAttribute>(attributes)
                                    : Span<const PlumeScriptAttribute>());
    }

    PortScriptEnv& env;
    ScriptDoc doc;
    PlumeScriptRole role;
    Guid map;
    Guid port;
    Guid output;
    Guid front;
    StringView frontPin = "Output";
};

const PlumeCompileTag* FindTag(const Array<PlumeCompileTag>& tags, StringView name,
                               PlumeTypeId type) noexcept {
    for (const PlumeCompileTag& tag : tags) {
        if (tag.name.View() == name && tag.type == type) {
            return &tag;
        }
    }

    return nullptr;
}

bool SameBytes(const Array<uint8>& actual, const Array<uint8>& expected) noexcept {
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

bool ConstantTag(const Array<PlumeCompileTag>& tags, StringView name, PlumeTypeId type,
                 const Array<uint8>& bytes) noexcept {
    const PlumeCompileTag* tag = FindTag(tags, name, type);
    return tag != nullptr && tag->source.IsEmpty() && SameBytes(tag->value, bytes);
}

bool SourceTag(const Array<PlumeCompileTag>& tags, StringView name, PlumeTypeId type,
               StringView source) noexcept {
    const PlumeCompileTag* tag = FindTag(tags, name, type);
    return tag != nullptr && tag->value.IsEmpty() && tag->source.View() == source;
}

// 선언 하나의 specifier가 (Identifier, identifier), (CompilerTagKey, key) 차례인가.
bool KeyedExternal(PortScriptEnv& env, const PlumeCompiledExternal& external, StringView identifier,
                   StringView key) noexcept {
    return external.specifiers.Size() == 2 &&
           env.Text(external.specifiers[0].key) == "Identifier" &&
           env.Text(external.specifiers[0].value) == identifier &&
           env.Text(external.specifiers[1].key) == PlumeCompilerTagKeySpecifier &&
           env.Text(external.specifiers[1].value) == key;
}

// "<key>.<입력>" 이름이다(글 수명은 env).
StringView TagName(PortScriptEnv& env, StringView key, StringView input) noexcept {
    StringBuilder name(env.allocator);
    Need(name.TryAppend(key).IsOk() && name.TryAppendAscii('.').IsOk() &&
             name.TryAppend(input).IsOk(),
         "tag name failed");
    return env.Text(env.Intern(name.View()));
}

// Plume.OutputTag 노드(핀 pins, 메시지 없음)다.
Guid QuietTag(ScriptDoc& doc, std::initializer_list<ScriptPin> pins) noexcept {
    PlumeOutputTagNodeProperties properties(doc.env.allocator);
    properties.emitMessageOnFailure = false;
    doc.env.Pins(properties.inputs, pins);
    return doc.Add(PlumeNodeKind::OutputTag, properties);
}

// map → tags… → output 사슬이다.
void TagChain(ScriptDoc& doc, Guid map, std::initializer_list<Guid> tags, Guid output) noexcept {
    Guid previous = map;
    StringView previousPin = "Output";
    for (const Guid tag : tags) {
        doc.Connect(previous, previousPin, tag, "Source");
        previous = tag;
        previousPin = "Dest";
    }

    doc.Connect(previous, previousPin, output, "Source");
}

// 모듈 피호출 문서다: map → (inner 모듈 호출 또는 Mark) → 출력. 포트는 노출하지 않는 Input(스크립트
// 주인)이고 Radius는 모듈 입력 Module.Rate다.
struct MarkModule {
    MarkModule(PortScriptEnv& environment, AssetId inner = AssetId()) noexcept : doc(environment) {
        const ModuleShell shell = MakeModuleShell(doc);
        if (!inner.IsNull()) {
            const Guid call = ModuleCall(doc, "Inner", inner);
            doc.Connect(shell.map, "Output", call, "Source");
            doc.Connect(call, "Dest", shell.output, "Source");
            return;
        }

        const Guid port = PortInput(doc, "Port", "PlumeFixturePort", false);
        const Guid get = doc.MapGet({{"Module.Rate", "float"}});
        doc.SetValue(get, "Module.Rate Default", FloatBytes({RateDefault}));
        const Guid mark =
            PortCall(doc, environment.ports.port, MarkFunction, {{"Identifier", DrawIdentifier}});
        doc.Connect(port, "Output", mark, "Fixture");
        doc.Connect(shell.map, "Output", get, "Source");
        doc.Connect(get, "Module.Rate", mark, "Radius");
        doc.Connect(shell.map, "Output", mark, "Source");
        doc.Connect(mark, "Dest", shell.output, "Source");
    }

    ScriptDoc doc;
};

// 모듈 호출 하나를 부르는 입자 갱신 스크립트를 컴파일한다(이미터 이름 TagEmitter).
PlumeCompiledScript CompileModuleCaller(PortScriptEnv& env, const ScriptLibrary& scripts,
                                        AssetId module, bool rapid) noexcept {
    ScriptDoc doc(env);
    doc.scripts = &scripts;
    doc.emitterName = TagEmitter;
    doc.rapidIteration = rapid;
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid call = ModuleCall(doc, "State", module);
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(map, "Output", call, "Source");
    doc.Connect(call, "Dest", output, "Source");
    const PlumeScriptAttribute attributes[] = {{env.Intern("Particles.Age"), PlumeTypes::Float}};
    return doc.Compile(output, PlumeScriptRole::ParticleUpdate, attributes);
}

} // namespace

TEST(PlumeCompiler_TagGeneratorStage) {
    // 단계 틀(깊이 0) 호출: key는 Module.<Identifier>이고 선언 specifier 끝에 CompilerTagKey다.
    // 태그는 입력마다 "<key>.<서명 입력 이름>"이다: 핀 저장 값 → 상수, 연결 없음 → 서술 기본값
    // (Radius 10)·타입 편집기 기본값(bool 0), User 값 → 근원 이름.
    PortScriptEnv env;
    {
        MarkDoc stage(env);
        const Guid mark = stage.Add(DrawIdentifier);
        stage.doc.SetValue(mark, "Center",
                           FloatBytes({CenterValue[0], CenterValue[1], CenterValue[2]}));
        const PlumeCompiledScript compiled = stage.Compile();
        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        REQUIRE(compiled.externals.Size() == 1);
        CHECK(KeyedExternal(env, compiled.externals[0], DrawIdentifier, StageKey));
        CHECK(compiled.compileTags.Size() == 3);
        CHECK(compiled.compileTagsEditorOnly.IsEmpty());
        CHECK(ConstantTag(compiled.compileTags, TagName(env, StageKey, "Center"), PlumeTypes::Vec3,
                          FloatBytes({CenterValue[0], CenterValue[1], CenterValue[2]})));
        CHECK(ConstantTag(compiled.compileTags, TagName(env, StageKey, "Radius"), PlumeTypes::Float,
                          FloatBytes({RadiusDefault})));
        CHECK(ConstantTag(compiled.compileTags, TagName(env, StageKey, "Visible"), PlumeTypes::Bool,
                          IntBytes({BoolFalse})));
    }

    // User 연결은 근원 이름, 계산 값(데이터셋 읽기)은 태그 없음·메시지 없음이다.
    {
        MarkDoc stage(env);
        const Guid mark = stage.Add(DrawIdentifier);
        const Guid user = stage.Read("User.Radius", "float");
        stage.doc.Connect(user, "User.Radius", mark, "Radius");
        const PlumeCompiledScript compiled = stage.Compile();
        REQUIRE(compiled.succeeded);
        CHECK(SourceTag(compiled.compileTags, TagName(env, StageKey, "Radius"), PlumeTypes::Float,
                        "User.Radius"));
    }

    {
        MarkDoc stage(env);
        const Guid mark = stage.Add(DrawIdentifier);
        const Guid age = stage.Read("Particles.Age", "float");
        stage.doc.Connect(age, "Particles.Age", mark, "Radius");
        const PlumeCompiledScript compiled = stage.Compile();
        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        CHECK(compiled.compileTags.Size() == 2);
        CHECK(FindTag(compiled.compileTags, TagName(env, StageKey, "Radius"), PlumeTypes::Float) ==
              nullptr);
        CHECK(compiled.compileTagsErased.Size() == 1);
    }
}

TEST(PlumeCompiler_TagGeneratorPinCase) {
    // 노드 핀 key가 서명 이름과 대소문자만 달라도(center) 태그 이름은 서명 이름(Center)이다.
    PortScriptEnv env;
    MarkDoc stage(env);
    PlumeCallNodeProperties properties(env.allocator);
    properties.name = env.Intern(MarkFunction);
    properties.function = env.Intern(MarkFunction);
    properties.portType = env.Intern(PlumeTypeRegistry::Name(env.ports.port));
    PlumePortSpecifierValue identifier;
    identifier.key = env.Intern("Identifier");
    identifier.value = env.Intern(DrawIdentifier);
    REQUIRE(properties.specifiers.TryPushBack(identifier));
    env.Pins(properties.inputs, {{"Fixture", "PlumeFixturePort"},
                                 {"Source", "parameterMap"},
                                 {"center", "vec3"},
                                 {"radius", "float"},
                                 {"VISIBLE", "bool"}});
    env.Pins(properties.outputs, {{"Dest", "parameterMap"}});
    const Guid mark = stage.Chain(stage.doc.Add(PlumeNodeKind::Call, properties));
    stage.doc.SetValue(mark, "center",
                       FloatBytes({CenterValue[0], CenterValue[1], CenterValue[2]}));
    const PlumeCompiledScript compiled = stage.Compile();
    REQUIRE(compiled.succeeded);
    CHECK(compiled.compileTags.Size() == 3);
    CHECK(ConstantTag(compiled.compileTags, TagName(env, StageKey, "Center"), PlumeTypes::Vec3,
                      FloatBytes({CenterValue[0], CenterValue[1], CenterValue[2]})));
    CHECK(FindTag(compiled.compileTags, TagName(env, StageKey, "Radius"), PlumeTypes::Float) !=
          nullptr);
    CHECK(FindTag(compiled.compileTags, TagName(env, StageKey, "Visible"), PlumeTypes::Bool) !=
          nullptr);
    CHECK(FindTag(compiled.compileTags, TagName(env, StageKey, "center"), PlumeTypes::Vec3) ==
          nullptr);
}

TEST(PlumeCompiler_TagGeneratorModuleDepth) {
    // 모듈 안(깊이 1): key는 <모듈 호출 이름>.<Identifier>이고, 모듈 입력 Radius는 즉시 상수 근원
    // (Constants.<이미터>.<호출>.Rate — rapid 참) 또는 굽은 byte(거짓)다. 모듈 안 모듈 안(깊이 2):
    // key는 <Identifier> 그대로다.
    PortScriptEnv env;
    ScriptLibrary scripts;
    MarkModule leaf(env);
    MarkModule outer(env, CallScriptId(1));
    scripts.Add(CallScriptId(1), leaf.doc);
    scripts.Add(CallScriptId(2), outer.doc);
    for (const bool rapid : {true, false}) {
        const PlumeCompiledScript compiled =
            CompileModuleCaller(env, scripts, CallScriptId(1), rapid);
        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        REQUIRE(compiled.externals.Size() == 1);
        CHECK(KeyedExternal(env, compiled.externals[0], DrawIdentifier, "State.Draw"));
        CHECK(compiled.compileTags.Size() == 3);
        if (rapid) {
            CHECK(SourceTag(compiled.compileTags, "State.Draw.Radius", PlumeTypes::Float,
                            "Constants.Fountain.State.Rate"));
        } else {
            CHECK(ConstantTag(compiled.compileTags, "State.Draw.Radius", PlumeTypes::Float,
                              FloatBytes({RateDefault})));
        }
    }

    const PlumeCompiledScript nested = CompileModuleCaller(env, scripts, CallScriptId(2), false);
    REQUIRE(nested.succeeded);
    REQUIRE(nested.externals.Size() == 1);
    CHECK(KeyedExternal(env, nested.externals[0], DrawIdentifier, DrawIdentifier));
    CHECK(ConstantTag(nested.compileTags, "Draw.Radius", PlumeTypes::Float,
                      FloatBytes({RateDefault})));
    CHECK(FindTag(nested.compileTags, "Draw.Center", PlumeTypes::Vec3) != nullptr);
}

TEST(PlumeCompiler_TagGeneratorEmitterStage) {
    // 이미터 단계(시스템 스크립트 안 이미터 틀)는 key와 태그가 <이미터>.로 시작한다(PUD333).
    // 시스템 단계와 입자 단계는 이미터 접두가 없다.
    PortScriptEnv env;
    struct StageCase {
        PlumeScriptRole role;
        StringView emitter;
        StringView key;
    };

    const StageCase cases[] = {{PlumeScriptRole::EmitterUpdate, TagEmitter, "Fountain.Module.Draw"},
                               {PlumeScriptRole::SystemUpdate, StringView(), StageKey},
                               {PlumeScriptRole::ParticleUpdate, TagEmitter, StageKey}};
    for (const StageCase& entry : cases) {
        MarkDoc stage(env, entry.role);
        stage.doc.emitterName = entry.emitter;
        (void)stage.Add(DrawIdentifier);
        const PlumeCompiledScript compiled = stage.Compile();
        REQUIRE(compiled.succeeded);
        REQUIRE(compiled.externals.Size() == 1);
        CHECK(KeyedExternal(env, compiled.externals[0], DrawIdentifier, entry.key));
        CHECK(compiled.compileTags.Size() == 3);
        CHECK(ConstantTag(compiled.compileTags, TagName(env, entry.key, "Radius"),
                          PlumeTypes::Float, FloatBytes({RadiusDefault})));
    }
}

TEST(PlumeCompiler_TagGeneratorRejects) {
    // Identifier가 없거나 비면 PortCompileTagPrefixMissing(subject 함수 이름)이고, 노드가
    // CompilerTagKey를 직접 주면 서명에 없는 specifier(PortSpecifierInvalid)다. 둘 다 태그가 없다.
    PortScriptEnv env;
    for (const bool given : {false, true}) {
        MarkDoc stage(env);
        if (given) {
            (void)stage.Chain(
                PortCall(stage.doc, env.ports.port, MarkFunction, {{"Identifier", StringView()}}));
        } else {
            (void)stage.Add(StringView());
        }

        const PlumeCompiledScript compiled = stage.Compile();
        CHECK(!compiled.succeeded);
        CHECK(compiled.compileTags.IsEmpty());
        REQUIRE(compiled.messages.Size() == 1);
        CHECK(compiled.messages[0].code == Code::PortCompileTagPrefixMissing);
        CHECK(compiled.messages[0].subject.View() == MarkFunction);
    }

    MarkDoc stage(env);
    (void)stage.Chain(
        PortCall(stage.doc, env.ports.port, MarkFunction,
                 {{"Identifier", DrawIdentifier}, {PlumeCompilerTagKeySpecifier, StageKey}}));
    const PlumeCompiledScript compiled = stage.Compile();
    CHECK(!compiled.succeeded);
    CHECK(compiled.compileTags.IsEmpty());
    REQUIRE(!compiled.messages.IsEmpty());
    CHECK(compiled.messages[0].code == Code::PortSpecifierInvalid);
}

TEST(PlumeCompiler_TagGeneratorDeclarations) {
    // Identifier만 다른 두 호출은 선언이 둘이고(key가 다르다), 같은 Identifier 두 호출은 하나다.
    // 같은 key 두 호출의 같은 입력은 뒤 값이 이긴다.
    PortScriptEnv env;
    {
        MarkDoc stage(env);
        (void)stage.Add(DrawIdentifier);
        (void)stage.Add(OtherIdentifier);
        const PlumeCompiledScript compiled = stage.Compile();
        REQUIRE(compiled.succeeded);
        REQUIRE(compiled.externals.Size() == 2);
        CHECK(KeyedExternal(env, compiled.externals[0], DrawIdentifier, StageKey));
        CHECK(KeyedExternal(env, compiled.externals[1], OtherIdentifier, "Module.Other"));
        CHECK(compiled.compileTags.Size() == 6);
    }

    MarkDoc stage(env);
    (void)stage.Add(DrawIdentifier);
    const Guid second = stage.Add(DrawIdentifier);
    stage.doc.SetValue(second, "Radius", FloatBytes({RadiusStored}));
    const PlumeCompiledScript compiled = stage.Compile();
    REQUIRE(compiled.succeeded);
    REQUIRE(compiled.externals.Size() == 1);
    CHECK(compiled.compileTags.Size() == 3);
    CHECK(ConstantTag(compiled.compileTags, TagName(env, StageKey, "Radius"), PlumeTypes::Float,
                      FloatBytes({RadiusStored})));
}

TEST(PlumeCompiler_TagGeneratorComputedErases) {
    // 같은 이름·타입의 상수 태그 뒤에 계산 값이 오면 태그가 지워지고 지운 목록에 남는다(PUD338).
    // Plume.OutputTag도 같은 규칙이다(메시지 끔). 계산 값 뒤 상수는 다시 태그다.
    PortScriptEnv env;
    {
        MarkDoc stage(env);
        const Guid first = stage.Add(DrawIdentifier);
        stage.doc.SetValue(first, "Radius", FloatBytes({RadiusStored}));
        const Guid second = stage.Add(DrawIdentifier);
        const Guid age = stage.Read("Particles.Age", "float");
        stage.doc.Connect(age, "Particles.Age", second, "Radius");
        const PlumeCompiledScript compiled = stage.Compile();
        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        CHECK(compiled.compileTags.Size() == 2);
        CHECK(FindTag(compiled.compileTags, TagName(env, StageKey, "Radius"), PlumeTypes::Float) ==
              nullptr);
        REQUIRE(compiled.compileTagsErased.Size() == 1);
        CHECK(compiled.compileTagsErased[0].name.View() == TagName(env, StageKey, "Radius"));
        CHECK(compiled.compileTagsErased[0].value.IsEmpty());
    }

    ScriptDoc doc(env);
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid get = doc.MapGet({{"Particles.Age", "float"}});
    doc.Connect(map, "Output", get, "Source");
    const Guid constant = QuietTag(doc, {{"Tag", "float"}});
    doc.SetValue(constant, "Tag", FloatBytes({SpawnFirst}));
    const Guid computed = QuietTag(doc, {{"Tag", "float"}});
    doc.Connect(get, "Particles.Age", computed, "Tag");
    const Guid again = QuietTag(doc, {{"Kept", "float"}});
    doc.SetValue(again, "Kept", FloatBytes({SpawnSecond}));
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    TagChain(doc, map, {constant, computed, again}, output);
    const PlumeScriptAttribute attributes[] = {{env.Intern("Particles.Age"), PlumeTypes::Float}};
    const PlumeCompiledScript compiled =
        doc.Compile(output, PlumeScriptRole::ParticleUpdate, attributes);
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    REQUIRE(compiled.compileTags.Size() == 1);
    CHECK(ConstantTag(compiled.compileTags, "Kept", PlumeTypes::Float, FloatBytes({SpawnSecond})));
    CHECK(compiled.compileTagsErased.Size() == 1);
}

TEST(PlumeCompiler_TagGeneratorInterpolatedLink) {
    // 보간 생성 link: 생성 쪽 태그(갱신 쪽이 지운 이름·타입 뺌) 뒤에 갱신 쪽 태그를 덮어 넣는다.
    // 생성 A=1·B=2·C=3, 갱신 A=10·B 계산 값(지움)·D=4 → A=10·C=3·D=4(차례 A·C·D).
    using plume_compiler_detail::PlumeLinkInterpolatedSpawn;
    PortScriptEnv env;
    ScriptDoc doc(env);
    doc.optimize = false;
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid spawn = doc.Output(PlumeScriptRole::ParticleSpawn);
    const Guid update = doc.Output(PlumeScriptRole::ParticleUpdate);
    const Guid a = QuietTag(doc, {{"A", "float"}});
    const Guid b = QuietTag(doc, {{"B", "float"}});
    const Guid c = QuietTag(doc, {{"C", "float"}});
    doc.SetValue(a, "A", FloatBytes({SpawnFirst}));
    doc.SetValue(b, "B", FloatBytes({SpawnSecond}));
    doc.SetValue(c, "C", FloatBytes({SpawnThird}));
    TagChain(doc, map, {a, b, c}, spawn);
    const Guid get = doc.MapGet({{"Particles.Age", "float"}});
    doc.Connect(map, "Output", get, "Source");
    const Guid updateA = QuietTag(doc, {{"A", "float"}});
    const Guid updateB = QuietTag(doc, {{"B", "float"}});
    const Guid updateD = QuietTag(doc, {{"D", "float"}});
    doc.SetValue(updateA, "A", FloatBytes({UpdateFirst}));
    doc.Connect(get, "Particles.Age", updateB, "B");
    doc.SetValue(updateD, "D", FloatBytes({UpdateFourth}));
    TagChain(doc, map, {updateA, updateB, updateD}, update);
    const PlumeScriptAttribute attributes[] = {{env.Intern("Particles.Age"), PlumeTypes::Float}};
    auto compileSide = [&](Guid output, PlumeSpawnLink link, PlumeScriptRole role) noexcept {
        doc.spawnLink = link;
        PlumeCompiledScript compiled = doc.Compile(output, role, attributes);
        for (usize index = compiled.uniformSources.Size(); index < compiled.uniforms.Size();
             ++index) {
            const PlumeUniformSource unbound{PlumeUniformSourceKind::Unbound, -1, -1, false};
            Need(compiled.uniformSources.TryPushBack(unbound).IsOk(), "tag link source failed");
        }

        return compiled;
    };
    PlumeCompiledScript spawnSide =
        compileSide(spawn, PlumeSpawnLink::Spawn, PlumeScriptRole::ParticleSpawn);
    const PlumeCompiledScript updateSide =
        compileSide(update, PlumeSpawnLink::Update, PlumeScriptRole::ParticleUpdate);
    REQUIRE(spawnSide.succeeded);
    REQUIRE(updateSide.succeeded);
    REQUIRE(updateSide.compileTagsErased.Size() == 1);
    REQUIRE(PlumeLinkInterpolatedSpawn(spawnSide, updateSide,
                                       PlumeInterpolatedSpawnMode::Interpolation, LinkEmitterSlot,
                                       false, env.names));
    REQUIRE(spawnSide.compileTags.Size() == 3);
    CHECK(spawnSide.compileTags[0].name.View() == "A");
    CHECK(spawnSide.compileTags[1].name.View() == "C");
    CHECK(spawnSide.compileTags[2].name.View() == "D");
    CHECK(ConstantTag(spawnSide.compileTags, "A", PlumeTypes::Float, FloatBytes({UpdateFirst})));
    CHECK(ConstantTag(spawnSide.compileTags, "C", PlumeTypes::Float, FloatBytes({SpawnThird})));
    CHECK(ConstantTag(spawnSide.compileTags, "D", PlumeTypes::Float, FloatBytes({UpdateFourth})));
    CHECK(FindTag(spawnSide.compileTags, "B", PlumeTypes::Float) == nullptr);
}

} // namespace rocks::plume_tag_generator_test
