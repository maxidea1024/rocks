#include "MeshConversionTestSupport.h"

#include <DynamicMesh/MeshAttributes.h>
#include <DynamicMeshFramework/MeshReadOptions.h>
#include <DynamicMeshFramework/MeshReadReport.h>
#include <DynamicMeshFramework/MeshSourceCarry.h>
#include <DynamicMeshFramework/MeshSourceConversion.h>

// 변환이 잃는 속성을 다시 옮기는 시험이다(Docs/Design/MeshModeling 3.5절).
namespace mesh_source_carry_tests_file {

using namespace rocks;
using namespace rocks::mesh_conversion_test;

namespace {

// 정점 여섯과 삼각형 넷이 띠로 이어진 원본과, 요소마다 번호를 담은 사용자 속성이다.
struct Fixture {
    bool Start() noexcept {
        BuildSource(original, {{0, 0, 0}, {0, 1, 0}, {1, 0, 0}, {1, 1, 0}, {2, 0, 0}, {2, 1, 0}},
                    {{{0, 1, 2}}, {{2, 1, 3}}, {{2, 3, 4}}, {{4, 3, 5}}}, 2);
        for (const MeshElement element :
             {MeshElement::Vertex, MeshElement::Corner, MeshElement::Edge, MeshElement::Triangle,
              MeshElement::PolygonGroup}) {
            const auto added = original.AddAttribute(element, "Id", MeshValueType::UInt32, 2);
            if (!added) {
                return false;
            }

            const Span<uint32> values = original.UInt32Values(added.Value(), 1);
            for (uint32 index = 0; index < values.Size(); ++index) {
                values[index] = index + 1;
            }
        }

        const auto part = original.AddAttribute(MeshElement::Polygon, MeshAttributeName::PartName,
                                                MeshValueType::Name, 1);
        const auto smile =
            original.AddAttribute(MeshElement::Vertex, "Morph-Smile", MeshValueType::SparseVec3, 1);
        const auto turned = original.AddAttribute(MeshElement::Corner, "MorphNormal-Smile",
                                                  MeshValueType::SparseVec3, 1);
        if (!part || !smile || !turned || !original.SetNameValue(part.Value(), 0, 1, "Sleeve") ||
            !original.SetNameValue(part.Value(), 0, 3, "Cuff") ||
            !original.SetSparseValue(smile.Value(), 3, {0, 0, 1}) ||
            !original.SetSparseValue(turned.Value(), 5, {0, 1, 0})) {
            return false;
        }

        MeshReadReport report;
        return IsValid(original) && ReadMeshSource(original, {}, mesh, report).IsOk();
    }

    bool Write() noexcept {
        return WriteMeshSource(mesh, {}, written) &&
               CarryMeshSourceAttributes(original, mesh, written, lost) && IsValid(written);
    }

    uint32 Id(MeshElement element, uint32 index) const noexcept {
        const uint32 attribute = written.FindAttribute(element, "Id");
        return attribute == MeshNoAttribute ? 0 : written.UInt32Values(attribute, 1)[index];
    }

    StringView Part(uint32 polygon) const noexcept {
        const uint32 attribute =
            written.FindAttribute(MeshElement::Polygon, MeshAttributeName::PartName);
        return attribute == MeshNoAttribute ? StringView("missing")
                                            : written.NameValue(attribute, 0, polygon);
    }

    bool HasMorphNormals() const noexcept {
        return written.FindAttribute(MeshElement::Corner, "MorphNormal-Smile") != MeshNoAttribute;
    }

    SystemAllocator allocator;
    MeshSource original{allocator};
    MeshSource written{allocator};
    DynamicMesh mesh{allocator};
    Array<uint32> lost{allocator};
};

// 정점만 옮기면 모두 남는다. morph의 법선 차이도 같은 코너에 남는다.
TEST(CarryMeshSourceAttributes_KeepsAllWhenTrianglesStay) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    REQUIRE(fixture.mesh.SetPosition(0, {-1, 0, 0}) == MeshEditStatus::Ok);
    REQUIRE(fixture.Write());
    CHECK(fixture.lost.IsEmpty());
    for (uint32 triangle = 0; triangle < 4; ++triangle) {
        CHECK(fixture.Id(MeshElement::Triangle, triangle) == triangle + 1);
    }

    for (uint32 corner = 0; corner < 12; ++corner) {
        CHECK(fixture.Id(MeshElement::Corner, corner) == corner + 1);
    }

    for (uint32 vertex = 0; vertex < 6; ++vertex) {
        CHECK(fixture.Id(MeshElement::Vertex, vertex) == vertex + 1);
    }

    // 모서리의 차례는 두 형태가 다를 수 있으므로 끝으로 견준다.
    for (uint32 edge = 0; edge < fixture.written.Count(MeshElement::Edge); ++edge) {
        const uint32 id = fixture.Id(MeshElement::Edge, edge);
        REQUIRE(id != 0);
        const MeshEdgeVertices now = fixture.written.Edges()[edge];
        const MeshEdgeVertices old = fixture.original.Edges()[id - 1];
        CHECK(now.first == old.first && now.second == old.second);
    }

    CHECK(fixture.Id(MeshElement::PolygonGroup, 1) == 2);
    CHECK(fixture.Part(0).IsEmpty() && fixture.Part(1) == "Sleeve" && fixture.Part(3) == "Cuff");
    const uint32 turned = fixture.written.FindAttribute(MeshElement::Corner, "MorphNormal-Smile");
    REQUIRE(turned != MeshNoAttribute);
    CHECK(fixture.written.SparseValues(turned).Size() == 1 &&
          fixture.written.SparseValue(turned, 5) == Vec3(0, 1, 0));
}

// 지운 자리의 번호를 다시 쓴 삼각형은 옛 값을 받지 않는다.
TEST(CarryMeshSourceAttributes_SkipsReusedNumbers) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    REQUIRE(fixture.mesh.RemoveTriangle(1) == MeshEditStatus::Ok);
    REQUIRE(fixture.mesh.RemoveTriangle(0) == MeshEditStatus::Ok);
    const uint32 corner = AddPoint(fixture.mesh, 1, -1, 0);
    (void)AddFace(fixture.mesh, 2, 4, corner);
    REQUIRE(fixture.Write());
    CHECK(fixture.lost.IsEmpty() && fixture.written.Count(MeshElement::Triangle) == 3);
    uint32 index = 0;
    for (const uint32 triangle : fixture.mesh.Triangles()) {
        const bool kept = triangle >= 2 && fixture.mesh.TriangleVertices(triangle)[2] != corner;
        CHECK(fixture.Id(MeshElement::Triangle, index) == (kept ? triangle + 1 : 0));
        CHECK(fixture.Part(index) == (kept && triangle == 3 ? StringView("Cuff") : StringView()));
        ++index;
    }

    uint32 order = 0;
    for (const uint32 vertex : fixture.mesh.Vertices()) {
        CHECK(fixture.Id(MeshElement::Vertex, order) == (vertex == corner ? 0 : vertex + 1));
        ++order;
    }

    // 삼각형이 바뀌었으므로 morph의 법선은 빌드가 다시 센다.
    CHECK(!fixture.HasMorphNormals());
}

TEST(CarryMeshSourceAttributes_DropsStaleMorphNormals) {
    {
        Fixture fixture;
        REQUIRE(fixture.Start());
        REQUIRE(fixture.mesh.Attributes().MorphLayer(0)->Set(3, {0, 0, 2}) == MeshEditStatus::Ok);
        REQUIRE(fixture.Write());
        CHECK(!fixture.HasMorphNormals() && fixture.Id(MeshElement::Corner, 5) == 6);
    }

    {
        Fixture fixture;
        REQUIRE(fixture.Start());
        REQUIRE(fixture.mesh.Attributes().EnableNormals() &&
                fixture.mesh.Attributes().Normals()->CreatePerVertex());
        REQUIRE(fixture.Write());
        CHECK(!fixture.HasMorphNormals());
    }

    {
        // 지운 morph는 되살리지 않는다.
        Fixture fixture;
        REQUIRE(fixture.Start());
        REQUIRE(fixture.mesh.Attributes().RemoveMorphLayer(0));
        REQUIRE(fixture.Write());
        CHECK(!fixture.HasMorphNormals() &&
              fixture.written.FindAttribute(MeshElement::Vertex, "Morph-Smile") == MeshNoAttribute);
        CHECK(fixture.lost.IsEmpty());
    }
}

// 모두 새로 만든 메시면 잃은 속성을 알린다. 묶음의 값은 번호로 남는다.
TEST(CarryMeshSourceAttributes_ReportsLostAttributes) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    for (uint32 triangle = 0; triangle < 4; ++triangle) {
        REQUIRE(fixture.mesh.RemoveTriangle(triangle) == MeshEditStatus::Ok);
    }

    const uint32 a = AddPoint(fixture.mesh, 5, 0, 0);
    const uint32 b = AddPoint(fixture.mesh, 5, 1, 0);
    const uint32 c = AddPoint(fixture.mesh, 6, 0, 0);
    (void)AddFace(fixture.mesh, a, b, c);
    REQUIRE(fixture.Write());
    // 정점, 코너, 모서리, 삼각형의 Id와 부분 이름이다.
    CHECK(fixture.lost.Size() == 5 && fixture.Id(MeshElement::PolygonGroup, 0) == 1);
    for (const uint32 attribute : fixture.lost) {
        CHECK(fixture.original.AttributeInfo(attribute).element != MeshElement::PolygonGroup);
    }

    // 다른 메시의 원본은 받지 않는다.
    DynamicMesh other(fixture.allocator);
    BuildGrid(other, 2, 2);
    CHECK(
        CarryMeshSourceAttributes(fixture.original, other, fixture.written, fixture.lost).Error() ==
        ErrorCode::InvalidArgument);
}

} // namespace

} // namespace mesh_source_carry_tests_file
