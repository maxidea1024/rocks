#include <PlumeTestFixtures/PlumeCompilerTestEnv.h>

#include <Core/Text/StringBuilder.h>
#include <PlumeCompiler/PlumeIrText.h>
#include <TestSupport/Test.h>

// IR 글 golden이다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.12.1·6.12.3절). 선언과 명령
// 종류 전부를 한 스크립트에 넣는다.
namespace rocks::plume_compiler_test {

TEST(PlumeCompiler_IrTextGolden) {
    PlumeIrBuilder ir;
    const uint16 set = ir.AddDataSet({{3, 1, 1}, {3, 1, 0}});
    const uint32 uniform = ir.AddUniform(PlumeIrType::Float);
    const PlumeIrType inputs[] = {PlumeIrType::Float};
    const PlumeIrType outputs[] = {PlumeIrType::Float, PlumeIrType::Int};
    const uint32 external = ir.AddExternal(2, "Sample", inputs, outputs, 1);
    const uint32 scope = ir.AddStatScope("Module");
    ir.EnterStat(scope);
    const PlumeIrValue x = ir.Input(set, PlumeVmComponentKind::Float, 2);
    const PlumeIrValue h = ir.Input(set, PlumeVmComponentKind::Half, 0, true);
    const PlumeIrValue c = ir.ConstantFloat(1.5f);
    const PlumeIrValue sum = ir.Compute(PlumeVmOp::Add, {x, c});
    const PlumeIrValue u = ir.Uniform(uniform);
    const PlumeIrValue call = ir.ExternalCall(external, {u});
    const PlumeIrValue projected = ir.Project(call, 1);
    const PlumeIrValue ids = ir.AcquireId(set);
    const PlumeIrValue row = ir.ExecIndex();
    const PlumeIrValue minusThree = ir.ConstantInt(-3);
    const PlumeIrValue truth = ir.ConstantBool(true);
    ir.ExitStat();
    ir.AcquireIndex(set, truth);
    ir.Output(set, PlumeVmComponentKind::Float, 2, ir.Compute(PlumeVmOp::Mul, {sum, h}));
    ir.Output(
        set, PlumeVmComponentKind::Int32, 0,
        ir.Compute(PlumeVmOp::AddI, {ir.Compute(PlumeVmOp::AddI, {projected, row}), minusThree}));
    ir.UpdateId(set, ir.Project(ids, 0));
    auto script = ir.Finish();
    REQUIRE(static_cast<bool>(script));

    StringBuilder<> text(TestAllocator());
    REQUIRE(static_cast<bool>(WritePlumeIrText(script.Value(), text)));
    constexpr StringView Expected = "dataset 0 in f3 i1 h1 out f3 i1 h0\n"
                                    "uniform 0 float\n"
                                    "external 0 slot 2 \"Sample\" (float) -> (float int) flags 1\n"
                                    "scope 0 \"Module\"\n"
                                    "enter 0\n"
                                    "%1 = float input 0 float 2\n"
                                    "%2 = float input.noadvance 0 half 0\n"
                                    "%3 = float const 1.5\n"
                                    "%4 = float add %1 %3\n"
                                    "%5 = float uniform 0\n"
                                    "%6 = call 0 %5\n"
                                    "%7 = int project %6 1\n"
                                    "%8 = acquireid 0\n"
                                    "%9 = int execindex\n"
                                    "%10 = int const -3\n"
                                    "%11 = bool const true\n"
                                    "exit\n"
                                    "acquireindex 0 %11\n"
                                    "%14 = float mul %4 %2\n"
                                    "output 0 float 2 %14\n"
                                    "%16 = int addi %7 %9\n"
                                    "%17 = int addi %16 %10\n"
                                    "output 0 int32 0 %17\n"
                                    "%19 = int project %8 0\n"
                                    "updateid 0 %19\n";
    CHECK(text.View() == Expected);

    // 같은 IR은 같은 글이다.
    StringBuilder<> again(TestAllocator());
    REQUIRE(static_cast<bool>(WritePlumeIrText(script.Value(), again)));
    CHECK(again.View() == text.View());
}

TEST(PlumeCompiler_IrTextEscapesAndNan) {
    // 이름 안 따옴표·역사선·제어 byte와 비ASCII, NaN payload가 글에서 구별된다.
    PlumeIrBuilder ir;
    ir.AddExternal(0, "a\"b\\c\nd\x7F\xC3\xA9", Span<const PlumeIrType>(),
                   Span<const PlumeIrType>());
    ir.AddStatScope("tab\there");
    constexpr uint32 QuietNan = 0x7FC00000u;
    constexpr uint32 PayloadNan = 0xFFC00001u;
    ir.Constant(PlumeIrType::Float, QuietNan);
    ir.Constant(PlumeIrType::Float, PayloadNan);
    auto script = ir.Finish();
    REQUIRE(static_cast<bool>(script));

    StringBuilder<> text(TestAllocator());
    REQUIRE(static_cast<bool>(WritePlumeIrText(script.Value(), text)));
    constexpr StringView Expected =
        "external 0 slot 0 \"a\\\"b\\\\c\\x0Ad\\x7F\xC3\xA9\" () -> () flags 0\n"
        "scope 0 \"tab\\x09here\"\n"
        "%0 = float const nan 0x7FC00000\n"
        "%1 = float const nan 0xFFC00001\n";
    CHECK(text.View() == Expected);
}

} // namespace rocks::plume_compiler_test
