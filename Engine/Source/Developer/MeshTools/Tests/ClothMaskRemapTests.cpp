#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <MeshTools/Clothing/ClothMaskRemap.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 천 마스크 옮기기 시험이다(Docs/Design/MeshEditor 15.2절). 기대 값은 무게중심을 손으로 구한
// 것이다.
using namespace rocks;
namespace cloth_mask_remap_tests_file {

namespace {

constexpr Vec3 Up(0.0f, 0.0f, 1.0f);
constexpr Vec3 Corners[] = {Vec3(0.0f, 0.0f, 0.0f), Vec3(10.0f, 0.0f, 0.0f),
                            Vec3(0.0f, 10.0f, 0.0f)};
constexpr float CornerValues[] = {1.0f, 2.0f, 4.0f};

bool Near(float a, float b) noexcept {
    return math::Abs(a - b) <= 1.0e-4f;
}

// 삼각형 하나를 mesh에 더한다.
bool AddTriangle(ClothSimMesh& mesh, Span<const Vec3> corners, Span<const Vec3> normals) noexcept {
    bool made = true;
    for (usize corner = 0; corner < 3; ++corner) {
        made = made &&
               mesh.indices.TryPushBack(static_cast<uint32>(mesh.positions.Size())).IsOk() &&
               mesh.positions.TryPushBack(corners[corner]).IsOk() &&
               mesh.normals.TryPushBack(normals[corner]).IsOk();
    }

    return made;
}

bool AddFlatTriangle(ClothSimMesh& mesh, Span<const Vec3> corners) noexcept {
    constexpr Vec3 Flat[] = {Up, Up, Up};
    return AddTriangle(mesh, corners, Flat);
}

// source 값을 정점 points로 옮긴다. 실패하면 빈 배열이다.
Array<float> Remap(Allocator& allocator, const ClothSimMesh& source, Span<const float> values,
                   Span<const Vec3> points) noexcept {
    Array<float> out(allocator);
    ClothSimMesh target(allocator);
    Array<ClothMaskAnchor> anchors(allocator);
    if (!target.positions.TryAppend(points) || !FindClothMaskAnchors(target, source, anchors) ||
        !RemapClothMaskValues(anchors.View(), values, out)) {
        out.Clear();
    }

    return out;
}

} // namespace

// 꼭짓점은 그 값, 안쪽은 섞은 값이다. 법선 방향으로 떨어져 있어도 같다. 원본 밖은 자르지 않는다.
TEST(ClothMaskRemap_FlatTriangle) {
    SystemAllocator allocator;
    ClothSimMesh source(allocator);
    REQUIRE(AddFlatTriangle(source, Corners));
    const Vec3 points[] = {Corners[0],
                           Corners[1],
                           Corners[2],
                           Vec3(2.0f, 3.0f, 0.0f),
                           Vec3(2.0f, 3.0f, 5.0f),
                           Vec3(2.0f, 3.0f, -5.0f),
                           Vec3(-10.0f, 0.0f, 0.0f)};
    // (2, 3)의 비율은 (0.5, 0.2, 0.3)이고 (-10, 0)은 (2, -1, 0)이다.
    constexpr float Expected[] = {1.0f, 2.0f, 4.0f, 2.1f, 2.1f, 2.1f, 0.0f};
    const Array<float> moved = Remap(allocator, source, CornerValues, points);
    REQUIRE(moved.Size() == 7u);
    for (usize index = 0; index < moved.Size(); ++index) {
        CHECK(Near(moved[index], Expected[index]));
    }
}

// 비율은 원본 법선 방향으로 늘린 삼각형에서 구한다. 높이 5의 삼각형은 변이 15라 (3, 3)의 비율이
// (0.6, 0.2, 0.2)다(평면에 내린 비율은 (0.4, 0.3, 0.3)).
TEST(ClothMaskRemap_UsesSourceNormals) {
    SystemAllocator allocator;
    constexpr Vec3 Flared[] = {Up, Vec3(1.0f, 0.0f, 1.0f), Vec3(0.0f, 1.0f, 1.0f)};
    ClothSimMesh source(allocator);
    REQUIRE(AddTriangle(source, Corners, Flared));
    const Vec3 points[] = {Vec3(3.0f, 3.0f, 5.0f)};
    const Array<float> moved = Remap(allocator, source, CornerValues, points);
    REQUIRE(moved.Size() == 1u);
    CHECK(Near(moved[0], 1.8f));
}

// 정점마다 가장 가까운 삼각형을 읽는다. 번호는 원본 정점의 것이다.
TEST(ClothMaskRemap_ClosestTriangle) {
    SystemAllocator allocator;
    constexpr Vec3 Away[] = {Vec3(100.0f, 0.0f, 0.0f), Vec3(110.0f, 0.0f, 0.0f),
                             Vec3(100.0f, 10.0f, 0.0f)};
    ClothSimMesh source(allocator);
    REQUIRE(AddFlatTriangle(source, Corners) && AddFlatTriangle(source, Away));
    ClothSimMesh target(allocator);
    REQUIRE(target.positions.TryPushBack(Vec3(102.0f, 2.0f, 1.0f)));
    REQUIRE(target.positions.TryPushBack(Vec3(2.0f, 2.0f, 1.0f)));
    Array<ClothMaskAnchor> anchors(allocator);
    REQUIRE(FindClothMaskAnchors(target, source, anchors));
    REQUIRE(anchors.Size() == 2u);
    CHECK(anchors[0].vertices[0] == 3u && anchors[0].vertices[1] == 4u &&
          anchors[0].vertices[2] == 5u);
    CHECK(anchors[1].vertices[0] == 0u && anchors[1].vertices[1] == 1u &&
          anchors[1].vertices[2] == 2u);
    CHECK(Near(anchors[0].weights.x, 0.6f) && Near(anchors[0].weights.y, 0.2f) &&
          Near(anchors[0].weights.z, 0.2f));

    // 대상 정점이 없으면 빈다. 앞선 내용은 지운다.
    target.positions.Clear();
    REQUIRE(FindClothMaskAnchors(target, source, anchors));
    CHECK(anchors.IsEmpty());
}

// 비율 하나가 1이면 다른 비율과 상관없이 그 정점 값이다. 앞 꼭짓점부터 본다.
TEST(ClothMaskRemap_WholeWeight) {
    SystemAllocator allocator;
    const ClothMaskAnchor anchors[] = {{{0, 1, 2}, Vec3(1.0f, 1.0f, 0.5f)},
                                       {{0, 1, 2}, Vec3(0.5f, 1.0f, 1.0f)},
                                       {{0, 1, 2}, Vec3(0.5f, 0.5f, 1.0f)},
                                       {{2, 2, 0}, Vec3(0.5f, 0.25f, 0.25f)}};
    Array<float> moved(allocator);
    REQUIRE(RemapClothMaskValues(anchors, CornerValues, moved));
    REQUIRE(moved.Size() == 4u);
    CHECK(moved[0] == 1.0f && moved[1] == 2.0f && moved[2] == 4.0f);
    CHECK(Near(moved[3], 3.25f));
}

// 옮길 수 없는 원본과 값은 거부한다.
TEST(ClothMaskRemap_Rejects) {
    SystemAllocator allocator;
    const float notFinite = platform::PlatformMath::Infinity<float>();
    ClothSimMesh target(allocator);
    REQUIRE(target.positions.TryPushBack(Vec3(1.0f, 1.0f, 0.0f)));
    Array<ClothMaskAnchor> anchors(allocator);
    ClothSimMesh source(allocator);
    CHECK(FindClothMaskAnchors(target, source, anchors).Error() == ErrorCode::InvalidArgument);
    REQUIRE(AddFlatTriangle(source, Corners));
    REQUIRE(FindClothMaskAnchors(target, source, anchors));

    source.indices[2] = 3;
    CHECK(FindClothMaskAnchors(target, source, anchors).Error() == ErrorCode::InvalidArgument);
    source.indices[2] = 2;
    REQUIRE(source.indices.TryPushBack(0));
    CHECK(FindClothMaskAnchors(target, source, anchors).Error() == ErrorCode::InvalidArgument);
    (void)source.indices.TryPopBack();
    source.normals[1].x = notFinite;
    CHECK(FindClothMaskAnchors(target, source, anchors).Error() == ErrorCode::InvalidArgument);
    source.normals[1] = Up;
    source.positions[1].x = notFinite;
    CHECK(FindClothMaskAnchors(target, source, anchors).Error() == ErrorCode::InvalidArgument);
    source.positions[1] = Corners[1];
    target.positions[0].y = notFinite;
    CHECK(FindClothMaskAnchors(target, source, anchors).Error() == ErrorCode::InvalidArgument);
    target.positions[0].y = 1.0f;
    (void)source.normals.TryPopBack();
    CHECK(FindClothMaskAnchors(target, source, anchors).Error() == ErrorCode::InvalidArgument);
    REQUIRE(source.normals.TryPushBack(Up));

    REQUIRE(FindClothMaskAnchors(target, source, anchors));
    Array<float> moved(allocator);
    CHECK(RemapClothMaskValues(anchors.View(), Span<const float>(CornerValues, 2), moved).Error() ==
          ErrorCode::InvalidArgument);
    const float broken[] = {1.0f, notFinite, 4.0f};
    CHECK(RemapClothMaskValues(anchors.View(), broken, moved).Error() ==
          ErrorCode::InvalidArgument);
}

// 어느 할당이 실패해도 OutOfMemory다.
TEST(ClothMaskRemap_AllocationFailures) {
    SystemAllocator backing;
    test::NFailAllocator allocator(backing);
    ClothSimMesh source(backing);
    REQUIRE(AddFlatTriangle(source, Corners));
    ClothSimMesh target(backing);
    REQUIRE(target.positions.TryPushBack(Vec3(2.0f, 3.0f, 0.0f)));
    bool done = false;
    uint64 attempt = 1;
    for (; !done && attempt < 100; ++attempt) {
        allocator.FailOnAttempt(attempt);
        Array<ClothMaskAnchor> anchors(allocator);
        Array<float> values(allocator);
        auto moved = FindClothMaskAnchors(target, source, anchors);
        if (moved) {
            moved = RemapClothMaskValues(anchors.View(), CornerValues, values);
        }

        done = moved.IsOk();
        CHECK(done ? values.Size() == 1u && Near(values[0], 2.1f)
                   : moved.Error() == ErrorCode::OutOfMemory);
        allocator.DisableFailure();
    }

    CHECK(done && attempt > 3);
}

} // namespace cloth_mask_remap_tests_file
