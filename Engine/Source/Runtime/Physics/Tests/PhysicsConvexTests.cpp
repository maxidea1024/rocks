// Physics 모듈 PH6c3 convex 원소 시험이다(Docs/Design/PhysicsModule 7.1.27절): 점에서 만든 hull의
// line trace·원소 변환·질량, 거울·비균일·0 축 scale(UE NetScale), weld 부분의 자리(UE
// ConvexTransform), 점 부족·비유한 점 거부(Warning), 한 평면 점의 납작한 hull. Release 구성은 실행
// 중 hull을 만들지 않는다. World·컴포넌트 공개 API만 쓴다.
#include "PhysicsBodyFixture.h"

#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>
#include <World/Physics/ConvexHullPoints.h>
#include <World/Physics/QueryFilter.h>
#include <World/Physics/WorldCollision.h>

namespace physics_convex_tests_file {

using namespace rocks;
using namespace physics_test_support;

namespace {

constexpr double TraceFar = 1000.0;
constexpr double DistanceTolerance = 1.0e-2; // cm
constexpr double MassTolerance = 1.0e-3;     // 상대 오차
constexpr uint32 CubeCorners = 8;
constexpr double PlainHalf = 20.0;
constexpr double PlainCenterZ = 50.0;
constexpr double MassProbeX = 500.0;
constexpr double ScaledHalf = 10.0;
constexpr double ScaledOffsetX = 30.0;
constexpr double ScaledProbeX = -60.0;
constexpr double WeldRootRadius = 5.0;
constexpr double WeldChildX = 100.0;
constexpr double WeldRootScaleZ = 2.0;
constexpr double WeldCenterZ = 7.0;
constexpr double WeldOffsetX = 5.0;
constexpr double WeldYawDegrees = 90.0;
// yaw 90도 뒤 hull 안(y = 12)과 밖(y = −8)을 보는 trace 자리다(원소 x ∈ [−5, 15] → 세계 y).
constexpr double WeldInsideY = 12.0;
constexpr double WeldOutsideY = -8.0;
// 실행 중 hull을 만드는 구성인지다(7.1.27절 — Release는 거부).
constexpr bool RuntimeHulls = ROCKS_BUILD_RELEASE == 0;

// 다음에 만드는 HullComponent의 점이다(시험이 Spawn 전에 정한다 — 시험은 차례로 돈다).
struct HullSpec {
    double half = PlainHalf;
    Vec3d pointOffset = Vec3d::Zero();
    Vec3d center = Vec3d::Zero();
    uint32 pointCount = CubeCorners;
    bool nonFinite = false;
    // 모든 점의 z를 0으로 둔다(한 평면 — Jolt가 납작한 hull을 만든다).
    bool flat = false;
};

HullSpec& NextHull() noexcept {
    static HullSpec spec;
    return spec;
}

// 점 버퍼 할당기다(물리 장면이 원소 사본을 World 끝까지 쥐므로 프로세스 수명).
Allocator& HullAllocator() noexcept {
    static SystemAllocator allocator;
    return allocator;
}

// 정육면체 꼭짓점(± half + pointOffset) convex 원소 하나를 주는 컴포넌트다. 점은 만들 때의
// NextHull 값이다.
class HullComponent final : public SphereComponent {
    ROCKS_NATIVE_TYPE(HullComponent, SphereComponent, 0x2c84e1f9a7036b5dull, 0x91f4a2d07c6e3b18ull)

public:
    explicit HullComponent(Allocator& allocator) noexcept
        : SphereComponent(allocator), spec_(NextHull()) {
    }

    Result<void> BuildBodyGeometry(BodyGeometry& geometry) const noexcept override {
        auto points = SharedPtr<ConvexHullPoints>::TryMake(HullAllocator(), HullAllocator());
        if (!points) {
            return Result<void>::Failure(points.Error());
        }

        const double half = spec_.half;
        for (uint32 corner = 0; corner < spec_.pointCount; ++corner) {
            Vec3d point((corner & 1) != 0 ? half : -half, (corner & 2) != 0 ? half : -half,
                        spec_.flat ? 0.0 : ((corner & 4) != 0 ? half : -half));
            point = point + spec_.pointOffset;
            if (spec_.nonFinite && corner == 0) {
                point.x = platform::PlatformMath::QuietNaN<double>();
            }

            if (auto added = points.Value()->points.TryPushBack(point); !added) {
                return added;
            }
        }

        BodyShapeElement element = BodyShapeElement::Convex(Move(points.Value()));
        element.center = spec_.center;
        return geometry.Add(element);
    }

private:
    HullSpec spec_;
};

// convex 거부 Warning 수를 센다.
class ConvexRejectWarnings final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.level == LogLevel::Warning &&
            StringView(event.message)
                .Contains("Convex collision element", StringComparison::CaseSensitive)) {
            ++count;
        }

        return Result<void>::Success();
    }

    uint32 count = 0;
};

// 시험 범위 Manual 로그다(Pump 뒤 Warning 수를 본다).
struct ConvexLogs {
    ConvexLogs() noexcept : logs(allocator, MakeConfig()) {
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
    ConvexRejectWarnings warnings;
    LogSystem logs;
    bool started = false;
};

bool StartWorld(BodyWorldFixture& fixture) noexcept {
    return fixture.registered && fixture.world && fixture.world->Initialize() &&
           fixture.world->BeginPlay();
}

QueryFilter AnyBody() noexcept {
    return QueryFilter::ByObjectTypes(CollisionObjectTypeBit(CollisionChannel::WorldStatic) |
                                      CollisionObjectTypeBit(CollisionChannel::WorldDynamic) |
                                      CollisionObjectTypeBit(CollisionChannel::PhysicsBody));
}

// x, y 위에서 아래로 쏜 line trace의 hit다.
bool TraceDown(BodyWorldFixture& fixture, double x, double y, HitResult& hit) noexcept {
    return LineTraceFirst(*fixture.world, Vec3d(x, y, TraceFar), Vec3d(x, y, -TraceFar), AnyBody(),
                          {}, hit);
}

float MassOf(BodyWorldFixture& fixture, ObjectHandle component) noexcept {
    float mass = 0.0f;
    (void)Apply<PrimitiveComponent>(
        *fixture.world, component,
        [&](PrimitiveComponent& shape) noexcept { mass = shape.GetMass(); });
    return mass;
}

} // namespace

// 원소 center는 점에 먼저 적용한다(윗면 = center.z + half). hull 질량은 같은 크기 상자 질량과
// 같다(같은 밀도·부피).
TEST(PhysicsConvex_TraceMassAndCenter) {
    BodyWorldFixture fixture;
    REQUIRE(StartWorld(fixture));
    auto token = RegisterNativeClass<HullComponent>(fixture.types);
    REQUIRE(token);
    NextHull() = HullSpec{};
    NextHull().center = Vec3d(0.0, 0.0, PlainCenterZ);
    const ObjectHandle hull = fixture.SpawnShape<HullComponent>([](HullComponent& shape) noexcept {
        shape.SetSimulatePhysics(true);
        shape.SetEnableGravity(false);
    });
    if constexpr (!RuntimeHulls) {
        CHECK(!hull.IsNull() && fixture.Body(hull).IsNull());
        (void)fixture.world->Shutdown();
        CHECK(fixture.types.Unregister(token.Value()).IsOk());
        return;
    }

    REQUIRE(!hull.IsNull() && !fixture.Body(hull).IsNull());
    HitResult hit;
    REQUIRE(TraceDown(fixture, 0.0, 0.0, hit));
    CHECK(hit.component == hull);
    CHECK(math::Abs(hit.impactPoint.z - (PlainCenterZ + PlainHalf)) <= DistanceTolerance);

    const ObjectHandle box = fixture.SpawnShape<BoxComponent>([](BoxComponent& shape) noexcept {
        (void)shape.SetBoxExtent(Vec3d(PlainHalf, PlainHalf, PlainHalf));
        (void)shape.SetRelativeLocation(Vec3d(MassProbeX, 0.0, 0.0));
        shape.SetSimulatePhysics(true);
        shape.SetEnableGravity(false);
    });
    REQUIRE(!box.IsNull());
    const double hullMass = MassOf(fixture, hull);
    const double boxMass = MassOf(fixture, box);
    REQUIRE(boxMass > 0.0);
    CHECK(math::Abs(hullMass - boxMass) <= boxMass * MassTolerance);
    (void)fixture.world->Shutdown();
    CHECK(fixture.types.Unregister(token.Value()).IsOk());
}

// 음수·비균일 scale은 점에 곱한다(UE NetScale — 거울 hull). x ∈ [offset − half, offset + half] ×
// (−2)이고 z 반폭은 half × 0.5다.
TEST(PhysicsConvex_MirroredNonUniformScale) {
    if constexpr (!RuntimeHulls) {
        return; // Release 거부는 TraceMassAndCenter가 본다.
    }

    BodyWorldFixture fixture;
    REQUIRE(StartWorld(fixture));
    auto token = RegisterNativeClass<HullComponent>(fixture.types);
    REQUIRE(token);
    NextHull() = HullSpec{};
    NextHull().half = ScaledHalf;
    NextHull().pointOffset = Vec3d(ScaledOffsetX, 0.0, 0.0);
    const Vec3d scale(-2.0, 1.0, 0.5);
    const ObjectHandle hull = fixture.SpawnShape<HullComponent>(
        [&](HullComponent& shape) noexcept { (void)shape.SetRelativeScale(scale); });
    REQUIRE(!hull.IsNull() && !fixture.Body(hull).IsNull());
    HitResult side;
    REQUIRE(LineTraceFirst(*fixture.world, Vec3d(-TraceFar, 0.0, 0.0), Vec3d::Zero(), AnyBody(), {},
                           side));
    CHECK(math::Abs(side.impactPoint.x - (ScaledOffsetX + ScaledHalf) * scale.x) <=
          DistanceTolerance);
    HitResult top;
    REQUIRE(TraceDown(fixture, ScaledProbeX, 0.0, top));
    CHECK(math::Abs(top.impactPoint.z - ScaledHalf * scale.z) <= DistanceTolerance);
    (void)fixture.world->Shutdown();
    CHECK(fixture.types.Unregister(token.Value()).IsOk());
}

// weld된 convex 부분은 부분 원점(relative 이동 × 루트 scale)·부분 회전에 놓이고 원소 center·크기
// scale은 점에 한 번만 들어간다(UE ConvexTransform). 루트 scale z 2, 자식 yaw 90, center z 7, 점
// x 이동 5: 원소 x ∈ [−5, 15]가 세계 y가 되고 윗면은 (7 + 10) × 2다. hit 컴포넌트는 자식이다.
TEST(PhysicsConvex_WeldedPartPlacement) {
    if constexpr (!RuntimeHulls) {
        return; // Release 거부는 TraceMassAndCenter가 본다.
    }

    BodyWorldFixture fixture;
    REQUIRE(StartWorld(fixture));
    auto token = RegisterNativeClass<HullComponent>(fixture.types);
    REQUIRE(token);
    NextHull() = HullSpec{};
    NextHull().half = ScaledHalf;
    NextHull().center = Vec3d(0.0, 0.0, WeldCenterZ);
    NextHull().pointOffset = Vec3d(WeldOffsetX, 0.0, 0.0);
    ObjectHandle root;
    ObjectHandle child;
    REQUIRE((fixture.SpawnAttached<SphereComponent, HullComponent>(
        root, child,
        [](SphereComponent& sphere) noexcept {
            (void)sphere.SetSphereRadius(static_cast<float>(WeldRootRadius));
            (void)sphere.SetRelativeScale(Vec3d(1.0, 1.0, WeldRootScaleZ));
            sphere.SetSimulatePhysics(true);
            sphere.SetEnableGravity(false);
        },
        [](HullComponent& shape) noexcept {
            (void)shape.SetRelativeLocation(Vec3d(WeldChildX, 0.0, 0.0));
            (void)shape.SetRelativeRotation(
                Rotator<double>(0.0, WeldYawDegrees, 0.0).ToQuaternion());
            shape.SetAutoWeld(true);
        })));
    REQUIRE(fixture.Body(child).IsNull());
    HitResult hit;
    REQUIRE(TraceDown(fixture, WeldChildX, WeldInsideY, hit));
    CHECK(hit.component == child);
    CHECK(math::Abs(hit.impactPoint.z - (WeldCenterZ + ScaledHalf) * WeldRootScaleZ) <=
          DistanceTolerance);
    HitResult outside;
    CHECK(!TraceDown(fixture, WeldChildX, WeldOutsideY, outside) || outside.component != child);
    (void)fixture.world->Shutdown();
    CHECK(fixture.types.Unregister(token.Value()).IsOk());
}

// 점 3개와 비유한 점은 body를 만들지 않고 거부 Warning을 하나씩 남긴다. 한 평면의 점 8개는 거부하지
// 않는다(Jolt가 납작한 hull을 만든다 — 0 축 scale과 같다).
TEST(PhysicsConvex_RejectsBadPoints) {
    if constexpr (!RuntimeHulls) {
        return; // Release 거부는 TraceMassAndCenter가 본다.
    }

    ConvexLogs logs;
    REQUIRE(logs.started);
    LogInstallScope installed(logs.logs);
    BodyWorldFixture fixture;
    REQUIRE(StartWorld(fixture));
    auto token = RegisterNativeClass<HullComponent>(fixture.types);
    REQUIRE(token);
    NextHull() = HullSpec{};
    NextHull().pointCount = ConvexHullMinPoints - 1;
    const ObjectHandle few = fixture.SpawnShape<HullComponent>([](HullComponent&) noexcept {});
    REQUIRE(!few.IsNull());
    CHECK(fixture.Body(few).IsNull());
    NextHull() = HullSpec{};
    NextHull().nonFinite = true;
    const ObjectHandle broken = fixture.SpawnShape<HullComponent>([](HullComponent&) noexcept {});
    REQUIRE(!broken.IsNull());
    CHECK(fixture.Body(broken).IsNull());
    NextHull() = HullSpec{};
    NextHull().flat = true;
    const ObjectHandle flat = fixture.SpawnShape<HullComponent>([](HullComponent&) noexcept {});
    REQUIRE(!flat.IsNull());
    CHECK(!fixture.Body(flat).IsNull());
    CHECK(logs.Warnings() == 2);
    (void)fixture.world->Shutdown();
    CHECK(fixture.types.Unregister(token.Value()).IsOk());
}

// scale 0 축은 KindaSmallNumber로 바꿔 납작한 hull을 만든다(UE NetScale — 거부하지 않는다). 위에서
// 쏜 trace가 원점 높이에서 맞는다.
TEST(PhysicsConvex_ZeroScaleAxisIsFlat) {
    if constexpr (!RuntimeHulls) {
        return; // Release 거부는 TraceMassAndCenter가 본다.
    }

    BodyWorldFixture fixture;
    REQUIRE(StartWorld(fixture));
    auto token = RegisterNativeClass<HullComponent>(fixture.types);
    REQUIRE(token);
    NextHull() = HullSpec{};
    const ObjectHandle hull = fixture.SpawnShape<HullComponent>(
        [](HullComponent& shape) noexcept { (void)shape.SetRelativeScale(Vec3d(1.0, 1.0, 0.0)); });
    REQUIRE(!hull.IsNull() && !fixture.Body(hull).IsNull());
    HitResult hit;
    REQUIRE(TraceDown(fixture, 0.0, 0.0, hit));
    CHECK(hit.component == hull);
    CHECK(math::Abs(hit.impactPoint.z) <= DistanceTolerance);
    (void)fixture.world->Shutdown();
    CHECK(fixture.types.Unregister(token.Value()).IsOk());
}

} // namespace physics_convex_tests_file
