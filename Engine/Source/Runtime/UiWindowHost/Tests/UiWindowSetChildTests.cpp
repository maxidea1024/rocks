#include "UiWindowSetTestBench.h"

#include <Localization/Loc.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Window/ChildWindow.h>

// 모달이 아닌 자식 창 시험이다(Docs/Design/UiToolkit 33.27절): 창 설정과 자리, 닫기와 알림, 연 창이
// 먼저 빠질 때, 모달이 막을 때, 숨긴 실행, 거절, 연 창의 명령 잇기.
namespace rocks::ui::child_window_tests {

using namespace window_set_test;

namespace {

constexpr Vec2 ChildSize{200, 120};
constexpr Guid UndoId{0x4348494C44544553ull, 1};
constexpr Guid DeleteId{0x4348494C44544553ull, 2};

ChildWindowRequest MakeRequest(int* closed = nullptr) noexcept {
    ChildWindowRequest request{.title = Invariant("Child"), .size = ChildSize};
    if (closed != nullptr) {
        request.onClosed = Delegate<void()>::CreateLambda([closed]() noexcept { ++*closed; });
    }

    return request;
}

// 주 창 하나와 그 위의 자식 창 하나를 준비한다.
struct ChildBench : ModalBench {
    bool Prepare() noexcept {
        if (!Build() || !content.Build(allocator)) {
            return false;
        }

        // 바탕화면 (100, 50)에 놓인 창이고 작업 영역은 client 좌표로 (-100, -50)–(900, 550)이다.
        primaryFake->desktopKnown = true;
        primaryFake->origin = {100, 50};
        primaryFake->workArea = IntRect({-100, -50}, {900, 550});
        return true;
    }

    bool Open(ChildWindowRequest&& request) noexcept {
        auto opened = windows.AddChildWindow(Move(request), content.root, *primary);
        id = opened ? opened.Value() : 0;
        return static_cast<bool>(opened);
    }

    // 집합에 남은 창의 수다.
    usize Count() noexcept {
        Array<UiWindow*> all(allocator);
        return windows.CollectWindows(all) ? all.Size() : 0;
    }

    // 마지막에 만든 창이다.
    FakeModalWindow& Fake() noexcept {
        return *made.Last();
    }

    ModalContent content;
    ChildWindowId id = 0;
};

// 두 명령을 센다. Ctrl+Z와 Delete다.
struct CommandProbe {
    explicit CommandProbe(Allocator& allocator) noexcept : set(allocator), bindings(allocator) {
        auto made = SharedPtr<CommandList>::TryMake(allocator, allocator, set, bindings);
        ready = set.Add(UndoId, Invariant("Undo"), Invariant("Undo"),
                        {.primary = {.key = input::Key::Z, .control = true}, .secondary = {}}) &&
                set.Add(DeleteId, Invariant("Delete"), Invariant("Delete"),
                        {.primary = {.key = input::Key::Delete}, .secondary = {}}) &&
                made;
        if (ready) {
            list = made.Value();
            ready = list->Map(UndoId, {.execute = Delegate<void()>::CreateLambda(
                                           [this]() noexcept { ++undos; })}) &&
                    list->Map(DeleteId, {.execute = Delegate<void()>::CreateLambda(
                                             [this]() noexcept { ++deletes; })});
        }
    }

    CommandSet set;
    BindingManager bindings;
    SharedPtr<CommandList> list;
    int undos = 0;
    int deletes = 0;
    bool ready = false;
};

// 확정할 편집이 있는 창 내용이다. 팝업 닫기와 초점 잃음이 온 차례와 그때 창이 살아 있었는지를
// 남긴다.
class EditProbe final : public Element {
    ROCKS_UI_ELEMENT(EditProbe, Element)

public:
    using Element::Element;

    bool SupportsKeyboardFocus() const noexcept override {
        return true;
    }

    void DismissHostedPopups() noexcept override {
        dismissedFirst = dismissedFirst || losses == 0;
    }

    void OnFocusLost(uint32) noexcept override {
        if (++losses == 1) {
            wasOpen = windows != nullptr && windows->FindChildWindow(id) != nullptr;
            lost.ExecuteIfBound();
        }
    }

    Vec2 ComputeDesiredSize(float) const noexcept override {
        return ModalContentSize;
    }

    UiWindowSet* windows = nullptr;
    ChildWindowId id = 0;
    Delegate<void()> lost;
    int losses = 0;
    bool dismissedFirst = false;
    bool wasOpen = false;
};

// 창을 쥔 객체를 내용이 갖는다. 창을 부수면 그 객체도 사라진다.
class HandleOwner final : public Element {
    ROCKS_UI_ELEMENT(HandleOwner, Element)

public:
    explicit HandleOwner(Allocator& allocator) noexcept : Element(allocator), window(allocator) {
    }

    Vec2 ComputeDesiredSize(float) const noexcept override {
        return ModalContentSize;
    }

    ChildWindow window;
};

// 초점을 둔 EditProbe를 내용으로 owner 위에 연다.
bool OpenProbe(ChildBench& bench, UiWindow& owner, SharedPtr<EditProbe>& probe,
               int* closed = nullptr) noexcept {
    auto made = SharedPtr<EditProbe>::TryMake(bench.allocator, bench.allocator);
    if (!made) {
        return false;
    }

    probe = made.Value();
    auto added = bench.windows.AddChildWindow(MakeRequest(closed), probe, owner);
    if (!added) {
        return false;
    }

    probe->windows = &bench.windows;
    probe->id = added.Value();
    return bench.Step() &&
           bench.windows.FindChildWindow(probe->id)->App().SetFocus(0, *probe).IsOk();
}

bool PressUndo(Application& app) noexcept {
    return app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftControl)).IsOk() &&
           app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Z)).IsOk() &&
           app.RouteKey(0, input::InputEvent::KeyUp(input::Key::Z)).IsOk() &&
           app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftControl)).IsOk();
}

bool PressDelete(Application& app) noexcept {
    return app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Delete)).IsOk() &&
           app.RouteKey(0, input::InputEvent::KeyUp(input::Key::Delete)).IsOk();
}

} // namespace

TEST(UiWindowHost_ChildWindowOpensOverItsOwner) {
    ChildBench bench;
    REQUIRE(bench.Prepare());
    ChildWindowRequest request = MakeRequest();
    request.minSize = {100, 60};
    request.resizable = true;
    request.maximizable = true;
    REQUIRE(bench.Open(Move(request)));
    CHECK(bench.lastDesc.owner == bench.primaryFake);
    CHECK(bench.lastDesc.width == 200 && bench.lastDesc.height == 120);
    CHECK(bench.lastDesc.minimumWidth == 100 && bench.lastDesc.minimumHeight == 60);
    CHECK(bench.lastDesc.resizable && bench.lastDesc.maximizable && !bench.lastDesc.minimizable);
    // 자리를 주지 않으면 연 창 가운데다.
    CHECK(bench.lastDesc.centerOnOwner && !bench.lastDesc.useDesktopPosition);
    CHECK(bench.lastDesc.visible && bench.Fake().activations == 1);

    // 두 창이 모두 입력을 받는다.
    UiWindow* child = bench.windows.FindChildWindow(bench.id);
    REQUIRE(child != nullptr && child->Content().Get() == bench.content.root.Get());
    CHECK(!bench.windows.IsInputBlocked(*child) && !bench.windows.IsInputBlocked(*bench.primary));
    REQUIRE(bench.Step());
    REQUIRE(bench.primaryFake->Click(20, 20) && bench.Fake().Click(20, 20) && bench.Step());
    CHECK(bench.primaryContent.clicks == 1 && bench.content.clicks == 1);

    const int before = bench.Fake().activations;
    REQUIRE(bench.windows.RevealChildWindow(bench.id));
    CHECK(bench.Fake().activations == before + 1);
}

// 크기를 바꾸지 못하는 창은 최대화도 하지 못한다.
TEST(UiWindowHost_ChildWindowFixedSizeCannotMaximize) {
    ChildBench bench;
    REQUIRE(bench.Prepare());
    ChildWindowRequest request = MakeRequest();
    request.maximizable = true;
    REQUIRE(bench.Open(Move(request)));
    CHECK(!bench.lastDesc.resizable && !bench.lastDesc.maximizable);
}

TEST(UiWindowHost_ChildWindowStaysInTheWorkArea) {
    struct Case {
        Vec2 beside;
        IntVec2 expected;
    };

    // 자리는 바탕화면 좌표다(client + (100, 50)).
    constexpr Case cases[] = {
        // 오른쪽 아래에 든다.
        {{300, 200}, {400, 250}},
        // 오른쪽이 모자라면 왼쪽이다.
        {{800, 200}, {700, 250}},
        // 아래가 모자라면 위로 민다.
        {{300, 500}, {400, 480}},
        // 작업 영역 밖의 점도 안으로 민다.
        {{-500, -500}, {0, 0}},
        {{5000, 5000}, {800, 480}},
    };

    for (const Case& test : cases) {
        ChildBench bench;
        REQUIRE(bench.Prepare());
        ChildWindowRequest request = MakeRequest();
        request.beside = test.beside;
        REQUIRE(bench.Open(Move(request)));
        CHECK(bench.lastDesc.useDesktopPosition);
        CHECK(bench.lastDesc.desktopPosition == test.expected);
    }
}

// 자리와 작업 영역은 client 픽셀이고 창 크기는 논리 픽셀이다.
TEST(UiWindowHost_ChildWindowPlacementUsesTheDpiScale) {
    ChildBench bench;
    REQUIRE(bench.Prepare());
    bench.primaryFake->dpiScale = 2;
    ChildWindowRequest request = MakeRequest();
    // 창은 400×240픽셀이다. 오른쪽 끝 1000이 900을 넘어 왼쪽(200)에 둔다.
    request.beside = Vec2{600, 100};
    REQUIRE(bench.Open(Move(request)));
    CHECK(bench.lastDesc.desktopPosition == IntVec2(300, 150));
    CHECK(bench.lastDesc.width == 200);
}

TEST(UiWindowHost_ChildWindowCentersWithoutADesktop) {
    ChildBench bench;
    REQUIRE(bench.Prepare());
    bench.primaryFake->desktopKnown = false;
    ChildWindowRequest request = MakeRequest();
    request.beside = Vec2{10, 10};
    REQUIRE(bench.Open(Move(request)));
    CHECK(!bench.lastDesc.useDesktopPosition && bench.lastDesc.centerOnOwner);
}

// 사용자가 닫으면 창이 빠진 뒤 한 번 알린다.
TEST(UiWindowHost_ChildWindowTellsWhenTheUserClosesIt) {
    ChildBench bench;
    REQUIRE(bench.Prepare());
    int closed = 0;
    REQUIRE(bench.Open(MakeRequest(&closed)));
    REQUIRE(bench.Step());
    CHECK(closed == 0);
    const int owner = bench.primaryFake->activations;
    bench.Fake().closeRequested = true;
    REQUIRE(bench.Step());
    CHECK(closed == 1 && bench.windows.FindChildWindow(bench.id) == nullptr);
    CHECK(bench.Count() == 1);
    // 쓰던 창이 빠졌으므로 연 창이 앞으로 온다.
    CHECK(bench.primaryFake->activations == owner + 1);
    CHECK(bench.windows.CloseChildWindow(bench.id).Error() == ErrorCode::NotFound);
    CHECK(bench.windows.RevealChildWindow(bench.id).Error() == ErrorCode::NotFound);
    REQUIRE(bench.Step());
    CHECK(closed == 1);
}

// 창 자신의 입력 콜백 안에서 닫아도 된다. 부른 쪽이 닫았으므로 알리지 않는다.
TEST(UiWindowHost_ChildWindowClosesInsideItsOwnInput) {
    ChildBench bench;
    REQUIRE(bench.Prepare());
    int closed = 0;
    REQUIRE(bench.Open(MakeRequest(&closed)));
    REQUIRE(bench.Step());
    bool accepted = false;
    bench.content.onClick = Delegate<void()>::CreateLambda([&bench, &accepted]() noexcept {
        accepted = bench.windows.CloseChildWindow(bench.id).IsOk() &&
                   !bench.windows.CloseChildWindow(bench.id).IsOk();
    });
    REQUIRE(bench.Fake().Click(20, 20) && bench.Step());
    CHECK(accepted && bench.windows.FindChildWindow(bench.id) == nullptr);
    REQUIRE(bench.Step());
    CHECK(bench.Count() == 1 && closed == 0);
}

// 연 창이 빠지면 자식이 먼저 빠진다. 자식의 자식도 같다.
TEST(UiWindowHost_ChildWindowLeavesBeforeItsOwner) {
    ChildBench bench;
    REQUIRE(bench.Prepare());
    RemovalOrder order(bench.allocator);
    REQUIRE(bench.windows.AddListener(order));
    int closed = 0;
    REQUIRE(bench.Open(MakeRequest(&closed)));
    UiWindow* child = bench.windows.FindChildWindow(bench.id);
    REQUIRE(child != nullptr);
    ModalContent inner;
    REQUIRE(inner.Build(bench.allocator));
    auto nested = bench.windows.AddChildWindow(MakeRequest(&closed), inner.root, *child);
    REQUIRE(nested);
    UiWindow* grandchild = bench.windows.FindChildWindow(nested.Value());
    REQUIRE(bench.Step());
    const int owner = bench.primaryFake->activations;
    bench.windows.Remove(*child);
    REQUIRE(order.removed.Size() == 2);
    CHECK(order.removed[0] == grandchild && order.removed[1] == child);
    CHECK(closed == 2);
    // 함께 빠진 창을 앞으로 가져오지 않는다. 남은 주 창만 온다.
    CHECK(bench.primaryFake->activations == owner + 1);
    bench.windows.RemoveListener(order);
}

// 닫기 단추와 Alt+F4는 초점을 옮기지 않는다. 창을 빼기 전에 팝업과 치던 값을 확정한다.
TEST(UiWindowHost_ChildWindowConfirmsEditsBeforeItCloses) {
    ChildBench bench;
    REQUIRE(bench.Prepare());
    SharedPtr<EditProbe> outer;
    SharedPtr<EditProbe> inner;
    REQUIRE(OpenProbe(bench, *bench.primary, outer));
    UiWindow* child = bench.windows.FindChildWindow(outer->id);
    REQUIRE(OpenProbe(bench, *child, inner));
    FakeModalWindow& fake = *bench.made[0];
    CHECK(outer->losses == 0 && inner->losses == 0);
    fake.closeRequested = true;
    REQUIRE(bench.Step());
    CHECK(outer->dismissedFirst && outer->losses == 1 && outer->wasOpen);
    // 함께 빠지는 자식의 자식도 같다.
    CHECK(inner->dismissedFirst && inner->losses == 1 && inner->wasOpen);
    CHECK(bench.Count() == 1);
}

// 확정이 물음 모달을 열면 창은 남는다.
TEST(UiWindowHost_ChildWindowStaysWhenConfirmingOpensAModal) {
    ChildBench bench;
    REQUIRE(bench.Prepare());
    SharedPtr<EditProbe> probe;
    REQUIRE(OpenProbe(bench, *bench.primary, probe));
    FakeModalWindow& fake = bench.Fake();
    ModalContent question;
    REQUIRE(question.Build(bench.allocator));
    ModalWindowId modal = 0;
    probe->lost = Delegate<void()>::CreateLambda([&bench, &question, &modal]() noexcept {
        auto added = bench.windows.AddModalWindow({.title = Invariant("Ask"), .size = {180, 100}},
                                                  question.root, *bench.primary);
        modal = added ? added.Value() : 0;
    });
    fake.closeRequested = true;
    REQUIRE(bench.Step());
    REQUIRE(modal != 0);
    CHECK(!fake.closeRequested && bench.windows.FindChildWindow(probe->id) != nullptr);
    REQUIRE(bench.windows.CloseModalWindow(modal) && bench.Step());
    fake.closeRequested = true;
    REQUIRE(bench.Step());
    CHECK(bench.windows.FindChildWindow(probe->id) == nullptr);
}

// 끝내기는 모든 창에 닫기를 요청한다. 주 창이 거둘 수 있으므로 자식 창은 확정만 하고 남는다.
TEST(UiWindowHost_ChildWindowStaysWhileTheAppAsksToQuit) {
    ChildBench bench;
    REQUIRE(bench.Prepare());
    int closed = 0;
    SharedPtr<EditProbe> probe;
    REQUIRE(OpenProbe(bench, *bench.primary, probe, &closed));
    FakeModalWindow& fake = bench.Fake();
    bench.primaryFake->closeRequested = true;
    fake.closeRequested = true;
    REQUIRE(bench.Step());
    CHECK(probe->losses == 1 && closed == 0 && !fake.closeRequested);
    CHECK(bench.windows.FindChildWindow(probe->id) != nullptr);

    // 끝내기를 거둔 뒤에는 여느 때처럼 닫힌다.
    bench.primaryFake->closeRequested = false;
    fake.closeRequested = true;
    REQUIRE(bench.Step());
    CHECK(closed == 1 && bench.windows.FindChildWindow(probe->id) == nullptr);
}

// 창을 부수는 동안 창을 쥔 객체가 사라지면 닫힘 알림은 없다.
TEST(UiWindowHost_ChildWindowContentMayOwnItsHandle) {
    ChildBench bench;
    REQUIRE(bench.Prepare());
    int closed = 0;
    {
        auto content = SharedPtr<HandleOwner>::TryMake(bench.allocator, bench.allocator);
        REQUIRE(content);
        REQUIRE(content.Value()->window.Open(*bench.primaryContent.button, MakeRequest(&closed),
                                             content.Value()));
    }

    REQUIRE(bench.Step());
    bench.Fake().closeRequested = true;
    REQUIRE(bench.Step());
    CHECK(bench.Count() == 1 && closed == 0);
    REQUIRE(bench.Step());
    CHECK(closed == 0);
}

// 알림 안에서 새 창을 열어도 된다.
TEST(UiWindowHost_ChildWindowReopensWhenTold) {
    ChildBench bench;
    REQUIRE(bench.Prepare());
    ModalContent second;
    REQUIRE(second.Build(bench.allocator));
    ChildWindowId reopened = 0;
    ChildWindowRequest request = MakeRequest();
    request.onClosed = Delegate<void()>::CreateLambda([&]() noexcept {
        auto added = bench.windows.AddChildWindow(MakeRequest(), second.root, *bench.primary);
        reopened = added ? added.Value() : 0;
    });
    REQUIRE(bench.Open(Move(request)));
    REQUIRE(bench.Step());
    bench.Fake().closeRequested = true;
    REQUIRE(bench.Step());
    REQUIRE(reopened != 0 && bench.windows.FindChildWindow(reopened) != nullptr);
    REQUIRE(bench.Step());
    CHECK(bench.Count() == 2);
}

TEST(UiWindowHost_ChildWindowIsBlockedByAModal) {
    ChildBench bench;
    REQUIRE(bench.Prepare());
    REQUIRE(bench.Open(MakeRequest()));
    FakeModalWindow& fake = bench.Fake();
    ModalContent question;
    REQUIRE(question.Build(bench.allocator));
    auto modal = bench.windows.AddModalWindow({.title = Invariant("Ask"), .size = {180, 100}},
                                              question.root, *bench.primary);
    REQUIRE(modal && bench.Step());
    UiWindow* child = bench.windows.FindChildWindow(bench.id);
    REQUIRE(child != nullptr);
    CHECK(bench.windows.IsInputBlocked(*child));
    REQUIRE(fake.Click(20, 20));
    fake.closeRequested = true;
    REQUIRE(bench.Step());
    CHECK(bench.content.clicks == 0 && bench.windows.FindChildWindow(bench.id) == child);

    // 모달이 떠 있는 동안 연 창도 막히고 앞으로 나오지 않는다.
    ModalContent late;
    REQUIRE(late.Build(bench.allocator));
    auto second = bench.windows.AddChildWindow(MakeRequest(), late.root, *bench.primary);
    REQUIRE(second);
    CHECK(bench.windows.IsInputBlocked(*bench.windows.FindChildWindow(second.Value())));
    CHECK(bench.Fake().activations == 0);

    REQUIRE(bench.windows.CloseModalWindow(modal.Value()));
    REQUIRE(bench.Step());
    CHECK(!bench.windows.IsInputBlocked(*child));
    REQUIRE(fake.Click(20, 20) && bench.Step());
    CHECK(bench.content.clicks == 1);
}

TEST(UiWindowHost_ChildWindowStaysHiddenInHiddenRuns) {
    ChildBench bench;
    REQUIRE(bench.Prepare());
    bench.windows.SetWindowsHidden(true);
    REQUIRE(bench.Open(MakeRequest()));
    REQUIRE(bench.Step());
    REQUIRE(bench.windows.RevealChildWindow(bench.id));
    CHECK(!bench.lastDesc.visible && bench.Fake().activations == 0);
}

TEST(UiWindowHost_ChildWindowRefusesBadRequests) {
    ChildBench bench;
    REQUIRE(bench.Prepare());
    const auto refused = [&bench](ChildWindowRequest&& request) noexcept {
        auto added =
            bench.windows.AddChildWindow(Move(request), bench.content.root, *bench.primary);
        return !added && added.Error() == ErrorCode::InvalidArgument;
    };
    CHECK(refused({.title = Invariant("Empty")}));
    CHECK(refused({.size = {platform::PlatformMath::Infinity<float>(), 10}}));
    CHECK(refused({.size = ChildSize, .minSize = {500, 10}}));
    CHECK(
        refused({.size = ChildSize, .beside = Vec2{platform::PlatformMath::QuietNaN<float>(), 0}}));
    CHECK(bench.windows.AddChildWindow(MakeRequest(), {}, *bench.primary).Error() ==
          ErrorCode::InvalidArgument);
    // 이미 창에 있는 내용이다.
    CHECK(bench.windows.AddChildWindow(MakeRequest(), bench.primaryContent.root, *bench.primary)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(bench.made.IsEmpty());

    bench.failNext = true;
    CHECK(bench.windows.AddChildWindow(MakeRequest(), bench.content.root, *bench.primary).Error() ==
          ErrorCode::DependencyFailed);
    // 실패한 뒤에도 같은 내용으로 열 수 있다.
    CHECK(bench.Open(MakeRequest()));
}

// 요소용 창이다. 부수면 닫히고, 사용자가 닫으면 닫힌 상태가 된다.
TEST(UiWindowHost_ChildWindowHandleOwnsTheWindow) {
    ChildBench bench;
    REQUIRE(bench.Prepare());
    const Element& button = *bench.primaryContent.button;
    int closed = 0;
    {
        ChildWindow window(bench.allocator);
        // 트리 밖의 요소는 서비스를 찾지 못한다.
        CHECK(window.Open(*bench.content.button, MakeRequest(), bench.content.root).Error() ==
              ErrorCode::NotReady);
        REQUIRE(window.Open(button, MakeRequest(&closed), bench.content.root));
        CHECK(window.IsOpen());
        CHECK(window.Open(button, MakeRequest(), bench.content.root).Error() ==
              ErrorCode::AlreadyExists);
        window.Reveal();
        CHECK(bench.Fake().activations == 2);
        REQUIRE(bench.Step());
    }

    REQUIRE(bench.Step());
    CHECK(bench.Count() == 1 && closed == 0);

    ModalContent again;
    REQUIRE(again.Build(bench.allocator));
    // 알림이 창을 쥔 객체를 부순다.
    auto owned = UniquePtr<ChildWindow>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(owned);
    ChildWindowRequest request = MakeRequest();
    request.onClosed = Delegate<void()>::CreateLambda([&owned, &closed]() noexcept {
        closed += owned.Value()->IsOpen() ? 0 : 1;
        owned.Value().Reset();
    });
    REQUIRE(owned.Value()->Open(button, Move(request), again.root));
    REQUIRE(bench.Step());
    bench.Fake().closeRequested = true;
    REQUIRE(bench.Step());
    CHECK(closed == 1 && !owned.Value() && bench.Count() == 1);
}

// 고른 명령만 연 창으로 간다. 범위 밖의 목록은 쓰지 않는다.
TEST(UiWindowHost_ChildWindowForwardsChosenCommands) {
    ChildBench bench;
    REQUIRE(bench.Prepare());
    CommandProbe other(bench.allocator);
    CommandProbe probe(bench.allocator);
    REQUIRE(other.ready && probe.ready);
    Application& owner = bench.primary->App();
    // 단추를 담지 않은 범위가 먼저 있어도 건너뛴다.
    REQUIRE(owner.AddWindowCommands(other.list, bench.primaryContent.keys));
    REQUIRE(owner.AddWindowCommands(probe.list, bench.primaryContent.root));
    ChildWindow window(bench.allocator);
    const Guid forwarded[] = {UndoId};
    CHECK(window.ForwardCommands(*bench.primaryContent.button, forwarded).Error() ==
          ErrorCode::NotReady);
    REQUIRE(window.Open(*bench.primaryContent.button, MakeRequest(), bench.content.root));
    REQUIRE(window.ForwardCommands(*bench.primaryContent.button, forwarded));
    REQUIRE(bench.Step());
    Application& child = bench.windows.FindChildWindow(1)->App();
    REQUIRE(PressUndo(child) && PressDelete(child));
    CHECK(probe.undos == 1 && probe.deletes == 0 && other.undos == 0);

    // 연 창이 목록을 버리면 키도 아무 일을 하지 않는다.
    owner.RemoveWindowCommands(*probe.list);
    probe.list.Reset();
    REQUIRE(PressUndo(child));
    CHECK(probe.undos == 1);
}

// 닫은 뒤 창이 빠지기 전에 온 키는 연 창의 명령을 부르지 않는다.
TEST(UiWindowHost_ChildWindowStopsForwardingWhenClosed) {
    ChildBench bench;
    REQUIRE(bench.Prepare());
    CommandProbe probe(bench.allocator);
    REQUIRE(probe.ready);
    REQUIRE(bench.primary->App().AddWindowCommands(probe.list));
    ChildWindow window(bench.allocator);
    const Guid forwarded[] = {UndoId, DeleteId};
    REQUIRE(window.Open(*bench.primaryContent.button, MakeRequest(), bench.content.root));
    REQUIRE(window.ForwardCommands(*bench.primaryContent.button, forwarded));
    UiWindow* child = bench.windows.FindChildWindow(1);
    REQUIRE(child != nullptr);
    REQUIRE(PressUndo(child->App()) && PressDelete(child->App()));
    CHECK(probe.undos == 1 && probe.deletes == 1);
    window.Close();
    REQUIRE(PressUndo(child->App()));
    CHECK(probe.undos == 1);
}

} // namespace rocks::ui::child_window_tests
