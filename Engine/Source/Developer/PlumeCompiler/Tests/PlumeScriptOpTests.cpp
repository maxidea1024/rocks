#include "../Private/PlumeNumericOutput.h"
#include "../Private/PlumeOpLowering.h"
#include <PlumeTestFixtures/PlumeScriptOpTestEnv.h>

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Platform/PlatformMath.h>
#include <PlumeSchema/PlumeOpTable.h>

#include <stdio.h>
#include <TestSupport/Test.h>

// 연산 낮추기 시험이다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.12.5·6.12.6절): 낮추기
// 표가 연산 표 100개를 덮음, 연산마다 VM 실행 값(7.12절 식 — 0 나누기·정수 감김·범위 밖
// 역삼각·주기 핀·도 단위 상수), 실수 꼴과 정수 꼴, Int 입력의 실수 꼴과 f2i, 스칼라 퍼짐·성분 수
// 불일치·Bool 거부, 더한 입력 접기, 줄이는 연산, 비교·논리, 위치 규칙 아홉과 Custom 출력 타입,
// 수치 제한 오류, pinTypes 고정 핀, static 접기 20개. 난수·해시·행렬은
// PlumeScriptOpRandomTests.cpp다.
namespace rocks::plume_compiler_test {

using plume_compiler_detail::FindPlumeOpLowering;
using plume_compiler_detail::PlumeOpLowering;
using plume_compiler_detail::PlumeOpLowerings;

namespace {

constexpr usize OpMathTableSize = 100;
constexpr float OpMathPi = 3.1415926535897932f;
constexpr float OpMathDegreesToRadians = OpMathPi / 180.0f;
constexpr float OpMathRadiansToDegrees = 180.0f / OpMathPi;
// 초월 함수 비교 허용 오차다(상대, 1 근처 절대 — 7.13절 상한 몇 ulp와 배율 곱 하나).
constexpr float OpMathTolerance = 1.0e-5f;
constexpr int32 OpMathIntMax = NumericLimits<int32>::Max();
constexpr int32 OpMathIntMin = NumericLimits<int32>::Min();
constexpr uint32 OpMathPiBits = 0x40490FDBu;
constexpr uint32 OpMathTwoPiBits = 0x40C90FDBu;
constexpr usize OpMathFoldCases = 3;
constexpr float OpMathFoldBase = 10.0f;
constexpr float OpMathFoldTrue = 1.0f;
constexpr float OpMathFoldFalse = 2.0f;
constexpr StringView OpMathFoldPins[OpMathFoldCases] = {"Value if 0", "Value if 1", "Value if 2"};
constexpr StringView OpMathFoldInputs[] = {"SA", "SB", "SC"};
constexpr StringView OpMathFoldEnum = "PlumeCompilerTestOpEnum";
// pinTypes 시험의 저장 리터럴·입력 값이다.
constexpr int32 OpPinTypesLiteral = 3;
constexpr int32 OpPinTypesInput = 5;
// enum 수치 입력 시험의 enum이다(06.12.20 PUD119).
constexpr StringView OpEnumStateName = "PlumeCompilerTestOpState";

float OpMathAbs(float value) noexcept {
    return value < 0.0f ? -value : value;
}

// tolerance가 0이면 bit가 같아야 하고, 아니면 |a − e| ≤ tolerance × max(1, |e|)다.
bool OpMathClose(float actual, float expected, float tolerance) noexcept {
    if (tolerance == 0.0f) {
        return FloatBits(actual) == FloatBits(expected);
    }

    const float scale = OpMathAbs(expected) > 1.0f ? OpMathAbs(expected) : 1.0f;
    return OpMathAbs(actual - expected) <= tolerance * scale;
}

// 실패한 경우의 연산 이름을 남긴다(CHECK 글에 이름이 없다).
bool OpMathReport(bool passed, StringView op) noexcept {
    if (!passed) {
        fprintf(stderr, "Plume op case failed: %.*s\n", static_cast<int>(op.ByteCount()),
                op.Data());
    }

    return passed;
}

// 스칼라 float 입력 연산 하나다(인자 수 arity).
struct OpMathFloatCase {
    StringView op;
    usize arity;
    float a;
    float b;
    float c;
    float expected;
    float tolerance;
};

// 스칼라 int 입력·int 결과 연산 하나다.
struct OpMathIntCase {
    StringView op;
    usize arity;
    int32 a;
    int32 b;
    int32 c;
    int32 expected;
};

// 결과 bool(mask) 하나다.
struct OpMathBoolCase {
    StringView op;
    OpTestArg a;
    OpTestArg b;
    bool expected;
};

void OpMathRunFloat(ScriptEnv& env, const OpMathFloatCase& entry) noexcept {
    const OpTestArg all[] = {OpTestFloat(entry.a), OpTestFloat(entry.b), OpTestFloat(entry.c)};
    const Span<const OpTestArg> args(all, entry.arity);
    ScriptDoc doc(env);
    const PlumeCompiledScript compiled = OpTestCompile(env, doc, entry.op, args, "float");
    CHECK(OpMathReport(compiled.succeeded && compiled.messages.IsEmpty(), entry.op));
    if (!compiled.succeeded) {
        return;
    }

    OpTestRun run(compiled, args);
    CHECK(OpMathReport(OpMathClose(run.Float(), entry.expected, entry.tolerance), entry.op));
}

void OpMathRunInt(ScriptEnv& env, const OpMathIntCase& entry) noexcept {
    const OpTestArg all[] = {OpTestInt(entry.a), OpTestInt(entry.b), OpTestInt(entry.c)};
    const Span<const OpTestArg> args(all, entry.arity);
    ScriptDoc doc(env);
    const PlumeCompiledScript compiled = OpTestCompile(env, doc, entry.op, args, "int");
    CHECK(OpMathReport(compiled.succeeded && compiled.messages.IsEmpty(), entry.op));
    if (!compiled.succeeded) {
        return;
    }

    OpTestRun run(compiled, args);
    CHECK(OpMathReport(run.Int() == entry.expected, entry.op));
}

void OpMathRunBool(ScriptEnv& env, const OpMathBoolCase& entry, usize arity) noexcept {
    const OpTestArg all[] = {entry.a, entry.b};
    const Span<const OpTestArg> args(all, arity);
    ScriptDoc doc(env);
    const PlumeCompiledScript compiled = OpTestCompile(env, doc, entry.op, args, "bool");
    CHECK(OpMathReport(compiled.succeeded && compiled.messages.IsEmpty(), entry.op));
    if (!compiled.succeeded) {
        return;
    }

    OpTestRun run(compiled, args);
    CHECK(OpMathReport(run.Int() == (entry.expected ? OpTestTrue : 0), entry.op));
}

// 컴파일 결과의 메시지가 code 하나(오류)뿐인지다(subject는 보지 않는다).
bool OpMathOnlyError(const PlumeCompiledScript& compiled, PlumeCompileMessageCode code) noexcept {
    return !compiled.succeeded && compiled.messages.Size() == 1 &&
           compiled.messages[0].code == code;
}

// static 입력 노드다(statics 요청 값으로 정해진다).
Guid OpMathStaticInput(ScriptDoc& doc, usize index, StringView type) noexcept {
    return doc.Input(OpMathFoldInputs[index], type, PlumeInputUsage::Parameter, true);
}

// 연산 결과를 노출 선택자로 받는 StaticSwitch다. 정수면 경우 값이 base + 번호, bool이면 참·거짓
// 값이다. 선택자가 static이 아니면 컴파일이 StaticNotResolved로 실패한다.
Guid OpMathFoldSwitch(ScriptEnv& env, ScriptDoc& doc, bool boolean) noexcept {
    PlumeStaticSwitchNodeProperties properties(env.allocator);
    properties.switchType = boolean ? PlumeStaticSwitchType::Bool : PlumeStaticSwitchType::Integer;
    properties.caseCount = static_cast<int32>(OpMathFoldCases);
    properties.exposeAsPin = true;
    env.Pins(properties.outputs, {{"Value", "float"}});
    const Guid choose = doc.Add(PlumeNodeKind::StaticSwitch, properties);
    if (boolean) {
        doc.SetValue(choose, "Value if true", FloatBytes({OpMathFoldTrue}));
        doc.SetValue(choose, "Value if false", FloatBytes({OpMathFoldFalse}));
        return choose;
    }

    for (usize index = 0; index < OpMathFoldCases; ++index) {
        doc.SetValue(choose, OpMathFoldPins[index],
                     FloatBytes({OpMathFoldBase + static_cast<float>(index)}));
    }

    return choose;
}

// static 접기 한 경우다: 입력 타입·값, 결과(정수면 경우 번호, bool이면 0·1).
struct OpMathFoldCase {
    StringView op;
    usize arity;
    StringView types[OpMathFoldCases];
    int32 values[OpMathFoldCases];
    bool boolean;
    int32 expected;
};

void OpMathRunFold(ScriptEnv& env, const OpMathFoldCase& entry) noexcept {
    ScriptDoc doc(env);
    const Guid choose = OpMathFoldSwitch(env, doc, entry.boolean);
    const Guid op = OpTestNode(env, doc, entry.op, entry.arity, "genericNumeric");
    PlumeStaticValue statics[OpMathFoldCases];
    for (usize index = 0; index < entry.arity; ++index) {
        const Guid input = OpMathStaticInput(doc, index, entry.types[index]);
        doc.Connect(input, "Output", op, OpTestPinName(entry.op, index));
        statics[index] = {env.Intern(OpMathFoldInputs[index]), entry.values[index]};
    }

    doc.Connect(op, "Result", choose, "Selector");
    const Guid output = OpTestWriteResult(doc, choose, "Value", "float");
    const PlumeCompiledScript compiled =
        doc.Compile(output, PlumeScriptRole::ParticleUpdate, {},
                    Span<const PlumeStaticValue>(statics, entry.arity));
    CHECK(OpMathReport(compiled.succeeded && compiled.messages.IsEmpty(), entry.op));
    if (!compiled.succeeded) {
        return;
    }

    OpTestRun run(compiled, {});
    const float expected = entry.boolean ? (entry.expected != 0 ? OpMathFoldTrue : OpMathFoldFalse)
                                         : OpMathFoldBase + static_cast<float>(entry.expected);
    CHECK(OpMathReport(run.Float() == expected, entry.op));
}

// 위치 규칙 한 경우다: 입력 타입(성분 값은 1로 채운다), 결과 타입, Warning code(없으면
// InternalError).
struct OpMathPositionCase {
    StringView op;
    usize arity;
    StringView types[OpMathFoldCases];
    StringView result;
    PlumeCompileMessageCode warning;
};

OpTestArg OpMathOnes(StringView type) noexcept {
    if (type == "float") {
        return OpTestFloat(1.0f);
    }

    if (type == "vec2") {
        return OpTestFloats(type, {1.0f, 1.0f});
    }

    return OpTestFloats(type, {1.0f, 1.0f, 1.0f});
}

} // namespace

TEST(PlumeCompiler_OpLoweringCoversTable) {
    // 낮추기 표는 연산 표 100개와 이름이 하나씩 맞는다(6.12.5절).
    const Span<const PlumeOp> ops = PlumeOps();
    const Span<const PlumeOpLowering> lowerings = PlumeOpLowerings();
    CHECK(ops.Size() == OpMathTableSize);
    CHECK(lowerings.Size() == OpMathTableSize);
    for (const PlumeOp& op : ops) {
        const PlumeOpLowering* lowering = FindPlumeOpLowering(op.name);
        CHECK(OpMathReport(lowering != nullptr && lowering->name == op.name, op.name));
        // 접기 칸은 연산 표의 supportsStaticResolution과 같다(UE StaticVariableResolveFunction).
        CHECK(OpMathReport(lowering != nullptr &&
                               (lowering->fold != plume_compiler_detail::PlumeOpFold::None) ==
                                   op.supportsStaticResolution,
                           op.name));
    }

    for (usize index = 0; index < lowerings.Size(); ++index) {
        CHECK(OpMathReport(FindPlumeOp(lowerings[index].name) != nullptr, lowerings[index].name));
        for (usize other = index + 1; other < lowerings.Size(); ++other) {
            CHECK(OpMathReport(lowerings[index].name != lowerings[other].name,
                               lowerings[index].name));
        }
    }

    CHECK(FindPlumeOpLowering("Numeric::Nope") == nullptr);
}

TEST(PlumeCompiler_OpFloatMathExact) {
    // 초월 함수가 아닌 실수 꼴은 7.12절 식과 bit까지 같다(0 나누기 보호·반은 짝수·frac은 floor
    // 기준· fmod는 trunc 기준·sign 0은 0·step은 x ≥ 0).
    const float sqrtTwo = platform::PlatformMath::Sqrt(2.0f);
    const OpMathFloatCase cases[] = {
        {"Numeric::Add", 2, 1.5f, 2.25f, 0.0f, 3.75f, 0.0f},
        {"Numeric::Subtract", 2, 1.5f, 2.25f, 0.0f, -0.75f, 0.0f},
        {"Numeric::Mul", 2, 1.5f, -3.0f, 0.0f, -4.5f, 0.0f},
        {"Numeric::Div", 2, 1.0f, 3.0f, 0.0f, 1.0f / 3.0f, 0.0f},
        {"Numeric::Div", 2, 5.0f, 0.0f, 0.0f, 0.0f, 0.0f},
        {"Numeric::Madd", 3, 2.0f, 3.0f, 0.5f, 6.5f, 0.0f},
        {"Numeric::Lerp", 3, 2.0f, 6.0f, 0.25f, 6.0f * 0.25f + 2.0f * (1.0f - 0.25f), 0.0f},
        {"Numeric::RcpFast", 1, 4.0f, 0.0f, 0.0f, 0.25f, 0.0f},
        {"Numeric::RcpFast", 1, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f},
        {"Numeric::Rcp", 1, 3.0f, 0.0f, 0.0f, 1.0f / 3.0f, 0.0f},
        {"Numeric::Rcp", 1, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f},
        {"Numeric::RSqrt", 1, 4.0f, 0.0f, 0.0f, 0.5f, 0.0f},
        {"Numeric::Sqrt", 1, 2.0f, 0.0f, 0.0f, sqrtTwo, 0.0f},
        {"Numeric::Sqrt", 1, -1.0f, 0.0f, 0.0f, 0.0f, 0.0f},
        {"Numeric::OneMinus", 1, 0.25f, 0.0f, 0.0f, 0.75f, 0.0f},
        {"Numeric::Negate", 1, 2.0f, 0.0f, 0.0f, -2.0f, 0.0f},
        {"Numeric::Abs", 1, -3.0f, 0.0f, 0.0f, 3.0f, 0.0f},
        {"Numeric::Log", 1, -1.0f, 0.0f, 0.0f, 0.0f, 0.0f},
        {"Numeric::PI", 0, 0.0f, 0.0f, 0.0f, OpMathPi, 0.0f},
        {"Numeric::TWO_PI", 0, 0.0f, 0.0f, 0.0f, OpMathPi * 2.0f, 0.0f},
        {"Numeric::DegreesToRadians", 1, 180.0f, 0.0f, 0.0f, OpMathDegreesToRadians * 180.0f, 0.0f},
        {"Numeric::RadiansToDegrees", 1, OpMathPi, 0.0f, 0.0f, OpMathRadiansToDegrees * OpMathPi,
         0.0f},
        {"Numeric::Ceil", 1, 1.25f, 0.0f, 0.0f, 2.0f, 0.0f},
        {"Numeric::Ceil", 1, -1.25f, 0.0f, 0.0f, -1.0f, 0.0f},
        {"Numeric::Floor", 1, -1.25f, 0.0f, 0.0f, -2.0f, 0.0f},
        {"Numeric::Round", 1, 2.5f, 0.0f, 0.0f, 2.0f, 0.0f},
        {"Numeric::Round", 1, 3.5f, 0.0f, 0.0f, 4.0f, 0.0f},
        {"Numeric::Round", 1, -2.5f, 0.0f, 0.0f, -2.0f, 0.0f},
        {"Numeric::Frac", 1, -1.25f, 0.0f, 0.0f, 0.75f, 0.0f},
        {"Numeric::Trunc", 1, -1.75f, 0.0f, 0.0f, -1.0f, 0.0f},
        {"Numeric::FMod", 2, -7.0f, 3.0f, 0.0f, -1.0f, 0.0f},
        {"Numeric::FMod", 2, 7.0f, 0.0f, 0.0f, 0.0f, 0.0f},
        {"Numeric::FModFast", 2, 5.5f, 2.0f, 0.0f, 1.5f, 0.0f},
        {"Numeric::Clamp", 3, 5.0f, 0.0f, 2.0f, 2.0f, 0.0f},
        {"Numeric::Clamp", 3, -1.0f, 0.0f, 2.0f, 0.0f, 0.0f},
        {"Numeric::Min", 2, 3.0f, 1.0f, 0.0f, 1.0f, 0.0f},
        {"Numeric::Max", 2, 3.0f, 1.0f, 0.0f, 3.0f, 0.0f},
        {"Numeric::Pow", 2, -2.0f, 2.0f, 0.0f, 0.0f, 0.0f},
        {"Numeric::Sign", 1, -3.0f, 0.0f, 0.0f, -1.0f, 0.0f},
        {"Numeric::Sign", 1, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f},
        {"Numeric::Sign", 1, 2.0f, 0.0f, 0.0f, 1.0f, 0.0f},
        {"Numeric::Step", 1, -0.5f, 0.0f, 0.0f, 0.0f, 0.0f},
        {"Numeric::Step", 1, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f},
        {"Util::SpawnInterpolation", 0, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f},
    };

    ScriptEnv env;
    for (const OpMathFloatCase& entry : cases) {
        OpMathRunFloat(env, entry);
    }

    // PI·TWO_PI 상수 bit(6.12.5절 표).
    CHECK(FloatBits(OpMathPi) == OpMathPiBits);
    CHECK(FloatBits(OpMathPi * 2.0f) == OpMathTwoPiBits);
}

TEST(PlumeCompiler_OpFloatMathTranscendental) {
    // 초월 함수·주기 핀·도 단위·범위 밖 역삼각(clamp) 값이다(7.13절 정확도 안).
    constexpr float sineHalf = 0.479425538604203f;
    constexpr float cosineOne = 0.5403023058681398f;
    constexpr float tangentHalf = 0.5463024898437905f;
    constexpr float euler = 2.718281828459045f;
    const OpMathFloatCase cases[] = {
        {"Numeric::Exp", 1, 1.0f, 0.0f, 0.0f, euler, OpMathTolerance},
        {"Numeric::Exp2", 1, 3.0f, 0.0f, 0.0f, 8.0f, OpMathTolerance},
        {"Numeric::Log", 1, euler, 0.0f, 0.0f, 1.0f, OpMathTolerance},
        {"Numeric::Log2", 1, 8.0f, 0.0f, 0.0f, 3.0f, OpMathTolerance},
        {"Numeric::Pow", 2, 2.0f, 10.0f, 0.0f, 1024.0f, OpMathTolerance},
        {"Numeric::Sine", 2, 0.25f, 1.0f, 0.0f, 1.0f, OpMathTolerance},
        {"Numeric::Sine(Radians)", 1, 0.5f, 0.0f, 0.0f, sineHalf, OpMathTolerance},
        {"Numeric::Sine(Degrees)", 1, 30.0f, 0.0f, 0.0f, 0.5f, OpMathTolerance},
        {"Numeric::Cosine", 2, 1.0f, 6.0f, 0.0f, 0.5f, OpMathTolerance},
        {"Numeric::Cosine(Radians)", 1, 1.0f, 0.0f, 0.0f, cosineOne, OpMathTolerance},
        {"Numeric::Cosine(Degrees)", 1, 60.0f, 0.0f, 0.0f, 0.5f, OpMathTolerance},
        {"Numeric::Tangent", 2, 1.0f, 8.0f, 0.0f, 1.0f, OpMathTolerance},
        {"Numeric::Tangent(Radians)", 1, 0.5f, 0.0f, 0.0f, tangentHalf, OpMathTolerance},
        {"Numeric::Tangent(Degrees)", 1, 45.0f, 0.0f, 0.0f, 1.0f, OpMathTolerance},
        {"Numeric::ArcSine", 2, 1.0f, 360.0f, 0.0f, 90.0f, OpMathTolerance},
        {"Numeric::ArcSine(Radians)", 1, 2.0f, 0.0f, 0.0f, OpMathPi / 2.0f, OpMathTolerance},
        {"Numeric::ArcSine(Degrees)", 1, 0.5f, 0.0f, 0.0f, 30.0f, OpMathTolerance},
        {"Numeric::ArcCosine", 2, 0.0f, 4.0f, 0.0f, 1.0f, OpMathTolerance},
        {"Numeric::ArcCosine(Radians)", 1, -3.0f, 0.0f, 0.0f, OpMathPi, OpMathTolerance},
        {"Numeric::ArcCosine(Degrees)", 1, 0.5f, 0.0f, 0.0f, 60.0f, OpMathTolerance},
        {"Numeric::ArcTangent", 2, 1.0f, 8.0f, 0.0f, 1.0f, OpMathTolerance},
        {"Numeric::ArcTangent(Radians)", 1, 1.0f, 0.0f, 0.0f, OpMathPi / 4.0f, OpMathTolerance},
        {"Numeric::ArcTangent(Degrees)", 1, 1.0f, 0.0f, 0.0f, 45.0f, OpMathTolerance},
        {"Numeric::ArcTangent2", 3, 1.0f, -1.0f, 360.0f, 135.0f, OpMathTolerance},
        {"Numeric::ArcTangent2(Radians)", 2, 1.0f, 0.0f, 0.0f, OpMathPi / 2.0f, OpMathTolerance},
        {"Numeric::ArcTangent2(Degrees)", 2, -1.0f, -1.0f, 0.0f, -135.0f, OpMathTolerance},
    };

    ScriptEnv env;
    for (const OpMathFloatCase& entry : cases) {
        OpMathRunFloat(env, entry);
    }
}

TEST(PlumeCompiler_OpIntegerMath) {
    // 입력·출력이 모두 int면 정수 꼴(감김·divi 보호·산술 >>·shift 수 & 31), 정수 꼴이 없는 연산은
    // 실수 꼴 뒤 f2i다(HLSL int r = sqrt(i)).
    const OpMathIntCase cases[] = {
        {"Numeric::Add", 2, OpMathIntMax, 1, 0, OpMathIntMin},
        {"Numeric::Subtract", 2, OpMathIntMin, 1, 0, OpMathIntMax},
        {"Numeric::Mul", 2, 65536, 65536, 0, 0},
        {"Numeric::Div", 2, 7, -2, 0, -3},
        {"Numeric::Div", 2, 5, 0, 0, 0},
        {"Numeric::Div", 2, OpMathIntMin, -1, 0, OpMathIntMax},
        {"Numeric::Madd", 3, 3, 4, 5, 17},
        {"Numeric::OneMinus", 1, 5, 0, 0, -4},
        {"Numeric::Negate", 1, OpMathIntMin, 0, 0, OpMathIntMin},
        {"Numeric::Abs", 1, -5, 0, 0, 5},
        {"Numeric::Abs", 1, OpMathIntMin, 0, 0, OpMathIntMin},
        {"Numeric::Sign", 1, 0, 0, 0, 0},
        {"Numeric::Sign", 1, -5, 0, 0, -1},
        {"Numeric::FMod", 2, -7, 3, 0, -1},
        {"Numeric::FMod", 2, 7, 0, 0, 7},
        {"Numeric::FMod", 2, 16777217, 2, 0, 1},
        // FModFast 정수 판도 UE Modulo(int) — i2f를 거치지 않는다(2²⁴ + 1이 반올림되지 않음).
        {"Numeric::FModFast", 2, 7, 0, 0, 7},
        {"Numeric::FModFast", 2, 16777217, 2, 0, 1},
        {"Numeric::FModFast", 2, -7, 3, 0, -1},
        {"Numeric::Clamp", 3, 9, 0, 4, 4},
        {"Numeric::Min", 2, 3, -2, 0, -2},
        {"Numeric::Max", 2, 3, -2, 0, 3},
        {"Integer::BitAnd", 2, 12, 10, 0, 8},
        {"Integer::BitOr", 2, 12, 10, 0, 14},
        {"Integer::BitXOr", 2, 12, 10, 0, 6},
        {"Integer::BitNot", 1, 5, 0, 0, -6},
        {"Integer::BitLShift", 2, 1, 33, 0, 2},
        {"Integer::BitRShift", 2, -16, 2, 0, -4},
        {"Numeric::Sqrt", 1, 10, 0, 0, 3},
        {"Numeric::Exp", 1, 1, 0, 0, 2},
        {"Numeric::Rcp", 1, 4, 0, 0, 0},
        {"Numeric::Step", 1, -3, 0, 0, 0},
        {"Numeric::Step", 1, 5, 0, 0, 1},
        {"Numeric::Dot", 2, 3, 4, 0, 12},
        {"Numeric::Length", 1, -4, 0, 0, 4},
    };

    ScriptEnv env;
    for (const OpMathIntCase& entry : cases) {
        OpMathRunInt(env, entry);
    }
}

TEST(PlumeCompiler_OpMixedAndVectors) {
    ScriptEnv env;
    {
        // int + float: 출력은 float(Largest), int 성분은 i2f.
        const OpTestArg args[] = {OpTestInt(2), OpTestFloat(0.5f)};
        ScriptDoc doc(env);
        const PlumeCompiledScript compiled = OpTestCompile(env, doc, "Numeric::Add", args, "float");
        REQUIRE(compiled.succeeded);
        OpTestRun run(compiled, args);
        CHECK(run.Float() == 2.5f);
    }

    {
        // 스칼라는 모든 성분에 퍼진다.
        const OpTestArg args[] = {OpTestFloats("vec3", {1.0f, 2.0f, 3.0f}), OpTestFloat(10.0f)};
        ScriptDoc doc(env);
        const PlumeCompiledScript compiled = OpTestCompile(env, doc, "Numeric::Add", args, "vec3");
        REQUIRE(compiled.succeeded);
        OpTestRun run(compiled, args);
        CHECK(run.Float(0) == 11.0f);
        CHECK(run.Float(1) == 12.0f);
        CHECK(run.Float(2) == 13.0f);
    }

    {
        // 성분끼리 곱한다.
        const OpTestArg args[] = {OpTestFloats("vec3", {1.0f, 2.0f, 3.0f}),
                                  OpTestFloats("vec3", {2.0f, 3.0f, 4.0f})};
        ScriptDoc doc(env);
        const PlumeCompiledScript compiled = OpTestCompile(env, doc, "Numeric::Mul", args, "vec3");
        REQUIRE(compiled.succeeded);
        OpTestRun run(compiled, args);
        CHECK(run.Float(0) == 2.0f);
        CHECK(run.Float(1) == 6.0f);
        CHECK(run.Float(2) == 12.0f);
    }

    {
        // 성분마다 같은 연산(Sine(Radians) vec2).
        const OpTestArg args[] = {OpTestFloats("vec2", {0.0f, 0.5f})};
        ScriptDoc doc(env);
        const PlumeCompiledScript compiled =
            OpTestCompile(env, doc, "Numeric::Sine(Radians)", args, "vec2");
        REQUIRE(compiled.succeeded);
        OpTestRun run(compiled, args);
        CHECK(run.Float(0) == 0.0f);
        CHECK(OpMathClose(run.Float(1), 0.479425538604203f, OpMathTolerance));
    }

    {
        // 성분 수 불일치(vec3 + vec2)는 오류다(HLSL처럼 자르지 않는다).
        const OpTestArg args[] = {OpTestFloats("vec3", {1.0f, 2.0f, 3.0f}),
                                  OpTestFloats("vec2", {1.0f, 2.0f})};
        ScriptDoc doc(env);
        const PlumeCompiledScript compiled = OpTestCompile(env, doc, "Numeric::Add", args, "vec3");
        CHECK(OpMathOnlyError(compiled, PlumeCompileMessageCode::IncompatibleOperandTypes));
    }

    {
        // Bool 성분은 논리 연산만 받는다.
        const OpTestArg args[] = {OpTestBool(true), OpTestFloat(1.0f)};
        ScriptDoc doc(env);
        const PlumeCompiledScript compiled = OpTestCompile(env, doc, "Numeric::Add", args, "float");
        CHECK(OpMathOnlyError(compiled, PlumeCompileMessageCode::IncompatibleOperandTypes));
    }

    {
        // bit 연산은 정수 꼴만 있다(int 핀).
        const OpTestArg args[] = {OpTestInt(6), OpTestInt(3)};
        ScriptDoc doc(env);
        const PlumeCompiledScript compiled =
            OpTestCompile(env, doc, "Integer::BitAnd", args, "int");
        REQUIRE(compiled.succeeded);
        OpTestRun run(compiled, args);
        CHECK(run.Int() == 2);
    }
}

TEST(PlumeCompiler_OpAddedInputs) {
    // 더한 입력은 왼쪽부터 접는다(UE CreateHlslForAddedInputs).
    ScriptEnv env;
    const OpMathFloatCase floats[] = {
        {"Numeric::Add", 3, 1.0f, 2.0f, 4.0f, 7.0f, 0.0f},
        {"Numeric::Subtract", 3, 10.0f, 3.0f, 2.0f, 5.0f, 0.0f},
        {"Numeric::Mul", 3, 2.0f, 3.0f, 4.0f, 24.0f, 0.0f},
        {"Numeric::Min", 3, 5.0f, 3.0f, 4.0f, 3.0f, 0.0f},
        {"Numeric::Max", 3, 5.0f, 3.0f, 7.0f, 7.0f, 0.0f},
    };

    for (const OpMathFloatCase& entry : floats) {
        OpMathRunFloat(env, entry);
    }

    {
        const OpTestArg args[] = {OpTestInt(1), OpTestInt(2), OpTestInt(4)};
        ScriptDoc doc(env);
        const PlumeCompiledScript compiled =
            OpTestCompile(env, doc, "Integer::BitOr", args, "int", "int");
        REQUIRE(compiled.succeeded);
        OpTestRun run(compiled, args);
        CHECK(run.Int() == 7);
    }

    for (const bool last : {true, false}) {
        const OpTestArg args[] = {OpTestBool(true), OpTestBool(true), OpTestBool(last)};
        ScriptDoc doc(env);
        const PlumeCompiledScript compiled =
            OpTestCompile(env, doc, "Boolean::LogicAnd", args, "bool", "bool");
        REQUIRE(compiled.succeeded);
        OpTestRun run(compiled, args);
        CHECK(run.Int() == (last ? OpTestTrue : 0));
    }
}

TEST(PlumeCompiler_OpPinTypes) {
    // pinTypes로 고정한 핀은 고정 핀처럼 읽는다(6.12.5절 1단계, UE 저장 핀 타입): 잇지 않으면
    // 저장 값, 저장 값이 없으면 그 타입의 0이다(표 기본 문자열은 쓰지 않는다). Mul은 표 기본값이
    // "1.0"이라 기본 문자열을 쓰면 A가 그대로 나와 0과 구별된다.
    ScriptEnv env;
    for (const bool stored : {true, false}) {
        ScriptDoc doc(env);
        PlumeOpNodeProperties properties(env.allocator);
        properties.op = env.Intern("Numeric::Mul");
        REQUIRE(properties.pinTypes.TryPushBack(env.Pin({"B", "int"})));
        const Guid op = doc.Add(PlumeNodeKind::Op, properties);
        if (stored) {
            doc.SetValue(op, "B", IntBytes({OpPinTypesLiteral}));
        }

        const Guid input = doc.Input(OpTestInputNames[0], "int", PlumeInputUsage::Parameter);
        doc.Connect(input, "Output", op, "A");
        const Guid output = OpTestWriteResult(doc, op, "Result", "int");
        const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::ParticleUpdate);
        REQUIRE(compiled.succeeded && compiled.messages.IsEmpty());
        const OpTestArg args[] = {OpTestInt(OpPinTypesInput)};
        OpTestRun run(compiled, args);
        CHECK(run.Int() == (stored ? OpPinTypesInput * OpPinTypesLiteral : 0));
    }

    {
        // 수치 제한은 고정 핀 타입도 본다: Rand Integer의 Max를 float로 고정하면 잇지 않아도
        // FloatNumericInput이다.
        ScriptDoc doc(env);
        PlumeOpNodeProperties properties(env.allocator);
        properties.op = env.Intern("Numeric::Rand Integer");
        REQUIRE(properties.pinTypes.TryPushBack(env.Pin({"Max", "float"})));
        const Guid op = doc.Add(PlumeNodeKind::Op, properties);
        const Guid output = OpTestWriteResult(doc, op, "Result", "int");
        const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::ParticleUpdate);
        CHECK(OnlyMessage(compiled, PlumeCompileMessageCode::FloatNumericInput,
                          "Numeric::Rand Integer"));
    }
}

TEST(PlumeCompiler_OpReductions) {
    // Dot·Length·Normalize·DistancePos는 k 순서 mul·mad(7.12절 — 반올림 두 번), Noise는 1·2·3차원.
    ScriptEnv env;
    {
        const OpTestArg args[] = {OpTestFloats("vec3", {1.0f, 2.0f, 3.0f}),
                                  OpTestFloats("vec3", {4.0f, 5.0f, 6.0f})};
        ScriptDoc doc(env);
        const PlumeCompiledScript compiled = OpTestCompile(env, doc, "Numeric::Dot", args, "float");
        REQUIRE(compiled.succeeded);
        OpTestRun run(compiled, args);
        CHECK(run.Float() == 32.0f);
    }

    {
        // 스칼라 B는 성분마다 퍼진다: 1×2 + 2×2 + 3×2.
        const OpTestArg args[] = {OpTestFloats("vec3", {1.0f, 2.0f, 3.0f}), OpTestFloat(2.0f)};
        ScriptDoc doc(env);
        const PlumeCompiledScript compiled = OpTestCompile(env, doc, "Numeric::Dot", args, "float");
        REQUIRE(compiled.succeeded);
        OpTestRun run(compiled, args);
        CHECK(run.Float() == 12.0f);
    }

    {
        const OpTestArg args[] = {OpTestFloats("vec3", {3.0f, 4.0f, 0.0f})};
        ScriptDoc doc(env);
        const PlumeCompiledScript compiled =
            OpTestCompile(env, doc, "Numeric::Length", args, "float");
        REQUIRE(compiled.succeeded);
        OpTestRun run(compiled, args);
        CHECK(run.Float() == 5.0f);
    }

    {
        const OpTestArg args[] = {OpTestFloats("vec3", {3.0f, 0.0f, 4.0f})};
        ScriptDoc doc(env);
        const PlumeCompiledScript compiled =
            OpTestCompile(env, doc, "Numeric::Normalize", args, "vec3");
        REQUIRE(compiled.succeeded);
        OpTestRun run(compiled, args);
        const float inverse = 1.0f / platform::PlatformMath::Sqrt(25.0f);
        CHECK(run.Float(0) == 3.0f * inverse);
        CHECK(run.Float(1) == 0.0f);
        CHECK(run.Float(2) == 4.0f * inverse);
    }

    {
        const OpTestArg args[] = {OpTestFloats("position", {1.0f, 2.0f, 3.0f}),
                                  OpTestFloats("position", {4.0f, 6.0f, 3.0f})};
        ScriptDoc doc(env);
        const PlumeCompiledScript compiled =
            OpTestCompile(env, doc, "Numeric::DistancePos", args, "float");
        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        OpTestRun run(compiled, args);
        CHECK(run.Float() == 5.0f);
    }

    for (const StringView type : {StringView("float"), StringView("vec2"), StringView("vec3")}) {
        const OpTestArg args[] = {OpMathOnes(type)};
        ScriptDoc doc(env);
        const PlumeCompiledScript compiled =
            OpTestCompile(env, doc, "Numeric::Noise", args, "float");
        REQUIRE(compiled.succeeded);
        OpTestRun run(compiled, args);
        CHECK(run.Float() >= -1.0f && run.Float() <= 1.0f);
    }

    {
        // 4차원 noise는 없다(UE "Only 1, 2 and 3D noise is available").
        const OpTestArg args[] = {OpTestFloats("vec4", {1.0f, 2.0f, 3.0f, 4.0f})};
        ScriptDoc doc(env);
        const PlumeCompiledScript compiled =
            OpTestCompile(env, doc, "Numeric::Noise", args, "float");
        CHECK(OpMathOnlyError(compiled, PlumeCompileMessageCode::IncompatibleOperandTypes));
    }
}

TEST(PlumeCompiler_OpCompareAndLogic) {
    // 비교는 성분마다 비교 뒤 logic_and(NEQ는 logic_or)로 접는다. 결과는 mask다.
    const OpTestArg one = OpTestFloat(1.0f);
    const OpTestArg two = OpTestFloat(2.0f);
    const OpTestArg low = OpTestFloats("vec3", {1.0f, 2.0f, 3.0f});
    const OpTestArg mixed = OpTestFloats("vec3", {2.0f, 3.0f, 3.0f});
    const OpTestArg high = OpTestFloats("vec3", {2.0f, 3.0f, 4.0f});
    const OpTestArg tail = OpTestFloats("vec3", {1.0f, 2.0f, 4.0f});
    const OpMathBoolCase cases[] = {
        {"Numeric::CmpLT", one, two, true},
        {"Numeric::CmpLE", two, two, true},
        {"Numeric::CmpGT", one, two, false},
        {"Numeric::CmpGE", two, two, true},
        {"Numeric::CmpEQ", two, two, true},
        {"Numeric::CmpNEQ", two, two, false},
        {"Numeric::CmpLT", OpTestInt(-1), OpTestInt(1), true},
        {"Numeric::CmpLT", low, mixed, false},
        {"Numeric::CmpLT", low, high, true},
        {"Numeric::CmpNEQ", low, tail, true},
        {"Numeric::CmpNEQ", low, low, false},
        {"Numeric::CmpLT", low, OpTestFloat(2.5f), false},
        {"Integer::EnumEq", OpTestInt(3), OpTestInt(3), true},
        {"Integer::EnumNEq", OpTestInt(3), OpTestInt(3), false},
        {"Boolean::LogicAnd", OpTestBool(true), OpTestBool(false), false},
        {"Boolean::LogicOr", OpTestBool(true), OpTestBool(false), true},
        {"Boolean::LogicEq", OpTestBool(true), OpTestBool(true), true},
        {"Boolean::LogicEq", OpTestBool(true), OpTestBool(false), false},
        {"Boolean::LogicNEq", OpTestBool(true), OpTestBool(false), true},
    };

    ScriptEnv env;
    for (const OpMathBoolCase& entry : cases) {
        OpMathRunBool(env, entry, 2);
    }

    OpMathRunBool(env, {"Boolean::LogicNot", OpTestBool(false), {}, true}, 1);
    OpMathRunBool(env, {"Boolean::LogicNot", OpTestBool(true), {}, false}, 1);
}

TEST(PlumeCompiler_OpPositionRules) {
    // 위치 규칙 아홉(UE InputTypeValidationFunction — Warning, 컴파일은 잇는다)과 Custom 출력
    // 타입(UE CustomNumericResolveFunction).
    constexpr PlumeCompileMessageCode none = PlumeCompileMessageCode::InternalError;
    const OpMathPositionCase cases[] = {
        {"Numeric::Mul",
         2,
         {"position", "float"},
         "position",
         PlumeCompileMessageCode::PositionOperand},
        {"Numeric::Add", 2, {"position", "vec3"}, "position", none},
        {"Numeric::Add",
         2,
         {"position", "position"},
         "position",
         PlumeCompileMessageCode::AddPositions},
        {"Numeric::Subtract", 2, {"position", "vec3"}, "position", none},
        {"Numeric::Subtract", 2, {"position", "position"}, "vec3", none},
        {"Numeric::Subtract",
         3,
         {"position", "position", "position"},
         "vec3",
         PlumeCompileMessageCode::SubtractPositions},
        {"Numeric::Madd", 3, {"vec3", "float", "position"}, "position", none},
        {"Numeric::Madd",
         3,
         {"position", "float", "vec3"},
         "position",
         PlumeCompileMessageCode::MultiplyAddPositions},
        {"Numeric::Lerp", 3, {"position", "position", "float"}, "position", none},
        {"Numeric::Lerp",
         3,
         {"position", "vec3", "float"},
         "position",
         PlumeCompileMessageCode::LerpPositions},
        {"Numeric::Clamp", 3, {"position", "position", "position"}, "position", none},
        {"Numeric::Clamp",
         3,
         {"position", "vec3", "vec3"},
         "position",
         PlumeCompileMessageCode::ClampPositions},
        {"Numeric::Min", 2, {"position", "position"}, "position", none},
        {"Numeric::Min",
         2,
         {"position", "vec3"},
         "position",
         PlumeCompileMessageCode::MinPositions},
        {"Numeric::Max",
         2,
         {"position", "vec3"},
         "position",
         PlumeCompileMessageCode::MaxPositions},
        {"Numeric::CmpLT", 2, {"position", "position"}, "bool", none},
        {"Numeric::CmpLT",
         2,
         {"position", "vec3"},
         "bool",
         PlumeCompileMessageCode::ComparePositions},
    };

    ScriptEnv env;
    for (const OpMathPositionCase& entry : cases) {
        OpTestArg args[OpMathFoldCases];
        for (usize index = 0; index < entry.arity; ++index) {
            args[index] = OpMathOnes(entry.types[index]);
        }

        ScriptDoc doc(env);
        const PlumeCompiledScript compiled = OpTestCompile(
            env, doc, entry.op, Span<const OpTestArg>(args, entry.arity), entry.result);
        if (entry.warning == none) {
            CHECK(OpMathReport(compiled.succeeded && compiled.messages.IsEmpty(), entry.op));
        } else {
            CHECK(OpMathReport(OnlyWarning(compiled, entry.warning, entry.op), entry.op));
        }
    }

    {
        // position + vec3 값.
        const OpTestArg args[] = {OpTestFloats("position", {1.0f, 2.0f, 3.0f}),
                                  OpTestFloats("vec3", {10.0f, 20.0f, 30.0f})};
        ScriptDoc doc(env);
        const PlumeCompiledScript compiled =
            OpTestCompile(env, doc, "Numeric::Add", args, "position");
        REQUIRE(compiled.succeeded);
        OpTestRun run(compiled, args);
        CHECK(run.Float(0) == 11.0f);
        CHECK(run.Float(1) == 22.0f);
        CHECK(run.Float(2) == 33.0f);
    }
}

TEST(PlumeCompiler_OpNumericRestrictions) {
    // 정수만·실수만 받는 연산(UE bNumericsCanBeFloats·bNumericsCanBeIntegers)은 다른 입력을
    // 오류로 막는다. subject는 연산 이름이다.
    ScriptEnv env;
    {
        const OpTestArg args[] = {OpTestFloat(2.0f)};
        ScriptDoc doc(env);
        const PlumeCompiledScript compiled =
            OpTestCompile(env, doc, "Numeric::Rand Integer", args, "int");
        CHECK(OnlyMessage(compiled, PlumeCompileMessageCode::FloatNumericInput,
                          "Numeric::Rand Integer"));
    }

    {
        const OpTestArg args[] = {OpTestInt(2)};
        ScriptDoc doc(env);
        const PlumeCompiledScript compiled =
            OpTestCompile(env, doc, "Numeric::Rand Float", args, "float");
        CHECK(OnlyMessage(compiled, PlumeCompileMessageCode::IntegerNumericInput,
                          "Numeric::Rand Float"));
    }

    {
        const OpTestArg args[] = {OpTestFloat(2.0f), OpTestInt(1), OpTestInt(2), OpTestInt(3)};
        ScriptDoc doc(env);
        const PlumeCompiledScript compiled =
            OpTestCompile(env, doc, "Numeric::SeededRand Integer", args, "int");
        CHECK(OnlyMessage(compiled, PlumeCompileMessageCode::FloatNumericInput,
                          "Numeric::SeededRand Integer"));
    }

    {
        const OpTestArg args[] = {OpTestInt(2), OpTestInt(1), OpTestInt(2), OpTestInt(3)};
        ScriptDoc doc(env);
        const PlumeCompiledScript compiled =
            OpTestCompile(env, doc, "Numeric::SeededRand Float", args, "float");
        CHECK(OnlyMessage(compiled, PlumeCompileMessageCode::IntegerNumericInput,
                          "Numeric::SeededRand Float"));
    }
}

TEST(PlumeCompiler_OpStaticFolding) {
    // supportsStaticResolution 연산 20개는 static 입력 모두면 static 값을 낸다(UE
    // StaticVariableResolveFunction) — 노출 선택자 StaticSwitch가 받는다(static이 아니면
    // StaticNotResolved). 정수는 감기고 나누기는 divi 규칙이다.
    const OpMathFoldCase cases[] = {
        {"Numeric::Add", 2, {"int", "int"}, {1, 1}, false, 2},
        {"Numeric::Subtract", 2, {"int", "int"}, {OpMathIntMin, OpMathIntMax}, false, 1},
        {"Numeric::Mul", 2, {"int", "int"}, {65536, 65536}, false, 0},
        {"Numeric::Div", 2, {"int", "int"}, {7, 3}, false, 2},
        {"Numeric::Div", 2, {"int", "int"}, {5, 0}, false, 0},
        {"Numeric::OneMinus", 1, {"int"}, {0}, false, 1},
        {"Numeric::Negate", 1, {"int"}, {-2}, false, 2},
        {"Integer::SelectStaticInt", 3, {"bool", "int", "int"}, {1, 2, 1}, false, 2},
        {"Integer::SelectStaticInt", 3, {"bool", "int", "int"}, {0, 2, 1}, false, 1},
        {"Numeric::CmpLT", 2, {"int", "int"}, {1, 2}, true, 1},
        {"Numeric::CmpLE", 2, {"int", "int"}, {3, 2}, true, 0},
        {"Numeric::CmpGT", 2, {"int", "int"}, {3, 2}, true, 1},
        {"Numeric::CmpGE", 2, {"int", "int"}, {1, 2}, true, 0},
        {"Numeric::CmpEQ", 2, {"int", "int"}, {2, 2}, true, 1},
        {"Numeric::CmpNEQ", 2, {"int", "int"}, {2, 2}, true, 0},
        {"Integer::EnumEq", 2, {"int", "int"}, {4, 4}, true, 1},
        {"Integer::EnumNEq", 2, {"int", "int"}, {4, 5}, true, 1},
        {"Boolean::LogicAnd", 2, {"bool", "bool"}, {1, 0}, true, 0},
        {"Boolean::LogicOr", 2, {"bool", "bool"}, {1, 0}, true, 1},
        {"Boolean::LogicNot", 1, {"bool"}, {0}, true, 1},
        {"Boolean::LogicEq", 2, {"bool", "bool"}, {1, 1}, true, 1},
        {"Boolean::LogicNEq", 2, {"bool", "bool"}, {1, 1}, true, 0},
    };

    ScriptEnv env;
    for (const OpMathFoldCase& entry : cases) {
        OpMathRunFold(env, entry);
    }

    // static이 아닌 입력이면 접지 않아 선택자가 static이 아니다.
    ScriptDoc doc(env);
    const Guid choose = OpMathFoldSwitch(env, doc, false);
    const Guid op = doc.Op("Numeric::Add");
    const Guid dynamic = doc.Input("Engine.ExecIndex", "int", PlumeInputUsage::Parameter);
    const Guid fixed = OpMathStaticInput(doc, 0, "int");
    doc.Connect(dynamic, "Output", op, "A");
    doc.Connect(fixed, "Output", op, "B");
    doc.Connect(op, "Result", choose, "Selector");
    const Guid output = OpTestWriteResult(doc, choose, "Value", "float");
    const PlumeCompiledScript compiled = doc.Compile(output, PlumeScriptRole::ParticleUpdate);
    CHECK(OpMathOnlyError(compiled, PlumeCompileMessageCode::StaticNotResolved));
}

TEST(PlumeCompiler_OpStaticFoldingEdges) {
    ScriptEnv env;
    {
        // INT32_MIN / −1은 divi 규칙으로 INT32_MAX다 — 정수 분기는 끝 경우로 자르고 Warning.
        ScriptDoc doc(env);
        const Guid choose = OpMathFoldSwitch(env, doc, false);
        const Guid op = doc.Op("Numeric::Div");
        const PlumeStaticValue statics[] = {{env.Intern(OpMathFoldInputs[0]), OpMathIntMin},
                                            {env.Intern(OpMathFoldInputs[1]), -1}};
        doc.Connect(OpMathStaticInput(doc, 0, "int"), "Output", op, "A");
        doc.Connect(OpMathStaticInput(doc, 1, "int"), "Output", op, "B");
        doc.Connect(op, "Result", choose, "Selector");
        const Guid output = OpTestWriteResult(doc, choose, "Value", "float");
        const PlumeCompiledScript compiled =
            doc.Compile(output, PlumeScriptRole::ParticleUpdate, {}, statics);
        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.Size() == 1);
        CHECK(CountMessages(compiled, PlumeCompileMessageCode::StaticSwitchOutOfRange) == 1);
        OpTestRun run(compiled, {});
        CHECK(run.Float() == OpMathFoldBase + static_cast<float>(OpMathFoldCases - 1));
    }

    {
        // static bool은 0·1로 맞춘다(UE GetValue<bool>): 기본값 byte의 참(mask −1)과 CmpLT 접기
        // 결과(1)가 LogicEq에서 같다.
        ScriptDoc doc(env);
        const Guid choose = OpMathFoldSwitch(env, doc, true);
        const Array<uint8> maskTrue = IntBytes({OpTestTrue});
        const Guid flag =
            doc.Input(OpMathFoldInputs[0], "bool", PlumeInputUsage::Parameter, true, &maskTrue);
        const Guid less = doc.Op("Numeric::CmpLT");
        doc.Connect(OpMathStaticInput(doc, 1, "int"), "Output", less, "A");
        doc.Connect(OpMathStaticInput(doc, 2, "int"), "Output", less, "B");
        const Guid equal = doc.Op("Boolean::LogicEq");
        doc.Connect(flag, "Output", equal, "A");
        doc.Connect(less, "Result", equal, "B");
        doc.Connect(equal, "Result", choose, "Selector");
        const Guid output = OpTestWriteResult(doc, choose, "Value", "float");
        const PlumeStaticValue statics[] = {{env.Intern(OpMathFoldInputs[1]), 1},
                                            {env.Intern(OpMathFoldInputs[2]), 2}};
        const PlumeCompiledScript compiled =
            doc.Compile(output, PlumeScriptRole::ParticleUpdate, {}, statics);
        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        OpTestRun run(compiled, {});
        CHECK(run.Float() == OpMathFoldTrue);
    }

    {
        // enum 출력도 접는다(int32 기반 static 타입): enum{A, B, C}의 B + B = C.
        const PlumeEnumValue values[] = {{"A", 0}, {"B", 1}, {"C", 2}};
        auto registered = PlumeTypeRegistry::RegisterEnum(OpMathFoldEnum, values);
        REQUIRE(static_cast<bool>(registered));
        ScriptDoc doc(env);
        PlumeStaticSwitchNodeProperties properties(env.allocator);
        properties.switchType = PlumeStaticSwitchType::Enum;
        properties.enumType = env.Intern(OpMathFoldEnum);
        properties.exposeAsPin = true;
        env.Pins(properties.outputs, {{"Value", "float"}});
        const Guid choose = doc.Add(PlumeNodeKind::StaticSwitch, properties);
        const StringView cases[] = {"Value if A", "Value if B", "Value if C"};
        for (usize index = 0; index < OpMathFoldCases; ++index) {
            doc.SetValue(choose, cases[index],
                         FloatBytes({OpMathFoldBase + static_cast<float>(index)}));
        }

        const Guid op = doc.Op("Numeric::Add");
        doc.Connect(OpMathStaticInput(doc, 0, OpMathFoldEnum), "Output", op, "A");
        doc.Connect(OpMathStaticInput(doc, 1, OpMathFoldEnum), "Output", op, "B");
        doc.Connect(op, "Result", choose, "Selector");
        const Guid output = OpTestWriteResult(doc, choose, "Value", "float");
        const PlumeStaticValue statics[] = {{env.Intern(OpMathFoldInputs[0]), 1},
                                            {env.Intern(OpMathFoldInputs[1]), 1}};
        const PlumeCompiledScript compiled =
            doc.Compile(output, PlumeScriptRole::ParticleUpdate, {}, statics);
        REQUIRE(compiled.succeeded);
        CHECK(compiled.messages.IsEmpty());
        OpTestRun run(compiled, {});
        CHECK(run.Float() == OpMathFoldBase + 2.0f);
    }
}

TEST(PlumeCompiler_OpEnumNumericInput) {
    // 일반 수치 핀은 enum으로 풀린다(UE IsValidNumericInput — 06.12.20 PUD119): Particle State의
    // ExecutionState != Active 모양이다. A는 잇고 B는 저장 리터럴(Active = 0)이며 비교는 int
    // 꼴이다. 두 꼴을 본다: 변환기가 내는 꼴(A는 pinTypes 없이 일반 수치로 남아 연결 값 enum을 받고
    // B만 pinTypes enum — UE ResolveNumericPins)과, 편집기에서 A도 pinTypes로 enum을 단 꼴이다.
    // ScriptDoc::Connect는 스키마 연결 판정 없이 edge만 넣으므로 가져온 그래프와 같다.
    const PlumeEnumValue values[] = {{"Active", 0}, {"Inactive", 1}, {"Complete", 3}};
    auto registered = PlumeTypeRegistry::RegisterEnum(OpEnumStateName, values);
    REQUIRE(static_cast<bool>(registered));
    const PlumeTypeId state = registered.Value();
    ScriptEnv env;
    const int32 inputs[] = {0, 1, 3};
    const bool typedA[] = {false, true};
    for (const bool typeA : typedA) {
        for (const int32 input : inputs) {
            ScriptDoc doc(env);
            PlumeOpNodeProperties properties(env.allocator);
            properties.op = env.Intern("Numeric::CmpNEQ");
            if (typeA) {
                REQUIRE(properties.pinTypes.TryPushBack(env.Pin({"A", OpEnumStateName})));
            }

            REQUIRE(properties.pinTypes.TryPushBack(env.Pin({"B", OpEnumStateName})));
            const Guid op = doc.Add(PlumeNodeKind::Op, properties);
            doc.SetValue(op, "B", IntBytes({0}));
            const Guid source =
                doc.Input(OpTestInputNames[0], OpEnumStateName, PlumeInputUsage::Parameter);
            doc.Connect(source, "Output", op, "A");
            const Guid output = OpTestWriteResult(doc, op, "Result", "bool");
            const PlumeCompiledScript compiled =
                doc.Compile(output, PlumeScriptRole::ParticleUpdate);
            REQUIRE(compiled.succeeded && compiled.messages.IsEmpty());
            const OpTestArg args[] = {OpTestInts(OpEnumStateName, {input})};
            OpTestRun run(compiled, args);
            CHECK(run.Int() == (input != 0 ? OpTestTrue : 0));
        }
    }

    // 수치 출력 타입: enum은 UE OrderedNumericTypes에 없어 차례 -1이고(Largest에서 int가 이긴다),
    // Scalar 규칙에서는 IntStructs 쪽이다(enum의 GetStruct = IntStruct).
    using plume_compiler_detail::PlumeNumericOutputType;
    const PlumeTypeId enumInt[] = {state, PlumeTypes::Int};
    const PlumeTypeId intEnum[] = {PlumeTypes::Int, state};
    const PlumeTypeId enumOnly[] = {state, state};
    const PlumeTypeId enumBool[] = {state, PlumeTypes::Bool};
    CHECK(PlumeNumericOutputType(enumInt, PlumeNumericOutputTypeSelection::Largest) ==
          PlumeTypes::Int);
    CHECK(PlumeNumericOutputType(intEnum, PlumeNumericOutputTypeSelection::Largest) ==
          PlumeTypes::Int);
    CHECK(PlumeNumericOutputType(enumOnly, PlumeNumericOutputTypeSelection::Largest) == state);
    CHECK(PlumeNumericOutputType(enumOnly, PlumeNumericOutputTypeSelection::Scalar) ==
          PlumeTypes::Int);
    CHECK(PlumeNumericOutputType(enumBool, PlumeNumericOutputTypeSelection::Scalar) ==
          PlumeTypes::Int);
}

} // namespace rocks::plume_compiler_test
