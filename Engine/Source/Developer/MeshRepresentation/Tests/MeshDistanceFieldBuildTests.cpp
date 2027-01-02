#include <Base/Endian.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Mesh/StaticMesh/MeshDistanceFieldLayout.h>
#include <Mesh/StaticMesh/StaticMeshDistanceFieldValidation.h>
#include <MeshRepresentation/MeshDistanceFieldBuild.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>

// 메시 거리장 빌드 시험이다(Docs/Design/Renderer 37.5a절 1): 상자·구의 해석 거리, 부호, 양면·거의
// 양면, 해상도 식, 뺀 섹션, 빈 brick, 이웃 brick의 겹친 면, 스레드 수와 무관한 byte, 거부.
using namespace rocks;
namespace mesh_distance_field_build_tests_file {
namespace {

struct Geometry {
    explicit Geometry(Allocator& allocator) noexcept
        : positions(allocator), indices(allocator), sections(allocator) {
    }

    Array<Vec3> positions;
    Array<uint32> indices;
    Array<MeshDistanceFieldSection> sections;
    Box<double> bounds;
};

// 볼록한 메시의 삼각형을 더한다. 앞면이 원점에서 먼 쪽을 보게 순서를 고른다.
bool AddOutwardTriangle(Geometry& geometry, uint32 a, uint32 b, uint32 c) noexcept {
    const Vec3d pa(geometry.positions[a]);
    const Vec3d front = Cross(Vec3d(geometry.positions[c]) - pa, Vec3d(geometry.positions[b]) - pa);
    const bool outward = Dot(front, pa) >= 0.0;
    return geometry.indices.TryPushBack(a).IsOk() &&
           geometry.indices.TryPushBack(outward ? b : c).IsOk() &&
           geometry.indices.TryPushBack(outward ? c : b).IsOk();
}

bool AddSection(Geometry& geometry) noexcept {
    MeshDistanceFieldSection section;
    section.triangleCount = static_cast<uint32>(geometry.indices.Size() / 3);
    return geometry.sections.TryPushBack(section).IsOk();
}

// 원점이 가운데인 정육면체다.
bool MakeCube(float half, Geometry& out) noexcept {
    for (uint32 corner = 0; corner < 8; ++corner) {
        const Vec3 position((corner & 1u) != 0 ? half : -half, (corner & 2u) != 0 ? half : -half,
                            (corner & 4u) != 0 ? half : -half);
        if (!out.positions.TryPushBack(position)) {
            return false;
        }
    }

    constexpr uint32 Quads[][4] = {{0, 1, 3, 2}, {4, 5, 7, 6}, {0, 1, 5, 4},
                                   {2, 3, 7, 6}, {0, 2, 6, 4}, {1, 3, 7, 5}};
    for (const auto& quad : Quads) {
        if (!AddOutwardTriangle(out, quad[0], quad[1], quad[2]) ||
            !AddOutwardTriangle(out, quad[0], quad[2], quad[3])) {
            return false;
        }
    }

    out.bounds = Box<double>(Vec3d::Splat(-half), Vec3d::Splat(half));
    return AddSection(out);
}

constexpr uint32 SphereRings = 48;
constexpr uint32 SphereSegments = 96;

bool MakeSphere(double radius, Geometry& out) noexcept {
    for (uint32 ring = 0; ring <= SphereRings; ++ring) {
        const double polar = math::Pi<double> * ring / SphereRings;
        for (uint32 segment = 0; segment < SphereSegments; ++segment) {
            const double around = 2.0 * math::Pi<double> * segment / SphereSegments;
            const double side = radius * platform::PlatformMath::Sin(polar);
            const Vec3d position(side * platform::PlatformMath::Cos(around),
                                 side * platform::PlatformMath::Sin(around),
                                 radius * platform::PlatformMath::Cos(polar));
            if (!out.positions.TryPushBack(Vec3(position))) {
                return false;
            }
        }
    }

    for (uint32 ring = 0; ring < SphereRings; ++ring) {
        for (uint32 segment = 0; segment < SphereSegments; ++segment) {
            const uint32 next = (segment + 1) % SphereSegments;
            const uint32 a = ring * SphereSegments + segment;
            const uint32 b = ring * SphereSegments + next;
            if (!AddOutwardTriangle(out, a, b, b + SphereSegments) ||
                !AddOutwardTriangle(out, a, b + SphereSegments, a + SphereSegments)) {
                return false;
            }
        }
    }

    out.bounds = Box<double>(Vec3d::Splat(-radius), Vec3d::Splat(radius));
    return AddSection(out);
}

// XY 평면의 사각형 하나다.
bool MakePlane(float half, Geometry& out) noexcept {
    const Vec3 corners[] = {Vec3(-half, -half, 0.0f), Vec3(half, -half, 0.0f),
                            Vec3(half, half, 0.0f), Vec3(-half, half, 0.0f)};
    const uint32 indices[] = {0, 2, 1, 0, 3, 2};
    out.bounds = Box<double>(Vec3d(corners[0]), Vec3d(corners[2]));
    return out.positions.TryAppend(Span<const Vec3>(corners)).IsOk() &&
           out.indices.TryAppend(Span<const uint32>(indices)).IsOk() && AddSection(out);
}

MeshDistanceFieldInput InputOf(const Geometry& geometry) noexcept {
    MeshDistanceFieldInput input;
    input.positions = geometry.positions.View();
    input.indices = geometry.indices.View();
    input.sections = geometry.sections.View();
    input.bounds = geometry.bounds;
    return input;
}

MeshDistanceFieldMipLayout LayoutOf(const MeshDistanceFieldResult& field, usize mip) noexcept {
    const MeshDistanceFieldMipData& data = field.mips[mip];
    return MeshDistanceFieldMipLayoutOf(field.bounds, data.brickCountX, data.brickCountY,
                                        data.brickCountZ);
}

// mip의 voxel 번호 → 저장한 값이다. 빈 brick이면 거짓이다.
bool StoredValue(const MeshDistanceFieldMipData& mip, uint32 x, uint32 y, uint32 z, uint32 inX,
                 uint32 inY, uint32 inZ, uint8& value) noexcept {
    const usize cell = (usize{z} * mip.brickCountY + y) * mip.brickCountX + x;
    const uint32 brick = LoadLittleEndian<uint32>(mip.bytes.Data() + cell * sizeof(uint32));
    if (brick == MeshDistanceFieldEmptyBrick) {
        return false;
    }

    const usize cells = usize{mip.brickCountX} * mip.brickCountY * mip.brickCountZ;
    const usize voxel =
        (usize{inZ} * MeshDistanceFieldBrickSize + inY) * MeshDistanceFieldBrickSize + inX;
    value = mip.bytes[cells * sizeof(uint32) + usize{brick} * MeshDistanceFieldBrickBytes + voxel];
    return true;
}

// 모든 voxel을 돈다: visit(위치, 있는지, 값).
template <typename Visit>
void ForEachVoxel(const MeshDistanceFieldResult& field, usize mipIndex, Visit&& visit) noexcept {
    const MeshDistanceFieldMipData& mip = field.mips[mipIndex];
    const MeshDistanceFieldMipLayout layout = LayoutOf(field, mipIndex);
    for (uint32 z = 0; z < mip.brickCountZ * MeshDistanceFieldBrickSize; ++z) {
        for (uint32 y = 0; y < mip.brickCountY * MeshDistanceFieldBrickSize; ++y) {
            for (uint32 x = 0; x < mip.brickCountX * MeshDistanceFieldBrickSize; ++x) {
                const auto coordinate = [](uint32 index) noexcept {
                    return static_cast<double>(index / MeshDistanceFieldBrickSize *
                                                   MeshDistanceFieldUniqueBrickSize +
                                               index % MeshDistanceFieldBrickSize);
                };
                uint8 value = 0;
                const bool stored = StoredValue(
                    mip, x / MeshDistanceFieldBrickSize, y / MeshDistanceFieldBrickSize,
                    z / MeshDistanceFieldBrickSize, x % MeshDistanceFieldBrickSize,
                    y % MeshDistanceFieldBrickSize, z % MeshDistanceFieldBrickSize, value);
                const Vec3d voxel(coordinate(x), coordinate(y), coordinate(z));
                visit(layout.volume.min + voxel * layout.voxelSize, stored, value);
            }
        }
    }
}

// 해석 거리(안쪽 음수)와 견준다. slack은 메시가 해석 표면과 다른 양이다(cm).
template <typename Distance>
void CheckAgainst(const MeshDistanceFieldResult& field, double slack, Distance&& distance) {
    for (usize mip = 0; mip < field.mips.Size(); ++mip) {
        const MeshDistanceFieldMipLayout layout = LayoutOf(field, mip);
        const double band = layout.maxDistance / layout.meshToVolumeScale;
        const double step = 2.0 * band / 255.0;
        uint32 inside = 0;
        uint32 wrong = 0;
        ForEachVoxel(field, mip, [&](const Vec3d& position, bool stored, uint8 value) noexcept {
            const double expected = distance(position);
            // 폭 끝 근처는 어느 쪽으로 잘려도 맞다.
            if (math::Abs(math::Abs(expected) - band) <= slack + 1.0e-6) {
                return;
            }

            if (math::Abs(expected) > band) {
                // 폭 밖은 안쪽도 먼 값이다(광선을 쏘지 않는다 — UE와 같다).
                wrong += stored && value != 255 ? 1 : 0;
                return;
            }

            inside += expected < 0.0 ? 1 : 0;
            const double decoded = DecodeMeshDistance(value, layout) / layout.meshToVolumeScale;
            // 광선은 폭만큼만 간다. 평평한 면 아래로 폭의 절반쯤 들어가면 뒷면을 맞는 광선이
            // 1/4보다 적어져 바깥으로 읽힌다(UE와 같다 — 37.5a절). 그보다 얕은 곳의 부호만 본다.
            const double judged = expected < -0.4 * band ? -math::Abs(decoded) : decoded;
            wrong += !stored || math::Abs(judged - expected) > step * 0.5 + slack + 1.0e-6 ? 1 : 0;
        });
        CHECK(wrong == 0);
        CHECK(inside > 0);
    }
}

double CubeDistance(const Vec3d& position, double half) noexcept {
    const Vec3d outside(math::Abs(position.x) - half, math::Abs(position.y) - half,
                        math::Abs(position.z) - half);
    const Vec3d clamped(math::Max(outside.x, 0.0), math::Max(outside.y, 0.0),
                        math::Max(outside.z, 0.0));
    return clamped.Length() + math::Min(outside.MaxComponent(), 0.0);
}

bool SameBox(const Box<double>& a, const Box<double>& b) noexcept {
    return a.min == b.min && a.max == b.max;
}

bool SameField(const MeshDistanceFieldResult& a, const MeshDistanceFieldResult& b) noexcept {
    if (a.mips.Size() != b.mips.Size() || a.mostlyTwoSided != b.mostlyTwoSided ||
        !SameBox(a.bounds, b.bounds)) {
        return false;
    }

    for (usize mip = 0; mip < a.mips.Size(); ++mip) {
        const Array<uint8>& left = a.mips[mip].bytes;
        const Array<uint8>& right = b.mips[mip].bytes;
        if (a.mips[mip].brickCount != b.mips[mip].brickCount || left.Size() != right.Size() ||
            !platform::MemoryEquals(left.Data(), right.Data(), left.Size())) {
            return false;
        }
    }

    return true;
}

// 쿠킹 데이터 검증을 통과하는지다.
bool Valid(const MeshDistanceFieldResult& field, Allocator& allocator) noexcept {
    StaticMeshDistanceField shape(allocator);
    shape.bounds = field.bounds;
    for (usize index = 0; index < field.mips.Size(); ++index) {
        const MeshDistanceFieldMipData& source = field.mips[index];
        StaticMeshDistanceFieldMip mip;
        mip.brickCountX = source.brickCountX;
        mip.brickCountY = source.brickCountY;
        mip.brickCountZ = source.brickCountZ;
        mip.brickCount = source.brickCount;
        mip.data.bulkId = 1;
        mip.data.rawBytes = source.bytes.Size();
        if (!ValidateMeshDistanceFieldMipData(mip, static_cast<uint32>(index),
                                              source.bytes.View()) ||
            !shape.mips.TryPushBack(mip)) {
            return false;
        }
    }

    return ValidateStaticMeshDistanceField(shape).IsOk();
}

} // namespace

TEST(MeshDistanceField_CubeMatchesAnalyticDistance) {
    SystemAllocator allocator;
    Geometry cube(allocator);
    REQUIRE(MakeCube(40.0f, cube));
    MeshDistanceFieldResult field(allocator);
    REQUIRE(BuildMeshDistanceField(InputOf(cube), field));
    REQUIRE(field.IsPresent() && field.mips.Size() == MeshDistanceFieldMips);
    CHECK(!field.mostlyTwoSided && SameBox(field.bounds, cube.bounds));
    CHECK(Valid(field, allocator));
    // 80 cm × 0.2 / 7 = 2.29 → 2, 다음 mip은 1.
    CHECK(field.mips[0].brickCountX == 2 && field.mips[0].brickCountZ == 2);
    CHECK(field.mips[1].brickCountX == 1 && field.mips[2].brickCountX == 1);
    CheckAgainst(field, 0.0,
                 [](const Vec3d& position) noexcept { return CubeDistance(position, 40.0); });
}

TEST(MeshDistanceField_SphereMatchesAnalyticDistance) {
    SystemAllocator allocator;
    Geometry sphere(allocator);
    constexpr double Radius = 150.0;
    REQUIRE(MakeSphere(Radius, sphere));
    MeshDistanceFieldInput input = InputOf(sphere);
    input.resolutionScale = 1.5f;
    MeshDistanceFieldResult field(allocator);
    REQUIRE(BuildMeshDistanceField(input, field));
    REQUIRE(field.IsPresent());
    CHECK(Valid(field, allocator));
    // 다면체는 구보다 최대 R(1 − cos²(π / 96))만큼 안쪽이다(두 방향의 활꼴 높이).
    const double chord = platform::PlatformMath::Cos(math::Pi<double> / SphereSegments);
    CheckAgainst(field, Radius * (1.0 - chord * chord),
                 [](const Vec3d& position) noexcept { return position.Length() - Radius; });
    // 가운데와 구석은 표면에서 멀어 저장하지 않는다.
    const MeshDistanceFieldMipData& finest = field.mips[0];
    CHECK(finest.brickCount < finest.brickCountX * finest.brickCountY * finest.brickCountZ);
}

// 이웃 brick이 함께 가진 면의 값은 같다(brick 하나로 선형 보간한다).
TEST(MeshDistanceField_NeighborBricksShareTheirFace) {
    SystemAllocator allocator;
    Geometry sphere(allocator);
    REQUIRE(MakeSphere(120.0, sphere));
    MeshDistanceFieldResult field(allocator);
    REQUIRE(BuildMeshDistanceField(InputOf(sphere), field));
    REQUIRE(field.IsPresent());
    const MeshDistanceFieldMipData& mip = field.mips[0];
    constexpr uint32 Last = MeshDistanceFieldBrickSize - 1;
    uint32 compared = 0;
    uint32 wrong = 0;
    for (uint32 z = 0; z < mip.brickCountZ; ++z) {
        for (uint32 y = 0; y < mip.brickCountY; ++y) {
            for (uint32 x = 0; x + 1 < mip.brickCountX; ++x) {
                for (uint32 v = 0; v < MeshDistanceFieldBrickSize; ++v) {
                    for (uint32 u = 0; u < MeshDistanceFieldBrickSize; ++u) {
                        uint8 left = 0;
                        uint8 right = 0;
                        if (StoredValue(mip, x, y, z, Last, u, v, left) &&
                            StoredValue(mip, x + 1, y, z, 0, u, v, right)) {
                            ++compared;
                            wrong += left != right ? 1 : 0;
                        }
                    }
                }
            }
        }
    }

    CHECK(compared > 0 && wrong == 0);
}

// 양면이면 안쪽이 없다. 거의 양면이면 상자가 voxel 하나만큼 넓어진다.
TEST(MeshDistanceField_TwoSidedSurfaces) {
    SystemAllocator allocator;
    Geometry cube(allocator);
    REQUIRE(MakeCube(40.0f, cube));
    const auto negatives = [](const MeshDistanceFieldResult& field) noexcept {
        uint32 count = 0;
        ForEachVoxel(field, 0, [&](const Vec3d&, bool stored, uint8 value) noexcept {
            count += stored && value < 127 ? 1 : 0;
        });
        return count;
    };

    MeshDistanceFieldInput input = InputOf(cube);
    input.asIfTwoSided = true;
    MeshDistanceFieldResult field(allocator);
    REQUIRE(BuildMeshDistanceField(input, field));
    CHECK(field.mostlyTwoSided && negatives(field) == 0);
    // 80 / (2 × 7)만큼 넓힌다.
    CHECK(math::Abs(field.bounds.max.x - (40.0 + 80.0 / 14.0)) < 1.0e-4);

    // 섹션을 삼각형 2·10개로 나눈다: 양면 2개는 12의 1/4보다 적고, 3개면 1/4이라 거의 양면이다.
    MeshDistanceFieldSection sections[2];
    sections[0].triangleCount = 2;
    sections[0].twoSided = true;
    sections[1].firstIndex = 6;
    sections[1].triangleCount = 10;
    input = InputOf(cube);
    input.sections = Span<const MeshDistanceFieldSection>(sections);
    REQUIRE(BuildMeshDistanceField(input, field));
    CHECK(!field.mostlyTwoSided && SameBox(field.bounds, cube.bounds));
    sections[0].triangleCount = 3;
    sections[1].firstIndex = 9;
    sections[1].triangleCount = 9;
    REQUIRE(BuildMeshDistanceField(input, field));
    CHECK(field.mostlyTwoSided);

    // 한 면 평면도 뒤쪽 반 공간의 광선 절반만 뒷면을 맞으므로 뒤가 안쪽이다. 양면이면 아니다.
    Geometry plane(allocator);
    REQUIRE(MakePlane(100.0f, plane));
    REQUIRE(BuildMeshDistanceField(InputOf(plane), field));
    CHECK(field.IsPresent() && negatives(field) > 0);
    CHECK(field.bounds.min.z == -1.0 && field.bounds.max.z == 1.0);
    plane.sections[0].twoSided = true;
    REQUIRE(BuildMeshDistanceField(InputOf(plane), field));
    CHECK(field.IsPresent() && negatives(field) == 0);
}

// 한 면과 양면이 섞인 메시는 한 면 삼각형을 먼저 보고 부호를 정한다. 그 길의 답이 한 면만 있을 때의
// 길과 같고, 양면이 가린 뒷면은 세지 않는다.
TEST(MeshDistanceField_MixedSidesKeepTheSign) {
    SystemAllocator allocator;
    Geometry cube(allocator);
    REQUIRE(MakeCube(40.0f, cube));
    MeshDistanceFieldResult wanted(allocator);
    REQUIRE(BuildMeshDistanceField(InputOf(cube), wanted));

    // 폭이 닿지 않는 먼 곳의 양면 사각형은 답을 바꾸지 않는다(상자는 그대로 둔다).
    Geometry withPlate(allocator);
    REQUIRE(MakeCube(40.0f, withPlate));
    const auto base = static_cast<uint32>(withPlate.positions.Size());
    const Vec3 plate[] = {Vec3(9000.0f, 0.0f, 0.0f), Vec3(9100.0f, 0.0f, 0.0f),
                          Vec3(9100.0f, 100.0f, 0.0f), Vec3(9000.0f, 100.0f, 0.0f)};
    const uint32 plateIndices[] = {base, base + 2, base + 1, base, base + 3, base + 2};
    MeshDistanceFieldSection plateSection;
    plateSection.firstIndex = static_cast<uint32>(withPlate.indices.Size());
    plateSection.triangleCount = 2;
    plateSection.twoSided = true;
    REQUIRE(withPlate.positions.TryAppend(Span<const Vec3>(plate)));
    REQUIRE(withPlate.indices.TryAppend(Span<const uint32>(plateIndices)));
    REQUIRE(withPlate.sections.TryPushBack(plateSection));
    MeshDistanceFieldResult mixed(allocator);
    REQUIRE(BuildMeshDistanceField(InputOf(withPlate), mixed));
    CHECK(!mixed.mostlyTwoSided && SameField(mixed, wanted));

    // 구 안에 양면 상자를 넣으면 상자 안에서는 구의 뒷면이 모두 가려 음수가 없다. 구와 상자 사이는
    // 여전히 안쪽이다.
    Geometry ball(allocator);
    REQUIRE(MakeSphere(60.0, ball));
    Geometry box(allocator);
    REQUIRE(MakeCube(25.0f, box));
    const auto ballVertices = static_cast<uint32>(ball.positions.Size());
    MeshDistanceFieldSection boxSection;
    boxSection.firstIndex = static_cast<uint32>(ball.indices.Size());
    boxSection.triangleCount = 12;
    boxSection.twoSided = true;
    REQUIRE(ball.positions.TryAppend(box.positions.View()));
    for (const uint32 index : box.indices) {
        REQUIRE(ball.indices.TryPushBack(ballVertices + index));
    }

    REQUIRE(ball.sections.TryPushBack(boxSection));
    REQUIRE(BuildMeshDistanceField(InputOf(ball), mixed));
    uint32 hidden = 0;
    uint32 hiddenNegative = 0;
    uint32 between = 0;
    uint32 betweenPositive = 0;
    ForEachVoxel(mixed, 0, [&](const Vec3d& position, bool stored, uint8 value) noexcept {
        const double inBox = CubeDistance(position, 25.0);
        if (stored && inBox < -1.0) {
            ++hidden;
            hiddenNegative += value < 127 ? 1 : 0;
        } else if (stored && inBox > 1.0 && position.Length() < 58.0 && position.Length() > 50.0) {
            ++between;
            betweenPositive += value > 128 ? 1 : 0;
        }
    });
    CHECK(hidden > 0 && hiddenNegative == 0);
    CHECK(between > 0 && betweenPositive == 0);
}

TEST(MeshDistanceField_ResolutionFollowsSizeScaleAndLimit) {
    SystemAllocator allocator;
    const struct {
        float half;
        float scale;
        float density;
        uint32 resolution;
        uint32 bricks;
    } cases[] = {
        // 반올림: 100 × 0.2 / 7 = 2.86 → 3, 52 × 0.2 / 7 = 1.49 → 1.
        {50.0f, 1.0f, 0.2f, 256, 3},
        {26.0f, 1.0f, 0.2f, 256, 1},
        // 작은 메시는 1이다.
        {0.1f, 1.0f, 0.2f, 256, 1},
        // 상한: 배율 1이면 round(128 / 7) = 18, 1보다 크면 round(256 / 7) = 37.
        {1000.0f, 1.0f, 0.2f, 256, 18},
        {1000.0f, 1.5f, 0.2f, 256, 37},
        {1000.0f, 1.0f, 0.2f, 64, 5},
        {50.0f, 0.5f, 0.2f, 256, 1},
        {50.0f, 1.0f, 0.4f, 256, 6},
    };
    for (const auto& item : cases) {
        Geometry plane(allocator);
        REQUIRE(MakePlane(item.half, plane));
        MeshDistanceFieldInput input = InputOf(plane);
        input.resolutionScale = item.scale;
        input.voxelDensity = item.density;
        input.maxMeshResolution = item.resolution;
        MeshDistanceFieldResult field(allocator);
        REQUIRE(BuildMeshDistanceField(input, field));
        if (!field.IsPresent()) {
            // 0.1 cm 평면은 삼각형 넓이가 충분하다.
            CHECK(false);
            continue;
        }

        CHECK(field.mips[0].brickCountX == item.bricks);
        CHECK(field.mips[0].brickCountY == item.bricks);
        CHECK(field.mips[0].brickCountZ == 1);
        CHECK(field.mips[1].brickCountX == (item.bricks + 1) / 2);
        CHECK(field.mips[2].brickCountX == (item.bricks + 3) / 4);
    }
}

// 뺀 섹션의 표면은 없는 것이고, 모두 빼면 거리장이 없다. 넓이 없는 삼각형도 뺀다.
TEST(MeshDistanceField_ExcludedSections) {
    SystemAllocator allocator;
    Geometry cube(allocator);
    REQUIRE(MakeCube(40.0f, cube));
    cube.sections[0].included = false;
    MeshDistanceFieldResult field(allocator);
    REQUIRE(BuildMeshDistanceField(InputOf(cube), field));
    CHECK(!field.IsPresent());

    // z = −40 면(첫 사각형)만 남긴다: 위쪽 끝 칸은 표면이 멀어 비어 있다.
    MeshDistanceFieldSection sections[2];
    sections[0].triangleCount = 2;
    sections[1].firstIndex = 6;
    sections[1].triangleCount = 10;
    sections[1].included = false;
    MeshDistanceFieldInput input = InputOf(cube);
    input.sections = Span<const MeshDistanceFieldSection>(sections);
    REQUIRE(BuildMeshDistanceField(input, field));
    REQUIRE(field.IsPresent());
    uint8 value = 0;
    CHECK(StoredValue(field.mips[0], 0, 0, 0, 3, 3, 1, value));
    CHECK(StoredValue(field.mips[0], 0, 0, 1, 3, 3, 7, value) ? value == 255 : true);

    Geometry flat(allocator);
    const Vec3 line[] = {Vec3(0.0f, 0.0f, 0.0f), Vec3(1.0f, 0.0f, 0.0f), Vec3(2.0f, 0.0f, 0.0f)};
    const uint32 corners[] = {0, 1, 2};
    REQUIRE(flat.positions.TryAppend(Span<const Vec3>(line)));
    REQUIRE(flat.indices.TryAppend(Span<const uint32>(corners)));
    REQUIRE(AddSection(flat));
    REQUIRE(BuildMeshDistanceField(InputOf(flat), field));
    CHECK(!field.IsPresent());
}

TEST(MeshDistanceField_BytesDoNotDependOnThreads) {
    SystemAllocator allocator;
    Geometry sphere(allocator);
    REQUIRE(MakeSphere(200.0, sphere));
    MeshDistanceFieldInput input = InputOf(sphere);
    MeshDistanceFieldResult serial(allocator);
    REQUIRE(BuildMeshDistanceField(input, serial));
    constexpr uint32 WorkerCounts[] = {1, 7};
    for (const uint32 workers : WorkerCounts) {
        WorkerScheduler scheduler(allocator);
        WorkerSchedulerConfig config;
        config.workerCount = workers;
        REQUIRE(scheduler.Start(config));
        input.scheduler = &scheduler;
        input.scratch = &allocator;
        MeshDistanceFieldResult parallel(allocator);
        REQUIRE(BuildMeshDistanceField(input, parallel));
        CHECK(SameField(serial, parallel));
        REQUIRE(scheduler.Shutdown());
    }
}

TEST(MeshDistanceField_RejectsInvalidInput) {
    SystemAllocator allocator;
    Geometry cube(allocator);
    REQUIRE(MakeCube(40.0f, cube));
    MeshDistanceFieldResult field(allocator);
    REQUIRE(BuildMeshDistanceField(InputOf(cube), field));
    const auto rejected = [&](const MeshDistanceFieldInput& input) noexcept {
        const auto built = BuildMeshDistanceField(input, field);
        return !built && built.Error() == ErrorCode::InvalidArgument && !field.IsPresent();
    };

    MeshDistanceFieldInput input = InputOf(cube);
    input.resolutionScale = 0.0f;
    CHECK(rejected(input));
    input = InputOf(cube);
    input.voxelDensity = platform::PlatformMath::QuietNaN<float>();
    CHECK(rejected(input));
    input = InputOf(cube);
    input.maxMeshResolution = 0;
    CHECK(rejected(input));
    input = InputOf(cube);
    input.bounds.min.x = 100.0;
    CHECK(rejected(input));
    input = InputOf(cube);
    input.positions = Span<const Vec3>(cube.positions.Data(), 7);
    CHECK(rejected(input));
    cube.sections[0].triangleCount += 1;
    CHECK(rejected(InputOf(cube)));
}

} // namespace mesh_distance_field_build_tests_file
