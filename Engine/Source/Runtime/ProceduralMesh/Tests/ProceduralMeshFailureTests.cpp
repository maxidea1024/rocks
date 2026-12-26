#include "SectionTestSupport.h"

#include <Core/Memory/SystemAllocator.h>
#include <ProceduralMesh/ConvexSlice.h>
#include <ProceduralMesh/MeshTangents.h>
#include <ProceduralMesh/ProceduralSectionBuild.h>
#include <ProceduralMesh/ProceduralShapes.h>
#include <ProceduralMesh/SectionSlice.h>
#include <ProceduralMesh/SliceCap.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 계산 함수의 할당을 차례로 실패시켜 출력 규칙을 보는 시험이다(Docs/Design/DynamicMesh 3.7절).
// 누수는 SystemAllocator가 끝날 때 잡는다.
using namespace rocks;
namespace procedural_mesh_failure_tests_file {
namespace {

using procedural_mesh_test::AppendBox;

const Plane<double> Ground(Vec3d(0.0, 0.0, 1.0), 0.0);

// run을 할당 실패 없이 끝날 때까지 되풀이한다. run은 실패하면 출력 규칙을 스스로 검사하고 false를
// 돌려준다. 성공할 때까지의 실패 수를 돌려준다.
template <typename Run>
usize FailEveryAllocation(test::NFailAllocator& allocator, Run&& run) noexcept {
    constexpr usize AttemptLimit = 1000;
    for (usize attempt = 1; attempt < AttemptLimit; ++attempt) {
        allocator.FailOnAttempt(attempt);
        const Result<void> result = run();
        const bool failed = allocator.Attempts() >= attempt;
        allocator.DisableFailure();
        if (!failed) {
            CHECK(result);
            return attempt - 1;
        }

        CHECK(!result);
        CHECK(result.Error() == ErrorCode::OutOfMemory);
    }

    CHECK(false);
    return 0;
}

} // namespace

TEST(ProceduralMeshFailure_ShapesClearTheOutput) {
    SystemAllocator system;
    test::NFailAllocator failing(system);
    CHECK(FailEveryAllocation(failing, [&]() noexcept -> Result<void> {
              ProceduralMeshGeometry out(failing);
              auto made = GenerateBoxMesh(Vec3(1.0f, 1.0f, 1.0f), out);
              CHECK(made.IsOk() == !out.positions.IsEmpty());
              CHECK(made.IsOk() == !out.indices.IsEmpty());
              return made;
          }) > 0);
    CHECK(FailEveryAllocation(failing, [&]() noexcept -> Result<void> {
              ProceduralMeshGeometry out(failing);
              auto made = CreateGridSplit(4, 4, 1.0f, out);
              CHECK(made.IsOk() == !out.positions.IsEmpty());
              return made;
          }) > 0);
    CHECK(FailEveryAllocation(failing, [&]() noexcept -> Result<void> {
              Array<uint32> out(failing);
              auto made = CreateGridTriangles(4, 4, true, out);
              CHECK(made.IsOk() == !out.IsEmpty());
              return made;
          }) > 0);
}

TEST(ProceduralMeshFailure_BuildKeepsTheSection) {
    SystemAllocator system;
    test::NFailAllocator failing(system);
    ProceduralMeshGeometry box(system);
    REQUIRE(GenerateBoxMesh(Vec3(1.0f, 1.0f, 1.0f), box));
    ProceduralMeshStreams streams;
    streams.positions = box.positions.View();
    CHECK(FailEveryAllocation(failing, [&]() noexcept -> Result<void> {
              ProceduralMeshSection out(failing);
              usize dropped = 5;
              auto made = BuildProceduralSection(streams, box.indices.View(), out, dropped);
              CHECK(made.IsOk() == !out.vertices.IsEmpty());
              CHECK(made.IsOk() == !out.indices.IsEmpty());
              CHECK(made.IsOk() == (dropped == 0));
              return made;
          }) > 0);
}

TEST(ProceduralMeshFailure_TangentsKeepTheOutput) {
    SystemAllocator system;
    test::NFailAllocator failing(system);
    ProceduralMeshGeometry box(system);
    REQUIRE(GenerateBoxMesh(Vec3(1.0f, 1.0f, 1.0f), box));
    CHECK(FailEveryAllocation(failing, [&]() noexcept -> Result<void> {
              Array<Vec3> normals(failing);
              Array<ProceduralMeshTangent> tangents(failing);
              auto made = CalculateMeshTangents(box.positions.View(), box.indices.View(),
                                                box.uvs.View(), normals, tangents);
              CHECK(made.IsOk() == !normals.IsEmpty());
              CHECK(made.IsOk() == !tangents.IsEmpty());
              return made;
          }) > 0);
}

TEST(ProceduralMeshFailure_SliceKeepsEveryOutput) {
    SystemAllocator system;
    test::NFailAllocator failing(system);
    ProceduralMeshSection tube(system);
    REQUIRE(AppendBox(Vec3(), Vec3(50.0f, 50.0f, 50.0f), false, tube));
    REQUIRE(AppendBox(Vec3(), Vec3(20.0f, 30.0f, 40.0f), true, tube));
    CHECK(FailEveryAllocation(failing, [&]() noexcept -> Result<void> {
              ProceduralMeshSection kept(failing);
              ProceduralMeshSection other(failing);
              Array<SectionSliceEdge> edges(failing);
              auto sliced = SliceSection(tube, Ground, kept, &other, edges);
              CHECK(sliced.IsOk() == !kept.vertices.IsEmpty());
              CHECK(sliced.IsOk() == !other.vertices.IsEmpty());
              CHECK(sliced.IsOk() == !edges.IsEmpty());
              return sliced;
          }) > 0);

    ProceduralMeshSection kept(system);
    Array<SectionSliceEdge> edges(system);
    REQUIRE(SliceSection(tube, Ground, kept, nullptr, edges));
    CHECK(FailEveryAllocation(failing, [&]() noexcept -> Result<void> {
              ProceduralMeshSection section(failing);
              SliceCapReport report;
              auto capped = AppendSliceCap(edges.View(), Ground, section, report);
              CHECK(capped.IsOk() == !section.vertices.IsEmpty());
              CHECK(capped.IsOk() == !section.indices.IsEmpty());
              CHECK(capped.IsOk() == (report.polygons == 1));
              return capped;
          }) > 0);
    CHECK(FailEveryAllocation(failing, [&]() noexcept -> Result<void> {
              ProceduralMeshSection section(failing);
              auto capped = AppendFlippedCap(kept, 0, 0, section);
              CHECK(capped.IsOk() == !section.vertices.IsEmpty());
              return capped;
          }) > 0);
}

TEST(ProceduralMeshFailure_ConvexSliceKeepsTheOutput) {
    SystemAllocator system;
    test::NFailAllocator failing(system);
    ProceduralMeshGeometry box(system);
    REQUIRE(GenerateBoxMesh(Vec3(10.0f, 10.0f, 10.0f), box));
    CHECK(FailEveryAllocation(failing, [&]() noexcept -> Result<void> {
              Array<Vec3> out(failing);
              auto sliced = SliceConvexPoints(box.positions.View(), Ground, out);
              CHECK(sliced.IsOk() == !out.IsEmpty());
              return sliced;
          }) > 0);
}

} // namespace procedural_mesh_failure_tests_file
