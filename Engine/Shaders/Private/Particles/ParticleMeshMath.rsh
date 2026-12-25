// mesh 입자의 변환 식이다(Docs/Design/Renderer 53.13c절 FU13c — UE NiagaraMeshParticleUtils.ush의
// NiagaraCalculateMeshParticleSRT·NiagaraGetMeshFacingMatrix). 자원과 view를 읽지 않는 순수 함수만 둔다:
// ParticleMesh.rsh가 레코드와 view 값을 넣어 부르고, Sandbox probe(ParticleMeshProbes.rsf)가 CPU 기준과 대조한다.
//
// 행렬은 행 벡터 규약이다(p' = p·M, 행 = 축의 상).
#pragma once

#include "/Engine/Private/Particles/ParticleSpriteMath.rsh"
#include "/Engine/Shared/ParticleMeshRecordLayout.h"

// ---- 회전 ----

// second를 먼저 적용하는 회전 합성이다(UE FQuat의 first * second).
float4 ParticleQuatMultiply(float4 first, float4 second) {
    return float4(second.xyz * first.w + first.xyz * second.w + cross(first.xyz, second.xyz),
                  first.w * second.w - dot(first.xyz, second.xyz));
}

// 정규화한다. 길이가 0이면 항등이다(UE는 NaN).
float4 ParticleQuatNormalize(float4 rotation) {
    const float quatLength = length(rotation);
    return quatLength > 0.000001 ? rotation / max(quatLength, 0.000001) : float4(0.0, 0.0, 0.0, 1.0);
}

float3x3 ParticleQuatToMatrix(float4 rotation) {
    const float3 twice = rotation.xyz + rotation.xyz;
    const float3 xs = rotation.x * twice;
    const float2 ys = rotation.y * twice.yz;
    const float zz = rotation.z * twice.z;
    const float3 ws = rotation.w * twice;
    return float3x3(1.0 - (ys.x + zz), xs.y + ws.z, xs.z - ws.y,
                    xs.y - ws.z, 1.0 - (xs.x + zz), ys.y + ws.x,
                    xs.z + ws.y, ys.y - ws.x, 1.0 - (xs.x + ys.x));
}

// ---- 시뮬레이션 공간 ----

// local이면 시뮬레이션 공간이 물체의 local 공간이다. objectAxes는 배율을 뺀 물체 축의 월드 방향(행)이다.
struct ParticleMeshSimulation {
    bool local;
    float3x3 objectAxes;
};

float3 ParticleMeshVectorToWorld(ParticleMeshSimulation simulation, float3 value) {
    return simulation.local ? mul(value, simulation.objectAxes) : value;
}

float3 ParticleMeshVectorFromWorld(ParticleMeshSimulation simulation, float3 value) {
    return simulation.local ? mul(value, transpose(simulation.objectAxes)) : value;
}

// ---- 변환 ----

// 묶음의 메시 설정이다. 회전은 정규화한 값이다.
struct ParticleMeshShape {
    uint facing;
    bool axisLocked;
    bool axisInWorld;
    float3 lockedAxis;
    float3 meshScale;
    float4 meshRotation;
    float3 meshOffset;
    bool offsetInWorld;
};

// 입자 하나의 한 프레임 값이다(시뮬레이션 공간).
struct ParticleMeshPose {
    float3 position;
    float3 velocity;
    float4 rotation;
    float3 scale;
    float cameraOffset;
};

// 월드 벡터다. toCamera는 입자에서 카메라까지다(정규화하지 않는다).
struct ParticleMeshView {
    float3 toCamera;
    float3 forward;
    float3 up;
};

// 메시 → 시뮬레이션 공간 변환이다: p · 배율 · rotation + translation.
struct ParticleMeshTransform {
    float3 scale;
    float3x3 rotation;
    float3 translation;
};

// facing이 정하는 기저(행 X·Y·Z)다. X가 facing 방향이다.
float3x3 ParticleMeshFacingAxes(ParticleMeshSimulation simulation, ParticleMeshShape shape, float3 velocity,
                                ParticleMeshView view) {
    const float3 worldZ = float3(0.0, 0.0, 1.0);
    float3 facing = ParticleMeshVectorFromWorld(simulation, -view.forward);
    if (shape.facing == ParticleMeshFacingVelocity) {
        const float speed = length(velocity);
        facing = speed > 0.0 ? velocity / max(speed, 1.0e-30) : ParticleMeshVectorFromWorld(simulation, worldZ);
    } else if (shape.facing == ParticleMeshFacingCameraPosition) {
        facing = ParticleMeshVectorFromWorld(simulation, ParticleSafeNormalize(view.toCamera));
    }

    float3 axisX;
    float3 axisY;
    float3 axisZ;
    if (shape.axisLocked) {
        // 축을 시뮬레이션 공간으로 옮긴다. 월드 시뮬레이션의 local 축은 물체를 따라 돈다.
        float3 lockedAxis = shape.lockedAxis;
        if (shape.axisInWorld) {
            lockedAxis = ParticleMeshVectorFromWorld(simulation, lockedAxis);
        } else if (!simulation.local) {
            lockedAxis = mul(lockedAxis, simulation.objectAxes);
        }

        const float3 replacement = abs(lockedAxis.z) > 0.99 ? float3(1.0, 0.0, 0.0) : worldZ;
        const float3 reference = abs(dot(facing, lockedAxis)) > 0.99 ? replacement : facing;
        axisZ = lockedAxis;
        axisY = ParticleSafeNormalize(cross(axisZ, reference));
        axisX = cross(axisY, axisZ);
    } else {
        const float facingZ = ParticleMeshVectorToWorld(simulation, facing).z;
        const float3 upright =
            abs(facingZ) > 0.99 ? float3(facingZ > 0.0 ? -1.0 : 1.0, 0.0, 0.0) : worldZ;
        const float3 reference = shape.facing == ParticleMeshFacingCameraPlane ? view.up : upright;
        axisX = facing;
        axisY = ParticleSafeNormalize(cross(ParticleMeshVectorFromWorld(simulation, reference), facing));
        axisZ = cross(axisX, axisY);
    }

    return float3x3(axisX, axisY, axisZ);
}

ParticleMeshTransform ParticleMeshTransformOf(ParticleMeshSimulation simulation, ParticleMeshShape shape,
                                              ParticleMeshPose pose, ParticleMeshView view) {
    ParticleMeshTransform transform;
    transform.scale = pose.scale * shape.meshScale;
    transform.rotation =
        ParticleQuatToMatrix(ParticleQuatMultiply(ParticleQuatNormalize(pose.rotation), shape.meshRotation));
    if (shape.facing != ParticleMeshFacingDefault) {
        transform.rotation =
            mul(transform.rotation, ParticleMeshFacingAxes(simulation, shape, pose.velocity, view));
    }

    const float3 toCamera = ParticleMeshVectorFromWorld(simulation, ParticleSafeNormalize(view.toCamera));
    const float3 offset = shape.offsetInWorld ? ParticleMeshVectorFromWorld(simulation, shape.meshOffset)
                                              : mul(shape.meshOffset * pose.scale, transform.rotation);
    transform.translation = pose.position + toCamera * pose.cameraOffset + offset;
    return transform;
}

// 배율의 부호만 남긴 메시 → 시뮬레이션 회전이다(법선·tangent). 배율이 0인 축도 방향을 잃지 않는다.
float3x3 ParticleMeshSignedRotation(ParticleMeshTransform transform) {
    const float3 signs = float3(transform.scale.x < 0.0 ? -1.0 : 1.0, transform.scale.y < 0.0 ? -1.0 : 1.0,
                                transform.scale.z < 0.0 ? -1.0 : 1.0);
    return float3x3(transform.rotation[0] * signs.x, transform.rotation[1] * signs.y,
                    transform.rotation[2] * signs.z);
}

float3x3 ParticleMeshScaledRotation(ParticleMeshTransform transform) {
    return float3x3(transform.rotation[0] * transform.scale.x, transform.rotation[1] * transform.scale.y,
                    transform.rotation[2] * transform.scale.z);
}
