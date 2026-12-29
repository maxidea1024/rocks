#include "../Private/InputBindingGroups.h"
#include "../Private/InputBindingOrder.h"
#include "InputEditTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/NFailAllocator.h>

// 매핑 묶기와 순서 바꾸기 시험이다(Docs/Design/InputActions 9.4절 1·8 — IA6c1): 묶음 순서와 빈
// 액션, 행·묶음 옮기기의 모든 자리(두 칸 넘게 옮겨도 나머지의 순서가 그대로), 바뀌지 않는 옮기기,
// 거부, 할당 실패.
using namespace rocks;
using namespace rocks::input_edit_test;
using editor::InputBindingGroups;
using editor::InputDropSide;
using editor::TryMoveInputBinding;
using editor::TryMoveInputBindingGroup;
namespace input_binding_order_tests_file {

namespace {

constexpr uint32 MaxAttempts = 64;

// 배열에서 from을 뽑아 target의 위나 아래에 넣은 결과를 곧이곧대로 만든다(시험의 기준).
template <usize Count>
void ExpectedMove(const uint32 (&labels)[Count], usize from, usize target, InputDropSide side,
                  uint32 (&out)[Count]) noexcept {
    usize next = 0;
    for (usize index = 0; index < Count; ++index) {
        if (index == target && from != target && side == InputDropSide::Above) {
            out[next++] = labels[from];
        }

        if (index != from || from == target) {
            out[next++] = labels[index];
        }

        if (index == target && from != target && side == InputDropSide::Below) {
            out[next++] = labels[from];
        }
    }
}

} // namespace

// 묶음은 액션이 처음 나온 차례이고 안은 배열 순서다. 빈 액션도 묶음 하나다.
TEST(InputBindingGroups_FollowFirstAppearance) {
    SystemAllocator allocator;
    InputBindingGroups groups(allocator);
    REQUIRE(groups.TryBuild({}));
    CHECK(groups.Count() == 0 && groups.Find(Guid{}) == 0);

    const uint32 labels[] = {21, 11, 1, 22, 31, 2, 12, 23};
    const Array<input::InputBinding> bindings = Bindings(allocator, labels);
    REQUIRE(groups.TryBuild(bindings.View()));
    REQUIRE(groups.Count() == 4);
    CHECK(groups.Action(0) == ActionId(2) && groups.Action(1) == ActionId(1) &&
          groups.Action(2) == Guid{} && groups.Action(3) == ActionId(3));
    const uint32 second[] = {0, 3, 7};
    const uint32 first[] = {1, 6};
    const uint32 none[] = {2, 5};
    const uint32 third[] = {4};
    CHECK(SameNumbers(groups.Bindings(0), second));
    CHECK(SameNumbers(groups.Bindings(1), first));
    CHECK(SameNumbers(groups.Bindings(2), none));
    CHECK(SameNumbers(groups.Bindings(3), third));
    CHECK(groups.Find(ActionId(3)) == 3 && groups.Find(Guid{}) == 2);
    CHECK(groups.Find(ActionId(9)) == groups.Count());

    // 다시 지으면 전의 묶음은 남지 않는다.
    REQUIRE(groups.TryBuild({}));
    CHECK(groups.Count() == 0);
}

// 행 옮기기: 모든 from·target·위아래에서 뽑아서 넣은 결과이고 나머지의 순서가 그대로다. 바뀌었는지
// 돌려주는 값도 맞다.
TEST(InputBindingOrder_MovesRowToEveryPlace) {
    SystemAllocator allocator;
    constexpr usize Count = 5;
    const uint32 labels[Count] = {11, 12, 13, 14, 15};
    for (usize from = 0; from < Count; ++from) {
        for (usize target = 0; target < Count; ++target) {
            for (const InputDropSide side : {InputDropSide::Above, InputDropSide::Below}) {
                Array<input::InputBinding> bindings = Bindings(allocator, labels);
                uint32 expected[Count] = {};
                ExpectedMove(labels, from, target, side, expected);
                auto moved = TryMoveInputBinding(bindings, from, target, side);
                REQUIRE(moved);
                CHECK(HasLabels(bindings.View(), expected));
                CHECK(moved.Value() == !SameNumbers(labels, expected));
            }
        }
    }
}

// 흩어진 배열: 모든 from·target·위아래에서 묶음 안의 순서만 뽑아서 넣은 결과가 된다. 다른 액션의
// 바인딩은 제자리이고 묶음 순서도 그대로다. 묶음 안의 순서가 같으면 바뀌지 않은 것이다.
TEST(InputBindingOrder_ScatteredRowsKeepOtherActions) {
    SystemAllocator allocator;
    constexpr usize Members = 3;
    const uint32 labels[] = {11, 21, 12, 31, 22, 13, 23};
    // 액션마다 배열 자리와 그 자리의 바인딩이다.
    const usize places[][Members] = {{0, 2, 5}, {1, 4, 6}};
    const uint32 members[][Members] = {{11, 12, 13}, {21, 22, 23}};
    for (usize action = 0; action < 2; ++action) {
        for (usize from = 0; from < Members; ++from) {
            for (usize target = 0; target < Members; ++target) {
                for (const InputDropSide side : {InputDropSide::Above, InputDropSide::Below}) {
                    Array<input::InputBinding> bindings = Bindings(allocator, labels);
                    uint32 order[Members] = {};
                    ExpectedMove(members[action], from, target, side, order);
                    Array<uint32> expected(allocator);
                    REQUIRE(expected.TryAppend(Span<const uint32>(labels)));
                    for (usize index = 0; index < Members; ++index) {
                        expected[places[action][index]] = order[index];
                    }

                    auto moved = TryMoveInputBinding(bindings, places[action][from],
                                                     places[action][target], side);
                    REQUIRE(moved);
                    CHECK(HasLabels(bindings.View(), expected.View()));
                    CHECK(moved.Value() == !SameNumbers(members[action], order));
                    InputBindingGroups groups(allocator);
                    REQUIRE(groups.TryBuild(bindings.View()));
                    REQUIRE(groups.Count() == 3);
                    CHECK(groups.Action(0) == ActionId(1) && groups.Action(1) == ActionId(2) &&
                          groups.Action(2) == ActionId(3));
                }
            }
        }
    }
}

// 다른 액션이 사이에 있어도 같은 액션 안에서 옮긴다. 다른 액션·범위 밖 번호는 거부하고 그대로다.
TEST(InputBindingOrder_RowStaysInItsGroup) {
    SystemAllocator allocator;
    const uint32 labels[] = {11, 21, 12, 22, 13};
    Array<input::InputBinding> bindings = Bindings(allocator, labels);
    auto moved = TryMoveInputBinding(bindings, 4, 0, InputDropSide::Above);
    REQUIRE(moved);
    CHECK(moved.Value());
    const uint32 front[] = {13, 21, 11, 22, 12};
    CHECK(HasLabels(bindings.View(), front));

    CHECK(TryMoveInputBinding(bindings, 0, 1, InputDropSide::Above).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(TryMoveInputBinding(bindings, 5, 0, InputDropSide::Above).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(TryMoveInputBinding(bindings, 0, 5, InputDropSide::Below).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(HasLabels(bindings.View(), front));
}

// 묶음 옮기기: 모든 자리에서 묶음 순서가 뽑아서 넣은 결과이고, 묶음 안의 순서는 그대로다. 흩어진
// 묶음은 모인다. 순서가 바뀌지 않으면 배열도 그대로다.
TEST(InputBindingOrder_MovesGroupToEveryPlace) {
    SystemAllocator allocator;
    constexpr usize Groups = 4;
    // 액션 1·2·0(빈 액션)·3의 묶음이 흩어져 있다.
    const uint32 labels[] = {11, 21, 12, 1, 31, 22, 2, 13};
    const uint32 actions[Groups] = {1, 2, 0, 3};
    const uint32 members[Groups][3] = {{11, 12, 13}, {21, 22, 0}, {1, 2, 0}, {31, 0, 0}};
    const usize counts[Groups] = {3, 2, 2, 1};
    for (usize from = 0; from < Groups; ++from) {
        for (usize target = 0; target < Groups; ++target) {
            for (const InputDropSide side : {InputDropSide::Above, InputDropSide::Below}) {
                Array<input::InputBinding> bindings = Bindings(allocator, labels);
                const uint32 places[Groups] = {0, 1, 2, 3};
                uint32 order[Groups] = {};
                ExpectedMove(places, from, target, side, order);
                const bool changes = !SameNumbers(places, order);
                Array<uint32> expected(allocator);
                for (const uint32 group : order) {
                    REQUIRE(expected.TryAppend(Span<const uint32>(members[group], counts[group])));
                }

                auto moved = TryMoveInputBindingGroup(bindings, ActionId(actions[from]),
                                                      ActionId(actions[target]), side);
                REQUIRE(moved);
                CHECK(moved.Value() == changes);
                CHECK(HasLabels(bindings.View(), changes ? Span<const uint32>(expected.View())
                                                         : Span<const uint32>(labels)));
            }
        }
    }
}

TEST(InputBindingOrder_RejectsUnknownGroup) {
    SystemAllocator allocator;
    const uint32 labels[] = {11, 21};
    Array<input::InputBinding> bindings = Bindings(allocator, labels);
    CHECK(TryMoveInputBindingGroup(bindings, ActionId(3), ActionId(1), InputDropSide::Above)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(TryMoveInputBindingGroup(bindings, ActionId(1), Guid{}, InputDropSide::Above).Error() ==
          ErrorCode::InvalidArgument);
    Array<input::InputBinding> empty(allocator);
    CHECK(TryMoveInputBindingGroup(empty, Guid{}, Guid{}, InputDropSide::Above).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(HasLabels(bindings.View(), labels) && empty.IsEmpty());
}

// N번째 할당 실패: 묶기와 묶음 옮기기는 OutOfMemory이고 전의 상태가 그대로다. 행 옮기기는 할당하지
// 않는다.
TEST(InputBindingOrder_AllocationFailuresKeepState) {
    SystemAllocator allocator;
    const uint32 labels[] = {11, 21, 12, 31};
    const uint32 arranged[] = {31, 11, 12, 21};
    bool done = false;
    uint32 failures = 0;
    for (uint32 attempt = 1; attempt <= MaxAttempts && !done; ++attempt) {
        test::NFailAllocator failing(allocator);
        Array<input::InputBinding> bindings = Bindings(failing, labels);
        failing.FailOnAttempt(attempt);
        auto moved =
            TryMoveInputBindingGroup(bindings, ActionId(3), ActionId(1), InputDropSide::Above);
        done = moved.IsOk();
        failures += done ? 0 : 1;
        CHECK(done || moved.Error() == ErrorCode::OutOfMemory);
        CHECK(HasLabels(bindings.View(),
                        done ? Span<const uint32>(arranged) : Span<const uint32>(labels)));
    }

    CHECK(done && failures > 0);

    const Array<input::InputBinding> bindings = Bindings(allocator, labels);
    const uint32 beforeLabels[] = {51};
    const Array<input::InputBinding> before = Bindings(allocator, beforeLabels);
    done = false;
    failures = 0;
    for (uint32 attempt = 1; attempt <= MaxAttempts && !done; ++attempt) {
        test::NFailAllocator failing(allocator);
        InputBindingGroups groups(failing);
        REQUIRE(groups.TryBuild(before.View()));
        failing.FailOnAttempt(attempt);
        auto built = groups.TryBuild(bindings.View());
        done = built.IsOk();
        failures += done ? 0 : 1;
        CHECK(done || built.Error() == ErrorCode::OutOfMemory);
        CHECK(groups.Count() == (done ? 3 : 1));
        CHECK(groups.Action(0) == ActionId(done ? 1 : 5));
    }

    CHECK(done && failures > 0);

    test::NFailAllocator failing(allocator);
    Array<input::InputBinding> rows = Bindings(failing, labels);
    failing.FailOnAttempt(1);
    auto moved = TryMoveInputBinding(rows, 2, 0, InputDropSide::Above);
    CHECK(moved && moved.Value());
    const uint32 swapped[] = {12, 21, 11, 31};
    CHECK(HasLabels(rows.View(), swapped));
}

} // namespace input_binding_order_tests_file
