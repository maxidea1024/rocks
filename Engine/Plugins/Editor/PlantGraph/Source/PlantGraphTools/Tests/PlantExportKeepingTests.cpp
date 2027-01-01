// 다시 내보낼 때 지키는 것과 지문의 시험이다(Docs/Design/Foliage 19.10절 "다시 쓰기", "기록").
#include "PlantSkeletonTestSupport.h"

#include <Base/InitializerList.h>
#include <PlantGraphTools/Export/PlantFingerprint.h>
#include <PlantGraphTools/Export/PlantSlotKeeping.h>

namespace rocks::test::plant_export_keeping {

namespace {

using namespace rocks::plant;
using plant_skeleton::TestAllocator;

AssetId Asset(uint64 number) noexcept {
    return number == 0 ? AssetId{} : AssetId{Guid{7, number}};
}

// 이름과 머티리얼의 번호다. 0이면 비었다.
struct NamedMaterial {
    StringView name;
    uint64 material = 0;
};

// 옛 메시의 슬롯, 그때의 기록, 새 그래프의 슬롯으로 정한 머티리얼이 expected와 같은지 본다.
struct KeepBench {
    KeepBench() noexcept
        : slots(TestAllocator()), before(TestAllocator()), record(TestAllocator()),
          materials(TestAllocator()) {
    }

    template <usize Count>
    void Graph(const NamedMaterial (&values)[Count]) noexcept {
        slots.Clear();
        for (const NamedMaterial& value : values) {
            PlantExportSlot slot(TestAllocator());
            CHECK(slot.name.TryAssign(value.name));
            CHECK(slot.material.TryAssign(Asset(value.material), StringView()));
            CHECK(slots.TryPushBack(Move(slot)));
        }
    }

    template <usize Count>
    void Recorded(const NamedMaterial (&values)[Count]) noexcept {
        for (const NamedMaterial& value : values) {
            PlantExportedSlot slot(TestAllocator());
            CHECK(slot.name.TryAssign(value.name));
            CHECK(slot.material.TryAssign(Asset(value.material), StringView()));
            CHECK(record.slots.TryPushBack(Move(slot)));
        }
    }

    template <usize Count>
    void Mesh(const NamedMaterial (&values)[Count]) noexcept {
        for (const NamedMaterial& value : values) {
            CHECK(before.TryPushBack({.name = value.name, .material = Asset(value.material)}));
        }
    }

    template <usize Count>
    bool Gives(const uint64 (&expected)[Count], bool hasRecord = true) noexcept {
        CHECK(KeepPlantSlotMaterials(slots.View(), before.View(), hasRecord ? &record : nullptr,
                                     materials));
        bool isSame = materials.Size() == Count;
        for (usize index = 0; isSame && index < Count; ++index) {
            isSame = materials[index] == Asset(expected[index]);
        }

        return isSame;
    }

    Array<PlantExportSlot> slots;
    Array<PlantMeshSlot> before;
    PlantExportRecord record;
    Array<AssetId> materials;
};

// 지문을 재는 작은 내용이다.
struct PrintBench {
    PrintBench() noexcept : settings(TestAllocator()), draft(TestAllocator()) {
        CHECK(draft.mesh.AddVertex(Vec3(1.0f, 2.0f, 3.0f)));
        CHECK(draft.mesh.AddCorner(0));
        uv = draft.mesh
                 .AddAttribute(MeshElement::Corner, MeshAttributeName::TexCoord,
                               MeshValueType::Vec2, 1)
                 .Value();
        PlantExportSlot slot(TestAllocator());
        CHECK(slot.name.TryAssign("Trunk"));
        CHECK(draft.slots.TryPushBack(Move(slot)));
        PlantExportPart part(TestAllocator());
        CHECK(part.slots.TryPushBack(0));
        CHECK(draft.parts.TryPushBack(Move(part)));
        CHECK(draft.attachments.TryPushBack(PlantExportAttachment()));
    }

    // 지난번과 다른지다.
    bool IsChanged() noexcept {
        const ContentHash now =
            FingerprintPlantExport(settings, draft, Span<const AssetId>(&leaf, 1));
        const bool isChanged = !(now == last);
        last = now;
        return isChanged;
    }

    PlantExportSettings settings;
    PlantExportDraft draft;
    AssetId leaf = Asset(1);
    ContentHash last;
    uint32 uv = 0;
};

} // namespace

// 그래프에서 바꾼 것은 바뀌고 사람이 바꾼 것과 비운 것은 남는다.
TEST(PlantSlotKeeping_TellsTheUserFromTheGraph) {
    KeepBench bench;
    bench.Recorded({{"Trunk", 1}, {"Trunk2", 2}, {"Oak_Leaf", 3}, {"Twig_Leaf", 0}});
    bench.Mesh({{"Trunk", 1}, {"Trunk2", 9}, {"Oak_Leaf", 0}, {"Twig_Leaf", 0}});
    bench.Graph({{"Trunk", 5}, {"Trunk2", 2}, {"Oak_Leaf", 3}, {"Twig_Leaf", 6}});
    CHECK(bench.Gives({5, 9, 0, 6}));
    // 그래프가 같은 슬롯을 비웠거나 사람이 바꾼 슬롯의 것을 바꿨다.
    bench.Graph({{"trunk", 0}, {"Trunk2", 8}, {"Oak_Leaf", 3}, {"Twig_Leaf", 0}});
    CHECK(bench.Gives({0, 9, 0, 0}));
}

// 층이 앞에 끼어들거나 빠져 번호가 밀려도 바꾼 것이 제 나무껍질을 따라간다.
TEST(PlantSlotKeeping_FollowsTheMaterial) {
    KeepBench bench;
    bench.Recorded({{"Trunk", 1}, {"Trunk2", 2}});
    bench.Mesh({{"Trunk", 9}, {"Trunk2", 2}});
    bench.Graph({{"Trunk", 7}, {"Trunk2", 1}, {"Trunk3", 2}});
    CHECK(bench.Gives({7, 9, 2}));
    bench.Graph({{"Trunk", 2}});
    CHECK(bench.Gives({2}));
    bench.Graph({{"Trunk", 2}, {"Trunk2", 1}});
    CHECK(bench.Gives({2, 9}));
}

// 빈 슬롯도 하나뿐이면 밀린 자리를 따라간다. 여럿이면 이름으로 잇는다.
TEST(PlantSlotKeeping_FollowsTheEmptySlot) {
    KeepBench one;
    one.Recorded({{"Trunk", 0}});
    one.Mesh({{"Trunk", 9}});
    one.Graph({{"Trunk", 3}, {"Trunk2", 0}});
    CHECK(one.Gives({3, 9}));

    KeepBench swapped;
    swapped.Recorded({{"Trunk", 0}, {"Trunk2", 2}});
    swapped.Mesh({{"Trunk", 9}, {"Trunk2", 2}});
    swapped.Graph({{"Trunk", 2}, {"Trunk2", 0}});
    CHECK(swapped.Gives({2, 9}));

    KeepBench many;
    many.Recorded({{"Trunk", 0}, {"Oak_Leaf", 0}});
    many.Mesh({{"Trunk", 8}, {"Oak_Leaf", 9}});
    many.Graph({{"Trunk", 3}, {"Birch_Leaf", 0}});
    CHECK(many.Gives({8, 0}));
}

// 기록에는 그래프의 머티리얼이 남으므로 몇 번을 다시 내보내도 바꾼 것이 남는다.
TEST(PlantSlotKeeping_KeepsTheEditEveryTime) {
    KeepBench bench;
    bench.Recorded({{"Trunk", 1}});
    bench.Mesh({{"Trunk", 9}});
    bench.Graph({{"Trunk", 1}});
    for (uint32 time = 0; time < 3; ++time) {
        CHECK(bench.Gives({9}));
        bench.before[0].material = bench.materials[0];
        REQUIRE(
            bench.record.slots[0].material.TryAssign(bench.slots[0].material.asset, StringView()));
    }
}

// 기록이 없으면 이름이 같은 것을 지킨다. 기록에 없는 슬롯은 따로 넣은 LOD의 것이라 쓰지 않는다.
TEST(PlantSlotKeeping_WithoutARecord) {
    KeepBench bench;
    bench.Mesh({{"Trunk", 4}, {"Other", 5}});
    bench.Graph({{"TRUNK", 1}, {"Oak_Leaf", 5}});
    CHECK(bench.Gives({4, 5}, false));
    CHECK(bench.Gives({1, 5}));
    bench.before.Clear();
    CHECK(bench.Gives({1, 5}, false));
}

// 만들 것이 달라지면 지문이 바뀌고, 그렇지 않으면 그대로다.
TEST(PlantFingerprint_CoversTheContent) {
    PrintBench bench;
    CHECK(bench.IsChanged() && !bench.IsChanged());
    REQUIRE(bench.settings.folder.TryAssign("/Game/Trees"));
    REQUIRE(bench.settings.assetName.TryAssign("Oak"));
    bench.settings.existingAsset = PlantExportPolicy::Append;
    CHECK(!bench.IsChanged());

    bench.settings.shapePreservation = VirtualGeometryShapePreservation::None;
    CHECK(bench.IsChanged());
    bench.settings.meshType = PlantExportMeshType::Static;
    CHECK(bench.IsChanged());
    bench.draft.mesh.SetVec2(bench.uv, 0, 0, Vec2(0.5f, 0.0f));
    CHECK(bench.IsChanged());
    bench.draft.mesh.Positions()[0].x = 4.0f;
    CHECK(bench.IsChanged());
    bench.leaf = Asset(2);
    CHECK(bench.IsChanged());
    REQUIRE(bench.draft.slots[0].material.TryAssign(Asset(3), StringView()));
    CHECK(bench.IsChanged());
    REQUIRE(bench.draft.slots[0].name.TryAssign("Bark"));
    CHECK(bench.IsChanged());
    bench.draft.attachments[0].transform.scale.x = 2.0;
    CHECK(bench.IsChanged());
    bench.draft.attachments[0].bone = 0;
    CHECK(bench.IsChanged());
    PlantExportBone bone(TestAllocator());
    REQUIRE(bone.name.TryAssign("Root"));
    REQUIRE(bench.draft.bones.TryPushBack(Move(bone)));
    CHECK(bench.IsChanged());
    bench.draft.bones[0].pose.translation.x = 3.0;
    CHECK(bench.IsChanged());
    bench.draft.bones[0].parent = 0;
    CHECK(bench.IsChanged());
    bench.draft.parts[0].slots[0] = 1;
    CHECK(bench.IsChanged());
    PlantExportCapsule capsule;
    capsule.radius = 1.0f;
    REQUIRE(bench.draft.capsules.TryPushBack(capsule));
    CHECK(bench.IsChanged());
    bench.draft.capsules[0].length = 2.0f;
    CHECK(bench.IsChanged());
}

} // namespace rocks::test::plant_export_keeping
