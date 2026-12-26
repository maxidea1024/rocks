// Physics 모듈 PH6d1a 삼각형 메시 시험이다(Docs/Design/PhysicsModule 7.1.29절): 원소 질의
// 역할(traceComplex), Kinematic 메시 body, 잘못된 삼각형 거부(Warning). PA06·PA09·PA11은 Jolt를
// 직접 쓰는 PhysicsTriangleMeshSceneTests.cpp다. Release 구성은 실행 중 메시 형상을 만들지 않는다.
// World·컴포넌트 공개 API만 쓴다.

#include "PhysicsBodyFixture.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/SystemAllocator.h>
#include <World/Physics/MtdResult.h>
#include <World/Physics/QueryFilter.h>
#include <World/Physics/QueryParams.h>
#include <World/Physics/TriangleMeshData.h>
#include <World/Physics/WorldCollision.h>

namespace physics_triangle_mesh_tests_file {

using namespace rocks;
using namespace physics_test_support;

namespace {

constexpr double RayLength = 1000.0;
constexpr double DistanceTolerance = 0.05; // cm
// PA06 삼각형(수학 구현 2.1절 렌더 메시 A·B·C를 기하 앞면 순서로 — 어댑터 경계 4절).
constexpr double TriangleX = 100.0;
constexpr double TriangleEdge = 10.0;
constexpr double RayInside = 2.0;
// 원소 변환 시험(center z 5, yaw 90 — 삼각형이 y = 100 평면, z ∈ [5, 15])이다.
constexpr double LiftZ = 5.0;
constexpr double YawDegrees = 90.0;
constexpr double TransformedProbeX = -2.0;
constexpr double TransformedProbeZ = 7.0;
// 질량 시험 상자 반폭(cm)과 UE 대체 질량(질량에 드는 원소가 없을 때 523 kg —
// MassProperties.cpp:474-483)에 질량 거듭제곱(RaiseMassToPower 0.75)을 적용한 값(523^0.75 kg)이다.
constexpr double MassBoxHalf = 10.0;
constexpr float FallbackMassKilograms = 109.3645f;
constexpr double MassTolerance = 1.0e-3; // 상대 오차
constexpr double CenterTolerance = 1.0e-2;
// 컴포넌트 sweep 시험: 상자 원소 반폭, 표적 상자 중심 x·반폭, sweep 길이다.
constexpr double SweepBoxHalf = 5.0;
constexpr double TargetX = 150.0;
constexpr double TargetHalf = 10.0;
constexpr double SweepLength = 300.0;
// 뒷면 시험(7.1.29절 PH6d2): 메시 뒤(x = 200)에서 −X로 쏘는 ray·sweep 길이, 메시와 원점 사이 벽
// 상자 중심 x·반폭(앞면 x = 40), sweep 구 반경, 메시 바로 뒤 겹침 구 중심 x·반경이다.
constexpr double BehindX = 200.0;
constexpr double BackTraceLength = 300.0;
constexpr double WallX = 30.0;
constexpr double WallHalf = 10.0;
constexpr double ProbeRadius = 1.0;
constexpr double OverlapX = 101.0;
constexpr double OverlapRadius = 2.0;
// MTD 역할 시험의 겹침 구 중심 x다(메시 앞쪽 — 뒷면 모드와 섞이지 않는다).
constexpr double FrontOverlapX = 99.0;
// 모서리 ray 시험이 모서리를 나누는 점의 수다.
constexpr int SeamSteps = 499;
// 실행 중 메시 형상을 만드는 구성인지다(7.1.29절 — Release는 거부).
constexpr bool RuntimeMeshShapes = ROCKS_BUILD_RELEASE == 0;

Allocator& MeshAllocator() noexcept {
    static SystemAllocator allocator;
    return allocator;
}

// PA06 삼각형 하나의 메시다. 렌더 메시 순서 A(100,0,0)·B(100,10,0)·C(100,0,10)의 v0·v1을 바꾼
// 기하 앞면 순서(B, A, C)라 앞면 법선은 −X다.
SharedPtr<TriangleMeshData> Pa06Mesh() noexcept {
    auto mesh = SharedPtr<TriangleMeshData>::TryMake(MeshAllocator(), MeshAllocator());
    if (!mesh) {
        return {};
    }

    TriangleMeshData& data = *mesh.Value();
    const bool filled = data.vertices.TryPushBack(Vec3d(TriangleX, TriangleEdge, 0.0)).IsOk() &&
                        data.vertices.TryPushBack(Vec3d(TriangleX, 0.0, 0.0)).IsOk() &&
                        data.vertices.TryPushBack(Vec3d(TriangleX, 0.0, TriangleEdge)).IsOk() &&
                        data.indices.TryPushBack(0u).IsOk() &&
                        data.indices.TryPushBack(1u).IsOk() && data.indices.TryPushBack(2u).IsOk();
    return filled ? Move(mesh.Value()) : SharedPtr<TriangleMeshData>{};
}

// 다음에 만드는 MeshTestComponent의 원소 값이다(시험이 Spawn 전에 정한다 — 시험은 차례로 돈다).
struct MeshSpec {
    bool simpleQuery = true;
    bool complexQuery = true;
    // 범위 밖 index 하나를 넣는다(거부).
    bool badIndex = false;
    // 메시 원소 center·rotation이다(점에 한 번만 구운다).
    Vec3d center = Vec3d::Zero();
    Quatd rotation = Quatd::Identity();
    // 0보다 크면 메시 앞에 원점 상자 원소(반폭)를 둔다.
    double boxHalf = 0.0;
    // 메시를 양면으로 다룬다(뒷면 모드 — 7.1.29절 PH6d2).
    bool doubleSided = false;
    // B–C 모서리에 붙은 삼각형을 하나 더 두어 사각형으로 만든다.
    bool quad = false;
};

MeshSpec& NextMesh() noexcept {
    static MeshSpec spec;
    return spec;
}

// PA06 삼각형 메시 원소 하나를 주는 컴포넌트다.
class MeshTestComponent final : public SphereComponent {
    ROCKS_NATIVE_TYPE(MeshTestComponent, SphereComponent, 0x6a1d93c4e07b25f8ull,
                      0xb3e8045d71c9a62full)

public:
    explicit MeshTestComponent(Allocator& allocator) noexcept
        : SphereComponent(allocator), spec_(NextMesh()) {
    }

    Result<void> BuildBodyGeometry(BodyGeometry& geometry) const noexcept override {
        SharedPtr<TriangleMeshData> mesh = Pa06Mesh();
        if (!mesh) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        if (spec_.quad) {
            const auto corner = static_cast<uint32>(mesh->vertices.Size());
            const uint32 indices[] = {0u, 2u, corner};
            if (!mesh->vertices.TryPushBack(Vec3d(TriangleX, TriangleEdge, TriangleEdge)) ||
                !mesh->indices.TryAppend(Span<const uint32>(indices))) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        if (spec_.badIndex) {
            mesh->indices[2] = static_cast<uint32>(mesh->vertices.Size());
        }

        if (spec_.boxHalf > 0.0) {
            const BodyShapeElement box =
                BodyShapeElement::Box(Vec3d(spec_.boxHalf, spec_.boxHalf, spec_.boxHalf));
            if (auto added = geometry.Add(box); !added) {
                return added;
            }
        }

        BodyShapeElement element = BodyShapeElement::TriangleMesh(Move(mesh));
        element.center = spec_.center;
        element.rotation = spec_.rotation;
        element.simpleQuery = spec_.simpleQuery;
        element.complexQuery = spec_.complexQuery;
        element.doubleSided = spec_.doubleSided;
        return geometry.Add(element);
    }

private:
    MeshSpec spec_;
};

class MeshRejectWarnings final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.level == LogLevel::Warning &&
            StringView(event.message)
                .Contains("Triangle mesh collision element", StringComparison::CaseSensitive)) {
            ++count;
        }

        return Result<void>::Success();
    }

    uint32 count = 0;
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

// (0, 2, 2)에서 +X로 쏜 line trace다.
bool TraceAtTriangle(BodyWorldFixture& fixture, bool traceComplex, HitResult& hit) noexcept {
    QueryParams params;
    params.traceComplex = traceComplex;
    const Vec3d start(0.0, RayInside, RayInside);
    return LineTraceFirst(*fixture.world, start, start + Vec3d(RayLength, 0.0, 0.0), AnyBody(),
                          params, hit);
}

} // namespace

// 질의 역할: 단순 전용 원소는 traceComplex 질의에 안 맞고, complex 전용 원소는 단순 질의에 안
// 맞는다. 둘 다면 둘 다 맞는다. Kinematic 메시 body도 만든다.
TEST(PhysicsTriangleMesh_QueryRolesAndKinematic) {
    if constexpr (!RuntimeMeshShapes) {
        return;
    }

    struct Case {
        bool simpleQuery;
        bool complexQuery;
    };

    for (const Case item : {Case{true, false}, Case{false, true}, Case{true, true}}) {
        BodyWorldFixture fixture;
        REQUIRE(StartWorld(fixture));
        auto token = RegisterNativeClass<MeshTestComponent>(fixture.types);
        REQUIRE(token);
        NextMesh() = MeshSpec{};
        NextMesh().simpleQuery = item.simpleQuery;
        NextMesh().complexQuery = item.complexQuery;
        const ObjectHandle mesh =
            fixture.SpawnShape<MeshTestComponent>([](MeshTestComponent& shape) noexcept {
                shape.SetMobility(ComponentMobility::Movable);
            });
        REQUIRE(!mesh.IsNull() && !fixture.Body(mesh).IsNull());
        REQUIRE(
            Apply<PrimitiveComponent>(*fixture.world, mesh, [](PrimitiveComponent& shape) noexcept {
                CHECK(shape.PhysicsBodyMotion() == BodyMotion::Kinematic);
            }));
        HitResult simple;
        HitResult complex;
        CHECK(TraceAtTriangle(fixture, false, simple) == item.simpleQuery);
        CHECK(TraceAtTriangle(fixture, true, complex) == item.complexQuery);
        if (item.complexQuery) {
            CHECK(complex.component == mesh);
            CHECK(math::Abs(complex.impactPoint.x - TriangleX) <= DistanceTolerance);
        }

        (void)fixture.world->Shutdown();
        CHECK(fixture.types.Unregister(token.Value()).IsOk());
    }
}

// 두 삼각형이 나눠 갖는 모서리를 정확히 지나는 ray도 메시에 맞는다(Jolt 수정 — 12.12절).
TEST(PhysicsTriangleMesh_RaysHitSharedEdges) {
    if constexpr (!RuntimeMeshShapes) {
        return;
    }

    BodyWorldFixture fixture;
    REQUIRE(StartWorld(fixture));
    auto token = RegisterNativeClass<MeshTestComponent>(fixture.types);
    REQUIRE(token);
    NextMesh() = MeshSpec{};
    NextMesh().quad = true;
    const ObjectHandle mesh =
        fixture.SpawnShape<MeshTestComponent>([](MeshTestComponent&) noexcept {});
    REQUIRE(!mesh.IsNull() && !fixture.Body(mesh).IsNull());
    QueryParams params;
    params.traceComplex = true;
    uint32 missed = 0;
    for (int step = 1; step < SeamSteps; ++step) {
        const double along = static_cast<double>(step) / SeamSteps * TriangleEdge;
        const Vec3d point(TriangleX, TriangleEdge - along, along);
        for (const Vec3d eye : {Vec3d::Zero(), Vec3d(3.7, -21.3, 48.9)}) {
            HitResult hit;
            if (!LineTraceFirst(*fixture.world, eye, eye + (point - eye) * 1.1, AnyBody(), params,
                                hit)) {
                ++missed;
            }
        }
    }

    CHECK(missed == 0u);
    NextMesh() = MeshSpec{};
    (void)fixture.world->Shutdown();
    CHECK(fixture.types.Unregister(token.Value()).IsOk());
}

// 범위 밖 index는 body를 만들지 않고 거부 Warning을 하나 남긴다. Release는 실행 중 메시 형상
// 거부로 같다.
TEST(PhysicsTriangleMesh_RejectsBadTriangles) {
    MeshRejectWarnings warnings;
    SystemAllocator logAllocator;
    LogSystemConfig logConfig;
    logConfig.mode = LogMode::Manual;
    logConfig.globalMinimum = LogLevel::Debug;
    LogSystem logs(logAllocator, logConfig);
    REQUIRE(logs.Start() && logs.AddSink(warnings));
    LogInstallScope installed(logs);
    BodyWorldFixture fixture;
    REQUIRE(StartWorld(fixture));
    auto token = RegisterNativeClass<MeshTestComponent>(fixture.types);
    REQUIRE(token);
    NextMesh() = MeshSpec{};
    NextMesh().badIndex = RuntimeMeshShapes;
    const ObjectHandle mesh =
        fixture.SpawnShape<MeshTestComponent>([](MeshTestComponent&) noexcept {});
    REQUIRE(!mesh.IsNull());
    CHECK(fixture.Body(mesh).IsNull());
    (void)logs.Pump();
    CHECK(warnings.count == 1u);
    (void)fixture.world->Shutdown();
    CHECK(fixture.types.Unregister(token.Value()).IsOk());
}

// 원소 center·rotation은 점에 한 번만 구운다(자리 회전·중심을 다시 적용하지 않는다): center z 5,
// yaw 90이면 삼각형은 y = 100 평면이고 (−2, 0, 7)에서 +Y ray가 y = 100에 맞는다. scale (1, −1,
// 1)이면 y = −100이다(거울은 ScaledShape 한 번).
TEST(PhysicsTriangleMesh_ElementTransformBakedOnce) {
    if constexpr (!RuntimeMeshShapes) {
        return;
    }

    for (const double mirror : {1.0, -1.0}) {
        BodyWorldFixture fixture;
        REQUIRE(StartWorld(fixture));
        auto token = RegisterNativeClass<MeshTestComponent>(fixture.types);
        REQUIRE(token);
        NextMesh() = MeshSpec{};
        NextMesh().center = Vec3d(0.0, 0.0, LiftZ);
        NextMesh().rotation = Rotator<double>(0.0, YawDegrees, 0.0).ToQuaternion();
        const ObjectHandle mesh =
            fixture.SpawnShape<MeshTestComponent>([&](MeshTestComponent& shape) noexcept {
                (void)shape.SetRelativeScale(Vec3d(1.0, mirror, 1.0));
            });
        REQUIRE(!mesh.IsNull() && !fixture.Body(mesh).IsNull());
        const Vec3d start(TransformedProbeX, 0.0, TransformedProbeZ);
        HitResult hit;
        REQUIRE(LineTraceFirst(*fixture.world, start, start + Vec3d(0.0, RayLength * mirror, 0.0),
                               AnyBody(), {}, hit));
        CHECK(hit.component == mesh);
        CHECK(math::Abs(hit.impactPoint.y - TriangleX * mirror) <= DistanceTolerance);
        (void)fixture.world->Shutdown();
        CHECK(fixture.types.Unregister(token.Value()).IsOk());
    }
}

// 삼각형 메시는 질량에 들지 않는다: 상자 + complex 전용 메시의 질량·질량 중심은 같은 상자 하나와
// 같고, 메시 하나뿐인 body는 UE 대체 질량(거듭제곱 뒤)에 질량 중심이 원점이다.
TEST(PhysicsTriangleMesh_MassIgnoresMesh) {
    if constexpr (!RuntimeMeshShapes) {
        return;
    }

    BodyWorldFixture fixture;
    REQUIRE(StartWorld(fixture));
    auto token = RegisterNativeClass<MeshTestComponent>(fixture.types);
    REQUIRE(token);
    NextMesh() = MeshSpec{};
    NextMesh().simpleQuery = false;
    NextMesh().boxHalf = MassBoxHalf;
    const auto simulate = [](PrimitiveComponent& shape) noexcept {
        shape.SetSimulatePhysics(true);
        shape.SetEnableGravity(false);
    };
    const ObjectHandle withMesh = fixture.SpawnShape<MeshTestComponent>(
        [&](MeshTestComponent& shape) noexcept { simulate(shape); });
    const ObjectHandle box = fixture.SpawnShape<BoxComponent>([&](BoxComponent& shape) noexcept {
        (void)shape.SetBoxExtent(Vec3d(MassBoxHalf, MassBoxHalf, MassBoxHalf));
        simulate(shape);
    });
    NextMesh() = MeshSpec{};
    const ObjectHandle meshOnly =
        fixture.SpawnShape<MeshTestComponent>([](MeshTestComponent&) noexcept {});
    REQUIRE(!withMesh.IsNull() && !box.IsNull() && !meshOnly.IsNull());
    float masses[3] = {};
    Vec3d centers[3];
    const ObjectHandle handles[3] = {withMesh, box, meshOnly};
    for (uint32 index = 0; index < 3; ++index) {
        REQUIRE(Apply<PrimitiveComponent>(*fixture.world, handles[index],
                                          [&](PrimitiveComponent& shape) noexcept {
                                              masses[index] = shape.GetMass();
                                              centers[index] = shape.GetCenterOfMass();
                                          }));
    }

    REQUIRE(masses[1] > 0.0f);
    CHECK(math::Abs(masses[0] - masses[1]) <= masses[1] * MassTolerance);
    CHECK((centers[0] - centers[1]).Length() <= CenterTolerance);
    CHECK(math::Abs(masses[2] - FallbackMassKilograms) <= FallbackMassKilograms * MassTolerance);
    CHECK(centers[2].Length() <= CenterTolerance);
    (void)fixture.world->Shutdown();
    CHECK(fixture.types.Unregister(token.Value()).IsOk());
}

// 컴포넌트 sweep은 삼각형 메시 원소를 쓰지 않는다: 상자(반폭 5) + 메시(x = 100 평면) 컴포넌트를
// +X로 쓸면 첫 hit는 상자의 거리(150 − 10 − 5)다(메시였다면 40).
TEST(PhysicsTriangleMesh_ComponentSweepSkipsMesh) {
    if constexpr (!RuntimeMeshShapes) {
        return;
    }

    BodyWorldFixture fixture;
    REQUIRE(StartWorld(fixture));
    auto token = RegisterNativeClass<MeshTestComponent>(fixture.types);
    REQUIRE(token);
    NextMesh() = MeshSpec{};
    NextMesh().boxHalf = SweepBoxHalf;
    const ObjectHandle swept =
        fixture.SpawnShape<MeshTestComponent>([](MeshTestComponent&) noexcept {});
    const ObjectHandle target = fixture.SpawnShape<BoxComponent>([](BoxComponent& shape) noexcept {
        shape.SetMobility(ComponentMobility::Static);
        (void)shape.SetBoxExtent(Vec3d(TargetHalf, TargetHalf, TargetHalf));
        (void)shape.SetRelativeLocation(Vec3d(TargetX, 0.0, 0.0));
    });
    REQUIRE(!swept.IsNull() && !target.IsNull());
    Array<HitResult> hits(fixture.allocator);
    REQUIRE(ComponentTraceAll(*fixture.world, swept, Vec3d::Zero(), Vec3d(SweepLength, 0.0, 0.0),
                              Quatd::Identity(), {}, hits));
    REQUIRE(!hits.IsEmpty());
    CHECK(hits[0].component == target);
    CHECK(math::Abs(hits[0].distance - (TargetX - TargetHalf - SweepBoxHalf)) <= DistanceTolerance);
    (void)fixture.world->Shutdown();
    CHECK(fixture.types.Unregister(token.Value()).IsOk());
}

// 삼각형 뒷면 모드(7.1.29절 PH6d2 — UE CullsBackFaceRaycast): 메시 뒤에서 −X로 쏜 ray·sweep은 단면
// 메시를 지나 벽(앞면 x = 40)에 맞고(가리지 않는다 — All도 같다), 양면 메시에는 x = 100에서 맞으며
// ray 법선은 ray를 마주 본다(+X, All도). 거울 scale(1, −1, 1)도 앞면은 −X라 같다. 메시 뒷면에 겹쳐
// 시작한 sweep은 단면이면 지나가 벽에 맞고 양면이면 메시와 시작 겹침이다. 길이 0
// sweep·overlap·MTD는 단면 메시 뒤쪽에서도 겹친다.
TEST(PhysicsTriangleMesh_BackFaceModes) {
    if constexpr (!RuntimeMeshShapes) {
        return;
    }

    struct Case {
        bool doubleSided;
        double mirror;
    };

    const Case cases[] = {{false, 1.0}, {true, 1.0}, {false, -1.0}, {true, -1.0}};
    for (const Case& test : cases) {
        BodyWorldFixture fixture;
        REQUIRE(StartWorld(fixture));
        auto token = RegisterNativeClass<MeshTestComponent>(fixture.types);
        REQUIRE(token);
        NextMesh() = MeshSpec{};
        NextMesh().doubleSided = test.doubleSided;
        const ObjectHandle mesh =
            fixture.SpawnShape<MeshTestComponent>([&](MeshTestComponent& shape) noexcept {
                (void)shape.SetRelativeScale(Vec3d(1.0, test.mirror, 1.0));
            });
        const ObjectHandle wall = fixture.SpawnShape<BoxComponent>([](BoxComponent& box) noexcept {
            box.SetMobility(ComponentMobility::Static);
            (void)box.SetBoxExtent(Vec3d(WallHalf, WallHalf, WallHalf));
            (void)box.SetRelativeLocation(Vec3d(WallX, 0.0, 0.0));
        });
        REQUIRE(!mesh.IsNull() && !wall.IsNull());
        const double probeY = RayInside * test.mirror;
        const Vec3d start(BehindX, probeY, RayInside);
        const Vec3d end = start - Vec3d(BackTraceLength, 0.0, 0.0);
        const double wallFace = WallX + WallHalf;
        const ObjectHandle expected = test.doubleSided ? mesh : wall;
        const double expectedX = test.doubleSided ? TriangleX : wallFace;
        HitResult hit;
        REQUIRE(LineTraceFirst(*fixture.world, start, end, AnyBody(), {}, hit));
        CHECK(hit.component == expected);
        CHECK(math::Abs(hit.impactPoint.x - expectedX) <= DistanceTolerance);
        CHECK(hit.impactNormal.x > 0.0);

        Array<HitResult> all(fixture.allocator);
        REQUIRE(LineTraceAll(*fixture.world, start, end, AnyBody(), {}, all));
        REQUIRE(!all.IsEmpty());
        CHECK(all[0].component == expected);
        CHECK(all[0].impactNormal.x > 0.0);

        const CollisionShape probe = CollisionShape::Sphere(ProbeRadius);
        REQUIRE(ShapeTraceFirst(*fixture.world, start, end, Quatd::Identity(), probe, AnyBody(), {},
                                hit));
        CHECK(hit.component == expected);
        CHECK(math::Abs(hit.location.x - (expectedX + ProbeRadius)) <= DistanceTolerance);

        const Vec3d behind(OverlapX, probeY, RayInside);
        const CollisionShape ball = CollisionShape::Sphere(OverlapRadius);
        REQUIRE(ShapeTraceFirst(*fixture.world, behind, behind - Vec3d(BackTraceLength, 0.0, 0.0),
                                Quatd::Identity(), ball, AnyBody(), {}, hit));
        CHECK(hit.component == expected);
        CHECK(hit.startPenetrating == test.doubleSided);
        CHECK(OverlapAny(*fixture.world, behind, Quatd::Identity(), ball, AnyBody(), {}));
        REQUIRE(ShapeTraceFirst(*fixture.world, behind, behind, Quatd::Identity(), ball, AnyBody(),
                                {}, hit));
        CHECK(hit.component == mesh);
        bool penetrates = false;
        REQUIRE(Apply<PrimitiveComponent>(
            *fixture.world, mesh, [&](PrimitiveComponent& shape) noexcept {
                MtdResult mtd;
                penetrates = shape.ComputePenetration(mtd, ball, behind, Quatd::Identity());
            }));
        CHECK(penetrates);
        (void)fixture.world->Shutdown();
        CHECK(fixture.types.Unregister(token.Value()).IsOk());
    }
}

// MTD는 대상 body의 단순 역할 원소만 본다(UE OverlapTest의 bTraceComplex 거짓 — 7.1.29절 PH6d2):
// 메시 앞쪽에서 complex 전용 메시와 겹친 구는 MTD가 없고, 단순 역할 메시와 겹친 구는 MTD가 있다.
TEST(PhysicsTriangleMesh_PenetrationUsesSimpleRole) {
    if constexpr (!RuntimeMeshShapes) {
        return;
    }

    for (const bool simple : {false, true}) {
        BodyWorldFixture fixture;
        REQUIRE(StartWorld(fixture));
        auto token = RegisterNativeClass<MeshTestComponent>(fixture.types);
        REQUIRE(token);
        NextMesh() = MeshSpec{};
        NextMesh().simpleQuery = simple;
        const ObjectHandle mesh =
            fixture.SpawnShape<MeshTestComponent>([](MeshTestComponent&) noexcept {});
        REQUIRE(!mesh.IsNull() && !fixture.Body(mesh).IsNull());
        bool penetrates = false;
        double distance = 0.0;
        REQUIRE(Apply<PrimitiveComponent>(
            *fixture.world, mesh, [&](PrimitiveComponent& shape) noexcept {
                MtdResult mtd;
                penetrates = shape.ComputePenetration(mtd, CollisionShape::Sphere(OverlapRadius),
                                                      Vec3d(FrontOverlapX, RayInside, RayInside),
                                                      Quatd::Identity());
                distance = mtd.distance;
            }));
        CHECK(penetrates == simple);
        CHECK(!simple || distance > 0.0);
        (void)fixture.world->Shutdown();
        CHECK(fixture.types.Unregister(token.Value()).IsOk());
    }
}

} // namespace physics_triangle_mesh_tests_file
