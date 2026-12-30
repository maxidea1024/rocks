#include "PlumeShapeExpected.h"

#include <Base/InitializerList.h>
#include <Plume/PlumeEngineTypes.h>
#include <TestSupport/Test.h>

// PU4f2e Random Point In Box 1.1 시험이다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.18-ShapeLocation.ko.md "PU4f2e 함수 아홉" 시험): seed 셋 기준 golden(부피·겉면·두께 ≥
// Size/2·고르지 않은 Size와 Midpoint), 무작위 static 넷의 전파(Randomness Mode Deterministic·
// Override Seed 참·거짓·Fixed Random Seed 거짓의 행마다 seed·Evaluation Type Every Frame — 시험 틀
// TickCount·Emitter.RandomSeed는 0이 아닌 값), 겉면 판 경계
// (r = A1·r = A1 + A2 정확히 — CmpLT), 부피 Tangent 0 경우(Normal y축·(0, 0, −1)), 무작위 모드 많은
// 행의 분포 성질. golden 기대값은 VM 규칙(7.12절)으로 UE 그래프 차례대로 계산한 bit이고, seed
// 난수는 기준 구현(6.12.5절)이다. 겉면의 호출 번호 차례(vec4 Range n, Float n + 1)는 두 번호를 바꾼
// 기대값이 실제 기대값과 다른지 함께 본다(번호를 바꿔도 맞는 시험은 차례를 못 잡는다).
namespace rocks::plume_cook_test {

namespace {

namespace pct = plume_compiler_test;

// 한 시스템에 넣는 경우 수 상한이다.
constexpr usize BoxCapacity = 12;
constexpr int32 BoxSimulationDefaults = 0;
constexpr int32 BoxDeterministic = 1;
constexpr int32 BoxSpawnOnly = 0;
constexpr int32 BoxEveryFrame = 1;
// 성질 시험의 행 수·VM 난수 seed·허용 오차다.
constexpr usize BoxPropertyRows = pct::ScriptRunIdCapacity;
constexpr uint32 BoxPropertySeed = 11;
constexpr float BoxPropertyTolerance = 1.0e-3f;
// Normal이 y축인 seed를 찾는 상한이다(기준 구현으로 찾는다 — 실행 없이 결정적).
constexpr int32 BoxSeedSearchLimit = 4096;

const BenchNumberedNames<BoxCapacity> BoxCallNames{"Box"};
const BenchNumberedNames<BoxCapacity> BoxOutputNames{"Particles.BoxOutput"};
const BenchNumberedNames<BoxCapacity> BoxNormalNames{"Particles.BoxNormal"};
const BenchNumberedNames<BoxCapacity> BoxTangentNames{"Particles.BoxTangent"};

// 시스템 하나의 경우 모음과 무작위 static이다(모든 호출이 같은 Randomness Mode·이미터 마커).
struct BoxSystem {
    BoxCase cases[BoxCapacity];
    usize count = 0;
    int32 mode = BoxSimulationDefaults;
    bool determinism = true;
};

void BoxCall(BenchFunctionEmitter& function, const BoxCase& test, int32 mode,
             usize index) noexcept {
    const Guid call = function.Call(BoxCallNames[index], PlumeEngineScriptRandomPointInBoxId,
                                    {{"Size", "vec3"},
                                     {"Surface Thickness", "float"},
                                     {"Seed", "int"},
                                     {"Midpoint", "vec3"},
                                     {"Surface Only", "bool", true},
                                     {"Evaluation Type", PlumeRandomnessEvaluationTypeName, true},
                                     {"Randomness Mode", PlumeRandomnessModeTypeName, true},
                                     {"Override Seed", "bool", true},
                                     {"Fixed Random Seed", "bool", true}},
                                    {{"Output", "vec3"}, {"Normal", "vec3"}, {"Tangent", "vec3"}});
    function.SetFloats(call, "Size", test.size.v, VmVector3);
    function.SetFloat(call, "Surface Thickness", test.thickness);
    function.SetInt(call, "Seed", test.seed);
    function.SetFloats(call, "Midpoint", test.midpoint.v, VmVector3);
    function.SetBool(call, "Surface Only", test.surface);
    function.SetInt(call, "Evaluation Type", test.everyFrame ? BoxEveryFrame : BoxSpawnOnly);
    function.SetInt(call, "Randomness Mode", mode);
    function.SetBool(call, "Override Seed", test.overrideSeed);
    function.SetBool(call, "Fixed Random Seed", test.fixedSeed);
    function.spawn.Store(call, "Output", BoxOutputNames[index], "vec3");
    function.spawn.Store(call, "Normal", BoxNormalNames[index], "vec3");
    function.spawn.Store(call, "Tangent", BoxTangentNames[index], "vec3");
}

// Box 시험 엔진 값이다: TickCount·Emitter.RandomSeed는 0이 아닌 시험 값, 나머지는 기본 틀 값.
uint32 BoxValues(PlumeUniformSourceKind kind, StringView name, uint32 component) noexcept {
    if (kind == PlumeUniformSourceKind::Engine && component == 0) {
        if (name == "Engine.System.TickCount") {
            return static_cast<uint32>(BoxTickCount);
        }

        if (name == "Emitter.RandomSeed") {
            return static_cast<uint32>(BoxEmitterSeed);
        }
    }

    return BenchValues(kind, name, component);
}

// 경우 모두를 한 시스템으로 컴파일·실행하고 행마다 golden과 비교한다(호출 번호는 체인 차례로
// 쌓인다 — PUD60).
void BoxRun(const BoxSystem& system) noexcept {
    BenchProbeSetup setup;
    setup.determinism = system.determinism;
    setup.values = BoxValues;
    BenchWithProbes(
        setup,
        [&](BenchFunctionEmitter& function) {
            for (usize index = 0; index < system.count; ++index) {
                BoxCall(function, system.cases[index], system.mode, index);
            }
        },
        [](FunctionProbes&) {},
        [&](BenchExecution& run) {
            int32 counterBase = 0;
            int32 callIdBase = 0;
            for (usize index = 0; index < system.count; ++index) {
                const BoxCase& test = system.cases[index];
                for (usize row = 0; row < BenchRows; ++row) {
                    const BoxExpected expected =
                        BoxExpectedOf(test, counterBase, row, false, callIdBase);
                    CHECK(BenchFloatsAt(run, BoxOutputNames[index], row, expected.output.v,
                                        VmVector3));
                    CHECK(BenchFloatsAt(run, BoxNormalNames[index], row, expected.normal.v,
                                        VmVector3));
                    CHECK(BenchFloatsAt(run, BoxTangentNames[index], row, expected.tangent.v,
                                        VmVector3));
                }

                counterBase += BoxCalls(test);
                callIdBase += BoxReadsCallId(test) ? BoxCalls(test) : 0;
            }
        });
}

bool BoxSameBits(const VmVec3& left, const VmVec3& right) noexcept {
    for (usize axis = 0; axis < VmVector3; ++axis) {
        if (pct::FloatBits(left.v[axis]) != pct::FloatBits(right.v[axis])) {
            return false;
        }
    }

    return true;
}

// 기본 경우 다섯이다(부피·겉면·두께 ≥ Size/2·고르지 않은 부피·고르지 않은 겉면).
void BoxGoldenCases(BoxSystem& system, int32 seed) noexcept {
    BoxCase volume;
    volume.seed = seed;
    system.cases[system.count++] = volume;

    BoxCase surface = volume;
    surface.surface = true;
    system.cases[system.count++] = surface;

    // 두께 60 ≥ Size/2: A2 = 100 × (−20) 음수, A3 = (−20)²(UE 그대로).
    BoxCase thick = surface;
    thick.thickness = 60.0f;
    system.cases[system.count++] = thick;

    BoxCase uneven = volume;
    uneven.size = VmVec3{{30.0f, 80.0f, 50.0f}};
    uneven.midpoint = VmVec3{{0.0f, 0.25f, 1.0f}};
    system.cases[system.count++] = uneven;

    BoxCase unevenSurface = uneven;
    unevenSurface.surface = true;
    unevenSurface.size = VmVec3{{40.0f, 60.0f, 90.0f}};
    unevenSurface.thickness = 5.0f;
    system.cases[system.count++] = unevenSurface;
}

} // namespace

// seed 셋(0·7·−12345) 기준 golden이다(Simulation Defaults + 이미터 결정성, Override·Fixed 참).
// seed마다 따로 컴파일한다(호출 번호가 같고 Seed만 다르다).
TEST(PlumeCook_BoxSeeds) {
    for (const int32 seed : {0, 7, -12345}) {
        BoxSystem system;
        BoxGoldenCases(system, seed);
        BoxRun(system);
    }
}

// 겉면 호출 번호 차례의 민감도: 두 번호를 바꾼 기대값은 golden 입력 모두에서, 행마다 seed가 다른
// 판(Fixed Random Seed 거짓)의 모든 행에서 실제 기대값과 Output이 다르다(바꿔도 같으면 golden이
// 차례를 못 잡는다). 행 전체에서 Normal·Tangent도 적어도 한 번 다르다(판 고르기가 바뀐다 —
// 기대값만 계산하므로 실행 틀 행 수가 아니라 64행을 본다).
TEST(PlumeCook_BoxCounterOrderMatters) {
    for (const int32 seed : {0, 7, -12345}) {
        BoxSystem system;
        BoxGoldenCases(system, seed);
        int32 counterBase = 0;
        for (usize index = 0; index < system.count; ++index) {
            const BoxCase& test = system.cases[index];
            if (test.surface) {
                BoxCase perParticleCase = test;
                perParticleCase.fixedSeed = false;
                const BoxCase& perParticle = perParticleCase;
                for (const BoxCase* variant : {&test, &perParticle}) {
                    bool normalDiffers = false;
                    bool tangentDiffers = false;
                    for (usize row = 0; row < BoxPropertyRows; ++row) {
                        const BoxExpected actual = BoxExpectedOf(*variant, counterBase, row);
                        const BoxExpected swapped = BoxExpectedOf(*variant, counterBase, row, true);
                        CHECK(!BoxSameBits(actual.output, swapped.output));
                        normalDiffers =
                            normalDiffers || !BoxSameBits(actual.normal, swapped.normal);
                        tangentDiffers =
                            tangentDiffers || !BoxSameBits(actual.tangent, swapped.tangent);
                    }

                    if (variant == &perParticle) {
                        CHECK(normalDiffers);
                        CHECK(tangentDiffers);
                    }
                }
            }

            counterBase += BoxCalls(test);
        }
    }
}

// 무작위 static 넷의 전파: Randomness Mode Deterministic(이미터 결정성 거짓이라 전파되지 않으면
// VM 난수), Fixed Random Seed 거짓(행마다 UniqueID·CallID — Spawn Only)과 Every Frame(TickCount —
// 시험 값 0이 아님), Override Seed 참(Seed 입력이 안쪽 호출 셋에 같이 간다)과 거짓(G =
// Emitter.RandomSeed — Fixed 참이면 s1, 거짓이면 s3). CallID 읽기 차례는 CallID를 읽는 호출만
// 센다(앞의 Fixed 참 호출은 seed 호출 번호만 민다 — 두 수가 갈리는 차림).
TEST(PlumeCook_BoxPropagation) {
    BoxSystem system;
    system.mode = BoxDeterministic;
    system.determinism = false;
    for (const bool surface : {false, true}) {
        BoxCase fixed;
        fixed.surface = surface;
        fixed.seed = 7;
        system.cases[system.count++] = fixed;

        BoxCase perParticle = fixed;
        perParticle.fixedSeed = false;
        perParticle.seed = 3;
        system.cases[system.count++] = perParticle;

        BoxCase everyFrame = perParticle;
        everyFrame.everyFrame = true;
        system.cases[system.count++] = everyFrame;

        BoxCase fixedGroupSeed = fixed;
        fixedGroupSeed.overrideSeed = false;
        system.cases[system.count++] = fixedGroupSeed;

        BoxCase perParticleGroupSeed = perParticle;
        perParticleGroupSeed.overrideSeed = false;
        system.cases[system.count++] = perParticleGroupSeed;
    }

    BoxRun(system);
}

// 겉면 판 경계(CmpLT): 넓이 합이 0이면 r = 0 정확히다. Size (20, 0, 100)·두께 10이면 A1 = 0,
// A2 = 1600, A3 = −1600이라 r = A1 → 판 1. Size (0, 40, 100)·두께 20이면 A1 = A2 = A3 = 0이라
// r = A1 + A2 → 판 2.
TEST(PlumeCook_BoxSlabBoundaries) {
    BoxCase first;
    first.surface = true;
    first.size = VmVec3{{20.0f, 0.0f, 100.0f}};
    first.thickness = 10.0f;
    BoxCase second = first;
    second.size = VmVec3{{0.0f, 40.0f, 100.0f}};
    second.thickness = 20.0f;
    CHECK(BoxExpectedOf(first, 0).slab == 1);
    CHECK(BoxExpectedOf(second, BoxSurfaceCalls).slab == 2);

    BoxSystem system;
    system.cases[system.count++] = first;
    system.cases[system.count++] = second;
    BoxRun(system);
}

// 부피 Tangent 0 경우(UE 그대로): Size.z = 0이면 Normal = (0, 0, −1)이고 Tangent = Normal ×
// (0, 0, 1) = 0, Normal이 y축이면 Tangent = Normal × (0, 1, 0) = 0이다(y축 seed는 기준 구현으로
// 찾는다).
TEST(PlumeCook_BoxTangentZero) {
    BoxCase flat;
    flat.size = VmVec3{{100.0f, 100.0f, 0.0f}};
    const BoxExpected flatExpected = BoxExpectedOf(flat, 0);
    CHECK(flatExpected.normal.v[0] == 0.0f);
    CHECK(flatExpected.normal.v[1] == 0.0f);
    CHECK(flatExpected.normal.v[2] == -1.0f);

    BoxCase upright;
    bool found = false;
    for (int32 seed = 0; seed < BoxSeedSearchLimit && !found; ++seed) {
        upright.seed = seed;
        const BoxExpected expected = BoxExpectedOf(upright, BoxVolumeCalls);
        found = expected.normal.v[0] == 0.0f && expected.normal.v[2] == 0.0f &&
                expected.normal.v[1] != 0.0f;
    }

    REQUIRE(found);
    const BoxExpected uprightExpected = BoxExpectedOf(upright, BoxVolumeCalls);
    for (const BoxExpected* expected : {&flatExpected, &uprightExpected}) {
        for (usize axis = 0; axis < VmVector3; ++axis) {
            CHECK(expected->tangent.v[axis] == 0.0f);
        }
    }

    BoxSystem system;
    system.cases[system.count++] = flat;
    system.cases[system.count++] = upright;
    BoxRun(system);
}

namespace {

// 무작위 모드(Simulation Defaults·이미터 결정성 거짓 — VM 난수)로 많은 행을 돌려 성질을 본다.
// Midpoint 0이라 Output이 상자 안 점 그대로다.
void BoxPropertyCheck(bool surface) noexcept {
    BoxCase test;
    test.surface = surface;
    test.size = VmVec3{{40.0f, 60.0f, 90.0f}};
    test.thickness = 5.0f;
    test.midpoint = VmVec3{{0.0f, 0.0f, 0.0f}};
    test.fixedSeed = false;
    ModuleBench scripts;
    REQUIRE(scripts.ImportAll());
    BenchFunctionEmitter function(scripts);
    BoxCall(function, test, BoxSimulationDefaults, 0);
    BenchFunctionCompile compiled(function, false);
    REQUIRE(compiled.Clean());
    const PlumeCompiledSystemData& data = compiled.compiled.data;
    const PlumeCompiledEmitterData& emitter = BenchFirstEmitter(data);
    BenchSystemRun system(data, BenchValues);
    pct::DataRun spawn(emitter.particleSpawn, emitter.particleLayout, BoxPropertyRows);
    pct::DataRunFill(spawn, data, &system.update, BenchValues);
    spawn.data.randomSeed = BoxPropertySeed;
    spawn.Execute();

    bool inside = true;
    bool shell = true;
    bool axisNormal = true;
    bool perpendicular = true;
    bool varied = false;
    float first = 0.0f;
    for (usize row = 0; row < BoxPropertyRows; ++row) {
        float point[VmVector3] = {};
        float normal[VmVector3] = {};
        float tangent[VmVector3] = {};
        for (uint32 axis = 0; axis < VmVector3; ++axis) {
            point[axis] = spawn.OutFloat(BoxOutputNames[0], axis, row);
            normal[axis] = spawn.OutFloat(BoxNormalNames[0], axis, row);
            tangent[axis] = spawn.OutFloat(BoxTangentNames[0], axis, row);
        }

        if (row == 0) {
            first = point[0];
        } else {
            varied = varied || pct::FloatBits(point[0]) != pct::FloatBits(first);
        }

        bool nearFace = false;
        usize nonZero = 0;
        for (usize axis = 0; axis < VmVector3; ++axis) {
            const float size = test.size.v[axis];
            inside = inside && point[axis] >= -BoxPropertyTolerance &&
                     point[axis] <= size + BoxPropertyTolerance;
            nearFace = nearFace || point[axis] <= test.thickness + BoxPropertyTolerance ||
                       point[axis] >= size - test.thickness - BoxPropertyTolerance;
            nonZero += normal[axis] != 0.0f ? 1 : 0;
        }

        shell = shell && (!surface || nearFace);
        // 겉면 Normal은 ±축 단위 벡터, 부피 Normal은 한 축 성분만(최대 성분 동점은 연속 난수에서
        // 나오지 않는다 — 정규화하지 않아 크기는 1보다 작을 수 있다).
        axisNormal = axisNormal && nonZero == 1;
        if (surface) {
            const float length = ShapeAbs(normal[0]) + ShapeAbs(normal[1]) + ShapeAbs(normal[2]);
            axisNormal = axisNormal && length == 1.0f;
        }

        const float dot = VmDot(normal, tangent, VmVector3);
        perpendicular = perpendicular && ShapeAbs(dot) <= BoxPropertyTolerance;
    }

    CHECK(inside);
    CHECK(shell);
    CHECK(axisNormal);
    CHECK(perpendicular);
    CHECK(varied);
}

} // namespace

// 분포 성질(많은 행): 점은 [0, Size] 안(Midpoint 0), 겉면 점은 두께 안 껍질, Normal은 한 축,
// Tangent ⟂ Normal, 행마다 값이 다르다.
TEST(PlumeCook_BoxProperties) {
    BoxPropertyCheck(false);
    BoxPropertyCheck(true);
}

} // namespace rocks::plume_cook_test
