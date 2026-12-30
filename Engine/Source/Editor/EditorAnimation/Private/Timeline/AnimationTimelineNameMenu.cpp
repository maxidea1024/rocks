#include "AnimationTimelineNameMenu.h"

#include "../Details/AnimationNamePicker.h"
#include "AnimationTimelineView.h"

#include <Core/Move.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Menus/MenuBuilder.h>

namespace rocks::editor {

namespace animation_timeline_name_menu {

// 하위 메뉴를 펼칠 때마다 다시 쓰는 것이다.
struct State {
    Delegate<Result<void>(Array<String>&)> collect{};
    Delegate<Text(StringView)> verify{};
    Delegate<void(StringView)> picked{};
    WeakPtr<AnimationTimelineView> timeline;
    SharedPtr<ui::TextShaper> shaper;
    ui::Platform platform{};
};

void Pick(const SharedPtr<State>& state, StringView name) noexcept {
    // 줄의 단추로 연 메뉴는 타임라인의 것이 아니므로 열린 것을 모두 닫는다.
    const SharedPtr<AnimationTimelineView> timeline = state->timeline.Lock();
    if (!timeline) {
        return;
    }

    if (ui::Application* const app = ui::Application::Find(*timeline)) {
        app->DismissPopups();
    }

    state->picked.ExecuteIfBound(name);
}

Result<void> Fill(ui::MenuBuilder& menu, const SharedPtr<State>& state,
                  Allocator& allocator) noexcept {
    Array<String> names(allocator);
    auto done = state->collect.Execute(names);
    auto picker = SharedPtr<AnimationNamePicker>::TryMake(allocator, allocator, state->shaper,
                                                          state->platform);
    if (!done || !picker) {
        return Result<void>::Failure(!done ? done.Error() : picker.Error());
    }

    done = picker.Value()->Initialize(
        Move(names),
        {.verify = Delegate<Text(StringView)>::CreateLambda(
             [state](StringView name) noexcept { return state->verify.Execute(name); }),
         .picked = Delegate<void(StringView)>::CreateLambda([state](StringView name) noexcept {
             // 닫으면 이 함수를 가진 목록을 메뉴가 놓는다. 목록은 부르는 동안 스스로 산다.
             const SharedPtr<State> kept = state;
             Pick(kept, name);
         })});
    if (done) {
        menu.AddWidget(Text(), SharedPtr<ui::Element>(picker.Value()));
    }

    return done;
}

} // namespace animation_timeline_name_menu

Result<void> AddAnimationTimelineNameMenu(ui::MenuBuilder& menu,
                                          const SharedPtr<AnimationTimelineView>& timeline,
                                          const SharedPtr<ui::TextShaper>& shaper,
                                          const ui::Platform& platform, Allocator& allocator,
                                          AnimationTimelineNameMenu&& names) noexcept {
    using namespace animation_timeline_name_menu;
    if (!names.collect.IsBound() || !names.verify.IsBound() || !names.picked.IsBound()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto made = SharedPtr<State>::TryMake(allocator);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    State& state = *made.Value();
    state.collect = Move(names.collect);
    state.verify = Move(names.verify);
    state.picked = Move(names.picked);
    state.timeline = WeakPtr<AnimationTimelineView>(timeline);
    state.shaper = shaper;
    state.platform = platform;
    menu.AddSubMenu(names.label,
                    ui::MenuFill::CreateLambda(
                        [state = made.Value(), &allocator](ui::MenuBuilder& list) noexcept {
                            return Fill(list, state, allocator);
                        }),
                    {.canExecute = Delegate<bool()>::CreateLambda(
                         [isEnabled = names.isEnabled]() noexcept { return isEnabled; }),
                     .toolTip = Move(names.toolTip)});
    return Result<void>::Success();
}

} // namespace rocks::editor
