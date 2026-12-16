#include <PlumeTestFixtures/PlumeScriptOpTestEnv.h>

#include <Base/InitializerList.h>
#include <PlumeSchema/PlumeCustomCodeNodeProperties.generated.h>

#include <stdio.h>
#include <TestSupport/Test.h>

// Plume 코드 분기·루프 시험이다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.9-OptimizeAndCode.ko.md PU4d4d): if 두 쪽 select 합치기(지역·벡터 성분·블록 선언·맵 쓰기·
// HLSL bool 변환·중첩), seed 호출 번호는 입자마다 지난 쪽만 센다(rand3·rand4), for 상수 펼침
// (비교·걸음 꼴, const 상한, 중첩, index, 맵 쓰기, 0번 반복 몸 검사·되돌림, 같은 Warning 하나),
// 음성(벡터 조건, 머리 꼴, 상수 아닌 상한·걸음, 루프 변수 대입, 반복 상한·끝나지 않음).
namespace rocks::plume_compiler_test {

namespace {

constexpr usize CodeFlowRows = 4;
constexpr uint32 CodeFlowVelocityComponents = 3;

float CodeFlowAge(usize row) noexcept {
    return static_cast<float>(row);
}

float CodeFlowVelocity(usize row, uint32 component) noexcept {
    return static_cast<float>(row * 10 + component + 1);
}

// map → 코드 노드(Map 입력, outMap이면 MapOut 출력, Out float) → set(Source ← MapOut 또는 map,
// Particles.Out ← Out) → 갱신 출력.
PlumeCompiledScript CodeFlowCompile(ScriptEnv& env, StringView code, bool outMap = false) noexcept {
    ScriptDoc doc(env);
    PlumeCustomCodeNodeProperties properties(env.allocator);
    Need(properties.code.TryAssign(code).IsOk(), "code text failed");
    env.Pins(properties.inputs, {{"Map", "parameterMap"}});
    if (outMap) {
        env.Pins(properties.outputs, {{"MapOut", "parameterMap"}, {"Out", "float"}});
    } else {
        env.Pins(properties.outputs, {{"Out", "float"}});
    }

    const Guid node = doc.Add(PlumeNodeKind::CustomCode, properties);
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    doc.Connect(map, "Output", node, "Map");
    const Guid set = doc.MapSet({{"Particles.Out", "float"}});
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    if (outMap) {
        doc.Connect(node, "MapOut", set, "Source");
    } else {
        doc.Connect(map, "Output", set, "Source");
    }

    doc.Connect(node, "Out", set, "Particles.Out");
    doc.Connect(set, "Dest", output, "Source");
    const PlumeScriptAttribute attributes[] = {
        {env.Intern("Particles.Age"), PlumeTypes::Float},
        {env.Intern("Particles.Velocity"), PlumeTypes::Vec3},
    };
    return doc.Compile(output, PlumeScriptRole::ParticleUpdate, attributes);
}

void CodeFlowPrint(StringView code, const PlumeCompiledScript& compiled) noexcept {
    fprintf(stderr, "code: %.*s\n", static_cast<int>(code.ByteCount()), code.Data());
    for (const PlumeCompileMessage& message : compiled.messages) {
        fprintf(stderr, "  message %u \"%.*s\" @%u:%u\n", static_cast<uint32>(message.code),
                static_cast<int>(message.subject.View().ByteCount()), message.subject.View().Data(),
                message.line, message.column);
    }
}

// 행마다 Age = 행 번호, Velocity = (10행 + 1, + 2, + 3)으로 실행한다.
void CodeFlowRun(ScriptRun& run) noexcept {
    for (usize row = 0; row < CodeFlowRows; ++row) {
        run.SetFloat("Particles.Age", 0, row, CodeFlowAge(row));
        for (uint32 component = 0; component < CodeFlowVelocityComponents; ++component) {
            run.SetFloat("Particles.Velocity", component, row, CodeFlowVelocity(row, component));
        }
    }

    run.Execute();
}

// 메시지 없이 컴파일되고 행마다 Particles.Out(outMap이면 attribute 성분 component도)이
// expected인가.
bool CodeFlowValues(StringView code, std::initializer_list<float> expected, bool outMap = false,
                    StringView attribute = {}, uint32 component = 0,
                    std::initializer_list<float> attributeExpected = {}) noexcept {
    ScriptEnv env;
    const PlumeCompiledScript compiled = CodeFlowCompile(env, code, outMap);
    if (!compiled.succeeded || !compiled.messages.IsEmpty()) {
        CodeFlowPrint(code, compiled);
        return false;
    }

    ScriptRun run(compiled, CodeFlowRows);
    CodeFlowRun(run);
    bool same = true;
    usize row = 0;
    for (const float value : expected) {
        const float actual = run.OutFloat("Particles.Out", 0, row);
        if (actual != value) {
            fprintf(stderr, "code %.*s row %zu: Out %g != %g\n", static_cast<int>(code.ByteCount()),
                    code.Data(), row, static_cast<double>(actual), static_cast<double>(value));
            same = false;
        }

        ++row;
    }

    row = 0;
    for (const float value : attributeExpected) {
        const float actual = run.OutFloat(attribute, component, row);
        if (actual != value) {
            fprintf(stderr, "code %.*s row %zu: %.*s %g != %g\n",
                    static_cast<int>(code.ByteCount()), code.Data(), row,
                    static_cast<int>(attribute.ByteCount()), attribute.Data(),
                    static_cast<double>(actual), static_cast<double>(value));
            same = false;
        }

        ++row;
    }

    return same;
}

// 메시지 없이 컴파일된 행 row의 Particles.Out이다(컴파일 결함이면 메시지를 찍고 -1).
float CodeFlowOut(StringView code, usize row) noexcept {
    ScriptEnv env;
    const PlumeCompiledScript compiled = CodeFlowCompile(env, code);
    if (!compiled.succeeded || !compiled.messages.IsEmpty()) {
        CodeFlowPrint(code, compiled);
        return -1.0f;
    }

    ScriptRun run(compiled, CodeFlowRows);
    CodeFlowRun(run);
    return run.OutFloat("Particles.Out", 0, row);
}

// map → 코드 노드(MapOut은 커밋하지 않음) → MapGet(Particles.NewAttr) → set(Source ← map,
// Particles.Out ← NewAttr) → 갱신 출력이다(NewAttr은 어느 커밋도 쓰지 않는 속성이다).
PlumeCompiledScript CodeFlowUncommittedCompile(ScriptEnv& env, StringView code) noexcept {
    ScriptDoc doc(env);
    PlumeCustomCodeNodeProperties properties(env.allocator);
    Need(properties.code.TryAssign(code).IsOk(), "code text failed");
    env.Pins(properties.inputs, {{"Map", "parameterMap"}});
    env.Pins(properties.outputs, {{"MapOut", "parameterMap"}, {"Out", "float"}});
    const Guid node = doc.Add(PlumeNodeKind::CustomCode, properties);
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    doc.Connect(map, "Output", node, "Map");
    const Guid get = doc.MapGet({{"Particles.NewAttr", "float"}});
    doc.Connect(node, "MapOut", get, "Source");
    const Guid set = doc.MapSet({{"Particles.Out", "float"}});
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(map, "Output", set, "Source");
    doc.Connect(get, "Particles.NewAttr", set, "Particles.Out");
    doc.Connect(set, "Dest", output, "Source");
    const PlumeScriptAttribute attributes[] = {
        {env.Intern("Particles.Age"), PlumeTypes::Float},
        {env.Intern("Particles.Velocity"), PlumeTypes::Vec3},
    };
    return doc.Compile(output, PlumeScriptRole::ParticleUpdate, attributes);
}

// 커밋하지 않는 문서가 메시지 없이 컴파일되고 행마다 Particles.Out이 expected인가.
bool CodeFlowUncommittedValues(StringView code, std::initializer_list<float> expected) noexcept {
    ScriptEnv env;
    const PlumeCompiledScript compiled = CodeFlowUncommittedCompile(env, code);
    if (!compiled.succeeded || !compiled.messages.IsEmpty()) {
        CodeFlowPrint(code, compiled);
        return false;
    }

    ScriptRun run(compiled, CodeFlowRows);
    CodeFlowRun(run);
    bool same = true;
    usize row = 0;
    for (const float value : expected) {
        same = same && run.OutFloat("Particles.Out", 0, row) == value;
        ++row;
    }

    if (!same) {
        fprintf(stderr, "code %.*s: Out differs\n", static_cast<int>(code.ByteCount()),
                code.Data());
    }

    return same;
}

// 메시지 없이 컴파일된 IR 글이 expected인가(다르면 실제 글을 찍는다).
bool CodeFlowIrIs(StringView code, StringView expected) noexcept {
    ScriptEnv env;
    const PlumeCompiledScript compiled = CodeFlowCompile(env, code);
    if (!compiled.succeeded || !compiled.messages.IsEmpty()) {
        CodeFlowPrint(code, compiled);
        return false;
    }

    StringBuilder<> text(env.allocator);
    IrText(compiled, text);
    if (text.View() != expected) {
        fprintf(stderr, "code %.*s IR:\n%.*s\n", static_cast<int>(code.ByteCount()), code.Data(),
                static_cast<int>(text.View().ByteCount()), text.View().Data());
        return false;
    }

    return true;
}

// 메시지가 정확히 하나이고 그 code·subject·위치인가.
bool CodeFlowErrorIs(StringView code, PlumeCompileMessageCode expected, StringView subject,
                     uint32 line, uint32 column) noexcept {
    ScriptEnv env;
    const PlumeCompiledScript compiled = CodeFlowCompile(env, code);
    const bool same = !compiled.succeeded && compiled.messages.Size() == 1 &&
                      compiled.messages[0].code == expected &&
                      compiled.messages[0].subject.View() == subject &&
                      compiled.messages[0].line == line && compiled.messages[0].column == column;
    if (!same) {
        CodeFlowPrint(code, compiled);
    }

    return same;
}

} // namespace

TEST(PlumeCompiler_CodeFlowIf) {
    // 두 쪽을 낮추고 바뀐 이름을 조건으로 고른다.
    CHECK(CodeFlowValues("if (Particles.Age > 1) Out = 1; else Out = 2;", {2, 2, 1, 1}));
    // else 없음·블록·지역.
    CHECK(
        CodeFlowValues("float x = 5; if (Particles.Age >= 2) { x = Particles.Age * 10; } Out = x;",
                       {5, 5, 20, 30}));
    // 벡터 성분 쓰기와 중첩 if.
    CHECK(CodeFlowValues("float3 v = 0; if (Particles.Age > 0) { v.y = 1; if (Particles.Age > 2) "
                         "v.z = 2; } Out = v.y + v.z;",
                         {0, 1, 1, 3}));
    // int 조건은 0이 아니면 참이다(음수도 — HLSL, PUD76).
    CHECK(CodeFlowValues("int c = (int)Particles.Age - 1; if (c) Out = 1; else Out = 0;",
                         {1, 0, 1, 1}));
    // 블록 선언은 그 쪽 안에서 끝난다(두 쪽 같은 이름).
    CHECK(CodeFlowValues(
        "if (Particles.Age > 1) { float t = 3; Out = t; } else { float t = 4; Out = t; }",
        {4, 4, 3, 3}));
    // 블록 아닌 한 문장 몸의 선언도 그 쪽에서 끝난다(바깥 t는 그대로).
    CHECK(
        CodeFlowValues("float t = 7; if (Particles.Age > 1) float t = 3; Out = t;", {7, 7, 7, 7}));
    // else if 사슬.
    CHECK(CodeFlowValues("if (Particles.Age < 1) Out = 10; else if (Particles.Age < 3) Out = 20; "
                         "else Out = 30;",
                         {10, 20, 20, 30}));
    // float 조건도 0이 아니면 참이다(음수·0.0).
    CHECK(CodeFlowValues("float c = Particles.Age - 1.5; if (c) Out = 1; else Out = 0;",
                         {1, 1, 1, 1}));
    CHECK(
        CodeFlowValues("float c = Particles.Age - 1; if (c) Out = 1; else Out = 0;", {1, 0, 1, 1}));
}

TEST(PlumeCompiler_CodeFlowIfGolden) {
    // 두 쪽 값은 조건 select 하나로 합친다.
    CHECK(CodeFlowIrIs("if (Particles.Age > 1) Out = 1; else Out = 2;",
                       "dataset 0 in f5 i0 h0 out f5 i0 h0\n"
                       "%0 = float input 0 float 0\n"
                       "%1 = float const 1\n"
                       "%2 = bool cmpgt %0 %1\n"
                       "%3 = float const 2\n"
                       "%4 = float select %2 %1 %3\n"
                       "%5 = bool const true\n"
                       "acquireindex 0 %5\n"
                       "output 0 float 0 %0\n"
                       "%8 = float input 0 float 1\n"
                       "%9 = float input 0 float 2\n"
                       "%10 = float input 0 float 3\n"
                       "output 0 float 1 %8\n"
                       "output 0 float 2 %9\n"
                       "output 0 float 3 %10\n"
                       "output 0 float 4 %4\n"));
}

TEST(PlumeCompiler_CodeFlowIfMap) {
    // 한 쪽만 쓴 맵 이름은 다른 쪽에서 앞선 값이다.
    CHECK(CodeFlowValues("if (Particles.Age > 1) Particles.Age = 100; Out = Particles.Age;",
                         {0, 1, 100, 100}, true, "Particles.Age", 0, {0, 1, 100, 100}));
    // 두 쪽이 다른 이름을 쓴다.
    CHECK(CodeFlowValues("if (Particles.Age > 1) Particles.Age = 7; else Particles.Velocity.x = 9; "
                         "Out = 0;",
                         {0, 0, 0, 0}, true, "Particles.Velocity", 0,
                         {9, 9, CodeFlowVelocity(2, 0), CodeFlowVelocity(3, 0)}));
    CHECK(CodeFlowValues("if (Particles.Age > 1) Particles.Age = 7; else Particles.Velocity.x = 9; "
                         "Out = 0;",
                         {0, 0, 0, 0}, true, "Particles.Age", 0, {0, 1, 7, 7}));
    // 같은 이름을 두 쪽이 쓰고 if 뒤 읽기는 고른 값이다.
    CHECK(CodeFlowValues("if (Particles.Age > 1) Particles.Age = 7; else Particles.Age = 8; "
                         "Out = Particles.Age * 2;",
                         {16, 16, 14, 14}, true, "Particles.Age", 0, {8, 8, 7, 7}));
    // 중첩 if의 맵 쓰기도 바깥에서 합친다.
    CHECK(CodeFlowValues("if (Particles.Age > 0) { if (Particles.Age > 2) Particles.Age = 50; } "
                         "Out = Particles.Age;",
                         {0, 1, 2, 50}, true));
    // 어느 커밋도 쓰지 않는 속성을 한 쪽만 쓰면 다른 쪽은 0이다(사용자 읽기가 아니므로
    // AttributeNotWritten이 아니다).
    CHECK(CodeFlowUncommittedValues("Particles.NewAttr = 1; Out = 0;", {1, 1, 1, 1}));
    CHECK(CodeFlowUncommittedValues("if (Particles.Age > 1) Particles.NewAttr = 1; Out = 0;",
                                    {0, 0, 1, 1}));
    // 사용자 읽기는 그대로 결함이다.
    ScriptEnv env;
    const PlumeCompiledScript compiled =
        CodeFlowUncommittedCompile(env, "Out = Particles.NewAttr; Particles.NewAttr = 1;");
    CHECK(!compiled.succeeded);
    CHECK(CountMessages(compiled, PlumeCompileMessageCode::AttributeNotWritten) == 1);
}

TEST(PlumeCompiler_CodeFlowIfRandomCounter) {
    // 호출 번호 c는 입자마다 지난 쪽만 센다(UE GPU 분기·CPU VM select 펴기와 같다).
    const float first = CodeFlowOut("Out = rand(1.0, 1, 2, 3);", 0);
    const float second = CodeFlowOut("float a = rand(1.0, 1, 2, 3); Out = rand(1.0, 1, 2, 3);", 0);
    CHECK(first != second);
    CHECK(CodeFlowValues("if (Particles.Age > 1) { float t = rand(1.0, 1, 2, 3); } "
                         "Out = rand(1.0, 1, 2, 3);",
                         {first, first, second, second}));
    // 두 쪽 셈이 같으면 번호는 컴파일 때 수다.
    CHECK(CodeFlowValues("if (Particles.Age > 1) { float t = rand(1.0, 1, 2, 3); } else { float u "
                         "= rand(2.0, 1, 2, 3); } Out = rand(1.0, 1, 2, 3);",
                         {second, second, second, second}));
    // rand4(float4 x) 판도 실행 값 번호를 쓴다.
    const float wideFirst = CodeFlowOut("Out = rand(float4(1, 1, 1, 1), 1, 2, 3).w;", 0);
    const float wideSecond =
        CodeFlowOut("float a = rand(1.0, 1, 2, 3); Out = rand(float4(1, 1, 1, 1), 1, 2, 3).w;", 0);
    CHECK(CodeFlowValues("if (Particles.Age > 1) { float t = rand(1.0, 1, 2, 3); } "
                         "Out = rand(float4(1, 1, 1, 1), 1, 2, 3).w;",
                         {wideFirst, wideFirst, wideSecond, wideSecond}));
    // 조건 안 호출은 두 쪽보다 먼저 센다.
    CHECK(CodeFlowValues("if (rand(1.0, 1, 2, 3) > 2) Out = 0; Out = rand(1.0, 1, 2, 3);",
                         {second, second, second, second}));
    // 두 쪽 모두 실행 값 번호(중첩 if 1번·else 2번)와 이어지는 for 몸 호출.
    const float third = CodeFlowOut(
        "float a = rand(1.0, 1, 2, 3); float b = rand(1.0, 1, 2, 3); Out = rand(1.0, 1, 2, 3);", 0);
    CHECK(second != third);
    CHECK(CodeFlowValues(
        "if (Particles.Age > 1) { if (Particles.Age > 2) { float t = rand(1.0, 1, 2, 3); } } else "
        "{ "
        "float a = rand(1.0, 1, 2, 3); float b = rand(1.0, 1, 2, 3); } Out = rand(1.0, 1, 2, 3);",
        {third, third, first, second}));
    CHECK(CodeFlowValues("if (Particles.Age > 1) { float t = rand(1.0, 1, 2, 3); } float s = 0; "
                         "for (int i = 0; i < 2; i++) s = rand(1.0, 1, 2, 3); Out = s;",
                         {second, second, third, third}));
    // for 안 if의 번호는 반복마다 지난 쪽만 센다.
    CHECK(CodeFlowValues("for (int i = 0; i < 2; i++) { if (Particles.Age > i) { float t = "
                         "rand(1.0, 1, 2, 3); } } Out = rand(1.0, 1, 2, 3);",
                         {first, second, third, third}));
}

TEST(PlumeCompiler_CodeFlowIfErrors) {
    using Code = PlumeCompileMessageCode;
    // 조건은 스칼라다.
    CHECK(CodeFlowErrorIs("float2 v = 1; if (v) Out = 1;", Code::CodeTypeMismatch, "v", 1, 19));
    // 이항 조건은 연산자 자리다(삼항 결함과 같다).
    CHECK(CodeFlowErrorIs("float2 a = 1; float2 b = 2; if (a > b) Out = 1;", Code::CodeTypeMismatch,
                          ">", 1, 35));
    // 두 쪽 결함을 모두 알린다.
    {
        ScriptEnv env;
        const PlumeCompiledScript compiled =
            CodeFlowCompile(env, "if (Particles.Age > 1) Out = nope1; else Out = nope2;");
        CHECK(!compiled.succeeded);
        CHECK(CountMessages(compiled, Code::CodeUnknownName) == 2);
    }

    // 조건 결함이어도 두 쪽을 검사한다.
    ScriptEnv env;
    const PlumeCompiledScript compiled =
        CodeFlowCompile(env, "if (nope) Out = nope1; else Out = nope2;");
    CHECK(!compiled.succeeded);
    CHECK(CountMessages(compiled, Code::CodeUnknownName) == 3);
}

TEST(PlumeCompiler_CodeFlowFor) {
    CHECK(
        CodeFlowValues("float s = 0; for (int i = 0; i < 4; i++) s += i; Out = s;", {6, 6, 6, 6}));
    // 거꾸로·index.
    CHECK(CodeFlowValues("float4 v = float4(1, 2, 3, 4); float s = 0; for (int i = 3; i >= 0; "
                         "i--) { s = s * 10 + v[i]; } Out = s;",
                         {4321, 4321, 4321, 4321}));
    // += 걸음·<=·!=·> 비교·--i.
    CHECK(CodeFlowValues("float s = 0; for (int i = 1; i <= 10; i += 3) s += i; Out = s;",
                         {22, 22, 22, 22}));
    CHECK(CodeFlowValues("float s = 0; for (int i = 0; i != 6; i += 2) s += i; Out = s;",
                         {6, 6, 6, 6}));
    CHECK(CodeFlowValues("float s = 0; for (int i = 5; i > 0; i -= 2) s += i; Out = s;",
                         {9, 9, 9, 9}));
    CHECK(
        CodeFlowValues("float s = 0; for (int i = 3; i > 0; --i) s += i; Out = s;", {6, 6, 6, 6}));
    // const 상한과 중첩 루프.
    CHECK(
        CodeFlowValues("const int n = 3; float s = 0; for (int i = 0; i < n; ++i) s += 1; Out = s;",
                       {3, 3, 3, 3}));
    CHECK(CodeFlowValues(
        "float s = 0; for (int i = 0; i < 3; i++) for (int j = 0; j < 2; j++) s += i * j; Out = s;",
        {3, 3, 3, 3}));
    // 상한 256 반복은 받는다.
    CHECK(CodeFlowValues("float s = 0; for (int i = 0; i < 256; i++) s += 1; Out = s;",
                         {256, 256, 256, 256}));
    // 루프 안 if와 맵 쓰기.
    CHECK(
        CodeFlowValues("for (int i = 0; i < 3; i++) { if (Particles.Age > i) Particles.Age += 1; } "
                       "Out = Particles.Age;",
                       {0, 4, 5, 6}, true));
    // 몸의 선언은 반복마다 새로다.
    CHECK(
        CodeFlowValues("float s = 0; for (int i = 0; i < 3; i++) { float t = i; s += t; } Out = s;",
                       {3, 3, 3, 3}));
    // VM 정수 감김으로 끝나는 루프는 감김까지 돈다(2147483600..2147483647).
    CHECK(CodeFlowValues("float s = 0; for (int i = 2147483600; i > 0; i += 1) s += 1; Out = s;",
                         {48, 48, 48, 48}));
    // 중첩 곱이 상한(256)이면 받는다.
    CHECK(CodeFlowValues("float s = 0; for (int i = 0; i < 16; i++) for (int j = 0; j < 16; j++) "
                         "s += 1; Out = s;",
                         {256, 256, 256, 256}));
}

TEST(PlumeCompiler_CodeFlowForGolden) {
    // 펼친 몸은 반복마다 상수 루프 변수로 접힌다.
    CHECK(CodeFlowIrIs("float s = 0; for (int i = 0; i < 2; i++) s += i; Out = s;",
                       "dataset 0 in f5 i0 h0 out f5 i0 h0\n"
                       "%0 = bool const true\n"
                       "acquireindex 0 %0\n"
                       "%2 = float input 0 float 0\n"
                       "output 0 float 0 %2\n"
                       "%4 = float input 0 float 1\n"
                       "%5 = float input 0 float 2\n"
                       "%6 = float input 0 float 3\n"
                       "output 0 float 1 %4\n"
                       "output 0 float 2 %5\n"
                       "output 0 float 3 %6\n"
                       "%10 = float const 1\n"
                       "output 0 float 4 %10\n"));
}

TEST(PlumeCompiler_CodeFlowForZeroAndRepeats) {
    using Code = PlumeCompileMessageCode;
    // 0번 반복 몸은 낮추되 결과를 버린다(지역·seed 호출 번호).
    CHECK(CodeFlowValues("float s = 1; for (int i = 0; i < 0; i++) s = 5; Out = s;", {1, 1, 1, 1}));
    const float first = CodeFlowOut("Out = rand(1.0, 1, 2, 3);", 0);
    CHECK(CodeFlowValues("for (int i = 0; i < 0; i++) Out = rand(1.0, 1, 2, 3); "
                         "Out = rand(1.0, 1, 2, 3);",
                         {first, first, first, first}));
    CHECK(CodeFlowValues("for (int i = 0; i < 0; i++) Particles.Age = 9; Out = Particles.Age;",
                         {0, 1, 2, 3}, true, "Particles.Age", 0, {0, 1, 2, 3}));
    // 0번 반복 몸의 결함도 알린다(HLSL과 같다).
    CHECK(CodeFlowErrorIs("for (int i = 0; i < 0; i++) Out = nope;", Code::CodeUnknownName, "nope",
                          1, 35));
    // 0번 반복 몸 안의 루프 상한과 if 맵 쓰기 되돌림.
    CHECK(CodeFlowErrorIs("for (int i = 0; i < 0; i++) for (int j = 0; j < 1000; j++) Out = 1;",
                          Code::CodeLoopLimit, "1000", 1, 29));
    CHECK(CodeFlowValues("for (int i = 0; i < 0; i++) { if (Particles.Age > 1) Particles.Age = 9; "
                         "} Out = Particles.Age;",
                         {0, 1, 2, 3}, true, "Particles.Age", 0, {0, 1, 2, 3}));
    // 반복마다 같은 Warning은 하나다.
    {
        ScriptEnv env;
        const PlumeCompiledScript compiled = CodeFlowCompile(
            env, "float s = 0; for (int i = 0; i < 3; i++) { float2 t = float3(1, 2, 3); s += t.x; "
                 "} Out = s;");
        CHECK(compiled.succeeded);
        CHECK(compiled.messages.Size() == 1);
        CHECK(CountMessages(compiled, Code::CodeImplicitTruncation) == 1);
    }

    // 나중에 자리가 붙는 맵 규칙 메시지도 하나다(앞서 실패한 노드는 반복을 끊지 않는다).
    {
        ScriptEnv env;
        const PlumeCompiledScript compiled = CodeFlowCompile(
            env, "float y = nope; for (int i = 0; i < 3; i++) Engine.DeltaTime = 1.0; Out = 0;",
            true);
        CHECK(!compiled.succeeded);
        CHECK(compiled.messages.Size() == 2);
        CHECK(CountMessages(compiled, Code::ExternalConstantWrite) == 1);
    }

    // 반복 k > 1에서 처음 실패하면 알린다(i = 4 index).
    ScriptEnv env;
    const PlumeCompiledScript compiled = CodeFlowCompile(
        env, "float4 v = 1; float s = 0; for (int i = 0; i < 6; i++) s += v[i]; Out = s;");
    CHECK(!compiled.succeeded);
    CHECK(compiled.messages.Size() == 1);
    CHECK(CountMessages(compiled, Code::CodeTypeMismatch) == 1);
}

TEST(PlumeCompiler_CodeFlowForErrors) {
    using Code = PlumeCompileMessageCode;
    // 초기는 int 선언자 하나다.
    CHECK(CodeFlowErrorIs("int i = 0; for (i = 0; i < 4; i++) Out = 1;", Code::CodeLoopNotConstant,
                          "for", 1, 17));
    CHECK(CodeFlowErrorIs("for (float i = 0; i < 4; i++) Out = 1;", Code::CodeLoopNotConstant, "i",
                          1, 6));
    CHECK(CodeFlowErrorIs("for (const int i = 0; i < 4; i++) Out = 1;", Code::CodeLoopNotConstant,
                          "i", 1, 6));
    CHECK(CodeFlowErrorIs("for (int i = (int)Particles.Age; i < 4; i++) Out = 1;",
                          Code::CodeLoopNotConstant, "i", 1, 6));
    CHECK(CodeFlowErrorIs("for (; ; ) Out = 1;", Code::CodeLoopNotConstant, "for", 1, 1));
    // 조건·갱신 꼴과 상수.
    CHECK(CodeFlowErrorIs("for (int i = 0; i < Particles.Age; i++) Out = 1;",
                          Code::CodeLoopNotConstant, "i", 1, 17));
    CHECK(CodeFlowErrorIs("for (int i = 0; i < i + 1; i++) Out = 1;", Code::CodeLoopNotConstant,
                          "i", 1, 17));
    CHECK(CodeFlowErrorIs("for (int i = 0; 4 > i; i++) Out = 1;", Code::CodeLoopNotConstant, "i", 1,
                          17));
    CHECK(CodeFlowErrorIs("for (int i = 0; i == 4; i++) Out = 1;", Code::CodeLoopNotConstant, "i",
                          1, 17));
    CHECK(CodeFlowErrorIs("for (int i = 0; i < 4; i *= 2) Out = 1;", Code::CodeLoopNotConstant, "i",
                          1, 24));
    CHECK(
        CodeFlowErrorIs("for (int i = 0; i < 4;) Out = 1;", Code::CodeLoopNotConstant, "i", 1, 1));
    // 몸에서 루프 변수에 대입할 수 없다(한 번만 알린다).
    CHECK(CodeFlowErrorIs("for (int i = 0; i < 4; i++) { i = 2; }", Code::CodeLoopNotConstant, "i",
                          1, 31));
    // 반복 수 상한.
    CHECK(CodeFlowErrorIs("for (int i = 0; i < 1000; i++) Out = 1;", Code::CodeLoopLimit, "1000", 1,
                          1));
    CHECK(CodeFlowErrorIs("for (int i = 0; i <= 256; i++) Out = 1;", Code::CodeLoopLimit, "257", 1,
                          1));
    CHECK(CodeFlowErrorIs("for (int i = 0; i < 10; i--) Out = 1;", Code::CodeLoopLimit, "unbounded",
                          1, 1));
    CHECK(CodeFlowErrorIs("for (int i = 0; i != 5; i += 2) Out = 1;", Code::CodeLoopLimit,
                          "unbounded", 1, 1));
    CHECK(CodeFlowErrorIs("for (int i = 0; i < 4; i += 0) Out = 1;", Code::CodeLoopLimit,
                          "unbounded", 1, 1));
    // 거꾸로 비교의 정확한 수.
    CHECK(CodeFlowErrorIs("for (int i = 1000; i > 0; i--) Out = 1;", Code::CodeLoopLimit, "1000", 1,
                          1));
    CHECK(CodeFlowErrorIs("for (int i = 300; i >= 0; i -= 1) Out = 1;", Code::CodeLoopLimit, "301",
                          1, 1));
    // 중첩 상한은 바깥 반복 수를 곱한 수다(자리는 안쪽 for).
    CHECK(CodeFlowErrorIs("for (int i = 0; i < 16; i++) for (int j = 0; j < 17; j++) Out = 1;",
                          Code::CodeLoopLimit, "272", 1, 30));
    CHECK(CodeFlowErrorIs("for (int i = 0; i < 4; i++) for (int j = 0; j < 1000; j++) Out = 1;",
                          Code::CodeLoopLimit, "4000", 1, 29));
    // 몸에서 증감·복합 대입도 루프 변수 쓰기다.
    CHECK(CodeFlowErrorIs("for (int i = 0; i < 4; i++) { i++; }", Code::CodeLoopNotConstant, "i", 1,
                          31));
    CHECK(CodeFlowErrorIs("for (int i = 0; i < 4; i++) { i += 1; }", Code::CodeLoopNotConstant, "i",
                          1, 31));
    // 선언자 둘은 받지 않는다.
    CHECK(CodeFlowErrorIs("for (int i = 0, j = 0; i < 4; i++) Out = 1;", Code::CodeLoopNotConstant,
                          "i", 1, 6));
    // 루프 변수는 루프 뒤에 없다.
    CHECK(CodeFlowErrorIs("for (int i = 0; i < 2; i++) { } Out = i;", Code::CodeUnknownName, "i", 1,
                          39));
    // 몸 가장 바깥의 같은 이름 선언은 중복이다(DXC redefinition).
    CHECK(CodeFlowErrorIs("for (int i = 0; i < 4; i++) { int i = 7; Out = i; }",
                          Code::CodeDuplicateName, "i", 1, 35));
    // 초기 식의 이름은 새 루프 변수다(상수가 아니다).
    CHECK(CodeFlowErrorIs("const int i = 3; for (int i = i + 1; i < 8; i++) Out = 1;",
                          Code::CodeLoopNotConstant, "i", 1, 23));
    // 머리가 실패해도 몸 결함을 알린다.
    ScriptEnv env;
    const PlumeCompiledScript compiled =
        CodeFlowCompile(env, "for (int i = 0; i < Particles.Age; i++) Out = nope;");
    CHECK(!compiled.succeeded);
    CHECK(compiled.messages.Size() == 2);
    CHECK(CountMessages(compiled, Code::CodeLoopNotConstant) == 1);
    CHECK(CountMessages(compiled, Code::CodeUnknownName) == 1);
}

} // namespace rocks::plume_compiler_test
