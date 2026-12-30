#include "PlumeShapeExpected.h"

#include <Base/InitializerList.h>
#include <Plume/PlumeEngineTypes.h>
#include <TestSupport/Test.h>

// PU4f2e Shape Location 라이브러리 함수 시험이다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.18-ShapeLocation.ko.md "PU4f2e 함수 아홉" 시험 — Random Point In Box는
// PlumeBoxFunctionTests.cpp): Isolate Longest Vector Component(최대 성분 동점·작은 성분 동점·
// 음수), Normalized Execution Index(Engine.ExecutionCount 0·1·2·5 × Includes One — 시험 틀이
// uniform으로 준다), Remap Range(Clamp Results 둘·범위 밖·Input Max = Input Min·vec3·int),
// Spherical To Cartesian Coordinates(라디안 × 극좌표 꼴 넷, 주기 넘김), Polar To Cartesian
// Coordinates(주기 입력), Rotate Vector 2D, Parametric Torus·Torus Knot(미분 0 포함). 기대값은 VM
// 규칙(7.12절)으로 UE 그래프 차례대로 계산한 bit이고, sin·cos는 같은 시스템 probe의 bit다(PUD104).
// 이 시험들이 그래프 작성 꼴(코드 노드 성분 대입·캐스트·int 리터럴·단항 음수, 성분 Convert, 출력
// 둘인 If·Select· static switch, 일반 수치 static switch, int × float Mul)도 확인한다.
namespace rocks::plume_cook_test {

namespace {

namespace pct = plume_compiler_test;

// 한 시스템에 넣는 호출 수 상한이다.
constexpr usize ShapeCallCapacity = 16;
constexpr usize ShapeVector2 = 2;

const BenchNumberedNames<ShapeCallCapacity> ShapeCallNames{"Shape"};
const BenchNumberedNames<ShapeCallCapacity> ShapeOutNames{"Particles.Out"};
const BenchNumberedNames<ShapeCallCapacity> ShapeSecondNames{"Particles.Second"};
const BenchNumberedNames<ShapeCallCapacity> ShapeThirdNames{"Particles.Third"};
const BenchNumberedNames<ShapeCallCapacity> ShapeFourthNames{"Particles.Fourth"};
const BenchNumberedNames<ShapeCallCapacity> ShapeFifthNames{"Particles.Fifth"};
const BenchNumberedNames<ShapeCallCapacity> ShapeSixthNames{"Particles.Sixth"};

// ---- Isolate Longest Vector Component ----

// 조용한 NaN이다(정의역 밖 입력 — UE CmpGT는 NaN이면 모두 거짓이라 벡터 그대로다).
constexpr float IsolateQuietNaN = platform::BitCast<float>(0x7FC00000u);

constexpr usize IsolateCases = 11;
constexpr VmVec3 IsolateVectors[IsolateCases] = {
    {{3.0f, -1.0f, 2.0f}},           // x 최대
    {{-1.0f, -5.0f, 2.0f}},          // 음수 y 최대
    {{0.5f, 1.0f, -7.0f}},           // 음수 z 최대
    {{2.0f, -2.0f, 1.0f}},           // x·y 동점(그대로)
    {{1.0f, -3.0f, 3.0f}},           // y·z 동점(그대로)
    {{-4.0f, 1.0f, -4.0f}},          // x·z 동점(그대로)
    {{3.0f, 3.0f, -3.0f}},           // 셋 동점(그대로)
    {{5.0f, 1.0f, -1.0f}},           // 작은 성분 동점(x만)
    {{0.0f, 0.0f, 0.0f}},            // 0
    {{-0.25f, 0.0f, 0.0f}},          // 음수 하나(나머지 0 — 0 × 음수 bit)
    {{IsolateQuietNaN, 4.0f, 1.0f}}, // NaN 성분(y도 NaN보다 크지 않음 — 그대로)
};

TEST(PlumeCook_ShapeIsolateLongest) {
    VmVec3 expected[IsolateCases];
    BenchWithProbes(
        false,
        [&](BenchFunctionEmitter& function) {
            for (usize index = 0; index < IsolateCases; ++index) {
                const Guid call = function.Call(ShapeCallNames[index],
                                                PlumeEngineScriptIsolateLongestVectorComponentId,
                                                {{"Vector", "vec3"}}, {{"Result", "vec3"}});
                function.SetFloats(call, "Vector", IsolateVectors[index].v, VmVector3);
                function.spawn.Store(call, "Result", ShapeOutNames[index], "vec3");
            }
        },
        [&](FunctionProbes&) {
            for (usize index = 0; index < IsolateCases; ++index) {
                expected[index] = ShapeIsolateOf(IsolateVectors[index]);
            }
        },
        [&](BenchExecution& run) {
            for (usize index = 0; index < IsolateCases; ++index) {
                CHECK(BenchFloatsAre(run, ShapeOutNames[index], expected[index].v, VmVector3));
            }
        });
}

// 동점이 아니면 결과는 한 축 성분만 있고 크기는 원래 성분 그대로다(뜻 고정).
TEST(PlumeCook_ShapeIsolateMeaning) {
    const VmVec3 result = ShapeIsolateOf(IsolateVectors[1]);
    CHECK(result.v[0] == 0.0f);
    CHECK(result.v[1] == -5.0f);
    CHECK(result.v[2] == 0.0f);
    const VmVec3 tie = ShapeIsolateOf(IsolateVectors[3]);
    CHECK(tie.v[0] == 2.0f);
    CHECK(tie.v[1] == -2.0f);
    CHECK(tie.v[2] == 1.0f);
}

// ---- Normalized Execution Index ----

template <int32 Count>
uint32 ShapeExecutionCountValues(PlumeUniformSourceKind kind, StringView name,
                                 uint32 component) noexcept {
    if (kind == PlumeUniformSourceKind::Engine && name == "Engine.ExecutionCount" &&
        component == 0) {
        return static_cast<uint32>(Count);
    }

    return BenchValues(kind, name, component);
}

// 두 호출(Includes One 참·거짓)의 행마다 값을 본다(ExecIndex = 행 번호).
template <int32 Count>
void ShapeNormalizedIndexCheck() noexcept {
    BenchProbeSetup setup;
    setup.values = ShapeExecutionCountValues<Count>;
    constexpr bool includes[] = {true, false};
    BenchWithProbes(
        setup,
        [&](BenchFunctionEmitter& function) {
            for (usize index = 0; index < 2; ++index) {
                const Guid call = function.Call(ShapeCallNames[index],
                                                PlumeEngineScriptNormalizedExecutionIndexId,
                                                {{"Normalized Range Includes One", "bool"}},
                                                {{"Normalized Exec Index", "float"}});
                function.SetBool(call, "Normalized Range Includes One", includes[index]);
                function.spawn.Store(call, "Normalized Exec Index", ShapeOutNames[index], "float");
            }
        },
        [](FunctionProbes&) {},
        [&](BenchExecution& run) {
            for (usize index = 0; index < 2; ++index) {
                for (usize row = 0; row < BenchRows; ++row) {
                    const float expected =
                        ShapeNormalizedIndexOf(Count, includes[index], static_cast<int32>(row));
                    CHECK(BenchFloatsAt(run, ShapeOutNames[index], row, &expected, 1));
                }
            }
        });
}

TEST(PlumeCook_ShapeNormalizedExecutionIndex) {
    ShapeNormalizedIndexCheck<0>();
    ShapeNormalizedIndexCheck<1>();
    ShapeNormalizedIndexCheck<2>();
    ShapeNormalizedIndexCheck<5>();
}

// 기본값(Includes One 참)과 뜻: 실행 수 5면 0, 0.25, 0.5(마지막 행 4가 1).
TEST(PlumeCook_ShapeNormalizedExecutionIndexMeaning) {
    CHECK(ShapeNormalizedIndexOf(5, true, 2) == 0.5f);
    CHECK(ShapeNormalizedIndexOf(5, false, 2) == 0.4f);
    CHECK(ShapeNormalizedIndexOf(1, true, 0) == 0.0f);
    CHECK(ShapeNormalizedIndexOf(0, true, 2) == 2.0f);
}

// ---- Remap Range ----

struct RemapCase {
    float value;
    float inputMin;
    float inputMax;
    float outputMin;
    float outputMax;
};

constexpr usize RemapCases = 5;
constexpr RemapCase RemapFloatCases[RemapCases] = {
    {5.0f, 0.0f, 10.0f, 100.0f, 200.0f}, // 범위 안
    {15.0f, 0.0f, 10.0f, 0.0f, 1.0f},    // 위
    {-5.0f, 0.0f, 10.0f, -1.0f, 1.0f},   // 아래
    {3.0f, 2.0f, 2.0f, 0.0f, 10.0f},     // Input Max = Input Min(보호 값 0)
    {0.3f, 1.0f, -1.0f, 7.0f, -7.0f},    // 뒤집힌 범위
};

struct RemapIntCase {
    int32 value;
    int32 inputMin;
    int32 inputMax;
    int32 outputMin;
    int32 outputMax;
};

constexpr usize RemapIntCases = 5;
constexpr RemapIntCase RemapIntInputs[RemapIntCases] = {
    {7, 2, 12, 0, 100},  // 정수 나눗셈 5 ÷ 10 = 0
    {12, 2, 12, 10, 20}, // 1
    {15, 2, 12, 10, 20}, // 13 ÷ 10 = 1
    {-8, 2, 12, 10, 20}, // −1 → Clamp 0
    {4, 3, 3, 1, 9},     // 0으로 나눔(0)
};

constexpr StringView RemapInputPins[] = {"Value", "Input Min", "Input Max", "Output Min",
                                         "Output Max"};

// int 입력의 출력 타입은 Clamp Results에 따른다(참이면 Clamp float 핀의 Largest로 float, 거짓이면
// 일반 수치가 모두 int라 int — UE와 같다).
Guid RemapCall(BenchFunctionEmitter& function, usize index, StringView type, bool clamp) noexcept {
    const StringView output = type == "int" && clamp ? StringView("float") : type;
    const Guid call = function.Call(ShapeCallNames[index], PlumeEngineScriptRemapRangeId,
                                    {{"Value", type},
                                     {"Input Min", type},
                                     {"Input Max", type},
                                     {"Output Min", type},
                                     {"Output Max", type},
                                     {"Clamp Results", "bool", true}},
                                    {{"NewOutput", output}});
    function.SetBool(call, "Clamp Results", clamp);
    return call;
}

// float 다섯 × Clamp Results 둘, vec3 한 경우(성분마다 다른 경우 셋), 같은 시스템이다.
TEST(PlumeCook_ShapeRemapRangeFloat) {
    float expected[RemapCases * 2] = {};
    VmVec3 expectedVector[2];
    BenchWithProbes(
        false,
        [&](BenchFunctionEmitter& function) {
            for (usize index = 0; index < RemapCases * 2; ++index) {
                const RemapCase& test = RemapFloatCases[index / 2];
                const Guid call = RemapCall(function, index, "float", index % 2 == 0);
                const float values[] = {test.value, test.inputMin, test.inputMax, test.outputMin,
                                        test.outputMax};
                for (usize pin = 0; pin < 5; ++pin) {
                    function.SetFloat(call, RemapInputPins[pin], values[pin]);
                }

                function.spawn.Store(call, "NewOutput", ShapeOutNames[index], "float");
            }

            for (usize clamp = 0; clamp < 2; ++clamp) {
                const usize index = RemapCases * 2 + clamp;
                const Guid call = RemapCall(function, index, "vec3", clamp == 0);
                for (usize pin = 0; pin < 5; ++pin) {
                    float values[VmVector3] = {};
                    for (usize axis = 0; axis < VmVector3; ++axis) {
                        const RemapCase& test = RemapFloatCases[axis];
                        const float row[] = {test.value, test.inputMin, test.inputMax,
                                             test.outputMin, test.outputMax};
                        values[axis] = row[pin];
                    }

                    function.SetFloats(call, RemapInputPins[pin], values, VmVector3);
                }

                function.spawn.Store(call, "NewOutput", ShapeOutNames[index], "vec3");
            }
        },
        [&](FunctionProbes&) {
            for (usize index = 0; index < RemapCases * 2; ++index) {
                const RemapCase& test = RemapFloatCases[index / 2];
                expected[index] = ShapeRemapOf(test.value, test.inputMin, test.inputMax,
                                               test.outputMin, test.outputMax, index % 2 == 0);
            }

            for (usize clamp = 0; clamp < 2; ++clamp) {
                for (usize axis = 0; axis < VmVector3; ++axis) {
                    const RemapCase& test = RemapFloatCases[axis];
                    expectedVector[clamp].v[axis] =
                        ShapeRemapOf(test.value, test.inputMin, test.inputMax, test.outputMin,
                                     test.outputMax, clamp == 0);
                }
            }
        },
        [&](BenchExecution& run) {
            for (usize index = 0; index < RemapCases * 2; ++index) {
                CHECK(BenchFloatsAre(run, ShapeOutNames[index], &expected[index], 1));
            }

            for (usize clamp = 0; clamp < 2; ++clamp) {
                CHECK(BenchFloatsAre(run, ShapeOutNames[RemapCases * 2 + clamp],
                                     expectedVector[clamp].v, VmVector3));
            }
        });
}

// int 일반 수치(Clamp Results 참): 정수 나눗셈 뒤 Clamp float 핀의 Largest로 float 결과다.
TEST(PlumeCook_ShapeRemapRangeInt) {
    float expected[RemapIntCases] = {};
    BenchWithProbes(
        false,
        [&](BenchFunctionEmitter& function) {
            for (usize index = 0; index < RemapIntCases; ++index) {
                const RemapIntCase& test = RemapIntInputs[index];
                const Guid call = RemapCall(function, index, "int", true);
                const int32 values[] = {test.value, test.inputMin, test.inputMax, test.outputMin,
                                        test.outputMax};
                for (usize pin = 0; pin < 5; ++pin) {
                    function.SetInt(call, RemapInputPins[pin], values[pin]);
                }

                function.spawn.Store(call, "NewOutput", ShapeOutNames[index], "float");
            }
        },
        [&](FunctionProbes&) {
            for (usize index = 0; index < RemapIntCases; ++index) {
                const RemapIntCase& test = RemapIntInputs[index];
                expected[index] = ShapeRemapIntOf(test.value, test.inputMin, test.inputMax,
                                                  test.outputMin, test.outputMax);
            }
        },
        [&](BenchExecution& run) {
            for (usize index = 0; index < RemapIntCases; ++index) {
                CHECK(BenchFloatsAre(run, ShapeOutNames[index], &expected[index], 1));
            }
        });
}

// int 일반 수치(Clamp Results 거짓): Lerp(int, int, int)는 int 꼴이 없어 실수로 계산하고 int 출력은
// f2i다(HLSL 대입 변환 — UE와 같다). t는 정수 나눗셈 그대로라 범위 밖 t도 본다.
TEST(PlumeCook_ShapeRemapRangeIntUnclamped) {
    int32 expected[RemapIntCases] = {};
    BenchWithProbes(
        false,
        [&](BenchFunctionEmitter& function) {
            for (usize index = 0; index < RemapIntCases; ++index) {
                const RemapIntCase& test = RemapIntInputs[index];
                const Guid call = RemapCall(function, index, "int", false);
                const int32 values[] = {test.value, test.inputMin, test.inputMax, test.outputMin,
                                        test.outputMax};
                for (usize pin = 0; pin < 5; ++pin) {
                    function.SetInt(call, RemapInputPins[pin], values[pin]);
                }

                function.spawn.Store(call, "NewOutput", ShapeOutNames[index], "int");
            }
        },
        [&](FunctionProbes&) {
            for (usize index = 0; index < RemapIntCases; ++index) {
                const RemapIntCase& test = RemapIntInputs[index];
                expected[index] = ShapeRemapIntUnclampedOf(test.value, test.inputMin, test.inputMax,
                                                           test.outputMin, test.outputMax);
            }
        },
        [&](BenchExecution& run) {
            for (usize index = 0; index < RemapIntCases; ++index) {
                for (usize row = 0; row < BenchRows; ++row) {
                    CHECK(run.particleSpawn.OutInt(ShapeOutNames[index], 0, row) ==
                          expected[index]);
                }
            }
        });
}

TEST(PlumeCook_ShapeRemapRangeMeaning) {
    CHECK(ShapeRemapOf(5.0f, 0.0f, 10.0f, 100.0f, 200.0f, true) == 150.0f);
    CHECK(ShapeRemapOf(15.0f, 0.0f, 10.0f, 0.0f, 1.0f, true) == 1.0f);
    CHECK(ShapeRemapOf(15.0f, 0.0f, 10.0f, 0.0f, 1.0f, false) == 1.5f);
    CHECK(ShapeRemapIntOf(15, 2, 12, 10, 20) == 20.0f);
}

// ---- Spherical To Cartesian Coordinates ----

// 각 셋(주기 넘김 1.25·−0.25 포함) × 라디안 둘 × 극좌표 꼴 둘이다.
constexpr usize SphericalAngles = 3;
constexpr float SphericalAzimuths[SphericalAngles] = {0.125f, 1.25f, -0.25f};
constexpr float SphericalPolars[SphericalAngles] = {0.3f, -0.25f, 1.25f};

TEST(PlumeCook_ShapeSpherical) {
    constexpr usize cases = SphericalAngles * 4;
    ShapeSphericalCase tests[cases];
    for (usize index = 0; index < cases; ++index) {
        tests[index].azimuth = SphericalAzimuths[index / 4];
        tests[index].polar = SphericalPolars[index / 4];
        tests[index].radians = (index & 1) != 0;
        tests[index].polarForm = (index & 2) != 0;
    }

    VmVec3 expected[cases];
    BenchWithProbes(
        false,
        [&](BenchFunctionEmitter& function) {
            for (usize index = 0; index < cases; ++index) {
                const Guid call = function.Call(
                    ShapeCallNames[index], PlumeEngineScriptSphericalToCartesianCoordinatesId,
                    {{"Azimuthal Angle", "float"},
                     {"Polar Angle", "float"},
                     {"Use Radians As Input", "bool", true},
                     {"Use Polar Coodinate Form", "bool", true}},
                    {{"Vector", "vec3"}, {"X", "float"}, {"Y", "float"}, {"Z", "float"}});
                function.SetFloat(call, "Azimuthal Angle", tests[index].azimuth);
                function.SetFloat(call, "Polar Angle", tests[index].polar);
                function.SetBool(call, "Use Radians As Input", tests[index].radians);
                function.SetBool(call, "Use Polar Coodinate Form", tests[index].polarForm);
                function.spawn.Store(call, "Vector", ShapeOutNames[index], "vec3");
                function.spawn.Store(call, "X", ShapeSecondNames[index], "float");
                function.spawn.Store(call, "Y", ShapeThirdNames[index], "float");
                function.spawn.Store(call, "Z", ShapeFourthNames[index], "float");
            }
        },
        [&](FunctionProbes& probes) {
            for (usize index = 0; index < cases; ++index) {
                expected[index] = ShapeSphericalOf(tests[index], probes);
            }
        },
        [&](BenchExecution& run) {
            for (usize index = 0; index < cases; ++index) {
                CHECK(BenchFloatsAre(run, ShapeOutNames[index], expected[index].v, VmVector3));
                CHECK(BenchFloatsAre(run, ShapeSecondNames[index], &expected[index].v[0], 1));
                CHECK(BenchFloatsAre(run, ShapeThirdNames[index], &expected[index].v[1], 1));
                CHECK(BenchFloatsAre(run, ShapeFourthNames[index], &expected[index].v[2], 1));
            }
        });
}

// ---- Polar To Cartesian Coordinates ----

struct PolarCase {
    float theta;
    float radius;
    float period;
};

constexpr usize PolarCases = 4;
constexpr PolarCase PolarInputs[PolarCases] = {
    {0.0f, 1.0f, 1.0f},    // UE 기본값
    {0.2f, 3.0f, 1.0f},    // 정규화 각
    {1.25f, 2.0f, 1.0f},   // 주기 넘김
    {90.0f, 0.5f, 360.0f}, // 도 주기
};

TEST(PlumeCook_ShapePolar) {
    ShapePolarExpected expected[PolarCases];
    BenchWithProbes(
        false,
        [&](BenchFunctionEmitter& function) {
            for (usize index = 0; index < PolarCases; ++index) {
                const Guid call = function.Call(
                    ShapeCallNames[index], PlumeEngineScriptPolarToCartesianCoordinatesId,
                    {{"Theta", "float"}, {"Radius", "float"}, {"Period", "float"}},
                    {{"XY", "vec2"},
                     {"X", "float"},
                     {"Y", "float"},
                     {"dXdY", "vec2"},
                     {"dX", "float"},
                     {"dY", "float"}});
                function.SetFloat(call, "Theta", PolarInputs[index].theta);
                function.SetFloat(call, "Radius", PolarInputs[index].radius);
                function.SetFloat(call, "Period", PolarInputs[index].period);
                function.spawn.Store(call, "XY", ShapeOutNames[index], "vec2");
                function.spawn.Store(call, "X", ShapeSecondNames[index], "float");
                function.spawn.Store(call, "Y", ShapeThirdNames[index], "float");
                function.spawn.Store(call, "dXdY", ShapeFourthNames[index], "vec2");
                function.spawn.Store(call, "dX", ShapeFifthNames[index], "float");
                function.spawn.Store(call, "dY", ShapeSixthNames[index], "float");
            }
        },
        [&](FunctionProbes& probes) {
            for (usize index = 0; index < PolarCases; ++index) {
                expected[index] = ShapePolarOf(PolarInputs[index].theta, PolarInputs[index].radius,
                                               PolarInputs[index].period, probes);
            }
        },
        [&](BenchExecution& run) {
            for (usize index = 0; index < PolarCases; ++index) {
                const ShapePolarExpected& out = expected[index];
                const float xy[] = {out.x, out.y};
                const float derivative[] = {out.dx, out.dy};
                CHECK(BenchFloatsAre(run, ShapeOutNames[index], xy, ShapeVector2));
                CHECK(BenchFloatsAre(run, ShapeSecondNames[index], &out.x, 1));
                CHECK(BenchFloatsAre(run, ShapeThirdNames[index], &out.y, 1));
                CHECK(BenchFloatsAre(run, ShapeFourthNames[index], derivative, ShapeVector2));
                CHECK(BenchFloatsAre(run, ShapeFifthNames[index], &out.dx, 1));
                CHECK(BenchFloatsAre(run, ShapeSixthNames[index], &out.dy, 1));
            }
        });
}

// ---- Rotate Vector 2D ----

constexpr usize RotateCases = 4;
constexpr float RotateVectors[RotateCases][ShapeVector2] = {
    {1.0f, 0.0f}, {3.0f, -2.0f}, {0.5f, 4.0f}, {-1.0f, -1.0f}};
constexpr float RotateAngles[RotateCases] = {0.25f, 0.1f, 1.25f, -0.25f};

TEST(PlumeCook_ShapeRotateVector2D) {
    float expected[RotateCases][ShapeVector2] = {};
    BenchWithProbes(
        false,
        [&](BenchFunctionEmitter& function) {
            for (usize index = 0; index < RotateCases; ++index) {
                const Guid call = function.Call(
                    ShapeCallNames[index], PlumeEngineScriptRotateVector2DId,
                    {{"Vector2D", "vec2"}, {"NormalizedAngle", "float"}}, {{"NewOutput", "vec2"}});
                function.SetFloats(call, "Vector2D", RotateVectors[index], ShapeVector2);
                function.SetFloat(call, "NormalizedAngle", RotateAngles[index]);
                function.spawn.Store(call, "NewOutput", ShapeOutNames[index], "vec2");
            }
        },
        [&](FunctionProbes& probes) {
            for (usize index = 0; index < RotateCases; ++index) {
                ShapeRotate2DOf(RotateVectors[index], RotateAngles[index], probes, expected[index]);
            }
        },
        [&](BenchExecution& run) {
            for (usize index = 0; index < RotateCases; ++index) {
                CHECK(BenchFloatsAre(run, ShapeOutNames[index], expected[index], ShapeVector2));
            }
        });
}

// ---- Parametric Torus·Torus Knot ----

// 토러스 출력 넷(점·접선·종접선·법선 차례)을 Out·Second·Third·Fourth 이름에 쓴다.
void ShapeTorusStore(BenchFunctionEmitter& function, Guid call, usize index,
                     std::initializer_list<StringView> outputs) noexcept {
    const BenchNumberedNames<ShapeCallCapacity>* tables[] = {&ShapeOutNames, &ShapeSecondNames,
                                                             &ShapeThirdNames, &ShapeFourthNames};
    usize slot = 0;
    for (const StringView output : outputs) {
        function.spawn.Store(call, output, (*tables[slot])[index], "vec3");
        ++slot;
    }
}

bool ShapeTorusAre(BenchExecution& run, usize index, const ShapeTorusExpected& expected) noexcept {
    return BenchFloatsAre(run, ShapeOutNames[index], expected.vector.v, VmVector3) &&
           BenchFloatsAre(run, ShapeSecondNames[index], expected.tangent.v, VmVector3) &&
           BenchFloatsAre(run, ShapeThirdNames[index], expected.bitangent.v, VmVector3) &&
           BenchFloatsAre(run, ShapeFourthNames[index], expected.normal.v, VmVector3);
}

struct TorusCase {
    float handle;
    float large;
    float u;
    float v;
};

constexpr usize TorusCases = 4;
constexpr TorusCase TorusInputs[TorusCases] = {
    {0.0f, 0.0f, 0.0f, 0.0f},     // UE 기본값
    {1.0f, 3.0f, 0.125f, 0.375f}, // 정규화 각
    {0.5f, 2.0f, 1.25f, -0.25f},  // 주기 넘김
    {2.0f, 1.0f, 0.6f, 0.9f},     // 핸들 > 큰 반지름
};

TEST(PlumeCook_ShapeParametricTorus) {
    ShapeTorusExpected expected[TorusCases];
    BenchWithProbes(
        false,
        [&](BenchFunctionEmitter& function) {
            for (usize index = 0; index < TorusCases; ++index) {
                const TorusCase& test = TorusInputs[index];
                const Guid call =
                    function.Call(ShapeCallNames[index], PlumeEngineScriptParametricTorusId,
                                  {{"Handle Radius", "float"},
                                   {"Large Radius", "float"},
                                   {"U", "float"},
                                   {"V", "float"}},
                                  {{"TorusVector", "vec3"},
                                   {"TorusTangent", "vec3"},
                                   {"TorusBitangent", "vec3"},
                                   {"TorusNormal", "vec3"}});
                function.SetFloat(call, "Handle Radius", test.handle);
                function.SetFloat(call, "Large Radius", test.large);
                function.SetFloat(call, "U", test.u);
                function.SetFloat(call, "V", test.v);
                ShapeTorusStore(function, call, index,
                                {"TorusVector", "TorusTangent", "TorusBitangent", "TorusNormal"});
            }
        },
        [&](FunctionProbes& probes) {
            for (usize index = 0; index < TorusCases; ++index) {
                const TorusCase& test = TorusInputs[index];
                expected[index] = ShapeTorusOf(test.handle, test.large, test.u, test.v, probes);
            }
        },
        [&](BenchExecution& run) {
            for (usize index = 0; index < TorusCases; ++index) {
                CHECK(ShapeTorusAre(run, index, expected[index]));
            }
        });
}

struct KnotCase {
    float handle;
    float large;
    int32 helix;
    int32 ring;
    float position;
};

constexpr usize KnotCases = 4;
constexpr KnotCase KnotInputs[KnotCases] = {
    {0.0f, 0.0f, 0, 0, 0.0f},   // UE 기본값(미분 0 — normalize 보호)
    {0.5f, 2.0f, 3, 2, 0.1f},   // (2, 3) 매듭
    {1.0f, 3.0f, -2, 5, 0.37f}, // 음수 q
    {0.25f, 1.0f, 7, 3, 1.25f}, // 주기 넘김
};

TEST(PlumeCook_ShapeParametricTorusKnot) {
    ShapeTorusExpected expected[KnotCases];
    BenchWithProbes(
        false,
        [&](BenchFunctionEmitter& function) {
            for (usize index = 0; index < KnotCases; ++index) {
                const KnotCase& test = KnotInputs[index];
                const Guid call =
                    function.Call(ShapeCallNames[index], PlumeEngineScriptParametricTorusKnotId,
                                  {{"Handle Radius", "float"},
                                   {"Large Radius", "float"},
                                   {"Helix Loops (q)", "int"},
                                   {"Ring Loops (p)", "int"},
                                   {"Position (t)", "float"}},
                                  {{"TorusKnotVector", "vec3"},
                                   {"Tangent", "vec3"},
                                   {"Bitangent", "vec3"},
                                   {"Normal", "vec3"}});
                function.SetFloat(call, "Handle Radius", test.handle);
                function.SetFloat(call, "Large Radius", test.large);
                function.SetInt(call, "Helix Loops (q)", test.helix);
                function.SetInt(call, "Ring Loops (p)", test.ring);
                function.SetFloat(call, "Position (t)", test.position);
                ShapeTorusStore(function, call, index,
                                {"TorusKnotVector", "Tangent", "Bitangent", "Normal"});
            }
        },
        [&](FunctionProbes& probes) {
            for (usize index = 0; index < KnotCases; ++index) {
                const KnotCase& test = KnotInputs[index];
                expected[index] = ShapeTorusKnotOf(test.handle, test.large, test.helix, test.ring,
                                                   test.position, probes);
            }
        },
        [&](BenchExecution& run) {
            for (usize index = 0; index < KnotCases; ++index) {
                CHECK(ShapeTorusAre(run, index, expected[index]));
            }
        });
}

} // namespace

} // namespace rocks::plume_cook_test
