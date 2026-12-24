#include <Core/Memory/SystemAllocator.h>
#include <Mesh/StaticMesh/StaticMeshPolyteValidation.h>
#include <TestSupport/Test.h>

// 정적 메시 Polyte 데이터의 로드 검증 시험이다(Docs/Design/Polyte 3.1절).
using namespace rocks;
namespace static_mesh_polyte_tests_file {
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
bool MakePolyte(StaticMeshPolyte& polyte) noexcept {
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
    return true;
}

} // namespace

TEST(StaticMeshPolyte_ValidationViolations) {
    SystemAllocator allocator;
    StaticMeshPolyte empty(allocator);
    CHECK(!empty.IsPresent() && ValidateStaticMeshPolyte(empty, Sections));
    const struct {
        void (*change)(StaticMeshPolyte&) noexcept;
        uint32 index;
    } cases[] = {
        {[](StaticMeshPolyte& polyte) noexcept { polyte.positionPrecision = 1000; }, MeshNoIndex},
        {[](StaticMeshPolyte& polyte) noexcept { polyte.positionPrecision = -1000; }, MeshNoIndex},
        {[](StaticMeshPolyte& polyte) noexcept { polyte.normalBits = 0; }, MeshNoIndex},
        {[](StaticMeshPolyte& polyte) noexcept { polyte.tangentBits = 32; }, MeshNoIndex},
        {[](StaticMeshPolyte& polyte) noexcept { polyte.texCoordChannels = 5; }, MeshNoIndex},
        {[](StaticMeshPolyte& polyte) noexcept { polyte.sectionCount = 1; }, MeshNoIndex},
        {[](StaticMeshPolyte& polyte) noexcept { polyte.rootPageCount = 0; }, MeshNoIndex},
        {[](StaticMeshPolyte& polyte) noexcept { polyte.rootPageCount = 4; }, MeshNoIndex},
        {[](StaticMeshPolyte& polyte) noexcept { polyte.hierarchyDepth = 2; }, MeshNoIndex},
        {[](StaticMeshPolyte& polyte) noexcept { polyte.clusterCount = 2; }, MeshNoIndex},
        // 표의 크기가 수와 다르다.
        {[](StaticMeshPolyte& polyte) noexcept { polyte.partCount = 4; }, MeshNoIndex},
        {[](StaticMeshPolyte& polyte) noexcept { polyte.tables = BulkDataRef{}; }, MeshNoIndex},
        // 루트 page는 스트리밍 page보다 작다.
        {[](StaticMeshPolyte& polyte) noexcept { polyte.pages[0] = Bulk(65536); }, 0},
        {[](StaticMeshPolyte& polyte) noexcept { polyte.pages[1] = Bulk(262144); }, 1},
        {[](StaticMeshPolyte& polyte) noexcept { polyte.pages[2] = Bulk(PageBytes + 2); }, 2},
        {[](StaticMeshPolyte& polyte) noexcept { polyte.pages[2] = BulkDataRef{}; }, 2},
    };
    for (const auto& item : cases) {
        StaticMeshPolyte polyte(allocator);
        REQUIRE(MakePolyte(polyte));
        REQUIRE(ValidateStaticMeshPolyte(polyte, Sections));
        item.change(polyte);
        MeshDiagnostic failure;
        auto checked = ValidateStaticMeshPolyte(polyte, Sections, &failure);
        REQUIRE(!checked);
        CHECK(checked.Error() == ErrorCode::CorruptData);
        CHECK(failure.issue == MeshIssue::RenderPolyte && failure.index == item.index);
    }

    StaticMeshPolyte polyte(allocator);
    REQUIRE(MakePolyte(polyte));
    polyte.Reset();
    CHECK(!polyte.IsPresent() && polyte.tables.IsEmpty() && polyte.clusterCount == 0);
}

} // namespace static_mesh_polyte_tests_file
