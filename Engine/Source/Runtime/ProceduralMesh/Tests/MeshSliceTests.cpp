// 메시 하나를 자르는 계산의 시험이다(Docs/Design/DynamicMesh 4.5·4.8절).
#include "../Private/MeshSlice.h"
#include "../Private/SolidShapeChecks.h"

#include "SectionTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

using namespace rocks;

namespace mesh_slice_tests_file {
namespace {

using detail::MeshSliceInput;
using detail::MeshSlicePlan;
using procedural_mesh_test::AppendBox;
using procedural_mesh_test::OpenArea;
using procedural_mesh_test::SignedVolume;

constexpr double VolumeTolerance = 0.5;

bool Near(double value, double expected) noexcept {
    return math::Abs(value - expected) <= VolumeTolerance;
}

// 구간 0은 z ∈ [-50, 50], 구간 1은 [100, 140], 구간 2는 [-140, -100]인 상자이고 구간 3은 비었다.
// 볼록체도 같은 상자 셋이다.
struct SliceScene {
    explicit SliceScene(Allocator& allocator) noexcept : sections(allocator), convexes(allocator) {
        ready = AddBox(Vec3(0, 0, 0), Vec3(50, 50, 50), true) &&
                AddBox(Vec3(0, 0, 120), Vec3(20, 20, 20), false) &&
                AddBox(Vec3(0, 0, -120), Vec3(20, 20, 20), false) &&
                sections.TryPushBack(ProceduralMeshSection(allocator)).IsOk();
    }

    bool AddBox(const Vec3& center, const Vec3& half, bool collision) noexcept {
        Allocator& allocator = sections.GetAllocator();
        ProceduralMeshSection section(allocator);
        section.collisionEnabled = collision;
        ProceduralCollisionConvex convex(allocator);
        for (uint32 corner = 0; corner < 8; ++corner) {
            const Vec3 offset((corner & 1u) != 0 ? half.x : -half.x,
                              (corner & 2u) != 0 ? half.y : -half.y,
                              (corner & 4u) != 0 ? half.z : -half.z);
            if (!convex.points.TryPushBack(center + offset)) {
                return false;
            }
        }
        return AppendBox(center, half, false, section) &&
               sections.TryPushBack(Move(section)).IsOk() &&
               convexes.TryPushBack(Move(convex)).IsOk();
    }

    MeshSliceInput Input(ProceduralMeshCapOption cap, double height = 0.0) const noexcept {
        MeshSliceInput input;
        input.sections = sections.View();
        input.convexes = convexes.View();
        input.plane = Plane<double>(Vec3d(0, 0, 1), height);
        input.cap = cap;
        input.otherHalf = true;
        return input;
    }

    Array<ProceduralMeshSection> sections;
    Array<ProceduralCollisionConvex> convexes;
    bool ready = false;
};

double HeightRange(const ProceduralCollisionConvex& convex) noexcept {
    float low = convex.points[0].z;
    float high = low;
    for (const Vec3& point : convex.points) {
        low = math::Min(low, point.z);
        high = math::Max(high, point.z);
    }

    return static_cast<double>(high - low);
}

TEST(MeshSlice_CapInANewSection) {
    SystemAllocator allocator;
    SliceScene scene(allocator);
    REQUIRE(scene.ready);
    MeshSlicePlan plan(allocator);
    REQUIRE(PlanMeshSlice(scene.Input(ProceduralMeshCapOption::CreateNewSection), plan));
    CHECK(plan.changed && plan.addedCapSection && !plan.cap.IsIncomplete());

    // 남는 조각은 번호를 지키고 자른 면이 뒤에 붙는다.
    REQUIRE(plan.keptSections.Size() == 5);
    CHECK(plan.keptSections[1].vertices.Size() == scene.sections[1].vertices.Size());
    CHECK(plan.keptSections[2].vertices.IsEmpty() && plan.keptSections[3].vertices.IsEmpty());
    CHECK(plan.keptSections[4].collisionEnabled && plan.keptSections[4].visible);

    // 빠지는 조각은 빈 구간 없이 이어진다.
    REQUIRE(plan.otherSections.Size() == 3 && plan.otherSlots.Size() == 3);
    CHECK(plan.otherSlots[0] == 0 && plan.otherSlots[1] == 2);
    CHECK(plan.otherSlots[2] == MeshSlicePlan::CapSlot);
    CHECK(plan.otherSections[0].collisionEnabled && !plan.otherSections[1].collisionEnabled);

    // 자른 면까지 합치면 두 조각이 닫힌 반쪽이다.
    CHECK(Near(SignedVolume(plan.keptSections[0]) + SignedVolume(plan.keptSections[4]), 500000.0));
    CHECK(
        Near(SignedVolume(plan.otherSections[0]) + SignedVolume(plan.otherSections[2]), 500000.0));

    // 볼록체 0은 나뉘고 나머지는 한쪽으로 간다.
    REQUIRE(plan.keptConvexes.Size() == 2 && plan.otherConvexes.Size() == 2);
    CHECK(Near(HeightRange(plan.keptConvexes[0]), 50.0));
    CHECK(Near(HeightRange(plan.otherConvexes[0]), 50.0));
    CHECK(Near(HeightRange(plan.keptConvexes[1]), 40.0));
}

TEST(MeshSlice_CapInTheLastSection) {
    SystemAllocator allocator;
    SliceScene scene(allocator);
    REQUIRE(scene.ready);
    MeshSlicePlan plan(allocator);
    REQUIRE(PlanMeshSlice(scene.Input(ProceduralMeshCapOption::UseLastSection), plan));
    CHECK(!plan.addedCapSection);
    REQUIRE(plan.keptSections.Size() == 4 && plan.otherSections.Size() == 2);
    CHECK(!plan.keptSections[3].indices.IsEmpty());
    CHECK(plan.otherSlots[1] == 2);
    CHECK(plan.otherSections[1].vertices.Size() > scene.sections[2].vertices.Size());
    CHECK(Near(SignedVolume(plan.keptSections[0]) + SignedVolume(plan.keptSections[3]), 500000.0));
}

TEST(MeshSlice_WithoutCapOrOtherHalf) {
    SystemAllocator allocator;
    SliceScene scene(allocator);
    REQUIRE(scene.ready);
    MeshSlicePlan plan(allocator);
    MeshSliceInput input = scene.Input(ProceduralMeshCapOption::NoCap);
    input.otherHalf = false;
    REQUIRE(PlanMeshSlice(input, plan));
    CHECK(plan.changed && plan.keptSections.Size() == 4);
    CHECK(OpenArea(plan.keptSections[0]) > 1.0);
    CHECK(plan.otherSections.IsEmpty() && plan.otherConvexes.IsEmpty());
    CHECK(plan.keptConvexes.Size() == 2);
}

// 평면이 비껴가면 바뀌지 않았다고 알리고, 메시 전체를 뺄 수도 있다.
TEST(MeshSlice_PlanesOutsideTheMesh) {
    SystemAllocator allocator;
    SliceScene scene(allocator);
    REQUIRE(scene.ready);
    MeshSlicePlan below(allocator);
    REQUIRE(PlanMeshSlice(scene.Input(ProceduralMeshCapOption::CreateNewSection, -200.0), below));
    CHECK(!below.changed && !below.addedCapSection && below.otherSections.IsEmpty());

    MeshSlicePlan above(allocator);
    REQUIRE(PlanMeshSlice(scene.Input(ProceduralMeshCapOption::CreateNewSection, 200.0), above));
    CHECK(above.changed && !above.addedCapSection);
    CHECK(above.keptSections.Size() == 4 && above.keptConvexes.IsEmpty());
    CHECK(above.otherSections.Size() == 3 && above.otherConvexes.Size() == 3);
    for (const ProceduralMeshSection& section : above.keptSections) {
        CHECK(section.vertices.IsEmpty());
    }
}

// 남는 쪽의 끝에 닿기만 한 평면은 닿은 면을 떼어 내지 않는다. 조금이라도 파고들면 자른다.
TEST(MeshSlice_TouchingPlaneChangesNothing) {
    SystemAllocator allocator;
    SliceScene scene(allocator);
    REQUIRE(scene.ready);
    // 가장 아래 상자의 바닥이다.
    MeshSlicePlan touched(allocator);
    REQUIRE(PlanMeshSlice(scene.Input(ProceduralMeshCapOption::CreateNewSection, -140.0), touched));
    CHECK(!touched.changed && !touched.addedCapSection);
    CHECK(touched.otherSections.IsEmpty() && touched.otherConvexes.IsEmpty());

    MeshSlicePlan cut(allocator);
    REQUIRE(PlanMeshSlice(scene.Input(ProceduralMeshCapOption::CreateNewSection, -139.0), cut));
    CHECK(cut.changed && cut.addedCapSection);
}

// 평면이 면을 스치면 두께 없는 볼록체와 넓이 없는 구간을 조각으로 만들지 않는다.
TEST(MeshSlice_GrazingPlaneMakesNoFlatPieces) {
    SystemAllocator allocator;
    SliceScene scene(allocator);
    REQUIRE(scene.ready);
    for (double height = -200.0; height <= 200.0; height += 0.5) {
        MeshSlicePlan plan(allocator);
        REQUIRE(PlanMeshSlice(scene.Input(ProceduralMeshCapOption::NoCap, height), plan));
        for (const ProceduralCollisionConvex& convex : plan.keptConvexes) {
            CHECK(detail::IsSolidConvex(convex.points.View()));
        }
        for (const ProceduralCollisionConvex& convex : plan.otherConvexes) {
            CHECK(detail::IsSolidConvex(convex.points.View()));
        }
        for (const ProceduralMeshSection& section : plan.otherSections) {
            CHECK(detail::HasSurface(section));
        }
    }
}

// 온전하지 않은 구간과 볼록체는 남는 조각에 그대로 있다.
TEST(MeshSlice_LeavesBrokenValues) {
    SystemAllocator allocator;
    SliceScene scene(allocator);
    REQUIRE(scene.ready);
    scene.sections[2].indices[0] = 1000;
    scene.convexes[2].points[0].x = platform::PlatformMath::QuietNaN<float>();
    MeshSlicePlan plan(allocator);
    REQUIRE(PlanMeshSlice(scene.Input(ProceduralMeshCapOption::NoCap), plan));
    CHECK(plan.keptSections[2].indices.Size() == scene.sections[2].indices.Size());
    CHECK(plan.keptConvexes.Size() == 3 && plan.otherConvexes.Size() == 1);

    MeshSliceInput input = scene.Input(ProceduralMeshCapOption::NoCap);
    input.plane.normal = Vec3d(0, 0, 2);
    MeshSlicePlan refused(allocator);
    CHECK(PlanMeshSlice(input, refused).Error() == ErrorCode::InvalidArgument);
}

// 어느 할당이 실패해도 그 오류를 준다.
TEST(MeshSlice_ReportsAllocationFailures) {
    SystemAllocator allocator;
    SliceScene scene(allocator);
    REQUIRE(scene.ready);
    test::NFailAllocator failing(allocator);
    uint64 attempts = 0;
    {
        MeshSlicePlan plan(failing);
        REQUIRE(PlanMeshSlice(scene.Input(ProceduralMeshCapOption::CreateNewSection), plan));
        attempts = failing.Attempts();
    }

    CHECK(attempts > 0);
    for (uint64 attempt = 1; attempt <= attempts; ++attempt) {
        test::NFailAllocator once(allocator);
        once.FailOnAttempt(attempt);
        MeshSlicePlan plan(once);
        CHECK(PlanMeshSlice(scene.Input(ProceduralMeshCapOption::CreateNewSection), plan).Error() ==
              ErrorCode::OutOfMemory);
    }
}

} // namespace
} // namespace mesh_slice_tests_file
