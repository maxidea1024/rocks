#include "StaticMeshAssemblyScene.h"

#include <Base/InitializerList.h>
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

} // namespace mesh_assembly_builder_tests_file
