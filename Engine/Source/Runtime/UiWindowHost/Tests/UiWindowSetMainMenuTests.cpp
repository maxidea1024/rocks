#include <Core/Memory/SystemAllocator.h>
#include <Localization/Loc.h>
#include <TestSupport/Test.h>
#include <UiCore/Rendering/NullUiRenderer.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Layout/Frame.h>
#include <UiRender/VectorImageAtlas.h>
#include <UiWindowHost/Window/UiWindowSet.h>
#include <UiWindowHost/Window/UiWindowSetListener.h>

// 창별 주 메뉴 시험이다(Docs/Design/UiToolkit 33.21절 — UE 에셋 편집기 창마다 자기 메뉴 막대):
// 두 창의 Alt+F가 각자 자기 메뉴 가속키만 부름, 창을 빼면 그 창 가속키가 떨어짐, 메뉴 없는 창은
// 주 창 공장을 부르지 않음(제목 막대·루트 그대로), 공장 실패면 창이 없음, 주 창도 넷째 인자가
// SetMainMenu보다 먼저. 메뉴 막대(ToolElements) 대신 가속키 목록을 그 창 Application에 붙이는 작은
// 요소를 쓴다. OS 창 대신 입력을 넣는 가짜 창을 쓴다.
namespace rocks::ui {

namespace window_main_menu_tests_file {

namespace {

constexpr uint32 MenuFakeWidth = 320;
constexpr uint32 MenuFakeHeight = 200;
constexpr Vec2 MenuProbeSize{60, 20};
constexpr Guid MenuProbeOpenId{0x4D454E5550524F42ULL, 1};
// 직접 그린 제목 막대가 그리는 창 버튼·앱 아이콘 경로다(UiCore/Styles/CoreIcons.h와 같다). 시험
// atlas에는 이 경로에 작은 사각형을 등록한다(엔진 아이콘 폴더에 기대지 않는다).
constexpr StringView MenuWindowIconPaths[] = {
    "CoreWidgets/Window/Minimize",       "CoreWidgets/Window/Maximize",
    "CoreWidgets/Window/Restore",        "CoreWidgets/Window/Close",
    "CoreWidgets/Window/ExitFullscreen", "Common/RocksLogo"};
constexpr StringView MenuWindowIconSvg =
    "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"16\" height=\"16\" viewBox=\"0 0 16 16\">"
    "<rect x=\"0\" y=\"0\" width=\"16\" height=\"16\" fill=\"#FFFFFF\"/></svg>";

// 넣은 입력을 TakeEvents로 내주는 가짜 창이다.
class FakeMenuWindow final : public platform::Window {
public:
    FakeMenuWindow(Allocator& allocator, platform::WindowFrame frame) noexcept
        : pending(allocator), frame_(frame) {
    }

    void TakeEvents(input::InputQueue& queue) noexcept override {
        for (const input::InputEvent& event : pending) {
            pushed = queue.Push(event) && pushed;
        }

        pending.Clear();
    }

    bool IsCloseRequested() const noexcept override {
        return false;
    }

    void ClearCloseRequest() noexcept override {
    }

    uint32 Width() const noexcept override {
        return MenuFakeWidth;
    }

    uint32 Height() const noexcept override {
        return MenuFakeHeight;
    }

    bool ConsumeResize(uint32&, uint32&) noexcept override {
        return false;
    }

    bool HasFocus() const noexcept override {
        return true;
    }

    bool IsMinimized() const noexcept override {
        return false;
    }

    platform::NativeWindowHandle NativeHandle() const noexcept override {
        return {};
    }

    Result<void> SetTitle(StringView) noexcept override {
        return Result<void>::Success();
    }

    platform::WindowFrame Frame() const noexcept override {
        return frame_;
    }

    // Alt+F를 누르고 뗀다.
    bool PressAltF() noexcept {
        return static_cast<bool>(
                   pending.TryPushBack(input::InputEvent::KeyDown(input::Key::LeftAlt))) &&
               static_cast<bool>(pending.TryPushBack(input::InputEvent::KeyDown(input::Key::F))) &&
               static_cast<bool>(pending.TryPushBack(input::InputEvent::KeyUp(input::Key::F))) &&
               static_cast<bool>(
                   pending.TryPushBack(input::InputEvent::KeyUp(input::Key::LeftAlt)));
    }

    Array<input::InputEvent> pending;
    // 큐가 넘치지 않았다.
    bool pushed = true;

private:
    platform::WindowFrame frame_;
};

// 메뉴 막대 자리의 작은 요소다.
class MenuProbe final : public Element {
    ROCKS_UI_ELEMENT(MenuProbe, Element)

public:
    using Element::Element;

    Vec2 ComputeDesiredSize(float) const noexcept override {
        return MenuProbeSize;
    }
};

// element 아래(자기 포함) 메뉴 자리 요소 수다(메뉴가 창 트리 어디에 들었는지 본다).
usize CountMenuProbes(const Element& element) noexcept {
    usize count = element.IsA<MenuProbe>() ? 1 : 0;
    for (usize index = 0; index < element.ChildCount(); ++index) {
        count += CountMenuProbes(*element.ChildAt(index));
    }

    return count;
}

// 더해지고 빠진 창 알림 수다.
class MenuWindowCounter final : public UiWindowSetListener {
public:
    void OnWindowAdded(UiWindow&) noexcept override {
        ++added;
    }

    void OnWindowRemoved(UiWindow&) noexcept override {
        ++removed;
    }

    int added = 0;
    int removed = 0;
};

// 창 하나의 메뉴 공장 기록이다: 공장이 Alt+F를 그 창 Application의 창 단위 명령으로 붙이고(메뉴
// 막대 RegisterAccelerators와 같은 길), 부를 때마다 calls를, Alt+F마다 opens를 센다. 목록은
// Application만 쥔다(창이 빠지면 함께 놓이는지 약한 참조로 본다).
struct MenuRecord {
    explicit MenuRecord(Allocator& owner) noexcept : allocator(owner), set(owner), bindings(owner) {
    }

    Allocator& allocator;
    CommandSet set;
    BindingManager bindings;
    WeakPtr<CommandList> list;
    WeakPtr<Element> probe;
    int calls = 0;
    int opens = 0;
    // None이 아니면 공장이 이 오류로 실패한다.
    ErrorCode fail = ErrorCode::None;

    bool Initialize() noexcept {
        return static_cast<bool>(
            set.Add(MenuProbeOpenId, Invariant("File"), {},
                    {.primary = {.key = input::Key::F, .alt = true}, .secondary = {}}));
    }

    UiWindowSet::MainMenuFactory Factory() noexcept {
        MenuRecord* self = this;
        return UiWindowSet::MainMenuFactory::CreateLambda(
            [self](Application& app, platform::Window&) noexcept -> Result<SharedPtr<Element>> {
                ++self->calls;
                if (self->fail != ErrorCode::None) {
                    return Result<SharedPtr<Element>>::Failure(self->fail);
                }

                auto made = SharedPtr<CommandList>::TryMake(self->allocator, self->allocator,
                                                            self->set, self->bindings);
                auto probe = SharedPtr<MenuProbe>::TryMake(self->allocator, self->allocator);
                if (!made || !probe) {
                    return Result<SharedPtr<Element>>::Failure(ErrorCode::OutOfMemory);
                }

                auto mapped =
                    made.Value()->Map(MenuProbeOpenId, {.execute = Delegate<void()>::CreateLambda(
                                                            [self]() noexcept { ++self->opens; })});
                if (mapped) {
                    mapped = app.AddWindowCommands(made.Value());
                }

                if (!mapped) {
                    return Result<SharedPtr<Element>>::Failure(mapped.Error());
                }

                self->list = WeakPtr<CommandList>(made.Value());
                self->probe = WeakPtr<Element>(probe.Value());
                return Result<SharedPtr<Element>>::Success(SharedPtr<Element>(probe.Value()));
            });
    }
};

struct MainMenuBench {
    SystemAllocator allocator;
    NullUiRenderer renderer{allocator};
    VectorImageAtlas icons{allocator, renderer};
    UiWindowSet windows{allocator, renderer, {}, icons, {}};

    bool RegisterIcons() noexcept {
        for (const StringView path : MenuWindowIconPaths) {
            if (!icons.Register(path, {reinterpret_cast<const uint8*>(MenuWindowIconSvg.Data()),
                                       MenuWindowIconSvg.ByteCount()})) {
                return false;
            }
        }

        return true;
    }

    // frame 창을 더한다(menu가 비면 세 인자 Add). fake에 가짜 창을 남긴다.
    Result<UiWindow*> AddWindow(platform::WindowFrame frame, const SharedPtr<Element>& content,
                                FakeMenuWindow*& fake,
                                UiWindowSet::MainMenuFactory&& menu = {}) noexcept {
        auto native = UniquePtr<FakeMenuWindow>::TryMake(allocator, allocator, frame);
        if (!native) {
            return Result<UiWindow*>::Failure(native.Error());
        }

        fake = native.Value().Get();
        UniquePtr<platform::Window> window(Move(native.Value()));
        if (!menu.IsBound()) {
            return windows.Add(Move(window), content, Invariant("Window"));
        }

        return windows.Add(Move(window), content, Invariant("Window"), Move(menu));
    }

    usize WindowCount() noexcept {
        Array<UiWindow*> list(allocator);
        return windows.CollectWindows(list) ? list.Size() : 0;
    }
};

} // namespace

// 두 창이 서로 다른 메뉴를 가질 때 각 창 Alt+F는 자기 메뉴 가속키만 부른다(가속키는 창
// Application 단위 — 33.21절 3). 직접 그린 테두리 창이면 메뉴가 제목 막대 안에 든다.
TEST(UiWindowHost_WindowMainMenuAcceleratorsStayInTheirWindow) {
    MainMenuBench bench;
    REQUIRE(bench.RegisterIcons());
    MenuRecord first(bench.allocator);
    MenuRecord second(bench.allocator);
    REQUIRE(first.Initialize() && second.Initialize());
    auto firstContent = SharedPtr<Frame>::TryMake(bench.allocator, bench.allocator);
    auto secondContent = SharedPtr<Frame>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(firstContent && secondContent);
    FakeMenuWindow* firstFake = nullptr;
    FakeMenuWindow* secondFake = nullptr;
    REQUIRE(bench.AddWindow(platform::WindowFrame::Custom, firstContent.Value(), firstFake,
                            first.Factory()));
    REQUIRE(bench.AddWindow(platform::WindowFrame::Custom, secondContent.Value(), secondFake,
                            second.Factory()));
    CHECK(first.calls == 1);
    CHECK(second.calls == 1);
    auto firstProbe = first.probe.Lock();
    auto secondProbe = second.probe.Lock();
    REQUIRE(firstProbe && secondProbe);
    CHECK(firstProbe->Parent() != nullptr);
    CHECK(secondProbe->Parent() != nullptr);
    Array<UiWindow*> added(bench.allocator);
    REQUIRE(bench.windows.CollectWindows(added));
    REQUIRE(added.Size() == 2);
    CHECK(CountMenuProbes(*added[0]->App().GetRoot()) == 1);
    CHECK(CountMenuProbes(*added[1]->App().GetRoot()) == 1);
    REQUIRE(bench.windows.Step());

    REQUIRE(secondFake->PressAltF());
    REQUIRE(bench.windows.Step());
    CHECK(secondFake->pushed);
    CHECK(first.opens == 0);
    CHECK(second.opens == 1);

    REQUIRE(firstFake->PressAltF());
    REQUIRE(bench.windows.Step());
    CHECK(firstFake->pushed);
    CHECK(first.opens == 1);
    CHECK(second.opens == 1);
}

// 창을 빼면 그 창 메뉴와 가속키 목록이 Application과 함께 놓이고, 남은 창의 Alt+F는 그대로다
// (33.21절 3).
TEST(UiWindowHost_RemovedWindowDropsItsMenuAccelerators) {
    MainMenuBench bench;
    REQUIRE(bench.RegisterIcons());
    MenuRecord first(bench.allocator);
    MenuRecord second(bench.allocator);
    REQUIRE(first.Initialize() && second.Initialize());
    auto firstContent = SharedPtr<Frame>::TryMake(bench.allocator, bench.allocator);
    auto secondContent = SharedPtr<Frame>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(firstContent && secondContent);
    FakeMenuWindow* firstFake = nullptr;
    FakeMenuWindow* secondFake = nullptr;
    REQUIRE(bench.AddWindow(platform::WindowFrame::System, firstContent.Value(), firstFake,
                            first.Factory()));
    auto added = bench.AddWindow(platform::WindowFrame::System, secondContent.Value(), secondFake,
                                 second.Factory());
    REQUIRE(added);
    REQUIRE(bench.windows.Step());
    CHECK(second.list.Lock());
    CHECK(second.probe.Lock());

    bench.windows.Remove(*added.Value());
    CHECK(!second.list.Lock());
    CHECK(!second.probe.Lock());
    CHECK(first.list.Lock());
    REQUIRE(firstFake->PressAltF());
    REQUIRE(bench.windows.Step());
    CHECK(first.opens == 1);
    CHECK(second.opens == 0);
}

// 메뉴 없이 더한 창은 주 창 공장(SetMainMenu)을 부르지 않는다: OS 테두리면 루트(팝업 호스트)에
// 내용만 든다(33.21절 2). OS 테두리 창에 메뉴가 있으면 메뉴 줄이 내용 위에 든다.
TEST(UiWindowHost_WindowWithoutMenuKeepsItsFrame) {
    MainMenuBench bench;
    REQUIRE(bench.RegisterIcons());
    MenuRecord shared(bench.allocator);
    MenuRecord own(bench.allocator);
    REQUIRE(shared.Initialize() && own.Initialize());
    bench.windows.SetMainMenu(shared.Factory());
    auto primaryContent = SharedPtr<Frame>::TryMake(bench.allocator, bench.allocator);
    auto plainContent = SharedPtr<Frame>::TryMake(bench.allocator, bench.allocator);
    auto customContent = SharedPtr<Frame>::TryMake(bench.allocator, bench.allocator);
    auto menuContent = SharedPtr<Frame>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(primaryContent && plainContent && customContent && menuContent);
    FakeMenuWindow* fake = nullptr;
    REQUIRE(bench.AddWindow(platform::WindowFrame::System, primaryContent.Value(), fake));
    CHECK(shared.calls == 1);

    auto plain = bench.AddWindow(platform::WindowFrame::System, plainContent.Value(), fake);
    REQUIRE(plain);
    CHECK(plainContent.Value()->Parent() == plain.Value()->App().GetRoot().Get());
    CHECK(CountMenuProbes(*plain.Value()->App().GetRoot()) == 0);
    // 주 메뉴가 없는 OS 테두리 창에서도 내용의 콤보·문맥 메뉴가 팝업 층을 붙인다.
    auto layer = SharedPtr<Frame>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(layer);
    CHECK(plainContent.Value()->AttachPopupLayer(
        {layer.Value(), plainContent.Value(), [](Element&) noexcept {}}));
    CHECK(layer.Value()->Parent() == plain.Value()->App().GetRoot().Get());
    // 직접 그린 테두리 창은 제목 막대가 생기지만 그 안에 메뉴 자리가 없다.
    auto custom = bench.AddWindow(platform::WindowFrame::Custom, customContent.Value(), fake);
    REQUIRE(custom);
    CHECK(shared.calls == 1);
    CHECK(custom.Value()->App().GetRoot().Get() != customContent.Value().Get());
    CHECK(CountMenuProbes(*custom.Value()->App().GetRoot()) == 0);

    auto withMenu =
        bench.AddWindow(platform::WindowFrame::System, menuContent.Value(), fake, own.Factory());
    REQUIRE(withMenu);
    CHECK(own.calls == 1);
    CHECK(shared.calls == 1);
    CHECK(withMenu.Value()->App().GetRoot().Get() != menuContent.Value().Get());
    CHECK(CountMenuProbes(*withMenu.Value()->App().GetRoot()) == 1);
    auto probe = own.probe.Lock();
    REQUIRE(probe);
    CHECK(probe->Parent() != nullptr);
    CHECK(menuContent.Value()->Parent() != nullptr);
    REQUIRE(bench.windows.Step());
}

// 공장이 실패하면 Add가 그 오류로 실패하고 창이 더해지지 않는다(listener 알림도 없다 — 33.21절 4).
// 주 창도 넷째 인자가 있으면 SetMainMenu의 공장 대신 그것을 쓴다(33.21절 1).
TEST(UiWindowHost_WindowMenuFactoryFailureAddsNoWindow) {
    // 창 집합보다 오래 산다(집합이 부서질 때도 알림을 받을 수 있다).
    MenuWindowCounter counter;
    MainMenuBench bench;
    REQUIRE(bench.RegisterIcons());
    REQUIRE(bench.windows.AddListener(counter));
    MenuRecord shared(bench.allocator);
    MenuRecord own(bench.allocator);
    MenuRecord failing(bench.allocator);
    REQUIRE(shared.Initialize() && own.Initialize() && failing.Initialize());
    bench.windows.SetMainMenu(shared.Factory());
    auto primaryContent = SharedPtr<Frame>::TryMake(bench.allocator, bench.allocator);
    auto customContent = SharedPtr<Frame>::TryMake(bench.allocator, bench.allocator);
    auto systemContent = SharedPtr<Frame>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(primaryContent && customContent && systemContent);
    FakeMenuWindow* fake = nullptr;
    REQUIRE(bench.AddWindow(platform::WindowFrame::Custom, primaryContent.Value(), fake,
                            own.Factory()));
    CHECK(own.calls == 1);
    CHECK(shared.calls == 0);
    CHECK(bench.WindowCount() == 1);

    failing.fail = ErrorCode::DependencyFailed;
    auto custom = bench.AddWindow(platform::WindowFrame::Custom, customContent.Value(), fake,
                                  failing.Factory());
    REQUIRE(!custom);
    CHECK(custom.Error() == ErrorCode::DependencyFailed);
    auto system = bench.AddWindow(platform::WindowFrame::System, systemContent.Value(), fake,
                                  failing.Factory());
    REQUIRE(!system);
    CHECK(system.Error() == ErrorCode::DependencyFailed);
    CHECK(failing.calls == 2);
    CHECK(bench.WindowCount() == 1);
    CHECK(counter.added == 1);
    CHECK(counter.removed == 0);
    REQUIRE(bench.windows.Step());
}

} // namespace window_main_menu_tests_file

} // namespace rocks::ui
