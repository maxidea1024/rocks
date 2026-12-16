#include "PlumeFunctionBench.h"

#include <Base/InitializerList.h>
#include <Plume/PlumeEngineTypes.h>
#include <TestSupport/Test.h>

// PU4f2c2 거리 라이브러리 함수 시험이다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.16-AddVelocity.ko.md "PU4f2c2 함수 넷" 시험): Saturate Float(세 단계 묶음 — CPU 길),
// Normalize Distance Range(범위 안·밖·같은 점·Distance 0·음수 Distance, 행마다 다른 끝 위치),
// Distance Based Falloff(InvertFalloff 둘 × Falloff Scale). 기대값은 VM 규칙(7.12절)으로 같은
// 차례로 계산한 bit이고, Direction And Length Safe(제 시험이 bit로 고정)는 같은 시스템 probe의
// bit를 쓴다.
namespace rocks::plume_cook_test {

namespace {

namespace pct = plume_compiler_test;

// Normalize Distance Range의 분모 하한(그래프 리터럴 0.0001)과 Direction And Length Safe 문턱
// 1e−5의 bit다.
constexpr float DistanceDenominatorFloor = 1.0e-4f;
constexpr uint32 DistanceThresholdBits = 0x3727C5ACu;
// Saturate Float 시험 입력과 기대값이다(범위 아래·안·위).
constexpr usize DistanceSaturateCases = 3;
constexpr float DistanceSaturateInputs[DistanceSaturateCases] = {-1.0f, 0.5f, 2.0f};
constexpr float DistanceSaturateExpected[DistanceSaturateCases] = {0.0f, 0.5f, 1.0f};
constexpr StringView DistanceSaturateCalls[DistanceSaturateCases] = {"Below", "Inside", "Above"};
constexpr StringView DistanceParticleNames[DistanceSaturateCases] = {"Particles.S0", "Particles.S1",
                                                                     "Particles.S2"};
constexpr StringView DistanceEmitterNames[DistanceSaturateCases] = {"Emitter.S0", "Emitter.S1",
                                                                    "Emitter.S2"};
constexpr StringView DistanceEmitterReads[DistanceSaturateCases] = {"A.S0", "A.S1", "A.S2"};
constexpr StringView DistanceSystemNames[DistanceSaturateCases] = {"System.S0", "System.S1",
                                                                   "System.S2"};
// Normalize Distance Range 출력의 입자 이름이다.
constexpr StringView DistanceRangeName = "Particles.Range";
constexpr StringView DistanceInverseName = "Particles.Inverse";
constexpr StringView DistanceVectorName = "Particles.Vector";
constexpr StringView DistanceWithinName = "Particles.Within";
// Distance Based Falloff 출력의 입자 이름이다.
constexpr StringView DistanceFalloffName = "Particles.Falloff";
constexpr StringView DistanceNormalizedFalloffName = "Particles.NormalizedFalloff";
constexpr StringView DistanceFalloffVectorName = "Particles.FalloffVector";
constexpr StringView DistanceNormalizedName = "Particles.Normalized";
constexpr StringView DistanceInvertedName = "Particles.Inverted";
constexpr StringView DistanceInRangeName = "Particles.InRange";

// Saturate Float 호출 노드다(Value 저장 값).
Guid DistanceSaturateCall(pct::ScriptDoc& doc, StringView name, float value) noexcept {
    const PlumeEngineScriptEntry& entry = BenchEntry(PlumeEngineScriptSaturateFloatId);
    PlumeCallNodeProperties properties(doc.env.allocator);
    properties.name = doc.env.Intern(name);
    properties.script = entry.id;
    properties.scriptVersion = entry.versionId;
    doc.env.Pins(properties.inputs, {{"Value", "float"}});
    doc.env.Pins(properties.outputs, {{"Clamped Value", "float"}});
    const Guid call = doc.Add(PlumeNodeKind::Call, properties);
    doc.SetValue(call, "Value", pct::FloatBytes({value}));
    return call;
}

// Normalize Distance Range 한 경우다(UE 기본값: 위치 0, Distance 100, Fallback (0, 0, 1)).
struct DistanceRangeCase {
    VmVec3 start;
    VmVec3 end;
    float distance = 100.0f;
    VmVec3 fallback{{0.0f, 0.0f, 1.0f}};
};

// Normalize Distance Range 기대값이다(06.12.16절 식, 그래프 차례).
struct DistanceRangeExpected {
    float range = 0.0f;
    float inverse = 0.0f;
    VmVec3 vector;
    bool within = false;
};

DistanceRangeExpected DistanceRangeOf(const DistanceRangeCase& test,
                                      FunctionProbes& probes) noexcept {
    VmVec3 difference;
    for (usize axis = 0; axis < VmVector3; ++axis) {
        difference.v[axis] = test.start.v[axis] - test.end.v[axis];
    }

    DistanceRangeExpected out;
    float length = 0.0f;
    bool below = false;
    probes.SafeDirection(difference, test.fallback, platform::BitCast<float>(DistanceThresholdBits),
                         out.vector, length, below);
    const float chosen = below ? 0.0f : length;
    const float nearest = VmMin(chosen, test.distance);
    const float denominator = VmMax(test.distance, DistanceDenominatorFloor);
    out.range = VmClamp(VmDiv(nearest, denominator), 0.0f, 1.0f);
    out.inverse = 1.0f - out.range;
    out.within = chosen <= test.distance;
    return out;
}

// Normalize Distance Range 호출 노드다(입력은 모두 저장 값, endLinked면 End Position은 시험이
// 잇는다).
Guid DistanceRangeCall(BenchFunctionEmitter& function, const DistanceRangeCase& test,
                       bool endLinked = false) noexcept {
    const Guid call = function.Call("Range", PlumeEngineScriptNormalizeDistanceRangeId,
                                    {{"Start Position", "position"},
                                     {"End Position", "position"},
                                     {"Distance", "float"},
                                     {"Fallback Vector", "vec3"}},
                                    {{"Normalized Range", "float"},
                                     {"Inverse Normalized Range", "float"},
                                     {"Normalized Vector Between Positions", "vec3"},
                                     {"Within Range", "bool"}});
    function.SetFloats(call, "Start Position", test.start.v, VmVector3);
    if (!endLinked) {
        function.SetFloats(call, "End Position", test.end.v, VmVector3);
    }

    function.SetFloat(call, "Distance", test.distance);
    function.SetFloats(call, "Fallback Vector", test.fallback.v, VmVector3);
    function.spawn.Store(call, "Normalized Range", DistanceRangeName, "float");
    function.spawn.Store(call, "Inverse Normalized Range", DistanceInverseName, "float");
    function.spawn.Store(call, "Normalized Vector Between Positions", DistanceVectorName, "vec3");
    function.spawn.Store(call, "Within Range", DistanceWithinName, "bool");
    return call;
}

// 행 row의 Normalize Distance Range 출력이 기대값인가.
bool DistanceRangeAt(BenchExecution& run, usize row,
                     const DistanceRangeExpected& expected) noexcept {
    return BenchFloatsAt(run, DistanceRangeName, row, &expected.range, 1) &&
           BenchFloatsAt(run, DistanceInverseName, row, &expected.inverse, 1) &&
           BenchFloatsAt(run, DistanceVectorName, row, expected.vector.v, VmVector3) &&
           run.particleSpawn.OutInt(DistanceWithinName, 0, row) == (expected.within ? VmTrue : 0);
}

void DistanceRangeCheck(const DistanceRangeCase& test) noexcept {
    DistanceRangeExpected expected;
    BenchWithProbes(
        false, [&](BenchFunctionEmitter& function) { DistanceRangeCall(function, test); },
        [&](FunctionProbes& probes) { expected = DistanceRangeOf(test, probes); },
        [&](BenchExecution& run) {
            for (usize row = 0; row < BenchRows; ++row) {
                CHECK(DistanceRangeAt(run, row, expected));
            }
        });
}

// Distance Based Falloff 한 경우다(UE 기본값: Fallback 0 벡터, Falloff Scale 1).
struct DistanceFalloffCase {
    DistanceRangeCase range;
    bool invert = false;
    float scale = 1.0f;
};

void DistanceFalloffCheck(const DistanceFalloffCase& test) noexcept {
    DistanceRangeExpected range;
    BenchWithProbes(
        false,
        [&](BenchFunctionEmitter& function) {
            const Guid call = function.Call("Falloff", PlumeEngineScriptDistanceBasedFalloffId,
                                            {{"Start Position", "position"},
                                             {"End Position", "position"},
                                             {"Distance", "float"},
                                             {"InvertFalloff", "bool"},
                                             {"Falloff Scale", "float"},
                                             {"Fallback Vector", "vec3"}},
                                            {{"Falloff", "float"},
                                             {"Normalized Falloff", "float"},
                                             {"Normalized Vector Between Positions", "vec3"},
                                             {"Normalized Distance", "float"},
                                             {"Normalized Distance Inverted", "float"},
                                             {"Position Is Within Range", "bool"}});
            function.SetFloats(call, "Start Position", test.range.start.v, VmVector3);
            function.SetFloats(call, "End Position", test.range.end.v, VmVector3);
            function.SetFloat(call, "Distance", test.range.distance);
            function.SetBool(call, "InvertFalloff", test.invert);
            function.SetFloat(call, "Falloff Scale", test.scale);
            function.SetFloats(call, "Fallback Vector", test.range.fallback.v, VmVector3);
            function.spawn.Store(call, "Falloff", DistanceFalloffName, "float");
            function.spawn.Store(call, "Normalized Falloff", DistanceNormalizedFalloffName,
                                 "float");
            function.spawn.Store(call, "Normalized Vector Between Positions",
                                 DistanceFalloffVectorName, "vec3");
            function.spawn.Store(call, "Normalized Distance", DistanceNormalizedName, "float");
            function.spawn.Store(call, "Normalized Distance Inverted", DistanceInvertedName,
                                 "float");
            function.spawn.Store(call, "Position Is Within Range", DistanceInRangeName, "bool");
        },
        [&](FunctionProbes& probes) { range = DistanceRangeOf(test.range, probes); },
        [&](BenchExecution& run) {
            // F = InvertFalloff ? Inverse : Range(If), Falloff = F × Falloff Scale.
            const float normalized = test.invert ? range.inverse : range.range;
            const float falloff = normalized * test.scale;
            CHECK(BenchFloatsAre(run, DistanceFalloffName, &falloff, 1));
            CHECK(BenchFloatsAre(run, DistanceNormalizedFalloffName, &normalized, 1));
            CHECK(BenchFloatsAre(run, DistanceFalloffVectorName, range.vector.v, VmVector3));
            CHECK(BenchFloatsAre(run, DistanceNormalizedName, &range.range, 1));
            CHECK(BenchFloatsAre(run, DistanceInvertedName, &range.inverse, 1));
            for (usize row = 0; row < BenchRows; ++row) {
                CHECK(run.particleSpawn.OutInt(DistanceInRangeName, 0, row) ==
                      (range.within ? VmTrue : 0));
            }
        });
}

// 범위 시험의 두 위치다: 차이 (−3, −4, 0), 길이 5.
constexpr VmVec3 DistanceStart{{1.0f, 2.0f, 3.0f}};
constexpr VmVec3 DistanceEnd{{4.0f, 6.0f, 3.0f}};

} // namespace

// Saturate Float: −1·0.5·2 → 0·0.5·1. 입자 단계(Particle switch → CPUSim), 이미터 단계(Emitter
// switch → CPUSim — 시스템 스크립트 안), 시스템 단계(System switch) 모두 CPU 길이다.
TEST(PlumeCook_DistanceSaturateFloatStages) {
    BenchFunctionEmitter function;
    for (usize index = 0; index < DistanceSaturateCases; ++index) {
        function.spawn.Store(DistanceSaturateCall(function.emitter.doc,
                                                  DistanceSaturateCalls[index],
                                                  DistanceSaturateInputs[index]),
                             "Clamped Value", DistanceParticleNames[index], "float");
    }

    BenchFunctionCompile particle(function, false);
    REQUIRE(particle.Clean());
    BenchExecution run(particle.compiled.data);
    for (usize index = 0; index < DistanceSaturateCases; ++index) {
        CHECK(
            BenchFloatsAre(run, DistanceParticleNames[index], &DistanceSaturateExpected[index], 1));
    }

    ModuleBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.ImportAll());
    pct::SystemEmitterDoc emitter(bench.env);
    BenchChain emitterSpawn(emitter.doc, emitter.map);
    emitterSpawn.Write("Emitter.ExecutionState", PlumeExecutionStateTypeName, pct::IntBytes({0}));
    BenchStageSystemDoc system(bench.env);
    for (usize index = 0; index < DistanceSaturateCases; ++index) {
        emitterSpawn.Store(DistanceSaturateCall(emitter.doc, DistanceSaturateCalls[index],
                                                DistanceSaturateInputs[index]),
                           "Clamped Value", DistanceEmitterNames[index], "float");
        system.chain.Store(DistanceSaturateCall(system.doc, DistanceSaturateCalls[index],
                                                DistanceSaturateInputs[index]),
                           "Clamped Value", DistanceSystemNames[index], "float");
    }

    emitterSpawn.End(emitter.emitterSpawn);
    emitter.Pass(emitter.emitterUpdate);
    emitter.Pass(emitter.particleSpawn);
    emitter.Pass(emitter.particleUpdate);
    const PlumeSystemCompileEmitter emitters[] = {emitter.Entry(0, pct::SystemEmitterA)};
    BenchCompile compiled(bench, system.Request(bench, emitters));
    REQUIRE(compiled.succeeded);
    CHECK(compiled.messages.IsEmpty());
    BenchSystemRun stages(compiled.data, BenchValues);
    for (usize index = 0; index < DistanceSaturateCases; ++index) {
        const uint32 expected = pct::FloatBits(DistanceSaturateExpected[index]);
        CHECK(pct::FloatBits(stages.spawn.OutFloat(DistanceEmitterReads[index], 0, 0)) == expected);
        CHECK(pct::FloatBits(stages.spawn.OutFloat(DistanceSystemNames[index], 0, 0)) == expected);
    }
}

// Normalize Distance Range: 범위 안(길이 5 < 10), 밖(5 > 2 — 비율 1, 밖), 같은 점(Below Threshold →
// Fallback Vector·길이 0·안), Distance 0(분모 1e−4, 비율 0, 밖), 음수 Distance(비율 −30000 → 0,
// 밖), UE 기본값(같은 점 — Fallback (0, 0, 1), Distance 100).
TEST(PlumeCook_DistanceNormalizeRange) {
    DistanceRangeCase inside;
    inside.start = DistanceStart;
    inside.end = DistanceEnd;
    inside.distance = 10.0f;
    DistanceRangeCheck(inside);

    DistanceRangeCase outside = inside;
    outside.distance = 2.0f;
    DistanceRangeCheck(outside);

    DistanceRangeCase same = inside;
    same.end = DistanceStart;
    same.fallback = VmVec3{{0.0f, 1.0f, 0.0f}};
    DistanceRangeCheck(same);

    DistanceRangeCase zero = inside;
    zero.distance = 0.0f;
    DistanceRangeCheck(zero);

    DistanceRangeCase negative = inside;
    negative.distance = -3.0f;
    DistanceRangeCheck(negative);

    DistanceRangeCheck(DistanceRangeCase{});
}

// 행마다 다른 끝 위치(실행 값 — 접히지 않는다): 행 0은 범위 안, 행 1은 밖, 행 2는 같은 점이다.
TEST(PlumeCook_DistanceNormalizeRangeRows) {
    static_assert(BenchRows == 3);
    constexpr VmVec3 ends[BenchRows] = {
        {{4.0f, 6.0f, 3.0f}}, {{13.0f, 2.0f, 19.0f}}, {{1.0f, 2.0f, 3.0f}}};
    constexpr StringView code =
        "if (Index == 0)\n{\n    End = float3(4.0f, 6.0f, 3.0f);\n}\n"
        "else if (Index == 1)\n{\n    End = float3(13.0f, 2.0f, 19.0f);\n}\n"
        "else\n{\n    End = float3(1.0f, 2.0f, 3.0f);\n}\n";
    DistanceRangeCase test;
    test.start = DistanceStart;
    test.distance = 10.0f;
    test.fallback = VmVec3{{1.0f, 0.0f, 0.0f}};
    DistanceRangeExpected expected[BenchRows];
    BenchWithProbes(
        false,
        [&](BenchFunctionEmitter& function) {
            const Guid pick = function.RowCode(code, {{"End", "position"}});
            const Guid call = DistanceRangeCall(function, test, true);
            function.emitter.doc.Connect(pick, "End", call, "End Position");
        },
        [&](FunctionProbes& probes) {
            for (usize row = 0; row < BenchRows; ++row) {
                DistanceRangeCase rowCase = test;
                rowCase.end = ends[row];
                expected[row] = DistanceRangeOf(rowCase, probes);
            }
        },
        [&](BenchExecution& run) {
            CHECK(expected[0].within);
            CHECK(!expected[1].within);
            CHECK(expected[2].within);
            for (usize row = 0; row < BenchRows; ++row) {
                CHECK(DistanceRangeAt(run, row, expected[row]));
            }
        });
}

// Distance Based Falloff: InvertFalloff 둘 × Falloff Scale 둘, 출력 여섯(범위 안 — 비율 0.5).
TEST(PlumeCook_DistanceBasedFalloff) {
    for (const bool invert : {false, true}) {
        for (const float scale : {1.0f, 2.5f}) {
            DistanceFalloffCase test;
            test.range.start = DistanceStart;
            test.range.end = DistanceEnd;
            test.range.distance = 10.0f;
            test.range.fallback = VmVec3{};
            test.invert = invert;
            test.scale = scale;
            DistanceFalloffCheck(test);
        }
    }

    // 같은 점은 Fallback 기본값 0 벡터가 방향이다.
    DistanceFalloffCase same;
    same.range.start = DistanceStart;
    same.range.end = DistanceStart;
    same.range.fallback = VmVec3{};
    same.invert = true;
    DistanceFalloffCheck(same);
}

} // namespace rocks::plume_cook_test
