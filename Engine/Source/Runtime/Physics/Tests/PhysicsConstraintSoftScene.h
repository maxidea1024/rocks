#pragma once

// Physics 모듈 constraint 한계 장면 시험의 공용 고정 장치다(PhysicsConstraintSoftLimitTests·
// PhysicsConstraintRadialLimitTests — Jolt 장면을 직접 만들므로 Monolithic 시험(EngineTests)에서만
// 돈다): 중력·감쇠 없이 떨어져 뜬 구, 월드에 묶기, 고정 스텝마다 작용하는 힘·토크, Physics Warning
// 세기.
#include "../Private/JoltPhysicsScene.h"

#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Physics/PhysicsSettings.h>
#include <TestSupport/Test.h>
#include <World/Physics/BodyCreateDesc.h>
#include <World/Physics/BodyForce.h>
#include <World/Physics/PhysicsConstraintDesc.h>

namespace physics_constraint_soft_scene {

using namespace rocks;

constexpr double StepSeconds = 1.0 / 60.0;
constexpr uint32 TestMaxBodies = 64;
constexpr uint32 TestMaxBodyPairs = 256;
constexpr uint32 TestMaxContactConstraints = 256;
constexpr uint32 TestTempAllocatorBytes = 4u * 1024u * 1024u;
constexpr double SphereRadius = 20.0;
constexpr double BodySpacing = 500.0; // cm(body끼리 닿지 않는 간격)
constexpr double BodyHeight = 200.0;  // cm
// 균일한 구의 관성 계수다(I = 2/5 · m · r²).
constexpr double SolidSphereInertiaFactor = 0.4;
// UE 장면 배율이다(Chaos soft 한계 배율 — 시험이 기대를 직접 센다, 8.4절).
constexpr double UeAngularStiffnessScale = 100000.0;
constexpr double UeAngularDampingScale = 1000.0;
constexpr double UeLinearStiffnessScale = 1.5;
constexpr double UeLinearDampingScale = 1.2;
constexpr uint64 FakeRegistry = 1;
constexpr uint32 FakeGeneration = 1;

inline PhysicsSettings TestSettings() noexcept {
    PhysicsSettings settings;
    settings.maxBodies = TestMaxBodies;
    settings.maxBodyPairs = TestMaxBodyPairs;
    settings.maxContactConstraints = TestMaxContactConstraints;
    settings.tempAllocatorBytes = TestTempAllocatorBytes;
    return settings;
}

inline bool Near(double value, double expected, double tolerance) noexcept {
    return math::Abs(value - expected) <= tolerance;
}

inline Transform At(const Vec3d& translation) noexcept {
    return Transform(Quatd::Identity(), translation, Vec3d::One());
}

inline ConstraintSoftLimit Soft(double stiffness, double damping) noexcept {
    return ConstraintSoftLimit{true, stiffness, damping, 0.0};
}

// 시험 동안 Physics 범주 Warning 이상 기록을 센다(근사 Warning이 없어졌는지 — 8.4절).
struct PhysicsWarningCapture {
    PhysicsWarningCapture() noexcept : logs(logAllocator, Config()), installed(logs) {
        started = logs.Start().IsOk() && logs.AddSink(sink).IsOk();
    }

    static LogSystemConfig Config() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Warning;
        return config;
    }

    uint32 Warnings() noexcept {
        (void)logs.Pump();
        return sink.physics;
    }

    class Sink final : public RuntimeLogSink {
    public:
        Result<void> Write(const LogEvent& event) noexcept override {
            if (event.level >= LogLevel::Warning && event.category == "Physics") {
                ++physics;
            }

            return Result<void>::Success();
        }

        uint32 physics = 0;
    };

    Sink sink;
    SystemAllocator logAllocator;
    LogSystem logs;
    LogInstallScope installed;
    bool started = false;
};

struct SoftScene {
    SoftScene() noexcept : floating(allocator) {
        floating.enableGravity = false;
        floating.linearDamping = 0.0f;
        floating.angularDamping = 0.0f;
        auto created = physics::JoltPhysicsScene::Create(allocator, TestSettings(), nullptr);
        if (created) {
            scene = Move(created.Value());
            scene->SetSimulates(true);
        }
    }

    // 떨어져 뜬 구 하나다(column번째 자리, 중력·감쇠 없음).
    PhysicsBodyHandle Sphere(int column) noexcept {
        return SphereAt(Vec3d(static_cast<double>(column) * BodySpacing, 0.0, BodyHeight));
    }

    // location에 뜬 구 하나다(중력·감쇠 없음).
    PhysicsBodyHandle SphereAt(const Vec3d& location) noexcept {
        const BodyShapeElement element = BodyShapeElement::Sphere(SphereRadius);
        BodyCreateDesc desc;
        desc.component = ObjectHandle{FakeRegistry, ++tags, FakeGeneration};
        desc.actor = desc.component;
        desc.geometry = Span<const BodyShapeElement>(&element, 1);
        desc.worldTransform.translation = location;
        desc.motion = BodyMotion::Dynamic;
        desc.collision.collisionEnabled = CollisionEnabled::QueryAndPhysics;
        desc.settings = &floating;
        auto created = scene->CreateBody(desc);
        CHECK(created);
        return created ? created.Value() : PhysicsBodyHandle{};
    }

    // body를 지금 자리에서 월드에 묶는다(frame = body 원점 — 선형 Locked가 질량 중심을 잡는다).
    PhysicsConstraintHandle Anchor(PhysicsBodyHandle body,
                                   const ConstraintLimits& limits) noexcept {
        PhysicsConstraintDesc desc;
        desc.child = body;
        desc.parentFrame = At(Read(body).location);
        desc.limits = limits;
        auto created = scene->CreateConstraint(desc);
        CHECK(created);
        return created ? created.Value() : PhysicsConstraintHandle{};
    }

    // 모든 고정 스텝에 작용하는 토크다(EndFrame을 부르지 않는다 — 7.1.17절).
    void Torque(PhysicsBodyHandle body, const Vec3d& torque) noexcept {
        BodyForce force;
        force.kind = BodyForceKind::Torque;
        force.value = torque;
        force.everyFixedStep = true;
        scene->ApplyBodyForce(body, force);
    }

    // 모든 고정 스텝에 질량 중심에 작용하는 힘이다.
    void Force(PhysicsBodyHandle body, const Vec3d& value) noexcept {
        BodyForce force;
        force.kind = BodyForceKind::Force;
        force.value = value;
        force.everyFixedStep = true;
        scene->ApplyBodyForce(body, force);
    }

    void Steps(int count) noexcept {
        for (int step = 0; step < count; ++step) {
            CHECK(scene->Step(static_cast<float>(StepSeconds)));
        }
    }

    BodyKinematics Read(PhysicsBodyHandle body) noexcept {
        auto read = scene->ReadKinematics(body);
        CHECK(read);
        return read ? read.Value() : BodyKinematics{};
    }

    ConstraintState State(PhysicsConstraintHandle constraint) noexcept {
        auto read = scene->ReadConstraint(constraint);
        CHECK(read);
        return read ? read.Value() : ConstraintState{};
    }

    // 구의 질량 중심 관성(kg·cm²)이다. 각 한계 part의 유효 관성이다(부모는 월드).
    double Inertia(PhysicsBodyHandle body) noexcept {
        return SolidSphereInertiaFactor * Read(body).mass * SphereRadius * SphereRadius;
    }

    // UE soft 강성으로 한계 밖 각 beyond를 만드는 토크 크기(kg·cm²/s²)다: τ = I · k · C(가속도
    // 방식).
    double TorqueFor(PhysicsBodyHandle body, double ueStiffness, double beyond) noexcept {
        return Inertia(body) * ueStiffness * UeAngularStiffnessScale * beyond;
    }

    SystemAllocator allocator;
    BodySettings floating;
    UniquePtr<physics::JoltPhysicsScene> scene;
    uint32 tags = 0;
};

} // namespace physics_constraint_soft_scene
