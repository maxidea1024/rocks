#include <Core/Memory/SystemAllocator.h>
#include <Localization/Loc.h>
#include <TestSupport/Test.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Menus/MakeCommandAction.h>

#include "BasicsBench.h"

// 툴바 공용 기반 시험이다(Docs/Design/UiToolkit 32.3절 — 체크 상태 묶음, 명령 → 동작 변환, 명령
// 목록 접근자, 첫 유효 chord).

namespace rocks::ui {

namespace {

// 체크 상자 가운데를 눌렀다 뗀다(Button 클릭 — 누름 → 뗌).
bool Click(BasicsBench& bench, const CheckBox& check) noexcept {
    const Vec2 at = BasicsBench::Center(check);
    return bench.Pointer(PointerEventType::Move, at) && bench.Pointer(PointerEventType::Down, at) &&
           bench.Pointer(PointerEventType::Up, at);
}

} // namespace

TEST(UiFramework_CheckBoxBoundStateFollowsModelAndReportsToggle) {
    BasicsBench bench;
    auto check = SharedPtr<CheckBox>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(check);
    bool model = false;
    check.Value()->BindState(Delegate<CheckState()>::CreateLambda(
        [&model]() noexcept { return model ? CheckState::Checked : CheckState::Unchecked; }));
    int reports = 0;
    CheckState reported = CheckState::Count;
    check.Value()->SetOnChanged(
        Delegate<void(CheckState)>::CreateLambda([&reports, &reported](CheckState state) noexcept {
            ++reports;
            reported = state;
        }));
    REQUIRE(bench.Make(check.Value()));
    CHECK(check.Value()->GetState() == CheckState::Unchecked);
    model = true;
    REQUIRE(bench.Frame());
    CHECK(check.Value()->GetState() == CheckState::Checked);

    // 묶인 동안 누름은 상태를 바꾸지 않고 바뀔 값만 알린다 — 모델이 정한다.
    REQUIRE(Click(bench, *check.Value()));
    CHECK(reports == 1);
    CHECK(reported == CheckState::Unchecked);
    CHECK(check.Value()->GetState() == CheckState::Checked);
    model = false;
    REQUIRE(bench.Frame());
    CHECK(check.Value()->GetState() == CheckState::Unchecked);

    // 잘못된 getter 값은 Indeterminate로 그린다.
    check.Value()->BindState(
        Delegate<CheckState()>::CreateLambda([]() noexcept { return CheckState::Count; }));
    REQUIRE(bench.Frame());
    CHECK(check.Value()->GetState() == CheckState::Indeterminate);

    // 값으로 주면 묶음이 풀리고, 누름이 다시 상태를 바꾼다.
    REQUIRE(check.Value()->SetState(CheckState::Unchecked));
    REQUIRE(bench.Frame());
    CHECK(check.Value()->GetState() == CheckState::Unchecked);
    REQUIRE(Click(bench, *check.Value()));
    CHECK(check.Value()->GetState() == CheckState::Checked);
    CHECK(reported == CheckState::Checked);
    CHECK(!check.Value()->SetState(CheckState::Count));
}

TEST(UiFramework_MakeCommandActionQueriesCommandListLive) {
    SystemAllocator allocator;
    CommandSet set(allocator);
    BindingManager bindings(allocator);
    constexpr Guid toggleId{1, 1};
    constexpr Guid plainId{1, 2};
    constexpr Guid unmappedId{1, 3};
    REQUIRE(set.Add(toggleId, Invariant("Toggle"), {}));
    REQUIRE(set.Add(plainId, Invariant("Plain"), {}));
    REQUIRE(set.Add(unmappedId, Invariant("Unmapped"), {}));
    CommandList commands(allocator, set, bindings);
    bool checked = false;
    bool enabled = true;
    bool visible = true;
    int calls = 0;
    REQUIRE(commands.Map(
        toggleId,
        {.execute = Delegate<void()>::CreateLambda([&calls]() noexcept { ++calls; }),
         .canExecute = Delegate<bool()>::CreateLambda([&enabled]() noexcept { return enabled; }),
         .isChecked = Delegate<bool()>::CreateLambda([&checked]() noexcept { return checked; }),
         .isVisible = Delegate<bool()>::CreateLambda([&visible]() noexcept { return visible; })}));
    REQUIRE(commands.Map(plainId, {.execute = Delegate<void()>::CreateLambda([]() noexcept {})}));
    CHECK(&commands.Definitions() == &set);
    CHECK(&commands.Bindings() == &bindings);
    CHECK(commands.IsCheckable(toggleId));
    CHECK(!commands.IsCheckable(plainId));
    CHECK(!commands.IsCheckable(unmappedId));

    CommandDelegates delegates = MakeCommandAction(commands, toggleId);
    delegates.execute.Execute();
    CHECK(calls == 1);
    CHECK(delegates.canExecute.Execute());
    CHECK(!delegates.isChecked.Execute());
    CHECK(delegates.isVisible.Execute());
    enabled = false;
    checked = true;
    visible = false;
    CHECK(!delegates.canExecute.Execute());
    CHECK(delegates.isChecked.Execute());
    CHECK(!delegates.isVisible.Execute());

    // 매핑되지 않은 명령도 실패하지 않고 실행 불가·체크 해제·숨김이다.
    CommandDelegates missing = MakeCommandAction(commands, unmappedId);
    missing.execute.Execute();
    CHECK(!missing.canExecute.Execute());
    CHECK(!missing.isChecked.Execute());
    CHECK(!missing.isVisible.Execute());
}

TEST(UiFramework_FirstValidChordFallsBackToSecondary) {
    const KeyChord f5{.key = input::Key::F5};
    const KeyChord ctrlR{.key = input::Key::R, .control = true};
    CHECK(FirstValidChord({f5, ctrlR}) == f5);
    CHECK(FirstValidChord({{}, ctrlR}) == ctrlR);
    CHECK(FirstValidChord({}) == KeyChord{});
}

} // namespace rocks::ui
