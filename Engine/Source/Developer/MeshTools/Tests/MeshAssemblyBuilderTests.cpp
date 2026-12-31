#include "SkinnedMeshTestSupport.h"
#include "StaticMeshAssemblyScene.h"

#include <Base/InitializerList.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Material/Material.generated.h>
#include <Material/MaterialBase.generated.h>

// 코드로 조립 메시를 만드는 시험이다(Docs/Design/Polyte 11.8절).
using namespace rocks;
namespace mesh_assembly_builder_tests_file {

using namespace rocks::test::static_mesh_cook_test;

namespace {

// 이름이 name인 슬롯의 머티리얼을 정한다.
struct SlotSpec {
    StringView name;
    ObjectHandle material{};
};

bool SetSlots(AssemblyScene& scene, ObjectHandle mesh, Span<const SlotSpec> slots) noexcept {
    return scene.EditMesh(mesh, [&](StaticMesh& value) noexcept {
        for (usize index = 0; index < slots.Size(); ++index) {
            if (index >= value.materialSlots.Size() &&
                !scene.editor->AddElement(scene.EditorAccess(), mesh, value.materialSlots)) {
                return false;
            }

            auto name = scene.names.TryIntern(slots[index].name);
            if (!name) {
                return false;
            }

            MeshMaterialSlot& slot = value.materialSlots[index];
            slot.slotName = name.Value();
            if (!scene.editor->SetElementReference(scene.EditorAccess(), mesh, value.materialSlots,
                                                   index, slot.material, slots[index].material)) {
                return false;
            }
        }

        return true;
    });
}

// 부품 number의 대응이 expected인지다.
bool MapsTo(AssemblyScene& scene, int32 number, Span<const int32> expected) noexcept {
    return scene.Edit([&](StaticMesh& value) noexcept {
        const Array<int32>& slots = value.assembly.parts[static_cast<usize>(number)].materialSlots;
        bool same = slots.Size() == expected.Size();
        for (usize index = 0; same && index < slots.Size(); ++index) {
            same = slots[index] == expected[index];
        }

        return same;
    });
}

usize SlotCount(AssemblyScene& scene) noexcept {
    usize count = 0;
    CHECK(scene.Edit([&](StaticMesh& value) noexcept {
        count = value.materialSlots.Size();
        return true;
    }));
    return count;
}

} // namespace

// 슬롯을 맞추는 세 방법이다. 맞는 슬롯이 없으면 부품의 슬롯을 더한다.
TEST(MeshAssemblyBuilder_MergesMaterialSlots) {
    AssemblyScene scene;
    REQUIRE(scene.ready && scene.MakeRoot(160));
    const ObjectHandle part = scene.AddMesh(161, PartRadius);
    REQUIRE(!part.IsNull());
    ObjectHandle materials[2] = {};
    for (uint32 index = 0; index < 2; ++index) {
        auto made = scene.editor->NewObject<Material>(scene.EditorAccess(), TypeIdOf<Material>(),
                                                      scene.mesh, index == 0 ? "A" : "B");
        REQUIRE(made);
        materials[index] = made.Value().Handle();
    }

    const SlotSpec own[] = {{"Bark", materials[0]}, {"Leaf", materials[1]}};
    const SlotSpec theirs[] = {{"Leaf", materials[0]}, {"Moss", materials[1]}, {"Bark", {}}};
    REQUIRE(SetSlots(scene, scene.mesh, own) && SetSlots(scene, part, theirs));
    MeshAssemblyBuilder builder(*scene.editor, scene.EditorAccess(), scene.mesh);

    auto material = builder.AddPart(part, MeshAssemblySlotMerge::SameMaterial);
    REQUIRE(material);
    const int32 byMaterial[] = {0, 1, 2};
    CHECK(material.Value() == 0 && MapsTo(scene, 0, byMaterial) && SlotCount(scene) == 3);

    auto name = builder.AddPart(part, MeshAssemblySlotMerge::SameSlotName);
    REQUIRE(name);
    const int32 byName[] = {1, 3, 0};
    CHECK(name.Value() == 1 && MapsTo(scene, 1, byName) && SlotCount(scene) == 4);
    CHECK(scene.Edit([&](StaticMesh& value) noexcept {
        const MeshMaterialSlot& added = value.materialSlots[3];
        return added.material.Handle() == materials[1] &&
               value.materialSlots[1].material.Handle() == materials[1];
    }));

    // 번호로 맞추면 첫 번째 것과 대응이 같아 같은 부품이다.
    auto index = builder.AddPart(part, MeshAssemblySlotMerge::SameIndex);
    REQUIRE(index);
    CHECK(index.Value() == 0 && SlotCount(scene) == 4);
    CHECK(scene.Edit([](StaticMesh& value) noexcept { return value.assembly.parts.Size() == 2; }));
}

TEST(MeshAssemblyBuilder_AddsAttachments) {
    AssemblyScene scene;
    REQUIRE(scene.ready && scene.MakeRoot(162));
    const ObjectHandle part = scene.AddMesh(163, PartRadius);
    REQUIRE(!part.IsNull());
    MeshAssemblyBuilder builder(*scene.editor, scene.EditorAccess(), scene.mesh);
    CHECK(builder.AddAttachment(0, At(1.0)).Error() == ErrorCode::NotFound);
    CHECK(builder.AddPart(ObjectHandle{}, MeshAssemblySlotMerge::SameIndex).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(builder.AddPart(scene.mesh, MeshAssemblySlotMerge::SameIndex).Error() ==
          ErrorCode::InvalidArgument);
    auto number = builder.AddPart(part, MeshAssemblySlotMerge::SameIndex);
    REQUIRE(number);
    for (const int32 wrong : {-1, 1}) {
        CHECK(builder.AddAttachment(wrong, At(1.0)).Error() == ErrorCode::NotFound);
    }

    for (const Vec3d scale :
         {Vec3d(1.0, 0.0, 1.0), Vec3d(mesh_source_test::TestInfinity(), 1.0, 1.0)}) {
        CHECK(builder.AddAttachment(0, Scaled(scale, 1.0)).Error() == ErrorCode::InvalidArgument);
    }

    REQUIRE(builder.AddAttachment(0, At(80.0)) &&
            builder.AddAttachment(0, Scaled(Vec3d(-1.0, 2.0, 1.0), 120.0)));
    CHECK(scene.Edit([](StaticMesh& value) noexcept {
        const Array<MeshAssemblyAttachment>& attachments = value.assembly.attachments;
        return attachments.Size() == 2 && attachments[1].part == 0 &&
               attachments[0].transform.translation.x == 80.0 &&
               attachments[1].transform.scale.y == 2.0;
    }));
}

namespace {

// 장면의 메시 아래에 본 count개(사슬)와 슬롯 하나인 스킨 메시를 만든다.
ObjectHandle AddSkinned(AssemblyScene& scene, StringView name, uint32 count) noexcept {
    auto made = scene.editor->NewObject<SkeletalMesh>(scene.EditorAccess(),
                                                      TypeIdOf<SkeletalMesh>(), scene.mesh, name);
    if (!made) {
        return ObjectHandle{};
    }

    const ObjectHandle handle = made.Value().Handle();
    auto borrowed = scene.editor->ResolveForWrite<SkeletalMesh>(scene.EditorAccess(), handle);
    if (!borrowed) {
        return ObjectHandle{};
    }

    auto value = borrowed.Value().Get();
    return value && skinned_mesh_test::ChainBones(scene.names, count, value.Value()->bones) &&
                   scene.editor->AddElement(scene.EditorAccess(), handle,
                                            value.Value()->materialSlots)
               ? handle
               : ObjectHandle{};
}

} // namespace

// 스킨 메시에는 정적·스킨 부품을 붙이고 붙임마다 본을 준다.
TEST(MeshAssemblyBuilder_AttachesToBones) {
    AssemblyScene scene;
    REQUIRE(scene.ready && scene.MakeRoot(164));
    const ObjectHandle part = scene.AddMesh(165, PartRadius);
    const ObjectHandle owner = AddSkinned(scene, "Owner", 3);
    const ObjectHandle skinned = AddSkinned(scene, "Part", 1);
    REQUIRE(!part.IsNull() && !owner.IsNull() && !skinned.IsNull());
    MeshAssemblyBuilder builder(*scene.editor, scene.EditorAccess(), owner);
    auto first = builder.AddPart(part, MeshAssemblySlotMerge::SameIndex);
    auto second = builder.AddPart(skinned, MeshAssemblySlotMerge::SameIndex);
    auto again = builder.AddPart(part, MeshAssemblySlotMerge::SameIndex);
    REQUIRE(first && second && again);
    CHECK(first.Value() == 0 && second.Value() == 1 && again.Value() == 0);

    char text[16] = {};
    MeshAssemblyBone bones[2];
    bones[0].name = animation_test::Intern(scene.names, animation_test::LetterName('b', 2, text));
    bones[1].name = animation_test::Intern(scene.names, animation_test::LetterName('b', 0, text));
    bones[1].weight = 3.0f;
    REQUIRE(builder.AddAttachment(0, At(10.0), MeshAssemblySpace::Local, bones));
    REQUIRE(builder.AddAttachment(1, At(20.0), MeshAssemblySpace::BoneRelative,
                                  Span<const MeshAssemblyBone>(bones, 1)));
    const auto error = [&](int32 number, const Transform& place,
                           Span<const MeshAssemblyBone> used) noexcept {
        auto added = builder.AddAttachment(number, place, MeshAssemblySpace::Local, used);
        return added ? ErrorCode::None : added.Error();
    };
    CHECK(error(2, At(1.0), bones) == ErrorCode::NotFound);
    CHECK(error(0, Scaled(Vec3d(0.0, 1.0, 1.0), 1.0), bones) == ErrorCode::InvalidArgument);
    CHECK(error(0, At(1.0), {}) == ErrorCode::InvalidArgument);
    CHECK(builder.AddAttachment(0, At(1.0)).Error() == ErrorCode::InvalidArgument);
    bones[1].weight = -1.0f;
    CHECK(error(0, At(1.0), bones) == ErrorCode::InvalidArgument);
    bones[1].weight = 1.0f;
    bones[1].name = scene.names.TryIntern("nothing").Value();
    CHECK(error(0, At(1.0), bones) == ErrorCode::InvalidArgument);

    auto borrowed = scene.editor->Resolve<SkeletalMesh>(scene.EditorAccess(), owner);
    REQUIRE(borrowed);
    auto value = borrowed.Value().Get();
    REQUIRE(value);
    const MeshAssembly& assembly = value.Value()->assembly;
    REQUIRE(assembly.parts.Size() == 2 && assembly.attachments.Size() == 2);
    CHECK(assembly.parts[0].staticMesh.Handle() == part &&
          assembly.parts[0].skeletalMesh.Handle().IsNull());
    CHECK(assembly.parts[1].skeletalMesh.Handle() == skinned &&
          assembly.parts[1].staticMesh.Handle().IsNull());
    const MeshAssemblyAttachment& placed = assembly.attachments[0];
    REQUIRE(placed.bones.Size() == 2 && assembly.attachments[1].bones.Size() == 1);
    CHECK(placed.bones[0].name == bones[0].name && placed.bones[1].weight == 3.0f);
    CHECK(assembly.attachments[1].space == MeshAssemblySpace::BoneRelative &&
          assembly.attachments[1].part == 1);
}

// 정적 메시에는 스킨 부품도 본도 줄 수 없다. 메시가 아닌 객체는 부품도 주인도 되지 못한다.
TEST(MeshAssemblyBuilder_RejectsWrongKinds) {
    AssemblyScene scene;
    REQUIRE(scene.ready && scene.MakeRoot(166));
    const ObjectHandle part = scene.AddMesh(167, PartRadius);
    const ObjectHandle skinned = AddSkinned(scene, "Skinned", 1);
    REQUIRE(!part.IsNull() && !skinned.IsNull());
    MeshAssemblyBuilder builder(*scene.editor, scene.EditorAccess(), scene.mesh);
    CHECK(builder.AddPart(skinned, MeshAssemblySlotMerge::SameIndex).Error() ==
          ErrorCode::InvalidArgument);
    REQUIRE(builder.AddPart(part, MeshAssemblySlotMerge::SameIndex));
    char text[16] = {};
    MeshAssemblyBone bone;
    bone.name = animation_test::Intern(scene.names, animation_test::LetterName('b', 0, text));
    CHECK(builder
              .AddAttachment(0, At(1.0), MeshAssemblySpace::Local,
                             Span<const MeshAssemblyBone>(&bone, 1))
              .Error() == ErrorCode::InvalidArgument);

    auto material = scene.editor->NewObject<Material>(scene.EditorAccess(), TypeIdOf<Material>(),
                                                      scene.mesh, "A");
    REQUIRE(material);
    const ObjectHandle other = material.Value().Handle();
    CHECK(builder.AddPart(other, MeshAssemblySlotMerge::SameIndex).Error() ==
          ErrorCode::TypeMismatch);
    MeshAssemblyBuilder wrong(*scene.editor, scene.EditorAccess(), other);
    CHECK(wrong.AddPart(part, MeshAssemblySlotMerge::SameIndex).Error() == ErrorCode::TypeMismatch);
}

} // namespace mesh_assembly_builder_tests_file
