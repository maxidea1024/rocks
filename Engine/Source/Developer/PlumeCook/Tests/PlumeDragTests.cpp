#include "PlumeUpdateExpected.h"

#include <Base/InitializerList.h>
#include <Plume/PlumeLibraryVisibility.h>
#include <Plume/PlumeModuleDependency.h>
#include <Plume/PlumeModuleDependencyConstraint.h>
#include <Plume/PlumeModuleDependencyType.h>
#include <Plume/PlumeModuleDependencyUsage.h>
#include <Plume/PlumeScriptVersion.h>
#include <TestSupport/Test.h>

#include <stdio.h>

// PU4f3c Drag
// golden이다(Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.20-UpdateForceModules.ko.md "PU4f3c
// Drag·Particle State"): 엔진 원본 Modules/Update/Forces/Drag를 입자 갱신에 부르고,
// Transient.PhysicsDrag·PhysicsRotationalDrag·DragIgnoreMass(시험이 Particles. probe로 옮김)를 판독
// 식 차례(선형 = Drag + 앞 값, 회전 = (Rotational Drag × 100 + 앞 값) × 0.01)로 계산한 값과 bit로
// 비교한다.
namespace rocks::plume_cook_test {

namespace {

namespace pct = plume_compiler_test;

constexpr StringView DragCall = "Drag";
constexpr StringView DragLinearPin = "Use Linear Drag";
constexpr StringView DragRotationalPin = "Use Rotational Drag";
constexpr StringView DragLinearName = "Transient.PhysicsDrag";
constexpr StringView DragRotationalName = "Transient.PhysicsRotationalDrag";
constexpr StringView DragIgnoreName = "Transient.DragIgnoreMass";
constexpr StringView DragLinearProbe = "Particles.Probe";
constexpr StringView DragRotationalProbe = "Particles.RotationalProbe";
constexpr StringView DragIgnoreProbe = "Particles.IgnoreProbe";

// golden 경우다.
struct DragCase {
    // static 둘(기본 참).
    bool linear = true;
    bool rotational = true;
    // 거짓이면 호출 노드의 static 핀에 값을 저장하지 않는다(모듈 기본값 참 — linear·rotational도
    // 참이어야 한다).
    bool declareStatics = true;
    // 갱신 사슬이 Drag 앞에서 Transient 값을 쓴다.
    bool prior = false;
    float priorLinear = 0.75f;
    float priorRotational = 3.0f;
    // 입력(기본값과 다르면 Drag.<입력>으로 쓴다).
    float drag = 1.0f;
    float rotationalDrag = 1.0f;
    bool ignoreMass = true;
};

void DragBuild(BenchFunctionEmitter& function, const DragCase& test) noexcept {
    const DragCase base;
    BenchChain& update = function.update;
    if (test.prior) {
        update.Write(DragLinearName, "float", pct::FloatBytes({test.priorLinear}));
        update.Write(DragRotationalName, "float", pct::FloatBytes({test.priorRotational}));
    }

    if (test.drag != base.drag) {
        update.Write("Drag.Drag", "float", pct::FloatBytes({test.drag}));
    }

    if (test.rotationalDrag != base.rotationalDrag) {
        update.Write("Drag.Rotational Drag", "float", pct::FloatBytes({test.rotationalDrag}));
    }

    if (test.ignoreMass != base.ignoreMass) {
        update.Write("Drag.Ignore Mass", "bool", pct::IntBytes({test.ignoreMass ? VmTrue : 0}));
    }

    if (test.declareStatics) {
        const Guid call = function.Call(DragCall, PlumeEngineScriptDragId,
                                        {{"Source", "parameterMap"},
                                         {DragLinearPin, "bool", true},
                                         {DragRotationalPin, "bool", true}},
                                        {{"Dest", "parameterMap"}});
        function.SetBool(call, DragLinearPin, test.linear);
        function.SetBool(call, DragRotationalPin, test.rotational);
        update.Then(call);
    } else {
        // 핀은 두되 저장 값이 없다(피호출 static 기본값 — 6.12.7절 PUD65. 핀이 아예 없으면
        // StaticSwitch는 0이다).
        pct::Need(test.linear && test.rotational, "drag case without statics expects defaults");
        update.Then(function.Call(DragCall, PlumeEngineScriptDragId,
                                  {{"Source", "parameterMap"},
                                   {DragLinearPin, "bool", true},
                                   {DragRotationalPin, "bool", true}},
                                  {{"Dest", "parameterMap"}}));
    }

    update.Copy(DragLinearName, DragLinearProbe, "float");
    update.Copy(DragRotationalName, DragRotationalProbe, "float");
    update.Copy(DragIgnoreName, DragIgnoreProbe, "bool");
}

void DragCheck(const DragCase& test) noexcept {
    ModuleBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.ImportAll());
    BenchFunctionEmitter function(bench);
    DragBuild(function, test);
    BenchFunctionCompile compiled(function, false);
    REQUIRE(compiled.Clean());
    BenchExecution run(compiled.compiled.data);

    // 쓰지 않은 Transient 읽기는 핀 기본값 0이다.
    const float priorLinear = test.prior ? test.priorLinear : 0.0f;
    const float priorRotational = test.prior ? test.priorRotational : 0.0f;
    const DragTransients expected = DragExpectedOf(
        test.linear, test.rotational, test.drag, test.rotationalDrag, priorLinear, priorRotational);
    const float linear = expected.linear;
    const float rotational = expected.rotational;
    for (usize row = 0; row < BenchRows; ++row) {
        const float actualLinear = run.particleUpdate.OutFloat(DragLinearProbe, 0, row);
        const float actualRotational = run.particleUpdate.OutFloat(DragRotationalProbe, 0, row);
        const bool same = pct::FloatBits(actualLinear) == pct::FloatBits(linear) &&
                          pct::FloatBits(actualRotational) == pct::FloatBits(rotational);
        CHECK(same);
        if (!same) {
            fprintf(stderr, "drag row %u: linear %.9g (expected %.9g), rotational %.9g (%.9g)\n",
                    static_cast<uint32>(row), actualLinear, linear, actualRotational, rotational);
        }

        CHECK(run.particleUpdate.OutInt(DragIgnoreProbe, 0, row) == (test.ignoreMass ? VmTrue : 0));
    }
}

} // namespace

TEST(PlumeCook_DragStatics) {
    // static 넷 조합 × 앞 값 있음·없음(기본 입력).
    for (const bool linear : {true, false}) {
        for (const bool rotational : {true, false}) {
            for (const bool prior : {false, true}) {
                DragCase test;
                test.linear = linear;
                test.rotational = rotational;
                test.prior = prior;
                DragCheck(test);
            }
        }
    }
}

TEST(PlumeCook_DragInputs) {
    // 입력 override: Drag·Rotational Drag·Ignore Mass(거짓), 앞 값과 함께.
    DragCase inputs;
    inputs.prior = true;
    inputs.drag = 2.5f;
    inputs.rotationalDrag = 0.37f;
    inputs.ignoreMass = false;
    DragCheck(inputs);
    // 음수 끌림도 그대로 더한다(Solve가 max(…, 0)으로 자른다).
    DragCase negative;
    negative.drag = -4.0f;
    negative.rotationalDrag = -0.5f;
    DragCheck(negative);
    // static이 꺼진 갈래는 입력을 읽지 않는다(앞 값 그대로, 회전은 × 0.01).
    DragCase off = inputs;
    off.linear = false;
    off.rotational = false;
    DragCheck(off);
    // static 핀에 저장 값이 없는 호출은 모듈 기본값(둘 다 참)으로 컴파일한다.
    DragCase unset = inputs;
    unset.declareStatics = false;
    DragCheck(unset);
}

// 자산: 라이브러리 메타데이터, UE 버전 데이터의 changeNote·제공 의존(Drag)·모듈 의존(Solve Forces
// and Velocity 뒤 — SameScript, UE 설명 그대로).
TEST(PlumeCook_DragAsset) {
    ModuleBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.ImportAll());
    const PlumeScriptVersion& drag = bench.VersionOf(PlumeEngineScriptDragId);
    CHECK(drag.version.major == 1);
    CHECK(drag.version.minor == 1);
    CHECK(drag.libraryVisibility == PlumeLibraryVisibility::Library);
    CHECK(BenchTextIs(drag.category, "Forces"));
    CHECK(BenchTextIs(drag.keywords, "Forces drag slow dampen reduce"));
    CHECK(drag.moduleUsageMask == 160);
    CHECK(BenchTextIs(drag.changeNote, "Rotational Drag is now enabled by default\r\n\r\n"
                                       "Rotational Drag amount is scaled to match the "
                                       "parameterization of Linear Drag"));
    REQUIRE(drag.providedDependencies.Size() == 1);
    CHECK(drag.providedDependencies[0] == bench.env.Intern("Drag"));
    REQUIRE(drag.moduleDependencies.Size() == 1);
    const PlumeModuleDependency& solve = drag.moduleDependencies[0];
    CHECK(solve.id == bench.env.Intern("SolveForcesAndVelocity"));
    CHECK(solve.type == PlumeModuleDependencyType::PostDependency);
    CHECK(solve.scriptConstraint == PlumeModuleDependencyConstraint::SameScript);
    CHECK(solve.requiredVersion.IsEmpty());
    CHECK(solve.evaluateUsageMask == PlumeModuleDependencyAllUsages);
    CHECK(BenchTextIs(solve.description,
                      "When used in particle update, add a \"Solve Forces and Velocity\" module "
                      "to the bottom of the stack. \r\n\r\nWhen used within particle spawn, add "
                      "an \"Apply Initial Forces\" module to the end of the stack. "));
}

} // namespace rocks::plume_cook_test
