#include <PlumeTestFixtures/PlumeCompilerTestEnv.h>
#include <PlumeTestFixtures/PlumeCompilerTestLogs.h>

#include <Base/NumericLimits.h>
#include <Core/Text/StringBuilder.h>
#include <PlumeCompiler/PlumeIrOptimize.h>
#include <PlumeCompiler/PlumeIrSignature.h>
#include <PlumeCompiler/PlumeIrText.h>
#include <PlumeVm/PlumeVmProgramBuilder.h>
#include <TestSupport/Test.h>

// IR 최적화 시험이다(Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.10-Pu4dTests.ko.md PU4d1):
// 조립기 합치기, 접기 IR 글, 상수 조건 select, 접은 bit = 실행 bit, 나눠 실행, 거부.
namespace rocks::plume_compiler_test {

namespace {

constexpr uint32 OptimizeTestSetCount = 5;
constexpr float OptimizeTestX = 2.5f;
constexpr uint32 OptimizeTestNanBits = 0x7FC00000u;
constexpr uint32 OptimizeTestInfinityBits = 0x7F800000u;
constexpr uint32 OptimizeTestSignalingNanBits = 0x7F800001u;
constexpr uint32 OptimizeTestNegativeInfinityBits = 0xFF800000u;
constexpr uint32 OptimizeTestDenormalBits = 1u;
constexpr usize OptimizeTestRows = 8;
constexpr usize OptimizeTestIdRows = 4;
constexpr uint32 OptimizeBoolMask = 0xFFFFFFFFu;
constexpr float OptimizeTestUniform = 0.5f;
// 리터럴 한도를 넘는 서로 다른 접은 값 수다.
constexpr uint32 OptimizeTestManyLiterals = PlumeVmBuilderMaxLiterals + 20u;
// 접기 실행 한 번의 성분 종류마다 출력 수 상한(데이터셋 layout 칸이 uint16)을 넘는 경계 값 수다.
constexpr uint32 OptimizeTestManyFolds = NumericLimits<uint16>::Max() + 10u;
constexpr StringView OptimizeRegisterTemplate =
    "Plume VM backend ran out of registers at IR instruction {Index} (limit {Limit})";

// 입력 값 묶음 set의 index번째 상수다(0으로 나누기·quiet·signaling NaN·무한·비정규·INT_MIN 경계
// 포함). float은 bit로 넣어 NaN payload를 지킨다.
PlumeIrValue OptimizeTestConstant(PlumeIrBuilder& ir, PlumeIrType type, uint32 set,
                                  uint32 index) noexcept {
    const uint32 floats[OptimizeTestSetCount][PlumeIrMaxComputeInputs] = {
        {FloatBits(0.7f), FloatBits(2.0f), FloatBits(-0.25f)},
        {FloatBits(0.0f), FloatBits(0.0f), FloatBits(0.0f)},
        {FloatBits(-1.0f), FloatBits(1.0e30f), FloatBits(-0.0f)},
        {OptimizeTestNanBits, OptimizeTestInfinityBits, FloatBits(3.0f)},
        {OptimizeTestSignalingNanBits, OptimizeTestNegativeInfinityBits, OptimizeTestDenormalBits}};
    const int32 ints[OptimizeTestSetCount][PlumeIrMaxComputeInputs] = {
        {7, -3, 2},
        {0, 0, 0},
        {NumericLimits<int32>::Min(), -1, 5},
        {-7, 3, 31},
        {NumericLimits<int32>::Max(), 1, -1}};
    const bool bools[OptimizeTestSetCount][PlumeIrMaxComputeInputs] = {{true, false, true},
                                                                       {false, false, false},
                                                                       {true, true, false},
                                                                       {false, true, true},
                                                                       {true, true, true}};
    switch (type) {
    case PlumeIrType::Float:
        return ir.Constant(PlumeIrType::Float, floats[set][index]);
    case PlumeIrType::Int:
        return ir.ConstantInt(ints[set][index]);
    case PlumeIrType::Bool:
        return ir.ConstantBool(bools[set][index]);
    }

    return ir.Constant(PlumeIrType::Float, floats[set][index]);
}

// 피연산자가 모두 상수인 모든 순수 계산(형 표 전부, select는 세 형)을 출력하는 스크립트다. Bool
// 결과는 b2i로 int 출력에 쓴다. floatCount·intCount는 쓴 출력 수다.
PlumeIrScript OptimizeAllOpsScript(uint32& floatCount, uint32& intCount) noexcept {
    PlumeIrBuilder ir;
    Array<PlumeIrValue> floatValues(TestAllocator());
    Array<PlumeIrValue> intValues(TestAllocator());
    const auto addValue = [&](PlumeIrValue value) {
        const PlumeIrType type = ir.TypeOf(value);
        if (type == PlumeIrType::Float) {
            Need(static_cast<bool>(floatValues.TryPushBack(value)), "value list failed");
            return;
        }

        const PlumeIrValue asInt =
            type == PlumeIrType::Bool ? ir.Compute(PlumeVmOp::B2I, {value}) : value;
        Need(static_cast<bool>(intValues.TryPushBack(asInt)), "value list failed");
    };

    const PlumeIrType selectTypes[] = {PlumeIrType::Float, PlumeIrType::Int, PlumeIrType::Bool};
    for (uint32 code = 0; code < static_cast<uint32>(PlumeVmOp::Count); ++code) {
        const PlumeVmOp op = static_cast<PlumeVmOp>(code);
        PlumeIrSignature signature;
        if (!PlumeIrComputeSignature(op, signature) || op == PlumeVmOp::Random ||
            op == PlumeVmOp::RandomI) {
            continue;
        }

        const uint32 typeCount = signature.generic ? 3u : 1u;
        for (uint32 typeIndex = 0; typeIndex < typeCount; ++typeIndex) {
            for (uint32 set = 0; set < OptimizeTestSetCount; ++set) {
                PlumeIrValue operands[PlumeIrMaxComputeInputs];
                for (uint32 index = 0; index < signature.inputCount; ++index) {
                    const PlumeIrType type = signature.generic && index != 0
                                                 ? selectTypes[typeIndex]
                                                 : signature.inputs[index];
                    operands[index] = OptimizeTestConstant(ir, type, set, index);
                }

                addValue(ir.Compute(op, Span<const PlumeIrValue>(operands, signature.inputCount)));
            }
        }
    }

    floatCount = static_cast<uint32>(floatValues.Size());
    intCount = static_cast<uint32>(intValues.Size());
    const uint16 set = ir.AddDataSet(
        {{0, 0, 0}, {static_cast<uint16>(floatCount), static_cast<uint16>(intCount), 0}});
    ir.AcquireIndex(set, ir.ConstantBool(true));
    for (uint32 index = 0; index < floatCount; ++index) {
        ir.Output(set, PlumeVmComponentKind::Float, static_cast<uint16>(index), floatValues[index]);
    }

    for (uint32 index = 0; index < intCount; ++index) {
        ir.Output(set, PlumeVmComponentKind::Int32, static_cast<uint16>(index), intValues[index]);
    }

    auto script = ir.Finish();
    Need(static_cast<bool>(script), "all ops script was rejected");
    return Move(script.Value());
}

// script를 rows행, 폭 width로 실행한다(입력 float 열은 모두 OptimizeTestX).
RunData OptimizeRun(const PlumeIrScript& script, usize rows = 1,
                    PlumeVmWidth width = PlumeVmWidth::Auto) noexcept {
    auto compiled = CompilePlumeIrToVm(script);
    Need(static_cast<bool>(compiled), "Plume VM backend failed");
    PlumeVmProgram program;
    PlumeVmLoadRejection rejection;
    Need(static_cast<bool>(
             PlumeVmProgram::Load(compiled.Value().bytecode.View(), program, rejection)),
         "Plume VM backend output was rejected by the verifier");
    const PlumeVmDataSetLayout& layout = script.DataSets()[0];
    RunData data(rows);
    data.width = width;
    for (uint32 index = 0; index < layout.inputs[0]; ++index) {
        Column& column = data.AddFloatIn();
        for (usize row = 0; row < rows; ++row) {
            column[row] = FloatBits(OptimizeTestX);
        }
    }

    for (uint32 index = 0; index < layout.inputs[1]; ++index) {
        Column& column = data.AddIntIn();
        for (usize row = 0; row < rows; ++row) {
            column[row] = static_cast<uint32>(static_cast<int32>(row) - 3);
        }
    }

    for (uint32 index = 0; index < layout.outputs[0]; ++index) {
        data.AddFloatOut();
    }

    for (uint32 index = 0; index < layout.outputs[1]; ++index) {
        data.AddIntOut();
    }

    Need(static_cast<bool>(Run(program, data)), "Plume VM run failed");
    return data;
}

// 두 열 목록이 모든 행에서 bit까지 같은지다.
bool OptimizeSameColumnList(const Array<Column>& first, const Array<Column>& second) noexcept {
    if (first.Size() != second.Size()) {
        return false;
    }

    for (usize column = 0; column < first.Size(); ++column) {
        if (first[column].Size() != second[column].Size()) {
            return false;
        }

        for (usize row = 0; row < first[column].Size(); ++row) {
            if (first[column][row] != second[column][row]) {
                return false;
            }
        }
    }

    return true;
}

// 두 실행의 출력 열이 bit까지 같은지다.
bool OptimizeSameOutputs(const RunData& first, const RunData& second) noexcept {
    return OptimizeSameColumnList(first.floatOut, second.floatOut) &&
           OptimizeSameColumnList(first.intOut, second.intOut);
}

uint32 OptimizeCountKind(const PlumeIrScript& script, PlumeIrKind kind) noexcept {
    uint32 count = 0;
    for (const PlumeIrInstruction& instruction : script.Instructions()) {
        count += instruction.kind == kind ? 1u : 0u;
    }

    return count;
}

void OptimizeText(const PlumeIrScript& script, StringBuilderBase& out) noexcept {
    Need(static_cast<bool>(WritePlumeIrText(script, out)), "IR text failed");
}

} // namespace

TEST(PlumeCompiler_BuilderSharesValues) {
    PlumeIrBuilder ir;
    const uint16 set = ir.AddDataSet({{1, 0, 0}, {1, 0, 0}});
    const uint32 uniform = ir.AddUniform(PlumeIrType::Float);
    const PlumeIrValue x = ir.Input(set, PlumeVmComponentKind::Float, 0);
    // 같은 상수·uniform·계산·ExecIndex는 한 값이다.
    CHECK(ir.ConstantFloat(1.5f) == ir.ConstantFloat(1.5f));
    CHECK(ir.ConstantInt(3) == ir.ConstantInt(3));
    CHECK(ir.ConstantBool(true) == ir.ConstantBool(true));
    CHECK(ir.Uniform(uniform) == ir.Uniform(uniform));
    CHECK(ir.ExecIndex() == ir.ExecIndex());
    const PlumeIrValue sum = ir.Compute(PlumeVmOp::Add, {x, ir.ConstantFloat(1.5f)});
    CHECK(sum == ir.Compute(PlumeVmOp::Add, {x, ir.ConstantFloat(1.5f)}));
    // 형이 다른 같은 bit, 피연산자 순서가 다른 계산, 난수는 따로다.
    CHECK(ir.ConstantInt(0) != ir.ConstantFloat(0.0f));
    CHECK(sum != ir.Compute(PlumeVmOp::Add, {ir.ConstantFloat(1.5f), x}));
    const PlumeIrValue one = ir.ConstantFloat(1.0f);
    CHECK(ir.Compute(PlumeVmOp::Random, {one}) != ir.Compute(PlumeVmOp::Random, {one}));
    CHECK(ir.Compute(PlumeVmOp::RandomI, {ir.ConstantInt(4)}) !=
          ir.Compute(PlumeVmOp::RandomI, {ir.ConstantInt(4)}));
    // 외부 호출은 따로다.
    const PlumeIrType inputs[] = {PlumeIrType::Float};
    const PlumeIrType outputs[] = {PlumeIrType::Float};
    const uint32 external = ir.AddExternal(0, "Sample", inputs, outputs, 0);
    CHECK(ir.ExternalCall(external, {x}) != ir.ExternalCall(external, {x}));
    ir.AcquireIndex(set, ir.ConstantBool(true));
    ir.Output(set, PlumeVmComponentKind::Float, 0, sum);
    CHECK(static_cast<bool>(ir.Finish()));
}

TEST(PlumeCompiler_OptimizeChainGolden) {
    PlumeIrBuilder ir;
    const uint16 set = ir.AddDataSet({{1, 0, 0}, {1, 0, 0}});
    const PlumeIrValue x = ir.Input(set, PlumeVmComponentKind::Float, 0);
    const PlumeIrValue product =
        ir.Compute(PlumeVmOp::Mul, {ir.ConstantFloat(2.0f), ir.ConstantFloat(3.0f)});
    const PlumeIrValue seven = ir.Compute(PlumeVmOp::Add, {product, ir.ConstantFloat(1.0f)});
    ir.AcquireIndex(set, ir.ConstantBool(true));
    ir.Output(set, PlumeVmComponentKind::Float, 0, ir.Compute(PlumeVmOp::Add, {x, seven}));
    auto script = ir.Finish();
    REQUIRE(static_cast<bool>(script));

    PlumeIrOptimizeStats stats;
    auto optimized = OptimizePlumeIr(script.Value(), stats);
    REQUIRE(static_cast<bool>(optimized));
    StringBuilder<> text(TestAllocator());
    OptimizeText(optimized.Value(), text);
    // 상수 사슬은 경계에서 상수 하나이고 안쪽 상수(곱)는 남지 않는다.
    constexpr StringView Expected = "dataset 0 in f1 i0 h0 out f1 i0 h0\n"
                                    "%0 = float input 0 float 0\n"
                                    "%1 = bool const true\n"
                                    "acquireindex 0 %1\n"
                                    "%3 = float const 7\n"
                                    "%4 = float add %0 %3\n"
                                    "output 0 float 0 %4\n";
    CHECK(text.View() == Expected);
    CHECK(stats.foldedValues == 1);
    CHECK(stats.droppedValues == 1);
    CHECK(stats.aliasedSelects == 0);
    CHECK(stats.foldRuns == 1);
    CHECK(stats.removedInstructions ==
          script.Value().Instructions().Size() - optimized.Value().Instructions().Size());
    CHECK(stats.removedInstructions == 4);
    CHECK(OptimizeSameOutputs(OptimizeRun(script.Value()), OptimizeRun(optimized.Value())));

    // 접을 것이 없으면 같은 IR 글이고 VM을 돌리지 않는다.
    PlumeIrOptimizeStats again;
    auto twice = OptimizePlumeIr(optimized.Value(), again);
    REQUIRE(static_cast<bool>(twice));
    StringBuilder<> twiceText(TestAllocator());
    OptimizeText(twice.Value(), twiceText);
    CHECK(twiceText.View() == text.View());
    CHECK(again.foldedValues == 0);
    CHECK(again.foldRuns == 0);
    CHECK(again.removedInstructions == 0);
}

TEST(PlumeCompiler_OptimizeSelectAlias) {
    PlumeIrBuilder ir;
    const uint16 set = ir.AddDataSet({{2, 0, 0}, {4, 0, 0}});
    const PlumeIrValue x = ir.Input(set, PlumeVmComponentKind::Float, 0);
    const PlumeIrValue y = ir.Input(set, PlumeVmComponentKind::Float, 1);
    // Constant 조건: 참은 둘째, 거짓은 셋째 피연산자다.
    const PlumeIrValue picksX = ir.Compute(PlumeVmOp::Select, {ir.ConstantBool(true), x, y});
    const PlumeIrValue picksY = ir.Compute(PlumeVmOp::Select, {ir.ConstantBool(false), x, y});
    // 상수 계산 조건(1 > 0)은 접힌 다음 바퀴에 별칭이다.
    const PlumeIrValue greater =
        ir.Compute(PlumeVmOp::CmpGt, {ir.ConstantFloat(1.0f), ir.ConstantFloat(0.0f)});
    const PlumeIrValue computedCondition = ir.Compute(PlumeVmOp::Select, {greater, y, x});
    // 별칭 대상이 상수 계산이면 경계 상수로 남는다(1 + 2 = 3).
    const PlumeIrValue three =
        ir.Compute(PlumeVmOp::Add, {ir.ConstantFloat(1.0f), ir.ConstantFloat(2.0f)});
    const PlumeIrValue constantTarget =
        ir.Compute(PlumeVmOp::Select, {ir.ConstantBool(true), three, x});
    ir.AcquireIndex(set, ir.ConstantBool(true));
    ir.Output(set, PlumeVmComponentKind::Float, 0, picksX);
    ir.Output(set, PlumeVmComponentKind::Float, 1, picksY);
    ir.Output(set, PlumeVmComponentKind::Float, 2, computedCondition);
    ir.Output(set, PlumeVmComponentKind::Float, 3, constantTarget);
    auto script = ir.Finish();
    REQUIRE(static_cast<bool>(script));

    PlumeIrOptimizeStats stats;
    auto optimized = OptimizePlumeIr(script.Value(), stats);
    REQUIRE(static_cast<bool>(optimized));
    StringBuilder<> text(TestAllocator());
    OptimizeText(optimized.Value(), text);
    constexpr StringView Expected = "dataset 0 in f2 i0 h0 out f4 i0 h0\n"
                                    "%0 = float input 0 float 0\n"
                                    "%1 = float input 0 float 1\n"
                                    "%2 = bool const true\n"
                                    "acquireindex 0 %2\n"
                                    "output 0 float 0 %0\n"
                                    "output 0 float 1 %1\n"
                                    "output 0 float 2 %1\n"
                                    "%7 = float const 3\n"
                                    "output 0 float 3 %7\n";
    CHECK(text.View() == Expected);
    CHECK(OptimizeCountKind(optimized.Value(), PlumeIrKind::Compute) == 0);
    // 1바퀴: 별칭 셋(참·거짓·상수 대상), 접기 둘(1 > 0, 1 + 2). 2바퀴: 별칭 하나.
    CHECK(stats.aliasedSelects == 4);
    CHECK(stats.foldedValues == 2);
    CHECK(OptimizeSameOutputs(OptimizeRun(script.Value()), OptimizeRun(optimized.Value())));
}

TEST(PlumeCompiler_OptimizeFoldBitsMatch) {
    uint32 floatCount = 0;
    uint32 intCount = 0;
    const PlumeIrScript script = OptimizeAllOpsScript(floatCount, intCount);
    CHECK(floatCount > 0);
    CHECK(intCount > 0);
    PlumeIrOptimizeStats stats;
    auto optimized = OptimizePlumeIr(script, stats);
    REQUIRE(static_cast<bool>(optimized));
    // 모두 상수라 계산이 남지 않고, Scalar로 접은 bit는 접지 않은 실행 bit와 폭마다 같다
    // (Float·Int·Bool, noise·quiet·signaling NaN·무한·비정규·0 나누기·INT_MIN / −1 포함 — PUD68).
    CHECK(OptimizeCountKind(optimized.Value(), PlumeIrKind::Compute) == 0);
    CHECK(stats.foldedValues > 0);
    CHECK(stats.foldRuns == 1);
    const RunData folded = OptimizeRun(optimized.Value(), OptimizeTestRows, PlumeVmWidth::Scalar);
    const PlumeVmWidth widths[] = {PlumeVmWidth::Scalar, PlumeVmWidth::Four, PlumeVmWidth::Eight};
    for (const PlumeVmWidth width : widths) {
        if (IsPlumeVmWidthSupported(width)) {
            CHECK(OptimizeSameOutputs(OptimizeRun(script, OptimizeTestRows, width), folded));
        }
    }
}

TEST(PlumeCompiler_OptimizeKeepsRandom) {
    PlumeIrBuilder ir;
    const uint16 set = ir.AddDataSet({{0, 0, 0}, {2, 1, 0}});
    const PlumeIrValue random = ir.Compute(PlumeVmOp::Random, {ir.ConstantFloat(4.0f)});
    const PlumeIrValue randomInt = ir.Compute(PlumeVmOp::RandomI, {ir.ConstantInt(9)});
    const PlumeIrValue noise = ir.Compute(PlumeVmOp::Noise, {ir.ConstantFloat(0.3f)});
    ir.AcquireIndex(set, ir.ConstantBool(true));
    ir.Output(set, PlumeVmComponentKind::Float, 0, random);
    ir.Output(set, PlumeVmComponentKind::Float, 1, noise);
    ir.Output(set, PlumeVmComponentKind::Int32, 0, randomInt);
    auto script = ir.Finish();
    REQUIRE(static_cast<bool>(script));

    PlumeIrOptimizeStats stats;
    auto optimized = OptimizePlumeIr(script.Value(), stats);
    REQUIRE(static_cast<bool>(optimized));
    // 난수 둘은 남고 noise는 접힌다.
    CHECK(OptimizeCountKind(optimized.Value(), PlumeIrKind::Compute) == 2);
    CHECK(stats.foldedValues == 1);
}

TEST(PlumeCompiler_OptimizeSplitsFoldRuns) {
    // 경계 값이 성분 종류 하나의 출력 상한보다 많으면 나눠 실행한다. Float·Int 사슬을 번갈아
    // 두어 두 종류가 한 실행에 섞인다. 값은 부호를 거듭 바꾼 사슬이라 서로 다른 bit는 둘뿐이고
    // (리터럴 한도와 무관), 실행 값 x와 더하는 곳이 경계다.
    PlumeIrBuilder ir;
    const uint16 set = ir.AddDataSet({{1, 1, 0}, {1, 1, 0}});
    const PlumeIrValue x = ir.Input(set, PlumeVmComponentKind::Float, 0);
    const PlumeIrValue n = ir.Input(set, PlumeVmComponentKind::Int32, 0);
    PlumeIrValue floatChain = ir.ConstantFloat(1.0f);
    PlumeIrValue intChain = ir.ConstantInt(1);
    PlumeIrValue lastFloat;
    PlumeIrValue lastInt;
    for (uint32 index = 0; index < OptimizeTestManyFolds; ++index) {
        floatChain = ir.Compute(PlumeVmOp::Neg, {floatChain});
        lastFloat = ir.Compute(PlumeVmOp::Add, {x, floatChain});
        intChain = ir.Compute(PlumeVmOp::NegI, {intChain});
        lastInt = ir.Compute(PlumeVmOp::AddI, {n, intChain});
    }

    ir.AcquireIndex(set, ir.ConstantBool(true));
    ir.Output(set, PlumeVmComponentKind::Float, 0, lastFloat);
    ir.Output(set, PlumeVmComponentKind::Int32, 0, lastInt);
    auto script = ir.Finish();
    REQUIRE(static_cast<bool>(script));

    PlumeIrOptimizeStats stats;
    auto optimized = OptimizePlumeIr(script.Value(), stats);
    REQUIRE(static_cast<bool>(optimized));
    CHECK(stats.foldedValues == 2 * OptimizeTestManyFolds);
    CHECK(stats.foldRuns == 2);
    CHECK(stats.unfoldedValues == 0);
    // 부호를 홀수 번 바꿨으므로 마지막 경계 값은 −1이다.
    static_assert(OptimizeTestManyFolds % 2 == 1);
    const Span<const PlumeIrInstruction> instructions = optimized.Value().Instructions();
    const auto constantOf = [&](usize outputFromEnd) -> const PlumeIrInstruction& {
        const PlumeIrInstruction& output = instructions[instructions.Size() - outputFromEnd];
        const PlumeIrInstruction& sum = instructions[optimized.Value().Operands(output)[0].index];
        return instructions[optimized.Value().Operands(sum)[1].index];
    };

    CHECK(constantOf(2).kind == PlumeIrKind::Constant);
    CHECK(constantOf(2).immediate == FloatBits(-1.0f));
    CHECK(constantOf(1).kind == PlumeIrKind::Constant);
    CHECK(constantOf(1).immediate == static_cast<uint32>(-1));
}

TEST(PlumeCompiler_OptimizeLiteralLimit) {
    // 서로 다른 접은 값이 리터럴 한도(PlumeVmBuilderMaxLiterals)를 넘으면 명령 순서로 앞쪽만 접고
    // 나머지는 계산으로 남긴다(PUD79). 원 Constant(1.0·참)가 먼저 자리를 차지한다.
    PlumeIrBuilder ir;
    const uint16 set = ir.AddDataSet({{1, 0, 0}, {1, 0, 0}});
    const PlumeIrValue x = ir.Input(set, PlumeVmComponentKind::Float, 0);
    const PlumeIrValue one = ir.ConstantFloat(1.0f);
    PlumeIrValue chain = one;
    PlumeIrValue sum = x;
    for (uint32 index = 0; index < OptimizeTestManyLiterals; ++index) {
        chain = ir.Compute(PlumeVmOp::Add, {chain, one});
        sum = ir.Compute(PlumeVmOp::Add, {sum, chain});
    }

    ir.AcquireIndex(set, ir.ConstantBool(true));
    ir.Output(set, PlumeVmComponentKind::Float, 0, sum);
    auto script = ir.Finish();
    REQUIRE(static_cast<bool>(script));

    PlumeIrOptimizeStats stats;
    auto optimized = OptimizePlumeIr(script.Value(), stats);
    REQUIRE(static_cast<bool>(optimized));
    constexpr uint32 OriginalLiterals = 2;
    constexpr uint32 Accepted = PlumeVmBuilderMaxLiterals - OriginalLiterals;
    CHECK(stats.foldedValues == Accepted);
    CHECK(stats.unfoldedValues == OptimizeTestManyLiterals - Accepted);
    // 결과는 VM 한도 안이고 실행 값은 같다.
    auto compiled = CompilePlumeIrToVm(optimized.Value());
    REQUIRE(static_cast<bool>(compiled));
    CHECK(compiled.Value().literalCount == PlumeVmBuilderMaxLiterals);
    CHECK(OptimizeSameOutputs(OptimizeRun(script.Value()), OptimizeRun(optimized.Value())));
}

namespace {

// 입력 하나를 받아 (두 배, +10)을 내는 시험 외부 함수다.
ErrorCode OptimizeTestExternal(const PlumeVmExternalContext& context) noexcept {
    for (int32 row = 0; row < context.RowCount(); ++row) {
        const float value = context.InputFloat(0, row);
        context.SetOutputFloat(0, row, value * 2.0f);
        context.SetOutputFloat(1, row, value + 10.0f);
    }

    return ErrorCode::None;
}

// 모든 명령 종류(Uniform·ExecIndex·InputBool·noAdvance Input·ExternalCall·Project·AcquireId·
// UpdateId·EnterStat·ExitStat)와 상수 계산을 받는 외부 호출·AcquireIndex가 든 스크립트다.
PlumeIrScript OptimizeAllKindsScript() noexcept {
    PlumeIrBuilder ir;
    const uint16 set = ir.AddDataSet({{2, 1, 0}, {4, 3, 0}});
    const uint32 uniform = ir.AddUniform(PlumeIrType::Float);
    const PlumeIrType inputs[] = {PlumeIrType::Float};
    const PlumeIrType outputs[] = {PlumeIrType::Float, PlumeIrType::Float};
    const uint32 external = ir.AddExternal(0, "DoubleAndShift", inputs, outputs);
    const uint32 scope = ir.AddStatScope("Optimize");
    ir.EnterStat(scope);
    const PlumeIrValue x = ir.Input(set, PlumeVmComponentKind::Float, 0);
    const PlumeIrValue y = ir.Input(set, PlumeVmComponentKind::Float, 1, true);
    const PlumeIrValue flag = ir.InputBool(set, 0);
    const PlumeIrValue scale = ir.Uniform(uniform);
    const PlumeIrValue row = ir.ExecIndex();
    const PlumeIrValue three =
        ir.Compute(PlumeVmOp::Add, {ir.ConstantFloat(1.0f), ir.ConstantFloat(2.0f)});
    const PlumeIrValue call = ir.ExternalCall(external, {three});
    const PlumeIrValue doubled = ir.Project(call, 0);
    const PlumeIrValue shifted = ir.Project(call, 1);
    const PlumeIrValue ids = ir.AcquireId(set);
    const PlumeIrValue id = ir.Project(ids, 0);
    ir.ExitStat();
    ir.AcquireIndex(set,
                    ir.Compute(PlumeVmOp::CmpLt, {ir.ConstantFloat(1.0f), ir.ConstantFloat(2.0f)}));
    ir.Output(set, PlumeVmComponentKind::Float, 0, ir.Compute(PlumeVmOp::Add, {x, doubled}));
    ir.Output(set, PlumeVmComponentKind::Float, 1, ir.Compute(PlumeVmOp::Add, {y, scale}));
    ir.Output(set, PlumeVmComponentKind::Float, 2, shifted);
    ir.Output(set, PlumeVmComponentKind::Float, 3, ir.Compute(PlumeVmOp::Select, {flag, x, three}));
    ir.Output(set, PlumeVmComponentKind::Int32, 0, id);
    ir.Output(set, PlumeVmComponentKind::Int32, 1, row);
    ir.Output(set, PlumeVmComponentKind::Int32, 2, ir.Compute(PlumeVmOp::B2I, {flag}));
    ir.UpdateId(set, id);
    auto script = ir.Finish();
    Need(static_cast<bool>(script), "all kinds script was rejected");
    return Move(script.Value());
}

// 외부 함수·ID 표를 묶어 OptimizeTestIdRows행 실행한다.
RunData OptimizeRunAllKinds(const PlumeIrScript& script) noexcept {
    auto compiled = CompilePlumeIrToVm(script);
    Need(static_cast<bool>(compiled), "Plume VM backend failed");
    PlumeVmProgram program;
    PlumeVmLoadRejection rejection;
    Need(static_cast<bool>(
             PlumeVmProgram::Load(compiled.Value().bytecode.View(), program, rejection)),
         "Plume VM backend output was rejected by the verifier");
    RunData data(OptimizeTestIdRows);
    Column& xs = data.AddFloatIn();
    Column& ys = data.AddFloatIn();
    for (usize row = 0; row < OptimizeTestIdRows; ++row) {
        xs[row] = FloatBits(OptimizeTestX + static_cast<float>(row));
    }

    for (usize row = 0; row < OptimizeTestIdRows; ++row) {
        ys[row] = FloatBits(-static_cast<float>(row));
    }

    Column& flags = data.AddIntIn();
    for (usize row = 0; row < OptimizeTestIdRows; ++row) {
        flags[row] = row % 2 == 0 ? OptimizeBoolMask : 0u;
    }

    for (uint32 index = 0; index < 4; ++index) {
        data.AddFloatOut();
    }

    for (uint32 index = 0; index < 3; ++index) {
        data.AddIntOut();
    }

    int32 idToIndex[OptimizeTestIdRows] = {-1, -1, -1, -1};
    int32 freeIds[OptimizeTestIdRows] = {3, 2, 1, 0};
    int32 spawned[OptimizeTestIdRows] = {};
    PlumeVmIdTable table;
    table.idToIndex = Span<int32>(idToIndex, OptimizeTestIdRows);
    table.freeIds = Span<int32>(freeIds, OptimizeTestIdRows);
    table.freeCount = static_cast<int32>(OptimizeTestIdRows);
    table.spawnedIds = Span<int32>(spawned, OptimizeTestIdRows);
    data.ids = &table;
    const uint32 uniforms[] = {FloatBits(OptimizeTestUniform)};
    data.uniforms = uniforms;
    const PlumeVmBoundExternal bound[] = {{&OptimizeTestExternal, nullptr}};
    data.externals = bound;
    Need(static_cast<bool>(Run(program, data)), "Plume VM run failed");
    data.ids = nullptr;
    data.uniforms = {};
    data.externals = {};
    return data;
}

} // namespace

TEST(PlumeCompiler_OptimizeKeepsAllKinds) {
    const PlumeIrScript script = OptimizeAllKindsScript();
    PlumeIrOptimizeStats stats;
    auto optimized = OptimizePlumeIr(script, stats);
    REQUIRE(static_cast<bool>(optimized));
    // 접은 경계 값은 외부 호출 입력(1 + 2)과 남김 mask(1 < 2)다. select 쪽 three는 같은 값이다.
    CHECK(stats.foldedValues == 2);
    // 선언과 상수·계산이 아닌 명령은 모두 남는다.
    CHECK(optimized.Value().DataSets().Size() == script.DataSets().Size());
    CHECK(optimized.Value().Uniforms().Size() == script.Uniforms().Size());
    CHECK(optimized.Value().ExternalCount() == script.ExternalCount());
    CHECK(optimized.Value().StatScopeCount() == script.StatScopeCount());
    const PlumeIrKind kept[] = {
        PlumeIrKind::Uniform,      PlumeIrKind::Input,   PlumeIrKind::ExecIndex,
        PlumeIrKind::ExternalCall, PlumeIrKind::Project, PlumeIrKind::AcquireId,
        PlumeIrKind::AcquireIndex, PlumeIrKind::Output,  PlumeIrKind::UpdateId,
        PlumeIrKind::EnterStat,    PlumeIrKind::ExitStat};
    for (const PlumeIrKind kind : kept) {
        CHECK(OptimizeCountKind(optimized.Value(), kind) == OptimizeCountKind(script, kind));
    }

    StringBuilder<> original(TestAllocator());
    StringBuilder<> text(TestAllocator());
    OptimizeText(script, original);
    OptimizeText(optimized.Value(), text);
    // 외부 호출 입력과 남김 mask는 상수다(noAdvance·bool 입력 글도 그대로).
    CHECK(text.View().Contains("= call 0 "));
    CHECK(text.View().Contains("input.noadvance 0 float 1"));
    CHECK(text.View().Contains("= bool input 0 int32 0"));
    CHECK(text.View().Contains("float const 3\n"));
    CHECK(!text.View().Contains("cmplt"));
    CHECK(OptimizeSameOutputs(OptimizeRunAllKinds(script), OptimizeRunAllKinds(optimized.Value())));
}

TEST(PlumeCompiler_OptimizeFoldRejected) {
    // 접기 실행 IR이 VM 한도(register)를 넘으면 실패를 돌려준다(원 스크립트도 같은 한도를 넘는다).
    PlumeIrBuilder ir;
    const uint16 set = ir.AddDataSet({{1, 0, 0}, {1, 0, 0}});
    const PlumeIrValue x = ir.Input(set, PlumeVmComponentKind::Float, 0);
    const PlumeIrValue one = ir.ConstantFloat(1.0f);
    Array<PlumeIrValue> values(TestAllocator());
    for (uint32 index = 0; index <= PlumeVmMaxRegisters; ++index) {
        Need(static_cast<bool>(values.TryPushBack(
                 ir.Compute(PlumeVmOp::Add, {one, ir.ConstantFloat(static_cast<float>(index))}))),
             "value list failed");
    }

    PlumeIrValue sum = values[0];
    for (usize index = 1; index < values.Size(); ++index) {
        sum = ir.Compute(PlumeVmOp::Add, {sum, values[index]});
    }

    ir.AcquireIndex(set, ir.ConstantBool(true));
    ir.Output(set, PlumeVmComponentKind::Float, 0, ir.Compute(PlumeVmOp::Add, {x, sum}));
    auto script = ir.Finish();
    REQUIRE(static_cast<bool>(script));

    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    PlumeIrOptimizeStats stats;
    auto optimized = OptimizePlumeIr(script.Value(), stats);
    CHECK(!optimized && optimized.Error() == ErrorCode::CapacityExceeded);
    CHECK(logs.Count(LogLevel::Error, OptimizeRegisterTemplate) == 1);
}

} // namespace rocks::plume_compiler_test
