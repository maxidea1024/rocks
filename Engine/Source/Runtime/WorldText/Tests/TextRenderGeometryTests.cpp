#include "../Private/TextRenderGeometry.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Memory.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 놓은 글을 평면 메시로 옮기는 규칙이다(Docs/Design/Font 18.5절).
namespace text_render_geometry_tests_file {

using namespace rocks;
using namespace rocks::detail;

namespace {

// 페이지 0의 칸 둘과 페이지 1의 칸 하나다. 줄은 둘이고 줄 높이는 10이다.
struct Laid {
    Laid() noexcept : layout(allocator), runs(allocator), vertices(allocator) {
        layout.size = Vec2(30.0f, 20.0f);
        layout.lineHeight = 10.0f;
        layout.lineCount = 2;
        ready = Add(0, Vec2(1.0f, 2.0f)) && Add(0, Vec2(11.0f, 2.0f)) && Add(1, Vec2(1.0f, 12.0f));
    }

    bool Add(uint32 page, Vec2 position) noexcept {
        PrebakedTextQuad quad;
        quad.page = page;
        quad.position = position;
        quad.size = Vec2(8.0f, 6.0f);
        quad.uv = Box2<float>(Vec2(0.25f, 0.5f), Vec2(0.375f, 0.75f));
        return layout.quads.TryPushBack(quad).IsOk();
    }

    bool Build(const TextRenderPlacement& placement) noexcept {
        return BuildTextRenderVertices(layout, placement, vertices).IsOk();
    }

    SystemAllocator allocator;
    PrebakedTextLayout layout;
    Array<TextRenderRun> runs;
    Array<SceneMeshVertex> vertices;
    bool ready = false;
};

// 삼각형 (a, b, c)의 앞면이 보는 X 방향이다(정적 메시와 같이, UE 좌표에서 위에서 볼 때 시계 방향이
// 앞면이다).
float FacingX(const Array<SceneMeshVertex>& vertices, uint32 a, uint32 b, uint32 c) noexcept {
    const Vec3 first = vertices[b].position - vertices[a].position;
    const Vec3 second = vertices[c].position - vertices[a].position;
    return -Cross(first, second).x;
}

// mesh의 index다. SceneMesh는 버퍼의 끝에 32 bit로 둔다.
Array<uint32> IndicesOf(const SceneMesh& mesh, usize count, Allocator& allocator) noexcept {
    Array<uint32> indices(allocator);
    CHECK(indices.TryResize(count));
    const Span<const uint8> bytes = mesh.BufferBytes();
    const usize size = count * sizeof(uint32);
    platform::MemoryCopy(indices.Data(), bytes.Data() + bytes.Size() - size, size);
    return indices;
}

} // namespace

TEST(TextRenderGeometry_PlacesQuadsOnThePlane) {
    Laid text;
    REQUIRE(text.ready);
    REQUIRE(text.Build(
        {.verticalAlignment = TextRenderVerticalAlignment::TextTop, .color = Color(1, 2, 3, 4)}));
    REQUIRE(text.vertices.Size() == 12);
    // 읽는 방향이 -Y, 아래가 -Z다.
    CHECK(text.vertices[0].position == Vec3(0.0f, -1.0f, -2.0f));
    CHECK(text.vertices[1].position == Vec3(0.0f, -9.0f, -2.0f));
    CHECK(text.vertices[2].position == Vec3(0.0f, -1.0f, -8.0f));
    CHECK(text.vertices[3].position == Vec3(0.0f, -9.0f, -8.0f));
    CHECK(text.vertices[0].uv == Vec2(0.25f, 0.5f) && text.vertices[1].uv == Vec2(0.375f, 0.5f));
    CHECK(text.vertices[2].uv == Vec2(0.25f, 0.75f) && text.vertices[3].uv == Vec2(0.375f, 0.75f));
    CHECK(text.vertices[4].position.y == -11.0f && text.vertices[8].position.z == -12.0f);
    for (const SceneMeshVertex& vertex : text.vertices) {
        CHECK(vertex.normal == Vec3(1.0f, 0.0f, 0.0f) && vertex.tangent == Vec3(0.0f, -1.0f, 0.0f));
        CHECK(vertex.color == Color(1, 2, 3, 4));
        // 쌍법선은 글의 아래(V가 커지는 쪽)다.
        CHECK(Cross(vertex.normal, vertex.tangent) * vertex.bitangentSign ==
              Vec3(0.0f, 0.0f, -1.0f));
    }
}

TEST(TextRenderGeometry_AlignsVertically) {
    Laid text;
    REQUIRE(text.ready);
    struct Row {
        TextRenderVerticalAlignment alignment;
        float top;
    };
    const Row rows[] = {{TextRenderVerticalAlignment::TextTop, 0.0f},
                        {TextRenderVerticalAlignment::TextCenter, 10.0f},
                        {TextRenderVerticalAlignment::TextBottom, 20.0f},
                        {TextRenderVerticalAlignment::QuadTop, -10.0f}};
    for (const Row& row : rows) {
        const TextRenderPlacement placement{.verticalAlignment = row.alignment};
        REQUIRE(text.Build(placement));
        CHECK(text.vertices[0].position.z == row.top - 2.0f);
        const Box<double> bounds =
            TextRenderBounds(text.layout, PrebakedTextAlignment::Left, placement);
        CHECK(bounds.max.z == static_cast<double>(row.top) &&
              bounds.min.z == static_cast<double>(row.top) - 20.0);
    }
}

// 뒤집은 글은 원점을 지나는 축의 반대쪽에 놓이고, 앞(+X)에서 보인다.
TEST(TextRenderGeometry_MirroredTextFacesTheFront) {
    Laid text;
    REQUIRE(text.ready);
    REQUIRE(CollectTextRenderRuns(text.layout.quads.View(), text.runs));
    for (const bool flipsHorizontally : {false, true}) {
        for (const bool flipsVertically : {false, true}) {
            const TextRenderPlacement placement{.verticalAlignment =
                                                    TextRenderVerticalAlignment::TextTop,
                                                .flipsHorizontally = flipsHorizontally,
                                                .flipsVertically = flipsVertically};
            REQUIRE(text.Build(placement));
            const float across = flipsHorizontally ? 1.0f : -1.0f;
            const float down = flipsVertically ? 1.0f : -1.0f;
            CHECK(text.vertices[3].position == Vec3(0.0f, 9.0f * across, 8.0f * down));
            CHECK(placement.IsMirrored() == (flipsHorizontally != flipsVertically));
            // 접선은 U, 쌍법선은 V가 커지는 쪽이다.
            const SceneMeshVertex& vertex = text.vertices[0];
            CHECK(vertex.tangent == Vec3(0.0f, across, 0.0f));
            CHECK(Cross(vertex.normal, vertex.tangent) * vertex.bitangentSign ==
                  Vec3(0.0f, 0.0f, down));

            auto mesh = BuildTextRenderMesh(text.layout, text.runs.View(), placement);
            REQUIRE(mesh && mesh.Value());
            const Array<uint32> indices = IndicesOf(*mesh.Value(), 18, text.allocator);
            REQUIRE(indices.Size() == 18);
            for (usize triangle = 0; triangle < indices.Size(); triangle += 3) {
                CHECK(FacingX(text.vertices, indices[triangle], indices[triangle + 1],
                              indices[triangle + 2]) > 0.0f);
            }
        }
    }
}

// 구간은 글자의 순서를 지킨다. 같은 페이지로 돌아와도 앞 구간에 모으지 않는다.
TEST(TextRenderGeometry_RunsFollowTheCharacters) {
    Laid text;
    REQUIRE(text.ready && text.Add(0, Vec2(11.0f, 12.0f)));
    REQUIRE(CollectTextRenderRuns(text.layout.quads.View(), text.runs));
    REQUIRE(text.runs.Size() == 3);
    CHECK((text.runs[0] == TextRenderRun{0, 2} && text.runs[1] == TextRenderRun{1, 1} &&
           text.runs[2] == TextRenderRun{0, 1}));
    auto mesh = BuildTextRenderMesh(text.layout, text.runs.View(), {});
    REQUIRE(mesh && mesh.Value());
    CHECK(mesh.Value()->SectionCount() == 3 && mesh.Value()->VertexCount() == 16);

    text.layout.quads.Clear();
    REQUIRE(CollectTextRenderRuns(text.layout.quads.View(), text.runs));
    CHECK(text.runs.IsEmpty());
    auto empty = BuildTextRenderMesh(text.layout, text.runs.View(), {});
    CHECK(empty && !empty.Value());
}

// 상자는 정렬에 쓴 상자와, 그것을 넘는 칸을 모두 담는다.
TEST(TextRenderGeometry_BoundsHoldTheTextAndItsQuads) {
    Laid text;
    REQUIRE(text.ready);
    const TextRenderPlacement placement{.verticalAlignment = TextRenderVerticalAlignment::TextTop};
    const auto boundsOf = [&](PrebakedTextAlignment alignment) noexcept {
        return TextRenderBounds(text.layout, alignment, placement);
    };
    CHECK(boundsOf(PrebakedTextAlignment::Left).min == Vec3d(0.0, -30.0, -20.0) &&
          boundsOf(PrebakedTextAlignment::Left).max == Vec3d(0.0, 0.0, 0.0));
    CHECK(boundsOf(PrebakedTextAlignment::Center).max.y == 15.0);
    CHECK(boundsOf(PrebakedTextAlignment::Right).max.y == 30.0);
    REQUIRE(text.Add(0, Vec2(-3.0f, 17.0f)));
    CHECK(boundsOf(PrebakedTextAlignment::Left).min.z == -23.0 &&
          boundsOf(PrebakedTextAlignment::Left).max.y == 3.0);
    text.layout.lineCount = 0;
    CHECK(!boundsOf(PrebakedTextAlignment::Left).IsValid());
}

TEST(TextRenderGeometry_OutOfMemoryLeavesNothing) {
    Laid text;
    REQUIRE(text.ready);
    test::NFailAllocator failing(text.allocator);
    Array<TextRenderRun> runs(failing);
    failing.FailOnAttempt(1);
    CHECK(CollectTextRenderRuns(text.layout.quads.View(), runs).Error() == ErrorCode::OutOfMemory &&
          runs.IsEmpty());
    Array<SceneMeshVertex> vertices(failing);
    failing.FailOnAttempt(1);
    CHECK(BuildTextRenderVertices(text.layout, {}, vertices).Error() == ErrorCode::OutOfMemory &&
          vertices.IsEmpty());
    failing.DisableFailure();
}

} // namespace text_render_geometry_tests_file
