#include <Core/Memory/SystemAllocator.h>
#include <Mesh/Common/MeshPolyteValidation.h>
#include <Mesh/Common/MeshUvDensity.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>

// 메시 Polyte 데이터의 로드 검증 시험이다(Docs/Design/Polyte 3.1절).
using namespace rocks;
namespace mesh_polyte_tests_file {
namespace {

constexpr usize Sections = 2;
constexpr uint64 PageBytes = 4096;

BulkDataRef Bulk(uint64 bytes) noexcept {
    BulkDataRef ref{};
    ref.bulkId = 1;
    ref.rawBytes = bytes;
    return ref;
}

// 루트 page 하나와 스트리밍 page 둘이다.
bool MakePolyte(MeshPolyte& polyte) noexcept {
    polyte.positionPrecision = 4;
    polyte.normalBits = 8;
    polyte.texCoordChannels = 1;
    polyte.sectionCount = Sections;
    polyte.rootPageCount = 1;
    polyte.partCount = 3;
    polyte.groupCount = 3;
    polyte.dependencyCount = 1;
    polyte.parentCount = 2;
    polyte.nodeCount = 1;
    polyte.hierarchyDepth = 1;
    polyte.clusterCount = 9;
    polyte.triangleCount = 1000;
    for (uint32 page = 0; page < 3; ++page) {
        if (!polyte.pages.TryPushBack(Bulk(PageBytes))) {
            return false;
        }
    }

    polyte.tables = Bulk(polyte.TableCounts().Words() * sizeof(uint32));
    return polyte.uvDensities.TryResize(Sections * MeshUvDensityChannels).IsOk();
}

} // namespace

TEST(MeshPolyte_ValidationViolations) {
    SystemAllocator allocator;
    MeshPolyte empty(allocator);
    CHECK(!empty.IsPresent() && ValidateMeshPolyte(empty, Sections, 0));
    const struct {
        void (*change)(MeshPolyte&) noexcept;
        uint32 index;
    } cases[] = {
        {[](MeshPolyte& polyte) noexcept { polyte.positionPrecision = 1000; }, MeshNoIndex},
        {[](MeshPolyte& polyte) noexcept { polyte.positionPrecision = -1000; }, MeshNoIndex},
        {[](MeshPolyte& polyte) noexcept { polyte.normalBits = 0; }, MeshNoIndex},
        {[](MeshPolyte& polyte) noexcept { polyte.tangentBits = 32; }, MeshNoIndex},
        {[](MeshPolyte& polyte) noexcept { polyte.texCoordChannels = 9; }, MeshNoIndex},
        {[](MeshPolyte& polyte) noexcept { polyte.sectionCount = 1; }, MeshNoIndex},
        {[](MeshPolyte& polyte) noexcept { polyte.rootPageCount = 0; }, MeshNoIndex},
        {[](MeshPolyte& polyte) noexcept { polyte.rootPageCount = 4; }, MeshNoIndex},
        {[](MeshPolyte& polyte) noexcept { polyte.hierarchyDepth = 2; }, MeshNoIndex},
        {[](MeshPolyte& polyte) noexcept { polyte.clusterCount = 2; }, MeshNoIndex},
        {[](MeshPolyte& polyte) noexcept { polyte.fallbackError = -1.0f; }, MeshNoIndex},
        {[](MeshPolyte& polyte) noexcept {
             polyte.fallbackError = platform::PlatformMath::QuietNaN<float>();
         },
         MeshNoIndex},
        // voxel의 수는 cluster ≤ brick ≤ voxel이고, voxel cluster가 없으면 모두 0이다.
        {[](MeshPolyte& polyte) noexcept {
             polyte.voxelClusterCount = 10;
             polyte.brickCount = 10;
             polyte.voxelCount = 10;
         },
         MeshNoIndex},
        {[](MeshPolyte& polyte) noexcept {
             polyte.voxelClusterCount = 2;
             polyte.brickCount = 1;
             polyte.voxelCount = 2;
         },
         MeshNoIndex},
        {[](MeshPolyte& polyte) noexcept {
             polyte.voxelClusterCount = 1;
             polyte.brickCount = 2;
             polyte.voxelCount = 1;
         },
         MeshNoIndex},
        {[](MeshPolyte& polyte) noexcept {
             polyte.brickCount = 1;
             polyte.voxelCount = 1;
         },
         MeshNoIndex},
        // 표의 크기가 수와 다르다.
        {[](MeshPolyte& polyte) noexcept { polyte.partCount = 4; }, MeshNoIndex},
        {[](MeshPolyte& polyte) noexcept { polyte.tables = BulkDataRef{}; }, MeshNoIndex},
        // UV 밀도는 섹션마다 넷이고 음수가 아닌 유한한 값이다.
        {[](MeshPolyte& polyte) noexcept { (void)polyte.uvDensities.TryPopBack(); }, MeshNoIndex},
        {[](MeshPolyte& polyte) noexcept { polyte.uvDensities[1] = -1.0f; }, MeshNoIndex},
        {[](MeshPolyte& polyte) noexcept {
             polyte.uvDensities[2] = platform::PlatformMath::QuietNaN<float>();
         },
         MeshNoIndex},
        // 정적 메시에는 본이 없다.
        {[](MeshPolyte& polyte) noexcept { polyte.boneCount = 1; }, MeshNoIndex},
        {[](MeshPolyte& polyte) noexcept {
             polyte.nodeBoneWordCount = 1;
             polyte.tables = Bulk(polyte.TableCounts().Words() * sizeof(uint32));
         },
         MeshNoIndex},
        // 루트 page는 스트리밍 page보다 작다.
        {[](MeshPolyte& polyte) noexcept { polyte.pages[0] = Bulk(65536); }, 0},
        {[](MeshPolyte& polyte) noexcept { polyte.pages[1] = Bulk(262144); }, 1},
        {[](MeshPolyte& polyte) noexcept { polyte.pages[2] = Bulk(PageBytes + 2); }, 2},
        {[](MeshPolyte& polyte) noexcept { polyte.pages[2] = BulkDataRef{}; }, 2},
    };
    for (const auto& item : cases) {
        MeshPolyte polyte(allocator);
        REQUIRE(MakePolyte(polyte));
        REQUIRE(ValidateMeshPolyte(polyte, Sections, 0));
        item.change(polyte);
        MeshDiagnostic failure;
        auto checked = ValidateMeshPolyte(polyte, Sections, 0, &failure);
        REQUIRE(!checked);
        CHECK(checked.Error() == ErrorCode::CorruptData);
        CHECK(failure.issue == MeshIssue::RenderPolyte && failure.index == item.index);
    }

    MeshPolyte polyte(allocator);
    REQUIRE(MakePolyte(polyte));
    CHECK(!polyte.HasVoxels());
    polyte.voxelClusterCount = 9;
    polyte.brickCount = 9;
    polyte.voxelCount = 9;
    CHECK(polyte.HasVoxels() && ValidateMeshPolyte(polyte, Sections, 0));
    polyte.Reset();
    CHECK(!polyte.IsPresent() && polyte.tables.IsEmpty() && polyte.clusterCount == 0);
    CHECK(polyte.uvDensities.IsEmpty());
}

// 스킨 메시는 LOD 0 boneMap의 크기와 본 수가 같고 노드의 본 목록이 표에 든다.
TEST(MeshPolyte_ValidatesBones) {
    constexpr usize Bones = 20;
    SystemAllocator allocator;
    MeshPolyte polyte(allocator);
    REQUIRE(MakePolyte(polyte));
    polyte.boneCount = Bones;
    CHECK(ValidateMeshPolyte(polyte, Sections, Bones));
    CHECK(!ValidateMeshPolyte(polyte, Sections, Bones - 1));
    CHECK(!ValidateMeshPolyte(polyte, Sections, 0));
    polyte.nodeBoneWordCount = 8;
    CHECK(!ValidateMeshPolyte(polyte, Sections, Bones));
    polyte.tables = Bulk(polyte.TableCounts().Words() * sizeof(uint32));
    CHECK(ValidateMeshPolyte(polyte, Sections, Bones));
    CHECK(polyte.TableCounts().bones == Bones && polyte.TableCounts().nodeBoneWords == 8);
}

} // namespace mesh_polyte_tests_file
