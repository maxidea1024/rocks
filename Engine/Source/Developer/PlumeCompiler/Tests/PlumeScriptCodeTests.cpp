#include <PlumeTestFixtures/PlumeScriptOpTestEnv.h>

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Math/Float16.h>
#include <Plume/PlumeTypeRegistry.h>
#include <PlumeSchema/PlumeCustomCodeNodeProperties.generated.h>

#include <stdio.h>
#include <TestSupport/Test.h>

// Plume 코드 노드 낮추기 시험이다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.9-OptimizeAndCode.ko.md PU4d4a, 06.12.10절 PU4d4 목록): HLSL 뜻 golden(산술·변환·비교·
// bit·삼항·복합 대입), 그래프 연산과 같은 bit, 벡터·행렬·swizzle·index, 핀 타입·사본·출력 0·범위,
// 식 꼴, 메시지 위치(연산 결함은 기호 자리).
namespace rocks::plume_compiler_test {

namespace {

constexpr usize LowerRows = 2;
constexpr uint32 LowerBoolTrue = 0xFFFFFFFFu;
constexpr uint32 LowerLongTerms = 5000;
constexpr uint32 LowerRuntimeTerms = 2000;
constexpr float LowerInputA = 2.5f;
constexpr int32 LowerInputI = 6;

Guid LowerNodeAdd(ScriptEnv& env, ScriptDoc& doc, StringView code,
                  std::initializer_list<ScriptPin> inputs, std::initializer_list<ScriptPin> outputs,
                  bool expression = false, bool gpuOnly = false) noexcept {
    PlumeCustomCodeNodeProperties properties(env.allocator);
    Need(properties.code.TryAssign(code).IsOk(), "code text failed");
    properties.expression = expression;
    properties.gpuOnly = gpuOnly;
    env.Pins(properties.inputs, inputs);
    env.Pins(properties.outputs, outputs);
    return doc.Add(PlumeNodeKind::CustomCode, properties);
}

// map → set(Particles.Out ← node.pin) → output(갱신)으로 컴파일한다.
PlumeCompiledScript LowerCompileInto(ScriptDoc& doc, Guid node, StringView type,
                                     StringView pin = "Out") noexcept {
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid set = doc.MapSet({{"Particles.Out", type}});
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(map, "Output", set, "Source");
    doc.Connect(node, pin, set, "Particles.Out");
    doc.Connect(set, "Dest", output, "Source");
    return doc.Compile(output, PlumeScriptRole::ParticleUpdate);
}

void LowerPrintMessages(StringView code, const PlumeCompiledScript& compiled) noexcept {
    fprintf(stderr, "code: %.*s\n", static_cast<int>(code.ByteCount()), code.Data());
    for (const PlumeCompileMessage& message : compiled.messages) {
        fprintf(stderr, "  message %u \"%.*s\" @%u:%u\n", static_cast<uint32>(message.code),
                static_cast<int>(message.subject.View().ByteCount()), message.subject.View().Data(),
                message.line, message.column);
    }
}

// 출력 Out(type)이 하나인 코드 몸을 컴파일·1행 실행해 Particles.Out 성분 bit를 돌려준다.
// 컴파일이 실패하거나 메시지가 있으면(expectWarning이 아니면) 실패를 남기고 0이다.
uint32 LowerBits(StringView code, StringView type, uint32 component,
                 bool expectWarning = false) noexcept {
    ScriptEnv env;
    ScriptDoc doc(env);
    const Guid node = LowerNodeAdd(env, doc, code, {}, {{"Out", type}});
    const PlumeCompiledScript compiled = LowerCompileInto(doc, node, type);
    const bool clean = compiled.succeeded && (compiled.messages.IsEmpty() || expectWarning);
    if (!clean) {
        LowerPrintMessages(code, compiled);
        CHECK(clean);
        return 0;
    }

    ScriptRun run(compiled, LowerRows);
    run.Execute();
    const PlumeDataSetVariable variable = run.Variable("Particles.Out");
    const bool integer = type == "int" || type == "bool";
    return integer ? run.data.intOut[variable.int32Start + component][0]
                   : run.data.floatOut[variable.floatStart + component][0];
}

float LowerFloat(StringView code, StringView type = "float", uint32 component = 0) noexcept {
    return platform::BitCast<float>(LowerBits(code, type, component));
}

int32 LowerInt(StringView code) noexcept {
    return static_cast<int32>(LowerBits(code, "int", 0));
}

bool LowerBool(StringView code) noexcept {
    const uint32 bits = LowerBits(code, "bool", 0);
    CHECK((bits == 0 || bits == LowerBoolTrue));
    return bits == LowerBoolTrue;
}

bool LowerVector(StringView code, std::initializer_list<float> expected,
                 StringView type = "vec3") noexcept {
    uint32 component = 0;
    bool same = true;
    for (const float value : expected) {
        const float actual = LowerFloat(code, type, component++);
        if (actual != value) {
            fprintf(stderr, "code %.*s component %u: %g != %g\n",
                    static_cast<int>(code.ByteCount()), code.Data(), component - 1,
                    static_cast<double>(actual), static_cast<double>(value));
            same = false;
        }
    }

    return same;
}

// 메시지가 정확히 하나이고 그 code·subject·위치인가(아니면 실제를 stderr에 찍는다).
bool LowerOnlyMessage(const PlumeCompiledScript& compiled, StringView code,
                      PlumeCompileMessageCode expected, StringView subject, uint32 line,
                      uint32 column) noexcept {
    const bool same = compiled.messages.Size() == 1 && compiled.messages[0].code == expected &&
                      compiled.messages[0].subject.View() == subject &&
                      compiled.messages[0].line == line && compiled.messages[0].column == column;
    if (!same) {
        LowerPrintMessages(code, compiled);
    }

    return same;
}

// 출력 Out(type) 하나인 코드 몸의 메시지가 하나이고 그것인가.
bool LowerErrorIs(StringView code, PlumeCompileMessageCode expected, StringView subject,
                  uint32 line, uint32 column, StringView type = "float") noexcept {
    ScriptEnv env;
    ScriptDoc doc(env);
    const Guid node = LowerNodeAdd(env, doc, code, {}, {{"Out", type}});
    const PlumeCompiledScript compiled = LowerCompileInto(doc, node, type);
    const bool severityOk = PlumeCompileMessageSeverity(expected) == PlumeCompileSeverity::Warning
                                ? compiled.succeeded
                                : !compiled.succeeded;
    return severityOk && LowerOnlyMessage(compiled, code, expected, subject, line, column);
}

constexpr StringView LowerEnumName = "PlumeCompilerTestCodeEnum";
constexpr int32 LowerEnumMiddle = 5;
constexpr int32 LowerEnumHigh = 9;
constexpr int32 LowerStaticInput = 7;
// Warning code 수다(StaticSwitchOutOfRange, 위치 검사 아홉, CodeImplicitTruncation,
// InvalidWriteNamespace, DuplicateOutputNode, 결합 넷, DefaultPinLinkIgnored, EventSourceDisabled,
// EmitterOrderCycle, StaticVariableScriptsDiffer, ScriptDeprecated).
constexpr uint32 LowerWarningCodes = 23;
constexpr usize LowerVectorComponents = 3;
constexpr uint32 LowerMatrixComponents = 16;
constexpr uint32 LowerVec4Components = 4;
// 행렬 마지막 행 첫 성분 자리다(m[3].x).
constexpr uint32 LowerMatrixLastRow = 12;
constexpr StringView LowerOpPins[] = {"A", "B", "C", "D"};
constexpr usize LowerOpMaxArgs = 4;
// seed 난수 기준 구현 상수다(UE NiagaraEmitterInstanceShader.usf rand3).
constexpr uint32 LowerRandMultiplier = 1664525u;
constexpr uint32 LowerRandIncrement = 1013904223u;
constexpr uint32 LowerRandRounds = 2;
constexpr uint32 LowerRandSeedShift = 16;
constexpr uint32 LowerRandMantissaShift = 8;
constexpr uint32 LowerRandMantissaMask = 0x00FFFFFFu;
constexpr float LowerRandScale = 1.0f / 16777216.0f;
constexpr int32 LowerSeed1 = 7;
constexpr int32 LowerSeed2 = -11;
constexpr int32 LowerSeed3 = 13;
// 시험에서 만든 코드 원문 버퍼 크기다.
constexpr usize LowerCodeTextBytes = 96;
// 근사 비교 허용 오차다(삼각 함수 golden).
constexpr float LowerTolerance = 1.0e-6f;

// 그래프 연산 노드 하나와 같은 뜻의 코드다(입력 A·B·C는 User.In0·In1·In2 uniform).
struct LowerOpCase {
    StringView op;
    StringView code;
    OpTestArg args[LowerOpMaxArgs];
    usize argCount;
    StringView result;
};

// actual이 expected와 허용 오차 안인가.
bool LowerNear(float actual, float expected) noexcept {
    const float difference = actual > expected ? actual - expected : expected - actual;
    if (difference >= LowerTolerance) {
        fprintf(stderr, "%.9g is not near %.9g\n", static_cast<double>(actual),
                static_cast<double>(expected));
        return false;
    }

    return true;
}

// 결과 타입의 성분 수다.
usize LowerTypeComponents(StringView type) noexcept {
    if (type == "vec2") {
        return 2;
    }

    if (type == "vec3") {
        return LowerVectorComponents;
    }

    if (type == "vec4") {
        return LowerVec4Components;
    }

    return type == "matrix" ? LowerMatrixComponents : 1;
}

// UE rand3(int3(s1, s2, c | (s3 << 16))).x 기준 구현이다(정수 감김).
float LowerRand3X(int32 counter, int32 seed1 = LowerSeed1, int32 seed2 = LowerSeed2,
                  int32 seed3 = LowerSeed3) noexcept {
    const auto lcg = [](int32 seed) {
        return static_cast<uint32>(seed) * LowerRandMultiplier + LowerRandIncrement;
    };

    uint32 v[3] = {lcg(seed1), lcg(seed2),
                   lcg(static_cast<int32>(static_cast<uint32>(counter) |
                                          (static_cast<uint32>(seed3) << LowerRandSeedShift)))};
    for (uint32 round = 0; round < LowerRandRounds; ++round) {
        v[0] += v[1] * v[2];
        v[1] += v[2] * v[0];
        v[2] += v[0] * v[1];
    }

    return static_cast<float>((v[0] >> LowerRandMantissaShift) & LowerRandMantissaMask) *
           LowerRandScale;
}

// 연산 노드 그래프와 코드 노드 그래프를 같은 uniform으로 실행해 결과 bit가 같은지 본다.
// 더한 입력 핀 타입은 addedType이다(Hash 셋째 입력부터 int).
bool LowerSameAsGraph(const LowerOpCase& entry, StringView addedType = "genericNumeric") noexcept {
    const Span<const OpTestArg> args(entry.args, entry.argCount);
    const usize count = LowerTypeComponents(entry.result);
    const bool integer = entry.result == "int" || entry.result == "bool";
    uint32 graphBits[OpTestMaxComponents] = {};
    {
        ScriptEnv env;
        ScriptDoc doc(env);
        const PlumeCompiledScript compiled =
            OpTestCompile(env, doc, entry.op, args, entry.result, addedType);
        if (!compiled.succeeded) {
            LowerPrintMessages(entry.op, compiled);
            return false;
        }

        OpTestRun run(compiled, args);
        for (usize component = 0; component < count; ++component) {
            const uint32 index = static_cast<uint32>(component);
            graphBits[component] = integer ? static_cast<uint32>(run.Int(index)) : run.Bits(index);
        }
    }

    ScriptEnv env;
    ScriptDoc doc(env);
    Guid node;
    if (entry.argCount == 1) {
        node = LowerNodeAdd(env, doc, entry.code, {{"A", entry.args[0].type}},
                            {{"Out", entry.result}});
    } else if (entry.argCount == 2) {
        node = LowerNodeAdd(env, doc, entry.code,
                            {{"A", entry.args[0].type}, {"B", entry.args[1].type}},
                            {{"Out", entry.result}});
    } else if (entry.argCount == 3) {
        node = LowerNodeAdd(
            env, doc, entry.code,
            {{"A", entry.args[0].type}, {"B", entry.args[1].type}, {"C", entry.args[2].type}},
            {{"Out", entry.result}});
    } else {
        node = LowerNodeAdd(env, doc, entry.code,
                            {{"A", entry.args[0].type},
                             {"B", entry.args[1].type},
                             {"C", entry.args[2].type},
                             {"D", entry.args[3].type}},
                            {{"Out", entry.result}});
    }

    for (usize index = 0; index < entry.argCount; ++index) {
        const Guid input =
            doc.Input(OpTestInputNames[index], entry.args[index].type, PlumeInputUsage::Parameter);
        doc.Connect(input, "Output", node, LowerOpPins[index]);
    }

    const Guid output = OpTestWriteResult(doc, node, "Out", entry.result);
    const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::ParticleUpdate);
    if (!compiled.succeeded || !compiled.messages.IsEmpty()) {
        LowerPrintMessages(entry.code, compiled);
        return false;
    }

    OpTestRun run(compiled, args);
    bool same = true;
    for (usize component = 0; component < count; ++component) {
        const uint32 index = static_cast<uint32>(component);
        const uint32 bits = integer ? static_cast<uint32>(run.Int(index)) : run.Bits(index);
        if (bits != graphBits[component]) {
            fprintf(stderr, "%.*s vs %.*s component %u: 0x%08x != 0x%08x\n",
                    static_cast<int>(entry.code.ByteCount()), entry.code.Data(),
                    static_cast<int>(entry.op.ByteCount()), entry.op.Data(), index, bits,
                    graphBits[component]);
            same = false;
        }
    }

    return same;
}

// 코드 노드 출력 Out을 Particles.Out(type)에 써서 컴파일한다(실패·메시지는 stderr에 찍는다).
PlumeCompiledScript LowerCompileNode(ScriptDoc& doc, Guid node, StringView type) noexcept {
    PlumeCompiledScript compiled = LowerCompileInto(doc, node, type);
    if (!compiled.succeeded || !compiled.messages.IsEmpty()) {
        LowerPrintMessages("(pin types)", compiled);
    }

    return compiled;
}

// half 핀 저장 값 byte다(성분마다 half 2 byte).
Array<uint8> LowerHalfBytes(std::initializer_list<float> values) noexcept {
    Array<uint8> bytes(TestAllocator());
    for (const float value : values) {
        const uint16 bits = Float16::FromFloat(value).bits;
        const uint8* raw = reinterpret_cast<const uint8*>(&bits);
        Need(static_cast<bool>(bytes.TryAppend(Span<const uint8>(raw, sizeof(bits)))),
             "half bytes failed");
    }

    return bytes;
}

void LowerEnumType() noexcept {
    const PlumeEnumValue values[] = {
        {"Low", 0}, {"Middle", LowerEnumMiddle}, {"High", LowerEnumHigh}};
    auto registered = PlumeTypeRegistry::RegisterEnum(LowerEnumName, values);
    Need(static_cast<bool>(registered), "Plume code test enum was not registered");
}

} // namespace

TEST(PlumeCompiler_CodeArithmeticGolden) {
    // HLSL 뜻: 정수 나머지는 0 쪽 버림, 0으로 나누면 VM divi(0)라 나머지는 a다.
    CHECK(LowerInt("Out = -7 % 3;") == -1);
    CHECK(LowerInt("Out = 7 % -3;") == 1);
    CHECK(LowerInt("Out = 7 % 0;") == 7);
    CHECK(LowerInt("Out = 7 / 0;") == 0);
    CHECK(LowerInt("Out = -2147483648 / -1;") == NumericLimits<int32>::Max());
    CHECK(LowerInt("int a = -7; int b = 3; Out = a % b;") == -1);
    CHECK(LowerInt("int a = 7; int b = 0; Out = a % b;") == 7);
    CHECK(LowerFloat("Out = 1 / 2;") == 0.0f);
    CHECK(LowerFloat("Out = 1.0 / 2;") == 0.5f);
    CHECK(LowerFloat("Out = 7.5 % 2;") == 1.5f);
    CHECK(LowerFloat("Out = 2 + 3 * 4 - 6 / 2;") == 11.0f);
    CHECK(LowerFloat("Out = (2 + 3) * 4;") == 20.0f);
    CHECK(LowerInt("Out = true + true;") == 2);
    CHECK(LowerInt("Out = -true;") == -1);
    CHECK(LowerInt("Out = +true;") == 1);
    // 정수 wrap(VM addi·muli).
    CHECK(LowerInt("Out = 2147483647 + 1;") == NumericLimits<int32>::Min());
    CHECK(LowerInt("int a = 2147483647; Out = a + 1;") == NumericLimits<int32>::Min());
}

TEST(PlumeCompiler_CodeConversionGolden) {
    // bool로는 0이 아니면 참(음수도 참 — 그래프 핀 a > 0과 다르다, PUD76).
    CHECK(LowerBool("Out = bool(-1.0);"));
    CHECK(LowerBool("Out = -0.5;"));
    CHECK(!LowerBool("Out = !(-1);"));
    CHECK(LowerBool("Out = !0;"));
    CHECK(!LowerBool("Out = 0.0;"));
    CHECK(LowerBool("Out = (bool)-3;"));
    // float → int는 0 쪽 버림이다.
    CHECK(LowerInt("Out = 3.9;") == 3);
    CHECK(LowerInt("Out = -3.9;") == -3);
    CHECK(LowerInt("Out = (int)-2.5;") == -2);
    CHECK(LowerInt("Out = int(2.5) + 1;") == 3);
    CHECK(LowerFloat("Out = (float)7 / 2;") == 3.5f);
    CHECK(LowerFloat("Out = true;") == 1.0f);
    CHECK(LowerFloat("Out = 1.5 > 1 && 2 < 3;") == 1.0f);
    CHECK(LowerFloat("Out = 1 == 1.0;") == 1.0f);
    CHECK(LowerFloat("Out = true == 1;") == 1.0f);
    CHECK(LowerFloat("Out = 0.5h + 1.0f;") == 1.5f);
}

TEST(PlumeCompiler_CodeBitAndCompareGolden) {
    CHECK(LowerInt("Out = 5 & 3 | 8 ^ 1;") == 9);
    CHECK(LowerInt("Out = ~0;") == -1);
    CHECK(LowerInt("Out = -8 >> 1;") == -4);
    CHECK(LowerInt("Out = 1 << 33;") == 2);
    CHECK(LowerInt("Out = 0x7FFFFFFF ^ -1;") == NumericLimits<int32>::Min());
    CHECK(LowerInt("Out = true & 3;") == 1);
    CHECK(LowerBool("Out = 2 < 3 == true;"));
    CHECK(LowerBool("Out = -1 < 0;"));
    CHECK(!LowerBool("Out = 1.5 >= 2;"));
    CHECK(LowerBool("Out = 2 != 3 || false;"));
    CHECK(!LowerBool("Out = true && 0.0;"));
}

TEST(PlumeCompiler_CodeConditionalAndCompound) {
    CHECK(LowerFloat("Out = true ? 1.5 : 2;") == 1.5f);
    CHECK(LowerFloat("Out = 0 ? 1.5 : 2;") == 2.0f);
    CHECK(LowerFloat("Out = -2 ? 1 : 2;") == 1.0f);
    CHECK(LowerFloat("Out = 1 > 2 ? 1 : 2 > 1 ? 3 : 4;") == 3.0f);
    CHECK(LowerVector("Out = bool3(true, false, true) ? float3(1, 2, 3) : 9;", {1.0f, 9.0f, 3.0f}));
    CHECK(LowerFloat("float a = 2; a += 3; a *= 2; a -= 1; a /= 3; Out = a;") == 3.0f);
    CHECK(LowerInt("int i = 5; i++; ++i; i--; i %= 4; i <<= 2; i |= 1; i ^= 3; i &= 14; "
                   "i >>= 1; --i; Out = i;") == 4);
    CHECK(LowerFloat("float a = 1; a++; Out = a;") == 2.0f);
    CHECK(LowerInt("int i = 7; i /= 2.5; Out = i;") == 2);
    CHECK(LowerVector("float3 v = 1; v *= float3(1, 2, 3); v.y += 10; Out = v;",
                      {1.0f, 12.0f, 3.0f}));
}

TEST(PlumeCompiler_CodeVectorsAndSwizzles) {
    CHECK(LowerVector("float3 a = float3(1, 2, 3); Out = a.zyx * 2;", {6.0f, 4.0f, 2.0f}));
    CHECK(LowerVector("Out = float3(1, 2, 3).xxy + 1;", {2.0f, 2.0f, 3.0f}));
    CHECK(LowerVector("float3 a = 0; a.xz = float2(4, 5); a[1] = 7; Out = a;", {4.0f, 7.0f, 5.0f}));
    CHECK(LowerVector("Out = 2;", {2.0f, 2.0f, 2.0f}));
    CHECK(LowerVector("float4 c = float4(1, 2, 3, 4); Out = c.bgr;", {3.0f, 2.0f, 1.0f}));
    CHECK(LowerVector("float s = 3; Out = s.xxx;", {3.0f, 3.0f, 3.0f}));
    CHECK(LowerVector("Out = float3(float2(1, 2), 3);", {1.0f, 2.0f, 3.0f}));
    CHECK(LowerVector("int3 i = int3(1, 2, 3); Out = i / 2;", {0.0f, 1.0f, 1.0f}));
    CHECK(LowerVector("Out = -float3(1, -2, 3);", {-1.0f, 2.0f, -3.0f}));
    CHECK(LowerVector("float3 a = float3(1, 2, 3); a.zx = a.xz; Out = a;", {3.0f, 2.0f, 1.0f}));
    CHECK(LowerVector("const int k = 2; float3 a = float3(1, 2, 3); Out = a[k] + a[k - 2];",
                      {4.0f, 4.0f, 4.0f}));
    CHECK(LowerVector("Out = float3(1, 2, 3) == float3(1, 0, 3);", {1.0f, 0.0f, 1.0f}));
    CHECK(LowerFloat("float3 a = float3(1, 2, 3); Out = a.r + a[2];") == 4.0f);
    CHECK(LowerFloat("Out = float3(1, 2, 3).yz.y;") == 3.0f);
}

TEST(PlumeCompiler_CodeTruncationWarning) {
    // 큰 벡터 → 작은 벡터·스칼라는 앞 성분이고 Warning이다(HLSL X3206). 캐스트는 Warning이 없다.
    CHECK(LowerErrorIs("Out = float4(1, 2, 3, 4);", PlumeCompileMessageCode::CodeImplicitTruncation,
                       "float4", 1, 7, "vec3"));
    CHECK(LowerFloat("Out = (float3)float4(1, 2, 3, 4);", "vec3", 2) == 3.0f);
    CHECK(LowerBits("Out = float4(5, 6, 7, 8);", "vec3", 2, true) == FloatBits(7.0f));
    CHECK(LowerErrorIs("float a = float2(1, 2);", PlumeCompileMessageCode::CodeImplicitTruncation,
                       "float2", 1, 11));
    CHECK(LowerErrorIs("Out = float3(1, 2, 3) + float2(10, 20);",
                       PlumeCompileMessageCode::CodeImplicitTruncation, "+", 1, 23, "vec2"));
    CHECK(LowerBits("float2 v = float3(1, 2, 3) + float2(10, 20); Out = v.y;", "float", 0, true) ==
          FloatBits(22.0f));
    CHECK(LowerErrorIs("float x = 1; x += float3(1, 2, 3);",
                       PlumeCompileMessageCode::CodeImplicitTruncation, "+=", 1, 16));
}

TEST(PlumeCompiler_CodeMatrices) {
    CHECK(LowerVector("float4x4 m = 1; m[2].y = 5; Out = m[2] * m[0];", {1.0f, 5.0f, 1.0f, 1.0f},
                      "vec4"));
    CHECK(
        LowerVector("float4x4 m = float4x4(1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16); "
                    "Out = m[3] + m[1] * 2;",
                    {23.0f, 26.0f, 29.0f, 32.0f}, "vec4"));
    CHECK(LowerVector("float4x4 m = 2; m = m * m + 1; Out = m[1];", {5.0f, 5.0f, 5.0f, 5.0f},
                      "vec4"));
    CHECK(LowerVector("float4x4 m = 0; m[0][3] = 7; Out = (float4)m[0].w;",
                      {7.0f, 7.0f, 7.0f, 7.0f}, "vec4"));
    CHECK(LowerErrorIs("float4x4 m = 0; float3 v = m;", PlumeCompileMessageCode::CodeTypeMismatch,
                       "m", 1, 28));
    CHECK(LowerErrorIs("float4x4 m = 0; Out = m + float3(1, 2, 3);",
                       PlumeCompileMessageCode::CodeTypeMismatch, "+", 1, 25, "vec3"));
    CHECK(LowerErrorIs("float4x4 m = float4(1, 2, 3, 4);",
                       PlumeCompileMessageCode::CodeTypeMismatch, "float4", 1, 14));
    CHECK(LowerErrorIs("float4x4 m = 0; Out = m.x;", PlumeCompileMessageCode::CodeTypeMismatch, "x",
                       1, 25));
    CHECK(LowerErrorIs("float4x4 m = 0; Out = m._m00;", PlumeCompileMessageCode::CodeTypeMismatch,
                       "_m00", 1, 25));
    CHECK(LowerErrorIs("float4x4 m = 0; Out = m[4].x;", PlumeCompileMessageCode::CodeTypeMismatch,
                       "[", 1, 24));
}

TEST(PlumeCompiler_CodeScopesAndPins) {
    CHECK(LowerFloat("float a = 1; { float a = 2; Out = a; }") == 2.0f);
    CHECK(LowerFloat("float a = 1; { float a = 2; } Out = a;") == 1.0f);
    CHECK(LowerFloat("float x = 3; { float y = x + 1; x = y; } Out = x;") == 4.0f);
    CHECK(LowerFloat("float a = 1; float b = a, c = b + 1; Out = c;") == 2.0f);
    // 이름은 제 선언자부터 보인다(HLSL): 오른쪽 a는 아직 값이 없는 새 a(0)다.
    CHECK(LowerFloat("float a = 5; { float a = a + 1; Out = a; }") == 1.0f);
    CHECK(LowerInt("int i = i + 2; Out = i;") == 2);
    CHECK(LowerFloat("float a; int i; bool b; Out = a + i + b;") == 0.0f);
    // 출력 핀은 0에서 시작한다(PUD73).
    CHECK(LowerFloat("Out += 1;") == 1.0f);
    CHECK(LowerFloat("") == 0.0f);
    CHECK(LowerFloat("{ float Out = 3; } Out = Out + 1;") == 1.0f);

    // 입력 핀은 저장 값이고 대입은 지역 사본이다. 출력 핀 둘째는 쓰지 않아도 된다.
    ScriptEnv env;
    ScriptDoc doc(env);
    const Guid node = LowerNodeAdd(env, doc, "A = A * 2; Out = A + B.y + I + Flag; Other = 1;",
                                   {{"A", "float"}, {"B", "vec3"}, {"I", "int"}, {"Flag", "bool"}},
                                   {{"Out", "float"}, {"Other", "int"}});
    doc.SetValue(node, "A", FloatBytes({LowerInputA}));
    doc.SetValue(node, "B", FloatBytes({1.0f, 10.0f, 100.0f}));
    doc.SetValue(node, "I", IntBytes({LowerInputI}));
    doc.SetValue(node, "Flag", IntBytes({-1}));
    const PlumeCompiledScript compiled = LowerCompileInto(doc, node, "float");
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    ScriptRun run(compiled, LowerRows);
    run.Execute();
    for (usize row = 0; row < LowerRows; ++row) {
        CHECK(run.OutFloat("Particles.Out", 0, row) ==
              LowerInputA * 2 + 10.0f + static_cast<float>(LowerInputI) + 1.0f);
    }
}

TEST(PlumeCompiler_CodeMapPassThrough) {
    // 맵 입력은 맵 출력으로 넘어가고, 그 사슬의 앞선 쓰기가 남는다.
    ScriptEnv env;
    ScriptDoc doc(env);
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid first = doc.MapSet({{"Particles.Age", "float"}});
    doc.SetValue(first, "Particles.Age", FloatBytes({4.0f}));
    const Guid node = LowerNodeAdd(env, doc, "Out = 2;", {{"Map", "parameterMap"}},
                                   {{"MapOut", "parameterMap"}, {"Out", "float"}});
    const Guid second = doc.MapSet({{"Particles.Out", "float"}});
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(map, "Output", first, "Source");
    doc.Connect(first, "Dest", node, "Map");
    doc.Connect(node, "MapOut", second, "Source");
    doc.Connect(node, "Out", second, "Particles.Out");
    doc.Connect(second, "Dest", output, "Source");
    const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::ParticleUpdate);
    REQUIRE(compiled.succeeded);
    ScriptRun run(compiled, LowerRows);
    run.Execute();
    CHECK(run.OutFloat("Particles.Age", 0, 0) == 4.0f);
    CHECK(run.OutFloat("Particles.Out", 0, 0) == 2.0f);
}

TEST(PlumeCompiler_CodeExpressionForm) {
    // 식 꼴: 몸은 식 하나이고 출력 핀 타입으로 캐스트한다(Warning 없음).
    struct ExpressionCase {
        StringView code;
        StringView type;
        uint32 bits;
    };

    const ExpressionCase cases[] = {
        {"A * 2 + 1", "float", FloatBits(LowerInputA * 2 + 1)},
        {"2.7", "int", 2},
        {"A > 2", "bool", LowerBoolTrue},
    };
    for (const ExpressionCase& entry : cases) {
        ScriptEnv env;
        ScriptDoc doc(env);
        const Guid node =
            LowerNodeAdd(env, doc, entry.code, {{"Map", "parameterMap"}, {"A", "float"}},
                         {{"Out", entry.type}}, true);
        doc.SetValue(node, "A", FloatBytes({LowerInputA}));
        const PlumeCompiledScript compiled = LowerCompileInto(doc, node, entry.type);
        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        ScriptRun run(compiled, LowerRows);
        run.Execute();
        const PlumeDataSetVariable variable = run.Variable("Particles.Out");
        const uint32 bits = entry.type == "float" ? run.data.floatOut[variable.floatStart][0]
                                                  : run.data.intOut[variable.int32Start][0];
        CHECK(bits == entry.bits);
    }

    {
        ScriptEnv env;
        ScriptDoc doc(env);
        const Guid node = LowerNodeAdd(env, doc, "float4(1, 2, 3, 4)", {{"Map", "parameterMap"}},
                                       {{"Out", "vec3"}}, true);
        const PlumeCompiledScript compiled = LowerCompileInto(doc, node, "vec3");
        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
    }

    // 표지와 몸 꼴이 어긋나면 그 꼴의 파싱 오류다.
    struct MismatchCase {
        StringView code;
        bool expression;
        PlumeCompileMessageCode expected;
        StringView subject;
        uint32 column;
    };

    const MismatchCase mismatches[] = {
        {"Out = 1;", true, PlumeCompileMessageCode::CodeUnsupported, "=", 5},
        {"1;", true, PlumeCompileMessageCode::CodeSyntax, ";", 2},
        {"A + 1", false, PlumeCompileMessageCode::CodeExpressionStatement, "A", 1},
        {"Out = 1", false, PlumeCompileMessageCode::CodeSyntax, "end of code", 8},
    };
    for (const MismatchCase& entry : mismatches) {
        ScriptEnv env;
        ScriptDoc doc(env);
        const Guid node =
            LowerNodeAdd(env, doc, entry.code, {{"Map", "parameterMap"}, {"A", "float"}},
                         {{"Out", "float"}}, entry.expression);
        const PlumeCompiledScript compiled = LowerCompileInto(doc, node, "float");
        CHECK(!compiled.succeeded);
        CHECK(
            LowerOnlyMessage(compiled, entry.code, entry.expected, entry.subject, 1, entry.column));
    }

    // 동적 입력 서명: 출력은 하나, 첫 입력은 맵 핀이다(UE 문구).
    {
        ScriptEnv env;
        ScriptDoc doc(env);
        const Guid node = LowerNodeAdd(env, doc, "1", {{"A", "float"}, {"Map", "parameterMap"}},
                                       {{"Out", "float"}, {"Other", "float"}}, true);
        const PlumeCompiledScript compiled = LowerCompileInto(doc, node, "float");
        CHECK(!compiled.succeeded);
        CHECK(OnlyMessage(compiled, PlumeCompileMessageCode::CustomHlslDynamicInputMissingOutputs,
                          StringView()));
    }

    {
        // 출력은 하나지만 첫 입력이 맵이 아니다. 몸의 결함은 서명 결함 뒤에 보지 않는다(UE).
        ScriptEnv env;
        ScriptDoc doc(env);
        const Guid node = LowerNodeAdd(env, doc, "foo", {{"A", "float"}, {"Map", "parameterMap"}},
                                       {{"Out", "float"}}, true);
        const PlumeCompiledScript compiled = LowerCompileInto(doc, node, "float");
        CHECK(!compiled.succeeded);
        CHECK(OnlyMessage(compiled, PlumeCompileMessageCode::CustomHlslDynamicInputMissingInputs,
                          StringView()));
    }

    {
        // 하나뿐인 출력이 맵이면 식 값을 담을 곳이 없다.
        ScriptEnv env;
        ScriptDoc doc(env);
        const Guid node = LowerNodeAdd(env, doc, "float2(1, 2)", {{"Map", "parameterMap"}},
                                       {{"MapOut", "parameterMap"}}, true);
        const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
        const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
        doc.Connect(map, "Output", node, "Map");
        doc.Connect(node, "MapOut", output, "Source");
        const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::ParticleUpdate);
        CHECK(!compiled.succeeded);
        CHECK(LowerOnlyMessage(compiled, "float2(1, 2)", PlumeCompileMessageCode::CodeTypeMismatch,
                               "float2", 1, 1));
    }
}

TEST(PlumeCompiler_CodeLongExpressions) {
    // 이항 사슬 나무는 깊이가 항 수만큼이다 — 명시 stack이라 stack을 넘지 않는다.
    ScriptEnv env;
    String constant(env.allocator);
    Need(constant.TryAppend("Out = 1").IsOk(), "text failed");
    for (uint32 term = 1; term < LowerLongTerms; ++term) {
        Need(constant.TryAppend(" + 1").IsOk(), "text failed");
    }

    Need(constant.TryAppend(";").IsOk(), "text failed");
    CHECK(LowerInt(constant.View()) == static_cast<int32>(LowerLongTerms));

    String runtime(env.allocator);
    Need(runtime.TryAppend("float x = 1; Out = x").IsOk(), "text failed");
    for (uint32 term = 1; term < LowerRuntimeTerms; ++term) {
        Need(runtime.TryAppend(" + x").IsOk(), "text failed");
    }

    Need(runtime.TryAppend(";").IsOk(), "text failed");
    CHECK(LowerFloat(runtime.View()) == static_cast<float>(LowerRuntimeTerms));
}

TEST(PlumeCompiler_CodeSemanticErrors) {
    using Code = PlumeCompileMessageCode;
    CHECK(LowerErrorIs("Out = foo;", Code::CodeUnknownName, "foo", 1, 7));
    CHECK(LowerErrorIs("Out = foo(1);", Code::CodeUnknownFunction, "foo", 1, 7));
    CHECK(LowerErrorIs("foo = 1;", Code::CodeUnknownName, "foo", 1, 1));
    CHECK(LowerErrorIs("float a; float a;", Code::CodeDuplicateName, "a", 1, 16));
    CHECK(LowerErrorIs("float a, a;", Code::CodeDuplicateName, "a", 1, 10));
    CHECK(LowerErrorIs("float Out = 1;", Code::CodeDuplicateName, "Out", 1, 7));
    CHECK(LowerErrorIs("const float k = 1;\nk = 2;", Code::CodeNotAssignable, "k", 2, 1));
    CHECK(LowerErrorIs("const float k = 1; k++;", Code::CodeNotAssignable, "k", 1, 20));
    CHECK(LowerErrorIs("const int k;", Code::CodeSyntax, "k", 1, 11));
    CHECK(LowerErrorIs("float3 a = 0; a.xx = 1;", Code::CodeNotAssignable, "xx", 1, 17));
    CHECK(LowerErrorIs("float3 a = 0; Out = a.w;", Code::CodeTypeMismatch, "w", 1, 23));
    CHECK(LowerErrorIs("float3 a = 0; Out = a.xg;", Code::CodeSyntax, "xg", 1, 23));
    CHECK(LowerErrorIs("float3 a = 0; Out = a.foo;", Code::CodeTypeMismatch, "foo", 1, 23));
    CHECK(LowerErrorIs("float3 a = 0; Out = a.xyzwx;", Code::CodeTypeMismatch, "xyzwx", 1, 23));
    // index: 실행 int는 받지 않고(CodeUnsupported), int 스칼라가 아니면 타입 결함이다.
    CHECK(LowerErrorIs("float3 a = 0; int i = 1; Out = a[i];", Code::CodeUnsupported, "[", 1, 33));
    CHECK(LowerErrorIs("float3 a = 0; Out = a[3];", Code::CodeTypeMismatch, "[", 1, 22));
    CHECK(LowerErrorIs("float3 a = 0; Out = a[-1];", Code::CodeTypeMismatch, "[", 1, 22));
    CHECK(LowerErrorIs("float s = 1; Out = s[0];", Code::CodeTypeMismatch, "[", 1, 21));
    CHECK(LowerErrorIs("float3 a = 0; a[1.0] = 1;", Code::CodeTypeMismatch, "[", 1, 16));
    CHECK(LowerErrorIs("float3 a = 0; Out = a[true];", Code::CodeTypeMismatch, "[", 1, 22));
    CHECK(
        LowerErrorIs("float3 a = 0; float x = 1; Out = a[x];", Code::CodeTypeMismatch, "[", 1, 35));
    CHECK(LowerErrorIs("Out = float3(1, 2);", Code::CodeArgumentMismatch, "float3", 1, 7));
    CHECK(LowerErrorIs("Out = int2(1, 2, 3);", Code::CodeArgumentMismatch, "int2", 1, 7));
    CHECK(LowerErrorIs("Out = 1.5 & 1;", Code::CodeTypeMismatch, "&", 1, 11));
    CHECK(LowerErrorIs("Out = 1 << 2.0;", Code::CodeTypeMismatch, "<<", 1, 9));
    CHECK(LowerErrorIs("Out = ~1.5;", Code::CodeTypeMismatch, "~", 1, 7));
    CHECK(LowerErrorIs("bool b = true; b++;", Code::CodeTypeMismatch, "++", 1, 17));
    CHECK(LowerErrorIs("bool b = true; ++b;", Code::CodeTypeMismatch, "++", 1, 16));
    CHECK(LowerErrorIs("bool b = true; b += 1;", Code::CodeTypeMismatch, "+=", 1, 18));
    CHECK(LowerErrorIs("float x = 1; x &= 1;", Code::CodeTypeMismatch, "&=", 1, 16));
    CHECK(LowerErrorIs("float4x4 m = 0; Out = true ? m : float3(1, 2, 3);", Code::CodeTypeMismatch,
                       "?", 1, 28));
    CHECK(LowerErrorIs("float2 v = float3(1, 2, 3).xy; float3 w = v;", Code::CodeTypeMismatch, "v",
                       1, 43));
    // 구문 결함은 노드 메시지로 위치와 함께 온다.
    CHECK(LowerErrorIs("Out = ;", Code::CodeSyntax, ";", 1, 7));
    CHECK(LowerErrorIs("x = 1;\n  y = = 2;", Code::CodeUnsupported, "=", 2, 7));
    // 맵 핀이 없는 노드에서 맵 이름은 알 수 없는 이름이다(분기·루프는 CodeFlow 시험).
    CHECK(LowerErrorIs("Out = Particles.Age;", Code::CodeUnknownName, "Particles", 1, 7));
}

TEST(PlumeCompiler_CodeErrorsKeepGoing) {
    // 같은 오류도 위치가 다르면 둘 다 남는다. 오류 값을 쓴 식은 새 메시지를 내지 않는다.
    ScriptEnv env;
    ScriptDoc doc(env);
    const StringView code = "Out = foo + foo;\nfloat a = foo * 2; Out = a + bar;";
    const Guid node = LowerNodeAdd(env, doc, code, {}, {{"Out", "float"}});
    const PlumeCompiledScript compiled = LowerCompileInto(doc, node, "float");
    CHECK(!compiled.succeeded);
    CHECK(CountMessages(compiled, PlumeCompileMessageCode::CodeUnknownName) == 4);
    CHECK(compiled.messages.Size() == 4);
    if (compiled.messages.Size() == 4) {
        CHECK(compiled.messages[1].line == 1);
        CHECK(compiled.messages[1].column == 13);
        CHECK(compiled.messages[2].line == 2);
        CHECK(compiled.messages[2].column == 11);
        CHECK(compiled.messages[3].subject.View() == "bar");
        CHECK(compiled.messages[0].node == node);
    }
}

TEST(PlumeCompiler_CodeNodeErrors) {
    // GPU 전용 원문은 CPU 대상에서 오류다(subject 노드 id).
    {
        ScriptEnv env;
        ScriptDoc doc(env);
        const Guid node = LowerNodeAdd(env, doc, "Out = 1;", {}, {{"Out", "float"}}, false, true);
        const PlumeCompiledScript compiled = LowerCompileInto(doc, node, "float");
        CHECK(!compiled.succeeded);
        REQUIRE(compiled.messages.Size() == 1);
        CHECK(compiled.messages[0].code == PlumeCompileMessageCode::CodeGpuOnly);
        CHECK(compiled.messages[0].node == node);
        StringBuilder<> id(env.allocator);
        Need(static_cast<bool>(id.TryAppendFormat("{}", node)), "id text failed");
        CHECK(compiled.messages[0].subject.View() == id.View());
    }

    // static 출력 핀·받지 않는 핀 타입·맵 핀 둘은 핀 자리 오류다.
    struct PinCase {
        ScriptPin input;
        ScriptPin output;
        PlumeCompileMessageCode expected;
        StringView subject;
        StringView pin;
    };

    const PinCase cases[] = {
        {{"A", "float"},
         {"Flag", "bool", true},
         PlumeCompileMessageCode::CodeUnsupported,
         "Flag",
         "Flag"},
        {{"Id", "id"}, {"Other", "float"}, PlumeCompileMessageCode::UnsupportedType, "id", "Id"},
        {{"A", "float"}, {"OutId", "id"}, PlumeCompileMessageCode::UnsupportedType, "id", "OutId"},
        // 코드에서 부를 수 없는 핀 이름(키워드·타입 낱말·이름이 아닌 글)이다.
        {{"float", "float"},
         {"Other", "float"},
         PlumeCompileMessageCode::CodeSyntax,
         "float",
         "float"},
        {{"if", "float"}, {"Other", "float"}, PlumeCompileMessageCode::CodeSyntax, "if", "if"},
        {{"A", "float"},
         {"My Out", "float"},
         PlumeCompileMessageCode::CodeSyntax,
         "My Out",
         "My Out"},
        {{"Map", "parameterMap"},
         {"Other", "float"},
         PlumeCompileMessageCode::CodeUnsupported,
         "Map2",
         "Map2"},
    };
    for (const PinCase& entry : cases) {
        ScriptEnv env;
        ScriptDoc doc(env);
        const bool twoMaps = entry.subject == "Map2";
        const Guid node = twoMaps
                              ? LowerNodeAdd(env, doc, "Out = 1;",
                                             {{"Map", "parameterMap"}, {"Map2", "parameterMap"}},
                                             {{"Out", "float"}})
                              : LowerNodeAdd(env, doc, "Out = 1;", {entry.input},
                                             {{"Out", "float"}, entry.output});
        const PlumeCompiledScript compiled = LowerCompileInto(doc, node, "float");
        CHECK(!compiled.succeeded);
        REQUIRE(compiled.messages.Size() == 1);
        CHECK(compiled.messages[0].code == entry.expected);
        CHECK(compiled.messages[0].subject.View() == entry.subject);
        CHECK(compiled.messages[0].pin == env.Intern(entry.pin));
        CHECK(compiled.messages[0].line == 0);
    }
}

TEST(PlumeCompiler_CodeMatchesGraphOps) {
    // 같은 연산은 그래프 연산 노드와 같은 bit다(정수 wrap·divi·shift & 31·float div
    // 0·fmod·비교·논리).
    const int32 intMin = NumericLimits<int32>::Min();
    const int32 intMax = NumericLimits<int32>::Max();
    const LowerOpCase cases[] = {
        {"Numeric::Add", "Out = A + B;", {OpTestFloat(1.5f), OpTestFloat(-2.25f)}, 2, "float"},
        {"Numeric::Subtract", "Out = A - B;", {OpTestFloat(1.5f), OpTestFloat(4.0f)}, 2, "float"},
        {"Numeric::Mul", "Out = A * B;", {OpTestFloat(3.0f), OpTestFloat(-0.5f)}, 2, "float"},
        {"Numeric::Div", "Out = A / B;", {OpTestFloat(7.0f), OpTestFloat(2.0f)}, 2, "float"},
        {"Numeric::Div", "Out = A / B;", {OpTestFloat(5.0f), OpTestFloat(0.0f)}, 2, "float"},
        {"Numeric::FMod", "Out = A % B;", {OpTestFloat(-7.5f), OpTestFloat(2.0f)}, 2, "float"},
        {"Numeric::FMod", "Out = A % B;", {OpTestFloat(7.5f), OpTestFloat(-2.0f)}, 2, "float"},
        {"Numeric::Negate", "Out = -A;", {OpTestFloat(2.5f)}, 1, "float"},
        {"Numeric::Add",
         "Out = A + B;",
         {OpTestFloats("vec3", {1.0f, 2.0f, 3.0f}), OpTestFloats("vec3", {0.5f, -1.0f, 4.0f})},
         2,
         "vec3"},
        {"Numeric::Add", "Out = A + B;", {OpTestInt(intMax), OpTestInt(1)}, 2, "int"},
        {"Numeric::Subtract", "Out = A - B;", {OpTestInt(intMin), OpTestInt(1)}, 2, "int"},
        {"Numeric::Mul", "Out = A * B;", {OpTestInt(65536), OpTestInt(65536)}, 2, "int"},
        {"Numeric::Div", "Out = A / B;", {OpTestInt(intMin), OpTestInt(-1)}, 2, "int"},
        {"Numeric::Div", "Out = A / B;", {OpTestInt(7), OpTestInt(0)}, 2, "int"},
        {"Numeric::Div", "Out = A / B;", {OpTestInt(-7), OpTestInt(2)}, 2, "int"},
        {"Numeric::Negate", "Out = -A;", {OpTestInt(intMin)}, 1, "int"},
        {"Integer::BitAnd", "Out = A & B;", {OpTestInt(12), OpTestInt(10)}, 2, "int"},
        {"Integer::BitOr", "Out = A | B;", {OpTestInt(12), OpTestInt(10)}, 2, "int"},
        {"Integer::BitXOr", "Out = A ^ B;", {OpTestInt(12), OpTestInt(10)}, 2, "int"},
        {"Integer::BitNot", "Out = ~A;", {OpTestInt(5)}, 1, "int"},
        {"Integer::BitLShift", "Out = A << B;", {OpTestInt(1), OpTestInt(33)}, 2, "int"},
        {"Integer::BitLShift", "Out = A << B;", {OpTestInt(1), OpTestInt(-1)}, 2, "int"},
        {"Integer::BitRShift", "Out = A >> B;", {OpTestInt(-16), OpTestInt(2)}, 2, "int"},
        {"Integer::BitRShift", "Out = A >> B;", {OpTestInt(-16), OpTestInt(34)}, 2, "int"},
        {"Numeric::CmpLT", "Out = A < B;", {OpTestFloat(1.0f), OpTestFloat(2.0f)}, 2, "bool"},
        {"Numeric::CmpLE", "Out = A <= B;", {OpTestFloat(2.0f), OpTestFloat(2.0f)}, 2, "bool"},
        {"Numeric::CmpGT", "Out = A > B;", {OpTestFloat(1.0f), OpTestFloat(2.0f)}, 2, "bool"},
        {"Numeric::CmpGE", "Out = A >= B;", {OpTestFloat(2.0f), OpTestFloat(2.0f)}, 2, "bool"},
        {"Numeric::CmpEQ", "Out = A == B;", {OpTestFloat(2.0f), OpTestFloat(2.0f)}, 2, "bool"},
        {"Numeric::CmpNEQ", "Out = A != B;", {OpTestFloat(2.0f), OpTestFloat(2.0f)}, 2, "bool"},
        {"Numeric::CmpLT", "Out = A < B;", {OpTestInt(-1), OpTestInt(0)}, 2, "bool"},
        {"Boolean::LogicAnd", "Out = A && B;", {OpTestBool(true), OpTestBool(false)}, 2, "bool"},
        {"Boolean::LogicOr", "Out = A || B;", {OpTestBool(true), OpTestBool(false)}, 2, "bool"},
        {"Boolean::LogicNot", "Out = !A;", {OpTestBool(true)}, 1, "bool"},
    };
    for (const LowerOpCase& entry : cases) {
        CHECK(LowerSameAsGraph(entry));
    }
}

TEST(PlumeCompiler_CodeRuntimeIntRules) {
    // 실행 정수(상수가 아닌 변수)도 VM 규칙이다: divi, 나머지 subi(a, muli(b, divi(a, b))),
    // shift & 31. 상수 접기도 같은 값이다.
    CHECK(LowerInt("int a = -2147483648; int b = -1; Out = a / b;") == NumericLimits<int32>::Max());
    CHECK(LowerInt("int a = -2147483648; int b = -1; Out = a % b;") == -1);
    CHECK(LowerInt("Out = -2147483648 % -1;") == -1);
    CHECK(LowerInt("int s = 33; Out = 1 << s;") == 2);
    CHECK(LowerInt("int s = 33; Out = -8 >> s;") == -4);
    CHECK(LowerInt("int s = -1; Out = 1 << s;") == NumericLimits<int32>::Min());
    CHECK(LowerInt("Out = 1 << -1;") == NumericLimits<int32>::Min());
    CHECK(LowerInt("Out = -8 >> 33;") == -4);
    // bit 연산·~도 상수 정수 식이다(index에 쓸 수 있다).
    CHECK(LowerFloat("const int k = 1 << 33; float3 a = float3(1, 2, 3); Out = a[k];") == 3.0f);
    CHECK(LowerFloat("float3 a = float3(1, 2, 3); Out = a[~-2] + a[5 & 3] + a[6 >> 2];") == 6.0f);
    CHECK(LowerInt("Out = ~true;") == -2);
}

TEST(PlumeCompiler_CodeBoolVectorsAndTernary) {
    CHECK(LowerVector("Out = bool3(true, false, true) == bool3(true, true, true);",
                      {1.0f, 0.0f, 1.0f}));
    CHECK(LowerVector("Out = bool3(true, false, true) & bool3(true, true, false);",
                      {1.0f, 0.0f, 0.0f}));
    CHECK(LowerVector("Out = ~bool3(true, false, true);", {-2.0f, -1.0f, -2.0f}));
    CHECK(LowerVector("Out = bool3(true, false, true) ? 1.5 : 2;", {1.5f, 2.0f, 1.5f}));
    CHECK(LowerInt("Out = true ? 2 : false;") == 2);
    CHECK(LowerInt("Out = false ? 2 : true;") == 1);
}

TEST(PlumeCompiler_CodePinTypes) {
    // half 핀은 float이다(저장 값은 half bit).
    {
        ScriptEnv env;
        ScriptDoc doc(env);
        const Guid node = LowerNodeAdd(env, doc, "Out = float4(H2, H4.zw) + H + H4.x;",
                                       {{"H", "half"}, {"H2", "halfVec2"}, {"H4", "halfVec4"}},
                                       {{"Out", "vec4"}});
        doc.SetValue(node, "H", LowerHalfBytes({0.25f}));
        doc.SetValue(node, "H2", LowerHalfBytes({1.5f, 2.0f}));
        doc.SetValue(node, "H4", LowerHalfBytes({-0.5f, 0.25f, 2.0f, 1.5f}));
        const PlumeCompiledScript compiled = LowerCompileNode(doc, node, "vec4");
        REQUIRE(compiled.succeeded);
        ScriptRun run(compiled, LowerRows);
        run.Execute();
        const float expected[] = {1.25f, 1.75f, 1.75f, 1.25f};
        for (uint32 component = 0; component < LowerVec4Components; ++component) {
            CHECK(run.OutFloat("Particles.Out", component, 0) == expected[component]);
        }
    }

    {
        ScriptEnv env;
        ScriptDoc doc(env);
        const Guid node =
            LowerNodeAdd(env, doc, "Out = H3 * 2;", {{"H3", "halfVec3"}}, {{"Out", "vec3"}});
        doc.SetValue(node, "H3", LowerHalfBytes({1.5f, -0.5f, 0.25f}));
        const PlumeCompiledScript compiled = LowerCompileNode(doc, node, "vec3");
        REQUIRE(compiled.succeeded);
        ScriptRun run(compiled, LowerRows);
        run.Execute();
        CHECK(run.OutFloat("Particles.Out", 0, 0) == 3.0f);
        CHECK(run.OutFloat("Particles.Out", 1, 0) == -1.0f);
        CHECK(run.OutFloat("Particles.Out", 2, 0) == 0.5f);
    }

    // position·color·quat 핀은 float 성분이다(입력·출력).
    {
        ScriptEnv env;
        ScriptDoc doc(env);
        const Guid node =
            LowerNodeAdd(env, doc, "Out = P * 2 + C.a + Q.x;",
                         {{"P", "position"}, {"C", "color"}, {"Q", "quat"}}, {{"Out", "position"}});
        doc.SetValue(node, "P", FloatBytes({1.0f, 2.0f, 3.0f}));
        doc.SetValue(node, "C", FloatBytes({0.0f, 0.0f, 0.0f, 0.5f}));
        doc.SetValue(node, "Q", FloatBytes({0.25f, 0.0f, 0.0f, 1.0f}));
        const PlumeCompiledScript compiled = LowerCompileNode(doc, node, "position");
        REQUIRE(compiled.succeeded);
        ScriptRun run(compiled, LowerRows);
        run.Execute();
        CHECK(run.OutFloat("Particles.Out", 0, 0) == 2.75f);
        CHECK(run.OutFloat("Particles.Out", 1, 0) == 4.75f);
        CHECK(run.OutFloat("Particles.Out", 2, 0) == 6.75f);
    }

    {
        ScriptEnv env;
        ScriptDoc doc(env);
        const Guid node = LowerNodeAdd(env, doc, "Out = C.bgra; Q = Out.wzyx;", {{"C", "color"}},
                                       {{"Out", "color"}, {"Q", "quat"}});
        doc.SetValue(node, "C", FloatBytes({1.0f, 2.0f, 3.0f, 4.0f}));
        const PlumeCompiledScript compiled = LowerCompileNode(doc, node, "color");
        REQUIRE(compiled.succeeded);
        ScriptRun run(compiled, LowerRows);
        run.Execute();
        const float expected[] = {3.0f, 2.0f, 1.0f, 4.0f};
        for (uint32 component = 0; component < LowerVec4Components; ++component) {
            CHECK(run.OutFloat("Particles.Out", component, 0) == expected[component]);
        }
    }

    // matrix 핀 저장 순서는 행이다(m[r]은 성분 r*4..r*4+3).
    {
        ScriptEnv env;
        ScriptDoc doc(env);
        const Guid node =
            LowerNodeAdd(env, doc, "Out = M[2] + M[0].y;", {{"M", "matrix"}}, {{"Out", "vec4"}});
        doc.SetValue(node, "M",
                     FloatBytes({1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16}));
        const PlumeCompiledScript compiled = LowerCompileNode(doc, node, "vec4");
        REQUIRE(compiled.succeeded);
        ScriptRun run(compiled, LowerRows);
        run.Execute();
        const float expected[] = {11.0f, 12.0f, 13.0f, 14.0f};
        for (uint32 component = 0; component < LowerVec4Components; ++component) {
            CHECK(run.OutFloat("Particles.Out", component, 0) == expected[component]);
        }
    }

    {
        ScriptEnv env;
        ScriptDoc doc(env);
        const Guid node = LowerNodeAdd(env, doc, "Out = M * 2; Out[3].x = -1;", {{"M", "matrix"}},
                                       {{"Out", "matrix"}});
        doc.SetValue(node, "M",
                     FloatBytes({1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16}));
        const PlumeCompiledScript compiled = LowerCompileNode(doc, node, "matrix");
        REQUIRE(compiled.succeeded);
        ScriptRun run(compiled, LowerRows);
        run.Execute();
        for (uint32 component = 0; component < LowerMatrixComponents; ++component) {
            const float expected =
                component == LowerMatrixLastRow ? -1.0f : static_cast<float>(component + 1) * 2;
            CHECK(run.OutFloat("Particles.Out", component, 0) == expected);
        }
    }

    // enum 핀은 int다(입력·출력).
    {
        LowerEnumType();
        ScriptEnv env;
        ScriptDoc doc(env);
        const Guid node =
            LowerNodeAdd(env, doc, "Out = E * 2 + 1;", {{"E", LowerEnumName}}, {{"Out", "int"}});
        doc.SetValue(node, "E", IntBytes({LowerEnumHigh}));
        const PlumeCompiledScript compiled = LowerCompileNode(doc, node, "int");
        REQUIRE(compiled.succeeded);
        ScriptRun run(compiled, LowerRows);
        run.Execute();
        CHECK(run.OutInt("Particles.Out", 0, 0) == LowerEnumHigh * 2 + 1);
    }

    {
        LowerEnumType();
        ScriptEnv env;
        ScriptDoc doc(env);
        const Guid node = LowerNodeAdd(env, doc, "Out = 5;", {}, {{"Out", LowerEnumName}});
        const PlumeCompiledScript compiled = LowerCompileNode(doc, node, LowerEnumName);
        REQUIRE(compiled.succeeded);
        ScriptRun run(compiled, LowerRows);
        run.Execute();
        CHECK(run.OutInt("Particles.Out", 0, 0) == LowerEnumMiddle);
    }

    // static 입력 핀은 저장 값 상수다.
    {
        ScriptEnv env;
        ScriptDoc doc(env);
        const Guid node = LowerNodeAdd(env, doc, "Out = S * 2 + (F ? 1 : 0);",
                                       {{"S", "int", true}, {"F", "bool", true}}, {{"Out", "int"}});
        doc.SetValue(node, "S", IntBytes({LowerStaticInput}));
        doc.SetValue(node, "F", IntBytes({1}));
        const PlumeCompiledScript compiled = LowerCompileNode(doc, node, "int");
        REQUIRE(compiled.succeeded);
        ScriptRun run(compiled, LowerRows);
        run.Execute();
        CHECK(run.OutInt("Particles.Out", 0, 0) == LowerStaticInput * 2 + 1);
    }
}

TEST(PlumeCompiler_CodeFailedNodeIsQuiet) {
    // 실패한 노드의 출력(맵 출력 포함)은 오류 값이고, 그것을 쓴 뒤 노드는 새 메시지를 내지 않는다.
    ScriptEnv env;
    ScriptDoc doc(env);
    const Guid map = doc.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
    const Guid node = LowerNodeAdd(env, doc, "Out = foo;", {{"Map", "parameterMap"}},
                                   {{"MapOut", "parameterMap"}, {"Out", "float"}});
    const Guid set = doc.MapSet({{"Particles.Out", "float"}});
    const Guid output = doc.Output(PlumeScriptRole::ParticleUpdate);
    doc.Connect(map, "Output", node, "Map");
    doc.Connect(node, "MapOut", set, "Source");
    doc.Connect(node, "Out", set, "Particles.Out");
    doc.Connect(set, "Dest", output, "Source");
    const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::ParticleUpdate);
    CHECK(OnlyMessage(compiled, PlumeCompileMessageCode::CodeUnknownName, "foo"));
}

TEST(PlumeCompiler_CodeBuiltinsMatchGraphOps) {
    // 내장 함수 표에서 연산 표 줄이 있는 함수는 그래프 Op 노드와 같은 bit다.
    const OpTestArg vector = OpTestFloats("vec3", {1.5f, -2.0f, 0.25f});
    const OpTestArg other = OpTestFloats("vec3", {-0.5f, 3.0f, 2.0f});
    const OpTestArg matrix =
        OpTestFloats("matrix", {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16});
    const OpTestArg row = OpTestFloats("vec4", {1.0f, -2.0f, 0.5f, 3.0f});
    const LowerOpCase cases[] = {
        {"Numeric::Abs", "Out = abs(A);", {OpTestFloat(-2.5f)}, 1, "float"},
        {"Numeric::Abs", "Out = abs(A);", {OpTestInt(-7)}, 1, "int"},
        {"Numeric::Abs", "Out = abs(A);", {vector}, 1, "vec3"},
        {"Numeric::Ceil", "Out = ceil(A);", {OpTestFloat(-2.5f)}, 1, "float"},
        {"Numeric::Floor", "Out = floor(A);", {OpTestFloat(-2.5f)}, 1, "float"},
        {"Numeric::Frac", "Out = frac(A);", {OpTestFloat(-2.25f)}, 1, "float"},
        {"Numeric::Round", "Out = round(A);", {OpTestFloat(2.5f)}, 1, "float"},
        {"Numeric::Trunc", "Out = trunc(A);", {OpTestFloat(-2.75f)}, 1, "float"},
        {"Numeric::Sqrt", "Out = sqrt(A);", {OpTestFloat(2.0f)}, 1, "float"},
        {"Numeric::RSqrt", "Out = rsqrt(A);", {OpTestFloat(2.0f)}, 1, "float"},
        {"Numeric::Exp", "Out = exp(A);", {OpTestFloat(1.25f)}, 1, "float"},
        {"Numeric::Exp2", "Out = exp2(A);", {OpTestFloat(1.25f)}, 1, "float"},
        {"Numeric::Log", "Out = log(A);", {OpTestFloat(3.0f)}, 1, "float"},
        {"Numeric::Log2", "Out = log2(A);", {OpTestFloat(3.0f)}, 1, "float"},
        {"Numeric::Rcp", "Out = rcp(A);", {OpTestFloat(3.0f)}, 1, "float"},
        {"Numeric::Rcp", "Out = rcp(A);", {OpTestFloat(0.0f)}, 1, "float"},
        {"Numeric::Sine(Radians)", "Out = sin(A);", {vector}, 1, "vec3"},
        {"Numeric::Cosine(Radians)", "Out = cos(A);", {OpTestFloat(0.75f)}, 1, "float"},
        {"Numeric::Tangent(Radians)", "Out = tan(A);", {OpTestFloat(0.75f)}, 1, "float"},
        {"Numeric::ArcSine(Radians)", "Out = asin(A);", {OpTestFloat(0.5f)}, 1, "float"},
        {"Numeric::ArcSine(Radians)", "Out = asin(A);", {OpTestFloat(1.5f)}, 1, "float"},
        {"Numeric::ArcCosine(Radians)", "Out = acos(A);", {OpTestFloat(-0.25f)}, 1, "float"},
        {"Numeric::ArcTangent(Radians)", "Out = atan(A);", {OpTestFloat(2.0f)}, 1, "float"},
        {"Numeric::ArcTangent2(Radians)",
         "Out = atan2(A, B);",
         {OpTestFloat(1.0f), OpTestFloat(-1.0f)},
         2,
         "float"},
        {"Numeric::Pow", "Out = pow(A, B);", {OpTestFloat(2.5f), OpTestFloat(1.5f)}, 2, "float"},
        {"Numeric::FMod", "Out = fmod(A, B);", {OpTestFloat(-7.5f), OpTestFloat(2.0f)}, 2, "float"},
        {"Numeric::Lerp",
         "Out = lerp(A, B, C);",
         {OpTestFloat(2.0f), OpTestFloat(6.0f), OpTestFloat(0.25f)},
         3,
         "float"},
        {"Numeric::Lerp", "Out = lerp(A, B, C);", {vector, other, OpTestFloat(0.5f)}, 3, "vec3"},
        {"Numeric::DegreesToRadians", "Out = radians(A);", {OpTestFloat(90.0f)}, 1, "float"},
        {"Numeric::RadiansToDegrees", "Out = degrees(A);", {OpTestFloat(1.0f)}, 1, "float"},
        {"Numeric::Min", "Out = min(A, B);", {OpTestFloat(2.0f), OpTestFloat(-1.0f)}, 2, "float"},
        {"Numeric::Min", "Out = min(A, B);", {OpTestInt(4), OpTestInt(-3)}, 2, "int"},
        {"Numeric::Max", "Out = max(A, B);", {vector, other}, 2, "vec3"},
        {"Numeric::Max", "Out = max(A, B);", {OpTestInt(4), OpTestInt(-3)}, 2, "int"},
        {"Numeric::Clamp",
         "Out = clamp(A, B, C);",
         {OpTestFloat(5.0f), OpTestFloat(0.0f), OpTestFloat(3.0f)},
         3,
         "float"},
        {"Numeric::Clamp",
         "Out = clamp(A, B, C);",
         {OpTestInt(-5), OpTestInt(0), OpTestInt(3)},
         3,
         "int"},
        {"Numeric::Madd",
         "Out = mad(A, B, C);",
         {OpTestFloat(1.5f), OpTestFloat(3.0f), OpTestFloat(0.25f)},
         3,
         "float"},
        {"Numeric::Madd",
         "Out = mad(A, B, C);",
         {OpTestInt(2), OpTestInt(3), OpTestInt(4)},
         3,
         "int"},
        {"Numeric::Sign", "Out = sign(A);", {OpTestInt(-9)}, 1, "int"},
        // float sign은 그래프 float 판 뒤 int(결과는 -1·0·1이라 float 출력 bit가 같다).
        {"Numeric::Sign", "Out = sign(A);", {OpTestFloat(-2.5f)}, 1, "float"},
        {"Numeric::Sign", "Out = sign(A);", {OpTestFloat(0.0f)}, 1, "float"},
        // saturate는 Clamp(x, 0, 1), distance는 DistancePos(같은 Sub·dot·sqrt 전개)다.
        {"Numeric::Clamp",
         "Out = saturate(A);",
         {OpTestFloat(1.5f), OpTestFloat(0.0f), OpTestFloat(1.0f)},
         3,
         "float"},
        {"Numeric::Clamp",
         "Out = saturate(A);",
         {OpTestFloat(-0.25f), OpTestFloat(0.0f), OpTestFloat(1.0f)},
         3,
         "float"},
        {"Numeric::DistancePos",
         "Out = distance(A, B);",
         {OpTestFloats("position", {1.5f, -2.0f, 0.25f}),
          OpTestFloats("position", {-0.5f, 3.0f, 2.0f})},
         2,
         "float"},
        {"Numeric::Dot", "Out = dot(A, B);", {vector, other}, 2, "float"},
        {"Numeric::Length", "Out = length(A);", {vector}, 1, "float"},
        {"Numeric::Normalize", "Out = normalize(A);", {vector}, 1, "vec3"},
        {"Vector3::Cross", "Out = cross(A, B);", {vector, other}, 2, "vec3"},
        {"Matrix::Transpose", "Out = transpose(A);", {matrix}, 1, "matrix"},
        {"Matrix::MatrixMultiply", "Out = mul(A, B);", {matrix, matrix}, 2, "matrix"},
        {"Matrix::MatrixVectorMultiply", "Out = mul(B, A);", {matrix, row}, 2, "vec4"},
    };
    for (const LowerOpCase& entry : cases) {
        CHECK(LowerSameAsGraph(entry));
    }
}

TEST(PlumeCompiler_CodeBuiltinsGolden) {
    // HLSL 뜻(대응 연산을 잘못 고르면 잡는다).
    CHECK(LowerNear(LowerFloat("Out = sin(1.5707964);"), 1.0f));
    CHECK(LowerNear(LowerFloat("Out = atan2(1, -1);"), 2.3561945f));
    CHECK(LowerNear(LowerFloat("Out = degrees(radians(30));") / 30.0f, 1.0f));
    CHECK(LowerFloat("Out = step(0.5, 0.3);") == 0.0f);
    CHECK(LowerFloat("Out = step(0.3, 0.5);") == 1.0f);
    CHECK(LowerFloat("Out = step(0.5, 0.5);") == 1.0f);
    CHECK(LowerFloat("Out = sign(-2.5) / 2;") == 0.0f);
    CHECK(LowerInt("Out = sign(-2.5);") == -1);
    CHECK(LowerInt("Out = sign(0.0) + sign(3);") == 1);
    CHECK(LowerInt("Out = sign(true);") == 1);
    CHECK(LowerInt("Out = asint(1.0);") == 0x3F800000);
    CHECK(LowerInt("Out = asint(7);") == 7);
    CHECK(LowerFloat("Out = asfloat(0x40000000);") == 2.0f);
    CHECK(LowerFloat("Out = asfloat(asint(-3.5));") == -3.5f);
    CHECK(LowerFloat("Out = smoothstep(0, 2, 1);") == 0.5f);
    CHECK(LowerFloat("Out = smoothstep(0, 1, 2);") == 1.0f);
    CHECK(LowerFloat("Out = smoothstep(0, 4, 1);") == 0.15625f);
    CHECK(LowerFloat("Out = saturate(1.5) + saturate(-2);") == 1.0f);
    CHECK(LowerFloat("Out = distance(float2(0, 0), float2(3, 4));") == 5.0f);
    CHECK(LowerInt("Out = dot(int3(1, 2, 3), int3(4, 5, 6));") == 32);
    CHECK(LowerFloat("Out = dot(float2(1.5, 2), 2);") == 7.0f);
    CHECK(LowerFloat("Out = dot(3, 0.5);") == 1.5f);
    CHECK(LowerFloat("Out = length(float3(2, 3, 6));") == 7.0f);
    CHECK(LowerFloat("Out = length(-4);") == 4.0f);
    CHECK(LowerInt("Out = abs(-3) + min(2, 5) + max(true, false) + clamp(9, 0, 3);") == 9);
    CHECK(LowerFloat("Out = min(2, 3.5) + mad(2, 3, 4);") == 12.0f);
    CHECK(LowerFloat("Out = sqrt(16) + pow(2, 3) + fmod(7, 4);") == 15.0f);
    CHECK(LowerVector("Out = cross(float3(1, 0, 0), float3(0, 1, 0));", {0.0f, 0.0f, 1.0f}));
    CHECK(LowerVector("Out = cross(int3(0, 1, 0), float3(0, 0, 1));", {1.0f, 0.0f, 0.0f}));
    CHECK(LowerVector("Out = reflect(float3(1, -1, 0), float3(0, 1, 0));", {1.0f, 1.0f, 0.0f}));
    CHECK(LowerVector("Out = abs(float3(-1, 2, -3)) + floor(1.5);", {2.0f, 3.0f, 4.0f}));
    CHECK(LowerVector("Out = lerp(float3(0, 2, 4), 8, 0.5);", {4.0f, 5.0f, 6.0f}));
    CHECK(LowerVector("Out = clamp(float3(-1, 0.5, 9), 0, 1);", {0.0f, 0.5f, 1.0f}));
    CHECK(LowerVector("Out = normalize(float3(0, 0, -2));", {0.0f, 0.0f, -1.0f}));
    CHECK(LowerVector("float4x4 m = 2; Out = abs(-m)[1].xyz;", {2.0f, 2.0f, 2.0f}));
    CHECK(LowerBool("Out = any(float3(0, 0, 1));"));
    CHECK(!LowerBool("Out = all(float3(1, 0, 1));"));
    CHECK(LowerBool("Out = all(int2(-1, 3));"));
    CHECK(!LowerBool("Out = any(0);"));
    CHECK(LowerBool("Out = isnan(asfloat(0x7FC00000));"));
    CHECK(!LowerBool("Out = isnan(asfloat(0x7F800000));"));
    CHECK(LowerBool("Out = isinf(asfloat(-8388608));"));
    CHECK(!LowerBool("Out = isinf(1.0);"));
    CHECK(LowerBool("Out = isfinite(1.0);"));
    CHECK(!LowerBool("Out = isfinite(asfloat(0x7F800000));"));
    CHECK(LowerVector("Out = isnan(float3(0, asfloat(0x7FC00000), 1));", {0.0f, 1.0f, 0.0f}));
    CHECK(!LowerBool("Out = isnan(1);"));
    // 스칼라 판·VM 안전값(length·normalize 0은 0).
    CHECK(LowerFloat("Out = normalize(-4);") == -1.0f);
    CHECK(LowerFloat("Out = distance(1, 4);") == 3.0f);
    CHECK(LowerFloat("Out = length(float3(0, 0, 0));") == 0.0f);
    CHECK(LowerVector("Out = normalize(float3(0, 0, 0));", {0.0f, 0.0f, 0.0f}));
    CHECK(LowerFloat("Out = smoothstep(2, 2, 5);") == 0.0f);
    CHECK(LowerBool("Out = any(bool3(false, true, false));"));
    CHECK(LowerBool("Out = all(bool2(true, true));"));
    CHECK(LowerBool("Out = any(asfloat(0x7FC00000));"));
    CHECK(LowerInt("Out = asint(true);") == 1);
    CHECK(LowerBits("Out = asfloat(true);", "float", 0) == 1u);
    CHECK(LowerVector("Out = step(float3(0.2, 0.5, 0.8), 0.5);", {1.0f, 1.0f, 0.0f}));
    // int 벡터 성분 함수(그래프에 int 벡터 타입이 없어 golden).
    CHECK(LowerInt("Out = abs(int3(-1, 2, -3)).x;") == 1);
    CHECK(LowerInt("Out = abs(int3(-1, 2, -3)).z;") == 3);
    CHECK(LowerInt("Out = min(int3(1, 5, 3), int3(4, 2, 6)).y;") == 2);
    CHECK(LowerInt("Out = max(int3(0, 0, 0), -1).z;") == 0);
    // transpose는 성분 형을 지킨다(int·bool 행렬).
    const StringView signs =
        "float4x4 m = float4x4(-1, 2, 3, 4, 0, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16); ";
    struct SignCase {
        StringView body;
        float expected[4];
    };

    const SignCase signCases[] = {
        {"Out = transpose(sign(m))[0];", {-1.0f, 0.0f, 1.0f, 1.0f}},
        {"Out = transpose(m > 0)[0];", {0.0f, 0.0f, 1.0f, 1.0f}},
        {"Out = mul(sign(m), float4(1, 1, 1, 1));", {2.0f, 3.0f, 4.0f, 4.0f}},
        // 성분 함수는 행렬도 받는다(그래프 Lerp는 행렬을 받지 않아 golden). m[0]과 transpose(m)[0]
        // 사이.
        {"Out = lerp(m, transpose(m), 0.5)[0];", {-1.0f, 1.0f, 6.0f, 8.5f}},
    };
    ScriptEnv env;
    for (const SignCase& entry : signCases) {
        String code(env.allocator);
        Need(code.TryAppend(signs).IsOk() && code.TryAppend(entry.body).IsOk(), "text failed");
        CHECK(LowerVector(
            code.View(),
            {entry.expected[0], entry.expected[1], entry.expected[2], entry.expected[3]}, "vec4"));
    }

    // mul: 행 벡터 mul(v, m), 열 벡터 mul(m, v), 행렬 곱, transpose(6.12.5절 규약).
    const StringView matrix =
        "float4x4 m = float4x4(1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16); "
        "float4 v = float4(1, 2, 3, 4); ";
    struct MulCase {
        StringView body;
        float expected[4];
    };

    const MulCase cases[] = {
        {"Out = mul(v, m);", {90.0f, 100.0f, 110.0f, 120.0f}},
        {"Out = mul(m, v);", {30.0f, 70.0f, 110.0f, 150.0f}},
        {"Out = transpose(m)[0];", {1.0f, 5.0f, 9.0f, 13.0f}},
        {"Out = mul(m, m)[0];", {90.0f, 100.0f, 110.0f, 120.0f}},
        {"Out = mul(int4(1, 2, 3, 4), m);", {90.0f, 100.0f, 110.0f, 120.0f}},
    };
    for (const MulCase& entry : cases) {
        String code(env.allocator);
        Need(code.TryAppend(matrix).IsOk() && code.TryAppend(entry.body).IsOk(), "text failed");
        CHECK(LowerVector(
            code.View(),
            {entry.expected[0], entry.expected[1], entry.expected[2], entry.expected[3]}, "vec4"));
    }
}

TEST(PlumeCompiler_CodeBuiltinErrors) {
    using Code = PlumeCompileMessageCode;
    // 표 밖 이름(대소문자 구별)은 CodeUnknownFunction이다.
    CHECK(LowerErrorIs("Out = Sin(1);", Code::CodeUnknownFunction, "Sin", 1, 7));
    CHECK(LowerErrorIs("Out = noise(1);", Code::CodeUnknownFunction, "noise", 1, 7));
    // 인자 수·모양·타입.
    CHECK(LowerErrorIs("Out = min(1);", Code::CodeArgumentMismatch, "min", 1, 7));
    CHECK(LowerErrorIs("Out = abs(1, 2);", Code::CodeArgumentMismatch, "abs", 1, 7));
    CHECK(LowerErrorIs("Out = min(float3(1, 2, 3), float2(1, 2)).x;", Code::CodeArgumentMismatch,
                       "min", 1, 7));
    CHECK(LowerErrorIs("float4x4 m = 1; Out = length(m);", Code::CodeArgumentMismatch, "length", 1,
                       23));
    CHECK(
        LowerErrorIs("float4x4 m = 1; Out = dot(m, m);", Code::CodeArgumentMismatch, "dot", 1, 23));
    CHECK(LowerErrorIs("float4x4 m = 1; Out = any(m);", Code::CodeArgumentMismatch, "any", 1, 23));
    CHECK(LowerErrorIs("Out = cross(float2(1, 2), float2(3, 4)).x;", Code::CodeArgumentMismatch,
                       "cross", 1, 7));
    CHECK(LowerErrorIs("Out = cross(float3(1, 2, 3), 1).x;", Code::CodeArgumentMismatch, "cross", 1,
                       7));
    CHECK(LowerErrorIs("float4x4 m = 1; float3 v = 0; Out = mul(v, m).x;",
                       Code::CodeArgumentMismatch, "mul", 1, 37));
    CHECK(LowerErrorIs("Out = mul(2, 3);", Code::CodeArgumentMismatch, "mul", 1, 7));
    CHECK(LowerErrorIs("Out = transpose(1);", Code::CodeArgumentMismatch, "transpose", 1, 7));
    CHECK(LowerErrorIs("Out = transpose(float4(1, 2, 3, 4)).x;", Code::CodeArgumentMismatch,
                       "transpose", 1, 7));
    CHECK(LowerErrorIs("Out = clamp(1, 2);", Code::CodeArgumentMismatch, "clamp", 1, 7));
    CHECK(LowerErrorIs("float4x4 m = 1; Out = mul(m, float3(1, 2, 3)).x;",
                       Code::CodeArgumentMismatch, "mul", 1, 23));
    // 행렬은 성분 함수와 mul·transpose만 받는다.
    struct MatrixCase {
        StringView code;
        StringView name;
    };

    const MatrixCase matrixCases[] = {
        {"float4x4 m = 1; Out = normalize(m).x;", "normalize"},
        {"float4x4 m = 1; Out = reflect(m, m).x;", "reflect"},
        {"float4x4 m = 1; Out = distance(m, m);", "distance"},
        {"float4x4 m = 1; Out = all(m);", "all"},
        {"float4x4 m = 1; Out = isnan(m).x;", "isnan"},
    };
    for (const MatrixCase& entry : matrixCases) {
        CHECK(LowerErrorIs(entry.code, Code::CodeArgumentMismatch, entry.name, 1, 23));
    }
    // 오류 값 인자는 새 메시지를 내지 않는다.
    CHECK(LowerErrorIs("Out = abs(foo);", Code::CodeUnknownName, "foo", 1, 11));
    // 호출은 상수 정수 식이 아니다.
    CHECK(LowerErrorIs("float3 a = 0; Out = a[abs(-1)];", Code::CodeUnsupported, "[", 1, 22));
}

TEST(PlumeCompiler_CodeRandomMatchesGraph) {
    // seed 난수·해시는 같은 호출 번호 c의 그래프 SeededRand·Hash와 같은 bit다.
    const OpTestArg s1 = OpTestInt(LowerSeed1);
    const OpTestArg s2 = OpTestInt(LowerSeed2);
    const OpTestArg s3 = OpTestInt(LowerSeed3);
    const LowerOpCase cases[] = {
        {"Numeric::SeededRand",
         "Out = rand(A, B, C, D);",
         {OpTestFloat(2.5f), s1, s2, s3},
         4,
         "float"},
        {"Numeric::SeededRand",
         "Out = rand(A, B, C, D);",
         {OpTestFloats("vec3", {1.0f, 2.0f, 3.0f}), s1, s2, s3},
         4,
         "vec3"},
        {"Numeric::SeededRand",
         "Out = rand(A, B, C, D);",
         {OpTestFloats("vec4", {1.0f, 2.0f, 3.0f, 4.0f}), s1, s2, s3},
         4,
         "vec4"},
        {"Numeric::SeededRand", "Out = rand(A, B, C, D);", {OpTestInt(9), s1, s2, s3}, 4, "int"},
        {"Numeric::SeededRand Float",
         "Out = rand_float(A, B, C, D);",
         {OpTestFloats("vec2", {4.0f, -4.0f}), s1, s2, s3},
         4,
         "vec2"},
        {"Numeric::SeededRand Integer",
         "Out = rand_int(A, B, C, D);",
         {OpTestInt(9), s1, s2, s3},
         4,
         "int"},
        {"Numeric::Hash Integer", "Out = hash(A, B);", {OpTestInt(12345), OpTestInt(-7)}, 2, "int"},
        {"Numeric::Hash Integer",
         "Out = hash(A, B, C);",
         {OpTestInt(12345), OpTestInt(-7), OpTestInt(99)},
         3,
         "int"},
        {"Numeric::Hash Float",
         "Out = hash_float(A, B);",
         {OpTestInt(12345), OpTestInt(-7)},
         2,
         "float"},
        {"Numeric::Hash Float",
         "Out = hash_float(A, B, C);",
         {OpTestInt(12345), OpTestInt(-7), OpTestInt(99)},
         3,
         "float"},
        {"Numeric::SeededRand Float",
         "Out = rand_float(A, B, C, D);",
         {OpTestFloats("vec4", {1.0f, -2.0f, 3.0f, 0.5f}), s1, s2, s3},
         4,
         "vec4"},
        {"Numeric::SeededRand Integer",
         "Out = rand_int(A, B, C, D);",
         {OpTestInt(-9), s1, s2, s3},
         4,
         "int"},
        {"Numeric::Hash Integer",
         "Out = hash(A, B, C, D);",
         {OpTestInt(12345), OpTestInt(-7), OpTestInt(99), OpTestInt(-100000)},
         4,
         "int"},
        {"Numeric::Hash Float",
         "Out = hash_float(A, B, C, D);",
         {OpTestInt(12345), OpTestInt(-7), OpTestInt(99), OpTestInt(-100000)},
         4,
         "float"},
        // float 첫 인자 판의 사슬은 그래프 더한 입력 접기와 같다.
        {"Numeric::Hash Float",
         "Out = hash_float(hash_float(A, B), C);",
         {OpTestInt(12345), OpTestInt(-7), OpTestInt(99)},
         3,
         "float"},
    };
    for (const LowerOpCase& entry : cases) {
        CHECK(LowerSameAsGraph(entry, "int"));
    }
}

TEST(PlumeCompiler_CodeRandomGolden) {
    // 호출 번호 c: 한 식 안의 차례, 인자가 먼저(안쪽 호출이 c = 1).
    CHECK(LowerFloat("Out = rand(1.0, 7, -11, 13);") == LowerRand3X(1));
    CHECK(LowerFloat("float a = rand(1.0, 7, -11, 13); Out = rand(1.0, 7, -11, 13);") ==
          LowerRand3X(2));
    CHECK(LowerFloat("Out = rand(rand(1.0, 7, -11, 13), 7, -11, 13);") ==
          LowerRand3X(2) * LowerRand3X(1));
    // 형제 인자·이항 피연산자는 왼쪽부터 센다.
    CHECK(LowerFloat("Out = rand(1.0, 7, -11, 13) - rand(2.0, 7, -11, 13);") ==
          LowerRand3X(1) - 2.0f * LowerRand3X(2));
    {
        const int32 first = static_cast<int32>(LowerRand3X(1) * 6.0f);
        const int32 second = static_cast<int32>(LowerRand3X(2) * 8.0f);
        char expected[LowerCodeTextBytes];
        snprintf(expected, sizeof(expected), "Out = hash(%d, %d);", first, second);
        CHECK(LowerInt("Out = hash(rand(5, 7, -11, 13), rand(7, 7, -11, 13));") ==
              LowerInt(StringView(expected)));
        // seed 자리 호출이 먼저 센다(c = 1), 바깥 호출은 그 값을 seed로 c = 2.
        const int32 seed = static_cast<int32>(LowerRand3X(1) * 6.0f);
        CHECK(LowerFloat("Out = rand(1.0, rand(5, 7, -11, 13), 2, 3);") ==
              LowerRand3X(2, seed, 2, 3));
    }

    // seed 판 int3 x는 float3로 바뀐다(코드만의 길).
    for (uint32 component = 0; component < LowerVectorComponents; ++component) {
        CHECK(LowerBits("Out = rand(int3(1, 2, 3), 7, -11, 13);", "vec3", component) ==
              LowerBits("Out = rand(float3(1, 2, 3), 7, -11, 13);", "vec3", component));
    }

    // bool은 rand_float에서 float, rand_int·seed·해시에서 int로 바뀐다(PUD76).
    CHECK(LowerFloat("Out = rand_float(true, 7, -11, 13);") == LowerRand3X(1));
    CHECK(LowerInt("Out = rand_int(true);") == 0);
    CHECK(LowerFloat("Out = rand(1.0, true, 2, 3);") == LowerRand3X(1, 1, 2, 3));
    CHECK(LowerInt("Out = hash(true, 2);") == LowerInt("Out = hash(1, 2);"));
    CHECK(LowerBits("Out = hash_float(false, 2);", "float", 0) ==
          LowerBits("Out = hash_float(0, 2);", "float", 0));

    // int x: rand는 [0, x], rand_int는 [0, x).
    CHECK(LowerInt("Out = rand(5, 7, -11, 13);") == static_cast<int32>(LowerRand3X(1) * 6.0f));
    CHECK(LowerInt("Out = rand_int(5, 7, -11, 13);") == static_cast<int32>(LowerRand3X(1) * 5.0f));
    // rand_float의 int x는 float으로 바뀐다.
    CHECK(LowerFloat("Out = rand_float(3, 7, -11, 13);") == LowerRand3X(1) * 3.0f);

    // seed 없는 판은 범위 성질이다(PUD77).
    const float unit = LowerFloat("Out = rand(10.0);");
    CHECK((unit >= 0.0f && unit < 10.0f));
    const int32 below = LowerInt("Out = rand(5);");
    CHECK((below >= 0 && below < 5));
    const int32 integer = LowerInt("Out = rand_int(5);");
    CHECK((integer >= 0 && integer < 5));
    for (uint32 component = 0; component < LowerVectorComponents; ++component) {
        const float value = LowerFloat("Out = rand_float(int3(4, 4, 4));", "vec3", component);
        CHECK((value >= 0.0f && value < 4.0f));
        const float plain = LowerFloat("Out = rand(int3(4, 4, 4));", "vec3", component);
        CHECK((plain >= 0.0f && plain < 4.0f));
    }

    // 같은 원문 random 둘은 합치지 않는다(명령 자리마다 다른 수열 — PUD69).
    CHECK(LowerFloat("Out = rand(1.0) - rand(1.0);") != 0.0f);

    // hash_float의 float 첫 인자는 f2i(a × 2²⁴)다(1.5 × 2²⁴ = 25165824).
    CHECK(LowerBits("Out = hash_float(1.5, 3);", "float", 0) ==
          LowerBits("Out = hash_float(25165824, 3);", "float", 0));
    // 인자 여덟까지 왼쪽부터 접는다.
    CHECK(LowerInt("Out = hash(1, 2, 3, 4, 5, 6, 7, 8);") ==
          LowerInt("Out = hash(hash(hash(hash(hash(hash(hash(1, 2), 3), 4), 5), 6), 7), 8);"));
}

TEST(PlumeCompiler_CodeRandomSharesGraphCounter) {
    // 그래프 SeededRand가 먼저 낮춰져 c = 1, 코드 노드 호출은 c = 2다(한 수열 — PUD60).
    ScriptEnv env;
    ScriptDoc doc(env);
    const Guid graphRand =
        OpTestNode(env, doc, "Numeric::SeededRand", LowerOpMaxArgs, "genericNumeric");
    const OpTestArg args[] = {OpTestFloat(1.0f), OpTestInt(LowerSeed1), OpTestInt(LowerSeed2),
                              OpTestInt(LowerSeed3)};
    Guid inputs[LowerOpMaxArgs];
    for (usize index = 0; index < LowerOpMaxArgs; ++index) {
        inputs[index] =
            doc.Input(OpTestInputNames[index], args[index].type, PlumeInputUsage::Parameter);
        doc.Connect(inputs[index], "Output", graphRand,
                    OpTestPinName("Numeric::SeededRand", index));
    }

    const Guid node = LowerNodeAdd(env, doc, "Out = A - rand(1.0, B, C, D);",
                                   {{"A", "float"}, {"B", "int"}, {"C", "int"}, {"D", "int"}},
                                   {{"Out", "float"}});
    doc.Connect(graphRand, "Result", node, "A");
    for (usize index = 1; index < LowerOpMaxArgs; ++index) {
        doc.Connect(inputs[index], "Output", node, LowerOpPins[index]);
    }

    const Guid output = OpTestWriteResult(doc, node, "Out", "float");
    const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::ParticleUpdate);
    CHECK(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    OpTestRun run(compiled, Span<const OpTestArg>(args, LowerOpMaxArgs));
    CHECK(run.Float() == LowerRand3X(1) - LowerRand3X(2));
}

TEST(PlumeCompiler_CodeRandomCounterOrder) {
    // 코드 노드 출력을 그래프 SeededRand X에 이으면 코드 c = 1, 그래프 c = 2다. 같은 코드 노드
    // 출력을 두 번 써도 노드는 한 번 낮추므로 c는 한 번 센다.
    ScriptEnv env;
    ScriptDoc doc(env);
    const OpTestArg args[] = {OpTestFloat(1.0f), OpTestInt(LowerSeed1), OpTestInt(LowerSeed2),
                              OpTestInt(LowerSeed3)};
    Guid inputs[LowerOpMaxArgs];
    for (usize index = 0; index < LowerOpMaxArgs; ++index) {
        inputs[index] =
            doc.Input(OpTestInputNames[index], args[index].type, PlumeInputUsage::Parameter);
    }

    const Guid code = LowerNodeAdd(env, doc, "Out = rand(A, B, C, D);",
                                   {{"A", "float"}, {"B", "int"}, {"C", "int"}, {"D", "int"}},
                                   {{"Out", "float"}});
    for (usize index = 0; index < LowerOpMaxArgs; ++index) {
        doc.Connect(inputs[index], "Output", code, LowerOpPins[index]);
    }

    const Guid graphRand =
        OpTestNode(env, doc, "Numeric::SeededRand", LowerOpMaxArgs, "genericNumeric");
    doc.Connect(code, "Out", graphRand, OpTestPinName("Numeric::SeededRand", 0));
    for (usize index = 1; index < LowerOpMaxArgs; ++index) {
        doc.Connect(inputs[index], "Output", graphRand,
                    OpTestPinName("Numeric::SeededRand", index));
    }

    const Guid add = OpTestNode(env, doc, "Numeric::Add", 2, "genericNumeric");
    doc.Connect(graphRand, "Result", add, OpTestPinName("Numeric::Add", 0));
    doc.Connect(code, "Out", add, OpTestPinName("Numeric::Add", 1));
    const Guid output = OpTestWriteResult(doc, add, "Result", "float");
    const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::ParticleUpdate);
    CHECK(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    OpTestRun run(compiled, Span<const OpTestArg>(args, LowerOpMaxArgs));
    const float codeValue = LowerRand3X(1);
    CHECK(run.Float() == LowerRand3X(2) * codeValue + codeValue);
}

TEST(PlumeCompiler_CodeRandomErrors) {
    using Code = PlumeCompileMessageCode;
    // 이름은 있지만 인자 수가 맞는 줄이 없다.
    CHECK(LowerErrorIs("Out = rand();", Code::CodeArgumentMismatch, "rand", 1, 7));
    CHECK(LowerErrorIs("Out = rand(1.0, 2);", Code::CodeArgumentMismatch, "rand", 1, 7));
    CHECK(LowerErrorIs("Out = hash(1);", Code::CodeArgumentMismatch, "hash", 1, 7));
    CHECK(LowerErrorIs("Out = hash(1, 2, 3, 4, 5, 6, 7, 8, 9);", Code::CodeArgumentMismatch, "hash",
                       1, 7));
    // x·seed·해시 인자 타입.
    CHECK(LowerErrorIs("Out = rand(true);", Code::CodeArgumentMismatch, "rand", 1, 7));
    CHECK(LowerErrorIs("Out = rand(true, 1, 2, 3);", Code::CodeArgumentMismatch, "rand", 1, 7));
    CHECK(LowerErrorIs("Out = rand_int(1.5, 1, 2, 3);", Code::CodeArgumentMismatch, "rand_int", 1,
                       7));
    CHECK(LowerErrorIs("float4x4 m = 1; Out = rand_float(m).x;", Code::CodeArgumentMismatch,
                       "rand_float", 1, 23));
    CHECK(LowerErrorIs("Out = hash_float(float2(1, 2), 3);", Code::CodeArgumentMismatch,
                       "hash_float", 1, 7));
    CHECK(LowerErrorIs("Out = rand_int(1.5);", Code::CodeArgumentMismatch, "rand_int", 1, 7));
    CHECK(LowerErrorIs("Out = rand_int(int3(1, 2, 3)).x;", Code::CodeArgumentMismatch, "rand_int",
                       1, 7));
    CHECK(LowerErrorIs("Out = rand(1.0, 1.5, 2, 3);", Code::CodeArgumentMismatch, "rand", 1, 7));
    CHECK(LowerErrorIs("Out = rand(1.0, 1, int2(2, 3), 3);", Code::CodeArgumentMismatch, "rand", 1,
                       7));
    CHECK(LowerErrorIs("float4x4 m = 1; Out = rand(m).x;", Code::CodeArgumentMismatch, "rand", 1,
                       23));
    CHECK(LowerErrorIs("Out = hash(1.5, 2);", Code::CodeArgumentMismatch, "hash", 1, 7));
    CHECK(LowerErrorIs("Out = hash(int2(1, 2), 3);", Code::CodeArgumentMismatch, "hash", 1, 7));
    CHECK(
        LowerErrorIs("Out = hash_float(1, 2.5);", Code::CodeArgumentMismatch, "hash_float", 1, 7));
    // 호출은 상수 정수 식이 아니다.
    CHECK(LowerErrorIs("float3 a = 0; Out = a[hash(1, 2)];", Code::CodeUnsupported, "[", 1, 22));
}

TEST(PlumeCompiler_CodeMessageTable) {
    // 모든 code에 영어 문구가 있고, Warning은 StaticSwitchOutOfRange·위치 검사 아홉·
    // CodeImplicitTruncation·InvalidWriteNamespace·DuplicateOutputNode·결합 넷·
    // DefaultPinLinkIgnored·EventSourceDisabled·EmitterOrderCycle·StaticVariableScriptsDiffer·
    // ScriptDeprecated·GpuSimulationNotAvailable(PUD471)뿐이다.
    uint32 warnings = 0;
    for (uint32 index = 0; index < PlumeCompileMessageCodeCount; ++index) {
        const auto code = static_cast<PlumeCompileMessageCode>(index);
        CHECK(!PlumeCompileMessageText(code).IsEmpty());
        warnings += PlumeCompileMessageSeverity(code) == PlumeCompileSeverity::Warning ? 1 : 0;
    }

    CHECK(warnings == LowerWarningCodes);
    CHECK(
        PlumeCompileMessageText(static_cast<PlumeCompileMessageCode>(PlumeCompileMessageCodeCount))
            .IsEmpty());
    using Code = PlumeCompileMessageCode;
    for (const Code code :
         {Code::StaticSwitchOutOfRange, Code::PositionOperand, Code::ComparePositions,
          Code::CodeImplicitTruncation, Code::InvalidWriteNamespace, Code::DuplicateOutputNode,
          Code::DefaultPinLinkIgnored, Code::EventSourceDisabled, Code::EmitterOrderCycle,
          Code::StaticVariableScriptsDiffer}) {
        CHECK(PlumeCompileMessageSeverity(code) == PlumeCompileSeverity::Warning);
    }

    for (const Code code :
         {Code::ScriptTooLarge, Code::InternalError, Code::CodeSyntax, Code::CodeGpuOnly,
          Code::CustomHlslDynamicInputMissingInputs, Code::InvalidDefaultPinMapSource,
          Code::BeginDefaultsOutsideDefault, Code::DefaultPinLinkNotCustom,
          Code::BeginDefaultsShared, Code::EventNotFound, Code::DuplicateEventWrite,
          Code::InvalidEventUse, Code::DuplicateEventRead, Code::EventLayoutMismatch,
          Code::StaticVariableInconsistent}) {
        CHECK(PlumeCompileMessageSeverity(code) == PlumeCompileSeverity::Error);
    }

    CHECK(PlumeCompileMessageText(Code::CustomHlslDynamicInputMissingOutputs) ==
          "Custom hlsl dynamic input signature should have one and only one output.");
}

} // namespace rocks::plume_compiler_test
