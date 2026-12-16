#include "PlumeFunctionBench.h"

#include <Base/InitializerList.h>
#include <Platform/PlatformMath.h>
#include <Plume/PlumeEngineTypes.h>
#include <TestSupport/Test.h>

// PU4f2c2 Calculate Random Point In Cone Sphere Intersection 시험이다(Docs/Design/Plume/
// 06-ScriptGraphAndCompile/06.12.16-AddVelocity.ko.md "PU4f2c2 함수 넷" 시험): static 조합
// (Enable Random Position × Enable Flattened Endcaps × Enable Cone Axis Rotation × Angle Input
// 셋) golden, 범위 밖 입력(Radial Angle·Cone Distribution·InnerAngle > Angle), 축 0·단위 아닌 축,
// 결정성 모드(Override Seed·Fixed Random Seed)의 무작위 호출 셋 golden, 무작위 모드 많은 행의 성질.
// golden 기대값은 VM 규칙(7.12절)으로 그래프 차례대로 계산한 bit다. sin·cos·acos·pow와 부품
// 라이브러리 함수(Angle Unit Converter·Direction And Length Safe·Find Quat Between·Multiply Vector
// With Quaternion — 제 시험이 bit로 고정)는 같은 시스템 probe의 bit를 쓰고(PUD104), seed 난수는
// 기준 구현(6.12.5절)이다. golden 경우는 ConeBatchCapacity개씩 한 시스템에 넣는다(컴파일 수를
// 줄인다 — 경우마다 probe 패스만큼 컴파일하면 static 조합만 40초를 넘었다).
namespace rocks::plume_cook_test {

namespace {

namespace pct = plume_compiler_test;

// PlumeAngleInput 값이다.
constexpr int32 ConeDegrees = 0;
constexpr int32 ConeNormalized = 1;
constexpr int32 ConeRadians = 2;
constexpr int32 ConeAngleUnits = 3;
// 그래프 리터럴이다(반각 0.5, 세제곱근 지수 0.333333).
constexpr float ConeHalf = 0.5f;
constexpr float ConeCubeRootExponent = 0.333333f;
// Direction And Length Safe 문턱 1e−5의 bit다(Find Quat Between 1.0 앞 — PUD99).
constexpr uint32 ConeThresholdBits = 0x3727C5ACu;
constexpr VmVec3 ConeUnitX{{1.0f, 0.0f, 0.0f}};
constexpr VmVec3 ConeUnitY{{0.0f, 1.0f, 0.0f}};
constexpr VmVec3 ConeUnitZ{{0.0f, 0.0f, 1.0f}};
// seed 난수 호출 번호다(번역은 출력부터 입력 핀 차례로 낮춘다 — Cone Vector ← Point = Radius ×
// Direction이라 반지름 호출이 먼저, 그다음 θ의 cos 호출, φ 호출).
// 호출 번호는 스크립트 전체 수열이라(PUD60) 한 시스템의 앞 경우가 Enable Random Position 참이면
// 그 경우의 호출 셋만큼 밀린다(거짓이면 static 분기라 호출이 없다).
constexpr int32 ConeCounterRadius = 1;
constexpr int32 ConeCounterCos = 2;
constexpr int32 ConeCounterPhi = 3;
constexpr int32 ConeRandomCalls = 3;
// 한 시스템에 넣는 golden 경우 수다.
constexpr usize ConeBatchCapacity = 8;
// 성질 시험의 행 수·VM 난수 seed·허용 오차다.
constexpr usize ConePropertyRows = pct::ScriptRunIdCapacity;
constexpr uint32 ConePropertySeed = 7;
constexpr float ConePropertyTolerance = 1.0e-4f;
constexpr float ConeDegreesToRadians = VmPi / 180.0f;
// 출력 입자 이름이다.
constexpr StringView ConeVectorName = "Particles.ConeVector";
constexpr StringView ConeNormalName = "Particles.ConeNormal";
constexpr StringView ConeTangentName = "Particles.ConeTangent";
constexpr StringView ConeCallName = "Cone";

// 함수 호출 한 경우다(UE 기본값: Angle 14, Scale 10, Cone Distribution 1, Radial Angle 360,
// Seed 0, Cone Axis (0, 0, 1), InnerAngle 0, Angle Input Degrees, static bool 거짓).
struct ConeCase {
    float angle = 14.0f;
    float scale = 10.0f;
    float distribution = 1.0f;
    float radial = 360.0f;
    int32 seed = 0;
    VmVec3 axis = ConeUnitZ;
    float inner = 0.0f;
    int32 angleInput = ConeDegrees;
    bool rotation = false;
    bool endcaps = false;
    bool random = false;
    // 참이면 Override Seed·Fixed Random Seed 참과 이미터 결정성(무작위 값이 Seed와 호출 번호로
    // 정해진다 — golden), 거짓이면 Simulation Defaults(VM 난수 — 성질 시험).
    bool fixedSeed = true;
};

struct ConeExpected {
    VmVec3 vector;
    VmVec3 normal;
    VmVec3 tangent;
};

// 결정성 모드 seed 난수다: Override·Fixed 참이면 s1 = Seed, s2 = s3 = 0. counterBase는 같은
// 시스템 앞 경우들이 쓴 호출 번호 수다.
float ConeRandom(const ConeCase& test, int32 counterBase, int32 counter, float min,
                 float max) noexcept {
    RandomSeeds seeds;
    seeds.s1 = test.seed;
    seeds.counter = counterBase + counter;
    return RandomExpectedFloat(seeds, min, max);
}

// 06.12.16절 식을 그래프 차례대로 계산한다(probe는 FunctionProbes).
ConeExpected ConeExpectedOf(const ConeCase& test, int32 counterBase,
                            FunctionProbes& probes) noexcept {
    const float clamped = VmMax(test.distribution, 0.0f);

    // θ: Enable Random Position ? acos(r₁) : acos(a), r₁ ∈ [cos a, cos(2π(1 − n))].
    const float half = probes.AngleConvert(test.angle * ConeHalf, test.angleInput, ConeRadians);
    const float cosHalf = probes.CosineRadians(half);
    const float inner = probes.AngleConvert(test.inner * ConeHalf, ConeDegrees, ConeNormalized);
    const float cosInner = probes.CosinePeriodOne(1.0f - inner);
    const float pickCos =
        test.random ? ConeRandom(test, counterBase, ConeCounterCos, cosHalf, cosInner) : half;
    const float theta = probes.ArcCosineRadians(pickCos);
    const float cosTheta = probes.CosineRadians(theta);
    const float sinTheta = probes.SineRadians(theta);

    // φ: Enable Random Position ? r₂ ∈ [0, ρ] : ρ, ρ = clamp(Radial Angle(라디안), 0, 2π).
    const float radial = probes.AngleConvert(test.radial, test.angleInput, ConeRadians);
    const float rho = VmClamp(radial, 0.0f, VmTwoPi);
    const float phi = test.random ? ConeRandom(test, counterBase, ConeCounterPhi, 0.0f, rho) : rho;
    const float cosPhi = probes.CosineRadians(phi);
    const float sinPhi = probes.SineRadians(phi);

    // v = cos θ · Z + sin θ · (cos φ · X + sin φ · Y), 평평한 끝이면 v ÷ dot(Z, v).
    const VmVec3 around = VmAdd(VmScale(cosPhi, ConeUnitX), VmScale(sinPhi, ConeUnitY));
    const VmVec3 direction = VmAdd(VmScale(cosTheta, ConeUnitZ), VmScale(sinTheta, around));
    VmVec3 picked = direction;
    if (test.endcaps) {
        const float endcap = VmDot(ConeUnitZ.v, direction.v, VmVector3);
        for (usize axis = 0; axis < VmVector3; ++axis) {
            picked.v[axis] = VmDiv(direction.v[axis], endcap);
        }
    }

    // s: Enable Random Position ? (d = 1 ? d : pow(r₀, 0.333333)) : d, r₀ ∈ [d, 1].
    float radius = clamped;
    if (test.random) {
        const float randomRadius = ConeRandom(test, counterBase, ConeCounterRadius, clamped, 1.0f);
        radius = clamped == 1.0f ? clamped : probes.Pow(randomRadius, ConeCubeRootExponent);
    }

    VmVec3 point = VmScale(radius, picked);
    VmVec3 axisPick = ConeUnitZ;
    if (test.rotation) {
        // Find Quat Between 1.0은 두 입력을 Direction And Length Safe(Fallback X)로 바꾼다.
        const float threshold = platform::BitCast<float>(ConeThresholdBits);
        VmVec3 from;
        VmVec3 to;
        float length = 0.0f;
        bool below = false;
        probes.SafeDirection(ConeUnitZ, ConeUnitX, threshold, from, length, below);
        probes.SafeDirection(test.axis, ConeUnitX, threshold, to, length, below);
        point = probes.RotateVector(point, probes.QuatBetween(from, to));
        axisPick = test.axis;
    }

    ConeExpected out;
    for (usize axis = 0; axis < VmVector3; ++axis) {
        out.vector.v[axis] = point.v[axis] * test.scale;
    }

    out.normal = VmNormalize(point);
    out.tangent = VmCross(VmCross(out.normal, axisPick), out.normal);
    return out;
}

// 세 출력 속성 이름이다(경우 번호마다).
struct ConeNames {
    StringView call;
    StringView vector;
    StringView normal;
    StringView tangent;
};

// 함수 호출 노드를 넣고 세 출력을 입자 생성 사슬에 쓴다.
void ConeCall(BenchFunctionEmitter& function, const ConeCase& test,
              const ConeNames& names) noexcept {
    const Guid call =
        function.Call(names.call, PlumeEngineScriptCalculateRandomPointInConeSphereIntersectionId,
                      {{"Angle", "float"},
                       {"Scale", "float"},
                       {"Cone Distribution", "float"},
                       {"Radial Angle", "float"},
                       {"Seed", "int"},
                       {"Cone Axis", "vec3"},
                       {"InnerAngle", "float"},
                       {"Angle Input", PlumeAngleInputTypeName, true},
                       {"Enable Cone Axis Rotation", "bool", true},
                       {"Enable Flattened Endcaps", "bool", true},
                       {"Enable Random Position", "bool", true},
                       {"Evaluation Type", PlumeRandomnessEvaluationTypeName, true},
                       {"Fixed Random Seed", "bool", true},
                       {"Override Seed", "bool", true},
                       {"Randomness Mode", PlumeRandomnessModeTypeName, true}},
                      {{"Cone Vector", "vec3"}, {"Cone Normal", "vec3"}, {"Cone Tangent", "vec3"}});
    function.SetFloat(call, "Angle", test.angle);
    function.SetFloat(call, "Scale", test.scale);
    function.SetFloat(call, "Cone Distribution", test.distribution);
    function.SetFloat(call, "Radial Angle", test.radial);
    function.SetInt(call, "Seed", test.seed);
    function.SetFloats(call, "Cone Axis", test.axis.v, VmVector3);
    function.SetFloat(call, "InnerAngle", test.inner);
    function.SetInt(call, "Angle Input", test.angleInput);
    function.SetBool(call, "Enable Cone Axis Rotation", test.rotation);
    function.SetBool(call, "Enable Flattened Endcaps", test.endcaps);
    function.SetBool(call, "Enable Random Position", test.random);
    function.SetInt(call, "Evaluation Type", 0);
    function.SetBool(call, "Fixed Random Seed", test.fixedSeed);
    function.SetBool(call, "Override Seed", test.fixedSeed);
    function.SetInt(call, "Randomness Mode", 0);
    function.spawn.Store(call, "Cone Vector", names.vector, "vec3");
    function.spawn.Store(call, "Cone Normal", names.normal, "vec3");
    function.spawn.Store(call, "Cone Tangent", names.tangent, "vec3");
}

// golden 경우 모음이다: Add로 경우를 모으고 ConeBatchCapacity개가 차거나 소멸할 때 한 시스템
// (호출 노드 경우마다 하나 — 결정성 모드)으로 컴파일·실행해 모든 경우를 비교한다.
//
// 사용 예:
//   ConeBatch batch;
//   batch.Add(test); // 여러 번
//   // 소멸에서 남은 경우를 확인한다.
struct ConeBatch {
    ConeBatch() = default;
    ConeBatch(const ConeBatch&) = delete;
    ConeBatch& operator=(const ConeBatch&) = delete;

    ~ConeBatch() noexcept {
        Flush();
    }

    void Add(const ConeCase& test) noexcept {
        // golden은 결정성 모드만 모은다(성질 시험은 ConePropertyCheck).
        CHECK(test.fixedSeed);
        cases[count++] = test;
        if (count == ConeBatchCapacity) {
            Flush();
        }
    }

    void Flush() noexcept {
        if (count == 0) {
            return;
        }

        ConeExpected expected[ConeBatchCapacity];
        BenchWithProbes(
            true,
            [&](BenchFunctionEmitter& function) {
                for (usize index = 0; index < count; ++index) {
                    ConeCall(function, cases[index], NamesAt(index));
                }
            },
            [&](FunctionProbes& probes) {
                int32 counterBase = 0;
                for (usize index = 0; index < count; ++index) {
                    expected[index] = ConeExpectedOf(cases[index], counterBase, probes);
                    counterBase += cases[index].random ? ConeRandomCalls : 0;
                }
            },
            [&](BenchExecution& run) {
                for (usize index = 0; index < count; ++index) {
                    const ConeNames names = NamesAt(index);
                    CHECK(BenchFloatsAre(run, names.vector, expected[index].vector.v, VmVector3));
                    CHECK(BenchFloatsAre(run, names.normal, expected[index].normal.v, VmVector3));
                    CHECK(BenchFloatsAre(run, names.tangent, expected[index].tangent.v, VmVector3));
                }
            });
        count = 0;
    }

private:
    ConeNames NamesAt(usize index) const noexcept {
        return ConeNames{callNames[index], vectorNames[index], normalNames[index],
                         tangentNames[index]};
    }

    ConeCase cases[ConeBatchCapacity];
    usize count = 0;
    const BenchNumberedNames<ConeBatchCapacity> callNames{ConeCallName};
    const BenchNumberedNames<ConeBatchCapacity> vectorNames{ConeVectorName};
    const BenchNumberedNames<ConeBatchCapacity> normalNames{ConeNormalName};
    const BenchNumberedNames<ConeBatchCapacity> tangentNames{ConeTangentName};
};

// Angle Input 단위마다 같은 뜻의 입력이다(Angle 14°·Radial 300°에 가까운 값).
ConeCase ConeUnitCase(int32 angleInput) noexcept {
    constexpr float angles[ConeAngleUnits] = {14.0f, 0.04f, 0.25f};
    constexpr float radials[ConeAngleUnits] = {300.0f, 0.8f, 5.0f};
    ConeCase test;
    test.angleInput = angleInput;
    test.angle = angles[angleInput];
    test.radial = radials[angleInput];
    test.inner = 4.0f;
    test.distribution = 0.5f;
    test.seed = 7;
    test.axis = VmVec3{{1.0f, 2.0f, 2.0f}};
    return test;
}

float ConeAbs(float value) noexcept {
    return value < 0.0f ? -value : value;
}

float ConeLength(const float* value) noexcept {
    return platform::PlatformMath::Sqrt(value[0] * value[0] + value[1] * value[1] +
                                        value[2] * value[2]);
}

// 성질 시험 한 경우다: halfAngle·innerHalf는 도, axis는 단위 축.
struct ConeProperty {
    ConeCase call;
    float halfAngle = 7.0f;
    float innerHalf = 0.0f;
    VmVec3 axis = ConeUnitZ;
};

// 무작위 모드(Simulation Defaults — VM 난수)로 많은 행을 돌려 성질을 본다(평평한 끝 거짓).
void ConePropertyCheck(const ConeProperty& test) noexcept {
    BenchFunctionEmitter function;
    ConeCall(function, test.call,
             ConeNames{ConeCallName, ConeVectorName, ConeNormalName, ConeTangentName});
    BenchFunctionCompile compiled(function, false);
    REQUIRE(compiled.Clean());
    const PlumeCompiledSystemData& data = compiled.compiled.data;
    const PlumeCompiledEmitterData& emitter = BenchFirstEmitter(data);
    BenchSystemRun system(data, BenchValues);
    pct::DataRun spawn(emitter.particleSpawn, emitter.particleLayout, ConePropertyRows);
    pct::DataRunFill(spawn, data, &system.update, BenchValues);
    spawn.data.randomSeed = ConePropertySeed;
    spawn.Execute();

    const float cosOuter = platform::PlatformMath::Cos(test.halfAngle * ConeDegreesToRadians);
    const float cosInner = platform::PlatformMath::Cos(test.innerHalf * ConeDegreesToRadians);
    const float minimum =
        platform::PlatformMath::Pow(VmMax(test.call.distribution, 0.0f), ConeCubeRootExponent);
    bool angles = true;
    bool lengths = true;
    bool perpendicular = true;
    bool varied = false;
    float first[VmVector3] = {};
    for (usize row = 0; row < ConePropertyRows; ++row) {
        float vector[VmVector3] = {};
        float normal[VmVector3] = {};
        float tangent[VmVector3] = {};
        for (uint32 axis = 0; axis < VmVector3; ++axis) {
            vector[axis] = spawn.OutFloat(ConeVectorName, axis, row);
            normal[axis] = spawn.OutFloat(ConeNormalName, axis, row);
            tangent[axis] = spawn.OutFloat(ConeTangentName, axis, row);
        }

        if (row == 0) {
            for (usize axis = 0; axis < VmVector3; ++axis) {
                first[axis] = vector[axis];
            }
        } else {
            varied = varied || pct::FloatBits(vector[0]) != pct::FloatBits(first[0]);
        }

        // Cone Normal과 축의 각은 반각 이하, InnerAngle이 있으면 안쪽 반각 이상이다.
        const float along =
            normal[0] * test.axis.v[0] + normal[1] * test.axis.v[1] + normal[2] * test.axis.v[2];
        angles = angles && along >= cosOuter - ConePropertyTolerance &&
                 along <= cosInner + ConePropertyTolerance;
        // 길이는 [d^(1/3) · Scale, Scale](Cone Distribution 1이면 Scale)이다.
        const float length = ConeLength(vector);
        lengths = lengths && length <= test.call.scale * (1.0f + ConePropertyTolerance) &&
                  length >= test.call.scale * (minimum - ConePropertyTolerance);
        const float dot = tangent[0] * normal[0] + tangent[1] * normal[1] + tangent[2] * normal[2];
        perpendicular = perpendicular && ConeAbs(dot) <= ConePropertyTolerance;
    }

    CHECK(angles);
    CHECK(lengths);
    CHECK(perpendicular);
    CHECK(varied);
}

} // namespace

// static 조합 24개 golden(무작위는 결정성 모드 — 호출 셋이 같은 Seed를 쓴다).
TEST(PlumeCook_ConeSphereStaticCombinations) {
    ConeBatch batch;
    for (int32 angleInput = 0; angleInput < ConeAngleUnits; ++angleInput) {
        for (const bool random : {false, true}) {
            for (const bool endcaps : {false, true}) {
                for (const bool rotation : {false, true}) {
                    ConeCase test = ConeUnitCase(angleInput);
                    test.random = random;
                    test.endcaps = endcaps;
                    test.rotation = rotation;
                    batch.Add(test);
                }
            }
        }
    }
}

// 범위 밖 입력: Radial Angle > 360·< 0(Clamp), Cone Distribution < 0(max 0), InnerAngle > Angle
// (무작위 범위 min > max), Cone Distribution 1(세제곱근 없이 d).
TEST(PlumeCook_ConeSphereOutOfRange) {
    ConeBatch batch;
    for (const bool random : {false, true}) {
        ConeCase wide = ConeUnitCase(ConeDegrees);
        wide.random = random;
        wide.radial = 450.0f;
        batch.Add(wide);

        ConeCase negative = wide;
        negative.radial = -90.0f;
        batch.Add(negative);

        ConeCase distribution = wide;
        distribution.radial = 360.0f;
        distribution.distribution = -0.5f;
        batch.Add(distribution);

        ConeCase inner = distribution;
        inner.distribution = 1.0f;
        inner.inner = 30.0f;
        batch.Add(inner);
    }
}

// Enable Cone Axis Rotation 참: 축 0(Direction And Length Safe fallback (1, 0, 0)), 단위가 아닌 축,
// 축과 반대 방향(−Z).
TEST(PlumeCook_ConeSphereAxis) {
    constexpr VmVec3 axes[] = {{{0.0f, 0.0f, 0.0f}}, {{0.0f, 3.0f, 4.0f}}, {{0.0f, 0.0f, -1.0f}}};
    ConeBatch batch;
    for (const VmVec3& axis : axes) {
        for (const bool random : {false, true}) {
            ConeCase test = ConeUnitCase(ConeDegrees);
            test.rotation = true;
            test.random = random;
            test.axis = axis;
            batch.Add(test);
        }
    }
}

// 결정성 모드: Seed가 다르면 무작위 호출 셋의 값이 바뀌고(golden), 기본 Seed 0도 golden이다.
// Seed마다 따로 컴파일한다(호출 번호가 같고 Seed만 다르다 — 24.41절).
TEST(PlumeCook_ConeSphereSeeds) {
    for (const int32 seed : {0, 7, -12345}) {
        ConeBatch batch;
        ConeCase test = ConeUnitCase(ConeDegrees);
        test.random = true;
        test.seed = seed;
        batch.Add(test);
    }
}

// 무작위 모드 성질(많은 행): 기본 입력(반각 7°, 길이 = Scale), InnerAngle(3° ≤ 각 ≤ 20°),
// Cone Distribution 0.3(길이 범위), 축 돌리기(단위 축 (0, 0.6, 0.8) 둘레), 축 0(Direction And
// Length Safe fallback이라 (1, 0, 0) 둘레 — PUD99 분해를 golden과 다른 길로 본다). Tangent ⟂
// Normal.
TEST(PlumeCook_ConeSphereProperties) {
    ConeProperty basic;
    basic.call.random = true;
    basic.call.fixedSeed = false;
    ConePropertyCheck(basic);

    ConeProperty inner = basic;
    inner.call.angle = 40.0f;
    inner.call.inner = 6.0f;
    inner.halfAngle = 20.0f;
    inner.innerHalf = 3.0f;
    ConePropertyCheck(inner);

    ConeProperty distribution = basic;
    distribution.call.distribution = 0.3f;
    ConePropertyCheck(distribution);

    ConeProperty rotated = basic;
    rotated.call.rotation = true;
    rotated.call.axis = VmVec3{{0.0f, 3.0f, 4.0f}};
    rotated.axis = VmVec3{{0.0f, 0.6f, 0.8f}};
    ConePropertyCheck(rotated);

    ConeProperty fallback = basic;
    fallback.call.rotation = true;
    fallback.call.axis = VmVec3{{0.0f, 0.0f, 0.0f}};
    fallback.axis = ConeUnitX;
    ConePropertyCheck(fallback);
}

} // namespace rocks::plume_cook_test
