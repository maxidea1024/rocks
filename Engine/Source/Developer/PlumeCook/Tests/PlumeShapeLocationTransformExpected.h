#pragma once

#include "PlumeRotationExpected.h"
#include "PlumeShapeLocationBench.h"

#include <Plume/PlumeLibraryEnums.h>

// Shape Location 공통 변환 기대값이다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.19-ShapeLocationModule.ko.md "PU4f2f4 공통 변환"). 모양 값(SlRaw)에 Scale(MapSet_38·모양별
// 법선 _24·_42·_30)·Offset(_33·_34)·Rotation(_56 — Transform Order 둘) 또는 Custom
// Matrix(_37·_29)를 하고, Shape Origin(_16)·적용(_12·_13)·모양별 마지막 MapSet을 붙인다. 회전은
// 회전 시험 기대값 (RotStackExpected — sin·cos는 probe bit)이다.
namespace rocks::plume_cook_test {

// PlumeScaleMode·PlumeOffsetMode·PlumeTransformOrder·PlumeTransformType·
// PlumeAttributeSamplingApplyOutput 값이다(None은 SlScaleNone·SlOffsetNone).
inline constexpr int32 SlScaleDefault = 0;
inline constexpr int32 SlOffsetDefault = 0;
inline constexpr int32 SlScaleRotateOffset = 0;
inline constexpr int32 SlScaleOffsetRotate = 1;
inline constexpr int32 SlMethodDefault = 0;
inline constexpr int32 SlMethodCustomMatrix = 1;
inline constexpr int32 SlApply = 0;
inline constexpr int32 SlOutput = 1;
// PlumeRandomnessMode Deterministic 값이다.
inline constexpr int32 SlDeterministic = 1;
// Override Seed 참일 때 쓰는 Random Seed다.
inline constexpr int32 SlTransformSeed = 1234;
// 역 크기 하한이다(MapSet_38 리터럴 0.0001).
inline constexpr float SlInverseScaleFloor = 0.0001f;
inline constexpr VmVec3 SlOnes{{1.0f, 1.0f, 1.0f}};

// 공통 변환 경우다(모듈 static·입력 — 기본값은 f2 고정 변환: Scale·Offset·Rotation None,
// Scale / Rotate / Offset, Default, Apply, MaskSpawnGroup 거짓).
struct SlTransformCase {
    // Emitter.LocalSpace(이미터 로컬 공간 마커)다.
    bool localSpace = false;
    int32 scaleMode = SlScaleNone;
    bool useOwnerScale = true;
    VmVec3 nonUniformScale = SlOnes;
    int32 offsetMode = SlOffsetNone;
    VmVec3 offset;
    int32 offsetSpace = RotSimulation;
    int32 rotationMode = SlRotationNone;
    // 모듈 기본값 Local이다(TransformStack_Rotation 기본값 Simulation과 다르다).
    int32 rotationSpace = RotLocal;
    VmVec3 yawPitchRoll;
    VmVec3 rotationAxis{{1.0f, 0.0f, 0.0f}};
    float rotationAngle = 0.0f;
    bool invertQuaternion = false;
    bool additionalQuaternion = false;
    VmVec3 additionalYawPitchRoll;
    int32 order = SlScaleRotateOffset;
    int32 method = SlMethodDefault;
    int32 apply = SlApply;
    bool maskSpawnGroup = false;
    int32 spawnGroupMask = 0;
    // 참이면 Spawn Group을 덮는다(거짓이면 Custom 기본값 — Particles.SpawnGroup, 앞 쓰기가 없으면
    // Emitter.SpawnGroup).
    bool overrideSpawnGroup = false;
    int32 spawnGroup = 0;
    // 참이면 앞 모듈이 Particles.SpawnGroup을 쓴다.
    bool writeParticleGroup = false;
    int32 particleGroup = 0;
    // 앞 모듈이 쓴 Particles.Position이다(생성 단계 Shape Origin 기본값, Output 경우의 결과).
    VmVec3 origin = SlDefaultOrigin;
    // 참이면 Shape Origin을 덮는다.
    bool overrideShapeOrigin = false;
    VmVec3 shapeOrigin;
    // 참이면 모듈을 입자 갱신 사슬에서 부른다(Shape Origin 기본값
    // Engine.Emitter.SimulationPosition — 로컬 공간이면 0, 월드 공간이면 소유자 위치).
    bool update = false;
    // 무작위 static(같은 이름으로 모든 seed 난수 호출에 전파)과 이미터 결정성 마커다.
    bool fixedSeed = false;
    bool overrideSeed = false;
    int32 randomnessMode = 0;
    bool determinism = true;
};

inline RotVec SlToRot(const VmVec3& value) noexcept {
    return RotVec{{value.v[0], value.v[1], value.v[2]}};
}

inline VmVec3 SlFromRot(const RotVec& value) noexcept {
    return VmVec3{{value.v[0], value.v[1], value.v[2]}};
}

// Scale의 소유자 배율 W다: 로컬 공간이면 UseOwnerScale ? 1 : rcp(소유자 크기), 월드 공간이면
// UseOwnerScale ? 소유자 크기 : 1(StaticSwitch_51·_31).
inline VmVec3 SlOwnerFactor(const SlTransformCase& test) noexcept {
    if (test.localSpace) {
        if (test.useOwnerScale) {
            return SlOnes;
        }

        VmVec3 out;
        for (usize axis = 0; axis < VmVector3; ++axis) {
            out.v[axis] = VmDiv(1.0f, SlOwnerScale.v[axis]);
        }

        return out;
    }

    return test.useOwnerScale ? SlOwnerScale : SlOnes;
}

// 역 크기로 법선·접선을 고치는 모양인가(Sphere MapSet_24·Torus _42 — 나머지 _30은 크기를 곱하고
// 정규화하지 않는다).
inline bool SlScaleNormalizes(int32 shape) noexcept {
    return shape == SlShapeSphere || shape == SlShapeTorus;
}

// Scale(MapSet_38과 모양별 법선 MapSet)이다.
inline void SlScaleOf(const SlTransformCase& test, int32 shape, VmVec3& vector, VmVec3& normal,
                      VmVec3& tangent) noexcept {
    const VmVec3 owner = SlOwnerFactor(test);
    const VmVec3 scale = SlMul(test.nonUniformScale, owner);
    vector = SlMul(vector, scale);
    VmVec3 inverse;
    for (usize axis = 0; axis < VmVector3; ++axis) {
        inverse.v[axis] = VmDiv(1.0f, VmMax(ShapeAbs(scale.v[axis]), SlInverseScaleFloor));
    }

    if (SlScaleNormalizes(shape)) {
        normal = VmNormalize(SlMul(normal, inverse));
        tangent = VmNormalize(SlMul(inverse, tangent));
        return;
    }

    normal = SlMul(SlMul(normal, test.nonUniformScale), owner);
}

// Transform Stack Rotation(MapSet_56)이다: 벡터·법선·접선을 같은 회전으로 옮긴다(종법선 출력은
// 마지막 MapSet이 읽지 않아 0을 넣는다). 한 번 계산해 각을 모으고 probe bit를 담아 다시 계산한다.
inline void SlRotateOf(const SlTransformCase& test, VmVec3& vector, VmVec3& normal, VmVec3& tangent,
                       FunctionProbes& probes) noexcept {
    RotStackCase stack;
    stack.mode = test.rotationMode;
    stack.localSpace = test.localSpace;
    stack.space = test.rotationSpace;
    stack.invert = test.invertQuaternion;
    stack.additional = test.additionalQuaternion;
    stack.vectors[0] = SlToRot(vector);
    stack.vectors[1] = SlToRot(normal);
    stack.vectors[2] = SlToRot(tangent);
    stack.vectors[3] = RotVec{};
    stack.yawPitchRoll = SlToRot(test.yawPitchRoll);
    stack.axis = SlToRot(test.rotationAxis);
    stack.angle = test.rotationAngle;
    for (usize component = 0; component < VmVector4; ++component) {
        stack.quaternion.v[component] = SlOwnerRotation.v[component];
    }

    stack.additionalYawPitchRoll = SlToRot(test.additionalYawPitchRoll);
    stack.matrix = SlRotationMatrix;
    RotTrig trig;
    RotVec out[RotStackVectors];
    RotStackExpected(stack, trig, out);
    for (usize index = 0; index < trig.count; ++index) {
        trig.sines[index] = probes.SineRadians(trig.angles[index]);
        trig.cosines[index] = probes.CosineRadians(trig.angles[index]);
    }

    trig.collecting = false;
    RotStackExpected(stack, trig, out);
    vector = SlFromRot(out[0]);
    normal = SlFromRot(out[1]);
    tangent = SlFromRot(out[2]);
}

// Matrix::TransformPosition이다: TransformVector(행 벡터 곱 — 세 행) 뒤 4행을 더한다.
inline VmVec3 SlTransformPosition(const RotMatrix& matrix, const VmVec3& value) noexcept {
    const VmVec3 rotated = SlFromRot(RotTransform(matrix, SlToRot(value)));
    VmVec3 out;
    for (usize axis = 0; axis < VmVector3; ++axis) {
        out.v[axis] = rotated.v[axis] + matrix.m[VmVector3 * RotSide + axis];
    }

    return out;
}

// 모양별 마지막 MapSet이다(StaticSwitch_35): Box/Plane _54는 접선 = cross(T, N)·종법선 = T,
// Ring/Disc _39는 종법선 = cross(T, N), 나머지(_50·_46)는 종법선 = cross(N, T).
inline void SlFinalFrameOf(int32 shape, const VmVec3& normal, const VmVec3& tangent,
                           SlExpected& out) noexcept {
    out.normal = normal;
    if (shape == SlShapeBoxPlane) {
        out.tangent = VmCross(tangent, normal);
        out.bitangent = tangent;
        return;
    }

    out.tangent = tangent;
    out.bitangent = shape == SlShapeRingDisc ? VmCross(tangent, normal) : VmCross(normal, tangent);
}

// 적용 여부다: Output이면 쓰지 않는다. MaskSpawnGroup이면 Spawn Group Mask = Spawn Group일 때만
// 쓴다(Spawn Group은 덮은 값, 앞 모듈의 Particles.SpawnGroup, Emitter.SpawnGroup 차례).
inline bool SlAppliesTo(const SlTransformCase& test) noexcept {
    if (test.apply != SlApply) {
        return false;
    }

    if (!test.maskSpawnGroup) {
        return true;
    }

    int32 group = SlSpawnGroup;
    if (test.overrideSpawnGroup) {
        group = test.spawnGroup;
    } else if (test.writeParticleGroup) {
        group = test.particleGroup;
    }

    return test.spawnGroupMask == group;
}

// 모양 shape의 모양 값 raw에 공통 변환·Shape Origin·적용·마지막 MapSet을 한 기대값이다.
inline SlExpected SlTransformedOf(int32 shape, const SlRaw& raw, const SlTransformCase& test,
                                  FunctionProbes& probes) noexcept {
    VmVec3 vector = raw.vector;
    VmVec3 normal = raw.normal;
    VmVec3 tangent = raw.tangent;
    SlExpected out;
    if (test.method == SlMethodCustomMatrix) {
        // ShapeVector는 그대로, Shape Origin은 더하지 않는다(MapSet_37·_29).
        const RotMatrix matrix = RotFormulaMatrix(SlCustomMatrixSample);
        normal = VmNormalize(SlFromRot(RotTransform(matrix, SlToRot(normal))));
        tangent = VmNormalize(SlFromRot(RotTransform(matrix, SlToRot(tangent))));
        out.position = SlTransformPosition(matrix, vector);
    } else {
        if (test.scaleMode == SlScaleDefault) {
            SlScaleOf(test, shape, vector, normal, tangent);
        }

        VmVec3 offset;
        if (test.offsetMode == SlOffsetDefault) {
            offset =
                SlFromRot(RotToSimulation(SlToRot(test.offset), test.offsetSpace, test.localSpace));
        }

        if (test.order == SlScaleRotateOffset) {
            SlRotateOf(test, vector, normal, tangent, probes);
            vector = VmAdd(vector, offset);
        } else {
            vector = VmAdd(vector, offset);
            SlRotateOf(test, vector, normal, tangent, probes);
        }

        // 갱신 단계 기본값은 Engine.Emitter.SimulationPosition(번역 상수 — 로컬 공간이면 0, 월드
        // 공간이면 Engine.Owner.Position)이다.
        VmVec3 origin = test.origin;
        if (test.update) {
            origin = test.localSpace ? VmVec3{} : SlOwnerPosition;
        }

        if (test.overrideShapeOrigin) {
            origin = test.shapeOrigin;
        }

        out.position = VmAdd(origin, vector);
    }

    out.vector = vector;
    out.particle = SlAppliesTo(test) ? out.position : test.origin;
    SlFinalFrameOf(shape, normal, tangent, out);
    out.endcapTop = raw.endcapTop;
    out.endcapBottom = raw.endcapBottom;
    return out;
}

} // namespace rocks::plume_cook_test
