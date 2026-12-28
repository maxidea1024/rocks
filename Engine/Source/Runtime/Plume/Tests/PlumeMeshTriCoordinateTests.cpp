#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Plume/PlumeEngineTypes.h>
#include <Plume/PlumeTypeEditorDefault.h>
#include <Plume/PlumeTypeRegistry.h>
#include <TestSupport/Test.h>

// 메시 포트 삼각형 좌표 struct
// 시험이다(Docs/Design/Plume/09-DataPorts/09.20.8-Pu8g3SampleTables.ko.md — UE FMeshTriCoordinate):
// 성분 이름·차례·offset·크기, 다시 등록해도 같은 번호, 타입 편집기 기본값은 모든 byte 0(UE C++
// 생성자의 Tri −1은 옮기지 않는다).
namespace plume_mesh_tri_coordinate_tests_file {

using namespace rocks;

namespace {

constexpr uint32 TriCoordinateBytes = 16;

Allocator& TriCoordinateAllocator() noexcept {
    static SystemAllocator allocator;
    return allocator;
}

} // namespace

TEST(Plume_MeshTriCoordinateLayout) {
    REQUIRE(RegisterPlumeEngineTypes());
    auto coordinate = PlumeTypeRegistry::Find(PlumeMeshTriCoordinateTypeName);
    REQUIRE(coordinate);
    const Span<const PlumeStructMember> members =
        PlumeTypeRegistry::StructMembers(coordinate.Value());
    REQUIRE(members.Size() == 2);
    CHECK(members[0].name == "Tri" && members[0].type == PlumeTypes::Int);
    CHECK(members[1].name == "BaryCoord" && members[1].type == PlumeTypes::Vec3);
    const PlumeTypeLayout* layout = PlumeTypeRegistry::Layout(coordinate.Value());
    REQUIRE(layout != nullptr);
    CHECK(layout->valueBytes == TriCoordinateBytes);
    REQUIRE(layout->int32Offsets.Size() == 1 && layout->floatOffsets.Size() == 3);
    CHECK(layout->int32Offsets[0] == 0);
    CHECK(layout->floatOffsets[0] == 4 && layout->floatOffsets[1] == 8 &&
          layout->floatOffsets[2] == 12);
    CHECK(!PlumeTypeRegistry::ClearsEachFrame(coordinate.Value()));
}

TEST(Plume_MeshTriCoordinateReregister) {
    // 엔진 타입 등록은 여러 번 불려도 같은 번호를 준다(Find가 처음 찾을 때도 등록을 부른다).
    REQUIRE(RegisterPlumeEngineTypes());
    auto first = PlumeTypeRegistry::Find(PlumeMeshTriCoordinateTypeName);
    REQUIRE(first);
    REQUIRE(RegisterPlumeEngineTypes());
    auto second = PlumeTypeRegistry::Find(PlumeMeshTriCoordinateTypeName);
    REQUIRE(second);
    CHECK(first.Value() == second.Value());
}

TEST(Plume_MeshTriCoordinateEditorDefault) {
    REQUIRE(RegisterPlumeEngineTypes());
    auto coordinate = PlumeTypeRegistry::Find(PlumeMeshTriCoordinateTypeName);
    REQUIRE(coordinate);
    Array<uint8> bytes(TriCoordinateAllocator());
    REQUIRE(PlumeTypeEditorDefaultBytes(coordinate.Value(), bytes));
    REQUIRE(bytes.Size() == TriCoordinateBytes);
    for (const uint8 value : bytes) {
        CHECK(value == 0);
    }

    CHECK(PlumeTypeEditorDefaultIsZero(coordinate.Value()));
}

} // namespace plume_mesh_tri_coordinate_tests_file
