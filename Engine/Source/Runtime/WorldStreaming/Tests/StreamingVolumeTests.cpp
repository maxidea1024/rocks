#include <Base/InitializerList.h>
#include <Platform/PlatformMath.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <TestSupport/Test.h>
#include <WorldStreaming/StreamingVolume.h>

// 소스 모양을 범위로 풀고 셀 상자와 만나는지 보는 시험이다(Docs/Design/WorldStreaming 4.4.2절·5.5절
// WS5): 격자 고르기, 반지름 두 방식, 상대 위치와 회전, 2D·3D·force2D, 구 경계, 부채꼴.
using namespace rocks;

namespace streaming_volume_tests_file {

namespace {

constexpr int32 LoadingRange = 1000;
constexpr double Tolerance = 1.0e-6;

StreamingGrid GridOf(bool is2D) noexcept {
    StreamingGrid grid;
    grid.loadingRange = LoadingRange;
    grid.is2D = is2D;
    return grid;
}

bool Near(const Vec3d& left, const Vec3d& right) noexcept {
    return (left - right).Length() < Tolerance;
}

// (x, y, z)에서 시작하는 한 변 10의 상자다.
Box<double> BoxAt(double x, double y, double z) noexcept {
    return Box<double>(Vec3d(x, y, z), Vec3d(x + 10.0, y + 10.0, z + 10.0));
}

StreamingVolume SectorOf(double angle) noexcept {
    StreamingVolume volume;
    volume.radius = 1000.0;
    volume.angle = angle;
    return volume;
}

struct SourceFixture {
    SourceFixture() noexcept : source(allocator) {
    }

    Optional<StreamingVolume> First(bool is2D) noexcept {
        return MakeStreamingVolume(source, GridOf(is2D), 0);
    }

    SystemAllocator allocator;
    StreamingSource source;
};

} // namespace

// 빈 Include는 모든 격자, 이름이 있으면 그 격자만, Exclude는 그 격자만 뺀다. 빈 Exclude는 모든
// 격자다.
TEST(StreamingVolume_SelectsGrids) {
    SystemAllocator allocator;
    NamePool names(allocator);
    REQUIRE(names.Initialize());
    {
        auto main = names.TryIntern("Main");
        auto detail = names.TryIntern("Detail");
        REQUIRE(main && detail);
        StreamingSource source(allocator);
        CHECK(SelectsStreamingGrid(source, main.Value()));
        source.targetBehavior = StreamingSourceTargetBehavior::Exclude;
        CHECK(SelectsStreamingGrid(source, main.Value()));
        REQUIRE(source.targetGrids.TryPushBack(detail.Value()));
        CHECK(SelectsStreamingGrid(source, main.Value()));
        CHECK(!SelectsStreamingGrid(source, detail.Value()));
        source.targetBehavior = StreamingSourceTargetBehavior::Include;
        CHECK(!SelectsStreamingGrid(source, main.Value()));
        CHECK(SelectsStreamingGrid(source, detail.Value()));
    }

    CHECK(names.Shutdown());
}

// 모양이 없으면 격자 로드 범위 구 하나다. 모양은 격자 범위에 배율을 곱하거나 자기 반지름을 쓴다.
TEST(StreamingVolume_Radius) {
    SourceFixture f;
    f.source.location = Vec3d(1.0, 2.0, 3.0);
    CHECK(StreamingVolumeCount(f.source) == 1);
    auto plain = f.First(true);
    REQUIRE(plain);
    CHECK(plain->radius == LoadingRange && plain->angle == 360.0);
    CHECK(plain->center == f.source.location && plain->ignoresHeight);

    StreamingSourceShape scaled;
    scaled.loadingRangeScale = 2.0f;
    scaled.radius = 7.0f;
    StreamingSourceShape own;
    own.useGridLoadingRange = false;
    own.loadingRangeScale = 2.0f;
    own.radius = 7.0f;
    REQUIRE(f.source.shapes.TryPushBack(scaled) && f.source.shapes.TryPushBack(own));
    CHECK(StreamingVolumeCount(f.source) == 2);
    auto first = MakeStreamingVolume(f.source, GridOf(true), 0);
    auto second = MakeStreamingVolume(f.source, GridOf(true), 1);
    REQUIRE(first && second);
    CHECK(first->radius == 2.0 * LoadingRange && second->radius == 7.0);
}

// 고를 수 없는 모양은 값이 없다. 부채꼴이 아니면 각은 보지 않는다.
TEST(StreamingVolume_RejectsEmptyShapes) {
    const float bad = platform::PlatformMath::Infinity<float>();
    const struct {
        bool gridRange;
        float scale;
        float radius;
        bool sector;
        float angle;
        bool usable;
    } shapes[] = {
        {true, 0.0f, 5.0f, false, 360.0f, false}, {true, -1.0f, 5.0f, false, 360.0f, false},
        {true, bad, 5.0f, false, 360.0f, false},  {false, 1.0f, 0.0f, false, 360.0f, false},
        {false, 1.0f, 5.0f, true, 0.0f, false},   {false, 1.0f, 5.0f, true, bad, true},
        {false, 0.0f, 5.0f, false, 0.0f, true},   {false, 0.0f, 5.0f, true, 400.0f, true}};
    for (const auto& each : shapes) {
        SourceFixture f;
        StreamingSourceShape shape;
        shape.useGridLoadingRange = each.gridRange;
        shape.loadingRangeScale = each.scale;
        shape.radius = each.radius;
        shape.isSector = each.sector;
        shape.sectorAngle = each.angle;
        REQUIRE(f.source.shapes.TryPushBack(shape));
        auto volume = f.First(true);
        CHECK(volume.HasValue() == each.usable);
        CHECK(!volume || volume->angle == 360.0);
    }

    SourceFixture f;
    StreamingSourceShape shape;
    shape.location.x = platform::PlatformMath::Infinity<double>();
    REQUIRE(f.source.shapes.TryPushBack(shape));
    CHECK(!f.First(true));
}

// 모양의 자리와 회전은 소스 기준이다. 2D 격자와 force2D는 yaw만 쓰고 모양의 높이를 버린다.
TEST(StreamingVolume_RelativePlacement) {
    SourceFixture f;
    f.source.location = Vec3d(100.0, 0.0, 50.0);
    f.source.rotation = Rotator<double>(0.0, 90.0, 0.0).ToQuaternion();
    StreamingSourceShape shape;
    shape.location = Vec3d(10.0, 0.0, 5.0);
    shape.rotation = Rotator<double>(0.0, 90.0, 0.0);
    REQUIRE(f.source.shapes.TryPushBack(shape));
    auto flat = f.First(true);
    auto full = f.First(false);
    REQUIRE(flat && full);
    CHECK(Near(flat->center, Vec3d(100.0, 10.0, 50.0)));
    CHECK(Near(full->center, Vec3d(100.0, 10.0, 55.0)));
    CHECK(Near(flat->axis, Vec3d(-1.0, 0.0, 0.0)) && Near(full->axis, Vec3d(-1.0, 0.0, 0.0)));
    CHECK(flat->ignoresHeight && !full->ignoresHeight);

    // 위를 보는 소스도 2D에서는 앞을 본다.
    f.source.shapes.Clear();
    f.source.rotation = Rotator<double>(60.0, 90.0, 0.0).ToQuaternion();
    flat = f.First(true);
    full = f.First(false);
    REQUIRE(flat && full);
    CHECK(Near(flat->axis, Vec3d(0.0, 1.0, 0.0)));
    CHECK(full->axis.z > 0.8);
    f.source.force2D = true;
    full = f.First(false);
    REQUIRE(full);
    CHECK(full->ignoresHeight && Near(full->axis, Vec3d(0.0, 1.0, 0.0)));
}

// 구는 닿기만 해도 만난다. 높이는 2D에서만 보지 않는다. 축이 아니라 모서리까지의 거리로 본다.
TEST(StreamingVolume_SphereEdge) {
    StreamingVolume volume;
    volume.radius = 100.0;
    CHECK(IntersectsStreamingVolume(volume, BoxAt(100.0, 0.0, 0.0)));
    CHECK(!IntersectsStreamingVolume(volume, BoxAt(100.5, 0.0, 0.0)));
    CHECK(IntersectsStreamingVolume(volume, BoxAt(-110.0, 0.0, 0.0)));
    CHECK(!IntersectsStreamingVolume(volume, BoxAt(-110.5, 0.0, 0.0)));
    CHECK(IntersectsStreamingVolume(volume, BoxAt(60.0, 80.0, 0.0)));
    CHECK(!IntersectsStreamingVolume(volume, BoxAt(80.0, 80.0, 0.0)));
    CHECK(IntersectsStreamingVolume(volume, BoxAt(-5.0, -5.0, 0.0)));
    CHECK(IntersectsStreamingVolume(volume, BoxAt(0.0, 0.0, 5000.0)));
    volume.ignoresHeight = false;
    CHECK(!IntersectsStreamingVolume(volume, BoxAt(0.0, 0.0, 5000.0)));
    CHECK(IntersectsStreamingVolume(volume, BoxAt(0.0, 0.0, 100.0)));
}

// 반원보다 좁은 부채꼴: 앞쪽 안과 걸친 것은 고르고, 옆과 뒤는 뺀다. 거리는 그대로 본다.
TEST(StreamingVolume_NarrowSector) {
    const StreamingVolume volume = SectorOf(90.0);
    CHECK(IntersectsStreamingVolume(volume, BoxAt(500.0, 0.0, 0.0)));
    CHECK(IntersectsStreamingVolume(volume, BoxAt(500.0, 480.0, 0.0)));
    CHECK(IntersectsStreamingVolume(volume, BoxAt(500.0, 495.0, 0.0)));
    CHECK(!IntersectsStreamingVolume(volume, BoxAt(500.0, 520.0, 0.0)));
    CHECK(!IntersectsStreamingVolume(volume, BoxAt(500.0, -540.0, 0.0)));
    CHECK(!IntersectsStreamingVolume(volume, BoxAt(-500.0, 0.0, 0.0)));
    CHECK(!IntersectsStreamingVolume(volume, BoxAt(1001.0, 0.0, 0.0)));
    // 소스를 품은 상자와 부채꼴을 가로지르는 큰 상자다.
    CHECK(IntersectsStreamingVolume(volume, BoxAt(-5.0, -5.0, 0.0)));
    CHECK(IntersectsStreamingVolume(
        volume, Box<double>(Vec3d(300.0, -900.0, 0.0), Vec3d(320.0, 900.0, 10.0))));
}

// 반원보다 넓은 부채꼴은 뒤쪽에 남은 빈 곳에 통째로 든 것만 뺀다.
TEST(StreamingVolume_WideSector) {
    const StreamingVolume volume = SectorOf(270.0);
    CHECK(IntersectsStreamingVolume(volume, BoxAt(500.0, 0.0, 0.0)));
    CHECK(IntersectsStreamingVolume(volume, BoxAt(0.0, 500.0, 0.0)));
    CHECK(IntersectsStreamingVolume(volume, BoxAt(-300.0, 500.0, 0.0)));
    CHECK(!IntersectsStreamingVolume(volume, BoxAt(-500.0, 0.0, 0.0)));
    CHECK(!IntersectsStreamingVolume(volume, BoxAt(-500.0, 300.0, 0.0)));
    CHECK(IntersectsStreamingVolume(volume, BoxAt(-500.0, 495.0, 0.0)));
    const StreamingVolume whole = SectorOf(360.0);
    CHECK(IntersectsStreamingVolume(whole, BoxAt(-500.0, 0.0, 0.0)));
}

// 부채꼴은 소스 회전을 따라 돈다.
TEST(StreamingVolume_SectorTurnsWithSource) {
    SourceFixture f;
    StreamingSourceShape shape;
    shape.isSector = true;
    shape.sectorAngle = 90.0f;
    REQUIRE(f.source.shapes.TryPushBack(shape));
    f.source.rotation = Rotator<double>(0.0, 90.0, 0.0).ToQuaternion();
    auto volume = f.First(true);
    REQUIRE(volume);
    CHECK(IntersectsStreamingVolume(volume.Value(), BoxAt(0.0, 500.0, 0.0)));
    CHECK(!IntersectsStreamingVolume(volume.Value(), BoxAt(500.0, 0.0, 0.0)));
}

} // namespace streaming_volume_tests_file
