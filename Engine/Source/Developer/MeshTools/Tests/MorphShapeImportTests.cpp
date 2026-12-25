#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/String.h>
#include <MeshSource/MeshSource.h>
#include <MeshTools/Import/MorphShapeImport.h>
#include <TestSupport/Test.h>

// 형상을 morph target으로 만들기의 시험이다(Docs/Design/MeshEditor 17.10절 MX9f3): 위치와 법선의
// 차, 코너 번호가 다른 원본, 맞지 않는 형상, 새 원본으로 옮기기.
namespace morph_shape_import_tests_file {

using namespace rocks;

namespace {

const Vec3 Up(0.0f, 0.0f, 1.0f);
const Vec3 Tilted(1.0f, 0.0f, 0.0f);

// 정점 넷과 삼각형 둘인 판이다. shifted면 둘째 삼각형의 코너를 먼저 만들어 코너 번호가 다르다.
struct Plate {
    explicit Plate(Allocator& allocator, bool shifted = false) noexcept : source(allocator) {
        constexpr float side = 10.0f;
        const Vec3 positions[] = {{0, 0, 0}, {side, 0, 0}, {side, side, 0}, {0, side, 0}};
        for (const Vec3& position : positions) {
            ready = ready && source.AddVertex(position).IsOk();
        }

        ready = ready && source.AddPolygonGroup().IsOk() &&
                source
                    .AddAttribute(MeshElement::Corner, MeshAttributeName::Normal,
                                  MeshValueType::Vec3, 1)
                    .IsOk();
        constexpr uint32 vertices[] = {0, 1, 2, 0, 2, 3};
        uint32 corners[6] = {};
        for (uint32 step = 0; ready && step < 6; ++step) {
            const uint32 index = shifted ? (step + 3) % 6 : step;
            const auto corner = source.AddCorner(vertices[index]);
            ready = corner.IsOk();
            corners[index] = corner ? corner.Value() : 0;
        }

        for (uint32 first = 0; ready && first < 6; first += 3) {
            const auto polygon = source.AddPolygon(Span<const uint32>(corners + first, 3), 0);
            ready = polygon && source
                                   .AddTriangle(corners[first], corners[first + 1],
                                                corners[first + 2], polygon.Value())
                                   .IsOk();
        }

        for (uint32 corner = 0; ready && corner < 6; ++corner) {
            SetNormal(corner, Up);
        }
    }

    void SetNormal(uint32 corner, const Vec3& value) noexcept {
        source.SetVec3(source.FindAttribute(MeshElement::Corner, MeshAttributeName::Normal), 0,
                       corner, value);
    }

    // 다각형 polygon의 둘레 index번 코너다.
    uint32 CornerOf(uint32 polygon, uint32 index) const noexcept {
        return source.PolygonCorners(polygon)[index];
    }

    MeshSource source;
    bool ready = true;
};

Span<const MeshSparseVec3> Values(const MeshSource& source, MeshElement element,
                                  StringView name) noexcept {
    const uint32 attribute = source.FindAttribute(element, name);
    return attribute != MeshNoAttribute ? source.SparseValues(attribute)
                                        : Span<const MeshSparseVec3>();
}

} // namespace

// 움직인 정점과 기운 코너만 값으로 들어간다. 파일의 코너 번호가 달라도 다각형으로 짝을 찾는다.
TEST(MorphShapeImport_WritesDifferences) {
    SystemAllocator allocator;
    Plate base(allocator);
    Plate shape(allocator, true);
    REQUIRE(base.ready && shape.ready && shape.CornerOf(0, 0) != base.CornerOf(0, 0));
    shape.source.Positions()[2] = Vec3(10.0f, 10.0f, 5.0f);
    shape.SetNormal(shape.CornerOf(1, 1), Tilted);
    MorphShapeIssue issue = MorphShapeIssue::Topology;
    REQUIRE(WriteMorphShape(shape.source, "Smile", true, base.source, &issue));
    CHECK(issue == MorphShapeIssue::None);
    const auto moved = Values(base.source, MeshElement::Vertex, "Morph-Smile");
    REQUIRE(moved.Size() == 1u);
    CHECK(moved[0].index == 2u && moved[0].value == Vec3(0.0f, 0.0f, 5.0f));
    CHECK(CountMorphVertices(base.source, "smile") == 1u &&
          CountMorphVertices(base.source, "Frown") == 0u);
    const auto tilted = Values(base.source, MeshElement::Corner, "MorphNormal-Smile");
    REQUIRE(tilted.Size() == 1u);
    CHECK(tilted[0].index == base.CornerOf(1, 1) && tilted[0].value == Tilted - Up);
    CHECK(base.source.Positions()[2] == Vec3(10.0f, 10.0f, 0.0f));
}

// 다시 쓰면 앞의 값과 이름을 바꾼다. 법선을 쓰지 않으면 앞의 법선도 없다.
TEST(MorphShapeImport_ReplacesMorph) {
    SystemAllocator allocator;
    Plate base(allocator);
    Plate first(allocator);
    Plate second(allocator);
    REQUIRE(base.ready && first.ready && second.ready);
    first.source.Positions()[0] = Vec3(1.0f, 0.0f, 0.0f);
    first.SetNormal(0, Tilted);
    second.source.Positions()[1] = Vec3(10.0f, 0.0f, 3.0f);
    REQUIRE(WriteMorphShape(first.source, "Other", true, base.source));
    REQUIRE(WriteMorphShape(first.source, "Smile", true, base.source));
    const uint32 attributes = base.source.AttributeCount();
    REQUIRE(WriteMorphShape(second.source, "SMILE", false, base.source));
    CHECK(base.source.AttributeCount() == attributes - 1u);
    const uint32 position = base.source.FindAttribute(MeshElement::Vertex, "Morph-Smile");
    REQUIRE(position != MeshNoAttribute);
    CHECK(base.source.AttributeInfo(position).name == StringView("Morph-SMILE"));
    const auto moved = base.source.SparseValues(position);
    REQUIRE(moved.Size() == 1u);
    CHECK(moved[0].index == 1u && moved[0].value == Vec3(0.0f, 0.0f, 3.0f));
    CHECK(Values(base.source, MeshElement::Vertex, "Morph-Other").Size() == 1u &&
          Values(base.source, MeshElement::Corner, "MorphNormal-Other").Size() == 1u);
    // 같은 형상은 빈 morph다.
    Plate still(allocator);
    REQUIRE(still.ready && WriteMorphShape(still.source, "Same", true, base.source));
    CHECK(base.source.FindAttribute(MeshElement::Vertex, "Morph-Same") != MeshNoAttribute &&
          Values(base.source, MeshElement::Vertex, "Morph-Same").IsEmpty());
}

// 정점 수나 다각형이 다르면 까닭을 주고 아무것도 고치지 않는다.
TEST(MorphShapeImport_RejectsOtherShapes) {
    SystemAllocator allocator;
    Plate base(allocator);
    Plate more(allocator);
    Plate turned(allocator);
    REQUIRE(base.ready && more.ready && turned.ready);
    REQUIRE(more.source.AddVertex(Vec3(1.0f, 1.0f, 1.0f)));
    MeshSource flipped(allocator);
    REQUIRE(flipped.AddPolygonGroup());
    for (uint32 vertex = 0; vertex < 4; ++vertex) {
        REQUIRE(flipped.AddVertex(base.source.Positions()[vertex]));
    }

    // 둘째 삼각형의 둘레가 다른 정점에서 시작한다.
    constexpr uint32 vertices[] = {0, 1, 2, 2, 3, 0};
    uint32 corners[6] = {};
    for (uint32 index = 0; index < 6; ++index) {
        const auto corner = flipped.AddCorner(vertices[index]);
        REQUIRE(corner);
        corners[index] = corner.Value();
    }

    REQUIRE(flipped.AddPolygon(Span<const uint32>(corners, 3), 0));
    const uint32 attributes = base.source.AttributeCount();
    MorphShapeIssue issue = MorphShapeIssue::None;
    CHECK(WriteMorphShape(more.source, "Smile", true, base.source, &issue).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(issue == MorphShapeIssue::VertexCount);
    // 다각형이 하나 모자란다.
    CHECK(WriteMorphShape(flipped, "Smile", true, base.source, &issue).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(issue == MorphShapeIssue::Topology);
    REQUIRE(flipped.AddPolygon(Span<const uint32>(corners + 3, 3), 0));
    CHECK(CompareMorphShape(flipped, base.source) == MorphShapeIssue::Topology);
    CHECK(base.source.AttributeCount() == attributes &&
          CompareMorphShape(turned.source, base.source) == MorphShapeIssue::None);
}

// 새 원본의 위상이 같으면 차이가 그대로 옮겨 가고, 다르면 거절하고 새 원본을 그대로 둔다.
TEST(MorphShapeImport_CarriesToNewSource) {
    SystemAllocator allocator;
    Plate base(allocator);
    Plate shape(allocator);
    Plate next(allocator, true);
    REQUIRE(base.ready && shape.ready && next.ready);
    shape.source.Positions()[3] = Vec3(0.0f, 10.0f, 2.0f);
    shape.SetNormal(shape.CornerOf(1, 2), Tilted);
    REQUIRE(WriteMorphShape(shape.source, "Smile", true, base.source));
    next.source.Positions()[3] = Vec3(0.0f, 20.0f, 0.0f);
    REQUIRE(CarryMorphShape(base.source, "smile", next.source));
    const auto moved = Values(next.source, MeshElement::Vertex, "Morph-Smile");
    const auto tilted = Values(next.source, MeshElement::Corner, "MorphNormal-Smile");
    REQUIRE(moved.Size() == 1u && tilted.Size() == 1u);
    CHECK(moved[0].index == 3u && moved[0].value == Vec3(0.0f, 0.0f, 2.0f) &&
          tilted[0].index == next.CornerOf(1, 2) && tilted[0].value == Tilted - Up);

    const uint32 attributes = next.source.AttributeCount();
    REQUIRE(CarryMorphShape(base.source, "Missing", next.source));
    CHECK(next.source.AttributeCount() == attributes);
    REQUIRE(next.source.AddVertex(Vec3(0.0f, 0.0f, 9.0f)));
    CHECK(CarryMorphShape(base.source, "Smile", next.source).Error() == ErrorCode::InvalidArgument);
    CHECK(Values(next.source, MeshElement::Vertex, "Morph-Smile").Size() == 1u);
}

} // namespace morph_shape_import_tests_file
