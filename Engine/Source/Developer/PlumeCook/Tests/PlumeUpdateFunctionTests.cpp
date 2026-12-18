#include "PlumeFunctionBench.h"
#include "PlumeRotationExpected.h"

#include <Base/InitializerList.h>
#include <Platform/Memory.h>
#include <Plume/PlumeEngineScriptIds.h>
#include <TestSupport/Test.h>

// PU4f3b 갱신 해석기 함수 시험이다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.20-UpdateForceModules.ko.md "PU4f3b 시험"): Drag Velocity(질량 무시 둘·음수 끌림·보호
// 나눗셈·기본값), Centimeter Meter Conversion(일반 수치 float·vec2·vec3·vec4), Apply Rotation
// Vector(static Normalize Rotations 둘·문턱 아래·dt 0·단위가 아닌 기존 방향·기본값). 기대값은 VM
// 규칙(7.12절)으로 UE 그래프 차례대로 계산한 bit이고, Direction And Length Safe·sin·cos는 같은
// 시스템 probe의 bit다(PUD104).
namespace rocks::plume_cook_test {

namespace {

// 한 시스템에 넣는 호출 수 상한이다.
constexpr usize UpdateCallCapacity = 12;
constexpr usize UpdateVector2 = 2;

const BenchNumberedNames<UpdateCallCapacity> UpdateCallNames{"Update"};
const BenchNumberedNames<UpdateCallCapacity> UpdateOutNames{"Particles.Out"};
const BenchNumberedNames<UpdateCallCapacity> UpdateSecondNames{"Particles.Second"};

// count 성분이 bit로 같은가.
bool UpdateSameBits(const float* left, const float* right, usize count) noexcept {
    for (usize index = 0; index < count; ++index) {
        if (plume_compiler_test::FloatBits(left[index]) !=
            plume_compiler_test::FloatBits(right[index])) {
            return false;
        }
    }

    return true;
}

// ---- Drag Velocity ----

struct DragCase {
    VmVec3 velocity;
    VmVec3 advection;
    float inverseMass = 1.0f;
    float drag = 0.0f;
    float deltaTime = 0.0f;
    bool ignoreMass = false;
    // 거짓이면 저장 값 없이 핀 기본값으로 부른다(위 기본값과 같다).
    bool stored = true;
    // 거짓이면 그 핀만 저장하지 않는다(핀 기본값 1·거짓 — 시험 값도 그 값이어야 한다).
    bool storeInverseMass = true;
    bool storeIgnoreMass = true;
};

// (V − A) ÷ (max(IgnoreMass ? Drag : Drag × InverseMass, 0) × dt + 1) + A다. UE 노드는 Op_11
// Subtract, Op_2 Mul(Drag × InverseMass), Select_0, Op_33 Max, Op_31 Mul(× dt), Op_32 Add(+ 1),
// Op_10 Div, Op_16 Add다(연산이 순수해 계산 차례는 bit에 영향이 없다).
VmVec3 DragOf(const DragCase& test) noexcept {
    const float scaled = test.drag * test.inverseMass;
    const float chosen = test.ignoreMass ? test.drag : scaled;
    const float clamped = VmMax(chosen, 0.0f);
    const float product = clamped * test.deltaTime;
    const float denominator = product + 1.0f;
    VmVec3 out;
    for (usize axis = 0; axis < VmVector3; ++axis) {
        const float difference = test.velocity.v[axis] - test.advection.v[axis];
        out.v[axis] = VmDiv(difference, denominator) + test.advection.v[axis];
    }

    return out;
}

DragCase DragInputs(float drag, float deltaTime, bool ignoreMass) noexcept {
    DragCase test;
    test.velocity = VmVec3{{100.0f, -50.0f, 20.0f}};
    test.advection = VmVec3{{10.0f, 5.0f, -3.0f}};
    test.inverseMass = 0.5f;
    test.drag = drag;
    test.deltaTime = deltaTime;
    test.ignoreMass = ignoreMass;
    return test;
}

// ---- Apply Rotation Vector ----

struct RotationVectorCase {
    VmVec3 velocity;
    float deltaTime = 0.0f;
    VmQuat existing{{0.0f, 0.0f, 0.0f, 1.0f}};
    bool normalize = false;
    // 거짓이면 저장 값 없이 핀 기본값으로 부른다(위 기본값과 같다 — static 기본값 거짓).
    bool stored = true;
    // 거짓이면 static Normalize Rotations만 저장하지 않는다(기본값 거짓 — normalize도 거짓).
    bool storeStatic = true;
};

// R = Normalize ? 2π × (v × dt) : v × dt, (방향, 길이, 문턱 아래) = Direction And Length Safe(R, 0,
// 1e−5), 문턱 아래면 기존 방향, 아니면 Multiply Quaternion(Axis Angle To Quaternion((방향, 길이),
// 참), 기존 방향)이다.
VmQuat RotationVectorOf(const RotationVectorCase& test, FunctionProbes& probes) noexcept {
    VmVec3 rotation;
    for (usize axis = 0; axis < VmVector3; ++axis) {
        rotation.v[axis] = test.velocity.v[axis] * test.deltaTime;
    }

    if (test.normalize) {
        rotation = VmScale(VmTwoPi, rotation);
    }

    VmVec3 direction;
    float length = 0.0f;
    bool below = false;
    probes.SafeDirection(rotation, VmVec3{}, platform::BitCast<float>(RotThresholdBits), direction,
                         length, below);
    if (below) {
        return test.existing;
    }

    const RotQuat axisAngle{{direction.v[0], direction.v[1], direction.v[2], length}};
    RotTrig trig;
    RotAxisAngle(axisAngle, true, trig);
    for (usize index = 0; index < trig.count; ++index) {
        trig.sines[index] = probes.SineRadians(trig.angles[index]);
        trig.cosines[index] = probes.CosineRadians(trig.angles[index]);
    }

    trig.collecting = false;
    const RotQuat turn = RotAxisAngle(axisAngle, true, trig);
    RotQuat existing;
    for (usize component = 0; component < VmVector4; ++component) {
        existing.v[component] = test.existing.v[component];
    }

    const RotQuat product = RotMultiply(turn, existing);
    VmQuat out;
    for (usize component = 0; component < VmVector4; ++component) {
        out.v[component] = product.v[component];
    }

    return out;
}

RotationVectorCase RotationVectorInputs(const VmVec3& velocity, float deltaTime,
                                        const VmQuat& existing, bool normalize) noexcept {
    RotationVectorCase test;
    test.velocity = velocity;
    test.deltaTime = deltaTime;
    test.existing = existing;
    test.normalize = normalize;
    return test;
}

} // namespace

// 질량 무시 참·거짓 × 끌림 양수·음수(max 0 → 분모 1이라 속도 그대로), 분모 0(끌림 1·dt −1 —
// 보호 나눗셈이 0이라 이송 속도), InverseMass ≠ 1, 저장 값 없는 호출(결과 0), InverseMass만·
// IgnoreMass만 핀 기본값인 호출(1·거짓이 결과에 드러난다)이다.
TEST(PlumeCook_UpdateDragVelocity) {
    constexpr usize cases = 9;
    DragCase tests[cases] = {DragInputs(2.0f, 0.016f, false), DragInputs(2.0f, 0.016f, true),
                             DragInputs(-3.0f, 0.5f, true),   DragInputs(1.0f, -1.0f, true),
                             DragInputs(0.7f, 0.1f, false),   DragCase{},
                             DragInputs(-3.0f, 0.5f, false),  DragInputs(2.0f, 0.016f, false),
                             DragInputs(2.0f, 0.016f, false)};
    tests[4].inverseMass = 4.0f;
    tests[4].velocity = VmVec3{{1.0f, 2.0f, 3.0f}};
    tests[4].advection = VmVec3{};
    tests[5].stored = false;
    tests[7].inverseMass = 1.0f;
    tests[7].storeInverseMass = false;
    tests[8].storeIgnoreMass = false;
    VmVec3 expected[cases];
    for (usize index = 0; index < cases; ++index) {
        expected[index] = DragOf(tests[index]);
    }

    // 뜻 고정: 음수 끌림은 질량 무시와 상관없이 속도 그대로, 분모 0은 이송 속도, 기본값은 0이다.
    // InverseMass 기본값 1은 0.5 경우와 다르고, IgnoreMass 기본값(거짓)은 거짓 경우와 같다(참
    // 경우와는 다르다).
    CHECK(UpdateSameBits(expected[2].v, tests[2].velocity.v, VmVector3));
    CHECK(UpdateSameBits(expected[6].v, tests[6].velocity.v, VmVector3));
    CHECK(UpdateSameBits(expected[3].v, tests[3].advection.v, VmVector3));
    CHECK(UpdateSameBits(expected[5].v, VmVec3{}.v, VmVector3));
    CHECK(!UpdateSameBits(expected[7].v, expected[0].v, VmVector3));
    CHECK(UpdateSameBits(expected[8].v, expected[0].v, VmVector3));
    CHECK(!UpdateSameBits(expected[8].v, expected[1].v, VmVector3));
    BenchWithProbes(
        false,
        [&](BenchFunctionEmitter& function) {
            for (usize index = 0; index < cases; ++index) {
                const DragCase& test = tests[index];
                const Guid call =
                    function.Call(UpdateCallNames[index], PlumeEngineScriptDragVelocityId,
                                  {{"Velocity", "vec3"},
                                   {"AdvectionVelocity", "vec3"},
                                   {"InverseMass", "float"},
                                   {"Drag", "float"},
                                   {"DeltaTime", "float"},
                                   {"IgnoreMass", "bool"}},
                                  {{"Output", "vec3"}});
                if (test.stored) {
                    function.SetFloats(call, "Velocity", test.velocity.v, VmVector3);
                    function.SetFloats(call, "AdvectionVelocity", test.advection.v, VmVector3);
                    function.SetFloat(call, "Drag", test.drag);
                    function.SetFloat(call, "DeltaTime", test.deltaTime);
                    if (test.storeInverseMass) {
                        function.SetFloat(call, "InverseMass", test.inverseMass);
                    }

                    if (test.storeIgnoreMass) {
                        function.SetBool(call, "IgnoreMass", test.ignoreMass);
                    }
                }

                function.spawn.Store(call, "Output", UpdateOutNames[index], "vec3");
            }
        },
        [&](FunctionProbes&) {},
        [&](BenchExecution& run) {
            for (usize index = 0; index < cases; ++index) {
                CHECK(BenchFloatsAre(run, UpdateOutNames[index], expected[index].v, VmVector3));
            }
        });
}

// 일반 수치 float·vec2·vec3·vec4: float 계열이라 출력 둘(× 0.01, × 100)이 입력 타입이다(Largest).
TEST(PlumeCook_UpdateCentimeterMeterConversion) {
    constexpr usize cases = 4;
    constexpr StringView types[cases] = {"float", "vec2", "vec3", "vec4"};
    constexpr usize widths[cases] = {1, UpdateVector2, VmVector3, VmVector4};
    constexpr float inputs[cases][VmVector4] = {
        {250.0f}, {3.0f, -40.0f}, {100.0f, 0.5f, -7.0f}, {1.0f, 2.0f, 3.0f, 4.0f}};
    float meters[cases][VmVector4] = {};
    float centimeters[cases][VmVector4] = {};
    for (usize index = 0; index < cases; ++index) {
        for (usize component = 0; component < widths[index]; ++component) {
            meters[index][component] = inputs[index][component] * 0.01f;
            centimeters[index][component] = inputs[index][component] * 100.0f;
        }
    }

    BenchWithProbes(
        false,
        [&](BenchFunctionEmitter& function) {
            for (usize index = 0; index < cases; ++index) {
                const Guid call = function.Call(UpdateCallNames[index],
                                                PlumeEngineScriptCentimeterMeterConversionId,
                                                {{"Input", types[index]}},
                                                {{"Centimeters to Meters", types[index]},
                                                 {"Meters to Centimeters", types[index]}});
                function.SetFloats(call, "Input", inputs[index], widths[index]);
                function.spawn.Store(call, "Centimeters to Meters", UpdateOutNames[index],
                                     types[index]);
                function.spawn.Store(call, "Meters to Centimeters", UpdateSecondNames[index],
                                     types[index]);
            }
        },
        [&](FunctionProbes&) {},
        [&](BenchExecution& run) {
            for (usize index = 0; index < cases; ++index) {
                CHECK(BenchFloatsAre(run, UpdateOutNames[index], meters[index], widths[index]));
                CHECK(BenchFloatsAre(run, UpdateSecondNames[index], centimeters[index],
                                     widths[index]));
            }
        });
}

// static Normalize Rotations 거짓·참(한 시스템 — static 조합), 문턱 아래(1e−6 길이 → 기존 방향),
// dt 0(기존 방향), 단위가 아닌 기존 방향, 저장 값 없는 호출(기본 방향 항등), static만 기본값인
// 호출(거짓 갈래), 길이 5e−6 두 경우(1e−5/2π와 1e−5 사이 — 거짓이면 문턱 아래, 참이면 2π 배가
// 문턱을 넘지만 제곱 길이 9.9e−10이 VM rsq 보호 문턱 1e−8 아래라 길이 0 → 항등 회전)이다.
TEST(PlumeCook_UpdateApplyRotationVector) {
    constexpr usize cases = 9;
    const VmVec3 spin{{0.3f, -0.2f, 0.5f}};
    const VmVec3 small{{5.0e-6f, 0.0f, 0.0f}};
    const VmQuat tilted{{0.1f, 0.2f, 0.3f, 0.9f}};
    RotationVectorCase tests[cases] = {
        RotationVectorInputs(spin, 0.5f, tilted, false),
        RotationVectorInputs(spin, 0.5f, tilted, true),
        RotationVectorInputs(VmVec3{{1.0e-6f, 0.0f, 0.0f}}, 1.0f, tilted, false),
        RotationVectorInputs(VmVec3{{1.0f, 2.0f, 3.0f}}, 0.0f, tilted, true),
        RotationVectorInputs(VmVec3{{0.0f, 0.0f, 4.0f}}, 0.25f, VmQuat{{2.0f, 0.0f, 0.0f, 1.0f}},
                             false),
        RotationVectorCase{},
        RotationVectorInputs(spin, 0.5f, tilted, false),
        RotationVectorInputs(small, 1.0f, tilted, false),
        RotationVectorInputs(small, 1.0f, tilted, true)};
    tests[5].stored = false;
    tests[6].storeStatic = false;
    VmQuat expected[cases];
    BenchWithProbes(
        false,
        [&](BenchFunctionEmitter& function) {
            for (usize index = 0; index < cases; ++index) {
                const RotationVectorCase& test = tests[index];
                const Guid call =
                    function.Call(UpdateCallNames[index], PlumeEngineScriptApplyRotationVectorId,
                                  {{"Rotational Velocity Vector", "vec3"},
                                   {"DeltaTime", "float"},
                                   {"Existing Orientation Quat", "quat"},
                                   {"Normalize Rotations", "bool", true}},
                                  {{"New Orientation Quat", "quat"}});
                if (test.stored) {
                    function.SetFloats(call, "Rotational Velocity Vector", test.velocity.v,
                                       VmVector3);
                    function.SetFloat(call, "DeltaTime", test.deltaTime);
                    function.SetFloats(call, "Existing Orientation Quat", test.existing.v,
                                       VmVector4);
                    if (test.storeStatic) {
                        function.SetBool(call, "Normalize Rotations", test.normalize);
                    }
                }

                function.spawn.Store(call, "New Orientation Quat", UpdateOutNames[index], "quat");
            }
        },
        [&](FunctionProbes& probes) {
            for (usize index = 0; index < cases; ++index) {
                expected[index] = RotationVectorOf(tests[index], probes);
            }
        },
        [&](BenchExecution& run) {
            for (usize index = 0; index < cases; ++index) {
                CHECK(BenchFloatsAre(run, UpdateOutNames[index], expected[index].v, VmVector4));
            }
        });

    // 뜻 고정: 문턱 아래·dt 0·기본값은 기존 방향 bit 그대로이고, 정규화 회전은 다른 방향이다.
    // static 기본값은 거짓 갈래와 같다. 길이 5e−6은 두 갈래 모두 기존 방향이다: 거짓은 문턱 아래,
    // 참은 문턱 위지만 VM rsq 보호(제곱 길이 < 1e−8 → 0)로 길이 0이라 항등 회전이다(UE VectorVM과
    // 같다). 그래서 2π 곱 위치는 결과로 드러나는 구간이 없고, 다른 경우의 bit golden이 고정한다.
    CHECK(UpdateSameBits(expected[2].v, tilted.v, VmVector4));
    CHECK(UpdateSameBits(expected[3].v, tilted.v, VmVector4));
    CHECK(UpdateSameBits(expected[5].v, tests[5].existing.v, VmVector4));
    CHECK(!UpdateSameBits(expected[0].v, expected[1].v, VmVector4));
    CHECK(UpdateSameBits(expected[6].v, expected[0].v, VmVector4));
    CHECK(UpdateSameBits(expected[7].v, tilted.v, VmVector4));
    CHECK(UpdateSameBits(expected[8].v, tilted.v, VmVector4));
}

} // namespace rocks::plume_cook_test
