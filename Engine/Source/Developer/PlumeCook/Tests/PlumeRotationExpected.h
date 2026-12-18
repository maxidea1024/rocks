#pragma once

#include "PlumeModuleBench.h"

#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <Plume/PlumeLibraryEnums.h>

// 회전 라이브러리 함수 기대값이다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.15-ParticleSpawnModules.ko.md "PU4f2b2 회전 함수" 식 — VM 규칙(7.12절)으로 UE 그래프와 같은
// 차례로 계산한 bit). 회전 함수 시험(PlumeRotationFunctionTests.cpp)과 Add Velocity 시험이 같이
// 쓴다. sin·cos는 RotTrig가 probe bit를 받는다(PUD104): 한 번 계산해 각을 모으고, probe 값을 담은
// 뒤 다시 계산한다.
namespace rocks::plume_cook_test {

inline constexpr usize RotComponents3 = 3;
inline constexpr usize RotComponents4 = 4;
inline constexpr usize RotSide = 4;
inline constexpr usize RotMatrixComponents = RotSide * RotSide;
inline constexpr int32 RotTrue = -1;
// VM rsq·rcp·sqrt·나눗셈의 0 보호 문턱이다(7.12절).
inline constexpr float RotGuard = 1.0e-8f;
// UE 셰이더 PI와 도 단위 배율(번역기 낮추기와 같은 float 계산)이다.
inline constexpr float RotPi = 3.1415926535897932f;
inline constexpr float RotDegreesToRadians = RotPi / 180.0f;
inline constexpr float RotRadiansToDegrees = 180.0f / RotPi;
inline constexpr float RotFullTurn = 360.0f;
// XYZ Rotation To Quaternion 코드의 ModulationValue(3.1415927)다.
inline constexpr float RotModulation = 3.1415927f;
// Find Quat Between 코드의 1e-6f다.
inline constexpr float RotBetweenEpsilon = 1.0e-6f;
// Direction And Length Safe 기본 문턱 1e−5의 bit다.
inline constexpr uint32 RotThresholdBits = 0x3727C5ACu;
// UE 의미 고정 시험의 허용 오차(상대, 1보다 작은 값은 절대)다.
inline constexpr float RotMeaningTolerance = 1.0e-6f;
// float 부호 bit를 지우는 mask다(VM abs).
inline constexpr uint32 RotMagnitudeMask = 0x7fffffffu;
// Multiply Quaternion의 A.x·A.y·A.z 곱 단계 수다.
inline constexpr usize RotProductSteps = 3;
// probe로 얻는 각 수의 상한이다(한 시스템).
inline constexpr usize RotMaxAngles = 8;
inline constexpr StringView RotSineNames[RotMaxAngles] = {
    "Particles.Sine0", "Particles.Sine1", "Particles.Sine2", "Particles.Sine3",
    "Particles.Sine4", "Particles.Sine5", "Particles.Sine6", "Particles.Sine7"};
inline constexpr StringView RotCosineNames[RotMaxAngles] = {
    "Particles.Cosine0", "Particles.Cosine1", "Particles.Cosine2", "Particles.Cosine3",
    "Particles.Cosine4", "Particles.Cosine5", "Particles.Cosine6", "Particles.Cosine7"};

inline constexpr int32 RotSimulation = 0;
inline constexpr int32 RotWorld = 1;
inline constexpr int32 RotLocal = 2;
// ENiagaraCoordinateSpace 밖 값이다(Select는 첫 경우, Transform Base는 어느 비교에도 맞지 않음).
inline constexpr int32 RotSpaceOutOfRange = 3;

inline constexpr int32 RotDegrees = 0;
inline constexpr int32 RotNormalized = 1;
inline constexpr int32 RotRadians = 2;
inline constexpr int32 RotAngleUnits = 3;

// ENiagara_RotationMode 값이다.
inline constexpr int32 RotModeDefault = 0;
inline constexpr int32 RotModeAxisAngle = 1;
inline constexpr int32 RotModeYawPitchRoll = 2;
inline constexpr int32 RotModeQuaternion = 3;
inline constexpr int32 RotModeMatrix = 4;
inline constexpr int32 RotModeNone = 5;
inline constexpr int32 RotModeCount = 6;

// Axis Angle To Quaternion 시험 경우 수(정규화·그대로·저장 값 없음)와 저장 값을 넣는 앞 경우 수다.
inline constexpr usize RotAxisAngleCases = 3;
inline constexpr usize RotAxisAngleStored = 2;

struct RotVec {
    float v[RotComponents3] = {};
};

struct RotQuat {
    float v[RotComponents4] = {};
};

struct RotMatrix {
    float m[RotMatrixComponents] = {};

    float At(usize row, usize column) const noexcept {
        return m[row * RotSide + column];
    }
};

inline constexpr RotQuat RotIdentity{{0.0f, 0.0f, 0.0f, 1.0f}};

// ---- VM 규칙 연산(7.12절) ----

inline float RotDiv(float a, float b) noexcept {
    const float magnitude = b < 0.0f ? -b : b;
    return magnitude > RotGuard ? a / b : 0.0f;
}

inline float RotRsq(float value) noexcept {
    return value > RotGuard ? 1.0f / platform::PlatformMath::Sqrt(value) : 0.0f;
}

inline float RotSqrt(float value) noexcept {
    return value > RotGuard ? platform::PlatformMath::Sqrt(value) : 0.0f;
}

inline float RotAbs(float value) noexcept {
    return platform::BitCast<float>(plume_compiler_test::FloatBits(value) & RotMagnitudeMask);
}

// 성분 k 순서 곱 뒤 더하기다(mad는 반올림 두 번).
inline float RotDot(const float* left, const float* right, usize count) noexcept {
    float sum = left[0] * right[0];
    for (usize component = 1; component < count; ++component) {
        const float term = left[component] * right[component];
        sum = term + sum;
    }

    return sum;
}

inline RotVec RotCross(const RotVec& a, const RotVec& b) noexcept {
    RotVec out;
    for (usize axis = 0; axis < RotComponents3; ++axis) {
        const usize first = (axis + 1) % RotComponents3;
        const usize second = (axis + 2) % RotComponents3;
        const float left = a.v[first] * b.v[second];
        const float right = a.v[second] * b.v[first];
        out.v[axis] = left - right;
    }

    return out;
}

inline RotVec RotNormalize3(const RotVec& value) noexcept {
    const float inverse = RotRsq(RotDot(value.v, value.v, RotComponents3));
    RotVec out;
    for (usize component = 0; component < RotComponents3; ++component) {
        out.v[component] = value.v[component] * inverse;
    }

    return out;
}

inline RotQuat RotNormalize4(const RotQuat& value) noexcept {
    const float inverse = RotRsq(RotDot(value.v, value.v, RotComponents4));
    RotQuat out;
    for (usize component = 0; component < RotComponents4; ++component) {
        out.v[component] = value.v[component] * inverse;
    }

    return out;
}

// Matrix::TransformVector다: R[j] = V0 × M[0][j], R[j] = Vk × M[k][j] + R[j](k = 1, 2).
inline RotVec RotTransform(const RotMatrix& matrix, const RotVec& value) noexcept {
    RotVec out;
    for (usize column = 0; column < RotComponents3; ++column) {
        float sum = value.v[0] * matrix.At(0, column);
        for (usize row = 1; row < RotComponents3; ++row) {
            const float term = value.v[row] * matrix.At(row, column);
            sum = term + sum;
        }

        out.v[column] = sum;
    }

    return out;
}

// ---- sin·cos probe 표(PUD104) ----

// 모으기면 각을 적고 0을, 아니면 probe가 낸 VM bit를 돌려준다.
struct RotTrig {
    float Sine(float angle) noexcept {
        return Value(angle, true);
    }

    float Cosine(float angle) noexcept {
        return Value(angle, false);
    }

    float Value(float angle, bool sine) noexcept {
        for (usize index = 0; index < count; ++index) {
            if (plume_compiler_test::FloatBits(angles[index]) ==
                plume_compiler_test::FloatBits(angle)) {
                return collecting ? 0.0f : (sine ? sines[index] : cosines[index]);
            }
        }

        plume_compiler_test::Need(collecting && count < RotMaxAngles,
                                  "rotation trig angle was not collected");
        angles[count++] = angle;
        return 0.0f;
    }

    bool collecting = true;
    usize count = 0;
    float angles[RotMaxAngles] = {};
    float sines[RotMaxAngles] = {};
    float cosines[RotMaxAngles] = {};
};

// ---- 함수 기대값(06.12.15절 식, UE 차례) ----

inline float RotConvertAngle(float angle, int32 input, int32 output) noexcept {
    if (input == RotDegrees) {
        if (output == RotNormalized) {
            return RotDiv(angle, RotFullTurn);
        }

        return output == RotRadians ? RotDegreesToRadians * angle : angle;
    }

    if (input == RotNormalized) {
        const float degrees = angle * RotFullTurn;
        if (output == RotDegrees) {
            return degrees;
        }

        return output == RotRadians ? RotDegreesToRadians * degrees : angle;
    }

    const float degrees = RotRadiansToDegrees * angle;
    if (output == RotDegrees) {
        return degrees;
    }

    return output == RotNormalized ? RotDiv(degrees, RotFullTurn) : angle;
}

inline RotQuat RotAxisAngle(const RotQuat& axisAngle, bool normalize, RotTrig& trig) noexcept {
    RotVec axis{{axisAngle.v[0], axisAngle.v[1], axisAngle.v[2]}};
    if (normalize) {
        axis = RotNormalize3(axis);
    }

    const float half = RotDiv(axisAngle.v[3], 2.0f);
    const float sine = trig.Sine(half);
    const float cosine = trig.Cosine(half);
    return RotQuat{{axis.v[0] * sine, axis.v[1] * sine, axis.v[2] * sine, cosine}};
}

inline RotQuat RotBetween(const RotVec& from, const RotVec& to) noexcept {
    const float fromSquared = RotDot(from.v, from.v, RotComponents3);
    const float toSquared = RotDot(to.v, to.v, RotComponents3);
    const float product = fromSquared * toSquared;
    const float norm = RotSqrt(product);
    const float along = RotDot(from.v, to.v, RotComponents3);
    const float w = norm + along;
    const RotVec cross = RotCross(from, to);
    RotQuat result = RotAbs(from.v[0]) > RotAbs(from.v[1])
                         ? RotQuat{{-from.v[2], 0.0f, from.v[0], 0.0f}}
                         : RotQuat{{0.0f, -from.v[2], from.v[1], 0.0f}};
    const float limit = RotBetweenEpsilon * norm;
    if (w >= limit) {
        result = RotQuat{{cross.v[0], cross.v[1], cross.v[2], w}};
    }

    return norm < RotBetweenEpsilon ? RotIdentity : RotNormalize4(result);
}

inline RotQuat RotInvert(const RotQuat& value) noexcept {
    return RotQuat{{value.v[0] * 1.0f, value.v[1] * 1.0f, value.v[2] * 1.0f, value.v[3] * -1.0f}};
}

// Multiply Quaternion 코드(SIGN_MASK 차례)다.
inline RotQuat RotMultiply(const RotQuat& a, const RotQuat& b) noexcept {
    constexpr usize swizzles[RotProductSteps][RotComponents4] = {
        {3, 2, 1, 0}, {2, 3, 0, 1}, {1, 0, 3, 2}};
    constexpr float signs[RotProductSteps][RotComponents4] = {
        {1.0f, -1.0f, 1.0f, -1.0f}, {1.0f, 1.0f, -1.0f, -1.0f}, {-1.0f, 1.0f, 1.0f, -1.0f}};
    RotQuat result;
    for (usize component = 0; component < RotComponents4; ++component) {
        result.v[component] = a.v[3] * b.v[component];
    }

    for (usize step = 0; step < RotProductSteps; ++step) {
        for (usize component = 0; component < RotComponents4; ++component) {
            const float product = a.v[step] * b.v[swizzles[step][component]];
            const float flipped = product * signs[step][component];
            result.v[component] = flipped + result.v[component];
        }
    }

    return result;
}

// Multiply Vector With Quaternion이다: q(dot(q, V) × 2) + (w² − dot(q, q))V + cross(q, V)(w × 2).
inline RotVec RotRotate(const RotVec& vector, const RotQuat& quaternion) noexcept {
    const RotVec q{{quaternion.v[0], quaternion.v[1], quaternion.v[2]}};
    const float w = quaternion.v[3];
    const float twiceAlong = RotDot(q.v, vector.v, RotComponents3) * 2.0f;
    const float wSquared = w * w;
    const float scale = wSquared - RotDot(q.v, q.v, RotComponents3);
    const RotVec cross = RotCross(q, vector);
    const float twiceW = w * 2.0f;
    RotVec out;
    for (usize component = 0; component < RotComponents3; ++component) {
        const float first = q.v[component] * twiceAlong;
        const float second = scale * vector.v[component];
        const float sum = first + second;
        const float third = cross.v[component] * twiceW;
        out.v[component] = sum + third;
    }

    return out;
}

// Matrix To Quaternion(UE VM 판 — PUD102)이다. i = 2·1·0 가지는 코드 노드와 같은 차례다.
inline RotQuat RotMatrixQuaternion(const RotMatrix& m) noexcept {
    const float partial = m.At(0, 0) + m.At(1, 1);
    const float trace = partial + m.At(2, 2);
    RotQuat q;
    if (trace > 0.0f) {
        const float inverse = RotRsq(trace + 1.0f);
        q.v[3] = 0.5f * RotDiv(1.0f, inverse);
        const float s = 0.5f * inverse;
        q.v[0] = (m.At(1, 2) - m.At(2, 1)) * s;
        q.v[1] = (m.At(2, 0) - m.At(0, 2)) * s;
        q.v[2] = (m.At(0, 1) - m.At(1, 0)) * s;
        return q;
    }

    // i는 대각 최대(같으면 앞 index), j = i + 1, k = j + 1(mod 3).
    const bool pickY = m.At(1, 1) > m.At(0, 0);
    const float largest = pickY ? m.At(1, 1) : m.At(0, 0);
    const usize i = m.At(2, 2) > largest ? 2 : (pickY ? 1 : 0);
    const usize j = (i + 1) % RotComponents3;
    const usize k = (j + 1) % RotComponents3;
    const float first = m.At(i, i) - m.At(j, j);
    const float second = first - m.At(k, k);
    const float s = second + 1.0f;
    const float inverse = RotRsq(s);
    q.v[i] = 0.5f * RotDiv(1.0f, inverse);
    const float half = 0.5f * inverse;
    q.v[3] = (m.At(j, k) - m.At(k, j)) * half;
    q.v[j] = (m.At(i, j) + m.At(j, i)) * half;
    q.v[k] = (m.At(i, k) + m.At(k, i)) * half;
    return q;
}

inline RotMatrix RotBasisMatrix(const RotVec& x, const RotVec& y, const RotVec& z) noexcept {
    RotMatrix matrix;
    const RotVec* rows[RotComponents3] = {&x, &y, &z};
    for (usize row = 0; row < RotComponents3; ++row) {
        for (usize column = 0; column < RotComponents3; ++column) {
            matrix.m[row * RotSide + column] = rows[row]->v[column];
        }
    }

    return matrix;
}

inline RotQuat RotXyz(float x, float y, float z, RotTrig& trig) noexcept {
    const float sp = trig.Sine(y * RotModulation);
    const float sy = trig.Sine(z * RotModulation);
    const float sr = trig.Sine(x * RotModulation);
    const float cp = trig.Cosine(y * RotModulation);
    const float cy = trig.Cosine(z * RotModulation);
    const float cr = trig.Cosine(x * RotModulation);
    const float crsp = cr * sp;
    const float srcp = sr * cp;
    const float crcp = cr * cp;
    const float srsp = sr * sp;
    const float negativeCrsp = -cr * sp;
    RotQuat q;
    const float x1 = crsp * sy;
    const float x2 = srcp * cy;
    q.v[0] = x1 - x2;
    const float y1 = negativeCrsp * cy;
    const float y2 = srcp * sy;
    q.v[1] = y1 - y2;
    const float z1 = crcp * sy;
    const float z2 = srsp * cy;
    q.v[2] = z1 - z2;
    const float w1 = crcp * cy;
    const float w2 = srsp * sy;
    q.v[3] = w1 + w2;
    return q;
}

// Direction And Length Safe의 Direction이다(기본 문턱).
inline RotVec RotSafeDirection(const RotVec& vector, const RotVec& fallback) noexcept {
    const float threshold = platform::BitCast<float>(RotThresholdBits);
    const float squared = RotDot(vector.v, vector.v, RotComponents3);
    const float limit = threshold * threshold;
    if (squared < limit) {
        return fallback;
    }

    const float inverse = RotRsq(squared);
    return RotVec{{vector.v[0] * inverse, vector.v[1] * inverse, vector.v[2] * inverse}};
}

// ---- 엔진 값 ----

inline constexpr StringView RotAxisNames[RotComponents3] = {
    "Engine.Owner.SystemXAxis", "Engine.Owner.SystemYAxis", "Engine.Owner.SystemZAxis"};
// 시스템 기준 축(회전 행렬 행 — 크기 1 근처, 정확한 단위가 아니어도 식은 같다)이다.
inline constexpr RotVec RotSystemAxes[RotComponents3] = {
    {{0.36f, 0.48f, -0.8f}}, {{-0.8f, 0.6f, 0.0f}}, {{0.48f, 0.64f, 0.6f}}};
inline constexpr StringView RotLocalToWorldName = "Engine.Owner.SystemLocalToWorldNoScale";
inline constexpr StringView RotWorldToLocalName = "Engine.Owner.SystemWorldToLocalNoScale";
// 행렬 성분 = (성분 번호 + 1) × 배율 + 치우침이다(엔진 두 행렬·Rotation Matrix 입력).
inline constexpr usize RotLocalToWorld = 0;
inline constexpr usize RotWorldToLocal = 1;
inline constexpr usize RotRotationMatrix = 2;
inline constexpr float RotMatrixScale[] = {0.5f, -0.25f, 0.375f};
inline constexpr float RotMatrixOffset[] = {0.1f, 2.0f, -0.75f};

inline RotMatrix RotFormulaMatrix(usize which) noexcept {
    RotMatrix matrix;
    for (usize component = 0; component < RotMatrixComponents; ++component) {
        matrix.m[component] =
            static_cast<float>(component + 1) * RotMatrixScale[which] + RotMatrixOffset[which];
    }

    return matrix;
}

inline uint32 RotValues(PlumeUniformSourceKind kind, StringView name, uint32 component) noexcept {
    if (kind == PlumeUniformSourceKind::Engine) {
        for (usize axis = 0; axis < RotComponents3; ++axis) {
            if (name == RotAxisNames[axis] && component < RotComponents3) {
                return plume_compiler_test::FloatBits(RotSystemAxes[axis].v[component]);
            }
        }

        if ((name == RotLocalToWorldName || name == RotWorldToLocalName) &&
            component < RotMatrixComponents) {
            const usize which = name == RotLocalToWorldName ? RotLocalToWorld : RotWorldToLocal;
            return plume_compiler_test::FloatBits(RotFormulaMatrix(which).m[component]);
        }
    }

    return BenchValues(kind, name, component);
}

// Transform Vector(대상 Simulation, 크기 없이 — PU4f2b1 Transform Base 규칙)다.
inline RotVec RotToSimulation(const RotVec& value, int32 source, bool local) noexcept {
    const bool original =
        source == RotSimulation || (local && source == RotLocal) || (!local && source == RotWorld);
    if (original) {
        return value;
    }

    const bool toWorld = !local && source == RotLocal;
    return RotTransform(RotFormulaMatrix(toWorld ? RotLocalToWorld : RotWorldToLocal), value);
}

// Transform Stack Rotation 한 경우의 입력이다.
struct RotStackCase {
    int32 mode = RotModeDefault;
    bool localSpace = false;
    int32 space = RotSimulation;
    bool invert = false;
    bool additional = false;
    RotVec vectors[4] = {{{1.5f, -2.25f, 3.0f}},
                         {{0.25f, 0.5f, -1.0f}},
                         {{-1.0f, 0.75f, 0.5f}},
                         {{2.0f, -0.5f, 0.125f}}};
    RotVec yawPitchRoll{{30.0f, -45.0f, 60.0f}};
    RotVec axis{{0.3f, -0.4f, 0.8f}};
    float angle = 75.0f;
    RotQuat quaternion{{0.2f, -0.3f, 0.4f, 0.8f}};
    RotVec additionalYawPitchRoll{{10.0f, 20.0f, -35.0f}};
    // Matrix 모드의 Rotation Matrix 값이다(RotFormulaMatrix 번호 — Shape Location은 binding
    // Engine.Owner.SystemLocalToWorldNoScale이라 RotLocalToWorld).
    usize matrix = RotRotationMatrix;
};

inline constexpr usize RotStackVectors = 4;
inline constexpr StringView RotStackInputs[RotStackVectors] = {"Input Vector", "Input Normal",
                                                               "Input Tangent", "Input Bitangent"};
inline constexpr StringView RotStackOutputs[RotStackVectors] = {
    "TransformedVector", "TransformedNormal", "TransformedTangent", "TransformedBitangent"};
inline constexpr StringView RotStackTargets[RotStackVectors] = {"Particles.V0", "Particles.V1",
                                                                "Particles.V2", "Particles.V3"};

// Yaw / Pitch / Roll(도) → XYZ Rotation To Quaternion(X = .z, Y = .y, Z = .x — 정규화 각)이다.
inline RotQuat RotYawPitchRoll(const RotVec& angles, RotTrig& trig) noexcept {
    const float x = RotConvertAngle(angles.v[2], RotDegrees, RotNormalized);
    const float y = RotConvertAngle(angles.v[1], RotDegrees, RotNormalized);
    const float z = RotConvertAngle(angles.v[0], RotDegrees, RotNormalized);
    return RotXyz(x, y, z, trig);
}

// Transform Stack Rotation 기대값이다(06.12.15절 모드 식).
inline void RotStackExpected(const RotStackCase& test, RotTrig& trig,
                             RotVec (&out)[RotStackVectors]) noexcept {
    const RotVec unitAxes[RotComponents3] = {
        {{1.0f, 0.0f, 0.0f}}, {{0.0f, 1.0f, 0.0f}}, {{0.0f, 0.0f, 1.0f}}};
    const RotVec zAxis{{0.0f, 0.0f, 1.0f}};
    const RotVec xAxis{{1.0f, 0.0f, 0.0f}};
    RotQuat rotation = RotIdentity;
    if (test.mode == RotModeAxisAngle) {
        const RotVec direction = RotSafeDirection(test.axis, zAxis);
        const RotVec simulation = RotToSimulation(direction, test.space, test.localSpace);
        const RotQuat between =
            RotBetween(RotSafeDirection(zAxis, xAxis), RotSafeDirection(simulation, xAxis));
        const float radians = RotConvertAngle(test.angle, RotDegrees, RotRadians);
        const RotQuat spin = RotAxisAngle(RotQuat{{0.0f, 0.0f, 1.0f, radians}}, true, trig);
        rotation = RotMultiply(between, spin);
    } else if (test.mode == RotModeYawPitchRoll) {
        // 로컬 공간이면 공간 World일 때, 월드 공간이면 Local일 때 System 축(그 밖·범위 밖은 단위
        // 축).
        const bool system = test.localSpace ? test.space == RotWorld : test.space == RotLocal;
        const RotVec* axes = system ? RotSystemAxes : unitAxes;
        const RotQuat basis = RotMatrixQuaternion(RotBasisMatrix(axes[0], axes[1], axes[2]));
        const RotQuat first = test.localSpace ? RotInvert(basis) : basis;
        rotation = RotMultiply(first, RotYawPitchRoll(test.yawPitchRoll, trig));
    } else if (test.mode == RotModeQuaternion) {
        const RotQuat picked = test.invert ? RotInvert(test.quaternion) : test.quaternion;
        rotation = test.additional
                       ? RotMultiply(picked, RotYawPitchRoll(test.additionalYawPitchRoll, trig))
                       : picked;
    }

    for (usize index = 0; index < RotStackVectors; ++index) {
        const RotVec& vector = test.vectors[index];
        switch (test.mode) {
        case RotModeDefault:
            out[index] = RotToSimulation(vector, test.space, test.localSpace);
            break;
        case RotModeMatrix:
            out[index] = RotTransform(RotFormulaMatrix(test.matrix), vector);
            break;
        case RotModeNone:
            out[index] = vector;
            break;
        default:
            out[index] = RotRotate(vector, rotation);
            break;
        }
    }
}

} // namespace rocks::plume_cook_test
