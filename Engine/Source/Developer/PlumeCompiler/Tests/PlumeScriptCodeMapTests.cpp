#include "PlumeScriptCallTestEnv.h"
#include "PlumeScriptOpTestEnv.h"

#include <Base/InitializerList.h>
#include <PlumeSchema/PlumeCustomCodeNodeProperties.generated.h>

#include <stdio.h>

// Plume 코드 노드 맵 읽기 시험이다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.9-OptimizeAndCode.ko.md PU4d4c1, 06.12.10절 PU4d4 목록): 이름공간 낱말·M. 꼴, 가장 긴
// 앞부분 이름과 차례 swizzle·index, 타입 근원(속성·수식·사슬 쓰기·모은 표·남김 mask·엔진 상수),
// 낮추는 차례·모드와 무관한 값(Input 노드·즉시 상수·저장 기본값·static), 모으기 반복, 식 꼴, 생성
// 단계, 음성(모르는 타입·앞부분 이름·swizzle 범위·맵 핀 없는 노드), 메시지 자리. PU4d4c2 맵 쓰기:
// 속성·그래프가 타입을 알려 준 이름·swizzle·index·복합 대입·증감·맵 출력 사슬(통과·출력 핀만),
// 음성(출력 핀 없음·모르는 이름·오타·외부 상수·엔진 관리·static·중복 성분), 모듈 안 Module. 별칭
// 읽기·쓰기.
namespace rocks::plume_compiler_test {

namespace {

constexpr usize CodeMapRows = 2;
constexpr float CodeMapAge = 1.5f;
constexpr uint32 CodeMapVelocityComponents = 3;
constexpr float CodeMapVelocity[CodeMapVelocityComponents] = {1.0f, 2.0f, 3.0f};
constexpr float CodeMapDeltaTime = 0.25f;
constexpr StringView CodeMapEmitter = "Fountain";
constexpr StringView CodeMapRapidName = "Constants.Fountain.Module.X";
constexpr StringView CodeMapStaticName = "Constants.Fountain.Module.Mode";
constexpr float CodeMapStoredDefault = 2.0f;
constexpr float CodeMapUniformValue = 5.0f;
constexpr float CodeMapLocalDefault = 4.0f;
constexpr int32 CodeMapStaticDefault = 3;
constexpr int32 CodeMapStaticValue = 7;
constexpr float CodeMapSeed = 1.5f;
constexpr float CodeMapNewIn = 4.0f;
constexpr float CodeMapModuleAccel = 3.0f;
constexpr float CodeMapLinkedValue = 6.0f;

// 코드 노드다(값 입력 없음, 맵 입력 핀 mapPin — 비면 맵 핀 없음, 출력 Out — outMapPin이 있으면 그
// 맵 출력이 먼저).
Guid CodeMapNode(ScriptEnv& env, ScriptDoc& doc, StringView code, StringView type,
                 StringView mapPin, bool expression = false, StringView outMapPin = {}) noexcept {
    PlumeCustomCodeNodeProperties properties(env.allocator);
    Need(properties.code.TryAssign(code).IsOk(), "code text failed");
    properties.expression = expression;
    if (mapPin.IsEmpty()) {
        env.Pins(properties.inputs, {});
    } else {
        env.Pins(properties.inputs, {{mapPin, "parameterMap"}});
    }

    if (outMapPin.IsEmpty()) {
        env.Pins(properties.outputs, {{"Out", type}});
    } else {
        env.Pins(properties.outputs, {{outMapPin, "parameterMap"}, {"Out", type}});
    }
    return doc.Add(PlumeNodeKind::CustomCode, properties);
}

// map → 코드 노드 → set(Particles.Out ← Out, Source ← map) → 갱신 출력이다.
PlumeCompiledScript CodeMapCompile(ScriptEnv& env, StringView code, StringView type,
                                   StringView mapPin = "Map", bool expression = false) noexcept {
    ScriptDoc doc(env);
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid node = CodeMapNode(env, doc, code, type, mapPin, expression);
    if (!mapPin.IsEmpty()) {
        doc.Connect(map, "Output", node, mapPin);
    }

    const Guid set = doc.MapSet({{"Particles.Out", type}});
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(map, "Output", set, "Source");
    doc.Connect(node, "Out", set, "Particles.Out");
    doc.Connect(set, "Dest", output, "Source");
    const PlumeScriptAttribute attributes[] = {
        {env.Intern("Particles.Age"), PlumeTypes::Float},
        {env.Intern("Particles.Velocity"), PlumeTypes::Vec3},
    };
    return doc.Compile(output, PlumeScriptRole::ParticleUpdate, attributes);
}

void CodeMapPrint(StringView code, const PlumeCompiledScript& compiled) noexcept {
    fprintf(stderr, "code: %.*s\n", static_cast<int>(code.ByteCount()), code.Data());
    for (const PlumeCompileMessage& message : compiled.messages) {
        fprintf(stderr, "  message %u \"%.*s\" @%u:%u\n", static_cast<uint32>(message.code),
                static_cast<int>(message.subject.View().ByteCount()), message.subject.View().Data(),
                message.line, message.column);
    }
}

// Age·Velocity를 채워 실행하고 Particles.Out 성분 component의 float이다.
float CodeMapRun(const PlumeCompiledScript& compiled, uint32 component = 0,
                 float deltaTime = 0.0f) noexcept {
    ScriptRun run(compiled, CodeMapRows);
    run.SetFloat("Particles.Age", 0, 0, CodeMapAge);
    for (uint32 index = 0; index < CodeMapVelocityComponents; ++index) {
        run.SetFloat("Particles.Velocity", index, 0, CodeMapVelocity[index]);
    }

    for (const PlumeCompiledUniform& uniform : compiled.uniforms) {
        if (uniform.name.View() == "Engine.DeltaTime") {
            run.SetUniform("Engine.DeltaTime", 0, FloatBits(deltaTime));
        }
    }

    run.Execute();
    const PlumeDataSetVariable variable = run.Variable("Particles.Out");
    return platform::BitCast<float>(run.data.floatOut[variable.floatStart + component][0]);
}

// 메시지 없이 컴파일되고 Particles.Out 성분들이 expected인가(아니면 메시지·값을 찍는다).
bool CodeMapValue(StringView code, StringView type, std::initializer_list<float> expected,
                  StringView mapPin = "Map", bool expression = false) noexcept {
    ScriptEnv env;
    const PlumeCompiledScript compiled = CodeMapCompile(env, code, type, mapPin, expression);
    if (!compiled.succeeded || !compiled.messages.IsEmpty()) {
        CodeMapPrint(code, compiled);
        return false;
    }

    uint32 component = 0;
    bool same = true;
    for (const float value : expected) {
        const float actual = CodeMapRun(compiled, component++, CodeMapDeltaTime);
        if (actual != value) {
            fprintf(stderr, "code %.*s component %u: %g != %g\n",
                    static_cast<int>(code.ByteCount()), code.Data(), component - 1,
                    static_cast<double>(actual), static_cast<double>(value));
            same = false;
        }
    }

    return same;
}

// 메시지가 정확히 하나이고 그 code·subject·위치인가.
bool CodeMapErrorIs(StringView code, PlumeCompileMessageCode expected, StringView subject,
                    uint32 line, uint32 column, StringView mapPin = "Map") noexcept {
    ScriptEnv env;
    const PlumeCompiledScript compiled = CodeMapCompile(env, code, "float", mapPin);
    const bool same = !compiled.succeeded && compiled.messages.Size() == 1 &&
                      compiled.messages[0].code == expected &&
                      compiled.messages[0].subject.View() == subject &&
                      compiled.messages[0].line == line && compiled.messages[0].column == column;
    if (!same) {
        CodeMapPrint(code, compiled);
    }

    return same;
}

// 메시지 없이 컴파일되었는가(아니면 메시지를 찍는다).
bool CodeMapClean(StringView code, const PlumeCompiledScript& compiled) noexcept {
    if (compiled.succeeded && compiled.messages.IsEmpty()) {
        return true;
    }

    CodeMapPrint(code, compiled);
    return false;
}

// node의 메시지 가운데 code·subject·위치가 같은 것이 있는가.
bool CodeMapHasMessage(const PlumeCompiledScript& compiled, Guid node, PlumeCompileMessageCode code,
                       StringView subject, uint32 line, uint32 column) noexcept {
    for (const PlumeCompileMessage& message : compiled.messages) {
        if (message.node == node && message.code == code && message.subject.View() == subject &&
            message.line == line && message.column == column) {
            return true;
        }
    }

    CodeMapPrint(subject, compiled);
    return false;
}

const PlumeCompiledUniform* CodeMapUniform(const PlumeCompiledScript& compiled,
                                           StringView name) noexcept {
    for (const PlumeCompiledUniform& uniform : compiled.uniforms) {
        if (uniform.name.View() == name) {
            return &uniform;
        }
    }

    return nullptr;
}

bool CodeMapSameBytes(const Array<uint8>& left, const Array<uint8>& right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

// 차례 시험 문서다: 코드 노드(code, 맵 입력 map)를 Particles.Out에, other 노드의 otherPin을
// Particles.Other(otherType)에 쓴다. codeFirst면 set 핀 차례가 Out 먼저다(코드 노드가 먼저
// 낮춰진다). 출력 노드 id이고 codeNode는 코드 노드 id다.
Guid CodeMapOrderOutput(ScriptEnv& env, ScriptDoc& doc, Guid map, StringView code, Guid other,
                        StringView otherPin, StringView otherType, bool codeFirst, Guid& codeNode,
                        PlumeScriptRole role = PlumeScriptRole::ParticleUpdate) noexcept {
    codeNode = CodeMapNode(env, doc, code, "float", "Map");
    doc.Connect(map, "Output", codeNode, "Map");
    const Guid set = codeFirst
                         ? doc.MapSet({{"Particles.Out", "float"}, {"Particles.Other", otherType}})
                         : doc.MapSet({{"Particles.Other", otherType}, {"Particles.Out", "float"}});
    const Guid output = doc.Output(role);
    doc.Connect(map, "Output", set, "Source");
    doc.Connect(codeNode, "Out", set, "Particles.Out");
    doc.Connect(other, otherPin, set, "Particles.Other");
    doc.Connect(set, "Dest", output, "Source");
    return output;
}

// Age·Velocity 요청 속성으로 컴파일한다.
PlumeCompiledScript
CodeMapCompileDoc(ScriptDoc& doc, Guid output, Span<const PlumeStaticValue> statics = {},
                  PlumeScriptRole role = PlumeScriptRole::ParticleUpdate) noexcept {
    const PlumeScriptAttribute attributes[] = {
        {doc.env.Intern("Particles.Age"), PlumeTypes::Float},
        {doc.env.Intern("Particles.Velocity"), PlumeTypes::Vec3},
    };
    return doc.Compile(output, role, attributes, statics);
}

// 쓰기 문서다: map → 코드 노드(Map 입력, MapOut 출력) → set(Source ← MapOut, Particles.Out ← Out)
// → 갱신 출력. 코드 노드 id는 codeNode다.
Guid CodeMapWriteOutput(ScriptEnv& env, ScriptDoc& doc, Guid map, StringView code,
                        Guid& codeNode) noexcept {
    codeNode = CodeMapNode(env, doc, code, "float", "Map", false, "MapOut");
    doc.Connect(map, "Output", codeNode, "Map");
    const Guid set = doc.MapSet({{"Particles.Out", "float"}});
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(codeNode, "MapOut", set, "Source");
    doc.Connect(codeNode, "Out", set, "Particles.Out");
    doc.Connect(set, "Dest", output, "Source");
    return output;
}

PlumeCompiledScript CodeMapWriteCompile(ScriptEnv& env, StringView code) noexcept {
    ScriptDoc doc(env);
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    Guid node;
    return CodeMapCompileDoc(doc, CodeMapWriteOutput(env, doc, map, code, node));
}

// 쓰기 문서가 메시지 없이 컴파일되고 Particles.Out과 attribute 성분 component가 그 값인가.
bool CodeMapWriteValue(StringView code, float out, StringView attribute, uint32 component,
                       float expected) noexcept {
    ScriptEnv env;
    const PlumeCompiledScript compiled = CodeMapWriteCompile(env, code);
    if (!CodeMapClean(code, compiled)) {
        return false;
    }

    ScriptRun run(compiled, CodeMapRows);
    run.SetFloat("Particles.Age", 0, 0, CodeMapAge);
    for (uint32 index = 0; index < CodeMapVelocityComponents; ++index) {
        run.SetFloat("Particles.Velocity", index, 0, CodeMapVelocity[index]);
    }

    run.Execute();
    const float actualOut = run.OutFloat("Particles.Out", 0, 0);
    const float actual = run.OutFloat(attribute, component, 0);
    if (actualOut != out || actual != expected) {
        fprintf(stderr, "code %.*s: Out %g != %g or %.*s[%u] %g != %g\n",
                static_cast<int>(code.ByteCount()), code.Data(), static_cast<double>(actualOut),
                static_cast<double>(out), static_cast<int>(attribute.ByteCount()), attribute.Data(),
                component, static_cast<double>(actual), static_cast<double>(expected));
        return false;
    }

    return true;
}

// 쓰기 문서의 메시지가 정확히 하나이고 그 code·subject·위치인가.
bool CodeMapWriteErrorIs(StringView code, PlumeCompileMessageCode expected, StringView subject,
                         uint32 line, uint32 column) noexcept {
    ScriptEnv env;
    const PlumeCompiledScript compiled = CodeMapWriteCompile(env, code);
    const bool same = !compiled.succeeded && compiled.messages.Size() == 1 &&
                      compiled.messages[0].code == expected &&
                      compiled.messages[0].subject.View() == subject &&
                      compiled.messages[0].line == line && compiled.messages[0].column == column;
    if (!same) {
        CodeMapPrint(code, compiled);
    }

    return same;
}

// 뒤 MapGet이 타입을 알려 주는 쓰기 문서다: map → 코드 노드(Map 입력, MapOut 출력) →
// MapGet(name: type) → set(Particles.Out ← Out, Particles.Other ← name) → 갱신 출력.
PlumeCompiledScript CodeMapWriteKnownCompile(ScriptEnv& env, StringView code, StringView name,
                                             StringView type) noexcept {
    ScriptDoc doc(env);
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid node = CodeMapNode(env, doc, code, "float", "Map", false, "MapOut");
    doc.Connect(map, "Output", node, "Map");
    const Guid get = doc.MapGet({{name, type}});
    doc.Connect(node, "MapOut", get, "Source");
    const Guid set = doc.MapSet({{"Particles.Out", "float"}, {"Particles.Other", type}});
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(node, "MapOut", set, "Source");
    doc.Connect(node, "Out", set, "Particles.Out");
    doc.Connect(get, name, set, "Particles.Other");
    doc.Connect(set, "Dest", output, "Source");
    return CodeMapCompileDoc(doc, output);
}

// 뒤 MapGet 문서가 메시지 없이 컴파일되고 Particles.Out이 out, Particles.Other 성분들이 other인가
// (other가 비면 Particles.Other는 보지 않는다).
bool CodeMapWriteKnownValue(StringView code, StringView name, StringView type, float out,
                            std::initializer_list<float> other = {}) noexcept {
    ScriptEnv env;
    const PlumeCompiledScript compiled = CodeMapWriteKnownCompile(env, code, name, type);
    if (!CodeMapClean(code, compiled)) {
        return false;
    }

    ScriptRun run(compiled, CodeMapRows);
    run.SetFloat("Particles.Age", 0, 0, CodeMapAge);
    for (uint32 index = 0; index < CodeMapVelocityComponents; ++index) {
        run.SetFloat("Particles.Velocity", index, 0, CodeMapVelocity[index]);
    }

    run.Execute();
    bool same = run.OutFloat("Particles.Out", 0, 0) == out;
    uint32 component = 0;
    for (const float value : other) {
        same = same && run.OutFloat("Particles.Other", component++, 0) == value;
    }

    if (!same) {
        fprintf(stderr, "code %.*s: Out %g != %g or Other differs\n",
                static_cast<int>(code.ByteCount()), code.Data(),
                static_cast<double>(run.OutFloat("Particles.Out", 0, 0)), static_cast<double>(out));
    }

    return same;
}

} // namespace

TEST(PlumeCompiler_CodeMapReads) {
    // 이름공간 낱말·M. 꼴은 맵 이름이다(속성 layout 타입).
    CHECK(CodeMapValue("Out = Particles.Age * 2;", "float", {CodeMapAge * 2.0f}));
    CHECK(CodeMapValue("Out = M.Particles.Age;", "float", {CodeMapAge}, "M"));
    // 끝 마디 swizzle·index는 앞부분 맵 이름 값에 건다.
    CHECK(CodeMapValue("Out = Particles.Velocity.y;", "float", {CodeMapVelocity[1]}));
    CHECK(CodeMapValue("Out = Particles.Velocity.zx;", "vec2",
                       {CodeMapVelocity[2], CodeMapVelocity[0]}));
    CHECK(CodeMapValue("Out = Particles.Velocity[2];", "float", {CodeMapVelocity[2]}));
    CHECK(CodeMapValue("Out = M.Particles.Velocity.x;", "float", {CodeMapVelocity[0]}, "M"));
    // 수식 이름은 원본 타입이다(갱신 Previous는 입력 값).
    CHECK(CodeMapValue("Out = Particles.Previous.Age;", "float", {CodeMapAge}));
    // 엔진 상수 표.
    CHECK(CodeMapValue("Out = Engine.DeltaTime;", "float", {CodeMapDeltaTime}));
    // 식 꼴(첫 입력이 맵).
    CHECK(CodeMapValue("Particles.Age + 1", "float", {CodeMapAge + 1.0f}, "Map", true));
    // 지역 변수가 뿌리면 swizzle 사슬이다.
    CHECK(CodeMapValue("float3 Particles = 4; Out = Particles.y;", "float", {4.0f}));
}

TEST(PlumeCompiler_CodeMapReadsChainAndGathered) {
    // 앞 MapSet이 쓴 Local.Foo는 사슬 쓰기 타입이다.
    {
        ScriptEnv env;
        ScriptDoc doc(env);
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid seed = doc.Input("User.Seed", "float", PlumeInputUsage::Parameter);
        const Guid first = doc.MapSet({{"Local.Foo", "float"}});
        doc.Connect(map, "Output", first, "Source");
        doc.Connect(seed, "Output", first, "Local.Foo");
        const Guid node = CodeMapNode(env, doc, "Out = Local.Foo + 1;", "float", "Map");
        doc.Connect(first, "Dest", node, "Map");
        const Guid set = doc.MapSet({{"Particles.Out", "float"}});
        const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
        doc.Connect(first, "Dest", set, "Source");
        doc.Connect(node, "Out", set, "Particles.Out");
        doc.Connect(set, "Dest", output, "Source");
        const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::ParticleUpdate);
        CHECK(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        ScriptRun run(compiled, CodeMapRows);
        run.SetUniform("User.Seed", 0, FloatBits(2.0f));
        run.Execute();
        CHECK(run.OutFloat("Particles.Out", 0, 0) == 3.0f);
    }

    // 다른 MapGet이 읽은 User.Speed는 모은 읽기 타입이다 — set 핀 차례(낮추는 차례)를 바꿔도
    // 같다.
    for (const bool codeFirst : {true, false}) {
        ScriptEnv env;
        ScriptDoc doc(env);
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid get = doc.MapGet({{"User.Speed", "float"}});
        doc.Connect(map, "Output", get, "Source");
        const Guid node = CodeMapNode(env, doc, "Out = User.Speed * 2;", "float", "Map");
        doc.Connect(map, "Output", node, "Map");
        const Guid set =
            codeFirst ? doc.MapSet({{"Particles.Out", "float"}, {"Particles.Other", "float"}})
                      : doc.MapSet({{"Particles.Other", "float"}, {"Particles.Out", "float"}});
        const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
        doc.Connect(map, "Output", set, "Source");
        doc.Connect(node, "Out", set, "Particles.Out");
        doc.Connect(get, "User.Speed", set, "Particles.Other");
        doc.Connect(set, "Dest", output, "Source");
        const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::ParticleUpdate);
        if (!compiled.succeeded || !compiled.messages.IsEmpty()) {
            CodeMapPrint("Out = User.Speed * 2;", compiled);
        }

        CHECK(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        ScriptRun run(compiled, CodeMapRows);
        run.SetUniform("User.Speed", 0, FloatBits(1.5f));
        run.Execute();
        CHECK(run.OutFloat("Particles.Out", 0, 0) == 3.0f);
        CHECK(run.OutFloat("Particles.Other", 0, 0) == 1.5f);
    }
}

TEST(PlumeCompiler_CodeMapReadErrors) {
    using Code = PlumeCompileMessageCode;
    // 타입 근원이 없는 이름·앞부분 이름.
    CHECK(CodeMapErrorIs("Out = Local.Nope;", Code::CodeUnknownParameterType, "Local.Nope", 1, 7));
    CHECK(
        CodeMapErrorIs("Out = Local.Nope.x;", Code::CodeUnknownParameterType, "Local.Nope", 1, 7));
    CHECK(CodeMapErrorIs("Out = M.Local.Nope;", Code::CodeUnknownParameterType, "Local.Nope", 1, 7,
                         "M"));
    // swizzle 꼴이 아닌 끝 마디는 경로 전체가 이름이다.
    CHECK(CodeMapErrorIs("Out = Particles.Age.foo;", Code::CodeUnknownParameterType,
                         "Particles.Age.foo", 1, 7));
    // 앞부분 이름의 성분 범위 밖 swizzle은 CodeTypeMismatch(끝 마디 자리)다.
    CHECK(CodeMapErrorIs("Out = Particles.Age.y;", Code::CodeTypeMismatch, "y", 1, 21));
    // 맵 핀이 없는 노드의 점 이름은 지역 이름 찾기다.
    CHECK(CodeMapErrorIs("Out = Particles.Age;", Code::CodeUnknownName, "Particles", 1, 7, ""));
    // swizzle 꼴이 아닌 마디에서 떼기를 멈추고, 앞부분 이름은 두 마디 이상이다.
    CHECK(CodeMapErrorIs("Out = Particles.Velocity.foo.x;", Code::CodeUnknownParameterType,
                         "Particles.Velocity.foo", 1, 7));
    CHECK(CodeMapErrorIs("Out = Local.x.y;", Code::CodeUnknownParameterType, "Local.x", 1, 7));
    // 맵 출력 핀이 없는 노드의 맵 이름 쓰기(PU4d4c2).
    CHECK(CodeMapErrorIs("Particles.Age = 1.0; Out = 0;", Code::CodeMapWriteWithoutOutput,
                         "Particles.Age", 1, 1));
}

TEST(PlumeCompiler_CodeMapReadsSwizzleChainAndSpecial) {
    // 가장 긴 알려진 앞부분 이름 뒤 swizzle 마디는 안쪽부터 차례로 건다(UE 최장 접두).
    CHECK(CodeMapValue("Out = Particles.Velocity.zy.x;", "float", {CodeMapVelocity[2]}));
    CHECK(CodeMapValue("Out = M.Particles.Velocity.zyx.y;", "float", {CodeMapVelocity[1]}, "M"));
    CHECK(CodeMapValue("Out = Particles.Velocity.xy.yx;", "vec2",
                       {CodeMapVelocity[1], CodeMapVelocity[0]}));
    // 남김 mask(쓰지 않았으면 참)·실행 행 번호.
    CHECK(CodeMapValue("Out = DataInstance.Alive ? 2 : 0;", "float", {2.0f}));
    CHECK(CodeMapValue("Out = Engine.ExecIndex + 1;", "float", {1.0f}));
}

TEST(PlumeCompiler_CodeMapReadOrderFree) {
    // Input 노드 이름은 모은 표 근원이다 — 코드가 먼저 낮춰져도 같다.
    for (const bool codeFirst : {true, false}) {
        ScriptEnv env;
        ScriptDoc doc(env);
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid seed = doc.Input("User.Seed", "float", PlumeInputUsage::Parameter);
        Guid node;
        const Guid output = CodeMapOrderOutput(env, doc, map, "Out = User.Seed * 2;", seed,
                                               "Output", "float", codeFirst, node);
        const PlumeCompiledScript compiled = CodeMapCompileDoc(doc, output);
        CHECK(CodeMapClean("Out = User.Seed * 2;", compiled));
        ScriptRun run(compiled, CodeMapRows);
        run.SetUniform("User.Seed", 0, FloatBits(CodeMapSeed));
        run.Execute();
        CHECK(run.OutFloat("Particles.Out", 0, 0) == CodeMapSeed * 2.0f);
        CHECK(run.OutFloat("Particles.Other", 0, 0) == CodeMapSeed);
    }

    // 즉시 상수 기본값은 MapGet 저장 기본값이다 — 편집기(uniform 기본값 byte)·굽기(값) 모두
    // 차례와 무관하다.
    for (const bool codeFirst : {true, false}) {
        for (const bool editor : {true, false}) {
            ScriptEnv env;
            ScriptDoc doc(env);
            doc.emitterName = CodeMapEmitter;
            doc.rapidIteration = editor;
            const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
            const Guid get = doc.MapGet({{"Module.X", "float"}});
            doc.SetValue(get, "Module.X Default", FloatBytes({CodeMapStoredDefault}));
            doc.Connect(map, "Output", get, "Source");
            Guid node;
            const Guid output = CodeMapOrderOutput(env, doc, map, "Out = Module.X * 3;", get,
                                                   "Module.X", "float", codeFirst, node);
            const PlumeCompiledScript compiled = CodeMapCompileDoc(doc, output);
            CHECK(CodeMapClean("Out = Module.X * 3;", compiled));
            const PlumeCompiledUniform* uniform = CodeMapUniform(compiled, CodeMapRapidName);
            CHECK((uniform != nullptr) == editor);
            ScriptRun run(compiled, CodeMapRows);
            float expected = CodeMapStoredDefault;
            if (uniform != nullptr) {
                CHECK(CodeMapSameBytes(uniform->defaultValue, FloatBytes({CodeMapStoredDefault})));
                run.SetUniform(CodeMapRapidName, 0, FloatBits(CodeMapUniformValue));
                expected = CodeMapUniformValue;
            }

            run.Execute();
            CHECK(run.OutFloat("Particles.Out", 0, 0) == expected * 3.0f);
            CHECK(run.OutFloat("Particles.Other", 0, 0) == expected);
        }
    }

    // 즉시 상수 아닌 이름의 저장 기본값(떨어진 값 기록)도 차례와 무관하다.
    for (const bool codeFirst : {true, false}) {
        ScriptEnv env;
        ScriptDoc doc(env);
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid get = doc.MapGet({{"Local.D", "float"}});
        doc.SetValue(get, "Local.D Default", FloatBytes({CodeMapLocalDefault}));
        doc.Connect(map, "Output", get, "Source");
        Guid node;
        const Guid output = CodeMapOrderOutput(env, doc, map, "Out = Local.D + 1;", get, "Local.D",
                                               "float", codeFirst, node);
        const PlumeCompiledScript compiled = CodeMapCompileDoc(doc, output);
        CHECK(CodeMapClean("Out = Local.D + 1;", compiled));
        ScriptRun run(compiled, CodeMapRows);
        run.Execute();
        CHECK(run.OutFloat("Particles.Out", 0, 0) == CodeMapLocalDefault + 1.0f);
        CHECK(run.OutFloat("Particles.Other", 0, 0) == CodeMapLocalDefault);
    }

    // 핀에 연결된 기본값은 MapGet이 정한다: 코드가 먼저 읽어도 MapGet은 연결 값이다(코드 읽기는
    // 떨어진 값을 기록하지 않는다 — PUD80). 코드 값은 차례에 따른다(먼저면 0 — UE HLSL 내보내기
    // 차례와 같은 한계).
    for (const bool codeFirst : {true, false}) {
        ScriptEnv env;
        ScriptDoc doc(env);
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid get = doc.MapGet({{"Local.L", "float"}});
        const Guid linked = doc.Input("User.Linked", "float", PlumeInputUsage::SystemConstant);
        doc.Connect(linked, "Output", get, "Local.L Default");
        doc.Connect(map, "Output", get, "Source");
        Guid node;
        const Guid output = CodeMapOrderOutput(env, doc, map, "Out = Local.L + 1;", get, "Local.L",
                                               "float", codeFirst, node);
        const PlumeCompiledScript compiled = CodeMapCompileDoc(doc, output);
        CHECK(CodeMapClean("Out = Local.L + 1;", compiled));
        ScriptRun run(compiled, CodeMapRows);
        run.SetUniform("User.Linked", 0, FloatBits(CodeMapLinkedValue));
        run.Execute();
        CHECK(run.OutFloat("Particles.Other", 0, 0) == CodeMapLinkedValue);
        CHECK(run.OutFloat("Particles.Out", 0, 0) ==
              (codeFirst ? 0.0f : CodeMapLinkedValue) + 1.0f);
    }

    // static 즉시 상수 이름: staticValues 값, 없으면 MapGet static 기본값 — 차례와 무관하다.
    for (const bool codeFirst : {true, false}) {
        for (const bool withValue : {true, false}) {
            ScriptEnv env;
            ScriptDoc doc(env);
            doc.emitterName = CodeMapEmitter;
            const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
            const Guid get = doc.MapGet({{"Module.Mode", "int", true}});
            doc.SetValue(get, "Module.Mode Default", IntBytes({CodeMapStaticDefault}));
            doc.Connect(map, "Output", get, "Source");
            Guid node;
            const Guid output = CodeMapOrderOutput(env, doc, map, "Out = Module.Mode;", get,
                                                   "Module.Mode", "int", codeFirst, node);
            const PlumeStaticValue statics[] = {
                {env.Intern(CodeMapStaticName), CodeMapStaticValue}};
            const PlumeCompiledScript compiled = CodeMapCompileDoc(
                doc, output,
                withValue ? Span<const PlumeStaticValue>(statics) : Span<const PlumeStaticValue>());
            CHECK(CodeMapClean("Out = Module.Mode;", compiled));
            const int32 expected = withValue ? CodeMapStaticValue : CodeMapStaticDefault;
            ScriptRun run(compiled, CodeMapRows);
            run.Execute();
            CHECK(run.OutFloat("Particles.Out", 0, 0) == static_cast<float>(expected));
            CHECK(run.OutInt("Particles.Other", 0, 0) == expected);
        }
    }
}

TEST(PlumeCompiler_CodeMapReadCollectsAgain) {
    // 요청 속성 없이 다른 MapSet만 쓴 Particles.New를 코드가 읽는다. 코드가 먼저 낮춰지면 처음
    // 모으기에서 실패해 Particles.Out 쓰기가 빠지므로 모으기를 다시 한다 — 두 속성 모두 커밋된다.
    for (const bool codeFirst : {true, false}) {
        ScriptEnv env;
        ScriptDoc doc(env);
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid seed = doc.Input("User.Seed", "float", PlumeInputUsage::Parameter);
        const Guid node = CodeMapNode(env, doc, "Out = Particles.New + 1;", "float", "Map");
        doc.Connect(map, "Output", node, "Map");
        const Guid writeNew = doc.MapSet({{"Particles.New", "float"}});
        const Guid writeOut = doc.MapSet({{"Particles.Out", "float"}});
        const Guid first = codeFirst ? writeOut : writeNew;
        const Guid second = codeFirst ? writeNew : writeOut;
        const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
        doc.Connect(map, "Output", first, "Source");
        doc.Connect(first, "Dest", second, "Source");
        doc.Connect(second, "Dest", output, "Source");
        doc.Connect(seed, "Output", writeNew, "Particles.New");
        doc.Connect(node, "Out", writeOut, "Particles.Out");
        const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::ParticleUpdate);
        CHECK(CodeMapClean("Out = Particles.New + 1;", compiled));
        CHECK(compiled.attributesWritten.Size() == 2);
        ScriptRun run(compiled, CodeMapRows);
        run.SetFloat("Particles.New", 0, 0, CodeMapNewIn);
        run.SetUniform("User.Seed", 0, FloatBits(CodeMapSeed));
        run.Execute();
        CHECK(run.OutFloat("Particles.Out", 0, 0) == CodeMapNewIn + 1.0f);
        CHECK(run.OutFloat("Particles.New", 0, 0) == CodeMapSeed);
    }

    // 다른 사슬 MapSet만 쓴 Local 이름도 타입 근원이다(UE 쓰기 이력). 값은 이 사슬의 읽기
    // 규칙이다(쓰기 없음 — 0).
    {
        ScriptEnv env;
        ScriptDoc doc(env);
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid seed = doc.Input("User.Seed", "float", PlumeInputUsage::Parameter);
        const Guid writeLocal = doc.MapSet({{"Local.W", "float"}});
        doc.Connect(map, "Output", writeLocal, "Source");
        doc.Connect(seed, "Output", writeLocal, "Local.W");
        const Guid node = CodeMapNode(env, doc, "Out = Local.W + 1;", "float", "Map");
        doc.Connect(map, "Output", node, "Map");
        const Guid set = doc.MapSet({{"Particles.Out", "float"}});
        const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
        doc.Connect(writeLocal, "Dest", set, "Source");
        doc.Connect(node, "Out", set, "Particles.Out");
        doc.Connect(set, "Dest", output, "Source");
        const PlumeCompiledScript compiled = CodeMapCompileDoc(doc, output);
        CHECK(CodeMapClean("Out = Local.W + 1;", compiled));
        ScriptRun run(compiled, CodeMapRows);
        run.SetUniform("User.Seed", 0, FloatBits(CodeMapSeed));
        run.Execute();
        CHECK(run.OutFloat("Particles.Out", 0, 0) == 1.0f);
    }
}

TEST(PlumeCompiler_CodeMapReadsSpawn) {
    // 생성 단계: 쓰지 않은 속성과 Initial은 같은 이름 MapGet과 같은 기본값이다.
    for (const StringView code :
         {StringView("Out = Particles.Age;"), StringView("Out = Particles.Initial.Age;")}) {
        ScriptEnv env;
        ScriptDoc doc(env);
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid get = doc.MapGet({{"Particles.Age", "float"}});
        doc.Connect(map, "Output", get, "Source");
        Guid node;
        const Guid output = CodeMapOrderOutput(env, doc, map, code, get, "Particles.Age", "float",
                                               true, node, PlumeScriptRole::ParticleSpawn);
        const PlumeCompiledScript compiled =
            CodeMapCompileDoc(doc, output, {}, PlumeScriptRole::ParticleSpawn);
        CHECK(CodeMapClean(code, compiled));
        ScriptRun run(compiled, CodeMapRows);
        run.Execute();
        CHECK(run.OutFloat("Particles.Out", 0, 0) == run.OutFloat("Particles.Other", 0, 0));
    }
}

TEST(PlumeCompiler_CodeMapReadMessagePlaces) {
    // 읽기 규칙이 남긴 메시지(AttributeNotWritten)에도 경로 첫 낱말 자리가 붙는다.
    {
        ScriptEnv env;
        ScriptDoc doc(env);
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid get = doc.MapGet({{"Particles.Gone", "float"}});
        doc.Connect(map, "Output", get, "Source");
        Guid node;
        const Guid output = CodeMapOrderOutput(env, doc, map, "Out = Particles.Gone;", get,
                                               "Particles.Gone", "float", true, node);
        const PlumeCompiledScript compiled = CodeMapCompileDoc(doc, output);
        CHECK(!compiled.succeeded);
        CHECK(CodeMapHasMessage(compiled, node, PlumeCompileMessageCode::AttributeNotWritten,
                                "Particles.Gone", 1, 7));
    }

    // 코드 타입 대응이 없는 모은 이름(id)은 UnsupportedType이다.
    {
        ScriptEnv env;
        ScriptDoc doc(env);
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid get = doc.MapGet({{"Local.Ident", "id"}, {"User.Speed", "float"}});
        doc.Connect(map, "Output", get, "Source");
        Guid node;
        const Guid output = CodeMapOrderOutput(env, doc, map, "Out = Local.Ident;", get,
                                               "User.Speed", "float", true, node);
        const PlumeCompiledScript compiled = CodeMapCompileDoc(doc, output);
        CHECK(!compiled.succeeded);
        CHECK(CodeMapHasMessage(compiled, node, PlumeCompileMessageCode::UnsupportedType,
                                "Local.Ident", 1, 7));
    }
}

TEST(PlumeCompiler_CodeMapWrites) {
    // 속성 쓰기는 사슬에 들어가 커밋되고 뒤 읽기는 쓴 값이다.
    CHECK(CodeMapWriteValue("Particles.Age = Particles.Age * 2; Out = Particles.Age;",
                            CodeMapAge * 2.0f, "Particles.Age", 0, CodeMapAge * 2.0f));
    // 암시 변환(int → float)은 지역 대입과 같다.
    CHECK(CodeMapWriteValue("Particles.Age = 3; Out = 1;", 1.0f, "Particles.Age", 0, 3.0f));
    // swizzle·index 쓰기는 지금 값의 성분을 바꾼다.
    CHECK(CodeMapWriteValue("Particles.Velocity.y = 10; Out = Particles.Velocity.y;", 10.0f,
                            "Particles.Velocity", 1, 10.0f));
    CHECK(CodeMapWriteValue("Particles.Velocity.zx = float2(7, 8); Out = Particles.Velocity.x;",
                            8.0f, "Particles.Velocity", 2, 7.0f));
    CHECK(CodeMapWriteValue("Particles.Velocity[2] += 1; Out = 0;", 0.0f, "Particles.Velocity", 2,
                            CodeMapVelocity[2] + 1.0f));
    // 복합 대입·증감.
    CHECK(CodeMapWriteValue("Particles.Age += 1; Particles.Age++; Out = Particles.Age;",
                            CodeMapAge + 2.0f, "Particles.Age", 0, CodeMapAge + 2.0f));
    // 맵 출력 핀 이름 뿌리(MapOut.)도 맵 경로다.
    CHECK(CodeMapWriteValue("MapOut.Particles.Age = 7; Out = Map.Particles.Age;", 7.0f,
                            "Particles.Age", 0, 7.0f));
    // 코드가 먼저 낮춰져도 뒤 MapGet이 알려 준 타입으로 쓴다(모으기 반복 — int 리터럴은 그
    // 타입으로 바뀐다).
    CHECK(CodeMapWriteKnownValue("Local.X = 1; Out = Local.X;", "Local.X", "float", 1.0f, {1.0f}));
    CHECK(CodeMapWriteKnownValue("Local.T = float3(1, 2, 3); Out = Local.T.z;", "Local.T", "vec3",
                                 3.0f, {1.0f, 2.0f, 3.0f}));
    CHECK(CodeMapWriteKnownValue("Local.Foo.x = 9; Out = Local.Foo.x;", "Local.Foo", "vec3", 9.0f,
                                 {9.0f, 0.0f, 0.0f}));
    CHECK(CodeMapWriteKnownValue(
        "Local.M = float4x4(1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 5, 1); Out = Local.M[3].z;",
        "Local.M", "matrix", 5.0f));
    CHECK(CodeMapWriteKnownValue("Local.I = 4; Local.I += 2; Out = Local.I;", "Local.I", "int",
                                 6.0f));
    CHECK(CodeMapWriteKnownValue("Local.B = Particles.Age > 1; Out = Local.B ? 2 : 0;", "Local.B",
                                 "bool", 2.0f));
    // 맵 입력·출력 핀 이름 뿌리를 섞어도 같은 사슬이다.
    CHECK(CodeMapWriteKnownValue("Map.Local.X = 1; Out = MapOut.Local.X;", "Local.X", "float", 1.0f,
                                 {1.0f}));

    // 그래프가 타입을 알려 준 새 속성은 모으기가 layout에 넣고 커밋한다.
    {
        ScriptEnv env;
        const PlumeCompiledScript compiled = CodeMapWriteKnownCompile(
            env, "Particles.Mass = 5; Out = Particles.Mass;", "Particles.Mass", "float");
        CHECK(CodeMapClean("Particles.Mass = 5;", compiled));
        ScriptRun run(compiled, CodeMapRows);
        run.Execute();
        CHECK(run.OutFloat("Particles.Mass", 0, 0) == 5.0f);
        CHECK(run.OutFloat("Particles.Out", 0, 0) == 5.0f);
        CHECK(run.OutFloat("Particles.Other", 0, 0) == 5.0f);
    }

    // 맵 입력 핀이 없으면 사슬은 이 노드에서 시작한다(출력은 코드 쓰기만).
    {
        ScriptEnv env;
        ScriptDoc doc(env);
        const Guid node = CodeMapNode(env, doc, "Particles.Age = 2; Out = Particles.Age;", "float",
                                      "", false, "MapOut");
        const Guid set = doc.MapSet({{"Particles.Out", "float"}});
        const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
        doc.Connect(node, "MapOut", set, "Source");
        doc.Connect(node, "Out", set, "Particles.Out");
        doc.Connect(set, "Dest", output, "Source");
        const PlumeCompiledScript compiled = CodeMapCompileDoc(doc, output);
        CHECK(CodeMapClean("Particles.Age = 2;", compiled));
        ScriptRun run(compiled, CodeMapRows);
        run.SetFloat("Particles.Age", 0, 0, CodeMapAge);
        run.Execute();
        CHECK(run.OutFloat("Particles.Age", 0, 0) == 2.0f);
        CHECK(run.OutFloat("Particles.Out", 0, 0) == 2.0f);
    }

    // 쓰지 않으면 맵 출력은 입력 맵 그대로다(앞 MapSet 쓰기가 지나간다).
    {
        ScriptEnv env;
        ScriptDoc doc(env);
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid before = doc.MapSet({{"Local.W", "float"}});
        doc.SetValue(before, "Local.W", FloatBytes({CodeMapLocalDefault}));
        doc.Connect(map, "Output", before, "Source");
        const Guid node = CodeMapNode(env, doc, "Out = 1;", "float", "Map", false, "MapOut");
        doc.Connect(before, "Dest", node, "Map");
        const Guid get = doc.MapGet({{"Local.W", "float"}});
        doc.Connect(node, "MapOut", get, "Source");
        const Guid set = doc.MapSet({{"Particles.Out", "float"}});
        const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
        doc.Connect(node, "MapOut", set, "Source");
        doc.Connect(get, "Local.W", set, "Particles.Out");
        doc.Connect(set, "Dest", output, "Source");
        const PlumeCompiledScript compiled = CodeMapCompileDoc(doc, output);
        CHECK(CodeMapClean("Out = 1;", compiled));
        ScriptRun run(compiled, CodeMapRows);
        run.Execute();
        CHECK(run.OutFloat("Particles.Out", 0, 0) == CodeMapLocalDefault);
    }

    // 맵 출력 뒤 MapGet은 코드 쓰기를 읽는다.
    {
        ScriptEnv env;
        ScriptDoc doc(env);
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid node =
            CodeMapNode(env, doc, "Local.W = 6.0; Out = 0;", "float", "Map", false, "MapOut");
        doc.Connect(map, "Output", node, "Map");
        const Guid get = doc.MapGet({{"Local.W", "float"}});
        doc.Connect(node, "MapOut", get, "Source");
        const Guid set = doc.MapSet({{"Particles.Out", "float"}});
        const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
        doc.Connect(node, "MapOut", set, "Source");
        doc.Connect(get, "Local.W", set, "Particles.Out");
        doc.Connect(set, "Dest", output, "Source");
        const PlumeCompiledScript compiled = CodeMapCompileDoc(doc, output);
        CHECK(CodeMapClean("Local.W = 6.0;", compiled));
        ScriptRun run(compiled, CodeMapRows);
        run.Execute();
        CHECK(run.OutFloat("Particles.Out", 0, 0) == 6.0f);
    }
}

TEST(PlumeCompiler_CodeMapModuleAlias) {
    // 모듈 M 안 코드 노드의 Module. 읽기·쓰기는 호출 틀 별칭(M.)이다: 단계 override가 쓴 M.Accel을
    // 읽고, 쓴 Module.T·Local.Module.U를 단계가 M.T·Local.M.U로 읽는다.
    ScriptEnv env;
    ScriptDoc callee(env);
    const ModuleShell shell = MakeModuleShell(callee);
    const Guid code = CodeMapNode(
        env, callee, "Module.T = Module.Accel * 2; Local.Module.U = Module.T + 1; Out = 0;",
        "float", "Map", false, "MapOut");
    callee.Connect(shell.map, "Output", code, "Map");
    callee.Connect(code, "MapOut", shell.output, "Source");
    ScriptLibrary scripts;
    scripts.Add(CallScriptId(1), callee);

    ScriptDoc doc(env);
    doc.scripts = &scripts;
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid accel = doc.MapSet({{"M.Accel", "float"}});
    doc.SetValue(accel, "M.Accel", FloatBytes({CodeMapModuleAccel}));
    const Guid call = ModuleCall(doc, "M", CallScriptId(1));
    const Guid get = doc.MapGet({{"M.T", "float"}, {"Local.M.U", "float"}});
    const Guid set = doc.MapSet({{"Particles.Out", "float"}, {"Particles.Other", "float"}});
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(map, "Output", accel, "Source");
    doc.Connect(accel, "Dest", call, "Source");
    doc.Connect(call, "Dest", get, "Source");
    doc.Connect(call, "Dest", set, "Source");
    doc.Connect(get, "M.T", set, "Particles.Out");
    doc.Connect(get, "Local.M.U", set, "Particles.Other");
    doc.Connect(set, "Dest", output, "Source");
    const PlumeCompiledScript compiled = CodeMapCompileDoc(doc, output);
    REQUIRE(CodeMapClean("Module.T = Module.Accel * 2;", compiled));
    ScriptRun run(compiled, CodeMapRows);
    run.Execute();
    CHECK(run.OutFloat("Particles.Out", 0, 0) == CodeMapModuleAccel * 2.0f);
    CHECK(run.OutFloat("Particles.Other", 0, 0) == CodeMapModuleAccel * 2.0f + 1.0f);
}

TEST(PlumeCompiler_CodeMapModuleAliasBranch) {
    // if 한 쪽의 Module. 쓰기도 호출 틀 별칭으로 합친다(쓰지 않은 쪽은 MapGet과 같은 읽기 규칙 —
    // 즉시 상수 후보, PU4d4d).
    ScriptEnv env;
    ScriptDoc callee(env);
    const ModuleShell shell = MakeModuleShell(callee);
    const Guid code =
        CodeMapNode(env, callee, "if (Module.Accel > 0) Module.T = Module.Accel * 2; Out = 0;",
                    "float", "Map", false, "MapOut");
    callee.Connect(shell.map, "Output", code, "Map");
    callee.Connect(code, "MapOut", shell.output, "Source");
    ScriptLibrary scripts;
    scripts.Add(CallScriptId(1), callee);

    ScriptDoc doc(env);
    doc.scripts = &scripts;
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid accel = doc.MapSet({{"M.Accel", "float"}});
    doc.SetValue(accel, "M.Accel", FloatBytes({CodeMapModuleAccel}));
    const Guid call = ModuleCall(doc, "M", CallScriptId(1));
    const Guid get = doc.MapGet({{"M.T", "float"}});
    const Guid set = doc.MapSet({{"Particles.Out", "float"}});
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(map, "Output", accel, "Source");
    doc.Connect(accel, "Dest", call, "Source");
    doc.Connect(call, "Dest", get, "Source");
    doc.Connect(call, "Dest", set, "Source");
    doc.Connect(get, "M.T", set, "Particles.Out");
    doc.Connect(set, "Dest", output, "Source");
    const PlumeCompiledScript compiled = CodeMapCompileDoc(doc, output);
    REQUIRE(CodeMapClean("if (Module.Accel > 0) Module.T = Module.Accel * 2;", compiled));
    ScriptRun run(compiled, CodeMapRows);
    run.Execute();
    CHECK(run.OutFloat("Particles.Out", 0, 0) == CodeMapModuleAccel * 2.0f);
}

TEST(PlumeCompiler_CodeMapWriteErrors) {
    using Code = PlumeCompileMessageCode;
    // 지금 값을 읽어야 하는 쓰기(복합 대입·증감·index)는 타입을 알아야 한다.
    CHECK(CodeMapWriteErrorIs("Local.Nope += 1; Out = 0;", Code::CodeUnknownParameterType,
                              "Local.Nope", 1, 1));
    CHECK(CodeMapWriteErrorIs("Local.Nope++; Out = 0;", Code::CodeUnknownParameterType,
                              "Local.Nope", 1, 1));
    CHECK(CodeMapWriteErrorIs("Local.Nope[0] = 1; Out = 0;", Code::CodeUnknownParameterType,
                              "Local.Nope", 1, 1));
    // 쓰기 규칙(외부 상수)의 메시지에도 경로 첫 낱말 자리가 붙는다.
    CHECK(CodeMapWriteErrorIs("Engine.DeltaTime = 1.0; Out = 0;", Code::ExternalConstantWrite,
                              "Engine.DeltaTime", 1, 1));
    // 코드는 새 이름을 만들지 않는다 — 단순 대입·swizzle 꼴 끝 마디·이름공간 오타·이름공간 없는
    // 이름도 타입 근원이 없으면 모르는 이름이다(UE와 같다).
    CHECK(CodeMapWriteErrorIs("Local.T = 1; Out = 0;", Code::CodeUnknownParameterType, "Local.T", 1,
                              1));
    CHECK(CodeMapWriteErrorIs("Local.Foo.x = 9; Out = 0;", Code::CodeUnknownParameterType,
                              "Local.Foo", 1, 1));
    CHECK(CodeMapWriteErrorIs("Particles.Colr.r = 1; Out = 0;", Code::CodeUnknownParameterType,
                              "Particles.Colr", 1, 1));
    CHECK(CodeMapWriteErrorIs("Partciles.Age = 1; Out = 0;", Code::CodeUnknownParameterType,
                              "Partciles.Age", 1, 1));
    CHECK(CodeMapWriteErrorIs("MapOut.Foo = 1; Out = 0;", Code::CodeUnknownParameterType, "Foo", 1,
                              1));
    // 수식 이름은 엔진이 채운다.
    CHECK(CodeMapWriteErrorIs("Particles.Previous.Age = 1; Out = 0;", Code::EngineManagedWrite,
                              "Particles.Previous.Age", 1, 1));
    // 같은 성분 두 번 쓰기.
    CHECK(CodeMapWriteErrorIs("Particles.Velocity.xx = float2(1, 2); Out = 0;",
                              Code::CodeNotAssignable, "xx", 1, 20));
    // 알려진 타입으로 바꿀 수 없는 값.
    CHECK(CodeMapWriteErrorIs("Particles.Age = float4x4(1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, "
                              "0, 1); Out = 0;",
                              Code::CodeTypeMismatch, "float4x4", 1, 17));

    // static 이름에는 코드 값(실행 값)을 쓸 수 없다.
    {
        ScriptEnv env;
        ScriptDoc doc(env);
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        // MapGet이 먼저 낮춰지도록 그 값을 코드 노드 입력 맵 사슬에 건다.
        const Guid get = doc.MapGet({{"Module.Mode", "int", true}});
        doc.Connect(map, "Output", get, "Source");
        const Guid before = doc.MapSet({{"Local.Mode", "int"}});
        doc.Connect(map, "Output", before, "Source");
        doc.Connect(get, "Module.Mode", before, "Local.Mode");
        const Guid writer =
            CodeMapNode(env, doc, "Module.Mode = 1; Out = 0;", "float", "Map", false, "MapOut");
        doc.Connect(before, "Dest", writer, "Map");
        const Guid set = doc.MapSet({{"Particles.Out", "float"}});
        const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
        doc.Connect(writer, "MapOut", set, "Source");
        doc.Connect(writer, "Out", set, "Particles.Out");
        doc.Connect(set, "Dest", output, "Source");
        const PlumeCompiledScript compiled = CodeMapCompileDoc(doc, output);
        CHECK(!compiled.succeeded);
        CHECK(CodeMapHasMessage(compiled, writer, Code::StaticNotResolved, "Module.Mode", 1, 1));
    }
}

} // namespace rocks::plume_compiler_test
