#include <PlumeTestFixtures/PlumeCompilerTestEnv.h>
#include <PlumeTestFixtures/PlumeCompilerTestLogs.h>

#include <Base/InitializerList.h>
#include <PlumeCompiler/PlumeIrSignature.h>
#include <TestSupport/Test.h>

// IR 조립기·형 표 시험이다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.12.3절 조립기 줄).
namespace rocks::plume_compiler_test {

namespace {

constexpr PlumeVmDataSetLayout BuilderTestLayout{{2, 1, 1}, {2, 1, 1}};
constexpr StringView BuilderRejectTemplate =
    "Plume IR builder rejected the script after {Count} instructions: {Reason}";

// 오류 하나를 만드는 함수를 받아 Finish가 code로 실패하는지 본다.
template <typename Body>
bool FinishFails(Body&& body, ErrorCode code = ErrorCode::InvalidArgument) noexcept {
    PlumeIrBuilder ir;
    body(ir);
    auto finished = ir.Finish();
    return !finished && finished.Error() == code;
}

// 형 type의 상수다.
PlumeIrValue BuilderConstantOf(PlumeIrBuilder& ir, PlumeIrType type) noexcept {
    switch (type) {
    case PlumeIrType::Float:
        return ir.ConstantFloat(1.25f);
    case PlumeIrType::Int:
        return ir.ConstantInt(3);
    case PlumeIrType::Bool:
        return ir.ConstantBool(true);
    }

    return ir.ConstantFloat(1.25f);
}

// value를 쓰는 효과로 끝내 백엔드가 버리지 않게 한다(Bool은 남길 행 mask, 나머지는 출력).
void BuilderConsume(PlumeIrBuilder& ir, uint16 set, PlumeIrValue value) noexcept {
    switch (ir.TypeOf(value)) {
    case PlumeIrType::Bool:
        ir.AcquireIndex(set, value);
        return;
    case PlumeIrType::Float:
        ir.AcquireIndex(set, ir.ConstantBool(true));
        ir.Output(set, PlumeVmComponentKind::Float, 0, value);
        return;
    case PlumeIrType::Int:
        ir.AcquireIndex(set, ir.ConstantBool(true));
        ir.Output(set, PlumeVmComponentKind::Int32, 0, value);
        return;
    }
}

// op 하나(select는 결과 형 select)를 형 표의 형 상수로 계산하고, 결과 형과 Load 통과를 본다.
bool BuilderComputeLoads(PlumeVmOp op, PlumeIrType selectType) noexcept {
    PlumeIrSignature signature;
    Need(PlumeIrComputeSignature(op, signature), "op is not a compute op");
    PlumeIrBuilder ir;
    const uint16 set = ir.AddDataSet({{0, 0, 0}, {1, 1, 0}});
    PlumeIrValue operands[PlumeIrMaxComputeInputs];
    for (uint32 index = 0; index < signature.inputCount; ++index) {
        const PlumeIrType type =
            signature.generic && index != 0 ? selectType : signature.inputs[index];
        operands[index] = BuilderConstantOf(ir, type);
    }

    const PlumeIrValue result =
        ir.Compute(op, Span<const PlumeIrValue>(operands, signature.inputCount));
    const PlumeIrType expected = signature.generic ? selectType : signature.result;
    if (!result.IsValid() || ir.TypeOf(result) != expected) {
        return false;
    }

    BuilderConsume(ir, set, result);
    const Compiled compiled = CompileAndLoad(ir);
    return CountOp(compiled, op) == 1;
}

} // namespace

TEST(PlumeCompiler_ComputeOpsAll) {
    // 형 표대로 계산 연산마다 하나씩: 결과 형, 백엔드, Load까지.
    uint32 computeOps = 0;
    for (uint16 raw = 0; raw < PlumeVmOpCount; ++raw) {
        const PlumeVmOp op = static_cast<PlumeVmOp>(raw);
        if (PlumeVmOpInfoOf(op).form != PlumeVmOpForm::Compute) {
            continue;
        }

        ++computeOps;
        if (op == PlumeVmOp::Select) {
            CHECK(BuilderComputeLoads(op, PlumeIrType::Float));
            CHECK(BuilderComputeLoads(op, PlumeIrType::Int));
            CHECK(BuilderComputeLoads(op, PlumeIrType::Bool));
            continue;
        }

        CHECK(BuilderComputeLoads(op, PlumeIrType::Float));
    }

    CHECK(computeOps > 0);
}

TEST(PlumeCompiler_SignatureTable) {
    for (uint16 raw = 0; raw < PlumeVmOpCount; ++raw) {
        const PlumeVmOp op = static_cast<PlumeVmOp>(raw);
        PlumeIrSignature signature;
        const bool compute = PlumeVmOpInfoOf(op).form == PlumeVmOpForm::Compute;
        CHECK(PlumeIrComputeSignature(op, signature) == compute);
        if (compute) {
            CHECK(signature.inputCount == PlumeVmOpInfoOf(op).inputCount);
        }
    }

    PlumeIrSignature signature;
    CHECK(PlumeIrComputeSignature(PlumeVmOp::CmpLt, signature));
    CHECK(signature.inputs[0] == PlumeIrType::Float && signature.result == PlumeIrType::Bool);
    CHECK(PlumeIrComputeSignature(PlumeVmOp::Select, signature) && signature.generic);
    CHECK(signature.inputs[0] == PlumeIrType::Bool);
    CHECK(PlumeIrComputeSignature(PlumeVmOp::CmpEqI, signature));
    CHECK(signature.inputs[1] == PlumeIrType::Int && signature.result == PlumeIrType::Bool);
    CHECK(PlumeIrComputeSignature(PlumeVmOp::LogicNot, signature));
    CHECK(signature.inputCount == 1 && signature.inputs[0] == PlumeIrType::Bool);
    CHECK(PlumeIrComputeSignature(PlumeVmOp::F2I, signature) &&
          signature.result == PlumeIrType::Int);
    CHECK(PlumeIrComputeSignature(PlumeVmOp::Iasf, signature));
    CHECK(signature.inputs[0] == PlumeIrType::Int && signature.result == PlumeIrType::Float);
    CHECK(PlumeIrComputeSignature(PlumeVmOp::B2I, signature));
    CHECK(signature.inputs[0] == PlumeIrType::Bool && signature.result == PlumeIrType::Int);
    CHECK(PlumeIrComputeSignature(PlumeVmOp::HalfToFloat, signature));
    CHECK(signature.inputs[0] == PlumeIrType::Int && signature.result == PlumeIrType::Float);
    CHECK(PlumeIrComputeSignature(PlumeVmOp::RandomI, signature));
    CHECK(signature.inputs[0] == PlumeIrType::Int && signature.result == PlumeIrType::Int);
    CHECK(PlumeIrComputeSignature(PlumeVmOp::Noise3D, signature) && signature.inputCount == 3);
    CHECK(!PlumeIrComputeSignature(PlumeVmOp::InputDataFloat, signature));
    CHECK(!PlumeIrComputeSignature(PlumeVmOp::Done, signature));
}

TEST(PlumeCompiler_BuilderTypes) {
    PlumeIrBuilder ir;
    const uint16 set = ir.AddDataSet(BuilderTestLayout);
    const PlumeIrValue x = ir.Input(set, PlumeVmComponentKind::Float, 0);
    const PlumeIrValue h = ir.Input(set, PlumeVmComponentKind::Half, 0);
    const PlumeIrValue n = ir.Input(set, PlumeVmComponentKind::Int32, 0);
    CHECK(ir.TypeOf(x) == PlumeIrType::Float);
    CHECK(ir.TypeOf(h) == PlumeIrType::Float);
    CHECK(ir.TypeOf(n) == PlumeIrType::Int);
    const PlumeIrValue less = ir.Compute(PlumeVmOp::CmpLt, {x, h});
    CHECK(ir.TypeOf(less) == PlumeIrType::Bool);
    const PlumeIrValue chosen = ir.Compute(PlumeVmOp::Select, {less, n, ir.ConstantInt(4)});
    CHECK(ir.TypeOf(chosen) == PlumeIrType::Int);
    const PlumeIrValue mask = ir.Compute(PlumeVmOp::Select, {less, less, ir.ConstantBool(false)});
    CHECK(ir.TypeOf(mask) == PlumeIrType::Bool);
    CHECK(ir.TypeOf(ir.ExecIndex()) == PlumeIrType::Int);

    // 같은 입력은 한 값이다. noAdvance 판은 다른 값이다.
    CHECK(ir.Input(set, PlumeVmComponentKind::Float, 0) == x);
    CHECK(!(ir.Input(set, PlumeVmComponentKind::Float, 0, true) == x));
    CHECK(!(ir.Input(set, PlumeVmComponentKind::Float, 1) == x));

    // 같은 출력 Project는 한 값이다.
    const PlumeIrType outputs[] = {PlumeIrType::Float, PlumeIrType::Int};
    const uint32 external = ir.AddExternal(3, "Sample", Span<const PlumeIrType>(), outputs);
    const PlumeIrValue call = ir.ExternalCall(external, Span<const PlumeIrValue>());
    const PlumeIrValue second = ir.Project(call, 1);
    CHECK(ir.TypeOf(second) == PlumeIrType::Int);
    CHECK(ir.Project(call, 1) == second);
    CHECK(ir.TypeOf(ir.Project(call, 0)) == PlumeIrType::Float);
    const PlumeIrValue ids = ir.AcquireId(set);
    CHECK(ir.TypeOf(ir.Project(ids, 0)) == PlumeIrType::Int);
    ir.AcquireIndex(set, mask);
    ir.Output(set, PlumeVmComponentKind::Int32, 0, chosen);
    ir.UpdateId(set, ir.Project(ids, 0));
    auto script = ir.Finish();
    REQUIRE(static_cast<bool>(script));
    CHECK(script.Value().ExternalCount() == 1);
    CHECK(script.Value().External(0).name == StringView("Sample"));
    CHECK(script.Value().External(0).outputs.Size() == 2);
    CHECK(script.Value().External(0).portSlot == 3);
}

TEST(PlumeCompiler_BuilderInputBool) {
    // bool 속성은 int32 열을 Bool 값으로 읽는다(같은 열의 Int 입력과 다른 값). Bool 값은 int32 열에
    // 그대로 쓴다(UE FNiagaraBool: 참 −1, 거짓 0).
    PlumeIrBuilder ir;
    const uint16 set = ir.AddDataSet({{0, 1, 0}, {0, 2, 0}});
    const PlumeIrValue flag = ir.InputBool(set, 0);
    const PlumeIrValue raw = ir.Input(set, PlumeVmComponentKind::Int32, 0);
    CHECK(ir.TypeOf(flag) == PlumeIrType::Bool);
    CHECK(ir.TypeOf(raw) == PlumeIrType::Int);
    CHECK(!(flag == raw));
    CHECK(ir.InputBool(set, 0) == flag);
    CHECK(!(ir.InputBool(set, 0, true) == flag));
    const PlumeIrValue chosen = ir.Compute(PlumeVmOp::Select, {flag, ir.ConstantInt(7), raw});
    ir.AcquireIndex(set, ir.ConstantBool(true));
    ir.Output(set, PlumeVmComponentKind::Int32, 0, flag);
    ir.Output(set, PlumeVmComponentKind::Int32, 1, chosen);
    Compiled compiled = CompileAndLoad(ir);
    constexpr usize Rows = 4;
    RunData data(Rows);
    Column& input = data.AddIntIn();
    data.AddIntOut();
    data.AddIntOut();
    for (usize row = 0; row < Rows; ++row) {
        input[row] = row % 2 == 0 ? 0xFFFFFFFFu : 0u;
    }

    REQUIRE(static_cast<bool>(Run(compiled.program, data)));
    for (usize row = 0; row < Rows; ++row) {
        const bool truth = row % 2 == 0;
        CHECK(data.intOut[0][row] == (truth ? 0xFFFFFFFFu : 0u));
        CHECK(data.intOut[1][row] == (truth ? 7u : 0u));
    }
}

TEST(PlumeCompiler_BuilderRejects) {
    // 형 표와 다른 피연산자 형.
    CHECK(FinishFails([](PlumeIrBuilder& ir) {
        ir.Compute(PlumeVmOp::Add, {ir.ConstantFloat(1.0f), ir.ConstantInt(1)});
    }));
    CHECK(FinishFails([](PlumeIrBuilder& ir) {
        ir.Compute(PlumeVmOp::LogicAnd, {ir.ConstantFloat(1.0f), ir.ConstantBool(true)});
    }));
    CHECK(FinishFails([](PlumeIrBuilder& ir) {
        ir.Compute(PlumeVmOp::Select,
                   {ir.ConstantBool(true), ir.ConstantFloat(1.0f), ir.ConstantInt(1)});
    }));
    CHECK(FinishFails([](PlumeIrBuilder& ir) {
        ir.Compute(PlumeVmOp::Select,
                   {ir.ConstantInt(1), ir.ConstantFloat(1.0f), ir.ConstantFloat(2.0f)});
    }));
    // 피연산자 수, 계산 꼴이 아닌 연산, 없는 값.
    CHECK(FinishFails(
        [](PlumeIrBuilder& ir) { ir.Compute(PlumeVmOp::Add, {ir.ConstantFloat(1.0f)}); }));
    CHECK(FinishFails([](PlumeIrBuilder& ir) {
        ir.Compute(PlumeVmOp::InputDataFloat, {ir.ConstantFloat(1.0f)});
    }));
    CHECK(FinishFails([](PlumeIrBuilder& ir) { ir.Compute(PlumeVmOp::Neg, {PlumeIrValue{77}}); }));
    // Bool 상수 bit, 선언 안 한 uniform·데이터셋·성분.
    CHECK(FinishFails([](PlumeIrBuilder& ir) { ir.Constant(PlumeIrType::Bool, 1); }));
    CHECK(FinishFails([](PlumeIrBuilder& ir) { ir.Uniform(0); }));
    CHECK(FinishFails([](PlumeIrBuilder& ir) { ir.Input(0, PlumeVmComponentKind::Float, 0); }));
    CHECK(FinishFails([](PlumeIrBuilder& ir) {
        const uint16 set = ir.AddDataSet(BuilderTestLayout);
        ir.Input(set, PlumeVmComponentKind::Float, 2);
    }));
    // 외부 호출 입력 수·형, 이름 없음, Project 범위.
    CHECK(FinishFails([](PlumeIrBuilder& ir) {
        const PlumeIrType inputs[] = {PlumeIrType::Float};
        const uint32 external = ir.AddExternal(0, "F", inputs, Span<const PlumeIrType>());
        ir.ExternalCall(external, Span<const PlumeIrValue>());
    }));
    CHECK(FinishFails([](PlumeIrBuilder& ir) {
        const PlumeIrType inputs[] = {PlumeIrType::Float};
        const uint32 external = ir.AddExternal(0, "F", inputs, Span<const PlumeIrType>());
        ir.ExternalCall(external, {ir.ConstantInt(1)});
    }));
    CHECK(FinishFails([](PlumeIrBuilder& ir) {
        ir.AddExternal(0, "", Span<const PlumeIrType>(), Span<const PlumeIrType>());
    }));
    CHECK(FinishFails([](PlumeIrBuilder& ir) {
        const PlumeIrType outputs[] = {PlumeIrType::Float};
        const uint32 external = ir.AddExternal(0, "F", Span<const PlumeIrType>(), outputs);
        ir.Project(ir.ExternalCall(external, Span<const PlumeIrValue>()), 1);
    }));
    CHECK(FinishFails([](PlumeIrBuilder& ir) { ir.Project(ir.ConstantFloat(1.0f), 0); }));
    // 다중 출력 명령은 값이 아니다.
    CHECK(FinishFails([](PlumeIrBuilder& ir) {
        const PlumeIrType outputs[] = {PlumeIrType::Float};
        const uint32 external = ir.AddExternal(0, "F", Span<const PlumeIrType>(), outputs);
        const PlumeIrValue call = ir.ExternalCall(external, Span<const PlumeIrValue>());
        ir.Compute(PlumeVmOp::Neg, {call});
    }));
    // 출력 순서·중복·형.
    CHECK(FinishFails([](PlumeIrBuilder& ir) {
        const uint16 set = ir.AddDataSet(BuilderTestLayout);
        ir.Output(set, PlumeVmComponentKind::Float, 0, ir.ConstantFloat(1.0f));
    }));
    CHECK(FinishFails([](PlumeIrBuilder& ir) {
        const uint16 set = ir.AddDataSet(BuilderTestLayout);
        ir.AcquireIndex(set, ir.ConstantBool(true));
        ir.Output(set, PlumeVmComponentKind::Float, 0, ir.ConstantFloat(1.0f));
        ir.Output(set, PlumeVmComponentKind::Float, 0, ir.ConstantFloat(2.0f));
    }));
    CHECK(FinishFails([](PlumeIrBuilder& ir) {
        const uint16 set = ir.AddDataSet(BuilderTestLayout);
        ir.AcquireIndex(set, ir.ConstantBool(true));
        ir.Output(set, PlumeVmComponentKind::Int32, 0, ir.ConstantFloat(1.0f));
    }));
    CHECK(FinishFails([](PlumeIrBuilder& ir) {
        const uint16 set = ir.AddDataSet(BuilderTestLayout);
        ir.AcquireIndex(set, ir.ConstantBool(true));
        ir.AcquireIndex(set, ir.ConstantBool(true));
    }));
    CHECK(FinishFails([](PlumeIrBuilder& ir) {
        const uint16 set = ir.AddDataSet(BuilderTestLayout);
        ir.AcquireIndex(set, ir.ConstantInt(-1));
    }));
    CHECK(FinishFails([](PlumeIrBuilder& ir) {
        const uint16 set = ir.AddDataSet(BuilderTestLayout);
        ir.UpdateId(set, ir.ConstantInt(0));
    }));
    CHECK(FinishFails([](PlumeIrBuilder& ir) {
        const uint16 set = ir.AddDataSet(BuilderTestLayout);
        ir.AcquireIndex(set, ir.ConstantBool(true));
        ir.UpdateId(set, ir.ConstantInt(0));
        ir.UpdateId(set, ir.ConstantInt(1));
    }));
    CHECK(FinishFails([](PlumeIrBuilder& ir) {
        const uint16 set = ir.AddDataSet(BuilderTestLayout);
        ir.AcquireId(set);
        ir.AcquireId(set);
    }));
    // 통계 scope 짝·깊이·선언.
    CHECK(FinishFails([](PlumeIrBuilder& ir) { ir.EnterStat(ir.AddStatScope("A")); }));
    CHECK(FinishFails([](PlumeIrBuilder& ir) { ir.ExitStat(); }));
    CHECK(FinishFails([](PlumeIrBuilder& ir) { ir.EnterStat(0); }));
    CHECK(FinishFails([](PlumeIrBuilder& ir) {
        const uint32 scope = ir.AddStatScope("A");
        for (uint32 depth = 0; depth <= PlumeVmMaxStatDepth; ++depth) {
            ir.EnterStat(scope);
        }

        for (uint32 depth = 0; depth <= PlumeVmMaxStatDepth; ++depth) {
            ir.ExitStat();
        }
    }));
    // 데이터셋 상한.
    CHECK(FinishFails(
        [](PlumeIrBuilder& ir) {
            for (uint32 index = 0; index <= PlumeVmMaxDataSets; ++index) {
                ir.AddDataSet(BuilderTestLayout);
            }
        },
        ErrorCode::CapacityExceeded));

    // 오류 뒤 명령은 무효 값이고 Finish 뒤 조립기는 비어 다시 쓸 수 있다. 거부는 Error 로그 한
    // 줄이다.
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    PlumeIrBuilder ir;
    ir.Uniform(5);
    CHECK(!ir.ConstantFloat(1.0f).IsValid());
    CHECK(!ir.Finish());
    CHECK(logs.Count(LogLevel::Error, BuilderRejectTemplate) == 1);
    CHECK(ir.ConstantFloat(1.0f).IsValid());
    CHECK(static_cast<bool>(ir.Finish()));
    CHECK(logs.Count(LogLevel::Error, BuilderRejectTemplate) == 1);
}

TEST(PlumeCompiler_BuilderRejectsDeclarations) {
    // 선언 안 한 외부 함수·데이터셋.
    CHECK(FinishFails([](PlumeIrBuilder& ir) { ir.ExternalCall(0, Span<const PlumeIrValue>()); }));
    CHECK(FinishFails([](PlumeIrBuilder& ir) { ir.AcquireIndex(0, ir.ConstantBool(true)); }));
    CHECK(FinishFails([](PlumeIrBuilder& ir) { ir.UpdateId(0, ir.ConstantInt(0)); }));
    CHECK(FinishFails([](PlumeIrBuilder& ir) { ir.AcquireId(0); }));
    CHECK(FinishFails([](PlumeIrBuilder& ir) {
        ir.Output(0, PlumeVmComponentKind::Float, 0, ir.ConstantFloat(1.0f));
    }));
    // 범위 밖 성분 형.
    CHECK(FinishFails([](PlumeIrBuilder& ir) {
        const uint16 set = ir.AddDataSet(BuilderTestLayout);
        constexpr uint8 BadKind = 7;
        ir.Input(set, static_cast<PlumeVmComponentKind>(BadKind), 0);
    }));
    // 이름: 빈 scope 이름, UTF-8이 아닌 이름, 너무 긴 이름.
    CHECK(FinishFails([](PlumeIrBuilder& ir) { ir.AddStatScope(""); }));
    const char invalidBytes[] = {'A', static_cast<char>(0xC3)};
    const StringView invalid(invalidBytes, sizeof(invalidBytes));
    CHECK(FinishFails([&](PlumeIrBuilder& ir) { ir.AddStatScope(invalid); }));
    CHECK(FinishFails([&](PlumeIrBuilder& ir) {
        ir.AddExternal(0, invalid, Span<const PlumeIrType>(), Span<const PlumeIrType>());
    }));
    Array<char> longName(TestAllocator());
    Need(static_cast<bool>(longName.TryResize(PlumeIrMaxNameBytes + 1)), "name allocation failed");
    for (char& byte : longName) {
        byte = 'n';
    }

    const StringView tooLong(longName.Data(), longName.Size());
    CHECK(FinishFails([&](PlumeIrBuilder& ir) { ir.AddStatScope(tooLong); },
                      ErrorCode::CapacityExceeded));
    CHECK(FinishFails(
        [&](PlumeIrBuilder& ir) {
            ir.AddExternal(0, tooLong, Span<const PlumeIrType>(), Span<const PlumeIrType>());
        },
        ErrorCode::CapacityExceeded));
    // 이름 길이 상한 자체는 된다.
    {
        PlumeIrBuilder ir;
        ir.AddStatScope(StringView(longName.Data(), PlumeIrMaxNameBytes));
        CHECK(static_cast<bool>(ir.Finish()));
    }

    // 외부 함수 flags: RequiresSerial·Pure·UsesRandomCounter 말고 다른 bit.
    CHECK(FinishFails([](PlumeIrBuilder& ir) {
        constexpr uint8 UnknownFlag = 0x08;
        ir.AddExternal(0, "F", Span<const PlumeIrType>(), Span<const PlumeIrType>(), UnknownFlag);
    }));
    for (const uint8 flags :
         {PlumeVmExternalRequiresSerial, PlumeVmExternalPure, PlumeVmExternalUsesRandomCounter}) {
        PlumeIrBuilder ir;
        ir.AddExternal(0, "F", Span<const PlumeIrType>(), Span<const PlumeIrType>(), flags);
        CHECK(static_cast<bool>(ir.Finish()));
    }

    // 외부 함수 입출력 수 상한.
    Array<PlumeIrType> manyTypes(TestAllocator());
    Need(static_cast<bool>(manyTypes.TryResize(PlumeIrMaxExternalArity + 1)), "types failed");
    for (PlumeIrType& type : manyTypes) {
        type = PlumeIrType::Float;
    }

    CHECK(FinishFails(
        [&](PlumeIrBuilder& ir) {
            ir.AddExternal(0, "F", manyTypes.View(), Span<const PlumeIrType>());
        },
        ErrorCode::CapacityExceeded));
    CHECK(FinishFails(
        [&](PlumeIrBuilder& ir) {
            ir.AddExternal(0, "F", Span<const PlumeIrType>(), manyTypes.View());
        },
        ErrorCode::CapacityExceeded));
    // 외부 함수·scope·uniform 개수 상한.
    CHECK(FinishFails(
        [](PlumeIrBuilder& ir) {
            for (uint32 index = 0; index <= PlumeVmMaxExternals; ++index) {
                ir.AddExternal(0, "F", Span<const PlumeIrType>(), Span<const PlumeIrType>());
            }
        },
        ErrorCode::CapacityExceeded));
    CHECK(FinishFails(
        [](PlumeIrBuilder& ir) {
            for (uint32 index = 0; index <= PlumeVmMaxStatScopes; ++index) {
                ir.AddStatScope("S");
            }
        },
        ErrorCode::CapacityExceeded));
    CHECK(FinishFails(
        [](PlumeIrBuilder& ir) {
            for (uint32 index = 0; index <= PlumeIrMaxUniforms; ++index) {
                ir.AddUniform(PlumeIrType::Float);
            }
        },
        ErrorCode::CapacityExceeded));
}

} // namespace rocks::plume_compiler_test
