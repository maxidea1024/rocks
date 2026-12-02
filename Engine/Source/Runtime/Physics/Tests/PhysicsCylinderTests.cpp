// Physics 모듈 CY2 원기둥 시험이다(Docs/Design/CylinderShape.ko.md 4.5절): 원기둥 원소 body의 ray
// hit(윗면·옆면 — Jolt ray는 convex radius를 무시하는 정확한 원기둥), 캡슐 규칙 scale, 질량(부피 ×
// 재질 밀도), Dynamic body Warning, 원기둥 질의 sweep.
#include "../Private/JoltBodyBuild.h"
#include "../Private/JoltPhysicsScene.h"

#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <DeterministicMath/DeterministicMath.h>
#include <Physics/PhysicsSettings.h>
#include <TestSupport/Test.h>
#include <World/Physics/BodyCreateDesc.h>
#include <World/Physics/BodyKinematics.h>
#include <World/Physics/HitResult.h>
#include <World/Physics/QueryFilter.h>
#include <World/Physics/QueryParams.h>

namespace physics_cylinder_tests_file {

using namespace rocks;

namespace {

constexpr uint32 TestMaxBodies = 16;
constexpr uint32 TestMaxBodyPairs = 64;
constexpr uint32 TestMaxContactConstraints = 64;
constexpr uint32 TestTempAllocatorBytes = 1024u * 1024u;
constexpr uint64 FakeRegistry = 1;
constexpr uint32 FakeGeneration = 1;

// 원기둥: 반경 10, 반높이 20(cm)이다. body 사이 거리와 ray 길이다.
constexpr double CylinderRadius = 10.0;
constexpr double CylinderHalf = 20.0;
constexpr double Spacing = 1000.0;
constexpr double RayLength = 300.0;
constexpr double HitTolerance = 1.0e-3; // cm(Jolt float)
// sweep 위치 허용치다(cm — 다른 sweep 시험과 같다, Jolt 형상 cast 허용 거리).
constexpr double SweepTolerance = 0.05;
constexpr double MassTolerance = 1.0e-3; // 상대
// 비균일 scale(X·Y 다름 — 반경은 큰 쪽)이다.
constexpr double ScaleX = 2.0;
constexpr double ScaleY = 3.0;
constexpr double ScaleZ = 4.0;
// g/cm³ → kg/cm³다.
constexpr double KilogramsPerGram = 1.0e-3;
// sweep 벽 앞면 x와 질의 원기둥 크기다.
constexpr double WallFaceX = 200.0;
constexpr double WallHalf = 50.0;
constexpr double ProbeRadius = 5.0;
constexpr double ProbeHalf = 15.0;
// 얇은 원기둥 반높이(cm — margin이 바깥 치수를 바꾸지 않는다)다.
constexpr double ThinHalf = 2.0;
// Y축 90° 회전의 quaternion 성분(sin 45° = cos 45°)이다(+Z 축이 +X로 눕는다).
constexpr double QuarterTurnSine = 0.70710678118654752;

PhysicsSettings TestSettings() noexcept {
    PhysicsSettings settings;
    settings.maxBodies = TestMaxBodies;
    settings.maxBodyPairs = TestMaxBodyPairs;
    settings.maxContactConstraints = TestMaxContactConstraints;
    settings.tempAllocatorBytes = TestTempAllocatorBytes;
    return settings;
}

// 물리 Warning 수를 센다.
class PhysicsWarnings final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.level == LogLevel::Warning &&
            StringView(event.message)
                .Contains("cylinder element", StringComparison::CaseSensitive)) {
            ++count;
        }

        return Result<void>::Success();
    }

    uint32 count = 0;
};

struct CylinderLogs {
    CylinderLogs() noexcept : logs(allocator, MakeConfig()) {
        started = logs.Start().IsOk() && logs.AddSink(warnings).IsOk();
    }

    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    uint32 Warnings() noexcept {
        (void)logs.Pump();
        return warnings.count;
    }

    SystemAllocator allocator;
    PhysicsWarnings warnings;
    LogSystem logs;
    bool started = false;
};

struct CylinderScene {
    CylinderScene() noexcept {
        auto created = physics::JoltPhysicsScene::Create(allocator, TestSettings(), nullptr);
        if (created) {
            scene = Move(created.Value());
        }
    }

    PhysicsBodyHandle Add(Span<const BodyShapeElement> elements, const Vec3d& at,
                          const Vec3d& scale = Vec3d(1.0, 1.0, 1.0),
                          BodyMotion motion = BodyMotion::Static) noexcept {
        BodyCreateDesc desc;
        desc.component = ObjectHandle{FakeRegistry, ++tags, FakeGeneration};
        desc.actor = desc.component;
        desc.geometry = elements;
        desc.worldTransform.translation = at;
        desc.worldTransform.scale = scale;
        desc.motion = motion;
        desc.collision.collisionEnabled = CollisionEnabled::QueryAndPhysics;
        desc.settings = &settings;
        auto created = scene->CreateBody(desc);
        CHECK(created);
        return created ? created.Value() : PhysicsBodyHandle{};
    }

    // start에서 end로 쏜 line trace의 첫 hit다.
    bool Trace(const Vec3d& start, const Vec3d& end, HitResult& hit) noexcept {
        const QueryFilter filter =
            QueryFilter::ByObjectTypes(CollisionObjectTypeBit(CollisionChannel::WorldStatic) |
                                       CollisionObjectTypeBit(CollisionChannel::WorldDynamic));
        auto traced =
            scene->TraceLine(start, end, filter, QueryParams{}, TraceMode::First, &hit, nullptr);
        return traced && traced.Value();
    }

    double Mass(PhysicsBodyHandle body) noexcept {
        auto read = scene->ReadKinematics(body);
        CHECK(read);
        return read ? read.Value().mass : 0.0;
    }

    SystemAllocator allocator;
    UniquePtr<physics::JoltPhysicsScene> scene;
    BodySettings settings{allocator};
    uint32 tags = 0;
};

// UE 질량 규칙이다(재질 RaiseMassToPower, 하한 1 g — 7.1.15절).
double UnrealMass(double raw) noexcept {
    return math::Max(deterministic::Pow(raw, physics::DefaultPhysicalMaterialRaiseMassToPower),
                     physics::MinBodyMassKilograms);
}

bool Near(double value, double expected, double tolerance) noexcept {
    return math::Abs(value - expected) <= tolerance;
}

} // namespace

// 원기둥 body: 위에서 쏜 ray는 윗면(반높이), 옆에서 쏜 ray는 옆면(반경)에 맞는다(정확한 원기둥 —
// body convex radius는 ray에 영향이 없다). 비균일 scale은 캡슐 규칙이다(반높이 × |Z|, 반경 ×
// max(|X|, |Y|)).
TEST(PhysicsCylinder_BodyHitsAndScale) {
    CylinderScene scene;
    REQUIRE(scene.scene);
    const BodyShapeElement cylinder[] = {BodyShapeElement::Cylinder(CylinderRadius, CylinderHalf)};
    REQUIRE(!scene.Add(cylinder, Vec3d::Zero()).IsNull());
    const Vec3d scaledAt(Spacing, 0.0, 0.0);
    REQUIRE(!scene.Add(cylinder, scaledAt, Vec3d(ScaleX, ScaleY, ScaleZ)).IsNull());

    HitResult hit;
    REQUIRE(scene.Trace(Vec3d(0.0, 0.0, RayLength), Vec3d::Zero(), hit));
    CHECK(Near(hit.impactPoint.z, CylinderHalf, HitTolerance));
    CHECK(hit.impactNormal.z > 0.0);
    REQUIRE(scene.Trace(Vec3d(-RayLength, 0.0, 0.0), Vec3d::Zero(), hit));
    CHECK(Near(hit.impactPoint.x, -CylinderRadius, HitTolerance));

    REQUIRE(scene.Trace(scaledAt + Vec3d(0.0, 0.0, RayLength), scaledAt, hit));
    CHECK(Near(hit.impactPoint.z, CylinderHalf * ScaleZ, HitTolerance));
    REQUIRE(scene.Trace(scaledAt + Vec3d(0.0, -RayLength, 0.0), scaledAt, hit));
    CHECK(Near(hit.impactPoint.y, -CylinderRadius * ScaleY, HitTolerance));
}

// 질량: Dynamic 원기둥 body의 질량은 부피(π r² · 2h) × 재질 밀도의 UE 질량 규칙 값이다. Dynamic
// body는 원기둥 Warning을 하나 남기고 정적 body는 남기지 않는다.
TEST(PhysicsCylinder_MassAndDynamicWarning) {
    CylinderLogs logs;
    REQUIRE(logs.started);
    LogInstallScope installed(logs.logs);
    CylinderScene scene;
    REQUIRE(scene.scene);
    const BodyShapeElement cylinder[] = {BodyShapeElement::Cylinder(CylinderRadius, CylinderHalf)};
    REQUIRE(!scene.Add(cylinder, Vec3d::Zero()).IsNull());
    CHECK(logs.Warnings() == 0);
    const PhysicsBodyHandle dynamic =
        scene.Add(cylinder, Vec3d(Spacing, 0.0, 0.0), Vec3d(1.0, 1.0, 1.0), BodyMotion::Dynamic);
    REQUIRE(!dynamic.IsNull());
    CHECK(logs.Warnings() == 1);
    const double volume = math::Pi<double> * CylinderRadius * CylinderRadius * (2.0 * CylinderHalf);
    const double raw =
        volume * static_cast<double>(physics::DefaultPhysicalMaterialDensity) * KilogramsPerGram;
    const double expected = UnrealMass(raw);
    CHECK(Near(scene.Mass(dynamic), expected, MassTolerance * expected));

    // 크기 변경(형상 교체)은 다시 알리지 않는다.
    Transform bigger;
    bigger.translation = Vec3d(Spacing, 0.0, 0.0);
    bigger.scale = Vec3d(ScaleZ, ScaleZ, ScaleZ);
    scene.scene->SetBodyTransform(dynamic, bigger, TeleportMode::TeleportPhysics);
    CHECK(logs.Warnings() == 1);
    // Kinematic에서 Dynamic으로 바꾸면 알린다.
    const PhysicsBodyHandle moving = scene.Add(cylinder, Vec3d(2.0 * Spacing, 0.0, 0.0),
                                               Vec3d(1.0, 1.0, 1.0), BodyMotion::Kinematic);
    REQUIRE(!moving.IsNull());
    CHECK(logs.Warnings() == 1);
    scene.scene->SetBodyMotion(moving, BodyMotion::Dynamic, false);
    CHECK(logs.Warnings() == 2);
    // 시뮬레이션하지 않는 원기둥(QueryOnly — trigger)은 알리지 않는다.
    BodyShapeElement trigger = BodyShapeElement::Cylinder(CylinderRadius, CylinderHalf);
    trigger.collisionEnabled = CollisionEnabled::QueryOnly;
    const BodyShapeElement box[] = {
        BodyShapeElement::Box(Vec3d(CylinderRadius, CylinderRadius, CylinderRadius)), trigger};
    REQUIRE(
        !scene.Add(box, Vec3d(3.0 * Spacing, 0.0, 0.0), Vec3d(1.0, 1.0, 1.0), BodyMotion::Dynamic)
             .IsNull());
    CHECK(logs.Warnings() == 2);
}

// 원소 배치·얇은 원기둥: Y축 90°로 누운 원기둥 원소는 옆(+X)에서 쏜 ray가 반높이에 맞고, 반높이 2
// cm 원기둥은 margin이 작은 치수로 잘려도 바깥 치수(윗면 2 cm·옆면 반경)가 그대로다.
TEST(PhysicsCylinder_PlacementAndThin) {
    CylinderScene scene;
    REQUIRE(scene.scene);
    BodyShapeElement lying = BodyShapeElement::Cylinder(CylinderRadius, CylinderHalf);
    lying.rotation = Quatd(0.0, QuarterTurnSine, 0.0, QuarterTurnSine);
    const BodyShapeElement lyingOnly[] = {lying};
    REQUIRE(!scene.Add(lyingOnly, Vec3d::Zero()).IsNull());
    HitResult hit;
    REQUIRE(scene.Trace(Vec3d(-RayLength, 0.0, 0.0), Vec3d::Zero(), hit));
    CHECK(Near(hit.impactPoint.x, -CylinderHalf, HitTolerance));
    REQUIRE(scene.Trace(Vec3d(0.0, 0.0, RayLength), Vec3d::Zero(), hit));
    CHECK(Near(hit.impactPoint.z, CylinderRadius, HitTolerance));

    const Vec3d thinAt(Spacing, 0.0, 0.0);
    const BodyShapeElement thin[] = {BodyShapeElement::Cylinder(CylinderRadius, ThinHalf)};
    REQUIRE(!scene.Add(thin, thinAt).IsNull());
    REQUIRE(scene.Trace(thinAt + Vec3d(0.0, 0.0, RayLength), thinAt, hit));
    CHECK(Near(hit.impactPoint.z, ThinHalf, HitTolerance));
    REQUIRE(scene.Trace(thinAt + Vec3d(0.0, -RayLength, 0.0), thinAt, hit));
    CHECK(Near(hit.impactPoint.y, -CylinderRadius, HitTolerance));
}

// 원기둥 질의(convex radius 0, 반경 5·반높이 15)의 +X sweep은 벽 앞면에서 반경만큼 앞에 멈추고, Y축
// 90°로 눕히면 반높이만큼 앞에 멈춘다(Rocks +Z 축 → Jolt +Y 사상 확인).
TEST(PhysicsCylinder_QuerySweep) {
    CylinderScene scene;
    REQUIRE(scene.scene);
    const BodyShapeElement wall[] = {BodyShapeElement::Box(Vec3d(WallHalf, WallHalf, WallHalf))};
    REQUIRE(!scene.Add(wall, Vec3d(WallFaceX + WallHalf, 0.0, 0.0)).IsNull());
    const QueryFilter filter =
        QueryFilter::ByObjectTypes(CollisionObjectTypeBit(CollisionChannel::WorldStatic));
    HitResult hit;
    auto swept = scene.scene->TraceShape(Vec3d::Zero(), Vec3d(RayLength, 0.0, 0.0), Quatd(),
                                         CollisionShape::Cylinder(ProbeRadius, ProbeHalf), filter,
                                         QueryParams{}, TraceMode::First, &hit, nullptr);
    REQUIRE(swept && swept.Value());
    CHECK(Near(hit.location.x, WallFaceX - ProbeRadius, SweepTolerance));
    CHECK(hit.normal.x < 0.0);
    const Quatd lying(0.0, QuarterTurnSine, 0.0, QuarterTurnSine);
    auto turned = scene.scene->TraceShape(Vec3d::Zero(), Vec3d(RayLength, 0.0, 0.0), lying,
                                          CollisionShape::Cylinder(ProbeRadius, ProbeHalf), filter,
                                          QueryParams{}, TraceMode::First, &hit, nullptr);
    REQUIRE(turned && turned.Value());
    CHECK(Near(hit.location.x, WallFaceX - ProbeHalf, SweepTolerance));
}

} // namespace physics_cylinder_tests_file
