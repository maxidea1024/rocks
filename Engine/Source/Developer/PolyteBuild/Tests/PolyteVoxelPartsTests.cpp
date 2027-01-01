#include "../Private/PolyteBoxPartition.h"
#include "../Private/PolyteSggx.h"
#include "../Private/PolyteVoxelBricks.h"
#include "../Private/PolyteVoxelFill.h"
#include "../Private/PolyteVoxelMeasure.h"
#include "../Private/PolyteVoxelThin.h"

#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>

// voxel을 만드는 부품의 시험이다(Docs/Design/Polyte 10.9절).
using namespace rocks;
using namespace rocks::polyte_build;

namespace polyte_voxel_parts_tests_file {
namespace {

bool Has(const VoxelCells& cells, const VoxelCell& cell) noexcept {
    for (const VoxelCell& item : cells.cells) {
        if (item == cell) {
            return true;
        }
    }

    return false;
}

VoxelCell CellAt(const Vec3d& position, double size) noexcept {
    return VoxelCell{static_cast<int32>(math::Floor(position.x / size)),
                     static_cast<int32>(math::Floor(position.y / size)),
                     static_cast<int32>(math::Floor(position.z / size))};
}

double Part(const Vec3d& vector, uint32 axis) noexcept {
    return axis == 0 ? vector.x : axis == 1 ? vector.y : vector.z;
}

// 삼각형을 칸의 여섯 면으로 잘라 남는 것이 있는지 본다. 칸을 조금 부풀려 본다.
bool Touches(const Vec3d* corners, const VoxelCell& cell, double size) noexcept {
    constexpr uint32 MaxCorners = 16;
    const double slack = size * 1.0e-5;
    Vec3d polygon[MaxCorners] = {corners[0], corners[1], corners[2]};
    uint32 count = 3;
    const double low[3] = {cell.x * size, cell.y * size, cell.z * size};
    for (uint32 side = 0; side < 6 && count != 0; ++side) {
        const uint32 axis = side / 2;
        const double sign = side % 2 == 0 ? 1.0 : -1.0;
        const double edge = sign * (side % 2 == 0 ? low[axis] : low[axis] + size) - slack;
        Vec3d next[MaxCorners];
        uint32 kept = 0;
        for (uint32 at = 0; at < count; ++at) {
            const Vec3d& a = polygon[at];
            const Vec3d& b = polygon[(at + 1) % count];
            const double da = Part(a, axis) * sign - edge;
            const double db = Part(b, axis) * sign - edge;
            if (da >= 0.0) {
                next[kept++] = a;
            }

            if ((da >= 0.0) != (db >= 0.0)) {
                next[kept++] = a + (b - a) * (da / (da - db));
            }
        }

        count = kept;
        for (uint32 at = 0; at < count; ++at) {
            polygon[at] = next[at];
        }
    }

    return count != 0;
}

// 정점마다 법선을 준 삼각형 목록이다.
struct Scene {
    explicit Scene(Allocator& allocator) noexcept
        : positions(allocator), attributes(allocator), indices(allocator), sections(allocator),
          surface(allocator), source(allocator) {
    }

    void AddQuad(const Vec3& center, const Vec3& right, const Vec3& up, uint32 section = 0) {
        const auto first = static_cast<uint32>(positions.Size());
        const Vec3 normal = Cross(right, up) / Cross(right, up).Length();
        const Vec3 corners[4] = {center - right - up, center + right - up, center - right + up,
                                 center + right + up};
        for (const Vec3& corner : corners) {
            CHECK(positions.TryPushBack(corner));
            CHECK(attributes.TryPushBack(normal.x));
            CHECK(attributes.TryPushBack(normal.y));
            CHECK(attributes.TryPushBack(normal.z));
        }

        constexpr uint32 Corners[6] = {0, 2, 1, 2, 3, 1};
        for (const uint32 corner : Corners) {
            CHECK(indices.TryPushBack(first + corner));
        }

        CHECK(sections.TryPushBack(static_cast<uint16>(section)));
        CHECK(sections.TryPushBack(static_cast<uint16>(section)));
    }

    void Build() {
        WorkSource input;
        input.positions = positions.View();
        input.attributes = attributes.View();
        input.indices = indices.View();
        input.triangleSections = sections.View();
        REQUIRE(BuildWorkMesh(input, surface.Mesh()));
        REQUIRE(surface.Build());
        REQUIRE(source.Build(surface, {}, {}));
    }

    Array<Vec3> positions;
    Array<float> attributes;
    Array<uint32> indices;
    Array<uint16> sections;
    VoxelSurface surface;
    VoxelSource source;
};

SggxMatrix MatrixOf(Span<const Vec3d> normals) noexcept {
    SggxMatrix matrix;
    for (const Vec3d& normal : normals) {
        matrix.AddNormal(normal);
    }

    return matrix;
}

double Parallel(const Vec3d& a, const Vec3d& b) noexcept {
    return math::Abs(Dot(a, b));
}

Voxel MakeVoxel(int32 x, int32 y, int32 z, double coverage, uint32 section = 0) noexcept {
    Voxel voxel;
    voxel.cell = VoxelCell{x, y, z};
    voxel.measure.coverage = coverage;
    voxel.measure.shape.AddNormal(Vec3d::UnitZ());
    voxel.section = section;
    return voxel;
}

} // namespace

TEST(PolyteVoxelFill_FindsEveryCellOfATriangle) {
    SystemAllocator allocator;
    RandomStream random(11);
    constexpr uint32 Triangles = 200;
    constexpr uint32 Samples = 400;
    for (uint32 triangle = 0; triangle < Triangles; ++triangle) {
        // 큰 것, 바늘처럼 가는 것, 칸 하나보다 작은 것을 고루 본다.
        const float reach = triangle % 3 == 0 ? 0.4f : triangle % 3 == 1 ? 4.0f : 9.0f;
        const double size = triangle % 2 == 0 ? 1.0 : 1.375;
        const Vec3 center(random.NextFloatInRange(-20.0f, 20.0f),
                          random.NextFloatInRange(-20.0f, 20.0f),
                          random.NextFloatInRange(-20.0f, 20.0f));
        Vec3 corners[3];
        Vec3d exact[3];
        for (uint32 corner = 0; corner < 3; ++corner) {
            corners[corner] = center + Vec3(random.NextFloatInRange(-reach, reach),
                                            random.NextFloatInRange(-reach, reach),
                                            random.NextFloatInRange(-reach, reach));
            if (triangle % 5 == 0 && corner == 2) {
                corners[2] = corners[1] + Vec3(0.01f, 0.02f, 0.01f);
            }

            exact[corner] = Vec3d(corners[corner]);
        }

        VoxelFill fill(allocator, size, 100000);
        REQUIRE(fill.AddTriangle(corners[0], corners[1], corners[2]));
        CHECK(!fill.IsFull());
        VoxelCells cells(allocator);
        REQUIRE(fill.TakeSorted(cells));
        CHECK(cells.size == size && !cells.cells.IsEmpty());
        for (usize index = 0; index < cells.cells.Size(); ++index) {
            CHECK(index == 0 || cells.cells[index - 1] < cells.cells[index]);
            CHECK(Touches(exact, cells.cells[index], size));
        }

        for (uint32 sample = 0; sample < Samples; ++sample) {
            double u = random.NextDouble01();
            double v = random.NextDouble01();
            u = u + v > 1.0 ? 1.0 - u : u;
            v = u + v > 1.0 ? 1.0 - v : v;
            const Vec3d place = exact[0] + (exact[1] - exact[0]) * u + (exact[2] - exact[0]) * v;
            CHECK(Has(cells, CellAt(place, size)));
        }
    }
}

TEST(PolyteVoxelFill_PlaneOnTheGridFillsOneLayer) {
    SystemAllocator allocator;
    // 칸의 면에 놓인 바닥은 위쪽 칸 한 층이다. 음수 자리도 같다.
    constexpr float Heights[] = {0.0f, 3.0f, -2.0f};
    for (const float height : Heights) {
        VoxelFill fill(allocator, 1.0, 1000);
        REQUIRE(fill.AddTriangle(Vec3(0.5f, 0.5f, height), Vec3(5.5f, 0.5f, height),
                                 Vec3(0.5f, 5.5f, height)));
        VoxelCells cells(allocator);
        REQUIRE(fill.TakeSorted(cells));
        CHECK(cells.cells.Size() >= 15);
        for (const VoxelCell& cell : cells.cells) {
            CHECK(cell.z == static_cast<int32>(height));
        }
    }

    // 위쪽 면에 닿기만 한 칸은 아니고 아래쪽 면에 닿은 칸은 맞다.
    VoxelFill touching(allocator, 1.0, 1000);
    REQUIRE(touching.AddTriangle(Vec3(1.0f, 0.2f, 0.2f), Vec3(1.0f, 0.8f, 0.2f),
                                 Vec3(1.0f, 0.2f, 0.8f)));
    VoxelCells cells(allocator);
    REQUIRE(touching.TakeSorted(cells));
    REQUIRE(cells.cells.Size() == 1);
    CHECK((cells.cells[0] == VoxelCell{1, 0, 0}));

    VoxelFill degenerate(allocator, 1.0, 1000);
    REQUIRE(degenerate.AddTriangle(Vec3(0.5f, 0.5f, 0.5f), Vec3(2.5f, 0.5f, 0.5f),
                                   Vec3(4.5f, 0.5f, 0.5f)));
    REQUIRE(degenerate.TakeSorted(cells));
    CHECK(cells.cells.IsEmpty());
}

TEST(PolyteVoxelFill_CarriesSmallerCells) {
    SystemAllocator allocator;
    VoxelCells cells(allocator);
    // 크기가 같으면 자라지 않는다.
    VoxelFill same(allocator, 1.1, 1000);
    REQUIRE(same.AddCell(VoxelCell{-3, 7, 12}, 1.1));
    REQUIRE(same.TakeSorted(cells));
    REQUIRE(cells.cells.Size() == 1);
    CHECK((cells.cells[0] == VoxelCell{-3, 7, 12}));

    // [1, 2)는 [0, 1.5)와 [1.5, 3)에 걸치고, [3, 4)는 [3, 4.5) 안이다(닿은 [1.5, 3)은 아니다).
    VoxelFill larger(allocator, 1.5, 1000);
    REQUIRE(larger.AddCell(VoxelCell{1, 3, -3}, 1.0));
    REQUIRE(larger.TakeSorted(cells));
    REQUIRE(cells.cells.Size() == 2);
    CHECK((cells.cells[0] == VoxelCell{0, 2, -2}));
    CHECK((cells.cells[1] == VoxelCell{1, 2, -2}));

    REQUIRE(larger.AddPoint(Vec3(-0.1f, 0.0f, 1.5f)));
    REQUIRE(larger.TakeSorted(cells));
    CHECK(cells.cells.Size() == 3 && Has(cells, VoxelCell{-1, 0, 1}));
}

TEST(PolyteVoxelFill_StopsWhenFull) {
    SystemAllocator allocator;
    VoxelFill fill(allocator, 1.0, 50);
    REQUIRE(fill.AddTriangle(Vec3(0.5f, 0.5f, 0.5f), Vec3(4000.5f, 0.5f, 0.5f),
                             Vec3(0.5f, 4000.5f, 0.5f)));
    CHECK(fill.IsFull());
    VoxelCells cells(allocator);
    REQUIRE(fill.TakeSorted(cells));
    // 8백만 칸을 다 세지 않고 그만둔다.
    CHECK(cells.cells.Size() < 5000);
}

TEST(PolyteSggx_FitsPlanesStemsAndSpheres) {
    SystemAllocator allocator;
    RandomStream random(5);
    for (uint32 turn = 0; turn < 40; ++turn) {
        const Vec3d raw(random.NextDouble01() - 0.5, random.NextDouble01() - 0.5,
                        random.NextDouble01() - 0.5);
        const Vec3d axis = raw / raw.Length();
        const Vec3d helper = math::Abs(axis.z) < 0.9 ? Vec3d::UnitZ() : Vec3d::UnitX();
        const Vec3d crossed = Cross(helper, axis);
        const Vec3d right = crossed / crossed.Length();
        const Vec3d up = Cross(axis, right);
        // 서로 반대를 보는 두 면이다.
        const Vec3d plane[2] = {axis, -axis};
        SggxLobe lobe = FitSggxLobe(MatrixOf(plane));
        CHECK(Parallel(lobe.axis, axis) > 1.0 - 1.0e-9);
        CHECK(EncodeSggxRoughness(lobe.roughness) == 0);
        CHECK(math::Abs(lobe.axis.Length() - 1.0) < 1.0e-12);

        Array<Vec3d> stem(allocator);
        for (uint32 step = 0; step < 32; ++step) {
            const double angle = step * math::Pi<double> / 16.0;
            REQUIRE(stem.TryPushBack(right * math::Cos(angle) + up * math::Sin(angle)));
        }

        lobe = FitSggxLobe(MatrixOf(stem.View()));
        CHECK(Parallel(lobe.axis, axis) > 1.0 - 1.0e-9);
        CHECK(EncodeSggxRoughness(lobe.roughness) == 255);
        CHECK(math::IsFinite(lobe.roughness));

        // axis 둘레 cone에 모인 법선이다. 투영 넓이의 비를 그대로 준다.
        const double tilt = 0.1 + 0.02 * turn;
        Array<Vec3d> cone(allocator);
        for (const Vec3d& side : stem) {
            REQUIRE(cone.TryPushBack(axis * math::Cos(tilt) + side * math::Sin(tilt)));
        }

        const SggxMatrix matrix = MatrixOf(cone.View());
        lobe = FitSggxLobe(matrix);
        const double expected = matrix.ProjectedArea(right) / matrix.ProjectedArea(axis);
        CHECK(Parallel(lobe.axis, axis) > 1.0 - 1.0e-9);
        CHECK(math::Abs(lobe.roughness - expected) < 1.0e-6);
    }

    const Vec3d even[3] = {Vec3d::UnitX(), Vec3d::UnitY(), Vec3d::UnitZ()};
    CHECK(math::Abs(FitSggxLobe(MatrixOf(even)).roughness - 1.0) < 1.0e-9);
    const SggxLobe none = FitSggxLobe({});
    CHECK(none.roughness == 1.0 && none.axis == Vec3d::UnitZ());
}

TEST(PolyteSggx_RoughnessSurvivesEncoding) {
    CHECK(EncodeSggxRoughness(0.0) == 0 && EncodeSggxRoughness(1.0) == 128);
    CHECK(EncodeSggxRoughness(1.0e9) == 255);
    double last = -1.0;
    for (uint32 code = 0; code < 256; ++code) {
        const double value = DecodeSggxRoughness(static_cast<uint8>(code));
        CHECK(value > last && math::IsFinite(value));
        CHECK(EncodeSggxRoughness(value) == code);
        last = value;
    }

    for (uint32 step = 0; step <= 1000; ++step) {
        const double value = step / 1000.0;
        CHECK(math::Abs(DecodeSggxRoughness(EncodeSggxRoughness(value)) - value) < 1.0 / 127.0);
    }
}

TEST(PolyteBoxPartition_KeepsEveryLimit) {
    SystemAllocator allocator;
    RandomStream random(3);
    Array<PartitionBox> boxes(allocator);
    for (uint32 item = 0; item < 900; ++item) {
        const Vec3 low(random.NextFloatInRange(-50.0f, 50.0f),
                       random.NextFloatInRange(-50.0f, 50.0f),
                       random.NextFloatInRange(-10.0f, 10.0f));
        REQUIRE(
            boxes.TryPushBack(PartitionBox{low, low + Vec3(1.0f, 2.0f, 1.0f),
                                           static_cast<uint32>(random.NextInt32InRange(1, 64))}));
    }

    uint64 total = 0;
    for (const PartitionBox& box : boxes) {
        total += box.weight;
    }

    BoxPartitionLimits limits;
    limits.minItems = 4;
    limits.maxItems = 60;
    limits.maxWeight = 1024;
    limits.maxParts = static_cast<uint32>(total / 1024) + 8;
    BoxPartition parts(allocator);
    auto split = PartitionBoxes(boxes.View(), limits, parts);
    REQUIRE(split);
    REQUIRE(split.Value());
    CHECK(parts.PartCount() <= limits.maxParts);
    Array<uint8> seen(allocator);
    REQUIRE(FillArray(seen, boxes.Size(), uint8{0}));
    for (uint32 part = 0; part < parts.PartCount(); ++part) {
        const Span<const uint32> items = parts.Part(part);
        uint64 weight = 0;
        CHECK(items.Size() >= limits.minItems && items.Size() <= limits.maxItems);
        for (usize at = 0; at < items.Size(); ++at) {
            CHECK(at == 0 || items[at - 1] < items[at]);
            weight += boxes[items[at]].weight;
            ++seen[items[at]];
        }

        CHECK(weight <= limits.maxWeight);
    }

    for (const uint8 count : seen) {
        CHECK(count == 1);
    }
}

TEST(PolyteBoxPartition_SeparatesFarBoxes) {
    SystemAllocator allocator;
    Array<PartitionBox> boxes(allocator);
    // 번갈아 놓은 두 무리다.
    for (uint32 item = 0; item < 40; ++item) {
        const Vec3 low(item % 2 == 0 ? 0.0f : 1000.0f, static_cast<float>(item), 0.0f);
        REQUIRE(boxes.TryPushBack(PartitionBox{low, low + Vec3(1.0f, 1.0f, 1.0f), 1}));
    }

    BoxPartitionLimits limits;
    limits.maxItems = 20;
    BoxPartition parts(allocator);
    auto split = PartitionBoxes(boxes.View(), limits, parts);
    REQUIRE(split);
    REQUIRE(split.Value() && parts.PartCount() == 2);
    for (uint32 part = 0; part < 2; ++part) {
        for (const uint32 item : parts.Part(part)) {
            CHECK(item % 2 == parts.Part(part)[0] % 2);
        }
    }

    // 멀리 떨어진 하나를 혼자 두는 것이 가장 싸지만 가장 적은 수보다 적게 가르지 않는다.
    boxes.Clear();
    for (uint32 item = 0; item < 40; ++item) {
        const Vec3 low(item == 0 ? 1.0e5f : 0.0f, static_cast<float>(item), 0.0f);
        REQUIRE(boxes.TryPushBack(PartitionBox{low, low + Vec3(1.0f, 1.0f, 1.0f), 1}));
    }

    limits.minItems = 4;
    limits.maxItems = 39;
    split = PartitionBoxes(boxes.View(), limits, parts);
    REQUIRE(split);
    REQUIRE(split.Value() && parts.PartCount() == 2);
    CHECK(parts.Part(0).Size() >= 4 && parts.Part(1).Size() >= 4);
}

TEST(PolyteBoxPartition_ReportsWhatDoesNotFit) {
    SystemAllocator allocator;
    const PartitionBox heavy[3] = {{Vec3(0.0f, 0.0f, 0.0f), Vec3(1.0f, 1.0f, 1.0f), 7},
                                   {Vec3(2.0f, 0.0f, 0.0f), Vec3(3.0f, 1.0f, 1.0f), 7},
                                   {Vec3(4.0f, 0.0f, 0.0f), Vec3(5.0f, 1.0f, 1.0f), 7}};
    BoxPartitionLimits limits;
    limits.maxItems = 8;
    limits.maxWeight = 10;
    BoxPartition parts(allocator);
    auto split = PartitionBoxes(heavy, limits, parts);
    REQUIRE(split);
    CHECK(split.Value() && parts.PartCount() == 3);
    limits.maxParts = 2;
    split = PartitionBoxes(heavy, limits, parts);
    REQUIRE(split);
    CHECK(!split.Value());
    // 한 묶음에 다 드는 수이면 가르지 않는다.
    limits.maxWeight = 21;
    limits.maxParts = 1;
    split = PartitionBoxes(heavy, limits, parts);
    REQUIRE(split);
    CHECK(split.Value() && parts.PartCount() == 1 && parts.Part(0).Size() == 3);
    split = PartitionBoxes({}, limits, parts);
    REQUIRE(split);
    CHECK(split.Value() && parts.PartCount() == 0);
}

TEST(PolyteVoxelThin_KeepsAsManyAsAreCovered) {
    SystemAllocator allocator;
    Array<Voxel> voxels(allocator);
    Array<VoxelCell> dropped(allocator);
    RandomStream random(9);
    double total = 0.0;
    for (int32 z = 0; z < 6; ++z) {
        for (int32 y = 0; y < 6; ++y) {
            for (int32 x = 0; x < 6; ++x) {
                const double coverage = 0.1 + 0.4 * random.NextDouble01();
                total += coverage;
                REQUIRE(voxels.TryPushBack(MakeVoxel(x, y, z, coverage)));
            }
        }
    }

    REQUIRE(ThinVoxels(voxels, dropped));
    CHECK(voxels.Size() == static_cast<usize>(math::Round(total)));
    CHECK(voxels.Size() + dropped.Size() == 216);
    for (usize index = 0; index < voxels.Size(); ++index) {
        CHECK(index == 0 || voxels[index - 1].cell < voxels[index].cell);
        CHECK(voxels[index].measure.coverage <= 1.0);
        for (const VoxelCell& cell : dropped) {
            CHECK(!(cell == voxels[index].cell));
        }
    }

    // 다 찬 칸은 빼지 않는다.
    voxels.Clear();
    dropped.Clear();
    for (int32 x = 0; x < 9; ++x) {
        REQUIRE(voxels.TryPushBack(MakeVoxel(x, 0, 0, 1.0)));
    }

    REQUIRE(ThinVoxels(voxels, dropped));
    CHECK(voxels.Size() == 9 && dropped.IsEmpty());

    // 거의 비어도 하나는 남고, 그 하나는 가장 많이 가리던 것이다.
    voxels.Clear();
    for (int32 x = 0; x < 5; ++x) {
        REQUIRE(voxels.TryPushBack(MakeVoxel(x * 10, 0, 0, x == 3 ? 0.02 : 0.01)));
    }

    REQUIRE(ThinVoxels(voxels, dropped));
    REQUIRE(voxels.Size() == 1);
    CHECK(voxels[0].cell.x == 30 && dropped.Size() == 4);
}

TEST(PolyteVoxelThin_ComparesTheCoverageItHasNow) {
    SystemAllocator allocator;
    Array<Voxel> voxels(allocator);
    Array<VoxelCell> dropped(allocator);
    // 첫 칸이 빠지면 둘째가 그 가림을 받아 셋째보다 커진다. 그래서 다음은 셋째가 빠진다.
    REQUIRE(voxels.TryPushBack(MakeVoxel(0, 0, 0, 0.1)));
    REQUIRE(voxels.TryPushBack(MakeVoxel(0, 0, 1, 0.3)));
    REQUIRE(voxels.TryPushBack(MakeVoxel(0, 0, 9, 0.35)));
    REQUIRE(ThinVoxels(voxels, dropped));
    REQUIRE(voxels.Size() == 1);
    CHECK((voxels[0].cell == VoxelCell{0, 0, 1}));
    CHECK(math::Abs(voxels[0].measure.coverage - 0.37) < 1.0e-12);
}

TEST(PolyteVoxelThin_GivesCoverageToNeighbors) {
    SystemAllocator allocator;
    Array<Voxel> voxels(allocator);
    Array<VoxelCell> dropped(allocator);
    // 가운데 칸의 넓이는 z 쪽에서만 보인다. 옆(x) 이웃은 받지 않는다.
    REQUIRE(voxels.TryPushBack(MakeVoxel(0, 0, 0, 0.9)));
    REQUIRE(voxels.TryPushBack(MakeVoxel(-1, 0, 1, 0.9)));
    REQUIRE(voxels.TryPushBack(MakeVoxel(0, 0, 1, 0.3)));
    voxels[1].cell = VoxelCell{1, 0, 1};
    const Voxel kept = voxels[1];
    voxels[1] = voxels[2];
    voxels[2] = kept;
    REQUIRE(ThinVoxels(voxels, dropped));
    REQUIRE(voxels.Size() == 2 && dropped.Size() == 1);
    CHECK((dropped[0] == VoxelCell{0, 0, 1}));
    CHECK(math::Abs(voxels[0].measure.coverage - (0.9 + 0.3 - 0.9 * 0.3)) < 1.0e-12);
    CHECK(voxels[1].measure.coverage == 0.9);
    CHECK(math::Abs(voxels[0].measure.shape.zz - (1.0 + 1.0 - 0.5 * 0.9)) < 1.0e-12);
}

TEST(PolyteVoxelBricks_HoldEveryVoxelOnce) {
    SystemAllocator allocator;
    Array<Voxel> voxels(allocator);
    RandomStream random(21);
    for (int32 z = -9; z < 9; ++z) {
        for (int32 y = -9; y < 9; ++y) {
            for (int32 x = -9; x < 9; ++x) {
                if (random.NextDouble01() < 0.3) {
                    // 섹션의 경계가 4칸 격자와 어긋나 brick 하나의 자리에 두 섹션이 든다.
                    REQUIRE(voxels.TryPushBack(MakeVoxel(x, y, z, 1.0, y < 1 ? 2 : 5)));
                }
            }
        }
    }

    VoxelBricks bricks(allocator);
    REQUIRE(BuildVoxelBricks(voxels.View(), bricks));
    CHECK(bricks.voxels.Size() == voxels.Size());
    Array<uint8> seen(allocator);
    REQUIRE(FillArray(seen, voxels.Size(), uint8{0}));
    uint32 next = 0;
    uint32 last = 0;
    for (const PolyteBrick& brick : bricks.bricks) {
        CHECK(brick.mask != 0 && brick.firstVoxel == next && brick.section >= last);
        last = brick.section;
        for (uint32 cell = 0; cell < 64; ++cell) {
            if ((brick.mask >> cell & 1) == 0) {
                continue;
            }

            const uint32 index = bricks.voxels[next++];
            ++seen[index];
            CHECK(voxels[index].section == brick.section);
            CHECK((voxels[index].cell == VoxelCell{brick.x + static_cast<int32>(cell % 4),
                                                   brick.y + static_cast<int32>(cell / 4 % 4),
                                                   brick.z + static_cast<int32>(cell / 16)}));
        }
    }

    CHECK(next == voxels.Size());
    for (const uint8 count : seen) {
        CHECK(count == 1);
    }
}

TEST(PolyteVoxelBricks_PullTheOriginToTheVoxels) {
    SystemAllocator allocator;
    Array<Voxel> voxels(allocator);
    // 4칸 격자의 경계에 걸친 4×4×4다. 격자에 맞추면 brick이 여덟이지만 하나로 든다.
    for (int32 z = 3; z < 7; ++z) {
        for (int32 y = 3; y < 7; ++y) {
            for (int32 x = -1; x < 3; ++x) {
                REQUIRE(voxels.TryPushBack(MakeVoxel(x, y, z, 1.0)));
            }
        }
    }

    VoxelBricks bricks(allocator);
    REQUIRE(BuildVoxelBricks(voxels.View(), bricks));
    REQUIRE(bricks.bricks.Size() == 1);
    CHECK(bricks.bricks[0].mask == ~uint64{0});
    CHECK(bricks.bricks[0].x == -1 && bricks.bricks[0].y == 3 && bricks.bricks[0].z == 3);
}

TEST(PolyteVoxelMeasure_CoverageIsTheAverageOverDirections) {
    SystemAllocator allocator;
    Scene scene(allocator);
    scene.AddQuad(Vec3(0.0f, 0.0f, 0.5f), Vec3(500.0f, 0.0f, 0.0f), Vec3(0.0f, 500.0f, 0.0f), 3);
    scene.Build();
    PolyteVoxelSettings settings;
    settings.enabled = true;
    // 칸 가운데를 지나는 면의 평균 투영 넓이는 1/2, 정육면체는 3/2다.
    constexpr uint32 RayCounts[] = {1, 16, 64};
    for (const uint32 rays : RayCounts) {
        settings.rayCount = rays;
        double sum = 0.0;
        uint32 cells = 0;
        for (int32 y = -20; y < 20; ++y) {
            for (int32 x = -20; x < 20; ++x) {
                const VoxelMeasure measure =
                    MeasureVoxel(scene.source, settings, VoxelCell{x, y, 0}, 1.0);
                ++cells;
                sum += measure.coverage;
                CHECK(rays != 1 || measure.coverage == 0.0 || measure.coverage == 1.0);
                CHECK(measure.coverage >= 0.0 && measure.coverage <= 1.0);
                if (measure.coverage > 0.0) {
                    CHECK(math::Abs(measure.shape.zz - measure.coverage) < 1.0e-9);
                    CHECK(measure.shape.xx < 1.0e-12);
                    CHECK(scene.source.SectionAt(measure.point) == 3);
                }
            }
        }

        CHECK(math::Abs(sum / cells - 1.0 / 3.0) < (rays == 1 ? 0.04 : 0.01));
        CHECK(MeasureVoxel(scene.source, settings, VoxelCell{0, 0, 1}, 1.0).coverage == 0.0);
    }

    const VoxelMeasure first = MeasureVoxel(scene.source, settings, VoxelCell{4, 5, 0}, 1.0);
    const VoxelMeasure again = MeasureVoxel(scene.source, settings, VoxelCell{4, 5, 0}, 1.0);
    CHECK(first.coverage == again.coverage && first.point.second == again.point.second);
}

TEST(PolyteVoxelMeasure_PickedPointIsInsideTheCell) {
    SystemAllocator allocator;
    Scene scene(allocator);
    scene.AddQuad(Vec3(0.0f, 0.0f, 0.0f), Vec3(9.0f, 3.0f, 2.0f), Vec3(-2.0f, 7.0f, 4.0f));
    scene.Build();
    PolyteVoxelSettings settings;
    settings.enabled = true;
    uint32 hits = 0;
    for (int32 z = -8; z < 8; ++z) {
        for (int32 y = -12; y < 12; ++y) {
            for (int32 x = -12; x < 12; ++x) {
                const VoxelMeasure measure =
                    MeasureVoxel(scene.source, settings, VoxelCell{x, y, z}, 1.0);
                if (measure.coverage == 0.0) {
                    continue;
                }

                ++hits;
                const uint32* corners =
                    &scene.surface.Mesh().indices[usize{measure.point.triangle} * 3];
                const Vec3d a(scene.surface.Mesh().positions[corners[0]]);
                const Vec3d b(scene.surface.Mesh().positions[corners[1]]);
                const Vec3d c(scene.surface.Mesh().positions[corners[2]]);
                const Vec3d place =
                    a + (b - a) * measure.point.second + (c - a) * measure.point.third;
                CHECK(place.x > x - 1.0e-6 && place.x < x + 1.000001);
                CHECK(place.y > y - 1.0e-6 && place.y < y + 1.000001);
                CHECK(place.z > z - 1.0e-6 && place.z < z + 1.000001);
            }
        }
    }

    CHECK(hits > 100);
}

TEST(PolyteVoxelMeasure_SeparableFillsAxisAlignedWalls) {
    SystemAllocator allocator;
    Scene scene(allocator);
    scene.AddQuad(Vec3(0.0f, 0.0f, 0.4f), Vec3(5.0f, 0.0f, 0.0f), Vec3(0.0f, 5.0f, 0.0f));
    // 칸을 가로지르는 가는 막대다.
    scene.AddQuad(Vec3(20.0f, 0.5f, 0.5f), Vec3(5.0f, 0.0f, 0.0f), Vec3(0.0f, 0.02f, 0.0f));
    scene.Build();
    PolyteVoxelSettings settings;
    settings.enabled = true;
    settings.separable = true;
    CHECK(MeasureVoxel(scene.source, settings, VoxelCell{0, 0, 0}, 1.0).coverage == 1.0);
    settings.separable = false;
    const double even = MeasureVoxel(scene.source, settings, VoxelCell{0, 0, 0}, 1.0).coverage;
    CHECK(even > 0.1 && even < 0.7);
    // 광선이 하나면 가운데를 지나는 선만 본다. 막대가 가운데를 지난다.
    settings.separable = true;
    settings.rayCount = 1;
    CHECK(MeasureVoxel(scene.source, settings, VoxelCell{19, 0, 0}, 1.0).coverage == 1.0);
    CHECK(MeasureVoxel(scene.source, settings, VoxelCell{19, 1, 0}, 1.0).coverage == 0.0);
    // 광선은 칸보다 길지만 옆 칸의 벽은 세지 않는다.
    settings.rayCount = 64;
    CHECK(MeasureVoxel(scene.source, settings, VoxelCell{0, 0, -1}, 1.0).coverage == 0.0);
    CHECK(MeasureVoxel(scene.source, settings, VoxelCell{0, 0, 1}, 1.0).coverage == 0.0);
    // 벽의 끝이 걸친 칸은 다 차지 않는다.
    const double thin = MeasureVoxel(scene.source, settings, VoxelCell{19, 0, 0}, 1.0).coverage;
    CHECK(thin >= 0.0 && thin < 0.2);
}

TEST(PolyteVoxelMeasure_BackedUpRaysSkipHiddenSurfaces) {
    SystemAllocator allocator;
    Scene scene(allocator);
    scene.AddQuad(Vec3(0.5f, 0.5f, 0.5f), Vec3(5.0f, 0.0f, 0.0f), Vec3(0.0f, 5.0f, 0.0f));
    // 칸 [0, 1)을 0.1만큼 떨어져 감싼 상자다.
    constexpr float Out = 0.6f;
    const Vec3 center(0.5f, 0.5f, 0.5f);
    const Vec3 axes[3] = {Vec3(Out, 0.0f, 0.0f), Vec3(0.0f, Out, 0.0f), Vec3(0.0f, 0.0f, Out)};
    for (uint32 axis = 0; axis < 3; ++axis) {
        scene.AddQuad(center + axes[axis], axes[(axis + 1) % 3], axes[(axis + 2) % 3]);
        scene.AddQuad(center - axes[axis], axes[(axis + 1) % 3], axes[(axis + 2) % 3]);
    }

    scene.Build();
    PolyteVoxelSettings settings;
    settings.enabled = true;
    CHECK(MeasureVoxel(scene.source, settings, VoxelCell{0, 0, 0}, 1.0).coverage > 0.2);
    settings.rayBackUp = 3.0f;
    CHECK(MeasureVoxel(scene.source, settings, VoxelCell{0, 0, 0}, 1.0).coverage == 0.0);
}

TEST(PolyteVoxelSource_InterpolatesNormals) {
    SystemAllocator allocator;
    Scene scene(allocator);
    scene.AddQuad(Vec3(0.0f, 0.0f, 0.0f), Vec3(1.0f, 0.0f, 0.0f), Vec3(0.0f, 1.0f, 0.0f));
    // 첫 정점(−1, −1)의 법선만 x 쪽으로 눕힌다.
    scene.attributes[0] = 1.0f;
    scene.attributes[2] = 0.0f;
    scene.Build();
    const VoxelSourceHit hit = scene.source.Trace(Vec3d(-0.9, -0.9, 1.0), Vec3d(0.0, 0.0, -2.0));
    REQUIRE(hit.found);
    CHECK(math::Abs(hit.distance - 0.5) < 1.0e-12);
    const Vec3d near = scene.source.NormalAt(scene.source.PointAt(hit, Vec3d(-1.0, -1.0, 0.0)));
    CHECK(math::Abs(near.x - 1.0) < 1.0e-9);
    const Vec3d middle = scene.source.NormalAt(scene.source.PointAt(hit, Vec3d(-1.0, 0.0, 0.0)));
    CHECK(math::Abs(middle.x - middle.z) < 1.0e-9);
    CHECK(math::Abs(middle.Length() - 1.0) < 1.0e-12);

    // 서로 지우는 법선이면 면이 향한 쪽이다.
    Scene folded(allocator);
    folded.AddQuad(Vec3(0.0f, 0.0f, 0.0f), Vec3(0.0f, 1.0f, 0.0f), Vec3(0.0f, 0.0f, 1.0f));
    folded.attributes[0] = -1.0f;
    folded.Build();
    const VoxelSourceHit other = folded.source.Trace(Vec3d(1.0, -0.9, -0.9), Vec3d(-2.0, 0.0, 0.0));
    const Vec3d fallback =
        folded.source.NormalAt(folded.source.PointAt(other, Vec3d(0.0, -1.0, 0.0)));
    CHECK(math::Abs(math::Abs(fallback.x) - 1.0) < 1.0e-9);
}

} // namespace polyte_voxel_parts_tests_file
