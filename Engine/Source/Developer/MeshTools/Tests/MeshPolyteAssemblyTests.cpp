#include "AssemblyPartTestSupport.h"

#include "../Private/MeshPolyteAssembly.h"

#include <Core/Memory/SystemAllocator.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 정적 조립 메시의 빌드 시험이다(Docs/Design/Polyte 11.3절·11.7절): 삼각형의 상한, 틀린 입력, 할당
// 실패. 쿠킹까지 거친 결과는 StaticMeshCookAssemblyTests.cpp가 본다.
using namespace rocks;
using namespace rocks::mesh_cook;

namespace mesh_polyte_assembly_tests_file {

namespace {

namespace part = rocks::assembly_part_test;

constexpr uint32 Places = 6;

// 부품 하나를 여섯 번 놓은 것이다. 바탕도 같은 모양이고 원점에 있다.
struct Scene {
    Scene() noexcept : base(allocator), shape(allocator) {
        ready = part::MakePart(base, 1, false) && part::MakePart(shape, 1, false);
        parts[0] = MeshAssemblyPartShape{&shape, Span<const uint32>(slots)};
        for (uint32 place = 0; place < Places; ++place) {
            attachments[place].part = 0;
            attachments[place].transform.origin =
                Vec3(part::PartSize * 2.0f * static_cast<float>(place + 1), 0.0f, 0.0f);
        }
    }

    MeshAssemblyShapeInput Input() const noexcept {
        MeshAssemblyShapeInput input;
        input.mesh = &base;
        input.parts = parts;
        input.attachments = attachments;
        return input;
    }

    SystemAllocator allocator;
    StaticMeshBuildResult base;
    StaticMeshBuildResult shape;
    uint32 slots[2] = {0, 5};
    MeshAssemblyPartShape parts[1];
    PolyteAttachment attachments[Places];
    bool ready = false;
};

uint32 Triangles(const StaticMeshBuildResult& mesh) noexcept {
    return static_cast<uint32>(mesh.indices.Size() / 3);
}

template <class T>
bool Same(const Array<T>& a, const Array<T>& b) noexcept {
    return a.Size() == b.Size() && platform::MemoryEquals(a.Data(), b.Data(), a.Size() * sizeof(T));
}

bool SameShape(const StaticMeshBuildResult& a, const StaticMeshBuildResult& b) noexcept {
    return Same(a.positions, b.positions) && Same(a.normals, b.normals) &&
           Same(a.texCoords, b.texCoords) && Same(a.indices, b.indices);
}

} // namespace

// 상한이 넉넉하면 설정대로이고, 모자라면 대체 메시와 펼친 메시가 모두 상한 가까이에서 멈춘다.
TEST(MeshPolyteAssembly_LimitsTheTriangles) {
    Scene scene;
    REQUIRE(scene.ready);
    constexpr uint32 Whole = part::PartTriangles * (Places + 1);
    MeshPolyteBuild built(scene.allocator);
    StaticMeshBuildResult expanded(scene.allocator);
    MeshAssemblyShapeInput input = scene.Input();
    const VirtualGeometrySettings settings = part::PercentSettings(1.0f);
    REQUIRE(BuildAssemblyMeshPolyte(input, settings, nullptr, nullptr, built, expanded));
    REQUIRE(built.issue == PolyteCookIssue::None && built.hasFallback);
    CHECK(built.leafTriangles == Whole);
    CHECK(built.limitedFallbackTriangles == 0);
    CHECK(Triangles(built.fallback) == Whole && built.fallbackError == 0.0f);
    const uint32 loose = Triangles(expanded);
    CHECK(loose <= Whole);
    const StaticMeshBuildResult whole = Move(expanded);

    constexpr uint32 Limit = 1000;
    input.maxTriangles = Limit;
    expanded = StaticMeshBuildResult(scene.allocator);
    REQUIRE(BuildAssemblyMeshPolyte(input, settings, nullptr, nullptr, built, expanded));
    REQUIRE(built.issue == PolyteCookIssue::None && built.hasFallback);
    // 계층은 상한과 상관없이 원본을 모두 담는다.
    CHECK(built.leafTriangles == Whole);
    CHECK(Triangles(built.fallback) <= Limit && Triangles(built.fallback) > Limit / 2);
    CHECK(built.limitedFallbackTriangles == Triangles(built.fallback));
    CHECK(built.fallbackError > 0.0f);
    // 펼친 메시는 cluster 단위로 멈추므로 조금 넘을 수 있다.
    CHECK(Triangles(expanded) < loose && Triangles(expanded) < Limit * 2);
    CHECK(expanded.maxDeviation >= whole.maxDeviation);
    // 상자는 줄이기 전의 것이다.
    CHECK(expanded.bounds.boxMin == whole.bounds.boxMin);
    CHECK(expanded.bounds.boxMax == whole.bounds.boxMax);
    CHECK(expanded.bounds.sphereRadius == whole.bounds.sphereRadius);

    // 설정이 이미 상한보다 더 줄이면 상한이 정한 것이 아니다.
    REQUIRE(BuildAssemblyMeshPolyte(input, part::PercentSettings(0.05f), nullptr, nullptr, built,
                                    expanded));
    CHECK(Triangles(built.fallback) <= Whole / 20 + 1);
    CHECK(built.limitedFallbackTriangles == 0);
}

// 오차를 목표로 줄인 결과가 이미 상한 아래면 상한이 정한 것이 아니다.
TEST(MeshPolyteAssembly_ErrorTargetsAreNotLimited) {
    Scene scene;
    REQUIRE(scene.ready);
    constexpr uint32 Whole = part::PartTriangles * (Places + 1);
    VirtualGeometrySettings settings;
    settings.enabled = true;
    settings.fallbackTarget = VirtualGeometryFallbackTarget::RelativeError;
    settings.fallbackRelativeError = 1.0f;
    MeshPolyteBuild built(scene.allocator);
    StaticMeshBuildResult expanded(scene.allocator);
    MeshAssemblyShapeInput input = scene.Input();
    REQUIRE(BuildAssemblyMeshPolyte(input, settings, nullptr, nullptr, built, expanded));
    REQUIRE(built.issue == PolyteCookIssue::None && built.hasFallback);
    const uint32 wanted = Triangles(built.fallback);
    REQUIRE(wanted != 0 && wanted + 2 < Whole);
    CHECK(built.limitedFallbackTriangles == 0);

    // 상한은 원본보다 작지만 오차가 정한 수보다 크다.
    input.maxTriangles = (wanted + Whole) / 2;
    REQUIRE(BuildAssemblyMeshPolyte(input, settings, nullptr, nullptr, built, expanded));
    CHECK(Triangles(built.fallback) == wanted);
    CHECK(built.limitedFallbackTriangles == 0);

    // 오차가 정한 수보다 작은 상한은 알린다.
    input.maxTriangles = wanted / 2;
    REQUIRE(BuildAssemblyMeshPolyte(input, settings, nullptr, nullptr, built, expanded));
    CHECK(Triangles(built.fallback) <= wanted / 2);
    CHECK(built.limitedFallbackTriangles == Triangles(built.fallback));
}

// voxel은 계층에만 쓴다. 대체 메시와 펼친 메시는 넓이를 지키는 삼각형 계층의 것과 같다.
TEST(MeshPolyteAssembly_VoxelsStayInTheHierarchy) {
    Scene scene;
    REQUIRE(scene.ready);
    MeshAssemblyShapeInput input = scene.Input();
    input.maxTriangles = 200;
    VirtualGeometrySettings settings = part::PercentSettings(0.01f);
    settings.shapePreservation = VirtualGeometryShapePreservation::PreserveArea;
    MeshPolyteBuild triangles(scene.allocator);
    StaticMeshBuildResult trianglesExpanded(scene.allocator);
    REQUIRE(
        BuildAssemblyMeshPolyte(input, settings, nullptr, nullptr, triangles, trianglesExpanded));
    REQUIRE(triangles.issue == PolyteCookIssue::None && triangles.hasFallback);

    settings.shapePreservation = VirtualGeometryShapePreservation::Voxelize;
    settings.numRays = 1;
    MeshPolyteBuild voxels(scene.allocator);
    StaticMeshBuildResult voxelsExpanded(scene.allocator);
    REQUIRE(BuildAssemblyMeshPolyte(input, settings, nullptr, nullptr, voxels, voxelsExpanded));
    REQUIRE(voxels.issue == PolyteCookIssue::None && voxels.hasFallback);
    CHECK(SameShape(voxels.fallback, triangles.fallback));
    CHECK(voxels.fallbackError == triangles.fallbackError);
    CHECK(SameShape(voxelsExpanded, trianglesExpanded));
}

TEST(MeshPolyteAssembly_RejectsWrongInput) {
    Scene scene;
    REQUIRE(scene.ready);
    const auto rejects = [&](const MeshAssemblyShapeInput& input,
                             const VirtualGeometrySettings& settings) noexcept {
        MeshPolyteBuild built(scene.allocator);
        StaticMeshBuildResult expanded(scene.allocator);
        auto done = BuildAssemblyMeshPolyte(input, settings, nullptr, nullptr, built, expanded);
        return !done && done.Error() == ErrorCode::InvalidArgument && expanded.indices.IsEmpty();
    };
    const VirtualGeometrySettings settings = part::PercentSettings(1.0f);
    scene.attachments[2].part = 1;
    CHECK(rejects(scene.Input(), settings));
    scene.attachments[2].part = 0;
    scene.attachments[3].transform.origin.x = platform::PlatformMath::Infinity<float>();
    CHECK(rejects(scene.Input(), settings));
    scene.attachments[3].transform.origin.x = 0.0f;
    VirtualGeometrySettings voxels = settings;
    voxels.shapePreservation = VirtualGeometryShapePreservation::Voxelize;
    voxels.numRays = -1;
    CHECK(rejects(scene.Input(), voxels));
    CHECK(!rejects(scene.Input(), settings));
}

// 할당이 몇 번째에 실패해도 OutOfMemory이고, 뒤이어 같은 자리에서 다시 만들면 같은 결과다.
TEST(MeshPolyteAssembly_ReportsFailedAllocations) {
    Scene scene;
    REQUIRE(scene.ready);
    MeshAssemblyShapeInput input = scene.Input();
    input.attachments = Span<const PolyteAttachment>(scene.attachments, 2);
    const VirtualGeometrySettings settings = part::PercentSettings(0.5f);
    MeshPolyteBuild expected(scene.allocator);
    StaticMeshBuildResult expectedShape(scene.allocator);
    REQUIRE(BuildAssemblyMeshPolyte(input, settings, nullptr, nullptr, expected, expectedShape));
    SystemAllocator system;
    test::NFailAllocator failing(system);
    failing.DisableFailure();
    MeshPolyteBuild built(failing);
    StaticMeshBuildResult expanded(failing);
    REQUIRE(BuildAssemblyMeshPolyte(input, settings, nullptr, nullptr, built, expanded));
    const uint64 attempts = failing.Attempts();
    REQUIRE(attempts > 100);
    for (uint64 attempt = 1; attempt <= attempts; attempt += attempt < 40 ? 1 : 1 + attempts / 97) {
        failing.FailOnAttempt(attempt);
        auto done = BuildAssemblyMeshPolyte(input, settings, nullptr, nullptr, built, expanded);
        failing.DisableFailure();
        CHECK(!done && done.Error() == ErrorCode::OutOfMemory);
    }

    REQUIRE(BuildAssemblyMeshPolyte(input, settings, nullptr, nullptr, built, expanded));
    CHECK(SameShape(built.fallback, expected.fallback) && SameShape(expanded, expectedShape));
    CHECK(Same(built.encoded.pageWords, expected.encoded.pageWords));
}

} // namespace mesh_polyte_assembly_tests_file
