#include <PlumeTestFixtures/PlumeCompilerTestEnv.h>

#include <Base/InitializerList.h>
#include <Plume/PlumeDataSetLayout.h>
#include <PlumeCompiler/PlumeIrAttributeDependencies.h>
#include <TestSupport/Test.h>

// 속성 다듬기 판정 시험이다(Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.11-Composition.ko.md
// PU4e2b, 시험 목록 06.12.12절): 남길 출력에서 거꾸로 닿은 Input, 스크립트 사이 되풀이,
// AcquireIndex·효과 외부 함수 시작점, 순수 외부 함수는 시작점 아님, 인자 오류.
namespace rocks::plume_compiler_test {

namespace {

// layout: A·B·D는 float 열 0·1·2, C는 int32 열 0이다.
constexpr usize DependencyA = 0;
constexpr usize DependencyB = 1;
constexpr usize DependencyD = 3;
constexpr usize DependencyVariables = 4;
constexpr uint16 DependencyFloatA = 0;
constexpr uint16 DependencyFloatB = 1;
constexpr uint16 DependencyFloatD = 2;
constexpr uint16 DependencyIntC = 0;
constexpr PlumeVmDataSetLayout DependencyVmLayout{{3, 1, 0}, {3, 1, 0}};

void DependencyLayout(PlumeDataSetLayout& layout) noexcept {
    Need(static_cast<bool>(layout.AddVariable("Particles.A", PlumeTypes::Float)) &&
             static_cast<bool>(layout.AddVariable("Particles.B", PlumeTypes::Float)) &&
             static_cast<bool>(layout.AddVariable("Particles.C", PlumeTypes::Int)) &&
             static_cast<bool>(layout.AddVariable("Particles.D", PlumeTypes::Float)),
         "layout failed");
}

PlumeIrScript DependencyFinish(PlumeIrBuilder& ir) noexcept {
    auto script = ir.Finish();
    Need(static_cast<bool>(script), "IR finish failed");
    return Move(script.Value());
}

// to 열 ← from 열 + 1(float)이다.
PlumeIrScript DependencyCopy(uint16 to, uint16 from) noexcept {
    PlumeIrBuilder ir;
    ir.AddDataSet(DependencyVmLayout);
    const PlumeIrValue input = ir.Input(0, PlumeVmComponentKind::Float, from);
    const PlumeIrValue sum = ir.Compute(PlumeVmOp::Add, {input, ir.ConstantFloat(1.0f)});
    ir.AcquireIndex(0, ir.ConstantBool(true));
    ir.Output(0, PlumeVmComponentKind::Float, to, sum);
    return DependencyFinish(ir);
}

// 씨앗 seeds로 판정한 kept다.
Array<uint8> DependencyMark(Span<const PlumeIrScript* const> scripts,
                            std::initializer_list<usize> seeds) noexcept {
    PlumeDataSetLayout layout;
    DependencyLayout(layout);
    Array<uint8> kept(TestAllocator());
    Need(static_cast<bool>(kept.TryResize(DependencyVariables)), "kept failed");
    for (uint8& flag : kept) {
        flag = 0;
    }

    for (const usize seed : seeds) {
        kept[seed] = 1;
    }

    Need(static_cast<bool>(MarkPlumeIrAttributeDependencies(scripts, layout, kept.View())),
         "mark failed");
    return kept;
}

bool DependencyIs(const Array<uint8>& kept, std::initializer_list<uint8> expected) noexcept {
    usize index = 0;
    for (const uint8 flag : expected) {
        if (kept[index++] != flag) {
            return false;
        }
    }

    return true;
}

} // namespace

TEST(PlumeCompiler_DependencyKeptOutputReadsInput) {
    // B ← A + 1이고 B를 남기면 A도 남는다. 남기지 않은 출력(C ← C)이 읽는 C는 남지 않는다.
    PlumeIrBuilder ir;
    ir.AddDataSet(DependencyVmLayout);
    const PlumeIrValue a = ir.Input(0, PlumeVmComponentKind::Float, DependencyFloatA);
    ir.AcquireIndex(0, ir.ConstantBool(true));
    ir.Output(0, PlumeVmComponentKind::Float, DependencyFloatB,
              ir.Compute(PlumeVmOp::Add, {a, ir.ConstantFloat(1.0f)}));
    ir.Output(0, PlumeVmComponentKind::Int32, DependencyIntC,
              ir.Input(0, PlumeVmComponentKind::Int32, DependencyIntC));
    const PlumeIrScript script = DependencyFinish(ir);
    const PlumeIrScript* scripts[] = {&script};
    CHECK(DependencyIs(DependencyMark(scripts, {DependencyB}), {1, 1, 0, 0}));
    CHECK(DependencyIs(DependencyMark(scripts, {}), {0, 0, 0, 0}));
}

TEST(PlumeCompiler_DependencyRepeatsAcrossScripts) {
    // 첫 스크립트 B ← D, 둘째 A ← B. A를 남기면 둘째가 B를, 다음 바퀴에 첫째가 D를 더한다.
    const PlumeIrScript first = DependencyCopy(DependencyFloatB, DependencyFloatD);
    const PlumeIrScript second = DependencyCopy(DependencyFloatA, DependencyFloatB);
    const PlumeIrScript* scripts[] = {&first, &second};
    CHECK(DependencyIs(DependencyMark(scripts, {DependencyA}), {1, 1, 0, 1}));
}

TEST(PlumeCompiler_DependencyEffectRoots) {
    // AcquireIndex mask가 읽는 C, 효과 외부 함수가 읽는 C는 씨앗 없이도 남는다. 순수 외부 함수는
    // 결과가 남길 출력에 닿을 때만 남긴다.
    {
        PlumeIrBuilder ir;
        ir.AddDataSet(DependencyVmLayout);
        ir.AcquireIndex(0, ir.InputBool(0, DependencyIntC));
        const PlumeIrScript script = DependencyFinish(ir);
        const PlumeIrScript* scripts[] = {&script};
        CHECK(DependencyIs(DependencyMark(scripts, {}), {0, 0, 1, 0}));
    }

    for (const bool pure : {false, true}) {
        PlumeIrBuilder ir;
        ir.AddDataSet(DependencyVmLayout);
        const PlumeIrType inputs[] = {PlumeIrType::Int};
        const PlumeIrType outputs[] = {PlumeIrType::Float};
        const uint32 external =
            ir.AddExternal(0, "Port.Write", inputs, outputs, pure ? PlumeVmExternalPure : uint8{0});
        const PlumeIrValue call =
            ir.ExternalCall(external, {ir.Input(0, PlumeVmComponentKind::Int32, DependencyIntC)});
        // 결과는 D에 쓴다(D를 남기면 순수 함수 입력도 남는다).
        ir.AcquireIndex(0, ir.ConstantBool(true));
        ir.Output(0, PlumeVmComponentKind::Float, DependencyFloatD, ir.Project(call, 0));
        const PlumeIrScript script = DependencyFinish(ir);
        const PlumeIrScript* scripts[] = {&script};
        CHECK(DependencyIs(DependencyMark(scripts, {}), {0, 0, pure ? uint8{0} : uint8{1}, 0}));
        CHECK(DependencyIs(DependencyMark(scripts, {DependencyD}), {0, 0, 1, 1}));
    }
}

TEST(PlumeCompiler_DependencyArguments) {
    // kept 크기가 변수 수와 다르거나, 데이터셋 0 Input·Output 성분이 layout 열 밖이면
    // InvalidArgument다.
    const PlumeIrScript script = DependencyCopy(DependencyFloatB, DependencyFloatD);
    const PlumeIrScript* scripts[] = {&script};
    PlumeDataSetLayout layout;
    DependencyLayout(layout);
    uint8 shortKept[DependencyVariables - 1] = {};
    auto wrongSize = MarkPlumeIrAttributeDependencies(scripts, layout, Span<uint8>(shortKept));
    REQUIRE(!wrongSize);
    CHECK(wrongSize.Error() == ErrorCode::InvalidArgument);

    // layout이 A 하나뿐이면 B 출력(열 1)은 열 밖이다.
    PlumeDataSetLayout small;
    Need(static_cast<bool>(small.AddVariable("Particles.A", PlumeTypes::Float)), "layout failed");
    uint8 oneKept[1] = {1};
    auto outside = MarkPlumeIrAttributeDependencies(scripts, small, Span<uint8>(oneKept));
    REQUIRE(!outside);
    CHECK(outside.Error() == ErrorCode::InvalidArgument);
}

} // namespace rocks::plume_compiler_test
