// asset-import-lod를 디스크 프로젝트에서 부르는 시험이다(Docs/Design/MeshEditor 10.15절). LOD를
// 메시에 넣는 규칙 자체는 MeshTools의 시험이 보고, 여기서는 인수, 저장된 결과, 실패할 때 디스크가
// 그대로인지를 본다.
#include "MeshLodCommandScene.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Platform/Memory.h>
#include <TestSupport/Test.h>

namespace rocks::mesh_lod_import_commandlet_tests_file {

namespace {

using namespace rocks::commandlet_host;
using namespace rocks::commandlet_test;

constexpr StringView Rock = "/Game/Rock";
constexpr StringView RockFile = "Rock.rasset";

// 섹션 Stone과 Moss인 메시다.
bool MakeRock(MeshLodCommandScene& scene) noexcept {
    return scene.ready && scene.WriteGltf("Rock.gltf", {"Stone", "Moss"}) &&
           scene.ImportMesh(Rock, "Rock.gltf");
}

} // namespace

TEST(MeshLodCommand_Usage) {
    MeshLodCommandScene scene("lod-command-usage");
    REQUIRE(scene.ready);
    CHECK(scene.Run({}) == 2);
    CHECK((scene.captured.out.IsEmpty() && scene.HasError("usage: asset-import-lod")));
    CHECK(scene.Run({Rock, "1"}) == 2);
    CHECK(scene.Run({Rock, "1", "a.glb", "b.glb"}) == 2);
    CHECK(scene.Run({Rock, "1", ""}) == 2);
    for (const StringView lod : {"0", "8", "9", "12", "-1", "x", "1.0"}) {
        CHECK(scene.Run({Rock, lod, "a.glb"}) == 2);
    }

    CHECK(scene.Run({Rock, "1", "a.glb", "--unknown=1"}) == 2);
    CHECK(scene.Run({Rock, "1", "a.glb", "--wait="}) == 2);
    CHECK(scene.Run({Rock, "1", "a.glb", "--wait=1", "--wait=2"}) == 2);
    CHECK(scene.Run({Rock, "1", "a.glb", "--wait=soon"}) == 2);

    const StringView help[] = {"--help"};
    CommandletOutput output = scene.captured.Output();
    auto helped = RunMeshLodImportCommand(&scene.context, help, output);
    CHECK((helped && helped.Value() == 0 && scene.HasOutput("usage: asset-import-lod")));
    CHECK(RunMeshLodImportCommand(nullptr, help, output).Error() == ErrorCode::InvalidArgument);
    MeshLodCommandContext empty;
    CHECK(RunMeshLodImportCommand(&empty, help, output).Error() == ErrorCode::InvalidArgument);
}

// LOD를 더하고 저장한다. 같은 이름의 섹션은 있던 슬롯을 쓰고 새 이름은 슬롯을 더한다.
TEST(MeshLodCommand_AddsALod) {
    MeshLodCommandScene scene("lod-command-add");
    REQUIRE(MakeRock(scene));
    REQUIRE(scene.WriteGltf("RockLod1.gltf", {"Moss", "Card"}));
    CHECK(scene.ImportLod(Rock, "1", "RockLod1.gltf") == 0);
    CHECK(scene.HasOutput("asset-import-lod: /Game/Rock "));
    CHECK(scene.captured.error.IsEmpty());

    SavedMesh saved(scene.allocator);
    REQUIRE(scene.Read(Rock, 1, saved));
    CHECK(saved.lodCount == 2);
    CHECK(saved.triangles == 2);
    CHECK(saved.slots.View() == "Stone,Moss,Card");
    CHECK(saved.shadows.View() == "11");
    CHECK(!saved.importedWithBase);
    CHECK(!saved.recomputesNormals);
    CHECK(StringView(saved.file.View()).EndsWith("RockLod1.gltf"));

    REQUIRE(scene.Read(Rock, 0, saved));
    CHECK((saved.importedWithBase && saved.file.IsEmpty()));
}

// 파일에 접선이 없으면 새 LOD가 계산한다. 법선이 없는 glTF는 읽기가 면의 법선을 채우므로(glTF
// 규칙), 법선은 다시 계산하지 않는다.
TEST(MeshLodCommand_FileWithoutNormals) {
    MeshLodCommandScene scene("lod-command-normals");
    REQUIRE(MakeRock(scene));
    REQUIRE(scene.WriteGltf("Flat.gltf", {"Stone"}, false));
    CHECK(scene.ImportLod(Rock, "1", "Flat.gltf") == 0);
    SavedMesh saved(scene.allocator);
    REQUIRE(scene.Read(Rock, 1, saved));
    CHECK((saved.triangles == 1 && !saved.recomputesNormals && saved.recomputesTangents));
}

// 다시 부르면 그 LOD만 바꾸고, 화면 크기와 이름이 같은 섹션의 값을 지킨다. 기본 메시를 다시
// 임포트해도 LOD는 남는다.
TEST(MeshLodCommand_ReplacesALod) {
    MeshLodCommandScene scene("lod-command-replace");
    REQUIRE(MakeRock(scene));
    REQUIRE((scene.WriteGltf("A.gltf", {"Stone", "Moss"}) && scene.WriteGltf("B.gltf", {"Moss"})));
    REQUIRE(scene.ImportLod(Rock, "1", "A.gltf") == 0);
    REQUIRE(scene.ImportLod(Rock, "2", "A.gltf") == 0);
    REQUIRE(scene.Set(
        Rock, {"autoComputeLodScreenSize=false", "sourceLods[1].screenSize.defaultValue=0.25"}));
    SavedMesh saved(scene.allocator);
    REQUIRE(scene.Read(Rock, 1, saved));
    REQUIRE(saved.screenSize == 0.25f);

    CHECK(scene.ImportLod(Rock, "1", "B.gltf") == 0);
    REQUIRE(scene.Read(Rock, 1, saved));
    CHECK((saved.lodCount == 3 && saved.triangles == 1 && saved.screenSize == 0.25f));
    CHECK(StringView(saved.file.View()).EndsWith("B.gltf"));
    REQUIRE(scene.Read(Rock, 2, saved));
    CHECK((saved.triangles == 2 && StringView(saved.file.View()).EndsWith("A.gltf")));

    REQUIRE(scene.Reimport(Rock));
    REQUIRE(scene.Read(Rock, 1, saved));
    CHECK((saved.lodCount == 3 && saved.triangles == 1 && saved.screenSize == 0.25f));
}

// 이름이 같은 섹션은 차례가 바뀌어도 그림자 설정을 지킨다.
TEST(MeshLodCommand_KeepsSectionValues) {
    MeshLodCommandScene scene("lod-command-sections");
    REQUIRE(MakeRock(scene));
    REQUIRE((scene.WriteGltf("A.gltf", {"Stone", "Moss"}) &&
             scene.WriteGltf("B.gltf", {"Moss", "Card", "Stone"})));
    REQUIRE(scene.ImportLod(Rock, "1", "A.gltf") == 0);
    SavedMesh saved(scene.allocator);
    REQUIRE((scene.Read(Rock, 1, saved) && saved.shadows.View() == "11"));

    REQUIRE(saved.entries.Size() == 2);
    auto assignment =
        TryFormat(scene.allocator, "sectionInfo[{}].info.castShadow=false", saved.entries[1]);
    REQUIRE((assignment && scene.Set(Rock, {assignment.Value().View()})));
    REQUIRE((scene.Read(Rock, 1, saved) && saved.shadows.View() == "10"));

    CHECK(scene.ImportLod(Rock, "1", "B.gltf") == 0);
    REQUIRE(scene.Read(Rock, 1, saved));
    CHECK(saved.shadows.View() == "011");
    CHECK(saved.slots.View() == "Stone,Moss,Card");
}

// 실패하면 디스크의 메시는 byte까지 그대로다.
TEST(MeshLodCommand_FailuresLeaveTheMesh) {
    MeshLodCommandScene scene("lod-command-failures");
    REQUIRE(MakeRock(scene));
    REQUIRE((scene.WriteGltf("Good.gltf", {"Stone"}) && scene.WriteGltf("Empty.gltf", {}) &&
             scene.project.WriteFile("Broken.gltf", "{ not a mesh") &&
             scene.project.WriteFile("Notes.txt", "notes")));
    Array<uint8> before(scene.allocator);
    REQUIRE(scene.ReadBytes(RockFile, before));
    REQUIRE(scene.MakeAsset("SkeletalMesh", "/Game/Hero"));

    CHECK(scene.ImportLod("/Game/Hero", "1", "Good.gltf") == 1);
    CHECK(scene.HasError("Unsupported: /Game/Hero: the asset is not a static mesh"));
    CHECK(scene.ImportLod("/Game/Missing", "1", "Good.gltf") == 1);
    CHECK(scene.HasError("/Game/Missing"));
    CHECK(scene.ImportLod(Rock, "2", "Good.gltf") == 1);
    CHECK(scene.HasError("the mesh has 1 LODs, so LOD 2 cannot be added yet"));
    CHECK(scene.ImportLod(Rock, "1", "Notes.txt") == 1);
    CHECK(scene.HasError("UnsupportedSourceFormat"));
    CHECK(scene.ImportLod(Rock, "1", "Nothing.gltf") == 1);
    CHECK(scene.HasError("MissingSource"));
    CHECK(scene.ImportLod(Rock, "1", "Broken.gltf") == 1);
    CHECK(scene.HasError("InvalidSource"));
    CHECK(scene.ImportLod(Rock, "1", "Empty.gltf") == 1);
    CHECK(scene.captured.out.IsEmpty());

    constexpr StringView Unknown[] = {"NoSuchModule"};
    MeshLodCommandContext unknownReader{&scene.assets, Unknown};
    auto good = TryFormat(scene.allocator, "{}/Good.gltf", scene.project.root.Root());
    REQUIRE(good);
    const StringView args[] = {Rock, "1", good.Value().View(), scene.projectArgument.View()};
    CommandletOutput output = scene.captured.Output();
    auto failed = RunMeshLodImportCommand(&unknownReader, args, output);
    CHECK((failed && failed.Value() == 1 && scene.HasError("NoSuchModule")));

    {
        EditSession holder(scene.assets);
        auto failure = Result<int32>::Success(1);
        REQUIRE(OpenSession(output, scene.allocator, "lod-test", scene.project.root.Root(),
                            StringView(), StringView(), true, holder, failure));
        CHECK(scene.ImportLod(Rock, "1", "Good.gltf") == 1);
        CHECK(scene.HasError("Busy"));
    }

    Array<uint8> after(scene.allocator);
    REQUIRE(scene.ReadBytes(RockFile, after));
    CHECK((before.Size() == after.Size() &&
           platform::MemoryEquals(before.Data(), after.Data(), before.Size())));

    CHECK(scene.ImportLod(Rock, "1", "Good.gltf") == 0);
}

} // namespace rocks::mesh_lod_import_commandlet_tests_file
