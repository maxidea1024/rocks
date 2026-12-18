#pragma once

#include "PlumeFunctionBench.h"
#include "PlumeRotationExpected.h"

#include <Platform/PlatformMath.h>

// 입자 갱신 모듈 한 프레임 기대 함수다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.20-UpdateForceModules.ko.md "PU4f3e 사슬 golden" bench): Gravity Force·Drag·Particle
// State 1.2·Solve Forces and Velocity 1.0 모듈 시험과 사슬 시험이 함께 쓴다. 외형 모듈(Scale Color·
// Scale Sprite Size·Sprite Rotation Rate — 06.12.21-UpdateAppearanceModules.ko.md PU4f4a)도 여기
// 있다.
namespace rocks::plume_cook_test {

// ---- Gravity Force ----

// Gravity 입력 기본값(cm/s²)이다.
inline constexpr VmVec3 GravityDefault{{0.0f, 0.0f, -980.0f}};

// Gravity Force 뒤 Transient.PhysicsForce다: 앞 힘 + Gravity × 질량(곱 다음 덧셈 — VM 차례).
// prior는 앞 모듈이 쓴 힘이다(쓰지 않았으면 0).
inline VmVec3 GravityForceOf(const VmVec3& prior, const VmVec3& gravity, float mass) noexcept {
    VmVec3 out;
    for (usize axis = 0; axis < VmVector3; ++axis) {
        const float product = gravity.v[axis] * mass;
        out.v[axis] = prior.v[axis] + product;
    }

    return out;
}

// ---- Drag ----

// 회전 끌림 배율(입력 × 100을 더한 뒤 × 0.01)이다.
inline constexpr float DragRotationalScale = 100.0f;
inline constexpr float DragRotationalUnscale = 0.01f;

// Drag 뒤 Transient.PhysicsDrag·PhysicsRotationalDrag다.
struct DragTransients {
    float linear = 0.0f;
    float rotational = 0.0f;
};

// Drag 한 번의 기대값이다. linear·rotational은 static Use Linear Drag·Use Rotational Drag, drag·
// rotationalDrag는 입력, prior*는 앞 모듈이 쓴 Transient 값이다(쓰지 않았으면 0).
inline DragTransients DragExpectedOf(bool linear, bool rotational, float drag, float rotationalDrag,
                                     float priorLinear, float priorRotational) noexcept {
    DragTransients out;
    out.linear = linear ? drag + priorLinear : priorLinear;
    float accumulated = priorRotational;
    if (rotational) {
        const float scaled = rotationalDrag * DragRotationalScale;
        accumulated = scaled + priorRotational;
    }

    out.rotational = accumulated * DragRotationalUnscale;
    return out;
}

// ---- Particle State ----

// 판독 상수다(06.12.20 Particle State 1.2).
inline constexpr float PsLifetimeFloor = 1.0e-5f;
inline constexpr float PsFirstFrameLifetime = 1.0e-6f;
inline constexpr float PsDeactivateMargin = 1.0e-4f;
inline constexpr int32 PsActive = 0;
inline constexpr int32 PsInactive = 1;
inline constexpr int32 PsComplete = 3;
// 입력 override 없음 표지다(수명·DeltaTime은 음수가 아니다).
inline constexpr float PsNoOverride = -1.0f;

// golden 경우다.
struct PsCase {
    // 행마다 수명이다(입자 생성이 Particles.Lifetime에 쓴다 — 행 구별에도 쓰므로 서로 다르다).
    float lifetimes[BenchRows] = {0.5f, 1.0f, 1.5f};
    // static Kill Particles When Lifetime Has Elapsed다.
    bool kill = true;
    // 거짓이면 호출 노드에 static 핀을 두지 않는다(모듈 기본값 참 — kill도 참이어야 한다).
    bool declareKill = true;
    // 입자 생성이 Particles.Age에 쓰는 값이다(0이 아니면 첫 프레임 예외가 없다).
    float spawnAge = 0.0f;
    // 갱신 사슬이 Particle State 앞에서 DataInstance.Alive를 거짓으로 쓴다(되살리지 않는다).
    bool priorDead = false;
    // 입력 Loop Particles Lifetime·Let Infinitely Lived Particles Die When Emitter
    // Deactivates다(거짓이면 쓰지 않는다 — 기본값).
    bool loop = false;
    bool letDie = false;
    // 인스턴스 실행 상태다(시스템 갱신 결과 열을 고친다). activeFrames 앞 프레임은 둘 다 Active다
    // (프레임 사이에 비활성화되는 경우).
    int32 emitterState = PsActive;
    int32 systemState = PsActive;
    usize activeFrames = 0;
    // DeltaTime·Lifetime 입력 override다(PsNoOverride면 기본값 —
    // Engine.DeltaTime·Particles.Lifetime).
    float deltaTime = PsNoOverride;
    float lifetime = PsNoOverride;
};

// 입자 하나의 기대 상태다.
struct PsParticle {
    float lifetime = 0.0f;
    float age = 0.0f;
    float normalized = 0.0f;
    bool first = false;
    bool alive = true;
};

// frame의 이미터·시스템 실행 상태다.
inline int32 PsEmitterState(const PsCase& test, usize frame) noexcept {
    return frame < test.activeFrames ? PsActive : test.emitterState;
}

inline int32 PsSystemState(const PsCase& test, usize frame) noexcept {
    return frame < test.activeFrames ? PsActive : test.systemState;
}

// 판독 식 한 프레임이다(같은 차례 — float 연산 하나씩).
inline void PsStep(const PsCase& test, usize frame, PsParticle& particle) noexcept {
    if (test.priorDead) {
        particle.alive = false;
    }

    const float deltaTime = test.deltaTime == PsNoOverride ? BenchDeltaTime : test.deltaTime;
    const float lifetime = test.lifetime == PsNoOverride ? particle.lifetime : test.lifetime;
    const float previous = particle.age;
    const float updated = previous + deltaTime;
    const float safe = VmMax(lifetime, PsLifetimeFloor);
    const bool firstAge = previous == 0.0f;
    if (test.kill) {
        particle.first = firstAge;
        particle.alive =
            particle.alive && ((firstAge && PsFirstFrameLifetime < lifetime) || updated < safe);
        particle.age = updated;
        particle.normalized = VmClamp(VmDiv(updated, safe), 0.0f, 1.0f);
        return;
    }

    const bool deactivating = test.letDie && (PsEmitterState(test, frame) != PsActive ||
                                              PsSystemState(test, frame) != PsActive);
    const bool looping = test.loop && !deactivating;
    particle.first = test.loop ? (safe <= updated || firstAge) : firstAge;
    particle.age = looping ? VmFmod(updated, safe) : updated;
    const float threshold = safe - PsDeactivateMargin;
    if (threshold < particle.age && deactivating) {
        particle.alive = false;
    }

    particle.normalized = VmDiv(particle.age, safe);
}

// 입자 생성 직후 상태다(행마다 수명, 나이는 spawnAge).
inline void PsInit(const PsCase& test, PsParticle (&particles)[BenchRows]) noexcept {
    for (usize row = 0; row < BenchRows; ++row) {
        particles[row].lifetime = test.lifetimes[row];
        particles[row].age = test.spawnAge;
    }
}

// ---- Solve Forces and Velocity ----

// 판독 상수다(06.12.20 Solve Forces and Velocity 1.0).
inline constexpr float SolveDeltaFloor = 1.0e-5f;
inline constexpr float SolveMassFloor = 1.0e-6f;
inline constexpr float SolveInertiaFloor = 1.0e-5f;
inline constexpr float SolveSafeThreshold = 1.0e-5f;
inline constexpr float SolveDistanceScale = 0.3333f;
inline constexpr float SolveDistanceWrap = 1.0e8f;
inline constexpr float SolveCentimetersToMeters = 0.01f;
// 모듈 입력 기본값이다(다르면 쓴다).
inline constexpr float SolveSpeedLimitDefault = 1000.0f;
inline constexpr float SolveAccelerationLimitDefault = 9999.0f;

// golden 경우다.
struct SolveCase {
    // static 호출 핀(UE 기본값).
    bool presolve = true;
    bool clampVelocity = false;
    bool limitAcceleration = false;
    bool manualRotational = false;
    // static 입자 속성 쓰기(Particles.RotationalVelocityEnabled·DragLocalOffsetEnabled).
    bool rotationalAttribute = false;
    bool dragOffset = false;
    // 모듈 입력.
    bool intrinsic = true;
    float speedLimit = SolveSpeedLimitDefault;
    float accelerationLimit = SolveAccelerationLimitDefault;
    // 갱신 사슬의 Transient 쓰기(거짓이면 쓰지 않는다 — 핀 기본값).
    bool writeForce = true;
    VmVec3 force{{30.0f, -12.0f, 98.0f}};
    bool writeDrag = true;
    float drag = 1.5f;
    bool ignoreMass = false;
    VmVec3 advection{{4.0f, -2.0f, 0.5f}};
    bool writeDeltaTime = false;
    float deltaTime = 0.125f;
    bool writeRotational = false;
    VmVec3 rotationalForce{{0.5f, -0.25f, 2.0f}};
    float rotationalDrag = 0.75f;
    VmVec3 dragLocalOffset{{3.0f, -1.0f, 2.0f}};
    // 모듈 입력 override(Velocity·Position·Force·Mass).
    bool overrideInputs = false;
    VmVec3 velocityOverride{{-7.0f, 3.0f, 11.0f}};
    VmVec3 positionOverride{{100.0f, 200.0f, -50.0f}};
    VmVec3 forceOverride{{2.0f, 4.0f, -6.0f}};
    float massOverride = 4.0f;
    // 입자 생성: 행마다 위치·속도(행 구별), 질량, 회전 속도·방향.
    VmVec3 positions[BenchRows] = {
        {{0.0f, 0.0f, 0.0f}}, {{10.0f, -5.0f, 2.0f}}, {{-3.0f, 7.0f, 100.0f}}};
    VmVec3 velocities[BenchRows] = {
        {{100.0f, -50.0f, 20.0f}}, {{0.5f, 1.0f, -2.0f}}, {{-30.0f, 0.0f, 45.0f}}};
    bool spawnMass = true;
    float masses[BenchRows] = {2.0f, 0.5f, 8.0f};
    bool spawnRotation = false;
    VmVec3 rotationalVelocities[BenchRows] = {
        {{1.0f, 0.5f, -2.0f}}, {{0.0f, 0.0f, 0.0f}}, {{-0.25f, 3.0f, 0.75f}}};
    VmQuat orientations[BenchRows] = {
        {{0.0f, 0.0f, 0.0f, 1.0f}}, {{0.5f, 0.5f, 0.5f, 0.5f}}, {{0.0f, 0.6f, 0.0f, 0.8f}}};
};

// 입자 하나의 기대 상태(속성)와 그 프레임의 Transient 출력이다.
struct SolveParticle {
    VmVec3 position;
    VmVec3 velocity;
    float mass = 1.0f;
    float inertia = 0.0f;
    float distance = 0.0f;
    VmVec3 rotationalVelocity;
    VmQuat orientation{{0.0f, 0.0f, 0.0f, 1.0f}};
    VmVec3 presolveVelocity;
    VmVec3 presolvePosition;
    VmVec3 presolveForce;
    VmVec3 forceOut;
    float dragOut = 0.0f;
    VmVec3 rotationalForceOut;
    float rotationalDragOut = 0.0f;
    bool applied = false;
};

inline bool SolveRotational(const SolveCase& test) noexcept {
    return test.rotationalAttribute || test.manualRotational;
}

// VM sqrt다(7.12절: 값 > 1e−8이면 sqrt, 아니면 0).
inline float SolveSqrt(float value) noexcept {
    return VmGuardEpsilon < value ? platform::PlatformMath::Sqrt(value) : 0.0f;
}

// Direction And Length Safe(대체 벡터 0, 문턱 threshold)다: 제곱 길이 < 문턱²이면 (0, 0, 참),
// 아니면 (V × rsq, rcp(rsq), 거짓).
inline void SolveSafe(const VmVec3& vector, float threshold, VmVec3& direction, float& length,
                      bool& below) noexcept {
    const float squared = VmDot(vector.v, vector.v, VmVector3);
    const float limit = threshold * threshold;
    below = squared < limit;
    const float inverse = VmRsq(squared);
    for (usize axis = 0; axis < VmVector3; ++axis) {
        direction.v[axis] = below ? 0.0f : vector.v[axis] * inverse;
    }

    length = below ? SolveSqrt(0.0f) : VmDiv(1.0f, inverse);
}

// Drag Velocity(06.12.20 함수 셋 — PU4f3b 시험과 같은 차례)다.
inline VmVec3 SolveDragVelocity(const VmVec3& velocity, const VmVec3& advection, float inverseMass,
                                float drag, float deltaTime, bool ignoreMass) noexcept {
    const float scaled = drag * inverseMass;
    const float chosen = ignoreMass ? drag : scaled;
    const float clamped = VmMax(chosen, 0.0f);
    const float product = clamped * deltaTime;
    const float denominator = product + 1.0f;
    VmVec3 out;
    for (usize axis = 0; axis < VmVector3; ++axis) {
        const float difference = velocity.v[axis] - advection.v[axis];
        out.v[axis] = VmDiv(difference, denominator) + advection.v[axis];
    }

    return out;
}

// Apply Rotation Vector(Normalize Rotations 거짓)다: R = v × dt, 문턱 아래면 기존 방향, 아니면
// Multiply Quaternion(Axis Angle To Quaternion((방향, 길이)), 기존 방향). sin·cos는 probe bit다.
inline VmQuat SolveApplyRotation(const VmVec3& velocity, float deltaTime, const VmQuat& existing,
                                 FunctionProbes& probes) noexcept {
    VmVec3 rotation;
    for (usize axis = 0; axis < VmVector3; ++axis) {
        rotation.v[axis] = velocity.v[axis] * deltaTime;
    }

    VmVec3 direction;
    float length = 0.0f;
    bool below = false;
    SolveSafe(rotation, SolveSafeThreshold, direction, length, below);
    if (below) {
        return existing;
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
    RotQuat before;
    for (usize component = 0; component < VmVector4; ++component) {
        before.v[component] = existing.v[component];
    }

    const RotQuat product = RotMultiply(turn, before);
    VmQuat out;
    for (usize component = 0; component < VmVector4; ++component) {
        out.v[component] = product.v[component];
    }

    return out;
}

// 회전 해석기(선형 뒤 — 판독 MapSet_8 → 끌림 오프셋 → 0 → 4 → 5 → 3 → 1 → 25)다.
inline void SolveRotate(const SolveCase& test, float deltaTime, float inverseDeltaTime,
                        const VmVec3& dragVelocity, SolveParticle& particle,
                        FunctionProbes& probes) noexcept {
    const VmVec3 rotationalForceIn = test.writeRotational ? test.rotationalForce : VmVec3{};
    const float rotationalDrag = test.writeRotational ? test.rotationalDrag : 0.0f;
    if (!SolveRotational(test)) {
        particle.rotationalForceOut = rotationalForceIn;
        particle.rotationalDragOut = rotationalDrag;
        particle.applied = false;
        return;
    }

    const VmQuat orientation = particle.orientation;
    const VmVec3 rotationalVelocity = particle.rotationalVelocity;
    VmVec3 rotationalForce = rotationalForceIn;
    if (test.dragOffset) {
        const VmVec3 offset = test.writeRotational ? test.dragLocalOffset : VmVec3{};
        const VmVec3 arm = probes.RotateVector(offset, orientation);
        VmVec3 meters;
        for (usize axis = 0; axis < VmVector3; ++axis) {
            const float converted = dragVelocity.v[axis] * SolveCentimetersToMeters;
            meters.v[axis] = converted * inverseDeltaTime;
        }

        rotationalForce = VmAdd(rotationalForce, VmCross(arm, meters));
    }

    const float inertia = VmMax(particle.inertia, SolveInertiaFloor);
    VmVec3 updated;
    for (usize axis = 0; axis < VmVector3; ++axis) {
        const float turn = VmDiv(rotationalForce.v[axis], inertia) * deltaTime;
        updated.v[axis] = rotationalVelocity.v[axis] + turn;
    }

    const float denominator = VmMax(rotationalDrag, 0.0f) * deltaTime + 1.0f;
    for (usize axis = 0; axis < VmVector3; ++axis) {
        updated.v[axis] = VmDiv(updated.v[axis], denominator);
    }

    const VmQuat applied = SolveApplyRotation(rotationalVelocity, deltaTime, orientation, probes);
    if (test.intrinsic) {
        particle.orientation = applied;
        particle.rotationalVelocity = updated;
    }

    particle.rotationalForceOut = test.intrinsic ? VmVec3{} : rotationalForceIn;
    particle.rotationalDragOut = test.intrinsic ? 0.0f : rotationalDrag;
    particle.applied = test.intrinsic;
}

// 판독 식 한 프레임이다(같은 차례 — float 연산 하나씩).
inline void SolveStep(const SolveCase& test, SolveParticle& particle,
                      FunctionProbes& probes) noexcept {
    const float deltaTime = test.writeDeltaTime ? test.deltaTime : BenchDeltaTime;
    const float inverseDeltaTime = VmDiv(1.0f, VmMax(deltaTime, SolveDeltaFloor));
    const VmVec3 transientForce = test.writeForce ? test.force : VmVec3{};
    const VmVec3 force = test.overrideInputs ? test.forceOverride : transientForce;
    VmVec3 velocity = test.overrideInputs ? test.velocityOverride : particle.velocity;
    const float mass = test.overrideInputs ? test.massOverride : particle.mass;
    VmVec3 position = test.overrideInputs ? test.positionOverride : particle.position;
    if (test.presolve) {
        particle.presolveVelocity = velocity;
        particle.presolvePosition = position;
        particle.presolveForce = force;
    }

    const float inverseMass = VmDiv(1.0f, VmMax(mass, SolveMassFloor));
    const VmVec3 acceleration = VmScale(inverseMass, force);
    for (usize axis = 0; axis < VmVector3; ++axis) {
        const float product = acceleration.v[axis] * deltaTime;
        velocity.v[axis] = product + velocity.v[axis];
    }

    // 끌림: Transient를 쓰지 않으면 핀 기본값(끌림 0, 질량 무시 참, 이류 0)이다.
    const float drag = test.writeDrag ? test.drag : 0.0f;
    const bool ignoreMass = test.writeDrag ? test.ignoreMass : true;
    const VmVec3 advection = test.writeDrag ? test.advection : VmVec3{};
    const VmVec3 dragged =
        SolveDragVelocity(velocity, advection, inverseMass, drag, deltaTime, ignoreMass);
    VmVec3 dragVelocity;
    for (usize axis = 0; axis < VmVector3; ++axis) {
        dragVelocity.v[axis] = dragged.v[axis] - velocity.v[axis];
    }

    velocity = dragged;
    VmVec3 direction;
    float length = 0.0f;
    bool below = false;
    if (test.clampVelocity) {
        SolveSafe(velocity, SolveSafeThreshold, direction, length, below);
        const float limited = VmClamp(length, 0.0f, test.speedLimit);
        velocity = VmScale(limited, direction);
    }

    if (test.limitAcceleration) {
        // PreviousVelocity → Particles.Previous.Velocity(프레임 시작 값 — 입력 override와 무관).
        const VmVec3 previous = particle.velocity;
        VmVec3 change;
        for (usize axis = 0; axis < VmVector3; ++axis) {
            change.v[axis] = velocity.v[axis] - previous.v[axis];
        }

        SolveSafe(change, SolveSafeThreshold, direction, length, below);
        const float limited = VmClamp(length, 0.0f, test.accelerationLimit);
        velocity = VmAdd(VmScale(limited, direction), previous);
    }

    for (usize axis = 0; axis < VmVector3; ++axis) {
        const float step = velocity.v[axis] * deltaTime;
        position.v[axis] = step + position.v[axis];
    }

    const VmVec3 start = particle.position;
    if (test.intrinsic) {
        particle.position = position;
        particle.velocity = velocity;
    }

    particle.forceOut = test.intrinsic ? VmVec3{} : transientForce;
    particle.dragOut = test.intrinsic ? 0.0f : drag;
    VmVec3 travelled;
    for (usize axis = 0; axis < VmVector3; ++axis) {
        travelled.v[axis] = particle.position.v[axis] - start.v[axis];
    }

    const float distance = SolveSqrt(VmDot(travelled.v, travelled.v, VmVector3));
    const float scaled = distance * SolveDistanceScale;
    particle.distance = scaled + VmFmod(particle.distance, SolveDistanceWrap);
    SolveRotate(test, deltaTime, inverseDeltaTime, dragVelocity, particle, probes);
}

// 입자 생성 직후 상태다. 생성이 질량을 쓰지 않으면 미룬 속성 기본값이다(PUD116 — 질량은 빈
// binding이라 핀 값 1, 관성은 binding 대상 질량이 미룸이라 핀 값 0). 회전 속성을 쓰지 않으면 핀
// 없는 첫 접촉의 타입 기본값이다(회전 속도 0, 방향 (0, 0, 0, 1)).
inline void SolveInit(const SolveCase& test, SolveParticle (&particles)[BenchRows]) noexcept {
    for (usize row = 0; row < BenchRows; ++row) {
        SolveParticle& particle = particles[row];
        particle = SolveParticle{};
        particle.position = test.positions[row];
        particle.velocity = test.velocities[row];
        particle.mass = test.spawnMass ? test.masses[row] : 1.0f;
        particle.inertia = test.spawnMass ? test.masses[row] : 0.0f;
        if (test.spawnRotation) {
            particle.rotationalVelocity = test.rotationalVelocities[row];
            particle.orientation = test.orientations[row];
        }
    }
}

// ---- 외형 모듈(06.12.21-UpdateAppearanceModules.ko.md PU4f4a) ----

// 성분별 곱이다(성분마다 곱 하나 — 반올림 하나).
template <typename Vector>
inline Vector AppearanceMul(const Vector& a, const Vector& b) noexcept {
    Vector out;
    for (usize component = 0; component < sizeof(a.v) / sizeof(a.v[0]); ++component) {
        out.v[component] = a.v[component] * b.v[component];
    }

    return out;
}

// Scale Color `Scale Mode` 정수 경우다(UE 정수 static switch — 2 RGBA Linear Color Curve는 PU8 전
// 막힘).
inline constexpr int32 ScaleColorSeparate = 0;
inline constexpr int32 ScaleColorTogether = 1;
inline constexpr int32 ScaleColorCurve = 2;
inline constexpr int32 ScaleColorLinear = 3;
// 흰색이다(색 입력 기본값, Transient.ParticleColorScaleFactor 핀 기본값).
inline constexpr VmVec4 AppearanceWhite{{1.0f, 1.0f, 1.0f, 1.0f}};

// Scale Color 호출 하나의 static과 입력이다(기본값은 모듈 기본값).
struct ScaleColorCall {
    int32 mode = ScaleColorSeparate;
    bool scaleRgb = true;
    bool scaleA = true;
    bool scaleRgba = true;
    VmVec3 rgb{{1.0f, 1.0f, 1.0f}};
    float alpha = 1.0f;
    VmVec4 rgba = AppearanceWhite;
    VmVec4 colorScale = AppearanceWhite;
};

// Scale Color 뒤 값이다: k'(Transient.ParticleColorScaleFactor)와 Particles.Color.
struct ScaleColorResult {
    VmVec4 factor;
    VmVec4 color;
};

// Scale Color 한 호출이다(판독 테이블 — factor는 앞 k, value는 Color Value To Scale).
inline ScaleColorResult ScaleColorOf(const ScaleColorCall& call, const VmVec4& factor,
                                     const VmVec4& value) noexcept {
    ScaleColorResult out;
    if (call.mode == ScaleColorSeparate) {
        VmVec4 scale = AppearanceWhite;
        if (call.scaleRgb) {
            for (usize axis = 0; axis < VmVector3; ++axis) {
                scale.v[axis] = call.rgb.v[axis];
            }
        }

        if (call.scaleA) {
            scale.v[VmVector3] = call.alpha;
        }

        out.factor = AppearanceMul(factor, scale);
        out.color = AppearanceMul(value, out.factor);
        return out;
    }

    if (call.mode == ScaleColorTogether) {
        if (!call.scaleRgba) {
            out.factor = factor;
            out.color = value;
            return out;
        }

        out.factor = AppearanceMul(call.rgba, factor);
        out.color = AppearanceMul(value, out.factor);
        return out;
    }

    plume_compiler_test::Need(call.mode == ScaleColorLinear,
                              "scale color curve mode has no expected value before PU8");
    out.factor = AppearanceMul(factor, call.colorScale);
    out.color = AppearanceMul(value, out.factor);
    return out;
}

// Scale Sprite Size `Scale Sprite Size Mode`(PlumeScaleSpriteSize) 값이다(1·3 커브는 PU8 전 막힘).
inline constexpr int32 SpriteSizeUniform = 0;
inline constexpr int32 SpriteSizeUniformCurve = 1;
inline constexpr int32 SpriteSizeNonUniform = 2;
inline constexpr int32 SpriteSizeNonUniformCurve = 3;
// 배율 핀 기본값(Transient.SpriteSizeScaleFactor)이다.
inline constexpr VmVec2 SpriteSizeUnit{{1.0f, 1.0f}};
// Particles.SpriteSize 속성 기본값이다(PlumeAttributeDefaults — UE NiagaraConstants.cpp 394 테이블
// 값). 생성이 쓰지 않은 초기 크기의 지금 Rocks 값이고, UE 번역기는 이 경로에서 타입 기본값 (0, 0)을
// 쓴다 (06.12.20절 PUD116 규칙 5 차이 — PU17).
inline constexpr VmVec2 SpriteSizeAttributeDefault{{50.0f, 50.0f}};

// Scale Sprite Size 호출 하나의 static과 입력이다(모듈 기본 모드는 Uniform Curve지만 PU8 전 막혀
// 시험 기본값은 Uniform이다).
struct ScaleSpriteSizeCall {
    int32 mode = SpriteSizeUniform;
    float uniform = 1.0f;
    VmVec2 factor = SpriteSizeUnit;
};

// Scale Sprite Size 뒤 값이다: k'(Transient.SpriteSizeScaleFactor)와 Particles.SpriteSize.
struct ScaleSpriteSizeResult {
    VmVec2 factor;
    VmVec2 size;
};

// Scale Sprite Size 한 호출이다(factor는 앞 k, initial은 Initial Sprite Size).
inline ScaleSpriteSizeResult ScaleSpriteSizeOf(const ScaleSpriteSizeCall& call,
                                               const VmVec2& factor,
                                               const VmVec2& initial) noexcept {
    ScaleSpriteSizeResult out;
    if (call.mode == SpriteSizeUniform) {
        for (usize axis = 0; axis < VmVector2; ++axis) {
            out.factor.v[axis] = call.uniform * factor.v[axis];
        }
    } else {
        plume_compiler_test::Need(call.mode == SpriteSizeNonUniform,
                                  "scale sprite size curve mode has no expected value before PU8");
        out.factor = AppearanceMul(call.factor, factor);
    }

    out.size = AppearanceMul(initial, out.factor);
    return out;
}

// Sprite Rotation Rate 한 프레임이다: Madd(Delta Time, Rotation Rate, 앞 회전) — 곱 다음
// 덧셈(반올림 둘).
inline float SpriteRotationOf(float rotation, float rate, float deltaTime) noexcept {
    return VmMadd(deltaTime, rate, rotation);
}

} // namespace rocks::plume_cook_test
