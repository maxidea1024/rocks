#include <Animation/Skeleton.h>
#include <AnimationTools/AnimationSlotGroupDraft.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 슬롯 그룹의 초안 시험이다(Docs/Design/AnimationComposition 13.17.10절): 기본 그룹과 슬롯, 새
// 이름, 자리, 어긋난 자료 고치기, 견주기, 할당 실패.
using namespace rocks;
namespace animation_slot_group_draft_tests_file {

namespace {

// DefaultGroup(DefaultSlot, FullBody)과 Upper(UpperBody, Arms)다.
struct SlotScene {
    SlotScene() noexcept : names(allocator), groups(allocator), draft(allocator) {
        ready = names.Initialize() && AddGroup("DefaultGroup", {"DefaultSlot", "FullBody"}) &&
                AddGroup("Upper", {"UpperBody", "Arms"}) && Read();
    }

    Name N(StringView text) noexcept {
        auto name = names.TryIntern(text);
        CHECK(name);
        return name ? name.Value() : Name{};
    }

    template <usize Count>
    bool AddGroup(StringView name, const StringView (&slots)[Count]) noexcept {
        AnimationSlotGroup group(allocator);
        group.name = N(name);
        for (const StringView slot : slots) {
            if (!group.slots.TryPushBack(N(slot))) {
                return false;
            }
        }

        return groups.TryPushBack(Move(group)).IsOk();
    }

    bool Read() noexcept {
        return draft.Read(groups.View(), names).IsOk();
    }

    // draft의 그룹 group에 슬롯이 없는지다.
    bool HasNone(uint32 group) const noexcept {
        return group < draft.Groups().Size() && draft.Groups()[group].slots.IsEmpty();
    }

    // draft의 그룹 group이 slots만 차례로 갖는지다.
    template <usize Count>
    bool Has(uint32 group, const StringView (&slots)[Count]) noexcept {
        if (group >= draft.Groups().Size() || draft.Groups()[group].slots.Size() != Count) {
            return false;
        }

        usize index = 0;
        for (const StringView slot : slots) {
            if (!(draft.Groups()[group].slots[index++] == N(slot))) {
                return false;
            }
        }

        return true;
    }

    SystemAllocator allocator;
    NamePool names;
    Array<AnimationSlotGroup> groups;
    AnimationSlotGroupDraft draft;
    bool ready = false;
};

} // namespace

TEST(AnimationSlotGroupDraft_KeepsTheDefaults) {
    SlotScene scene;
    REQUIRE(scene.ready && scene.draft.Groups().Size() == 2);
    CHECK(scene.Has(0, {"DefaultSlot", "FullBody"}) && scene.Has(1, {"UpperBody", "Arms"}));

    // 적혀 있지 않으면 맨 앞에 더한다. 슬롯이 다른 그룹에 있어도 그룹은 보인다.
    scene.groups.Clear();
    REQUIRE(scene.Read() && scene.draft.Groups().Size() == 1);
    CHECK(scene.Has(0, {"DefaultSlot"}));
    REQUIRE(scene.AddGroup("Upper", {"DefaultSlot"}) && scene.Read());
    REQUIRE(scene.draft.Groups().Size() == 2);
    CHECK(scene.draft.Groups()[0].name == scene.N("DefaultGroup"));
    CHECK(scene.HasNone(0) && scene.Has(1, {"DefaultSlot"}));

    AnimationSlotGroupDraft& draft = scene.draft;
    CHECK(!draft.CanRenameSlot(1, 0) && !draft.CanRemoveSlot(1, 0) && !draft.CanRemoveGroup(0));
    CHECK(draft.RenameSlot(1, 0, scene.N("X")).Error() == ErrorCode::PermissionDenied);
    CHECK(draft.RemoveSlot(1, 0).Error() == ErrorCode::PermissionDenied);
    CHECK(draft.RemoveGroup(0).Error() == ErrorCode::PermissionDenied);
    // 기본 슬롯이 든 그룹을 지우면 기본 그룹으로 돌아간다.
    REQUIRE(draft.CanRemoveGroup(1) && draft.RemoveGroup(1));
    REQUIRE(draft.Groups().Size() == 1);
    CHECK(scene.Has(0, {"DefaultSlot"}));
}

TEST(AnimationSlotGroupDraft_ChecksNewNames) {
    SlotScene scene;
    REQUIRE(scene.ready);
    AnimationSlotGroupDraft& draft = scene.draft;
    CHECK(draft.AddSlot(0, Name{}).Error() == ErrorCode::InvalidArgument);
    CHECK(draft.AddSlot(2, scene.N("New")).Error() == ErrorCode::InvalidArgument);
    // 슬롯과 그룹은 서로의 이름도 쓸 수 없고, 대소문자는 가리지 않는다.
    CHECK(draft.AddSlot(0, scene.N("upperbody")).Error() == ErrorCode::AlreadyExists);
    CHECK(draft.AddSlot(0, scene.N("Upper")).Error() == ErrorCode::AlreadyExists);
    CHECK(draft.AddGroup(scene.N("arms")).Error() == ErrorCode::AlreadyExists);
    CHECK(draft.AddGroup(scene.N("UPPER")).Error() == ErrorCode::AlreadyExists);
    CHECK(draft.RenameSlot(1, 0, scene.N("Arms")).Error() == ErrorCode::AlreadyExists);
    CHECK(draft.RenameSlot(1, 0, scene.N("UPPERBODY")).Error() == ErrorCode::AlreadyExists);
    CHECK(draft.RenameSlot(1, 2, scene.N("New")).Error() == ErrorCode::InvalidArgument);
    CHECK(scene.Has(0, {"DefaultSlot", "FullBody"}) && scene.Has(1, {"UpperBody", "Arms"}));
}

TEST(AnimationSlotGroupDraft_EditsInPlace) {
    SlotScene scene;
    REQUIRE(scene.ready);
    AnimationSlotGroupDraft& draft = scene.draft;
    const auto group = draft.AddGroup(scene.N("Face"));
    REQUIRE(group && group.Value() == 2);
    const auto slot = draft.AddSlot(1, scene.N("Hands"));
    REQUIRE(slot && slot.Value() == 2);
    REQUIRE(draft.RenameSlot(1, 0, scene.N("Chest")));
    CHECK(scene.Has(1, {"Chest", "Arms", "Hands"}));

    // 이미 있는 그룹으로 옮기면 자리도 그대로다.
    const auto same = draft.MoveSlot(1, 0, 1);
    REQUIRE(same && same.Value() == 0);
    CHECK(scene.Has(1, {"Chest", "Arms", "Hands"}));
    const auto moved = draft.MoveSlot(1, 1, 0);
    REQUIRE(moved && moved.Value() == 2);
    CHECK(scene.Has(0, {"DefaultSlot", "FullBody", "Arms"}) && scene.Has(1, {"Chest", "Hands"}));
    CHECK(draft.MoveSlot(1, 0, 3).Error() == ErrorCode::InvalidArgument);
    // 기본 슬롯도 옮길 수 있다.
    REQUIRE(draft.MoveSlot(0, 0, 2) && draft.RemoveSlot(1, 0));
    CHECK(scene.Has(0, {"FullBody", "Arms"}) && scene.Has(1, {"Hands"}) &&
          scene.Has(2, {"DefaultSlot"}));

    Array<AnimationSlotGroup> written(scene.allocator);
    REQUIRE(draft.CopyTo(written) && written.Size() == 3);
    CHECK(written[2].slots[0] == scene.N("DefaultSlot"));
}

// 겹친 이름은 지우거나 옮겨서 고칠 수 있다.
TEST(AnimationSlotGroupDraft_RepairsDuplicates) {
    SlotScene scene;
    REQUIRE(scene.ready && scene.AddGroup("Upper", {"UpperBody", "DefaultSlot"}) &&
            scene.AddGroup("DefaultGroup", {"None"}) && scene.Read());
    AnimationSlotGroupDraft& draft = scene.draft;
    REQUIRE(draft.Groups().Size() == 4);
    // 기본 슬롯과 기본 그룹도 하나가 남을 때까지는 지울 수 있다.
    REQUIRE(draft.CanRemoveSlot(2, 1) && draft.RemoveSlot(2, 1));
    CHECK(!draft.CanRemoveSlot(0, 0));
    CHECK(draft.MoveSlot(3, 0, 0).Error() == ErrorCode::InvalidArgument);
    REQUIRE(draft.CanRemoveSlot(3, 0) && draft.CanRemoveGroup(3) && draft.RemoveGroup(3));
    CHECK(!draft.CanRemoveGroup(0));

    const auto moved = draft.MoveSlot(1, 0, 1);
    REQUIRE(moved && moved.Value() == 1);
    CHECK(scene.Has(1, {"Arms", "UpperBody"}) && scene.HasNone(2));
}

TEST(AnimationSlotGroupDraft_Compares) {
    SlotScene scene;
    REQUIRE(scene.ready);
    const AnimationSlotGroupDraft& before = scene.draft;
    AnimationSlotGroupDraft next(scene.allocator);
    Array<AnimationSlotChange> changes(scene.allocator);
    REQUIRE(next.CopyFrom(before) && next.AddGroup(scene.N("Face")) &&
            next.AddSlot(2, scene.N("Jaw")) && before.Compare(next, changes));
    CHECK(changes.IsEmpty());

    REQUIRE(next.RenameSlot(1, 0, scene.N("Chest")) && next.MoveSlot(0, 1, 2) &&
            before.Compare(next, changes));
    REQUIRE(changes.Size() == 2);
    CHECK(changes[0].slot == scene.N("FullBody") && !changes[0].isLost &&
          changes[0].from == scene.N("DefaultGroup") && changes[0].to == scene.N("Face"));
    CHECK(changes[1].slot == scene.N("UpperBody") && changes[1].isLost &&
          changes[1].from == scene.N("Upper") && changes[1].to.IsNone());

    // 기본 슬롯이 든 그룹을 지우면 잃는 것이 아니라 옮기는 것이다.
    REQUIRE(scene.draft.MoveSlot(0, 0, 1) && next.CopyFrom(scene.draft) && next.RemoveGroup(1) &&
            scene.draft.Compare(next, changes));
    REQUIRE(changes.Size() == 3);
    CHECK(changes[0].isLost && changes[1].isLost);
    CHECK(changes[2].slot == scene.N("DefaultSlot") && !changes[2].isLost);

    // 겹친 항목 하나를 지워도 첫 자리가 그대로면 달라지는 것이 없다.
    REQUIRE(scene.AddGroup("Extra", {"Arms"}) && scene.Read() && next.CopyFrom(scene.draft) &&
            next.RemoveSlot(2, 0) && scene.draft.Compare(next, changes));
    CHECK(changes.IsEmpty());
}

// 어디서 할당이 실패해도 초안은 그대로다.
TEST(AnimationSlotGroupDraft_SurvivesAllocationFailure) {
    SlotScene scene;
    REQUIRE(scene.ready);
    bool finished = false;
    for (uint64 attempt = 1; attempt < 64 && !finished; ++attempt) {
        test::NFailAllocator failing(scene.allocator);
        failing.FailOnAttempt(attempt);
        AnimationSlotGroupDraft draft(failing);
        if (!draft.Read(scene.groups.View(), scene.names)) {
            CHECK(draft.Groups().IsEmpty());
            continue;
        }

        const auto moved = draft.MoveSlot(1, 0, 0);
        finished = moved.IsOk();
        CHECK(draft.Groups().Size() == 2 &&
              draft.Groups()[0].slots.Size() == (finished ? 3u : 2u) &&
              draft.Groups()[1].slots.Size() == (finished ? 1u : 2u));
    }

    CHECK(finished);
}

} // namespace animation_slot_group_draft_tests_file
