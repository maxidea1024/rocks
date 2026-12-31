#include "MeshLodImportTestSupport.h"

#include <Base/InitializerList.h>
#include <Material/Material.generated.h>
#include <Mesh/SkeletalMesh/Clothing/ClothingData.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <MeshSource/Tests/MeshSourceTestSupport.h>
#include <MeshTools/Clothing/ClothingEditing.h>
#include <MeshTools/Import/InterchangeMesh.h>
#include <MeshTools/Import/MeshFileReaderRegistry.h>
#include <MeshTools/Import/MeshLodImport.h>
#include <MeshTools/Import/SkeletalContentImport.h>
#include <MeshTools/Import/SkeletalMeshLodImport.h>
#include <MeshTools/MeshSectionEditing.h>
#include <TestSupport/Test.h>

// LOD 하나를 파일에서 읽은 원본으로 만들거나 바꾸는 규칙의 시험이다(Docs/Design/MeshEditor
// 10.14절 8): 새 LOD·있는 LOD·생성 LOD, 슬롯 이름 맞추기와 섹션 정보 옮기기, 상한, 스킨 메시의 본
// 검사와 본 번호 바꾸기, 가중치 프로필 옮기기, 천 바인딩 다시 붙이기, 읽기 등록부.
using namespace rocks;
namespace mesh_lod_import_tests_file {
namespace {

using namespace rocks::skinned_mesh_test;
using mesh_lod_import_test::LodScene;

// 메시 본은 사슬 ba → bb → bc이고, 파일의 본은 그 부분집합이 다른 번호로 온다.
constexpr uint32 SceneBones = 3;

MeshSectionInfoEntry Section(int32 lod, int32 section, int32 slot, bool shadow) noexcept {
    MeshSectionInfoEntry entry;
    entry.lod = lod;
    entry.section = section;
    entry.info.materialIndex = slot;
    entry.info.castShadow = shadow;
    return entry;
}

} // namespace

// 끝 번호면 새 LOD가 생긴다: 재계산 플래그, 자기 번호의 축소 기준, 파일 기록, 없는 이름의 슬롯.
TEST(MeshLodImport_AddsStaticLod) {
    LodScene<StaticMesh> scene;
    REQUIRE(scene.ready);
    MeshSource quad(scene.allocator);
    REQUIRE(mesh_source_test::BuildQuad(quad));
    REQUIRE(scene.Edit([&](StaticMesh& mesh, const MeshLodImportContext& context) noexcept {
        StaticMeshSourceLod base(scene.allocator);
        base.hasSource = true;
        base.importedWithBase = true;
        REQUIRE(mesh.sourceLods.TryPushBack(Move(base)) && scene.AddSlot(mesh, "Body") &&
                mesh.sectionInfo.TryPushBack(Section(0, 0, 0, false)));
        mesh.lightMapCoordinateIndex = 2;
        const StringView groups[] = {"Trim", "Body", "Trim"};
        MeshLodImportInput input = scene.Input(quad, groups, {});
        input.recomputeTangents = true;
        REQUIRE(ImportStaticMeshLod(mesh, context, 1, Move(input)));
        REQUIRE(mesh.sourceLods.Size() == 2);
        const StaticMeshSourceLod& lod = mesh.sourceLods[1];
        CHECK(lod.hasSource && lod.source.vertexCount == 4 && !lod.importedWithBase &&
              !lod.hasBakedSource && lod.build.recomputeTangents && !lod.build.recomputeNormals &&
              lod.build.dstLightmapIndex == 2 && lod.reduction.baseLod == 1 &&
              !IsStaticMeshLodGenerated(lod) && lod.importFile.path.View() == "Art/Lod.glb" &&
              lod.importFile.root.View() == "Project");
        CHECK(mesh.sourceLods[0].importedWithBase);
        REQUIRE(mesh.materialSlots.Size() == 2);
        CHECK(mesh.materialSlots[1].slotName == scene.Intern("Trim") &&
              mesh.materialSlots[1].importedSlotName == scene.Intern("Trim") &&
              mesh.materialSlots[1].material.Handle() == ObjectHandle{});
        const MeshSectionInfo first = SectionInfoForEdit(mesh.sectionInfo.View(), 1, 0);
        const MeshSectionInfo second = SectionInfoForEdit(mesh.sectionInfo.View(), 1, 1);
        const MeshSectionInfo third = SectionInfoForEdit(mesh.sectionInfo.View(), 1, 2);
        CHECK(first.materialIndex == 1 && second.materialIndex == 0 && third.materialIndex == 1 &&
              first.castShadow && second.castShadow);
        // LOD 0의 항목은 그대로다.
        CHECK(!SectionInfoForEdit(mesh.sectionInfo.View(), 0, 0).castShadow);
    }));
}

// 있는 LOD: 빌드·축소 설정을 지키고, 이름이 같은 묶음의 섹션 정보가 새 번호로 따라간다.
TEST(MeshLodImport_ReplacesStaticLod) {
    LodScene<StaticMesh> scene;
    REQUIRE(scene.ready);
    MeshSource quad(scene.allocator);
    REQUIRE(mesh_source_test::BuildQuad(quad));
    REQUIRE(scene.Edit([&](StaticMesh& mesh, const MeshLodImportContext& context) noexcept {
        for (uint32 index = 0; index < 3; ++index) {
            StaticMeshSourceLod lod(scene.allocator);
            lod.hasSource = true;
            lod.importedWithBase = index < 2;
            // 기본값은 참이다. 거짓으로 두어야 파일에 법선이 없어도 설정이 남는지 보인다.
            lod.build.recomputeNormals = false;
            lod.build.useFullPrecisionUVs = true;
            lod.reduction.percentTriangles = 0.5f;
            REQUIRE(mesh.sourceLods.TryPushBack(Move(lod)));
        }

        REQUIRE(scene.AddSlot(mesh, "A") && scene.AddSlot(mesh, "B"));
        for (const MeshSectionInfoEntry& entry :
             {Section(1, 0, 1, false), Section(1, 1, 0, true), Section(2, 0, 1, false)}) {
            REQUIRE(mesh.sectionInfo.TryPushBack(entry));
        }

        const StringView previous[] = {"A", "B"};
        const StringView groups[] = {"B", "A", "C"};
        MeshLodImportInput input = scene.Input(quad, groups, previous);
        input.recomputeNormals = true;
        REQUIRE(ImportStaticMeshLod(mesh, context, 1, Move(input)));
        REQUIRE(mesh.sourceLods.Size() == 3 && mesh.materialSlots.Size() == 3);
        const StaticMeshSourceLod& lod = mesh.sourceLods[1];
        CHECK(lod.build.useFullPrecisionUVs && !lod.build.recomputeNormals &&
              lod.reduction.percentTriangles == 0.5f && !lod.importedWithBase &&
              lod.source.vertexCount == 4);
        const Span<const MeshSectionInfoEntry> table = mesh.sectionInfo.View();
        const MeshSectionInfo b = SectionInfoForEdit(table, 1, 0);
        const MeshSectionInfo a = SectionInfoForEdit(table, 1, 1);
        CHECK(b.materialIndex == 0 && b.castShadow && a.materialIndex == 1 && !a.castShadow);
        CHECK(SectionInfoForEdit(table, 1, 2).materialIndex == 2);
        CHECK(!SectionInfoForEdit(table, 2, 0).castShadow &&
              mesh.sourceLods[2].reduction.percentTriangles == 0.5f);
    }));
}

// 원본 없이 만들던 LOD에 원본을 넣으면 축소 설정이 기본값이다(임포트한 원본이 다시 줄지 않는다).
TEST(MeshLodImport_GeneratedLodStopsReducing) {
    LodScene<StaticMesh> scene;
    REQUIRE(scene.ready);
    MeshSource quad(scene.allocator);
    REQUIRE(mesh_source_test::BuildQuad(quad));
    REQUIRE(scene.Edit([&](StaticMesh& mesh, const MeshLodImportContext& context) noexcept {
        StaticMeshSourceLod base(scene.allocator);
        base.hasSource = true;
        StaticMeshSourceLod generated(scene.allocator);
        generated.reduction.percentTriangles = 0.25f;
        generated.build.useFullPrecisionUVs = true;
        REQUIRE(mesh.sourceLods.TryPushBack(Move(base)) &&
                mesh.sourceLods.TryPushBack(Move(generated)));
        const StringView groups[] = {"A"};
        REQUIRE(ImportStaticMeshLod(mesh, context, 1, scene.Input(quad, groups, {})));
        const StaticMeshSourceLod& lod = mesh.sourceLods[1];
        CHECK(lod.hasSource && lod.reduction.percentTriangles == 1.0f &&
              lod.reduction.baseLod == 1 && lod.build.useFullPrecisionUVs);
    }));
}

// 줄여 만들던 LOD에 원본을 넣으면, 기준 LOD에서 이어받아 보이던 섹션 값이 이름을 따라 남는다.
TEST(MeshLodImport_GeneratedLodKeepsInheritedSections) {
    LodScene<StaticMesh> scene;
    REQUIRE(scene.ready);
    MeshSource quad(scene.allocator);
    REQUIRE(mesh_source_test::BuildQuad(quad));
    REQUIRE(scene.Edit([&](StaticMesh& mesh, const MeshLodImportContext& context) noexcept {
        // LOD 2는 LOD 1을 줄인다. LOD 0의 값은 LOD 1과 반대라, 이어받지 않으면 결과가 다르다.
        for (uint32 index = 0; index < 3; ++index) {
            StaticMeshSourceLod lod(scene.allocator);
            lod.hasSource = index < 2;
            lod.source.polygonGroupCount = index < 2 ? 2 : 0;
            lod.reduction.baseLod = index == 0 ? 0 : 1;
            lod.reduction.percentTriangles = index == 2 ? 0.25f : 1.0f;
            REQUIRE(mesh.sourceLods.TryPushBack(Move(lod)));
        }

        REQUIRE(scene.AddSlot(mesh, "A") && scene.AddSlot(mesh, "B"));
        for (const MeshSectionInfoEntry& entry :
             {Section(0, 0, 0, true), Section(0, 1, 1, false), Section(1, 0, 0, false),
              Section(1, 1, 1, true)}) {
            REQUIRE(mesh.sectionInfo.TryPushBack(entry));
        }

        const StringView previous[] = {"A", "B"};
        const StringView groups[] = {"B", "A"};
        REQUIRE(ImportStaticMeshLod(mesh, context, 2, scene.Input(quad, groups, previous)));
        const MeshSectionInfo b = StaticMeshSectionInfoForEdit(mesh, 2, 0);
        const MeshSectionInfo a = StaticMeshSectionInfoForEdit(mesh, 2, 1);
        CHECK(b.materialIndex == 1 && b.castShadow && a.materialIndex == 0 && !a.castShadow);
    }));
}

// 화면 크기를 손으로 정하는 메시면 새 LOD는 앞 LOD의 절반이다(0이면 골라지지 않는다).
TEST(MeshLodImport_ManualScreenSize) {
    LodScene<StaticMesh> scene;
    REQUIRE(scene.ready);
    MeshSource quad(scene.allocator);
    REQUIRE(mesh_source_test::BuildQuad(quad));
    REQUIRE(scene.Edit([&](StaticMesh& mesh, const MeshLodImportContext& context) noexcept {
        StaticMeshSourceLod base(scene.allocator);
        base.hasSource = true;
        base.screenSize.defaultValue = 1.0f;
        REQUIRE(mesh.sourceLods.TryPushBack(Move(base)));
        mesh.autoComputeLodScreenSize = false;
        const StringView groups[] = {"A"};
        REQUIRE(ImportStaticMeshLod(mesh, context, 1, scene.Input(quad, groups, {})) &&
                ImportStaticMeshLod(mesh, context, 2, scene.Input(quad, groups, {})));
        CHECK(mesh.sourceLods[0].screenSize.defaultValue == 1.0f &&
              mesh.sourceLods[1].screenSize.defaultValue == 0.5f &&
              mesh.sourceLods[2].screenSize.defaultValue == 0.25f);
    }));
}

// 스킨 LOD는 새것·생성·줄이던 것 모두 "줄이지 않음"이 된다. 빌드 설정과 뺄 본 목록은 남는다.
TEST(MeshLodImport_SkeletalLodStopsReducing) {
    LodScene<SkeletalMesh> scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Edit([&](SkeletalMesh& mesh, const MeshLodImportContext& context) noexcept {
        REQUIRE(ChainBones(scene.names, SceneBones, mesh.bones));
        MeshSource quad(scene.allocator);
        REQUIRE(mesh_source_test::BuildQuad(quad) && RigidWeights(quad, 1) != MeshNoAttribute);
        for (uint32 index = 0; index < 3; ++index) {
            SkeletalMeshSourceLod lod(scene.allocator);
            lod.hasSource = index != 1;
            lod.screenSize.defaultValue = 1.0f;
            lod.build.useFullPrecisionUVs = true;
            REQUIRE(mesh.sourceLods.TryPushBack(Move(lod)));
        }

        const StringView groups[] = {"A"};
        Array<LostClothBinding> lost(scene.allocator);
        for (uint32 lod = 1; lod <= 3; ++lod) {
            REQUIRE(ImportSkeletalMeshLod(mesh, context, lod, scene.Input(quad, groups, {}), lost));
            CHECK(!IsSkeletalMeshLodGenerated(mesh.sourceLods[lod], static_cast<int32>(lod)) &&
                  mesh.sourceLods[lod].reduction.baseLod == static_cast<int32>(lod) &&
                  mesh.sourceLods[lod].build.useFullPrecisionUVs == (lod < 3));
        }

        while (mesh.sourceLods.Size() < SkeletalMeshMaxLods) {
            SkeletalMeshSourceLod lod(scene.allocator);
            REQUIRE(mesh.sourceLods.TryPushBack(Move(lod)));
        }

        const StringView other[] = {"New"};
        CHECK(ImportSkeletalMeshLod(mesh, context, SkeletalMeshMaxLods,
                                    scene.Input(quad, other, {}), lost)
                      .Error() == ErrorCode::CapacityExceeded &&
              mesh.sourceLods.Size() == SkeletalMeshMaxLods && mesh.materialSlots.Size() == 1);
    }));
}

// 새 원본으로 옮긴 morph target의 파일 기록만 남는다(Docs/Design/MeshEditor 17.10절 MX9f3 4). LOD
// 임포트와 형상만 바꾸기가 같다.
TEST(MeshLodImport_KeepsCarriedMorphFiles) {
    LodScene<SkeletalMesh> scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Edit([&](SkeletalMesh& mesh, const MeshLodImportContext& context) noexcept {
        REQUIRE(ChainBones(scene.names, SceneBones, mesh.bones));
        MeshSource quad(scene.allocator);
        REQUIRE(mesh_source_test::BuildQuad(quad) && RigidWeights(quad, 1) != MeshNoAttribute);
        const Name smile = scene.Intern("Smile");
        for (uint32 index = 0; index < 2; ++index) {
            SkeletalMeshSourceLod lod(scene.allocator);
            lod.hasSource = true;
            for (const Name name : {smile, scene.Intern("Blink")}) {
                SkeletalMeshMorphFile file(scene.allocator);
                file.morph = name;
                REQUIRE(lod.morphFiles.TryPushBack(Move(file)));
            }

            REQUIRE(mesh.sourceLods.TryPushBack(Move(lod)));
        }

        const StringView groups[] = {"A"};
        Array<LostClothBinding> lost(scene.allocator);
        for (uint32 lod = 0; lod < 2; ++lod) {
            MeshLodImportInput input = scene.Input(quad, groups, {});
            input.keptMorphs = Span<const Name>(&smile, 1);
            REQUIRE(lod == 0 ? ImportSkeletalGeometry(mesh, context, Move(input), lost)
                             : ImportSkeletalMeshLod(mesh, context, lod, Move(input), lost));
            const auto& files = mesh.sourceLods[lod].morphFiles;
            CHECK(files.Size() == 1u && files[0].morph == smile);
        }

        // 옮긴 것을 말하지 않으면 모두 지운다.
        REQUIRE(ImportSkeletalMeshLod(mesh, context, 1, scene.Input(quad, groups, {}), lost));
        CHECK(mesh.sourceLods[1].morphFiles.IsEmpty());
    }));
}

// 편집기에서 고친 원본은 섹션 값만 새 묶음을 따라가고, 축소 설정과 파일 기록은 남는다
// (Docs/Design/MeshModeling 3.3절). baked 원본은 옛 원본의 것이라 지운다.
TEST(MeshLodImport_EditingKeepsTheLodRecord) {
    LodScene<SkeletalMesh> scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Edit([&](SkeletalMesh& mesh, const MeshLodImportContext& context) noexcept {
        REQUIRE(ChainBones(scene.names, SceneBones, mesh.bones));
        MeshSource shared(scene.allocator);
        REQUIRE(mesh_source_test::BuildSharedMesh(shared) &&
                RigidWeights(shared, 1) != MeshNoAttribute);
        const Name smile = scene.Intern("Smile");
        for (uint32 index = 0; index < 3; ++index) {
            SkeletalMeshSourceLod lod(scene.allocator);
            lod.hasSource = index != 2;
            lod.hasBakedSource = true;
            lod.importedWithBase = true;
            lod.reduction.percentTriangles = 0.25f;
            lod.reduction.baseLod = static_cast<int32>(index);
            SkeletalMeshMorphFile file(scene.allocator);
            file.morph = smile;
            REQUIRE(lod.importFile.path.TryAssign("Art/Old.glb") &&
                    lod.morphFiles.TryPushBack(Move(file)) &&
                    lod.lodMaterialMap.TryPushBack(SkeletalMeshNoMaterialRemap) &&
                    lod.lodMaterialMap.TryPushBack(0) && lod.sectionsToPrioritize.TryPushBack(1));
            REQUIRE(mesh.sourceLods.TryPushBack(Move(lod)));
        }

        const StringView before[] = {"Body", "Skirt"};
        const StringView after[] = {"Skirt", "Body"};
        Array<LostClothBinding> lost(scene.allocator);
        for (uint32 lod = 0; lod < 2; ++lod) {
            MeshLodImportInput input = scene.Input(shared, after, before);
            input.keptMorphs = Span<const Name>(&smile, 1);
            REQUIRE(EditSkeletalMeshLodSource(mesh, context, lod, Move(input), lost));
            const SkeletalMeshSourceLod& edited = mesh.sourceLods[lod];
            CHECK(edited.source.polygonGroupCount == 2 && !edited.hasBakedSource &&
                  edited.importedWithBase && edited.reduction.percentTriangles == 0.25f &&
                  edited.reduction.baseLod == static_cast<int32>(lod) &&
                  edited.importFile.path.View() == "Art/Old.glb" && edited.morphFiles.Size() == 1);
            REQUIRE(edited.lodMaterialMap.Size() == 2 && edited.sectionsToPrioritize.Size() == 1);
            CHECK(edited.lodMaterialMap[0] == 0 &&
                  edited.lodMaterialMap[1] == SkeletalMeshNoMaterialRemap &&
                  edited.sectionsToPrioritize[0] == 0);
        }

        // 원본이 없는 LOD와 없는 LOD는 고칠 수 없다.
        for (const uint32 lod : {2u, 3u}) {
            CHECK(EditSkeletalMeshLodSource(mesh, context, lod, scene.Input(shared, after, before),
                                            lost)
                      .Error() == ErrorCode::InvalidArgument);
        }

        CHECK(mesh.sourceLods.Size() == 3 && mesh.sourceLods[2].hasBakedSource && lost.IsEmpty());
    }));
}

// 거부: LOD 0·끝을 넘는 번호·LOD 수 상한. 메시는 그대로다.
TEST(MeshLodImport_RejectsLodNumbers) {
    LodScene<StaticMesh> scene;
    REQUIRE(scene.ready);
    MeshSource quad(scene.allocator);
    REQUIRE(mesh_source_test::BuildQuad(quad));
    REQUIRE(scene.Edit([&](StaticMesh& mesh, const MeshLodImportContext& context) noexcept {
        for (uint32 index = 0; index < StaticMeshMaxLods; ++index) {
            StaticMeshSourceLod lod(scene.allocator);
            REQUIRE(mesh.sourceLods.TryPushBack(Move(lod)));
        }

        const StringView groups[] = {"A"};
        const auto importAt = [&](uint32 lod) noexcept {
            return ImportStaticMeshLod(mesh, context, lod, scene.Input(quad, groups, {})).Error();
        };
        CHECK(importAt(0) == ErrorCode::InvalidArgument &&
              importAt(StaticMeshMaxLods + 1) == ErrorCode::InvalidArgument &&
              importAt(StaticMeshMaxLods) == ErrorCode::CapacityExceeded);
        CHECK(mesh.materialSlots.IsEmpty() && mesh.sourceLods.Size() == StaticMeshMaxLods &&
              !mesh.sourceLods[1].hasSource);
    }));
}

namespace {

SkeletonImportBone FileBone(StringView name, int32 parent) noexcept {
    SkeletonImportBone bone;
    bone.name = name;
    bone.parentIndex = parent;
    return bone;
}

} // namespace

// 본 검사 넷과 본 번호 바꾸기다. 맞지 않으면 까닭과 본 이름을 주고 원본은 그대로다.
TEST(MeshLodImport_ChecksAndRemapsBones) {
    LodScene<SkeletalMesh> scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Edit([&](SkeletalMesh& mesh, const MeshLodImportContext&) noexcept {
        REQUIRE(ChainBones(scene.names, SceneBones, mesh.bones));
        MeshSource quad(scene.allocator);
        REQUIRE(mesh_source_test::BuildQuad(quad));
        const uint32 weights = RigidWeights(quad, 1);
        REQUIRE(weights != MeshNoAttribute);
        Array<Name> dropped(scene.allocator);
        SkeletalLodDiagnostic problem;
        const auto prepare = [&](Span<const SkeletonImportBone> bones) noexcept {
            return PrepareSkeletalLodSource(mesh, bones, nullptr, scene.names, quad, dropped,
                                            &problem);
        };
        CHECK(prepare({}).Error() == ErrorCode::InvalidArgument &&
              problem.issue == SkeletalLodIssue::NoBones);
        const SkeletonImportBone root[] = {FileBone("bb", NoParentBone)};
        CHECK(!prepare(root) && problem.issue == SkeletalLodIssue::RootBone &&
              problem.bone == scene.Intern("bb") && problem.expected == scene.Intern("ba"));
        const SkeletonImportBone missing[] = {FileBone("ba", NoParentBone), FileBone("tail", 0)};
        CHECK(!prepare(missing) && problem.issue == SkeletalLodIssue::MissingBone &&
              problem.bone == scene.Intern("tail"));
        const SkeletonImportBone parent[] = {FileBone("ba", NoParentBone), FileBone("bc", 0)};
        CHECK(!prepare(parent) && problem.issue == SkeletalLodIssue::BoneParent &&
              problem.bone == scene.Intern("bc") && problem.found == scene.Intern("ba") &&
              problem.expected == scene.Intern("bb"));
        BoneSocket socket;
        socket.name = scene.Intern("Grip");
        socket.boneName = scene.Intern("bc");
        REQUIRE(mesh.sockets.TryPushBack(Move(socket)));
        const SkeletonImportBone partial[] = {FileBone("ba", NoParentBone), FileBone("bb", 0)};
        CHECK(!prepare(partial) && problem.issue == SkeletalLodIssue::SocketBone &&
              problem.bone == scene.Intern("bc") && problem.found == scene.Intern("Grip"));
        CHECK(quad.Influences(weights, 0)[0].boneIndex == 1);
        // 스켈레톤의 가상 본에 붙은 소켓은 막지 않는다.
        mesh.sockets[0].boneName = scene.Intern("VB bc");
        CHECK(prepare(partial));
        mesh.sockets.Clear();

        // 이름 비교는 대소문자를 가리지 않는다. 파일 1번 본이 메시 1번이 되게 뿌리만 앞에 둔다.
        const SkeletonImportBone full[] = {FileBone("BA", NoParentBone), FileBone("BB", 0),
                                           FileBone("BC", 1)};
        REQUIRE(prepare(full));
        CHECK(problem.issue == SkeletalLodIssue::None &&
              quad.Influences(weights, 3)[0].boneIndex == 1 && dropped.IsEmpty());

        // 형제가 있는 계층에서 번호가 바뀐다.
        BoneInfo sibling(scene.allocator);
        sibling.name = scene.Intern("bd");
        sibling.parentIndex = 0;
        REQUIRE(mesh.bones.bones.TryPushBack(Move(sibling)) &&
                mesh.bones.referencePose.TryPushBack(Transform{}));
        const SkeletonImportBone moved[] = {FileBone("ba", NoParentBone), FileBone("bd", 0)};
        REQUIRE(prepare(moved));
        CHECK(quad.Influences(weights, 0)[0].boneIndex == 3);
    }));
}

// 가중치 프로필은 정점 수가 같을 때만 옮기고, 다르면 이름을 알린다.
TEST(MeshLodImport_CarriesWeightProfiles) {
    LodScene<SkeletalMesh> scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Edit([&](SkeletalMesh& mesh, const MeshLodImportContext&) noexcept {
        REQUIRE(ChainBones(scene.names, SceneBones, mesh.bones));
        SkinWeightProfileInfo profile(scene.allocator);
        profile.name = scene.Intern("Bulky");
        REQUIRE(mesh.skinWeightProfiles.TryPushBack(Move(profile)));
        MeshSource previous(scene.allocator);
        REQUIRE(mesh_source_test::BuildQuad(previous) &&
                RigidWeights(previous, 0) != MeshNoAttribute);
        const uint32 bulky = AddWeights(previous, "SkinWeights-Bulky");
        const BoneInfluence heavy{2, BoneWeightTotal};
        REQUIRE(bulky != MeshNoAttribute &&
                SetWeights(previous, bulky, 2, Span<const BoneInfluence>(&heavy, 1)));
        const SkeletonImportBone bones[] = {FileBone("ba", NoParentBone), FileBone("bb", 0),
                                            FileBone("bc", 1)};
        MeshSource same(scene.allocator);
        MeshSource larger(scene.allocator);
        REQUIRE(mesh_source_test::BuildQuad(same) && RigidWeights(same, 1) != MeshNoAttribute &&
                mesh_source_test::BuildSharedMesh(larger) &&
                RigidWeights(larger, 1) != MeshNoAttribute);
        Array<Name> dropped(scene.allocator);
        REQUIRE(PrepareSkeletalLodSource(mesh, bones, &previous, scene.names, same, dropped));
        const uint32 carried = same.FindAttribute(MeshElement::Vertex, "SkinWeights-Bulky");
        REQUIRE(carried != MeshNoAttribute);
        REQUIRE(same.Influences(carried, 2).Size() == 1);
        CHECK(same.Influences(carried, 2)[0].boneIndex == 2 && dropped.IsEmpty());
        REQUIRE(PrepareSkeletalLodSource(mesh, bones, &previous, scene.names, larger, dropped));
        CHECK(larger.FindAttribute(MeshElement::Vertex, "SkinWeights-Bulky") == MeshNoAttribute);
        REQUIRE(dropped.Size() == 1);
        CHECK(dropped[0] == scene.Intern("Bulky"));

        // 정점 수가 달라도 파일에 같은 이름이 있으면 그것이 남고, 빠졌다고 알리지 않는다.
        MeshSource owning(scene.allocator);
        REQUIRE(mesh_source_test::BuildSharedMesh(owning) &&
                RigidWeights(owning, 1) != MeshNoAttribute &&
                AddWeights(owning, "SkinWeights-Bulky") != MeshNoAttribute);
        dropped.Clear();
        REQUIRE(PrepareSkeletalLodSource(mesh, bones, &previous, scene.names, owning, dropped));
        CHECK(owning.FindAttribute(MeshElement::Vertex, "SkinWeights-Bulky") != MeshNoAttribute &&
              dropped.IsEmpty());
    }));
}

// 새 스킨 LOD는 앞 LOD 화면 크기의 절반이고 천 표가 한 칸 늘어난다. 있는 LOD를 바꾸면 천이 이름이
// 같은 섹션을 따라가고, 이름이 사라지면 떨어진다. 머티리얼 덮어쓰기도 이름을 따라간다.
TEST(MeshLodImport_SkeletalKeepsClothByName) {
    LodScene<SkeletalMesh> scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Edit([&](SkeletalMesh& mesh, const MeshLodImportContext& context) noexcept {
        REQUIRE(ChainBones(scene.names, SceneBones, mesh.bones));
        MeshSource shared(scene.allocator);
        REQUIRE(mesh_source_test::BuildSharedMesh(shared) &&
                RigidWeights(shared, 1) != MeshNoAttribute);
        SkeletalMeshSourceLod base(scene.allocator);
        base.hasSource = true;
        base.screenSize.defaultValue = 0.8f;
        REQUIRE(mesh.sourceLods.TryPushBack(Move(base)));
        auto cloth = scene.registry->AddElement(scene.access, scene.mesh, mesh.clothing);
        REQUIRE(cloth);
        ClothingLod clothLod(scene.allocator);
        REQUIRE(mesh.clothing[0].lods.TryPushBack(Move(clothLod)) &&
                mesh.clothing[0].lodMap.TryPushBack(ClothNoLod));

        Array<LostClothBinding> lost(scene.allocator);
        const StringView first[] = {"Body", "Skirt"};
        REQUIRE(ImportSkeletalMeshLod(mesh, context, 1, scene.Input(shared, first, {}), lost));
        REQUIRE(mesh.sourceLods.Size() == 2 && mesh.clothing[0].lodMap.Size() == 2);
        CHECK(mesh.sourceLods[1].screenSize.defaultValue == 0.4f &&
              mesh.sourceLods[1].lodMaterialMap.Size() == 2 &&
              mesh.sourceLods[1].lodMaterialMap[0] == SkeletalMeshNoMaterialRemap &&
              mesh.clothing[0].lodMap[1] == ClothNoLod && lost.IsEmpty());

        ClothEditContext clothContext;
        clothContext.registry = scene.registry.Get();
        clothContext.access = &scene.access;
        clothContext.mesh = scene.mesh;
        clothContext.names = &scene.names;
        REQUIRE(BindCloth(mesh, clothContext, 1, 1, 0, 0));
        mesh.sourceLods[1].lodMaterialMap[1] = 0;
        mesh.sourceLods[1].screenSize.defaultValue = 0.3f;
        REQUIRE(mesh.sourceLods[1].sectionsToPrioritize.TryPushBack(1));
        const StringView swapped[] = {"Skirt", "Body"};
        REQUIRE(ImportSkeletalMeshLod(mesh, context, 1, scene.Input(shared, swapped, first), lost));
        const SkeletalMeshSourceLod& lod = mesh.sourceLods[1];
        REQUIRE(lod.clothBindings.Size() == 1 && lod.lodMaterialMap.Size() == 2);
        CHECK(lod.clothBindings[0].section == 0 && lod.clothBindings[0].dataIndex == 0 &&
              mesh.clothing[0].lodMap[1] == 0 && lod.lodMaterialMap[0] == 0 &&
              lod.lodMaterialMap[1] == SkeletalMeshNoMaterialRemap &&
              lod.screenSize.defaultValue == 0.3f && lost.IsEmpty());
        CHECK(lod.sectionsToPrioritize.Size() == 1 && lod.sectionsToPrioritize[0] == 0);

        const StringView bare[] = {"Body", "Hat"};
        REQUIRE(ImportSkeletalMeshLod(mesh, context, 1, scene.Input(shared, bare, swapped), lost));
        REQUIRE(lost.Size() == 1);
        CHECK(lost[0].lod == 1 && lost[0].cloth == 0 &&
              mesh.sourceLods[1].clothBindings.IsEmpty() &&
              mesh.sourceLods[1].sectionsToPrioritize.IsEmpty() &&
              mesh.clothing[0].lodMap[1] == ClothNoLod && mesh.clothing.Size() == 1);
    }));
}

// LOD의 묶음 차례가 바뀌면 그 LOD를 줄여 만드는 LOD의 섹션 값·머티리얼 맵·천도 이름을 따라간다.
// 값을 이어받는 LOD는 계속 이어받고, 읽히지 않던 항목은 빠진다.
TEST(MeshLodImport_ReducedLodsFollowBase) {
    LodScene<SkeletalMesh> scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Edit([&](SkeletalMesh& mesh, const MeshLodImportContext& context) noexcept {
        REQUIRE(ChainBones(scene.names, SceneBones, mesh.bones));
        MeshSource shared(scene.allocator);
        REQUIRE(mesh_source_test::BuildSharedMesh(shared) &&
                RigidWeights(shared, 1) != MeshNoAttribute);
        // LOD 2는 LOD 1을, LOD 3은 LOD 2를 줄인다. LOD 4는 LOD 0을 줄인다.
        for (uint32 index = 0; index < 5; ++index) {
            SkeletalMeshSourceLod lod(scene.allocator);
            lod.hasSource = index == 0;
            lod.source.polygonGroupCount = index == 0 ? 2 : 0;
            lod.reduction.percentTriangles = index == 0 ? 1.0f : 0.5f;
            lod.reduction.baseLod = index == 0 || index == 4 ? 0 : static_cast<int32>(index) - 1;
            REQUIRE(mesh.sourceLods.TryPushBack(Move(lod)));
        }

        Array<LostClothBinding> lost(scene.allocator);
        const StringView first[] = {"Body", "Skirt"};
        REQUIRE(ImportSkeletalMeshLod(mesh, context, 1, scene.Input(shared, first, {}), lost));
        mesh.sectionInfo.Clear();
        for (const MeshSectionInfoEntry& entry :
             {Section(1, 0, 0, true), Section(1, 1, 1, false), Section(2, 0, 1, false),
              Section(2, 1, 0, true), Section(3, 0, 1, true), Section(4, 1, 1, false)}) {
            REQUIRE(mesh.sectionInfo.TryPushBack(entry));
        }

        REQUIRE(mesh.sourceLods[2].lodMaterialMap.TryPushBack(SkeletalMeshNoMaterialRemap) &&
                mesh.sourceLods[2].lodMaterialMap.TryPushBack(0) &&
                mesh.sourceLods[2].sectionsToPrioritize.TryPushBack(0) &&
                mesh.sourceLods[4].sectionsToPrioritize.TryPushBack(0));
        REQUIRE(scene.registry->AddElement(scene.access, scene.mesh, mesh.clothing));
        ClothingLod clothLod(scene.allocator);
        REQUIRE(mesh.clothing[0].lods.TryPushBack(Move(clothLod)));
        for (uint32 index = 0; index < 5; ++index) {
            REQUIRE(mesh.clothing[0].lodMap.TryPushBack(ClothNoLod));
        }

        ClothEditContext clothContext;
        clothContext.registry = scene.registry.Get();
        clothContext.access = &scene.access;
        clothContext.mesh = scene.mesh;
        clothContext.names = &scene.names;
        REQUIRE(BindCloth(mesh, clothContext, 2, 1, 0, 0));
        CHECK(SkeletalMeshSectionLod(mesh, 2) == 2 && SkeletalMeshSectionLod(mesh, 3) == 2);

        const StringView swapped[] = {"Skirt", "Body"};
        REQUIRE(ImportSkeletalMeshLod(mesh, context, 1, scene.Input(shared, swapped, first), lost));
        CHECK(lost.IsEmpty() && SkeletalMeshSectionLod(mesh, 2) == 2 &&
              SkeletalMeshSectionLod(mesh, 3) == 2);
        for (const uint32 lod : {2u, 3u}) {
            const MeshSectionInfo skirt = SkeletalMeshSectionInfoForEdit(mesh, lod, 0);
            const MeshSectionInfo body = SkeletalMeshSectionInfoForEdit(mesh, lod, 1);
            CHECK(skirt.materialIndex == 0 && skirt.castShadow && body.materialIndex == 1 &&
                  !body.castShadow);
        }

        usize third = 0;
        usize fourth = 0;
        for (const MeshSectionInfoEntry& entry : mesh.sectionInfo) {
            third += entry.lod == 3 ? 1u : 0u;
            fourth += entry.lod == 4 ? 1u : 0u;
        }

        // LOD 0을 줄이는 LOD는 그대로다.
        CHECK(third == 0 && fourth == 1);
        const SkeletalMeshSourceLod& reduced = mesh.sourceLods[2];
        REQUIRE(reduced.lodMaterialMap.Size() == 2 && reduced.clothBindings.Size() == 1);
        CHECK(reduced.lodMaterialMap[0] == 0 &&
              reduced.lodMaterialMap[1] == SkeletalMeshNoMaterialRemap &&
              reduced.clothBindings[0].section == 0 && mesh.clothing[0].lodMap[2] == 0);
        CHECK(mesh.sourceLods[3].lodMaterialMap.IsEmpty());
        const Array<int32>& kept = mesh.sourceLods[4].sectionsToPrioritize;
        CHECK(reduced.sectionsToPrioritize.Size() == 1 && reduced.sectionsToPrioritize[0] == 1 &&
              kept.Size() == 1 && kept[0] == 0);
    }));
}

// 정적 메시도 같다. 자기 섹션이 모두 있는 LOD는, 새 값이 LOD 0과 같아도 모두 적힌 채로 남는다.
TEST(MeshLodImport_StaticReducedLodsFollowBase) {
    LodScene<StaticMesh> scene;
    REQUIRE(scene.ready);
    MeshSource shared(scene.allocator);
    REQUIRE(mesh_source_test::BuildSharedMesh(shared));
    REQUIRE(scene.Edit([&](StaticMesh& mesh, const MeshLodImportContext& context) noexcept {
        for (uint32 index = 0; index < 3; ++index) {
            StaticMeshSourceLod lod(scene.allocator);
            lod.hasSource = index < 2;
            lod.source.polygonGroupCount = index < 2 ? 2 : 0;
            lod.reduction.baseLod = index == 0 ? 0 : 1;
            lod.reduction.percentTriangles = index == 2 ? 0.25f : 1.0f;
            REQUIRE(mesh.sourceLods.TryPushBack(Move(lod)));
        }

        REQUIRE(scene.AddSlot(mesh, "A") && scene.AddSlot(mesh, "B"));
        for (const MeshSectionInfoEntry& entry :
             {Section(0, 0, 1, true), Section(0, 1, 0, false), Section(1, 0, 0, true),
              Section(1, 1, 1, true), Section(2, 0, 0, false), Section(2, 1, 1, true)}) {
            REQUIRE(mesh.sectionInfo.TryPushBack(entry));
        }

        const StringView previous[] = {"A", "B"};
        const StringView groups[] = {"B", "A"};
        REQUIRE(ImportStaticMeshLod(mesh, context, 1, scene.Input(shared, groups, previous)));
        CHECK(StaticMeshSectionLod(mesh, 2) == 2);
        const MeshSectionInfo b = StaticMeshSectionInfoForEdit(mesh, 2, 0);
        const MeshSectionInfo a = StaticMeshSectionInfoForEdit(mesh, 2, 1);
        CHECK(b.materialIndex == 1 && b.castShadow && a.materialIndex == 0 && !a.castShadow);
    }));
}

// 파일에 없는 것만 다시 계산한다. 법선을 다시 계산하면 접선도 그 법선에 맞춰 다시 계산한다.
TEST(MeshLodImport_DescribesMissingNormals) {
    LodScene<StaticMesh> scene;
    REQUIRE(scene.ready);
    mesh_import::InterchangeMesh mesh(scene.allocator);
    REQUIRE(mesh_source_test::BuildQuad(mesh.source));
    MeshLodImportInput input = scene.Input(mesh.source, {}, {});
    const auto add = [&](StringView name) noexcept {
        return mesh.source.AddAttribute(MeshElement::Corner, name, MeshValueType::Vec3, 1).IsOk();
    };
    const auto remove = [&](StringView name) noexcept {
        const uint32 attribute = mesh.source.FindAttribute(MeshElement::Corner, name);
        if (attribute != MeshNoAttribute) {
            mesh.source.RemoveAttribute(attribute);
        }
    };

    remove(MeshAttributeName::Normal);
    remove(MeshAttributeName::Tangent);
    DescribeImportedNormals(mesh, input);
    CHECK((input.recomputeNormals && input.recomputeTangents));

    REQUIRE(add(MeshAttributeName::Tangent));
    DescribeImportedNormals(mesh, input);
    CHECK((input.recomputeNormals && input.recomputeTangents));

    REQUIRE(add(MeshAttributeName::Normal));
    DescribeImportedNormals(mesh, input);
    CHECK((!input.recomputeNormals && !input.recomputeTangents));

    mesh.missingTangents = true;
    DescribeImportedNormals(mesh, input);
    CHECK((!input.recomputeNormals && input.recomputeTangents));

    mesh.missingTangents = false;
    remove(MeshAttributeName::Tangent);
    DescribeImportedNormals(mesh, input);
    CHECK((!input.recomputeNormals && input.recomputeTangents));
}

namespace {

Result<void> ReadNothing(Span<const AssetImportSource>, mesh_import::InterchangeMesh&) noexcept {
    return Result<void>::Success();
}

} // namespace

// 읽기 등록부: 확장자 대소문자, 폴더 이름의 점, 겹치는 이름과 확장자, 빼기.
TEST(MeshLodImport_ReaderRegistry) {
    SystemAllocator allocator;
    MeshFileReaderRegistry readers(allocator);
    constexpr StringView gltf[] = {"gltf", "glb"};
    constexpr StringView usd[] = {"usda"};
    constexpr StringView taken[] = {"obj", "GLB"};
    constexpr StringView empty[] = {""};
    REQUIRE(readers.Add({.name = "glTF", .extensions = gltf, .read = &ReadNothing}) &&
            readers.Add({.name = "USD", .extensions = usd, .read = &ReadNothing}));
    CHECK(readers.Add({.name = "glTF", .extensions = empty, .read = &ReadNothing}).Error() ==
              ErrorCode::InvalidArgument &&
          readers.Add({.name = "Other", .extensions = usd}).Error() == ErrorCode::InvalidArgument &&
          readers.Add({.name = "Other", .extensions = taken, .read = &ReadNothing}).Error() ==
              ErrorCode::AlreadyExists);
    const MeshFileReader* found = readers.Find("D:/Art.v2/Rock_LOD1.GLB");
    REQUIRE(found != nullptr);
    CHECK(found->name == "glTF" && readers.Find("D:/Art.glb/Rock") == nullptr &&
          readers.Find("Rock.fbx") == nullptr);
    CHECK(readers.Remove("glTF") && !readers.Remove("glTF") && readers.Readers().Size() == 1 &&
          readers.Find("Rock.glb") == nullptr && readers.Find("Rock.usda") != nullptr);
}

} // namespace mesh_lod_import_tests_file
