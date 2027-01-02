#include "../Private/PolyteVoxelSurroundings.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>

// 칸 둘레만 모은 것이 원본 전체와 같은 답을 내는지 본다(Docs/Design/Polyte 10.3.3절). 답이
// 조금이라도 다르면 쿠킹한 메시가 달라지므로 거리도 bit까지 견준다.
using namespace rocks;
using namespace rocks::polyte_build;

namespace polyte_voxel_surroundings_tests_file {
namespace {

Vec3 PointIn(RandomStream& random, float reach) noexcept {
    const float x = random.NextFloatInRange(-reach, reach);
    const float y = random.NextFloatInRange(-reach, reach);
    return Vec3(x, y, random.NextFloatInRange(-reach, reach));
}

enum class Shape : uint8 {
    // 흩어진 삼각형이다.
    Scattered,
    // 칸 경계에 놓인 축에 나란한 얇은 판이다. 꼭짓점이 모두 정수 자리다.
    AxisPlates,
    // 같은 삼각형이 두 번씩 겹친다.
    Doubled
};

void AddTriangle(const Vec3 (&corners)[3], Array<Vec3>& positions, Array<float>& attributes,
                 Array<uint32>& indices, Array<uint16>& sections) {
    for (const Vec3& corner : corners) {
        CHECK(indices.TryPushBack(static_cast<uint32>(positions.Size())));
        CHECK(positions.TryPushBack(corner));
        CHECK(attributes.TryPushBack(0.0f));
        CHECK(attributes.TryPushBack(0.0f));
        CHECK(attributes.TryPushBack(1.0f));
    }

    CHECK(sections.TryPushBack(static_cast<uint16>(0)));
}

void Fill(RandomStream& random, Shape shape, uint32 triangles, float reach, float size,
          VoxelSurface& surface, Allocator& allocator) {
    Array<Vec3> positions(allocator);
    Array<float> attributes(allocator);
    Array<uint32> indices(allocator);
    Array<uint16> sections(allocator);
    for (uint32 triangle = 0; triangle < triangles; ++triangle) {
        Vec3 center = PointIn(random, reach);
        Vec3 corners[3];
        if (shape == Shape::AxisPlates) {
            const uint32 axis = triangle % 3;
            center = Vec3(math::Floor(center.x), math::Floor(center.y), math::Floor(center.z));
            const float side = 1.0f + static_cast<float>(triangle % 4);
            corners[0] = center;
            corners[1] = center + (axis == 0 ? Vec3(0.0f, side, 0.0f) : Vec3(side, 0.0f, 0.0f));
            corners[2] = center + (axis == 2 ? Vec3(0.0f, side, 0.0f) : Vec3(0.0f, 0.0f, side));
        } else {
            for (Vec3& corner : corners) {
                corner = center + PointIn(random, size);
            }
        }

        AddTriangle(corners, positions, attributes, indices, sections);
        if (shape == Shape::Doubled) {
            AddTriangle(corners, positions, attributes, indices, sections);
        }
    }

    WorkSource source;
    source.positions = positions.View();
    source.attributes = attributes.View();
    source.indices = indices.View();
    source.triangleSections = sections.View();
    REQUIRE(BuildWorkMesh(source, surface.Mesh()));
    REQUIRE(surface.Build());
}

struct Counts {
    uint32 rays = 0;
    uint32 hits = 0;
    uint32 placedHits = 0;
    uint32 emptyCells = 0;
};

// 상자 안의 선분이다. 축에 나란한 것과 상자의 면에 붙은 것도 섞는다.
void RayIn(RandomStream& random, uint32 trial, const Vec3d& center, double half, Vec3d& origin,
           Vec3d& direction) noexcept {
    Vec3d from = Vec3d(PointIn(random, 1.0f)) * half;
    Vec3d to = Vec3d(PointIn(random, 1.0f)) * half;
    if (trial % 4 == 1) {
        to = Vec3d(from.x, from.y, -from.z);
    } else if (trial % 4 == 2) {
        from.x = half;
        to.x = half;
    } else if (trial % 4 == 3) {
        from = Vec3d(-half, from.y, 0.0);
        to = Vec3d(half, from.y, 0.0);
    }

    origin = center + from;
    direction = to - from;
}

void Compare(const VoxelSource& source, RandomStream& random, float reach, double half,
             Counts& counts) {
    for (uint32 cell = 0; cell < 250; ++cell) {
        Vec3d center(PointIn(random, reach));
        if (cell % 3 == 0) {
            // 상자의 면이 정수 자리에 놓인다.
            center = Vec3d(math::Floor(center.x), math::Floor(center.y), math::Floor(center.z)) +
                     Vec3d(half, half, half);
        }

        const VoxelSurroundings surroundings(source, center, half);
        counts.emptyCells += surroundings.IsEmpty() ? 1 : 0;
        for (uint32 trial = 0; trial < 40; ++trial) {
            Vec3d origin;
            Vec3d direction;
            RayIn(random, trial, center, half, origin, direction);
            const VoxelSourceHit wanted = source.Trace(origin, direction);
            const VoxelSourceHit found = surroundings.Trace(origin, direction);
            ++counts.rays;
            counts.hits += wanted.found ? 1 : 0;
            counts.placedHits += wanted.placed != 0 ? 1 : 0;
            CHECK(!surroundings.IsEmpty() || !wanted.found);
            CHECK(found.found == wanted.found && found.distance == wanted.distance &&
                  found.triangle == wanted.triangle && found.placed == wanted.placed);
        }
    }
}

// 기울임, 거울, 축마다 다른 배율을 섞는다. 넷에 하나는 옮기기만 한다.
PolyteAttachmentTransform TransformOf(RandomStream& random, uint32 number, float reach) noexcept {
    PolyteAttachmentTransform transform;
    if (number % 4 != 0) {
        do {
            transform.axisX = PointIn(random, 1.5f);
            transform.axisY = PointIn(random, 1.5f);
            transform.axisZ = PointIn(random, 1.5f);
        } while (math::Abs(PolyteAttachmentDeterminant(transform)) < 0.2);
    }

    transform.origin = PointIn(random, reach);
    return transform;
}

} // namespace

TEST(PolyteVoxelSurroundings_MatchTheWholeSource) {
    SystemAllocator allocator;
    constexpr Shape Shapes[] = {Shape::Scattered, Shape::AxisPlates, Shape::Doubled};
    // 아주 작은 칸부터, 모을 수 없을 만큼 많이 드는 큰 칸까지다.
    constexpr double Halves[] = {0.05, 0.5, 2.0, 9.0, 40.0};
    Counts counts;
    for (const Shape shape : Shapes) {
        RandomStream random(11 + static_cast<uint64>(shape));
        VoxelSurface base(allocator);
        VoxelSurface parts[2] = {VoxelSurface(allocator), VoxelSurface(allocator)};
        Fill(random, shape, 300, 30.0f, 3.0f, base, allocator);
        Fill(random, shape, 40, 6.0f, 2.0f, parts[0], allocator);
        Fill(random, shape, 9, 3.0f, 2.0f, parts[1], allocator);
        const VoxelSurface* const surfaces[] = {&parts[0], &parts[1]};
        Array<PolyteAttachment> attachments(allocator);
        for (uint32 index = 0; index < 120; ++index) {
            PolyteAttachment attachment;
            attachment.part = index % 2;
            attachment.transform = TransformOf(random, index, 30.0f);
            CHECK(attachments.TryPushBack(attachment));
            // 같은 자리에 한 번 더 놓은 것도 둔다.
            CHECK(index % 10 != 0 || attachments.TryPushBack(attachment));
        }

        VoxelSource source(allocator);
        REQUIRE(
            source.Build(base, Span<const VoxelSurface* const>(surfaces, 2), attachments.View()));
        for (const double half : Halves) {
            Compare(source, random, 32.0f, half, counts);
        }
    }

    CHECK(counts.hits > counts.rays / 20 && counts.hits < counts.rays);
    CHECK(counts.placedHits > 500 && counts.placedHits < counts.hits);
    CHECK(counts.emptyCells > 50);
}

TEST(PolyteVoxelSurroundings_MatchFarFromTheOrigin) {
    SystemAllocator allocator;
    RandomStream random(29);
    VoxelSurface base(allocator);
    REQUIRE(base.Build());
    VoxelSurface part(allocator);
    Fill(random, Shape::Scattered, 24, 6.0f, 3.0f, part, allocator);
    const VoxelSurface* const surfaces[] = {&part};
    PolyteAttachment attachments[40];
    const Vec3 place(40000.0f, -25000.0f, 9000.0f);
    for (uint32 index = 0; index < 40; ++index) {
        attachments[index].transform = TransformOf(random, index, 12.0f);
        attachments[index].transform.origin += place;
    }

    VoxelSource source(allocator);
    REQUIRE(source.Build(base, Span<const VoxelSurface* const>(surfaces, 1),
                         Span<const PolyteAttachment>(attachments, 40)));
    uint32 hits = 0;
    for (uint32 cell = 0; cell < 600; ++cell) {
        const Vec3d center = Vec3d(place) + Vec3d(PointIn(random, 14.0f));
        const VoxelSurroundings surroundings(source, center, 0.7);
        for (uint32 trial = 0; trial < 40; ++trial) {
            Vec3d origin;
            Vec3d direction;
            RayIn(random, trial, center, 0.7, origin, direction);
            const VoxelSourceHit wanted = source.Trace(origin, direction);
            const VoxelSourceHit found = surroundings.Trace(origin, direction);
            hits += wanted.found ? 1 : 0;
            CHECK(found.found == wanted.found && found.distance == wanted.distance &&
                  found.triangle == wanted.triangle && found.placed == wanted.placed);
        }
    }

    CHECK(hits > 500);
}

} // namespace polyte_voxel_surroundings_tests_file
