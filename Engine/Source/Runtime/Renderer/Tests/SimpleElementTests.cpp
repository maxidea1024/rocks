#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Memory.h>
#include <RenderData/EditorPicking.h>
#include <Renderer/RenderView.h>
#include <Renderer/SimpleElementVertices.h>
#include <TestSupport/Test.h>

// 단순 요소 → view별 clip 정점 시험이다(Docs/Design/Renderer 39.5a절 RS13a).
namespace rocks::test::simple_element_tests_file {

using render::RenderDepthGroup;
using render::RenderSimpleElementCollection;
using render::RenderSimpleElementSet;
using render::RenderSimpleLine;
using render::RenderSimplePoint;
using render::SimpleElementViewVertices;

constexpr double Tolerance = 1.0e-6;
constexpr uint32 Red = render::RenderSimpleColor(255, 0, 0);
// float 양의 무한대 비트다.
constexpr uint32 FloatInfinityBits = 0x7F80'0000u;

// clip = translated world(항등 행렬, w = 1), 200 × 100 픽셀 view다.
render::RenderView IdentityView() noexcept {
    render::RenderView view;
    view.id = render::ViewId{SlotHandle{0, 1}};
    view.cameraLocation = Vec3d(0.0, 0.0, 0.0);
    view.translatedWorldToClip = Mat4d::Identity();
    view.clipToTranslatedWorld = Mat4d::Identity();
    view.translatedWorldToClipNoJitter = Mat4d::Identity();
    view.clipToTranslatedWorldNoJitter = Mat4d::Identity();
    view.renderSize = IntVec2(200, 100);
    return view;
}

// 모든 수집 bit다.
constexpr uint32 AllCollections = 7;

// out을 비우고 render 크기·모든 수집으로 만든다.
uint32 BuildAll(const render::RenderView& view, Span<const RenderSimpleElementSet> sets,
                uint32 maxVertices, SimpleElementViewVertices& out) noexcept {
    out.Clear();
    return render::BuildSimpleElementVertices(view, sets, view.renderSize, AllCollections,
                                              render::SimpleElementProjection::Jittered,
                                              maxVertices, out);
}

bool Near(float value, double expected) noexcept {
    return math::Abs(static_cast<double>(value) - expected) <= Tolerance;
}

const render::SimpleElementBatch& WorldNormal(const SimpleElementViewVertices& vertices) noexcept {
    return vertices.At(RenderSimpleElementCollection::Normal, RenderDepthGroup::World);
}

// 1픽셀 선은 LineList 정점 둘(clip 그대로·색)이고, 수집·깊이 그룹별 목록에 들어간다.
TEST(Renderer_SimpleElementLinesAndGroups) {
    SystemAllocator allocator;
    const render::RenderView view = IdentityView();
    const RenderSimpleLine lines[] = {{Vec3d(-0.5, 0.25, 0.5), Vec3d(0.5, -0.25, 0.25), Red, 0.0f}};
    RenderSimpleElementSet sets[2];
    sets[0].lines = lines;
    sets[1].lines = lines;
    sets[1].collection = RenderSimpleElementCollection::Debug;
    sets[1].group = RenderDepthGroup::Foreground;
    SimpleElementViewVertices out(allocator);
    CHECK(BuildAll(view, sets, 1u << 10, out) == 0);
    const render::SimpleElementBatch& world = WorldNormal(out);
    REQUIRE(world.lines.Size() == 2 && world.triangles.IsEmpty());
    CHECK(Near(world.lines[0].clip[0], -0.5) && Near(world.lines[0].clip[1], 0.25) &&
          Near(world.lines[0].clip[2], 0.5) && Near(world.lines[0].clip[3], 1.0));
    CHECK(Near(world.lines[1].clip[0], 0.5) && world.lines[1].color == Red);
    CHECK(out.At(RenderSimpleElementCollection::Debug, RenderDepthGroup::Foreground).lines.Size() ==
          2);
    CHECK(out.VertexCount() == 4 && !out.IsEmpty());
}

// 두께 10 가로 선은 화면 수직(y)으로 ±5 픽셀(NDC ±0.1) 펼친 삼각형 둘이고, 점은 한 변 4 픽셀(NDC x
// ±0.02, y ±0.04) 사각형이다.
TEST(Renderer_SimpleElementThickLinesAndPoints) {
    SystemAllocator allocator;
    const render::RenderView view = IdentityView();
    const RenderSimpleLine lines[] = {{Vec3d(-0.5, 0.0, 0.5), Vec3d(0.5, 0.0, 0.5), Red, 10.0f}};
    const RenderSimplePoint points[] = {{Vec3d(0.0, 0.0, 0.5), Red, 4.0f}};
    RenderSimpleElementSet set;
    set.lines = lines;
    set.points = points;
    SimpleElementViewVertices out(allocator);
    CHECK(BuildAll(view, Span<const RenderSimpleElementSet>(&set, 1), 1u << 10, out) == 0);
    const render::SimpleElementBatch& world = WorldNormal(out);
    REQUIRE(world.lines.IsEmpty() && world.triangles.Size() == 12);
    double lineMinY = 1.0;
    double lineMaxY = -1.0;
    for (usize index = 0; index < 6; ++index) {
        lineMinY = math::Min(lineMinY, static_cast<double>(world.triangles[index].clip[1]));
        lineMaxY = math::Max(lineMaxY, static_cast<double>(world.triangles[index].clip[1]));
        CHECK(Near(world.triangles[index].clip[2], 0.5));
    }

    CHECK(math::Abs(lineMinY + 0.1) <= Tolerance && math::Abs(lineMaxY - 0.1) <= Tolerance);
    double pointMaxX = 0.0;
    double pointMaxY = 0.0;
    for (usize index = 6; index < 12; ++index) {
        pointMaxX = math::Max(pointMaxX, static_cast<double>(world.triangles[index].clip[0]));
        pointMaxY = math::Max(pointMaxY, static_cast<double>(world.triangles[index].clip[1]));
    }

    CHECK(math::Abs(pointMaxX - 0.02) <= Tolerance && math::Abs(pointMaxY - 0.04) <= Tolerance);
}

// 두꺼운 선은 근평면(w 하한)으로 잘리고 양쪽 다 뒤면 그리지 않는다. 뒤 점도 그리지 않는다.
TEST(Renderer_SimpleElementNearPlaneClip) {
    SystemAllocator allocator;
    render::RenderView view = IdentityView();
    // w = z(행 벡터 — z 입력이 w 출력)다.
    Mat4d perspective = Mat4d::Identity();
    perspective.At(2, 3) = 1.0;
    perspective.At(3, 3) = 0.0;
    view.translatedWorldToClip = perspective;
    const RenderSimpleLine lines[] = {{Vec3d(0.0, 0.0, -1.0), Vec3d(0.0, 0.0, 1.0), Red, 2.0f},
                                      {Vec3d(0.0, 0.0, -2.0), Vec3d(0.0, 0.0, -1.0), Red, 2.0f}};
    const RenderSimplePoint points[] = {{Vec3d(0.0, 0.0, -1.0), Red, 2.0f}};
    RenderSimpleElementSet set;
    set.lines = lines;
    set.points = points;
    SimpleElementViewVertices out(allocator);
    CHECK(BuildAll(view, Span<const RenderSimpleElementSet>(&set, 1), 1u << 10, out) == 0);
    const render::SimpleElementBatch& world = WorldNormal(out);
    REQUIRE(world.triangles.Size() == 6);
    for (const render::SimpleElementVertex& vertex : world.triangles) {
        CHECK(static_cast<double>(vertex.clip[3]) >= render::SimpleElementMinClipW - Tolerance);
    }
}

// 선의 depthBias(39.5e절 RS13d2d)는 장치 깊이(z / w)에 그대로 더해진다: w가 다른 두 끝, 1픽셀 선과
// 두꺼운 선이 모두 같다. 유한하지 않은 값이 있는 집합은 그리지 않는다.
TEST(Renderer_SimpleElementDepthBias) {
    SystemAllocator allocator;
    render::RenderView view = IdentityView();
    // w = z, z = 1(행 벡터)이라 장치 깊이는 1 / 거리다(reversed-Z 원근).
    Mat4d perspective = Mat4d::Identity();
    perspective.At(2, 2) = 0.0;
    perspective.At(3, 2) = 1.0;
    perspective.At(2, 3) = 1.0;
    perspective.At(3, 3) = 0.0;
    view.translatedWorldToClip = perspective;
    constexpr float bias = 0.125f;
    constexpr double near = 4.0;
    constexpr double far = 16.0;
    RenderSimpleLine lines[] = {{Vec3d(0.0, 0.0, near), Vec3d(1.0, 0.0, far), Red, 0.0f},
                                {Vec3d(0.0, 0.0, near), Vec3d(1.0, 0.0, far), Red, 2.0f}};
    lines[0].depthBias = bias;
    lines[1].depthBias = bias;
    RenderSimpleElementSet set;
    set.lines = lines;
    SimpleElementViewVertices out(allocator);
    CHECK(BuildAll(view, Span<const RenderSimpleElementSet>(&set, 1), 1u << 10, out) == 0);
    const render::SimpleElementBatch& world = WorldNormal(out);
    REQUIRE(world.lines.Size() == 2 && world.triangles.Size() == 6);
    const auto depthOf = [](const render::SimpleElementVertex& vertex) noexcept {
        return vertex.clip[2] / vertex.clip[3];
    };
    CHECK(Near(depthOf(world.lines[0]), 1.0 / near + bias));
    CHECK(Near(depthOf(world.lines[1]), 1.0 / far + bias));
    for (const render::SimpleElementVertex& vertex : world.triangles) {
        CHECK(Near(depthOf(vertex), 1.0 / static_cast<double>(vertex.clip[3]) + bias));
    }

    float infinity = 0.0f;
    platform::MemoryCopy(&infinity, &FloatInfinityBits, sizeof(infinity));
    lines[1].depthBias = infinity;
    CHECK(!render::IsValidSimpleElementSet(set));
    CHECK(BuildAll(view, Span<const RenderSimpleElementSet>(&set, 1), 1u << 10, out) == 0);
    CHECK(out.IsEmpty());
}

// 정점 상한을 넘으면 그 요소부터 빼고 수를 돌려준다. 유효하지 않은 집합·다른 view 집합은
// 건너뛴다.
TEST(Renderer_SimpleElementLimitsAndFilters) {
    SystemAllocator allocator;
    const render::RenderView view = IdentityView();
    const RenderSimpleLine lines[] = {{Vec3d(0.0, 0.0, 0.5), Vec3d(0.5, 0.0, 0.5), Red, 3.0f},
                                      {Vec3d(0.0, 0.0, 0.5), Vec3d(0.5, 0.0, 0.5), Red, 3.0f}};
    RenderSimpleElementSet set;
    set.lines = lines;
    SimpleElementViewVertices out(allocator);
    CHECK(BuildAll(view, Span<const RenderSimpleElementSet>(&set, 1), 7, out) == 1);
    CHECK(WorldNormal(out).triangles.Size() == 6);

    float infinite = 0.0f;
    platform::MemoryCopy(&infinite, &FloatInfinityBits, sizeof(infinite));
    const RenderSimpleLine bad[] = {{Vec3d(0.0, 0.0, 0.5), Vec3d(0.5, 0.0, 0.5), Red, infinite}};
    const RenderSimplePoint small[] = {{Vec3d(0.0, 0.0, 0.5), Red, 0.5f}};
    RenderSimpleElementSet invalid[2];
    invalid[0].lines = bad;
    invalid[1].points = small;
    CHECK(!render::IsValidSimpleElementSet(invalid[0]) &&
          !render::IsValidSimpleElementSet(invalid[1]));
    CHECK(BuildAll(view, invalid, 1u << 10, out) == 0);
    CHECK(out.IsEmpty());

    RenderSimpleElementSet other = set;
    other.view = render::ViewId{SlotHandle{3, 1}};
    CHECK(BuildAll(view, Span<const RenderSimpleElementSet>(&other, 1), 1u << 10, out) == 0);
    CHECK(out.IsEmpty());
}

// 수집 mask 밖 집합은 건너뛰고, 픽셀 크기 기준(39.5b절 RS13b — 합성은 출력 크기)이 두께를 정한다.
// 이미 있는 정점 뒤에 붙인다.
TEST(Renderer_SimpleElementCollectionMaskAndPixelSize) {
    SystemAllocator allocator;
    const render::RenderView view = IdentityView();
    const RenderSimpleLine lines[] = {{Vec3d(-0.5, 0.0, 0.5), Vec3d(0.5, 0.0, 0.5), Red, 10.0f}};
    RenderSimpleElementSet sets[2];
    sets[0].lines = lines;
    sets[1].lines = lines;
    sets[1].collection = RenderSimpleElementCollection::Editor;
    SimpleElementViewVertices out(allocator);
    const uint32 normalOnly =
        render::SimpleElementCollectionBit(RenderSimpleElementCollection::Normal);
    CHECK(render::BuildSimpleElementVertices(view, sets, view.renderSize, normalOnly,
                                             render::SimpleElementProjection::Jittered, 1u << 10,
                                             out) == 0);
    CHECK(
        WorldNormal(out).triangles.Size() == 6 &&
        out.At(RenderSimpleElementCollection::Editor, RenderDepthGroup::World).triangles.IsEmpty());
    // 출력 크기가 두 배면 같은 두께 10이 NDC로 반이다(±5 픽셀 / 100 → ±0.05).
    const uint32 editorOnly =
        render::SimpleElementCollectionBit(RenderSimpleElementCollection::Editor);
    CHECK(render::BuildSimpleElementVertices(view, sets, IntVec2(400, 200), editorOnly,
                                             render::SimpleElementProjection::NoJitter, 1u << 10,
                                             out) == 0);
    const render::SimpleElementBatch& editor =
        out.At(RenderSimpleElementCollection::Editor, RenderDepthGroup::World);
    REQUIRE(editor.triangles.Size() == 6);
    double maxY = 0.0;
    for (const render::SimpleElementVertex& vertex : editor.triangles) {
        maxY = math::Max(maxY, static_cast<double>(vertex.clip[1]));
    }

    CHECK(math::Abs(maxY - 0.05) <= Tolerance);
    CHECK(out.VertexCount() == 12);
    CHECK(out.HasVertices(RenderSimpleElementCollection::Editor));
    out.Clear();
    CHECK(!out.HasVertices(RenderSimpleElementCollection::Editor));
}

// 투영(39.5b절): Jittered는 TAA jitter가 든 행렬, NoJitter는 jitter를 뺀 행렬로 clip 좌표를 낸다 —
// PostChain 뒤 합성 선이 멈춘 카메라에서 프레임마다 흔들리지 않는다.
TEST(Renderer_SimpleElementProjectionRemovesJitter) {
    SystemAllocator allocator;
    render::RenderView view = IdentityView();
    // jitter 행렬은 clip x를 0.01, y를 −0.02 옮긴다(w = 1).
    view.translatedWorldToClip = Mat4d::Translation(Vec3d(0.01, -0.02, 0.0));
    const RenderSimpleLine lines[] = {{Vec3d(-0.5, 0.25, 0.5), Vec3d(0.5, -0.25, 0.25), Red, 0.0f}};
    RenderSimpleElementSet set;
    set.lines = lines;
    SimpleElementViewVertices out(allocator);
    const uint32 normal = render::SimpleElementCollectionBit(RenderSimpleElementCollection::Normal);
    CHECK(render::BuildSimpleElementVertices(
              view, Span<const RenderSimpleElementSet>(&set, 1), view.renderSize, normal,
              render::SimpleElementProjection::Jittered, 1u << 10, out) == 0);
    REQUIRE(WorldNormal(out).lines.Size() == 2);
    CHECK(Near(WorldNormal(out).lines[0].clip[0], -0.49));
    CHECK(Near(WorldNormal(out).lines[0].clip[1], 0.23));
    out.Clear();
    CHECK(render::BuildSimpleElementVertices(
              view, Span<const RenderSimpleElementSet>(&set, 1), view.renderSize, normal,
              render::SimpleElementProjection::NoJitter, 1u << 10, out) == 0);
    REQUIRE(WorldNormal(out).lines.Size() == 2);
    CHECK(Near(WorldNormal(out).lines[0].clip[0], -0.5));
    CHECK(Near(WorldNormal(out).lines[0].clip[1], 0.25));
    CHECK(Near(WorldNormal(out).lines[1].clip[0], 0.5));
    CHECK(Near(WorldNormal(out).lines[1].clip[1], -0.25));
}

// 삼각형(39.5d절 RS13d1)은 앞에 있으면 정점 셋이고, 근평면 뒤 꼭짓점이 하나면 사각형(삼각형 둘),
// 둘이면 삼각형 하나, 셋이면 없다. 잘린 정점의 w는 하한이다. 유한하지 않은 꼭짓점은 거부한다.
TEST(Renderer_SimpleElementTrianglesClipNearPlane) {
    SystemAllocator allocator;
    render::RenderView view = IdentityView();
    Mat4d perspective = Mat4d::Identity();
    perspective.At(2, 3) = 1.0;
    perspective.At(3, 3) = 0.0;
    view.translatedWorldToClip = perspective;
    const render::RenderSimpleTriangle triangles[] = {
        {Vec3d(0.0, 0.0, 1.0), Vec3d(1.0, 0.0, 1.0), Vec3d(0.0, 1.0, 1.0), Red},
        {Vec3d(0.0, 0.0, -1.0), Vec3d(1.0, 0.0, 1.0), Vec3d(0.0, 1.0, 1.0), Red},
        {Vec3d(0.0, 0.0, -1.0), Vec3d(1.0, 0.0, -1.0), Vec3d(0.0, 1.0, 1.0), Red},
        {Vec3d(0.0, 0.0, -1.0), Vec3d(1.0, 0.0, -1.0), Vec3d(0.0, 1.0, -1.0), Red}};
    const usize expected[] = {3, 6, 3, 0};
    for (usize index = 0; index < 4; ++index) {
        RenderSimpleElementSet set;
        set.triangles = Span<const render::RenderSimpleTriangle>(&triangles[index], 1);
        SimpleElementViewVertices out(allocator);
        CHECK(BuildAll(view, Span<const RenderSimpleElementSet>(&set, 1), 1u << 10, out) == 0);
        const render::SimpleElementBatch& world = WorldNormal(out);
        CHECK(world.triangles.Size() == expected[index]);
        for (const render::SimpleElementVertex& vertex : world.triangles) {
            CHECK(static_cast<double>(vertex.clip[3]) >= render::SimpleElementMinClipW - Tolerance);
            CHECK(vertex.color == Red);
        }
    }

    float infinite = 0.0f;
    platform::MemoryCopy(&infinite, &FloatInfinityBits, sizeof(infinite));
    const render::RenderSimpleTriangle bad[] = {{Vec3d(0.0, 0.0, static_cast<double>(infinite)),
                                                 Vec3d(1.0, 0.0, 1.0), Vec3d(0.0, 1.0, 1.0), Red}};
    RenderSimpleElementSet invalid;
    invalid.triangles = bad;
    CHECK(!render::IsValidSimpleElementSet(invalid));
}

// sprite(39.5c2절 RS13c2)는 카메라를 보는 사각형(항등 view 반 크기 0.1 → NDC ±0.1)이고 위(+y)가
// v0인 UV와 masked 기준을 texcoord에 담는다. 같은 텍스처가 이어지면 run 하나, 바뀌면 새 run이다.
// null 텍스처·크기 ≤ 0·기준 밖·음수나 유한하지 않은 색 배율 집합은 거부한다. 색 배율은 texcoord w로
// 가고 색 byte는 그대로다(39.5c3절). 선·점 정점의 texcoord는 0이다.
TEST(Renderer_SimpleElementSpritesAndRuns) {
    SystemAllocator allocator;
    const render::RenderView view = IdentityView();
    const render::RenderTextureRef first{SlotHandle{4, 1}};
    const render::RenderTextureRef second{SlotHandle{5, 1}};
    render::RenderSimpleSprite sprites[3];
    sprites[0].position = Vec3d(0.0, 0.0, 0.5);
    sprites[0].texture = first;
    sprites[0].u0 = 0.25f;
    sprites[0].v0 = 0.5f;
    sprites[0].u1 = 0.75f;
    sprites[0].v1 = 1.0f;
    sprites[0].sizeX = 0.1f;
    sprites[0].sizeY = 0.1f;
    sprites[0].color = Red;
    sprites[0].maskReference = 0.25f;
    sprites[1] = sprites[0];
    sprites[2] = sprites[0];
    sprites[2].texture = second;
    sprites[2].colorScale = 11.0f;
    const RenderSimplePoint points[] = {{Vec3d(0.0, 0.0, 0.5), Red, 2.0f}};
    RenderSimpleElementSet set;
    set.points = points;
    set.sprites = sprites;
    SimpleElementViewVertices out(allocator);
    CHECK(BuildAll(view, Span<const RenderSimpleElementSet>(&set, 1), 1u << 10, out) == 0);
    const render::SimpleElementBatch& world = WorldNormal(out);
    REQUIRE(world.sprites.Size() == 18 && world.spriteRuns.Size() == 2);
    CHECK(world.spriteRuns[0].texture == first && world.spriteRuns[0].firstVertex == 0 &&
          world.spriteRuns[0].vertexCount == 12);
    CHECK(world.spriteRuns[1].texture == second && world.spriteRuns[1].firstVertex == 12 &&
          world.spriteRuns[1].vertexCount == 6);
    for (usize index = 0; index < 6; ++index) {
        const render::SimpleElementVertex& vertex = world.sprites[index];
        const bool top = vertex.clip[1] > 0.0f;
        const bool right = vertex.clip[0] > 0.0f;
        CHECK(Near(math::Abs(vertex.clip[0]), 0.1) && Near(math::Abs(vertex.clip[1]), 0.1));
        CHECK(Near(vertex.texcoord[0], right ? 0.75 : 0.25) &&
              Near(vertex.texcoord[1], top ? 0.5 : 1.0) && Near(vertex.texcoord[2], 0.25) &&
              vertex.color == Red);
        CHECK(vertex.texcoord[3] == 1.0f && world.sprites[index + 12].texcoord[3] == 11.0f &&
              world.sprites[index + 12].color == Red);
    }

    for (const render::SimpleElementVertex& vertex : world.triangles) {
        CHECK(vertex.texcoord[0] == 0.0f && vertex.texcoord[2] == 0.0f &&
              vertex.texcoord[3] == 0.0f);
    }

    CHECK(out.VertexCount() == 24);

    render::RenderSimpleSprite bad[5] = {sprites[0], sprites[0], sprites[0], sprites[0],
                                         sprites[0]};
    bad[0].texture = render::RenderTextureRef{};
    bad[1].sizeY = 0.0f;
    bad[2].maskReference = 1.5f;
    bad[3].colorScale = -0.5f;
    platform::MemoryCopy(&bad[4].colorScale, &FloatInfinityBits, sizeof(float));
    for (const render::RenderSimpleSprite& sprite : bad) {
        RenderSimpleElementSet invalid;
        invalid.sprites = Span<const render::RenderSimpleSprite>(&sprite, 1);
        CHECK(!render::IsValidSimpleElementSet(invalid));
    }
}

// 편집 hit proxy 정점(49.8절 SP-RN2c): hitProxy 0은 빼고, 색은 id | 요소 표지(bit 31)이며,
// 수집·깊이 그룹별 목록·sprite run·masked 기준은 화면 그림과 같다. 범위 밖 id는 세어 빼고 최대 id를
// 센다.
TEST(Renderer_SimpleElementHitProxyVertices) {
    SystemAllocator allocator;
    constexpr uint32 Marker = 1u << 31;
    const uint32 maxId = render::EditorPickMaxElementProxies;
    const render::RenderView view = IdentityView();
    RenderSimpleLine lines[3] = {{Vec3d(0.0, 0.0, 0.5), Vec3d(0.5, 0.0, 0.5), Red, 0.0f},
                                 {Vec3d(0.0, 0.0, 0.5), Vec3d(0.5, 0.0, 0.5), Red, 0.0f},
                                 {Vec3d(0.0, 0.0, 0.5), Vec3d(0.5, 0.0, 0.5), Red, 4.0f}};
    lines[1].hitProxy = 3;
    lines[2].hitProxy = 7;
    render::RenderSimpleTriangle triangles[1] = {
        {Vec3d(0.0, 0.0, 0.5), Vec3d(0.5, 0.0, 0.5), Vec3d(0.0, 0.5, 0.5), Red}};
    triangles[0].hitProxy = 2;
    RenderSimplePoint points[2] = {{Vec3d(0.0, 0.0, 0.5), Red, 2.0f},
                                   {Vec3d(0.0, 0.0, 0.5), Red, 2.0f}};
    points[0].hitProxy = maxId + 1;
    points[1].hitProxy = maxId;
    render::RenderSimpleSprite sprites[1];
    sprites[0].position = Vec3d(0.0, 0.0, 0.5);
    sprites[0].texture = render::RenderTextureRef{SlotHandle{4, 1}};
    sprites[0].sizeX = 0.1f;
    sprites[0].sizeY = 0.1f;
    sprites[0].maskReference = 0.25f;
    sprites[0].hitProxy = 5;
    RenderSimpleLine foreground[1] = {{Vec3d(0.0, 0.0, 0.5), Vec3d(0.5, 0.0, 0.5), Red, 0.0f}};
    foreground[0].hitProxy = 9;
    RenderSimpleElementSet sets[2];
    sets[0].lines = lines;
    sets[0].triangles = triangles;
    sets[0].points = points;
    sets[0].sprites = sprites;
    sets[1].collection = RenderSimpleElementCollection::Editor;
    sets[1].group = RenderDepthGroup::Foreground;
    sets[1].lines = foreground;

    SimpleElementViewVertices out(allocator);
    const render::SimpleElementHitProxyBuild built = render::BuildSimpleElementHitProxyVertices(
        view, sets, view.renderSize, AllCollections, 1u << 10, out);
    CHECK(built.dropped == 0 && built.outOfRange == 1 && built.maxElementId == maxId);
    const render::SimpleElementBatch& world = WorldNormal(out);
    REQUIRE(world.lines.Size() == 2);
    CHECK(world.lines[0].color == (3u | Marker) && world.lines[1].color == (3u | Marker));
    // 두꺼운 선 사각형 6, 점(최대 id) 사각형 6, 삼각형 3 순이다.
    REQUIRE(world.triangles.Size() == 15);
    CHECK(world.triangles[0].color == (7u | Marker) &&
          world.triangles[6].color == (maxId | Marker) &&
          world.triangles[12].color == (2u | Marker));
    REQUIRE(world.sprites.Size() == 6 && world.spriteRuns.Size() == 1);
    CHECK(world.sprites[0].color == (5u | Marker) && Near(world.sprites[0].texcoord[2], 0.25));
    const render::SimpleElementBatch& editor =
        out.At(RenderSimpleElementCollection::Editor, RenderDepthGroup::Foreground);
    REQUIRE(editor.lines.Size() == 2);
    CHECK(editor.lines[0].color == (9u | Marker));

    // 화면 그림은 hitProxy와 무관하게 그 색이다.
    CHECK(BuildAll(view, sets, 1u << 10, out) == 0);
    CHECK(WorldNormal(out).lines.Size() == 4 && WorldNormal(out).lines[0].color == Red);

    // 수집 mask 밖은 빼고, 상한을 넘는 요소는 dropped다(최대 id는 받은 요소 기준).
    out.Clear();
    const render::SimpleElementHitProxyBuild editorOnly =
        render::BuildSimpleElementHitProxyVertices(
            view, sets, view.renderSize,
            render::SimpleElementCollectionBit(RenderSimpleElementCollection::Editor), 1u << 10,
            out);
    CHECK(editorOnly.maxElementId == 9 && editorOnly.outOfRange == 0 && out.VertexCount() == 2);
    out.Clear();
    const render::SimpleElementHitProxyBuild limited = render::BuildSimpleElementHitProxyVertices(
        view, sets, view.renderSize, AllCollections, 2, out);
    CHECK(limited.dropped == 5 && out.VertexCount() == 2);

    // 요소가 없으면 최대 id 0이다.
    out.Clear();
    const RenderSimpleLine plain[] = {{Vec3d(0.0, 0.0, 0.5), Vec3d(0.5, 0.0, 0.5), Red, 0.0f}};
    RenderSimpleElementSet none;
    none.lines = plain;
    const render::SimpleElementHitProxyBuild empty = render::BuildSimpleElementHitProxyVertices(
        view, Span<const RenderSimpleElementSet>(&none, 1), view.renderSize, AllCollections,
        1u << 10, out);
    CHECK(empty.maxElementId == 0 && empty.dropped == 0 && out.IsEmpty());
}

} // namespace rocks::test::simple_element_tests_file
