#include "MeshLodImportTestSupport.h"

#include <Animation/Skeleton.generated.h>
#include <Base/InitializerList.h>
#include <Material/Material.generated.h>
#include <Mesh/SkeletalMesh/Clothing/ClothingData.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <MeshTools/Clothing/ClothingEditing.h>
#include <MeshTools/Import/SkeletalContentImport.h>
#include <MeshTools/Import/SkeletalSkinImport.h>
#include <MeshTools/MeshSectionEditing.h>
#include <TestSupport/NFailAllocator.h>

// 스킨 메시의 형상만, 또는 본과 가중치만 바꾸는 규칙의 시험이다(Docs/Design/MeshEditor 11.7절).
using namespace rocks;
namespace skeletal_content_import_tests_file {
namespace {

using namespace rocks::skinned_mesh_test;
using mesh_lod_import_test::LodScene;

// 메시 본은 사슬 ba → bb → bc다.
constexpr uint32 SceneBones = 3;

SkeletonImportBone FileBone(StringView name, int32 parent) noexcept {
    SkeletonImportBone bone;
    bone.name = name;
    bone.parentIndex = parent;
    return bone;
}

// 정점 0이 name 가중치에서 붙은 본이다(없으면 MeshNoIndex).
uint32 BoneOf(const MeshSource& mesh, StringView name = MeshAttributeName::SkinWeights) noexcept {
    const uint32 key = mesh.FindAttribute(MeshElement::Vertex, name);
    if (key == MeshNoAttribute || mesh.Influences(key, 0).Size() != 1) {
        return MeshNoIndex;
    }

    return mesh.Influences(key, 0)[0].boneIndex;
}

// 모든 정점을 본 bone에 붙인 프로필이다.
bool RigidProfile(MeshSource& mesh, StringView name, uint16 bone) noexcept {
    const uint32 key = AddWeights(mesh, name);
    const BoneInfluence influence{bone, BoneWeightTotal};
    for (uint32 vertex = 0; key != MeshNoAttribute && vertex < mesh.Count(MeshElement::Vertex);
         ++vertex) {
        if (!SetWeights(mesh, key, vertex, Span<const BoneInfluence>(&influence, 1))) {
            return false;
        }
    }

    return key != MeshNoAttribute;
}

// 원본 LOD count개와 본 사슬을 가진 메시다.
bool FillMesh(SkeletalMesh& mesh, NamePool& names, Allocator& allocator, uint32 count) noexcept {
    bool ready = ChainBones(names, SceneBones, mesh.bones);
    for (uint32 index = 0; ready && index < count; ++index) {
        SkeletalMeshSourceLod lod(allocator);
        lod.hasSource = true;
        lod.importedWithBase = index == 0;
        ready = mesh.sourceLods.TryPushBack(Move(lod)).IsOk();
    }

    return ready;
}

// 본 bone 하나에 붙은 사각형을 LOD lod의 원본으로 계획에 더한다.
bool AddPlanLod(SkeletalSkinPlan& plan, Allocator& allocator, uint32 lod, uint16 bone) noexcept {
    SkeletalSkinLod entry(allocator);
    entry.lod = lod;
    entry.hasSource = true;
    return mesh_source_test::BuildQuad(entry.source) &&
           RigidWeights(entry.source, bone) != MeshNoAttribute &&
           plan.lods.TryPushBack(Move(entry)).IsOk();
}

} // namespace

// 형상만 바꾸면 파일의 가중치는 버리고 옛 가중치와 프로필을 옮긴다. 본 없는 파일도 된다.
TEST(SkeletalContentImport_GeometryKeepsWeights) {
    SystemAllocator allocator;
    MeshSource previous(allocator);
    REQUIRE(mesh_source_test::BuildQuad(previous) && RigidWeights(previous, 2) != MeshNoAttribute &&
            RigidProfile(previous, "SkinWeights-Bulky", 1));
    MeshSource skinned(allocator);
    REQUIRE(mesh_source_test::BuildSharedMesh(skinned) &&
            RigidWeights(skinned, 7) != MeshNoAttribute &&
            RigidProfile(skinned, "SkinWeights-Other", 9));
    MeshSource bare(allocator);
    REQUIRE(mesh_source_test::BuildSharedMesh(bare));
    for (MeshSource* source : {&skinned, &bare}) {
        auto unmatched = PrepareSkeletalGeometry(previous, *source);
        REQUIRE(unmatched);
        // 공유 메시의 정점 4·5(x = 200)는 사각형에서 100 cm 떨어져 있다.
        CHECK(unmatched.Value() == 2 && BoneOf(*source) == 2 &&
              BoneOf(*source, "SkinWeights-Bulky") == 1 && source->AttributeCount() == 2);
    }

    MeshSource plain(allocator);
    REQUIRE(mesh_source_test::BuildQuad(plain));
    CHECK(PrepareSkeletalGeometry(plain, bare).Error() == ErrorCode::InvalidArgument);
}

// 형상 쓰기는 LOD 0의 설정을 지키고, 섹션·머티리얼 덮어쓰기·천은 이름을 따라간다. 다른 LOD는
// 그대로다.
TEST(SkeletalContentImport_GeometryKeepsSettings) {
    LodScene<SkeletalMesh> scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Edit([&](SkeletalMesh& mesh, const MeshLodImportContext& context) noexcept {
        Array<uint32> unbound(scene.allocator);
        MeshSource shared(scene.allocator);
        REQUIRE(mesh_source_test::BuildSharedMesh(shared) &&
                RigidWeights(shared, 1) != MeshNoAttribute);
        const StringView first[] = {"Body", "Skirt"};
        CHECK(ImportSkeletalGeometry(mesh, context, scene.Input(shared, first, {}), unbound)
                  .Error() == ErrorCode::InvalidArgument);
        REQUIRE(FillMesh(mesh, scene.names, scene.allocator, 2) && scene.AddSlot(mesh, "Body") &&
                scene.AddSlot(mesh, "Skirt"));
        mesh.sourceLods[0].screenSize.defaultValue = 0.7f;
        mesh.sourceLods[0].build.useFullPrecisionUVs = true;
        mesh.sourceLods[0].reduction.percentTriangles = 0.25f;
        mesh.sourceLods[1].screenSize.defaultValue = 0.2f;
        auto cloth = scene.registry->AddElement(scene.access, scene.mesh, mesh.clothing);
        REQUIRE(cloth);
        ClothingLod clothLod(scene.allocator);
        REQUIRE(mesh.clothing[0].lods.TryPushBack(Move(clothLod)) &&
                mesh.clothing[0].lodMap.TryPushBack(ClothNoLod) &&
                mesh.clothing[0].lodMap.TryPushBack(ClothNoLod));
        REQUIRE(ImportSkeletalGeometry(mesh, context, scene.Input(shared, first, {}), unbound));
        ClothEditContext clothContext;
        clothContext.registry = scene.registry.Get();
        clothContext.access = &scene.access;
        clothContext.mesh = scene.mesh;
        clothContext.names = &scene.names;
        REQUIRE(BindCloth(mesh, clothContext, 0, 1, 0, 0));
        mesh.sourceLods[0].lodMaterialMap[1] = 0;
        mesh.sectionInfo.Clear();
        MeshSectionInfoEntry entry;
        entry.section = 1;
        entry.info.materialIndex = 1;
        entry.info.castShadow = false;
        REQUIRE(mesh.sectionInfo.TryPushBack(entry));

        const StringView swapped[] = {"Skirt", "Body", "Hat"};
        MeshLodImportInput input = scene.Input(shared, swapped, first);
        REQUIRE(ImportSkeletalGeometry(mesh, context, Move(input), unbound));
        const SkeletalMeshSourceLod& lod = mesh.sourceLods[0];
        CHECK(lod.hasSource && lod.source.vertexCount == 6 && lod.importedWithBase &&
              lod.importFile.path.IsEmpty() && lod.screenSize.defaultValue == 0.7f &&
              lod.build.useFullPrecisionUVs && lod.reduction.percentTriangles == 0.25f);
        REQUIRE(lod.clothBindings.Size() == 1 && lod.lodMaterialMap.Size() == 3);
        CHECK(lod.clothBindings[0].section == 0 && mesh.clothing[0].lodMap[0] == 0 &&
              lod.lodMaterialMap[0] == 0 && lod.lodMaterialMap[1] == SkeletalMeshNoMaterialRemap &&
              unbound.IsEmpty());
        const MeshSectionInfo skirt = SectionInfoForEdit(mesh.sectionInfo.View(), 0, 0);
        const MeshSectionInfo body = SectionInfoForEdit(mesh.sectionInfo.View(), 0, 1);
        CHECK(skirt.materialIndex == 1 && !skirt.castShadow && body.castShadow &&
              mesh.materialSlots.Size() == 3 &&
              SectionInfoForEdit(mesh.sectionInfo.View(), 0, 2).materialIndex == 2);
        CHECK(mesh.contentSources.geometry.path.View() == "Art/Lod.glb" &&
              mesh.contentSources.geometry.root.View() == "Project" &&
              mesh.contentSources.skinWeights.path.IsEmpty() &&
              mesh.contentSources.last == SkeletalMeshContent::Geometry);
        CHECK(mesh.sourceLods[1].source.vertexCount == 0 &&
              mesh.sourceLods[1].screenSize.defaultValue == 0.2f &&
              mesh.bones.bones.Size() == SceneBones);
    }));
}

// LOD 0의 묶음 차례가 바뀌어도 LOD 0의 항목을 물려받던 LOD는 제 값을 지킨다. 원본 없는 LOD는 LOD
// 0의 묶음으로 만들므로 새 항목을 따라간다.
TEST(SkeletalContentImport_GeometryKeepsOtherLodSections) {
    LodScene<SkeletalMesh> scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Edit([&](SkeletalMesh& mesh, const MeshLodImportContext& context) noexcept {
        REQUIRE(FillMesh(mesh, scene.names, scene.allocator, 3) && scene.AddSlot(mesh, "Body") &&
                scene.AddSlot(mesh, "Skirt"));
        mesh.sourceLods[0].source.polygonGroupCount = 2;
        mesh.sourceLods[1].source.polygonGroupCount = 3;
        mesh.sourceLods[1].reduction.percentTriangles = 1.0f;
        mesh.sourceLods[2].hasSource = false;
        MeshSectionInfoEntry base;
        base.section = 1;
        base.info.materialIndex = 1;
        base.info.castShadow = false;
        base.info.disabled = true;
        MeshSectionInfoEntry own;
        own.lod = 1;
        own.section = 2;
        own.info.materialIndex = 0;
        own.info.enableCollision = false;
        REQUIRE(mesh.sectionInfo.TryPushBack(base) && mesh.sectionInfo.TryPushBack(own));
        Array<MeshSectionInfo> before(scene.allocator);
        for (uint32 section = 0; section < 3; ++section) {
            REQUIRE(before.TryPushBack(SectionInfoForEdit(mesh.sectionInfo.View(), 1, section)));
        }

        Array<uint32> unbound(scene.allocator);
        MeshSource shared(scene.allocator);
        REQUIRE(mesh_source_test::BuildSharedMesh(shared) &&
                RigidWeights(shared, 1) != MeshNoAttribute);
        const StringView old[] = {"Body", "Skirt"};
        const StringView swapped[] = {"Skirt", "Body", "Hat"};
        REQUIRE(ImportSkeletalGeometry(mesh, context, scene.Input(shared, swapped, old), unbound));
        const auto table = mesh.sectionInfo.View();
        for (uint32 section = 0; section < 3; ++section) {
            const MeshSectionInfo now = SectionInfoForEdit(table, 1, section);
            CHECK(now.materialIndex == before[section].materialIndex &&
                  now.castShadow == before[section].castShadow &&
                  now.enableCollision == before[section].enableCollision &&
                  now.disabled == before[section].disabled);
        }

        CHECK(before[0].materialIndex == -1 && before[1].materialIndex == 1 &&
              !before[1].castShadow && !before[1].disabled);
        const MeshSectionInfo generated = SectionInfoForEdit(table, 2, 0);
        CHECK(generated.materialIndex == 1 && !generated.castShadow);
    }));
}

// 새 파일에 없는 묶음에 붙어 있던 천은 떨어지고 그 번호를 알린다.
TEST(SkeletalContentImport_GeometryReportsUnboundCloth) {
    LodScene<SkeletalMesh> scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Edit([&](SkeletalMesh& mesh, const MeshLodImportContext& context) noexcept {
        Array<uint32> unbound(scene.allocator);
        MeshSource shared(scene.allocator);
        REQUIRE(mesh_source_test::BuildSharedMesh(shared) &&
                RigidWeights(shared, 1) != MeshNoAttribute);
        REQUIRE(FillMesh(mesh, scene.names, scene.allocator, 1));
        const StringView old[] = {"Body", "Skirt"};
        REQUIRE(ImportSkeletalGeometry(mesh, context, scene.Input(shared, old, {}), unbound));
        REQUIRE(scene.registry->AddElement(scene.access, scene.mesh, mesh.clothing));
        ClothingLod clothLod(scene.allocator);
        REQUIRE(mesh.clothing[0].lods.TryPushBack(Move(clothLod)) &&
                mesh.clothing[0].lodMap.TryPushBack(ClothNoLod));
        ClothEditContext clothContext;
        clothContext.registry = scene.registry.Get();
        clothContext.access = &scene.access;
        clothContext.mesh = scene.mesh;
        clothContext.names = &scene.names;
        REQUIRE(BindCloth(mesh, clothContext, 0, 1, 0, 0));
        const StringView without[] = {"Body", "Hat"};
        REQUIRE(ImportSkeletalGeometry(mesh, context, scene.Input(shared, without, old), unbound));
        CHECK(unbound.Size() == 1 && unbound[0] == 0 &&
              mesh.sourceLods[0].clothBindings.IsEmpty() &&
              mesh.clothing[0].lodMap[0] == ClothNoLod);
    }));
}

// 본 순서가 바뀌고 본이 늘어난 파일: 남는 LOD와 천의 본 번호가 이름을 따라가고, 스켈레톤에 본이
// 더해진다.
TEST(SkeletalContentImport_SkinRemapsBones) {
    LodScene<SkeletalMesh> scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Edit([&](SkeletalMesh& mesh, const MeshLodImportContext&) noexcept {
        REQUIRE(FillMesh(mesh, scene.names, scene.allocator, 3));
        mesh.sourceLods[2].hasSource = false;
        Skeleton skeleton(scene.allocator);
        REQUIRE(ChainBones(scene.names, SceneBones, skeleton.bones));
        while (skeleton.retargetModes.Size() < SceneBones) {
            REQUIRE(skeleton.retargetModes.TryPushBack(BoneTranslationRetarget::Animation));
        }

        REQUIRE(scene.registry->AddElement(scene.access, scene.mesh, mesh.clothing));
        ClothingData& cloth = mesh.clothing[0];
        REQUIRE(cloth.usedBoneNames.TryPushBack(scene.Intern("bc")) &&
                cloth.usedBoneIndices.TryPushBack(2));
        cloth.referenceBoneIndex = 1;
        BoneSocket socket;
        socket.name = scene.Intern("Grip");
        socket.boneName = scene.Intern("bc");
        REQUIRE(mesh.sockets.TryPushBack(Move(socket)));

        SkeletalSkinPlan plan(scene.allocator);
        REQUIRE(AddPlanLod(plan, scene.allocator, 0, 1) && AddPlanLod(plan, scene.allocator, 1, 2));
        const SkeletonImportBone bones[] = {FileBone("ba", NoParentBone), FileBone("bd", 0),
                                            FileBone("BB", 0), FileBone("bc", 2)};
        MeshSource file(scene.allocator);
        REQUIRE(mesh_source_test::BuildQuad(file) && RigidWeights(file, 1) != MeshNoAttribute);
        SkeletalSkinDiagnostic problem;
        REQUIRE(PlanSkeletalSkin(mesh, &skeleton, bones, file, scene.names, plan, &problem));
        REQUIRE(plan.lods.Size() == 2 && plan.bones.bones.Size() == 4);
        CHECK(problem.issue == SkeletalSkinIssue::None && plan.unmatched == 0 &&
              plan.addedBones == 1 && BoneOf(plan.lods[0].source) == 1 &&
              BoneOf(plan.lods[1].source) == 3);
        // 계획은 메시와 스켈레톤을 바꾸지 않는다.
        CHECK(mesh.bones.bones.Size() == SceneBones && skeleton.bones.bones.Size() == SceneBones);

        StagedSkeletalSkin staged(scene.allocator);
        for (const SkeletalSkinLod& from : plan.lods) {
            StagedSkeletalSkinLod lod(scene.allocator);
            lod.lod = from.lod;
            lod.hasSource = true;
            REQUIRE(from.source.Store(scene.bulk, scene.names, lod.source) &&
                    staged.lods.TryPushBack(Move(lod)));
        }

        MeshLodImportFile location(scene.allocator);
        REQUIRE(location.root.TryAssign("Project") && location.path.TryAssign("Art/Skin.glb"));
        CHECK(ApplySkeletalSkin(mesh, nullptr, scene.names, Move(plan), staged, Move(location))
                  .Error() == ErrorCode::InvalidArgument);
        CHECK(mesh.bones.bones.Size() == SceneBones);
        REQUIRE(
            ApplySkeletalSkin(mesh, &skeleton, scene.names, Move(plan), staged, Move(location)));
        CHECK(mesh.bones.bones.Size() == 4 && skeleton.bones.bones.Size() == 4 &&
              skeleton.retargetModes.Size() == 4 &&
              FindBoneIndex(skeleton.bones, scene.Intern("bd")) == 3);
        CHECK(cloth.usedBoneIndices[0] == 3 && cloth.referenceBoneIndex == 2 &&
              mesh.sockets.Size() == 1 && !mesh.sourceLods[2].hasSource);
        CHECK(mesh.contentSources.skinWeights.path.View() == "Art/Skin.glb" &&
              mesh.contentSources.geometry.path.IsEmpty() &&
              mesh.contentSources.last == SkeletalMeshContent::SkinWeights);
        MeshSource loaded(scene.allocator);
        REQUIRE(loaded.Load(mesh.sourceLods[1].source, scene.bulk, scene.names));
        CHECK(BoneOf(loaded) == 3);
    }));
}

// 본 번호가 그대로면 LOD 0만 바뀐다. 구운 원본도 함께 바뀐다.
TEST(SkeletalContentImport_SkinSameBones) {
    LodScene<SkeletalMesh> scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Edit([&](SkeletalMesh& mesh, const MeshLodImportContext&) noexcept {
        REQUIRE(FillMesh(mesh, scene.names, scene.allocator, 2));
        SkeletalSkinPlan plan(scene.allocator);
        REQUIRE(AddPlanLod(plan, scene.allocator, 0, 1) && AddPlanLod(plan, scene.allocator, 1, 2));
        mesh.sourceLods[0].hasBakedSource = true;
        plan.lods[0].hasBakedSource = true;
        REQUIRE(mesh_source_test::BuildQuad(plan.lods[0].bakedSource));
        const SkeletonImportBone bones[] = {FileBone("ba", NoParentBone), FileBone("bb", 0),
                                            FileBone("bc", 1), FileBone("bd", 2)};
        MeshSource file(scene.allocator);
        REQUIRE(mesh_source_test::BuildQuad(file) && RigidWeights(file, 3) != MeshNoAttribute);
        REQUIRE(PlanSkeletalSkin(mesh, nullptr, bones, file, scene.names, plan));
        REQUIRE(plan.lods.Size() == 1);
        CHECK(BoneOf(plan.lods[0].source) == 3 && BoneOf(plan.lods[0].bakedSource) == 3 &&
              plan.addedBones == 0);
    }));
}

// LOD 1 이상의 구운 원본도 새 본 번호로 고친다. 없는 원본 자리는 건드리지 않는다.
TEST(SkeletalContentImport_SkinRemapsBakedLods) {
    LodScene<SkeletalMesh> scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Edit([&](SkeletalMesh& mesh, const MeshLodImportContext&) noexcept {
        REQUIRE(FillMesh(mesh, scene.names, scene.allocator, 2));
        mesh.sourceLods[1].hasSource = false;
        mesh.sourceLods[1].hasBakedSource = true;
        SkeletalSkinPlan plan(scene.allocator);
        REQUIRE(AddPlanLod(plan, scene.allocator, 0, 1));
        SkeletalSkinLod baked(scene.allocator);
        baked.lod = 1;
        baked.hasBakedSource = true;
        REQUIRE(mesh_source_test::BuildQuad(baked.bakedSource) &&
                RigidWeights(baked.bakedSource, 2) != MeshNoAttribute &&
                plan.lods.TryPushBack(Move(baked)));
        const SkeletonImportBone bones[] = {FileBone("ba", NoParentBone), FileBone("bd", 0),
                                            FileBone("bb", 0), FileBone("bc", 2)};
        MeshSource file(scene.allocator);
        REQUIRE(mesh_source_test::BuildQuad(file) && RigidWeights(file, 1) != MeshNoAttribute);
        REQUIRE(PlanSkeletalSkin(mesh, nullptr, bones, file, scene.names, plan));
        REQUIRE(plan.lods.Size() == 2);
        CHECK(BoneOf(plan.lods[1].bakedSource) == 3);

        StagedSkeletalSkin staged(scene.allocator);
        for (const SkeletalSkinLod& from : plan.lods) {
            StagedSkeletalSkinLod lod(scene.allocator);
            lod.lod = from.lod;
            lod.hasSource = from.hasSource;
            lod.hasBakedSource = from.hasBakedSource;
            REQUIRE((!from.hasSource || from.source.Store(scene.bulk, scene.names, lod.source)) &&
                    (!from.hasBakedSource ||
                     from.bakedSource.Store(scene.bulk, scene.names, lod.bakedSource)) &&
                    staged.lods.TryPushBack(Move(lod)));
        }

        // 계획의 LOD가 하나라도 빠지면 아무것도 쓰지 않는다.
        StagedSkeletalSkin partial(scene.allocator);
        StagedSkeletalSkinLod first(scene.allocator);
        first.hasSource = true;
        REQUIRE(partial.lods.TryPushBack(Move(first)));
        CHECK(ApplySkeletalSkin(mesh, nullptr, scene.names, Move(plan), partial,
                                MeshLodImportFile(scene.allocator))
                      .Error() == ErrorCode::InvalidArgument &&
              mesh.bones.bones.Size() == SceneBones);
        REQUIRE(ApplySkeletalSkin(mesh, nullptr, scene.names, Move(plan), staged,
                                  MeshLodImportFile(scene.allocator)));
        MeshSource loaded(scene.allocator);
        REQUIRE(loaded.Load(mesh.sourceLods[1].bakedSource, scene.bulk, scene.names));
        CHECK(BoneOf(loaded) == 3 && mesh.sourceLods[1].source.vertexCount == 0 &&
              mesh.sourceLods[0].bakedSource.vertexCount == 0 &&
              mesh.sourceLods[0].source.vertexCount == 4);
    }));
}

// 계획의 LOD는 메시에서 원본이 있는 LOD와 하나씩 맞아야 한다. 저장된 본 번호가 옛 본 수를 넘으면
// 상한 데이터다.
TEST(SkeletalContentImport_SkinChecksPlanLods) {
    LodScene<SkeletalMesh> scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Edit([&](SkeletalMesh& mesh, const MeshLodImportContext&) noexcept {
        REQUIRE(FillMesh(mesh, scene.names, scene.allocator, 3));
        const SkeletonImportBone bones[] = {FileBone("ba", NoParentBone), FileBone("bd", 0),
                                            FileBone("bb", 0), FileBone("bc", 2)};
        // lods는 넣을 LOD 번호이고, second는 둘째 LOD의 본이다.
        const auto plan = [&](Span<const uint32> lods, bool baked, uint16 second) noexcept {
            SkeletalSkinPlan made(scene.allocator);
            MeshSource file(scene.allocator);
            CHECK(mesh_source_test::BuildQuad(file) && RigidWeights(file, 1) != MeshNoAttribute);
            for (usize index = 0; index < lods.Size(); ++index) {
                CHECK(AddPlanLod(made, scene.allocator, lods[index],
                                 index == 1 ? second : uint16{1}));
            }

            made.lods[0].hasBakedSource = baked;
            return PlanSkeletalSkin(mesh, nullptr, bones, file, scene.names, made).Error();
        };
        const uint32 all[] = {0, 1, 2};
        const uint32 gap[] = {0, 2};
        const uint32 mixed[] = {0, 2, 1};
        const uint32 extra[] = {0, 1, 2, 3};
        const uint32 late[] = {1, 2};
        CHECK(plan(all, false, 2) == ErrorCode::None);
        CHECK(plan(gap, false, 2) == ErrorCode::InvalidArgument &&
              plan(mixed, false, 2) == ErrorCode::InvalidArgument &&
              plan(extra, false, 2) == ErrorCode::InvalidArgument &&
              plan(late, false, 2) == ErrorCode::InvalidArgument &&
              plan(all, true, 2) == ErrorCode::InvalidArgument);
        CHECK(plan(all, false, 5) == ErrorCode::CorruptData);
        // LOD 0에 원본이 없는 메시에는 옮길 곳이 없다.
        mesh.sourceLods[0].hasSource = false;
        CHECK(plan(late, false, 2) == ErrorCode::InvalidArgument);
    }));
}

// 프로필: 메시가 아는 파일 프로필은 파일 것, 파일에 없는 것은 옛 것을 새 번호로, 메시가 모르는 것은
// 읽지 않는다.
TEST(SkeletalContentImport_SkinProfiles) {
    LodScene<SkeletalMesh> scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Edit([&](SkeletalMesh& mesh, const MeshLodImportContext&) noexcept {
        REQUIRE(FillMesh(mesh, scene.names, scene.allocator, 1));
        for (const StringView name : {StringView("Bulky"), StringView("Slim")}) {
            SkinWeightProfileInfo profile(scene.allocator);
            profile.name = scene.Intern(name);
            REQUIRE(mesh.skinWeightProfiles.TryPushBack(Move(profile)));
        }

        SkeletalSkinPlan plan(scene.allocator);
        // 기본 가중치와 Bulky가 쓰던 bc는 파일에 없다. 둘 다 파일 것으로 바뀌므로 괜찮다.
        REQUIRE(AddPlanLod(plan, scene.allocator, 0, 2) &&
                RigidProfile(plan.lods[0].source, "SkinWeights-Bulky", 2) &&
                RigidProfile(plan.lods[0].source, "SkinWeights-Slim", 1));
        const SkeletonImportBone bones[] = {FileBone("ba", NoParentBone), FileBone("bd", 0),
                                            FileBone("bb", 0)};
        MeshSource file(scene.allocator);
        REQUIRE(mesh_source_test::BuildQuad(file) && RigidWeights(file, 0) != MeshNoAttribute &&
                RigidProfile(file, "SkinWeights-Bulky", 1) &&
                RigidProfile(file, "SkinWeights-Unknown", 1));
        REQUIRE(PlanSkeletalSkin(mesh, nullptr, bones, file, scene.names, plan));
        const MeshSource& source = plan.lods[0].source;
        CHECK(BoneOf(source) == 0 && BoneOf(source, "SkinWeights-Bulky") == 1 &&
              BoneOf(source, "SkinWeights-Slim") == 2 &&
              source.FindAttribute(MeshElement::Vertex, "SkinWeights-Unknown") == MeshNoAttribute);

        // 파일에 없는 프로필이 파일에 없는 본을 쓰면 실패한다. 그 LOD는 0이다.
        SkeletalSkinPlan lost(scene.allocator);
        REQUIRE(AddPlanLod(lost, scene.allocator, 0, 0) &&
                RigidProfile(lost.lods[0].source, "SkinWeights-Slim", 2));
        MeshSource again(scene.allocator);
        REQUIRE(mesh_source_test::BuildQuad(again) && RigidWeights(again, 0) != MeshNoAttribute);
        SkeletalSkinDiagnostic problem;
        problem.lod = 7;
        CHECK(PlanSkeletalSkin(mesh, nullptr, bones, again, scene.names, lost, &problem).Error() ==
                  ErrorCode::InvalidArgument &&
              problem.issue == SkeletalSkinIssue::LodBone && problem.lod == 0 &&
              problem.bone == scene.Intern("bc"));
    }));
}

// 거부하는 까닭마다 본과 주인의 이름을 준다.
TEST(SkeletalContentImport_SkinRejects) {
    LodScene<SkeletalMesh> scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Edit([&](SkeletalMesh& mesh, const MeshLodImportContext&) noexcept {
        REQUIRE(FillMesh(mesh, scene.names, scene.allocator, 2));
        const SkeletonImportBone full[] = {FileBone("ba", NoParentBone), FileBone("bb", 0),
                                           FileBone("bc", 1)};
        const Span<const SkeletonImportBone> all(full);
        const Span<const SkeletonImportBone> two(full, 2);
        SkeletalSkinDiagnostic problem;
        const auto plan = [&](Span<const SkeletonImportBone> bones, bool weights,
                              const Skeleton* skeleton) noexcept {
            SkeletalSkinPlan made(scene.allocator);
            MeshSource file(scene.allocator);
            CHECK(AddPlanLod(made, scene.allocator, 0, 1) &&
                  AddPlanLod(made, scene.allocator, 1, 2) && mesh_source_test::BuildQuad(file));
            CHECK(!weights || RigidWeights(file, 1) != MeshNoAttribute);
            return PlanSkeletalSkin(mesh, skeleton, bones, file, scene.names, made, &problem)
                .Error();
        };
        CHECK(plan({}, true, nullptr) == ErrorCode::InvalidArgument &&
              problem.issue == SkeletalSkinIssue::NoBones);
        CHECK(plan(all, false, nullptr) == ErrorCode::InvalidArgument &&
              problem.issue == SkeletalSkinIssue::NoWeights);
        const SkeletonImportBone twice[] = {FileBone("ba", NoParentBone), FileBone("BA", 0)};
        CHECK(plan(twice, true, nullptr) == ErrorCode::InvalidArgument &&
              problem.issue == SkeletalSkinIssue::InvalidBones &&
              problem.bone == scene.Intern("ba"));
        // 가중치가 파일의 본 수를 넘는다.
        CHECK(plan(Span<const SkeletonImportBone>(full, 1), true, nullptr) ==
                  ErrorCode::CorruptData &&
              problem.issue == SkeletalSkinIssue::None);
        CHECK(plan(two, true, nullptr) == ErrorCode::InvalidArgument &&
              problem.issue == SkeletalSkinIssue::LodBone && problem.lod == 1 &&
              problem.bone == scene.Intern("bc"));

        REQUIRE(scene.registry->AddElement(scene.access, scene.mesh, mesh.clothing));
        mesh.clothing[0].name = scene.Intern("Cape");
        REQUIRE(mesh.clothing[0].usedBoneNames.TryPushBack(scene.Intern("bc")));
        CHECK(plan(two, true, nullptr) == ErrorCode::InvalidArgument &&
              problem.issue == SkeletalSkinIssue::ClothBone &&
              problem.owner == scene.Intern("Cape") && problem.bone == scene.Intern("bc"));
        // 이름을 쓰지 않아도 기준 본이 사라지면 안 된다.
        mesh.clothing[0].usedBoneNames.Clear();
        mesh.clothing[0].referenceBoneIndex = 2;
        CHECK(plan(two, true, nullptr) == ErrorCode::InvalidArgument &&
              problem.issue == SkeletalSkinIssue::ClothBone);
        mesh.clothing[0].referenceBoneIndex = 0;

        BoneSocket socket;
        socket.name = scene.Intern("Grip");
        socket.boneName = scene.Intern("bc");
        REQUIRE(mesh.sockets.TryPushBack(socket));
        CHECK(plan(two, true, nullptr) == ErrorCode::InvalidArgument &&
              problem.issue == SkeletalSkinIssue::SocketBone &&
              problem.owner == scene.Intern("Grip") && problem.bone == scene.Intern("bc"));
        // 옛 메시에도 없던 본을 쓰는 소켓은 이번에 잃는 것이 아니다.
        mesh.sockets[0].boneName = scene.Intern("Elsewhere");
        CHECK(plan(all, true, nullptr) == ErrorCode::None &&
              problem.issue == SkeletalSkinIssue::None);

        // 스켈레톤에서는 bc의 부모가 ba다.
        Skeleton skeleton(scene.allocator);
        REQUIRE(ChainBones(scene.names, SceneBones, skeleton.bones));
        skeleton.bones.bones[2].parentIndex = 0;
        CHECK(plan(all, true, &skeleton) == ErrorCode::InvalidArgument &&
              problem.issue == SkeletalSkinIssue::SkeletonMismatch &&
              problem.bone == scene.Intern("bc"));

        // 뿌리가 다른 스켈레톤이다.
        Skeleton other(scene.allocator);
        REQUIRE(ChainBones(scene.names, 1, other.bones));
        other.bones.bones[0].name = scene.Intern("Hips");
        CHECK(plan(all, true, &other) == ErrorCode::InvalidArgument &&
              problem.issue == SkeletalSkinIssue::SkeletonMismatch);

        MeshSource file(scene.allocator);
        REQUIRE(mesh_source_test::BuildQuad(file) && RigidWeights(file, 1) != MeshNoAttribute);
        SkeletalSkinPlan points(scene.allocator);
        MeshSource bare(scene.allocator);
        REQUIRE(AddPlanLod(points, scene.allocator, 0, 1) &&
                AddPlanLod(points, scene.allocator, 1, 2) && bare.AddVertex(Vec3(0, 0, 0)) &&
                RigidWeights(bare, 1) != MeshNoAttribute);
        CHECK(PlanSkeletalSkin(mesh, nullptr, all, bare, scene.names, points, &problem).Error() ==
                  ErrorCode::InvalidArgument &&
              problem.issue == SkeletalSkinIssue::NoTriangles);
        SkeletalSkinPlan empty(scene.allocator);
        CHECK(PlanSkeletalSkin(mesh, nullptr, all, file, scene.names, empty).Error() ==
              ErrorCode::InvalidArgument);
    }));
}

// 더할 본이 스켈레톤의 가상 본과 이름이 같으면 계획에서 거부한다. 전부터 잘못된 스켈레톤은 쓸 때
// 걸린다.
TEST(SkeletalContentImport_SkinChecksVirtualBones) {
    LodScene<SkeletalMesh> scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Edit([&](SkeletalMesh& mesh, const MeshLodImportContext&) noexcept {
        REQUIRE(FillMesh(mesh, scene.names, scene.allocator, 1));
        Skeleton skeleton(scene.allocator);
        REQUIRE(ChainBones(scene.names, SceneBones, skeleton.bones));
        while (skeleton.retargetModes.Size() < SceneBones) {
            REQUIRE(skeleton.retargetModes.TryPushBack(BoneTranslationRetarget::Animation));
        }

        VirtualBone hand;
        hand.sourceBone = scene.Intern("ba");
        hand.targetBone = scene.Intern("bc");
        hand.name = scene.Intern("VB hand");
        REQUIRE(skeleton.virtualBones.TryPushBack(hand));
        const SkeletonImportBone bones[] = {FileBone("ba", NoParentBone), FileBone("bb", 0),
                                            FileBone("bc", 1), FileBone("VB Hand", 2)};
        MeshSource file(scene.allocator);
        REQUIRE(mesh_source_test::BuildQuad(file) && RigidWeights(file, 1) != MeshNoAttribute);
        SkeletalSkinPlan plan(scene.allocator);
        REQUIRE(AddPlanLod(plan, scene.allocator, 0, 1));
        SkeletalSkinDiagnostic problem;
        CHECK(PlanSkeletalSkin(mesh, &skeleton, bones, file, scene.names, plan, &problem).Error() ==
                  ErrorCode::InvalidArgument &&
              problem.issue == SkeletalSkinIssue::VirtualBoneName && problem.bone == hand.name);

        // 접두사가 없는 가상 본은 이 임포트와 관계없이 잘못된 것이다.
        skeleton.virtualBones[0].name = scene.Intern("hand");
        SkeletalSkinPlan second(scene.allocator);
        REQUIRE(AddPlanLod(second, scene.allocator, 0, 1) &&
                PlanSkeletalSkin(mesh, &skeleton, bones, file, scene.names, second, &problem));
        StagedSkeletalSkin staged(scene.allocator);
        StagedSkeletalSkinLod lod(scene.allocator);
        lod.hasSource = true;
        REQUIRE(second.lods[0].source.Store(scene.bulk, scene.names, lod.source) &&
                staged.lods.TryPushBack(Move(lod)));
        CHECK(ApplySkeletalSkin(mesh, &skeleton, scene.names, Move(second), staged,
                                MeshLodImportFile(scene.allocator))
                      .Error() == ErrorCode::InvalidArgument &&
              mesh.bones.bones.Size() == SceneBones &&
              mesh.contentSources.last == SkeletalMeshContent::All);
    }));
}

// 계획의 어느 할당이 실패해도 OutOfMemory다.
TEST(SkeletalContentImport_SkinAllocationFailures) {
    LodScene<SkeletalMesh> scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Edit([&](SkeletalMesh& mesh, const MeshLodImportContext&) noexcept {
        REQUIRE(FillMesh(mesh, scene.names, scene.allocator, 2));
        Skeleton skeleton(scene.allocator);
        REQUIRE(ChainBones(scene.names, SceneBones, skeleton.bones));
        const SkeletonImportBone bones[] = {FileBone("ba", NoParentBone), FileBone("bd", 0),
                                            FileBone("bb", 0), FileBone("bc", 2)};
        test::NFailAllocator allocator(scene.allocator);
        bool done = false;
        uint64 attempt = 1;
        for (; !done && attempt < 1000; ++attempt) {
            allocator.DisableFailure();
            SkeletalSkinPlan plan(allocator);
            MeshSource file(allocator);
            REQUIRE(AddPlanLod(plan, allocator, 0, 1) && AddPlanLod(plan, allocator, 1, 2) &&
                    mesh_source_test::BuildQuad(file) && RigidWeights(file, 1) != MeshNoAttribute);
            SkeletalSkinDiagnostic problem;
            allocator.FailOnAttempt(attempt);
            auto planned =
                PlanSkeletalSkin(mesh, &skeleton, bones, file, scene.names, plan, &problem);
            allocator.DisableFailure();
            done = planned.IsOk();
            CHECK((done || planned.Error() == ErrorCode::OutOfMemory) &&
                  problem.issue == SkeletalSkinIssue::None);
        }

        CHECK(done && attempt > 5);
    }));
}

} // namespace skeletal_content_import_tests_file
