// Physics 모듈 PH13a·PH13b heightfield 시험이다(Docs/Design/PhysicsModule 12장): PA07(UE 삼각 보간·
// 전치), 아래에서 쏜 ray·sweep, 구멍 칸(ray·sweep·overlap·낙하), 거울 scale(칸 대응), 최소 크기,
// 복잡 전용 원소, Static 전용·입력 거부, 표면 꺼내기. Jolt를 직접 보는 구멍 모서리·칸 슬롯·칸 재질
// 시험은 PhysicsHeightfieldSceneTests.cpp다. Release 구성은 실행 중 heightfield를 만들지 않는다.
// World·컴포넌트 공개 API만 쓴다.

#include "PhysicsBodyFixture.h"

#include <Base/InitializerList.h>
#include <Collision/CollisionShape.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/SystemAllocator.h>
#include <Physics/PhysicsElementSurface.h>
#include <Platform/PlatformMath.h>
#include <World/Physics/CookedShape.h>
#include <World/Physics/HeightfieldData.h>
#include <World/Physics/QueryFilter.h>
#include <World/Physics/QueryParams.h>
#include <World/Physics/WorldCollision.h>

namespace physics_heightfield_tests_file {

using namespace rocks;
using namespace physics_test_support;

namespace {

// 실행 중 heightfield를 만드는 구성인지다(12.3절 — Release는 거부).
constexpr bool RuntimeHeightfields = ROCKS_BUILD_RELEASE == 0;
constexpr double TraceTop = 1000.0;
constexpr double TraceBottom = -1000.0;
// 높이 허용 오차(cm): 양자화 약 1.5 × sampleScale.z와 Jolt float m 반올림 여유.
constexpr double HeightTolerance = 0.02;
constexpr double NormalTolerance = 1.0e-3;
// PA07 격자: 4 × 4 표본, 간격 X 100 cm·Y 50 cm(비대칭 — 전치 오류를 드러낸다), 높이 단위 1/128 cm.
constexpr uint32 Pa07Samples = 4;
constexpr double Pa07SpacingX = 100.0;
constexpr double Pa07SpacingY = 50.0;
constexpr double HeightUnit = 1.0 / 128.0;
// 낙하 시험 격자: 9 × 9 표본, 간격 100 cm, 가운데 3 × 3 칸 구멍(칸 3–5).
constexpr uint32 DropSamples = 9;
constexpr double DropSpacing = 100.0;
constexpr uint32 HoleFirstCell = 3;
constexpr uint32 HoleLastCell = 5;
constexpr int DropSteps = 120;
// sweep·overlap 구 반경(cm — 구멍 폭 300 cm보다 작다)과 sweep 멈춘 자리 허용 오차(cm — 질의
// 충돌 허용 오차 여유)다.
constexpr double ProbeRadius = 20.0;
constexpr double SweepTolerance = 0.1;
// 모서리 ray 시험: 모서리마다 고르게 나눈 점의 수와 눈의 높이(cm)다.
constexpr int SeamSteps = 97;
constexpr double SeamEyeHeight = 700.0;
// 거울 칸 대응 시험의 구멍 칸 하나(비대칭)다.
constexpr uint32 LoneHoleX = 1;
constexpr uint32 LoneHoleY = 3;

Allocator& FieldAllocator() noexcept {
    static SystemAllocator allocator;
    return allocator;
}

// 표본 (x, y)의 uint16 높이다(비대칭 — x·y·xy 항이 다르다).
uint16 Pa07Sample(uint32 x, uint32 y) noexcept {
    return static_cast<uint16>(HeightfieldZeroHeight + 128 * (3 * x + 7 * y) + 64 * x * y);
}

double SampleHeight(uint16 value) noexcept {
    return (static_cast<double>(value) - HeightfieldZeroHeight) * HeightUnit;
}

// 표본 함수로 채운 heightfield다. holes가 참이면 칸 [HoleFirstCell, HoleLastCell]²를 구멍으로 둔다.
template <class Sample>
SharedPtr<HeightfieldData> MakeField(uint32 samples, const Vec3d& scale, Sample&& sample,
                                     bool holes = false) noexcept {
    auto made = SharedPtr<HeightfieldData>::TryMake(FieldAllocator(), FieldAllocator());
    if (!made) {
        return {};
    }

    HeightfieldData& data = *made.Value();
    data.sampleCount = samples;
    data.sampleScale = scale;
    if (!data.heights.TryResize(static_cast<usize>(samples) * samples)) {
        return {};
    }

    for (uint32 y = 0; y < samples; ++y) {
        for (uint32 x = 0; x < samples; ++x) {
            data.heights[static_cast<usize>(y) * samples + x] = sample(x, y);
        }
    }

    if (holes) {
        const uint32 cells = samples - 1;
        if (!data.cellMaterials.TryResize(static_cast<usize>(cells) * cells)) {
            return {};
        }

        for (uint32 y = HoleFirstCell; y <= HoleLastCell; ++y) {
            for (uint32 x = HoleFirstCell; x <= HoleLastCell; ++x) {
                data.cellMaterials[static_cast<usize>(y) * cells + x] = HeightfieldHoleMaterial;
            }
        }
    }

    return Move(made.Value());
}

SharedPtr<HeightfieldData> Pa07Field() noexcept {
    return MakeField(Pa07Samples, Vec3d(Pa07SpacingX, Pa07SpacingY, HeightUnit), Pa07Sample);
}

SharedPtr<HeightfieldData> FlatField(uint32 samples, bool holes) noexcept {
    return MakeField(
        samples, Vec3d(DropSpacing, DropSpacing, HeightUnit),
        [](uint32, uint32) noexcept { return static_cast<uint16>(HeightfieldZeroHeight); }, holes);
}

// UE Chaos 삼각 보간(GetHeightNormalAt — 대각선 P0–P3, fx < fy면 P0·P3·P2)으로 정점 좌표 (u, v)의
// 높이(cm)다.
double ExpectedPa07Height(double u, double v) noexcept {
    const uint32 cx = math::Min(static_cast<uint32>(u), Pa07Samples - 2);
    const uint32 cy = math::Min(static_cast<uint32>(v), Pa07Samples - 2);
    const double fx = u - cx;
    const double fy = v - cy;
    const double p0 = SampleHeight(Pa07Sample(cx, cy));
    const double p1 = SampleHeight(Pa07Sample(cx + 1, cy));
    const double p2 = SampleHeight(Pa07Sample(cx, cy + 1));
    const double p3 = SampleHeight(Pa07Sample(cx + 1, cy + 1));
    if (fx < fy) {
        return p0 + fx * (p3 - p2) + fy * (p2 - p0);
    }

    return p0 + fx * (p1 - p0) + fy * (p3 - p1);
}

// 다음에 만드는 HeightfieldTestComponent의 원소 값이다(시험이 Spawn 전에 정한다).
struct FieldSpec {
    SharedPtr<HeightfieldData> data;
    Quatd rotation = Quatd::Identity();
    Vec3d center = Vec3d::Zero();
    bool simpleQuery = true;
};

FieldSpec& NextField() noexcept {
    static FieldSpec spec;
    return spec;
}

// heightfield 원소 하나를 주는 컴포넌트다(지형 충돌 component 전의 시험용).
class HeightfieldTestComponent final : public SphereComponent {
    ROCKS_NATIVE_TYPE(HeightfieldTestComponent, SphereComponent, 0x3c7e91a5d20f48b6ull,
                      0x8d14f6b2e9a3075cull)

public:
    explicit HeightfieldTestComponent(Allocator& allocator) noexcept
        : SphereComponent(allocator), spec_(NextField()) {
    }

    Result<void> BuildBodyGeometry(BodyGeometry& geometry) const noexcept override {
        BodyShapeElement element = BodyShapeElement::Heightfield(spec_.data);
        element.rotation = spec_.rotation;
        element.center = spec_.center;
        element.simpleQuery = spec_.simpleQuery;
        return geometry.Add(element);
    }

private:
    FieldSpec spec_;
};

class HeightfieldRejectWarnings final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.level == LogLevel::Warning &&
            StringView(event.message)
                .Contains("Heightfield collision element rejected",
                          StringComparison::CaseSensitive)) {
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

// (x, y)에서 수직으로 쏜 complex line trace다(down이면 위에서 아래로).
bool TraceVertical(BodyWorldFixture& fixture, double x, double y, bool down,
                   HitResult& hit) noexcept {
    QueryParams params;
    params.traceComplex = true;
    const Vec3d top(x, y, TraceTop);
    const Vec3d bottom(x, y, TraceBottom);
    return down ? LineTraceFirst(*fixture.world, top, bottom, AnyBody(), params, hit)
                : LineTraceFirst(*fixture.world, bottom, top, AnyBody(), params, hit);
}

// (x, y)에서 수직으로 쓸고 간 구(ProbeRadius) sweep이다(down이면 위에서 아래로).
bool SweepVertical(BodyWorldFixture& fixture, double x, double y, bool down,
                   HitResult& hit) noexcept {
    const Vec3d top(x, y, TraceTop);
    const Vec3d bottom(x, y, TraceBottom);
    const CollisionShape sphere = CollisionShape::Sphere(ProbeRadius);
    return down ? ShapeTraceFirst(*fixture.world, top, bottom, Quatd::Identity(), sphere, AnyBody(),
                                  QueryParams{}, hit)
                : ShapeTraceFirst(*fixture.world, bottom, top, Quatd::Identity(), sphere, AnyBody(),
                                  QueryParams{}, hit);
}

// 표면 높이 0에 놓은 구(ProbeRadius)의 overlap이다.
bool OverlapsAt(BodyWorldFixture& fixture, double x, double y) noexcept {
    return OverlapAny(*fixture.world, Vec3d(x, y, 0.0), Quatd::Identity(),
                      CollisionShape::Sphere(ProbeRadius), AnyBody(), QueryParams{});
}

// 정적 heightfield 하나를 둔다. scale은 컴포넌트 상대 scale이다.
ObjectHandle SpawnField(BodyWorldFixture& fixture, FieldSpec spec,
                        const Vec3d& scale = Vec3d::One(),
                        ComponentMobility mobility = ComponentMobility::Static) noexcept {
    NextField() = Move(spec);
    return fixture.SpawnShape<HeightfieldTestComponent>(
        [&](HeightfieldTestComponent& shape) noexcept {
            shape.SetMobility(mobility);
            (void)shape.SetRelativeScale(scale);
        });
}

struct FieldWorld {
    BodyWorldFixture fixture;
    TypeRegistrationToken token;
    bool ready = false;

    FieldWorld() noexcept {
        if (!StartWorld(fixture)) {
            return;
        }

        auto registered = RegisterNativeClass<HeightfieldTestComponent>(fixture.types);
        if (registered) {
            token = registered.Value();
            ready = true;
        }
    }

    ~FieldWorld() {
        if (fixture.world) {
            (void)fixture.world->Shutdown();
        }

        if (ready) {
            CHECK(fixture.types.Unregister(token).IsOk());
        }

        NextField() = FieldSpec{};
    }
};

} // namespace

// PA07: 다른 높이·비대칭 간격 격자에서 위에서 쏜 ray의 hit 높이가 UE 삼각 보간과 같다(칸 안 두
// 삼각형, 대각선 위, 표본 위, 경계). 전치를 틀리면 X·Y 간격과 높이 항이 어긋난다. 법선은 그 삼각형
// 법선이고 위를 향한다.
TEST(PhysicsHeightfield_Pa07MatchesUeInterpolation) {
    if constexpr (!RuntimeHeightfields) {
        return;
    }

    FieldWorld scene;
    REQUIRE(scene.ready);
    FieldSpec spec;
    spec.data = Pa07Field();
    REQUIRE(spec.data);
    const ObjectHandle field = SpawnField(scene.fixture, Move(spec));
    REQUIRE(!field.IsNull() && !scene.fixture.Body(field).IsNull());

    struct Probe {
        double u;
        double v;
    };

    for (const Probe probe :
         {Probe{0.25, 0.75}, Probe{0.75, 0.25}, Probe{1.5, 1.5}, Probe{2.2, 0.6}, Probe{0.6, 2.2},
          Probe{1.0, 2.0}, Probe{2.9, 2.95}, Probe{1.3, 0.1}}) {
        HitResult hit;
        REQUIRE(TraceVertical(scene.fixture, probe.u * Pa07SpacingX, probe.v * Pa07SpacingY, true,
                              hit));
        CHECK(Near(hit.impactPoint.z, ExpectedPa07Height(probe.u, probe.v), HeightTolerance));
        CHECK(hit.component == field);
        CHECK(hit.impactNormal.z > 0.0);
    }

    // 삼각형 법선(fx ≥ fy 쪽 P0·P1·P3 — cross(P1 − P0, P3 − P0))이다.
    HitResult lower;
    REQUIRE(TraceVertical(scene.fixture, 0.75 * Pa07SpacingX, 0.25 * Pa07SpacingY, true, lower));
    const Vec3d p0(0.0, 0.0, SampleHeight(Pa07Sample(0, 0)));
    const Vec3d p1(Pa07SpacingX, 0.0, SampleHeight(Pa07Sample(1, 0)));
    const Vec3d p3(Pa07SpacingX, Pa07SpacingY, SampleHeight(Pa07Sample(1, 1)));
    auto unit = Cross(p1 - p0, p3 - p0).TryNormalize();
    REQUIRE(unit);
    const Vec3d normal = unit.Value();
    CHECK(Near(lower.impactNormal.x, normal.x, NormalTolerance));
    CHECK(Near(lower.impactNormal.y, normal.y, NormalTolerance));
    CHECK(Near(lower.impactNormal.z, normal.z, NormalTolerance));
}

// 두 삼각형이 나눠 갖는 모서리(칸 대각선, 칸 사이의 가로와 세로)를 정확히 지나는 비스듬한 ray도
// 표면에 맞는다. 삼각형마다 반올림이 달라 둘 다 비껴가던 결함(Jolt 수정 — 12.12절)의 시험이다.
TEST(PhysicsHeightfield_RaysHitSharedEdges) {
    if constexpr (!RuntimeHeightfields) {
        return;
    }

    FieldWorld scene;
    REQUIRE(scene.ready);
    FieldSpec spec;
    spec.data = Pa07Field();
    REQUIRE(spec.data);
    REQUIRE(!SpawnField(scene.fixture, Move(spec)).IsNull());

    // 정점 좌표의 모서리 시작과 방향이다.
    struct Edge {
        double u;
        double v;
        double stepU;
        double stepV;
    };

    QueryParams params;
    params.traceComplex = true;
    uint32 missed = 0;
    uint32 misplaced = 0;
    for (const Edge edge :
         {Edge{0.0, 0.0, 1.0, 1.0}, Edge{1.0, 1.0, 1.0, 1.0}, Edge{2.0, 0.0, 1.0, 1.0},
          Edge{1.0, 1.0, 1.0, 0.0}, Edge{1.0, 1.0, 0.0, 1.0}, Edge{2.0, 1.0, 0.0, 1.0}}) {
        for (int step = 1; step < SeamSteps; ++step) {
            const double along = static_cast<double>(step) / SeamSteps;
            const double u = edge.u + edge.stepU * along;
            const double v = edge.v + edge.stepV * along;
            const double height = ExpectedPa07Height(u, v);
            const Vec3d point(u * Pa07SpacingX, v * Pa07SpacingY, height);
            for (const Vec3d eye : {Vec3d(0.0, 0.0, SeamEyeHeight), Vec3d(431.7, -93.1, 211.3)}) {
                HitResult hit;
                if (!LineTraceFirst(*scene.fixture.world, eye, eye + (point - eye) * 1.1, AnyBody(),
                                    params, hit)) {
                    ++missed;
                } else if (!Near(hit.impactPoint.z, height, SweepTolerance)) {
                    ++misplaced;
                }
            }
        }
    }

    CHECK(missed == 0u);
    CHECK(misplaced == 0u);
}

// 아래에서 쏜 ray도 맞고(양면 — UE heightfield ray) 법선은 ray 쪽(아래)을 향한다. 아래에서 길이
// 있게 쓸고 간 구도 뒷면에 맞고 표면 아래에 멈춘다.
TEST(PhysicsHeightfield_RayFromBelowFlipsNormal) {
    if constexpr (!RuntimeHeightfields) {
        return;
    }

    FieldWorld scene;
    REQUIRE(scene.ready);
    FieldSpec spec;
    spec.data = Pa07Field();
    REQUIRE(spec.data);
    REQUIRE(!SpawnField(scene.fixture, Move(spec)).IsNull());
    HitResult hit;
    REQUIRE(TraceVertical(scene.fixture, 1.5 * Pa07SpacingX, 0.5 * Pa07SpacingY, false, hit));
    CHECK(Near(hit.impactPoint.z, ExpectedPa07Height(1.5, 0.5), HeightTolerance));
    CHECK(hit.impactNormal.z < 0.0);

    HitResult swept;
    REQUIRE(SweepVertical(scene.fixture, 1.5 * Pa07SpacingX, 1.5 * Pa07SpacingY, false, swept));
    CHECK(swept.blockingHit && !swept.startPenetrating);
    CHECK(swept.location.z < ExpectedPa07Height(1.5, 1.5));
    CHECK(swept.location.z > TraceBottom);
}

// 구멍 칸: 칸 안 두 삼각형 자리 모두 ray가 지나가고, 옆 칸은 맞는다. 구멍 가운데의 구 sweep·
// overlap도 비고 옆 칸은 맞는다. 구멍 위에 떨어뜨린 구는 지형 아래로 빠지고, 구멍 아닌 곳에
// 떨어뜨린 구는 지형 위에 멈춘다.
TEST(PhysicsHeightfield_HoleCells) {
    if constexpr (!RuntimeHeightfields) {
        return;
    }

    FieldWorld scene;
    REQUIRE(scene.ready);
    FieldSpec spec;
    spec.data = FlatField(DropSamples, true);
    REQUIRE(spec.data);
    REQUIRE(!SpawnField(scene.fixture, Move(spec)).IsNull());

    HitResult hit;
    const double holeCenter = (HoleFirstCell + HoleLastCell + 1) * 0.5 * DropSpacing;
    CHECK(!TraceVertical(scene.fixture, holeCenter + 10.0, holeCenter - 30.0, true, hit));
    CHECK(!TraceVertical(scene.fixture, holeCenter - 30.0, holeCenter + 10.0, true, hit));
    CHECK(!TraceVertical(scene.fixture, (HoleFirstCell + 0.5) * DropSpacing,
                         (HoleLastCell + 0.5) * DropSpacing, true, hit));
    REQUIRE(
        TraceVertical(scene.fixture, (HoleFirstCell - 0.5) * DropSpacing, holeCenter, true, hit));
    CHECK(Near(hit.impactPoint.z, 0.0, HeightTolerance));

    const double solid = 1.5 * DropSpacing;
    CHECK(!SweepVertical(scene.fixture, holeCenter, holeCenter, true, hit));
    REQUIRE(SweepVertical(scene.fixture, solid, solid, true, hit));
    CHECK(Near(hit.location.z, ProbeRadius, SweepTolerance));
    CHECK(!OverlapsAt(scene.fixture, holeCenter, holeCenter));
    CHECK(OverlapsAt(scene.fixture, solid, solid));

    const ObjectHandle intoHole =
        scene.fixture.SpawnShape<SphereComponent>([&](SphereComponent& shape) noexcept {
            (void)shape.SetSphereRadius(static_cast<float>(SphereRadius));
            (void)shape.SetRelativeLocation(Vec3d(holeCenter, holeCenter, DropHeight));
            shape.SetSimulatePhysics(true);
        });
    const ObjectHandle onGround =
        scene.fixture.SpawnShape<SphereComponent>([&](SphereComponent& shape) noexcept {
            (void)shape.SetSphereRadius(static_cast<float>(SphereRadius));
            (void)shape.SetRelativeLocation(Vec3d(DropSpacing, DropSpacing, DropHeight));
            shape.SetSimulatePhysics(true);
        });
    REQUIRE(!intoHole.IsNull() && !onGround.IsNull());
    scene.fixture.Step(DropSteps);
    CHECK(scene.fixture.ComponentPose(intoHole).translation.z < -SphereRadius);
    CHECK(Near(scene.fixture.ComponentPose(onGround).translation.z, SphereRadius,
               RestHeightTolerance));
}

// 거울 scale (1, −1, 1): heightfield가 −Y 쪽에 놓이고 높이는 같다(대각선 밖 두 삼각형 — 대각선·
// 칸 대응이 틀리면 어긋난다). 구멍 칸 하나(비대칭)도 거울 자리에 있다. 비균일 scale (2, 1, 3)은 X
// 간격과 높이를 늘린다.
TEST(PhysicsHeightfield_ScaledAndMirrored) {
    if constexpr (!RuntimeHeightfields) {
        return;
    }

    FieldWorld scene;
    REQUIRE(scene.ready);
    FieldSpec mirroredSpec;
    mirroredSpec.data = Pa07Field();
    REQUIRE(mirroredSpec.data);
    REQUIRE(!SpawnField(scene.fixture, Move(mirroredSpec), Vec3d(1.0, -1.0, 1.0)).IsNull());
    HitResult hit;
    REQUIRE(TraceVertical(scene.fixture, 1.5 * Pa07SpacingX, -0.5 * Pa07SpacingY, true, hit));
    CHECK(Near(hit.impactPoint.z, ExpectedPa07Height(1.5, 0.5), HeightTolerance));
    CHECK(hit.impactNormal.z > 0.0);
    CHECK(!TraceVertical(scene.fixture, 1.5 * Pa07SpacingX, 0.5 * Pa07SpacingY, true, hit));
    struct Probe {
        double u;
        double v;
    };

    for (const Probe probe : {Probe{1.2, 0.7}, Probe{1.7, 0.2}, Probe{0.3, 2.9}, Probe{2.8, 1.1}}) {
        REQUIRE(TraceVertical(scene.fixture, probe.u * Pa07SpacingX, -probe.v * Pa07SpacingY, true,
                              hit));
        CHECK(Near(hit.impactPoint.z, ExpectedPa07Height(probe.u, probe.v), HeightTolerance));
    }

    FieldWorld holed;
    REQUIRE(holed.ready);
    FieldSpec holedSpec;
    holedSpec.data = FlatField(DropSamples, false);
    REQUIRE(holedSpec.data);
    const uint32 cells = DropSamples - 1;
    REQUIRE(holedSpec.data->cellMaterials.TryResize(static_cast<usize>(cells) * cells));
    holedSpec.data->cellMaterials[static_cast<usize>(LoneHoleY) * cells + LoneHoleX] =
        HeightfieldHoleMaterial;
    REQUIRE(!SpawnField(holed.fixture, Move(holedSpec), Vec3d(1.0, -1.0, 1.0)).IsNull());
    for (const double inside : {0.25, 0.75}) {
        CHECK(!TraceVertical(holed.fixture, (LoneHoleX + inside) * DropSpacing,
                             -(LoneHoleY + 1.0 - inside) * DropSpacing, true, hit));
        CHECK(TraceVertical(holed.fixture, (LoneHoleY + inside) * DropSpacing,
                            -(LoneHoleX + 1.0 - inside) * DropSpacing, true, hit));
        CHECK(TraceVertical(holed.fixture, (LoneHoleX + inside) * DropSpacing,
                            -(LoneHoleY + 2.0 - inside) * DropSpacing, true, hit));
    }

    FieldWorld stretched;
    REQUIRE(stretched.ready);
    FieldSpec stretchedSpec;
    stretchedSpec.data = Pa07Field();
    REQUIRE(stretchedSpec.data);
    REQUIRE(!SpawnField(stretched.fixture, Move(stretchedSpec), Vec3d(2.0, 1.0, 3.0)).IsNull());
    REQUIRE(
        TraceVertical(stretched.fixture, 2.0 * 2.2 * Pa07SpacingX, 0.6 * Pa07SpacingY, true, hit));
    CHECK(Near(hit.impactPoint.z, 3.0 * ExpectedPa07Height(2.2, 0.6), 3.0 * HeightTolerance));
}

// 최소 크기 N = 2(칸 하나): 칸은 맞고 라이브러리가 늘린 표본 자리(칸 밖)는 비어 있다. center는 원소
// 원점을 옮긴다.
TEST(PhysicsHeightfield_MinimumSizeAndCenter) {
    if constexpr (!RuntimeHeightfields) {
        return;
    }

    FieldWorld scene;
    REQUIRE(scene.ready);
    FieldSpec spec;
    spec.data =
        MakeField(2, Vec3d(DropSpacing, DropSpacing, HeightUnit), [](uint32 x, uint32 y) noexcept {
            return static_cast<uint16>(HeightfieldZeroHeight + 1280 * (x + y));
        });
    REQUIRE(spec.data);
    spec.center = Vec3d(0.0, 0.0, 50.0);
    REQUIRE(!SpawnField(scene.fixture, Move(spec)).IsNull());
    HitResult hit;
    REQUIRE(TraceVertical(scene.fixture, 50.0, 50.0, true, hit));
    CHECK(Near(hit.impactPoint.z, 50.0 + 10.0, HeightTolerance));
    CHECK(!TraceVertical(scene.fixture, 150.0, 50.0, true, hit));
    CHECK(!TraceVertical(scene.fixture, 50.0, 150.0, true, hit));

    // N = 3(칸 넷 — 라이브러리 블록 2의 배수가 아니다): 네 칸이 맞고 밖은 비었다.
    FieldWorld three;
    REQUIRE(three.ready);
    FieldSpec threeSpec;
    threeSpec.data = MakeField(3, Vec3d(DropSpacing, DropSpacing, HeightUnit), Pa07Sample);
    REQUIRE(threeSpec.data);
    REQUIRE(!SpawnField(three.fixture, Move(threeSpec)).IsNull());
    for (const double x : {50.0, 150.0}) {
        for (const double y : {50.0, 150.0}) {
            CHECK(TraceVertical(three.fixture, x, y, true, hit));
        }
    }

    CHECK(!TraceVertical(three.fixture, 250.0, 50.0, true, hit));
}

// 복잡 전용 원소(simpleQuery 거짓)는 complex trace에만 맞고 시뮬레이션하지 않는다(떨어뜨린 구가
// 지나간다 — UE 복잡 충돌은 시뮬레이션 형상이 아니다).
TEST(PhysicsHeightfield_ComplexOnlyNotSimulated) {
    if constexpr (!RuntimeHeightfields) {
        return;
    }

    FieldWorld scene;
    REQUIRE(scene.ready);
    FieldSpec spec;
    spec.data = FlatField(DropSamples, false);
    REQUIRE(spec.data);
    spec.simpleQuery = false;
    REQUIRE(!SpawnField(scene.fixture, Move(spec)).IsNull());
    const double middle = 0.5 * (DropSamples - 1) * DropSpacing;
    HitResult hit;
    CHECK(TraceVertical(scene.fixture, middle, middle, true, hit));
    QueryParams simple;
    CHECK(!LineTraceFirst(*scene.fixture.world, Vec3d(middle, middle, TraceTop),
                          Vec3d(middle, middle, TraceBottom), AnyBody(), simple, hit));

    const ObjectHandle ball =
        scene.fixture.SpawnShape<SphereComponent>([&](SphereComponent& shape) noexcept {
            (void)shape.SetSphereRadius(static_cast<float>(SphereRadius));
            (void)shape.SetRelativeLocation(Vec3d(middle, middle, DropHeight));
            shape.SetSimulatePhysics(true);
        });
    REQUIRE(!ball.IsNull());
    scene.fixture.Step(DropSteps);
    CHECK(scene.fixture.ComponentPose(ball).translation.z < -SphereRadius);
}

// 거부(Warning 하나·body 없음): Movable(Kinematic)·물리 시뮬레이션(Dynamic) 컴포넌트, 단위가 아닌
// 회전(정규화 전 작은 값 포함), 높이 수가 N²가 아님, 칸 재질 수, 표본 수 1·최대 초과, 0·NaN·음수
// 간격. −단위 회전은 받는다. Release는 실행 중 만들기 거부로 같다.
TEST(PhysicsHeightfield_Rejections) {
    struct Case {
        ComponentMobility mobility;
        bool simulate;
        Quatd rotation;
        int damage;
        bool accepted = false;
    };

    const Quatd identity = Quatd::Identity();
    const Quatd turned = Quatd::FromUnitAxisAngle(Vec3d(0.0, 0.0, 1.0), 0.5);
    // 정규화 전 성분은 작지만 약 53°인 회전이다.
    const Quatd tinyTurn(1.0e-4, 0.0, 0.0, 2.0e-4);
    const Quatd negativeIdentity(0.0, 0.0, 0.0, -1.0);
    for (const Case item : {Case{ComponentMobility::Movable, false, identity, 0},
                            Case{ComponentMobility::Movable, true, identity, 0},
                            Case{ComponentMobility::Static, false, turned, 0},
                            Case{ComponentMobility::Static, false, tinyTurn, 0},
                            Case{ComponentMobility::Static, false, negativeIdentity, 0, true},
                            Case{ComponentMobility::Static, false, identity, 1},
                            Case{ComponentMobility::Static, false, identity, 2},
                            Case{ComponentMobility::Static, false, identity, 3},
                            Case{ComponentMobility::Static, false, identity, 4},
                            Case{ComponentMobility::Static, false, identity, 5},
                            Case{ComponentMobility::Static, false, identity, 6},
                            Case{ComponentMobility::Static, false, identity, 7}}) {
        HeightfieldRejectWarnings warnings;
        SystemAllocator logAllocator;
        LogSystemConfig logConfig;
        logConfig.mode = LogMode::Manual;
        logConfig.globalMinimum = LogLevel::Debug;
        LogSystem logs(logAllocator, logConfig);
        REQUIRE(logs.Start() && logs.AddSink(warnings));
        LogInstallScope installed(logs);
        FieldWorld scene;
        REQUIRE(scene.ready);
        FieldSpec spec;
        spec.data = Pa07Field();
        REQUIRE(spec.data);
        spec.rotation = item.rotation;
        HeightfieldData& data = *spec.data;
        if (item.damage == 1) {
            (void)data.heights.TryResize(data.heights.Size() - 1);
        } else if (item.damage == 2) {
            (void)data.cellMaterials.TryResize(2);
        } else if (item.damage == 3) {
            data.sampleCount = 1;
        } else if (item.damage == 4) {
            data.sampleScale.z = 0.0;
        } else if (item.damage == 5) {
            data.sampleCount = HeightfieldMaxSampleCount + 1;
        } else if (item.damage == 6) {
            data.sampleScale.x = platform::PlatformMath::QuietNaN<double>();
        } else if (item.damage == 7) {
            data.sampleScale.y = -Pa07SpacingY;
        }

        NextField() = Move(spec);
        const ObjectHandle field = scene.fixture.SpawnShape<HeightfieldTestComponent>(
            [&](HeightfieldTestComponent& shape) noexcept {
                shape.SetMobility(item.mobility);
                shape.SetSimulatePhysics(item.simulate);
            });
        REQUIRE(!field.IsNull());
        CHECK(scene.fixture.Body(field).IsNull() == !item.accepted);
        (void)logs.Pump();
        CHECK(warnings.count == (item.accepted ? 0u : 1u));
    }
}

// 표면 꺼내기(12.5절): 칸마다 두 삼각형(UE 순서, 앞면 +Z), 구멍 칸은 빠진다. 정점은 표본마다
// 하나이고 center를 더한다. 입력 오류는 배열을 건드리지 않는다.
TEST(PhysicsHeightfield_SurfaceExtraction) {
    SystemAllocator allocator;
    BodyShapeElement element = BodyShapeElement::Heightfield(FlatField(DropSamples, true));
    REQUIRE(element.heightfield);
    element.center = Vec3d(1.0, 2.0, 3.0);
    Array<Vec3d> vertices(allocator);
    Array<uint32> indices(allocator);
    REQUIRE(ExtractBodyElementSurface(element, PhysicsSettings{}, vertices, indices));
    const usize cells = static_cast<usize>(DropSamples - 1) * (DropSamples - 1);
    const usize holes =
        static_cast<usize>(HoleLastCell - HoleFirstCell + 1) * (HoleLastCell - HoleFirstCell + 1);
    CHECK(vertices.Size() == static_cast<usize>(DropSamples) * DropSamples);
    CHECK(indices.Size() == 6 * (cells - holes));
    CHECK(Near(vertices[DropSamples + 1].x, DropSpacing + 1.0, PositionTolerance));
    CHECK(Near(vertices[DropSamples + 1].y, DropSpacing + 2.0, PositionTolerance));
    CHECK(Near(vertices[DropSamples + 1].z, 3.0, PositionTolerance));
    // 첫 삼각형은 칸 (0, 0)의 P0·P1·P3이고 앞면이 +Z다.
    REQUIRE(indices.Size() >= 3);
    CHECK(indices[0] == 0u && indices[1] == 1u && indices[2] == DropSamples + 1);
    const Vec3d a = vertices[indices[0]];
    const Vec3d b = vertices[indices[1]];
    const Vec3d c = vertices[indices[2]];
    CHECK(Cross(b - a, c - a).z > 0.0);

    BodyShapeElement broken = BodyShapeElement::Heightfield(FlatField(DropSamples, false));
    REQUIRE(broken.heightfield);
    (void)broken.heightfield->heights.TryResize(3);
    const usize before = vertices.Size();
    CHECK(!ExtractBodyElementSurface(broken, PhysicsSettings{}, vertices, indices));
    CHECK(vertices.Size() == before);

    // 형식이 다른 쿠킹 형상만 가진 원소는 거부되고 배열은 그대로다(쿠킹 heightfield 표면은
    // PhysicsHeightfieldCookTests.cpp — 12.5절 PH13d).
    auto shape = SharedPtr<CookedShape>::TryMake(allocator, allocator);
    REQUIRE(shape);
    const BodyShapeElement cooked = BodyShapeElement::CookedHeightfield(Move(shape.Value()));
    auto rejected = ExtractBodyElementSurface(cooked, PhysicsSettings{}, vertices, indices);
    CHECK(!rejected && rejected.Error() == ErrorCode::Unsupported);
    CHECK(vertices.Size() == before);
}

} // namespace physics_heightfield_tests_file
