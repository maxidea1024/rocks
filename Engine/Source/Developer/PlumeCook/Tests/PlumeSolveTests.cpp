#include "PlumeUpdateExpected.h"

#include <Base/InitializerList.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <Plume/PlumeLibraryVisibility.h>
#include <Plume/PlumeScriptVersion.h>
#include <TestSupport/Test.h>

#include <stdio.h>

// PU4f3d Solve Forces and Velocity golden이다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.20-UpdateForceModules.ko.md "PU4f3d Solve Forces and Velocity"): 엔진 원본
// Modules/Solvers/SolveForcesAndVelocity를 입자 갱신에 부르고 여러 프레임
// 돌려(BenchFramesWithProbes), 프레임마다 행(입자 생성이 쓴 위치·속도로 구별 — Solve는 입자를
// 죽이지 않는다)의 위치·속도·Presolve 셋·DistanceTraveled·회전 속성과 Solve 뒤 Transient 출력(probe
// 속성으로 옮김)을 판독 식 차례로 계산한 값과 bit로 비교한다. sin·cos와 Multiply Vector With
// Quaternion은 같은 시스템의 probe bit다 (PUD104·PUD120). Direction And Length Safe·length·fmod는
// VM 규칙(7.12절)으로 계산한다.
namespace rocks::plume_cook_test {

namespace {

namespace pct = plume_compiler_test;

// 프레임 수다(회전 probe 깊이 — 패스 상한은 프레임 수 + 2).
constexpr usize SolveFrames = 4;
constexpr StringView SolveCall = "SolveForcesAndVelocity";
// static 호출 핀이다.
constexpr StringView SolveClampPin = "Clamp Velocity";
constexpr StringView SolveLimitPin = "Limit Acceleration";
constexpr StringView SolveRotationalPin = "Rotational Solver Is Enabled";
constexpr StringView SolvePresolvePin = "Write to Presolve Properties";
// 모듈 입력(호출 이름 별칭)이다. Manually Enable Rotational Solver는 StaticSwitch가 아닌 static
// Input(모듈이 static MapGet으로 읽음)이라 호출 핀이 아니라 별칭 이름의 static 맵 쓰기로 정한다
// (6.12.7절 static 값 전파 — 쓴 값, 즉시 상수, 기본값 순).
constexpr StringView SolveManualName = "SolveForcesAndVelocity.Manually Enable Rotational Solver";
constexpr StringView SolveIntrinsicName = "SolveForcesAndVelocity.Write to Intrinsic Properties";
constexpr StringView SolveSpeedLimitName = "SolveForcesAndVelocity.Speed Limit";
constexpr StringView SolveAccelerationLimitName = "SolveForcesAndVelocity.Acceleration Limit";
constexpr StringView SolveVelocityInput = "SolveForcesAndVelocity.Velocity";
constexpr StringView SolvePositionInput = "SolveForcesAndVelocity.Position";
constexpr StringView SolveForceInput = "SolveForcesAndVelocity.Force";
constexpr StringView SolveMassInput = "SolveForcesAndVelocity.Mass";
// 입자 속성이다.
constexpr StringView SolvePositionName = "Particles.Position";
constexpr StringView SolveVelocityName = "Particles.Velocity";
constexpr StringView SolveMassName = "Particles.Mass";
constexpr StringView SolveRotationalVelocityName = "Particles.RotationalVelocity";
constexpr StringView SolveOrientationName = "Particles.MeshOrientation";
constexpr StringView SolveDistanceName = "Particles.DistanceTraveled";
constexpr StringView SolvePresolveVelocityName = "Particles.Presolve.Velocity";
constexpr StringView SolvePresolvePositionName = "Particles.Presolve.Position";
constexpr StringView SolvePresolveForceName = "Particles.Presolve.PhysicsForce";
// static 입자 속성이다(Solve 앞 static 맵 쓰기 — 6.12.7절).
constexpr StringView SolveRotationalEnabledName = "Particles.RotationalVelocityEnabled";
constexpr StringView SolveDragOffsetEnabledName = "Particles.DragLocalOffsetEnabled";
// Transient 값이다(갱신 사슬이 Solve 앞에서 쓴다).
constexpr StringView SolveForceName = "Transient.PhysicsForce";
constexpr StringView SolveDragName = "Transient.PhysicsDrag";
constexpr StringView SolveIgnoreMassName = "Transient.DragIgnoreMass";
constexpr StringView SolveAdvectionName = "Transient.AdvectionVelocity";
constexpr StringView SolveDeltaTimeName = "Transient.PhysicsDeltaTime";
constexpr StringView SolveRotationalForceName = "Transient.PhysicsRotationalForce";
constexpr StringView SolveRotationalDragName = "Transient.PhysicsRotationalDrag";
constexpr StringView SolveDragOffsetName = "Transient.DragLocalOffset";
constexpr StringView SolveAppliedName = "Transient.HasAppliedRotationalSolver";
// Solve 뒤 Transient 출력을 옮기는 probe 속성이다.
constexpr StringView SolveForceOut = "Particles.ForceOut";
constexpr StringView SolveDragOut = "Particles.DragOut";
constexpr StringView SolveRotationalForceOut = "Particles.RotationalForceOut";
constexpr StringView SolveRotationalDragOut = "Particles.RotationalDragOut";
constexpr StringView SolveAppliedOut = "Particles.AppliedOut";

Array<uint8> SolveVectorBytes(const VmVec3& value) noexcept {
    return pct::FloatBytes({value.v[0], value.v[1], value.v[2]});
}

Array<uint8> SolveBoolBytes(bool value) noexcept {
    return pct::IntBytes({value ? VmTrue : 0});
}

// 입자 생성 쓰기 → 갱신 사슬(static 속성·Transient·입력 쓰기 → Solve → Transient 출력을 probe로).
void SolveBuild(BenchFunctionEmitter& function, const SolveCase& test) noexcept {
    BenchWriteVectors(function, SolvePositionName, "position", test.positions);
    BenchWriteVectors(function, SolveVelocityName, "vec3", test.velocities);
    if (test.spawnMass) {
        BenchWriteRows(function, SolveMassName, "float", test.masses, 1);
    }

    if (test.spawnRotation) {
        BenchWriteVectors(function, SolveRotationalVelocityName, "vec3", test.rotationalVelocities);
        float flat[BenchRows * VmVector4] = {};
        for (usize row = 0; row < BenchRows; ++row) {
            platform::MemoryCopy(flat + row * VmVector4, test.orientations[row].v,
                                 sizeof(test.orientations[row].v));
        }

        BenchWriteRows(function, SolveOrientationName, "quat", flat, VmVector4);
    }

    BenchChain& update = function.update;
    if (test.rotationalAttribute) {
        update.WriteStatic(SolveRotationalEnabledName, "bool", SolveBoolBytes(true));
    }

    if (test.dragOffset) {
        update.WriteStatic(SolveDragOffsetEnabledName, "bool", SolveBoolBytes(true));
    }

    if (test.manualRotational) {
        update.WriteStatic(SolveManualName, "bool", SolveBoolBytes(true));
    }

    if (test.writeForce) {
        update.Write(SolveForceName, "vec3", SolveVectorBytes(test.force));
    }

    if (test.writeDrag) {
        update.Write(SolveDragName, "float", pct::FloatBytes({test.drag}));
        update.Write(SolveIgnoreMassName, "bool", SolveBoolBytes(test.ignoreMass));
        update.Write(SolveAdvectionName, "vec3", SolveVectorBytes(test.advection));
    }

    if (test.writeDeltaTime) {
        update.Write(SolveDeltaTimeName, "float", pct::FloatBytes({test.deltaTime}));
    }

    if (test.writeRotational) {
        update.Write(SolveRotationalForceName, "vec3", SolveVectorBytes(test.rotationalForce));
        update.Write(SolveRotationalDragName, "float", pct::FloatBytes({test.rotationalDrag}));
        update.Write(SolveDragOffsetName, "vec3", SolveVectorBytes(test.dragLocalOffset));
    }

    if (!test.intrinsic) {
        update.Write(SolveIntrinsicName, "bool", SolveBoolBytes(false));
    }

    if (test.speedLimit != SolveSpeedLimitDefault) {
        update.Write(SolveSpeedLimitName, "float", pct::FloatBytes({test.speedLimit}));
    }

    if (test.accelerationLimit != SolveAccelerationLimitDefault) {
        update.Write(SolveAccelerationLimitName, "float",
                     pct::FloatBytes({test.accelerationLimit}));
    }

    if (test.overrideInputs) {
        update.Write(SolveVelocityInput, "vec3", SolveVectorBytes(test.velocityOverride));
        update.Write(SolvePositionInput, "position", SolveVectorBytes(test.positionOverride));
        update.Write(SolveForceInput, "vec3", SolveVectorBytes(test.forceOverride));
        update.Write(SolveMassInput, "float", pct::FloatBytes({test.massOverride}));
    }

    const Guid call = function.Call(SolveCall, PlumeEngineScriptSolveForcesAndVelocityId,
                                    {{"Source", "parameterMap"},
                                     {SolveClampPin, "bool", true},
                                     {SolveLimitPin, "bool", true},
                                     {SolveRotationalPin, "bool", true},
                                     {SolvePresolvePin, "bool", true}},
                                    {{"Dest", "parameterMap"}});
    function.SetBool(call, SolveClampPin, test.clampVelocity);
    function.SetBool(call, SolveLimitPin, test.limitAcceleration);
    function.SetBool(call, SolveRotationalPin, true);
    function.SetBool(call, SolvePresolvePin, test.presolve);
    update.Then(call);
    update.Copy(SolveForceName, SolveForceOut, "vec3");
    update.Copy(SolveDragName, SolveDragOut, "float");
    update.Copy(SolveRotationalForceName, SolveRotationalForceOut, "vec3");
    update.Copy(SolveRotationalDragName, SolveRotationalDragOut, "float");
    update.Copy(SolveAppliedName, SolveAppliedOut, "bool");
}

// 행 row의 name 성분 count개가 expected와 bit까지 같은가.
bool SolveFloatsAt(pct::VmRun& run, StringView name, usize row, const float* expected,
                   usize count) noexcept {
    for (usize component = 0; component < count; ++component) {
        if (pct::FloatBits(run.OutFloat(name, static_cast<uint32>(component), row)) !=
            pct::FloatBits(expected[component])) {
            return false;
        }
    }

    return true;
}

bool SolveHas(const pct::VmRun& run, StringView name) noexcept {
    return static_cast<bool>(run.layout.FindVariable(name));
}

// 행 row가 particle과 bit까지 같은가(경우가 쓰지 않는 속성은 layout에 없어야 한다).
bool SolveRowIs(const SolveCase& test, pct::VmRun& run, usize row,
                const SolveParticle& particle) noexcept {
    bool same = SolveFloatsAt(run, SolvePositionName, row, particle.position.v, VmVector3) &&
                SolveFloatsAt(run, SolveVelocityName, row, particle.velocity.v, VmVector3) &&
                SolveFloatsAt(run, SolveDistanceName, row, &particle.distance, 1) &&
                SolveFloatsAt(run, SolveForceOut, row, particle.forceOut.v, VmVector3) &&
                SolveFloatsAt(run, SolveDragOut, row, &particle.dragOut, 1) &&
                SolveFloatsAt(run, SolveRotationalForceOut, row, particle.rotationalForceOut.v,
                              VmVector3) &&
                SolveFloatsAt(run, SolveRotationalDragOut, row, &particle.rotationalDragOut, 1) &&
                run.OutInt(SolveAppliedOut, 0, row) == (particle.applied ? VmTrue : 0);
    if (test.presolve) {
        same = same &&
               SolveFloatsAt(run, SolvePresolveVelocityName, row, particle.presolveVelocity.v,
                             VmVector3) &&
               SolveFloatsAt(run, SolvePresolvePositionName, row, particle.presolvePosition.v,
                             VmVector3) &&
               SolveFloatsAt(run, SolvePresolveForceName, row, particle.presolveForce.v, VmVector3);
    } else {
        same = same && !SolveHas(run, SolvePresolveVelocityName) &&
               !SolveHas(run, SolvePresolvePositionName) && !SolveHas(run, SolvePresolveForceName);
    }

    if (SolveRotational(test) || test.spawnRotation) {
        same = same &&
               SolveFloatsAt(run, SolveRotationalVelocityName, row, particle.rotationalVelocity.v,
                             VmVector3) &&
               SolveFloatsAt(run, SolveOrientationName, row, particle.orientation.v, VmVector4);
    } else {
        same = same && !SolveHas(run, SolveRotationalVelocityName) &&
               !SolveHas(run, SolveOrientationName);
    }

    return same;
}

// 행 row의 name 성분이 expected와 bit로 다르면 실행 값과 기대값을 stderr에 찍는다.
void SolvePrintField(pct::VmRun& run, StringView name, usize row, const float* expected,
                     usize count) noexcept {
    if (SolveFloatsAt(run, name, row, expected, count)) {
        return;
    }

    fprintf(stderr, "solve %.*s:", static_cast<int>(name.ByteCount()), name.Data());
    for (usize component = 0; component < count; ++component) {
        fprintf(stderr, " %.9g (expected %.9g)",
                run.OutFloat(name, static_cast<uint32>(component), row), expected[component]);
    }

    fprintf(stderr, "\n");
}

void SolvePrintRow(const SolveCase& test, pct::VmRun& run, usize frame, usize row,
                   const SolveParticle& particle) noexcept {
    fprintf(stderr,
            "solve case: attribute %d manual %d dragOffset %d intrinsic %d writeRotational %d "
            "writeDeltaTime %d spawnRotation %d spawnMass %d\n",
            test.rotationalAttribute, test.manualRotational, test.dragOffset, test.intrinsic,
            test.writeRotational, test.writeDeltaTime, test.spawnRotation, test.spawnMass);
    fprintf(stderr,
            "solve frame %u row %u: position %.9g %.9g %.9g (expected %.9g %.9g %.9g), velocity "
            "%.9g %.9g %.9g (%.9g %.9g %.9g), distance %.9g (%.9g)\n",
            static_cast<uint32>(frame), static_cast<uint32>(row),
            run.OutFloat(SolvePositionName, 0, row), run.OutFloat(SolvePositionName, 1, row),
            run.OutFloat(SolvePositionName, 2, row), particle.position.v[0], particle.position.v[1],
            particle.position.v[2], run.OutFloat(SolveVelocityName, 0, row),
            run.OutFloat(SolveVelocityName, 1, row), run.OutFloat(SolveVelocityName, 2, row),
            particle.velocity.v[0], particle.velocity.v[1], particle.velocity.v[2],
            run.OutFloat(SolveDistanceName, 0, row), particle.distance);
    SolvePrintField(run, SolveForceOut, row, particle.forceOut.v, VmVector3);
    SolvePrintField(run, SolveDragOut, row, &particle.dragOut, 1);
    SolvePrintField(run, SolveRotationalForceOut, row, particle.rotationalForceOut.v, VmVector3);
    SolvePrintField(run, SolveRotationalDragOut, row, &particle.rotationalDragOut, 1);
    if (SolveHas(run, SolveRotationalVelocityName)) {
        SolvePrintField(run, SolveRotationalVelocityName, row, particle.rotationalVelocity.v,
                        VmVector3);
        SolvePrintField(run, SolveOrientationName, row, particle.orientation.v, VmVector4);
    }

    fprintf(stderr, "solve applied %d (expected %d)\n", run.OutInt(SolveAppliedOut, 0, row),
            particle.applied ? VmTrue : 0);
}

void SolveCheck(const SolveCase& test) noexcept {
    SolveParticle expected[SolveFrames][BenchRows];
    const auto expect = [&](FunctionProbes& probes) noexcept {
        SolveParticle particles[BenchRows];
        SolveInit(test, particles);
        for (usize frame = 0; frame < SolveFrames; ++frame) {
            for (usize row = 0; row < BenchRows; ++row) {
                SolveStep(test, particles[row], probes);
                expected[frame][row] = particles[row];
            }
        }
    };

    usize visited = 0;
    bool rowsMatch = true;
    const auto visit = [&](usize frame, pct::VmRun& run, usize alive) noexcept {
        visited = frame + 1;
        rowsMatch = rowsMatch && alive == BenchRows;
        for (usize row = 0; row < BenchRows && row < alive; ++row) {
            const bool same = SolveRowIs(test, run, row, expected[frame][row]);
            if (!same && rowsMatch) {
                SolvePrintRow(test, run, frame, row, expected[frame][row]);
            }

            rowsMatch = rowsMatch && same;
        }
    };

    BenchFramesWithProbes(
        SolveFrames, [&](BenchFunctionEmitter& function) noexcept { SolveBuild(function, test); },
        expect, visit);
    CHECK(rowsMatch);
    CHECK(visited == SolveFrames);
}

} // namespace

TEST(PlumeCook_SolveLinear) {
    // 기본 static·입력: 힘 ÷ 질량, 끌림(질량 반영, 이류 속도), 여러 프레임 위치·속도·Presolve 셋·
    // DistanceTraveled·Transient 출력 0.
    const SolveCase base;
    SolveCheck(base);
    // 질량 무시 참.
    SolveCase ignore;
    ignore.ignoreMass = true;
    SolveCheck(ignore);
    // Drag 없는 단독: 끌림 Transient를 쓰지 않는다(핀 기본값 — 질량 무시 참, 끌림 0이라 항등).
    SolveCase alone;
    alone.writeDrag = false;
    SolveCheck(alone);
    // 힘도 쓰지 않으면 속도는 그대로 적분된다.
    SolveCase coast;
    coast.writeDrag = false;
    coast.writeForce = false;
    SolveCheck(coast);
    // dt override: Transient.PhysicsDeltaTime이 Engine.DeltaTime을 가린다.
    SolveCase deltaTime;
    deltaTime.writeDeltaTime = true;
    SolveCheck(deltaTime);
    // 미룬 속성 기본값: 생성이 질량을 쓰지 않으면 질량 1이다(PUD116).
    SolveCase massless;
    massless.spawnMass = false;
    SolveCheck(massless);
}

TEST(PlumeCook_SolveLimits) {
    // 속도 제한(한계 50): 행 0·2는 첫 프레임부터 위(자름), 행 1은 프레임 0–1에 아래(그대로)이고 그
    // 뒤 힘으로 넘어간다.
    SolveCase clamp;
    clamp.clampVelocity = true;
    clamp.speedLimit = 50.0f;
    SolveCheck(clamp);
    // 문턱 아래 속도는 방향이 0이라 0이 된다(힘·끌림 없음, 첫 행 속도 0).
    SolveCase still = clamp;
    still.writeForce = false;
    still.writeDrag = false;
    still.velocities[0] = VmVec3{};
    SolveCheck(still);
    // 가속 제한: 프레임당 속도 차를 한계로 자른다(dt를 곱하지 않는다).
    SolveCase limit;
    limit.limitAcceleration = true;
    limit.accelerationLimit = 5.0f;
    SolveCheck(limit);
    // 한계가 크면 그대로다(DLS 방향 × 길이 + 앞 속도의 반올림만).
    SolveCase loose = limit;
    loose.accelerationLimit = SolveAccelerationLimitDefault;
    SolveCheck(loose);
    // 둘 다: 속도 제한 뒤 가속 제한.
    SolveCase both = clamp;
    both.limitAcceleration = true;
    both.accelerationLimit = 20.0f;
    SolveCheck(both);
    // 가속 제한 + 입력 override: 앞 속도는 override 속도가 아니라
    // Particles.Previous.Velocity(프레임 시작 속성)다.
    SolveCase overridden = limit;
    overridden.overrideInputs = true;
    SolveCheck(overridden);
}

TEST(PlumeCook_SolvePresolveAndIntrinsic) {
    // Presolve 거짓: Particles.Presolve.* 속성이 없다.
    SolveCase presolve;
    presolve.presolve = false;
    SolveCheck(presolve);
    // 내장 쓰기 거짓: 위치·속도 속성은 그대로, Transient 출력은 앞 값 그대로, 거리는 늘지 않는다.
    SolveCase passive;
    passive.intrinsic = false;
    SolveCheck(passive);
    // 내장 쓰기 거짓 + 입력 override: Presolve는 override 값이다.
    SolveCase overridden = passive;
    overridden.overrideInputs = true;
    SolveCheck(overridden);
    // 내장 쓰기 참 + 입력 override: 매 프레임 override 위치·속도에서 적분한 값을 쓴다.
    SolveCase driven;
    driven.overrideInputs = true;
    SolveCheck(driven);
}

TEST(PlumeCook_SolveRotational) {
    // 회전 해석기 꺼짐(기본): 생성이 쓴 회전 속성은 그대로 넘어가고, Transient 회전 출력은 앞 값·
    // HasApplied는 거짓이다(회전 속성이 layout에 없는 것은 선형 경우들이 본다).
    SolveCase off;
    off.spawnRotation = true;
    off.writeRotational = true;
    SolveCheck(off);
    // static 속성으로 켬: 회전 힘·관성(= 생성 질량)·회전 끌림, 방향 누적.
    SolveCase attribute;
    attribute.rotationalAttribute = true;
    attribute.spawnRotation = true;
    attribute.writeRotational = true;
    SolveCheck(attribute);
    // 앞 모듈이 회전 Transient를 쓰지 않음: binding이 쓰지 않은 Transient.PhysicsRotationalForce를
    // 읽어 0, 회전 끌림은 핀 0이다(PU4f3e 사슬의 길).
    SolveCase unforced = attribute;
    unforced.writeRotational = false;
    SolveCheck(unforced);
    // dt override가 회전 해석기의 invDt·Apply Rotation Vector dt에도 닿는다.
    SolveCase deltaTime = attribute;
    deltaTime.dragOffset = true;
    deltaTime.writeDeltaTime = true;
    SolveCheck(deltaTime);
    // Manually Enable Rotational Solver로 켬.
    SolveCase manual = attribute;
    manual.rotationalAttribute = false;
    manual.manualRotational = true;
    SolveCheck(manual);
    // 끌림 오프셋: 회전 힘 += cross(오프셋 회전, 끌림 속도 × 0.01 × invDt) — 방향 되먹임.
    SolveCase offset = attribute;
    offset.dragOffset = true;
    SolveCheck(offset);
    // 내장 쓰기 거짓: 방향·회전 속도는 입력 값, Transient 회전 출력은 앞 값.
    SolveCase passive = offset;
    passive.intrinsic = false;
    SolveCheck(passive);
    // 미룬 속성 기본값: 생성이 회전·질량을 쓰지 않으면 회전 속도 0·방향 (0, 0, 0, 1)·관성 0
    // (→ max 1e−5).
    SolveCase defaults;
    defaults.rotationalAttribute = true;
    defaults.writeRotational = true;
    defaults.spawnMass = false;
    SolveCheck(defaults);
}

// 자산: 라이브러리 메타데이터, UE 버전 데이터의 제공 의존 둘(모듈 의존·changeNote 없음).
TEST(PlumeCook_SolveAsset) {
    ModuleBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.ImportAll());
    const PlumeScriptVersion& solve = bench.VersionOf(PlumeEngineScriptSolveForcesAndVelocityId);
    CHECK(solve.version.major == 1);
    CHECK(solve.version.minor == 0);
    CHECK(solve.libraryVisibility == PlumeLibraryVisibility::Library);
    CHECK(BenchTextIs(solve.category, "Forces"));
    CHECK(BenchTextIs(solve.keywords, "Force Solve"));
    CHECK(solve.moduleUsageMask == 160);
    CHECK(BenchTextIs(solve.changeNote, ""));
    REQUIRE(solve.providedDependencies.Size() == 2);
    CHECK(solve.providedDependencies[0] == bench.env.Intern("SolveForcesAndVelocity"));
    CHECK(solve.providedDependencies[1] == bench.env.Intern("SolveForcesAndVelocityUpdate"));
    CHECK(solve.moduleDependencies.IsEmpty());
}

} // namespace rocks::plume_cook_test
