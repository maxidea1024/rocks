#include "TextInputTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <TestSupport/Test.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/Overlay.h>

// 한 사용자가 화면을 덮고 입력을 독점할 때의 Application 기능이다(Docs/Design/UiToolkit 19.2절):
// 텍스트 입력의 주인과 그 알림 순서, 다른 사용자의 누름과 수정키 잊기.

namespace rocks::ui::text_input_owner_tests_file {
namespace {

constexpr uint32 FirstUser = 0;
constexpr uint32 SecondUser = 1;
constexpr uint32 OwnerUser = 7;
constexpr Vec2 RootSize{100, 40};

// 알림이 온 순서를 여러 요소가 함께 적는다.
struct OwnerNotice {
    uint32 user = 0;
    bool allowed = false;
};

struct OwnerNotices {
    void Add(uint32 user, bool allowed) noexcept {
        if (count < MaxNotices) {
            items[count] = {user, allowed};
        }

        ++count;
    }

    static constexpr usize MaxNotices = 8;
    OwnerNotice items[MaxNotices]{};
    usize count = 0;
};

// 텍스트 입력 주인의 알림을 적는 초점 요소다.
class OwnerWatcher final : public Frame {
    ROCKS_UI_ELEMENT(OwnerWatcher, Frame)

public:
    OwnerWatcher(Allocator& allocator, OwnerNotices& notices) noexcept
        : Frame(allocator), notices_(notices) {
        SetDesiredSize({20, 10});
    }

    bool SupportsKeyboardFocus() const noexcept override {
        return true;
    }

    void OnTextInputOwnerChanged(uint32 user, bool allowed) noexcept override {
        notices_.Add(user, allowed);
        serviceSeen = static_cast<bool>(FindTextInputService(user));
        if (app != nullptr) {
            focusInside = app->SetFocus(user, SharedPtr<Element>{}).Error();
            ownerInside = app->SetTextInputOwner({}).Error();
        }
    }

    bool serviceSeen = false;
    // 두면 알림 안에서 초점과 주인을 바꿔 본다.
    Application* app = nullptr;
    ErrorCode focusInside = ErrorCode::None;
    ErrorCode ownerInside = ErrorCode::None;

private:
    OwnerNotices& notices_;
};

struct OwnerBench {
    ~OwnerBench() noexcept {
        app.Shutdown();
    }

    bool Build() noexcept {
        auto made = SharedPtr<Overlay>::TryMake(allocator, allocator);
        auto input = SharedPtr<CompletingTextInput>::TryMake(allocator);
        if (!made || !input || !app.SetTextInputService(input.Value())) {
            return false;
        }

        root = Move(made.Value());
        service = Move(input.Value());
        app.SetRoot(root);
        first = AddWatcher();
        second = AddWatcher();
        owner = AddWatcher();
        return first && second && owner && Layout() && app.SetFocus(FirstUser, first) &&
               app.SetFocus(SecondUser, second) && app.SetFocus(OwnerUser, owner);
    }

    SharedPtr<OwnerWatcher> AddWatcher() noexcept {
        auto made = SharedPtr<OwnerWatcher>::TryMake(allocator, allocator, notices);
        return made && root->TryAddChild(made.Value()) ? made.Value() : SharedPtr<OwnerWatcher>{};
    }

    bool Layout() noexcept {
        return app.UpdatePaintCache(Geometry::Root(RootSize, {}), 1).IsOk();
    }

    SystemAllocator allocator;
    OwnerNotices notices;
    Application app{allocator};
    SharedPtr<CompletingTextInput> service;
    SharedPtr<Overlay> root;
    SharedPtr<OwnerWatcher> first;
    SharedPtr<OwnerWatcher> second;
    SharedPtr<OwnerWatcher> owner;
};

} // namespace

// 주인이 없으면 누구나 켠다. 주인이 생기면 다른 사용자만 잃고, 주인은 이미 켤 수 있었으므로 알림이
// 없다. 주인이 옮겨 가면 잃는 쪽이 먼저다.
TEST(UiFramework_TextInputOwnerNotifiesLosersFirst) {
    OwnerBench bench;
    REQUIRE(bench.Build());
    CHECK(bench.first->FindTextInputService(FirstUser) == bench.service);
    REQUIRE(bench.app.SetTextInputOwner(OwnerUser));
    REQUIRE(bench.notices.count == 2);
    CHECK(bench.notices.items[0].user == FirstUser && !bench.notices.items[0].allowed);
    CHECK(bench.notices.items[1].user == SecondUser && !bench.notices.items[1].allowed);
    CHECK(!bench.first->serviceSeen && !bench.first->FindTextInputService(FirstUser));
    CHECK(bench.owner->FindTextInputService(OwnerUser) == bench.service);
    // 사용자를 가리지 않는 조회는 주인과 상관없다.
    CHECK(bench.first->FindTextInputService() == bench.service);

    // 같은 주인은 알리지 않는다.
    REQUIRE(bench.app.SetTextInputOwner(OwnerUser));
    CHECK(bench.notices.count == 2);

    REQUIRE(bench.app.SetTextInputOwner(FirstUser));
    REQUIRE(bench.notices.count == 4);
    CHECK(bench.notices.items[2].user == OwnerUser && !bench.notices.items[2].allowed);
    CHECK(bench.notices.items[3].user == FirstUser && bench.notices.items[3].allowed);
    CHECK(bench.first->serviceSeen);

    REQUIRE(bench.app.SetTextInputOwner({}));
    REQUIRE(bench.notices.count == 6);
    CHECK(bench.notices.items[4].allowed && bench.notices.items[5].allowed);
    // 초점은 내내 그대로다.
    CHECK(bench.app.GetFocus(FirstUser) == bench.first);
    CHECK(bench.app.GetFocus(OwnerUser) == bench.owner);
}

// 비활성이라 멈춘 요소에는 알리지 않는다. 알림 안에서는 초점도 주인도 바꾸지 못한다.
TEST(UiFramework_TextInputOwnerSkipsDisabledAndRejectsReentry) {
    OwnerBench bench;
    REQUIRE(bench.Build());
    bench.second->SetEnabled(false);
    REQUIRE(bench.Layout());
    bench.first->app = &bench.app;
    REQUIRE(bench.app.SetTextInputOwner(OwnerUser));
    CHECK(bench.notices.count == 1);
    CHECK(bench.first->focusInside == ErrorCode::Busy);
    CHECK(bench.first->ownerInside == ErrorCode::Busy);
    CHECK(bench.app.GetFocus(FirstUser) == bench.first);
    bench.first->app = nullptr;
    REQUIRE(bench.app.SetTextInputOwner({}));
    CHECK(bench.notices.count == 2);
}

// 다른 사용자가 입력을 가져가면 누르던 단추는 눌리지 않은 채 끝나고, 수정키를 잊고, 초점은 남는다.
// 그 뒤의 진짜 뗌은 아무 일도 하지 않는다.
TEST(UiFramework_SuspendUserInputCancelsHeldKeys) {
    OwnerBench bench;
    REQUIRE(bench.Build());
    auto made = SharedPtr<Button>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(made);
    const SharedPtr<Button> button = made.Value();
    REQUIRE(bench.root->TryAddChild(button));
    REQUIRE(bench.Layout());
    uint32 clicks = 0;
    button->SetOnClicked(Delegate<void()>::CreateLambda([&clicks]() noexcept { ++clicks; }));
    for (const input::Key key : {input::Key::Enter, input::Key::Space}) {
        REQUIRE(bench.app.SetFocus(FirstUser, button));
        REQUIRE(bench.app.RouteKey(FirstUser, input::InputEvent::KeyDown(key)));
        REQUIRE(bench.app.RouteKey(FirstUser, input::InputEvent::KeyDown(input::Key::LeftShift)));
        CHECK(button->IsPressed() && bench.app.IsShiftDown(FirstUser));
        bench.app.SuspendUserInput(SecondUser);
        CHECK(button->IsPressed() && bench.app.IsShiftDown(FirstUser));
        bench.app.SuspendUserInput(FirstUser);
        CHECK(!button->IsPressed() && !bench.app.IsShiftDown(FirstUser));
        CHECK(clicks == 0 && bench.app.GetFocus(FirstUser) == button);
    }
}

} // namespace rocks::ui::text_input_owner_tests_file
