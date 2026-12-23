#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Mesh/StaticMesh/StaticMeshCardsValidation.h>
#include <MeshRepresentation/MeshCardBuild.h>
#include <Platform/PlatformMath.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>

// 메시 카드 빌드 시험이다(Docs/Design/Renderer 37.5e절 1): 상자·평면·구·방, 거의 양면, 개수 제한,
// 큰 메시의 격자, 카드 상자의 범위, 스레드 수와 무관한 값, 거부.
using namespace rocks;
namespace mesh_card_build_tests_file {
namespace {

struct Geometry {
    explicit Geometry(Allocator& allocator) noexcept
        : positions(allocator), indices(allocator), sections(allocator) {
    }

    Array<Vec3> positions;
    Array<uint32> indices;
    Array<MeshDistanceFieldSection> sections;
    Box<double> bounds = Box<double>::Empty();
};

// 앞면이 facing 쪽을 보는 삼각형이다.
bool AddTriangle(Geometry& geometry, const Vec3& a, const Vec3& b, const Vec3& c,
                 const Vec3d& facing) noexcept {
    const bool keep = Dot(Cross(Vec3d(c - a), Vec3d(b - a)), facing) >= 0.0;
    const Vec3 corners[] = {a, keep ? b : c, keep ? c : b};
    for (const Vec3& corner : corners) {
        const auto index = static_cast<uint32>(geometry.positions.Size());
        if (!geometry.positions.TryPushBack(corner) || !geometry.indices.TryPushBack(index)) {
            return false;
        }

        const Vec3d point(corner);
        geometry.bounds = geometry.bounds.IsValid()
                              ? Box<double>(Vec3d(math::Min(geometry.bounds.min.x, point.x),
                                                  math::Min(geometry.bounds.min.y, point.y),
                                                  math::Min(geometry.bounds.min.z, point.z)),
                                            Vec3d(math::Max(geometry.bounds.max.x, point.x),
                                                  math::Max(geometry.bounds.max.y, point.y),
                                                  math::Max(geometry.bounds.max.z, point.z)))
                              : Box<double>(point, point);
    }

    return true;
}

// 가운데가 center인 상자다. inward면 앞면이 안쪽을 본다.
bool AddBox(Geometry& geometry, const Vec3& center, const Vec3& half, bool inward) noexcept {
    for (uint32 direction = 0; direction < StaticMeshCardDirections; ++direction) {
        const StaticMeshCardAxes axes = StaticMeshCardAxesOf(direction);
        const auto along = [&](const Vec3& axis) noexcept {
            return axis * math::Abs(Dot(axis, half));
        };
        const Vec3 x = along(axes.x);
        const Vec3 y = along(axes.y);
        const Vec3 face = center + along(axes.z);
        const Vec3d facing = Vec3d(axes.z) * (inward ? -1.0 : 1.0);
        if (!AddTriangle(geometry, face - x - y, face + x - y, face + x + y, facing) ||
            !AddTriangle(geometry, face - x - y, face + x + y, face - x + y, facing)) {
            return false;
        }
    }

    return true;
}

bool AddSection(Geometry& geometry, bool twoSided) noexcept {
    MeshDistanceFieldSection section;
    for (const MeshDistanceFieldSection& previous : geometry.sections) {
        section.firstIndex += previous.triangleCount * 3;
    }

    section.triangleCount = static_cast<uint32>(geometry.indices.Size() - section.firstIndex) / 3;
    section.twoSided = twoSided;
    return geometry.sections.TryPushBack(section).IsOk();
}

constexpr uint32 SphereRings = 32;
constexpr uint32 SphereSegments = 64;

bool AddSphere(Geometry& geometry, double radius) noexcept {
    const auto point = [&](uint32 ring, uint32 segment) noexcept {
        const double polar = math::Pi<double> * ring / SphereRings;
        const double around = 2.0 * math::Pi<double> * (segment % SphereSegments) / SphereSegments;
        const double side = radius * platform::PlatformMath::Sin(polar);
        return Vec3(Vec3d(side * platform::PlatformMath::Cos(around),
                          side * platform::PlatformMath::Sin(around),
                          radius * platform::PlatformMath::Cos(polar)));
    };
    for (uint32 ring = 0; ring < SphereRings; ++ring) {
        for (uint32 segment = 0; segment < SphereSegments; ++segment) {
            const Vec3 a = point(ring, segment);
            const Vec3 b = point(ring, segment + 1);
            const Vec3 c = point(ring + 1, segment + 1);
            const Vec3 d = point(ring + 1, segment);
            if (!AddTriangle(geometry, a, b, c, Vec3d(a + c)) ||
                !AddTriangle(geometry, a, c, d, Vec3d(a + c))) {
                return false;
            }
        }
    }

    return true;
}

MeshCardInput InputOf(const Geometry& geometry) noexcept {
    MeshCardInput input;
    input.positions = geometry.positions.View();
    input.indices = geometry.indices.View();
    input.sections = geometry.sections.View();
    input.bounds = geometry.bounds;
    return input;
}

uint32 CountDirection(const StaticMeshCards& cards, uint32 direction) noexcept {
    uint32 count = 0;
    for (const StaticMeshCard& card : cards.cards) {
        count += card.direction == direction ? 1 : 0;
    }

    return count;
}

// 카드 공간 좌표다(가운데 기준 cm).
Vec3d InCard(const StaticMeshCard& card, const Vec3d& position) noexcept {
    const StaticMeshCardAxes axes = StaticMeshCardAxesOf(card.direction);
    const Vec3d offset = position - Vec3d(card.center);
    return Vec3d(Dot(offset, Vec3d(axes.x)), Dot(offset, Vec3d(axes.y)),
                 Dot(offset, Vec3d(axes.z)));
}

bool Contains(const StaticMeshCard& card, const Vec3d& position) noexcept {
    const Vec3d local = InCard(card, position);
    return math::Abs(local.x) <= card.halfExtent.x && math::Abs(local.y) <= card.halfExtent.y &&
           math::Abs(local.z) <= card.halfExtent.z;
}

// 평면 축은 상자 안, 깊이는 상자 ± 10 cm 안이다.
bool InsideBounds(const StaticMeshCards& cards) noexcept {
    for (const StaticMeshCard& card : cards.cards) {
        const StaticMeshCardAxes axes = StaticMeshCardAxesOf(card.direction);
        const Vec3d center = cards.bounds.Center();
        const Vec3d half = cards.bounds.HalfExtents();
        const auto fits = [&](const Vec3& axis, float extent, double margin) noexcept {
            const Vec3d unit(axis);
            const double offset = math::Abs(Dot(Vec3d(card.center) - center, unit));
            return offset + extent <= math::Abs(Dot(half, unit)) + margin + 1.0e-3;
        };
        if (!fits(axes.x, card.halfExtent.x, 0.0) || !fits(axes.y, card.halfExtent.y, 0.0) ||
            !fits(axes.z, card.halfExtent.z, 10.0)) {
            return false;
        }
    }

    return true;
}

bool SameCards(const StaticMeshCards& a, const StaticMeshCards& b) noexcept {
    if (a.cards.Size() != b.cards.Size() || a.mostlyTwoSided != b.mostlyTwoSided ||
        !(a.bounds.min == b.bounds.min) || !(a.bounds.max == b.bounds.max)) {
        return false;
    }

    for (usize index = 0; index < a.cards.Size(); ++index) {
        if (!(a.cards[index].center == b.cards[index].center) ||
            !(a.cards[index].halfExtent == b.cards[index].halfExtent) ||
            a.cards[index].direction != b.cards[index].direction) {
            return false;
        }
    }

    return true;
}

} // namespace

// 상자는 면마다 카드 하나다. 카드는 그 면 전체를 덮고 바깥으로 여유가 있다.
TEST(MeshCards_BoxHasOneCardPerFace) {
    SystemAllocator allocator;
    Geometry geometry(allocator);
    const Vec3 half(200.0f, 100.0f, 50.0f);
    REQUIRE(AddBox(geometry, Vec3(30.0f, 0.0f, -20.0f), half, false) &&
            AddSection(geometry, false));
    StaticMeshCards cards(allocator);
    REQUIRE(BuildMeshCards(InputOf(geometry), cards));
    REQUIRE(cards.cards.Size() == 6);
    CHECK(ValidateStaticMeshCards(cards) && InsideBounds(cards) && !cards.mostlyTwoSided);
    CHECK(cards.bounds.min == geometry.bounds.min - Vec3d::Splat(1.0) &&
          cards.bounds.max == geometry.bounds.max + Vec3d::Splat(1.0));
    for (uint32 direction = 0; direction < StaticMeshCardDirections; ++direction) {
        const StaticMeshCard& card = cards.cards[direction];
        CHECK(card.direction == direction);
        const StaticMeshCardAxes axes = StaticMeshCardAxesOf(direction);
        const auto along = [&](const Vec3& axis) noexcept {
            return Vec3d(axis) * math::Abs(Dot(Vec3d(axis), Vec3d(half)));
        };
        const Vec3d face = Vec3d(30.0, 0.0, -20.0) + along(axes.z);
        // 격자는 반올림으로 상자와 칸의 1/4까지 어긋난다.
        const double shrink = 0.95;
        CHECK(Contains(card, face + (along(axes.x) + along(axes.y)) * shrink));
        CHECK(Contains(card, face - (along(axes.x) + along(axes.y)) * shrink));
        // 면 바로 앞이 카드 안이라 가까운 면이 표면을 자르지 않는다.
        CHECK(Contains(card, face + Vec3d(axes.z) * 2.0));
    }
}

// 한 면 평면은 앞면 쪽 카드 하나, 양면 평면은 둘이고 거의 양면이다. 뺀 섹션과 0장은 비어 있다.
TEST(MeshCards_PlaneSidesAndEmptyResults) {
    SystemAllocator allocator;
    Geometry geometry(allocator);
    const Vec3d up(0.0, 0.0, 1.0);
    const Vec3 corners[] = {Vec3(-100.0f, -100.0f, 0.0f), Vec3(100.0f, -100.0f, 0.0f),
                            Vec3(100.0f, 100.0f, 0.0f), Vec3(-100.0f, 100.0f, 0.0f)};
    REQUIRE(AddTriangle(geometry, corners[0], corners[1], corners[2], up) &&
            AddTriangle(geometry, corners[0], corners[2], corners[3], up) &&
            AddSection(geometry, false));
    StaticMeshCards cards(allocator);
    REQUIRE(BuildMeshCards(InputOf(geometry), cards));
    REQUIRE(cards.cards.Size() == 1);
    CHECK(cards.cards[0].direction == 5 && Contains(cards.cards[0], Vec3d(0.0, 0.0, 0.0)));

    geometry.sections[0].twoSided = true;
    REQUIRE(BuildMeshCards(InputOf(geometry), cards));
    REQUIRE(cards.cards.Size() == 2);
    CHECK(cards.cards[0].direction == 4 && cards.cards[1].direction == 5 && cards.mostlyTwoSided);

    // 메시 설정도 같다.
    geometry.sections[0].twoSided = false;
    MeshCardInput asTwoSided = InputOf(geometry);
    asTwoSided.asIfTwoSided = true;
    StaticMeshCards setting(allocator);
    REQUIRE(BuildMeshCards(asTwoSided, setting));
    CHECK(SameCards(setting, cards));

    MeshCardInput none = InputOf(geometry);
    none.maxCards = 0;
    REQUIRE(BuildMeshCards(none, cards));
    CHECK(!cards.IsPresent());
    geometry.sections[0].included = false;
    REQUIRE(BuildMeshCards(InputOf(geometry), cards));
    CHECK(!cards.IsPresent());
}

// 구의 표면은 법선이 보는 쪽 카드가 덮는다.
TEST(MeshCards_SphereIsCovered) {
    SystemAllocator allocator;
    Geometry geometry(allocator);
    constexpr double Radius = 200.0;
    REQUIRE(AddSphere(geometry, Radius) && AddSection(geometry, false));
    StaticMeshCards cards(allocator);
    REQUIRE(BuildMeshCards(InputOf(geometry), cards));
    REQUIRE(cards.cards.Size() == 6);
    CHECK(ValidateStaticMeshCards(cards) && InsideBounds(cards));
    uint32 missed = 0;
    for (uint32 x = 0; x < 24; ++x) {
        for (uint32 y = 0; y < 24; ++y) {
            // 정육면체 여섯 면의 격자를 구에 옮긴 방향이다.
            for (uint32 direction = 0; direction < StaticMeshCardDirections; ++direction) {
                const StaticMeshCardAxes axes = StaticMeshCardAxesOf(direction);
                const Vec3d toward = Vec3d(axes.z) + Vec3d(axes.x) * ((x + 0.5) / 12.0 - 1.0) +
                                     Vec3d(axes.y) * ((y + 0.5) / 12.0 - 1.0);
                const Vec3d point = toward * (Radius / toward.Length());
                missed += Contains(cards.cards[direction], point) ? 0 : 1;
            }
        }
    }

    CHECK(missed == 0);
}

// 방(바깥 상자 안에 안쪽을 보는 상자)은 바깥 여섯과 안쪽 여섯이다. 안쪽 카드의 가까운 면은 벽
// 두께를 지난 자리다. 안쪽 면만 있으면 near 0에서 앞이 비어 있으므로 바깥 카드처럼 만들어진다.
TEST(MeshCards_RoomHasInnerCards) {
    SystemAllocator allocator;
    Geometry geometry(allocator);
    REQUIRE(AddBox(geometry, Vec3(0.0f, 0.0f, 0.0f), Vec3(300.0f, 300.0f, 300.0f), false) &&
            AddBox(geometry, Vec3(0.0f, 0.0f, 0.0f), Vec3(250.0f, 250.0f, 250.0f), true) &&
            AddSection(geometry, false));
    StaticMeshCards cards(allocator);
    REQUIRE(BuildMeshCards(InputOf(geometry), cards));
    REQUIRE(cards.cards.Size() == 12);
    CHECK(ValidateStaticMeshCards(cards) && InsideBounds(cards));
    for (uint32 direction = 0; direction < StaticMeshCardDirections; ++direction) {
        REQUIRE(CountDirection(cards, direction) == 2);
        const Vec3d toward(StaticMeshCardAxesOf(direction).z);
        // 바깥 면을 보는 카드와, 반대쪽 안벽을 보는 카드다.
        const StaticMeshCard& outer = cards.cards[direction * 2];
        const StaticMeshCard& inner = cards.cards[direction * 2 + 1];
        CHECK(Contains(outer, toward * 300.0) && !Contains(outer, toward * -250.0));
        CHECK(Contains(inner, toward * -250.0) && !Contains(inner, toward * 300.0));
    }

    // 양면 표시가 넷에 하나를 넘으면 방향마다 하나만 만든다.
    geometry.sections[0].twoSided = true;
    REQUIRE(BuildMeshCards(InputOf(geometry), cards));
    CHECK(cards.mostlyTwoSided);
    for (uint32 direction = 0; direction < StaticMeshCardDirections; ++direction) {
        CHECK(CountDirection(cards, direction) <= 1);
    }
}

// 상한을 넘으면 적게 덮는 카드부터 뺀다. 남은 카드는 넉넉할 때와 같다.
TEST(MeshCards_LimitKeepsTheLargest) {
    SystemAllocator allocator;
    Geometry geometry(allocator);
    REQUIRE(AddBox(geometry, Vec3(0.0f, 0.0f, 0.0f), Vec3(300.0f, 200.0f, 50.0f), false) &&
            AddSection(geometry, false));
    StaticMeshCards all(allocator);
    REQUIRE(BuildMeshCards(InputOf(geometry), all));
    REQUIRE(all.cards.Size() == 6);
    MeshCardInput input = InputOf(geometry);
    input.maxCards = 2;
    StaticMeshCards limited(allocator);
    REQUIRE(BuildMeshCards(input, limited));
    REQUIRE(limited.cards.Size() == 2);
    // 가장 넓은 면은 위와 아래다.
    CHECK(limited.cards[0].direction == 4 && limited.cards[1].direction == 5);
    CHECK(limited.cards[0].halfExtent == all.cards[4].halfExtent &&
          limited.cards[1].center == all.cards[5].center);
}

// 아주 큰 메시는 가장 긴 변이 64칸이고, 작은 메시도 카드를 갖는다. 긴 변의 카드가 상자를 다 덮는다.
TEST(MeshCards_SizesFollowTheMesh) {
    SystemAllocator allocator;
    const float halves[] = {4.0f, 40.0f, 20000.0f};
    for (const float half : halves) {
        Geometry geometry(allocator);
        REQUIRE(AddBox(geometry, Vec3(0.0f, 0.0f, 0.0f), Vec3(half, half, half), false) &&
                AddSection(geometry, false));
        StaticMeshCards cards(allocator);
        REQUIRE(BuildMeshCards(InputOf(geometry), cards));
        CHECK(cards.cards.Size() == 6 && InsideBounds(cards));
        for (const StaticMeshCard& card : cards.cards) {
            CHECK(card.halfExtent.x >= half * 0.95f && card.halfExtent.y >= half * 0.95f);
        }
    }
}

// 상자(거리장 상자)가 메시보다 작으면 그 안만 덮고, 밖의 표면이 격자 칸을 깨지 않는다.
TEST(MeshCards_BoundsSmallerThanTheMesh) {
    SystemAllocator allocator;
    Geometry geometry(allocator);
    REQUIRE(AddBox(geometry, Vec3(0.0f, 0.0f, 0.0f), Vec3(500.0f, 500.0f, 500.0f), false) &&
            AddSection(geometry, false));
    MeshCardInput input = InputOf(geometry);
    input.bounds = Box<double>(Vec3d(-100.0, -100.0, -600.0), Vec3d(100.0, 100.0, 600.0));
    StaticMeshCards cards(allocator);
    REQUIRE(BuildMeshCards(input, cards));
    CHECK(InsideBounds(cards) && (cards.cards.IsEmpty() || ValidateStaticMeshCards(cards)));
    CHECK(CountDirection(cards, 4) == 1 && CountDirection(cards, 5) == 1);
}

TEST(MeshCards_ThreadsGiveTheSameCards) {
    SystemAllocator allocator;
    Geometry geometry(allocator);
    REQUIRE(AddSphere(geometry, 150.0) &&
            AddBox(geometry, Vec3(300.0f, 40.0f, 0.0f), Vec3(60.0f, 120.0f, 90.0f), false) &&
            AddSection(geometry, false));
    StaticMeshCards serial(allocator);
    REQUIRE(BuildMeshCards(InputOf(geometry), serial));
    CHECK(serial.IsPresent());
    for (const uint32 workers : {1u, 4u}) {
        WorkerScheduler scheduler(allocator);
        WorkerSchedulerConfig config;
        config.workerCount = workers;
        REQUIRE(scheduler.Start(config));
        MeshCardInput input = InputOf(geometry);
        input.scheduler = &scheduler;
        input.scratch = &allocator;
        StaticMeshCards parallel(allocator);
        CHECK(BuildMeshCards(input, parallel));
        CHECK(SameCards(serial, parallel));
        REQUIRE(scheduler.Shutdown());
    }
}

TEST(MeshCards_RejectsInvalidInput) {
    SystemAllocator allocator;
    Geometry geometry(allocator);
    REQUIRE(AddBox(geometry, Vec3(0.0f, 0.0f, 0.0f), Vec3(50.0f, 50.0f, 50.0f), false) &&
            AddSection(geometry, false));
    StaticMeshCards cards(allocator);
    REQUIRE(BuildMeshCards(InputOf(geometry), cards) && cards.IsPresent());
    const auto rejected = [&](const MeshCardInput& input) noexcept {
        auto built = BuildMeshCards(input, cards);
        return !built && built.Error() == ErrorCode::InvalidArgument && !cards.IsPresent();
    };
    MeshCardInput tooMany = InputOf(geometry);
    tooMany.maxCards = StaticMeshMaxCards + 1;
    CHECK(rejected(tooMany));
    MeshCardInput noBounds = InputOf(geometry);
    noBounds.bounds = Box<double>::Empty();
    CHECK(rejected(noBounds));
    MeshDistanceFieldSection outside;
    outside.triangleCount = 13;
    MeshCardInput range = InputOf(geometry);
    range.sections = Span<const MeshDistanceFieldSection>(&outside, 1);
    CHECK(rejected(range));
    MeshCardInput index = InputOf(geometry);
    index.positions = Span<const Vec3>(geometry.positions.Data(), 5);
    CHECK(rejected(index));
}

} // namespace mesh_card_build_tests_file
