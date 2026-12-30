#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Mesh/SkeletalMesh/SkeletalMeshSourceLod.h>
#include <MeshSource/MeshSource.h>
#include <MeshSource/Tests/MeshSourceTestSupport.h>
#include <MeshTools/Import/MorphShapeImport.h>
#include <MeshTools/Import/MorphTargetImport.h>
#include <MeshTools/MorphTargetEditing.h>
#include <TestSupport/Test.h>

// 스킨 메시에 morph target을 파일로 넣는 데이터 단계의 시험이다(Docs/Design/MeshEditor 17.10절
// MX9f3 1·2·4): 원본 고르기, 파일 기록, 새 원본으로 옮기기, 이름 바꾸기와 지우기.
namespace morph_target_import_tests_file {

using namespace rocks;

namespace {

struct ImportRig {
    ImportRig() noexcept : names(allocator), mesh(allocator) {
        ready = names.Initialize().IsOk();
        for (uint32 lod = 0; ready && lod < 3; ++lod) {
            SkeletalMeshSourceLod made(allocator);
            made.hasSource = lod != 1;
            made.build.recomputeNormals = false;
            // 기본값은 줄이는 설정이다. 줄이지 않는 LOD로 둔다.
            made.reduction.baseLod = static_cast<int32>(lod);
            made.reduction.percentTriangles = 1.0f;
            made.reduction.percentVertices = 1.0f;
            ready = mesh.sourceLods.TryPushBack(Move(made)).IsOk();
        }
    }

    Name Of(StringView text) noexcept {
        const auto name = names.TryIntern(text);
        return name ? name.Value() : Name{};
    }

    MeshLodImportFile File(StringView path) noexcept {
        MeshLodImportFile file(allocator);
        CHECK(file.root.TryAssign("Project") && file.path.TryAssign(path));
        return file;
    }

    // 정점 수로 어느 원본인지 가리는 값이다.
    MeshSourceData Data(uint32 vertices) noexcept {
        MeshSourceData data(allocator);
        data.vertexCount = vertices;
        return data;
    }

    // LOD lod에 기록된 name의 파일이다. 없으면 빈 글이다.
    StringView FileOf(uint32 lod, StringView name) noexcept {
        const SkeletalMeshMorphFile* const entry = FindMorphFile(mesh.sourceLods[lod], Of(name));
        return entry != nullptr ? entry->file.path.View() : StringView();
    }

    SystemAllocator allocator;
    NamePool names;
    SkeletalMesh mesh;
    bool ready = false;
};

// 원본 mesh에 2번 정점을 height만큼 올린 morph name을 넣는다.
bool AddMorph(MeshSource& mesh, StringView name, float height) noexcept {
    MeshSource shape(mesh.GetAllocator());
    if (!shape.CopyFrom(mesh)) {
        return false;
    }

    shape.Positions()[2].z += height;
    return WriteMorphShape(shape, name, MorphShapeNormals::Ignore, mesh).IsOk();
}

// morph name이 옮기는 첫 정점의 높이다. 없으면 0이다.
float HeightOf(const MeshSource& mesh, StringView attribute) noexcept {
    const uint32 found = mesh.FindAttribute(MeshElement::Vertex, attribute);
    const Span<const MeshSparseVec3> values =
        found != MeshNoAttribute ? mesh.SparseValues(found) : Span<const MeshSparseVec3>();
    return values.IsEmpty() ? 0.0f : values[0].value.z;
}

} // namespace

// 쿠킹이 읽는 원본에 넣는다. 원본이 없는 LOD에는 넣을 수 없다.
TEST(MorphTargetImport_FindsTheCookSource) {
    ImportRig rig;
    REQUIRE(rig.ready);
    SkeletalMeshSourceLod& first = rig.mesh.sourceLods[0];
    CHECK(FindMorphTargetBase(rig.mesh, 0).source == &first.source &&
          FindMorphTargetBase(rig.mesh, 0).normals);
    first.build.recomputeNormals = true;
    CHECK(!FindMorphTargetBase(rig.mesh, 0).normals);
    CHECK(FindMorphTargetBase(rig.mesh, 1).source == nullptr &&
          FindMorphTargetBase(rig.mesh, 3).source == nullptr);
    // 줄여 구운 LOD는 구운 원본이고, 노멀은 원본의 것이다.
    first.hasBakedSource = true;
    first.reduction.percentTriangles = 0.5f;
    CHECK(FindMorphTargetBase(rig.mesh, 0).source == &first.bakedSource &&
          FindMorphTargetBase(rig.mesh, 0).normals);
}

// 원본을 바꾸고 파일을 적는다. 같은 이름(대소문자 무시)이면 기록을 바꾼다.
TEST(MorphTargetImport_RecordsFiles) {
    ImportRig rig;
    REQUIRE(rig.ready);
    REQUIRE(ImportMorphTarget(rig.mesh, 0, rig.Of("Smile"), rig.Data(4), rig.File("Art/A.glb")));
    REQUIRE(ImportMorphTarget(rig.mesh, 0, rig.Of("Blink"), rig.Data(5), rig.File("Art/B.glb")));
    REQUIRE(ImportMorphTarget(rig.mesh, 2, rig.Of("Smile"), rig.Data(6), rig.File("Art/C.glb")));
    CHECK(rig.mesh.sourceLods[0].source.vertexCount == 5u &&
          rig.mesh.sourceLods[2].source.vertexCount == 6u);
    CHECK(rig.FileOf(0, "Smile") == "Art/A.glb" && rig.FileOf(0, "Blink") == "Art/B.glb" &&
          rig.FileOf(2, "Smile") == "Art/C.glb" && rig.FileOf(2, "Blink").IsEmpty());
    REQUIRE(ImportMorphTarget(rig.mesh, 0, rig.Of("SMILE"), rig.Data(7), rig.File("Art/D.glb")));
    CHECK(rig.mesh.sourceLods[0].morphFiles.Size() == 2u && rig.FileOf(0, "Smile") == "Art/D.glb");

    // 줄여 구운 LOD는 구운 원본만 바뀐다.
    SkeletalMeshSourceLod& baked = rig.mesh.sourceLods[2];
    baked.hasBakedSource = true;
    baked.reduction.percentTriangles = 0.5f;
    REQUIRE(ImportMorphTarget(rig.mesh, 2, rig.Of("Smile"), rig.Data(8), rig.File("Art/E.glb")));
    CHECK(baked.source.vertexCount == 6u && baked.bakedSource.vertexCount == 8u);

    CHECK(ImportMorphTarget(rig.mesh, 1, rig.Of("Smile"), rig.Data(9), rig.File("Art/F.glb"))
                  .Error() == ErrorCode::InvalidArgument &&
          ImportMorphTarget(rig.mesh, 0, Name{}, rig.Data(9), rig.File("Art/F.glb")).Error() ==
              ErrorCode::InvalidArgument);
    CHECK(rig.mesh.sourceLods[1].morphFiles.IsEmpty() &&
          rig.mesh.sourceLods[0].source.vertexCount == 7u);
}

// 토폴로지가 같으면 새 원본으로 옮기고 같은 이름의 것을 이긴다. 다르거나 옛 원본에 없으면 빠진다.
TEST(MorphTargetImport_CarriesToNewSource) {
    ImportRig rig;
    REQUIRE(rig.ready);
    MeshSource previous(rig.allocator);
    REQUIRE(mesh_source_test::BuildQuad(previous) && AddMorph(previous, "Smile", 3.0f));
    MeshSource fresh(rig.allocator);
    REQUIRE(mesh_source_test::BuildQuad(fresh) && AddMorph(fresh, "Smile", 9.0f));
    for (const StringView name : {StringView("Smile"), StringView("Lost")}) {
        REQUIRE(ImportMorphTarget(rig.mesh, 0, rig.Of(name), rig.Data(4), rig.File("Art/A.glb")));
    }

    const auto& files = rig.mesh.sourceLods[0].morphFiles;
    CarriedMorphs carried(rig.allocator);
    REQUIRE(CarryMorphTargets(files.View(), previous, rig.names, fresh, carried));
    CHECK(HeightOf(fresh, "Morph-Smile") == 3.0f);
    REQUIRE(carried.kept.Size() == 1u && carried.dropped.Size() == 1u);
    CHECK(carried.kept[0] == rig.Of("Smile") && carried.dropped[0] == rig.Of("Lost"));

    MeshSource larger(rig.allocator);
    REQUIRE(mesh_source_test::BuildQuad(larger) && AddMorph(larger, "Smile", 9.0f) &&
            larger.AddVertex(Vec3(0.0f, 0.0f, 0.0f)));
    CarriedMorphs lost(rig.allocator);
    REQUIRE(CarryMorphTargets(files.View(), previous, rig.names, larger, lost));
    // 새 파일의 같은 이름 morph는 그대로 남는다.
    CHECK(lost.kept.IsEmpty() && lost.dropped.Size() == 2u &&
          HeightOf(larger, "Morph-Smile") == 9.0f);
}

// 이름 바꾸기와 지우기는 모든 LOD의 기록을 함께 고친다.
TEST(MorphTargetImport_RecordsFollowEdits) {
    ImportRig rig;
    REQUIRE(rig.ready);
    for (const uint32 lod : {0u, 2u}) {
        MeshSourceData data = rig.Data(4);
        MeshAttributeRecord record;
        record.element = MeshElement::Vertex;
        record.name = rig.Of("Morph-Smile");
        REQUIRE(data.attributes.TryPushBack(Move(record)));
        REQUIRE(ImportMorphTarget(rig.mesh, lod, rig.Of("Smile"), Move(data),
                                  rig.File(lod == 0 ? "Art/A.glb" : "Art/C.glb")));
    }

    REQUIRE(RenameMorphTarget(rig.mesh, rig.names, rig.Of("Smile"), "Grin"));
    CHECK(rig.FileOf(0, "Grin") == "Art/A.glb" && rig.FileOf(2, "Grin") == "Art/C.glb" &&
          rig.FileOf(0, "Smile").IsEmpty());
    const Name grin = rig.Of("Grin");
    REQUIRE(RemoveMorphTargets(rig.mesh, rig.names, Span<const Name>(&grin, 1)));
    CHECK(rig.mesh.sourceLods[0].morphFiles.IsEmpty() &&
          rig.mesh.sourceLods[2].morphFiles.IsEmpty());
}

} // namespace morph_target_import_tests_file
