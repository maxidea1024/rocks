#include <PlumeTestFixtures/PlumeCompilerTestEnv.h>
#include <PlumeTestFixtures/PlumeCompilerTestLogs.h>

#include <Core/Math/Float16.h>
#include <TestSupport/Test.h>

// VM 백엔드 시험이다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.12.3절 백엔드 줄). 손으로
// 만든 IR을 바이트코드로 옮기고 검증기(Load)와 실행 값까지 본다.
namespace rocks::plume_compiler_test {

namespace {

constexpr usize BackendRows = 37;
constexpr StringView BackendRegisterTemplate =
    "Plume VM backend ran out of registers at IR instruction {Index} (limit {Limit})";
constexpr StringView BackendLiteralTemplate =
    "Plume VM backend needs {Count} literal constants (limit {Limit})";
constexpr StringView BackendCodeWordsTemplate =
    "Plume VM backend needs {Count} code words (limit {Limit})";
// 덧셈 사슬 프로그램의 고정 word 수: input 4, acquire_index 3, output 4, done 1.
constexpr uint32 BackendChainFixedWords = 12;
constexpr uint32 BackendComputeWords = 4;

// 입력 하나에 같은 상수를 length번 더해 출력하는 IR이다.
PlumeIrScript BackendAddChain(uint32 length) noexcept {
    PlumeIrBuilder ir;
    const uint16 set = ir.AddDataSet({{1, 0, 0}, {1, 0, 0}});
    PlumeIrValue value = ir.Input(set, PlumeVmComponentKind::Float, 0);
    const PlumeIrValue step = ir.ConstantFloat(0.5f);
    for (uint32 index = 0; index < length; ++index) {
        value = ir.Compute(PlumeVmOp::Add, {value, step});
    }

    ir.AcquireIndex(set, ir.ConstantBool(true));
    ir.Output(set, PlumeVmComponentKind::Float, 0, value);
    auto script = ir.Finish();
    Need(static_cast<bool>(script), "chain script was rejected");
    return Move(script.Value());
}

// 입력 하나에 서로 다른 상수 count개를 차례로 더해 출력하는 IR이다(상수 slot count + 1개).
PlumeIrScript BackendDistinctLiterals(uint32 count) noexcept {
    PlumeIrBuilder ir;
    const uint16 set = ir.AddDataSet({{1, 0, 0}, {1, 0, 0}});
    PlumeIrValue value = ir.Input(set, PlumeVmComponentKind::Float, 0);
    for (uint32 index = 0; index < count; ++index) {
        value =
            ir.Compute(PlumeVmOp::Add, {value, ir.ConstantFloat(static_cast<float>(index) + 1.0f)});
    }

    ir.AcquireIndex(set, ir.ConstantBool(true));
    ir.Output(set, PlumeVmComponentKind::Float, 0, value);
    auto script = ir.Finish();
    Need(static_cast<bool>(script), "literal script was rejected");
    return Move(script.Value());
}

bool BackendLoads(const PlumeCompiledVmScript& compiled) noexcept {
    PlumeVmProgram program;
    PlumeVmLoadRejection rejection;
    return static_cast<bool>(PlumeVmProgram::Load(compiled.bytecode.View(), program, rejection));
}

float BackendInputX(usize row) noexcept {
    return static_cast<float>(row) * 0.5f - 4.0f;
}

float BackendInputY(usize row) noexcept {
    return 3.0f - static_cast<float>(row) * 0.25f;
}

// 외부 함수: 출력 0 = 입력 × 2, 출력 1 = 입력 + 10.
ErrorCode BackendDoubleAndShift(const PlumeVmExternalContext& context) noexcept {
    for (int32 row = 0; row < context.RowCount(); ++row) {
        const float value = context.InputFloat(0, row);
        context.SetOutputFloat(0, row, value * 2.0f);
        context.SetOutputFloat(1, row, value + 10.0f);
    }

    return ErrorCode::None;
}

} // namespace

TEST(PlumeCompiler_BackendArithmetic) {
    PlumeIrBuilder ir;
    const uint16 set = ir.AddDataSet({{2, 1, 0}, {3, 2, 0}});
    const uint32 scale = ir.AddUniform(PlumeIrType::Float);
    const PlumeIrValue x = ir.Input(set, PlumeVmComponentKind::Float, 0);
    const PlumeIrValue y = ir.Input(set, PlumeVmComponentKind::Float, 1);
    const PlumeIrValue n = ir.Input(set, PlumeVmComponentKind::Int32, 0);
    const PlumeIrValue mad = ir.Compute(PlumeVmOp::Mad, {x, y, ir.Uniform(scale)});
    const PlumeIrValue less = ir.Compute(PlumeVmOp::CmpLt, {x, y});
    const PlumeIrValue smaller = ir.Compute(PlumeVmOp::Select, {less, x, y});
    const PlumeIrValue truncated = ir.Compute(PlumeVmOp::F2I, {x});
    const PlumeIrValue sum = ir.Compute(PlumeVmOp::AddI, {truncated, n});
    const PlumeIrValue asFloat = ir.Compute(PlumeVmOp::I2F, {sum});
    const PlumeIrValue row = ir.ExecIndex();
    ir.AcquireIndex(set, ir.ConstantBool(true));
    ir.Output(set, PlumeVmComponentKind::Float, 0, mad);
    ir.Output(set, PlumeVmComponentKind::Float, 1, smaller);
    ir.Output(set, PlumeVmComponentKind::Float, 2, asFloat);
    ir.Output(set, PlumeVmComponentKind::Int32, 0, sum);
    ir.Output(set, PlumeVmComponentKind::Int32, 1, row);
    const Compiled compiled = CompileAndLoad(ir);
    CHECK(compiled.script.uniformCount == 1);

    RunData data(BackendRows);
    Column& xs = data.AddFloatIn();
    Column& ys = data.AddFloatIn();
    Column& ns = data.AddIntIn();
    for (usize index = 0; index < BackendRows; ++index) {
        xs[index] = FloatBits(BackendInputX(index));
        ys[index] = FloatBits(BackendInputY(index));
        ns[index] = static_cast<uint32>(static_cast<int32>(index) * 3 - 7);
    }

    Column& madOut = data.AddFloatOut();
    Column& smallerOut = data.AddFloatOut();
    Column& floatOut = data.AddFloatOut();
    Column& sumOut = data.AddIntOut();
    Column& rowOut = data.AddIntOut();
    const uint32 uniforms[] = {FloatBits(0.75f)};
    data.uniforms = uniforms;
    const auto report = Run(compiled.program, data);
    REQUIRE(static_cast<bool>(report));
    CHECK(report.Value().outputCount[0] == static_cast<int32>(BackendRows));
    for (usize index = 0; index < BackendRows; ++index) {
        const float xv = BackendInputX(index);
        const float yv = BackendInputY(index);
        const float product = xv * yv;
        CHECK(madOut[index] == FloatBits(product + 0.75f));
        CHECK(smallerOut[index] == FloatBits(xv < yv ? xv : yv));
        const int32 expectedSum = static_cast<int32>(xv) + (static_cast<int32>(index) * 3 - 7);
        CHECK(static_cast<int32>(sumOut[index]) == expectedSum);
        CHECK(floatOut[index] == FloatBits(static_cast<float>(expectedSum)));
        CHECK(static_cast<int32>(rowOut[index]) == static_cast<int32>(index));
    }
}

TEST(PlumeCompiler_BackendAcquireIndexKeepsRows) {
    PlumeIrBuilder ir;
    const uint16 set = ir.AddDataSet({{1, 0, 0}, {1, 0, 0}});
    const PlumeIrValue x = ir.Input(set, PlumeVmComponentKind::Float, 0);
    const PlumeIrValue first = ir.Input(set, PlumeVmComponentKind::Float, 0, true);
    const PlumeIrValue positive = ir.Compute(PlumeVmOp::CmpGt, {x, ir.ConstantFloat(0.0f)});
    ir.AcquireIndex(set, positive);
    ir.Output(set, PlumeVmComponentKind::Float, 0, ir.Compute(PlumeVmOp::Add, {x, first}));
    const Compiled compiled = CompileAndLoad(ir);
    CHECK(CountOp(compiled, PlumeVmOp::InputDataNoAdvanceFloat) == 1);

    RunData data(BackendRows);
    Column& xs = data.AddFloatIn();
    for (usize index = 0; index < BackendRows; ++index) {
        xs[index] = FloatBits(BackendInputX(index));
    }

    Column& out = data.AddFloatOut();
    const auto report = Run(compiled.program, data);
    REQUIRE(static_cast<bool>(report));
    int32 kept = 0;
    for (usize index = 0; index < BackendRows; ++index) {
        if (BackendInputX(index) > 0.0f) {
            CHECK(out[static_cast<usize>(kept)] ==
                  FloatBits(BackendInputX(index) + BackendInputX(0)));
            ++kept;
        }
    }

    CHECK(report.Value().outputCount[0] == kept);
}

TEST(PlumeCompiler_BackendRegisterReuseAndLiterals) {
    PlumeIrBuilder ir;
    const uint16 set = ir.AddDataSet({{1, 0, 0}, {1, 0, 0}});
    constexpr uint32 ChainLength = 100;
    PlumeIrValue value = ir.Input(set, PlumeVmComponentKind::Float, 0);
    for (uint32 step = 0; step < ChainLength; ++step) {
        value = ir.Compute(PlumeVmOp::Add, {value, ir.ConstantFloat(0.5f)});
    }

    ir.AcquireIndex(set, ir.ConstantBool(true));
    ir.Output(set, PlumeVmComponentKind::Float, 0, value);
    const Compiled compiled = CompileAndLoad(ir);
    // 사슬 값마다 앞 값 register를 다시 쓴다.
    CHECK(compiled.script.registerCount == 1);
    // 0.5와 참 mask 둘.
    CHECK(compiled.script.literalCount == 2);
    CHECK(CountOp(compiled, PlumeVmOp::Add) == ChainLength);

    RunData data(BackendRows);
    Column& xs = data.AddFloatIn();
    for (usize index = 0; index < BackendRows; ++index) {
        xs[index] = FloatBits(static_cast<float>(index));
    }

    Column& out = data.AddFloatOut();
    REQUIRE(static_cast<bool>(Run(compiled.program, data)));
    for (usize index = 0; index < BackendRows; ++index) {
        CHECK(out[index] == FloatBits(static_cast<float>(index) + 50.0f));
    }
}

TEST(PlumeCompiler_BackendDropsDeadValues) {
    // 같은 출력에 죽은 값(쓰지 않는 입력·계산)을 더한 IR이 같은 byte를 낸다.
    const auto build = [](bool withDead) {
        PlumeIrBuilder ir;
        const uint16 set = ir.AddDataSet({{2, 0, 0}, {1, 0, 0}});
        const PlumeIrValue x = ir.Input(set, PlumeVmComponentKind::Float, 0);
        if (withDead) {
            const PlumeIrValue unused = ir.Input(set, PlumeVmComponentKind::Float, 1);
            ir.Compute(PlumeVmOp::Sin, {ir.Compute(PlumeVmOp::Mul, {unused, x})});
        }

        ir.AcquireIndex(set, ir.ConstantBool(true));
        ir.Output(set, PlumeVmComponentKind::Float, 0, ir.Compute(PlumeVmOp::Neg, {x}));
        return CompileAndLoad(ir);
    };

    const Compiled plain = build(false);
    const Compiled dead = build(true);
    CHECK(plain.script.bytecode.Size() == dead.script.bytecode.Size());
    bool same = plain.script.bytecode.Size() == dead.script.bytecode.Size();
    for (usize index = 0; same && index < plain.script.bytecode.Size(); ++index) {
        same = plain.script.bytecode[index] == dead.script.bytecode[index];
    }

    CHECK(same);
    CHECK(CountOp(dead, PlumeVmOp::InputDataFloat) == 1);
    CHECK(CountOp(dead, PlumeVmOp::Sin) == 0);
    CHECK(dead.script.instructionCount == 4);
}

TEST(PlumeCompiler_BackendExternalCall) {
    PlumeIrBuilder ir;
    const uint16 set = ir.AddDataSet({{1, 0, 0}, {1, 0, 0}});
    const PlumeIrType inputs[] = {PlumeIrType::Float};
    const PlumeIrType outputs[] = {PlumeIrType::Float, PlumeIrType::Float};
    const uint32 external = ir.AddExternal(4, "DoubleAndShift", inputs, outputs);
    const PlumeIrValue x = ir.Input(set, PlumeVmComponentKind::Float, 0);
    const PlumeIrValue call = ir.ExternalCall(external, {x});
    // 출력 0은 쓰지 않는다(버림 word).
    const PlumeIrValue shifted = ir.Project(call, 1);
    ir.AcquireIndex(set, ir.ConstantBool(true));
    ir.Output(set, PlumeVmComponentKind::Float, 0, shifted);
    const Compiled compiled = CompileAndLoad(ir);
    const uint32 site = FindOp(compiled, PlumeVmOp::ExternalFuncCall);
    const Span<const uint16> code = compiled.program.Code();
    CHECK(code[site + 1] == 0);
    CHECK(code[site + 3] == PlumeVmDiscardOperand);
    // 출력 register는 입력 register와 겹치지 않는다.
    CHECK(code[site + 4] != code[site + 2]);
    CHECK(compiled.program.External(0).portSlot == 4);
    CHECK(compiled.program.External(0).name == StringView("DoubleAndShift"));

    RunData data(BackendRows);
    Column& xs = data.AddFloatIn();
    for (usize index = 0; index < BackendRows; ++index) {
        xs[index] = FloatBits(BackendInputX(index));
    }

    Column& out = data.AddFloatOut();
    const PlumeVmBoundExternal bound[] = {{&BackendDoubleAndShift, nullptr}};
    data.externals = bound;
    REQUIRE(static_cast<bool>(Run(compiled.program, data)));
    for (usize index = 0; index < BackendRows; ++index) {
        CHECK(out[index] == FloatBits(BackendInputX(index) + 10.0f));
    }
}

TEST(PlumeCompiler_BackendIds) {
    PlumeIrBuilder ir;
    const uint16 set = ir.AddDataSet({{0, 0, 0}, {0, 2, 0}});
    const PlumeIrValue ids = ir.AcquireId(set);
    const PlumeIrValue index = ir.Project(ids, 0);
    ir.AcquireIndex(set, ir.ConstantBool(true));
    ir.Output(set, PlumeVmComponentKind::Int32, 0, index);
    ir.Output(set, PlumeVmComponentKind::Int32, 1, ir.ExecIndex());
    ir.UpdateId(set, index);
    const Compiled compiled = CompileAndLoad(ir);
    const uint32 site = FindOp(compiled, PlumeVmOp::AcquireId);
    const Span<const uint16> code = compiled.program.Code();
    // 쓰지 않는 tag 출력도 register다.
    CHECK(code[site + 3] != PlumeVmDiscardOperand);
    CHECK(code[site + 2] != code[site + 3]);

    constexpr usize Rows = 4;
    int32 idToIndex[Rows] = {-1, -1, -1, -1};
    int32 freeIds[Rows] = {3, 2, 1, 0};
    int32 spawned[Rows] = {};
    PlumeVmIdTable table;
    table.idToIndex = Span<int32>(idToIndex, Rows);
    table.freeIds = Span<int32>(freeIds, Rows);
    table.freeCount = static_cast<int32>(Rows);
    table.spawnedIds = Span<int32>(spawned, Rows);
    RunData data(Rows);
    Column& idOut = data.AddIntOut();
    data.AddIntOut();
    data.ids = &table;
    REQUIRE(static_cast<bool>(Run(compiled.program, data)));
    // 행 r은 freeIds[F - 1 - r]를 받는다(7.6절).
    for (usize row = 0; row < Rows; ++row) {
        CHECK(static_cast<int32>(idOut[row]) == static_cast<int32>(row));
        CHECK(idToIndex[row] == static_cast<int32>(row));
    }

    CHECK(table.spawnedCount == static_cast<int32>(Rows));
}

TEST(PlumeCompiler_BackendStatScopesAndDeterminism) {
    const auto build = [] {
        PlumeIrBuilder ir;
        const uint16 set = ir.AddDataSet({{1, 0, 0}, {1, 0, 0}});
        const uint32 scope = ir.AddStatScope("Gravity");
        ir.EnterStat(scope);
        const PlumeIrValue x = ir.Input(set, PlumeVmComponentKind::Float, 0);
        const PlumeIrValue y = ir.Compute(PlumeVmOp::Mul, {x, ir.ConstantFloat(-980.0f)});
        ir.ExitStat();
        ir.AcquireIndex(set, ir.ConstantBool(true));
        ir.Output(set, PlumeVmComponentKind::Float, 0, y);
        return CompileAndLoad(ir);
    };

    const Compiled first = build();
    const Compiled second = build();
    CHECK(CountOp(first, PlumeVmOp::EnterStatScope) == 1);
    CHECK(CountOp(first, PlumeVmOp::ExitStatScope) == 1);
    CHECK(first.program.StatScopeName(0) == StringView("Gravity"));
    bool same = first.script.bytecode.Size() == second.script.bytecode.Size();
    for (usize index = 0; same && index < first.script.bytecode.Size(); ++index) {
        same = first.script.bytecode[index] == second.script.bytecode[index];
    }

    CHECK(same);
}

TEST(PlumeCompiler_BackendRegisterLimit) {
    // count개 값이 한꺼번에 살아 있는 IR이다. x가 끝나는 명령에서 x register를 다시 쓰므로 동시에
    // 쓰는 register는 count개다.
    const auto build = [](uint32 count) {
        PlumeIrBuilder ir;
        const uint16 set = ir.AddDataSet({{1, 0, 0}, {1, 0, 0}});
        const PlumeIrValue x = ir.Input(set, PlumeVmComponentKind::Float, 0);
        Array<PlumeIrValue> values(TestAllocator());
        for (uint32 index = 0; index < count; ++index) {
            Need(static_cast<bool>(values.TryPushBack(
                     ir.Compute(PlumeVmOp::Add, {x, ir.ConstantFloat(static_cast<float>(index))}))),
                 "value list failed");
        }

        PlumeIrValue sum = values[0];
        for (usize index = 1; index < values.Size(); ++index) {
            sum = ir.Compute(PlumeVmOp::Add, {sum, values[index]});
        }

        ir.AcquireIndex(set, ir.ConstantBool(true));
        ir.Output(set, PlumeVmComponentKind::Float, 0, sum);
        auto script = ir.Finish();
        Need(static_cast<bool>(script), "register script was rejected");
        return Move(script.Value());
    };

    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    // 상한 자체는 된다.
    const PlumeIrScript fits = build(PlumeVmMaxRegisters);
    auto fitted = CompilePlumeIrToVm(fits);
    REQUIRE(static_cast<bool>(fitted));
    CHECK(fitted.Value().registerCount == PlumeVmMaxRegisters);
    CHECK(BackendLoads(fitted.Value()));
    CHECK(logs.Count(LogLevel::Error, BackendRegisterTemplate) == 0);

    const PlumeIrScript over = build(PlumeVmMaxRegisters + 1);
    auto compiled = CompilePlumeIrToVm(over);
    CHECK(!compiled && compiled.Error() == ErrorCode::CapacityExceeded);
    CHECK(logs.Count(LogLevel::Error, BackendRegisterTemplate) == 1);
}

TEST(PlumeCompiler_BackendLiteralLimit) {
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    // 참 mask까지 slot이 PlumeVmBuilderMaxLiterals개면 된다.
    const PlumeIrScript fits = BackendDistinctLiterals(PlumeVmBuilderMaxLiterals - 1);
    auto fitted = CompilePlumeIrToVm(fits);
    REQUIRE(static_cast<bool>(fitted));
    CHECK(fitted.Value().literalCount == PlumeVmBuilderMaxLiterals);
    CHECK(BackendLoads(fitted.Value()));

    const PlumeIrScript over = BackendDistinctLiterals(PlumeVmBuilderMaxLiterals);
    auto compiled = CompilePlumeIrToVm(over);
    CHECK(!compiled && compiled.Error() == ErrorCode::CapacityExceeded);
    CHECK(logs.Count(LogLevel::Error, BackendLiteralTemplate) == 1);
}

TEST(PlumeCompiler_BackendCodeWordLimit) {
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    // code word가 정확히 PlumeVmMaxCodeWords면 Load를 통과한다.
    constexpr uint32 FitLength =
        (PlumeVmMaxCodeWords - BackendChainFixedWords) / BackendComputeWords;
    static_assert(FitLength * BackendComputeWords + BackendChainFixedWords == PlumeVmMaxCodeWords);
    const PlumeIrScript fits = BackendAddChain(FitLength);
    auto fitted = CompilePlumeIrToVm(fits);
    REQUIRE(static_cast<bool>(fitted));
    CHECK(BackendLoads(fitted.Value()));
    CHECK(fitted.Value().instructionCount == FitLength + 3);

    const PlumeIrScript over = BackendAddChain(FitLength + 1);
    auto compiled = CompilePlumeIrToVm(over);
    CHECK(!compiled && compiled.Error() == ErrorCode::CapacityExceeded);
    CHECK(logs.Count(LogLevel::Error, BackendCodeWordsTemplate) == 1);
}

TEST(PlumeCompiler_BackendRepeatedDyingOperand) {
    // mul %x %x에서 x가 끝난다. x register를 한 번만 돌려주어야 뒤 값 둘이 register를 나눠 갖지
    // 않는다.
    PlumeIrBuilder ir;
    const uint16 set = ir.AddDataSet({{1, 0, 0}, {3, 0, 0}});
    const PlumeIrValue x = ir.Input(set, PlumeVmComponentKind::Float, 0);
    const PlumeIrValue square = ir.Compute(PlumeVmOp::Mul, {x, x});
    const PlumeIrValue shifted = ir.Compute(PlumeVmOp::Add, {square, ir.ConstantFloat(1.0f)});
    const PlumeIrValue scaled = ir.Compute(PlumeVmOp::Mul, {square, ir.ConstantFloat(3.0f)});
    const PlumeIrValue negated = ir.Compute(PlumeVmOp::Neg, {shifted});
    ir.AcquireIndex(set, ir.ConstantBool(true));
    ir.Output(set, PlumeVmComponentKind::Float, 0, negated);
    ir.Output(set, PlumeVmComponentKind::Float, 1, scaled);
    ir.Output(set, PlumeVmComponentKind::Float, 2, square);
    const Compiled compiled = CompileAndLoad(ir);

    RunData data(BackendRows);
    Column& xs = data.AddFloatIn();
    for (usize index = 0; index < BackendRows; ++index) {
        xs[index] = FloatBits(BackendInputX(index));
    }

    Column& negatedOut = data.AddFloatOut();
    Column& scaledOut = data.AddFloatOut();
    Column& squareOut = data.AddFloatOut();
    REQUIRE(static_cast<bool>(Run(compiled.program, data)));
    for (usize index = 0; index < BackendRows; ++index) {
        const float value = BackendInputX(index);
        const float squared = value * value;
        CHECK(negatedOut[index] == FloatBits(-(squared + 1.0f)));
        CHECK(scaledOut[index] == FloatBits(squared * 3.0f));
        CHECK(squareOut[index] == FloatBits(squared));
    }
}

TEST(PlumeCompiler_BackendConstantOperandSites) {
    // uniform·상수가 Output 값, 외부 입력, acquire_index mask 자리에 온다(VM 조립기 fixup 자리).
    PlumeIrBuilder ir;
    const uint16 set = ir.AddDataSet({{0, 0, 0}, {2, 1, 0}});
    const uint32 scale = ir.AddUniform(PlumeIrType::Float);
    const uint32 keep = ir.AddUniform(PlumeIrType::Bool);
    const uint32 tag = ir.AddUniform(PlumeIrType::Int);
    const PlumeIrType inputs[] = {PlumeIrType::Float};
    const PlumeIrType outputs[] = {PlumeIrType::Float, PlumeIrType::Float};
    const uint32 external = ir.AddExternal(0, "DoubleAndShift", inputs, outputs);
    const PlumeIrValue call = ir.ExternalCall(external, {ir.Uniform(scale)});
    const PlumeIrValue doubled = ir.Project(call, 0);
    ir.AcquireIndex(set, ir.Uniform(keep));
    ir.Output(set, PlumeVmComponentKind::Float, 0, ir.ConstantFloat(2.5f));
    ir.Output(set, PlumeVmComponentKind::Float, 1, doubled);
    ir.Output(set, PlumeVmComponentKind::Int32, 0, ir.Uniform(tag));
    const Compiled compiled = CompileAndLoad(ir);
    CHECK(compiled.script.uniformCount == 3);

    RunData data(BackendRows);
    Column& constantOut = data.AddFloatOut();
    Column& doubledOut = data.AddFloatOut();
    Column& tagOut = data.AddIntOut();
    constexpr int32 Tag = 42;
    const uint32 uniforms[] = {FloatBits(3.0f), NumericLimits<uint32>::Max(),
                               static_cast<uint32>(Tag)};
    data.uniforms = uniforms;
    const PlumeVmBoundExternal bound[] = {{&BackendDoubleAndShift, nullptr}};
    data.externals = bound;
    const auto report = Run(compiled.program, data);
    REQUIRE(static_cast<bool>(report));
    CHECK(report.Value().outputCount[0] == static_cast<int32>(BackendRows));
    for (usize index = 0; index < BackendRows; ++index) {
        CHECK(constantOut[index] == FloatBits(2.5f));
        CHECK(doubledOut[index] == FloatBits(6.0f));
        CHECK(static_cast<int32>(tagOut[index]) == Tag);
    }
}

TEST(PlumeCompiler_BackendHalfComponents) {
    // half 입력은 float 값이 되고 float 값은 half로 쓴다.
    PlumeIrBuilder ir;
    const uint16 set = ir.AddDataSet({{0, 0, 1}, {0, 0, 1}});
    const PlumeIrValue h = ir.Input(set, PlumeVmComponentKind::Half, 0);
    ir.AcquireIndex(set, ir.ConstantBool(true));
    ir.Output(set, PlumeVmComponentKind::Half, 0,
              ir.Compute(PlumeVmOp::Add, {h, ir.ConstantFloat(2.0f)}));
    const Compiled compiled = CompileAndLoad(ir);
    CHECK(CountOp(compiled, PlumeVmOp::InputDataHalf) == 1);
    CHECK(CountOp(compiled, PlumeVmOp::OutputDataHalf) == 1);

    RunData data(BackendRows);
    HalfColumn& in = data.AddHalfIn();
    for (usize index = 0; index < BackendRows; ++index) {
        in[index] = Float16::FromFloat(BackendInputX(index)).bits;
    }

    HalfColumn& out = data.AddHalfOut();
    REQUIRE(static_cast<bool>(Run(compiled.program, data)));
    for (usize index = 0; index < BackendRows; ++index) {
        // 입력 값은 0.5 간격이라 half로 정확하고, 2를 더한 값도 정확하다.
        CHECK(out[index] == Float16::FromFloat(BackendInputX(index) + 2.0f).bits);
    }
}

} // namespace rocks::plume_compiler_test
