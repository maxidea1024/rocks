#include <Base/Endian.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Mesh/StaticMesh/MeshDistanceFieldLayout.h>
#include <Mesh/StaticMesh/StaticMeshDistanceFieldValidation.h>
#include <TestSupport/Test.h>

// 거리장의 배치 식과 로드 검증 시험이다(Docs/Design/Renderer 37.5a절).
using namespace rocks;
namespace mesh_distance_field_tests_file {
namespace {

constexpr double Tolerance = 1.0e-12;

bool Near(double left, double right) noexcept {
    return math::Abs(left - right) < Tolerance;
}

// 칸 (4, 2, 1)과 그 mip이다. mip마다 brick 하나다.
bool MakeField(StaticMeshDistanceField& field) noexcept {
    field.bounds = Box<double>(Vec3d(-40.0, -20.0, -1.0), Vec3d(40.0, 20.0, 1.0));
    constexpr uint32 Cells[][3] = {{4, 2, 1}, {2, 1, 1}, {1, 1, 1}};
    for (const auto& cells : Cells) {
        StaticMeshDistanceFieldMip mip;
        mip.brickCountX = cells[0];
        mip.brickCountY = cells[1];
        mip.brickCountZ = cells[2];
        mip.brickCount = 1;
        mip.data.bulkId = 1;
        mip.data.rawBytes = MeshDistanceFieldMipBytes(mip.CellCount(), 1);
        if (!field.mips.TryPushBack(mip)) {
            return false;
        }
    }

    return true;
}

} // namespace

// 메시 상자는 여백 voxel 하나 안쪽이고, UV는 그 여백을 뺀 자리다. 0·255는 폭의 양 끝이다.
TEST(MeshDistanceFieldLayout_BorderBandAndUv) {
    const Box<double> bounds(Vec3d(0.0, 10.0, -5.0), Vec3d(120.0, 34.0, 5.0));
    const MeshDistanceFieldMipLayout layout = MeshDistanceFieldMipLayoutOf(bounds, 2, 1, 1);
    // 축마다 voxel 14·7·7, 여백을 빼면 12·5·5다.
    CHECK(Near(layout.voxelSize.x, 10.0) && Near(layout.voxelSize.y, 4.8) &&
          Near(layout.voxelSize.z, 2.0));
    CHECK(Near(layout.volume.min.x, -10.0) && Near(layout.volume.max.x, 130.0));
    CHECK(Near(layout.volume.min.y, 5.2) && Near(layout.volume.max.z, 7.0));
    CHECK(Near(layout.meshToVolumeScale, 1.0 / 60.0));
    const double band = 4.0 * Vec3d(10.0, 4.8, 2.0).Length();
    CHECK(Near(layout.maxDistance, band / 60.0));
    CHECK(Near(DecodeMeshDistance(0, layout), -layout.maxDistance));
    CHECK(Near(DecodeMeshDistance(255, layout), layout.maxDistance));

    // 상자 공간의 최소 모서리는 voxel 1, 최대 모서리는 끝에서 voxel 1이다.
    const Vec3d volumeExtent = bounds.HalfExtents() * layout.meshToVolumeScale;
    const Vec3d low = volumeExtent * -1.0 * layout.volumeToUvScale + layout.volumeToUvAdd;
    const Vec3d high = volumeExtent * layout.volumeToUvScale + layout.volumeToUvAdd;
    CHECK(Near(low.x, 1.0 / 14.0) && Near(low.y, 1.0 / 7.0) && Near(low.z, 1.0 / 7.0));
    CHECK(Near(high.x, 13.0 / 14.0) && Near(high.y, 6.0 / 7.0) && Near(high.z, 6.0 / 7.0));
}

TEST(MeshDistanceFieldValidation_ShapeViolations) {
    SystemAllocator allocator;
    StaticMeshDistanceField empty(allocator);
    CHECK(ValidateStaticMeshDistanceField(empty));
    const struct {
        void (*change)(StaticMeshDistanceField&) noexcept;
        uint32 index;
    } cases[] = {
        {[](StaticMeshDistanceField& field) noexcept { (void)field.mips.TryPopBack(); },
         MeshNoIndex},
        {[](StaticMeshDistanceField& field) noexcept { field.bounds.max.y = -20.0; }, MeshNoIndex},
        {[](StaticMeshDistanceField& field) noexcept { field.bounds = Box<double>::Empty(); },
         MeshNoIndex},
        {[](StaticMeshDistanceField& field) noexcept { field.mips[0].brickCountZ = 0; }, 0},
        {[](StaticMeshDistanceField& field) noexcept {
             field.mips[0].brickCountX = MeshDistanceFieldMaxBricks + 1;
         },
         0},
        {[](StaticMeshDistanceField& field) noexcept { field.mips[1].brickCountX = 3; }, 1},
        {[](StaticMeshDistanceField& field) noexcept { field.mips[2].brickCount = 2; }, 2},
        {[](StaticMeshDistanceField& field) noexcept { field.mips[1].data.rawBytes -= 1; }, 1},
        {[](StaticMeshDistanceField& field) noexcept { field.mips[0].data = {}; }, 0},
    };
    for (const auto& item : cases) {
        StaticMeshDistanceField field(allocator);
        REQUIRE(MakeField(field));
        REQUIRE(ValidateStaticMeshDistanceField(field));
        item.change(field);
        MeshDiagnostic failure;
        auto checked = ValidateStaticMeshDistanceField(field, &failure);
        REQUIRE(!checked);
        CHECK(checked.Error() == ErrorCode::CorruptData);
        CHECK(failure.issue == MeshIssue::RenderDistanceField && failure.index == item.index);
    }
}

// 칸의 brick 번호는 칸 순서대로 하나씩 늘어야 한다.
TEST(MeshDistanceFieldValidation_IndirectionOrder) {
    SystemAllocator allocator;
    constexpr uint32 Empty = MeshDistanceFieldEmptyBrick;
    const struct {
        uint32 cells[4];
        bool valid;
        uint64 cell;
    } cases[] = {{{0, 1, Empty, Empty}, true, 0},     {{Empty, 0, Empty, 1}, true, 0},
                 {{1, 0, Empty, Empty}, false, 0},    {{0, 0, Empty, Empty}, false, 1},
                 {{0, 2, Empty, Empty}, false, 1},    {{0, 1, 2, Empty}, false, 2},
                 {{0, Empty, Empty, Empty}, false, 4}};
    StaticMeshDistanceFieldMip mip;
    mip.brickCountX = 4;
    mip.brickCountY = 1;
    mip.brickCountZ = 1;
    mip.brickCount = 2;
    Array<uint8> bytes(allocator);
    REQUIRE(bytes.TryResize(static_cast<usize>(MeshDistanceFieldMipBytes(4, 2))));
    for (const auto& item : cases) {
        for (usize cell = 0; cell < 4; ++cell) {
            StoreLittleEndian<uint32>(bytes.Data() + cell * sizeof(uint32), item.cells[cell]);
        }

        MeshDiagnostic failure;
        auto checked = ValidateMeshDistanceFieldMipData(mip, 1, bytes.View(), &failure);
        CHECK(static_cast<bool>(checked) == item.valid);
        CHECK(item.valid || (failure.index == 1 && failure.count == item.cell));
    }

    CHECK(!ValidateMeshDistanceFieldMipData(mip, 0,
                                            Span<const uint8>(bytes.Data(), bytes.Size() - 1)));
}

} // namespace mesh_distance_field_tests_file
