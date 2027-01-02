#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>
#include <UiCore/DrawBatch.h>
#include <UiCore/PaintList.h>

// 점마다 색과 uv를 가진 삼각형과 섞는 방법의 기록이다(Docs/Design/ScreenCanvas 5.3절). 정점과
// 명령의 값만 본다. 화소는 UiDemo의 픽셀 검사가 본다.

namespace rocks::ui {

namespace {

const UiTextureId MeshTexture{7, 1};
const UiMaterialId MeshMaterial{3, 1};

Geometry MeshPlace(float scale) noexcept {
    return Geometry::Root({100, 100}, {scale, 0, 0, scale, 5, 6});
}

bool NearPoint(Vec2 a, Vec2 b) noexcept {
    return math::Abs(a.x - b.x) < 1.0e-4f && math::Abs(a.y - b.y) < 1.0e-4f;
}

} // namespace

TEST(UiCore_MeshKeepsPointColorsAndUvs) {
    SystemAllocator allocator;
    PaintList list(allocator);
    const PaintPoint points[] = {{.position = {0, 0}, .color = {1, 0, 0, 1}, .uv = {0, 0}},
                                 {.position = {10, 0}, .color = {0, 1, 0, 1}, .uv = {1, 0}},
                                 {.position = {0, 20}, .color = {0, 0, 1, 0.5f}, .uv = {0, 1}}};
    REQUIRE(list.TryAddMesh(MeshPlace(2), points,
                            {.resource = MeshTexture, .color = {1, 1, 1, 0.5f}}, 0));
    DrawBatch batch(allocator);
    REQUIRE(batch.Build(list));
    REQUIRE(batch.Commands().Size() == 1);
    CHECK((batch.Commands()[0].resource == MeshTexture && batch.Commands()[0].indexCount == 3));
    REQUIRE(batch.Vertices().Size() == 3);
    for (usize i = 0; i < 3; ++i) {
        const DrawVertex& vertex = batch.Vertices()[i];
        CHECK(NearPoint(vertex.position, points[i].position * 2.0f + Vec2(5, 6)));
        CHECK(vertex.uv == points[i].uv);
        CHECK(vertex.color == points[i].color * LinearColor(1, 1, 1, 0.5f));
    }
}

// 머티리얼 삼각형의 로컬 uv는 점의 uv이고, 픽셀 크기는 모든 점을 감싼 상자다.
TEST(UiCore_MaterialMeshUsesPointUvs) {
    SystemAllocator allocator;
    PaintList list(allocator);
    const PaintPoint points[] = {{.position = {10, 10}, .uv = {0.25f, 0.5f}},
                                 {.position = {30, 10}, .uv = {1, 0}},
                                 {.position = {10, 50}, .uv = {0, 1}}};
    REQUIRE(list.TryAddMesh(MeshPlace(2), points, {.material = MeshMaterial}, 0));
    DrawBatch batch(allocator);
    REQUIRE(batch.Build(list));
    REQUIRE((batch.Commands().Size() == 1 && batch.Vertices().Size() == 3));
    CHECK(batch.Commands()[0].material == MeshMaterial);
    for (usize i = 0; i < 3; ++i) {
        const Vec4 material = batch.Vertices()[i].material;
        CHECK(NearPoint({material.x, material.y}, points[i].uv));
        CHECK(NearPoint({material.z, material.w}, {40, 80}));
    }
}

TEST(UiCore_MeshRejectsBadValues) {
    SystemAllocator allocator;
    PaintList list(allocator);
    PaintPoint points[3] = {{.position = {0, 0}}, {.position = {10, 0}}, {.position = {0, 10}}};
    const auto code = [&](Span<const PaintPoint> mesh, const PaintMesh& style) noexcept {
        return list.TryAddMesh(MeshPlace(1), mesh, style, 0).Error();
    };
    CHECK(code({points, 2}, {}) == ErrorCode::InvalidArgument);
    CHECK(code(points, {.resource = MeshTexture, .material = MeshMaterial}) ==
          ErrorCode::InvalidArgument);
    CHECK(code(points, {.material = MeshMaterial, .blend = PaintBlend::Additive}) ==
          ErrorCode::InvalidArgument);
    CHECK(code(points, {.blend = static_cast<PaintBlend>(PaintBlendCount)}) ==
          ErrorCode::InvalidArgument);
    points[1].uv.x = platform::PlatformMath::QuietNaN<float>();
    CHECK(code(points, {}) == ErrorCode::InvalidArgument);
    CHECK((list.Boxes().IsEmpty() && list.Points().IsEmpty()));
    CHECK(list.TryAddMesh(MeshPlace(1), {}, {}, 0));
    CHECK(list.Boxes().IsEmpty());
}

TEST(UiCore_BlendSplitsCommands) {
    SystemAllocator allocator;
    PaintList list(allocator);
    for (const PaintBlend blend : {PaintBlend::Translucent, PaintBlend::Additive,
                                   PaintBlend::Additive, PaintBlend::Modulate}) {
        PaintBox box{MeshPlace(1), {1, 1, 1, 1}, 0};
        box.blend = blend;
        REQUIRE(list.TryAddBox(box));
    }

    DrawBatch batch(allocator);
    REQUIRE(batch.Build(list));
    REQUIRE(batch.Commands().Size() == 3);
    CHECK((batch.Commands()[0].blend == PaintBlend::Translucent &&
           batch.Commands()[1].blend == PaintBlend::Additive &&
           batch.Commands()[1].indexCount == 12 &&
           batch.Commands()[2].blend == PaintBlend::Modulate));
}

// 섞는 방법이 듣지 않는 기록은 조용히 기본 방법으로 그리지 않고 거절한다.
TEST(UiCore_BlendRejectsOtherRecords) {
    SystemAllocator allocator;
    PaintList list(allocator);
    PaintBox rounded{MeshPlace(1), {1, 1, 1, 1}, 0};
    rounded.blend = PaintBlend::Additive;
    rounded.roundedBox = true;
    rounded.roundedSize = {100, 100};
    CHECK(list.TryAddBox(rounded).Error() == ErrorCode::InvalidArgument);
    PaintBox material{MeshPlace(1), {1, 1, 1, 1}, 0};
    material.blend = PaintBlend::Opaque;
    material.material = MeshMaterial;
    CHECK(list.TryAddBox(material).Error() == ErrorCode::InvalidArgument);
    CHECK(list.Boxes().IsEmpty());
}

} // namespace rocks::ui
