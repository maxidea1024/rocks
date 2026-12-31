#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/SkeletonSlots.h"
#include "AnimationCompositionCommandsTestBench.h"

#include <Base/InitializerList.h>
#include <ToolElements/Dialogs/MessageDialog.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuRow.h>

// 슬롯 줄의 메뉴와 편집, 스켈레톤의 슬롯 목록의 시험이다(Docs/Design/AnimationComposition 13.8.2,
// 13.14.6절).
namespace animation_composition_slot_commands_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_composition_commands_test_support;

namespace {

struct SlotsBench : CommandsBench {
    // 스켈레톤의 기본 그룹에 슬롯 하나를 더한다.
    bool AddSkeletonSlot(StringView slot) noexcept {
        return assets.Change<Skeleton>(assets.Asset(SkeletonId), [&](Skeleton& skeleton) noexcept {
            return skeleton.slotGroups[0].slots.TryPushBack(assets.N(slot));
        }) && Refresh();
    }

    bool HasSlot(uint32 track, StringView slot) noexcept {
        return track < Draft().TrackCount() &&
               ShowsAs(assets.edits.NameText(Draft().TrackSlot(track)), slot);
    }

    uint32 Number(uint32 track) const noexcept {
        return assets.edits.TrackNumber(track);
    }

    AnimationCompositionSlotCommands& Slots() const noexcept {
        return commands->Slots();
    }

    bool OpenUpperMenu() noexcept {
        return OpenMenu(At(1.8, Upper, 0.5f));
    }

    bool SetSync(StringView slot) noexcept {
        return assets.Modify([&](AnimationComposition& composition) noexcept {
            composition.syncGroup = assets.N("Locomotion");
            composition.syncSlot = slot.IsEmpty() ? Name{} : assets.N(slot);
            return true;
        }) && Refresh();
    }
};

} // namespace

TEST(EditorAnimation_CompositionSlotsNameMenu) {
    SlotsBench bench;
    REQUIRE(bench.ready && bench.AddSkeletonSlot("Legs") && bench.OpenUpperMenu());
    ui::MenuRow* row = bench.SubRow("Slot Name", "UpperBody");
    REQUIRE(row != nullptr);
    CHECK(row->IsChecked() && row->CheckKind() == ui::MenuCheckKind::Radio);
    ui::Element* const root = bench.view->Parent();
    // 고르면 문제가 되는 것에는 까닭이 붙는다. 그래도 고를 수 있다.
    CHECK(BlendWindowBench::FindRow(root, "DefaultSlot (used by another track)") != nullptr);
    ui::MenuRow* const face = BlendWindowBench::FindRow(root, "Face (another slot group)");
    REQUIRE(face != nullptr);
    face->Invoke();
    CHECK(bench.HasSlot(1, "Face"));

    // 첫 줄은 그룹을 정하므로 다른 그룹이어도 까닭이 없다.
    REQUIRE(bench.Undo() && bench.OpenMenu(bench.At(0.5, Base, 0.75f)));
    row = bench.SubRow("Slot Name", "Face");
    CHECK(row != nullptr && !row->IsChecked());
}

TEST(EditorAnimation_CompositionSlotsAddAndDuplicate) {
    SlotsBench bench;
    REQUIRE(bench.ready && bench.OpenUpperMenu());
    // 그룹의 슬롯을 모두 쓴다.
    CHECK(bench.HasRow("New Slot") && !bench.IsOn("New Slot") && !bench.IsOn("Duplicate Slot"));
    bench.Slots().Duplicate(bench.Number(0));
    CHECK(bench.Draft().TrackCount() == 2);

    REQUIRE(bench.AddSkeletonSlot("Legs") && bench.OpenUpperMenu());
    const usize steps = bench.Steps();
    CHECK(bench.IsOn("New Slot"));
    ui::MenuRow* const used = bench.SubRow("New Slot", "UpperBody");
    REQUIRE(used != nullptr && !used->IsEnabled());
    ui::MenuRow* const legs = BlendWindowBench::FindRow(bench.view->Parent(), "Legs");
    REQUIRE(legs != nullptr && legs->IsEnabled());
    legs->Invoke();
    CHECK(bench.HasSlot(2, "Legs") && bench.Draft().SegmentCount(2) == 0);
    CHECK(bench.Steps() == steps + 1);

    REQUIRE(bench.Undo() && bench.OpenMenu(bench.At(0.5, Base, 0.75f)));
    REQUIRE(bench.Invoke("Duplicate Slot"));
    CHECK(bench.HasSlot(2, "Legs") && bench.assets.Order(2, "Walk,Run,Jog"));
}

TEST(EditorAnimation_CompositionSlotsDeleteAndMove) {
    SlotsBench bench;
    REQUIRE(bench.ready && bench.OpenUpperMenu());
    REQUIRE(bench.Invoke("Set as Root Motion Source"));
    CHECK(bench.HasSlot(0, "UpperBody") && bench.HasSlot(1, "DefaultSlot"));
    REQUIRE(bench.Undo() && bench.OpenMenu(bench.At(0.5, Base, 0.75f)));
    CHECK(bench.HasRow("Set as Root Motion Source") && !bench.IsOn("Set as Root Motion Source"));
    REQUIRE(bench.Invoke("Delete Slot"));
    CHECK(bench.Draft().TrackCount() == 1 && bench.HasSlot(0, "UpperBody"));
    CHECK(!bench.modals->isOpen);

    // 하나는 남아야 한다. 하나뿐이면 연결할 곳을 고를 것도 없다.
    REQUIRE(bench.OpenMenu(bench.At(0.9, Base, 0.75f)));
    CHECK(bench.HasRow("Delete Slot") && !bench.IsOn("Delete Slot"));
    CHECK(bench.HasRow("Set Elements to") && !bench.HasRow("Link All Elements to Slot"));
}

// 동기 마커를 주는 줄이면 묻는다. 빈 syncSlot은 첫 줄이다.
TEST(EditorAnimation_CompositionSlotsAskBeforeSyncSlot) {
    SlotsBench bench;
    REQUIRE(bench.ready && bench.SetSync({}));
    bench.Slots().Remove(bench.Number(1));
    CHECK(!bench.modals->isOpen && bench.Draft().TrackCount() == 1);
    REQUIRE(bench.Undo());
    bench.Slots().Remove(bench.Number(0));
    CHECK(bench.modals->isOpen && ShowsAs(bench.modals->title, "Animation Composition Editor"));
    REQUIRE(bench.Answer(1));
    CHECK(bench.Draft().TrackCount() == 2);
    bench.Slots().Remove(bench.Number(0));
    REQUIRE(bench.Answer(0));
    CHECK(bench.Draft().TrackCount() == 1 && bench.HasSlot(0, "UpperBody"));

    REQUIRE(bench.Undo() && bench.SetSync("UpperBody"));
    bench.Slots().Remove(bench.Number(1));
    REQUIRE(bench.modals->isOpen);
    // 창을 놓으면 답 없이 닫힌다.
    bench.CloseParts();
    CHECK(!bench.modals->isOpen && bench.Draft().TrackCount() == 2);
}

TEST(EditorAnimation_CompositionSlotsLinkElements) {
    SlotsBench bench;
    REQUIRE(bench.ready && bench.OpenMenu(bench.Empty(0.5)));
    const usize steps = bench.Steps();
    ui::MenuRow* row = bench.SubRow("Set Elements to", "Proportional");
    REQUIRE(row != nullptr);
    row->Invoke();
    CHECK(bench.Steps() == steps + 1);
    for (const AnimationCompositionSection& section : bench.Draft().Sections()) {
        CHECK(section.linkMethod == AnimationLinkMethod::Proportional);
    }

    REQUIRE(bench.OpenMenu(bench.Empty(0.5)));
    row = bench.SubRow("Link All Elements to Slot", "UpperBody");
    REQUIRE(row != nullptr);
    row->Invoke();
    CHECK(bench.Steps() == steps + 2);
    for (const AnimationCompositionSection& section : bench.Draft().Sections()) {
        CHECK(section.linkSlot == bench.assets.N("UpperBody"));
    }
}

// 줄 이름의 메뉴도 같다.
TEST(EditorAnimation_CompositionSlotsRowMenu) {
    SlotsBench bench;
    REQUIRE(bench.ready);
    CHECK(!bench.tracks.RowAt(Upper).menuLabel.IsEmpty());
    auto context = ui::MenuContext::ForElement(bench.screen.allocator, *bench.view,
                                               bench.screen.MakeShaper(), bench.Menu());
    REQUIRE(context);
    ui::MenuBuilder menu(context.Value(), nullptr);
    REQUIRE(bench.tracks.FillRowMenu(Upper, menu));
    const auto panel = menu.MakePanel();
    REQUIRE(panel);
    ui::Element* const rows = panel.Value().Get();
    for (const StringView text : {"Slot Name", "New Slot", "Duplicate Slot", "Delete Slot"}) {
        CHECK(BlendWindowBench::FindRow(rows, text) != nullptr);
    }

    // 메뉴는 그 줄의 것이다. 둘째 줄을 지운다.
    ui::MenuRow* const remove = BlendWindowBench::FindRow(rows, "Delete Slot");
    REQUIRE(remove != nullptr && remove->IsEnabled());
    remove->Invoke();
    CHECK(bench.Refresh() && bench.Draft().TrackCount() == 1 && bench.HasSlot(0, "DefaultSlot"));
    bench.CloseParts();
    (void)bench.tracks.Revision();
    CHECK(bench.tracks.RowAt(Upper - 1).menuLabel.IsEmpty());
}

// ---- 스켈레톤의 슬롯 ----

TEST(EditorAnimation_SkeletonSlotsAddTheDefaultSlot) {
    SlotsBench bench;
    REQUIRE(bench.ready);
    Array<AnimationSlotGroup> groups(bench.screen.allocator);
    const auto read = [&](auto&& change) noexcept {
        return bench.assets.Change<Skeleton>(bench.assets.Asset(SkeletonId), change) &&
               ReadSkeletonSlots(bench.assets.Packages(), bench.assets.Asset(SkeletonId), groups);
    };
    const Name standard = bench.assets.N(DefaultAnimationSlotName);
    REQUIRE(read([](Skeleton&) noexcept { return true; }) && groups.Size() == 2);
    CHECK(groups[0].slots.Size() == 2 && groups[1].slots.Size() == 1);

    // 기본 그룹에 적혀 있지 않으면 맨 앞에 더한다.
    REQUIRE(read([](Skeleton& skeleton) noexcept {
        return skeleton.slotGroups[0].slots.TryRemoveAt(0).IsOk();
    }));
    REQUIRE(groups.Size() == 2 && groups[0].slots.Size() == 2);
    CHECK(groups[0].slots[0] == standard);

    // 다른 그룹에 적혀 있으면 그대로다.
    REQUIRE(read([&](Skeleton& skeleton) noexcept {
        return skeleton.slotGroups[1].slots.TryPushBack(standard).IsOk();
    }));
    CHECK(groups[0].slots.Size() == 1 && groups[1].slots.Size() == 2);

    // 그때 빠진 기본 그룹은 빈 채로 더한다.
    REQUIRE(read(
        [](Skeleton& skeleton) noexcept { return skeleton.slotGroups.TryRemoveAt(0).IsOk(); }));
    REQUIRE(groups.Size() == 2);
    CHECK(groups[0].name == bench.assets.N(DefaultAnimationSlotGroupName) &&
          groups[0].slots.IsEmpty() && groups[1].slots.Contains(standard));

    REQUIRE(read([](Skeleton& skeleton) noexcept {
        skeleton.slotGroups.Clear();
        return true;
    }));
    REQUIRE(groups.Size() == 1 && groups[0].slots.Size() == 1);
    CHECK(groups[0].slots[0] == standard &&
          groups[0].name == bench.assets.N(DefaultAnimationSlotGroupName));

    CHECK(!ReadSkeletonSlots(bench.assets.Packages(), bench.assets.Asset(WalkId), groups));
    CHECK(groups.IsEmpty());
}

} // namespace animation_composition_slot_commands_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
