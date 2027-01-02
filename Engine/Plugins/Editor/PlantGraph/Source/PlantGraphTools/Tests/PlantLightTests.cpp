// 빛 계산의 시험이다(Docs/Design/Foliage 16.4절, 16.11절).
#include "../Private/Growth/PlantBoxTree.h"
#include "PlantEditTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/RandomStream.h>
#include <PlantGraphTools/Growth/PlantLightField.h>
#include <Platform/PlatformMath.h>

namespace rocks::test::plant_light_file {

namespace {

using namespace rocks::plant;
using namespace plant_skeleton;

constexpr double ExpectedAverage = 0.674108;
constexpr Vec3 UpVector = Vec3(0.0f, 0.0f, 1.0f);

// 설계 문서의 식이다.
double ExpectedSky(double z) noexcept {
    return z >= 0.85 ? 1.0 : 0.1 + 0.9 * (math::Clamp(z, 0.1, 1.0) - 0.1) / 0.75;
}

Vec3d RayOf(uint32 index) noexcept {
    const double z = 1.0 - 2.0 * index / 63.0;
    const double across = math::Sqrt(math::Max(0.0, 1.0 - z * z));
    const double angle = index * (3.0 - math::Sqrt(5.0)) * math::Pi<double>;
    return Vec3d(across * platform::PlatformMath::Cos(angle),
                 across * platform::PlatformMath::Sin(angle), z);
}

float AvailableOf(double total) noexcept {
    return static_cast<float>(total / 64.0 / ExpectedAverage);
}

float OpenSky() noexcept {
    double total = 0.0;
    for (uint32 index = 0; index < 64; ++index) {
        total += ExpectedSky(RayOf(index).z);
    }

    return AvailableOf(total);
}

// 가로세로 2 × half인 z = 0의 판이다.
void BuildPlate(PlantMesh& mesh, float half) noexcept {
    const Vec3 positions[] = {Vec3(-half, -half, 0.0f), Vec3(half, -half, 0.0f),
                              Vec3(half, half, 0.0f), Vec3(-half, half, 0.0f)};
    const uint32 indices[] = {0, 1, 2, 0, 2, 3};
    REQUIRE(mesh.Build(positions, indices));
}

// x를 따라 높이가 오르는 기운 판이다. slope는 x가 1 늘 때 오르는 높이다.
void BuildSlope(PlantMesh& mesh, float half, float slope) noexcept {
    const Vec3 positions[] = {Vec3(-half, -half, -half * slope), Vec3(half, -half, half * slope),
                              Vec3(half, half, half * slope), Vec3(-half, half, -half * slope)};
    const uint32 indices[] = {0, 1, 2, 0, 2, 3};
    REQUIRE(mesh.Build(positions, indices));
}

// 가운데가 원점이고 한 변이 2 × half인 닫힌 상자다.
void BuildBox(PlantMesh& mesh, float half) noexcept {
    Vec3 positions[8];
    for (uint32 corner = 0; corner < 8; ++corner) {
        positions[corner] =
            Vec3((corner & 1u) != 0 ? half : -half, (corner & 2u) != 0 ? half : -half,
                 (corner & 4u) != 0 ? half : -half);
    }

    const uint32 indices[] = {0, 1, 3, 0, 3, 2, 4, 5, 7, 4, 7, 6, 0, 1, 5, 0, 5, 4,
                              2, 3, 7, 2, 7, 6, 0, 2, 6, 0, 6, 4, 1, 3, 7, 1, 7, 5};
    REQUIRE(mesh.Build(positions, indices));
}

// 원점에 있는, branch에 난 눈이다.
PlantLightBud BudOn(uint32 branch) noexcept {
    return PlantLightBud{.position = Vec3(), .branch = branch};
}

Transform3d At(const Vec3d& position, const Vec3d& scale = Vec3d::One()) noexcept {
    return Transform3d(Quatd::Identity(), position, scale);
}

} // namespace

TEST(PlantLight_OpenSkyComesFromStraightUp) {
    PlantLightField field(TestAllocator());
    // 만들지 않은 것도 빈 하늘이다.
    const PlantBudExposure untouched = field.Measure({.position = Vec3(3.0f, 4.0f, 5.0f)});
    REQUIRE(field.Build({}, {}));
    const PlantBudExposure exposure = field.Measure({.position = Vec3(1.0f, 2.0f, 3.0f)});
    CHECK(untouched == exposure);
    CHECK(IsNear(exposure.available, OpenSky(), 1.0e-6f));
    CHECK(exposure.available > 0.49f && exposure.available < 0.52f);
    // 기울면 모든 식물이 같은 쪽으로 기운다.
    CHECK(exposure.optimal == UpVector && exposure.suboptimal == UpVector);
}

TEST(PlantLight_ARoofTurnsTheRaysDown) {
    PlantMesh plate(TestAllocator());
    BuildPlate(plate, 100000.0f);
    PlantLightField field(TestAllocator());
    const PlantShadowMesh roof{.mesh = &plate, .placement = At(Vec3d(0.0, 0.0, 10.0))};
    REQUIRE(field.Build({}, Span<const PlantShadowMesh>(&roof, 1)));
    const PlantBudExposure under = field.Measure(BudOn(1));
    // 위쪽 32개는 한 번 맞고 내려가 0.1 + 0.1, 아래쪽 32개는 0.1이다.
    CHECK(IsNear(under.available, AvailableOf(32 * 0.2 + 32 * 0.1), 1.0e-6f));
    CHECK(under.optimal == UpVector);
    CHECK(under.suboptimal.z < -0.99f);

    // 위에서 보면 바닥이다: 아래로 간 32개가 그 높이로 되비친다.
    const PlantBudExposure above =
        field.Measure({.position = Vec3(0.0f, 0.0f, 20.0f), .branch = 1});
    double total = 0.0;
    for (uint32 index = 0; index < 32; ++index) {
        const double sky = ExpectedSky(RayOf(index).z);
        total += sky + math::Min(sky + 0.1, 1.0);
    }

    CHECK(IsNear(above.available, AvailableOf(total), 1.0e-6f));
    // 되비친 꼭 위쪽과 바로 본 위쪽은 밝기가 같다. 바로 본 쪽이다.
    CHECK(above.optimal == UpVector && above.suboptimal.z > 0.99f);
}

TEST(PlantLight_ATrunkReflectsSideways) {
    // x = 10에 선 굵기 3의 긴 원기둥이다.
    const PlantShadowSegment trunk{.start = Vec3(10.0f, 0.0f, -5000.0f),
                                   .end = Vec3(10.0f, 0.0f, 5000.0f),
                                   .radius = 3.0f,
                                   .branch = 7};
    PlantLightField field(TestAllocator());
    REQUIRE(field.Build(Span<const PlantShadowSegment>(&trunk, 1), {}));
    double total = 0.0;
    uint32 hits = 0;
    Vec3d away;
    for (uint32 index = 0; index < 64; ++index) {
        const Vec3d ray = RayOf(index);
        const double across = math::Sqrt(ray.x * ray.x + ray.y * ray.y);
        const double sky = ExpectedSky(ray.z);
        // 가로로 본 방향과 x축의 각이 asin(0.3) 안이면 맞는다. 세로는 그대로다.
        const bool isHit = across > 1.0e-6 && ray.x / across > math::Sqrt(1.0 - 0.09);
        total += isHit ? math::Min(sky + 0.1, 1.0) : sky;
        if (isHit) {
            ++hits;
            away = away - ray;
        }
    }

    REQUIRE(hits >= 4);
    const PlantBudExposure other = field.Measure(BudOn(1));
    CHECK(IsNear(other.available, AvailableOf(total), 1.0e-6f));
    CHECK(other.optimal == UpVector);
    CHECK(IsNear(other.suboptimal, Vec3(away / away.Length()), 1.0e-5f));
    // 자기 가지는 가리지 않는다. 번호가 없는 눈은 모두가 가린다.
    CHECK(IsNear(field.Measure(BudOn(7)).available, OpenSky(), 1.0e-6f));
    CHECK(field.Measure({}) == other);
}

TEST(PlantLight_OneOpenRayIsNotInside) {
    // 위아래가 열린 통의 축 위다. 곧은 위아래 말고는 모두 세 번 맞는다.
    const PlantShadowSegment tube{.start = Vec3(0.0f, 0.0f, -1000.0f),
                                  .end = Vec3(0.0f, 0.0f, 1000.0f),
                                  .radius = 5.0f,
                                  .branch = 2};
    PlantLightField field(TestAllocator());
    REQUIRE(field.Build(Span<const PlantShadowSegment>(&tube, 1), {}));
    const PlantBudExposure exposure = field.Measure(BudOn(1));
    CHECK(IsNear(exposure.available, AvailableOf(1.0 + 63 * 0.1), 1.0e-6f));
    CHECK(exposure.optimal == UpVector && exposure.suboptimal == UpVector);
}

TEST(PlantLight_InsideAClosedMeshIsDark) {
    PlantMesh box(TestAllocator());
    BuildBox(box, 1.0f);
    PlantLightField field(TestAllocator());
    const PlantShadowMesh obstacle{.mesh = &box,
                                   .placement = At(Vec3d(0.0, 0.0, 50.0), Vec3d(3.0, -9.0, 20.0))};
    REQUIRE(field.Build({}, Span<const PlantShadowMesh>(&obstacle, 1)));
    for (const Vec3& position : {Vec3(0.0f, 0.0f, 50.0f), Vec3(2.9f, 8.0f, 69.0f)}) {
        const PlantBudExposure inside = field.Measure({.position = position, .branch = 1});
        CHECK(inside.available == 0.0f && inside.optimal == UpVector);
        // 모든 쪽이 막히면 어느 쪽으로도 기울지 않는다.
        CHECK(inside.suboptimal == UpVector);
    }

    CHECK(field.Measure({.position = Vec3(0.0f, 0.0f, 71.0f), .branch = 1}).available > 0.0f);
}

TEST(PlantLight_StretchedMeshReflectsLikeTheBakedOne) {
    // 기울어진 판을 고르지 않게 늘린 것과, 늘린 자리에 바로 만든 것이다.
    const Vec3 positions[] = {Vec3(-1.0f, -1.0f, -1.0f), Vec3(1.0f, -1.0f, 1.0f),
                              Vec3(1.0f, 1.0f, 1.0f), Vec3(-1.0f, 1.0f, -1.0f)};
    const uint32 indices[] = {0, 1, 2, 0, 2, 3};
    const Transform3d placement(Quatd::FromUnitAxisAngle(Vec3d::Up(), 0.5), Vec3d(5.0, 3.0, 20.0),
                                Vec3d(200.0, 100.0, 10.0));
    Vec3 baked[4];
    for (uint32 corner = 0; corner < 4; ++corner) {
        baked[corner] = Vec3(placement.TransformPoint(Vec3d(positions[corner])));
    }

    PlantMesh stretched(TestAllocator());
    PlantMesh direct(TestAllocator());
    REQUIRE(stretched.Build(positions, indices) && direct.Build(baked, indices));
    PlantLightField a(TestAllocator());
    PlantLightField b(TestAllocator());
    const PlantShadowMesh first{.mesh = &stretched, .placement = placement};
    const PlantShadowMesh second{.mesh = &direct, .placement = {}};
    REQUIRE(a.Build({}, Span<const PlantShadowMesh>(&first, 1)));
    REQUIRE(b.Build({}, Span<const PlantShadowMesh>(&second, 1)));
    for (const float z : {0.0f, 40.0f}) {
        const PlantBudExposure left = a.Measure({.position = Vec3(0.0f, 0.0f, z)});
        const PlantBudExposure right = b.Measure({.position = Vec3(0.0f, 0.0f, z)});
        CHECK(IsNear(left.available, right.available, 1.0e-4f));
        CHECK(!IsNear(left.available, OpenSky(), 1.0e-3f));
        CHECK(IsNear(left.optimal, right.optimal) && IsNear(left.suboptimal, right.suboptimal));
    }
}

TEST(PlantLight_SkipsWhatHasNoSize) {
    PlantMesh plate(TestAllocator());
    BuildPlate(plate, 1000.0f);
    PlantMesh empty(TestAllocator());
    REQUIRE(empty.Build({}, {}));
    CHECK(empty.IsEmpty());
    const PlantShadowSegment segments[] = {
        {.start = Vec3(1.0f, 0.0f, 0.0f), .end = Vec3(1.0f, 0.0f, 9.0f), .radius = 0.0f},
        {.start = Vec3(1.0f, 0.0f, 0.0f), .end = Vec3(1.0f, 0.0f, 0.0f), .radius = 5.0f}};
    const PlantShadowMesh meshes[] = {
        {.mesh = &plate, .placement = At(Vec3d(0.0, 0.0, 10.0), Vec3d(1.0, 1.0, 0.0))},
        {.mesh = &empty, .placement = {}},
        {}};
    PlantLightField field(TestAllocator());
    REQUIRE(field.Build(segments, meshes));
    CHECK(field.Measure({}).available == PlantLightField(TestAllocator()).Measure({}).available);

    PlantShadowSegment wrong = segments[0];
    wrong.end.y = platform::PlatformMath::QuietNaN<float>();
    CHECK(field.Build(Span<const PlantShadowSegment>(&wrong, 1), {}).Error() ==
          ErrorCode::InvalidArgument);
    wrong = segments[0];
    wrong.radius = -1.0f;
    CHECK(field.Build(Span<const PlantShadowSegment>(&wrong, 1), {}).Error() ==
          ErrorCode::InvalidArgument);
    const PlantShadowMesh lost{
        .mesh = &plate, .placement = At(Vec3d(platform::PlatformMath::QuietNaN<double>(), 0, 0))};
    CHECK(field.Build({}, Span<const PlantShadowMesh>(&lost, 1)).Error() ==
          ErrorCode::InvalidArgument);
}

TEST(PlantLight_ABudOnTheGroundSeesTheSky) {
    // 땅의 면에 꼭 놓인 눈은 조금 띄운 눈과 같은 빛을 받는다.
    PlantMesh plate(TestAllocator());
    BuildPlate(plate, 100000.0f);
    for (const double flip : {1.0, -1.0}) {
        // 앞쪽은 뒤집은 크기에서도 위다: 판의 앞쪽(-z)을 반 바퀴 돌려 위로 놓는다.
        PlantLightField field(TestAllocator());
        const PlantShadowMesh ground{
            .mesh = &plate,
            .placement =
                Transform3d(Quatd::FromUnitAxisAngle(Vec3d(1.0, 0.0, 0.0), math::Pi<double>),
                            Vec3d(), Vec3d(flip, 1.0, 1.0))};
        REQUIRE(field.Build({}, Span<const PlantShadowMesh>(&ground, 1)));
        // 판의 꼭짓점이나 모서리가 아닌 자리와 대각선 위의 자리다.
        for (const float x : {3.0f, 0.0f}) {
            const PlantBudExposure resting = field.Measure({.position = Vec3(x, 1.0f, 0.0f)});
            const PlantBudExposure above = field.Measure({.position = Vec3(x, 1.0f, 1.0f)});
            CHECK(IsNear(resting.available, above.available, 1.0e-5f));
            CHECK(resting.available > 0.9f);
            CHECK(IsNear(resting.optimal, UpVector) && resting.suboptimal.z > 0.99f);
        }
    }
}

TEST(PlantLight_OnlyTheNearestCounts) {
    PlantMesh near(TestAllocator());
    BuildPlate(near, 100000.0f);
    PlantMesh far(TestAllocator());
    BuildSlope(far, 1000.0f, 0.3f);
    const PlantShadowMesh roofs[] = {{.mesh = &near, .placement = At(Vec3d(0.0, 0.0, 10.0))},
                                     {.mesh = &far, .placement = At(Vec3d(0.0, 0.0, 500.0))}};
    const PlantShadowMesh turned[] = {roofs[1], roofs[0]};
    PlantLightField one(TestAllocator());
    PlantLightField both(TestAllocator());
    PlantLightField other(TestAllocator());
    REQUIRE(one.Build({}, Span<const PlantShadowMesh>(roofs, 1)));
    REQUIRE(both.Build({}, roofs) && other.Build({}, turned));
    const PlantBudExposure expected = one.Measure(BudOn(1));
    CHECK(IsNear(both.Measure(BudOn(1)).available, expected.available, 1.0e-6f));
    CHECK(both.Measure(BudOn(1)) == other.Measure(BudOn(1)));
}

TEST(PlantLight_TheFirstGivenWinsATie) {
    // 꼭 위로 간 광선이 두 기운 판을 같은 자리에서 맞는다. 45도는 옆으로, 더 선 것은 위로 되비친다.
    PlantMesh level(TestAllocator());
    BuildSlope(level, 1.0f, 1.0f);
    PlantMesh steep(TestAllocator());
    BuildSlope(steep, 1.0f, 2.0f);
    const PlantShadowMesh meshes[] = {{.mesh = &level, .placement = At(Vec3d(0.0, 0.0, 64.0))},
                                      {.mesh = &steep, .placement = At(Vec3d(0.0, 0.0, 64.0))}};
    const PlantShadowMesh turned[] = {meshes[1], meshes[0]};
    PlantLightField a(TestAllocator());
    PlantLightField b(TestAllocator());
    REQUIRE(a.Build({}, meshes) && b.Build({}, turned));
    // 기울기 2인 면의 법선은 (-2, 0, 1) ÷ √5이고 꼭 위쪽은 높이 1 - 2 ÷ 5로 되비친다.
    const double open = static_cast<double>(OpenSky()) * 64.0 * ExpectedAverage - 1.0;
    CHECK(
        IsNear(a.Measure(BudOn(1)).available, AvailableOf(open + 0.1 + ExpectedSky(0.0)), 1.0e-5f));
    CHECK(
        IsNear(b.Measure(BudOn(1)).available, AvailableOf(open + 0.1 + ExpectedSky(0.6)), 1.0e-5f));
}

TEST(PlantLight_TwoBouncesShareTheLight) {
    // 잠망경이다: 꼭 위로 간 광선이 옆으로, 다시 위로 나간다.
    PlantMesh mirror(TestAllocator());
    BuildSlope(mirror, 0.5f, 1.0f);
    const PlantShadowMesh mirrors[] = {{.mesh = &mirror, .placement = At(Vec3d(0.1, 0.0, 50.1))},
                                       {.mesh = &mirror, .placement = At(Vec3d(60.1, 0.0, 50.1))}};
    PlantLightField field(TestAllocator());
    REQUIRE(field.Build({}, mirrors));
    const PlantBudExposure exposure = field.Measure(BudOn(1));
    const double open = static_cast<double>(OpenSky()) * 64.0 * ExpectedAverage - 1.0;
    CHECK(IsNear(exposure.available, AvailableOf(open + (0.2 + 1.0) / 2.0), 1.0e-5f));
    CHECK(IsNear(exposure.optimal, Vec3(RayOf(1))));
    CHECK(IsNear(exposure.suboptimal, Vec3(0.0f, 0.0f, -1.0f)));
}

TEST(PlantLight_AShortSegmentEnds) {
    // 눈의 높이를 가운데로 위아래 4까지만 있는 원기둥이다.
    const PlantShadowSegment stub{
        .start = Vec3(10.0f, 0.0f, -4.0f), .end = Vec3(10.0f, 0.0f, 4.0f), .radius = 6.0f};
    PlantLightField field(TestAllocator());
    REQUIRE(field.Build(Span<const PlantShadowSegment>(&stub, 1), {}));
    double total = 0.0;
    uint32 hits = 0;
    uint32 passes = 0;
    for (uint32 index = 0; index < 64; ++index) {
        const Vec3d ray = RayOf(index);
        const double across = math::Sqrt(ray.x * ray.x + ray.y * ray.y);
        const double sky = ExpectedSky(ray.z);
        const double side = across > 1.0e-6 ? 10.0 * ray.y / across : 10.0;
        const bool isToward = ray.x > 0.0 && math::Abs(side) < 6.0;
        bool isHit = false;
        if (isToward) {
            const double distance = 10.0 * ray.x / across - math::Sqrt(36.0 - side * side);
            isHit = math::Abs(distance * ray.z / across) <= 4.0;
            ++(isHit ? hits : passes);
        }

        total += isHit ? math::Min(sky + 0.1, 1.0) : sky;
    }

    REQUIRE(hits >= 2 && passes >= 2);
    CHECK(IsNear(field.Measure(BudOn(1)).available, AvailableOf(total), 1.0e-6f));
}

TEST(PlantLight_ARayEntersTheOpenEnd) {
    // 내려가는 광선 하나가 통의 위로 들어가 안쪽 벽을 맞고 아래로 빠진다.
    const Vec3d ray = RayOf(44);
    const double across = math::Sqrt(ray.x * ray.x + ray.y * ray.y);
    const Vec3d ahead(ray.x / across, ray.y / across, 0.0);
    const Vec3d wall = ray * 60.0;
    const Vec3d axis = wall - ahead * 2.0;
    // 통을 가로지르는 동안 내려가는 높이의 반씩 위아래로 둔다.
    const double half = 2.0 * -ray.z / across;
    const PlantShadowSegment tube{.start = Vec3(axis - Vec3d(0.0, 0.0, half)),
                                  .end = Vec3(axis + Vec3d(0.0, 0.0, half)),
                                  .radius = 2.0f};
    PlantLightField field(TestAllocator());
    REQUIRE(field.Build(Span<const PlantShadowSegment>(&tube, 1), {}));
    const PlantBudExposure exposure = field.Measure(BudOn(1));
    CHECK(IsNear(exposure.suboptimal, Vec3(ray * -1.0), 1.0e-5f));
    CHECK(IsNear(exposure.available,
                 AvailableOf(static_cast<double>(OpenSky()) * 64.0 * ExpectedAverage + 0.1),
                 1.0e-5f));
}

TEST(PlantLight_OwnLeavesDoNotShade) {
    PlantMesh plate(TestAllocator());
    BuildPlate(plate, 1000.0f);
    const PlantShadowMesh leaf{.mesh = &plate, .placement = At(Vec3d(0.0, 0.0, 10.0)), .branch = 3};
    PlantLightField field(TestAllocator());
    REQUIRE(field.Build({}, Span<const PlantShadowMesh>(&leaf, 1)));
    CHECK(IsNear(field.Measure(BudOn(3)).available, OpenSky(), 1.0e-6f));
    CHECK(field.Measure(BudOn(4)).available < 0.3f && field.Measure(BudOn(0)).available < 0.3f);
}

TEST(PlantLight_RefusesWhatIsTooFar) {
    PlantMesh plate(TestAllocator());
    BuildPlate(plate, 1.0f);
    PlantLightField field(TestAllocator());
    const PlantShadowMesh lost{.mesh = &plate, .placement = At(Vec3d(1.0e39, 0.0, 0.0))};
    CHECK(field.Build({}, Span<const PlantShadowMesh>(&lost, 1)).Error() ==
          ErrorCode::InvalidArgument);
    const PlantShadowSegment wide{
        .start = Vec3(), .end = Vec3(0.0f, 0.0f, 3.0e38f), .radius = 1.0f};
    CHECK(field.Build(Span<const PlantShadowSegment>(&wide, 1), {}).Error() ==
          ErrorCode::InvalidArgument);
}

TEST(PlantBoxTree_MissesNoBoxOnTheWay) {
    constexpr uint32 BoxCount = 500;
    RandomStream random(99);
    const auto place = [&](float size) noexcept {
        return Vec3d(Vec3(random.NextFloatInRange(-size, size),
                          random.NextFloatInRange(-size, size),
                          random.NextFloatInRange(-size, size)));
    };
    Array<PlantBox> boxes(TestAllocator());
    for (uint32 index = 0; index < BoxCount; ++index) {
        // 열에 하나는 같은 자리에 겹친다.
        const Vec3d center = index % 10 == 0 ? Vec3d(5.0, 5.0, 5.0) : place(100.0f);
        const Vec3d half(random.NextDouble01() * 20.0, random.NextDouble01() * 20.0,
                         random.NextDouble01() * 20.0);
        REQUIRE(boxes.TryPushBack({center - half, center + half}));
    }

    PlantBoxTree tree(TestAllocator());
    REQUIRE(tree.Build(boxes.View()));
    uint32 crossed = 0;
    uint32 skipped = 0;
    Array<uint8> seen(TestAllocator());
    REQUIRE(seen.TryResize(BoxCount));
    for (uint32 round = 0; round < 300; ++round) {
        const Vec3d origin = place(150.0f);
        // 상자들이 있는 곳의 한 점을 지난다. 셋에 하나는 축과 나란하다.
        const Vec3d direction =
            round % 3 == 0 ? Vec3d(0.0, 0.0, 300.0) : (place(100.0f) - origin) * 1.5;
        for (uint8& flag : seen) {
            flag = 0;
        }

        const double limit = 1.0;
        tree.VisitAlong(origin, direction, limit, [&](uint32 item) noexcept { ++seen[item]; });
        const double from[3] = {origin.x, origin.y, origin.z};
        const double along[3] = {direction.x, direction.y, direction.z};
        for (uint32 index = 0; index < BoxCount; ++index) {
            const PlantBox& box = boxes[index];
            const double low[3] = {box.min.x, box.min.y, box.min.z};
            const double high[3] = {box.max.x, box.max.y, box.max.z};
            double enter = 0.0;
            double leave = 1.0;
            for (uint32 axis = 0; axis < 3; ++axis) {
                if (along[axis] == 0.0) {
                    leave = from[axis] < low[axis] || from[axis] > high[axis] ? -1.0 : leave;
                    continue;
                }

                const double a = (low[axis] - from[axis]) / along[axis];
                const double b = (high[axis] - from[axis]) / along[axis];
                enter = math::Max(enter, math::Min(a, b));
                leave = math::Min(leave, math::Max(a, b));
            }

            if (enter <= leave) {
                ++crossed;
                CHECK(seen[index] == 1);
            } else {
                CHECK(seen[index] <= 1);
                skipped += seen[index] == 0 ? 1 : 0;
            }
        }
    }

    // 지나는 것이 있었고, 대부분의 상자는 보지 않았다.
    CHECK(crossed > 1000 && skipped > BoxCount * 300 / 2);
}

TEST(PlantMesh_RefusesBrokenTriangles) {
    PlantMesh mesh(TestAllocator());
    BuildBox(mesh, 2.0f);
    CHECK(mesh.Min() == Vec3(-2.0f, -2.0f, -2.0f) && mesh.Max() == Vec3(2.0f, 2.0f, 2.0f));
    Vec3 positions[] = {Vec3(), Vec3(1.0f, 0.0f, 0.0f), Vec3(0.0f, 1.0f, 0.0f)};
    const uint32 outside[] = {0, 1, 3};
    CHECK(mesh.Build(positions, outside).Error() == ErrorCode::InvalidArgument);
    // 실패하면 앞의 것도 남지 않는다.
    CHECK(mesh.IsEmpty() && mesh.Tree().TriangleCount() == 0 && mesh.Max() == Vec3());
    const uint32 triangle[] = {0, 1, 2};
    CHECK(mesh.Build(positions, Span<const uint32>(triangle, 2)).Error() ==
          ErrorCode::InvalidArgument);
    REQUIRE(mesh.Build(positions, triangle));
    CHECK(mesh.FacingOf(0) == Vec3d(0.0, 0.0, -1.0));
    positions[2].z = platform::PlatformMath::QuietNaN<float>();
    CHECK(mesh.Build(positions, triangle).Error() == ErrorCode::InvalidArgument);
}

TEST(PlantLight_ResultDoesNotDependOnOrderOrThreads) {
    constexpr uint32 SegmentCount = 300;
    constexpr uint32 LeafCount = 200;
    constexpr uint32 BudCount = 400;
    PlantMesh leaf(TestAllocator());
    BuildPlate(leaf, 10.0f);
    RandomStream random(7023);
    const auto place = [&]() noexcept {
        return Vec3(random.NextFloatInRange(-200.0f, 200.0f),
                    random.NextFloatInRange(-200.0f, 200.0f),
                    random.NextFloatInRange(0.0f, 400.0f));
    };

    Array<PlantShadowSegment> segments(TestAllocator());
    for (uint32 index = 0; index < SegmentCount; ++index) {
        const Vec3 start = place();
        REQUIRE(segments.TryPushBack(
            {.start = start,
             .end = start + Vec3(random.NextFloatInRange(-30.0f, 30.0f),
                                 random.NextFloatInRange(-30.0f, 30.0f), 20.0f),
             .radius = random.NextFloatInRange(0.2f, 6.0f),
             .branch = index / 10 + 1}));
    }

    Array<PlantShadowMesh> leaves(TestAllocator());
    for (uint32 index = 0; index < LeafCount; ++index) {
        REQUIRE(leaves.TryPushBack(
            {.mesh = &leaf,
             .placement = Transform3d(
                 Quatd::FromUnitAxisAngle(Vec3d(1.0, 0.0, 0.0), random.NextDouble01() * 3.0),
                 Vec3d(place()), Vec3d(1.0, 1.5, 1.0)),
             .branch = index / 10 + 1}));
    }

    Array<PlantLightBud> buds(TestAllocator());
    for (uint32 index = 0; index < BudCount; ++index) {
        REQUIRE(buds.TryPushBack({.position = place(), .branch = index / 13 + 1}));
    }

    Array<PlantBudExposure> alone(TestAllocator());
    Array<PlantBudExposure> shared(TestAllocator());
    Array<PlantBudExposure> turned(TestAllocator());
    REQUIRE(alone.TryResize(BudCount) && shared.TryResize(BudCount) && turned.TryResize(BudCount));
    PlantLightField field(TestAllocator());
    REQUIRE(field.Build(segments.View(), leaves.View()));
    REQUIRE(field.Measure(buds.View(), alone.View(), nullptr, {}));

    WorkerScheduler scheduler(TestAllocator());
    WorkerSchedulerConfig config;
    config.workerCount = 3;
    REQUIRE(scheduler.Start(config));
    REQUIRE(field.Measure(buds.View(), shared.View(), &scheduler, {}));

    // 넣는 차례를 뒤집는다. 나무가 빠뜨리지 않는지는 PlantBoxTree의 시험이 본다.
    Array<PlantShadowSegment> lastSegments(TestAllocator());
    for (uint32 index = SegmentCount; index > 0; --index) {
        REQUIRE(lastSegments.TryPushBack(segments[index - 1]));
    }

    Array<PlantShadowMesh> lastLeaves(TestAllocator());
    for (uint32 index = LeafCount; index > 0; --index) {
        REQUIRE(lastLeaves.TryPushBack(leaves[index - 1]));
    }

    PlantLightField reversed(TestAllocator());
    REQUIRE(reversed.Build(lastSegments.View(), lastLeaves.View()));
    REQUIRE(reversed.Measure(buds.View(), turned.View(), nullptr, {}));
    uint32 shaded = 0;
    for (uint32 index = 0; index < BudCount; ++index) {
        CHECK(alone[index] == shared[index]);
        CHECK(alone[index] == turned[index]);
        shaded += IsNear(alone[index].available, OpenSky(), 1.0e-3f) ? 0 : 1;
    }

    CHECK(shaded > BudCount / 2);

    // 길이가 다르면 쓰지 않는다. 취소는 묶음마다 본다.
    CHECK(field.Measure(buds.View(), turned.View().Slice(0, 3), nullptr, {}).Error() ==
          ErrorCode::InvalidArgument);
    auto source = CancelSource::Create(TestAllocator());
    REQUIRE(source);
    source.Value().Cancel();
    CHECK(field.Measure(buds.View(), turned.View(), nullptr, source.Value().Token()).Error() ==
          ErrorCode::Cancelled);
    CHECK(field.Measure(buds.View(), turned.View(), &scheduler, source.Value().Token()).Error() ==
          ErrorCode::Cancelled);
    REQUIRE(scheduler.Shutdown());
}

} // namespace rocks::test::plant_light_file
