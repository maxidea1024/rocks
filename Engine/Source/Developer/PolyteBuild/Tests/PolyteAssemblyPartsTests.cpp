#include "../Private/PolyteBoxPartition.h"
#include "../Private/PolyteBoxTree.h"
#include "../Private/PolytePlacement.h"
#include "../Private/PolyteVoxelFill.h"
#include "../Private/PolyteVoxelSource.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>

// 조립 메시를 만드는 부품의 시험이다(Docs/Design/Polyte 11.9절).
using namespace rocks;
using namespace rocks::polyte_build;

namespace polyte_assembly_parts_tests_file {
namespace {

Vec3 RandomPoint(RandomStream& random, float reach) noexcept {
    const float x = random.NextFloatInRange(-reach, reach);
    const float y = random.NextFloatInRange(-reach, reach);
    return Vec3(x, y, random.NextFloatInRange(-reach, reach));
}

Vec3d RandomDirection(RandomStream& random) noexcept {
    while (true) {
        const Vec3d value(RandomPoint(random, 1.0f));
        const double length = value.Length();
        if (length > 0.1 && length <= 1.0) {
            return value / length;
        }
    }
}

// 기울임과 거울이 섞인 변환이다.
PolyteAttachmentTransform RandomTransform(RandomStream& random) noexcept {
    PolyteAttachmentTransform transform;
    do {
        transform.axisX = RandomPoint(random, 2.0f);
        transform.axisY = RandomPoint(random, 2.0f);
        transform.axisZ = RandomPoint(random, 2.0f);
    } while (math::Abs(PolyteAttachmentDeterminant(transform)) < 0.2);
    transform.origin = RandomPoint(random, 100.0f);
    return transform;
}

// 떨어진 삼각형 여럿이다.
void FillSurface(RandomStream& random, uint32 triangles, float reach, float size,
                 VoxelSurface& surface, Allocator& allocator) {
    Array<Vec3> positions(allocator);
    Array<float> attributes(allocator);
    Array<uint32> indices(allocator);
    Array<uint16> sections(allocator);
    for (uint32 triangle = 0; triangle < triangles; ++triangle) {
        const Vec3 center = RandomPoint(random, reach);
        const Vec3d normal = RandomDirection(random);
        for (uint32 corner = 0; corner < 3; ++corner) {
            CHECK(positions.TryPushBack(center + RandomPoint(random, size)));
            CHECK(indices.TryPushBack(triangle * 3 + corner));
            CHECK(attributes.TryPushBack(static_cast<float>(normal.x)));
            CHECK(attributes.TryPushBack(static_cast<float>(normal.y)));
            CHECK(attributes.TryPushBack(static_cast<float>(normal.z)));
        }

        CHECK(sections.TryPushBack(static_cast<uint16>(triangle % 3)));
    }

    WorkSource source;
    source.positions = positions.View();
    source.attributes = attributes.View();
    source.indices = indices.View();
    source.triangleSections = sections.View();
    REQUIRE(BuildWorkMesh(source, surface.Mesh()));
    REQUIRE(surface.Build());
}

} // namespace

TEST(PolytePlacement_StretchBoundsEveryLength) {
    RandomStream random(1);
    for (uint32 trial = 0; trial < 300; ++trial) {
        const PolyteAttachmentTransform transform = RandomTransform(random);
        const Placement placement(transform);
        double longest = 0.0;
        for (uint32 sample = 0; sample < 200; ++sample) {
            longest = math::Max(longest, placement.Direction(RandomDirection(random)).Length());
        }

        const auto stretch = static_cast<double>(placement.Stretch());
        CHECK(longest <= stretch);
        // 상한이 지나치게 크지도 않다: 줄 합의 상한은 참값의 √3배를 넘지 않는다.
        CHECK(stretch <= longest * 1.9);
        CHECK(placement.IsMirrored() == (PolyteAttachmentDeterminant(transform) < 0.0));
    }

    // 축이 직각이면 가장 긴 축이다.
    PolyteAttachmentTransform scaled;
    scaled.axisX = Vec3(0.0f, 2.0f, 0.0f);
    scaled.axisY = Vec3(-0.5f, 0.0f, 0.0f);
    scaled.axisZ = Vec3(0.0f, 0.0f, 3.0f);
    CHECK(PolyteAttachmentStretch(scaled) == 3.0f);
    CHECK(PolyteAttachmentStretch({}) == 1.0f);
    CHECK(math::Abs(Placement(scaled).AreaScale() - (1.0 + 1.5 + 6.0) / 3.0) < 1.0e-9);
}

TEST(PolytePlacement_MovesShapesWithoutLosingAny) {
    RandomStream random(2);
    for (uint32 trial = 0; trial < 300; ++trial) {
        const Placement placement(RandomTransform(random));
        PolyteSphere sphere;
        sphere.center = RandomPoint(random, 50.0f);
        sphere.radius = random.NextFloatInRange(0.1f, 20.0f);
        const PolyteSphere moved = placement.Sphere(sphere);
        Vec3 boxMin;
        Vec3 boxMax;
        const Vec3 half(sphere.radius, sphere.radius * 0.5f, sphere.radius * 0.25f);
        placement.Box(sphere.center - half, sphere.center + half, boxMin, boxMax);
        for (uint32 sample = 0; sample < 50; ++sample) {
            const Vec3d point =
                Vec3d(sphere.center) + RandomDirection(random) * static_cast<double>(sphere.radius);
            const Vec3d placed = placement.Point(point);
            CHECK((placed - Vec3d(moved.center)).Length() <= static_cast<double>(moved.radius));
            CHECK((placement.InversePoint(placed) - point).Length() < 1.0e-9);
            const Vec3d inside =
                Vec3d(sphere.center) + Vec3d(half) * Vec3d(RandomPoint(random, 1.0f));
            const Vec3d corner = placement.Point(inside);
            const double slack = 1.0e-4;
            CHECK(corner.x >= static_cast<double>(boxMin.x) - slack &&
                  corner.x <= static_cast<double>(boxMax.x) + slack &&
                  corner.y >= static_cast<double>(boxMin.y) - slack &&
                  corner.y <= static_cast<double>(boxMax.y) + slack &&
                  corner.z >= static_cast<double>(boxMin.z) - slack &&
                  corner.z <= static_cast<double>(boxMax.z) + slack);
        }

        // 법선은 옮긴 면에 수직이고 같은 쪽을 본다.
        const Vec3d normal = RandomDirection(random);
        const Vec3d side = Cross(normal, RandomDirection(random));
        const Vec3d turned = placement.Normal(normal);
        CHECK(math::Abs(Dot(turned, placement.Direction(side))) < 1.0e-9);
        CHECK(Dot(turned, placement.Direction(normal)) > 0.0);
    }
}

TEST(PolytePlacement_ChecksTheTransform) {
    PolyteAttachmentTransform transform;
    CHECK(IsPolyteAttachmentValid(transform));
    transform.axisY = Vec3(0.0f, -1.0f, 0.0f);
    CHECK(IsPolyteAttachmentValid(transform));
    transform.axisY = Vec3(0.0f, 0.0f, 0.0f);
    CHECK(!IsPolyteAttachmentValid(transform));
    transform.axisY = Vec3(2.0f, 0.0f, 0.0f);
    CHECK(!IsPolyteAttachmentValid(transform));
    transform = {};
    transform.origin.x = platform::PlatformMath::Infinity<float>();
    CHECK(!IsPolyteAttachmentValid(transform));
}

TEST(PolyteBoxTree_FindsEveryCrossedBox) {
    SystemAllocator allocator;
    RandomStream random(3);
    constexpr uint32 Counts[] = {0, 1, 2, 3, 65, 700};
    for (const uint32 count : Counts) {
        Array<BoxTree::Box> boxes(allocator);
        for (uint32 index = 0; index < count; ++index) {
            BoxTree::Box box;
            // 납작한 상자와 같은 자리에 겹친 상자도 섞는다.
            box.min = index % 7 == 3 ? boxes[index - 1].min : RandomPoint(random, 50.0f);
            const Vec3 size = RandomPoint(random, 6.0f);
            box.max = box.min + Vec3(math::Abs(size.x), math::Abs(size.y),
                                     index % 5 == 0 ? 0.0f : math::Abs(size.z));
            CHECK(boxes.TryPushBack(box));
        }

        BoxTree tree(allocator);
        REQUIRE(tree.Build(boxes.View()));
        for (uint32 trial = 0; trial < 60; ++trial) {
            const Vec3d origin(RandomPoint(random, 70.0f));
            // 축과 나란한 광선도 본다.
            const Vec3d direction = trial % 4 == 0 ? Vec3d(0.0, trial % 8 == 0 ? 90.0 : -90.0, 0.0)
                                                   : RandomDirection(random) * 120.0;
            Array<uint8> seen(allocator);
            CHECK(seen.TryResize(count));
            tree.ForEachHit(origin, direction, 1.0, [&](uint32 item, double limit) noexcept {
                ++seen[item];
                return limit;
            });
            for (uint32 index = 0; index < count; ++index) {
                CHECK(seen[index] <= 1);
                // 광선 위의 점이 상자 안이면 꼭 찾아야 한다.
                bool inside = false;
                for (uint32 step = 0; step <= 400 && !inside; ++step) {
                    const Vec3d at = origin + direction * (step / 400.0);
                    const Vec3d low(boxes[index].min);
                    const Vec3d high(boxes[index].max);
                    inside = at.x >= low.x && at.x <= high.x && at.y >= low.y && at.y <= high.y &&
                             at.z >= low.z && at.z <= high.z;
                }

                CHECK(!inside || seen[index] == 1);
            }
        }
    }
}

// 붙인 표면에 쏜 광선은 펼친 메시에 쏜 것과 같은 자리를 맞는다.
TEST(PolyteVoxelSource_AttachmentsMatchTheFlattenedMesh) {
    SystemAllocator allocator;
    RandomStream random(4);
    VoxelSurface base(allocator);
    VoxelSurface parts[2] = {VoxelSurface(allocator), VoxelSurface(allocator)};
    FillSurface(random, 60, 40.0f, 8.0f, base, allocator);
    FillSurface(random, 50, 10.0f, 5.0f, parts[0], allocator);
    FillSurface(random, 30, 6.0f, 4.0f, parts[1], allocator);
    const VoxelSurface* const surfaces[] = {&parts[0], &parts[1]};
    PolyteAttachment attachments[12];
    for (uint32 index = 0; index < 12; ++index) {
        attachments[index].part = index % 2;
        attachments[index].transform = RandomTransform(random);
        attachments[index].transform.origin = RandomPoint(random, 40.0f);
    }

    VoxelSource source(allocator);
    REQUIRE(source.Build(base, Span<const VoxelSurface* const>(surfaces, 2),
                         Span<const PolyteAttachment>(attachments, 12)));
    uint32 hits = 0;
    uint32 placedHits = 0;
    for (uint32 trial = 0; trial < 3000; ++trial) {
        const Vec3d origin(RandomPoint(random, 60.0f));
        const Vec3d direction = RandomDirection(random) * 100.0;
        const TriangleBvhHit baseHit = base.Trace(origin, direction);
        double nearest = baseHit.triangle != TriangleBvhNoTriangle ? baseHit.distance : 2.0;
        uint32 placed = 0;
        for (uint32 index = 0; index < 12; ++index) {
            const Placement placement(attachments[index].transform);
            const TriangleBvhHit hit = surfaces[attachments[index].part]->Trace(
                placement.InversePoint(origin), placement.InverseDirection(direction));
            if (hit.triangle != TriangleBvhNoTriangle && hit.distance < nearest) {
                nearest = hit.distance;
                placed = index + 1;
            }
        }

        const VoxelSourceHit found = source.Trace(origin, direction);
        CHECK(found.found == (nearest <= 1.0));
        if (!found.found) {
            continue;
        }

        ++hits;
        placedHits += found.placed != 0 ? 1 : 0;
        CHECK(found.distance == nearest && found.placed == placed);
        const Vec3d place = origin + direction * found.distance;
        const SurfacePoint point = source.PointAt(found, place);
        CHECK(point.placed == placed && point.triangle == found.triangle);
        CHECK((source.AttachmentAt(point) != nullptr) == (placed != 0));
        CHECK(source.SectionAt(point) ==
              source.MeshAt(point).Section(source.MeshAt(point).indices[point.triangle * 3]));
        // 무게로 되짚은 자리가 맞은 자리다.
        const WorkMesh& mesh = source.MeshAt(point);
        const uint32* corners = &mesh.indices[usize{point.triangle} * 3];
        Vec3d back = Vec3d(mesh.positions[corners[0]]) * (1.0 - point.second - point.third) +
                     Vec3d(mesh.positions[corners[1]]) * point.second +
                     Vec3d(mesh.positions[corners[2]]) * point.third;
        if (placed != 0) {
            back = Placement(attachments[placed - 1].transform).Point(back);
        }

        CHECK((back - place).Length() < 1.0e-3);
        const Vec3d normal = source.NormalAt(point);
        CHECK(math::Abs(normal.Length() - 1.0) < 1.0e-9);
        const float* values = &mesh.attributes[corners[0] * usize{3}];
        const Vec3d own(values[0], values[1], values[2]);
        const Vec3d wanted =
            placed != 0 ? Placement(attachments[placed - 1].transform).Normal(own) : own;
        CHECK((normal - wanted / wanted.Length()).Length() < 1.0e-5);
    }

    CHECK(hits > 500 && placedHits > 200 && placedHits < hits);
}

// 같은 자리에 겹친 것은 바탕 메시, 그다음은 번호가 작은 붙임이다.
TEST(PolyteVoxelSource_TiesTakeTheLowestNumber) {
    SystemAllocator allocator;
    RandomStream random(6);
    VoxelSurface base(allocator);
    REQUIRE(base.Build());
    VoxelSurface part(allocator);
    FillSurface(random, 20, 10.0f, 8.0f, part, allocator);
    const VoxelSurface* const surfaces[] = {&part};
    PolyteAttachment attachments[9];
    VoxelSource source(allocator);
    REQUIRE(source.Build(base, Span<const VoxelSurface* const>(surfaces, 1),
                         Span<const PolyteAttachment>(attachments, 9)));
    VoxelSource covered(allocator);
    REQUIRE(covered.Build(part, Span<const VoxelSurface* const>(surfaces, 1),
                          Span<const PolyteAttachment>(attachments, 9)));
    uint32 hits = 0;
    for (uint32 trial = 0; trial < 400; ++trial) {
        const Vec3d origin(RandomPoint(random, 20.0f));
        const Vec3d direction = RandomDirection(random) * 60.0;
        const VoxelSourceHit hit = source.Trace(origin, direction);
        hits += hit.found ? 1 : 0;
        CHECK(!hit.found || hit.placed == 1);
        CHECK(covered.Trace(origin, direction).placed == 0);
    }

    CHECK(hits > 50);
}

// 돌아간 칸은 그 안의 어느 점이 든 칸도 빠뜨리지 않는다.
TEST(PolyteVoxelFill_CarriesPlacedCells) {
    SystemAllocator allocator;
    RandomStream random(5);
    for (uint32 trial = 0; trial < 200; ++trial) {
        const Placement placement(RandomTransform(random));
        const double childSize = 0.5 + static_cast<double>(random.NextFloatInRange(0.0f, 2.0f));
        const double size = childSize * static_cast<double>(placement.Stretch());
        const VoxelCell cell{static_cast<int32>(trial % 9) - 4, static_cast<int32>(trial % 5) - 2,
                             static_cast<int32>(trial % 7) - 3};
        VoxelFill fill(allocator, size, 1000);
        REQUIRE(fill.AddPlacedCell(cell, childSize, placement));
        VoxelCells cells(allocator);
        REQUIRE(fill.TakeSorted(cells));
        CHECK(!cells.cells.IsEmpty() && cells.cells.Size() <= 27);
        for (uint32 sample = 0; sample < 200; ++sample) {
            const Vec3d inside(cell.x + 0.001 + 0.998 * random.NextFloat01(),
                               cell.y + 0.001 + 0.998 * random.NextFloat01(),
                               cell.z + 0.001 + 0.998 * random.NextFloat01());
            const Vec3d point = placement.Point(inside * childSize) / size;
            bool found = false;
            for (const VoxelCell& item : cells.cells) {
                found = found || (point.x >= item.x - 1.0e-6 && point.x <= item.x + 1.0 + 1.0e-6 &&
                                  point.y >= item.y - 1.0e-6 && point.y <= item.y + 1.0 + 1.0e-6 &&
                                  point.z >= item.z - 1.0e-6 && point.z <= item.z + 1.0 + 1.0e-6);
            }

            CHECK(found);
        }
    }
}

// 뿌리가 여럿인 붙임이 섞여 있어도 무게의 두 한도를 모두 지킨다.
TEST(PolyteBoxPartition_KeepsTheLeastWeight) {
    SystemAllocator allocator;
    RandomStream random(8);
    for (uint32 trial = 0; trial < 40; ++trial) {
        Array<PartitionBox> boxes(allocator);
        const uint32 heaviest = 1 + trial % 16;
        uint64 total = 0;
        for (uint32 index = 0; index < 150 + trial; ++index) {
            PartitionBox box;
            box.min = RandomPoint(random, 100.0f);
            box.max = box.min + Vec3(1.0f, 2.0f, 3.0f);
            box.weight = 1 + index * 7 % heaviest;
            total += box.weight;
            CHECK(boxes.TryPushBack(box));
        }

        BoxPartitionLimits limits;
        limits.maxItems = 32;
        limits.maxWeight = 32;
        limits.minWeight = 8;
        BoxPartition parts(allocator);
        auto split = PartitionBoxes(boxes.View(), limits, parts);
        REQUIRE(split && split.Value());
        for (uint32 part = 0; part < parts.PartCount(); ++part) {
            uint32 weight = 0;
            for (const uint32 item : parts.Part(part)) {
                weight += boxes[item].weight;
            }

            CHECK(weight >= 8 && weight <= 32);
            total -= weight;
        }

        CHECK(total == 0);
    }
}

} // namespace polyte_assembly_parts_tests_file
