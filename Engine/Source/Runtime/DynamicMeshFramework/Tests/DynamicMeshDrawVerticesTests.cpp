// 편집 메시의 구간과 그릴 정점을 만드는 시험이다(Docs/Design/DynamicMesh 6.4절).
#include "../Private/DynamicMeshDrawLayout.h"
#include "../Private/DynamicMeshDrawVertices.h"
#include "MeshConversionTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <DynamicMesh/MeshNormals.h>
#include <DynamicMesh/MeshTangents.h>

using namespace rocks;

namespace dynamic_mesh_draw_vertices_tests_file {

using namespace rocks::mesh_conversion_test;
using detail::DynamicMeshDrawLayout;
using detail::DynamicMeshDrawOptions;
using detail::DynamicMeshDrawSection;
using detail::DynamicMeshDrawVertices;

constexpr float Tolerance = 1.0e-5f;
constexpr Color White(255, 255, 255);

// 메시의 모든 삼각형을 차례로 그릴 정점으로 만든다.
struct DrawnMesh {
    DrawnMesh(const DynamicMesh& mesh, const DynamicMeshDrawOptions& options) noexcept
        : layout(mesh.GetAllocator()), drawn(mesh.GetAllocator()) {
        CHECK(layout.Build(mesh, options));
        CHECK(drawn.Prepare(mesh, options, layout.UvChannels()));
        CHECK(drawn.Make(layout.Triangles()));
        CHECK(drawn.Vertices().Size() == usize{mesh.TriangleCount()} * 3);
    }

    // 구간이 하나인 메시에서만 삼각형 번호로 찾는다.
    const SceneMeshVertex& At(uint32 triangle, uint32 corner) const noexcept {
        usize position = 0;
        while (layout.Triangles()[position] != triangle) {
            ++position;
        }

        return drawn.Vertices()[position * 3 + corner];
    }

    DynamicMeshDrawLayout layout;
    DynamicMeshDrawVertices drawn;
};

bool IsUnit(const Vec3& value) noexcept {
    return math::Abs(value.Length() - 1.0f) < Tolerance;
}

TEST(DynamicMeshDraw_SectionsFollowMaterials) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 4, 1);
    DynamicMeshDrawOptions options;
    DynamicMeshDrawLayout layout(allocator);
    REQUIRE(layout.Build(mesh, options));
    REQUIRE(layout.Sections().Size() == 1 && layout.Triangles().Size() == 8);
    CHECK((layout.Sections()[0] == DynamicMeshDrawSection{0, false, 0, 8}));
    CHECK(layout.UvChannels() == 1);

    // 번호가 아주 커도 쓰는 머티리얼의 구간만 생긴다.
    REQUIRE(mesh.Attributes().EnableMaterialIds());
    const uint32 materials[8] = {7, 4000000000u, 7, 0, 0, 4000000000u, 7, 7};
    for (uint32 triangle = 0; triangle < 8; ++triangle) {
        REQUIRE(mesh.Attributes().MaterialIds()->Set(triangle, materials[triangle]) ==
                MeshEditStatus::Ok);
    }

    REQUIRE(layout.Build(mesh, options) && layout.Sections().Size() == 3);
    CHECK((layout.Sections()[0] == DynamicMeshDrawSection{0, false, 0, 2}));
    CHECK((layout.Sections()[1] == DynamicMeshDrawSection{7, false, 2, 4}));
    CHECK((layout.Sections()[2] == DynamicMeshDrawSection{4000000000u, false, 6, 2}));
    const uint32 expected[8] = {3, 4, 0, 2, 6, 7, 1, 5};
    for (uint32 index = 0; index < 8; ++index) {
        CHECK(layout.Triangles()[index] == expected[index]);
    }

    // 보조 구간은 모두 뒤에 온다. 삼각형마다 한 번만 묻는다.
    uint32 asked = 0;
    options.isSecondary = Delegate<bool(const DynamicMesh&, uint32)>::CreateLambda(
        [&asked](const DynamicMesh&, uint32 triangle) noexcept {
            ++asked;
            return triangle < 4;
        });
    DynamicMeshDrawLayout split(allocator);
    REQUIRE(split.Build(mesh, options) && split.Sections().Size() == 6 && asked == 8);
    CHECK((split.Sections()[0] == DynamicMeshDrawSection{0, false, 0, 1}));
    CHECK((split.Sections()[1] == DynamicMeshDrawSection{7, false, 1, 2}));
    CHECK((split.Sections()[2] == DynamicMeshDrawSection{4000000000u, false, 3, 1}));
    CHECK((split.Sections()[3] == DynamicMeshDrawSection{0, true, 4, 1}));
    CHECK((split.Sections()[4] == DynamicMeshDrawSection{7, true, 5, 2}));
    CHECK((split.Sections()[5] == DynamicMeshDrawSection{4000000000u, true, 7, 1}));
    CHECK(!split.IsSame(layout) && split.IsSame(split));
}

TEST(DynamicMeshDraw_LayoutsDifferByWhatTheBufferNeeds) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 2, 2);
    DynamicMeshDrawOptions options;
    DynamicMeshDrawLayout first(allocator);
    DynamicMeshDrawLayout second(allocator);
    REQUIRE(first.Build(mesh, options));
    const auto differs = [&]() noexcept {
        CHECK(second.Build(mesh, options));
        return !second.IsSame(first);
    };
    CHECK(!differs());

    // 값과 이음매, 모서리 뒤집기는 배치를 바꾸지 않는다.
    REQUIRE(mesh.SetPosition(4, Vec3d(1, 1, 5)) == MeshEditStatus::Ok);
    REQUIRE(mesh.Attributes().EnableNormals() && mesh.Attributes().SetUvLayerCount(1));
    MeshEdgeFlip flip;
    REQUIRE(mesh.FlipEdge(mesh.FindEdge(1, 3), flip) == MeshEditStatus::Ok);
    CHECK(!differs());

    REQUIRE(mesh.Attributes().SetUvLayerCount(2));
    CHECK(differs() && second.UvChannels() == 2);
    REQUIRE(mesh.Attributes().SetUvLayerCount(6));
    CHECK(differs() && second.UvChannels() == 4);
    REQUIRE(mesh.Attributes().SetUvLayerCount(0));
    CHECK(!differs());

    // 삼각형의 수가 같아도 번호가 다르면 배치가 다르다.
    REQUIRE(mesh.RemoveTriangle(0) == MeshEditStatus::Ok);
    CHECK(differs());
    REQUIRE(first.Build(mesh, options));
    REQUIRE(mesh.InsertTriangle(0, {{0, 4, 1}}) == MeshEditStatus::Ok &&
            mesh.RemoveTriangle(1) == MeshEditStatus::Ok);
    CHECK(mesh.TriangleCount() == first.Triangles().Size() && differs());
}

// 버퍼의 크기는 32 bit다. 삼각형 하나는 정점 셋(위치 12, 접선·법선 16, UV 8씩, 색 4 byte)과 index
// 셋이다.
TEST(DynamicMeshDraw_BufferLimit) {
    constexpr usize Limit = 0xffffffffu;
    CHECK(detail::FitsDrawBuffer(0, 1) && detail::FitsDrawBuffer(Limit / 132, 1));
    CHECK(!detail::FitsDrawBuffer(Limit / 132 + 1, 1));
    CHECK(detail::FitsDrawBuffer(Limit / 204, 4) && !detail::FitsDrawBuffer(Limit / 204 + 1, 4));
    CHECK(!detail::FitsDrawBuffer(Limit, 1));
}

// 만드는 객체를 다시 쓰면 앞 메시의 값이 남지 않는다.
TEST(DynamicMeshDraw_PrepareForgetsTheLastMesh) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 1, 1);
    REQUIRE(mesh.Attributes().SetUvLayerCount(4));
    MeshUvOverlay& uv = *mesh.Attributes().UvLayer(0);
    REQUIRE(uv.CreatePerVertex());
    for (const uint32 element : uv.Elements()) {
        const Vec3d at = mesh.Position(uv.ElementVertex(element));
        (void)uv.SetValue(element, Vec2(static_cast<float>(at.y), static_cast<float>(at.x)));
    }

    DynamicMeshDrawOptions options;
    options.tangents = DynamicMeshTangentMode::Computed;
    const uint32 triangles[] = {0, 1};
    DynamicMeshDrawVertices drawn(allocator);
    REQUIRE(drawn.Prepare(mesh, options, 4) && drawn.Make(triangles));
    CHECK(drawn.Vertices()[0].bitangentSign == -1.0f && drawn.ExtraUvs(2).Size() == 6);

    REQUIRE(mesh.Attributes().SetUvLayerCount(0) && drawn.Prepare(mesh, options, 1));
    REQUIRE(drawn.Make(triangles));
    CHECK(drawn.Vertices()[0].bitangentSign == 1.0f);
    CHECK(drawn.ExtraUvs(0).IsEmpty() && drawn.ExtraUvs(2).IsEmpty());
}

TEST(DynamicMeshDraw_MissingValuesAreFilled) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 1, 1);
    REQUIRE(mesh.SetPosition(3, Vec3d(1, 1, 1)) == MeshEditStatus::Ok);
    DynamicMeshDrawOptions options;
    const auto check = [&](uint32 triangle) noexcept {
        const DrawnMesh drawn(mesh, options);
        const Vec3 face = Vec3(mesh.TriangleNormal(triangle));
        for (uint32 corner = 0; corner < 3; ++corner) {
            const SceneMeshVertex& vertex = drawn.At(triangle, corner);
            CHECK(vertex.position == Vec3(mesh.Position(mesh.TriangleVertices(triangle)[corner])));
            CHECK((vertex.normal - face).Length() < Tolerance);
            CHECK(IsUnit(vertex.tangent) &&
                  math::Abs(Dot(vertex.tangent, vertex.normal)) < Tolerance);
            CHECK(vertex.bitangentSign == 1.0f && vertex.uv == Vec2() && vertex.color == White);
            for (uint32 channel = 0; channel + 1 < drawn.layout.UvChannels(); ++channel) {
                CHECK(drawn.drawn.ExtraUvs(channel)[corner] == Vec2());
            }
        }
    };
    check(0);
    check(1);

    // 층은 있지만 값이 없는 삼각형과, 길이가 0인 법선이다.
    MeshAttributes& attributes = mesh.Attributes();
    REQUIRE(attributes.EnableNormals() && attributes.EnableTangents() && attributes.EnableColors());
    REQUIRE(attributes.SetUvLayerCount(4) && attributes.SetGroupLayerCount(1));
    check(0);
    REQUIRE(attributes.Normals()->CreatePerVertex() && attributes.Tangents()->CreatePerVertex());
    options.tangents = DynamicMeshTangentMode::Computed;
    check(1);

    // 넓이가 없는 삼각형의 법선은 +Z다.
    REQUIRE(mesh.SetPosition(3, mesh.Position(1)) == MeshEditStatus::Ok);
    const DrawnMesh drawn(mesh, options);
    CHECK(drawn.At(1, 0).normal == Vec3(0, 0, 1));
}

TEST(DynamicMeshDraw_CornersReadTheirOwnElements) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 1, 1);
    MeshAttributes& attributes = mesh.Attributes();
    REQUIRE(attributes.EnableNormals() && attributes.EnableTangents() && attributes.EnableColors());
    REQUIRE(attributes.SetUvLayerCount(3));
    // 코너마다 다른 원소다. 값은 코너의 번호에서 만든다.
    for (const uint32 triangle : mesh.Triangles()) {
        MeshIndexTriple normals;
        MeshIndexTriple tangents;
        MeshIndexTriple colors;
        MeshIndexTriple uvs[3];
        for (uint32 corner = 0; corner < 3; ++corner) {
            const float code = static_cast<float>(triangle * 3 + corner + 1);
            normals.ids[corner] = attributes.Normals()->AddElement(Vec3(0, code, 0)).Value();
            tangents.ids[corner] = attributes.Tangents()
                                       ->AddElement(Vec4(code, 0, 0, corner == 1 ? -1.0f : 1.0f))
                                       .Value();
            colors.ids[corner] =
                attributes.Colors()->AddElement(Vec4(code / 255.0f, 0, 1, 0.2f)).Value();
            for (uint32 layer = 0; layer < 3; ++layer) {
                uvs[layer].ids[corner] = attributes.UvLayer(layer)
                                             ->AddElement(Vec2(code, static_cast<float>(layer)))
                                             .Value();
            }
        }

        REQUIRE(attributes.Normals()->SetTriangle(triangle, normals) == MeshEditStatus::Ok);
        REQUIRE(attributes.Tangents()->SetTriangle(triangle, tangents) == MeshEditStatus::Ok);
        REQUIRE(attributes.Colors()->SetTriangle(triangle, colors) == MeshEditStatus::Ok);
        for (uint32 layer = 0; layer < 3; ++layer) {
            REQUIRE(attributes.UvLayer(layer)->SetTriangle(triangle, uvs[layer]) ==
                    MeshEditStatus::Ok);
        }
    }

    DynamicMeshDrawOptions options;
    const DrawnMesh drawn(mesh, options);
    CHECK(drawn.layout.UvChannels() == 3 && drawn.drawn.ExtraUvs(2).IsEmpty());
    for (uint32 index = 0; index < 6; ++index) {
        const SceneMeshVertex& vertex = drawn.drawn.Vertices()[index];
        const float code = static_cast<float>(index + 1);
        CHECK(vertex.normal == Vec3(0, 1, 0) && vertex.tangent == Vec3(1, 0, 0));
        CHECK(vertex.bitangentSign == (index % 3 == 1 ? -1.0f : 1.0f));
        CHECK((vertex.color == Color(static_cast<uint8>(index + 1), 0, 255, 51)));
        CHECK(vertex.uv == Vec2(code, 0) && drawn.drawn.ExtraUvs(0)[index] == Vec2(code, 1));
        CHECK(drawn.drawn.ExtraUvs(1)[index] == Vec2(code, 2));
    }

    // 면의 법선으로 그려도 접선은 메시의 것이다.
    options.flatShading = true;
    const DrawnMesh flat(mesh, options);
    CHECK(flat.At(0, 2).normal == Vec3(0, 0, 1) && flat.At(0, 1).tangent == Vec3(1, 0, 0) &&
          flat.At(0, 1).bitangentSign == -1.0f);
    options.tangents = DynamicMeshTangentMode::None;
    const DrawnMesh plain(mesh, options);
    CHECK(plain.At(0, 1).bitangentSign == 1.0f);
}

TEST(DynamicMeshDraw_ComputedTangentsMatchTheMeshFunction) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 3, 3);
    REQUIRE(mesh.SetPosition(5, Vec3d(1, 1, 0.7)) == MeshEditStatus::Ok);
    REQUIRE(ComputeVertexNormals(mesh) && mesh.Attributes().SetUvLayerCount(1));
    MeshUvOverlay& uv = *mesh.Attributes().UvLayer(0);
    REQUIRE(uv.CreatePerVertex());
    for (const uint32 element : uv.Elements()) {
        const Vec3d at = mesh.Position(uv.ElementVertex(element));
        // 가운데에서 거울처럼 뒤집힌다.
        (void)uv.SetValue(element, Vec2(static_cast<float>(math::Abs(at.x - 1.0) + at.y * 0.2),
                                        static_cast<float>(at.y)));
    }

    REQUIRE(uv.UnsetTriangle(4) == MeshEditStatus::Ok);
    DynamicMesh stored(allocator);
    REQUIRE(stored.CopyFrom(mesh) && ComputeTangents(stored));
    DynamicMeshDrawOptions computed;
    computed.tangents = DynamicMeshTangentMode::Computed;
    const uint64 version = mesh.AttributeVersion();
    const DrawnMesh left(mesh, computed);
    const DrawnMesh right(stored, DynamicMeshDrawOptions{});
    CHECK(mesh.AttributeVersion() == version && mesh.Attributes().Tangents() == nullptr);
    uint32 mirrored = 0;
    for (usize index = 0; index < left.drawn.Vertices().Size(); ++index) {
        const SceneMeshVertex& made = left.drawn.Vertices()[index];
        const SceneMeshVertex& expected = right.drawn.Vertices()[index];
        CHECK(made.tangent == expected.tangent && made.bitangentSign == expected.bitangentSign);
        mirrored += made.bitangentSign < 0.0f ? 1 : 0;
    }

    CHECK(mirrored > 0 && mirrored < left.drawn.Vertices().Size());

    // 법선 층이 없어도 면의 법선으로 계산한다. +Y로 커지는 U다.
    DynamicMesh sheet(allocator);
    BuildGrid(sheet, 1, 1);
    REQUIRE(sheet.Attributes().SetUvLayerCount(1));
    MeshUvOverlay& turned = *sheet.Attributes().UvLayer(0);
    REQUIRE(turned.CreatePerVertex());
    for (const uint32 element : turned.Elements()) {
        const Vec3d at = sheet.Position(turned.ElementVertex(element));
        (void)turned.SetValue(element, Vec2(static_cast<float>(at.y), static_cast<float>(-at.x)));
    }

    const DrawnMesh faces(sheet, computed);
    for (const SceneMeshVertex& vertex : faces.drawn.Vertices()) {
        CHECK((vertex.tangent - Vec3(0, 1, 0)).Length() < Tolerance &&
              vertex.bitangentSign == 1.0f);
    }
}

TEST(DynamicMeshDraw_ColorModes) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 1, 1);
    MeshAttributes& attributes = mesh.Attributes();
    REQUIRE(attributes.EnableColors() && attributes.Colors()->CreatePerVertex());
    for (const uint32 element : attributes.Colors()->Elements()) {
        (void)attributes.Colors()->SetValue(element, Vec4(0.5f, 0.0f, 2.0f, 0.5f));
    }

    DynamicMeshDrawOptions options;
    options.constantColor = Color(1, 2, 3, 4);
    const auto colorOf = [&](uint32 triangle) noexcept {
        return DrawnMesh(mesh, options).At(triangle, 1).color;
    };
    CHECK((colorOf(0) == Color(128, 0, 255, 128)));
    options.colorMode = DynamicMeshColorMode::VertexColors;
    CHECK((colorOf(0) == Color(128, 0, 255, 128)));

    // 색 공간의 변환은 투명도를 바꾸지 않는다.
    options.colorSpace = DynamicMeshVertexColorSpace::LinearToSrgb;
    CHECK((colorOf(0) == Color(188, 0, 255, 128)));
    options.colorSpace = DynamicMeshVertexColorSpace::SrgbToLinear;
    CHECK((colorOf(0) == Color(55, 0, 255, 128)));

    // 값을 바꾼 뒤에 색 공간을 옮긴다.
    options.remapColor = Delegate<LinearColor(const LinearColor&)>::CreateLambda(
        [](const LinearColor& color) noexcept { return LinearColor(0.0f, color.r, 0.0f, 1.0f); });
    CHECK((colorOf(1) == Color(0, 55, 0, 255)));

    // 색이 없는 삼각형은 흰색이고, 바꾸는 함수도 부르지 않는다.
    REQUIRE(attributes.Colors()->UnsetTriangle(0) == MeshEditStatus::Ok);
    CHECK(colorOf(0) == White);

    options.colorMode = DynamicMeshColorMode::Constant;
    CHECK((colorOf(1) == Color(1, 2, 3, 4)) && (colorOf(0) == Color(1, 2, 3, 4)));
    options.colorMode = DynamicMeshColorMode::Groups;
    CHECK(colorOf(1) == White);
    REQUIRE(attributes.SetGroupLayerCount(2));
    REQUIRE(attributes.GroupLayer(0)->Set(1, 22) == MeshEditStatus::Ok);
    REQUIRE(attributes.GroupLayer(1)->Set(0, 5) == MeshEditStatus::Ok);
    CHECK(colorOf(0) == White && (colorOf(1) == Color(0, 255, 127)));
    CHECK(detail::MeshGroupColor(1) == detail::MeshGroupColor(22) &&
          !(detail::MeshGroupColor(1) == detail::MeshGroupColor(2)));
    CHECK((detail::MeshGroupColor(21) == Color(0, 250, 154)));

    // 삼각형 색은 모든 것보다 앞선다.
    options.triangleColor = Delegate<Color(const DynamicMesh&, uint32)>::CreateLambda(
        [](const DynamicMesh&, uint32 triangle) noexcept {
            return Color(9, static_cast<uint8>(triangle), 9, 9);
        });
    for (const auto mode : {DynamicMeshColorMode::None, DynamicMeshColorMode::VertexColors,
                            DynamicMeshColorMode::Groups, DynamicMeshColorMode::Constant}) {
        options.colorMode = mode;
        CHECK((colorOf(1) == Color(9, 1, 9, 9)));
    }
}

} // namespace dynamic_mesh_draw_vertices_tests_file
