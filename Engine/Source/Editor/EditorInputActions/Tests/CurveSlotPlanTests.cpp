#include "../Private/CurveSlotPlan.h"
#include "../Private/InputCurveSlots.h"
#include "InputEditTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <CurveAssets/CurveAssetConstants.h>
#include <TestSupport/NFailAllocator.h>

// 커브 에셋 slot 정리 시험이다(Docs/Design/InputActions 9.6절 — IA6c1): 쓰지 않는 원소 빼기와 번호
// 당기기, 되풀이·빈 slot·목록 밖 번호, 데이터 셋(액션 설정, 컨텍스트, 진동)의 모든 slot, 할당 실패.
using namespace rocks;
using namespace rocks::input_edit_test;
using editor::ClearCurveSlots;
using editor::CurveSlotPlan;
using editor::PullCurveSlots;
using editor::TryCollectCurveSlots;
namespace curve_slot_plan_tests_file {

namespace {

constexpr uint32 MaxAttempts = 64;

bool AddModifier(Array<input::InputModifier>& modifiers, uint32 x, uint32 y, uint32 z) noexcept {
    input::InputModifier modifier(modifiers.GetAllocator());
    modifier.kind = input::InputModifierKind::ResponseCurveUser;
    modifier.responseXAsset = x;
    modifier.responseYAsset = y;
    modifier.responseZAsset = z;
    return modifiers.TryPushBack(Move(modifier)).IsOk();
}

bool HasSlots(const input::InputModifier& modifier, uint32 x, uint32 y, uint32 z) noexcept {
    return modifier.responseXAsset == x && modifier.responseYAsset == y &&
           modifier.responseZAsset == z;
}

// 크기가 count인 목록에서 쓰지 않는 원소를 뒤에서부터 빼며 slot을 당긴다. 남은 크기를 돌려준다.
template <class Data>
usize PullUnused(Data& data, const CurveSlotPlan& plan, uint32 count) noexcept {
    usize size = count;
    usize kept = plan.Kept().Size();
    for (uint32 index = count; index > 0; --index) {
        if (kept > 0 && plan.Kept()[kept - 1] == index - 1) {
            --kept;
        } else {
            PullCurveSlots(data, index - 1, size--);
        }
    }

    return size;
}

} // namespace

TEST(CurveSlotPlan_KeepsUsedSlots) {
    SystemAllocator allocator;
    CurveSlotPlan plan(allocator);
    CHECK(!plan.Changes());

    // 되풀이와 빈 slot이 섞여도 한 번씩, 오름차순으로 남는다.
    const uint32 slots[] = {4, NoCurveAssetSlot, 1, 4, 1};
    REQUIRE(plan.TryBuild(slots, 6));
    const uint32 kept[] = {1, 4};
    CHECK(SameNumbers(plan.Kept(), kept) && plan.Changes());

    // 모두 쓰면 그대로다.
    const uint32 all[] = {2, 0, 1};
    REQUIRE(plan.TryBuild(all, 3));
    CHECK(!plan.Changes());

    // 아무도 쓰지 않으면 비운다.
    REQUIRE(plan.TryBuild({}, 2));
    CHECK(plan.Kept().IsEmpty() && plan.Changes());
    REQUIRE(plan.TryBuild({}, 0));
    CHECK(!plan.Changes());
}

// 목록 밖을 가리키는 번호는 남길 원소를 만들지 않고, 정리한 뒤에도 목록 밖이다.
TEST(CurveSlotPlan_LeavesBrokenSlots) {
    SystemAllocator allocator;
    CurveSlotPlan plan(allocator);
    const uint32 slots[] = {3, 2, 8};
    REQUIRE(plan.TryBuild(slots, 3));
    const uint32 kept[] = {2};
    CHECK(SameNumbers(plan.Kept(), kept));

    input::InputActionSettings settings(allocator);
    REQUIRE(AddModifier(settings.modifiers, 3, 2, 8));
    CHECK(PullUnused(settings, plan, 3) == 1);
    CHECK(HasSlots(settings.modifiers[0], 3, 0, 8));
}

// 액션 설정: 모디파이어마다 X·Y·Z다. 종류가 응답 커브가 아니어도 적힌 slot은 쓰는 것이다.
TEST(InputCurveSlots_ActionSettings) {
    SystemAllocator allocator;
    input::InputActionSettings settings(allocator);
    REQUIRE(AddModifier(settings.modifiers, 5, NoCurveAssetSlot, 2));
    REQUIRE(AddModifier(settings.modifiers, NoCurveAssetSlot, 5, NoCurveAssetSlot));
    settings.modifiers[1].kind = input::InputModifierKind::Negate;
    Array<uint32> slots(allocator);
    REQUIRE(TryCollectCurveSlots(settings, slots));
    const uint32 collected[] = {5, 2, 5};
    CHECK(SameNumbers(slots.View(), collected));

    CurveSlotPlan plan(allocator);
    REQUIRE(plan.TryBuild(slots.View(), 6));
    CHECK(PullUnused(settings, plan, 6) == 2);
    CHECK(HasSlots(settings.modifiers[0], 1, NoCurveAssetSlot, 0));
    CHECK(HasSlots(settings.modifiers[1], NoCurveAssetSlot, 1, NoCurveAssetSlot));

    CHECK(ClearCurveSlots(settings, 1) == 2 && ClearCurveSlots(settings, 7) == 0);
    CHECK(HasSlots(settings.modifiers[0], NoCurveAssetSlot, NoCurveAssetSlot, 0));
}

// 컨텍스트: 기본 바인딩과 프로필 바인딩의 모디파이어를 모두 본다.
TEST(InputCurveSlots_ContextData) {
    SystemAllocator allocator;
    input::InputContextData data(allocator);
    const uint32 labels[] = {11, 21};
    data.bindings = Bindings(allocator, labels);
    REQUIRE(AddModifier(data.bindings[1].modifiers, 3, 1, NoCurveAssetSlot));
    input::InputProfileBindings profile(allocator);
    profile.bindings = Bindings(allocator, labels);
    REQUIRE(AddModifier(profile.bindings[0].modifiers, NoCurveAssetSlot, NoCurveAssetSlot, 6));
    REQUIRE(data.profileOverrides.TryPushBack(Move(profile)));
    Array<uint32> slots(allocator);
    REQUIRE(TryCollectCurveSlots(data, slots));
    const uint32 collected[] = {3, 1, 6};
    CHECK(SameNumbers(slots.View(), collected));

    CurveSlotPlan plan(allocator);
    REQUIRE(plan.TryBuild(slots.View(), 7));
    CHECK(PullUnused(data, plan, 7) == 3);
    CHECK(HasSlots(data.bindings[1].modifiers[0], 1, 0, NoCurveAssetSlot));
    CHECK(HasSlots(data.profileOverrides[0].bindings[0].modifiers[0], NoCurveAssetSlot,
                   NoCurveAssetSlot, 2));
    CHECK(ClearCurveSlots(data, 2) == 1 && ClearCurveSlots(data, 0) == 1);
}

TEST(InputCurveSlots_HapticEffect) {
    SystemAllocator allocator;
    input::HapticEffect effect(allocator);
    for (const uint32 slot : {NoCurveAssetSlot, uint32{2}, uint32{0}}) {
        input::HapticChannel channel(allocator);
        channel.curveAsset = slot;
        REQUIRE(effect.channels.TryPushBack(Move(channel)));
    }

    Array<uint32> slots(allocator);
    REQUIRE(TryCollectCurveSlots(effect, slots));
    const uint32 collected[] = {2, 0};
    CHECK(SameNumbers(slots.View(), collected));

    CurveSlotPlan plan(allocator);
    REQUIRE(plan.TryBuild(slots.View(), 3));
    CHECK(PullUnused(effect, plan, 3) == 2);
    CHECK(effect.channels[0].curveAsset == NoCurveAssetSlot);
    CHECK(effect.channels[1].curveAsset == 1 && effect.channels[2].curveAsset == 0);
    CHECK(ClearCurveSlots(effect, 0) == 1);
    CHECK(effect.channels[2].curveAsset == NoCurveAssetSlot);
}

TEST(CurveSlotPlan_AllocationFailuresKeepPlan) {
    SystemAllocator allocator;
    const uint32 slots[] = {1, 3};
    const uint32 beforeSlots[] = {0};
    bool done = false;
    uint32 failures = 0;
    for (uint32 attempt = 1; attempt <= MaxAttempts && !done; ++attempt) {
        test::NFailAllocator failing(allocator);
        CurveSlotPlan plan(failing);
        REQUIRE(plan.TryBuild(beforeSlots, 1));
        failing.FailOnAttempt(attempt);
        auto built = plan.TryBuild(slots, 4);
        done = built.IsOk();
        failures += done ? 0 : 1;
        CHECK(done || built.Error() == ErrorCode::OutOfMemory);
        CHECK(SameNumbers(plan.Kept(),
                          done ? Span<const uint32>(slots) : Span<const uint32>(beforeSlots)));
        CHECK(plan.Changes() == done);
    }

    CHECK(done && failures > 0);

    // 모으기: 실패하면 OutOfMemory다.
    input::InputActionSettings settings(allocator);
    REQUIRE(AddModifier(settings.modifiers, 0, 1, 2));
    test::NFailAllocator failing(allocator);
    Array<uint32> collected(failing);
    failing.FailOnAttempt(1);
    CHECK(TryCollectCurveSlots(settings, collected).Error() == ErrorCode::OutOfMemory);
}

} // namespace curve_slot_plan_tests_file
