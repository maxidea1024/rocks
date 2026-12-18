#pragma once

#include "PlumeFunctionBench.h"

#include <Base/NumericLimits.h>
#include <Platform/Memory.h>

// Shape Location 라이브러리 함수 기대값이다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.18-ShapeLocation.ko.md "PU4f2e 함수 아홉" 식, UE 그래프 차례 — sin·cos는 probe bit, seed
// 난수는 기준 구현, 나머지는 VM 규칙 7.12절). 함수 시험과 Random Point In Box 시험이 같이 쓴다.
namespace rocks::plume_cook_test {

// ---- VM 규칙 연산 ----

inline constexpr uint32 ShapeSignBit = 0x80000000u;
inline constexpr uint32 ShapeMagnitudeBits = 0x7FFFFFFFu;
// VM round의 2²³ 더하고 빼기 문턱이다(이보다 큰 값은 이미 정수).
inline constexpr float ShapeRoundMagic = 8388608.0f;

// abs: 부호 bit를 지운다(−0 → 0).
inline float ShapeAbs(float value) noexcept {
    return platform::BitCast<float>(platform::BitCast<uint32>(value) & ShapeMagnitudeBits);
}

// round: |a| < 2²³이면 (|a| + 2²³) − 2²³에 a의 부호 bit, 아니면 a(짝수 쪽 반올림 — VM RoundF).
inline float ShapeRound(float value) noexcept {
    const float magnitude = ShapeAbs(value);
    if (!(magnitude < ShapeRoundMagic)) {
        return value;
    }

    const float raised = magnitude + ShapeRoundMagic;
    const float rounded = raised - ShapeRoundMagic;
    return platform::BitCast<float>(platform::BitCast<uint32>(rounded) |
                                    (platform::BitCast<uint32>(value) & ShapeSignBit));
}

// 정수 나눗셈: 0으로 나누면 0, INT_MIN ÷ −1은 INT_MAX(VM DivideInt).
inline int32 ShapeDivideInt(int32 a, int32 b) noexcept {
    if (b == 0) {
        return 0;
    }

    if (b == -1 && a == NumericLimits<int32>::Min()) {
        return NumericLimits<int32>::Max();
    }

    return a / b;
}

// lerp: b × c + a × (1 − c)(VM Lerp 차례).
inline float ShapeLerp(float a, float b, float c) noexcept {
    const float right = b * c;
    const float rest = 1.0f - c;
    const float left = a * rest;
    return right + left;
}

// mad: a × b + c(반올림 두 번).
inline float ShapeMadd(float a, float b, float c) noexcept {
    const float product = a * b;
    return product + c;
}

inline VmVec3 ShapeMul(const VmVec3& a, const VmVec3& b) noexcept {
    VmVec3 out;
    for (usize axis = 0; axis < VmVector3; ++axis) {
        out.v[axis] = a.v[axis] * b.v[axis];
    }

    return out;
}

// ---- Isolate Longest Vector Component ----

inline constexpr VmVec3 ShapeOnes{{1.0f, 1.0f, 1.0f}};
inline constexpr VmVec3 ShapeAxisX{{1.0f, 0.0f, 0.0f}};
inline constexpr VmVec3 ShapeAxisY{{0.0f, 1.0f, 0.0f}};
inline constexpr VmVec3 ShapeAxisZ{{0.0f, 0.0f, 1.0f}};

// Result = Vector × (mx × my × mz): 성분 i의 크기가 다른 둘보다 엄격히 크면 mi는 i축 단위 벡터,
// 아니면 (1, 1, 1)이다(곱 차례 (mx × my) × mz, 그다음 Vector × 그 값).
inline VmVec3 ShapeIsolateOf(const VmVec3& vector) noexcept {
    const float x = ShapeAbs(vector.v[0]);
    const float y = ShapeAbs(vector.v[1]);
    const float z = ShapeAbs(vector.v[2]);
    const VmVec3 mx = x > y && x > z ? ShapeAxisX : ShapeOnes;
    const VmVec3 my = y > x && y > z ? ShapeAxisY : ShapeOnes;
    const VmVec3 mz = z > x && z > y ? ShapeAxisZ : ShapeOnes;
    return ShapeMul(vector, ShapeMul(ShapeMul(mx, my), mz));
}

// ---- Normalized Execution Index ----

// 행 row의 값: n = max(ExecutionCount, 1), 나눌 수 = (n ≠ 1 그리고 Includes One)이면 n + (−1),
// 아니면 n, 결과 = float(row) ÷ float(나눌 수)(보호된 나눗셈).
inline float ShapeNormalizedIndexOf(int32 executionCount, bool includesOne, int32 row) noexcept {
    const int32 count = executionCount > 1 ? executionCount : 1;
    const int32 divisor = count != 1 && includesOne ? count + -1 : count;
    return VmDiv(static_cast<float>(row), static_cast<float>(divisor));
}

// ---- Remap Range ----

// t = (Value − Input Min) ÷ (Input Max − Input Min), Clamp Results면 clamp(t, 0, 1),
// 결과 = lerp(Output Min, Output Max, t).
inline float ShapeRemapOf(float value, float inputMin, float inputMax, float outputMin,
                          float outputMax, bool clamp) noexcept {
    const float numerator = value - inputMin;
    const float denominator = inputMax - inputMin;
    float t = VmDiv(numerator, denominator);
    if (clamp) {
        t = VmClamp(t, 0.0f, 1.0f);
    }

    return ShapeLerp(outputMin, outputMax, t);
}

// int 일반 수치: 정수 뺄셈·나눗셈 뒤 Clamp의 float 핀(Min 0·Max 1)이 Largest라 float로 바뀌고,
// Lerp도 float다(Clamp Results 참 — 6.12.18절 시험).
inline float ShapeRemapIntOf(int32 value, int32 inputMin, int32 inputMax, int32 outputMin,
                             int32 outputMax) noexcept {
    const int32 t = ShapeDivideInt(value - inputMin, inputMax - inputMin);
    const float clamped = VmClamp(static_cast<float>(t), 0.0f, 1.0f);
    return ShapeLerp(static_cast<float>(outputMin), static_cast<float>(outputMax), clamped);
}

// Clamp Results 거짓 int 판이다: Lerp는 실수로 계산하고(int 꼴 없음) int 출력은 f2i(0 쪽 자름)다.
inline int32 ShapeRemapIntUnclampedOf(int32 value, int32 inputMin, int32 inputMax, int32 outputMin,
                                      int32 outputMax) noexcept {
    const int32 t = ShapeDivideInt(value - inputMin, inputMax - inputMin);
    return static_cast<int32>(ShapeLerp(static_cast<float>(outputMin),
                                        static_cast<float>(outputMax), static_cast<float>(t)));
}

// ---- Spherical To Cartesian Coordinates ----

struct ShapeSphericalCase {
    float azimuth = 0.0f;
    float polar = 0.0f;
    bool radians = false;
    bool polarForm = false;
};

// c·s는 Use Radians As Input이면 Cosine·Sine(Radians), 아니면 주기 1 Cosine·Sine이다. 기본 꼴은
// (c(p) × c(a), c(p) × s(a), s(p)), 극좌표 꼴은 (c(p) × s(a), s(p) × s(a), c(a))다.
inline VmVec3 ShapeSphericalOf(const ShapeSphericalCase& test, FunctionProbes& probes) noexcept {
    const float cosA =
        test.radians ? probes.CosineRadians(test.azimuth) : probes.CosinePeriodOne(test.azimuth);
    const float sinA =
        test.radians ? probes.SineRadians(test.azimuth) : probes.SinePeriodOne(test.azimuth);
    const float cosP =
        test.radians ? probes.CosineRadians(test.polar) : probes.CosinePeriodOne(test.polar);
    const float sinP =
        test.radians ? probes.SineRadians(test.polar) : probes.SinePeriodOne(test.polar);
    if (test.polarForm) {
        return VmVec3{{cosP * sinA, sinP * sinA, cosA}};
    }

    return VmVec3{{cosP * cosA, cosP * sinA, sinP}};
}

// ---- Polar To Cartesian Coordinates ----

struct ShapePolarExpected {
    float x = 0.0f;
    float y = 0.0f;
    float dx = 0.0f;
    float dy = 0.0f;
};

// X = Radius × cos(θ, Period), Y = Radius × sin(θ, Period), dX = sin × (−1), dY = cos(XY·dXdY는 그
// 둘을 묶은 vec2).
inline ShapePolarExpected ShapePolarOf(float theta, float radius, float period,
                                       FunctionProbes& probes) noexcept {
    const float cosine = probes.CosinePeriod(theta, period);
    const float sine = probes.SinePeriod(theta, period);
    ShapePolarExpected out;
    out.x = radius * cosine;
    out.y = radius * sine;
    out.dx = sine * -1.0f;
    out.dy = cosine;
    return out;
}

// ---- Rotate Vector 2D ----

// (x × cos − y × sin, x × sin + y × cos)(주기 1).
inline void ShapeRotate2DOf(const float* vector, float angle, FunctionProbes& probes,
                            float* out) noexcept {
    const float sine = probes.SinePeriodOne(angle);
    const float cosine = probes.CosinePeriodOne(angle);
    const float xCos = vector[0] * cosine;
    const float ySin = vector[1] * sine;
    const float xSin = vector[0] * sine;
    const float yCos = vector[1] * cosine;
    out[0] = xCos - ySin;
    out[1] = xSin + yCos;
}

// ---- Parametric Torus·Torus Knot ----

struct ShapeTorusExpected {
    VmVec3 vector;
    VmVec3 tangent;
    VmVec3 bitangent;
    VmVec3 normal;
};

inline constexpr float ShapeTwo = 2.0f;

// 토러스(a = Handle Radius, c = Large Radius, 주기 1 각 U·V): 코드 노드 식 차례다.
inline ShapeTorusExpected ShapeTorusOf(float handle, float large, float u, float v,
                                       FunctionProbes& probes) noexcept {
    const float cosU = probes.CosinePeriodOne(u);
    const float sinU = probes.SinePeriodOne(u);
    const float cosV = probes.CosinePeriodOne(v);
    const float sinV = probes.SinePeriodOne(v);
    const float aCosV = handle * cosV;
    const float ring = large + aCosV;
    ShapeTorusExpected out;
    out.vector = VmVec3{{ring * cosU, ring * sinU, handle * sinV}};
    out.tangent = VmVec3{{-sinU, cosU, 0.0f}};
    out.bitangent = VmVec3{{-sinV * cosU, -sinV * sinU, cosV}};
    out.normal = VmCross(out.tangent, out.bitangent);
    return out;
}

// 토러스 매듭(q = Helix Loops, p = Ring Loops — int, t = Position): u = q × t, v = p × t(int ×
// float Mul — float), 코드 노드의 1·2차 미분 식 차례다(int 피연산자는 float로 바뀐다 — PUD76).
inline ShapeTorusExpected ShapeTorusKnotOf(float a, float c, int32 q, int32 p, float t,
                                           FunctionProbes& probes) noexcept {
    const float qf = static_cast<float>(q);
    const float pf = static_cast<float>(p);
    const float u = qf * t;
    const float v = pf * t;
    const float cosU = probes.CosinePeriodOne(u);
    const float sinU = probes.SinePeriodOne(u);
    const float cosV = probes.CosinePeriodOne(v);
    const float sinV = probes.SinePeriodOne(v);

    ShapeTorusExpected out;
    const float aCosV = a * cosV;
    const float ring = c + aCosV;
    out.vector = VmVec3{{ring * cosU, ring * sinU, a * sinV}};

    // 1차 미분.
    const float psq = static_cast<float>(p * p);
    const float qsq = static_cast<float>(q * q);
    const float ringAgain = aCosV + c;
    const float ap = a * pf;
    const float apSinV = ap * sinV;
    const float negQ = static_cast<float>(-q);
    const float tx0 = negQ * ringAgain;
    const float tx1 = tx0 * sinU;
    const float tx2 = apSinV * cosU;
    const float ty0 = qf * ringAgain;
    const float ty1 = ty0 * cosU;
    const float ty2 = apSinV * sinU;
    out.tangent = VmNormalize(VmVec3{{tx1 - tx2, ty1 - ty2, ap * cosV}});

    // 2차 미분의 음수.
    const float apq = ap * qf;
    const float apqSinV = apq * sinV;
    const float aQsq = a * qsq;
    const float aPsq = a * psq;
    const float cQsq = c * qsq;
    const float nx0 = ShapeTwo * apqSinV;
    const float nx1 = nx0 * sinU;
    const float negAQsq = -aQsq;
    const float nx2 = negAQsq - aPsq;
    const float nx3 = nx2 * cosV;
    const float nx4 = nx3 - cQsq;
    const float nx5 = nx4 * cosU;
    const float nx = -(nx1 + nx5);
    const float ny0 = aQsq + aPsq;
    const float ny1 = ny0 * cosV;
    const float ny2 = ny1 + cQsq;
    const float ny3 = -ny2;
    const float ny4 = ny3 * sinU;
    const float ny5 = ShapeTwo * apqSinV;
    const float ny6 = ny5 * cosU;
    const float ny = -(ny4 - ny6);
    const float negAPsq = -aPsq;
    const float nz = -(negAPsq * sinV);
    out.normal = VmNormalize(VmVec3{{nx, ny, nz}});
    out.bitangent = VmCross(out.normal, out.tangent);
    return out;
}

// ---- Random Point In Box ----

// 호출 하나가 쓰는 seed 난수 호출 수다(겉면: vec4 Range n·Float n + 1, 부피: vec3 Range 하나).
inline constexpr int32 BoxSurfaceCalls = 2;
inline constexpr int32 BoxVolumeCalls = 1;
inline constexpr float BoxHalf = 0.5f;
inline constexpr float BoxTwo = 2.0f;
inline constexpr float BoxMinusOne = -1.0f;
// 부피 Tangent 축 고르기 문턱 0.999의 bit다(UE Op 핀 값).
inline constexpr uint32 BoxUpThresholdBits = 0x3F7FBE77u;
// Box 시험 틀의 Engine.System.TickCount·Emitter.RandomSeed(묶음 seed G) 값이다. 0이 아니고 서로
// 달라 Every Frame·Override Seed 거짓이 다른 0 상수나 다른 seed에 이어지면 값이 갈린다.
inline constexpr int32 BoxTickCount = 0x2F1;
inline constexpr int32 BoxEmitterSeed = 0x1D3;

// 함수 호출 한 경우다(UE 기본값: Size (100, 100, 100), Surface Thickness 50, Seed 0, Midpoint
// (0.5, 0.5, 0.5), Surface Only 거짓). 무작위 static은 결정성이고, 06.12.15절 r(X)대로 seed 값
// k = Override Seed ? Seed : G(Emitter.RandomSeed)일 때 Fixed Random Seed 참이면 seed 셋 (k, 0, 0),
// 거짓이면 (UniqueID = 행 번호, Spawn Only면 Translator.CallID·Every Frame이면
// Engine.System.TickCount, k)다. Box는 static 넷을 안쪽 호출에 그대로 전파하므로 생성 단계 Every
// Frame도 TickCount다(UnitVector 바깥 그래프의 생성 단계 CallID 규칙과 다르다 — 06.12.15절).
struct BoxCase {
    VmVec3 size{{100.0f, 100.0f, 100.0f}};
    float thickness = 50.0f;
    int32 seed = 0;
    VmVec3 midpoint{{0.5f, 0.5f, 0.5f}};
    bool surface = false;
    bool fixedSeed = true;
    bool everyFrame = false;
    bool overrideSeed = true;
};

struct BoxExpected {
    VmVec3 output;
    VmVec3 normal;
    VmVec3 tangent;
    // 겉면 판 번호(0 위아래·1 옆 y·2 옆 x — 부피는 −1)다.
    int32 slab = -1;
};

inline int32 BoxCalls(const BoxCase& test) noexcept {
    return test.surface ? BoxSurfaceCalls : BoxVolumeCalls;
}

// 결정성 모드 seed 난수(폭 width, Min 0·Max max) 성분들이다: 0 + r × (max − 0).
inline void BoxRandom(const BoxCase& test, int32 counter, int32 callId, usize row, usize width,
                      const float* max, float* out) noexcept {
    RandomSeeds seeds;
    seeds.counter = counter;
    const int32 seed = test.overrideSeed ? test.seed : BoxEmitterSeed;
    if (test.fixedSeed) {
        seeds.s1 = seed;
    } else {
        seeds.s1 = static_cast<int32>(row);
        seeds.s2 = test.everyFrame
                       ? BoxTickCount
                       : RandomCallId(plume_compiler_test::SystemEmitterA,
                                      PlumeScriptRole::ParticleSpawn, static_cast<uint32>(callId));
        seeds.s3 = seed;
    }

    float lanes[RandomLanes] = {};
    RandomReference(seeds.s1, seeds.s2, seeds.s3, seeds.counter, width, lanes);
    for (usize lane = 0; lane < width; ++lane) {
        const float range = max[lane] - 0.0f;
        const float scaled = lanes[lane] * range;
        out[lane] = 0.0f + scaled;
    }
}

// Translator.CallID를 읽는 호출인가(Fixed 거짓·Spawn Only — 읽기 차례 n은 이 호출만 센다. Fixed
// 참·Every Frame 호출은 seed 호출 번호만 쓴다).
inline bool BoxReadsCallId(const BoxCase& test) noexcept {
    return !test.fixedSeed && !test.everyFrame;
}

// 06.12.18절 식을 그래프 차례대로 계산한다(행 row). counterBase는 같은 시스템 앞 경우들이 쓴 호출
// 번호 수, callIdBase는 앞 경우들의 Translator.CallID 읽기 수, swapCounters는 겉면 두 호출 번호를
// 바꾼 기대값(시험 민감도 확인 — 실제와 달라야 한다).
inline BoxExpected BoxExpectedOf(const BoxCase& test, int32 counterBase, usize row = 0,
                                 bool swapCounters = false, int32 callIdBase = 0) noexcept {
    const VmVec3& size = test.size;
    VmVec3 point;
    BoxExpected out;
    if (test.surface) {
        const int32 rangeCounter = counterBase + (swapCounters ? 2 : 1);
        const int32 floatCounter = counterBase + (swapCounters ? 1 : 2);
        const float ones[VmVector4] = {1.0f, 1.0f, 1.0f, 1.0f};
        float picked[VmVector4] = {};
        BoxRandom(test, rangeCounter, callIdBase + rangeCounter - counterBase - 1, row, VmVector4,
                  ones, picked);
        const float random = ShapeRound(picked[0]);

        // 코드 노드: 넓이 셋과 판 위치·크기 셋.
        const float thickness = test.thickness;
        const float twoT = BoxTwo * thickness;
        const float innerZ = size.v[2] - twoT;
        const float innerY = size.v[1] - twoT;
        const float a1 = size.v[0] * size.v[1];
        const float a2 = size.v[0] * innerZ;
        const float a3 = innerY * innerZ;
        const VmVec3 positions[3] = {{{0.0f, 0.0f, random * (size.v[2] - thickness)}},
                                     {{0.0f, random * (size.v[1] - thickness), thickness}},
                                     {{random * (size.v[0] - thickness), thickness, thickness}}};
        const VmVec3 sizes[3] = {{{size.v[0], size.v[1], thickness}},
                                 {{size.v[0], thickness, innerZ}},
                                 {{thickness, innerY, innerZ}}};

        const float firstTwo = a1 + a2;
        const float total = firstTwo + a3;
        float r = 0.0f;
        BoxRandom(test, floatCounter, callIdBase + floatCounter - counterBase - 1, row, 1, &total,
                  &r);
        out.slab = r < a1 ? 0 : (r < firstTwo ? 1 : 2);
        for (usize axis = 0; axis < VmVector3; ++axis) {
            point.v[axis] =
                ShapeMadd(sizes[out.slab].v[axis], picked[axis + 1], positions[out.slab].v[axis]);
        }

        // Normal: 판 축의 ±(점 성분 > Size × 0.5면 +), Tangent: Normal × (0,1,0)(판 0)·(0,0,1).
        const usize axes[3] = {2, 1, 0};
        const usize normalAxis = axes[out.slab];
        const float half = size.v[normalAxis] * BoxHalf;
        out.normal = VmVec3{{0.0f, 0.0f, 0.0f}};
        out.normal.v[normalAxis] = half < point.v[normalAxis] ? 1.0f : -1.0f;
        out.tangent = VmCross(out.normal, out.slab == 0 ? ShapeAxisY : ShapeAxisZ);
    } else {
        BoxRandom(test, counterBase + 1, callIdBase, row, VmVector3, size.v, point.v);
        VmVec3 centered;
        for (usize axis = 0; axis < VmVector3; ++axis) {
            const float ratio = VmDiv(point.v[axis], size.v[axis]);
            centered.v[axis] = ShapeMadd(ratio, BoxTwo, BoxMinusOne);
        }

        out.normal = ShapeIsolateOf(centered);
        const float up = ShapeAbs(VmDot(out.normal.v, ShapeAxisZ.v, VmVector3));
        const float threshold = platform::BitCast<float>(BoxUpThresholdBits);
        out.tangent = VmCross(out.normal, up < threshold ? ShapeAxisY : ShapeAxisZ);
    }

    for (usize axis = 0; axis < VmVector3; ++axis) {
        out.output.v[axis] = ShapeMadd(size.v[axis], -test.midpoint.v[axis], point.v[axis]);
    }

    return out;
}

} // namespace rocks::plume_cook_test
