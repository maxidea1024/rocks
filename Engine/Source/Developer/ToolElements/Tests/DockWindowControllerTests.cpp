#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Localization/Loc.h>
#include <TestSupport/Test.h>
#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/Docking/DockWindowController.h>
#include <UiCore/Rendering/NullUiRenderer.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Frame.h>
#include <UiRender/VectorImageAtlas.h>
#include <UiWindowHost/Rendering/EngineUiImages.h>
#include <UiWindowHost/Window/UiWindowSet.h>

#include "ToolElementsTestShaper.h"

// 창 밖에 띄운 탭 시험이다(Docs/Design/UiToolkit 33.24절 — UE FTabManager의 떠 있는 창): 떠난 창은
// 저마다 집이 있고, 탭은 같은 집에만 놓이고, 닫히면 집 등록으로 돌아간다. OS 창 대신 바탕화면
// 자리만 아는 가짜 창을 쓴다.
namespace rocks::ui {

namespace dock_window_controller_tests_file {

namespace {

constexpr IntVec2 DesktopSize{4000, 2000};
constexpr uint32 HomeWidth = 600;
constexpr uint32 HomeHeight = 400;
constexpr IntVec2 FirstHome{0, 0};
constexpr IntVec2 SecondHome{1000, 0};
// 어느 집 창에도 걸치지 않는 바탕화면 지점이다.
constexpr IntVec2 EmptyDesktop{2500, 1500};
constexpr Vec2 TabWindowSize{1000, 600};
constexpr Vec2 TabTitleSize{100, 16};
// 사용자가 떠 있는 창을 옮겨 놓은 자리다.
constexpr IntVec2 MovedOrigin{2600, 700};
constexpr uint32 MovedWidth = 820;
constexpr uint32 MovedHeight = 510;
constexpr uint32 TestLayoutVersion = 5;

class FakeDockWindow;

// 가짜 창들의 기록이다. 창보다 오래 산다.
struct FakeDesktop {
    explicit FakeDesktop(Allocator& allocator) noexcept : alive(allocator) {
    }

    Array<FakeDockWindow*> alive;
    // 공장이 만든 마지막 창이다.
    FakeDockWindow* last = nullptr;
    int made = 0;
    // None이 아니면 공장이 이 오류로 실패한다.
    ErrorCode fail = ErrorCode::None;
    // owner가 떠난 창보다 먼저 부서진 적이 있다(OS는 owned 창을 함께 부순다).
    bool orphaned = false;
};

class FakeDockWindow final : public platform::Window {
public:
    FakeDockWindow(FakeDesktop& desktop, IntVec2 origin, uint32 width, uint32 height,
                   const platform::Window* owner) noexcept
        : origin_(origin), width_(width), height_(height), owner_(owner), desktop_(desktop) {
        REQUIRE(desktop_.alive.TryPushBack(this));
    }

    ~FakeDockWindow() noexcept override {
        for (usize index = 0; index < desktop_.alive.Size();) {
            FakeDockWindow* window = desktop_.alive[index];
            desktop_.orphaned = desktop_.orphaned || window->owner_ == this;
            if (window == this) {
                (void)desktop_.alive.TryRemoveAt(index, 1);
            } else {
                ++index;
            }
        }
    }

    void TakeEvents(input::InputQueue&) noexcept override {
    }

    bool IsCloseRequested() const noexcept override {
        return closeRequested;
    }

    void ClearCloseRequest() noexcept override {
        closeRequested = false;
    }

    uint32 Width() const noexcept override {
        return width_;
    }

    uint32 Height() const noexcept override {
        return height_;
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
        return platform::WindowFrame::System;
    }

    Result<IntVec2> ClientToDesktop(IntVec2 point) const noexcept override {
        return Result<IntVec2>::Success({point.x + origin_.x, point.y + origin_.y});
    }

    Result<IntVec2> DesktopToClient(IntVec2 point) const noexcept override {
        return Result<IntVec2>::Success({point.x - origin_.x, point.y - origin_.y});
    }

    bool IsAtDesktopPoint(IntVec2 point) const noexcept override {
        return point.x >= origin_.x && point.y >= origin_.y &&
               point.x < origin_.x + static_cast<int32>(width_) &&
               point.y < origin_.y + static_cast<int32>(height_);
    }

    Result<IntRect> WorkAreaAt(IntVec2) const noexcept override {
        return Result<IntRect>::Success(IntRect(
            {-origin_.x, -origin_.y}, {DesktopSize.x - origin_.x, DesktopSize.y - origin_.y}));
    }

    void ShowAndActivate() noexcept override {
        ++raised;
    }

    bool IsMaximized() const noexcept override {
        return maximized;
    }

    bool IsShown() const noexcept override {
        return shown;
    }

    // 사용자가 창을 옮기고 크기를 바꿨다.
    void Place(IntVec2 origin, uint32 width, uint32 height) noexcept {
        origin_ = origin;
        width_ = width;
        height_ = height;
    }

    bool IsPlacedAt(IntVec2 origin, uint32 width, uint32 height) const noexcept {
        return origin_ == origin && width_ == width && height_ == height;
    }

    const platform::Window* Owner() const noexcept {
        return owner_;
    }

    bool closeRequested = false;
    bool maximized = false;
    bool shown = true;
    int raised = 0;

private:
    IntVec2 origin_;
    uint32 width_;
    uint32 height_;
    const platform::Window* owner_;
    FakeDesktop& desktop_;
};

// 집 창 하나다: 탭 셋(Details·Outliner는 열림, Clothing은 자리 없이 닫힘)을 등록한 독 영역이다.
struct DockHome {
    UiWindow* window = nullptr;
    FakeDockWindow* native = nullptr;
    SharedPtr<DockManager> area;
};

// 초점을 받고, 잃은 수를 세는 탭 내용이다(치던 칸 자리).
class FocusField final : public Frame {
public:
    explicit FocusField(Allocator& allocator) noexcept : Frame(allocator) {
    }

    bool SupportsKeyboardFocus() const noexcept override {
        return true;
    }

    void OnFocusLost(uint32 user) noexcept override {
        Frame::OnFocusLost(user);
        ++lost;
    }

    int lost = 0;
};

struct WindowBench {
    WindowBench() noexcept : desktop(allocator) {
        REQUIRE(RegisterEngineUiImages(icons));
        auto made = UniquePtr<DockWindowController>::TryMake(allocator, allocator, windows);
        REQUIRE(made);
        docks = Move(made.Value());
        FakeDesktop* log = &desktop;
        docks->SetWindowMaker(DockWindowController::WindowMaker::CreateLambda(
            [log](Allocator& owner, const platform::WindowDesc& desc) noexcept
                -> Result<UniquePtr<platform::Window>> {
                // 직접 그린 테두리는 못 쓴다(제어가 OS 테두리로 다시 연다).
                if (desc.frame == platform::WindowFrame::Custom) {
                    return Result<UniquePtr<platform::Window>>::Failure(ErrorCode::Unsupported);
                }

                if (log->fail != ErrorCode::None) {
                    return Result<UniquePtr<platform::Window>>::Failure(log->fail);
                }

                auto window = UniquePtr<FakeDockWindow>::TryMake(
                    owner, *log, desc.desktopPosition, desc.width, desc.height, desc.owner);
                if (!window) {
                    return Result<UniquePtr<platform::Window>>::Failure(window.Error());
                }

                window.Value()->maximized = desc.initiallyMaximized;
                ++log->made;
                log->last = window.Value().Get();
                return Result<UniquePtr<platform::Window>>::Success(
                    UniquePtr<platform::Window>(Move(window.Value())));
            }));
        AddHome(first, FirstHome);
        AddHome(second, SecondHome);
        REQUIRE(windows.Step());
    }

    ~WindowBench() noexcept {
        docks.Reset();
    }

    void AddHome(DockHome& home, IntVec2 origin,
                 DockWindowController::WindowOpened&& opened = {}) noexcept {
        auto area = SharedPtr<DockManager>::TryMake(homeAllocator, homeAllocator);
        REQUIRE(area);
        home.area = area.Value();
        for (StringView id :
             {StringView("Details"), StringView("Outliner"), StringView("Clothing")}) {
            RegisterTab(*home.area, id);
        }

        REQUIRE(home.area->OpenTab("Details"));
        REQUIRE(home.area->Dock("Outliner", "Details", DockSide::Right));
        auto native = UniquePtr<FakeDockWindow>::TryMake(allocator, desktop, origin, HomeWidth,
                                                         HomeHeight, nullptr);
        REQUIRE(native);
        home.native = native.Value().Get();
        auto added = windows.Add(UniquePtr<platform::Window>(Move(native.Value())), home.area,
                                 Invariant("Home"));
        REQUIRE(added);
        home.window = added.Value();
        REQUIRE(docks->Attach(*home.window, home.area, Move(opened)));
    }

    void RegisterTab(DockManager& area, StringView id) noexcept {
        auto title = SharedPtr<Frame>::TryMake(allocator, allocator);
        auto body = SharedPtr<Frame>::TryMake(allocator, allocator);
        REQUIRE(title && body);
        title.Value()->SetDesiredSize(TabTitleSize);
        REQUIRE(area.RegisterTab({id, title.Value(), body.Value()}));
    }

    // area의 탭 머리를 잡아 바탕화면 지점 drop에 놓는다(끄는 동안 프레임을 돌리지 않는다).
    void Drag(UiWindow& window, const DockManager& area, StringView id, IntVec2 drop) noexcept {
        const Element* header = area.TabHeader(id);
        REQUIRE(header);
        const Geometry& geometry = header->GetGeometry();
        const Vec2 from = geometry.render.Apply({geometry.size.x * 0.25f, geometry.size.y * 0.5f});
        auto client = window.NativeWindow().DesktopToClient(drop);
        REQUIRE(client);
        const Vec2 to(static_cast<float>(client.Value().x), static_cast<float>(client.Value().y));
        Application& app = window.App();
        (void)app.RoutePointer(
            {.type = PointerEventType::Down, .position = from, .button = input::MouseButton::Left});
        (void)app.RoutePointer({.type = PointerEventType::Move, .position = (from + to) * 0.5f});
        (void)app.RoutePointer({.type = PointerEventType::Move, .position = to});
        (void)app.RoutePointer(
            {.type = PointerEventType::Up, .position = to, .button = input::MouseButton::Left});
    }

    // 탭을 새 창에 띄우고 그 창을 MovedOrigin으로 옮긴다. 그 창의 영역을 돌려준다.
    DockManager* FloatMoved(DockHome& home, StringView id) noexcept {
        if (!docks->OpenTabInNewWindow(*home.window, id, TabWindowSize)) {
            return nullptr;
        }

        desktop.last->Place(MovedOrigin, MovedWidth, MovedHeight);
        return docks->FindTabArea(*home.window, id);
    }

    void CloseLast() noexcept {
        desktop.last->closeRequested = true;
        REQUIRE(windows.Step());
    }

    bool LastIsMoved() const noexcept {
        return desktop.last->IsPlacedAt(MovedOrigin, MovedWidth, MovedHeight);
    }

    Array<uint8> Save(const DockManager& area) noexcept {
        Array<uint8> bytes(allocator);
        CHECK(area.SaveLayout(TestLayoutVersion, bytes));
        return bytes;
    }

    usize Floating(const DockHome& home) const noexcept {
        return docks->FloatingWindowCount(*home.window);
    }

    usize WindowCount() noexcept {
        Array<UiWindow*> list(allocator);
        return windows.CollectWindows(list) ? list.Size() : 0;
    }

    static bool Registers(const DockManager& area, StringView id) noexcept {
        return area.FindTabInfo(id).HasValue();
    }

    SystemAllocator allocator;
    // 집 영역은 제품처럼 제어와 다른 할당자를 쓴다(편집기 모듈마다 자기 것이 있다).
    SystemAllocator homeAllocator;
    FakeDesktop desktop;
    NullUiRenderer renderer{allocator};
    VectorImageAtlas icons{allocator, renderer};
    UiWindowSet windows{allocator, renderer, {}, icons, {}};
    UniquePtr<DockWindowController> docks;
    // 첫 집이 주 창이다.
    DockHome first;
    DockHome second;
};

} // namespace

// 끌어낸 탭은 집 창이 owner인 창에 뜨고, 그 창을 닫으면 닫힌 채 집 등록으로 돌아온다. 자리가 없는
// 탭도 새 창에 열린다.
TEST(ToolElements_DockWindowTabReturnsHome) {
    WindowBench bench;
    DockHome& home = bench.second;
    bench.Drag(*home.window, *home.area, "Outliner", EmptyDesktop);
    REQUIRE(bench.Floating(home) == 1);
    CHECK(bench.Floating(bench.first) == 0);
    CHECK(bench.desktop.last->Owner() == home.native);
    CHECK(!WindowBench::Registers(*home.area, "Outliner"));
    CHECK(bench.docks->IsTabOpen(*home.window, "Outliner"));
    DockManager* area = bench.docks->FindTabArea(*home.window, "Outliner");
    REQUIRE(area != nullptr && area != home.area.Get());
    CHECK(area->IsOpen("Outliner") && area->IsFloatingWindow());
    REQUIRE(bench.windows.Step());

    bench.desktop.last->closeRequested = true;
    REQUIRE(bench.windows.Step());
    CHECK(bench.Floating(home) == 0 && bench.WindowCount() == 2);
    CHECK(WindowBench::Registers(*home.area, "Outliner") && !home.area->IsOpen("Outliner"));
    CHECK(!home.area->CanRestoreTab("Outliner"));

    // 마지막 탭을 닫아도 창이 닫힌다.
    REQUIRE(bench.docks->OpenTabInNewWindow(*home.window, "Clothing", TabWindowSize));
    REQUIRE(bench.Floating(home) == 1);
    auto closed = bench.docks->CloseTab(*home.window, "Clothing");
    CHECK(closed && closed.Value());
    REQUIRE(bench.windows.Step());
    CHECK(bench.Floating(home) == 0);
    CHECK(WindowBench::Registers(*home.area, "Clothing") && !home.area->IsOpen("Clothing"));
}

// 같은 id의 탭이 있는 집 둘은 서로의 탭을 보지 않는다.
TEST(ToolElements_DockWindowHomesDoNotMix) {
    WindowBench bench;
    REQUIRE(bench.docks->OpenTabInNewWindow(*bench.second.window, "Clothing", TabWindowSize));
    CHECK(bench.docks->IsTabOpen(*bench.second.window, "Clothing"));
    CHECK(!bench.docks->IsTabOpen(*bench.first.window, "Clothing"));
    CHECK(
        bench.docks->OpenTabInNewWindow(*bench.second.window, "Clothing", TabWindowSize).Error() ==
        ErrorCode::AlreadyExists);
    auto revealed = bench.docks->RevealTab(*bench.first.window, "Clothing");
    CHECK(revealed && !revealed.Value());

    REQUIRE(bench.docks->OpenTabInNewWindow(*bench.first.window, "Clothing", TabWindowSize));
    CHECK(bench.Floating(bench.first) == 1 && bench.Floating(bench.second) == 1);
    CHECK(bench.desktop.last->Owner() == bench.first.native);
    auto closed = bench.docks->CloseTab(*bench.first.window, "Clothing");
    CHECK(closed && closed.Value());
    REQUIRE(bench.windows.Step());
    CHECK(bench.Floating(bench.first) == 0 && bench.Floating(bench.second) == 1);

    // 떠 있는 창을 주어도 그 집이다.
    UiWindow* floating = bench.docks->FloatingWindow(*bench.second.window, 0);
    REQUIRE(floating != nullptr);
    CHECK(bench.docks->IsTabOpen(*floating, "Details"));
    CHECK(bench.docks->FindTabArea(*floating, "Details") == bench.second.area.Get());
    CHECK(bench.docks->FloatingWindow(*bench.second.window, 1) == nullptr);

    CHECK(bench.docks->OpenTabInNewWindow(*bench.first.window, "Missing", TabWindowSize).Error() ==
          ErrorCode::NotFound);
    CHECK(bench.docks->OpenTabInNewWindow(*bench.first.window, "Clothing", {0, 600}).Error() ==
          ErrorCode::InvalidArgument);
}

// 탭은 자기 집의 영역에만 놓인다: 다른 집 창 위에 놓으면 새 창이 되고, 떠 있는 창에서 집 창 위로
// 놓으면 집에 붙는다.
TEST(ToolElements_DockWindowDropsStayInsideTheHome) {
    WindowBench bench;
    DockHome& home = bench.second;
    const IntVec2 overFirst{FirstHome.x + 300, FirstHome.y + 200};
    bench.Drag(*home.window, *home.area, "Outliner", overFirst);
    REQUIRE(bench.Floating(home) == 1);
    CHECK(bench.first.area->RegisteredCount() == 3 && home.area->RegisteredCount() == 2);
    REQUIRE(bench.windows.Step());

    UiWindow* floating = bench.docks->FloatingWindow(*home.window, 0);
    DockManager* area = bench.docks->FindTabArea(*home.window, "Outliner");
    REQUIRE(floating != nullptr && area != nullptr);
    const IntVec2 overHome{SecondHome.x + 300, SecondHome.y + 200};
    bench.Drag(*floating, *area, "Outliner", overHome);
    CHECK(home.area->IsOpen("Outliner"));
    REQUIRE(bench.windows.Step());
    CHECK(bench.Floating(home) == 0 && bench.WindowCount() == 2);
}

// 가려진 영역(앞에 없는 문서 탭 안)에는 놓이지 않는다.
TEST(ToolElements_DockWindowSkipsHiddenAreas) {
    WindowBench bench;
    DockHome& home = bench.second;
    bench.Drag(*home.window, *home.area, "Outliner", EmptyDesktop);
    REQUIRE(bench.Floating(home) == 1);
    REQUIRE(bench.windows.Step());
    home.area->SetVisibility(Visibility::Hidden);
    UiWindow* floating = bench.docks->FloatingWindow(*home.window, 0);
    DockManager* area = bench.docks->FindTabArea(*home.window, "Outliner");
    REQUIRE(floating != nullptr && area != nullptr);
    const IntVec2 overHome{SecondHome.x + 300, SecondHome.y + 200};
    bench.Drag(*floating, *area, "Outliner", overHome);
    CHECK(!home.area->IsOpen("Outliner"));
    CHECK(bench.docks->IsTabOpen(*home.window, "Outliner"));

    // 새 창은 놓은 자리에 탭 머리가 온다. 옮기지 않으면 다음 끌기가 제자리라 끌기가 되지 않는다.
    bench.desktop.last->Place(MovedOrigin, MovedWidth, MovedHeight);
    home.area->SetVisibility(Visibility::Visible);
    REQUIRE(bench.windows.Step());
    floating = bench.docks->FloatingWindow(*home.window, 0);
    area = bench.docks->FindTabArea(*home.window, "Outliner");
    REQUIRE(floating != nullptr && area != nullptr);
    bench.Drag(*floating, *area, "Outliner", overHome);
    CHECK(home.area->IsOpen("Outliner"));
}

// 집 창이 빠지면 떠난 창이 먼저 빠진다. 제어를 먼저 부수어도 떠난 창이 owner보다 오래 남지 않는다.
TEST(ToolElements_DockWindowHomeTakesItsWindows) {
    WindowBench bench;
    REQUIRE(bench.docks->OpenTabInNewWindow(*bench.second.window, "Clothing", TabWindowSize));
    REQUIRE(bench.docks->OpenTabInNewWindow(*bench.first.window, "Clothing", TabWindowSize));
    REQUIRE(bench.WindowCount() == 4);
    bench.windows.Remove(*bench.second.window);
    CHECK(!bench.desktop.orphaned);
    CHECK(bench.WindowCount() == 2 && bench.Floating(bench.first) == 1);
    CHECK(WindowBench::Registers(*bench.second.area, "Clothing"));
    CHECK(!bench.second.area->IsOpen("Clothing"));
    REQUIRE(bench.windows.Step());

    bench.AddHome(bench.second, SecondHome);
    REQUIRE(bench.docks->OpenTabInNewWindow(*bench.second.window, "Clothing", TabWindowSize));
    bench.docks.Reset();
    CHECK(!bench.desktop.orphaned);
    CHECK(WindowBench::Registers(*bench.second.area, "Clothing"));
}

// 집 주인이 내용을 놓기 전에 부르는 닫기다: 탭은 바로 돌아오고 빈 창은 다음 Step에 빠진다.
TEST(ToolElements_DockWindowCloseFloatingWindows) {
    WindowBench bench;
    DockHome& home = bench.second;
    REQUIRE(bench.docks->OpenTabInNewWindow(*home.window, "Clothing", TabWindowSize));
    bench.Drag(*home.window, *home.area, "Outliner", EmptyDesktop);
    REQUIRE(bench.docks->OpenTabInNewWindow(*bench.first.window, "Clothing", TabWindowSize));
    REQUIRE(bench.Floating(home) == 2);
    bench.docks->CloseFloatingWindows(*home.window);
    CHECK(home.area->RegisteredCount() == 3);
    CHECK(!home.area->IsOpen("Clothing") && !home.area->IsOpen("Outliner"));
    CHECK(home.area->IsOpen("Details"));
    REQUIRE(bench.windows.Step());
    CHECK(bench.Floating(home) == 0 && bench.Floating(bench.first) == 1);
}

// 창을 만들지 못하면 탭은 있던 자리에 그대로 남는다.
TEST(ToolElements_DockWindowFailureKeepsTheTab) {
    WindowBench bench;
    bench.desktop.fail = ErrorCode::DependencyFailed;
    CHECK(bench.docks->OpenTabInNewWindow(*bench.first.window, "Clothing", TabWindowSize).Error() ==
          ErrorCode::DependencyFailed);
    CHECK(WindowBench::Registers(*bench.first.area, "Clothing"));
    CHECK(!bench.first.area->IsOpen("Clothing"));
    bench.Drag(*bench.first.window, *bench.first.area, "Outliner", EmptyDesktop);
    CHECK(bench.first.area->IsOpen("Outliner") && bench.WindowCount() == 2);
    bench.desktop.fail = ErrorCode::None;

    // 창 열림을 받은 쪽이 실패해도 창이 남지 않는다. 열린 탭은 열린 채다.
    DockHome third;
    int opened = 0;
    int* calls = &opened;
    bench.AddHome(third, {0, 1000},
                  DockWindowController::WindowOpened::CreateLambda([calls](UiWindow&) noexcept {
                      return ++*calls == 3 ? Result<void>::Success()
                                           : Result<void>::Failure(ErrorCode::OutOfMemory);
                  }));
    REQUIRE(bench.windows.Step());
    CHECK(bench.docks->OpenTabInNewWindow(*third.window, "Clothing", TabWindowSize).Error() ==
          ErrorCode::OutOfMemory);
    bench.Drag(*third.window, *third.area, "Outliner", EmptyDesktop);
    CHECK(opened == 2 && bench.WindowCount() == 3 && bench.Floating(third) == 0);
    CHECK(third.area->IsOpen("Outliner") && WindowBench::Registers(*third.area, "Clothing"));
    REQUIRE(bench.docks->OpenTabInNewWindow(*third.window, "Clothing", TabWindowSize));
    CHECK(opened == 3 && bench.Floating(third) == 1);
}

// 묶음의 탭 보이기 순서다(UE InvokeTab): 열린 탭은 앞으로, 닫힌 자리가 있으면 그 자리, 아니면 새
// 창이다. 띄운 창의 영역에 물어도 같다.
TEST(ToolElements_DockWindowInvokeTabOrder) {
    WindowBench bench;
    DockManager& home = *bench.first.area;
    CHECK(home.InvokeTab("Missing").Error() == ErrorCode::NotFound);
    REQUIRE(home.Dock("Outliner", "Details", DockSide::Center));
    REQUIRE(!home.IsActive("Details"));
    REQUIRE(home.InvokeTab("Details"));
    CHECK(home.IsActiveInGroup("Details") && home.IsOpenInGroup("Outliner"));
    CHECK(!home.IsActiveInGroup("Outliner"));

    REQUIRE(home.CloseTab("Outliner"));
    CHECK(!home.IsOpenInGroup("Outliner"));
    REQUIRE(home.InvokeTab("Outliner"));
    CHECK(home.IsOpen("Outliner") && bench.desktop.made == 0);

    // 자리가 없는 탭은 새 창이다. 다시 보이면 그 창이 앞으로 온다.
    REQUIRE(home.InvokeTab("Clothing"));
    REQUIRE(bench.Floating(bench.first) == 1);
    CHECK(home.IsOpenInGroup("Clothing") && home.IsActiveInGroup("Clothing"));
    FakeDockWindow& native = *bench.desktop.last;
    const int raised = native.raised;
    REQUIRE(home.InvokeTab("Clothing"));
    CHECK(native.raised == raised + 1 && bench.desktop.made == 1);
    CHECK(home.FlashInGroup("Clothing"));

    // 탭 둘을 띄운 창에서 하나만 닫으면 그 창에 되살아난다.
    DockManager* floating = bench.docks->FindTabArea(*bench.first.window, "Clothing");
    REQUIRE(floating != nullptr);
    REQUIRE(home.TransferTabTo("Outliner", *floating, "Clothing", DockSide::Right));
    REQUIRE(home.CloseInGroup("Clothing"));
    CHECK(home.CloseInGroup("Clothing").Error() == ErrorCode::NotFound);
    REQUIRE(bench.windows.Step());
    REQUIRE(bench.Floating(bench.first) == 1);
    CHECK(!home.IsOpenInGroup("Clothing") && !home.FlashInGroup("Clothing"));
    REQUIRE(home.InvokeTab("Clothing"));
    CHECK(floating->IsOpen("Clothing") && bench.desktop.made == 1);

    REQUIRE(floating->InvokeTab("Details"));
    CHECK(floating->IsActiveInGroup("Details") && home.IsActive("Details"));
}

// 코드가 탭을 보이는 길은 창을 앞으로 내거나 만들지 않고 서랍도 열지 않는다.
TEST(ToolElements_DockWindowShowInGroupKeepsWindows) {
    WindowBench bench;
    DockManager& home = *bench.first.area;
    CHECK(home.ShowInGroup("Missing").Error() == ErrorCode::NotFound);
    const auto shows = [&home](StringView id) noexcept {
        const Result<bool> shown = home.ShowInGroup(id);
        return shown && shown.Value();
    };
    // 자리가 없는 닫힌 탭은 새 창이 있어야 하므로 열지 않는다. 닫은 자리가 있으면 거기에 연다.
    CHECK(!shows("Clothing") && !home.IsOpenInGroup("Clothing") && bench.desktop.made == 0);
    REQUIRE(home.CloseTab("Outliner"));
    CHECK(shows("Outliner") && home.IsActive("Outliner"));

    // 떠 있는 창의 뒤 탭은 그 창 안에서만 앞으로 온다.
    REQUIRE(home.InvokeTab("Clothing"));
    DockManager* const floating = bench.docks->FindTabArea(*bench.first.window, "Clothing");
    REQUIRE(floating != nullptr);
    REQUIRE(home.TransferTabTo("Outliner", *floating, "Clothing", DockSide::Center));
    REQUIRE(floating->ActivateTab("Outliner"));
    const int raised = bench.desktop.last->raised;
    CHECK(shows("Clothing") && floating->IsActive("Clothing"));
    CHECK(bench.desktop.last->raised == raised && bench.desktop.made == 1);
}

// 떠 있는 창을 닫으면 치던 칸이 초점을 잃어 확정된다. 끝내기 요청에는 닫지 않는다: 주 창의 물음이
// 끝내기를 거둘 수 있다.
TEST(ToolElements_DockWindowClosingCommitsAndWaitsForQuit) {
    WindowBench bench;
    DockManager& home = *bench.second.area;
    auto title = SharedPtr<Frame>::TryMake(bench.allocator, bench.allocator);
    auto field = SharedPtr<FocusField>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(title && field);
    REQUIRE(home.RegisterTab({"Field", title.Value(), field.Value()}));
    REQUIRE(home.InvokeTab("Field"));
    REQUIRE(bench.windows.Step());
    UiWindow* const window = bench.docks->FloatingWindow(*bench.second.window, 0);
    REQUIRE(window != nullptr && window->App().SetFocus(0, field.Value()));
    REQUIRE(field.Value()->lost == 0);

    FakeDockWindow& native = *bench.desktop.last;
    bench.first.native->closeRequested = true;
    native.closeRequested = true;
    REQUIRE(bench.windows.Step());
    CHECK(bench.Floating(bench.second) == 1 && home.IsOpenInGroup("Field"));
    CHECK(!native.closeRequested && field.Value()->lost == 0);

    // 끝내기를 거둔 뒤에는 다시 닫힌다.
    bench.first.native->closeRequested = false;
    native.closeRequested = true;
    REQUIRE(bench.windows.Step());
    CHECK(bench.Floating(bench.second) == 0 && !home.IsOpenInGroup("Field"));
    CHECK(field.Value()->lost == 1);
}

namespace {

StringView LayoutText(const Array<uint8>& bytes) noexcept {
    return {reinterpret_cast<const char*>(bytes.Data()), bytes.Size()};
}

Result<void> RestoreText(DockManager& area, StringView text) noexcept {
    return area.RestoreLayout(TestLayoutVersion,
                              {reinterpret_cast<const uint8*>(text.Data()), text.ByteCount()});
}

} // namespace

// 닫은 창의 탭을 다시 부르면 그 창이 있던 자리에 같은 크기와 배치로 열린다(UE CollapsedDockAreas).
// 부른 탭만 열리고 함께 있던 탭은 그 창에 자리를 지킨다.
TEST(ToolElements_DockWindowReopensWhereItClosed) {
    WindowBench bench;
    DockHome& home = bench.second;
    DockManager* area = bench.FloatMoved(home, "Clothing");
    REQUIRE(area != nullptr);
    REQUIRE(home.area->TransferTabTo("Outliner", *area, "Clothing", DockSide::Right));
    bench.CloseLast();
    REQUIRE(bench.Floating(home) == 0 && bench.desktop.made == 1);
    CHECK(WindowBench::Registers(*home.area, "Clothing") && !home.area->IsOpen("Clothing"));
    CHECK(!home.area->KeepsPlace("Clothing") && !home.area->KeepsPlace("Outliner"));
    // 코드가 탭을 보이는 길은 창을 되살리지 않는다.
    auto shown = home.area->ShowInGroup("Outliner");
    CHECK(shown && !shown.Value() && bench.desktop.made == 1);

    REQUIRE(home.area->InvokeTab("Outliner"));
    REQUIRE(bench.Floating(home) == 1 && bench.desktop.made == 2);
    CHECK(bench.LastIsMoved() && bench.desktop.last->Owner() == home.native);
    area = bench.docks->FindTabArea(*home.window, "Outliner");
    REQUIRE(area != nullptr && area != home.area.Get());
    CHECK(area->IsOpen("Outliner") && !area->IsOpen("Clothing") && area->KeepsPlace("Clothing"));
    REQUIRE(home.area->InvokeTab("Clothing"));
    CHECK(area->IsOpen("Clothing") && bench.desktop.made == 2);
    REQUIRE(bench.windows.Step());
    const Element* const left = area->TabHeader("Clothing");
    const Element* const right = area->TabHeader("Outliner");
    REQUIRE(left != nullptr && right != nullptr);
    CHECK(left->GetGeometry().render.Apply({}).x < right->GetGeometry().render.Apply({}).x);

    // 최대화한 채 닫은 창은 최대화로 열린다. 마지막 탭을 닫아 닫힌 창도 자리를 지킨다.
    bench.desktop.last->maximized = true;
    REQUIRE(home.area->CloseInGroup("Clothing"));
    REQUIRE(home.area->CloseInGroup("Outliner"));
    REQUIRE(bench.windows.Step());
    REQUIRE(bench.Floating(home) == 0);
    REQUIRE(home.area->InvokeTab("Clothing"));
    CHECK(bench.desktop.made == 3 && bench.desktop.last->maximized && bench.LastIsMoved());
}

// 탭 하나는 기록 하나에만 있다: 마지막에 닫은 창이 그 탭의 창이고, 집 영역에 연 탭은 기록에서
// 빠진다.
TEST(ToolElements_DockWindowRecordsAreUnique) {
    WindowBench bench;
    DockHome& home = bench.first;
    DockManager* area = bench.FloatMoved(home, "Clothing");
    REQUIRE(area != nullptr);
    REQUIRE(home.area->TransferTabTo("Outliner", *area, "Clothing", DockSide::Right));
    bench.CloseLast();

    // 집에 연 탭은 창을 되살려도 집에 남는다.
    REQUIRE(home.area->OpenTab("Outliner"));
    REQUIRE(home.area->InvokeTab("Clothing"));
    area = bench.docks->FindTabArea(*home.window, "Clothing");
    REQUIRE(area != nullptr);
    CHECK(area->RegisteredCount() == 1 && home.area->IsOpen("Outliner") && bench.LastIsMoved());
    bench.CloseLast();
    // 집에서 닫은 탭은 집의 자리로 돌아온다.
    REQUIRE(home.area->CloseTab("Outliner"));
    REQUIRE(home.area->InvokeTab("Outliner"));
    CHECK(home.area->IsOpen("Outliner") && bench.Floating(home) == 0);

    // 다른 자리에 다시 띄웠다 닫으면 그 자리다.
    constexpr IntVec2 Later{1700, 900};
    REQUIRE(bench.docks->OpenTabInNewWindow(*home.window, "Clothing", TabWindowSize));
    CHECK(!bench.LastIsMoved());
    bench.desktop.last->Place(Later, MovedWidth, MovedHeight);
    bench.CloseLast();
    REQUIRE(home.area->InvokeTab("Clothing"));
    CHECK(bench.desktop.last->IsPlacedAt(Later, MovedWidth, MovedHeight));
}

// 집의 배치 문서에 떠 있는 창이 남는다. 되살린 창은 집 창이 화면에 보인 뒤에 열리고, 닫은 창은
// 닫힌 채 자리만 남는다.
TEST(ToolElements_DockWindowLayoutKeepsFloatingWindows) {
    WindowBench bench;
    DockHome& home = bench.second;
    const Array<uint8> plain = bench.Save(*home.area);
    CHECK(!LayoutText(plain).Contains("floating"));
    constexpr IntVec2 ClosedOrigin{1500, 1000};
    REQUIRE(bench.docks->OpenTabInNewWindow(*home.window, "Clothing", TabWindowSize));
    bench.desktop.last->Place(ClosedOrigin, MovedWidth, MovedHeight);
    bench.CloseLast();
    bench.Drag(*home.window, *home.area, "Outliner", EmptyDesktop);
    REQUIRE(bench.Floating(home) == 1);
    bench.desktop.last->Place(MovedOrigin, MovedWidth, MovedHeight);
    bench.desktop.last->maximized = true;
    const Array<uint8> saved = bench.Save(*home.area);
    CHECK(LayoutText(saved).Contains("floating"));
    // 떠 있는 창의 영역은 자기 배치만 쓴다.
    CHECK(!LayoutText(bench.Save(*bench.docks->FindTabArea(*home.window, "Outliner")))
               .Contains("floating"));

    // Run 끝의 창은 열린 모습으로 남는다.
    UiWindow* const floating = bench.docks->FloatingWindow(*home.window, 0);
    REQUIRE(floating != nullptr && bench.docks->OnWindowClosing(*floating, false));
    CHECK(home.area->RegisteredCount() == 3 && !home.area->IsOpen("Outliner"));
    {
        const Array<uint8> ended = bench.Save(*home.area);
        CHECK(LayoutText(ended).Contains("\"activeTab\": \"Outliner\""));
    }

    DockHome third;
    bench.AddHome(third, {0, 1000});
    third.native->shown = false;
    REQUIRE(third.area->RestoreLayout(TestLayoutVersion, saved.View()));
    CHECK(LayoutText(bench.Save(*third.area)) == LayoutText(saved));
    const int made = bench.desktop.made;
    REQUIRE(bench.windows.Step());
    CHECK(bench.Floating(third) == 0 && !third.area->IsOpen("Outliner"));
    third.native->shown = true;
    const int raised = third.native->raised;
    REQUIRE(bench.windows.Step());
    REQUIRE(bench.Floating(third) == 1);
    CHECK(third.area->IsOpenInGroup("Outliner") && !third.area->IsOpenInGroup("Clothing"));
    CHECK(third.native->raised == raised + 1);
    CHECK(LayoutText(bench.Save(*third.area)) == LayoutText(saved));
    REQUIRE(third.area->InvokeTab("Clothing"));
    CHECK(bench.desktop.last->IsPlacedAt(ClosedOrigin, MovedWidth, MovedHeight));
    CHECK(bench.desktop.last->Owner() == third.native);
    // 둘째 집도 Run 끝에 남은 창을 다시 열었다.
    CHECK(bench.desktop.made == made + 3 && bench.Floating(home) == 1);
}

// 저장하지 않는 탭만 있는 떠 있는 창은 배치에 없고, 집에서 그 탭의 등록을 없애면 창이
// 닫힌다(33.27절).
TEST(ToolElements_DockWindowTransientTabs) {
    WindowBench bench;
    DockHome& home = bench.second;
    bench.RegisterTab(*home.area, "Graph.1");
    REQUIRE(home.area->SetTabPersistent("Graph.1", false));
    const Array<uint8> plain = bench.Save(*home.area);
    REQUIRE(bench.docks->OpenTabInNewWindow(*home.window, "Graph.1", TabWindowSize));
    CHECK(LayoutText(bench.Save(*home.area)) == LayoutText(plain));
    DockManager* const area = home.area->FindAreaInGroup("Graph.1");
    CHECK(area != nullptr && area != home.area.Get() && area->IsOpen("Graph.1"));
    CHECK(home.area->FindAreaInGroup("Details") == home.area.Get());
    CHECK(home.area->FindAreaInGroup("Missing") == nullptr);

    REQUIRE(home.area->UnregisterInGroup("Graph.1"));
    REQUIRE(bench.windows.Step());
    CHECK(bench.Floating(home) == 0 && home.area->FindAreaInGroup("Graph.1") == nullptr);
    CHECK(home.area->UnregisterInGroup("Graph.1").Error() == ErrorCode::NotFound);

    // 사용자가 닫은 창의 탭은 닫힌 채 집으로 돌아오고, 창은 기록하지 않는다.
    bench.RegisterTab(*home.area, "Graph.2");
    REQUIRE(home.area->SetTabPersistent("Graph.2", false));
    REQUIRE(bench.docks->OpenTabInNewWindow(*home.window, "Graph.2", TabWindowSize));
    bench.CloseLast();
    CHECK(WindowBench::Registers(*home.area, "Graph.2") && !home.area->IsOpenInGroup("Graph.2"));
    CHECK(LayoutText(bench.Save(*home.area)) == LayoutText(plain));
    CHECK(home.area->UnregisterInGroup("Graph.2").IsOk());
}

// 등록하지 않은 탭의 창은 열지 않지만 다시 저장된다(UE InvalidDockAreas — 플러그인을 껐다 켠다).
TEST(ToolElements_DockWindowLayoutKeepsUnknownWindows) {
    WindowBench bench;
    DockHome& home = bench.first;
    bench.RegisterTab(*home.area, "Plugin");
    REQUIRE(bench.FloatMoved(home, "Plugin") != nullptr);
    const Array<uint8> saved = bench.Save(*home.area);
    const int made = bench.desktop.made;
    DockHome& other = bench.second;
    REQUIRE(other.area->RestoreLayout(TestLayoutVersion, saved.View()));
    REQUIRE(bench.windows.Step());
    CHECK(bench.Floating(other) == 0 && bench.desktop.made == made);
    CHECK(LayoutText(bench.Save(*other.area)) == LayoutText(saved));

    // 탭이 생기면 다음 프레임에 그 창이 열린다.
    bench.RegisterTab(*other.area, "Plugin");
    REQUIRE(bench.windows.Step());
    CHECK(bench.Floating(other) == 1 && other.area->IsOpenInGroup("Plugin"));
    CHECK(bench.LastIsMoved());
}

// 배치를 되살리면 떠 있는 창도 문서대로 바뀐다. 실패하면 떠 있던 창이 돌아온다.
TEST(ToolElements_DockWindowRestoreReplacesFloatingWindows) {
    WindowBench bench;
    DockHome& home = bench.second;
    const Array<uint8> plain = bench.Save(*home.area);
    REQUIRE(bench.FloatMoved(home, "Clothing") != nullptr);
    REQUIRE(bench.windows.Step());

    // 떠 있는 창 항목이 틀리면 아무것도 건드리지 않는다.
    constexpr StringView RootText = "{\"formatVersion\":3,\"layoutVersion\":5,\"root\":"
                                    "{\"type\":\"stack\",\"activeTab\":\"Details\","
                                    "\"tabs\":[\"Details\"]},\"floating\":";
    constexpr StringView TabRoot =
        "{\"type\":\"stack\",\"activeTab\":\"Clothing\",\"tabs\":[\"Clothing\"]}";
    constexpr StringView Broken[] = {
        "{}}",
        "[5]}",
        "[{\"width\":4,\"height\":9,\"maximized\":false,\"root\":{\"type\":\"stack\","
        "\"activeTab\":\"Clothing\",\"tabs\":[\"Clothing\"],\"closed\":{\"tab\":\"A\"}}}]}",
        "[{\"width\":4,\"height\":9,\"maximized\":false,\"root\":{\"type\":\"stack\","
        "\"activeTab\":\"Clothing\",\"tabs\":{\"0\":\"Clothing\"}}}]}",
        "[{\"width\":4,\"height\":9,\"maximized\":false,\"root\":null}]}",
        "[{\"x\":1,\"y\":1,\"width\":-4,\"height\":9,\"maximized\":false,\"root\":",
        "[{\"x\":1,\"y\":1,\"width\":1e30,\"height\":9,\"maximized\":false,\"root\":",
        "[{\"x\":1,\"width\":4,\"height\":9,\"maximized\":false,\"root\":",
        "[{\"x\":1,\"y\":5000000000,\"width\":4,\"height\":9,\"maximized\":false,\"root\":",
        "[{\"x\":1,\"y\":1,\"width\":4,\"height\":9,\"root\":",
    };
    for (const StringView broken : Broken) {
        StringBuilder<> text(bench.allocator);
        REQUIRE(text.TryAppend(RootText) && text.TryAppend(broken));
        if (broken.EndsWith(":")) {
            REQUIRE(text.TryAppend(TabRoot) && text.TryAppend("}]}"));
        }

        CHECK(RestoreText(*home.area, text.View()).Error() == ErrorCode::CorruptData);
    }

    CHECK(home.area->IsOpenInGroup("Clothing") && home.area->IsOpen("Outliner"));
    CHECK(bench.desktop.made == 1);

    // 집의 나무가 틀리면 거둔 창이 그 자리에 다시 열린다.
    CHECK(RestoreText(*home.area,
                      "{\"formatVersion\":3,\"layoutVersion\":5,\"root\":{\"type\":\"stack\","
                      "\"activeTab\":\"Details\",\"tabs\":[\"Details\",\"Details\"]}}")
              .Error() == ErrorCode::CorruptData);
    CHECK(home.area->IsOpen("Outliner"));
    REQUIRE(bench.windows.Step());
    CHECK(bench.Floating(home) == 1 && home.area->IsOpenInGroup("Clothing"));
    CHECK(bench.desktop.made == 2 && bench.LastIsMoved());

    // 떠 있는 창이 없는 문서(Reset Layout)는 창을 거두고 자리도 잊는다.
    REQUIRE(home.area->RestoreLayout(TestLayoutVersion, plain.View()));
    REQUIRE(bench.windows.Step());
    CHECK(bench.Floating(home) == 0 && !home.area->IsOpenInGroup("Clothing"));
    REQUIRE(home.area->InvokeTab("Clothing"));
    CHECK(bench.desktop.made == 3 && !bench.LastIsMoved());

    // 집과 떠 있는 창이 같은 탭을 적으면 집이 먼저다.
    StringBuilder<> doubled(bench.allocator);
    REQUIRE(doubled.TryAppend(RootText) &&
            doubled.TryAppend("[{\"width\":400,\"height\":300,\"maximized\":false,\"root\":"
                              "{\"type\":\"stack\",\"activeTab\":\"Details\",\"tabs\":"
                              "[\"Details\",\"Outliner\"]}}]}"));
    REQUIRE(RestoreText(*home.area, doubled.View()));
    REQUIRE(bench.windows.Step());
    REQUIRE(bench.Floating(home) == 1);
    CHECK(home.area->IsOpen("Details") && home.area->IsOpenInGroup("Outliner"));
    CHECK(!home.area->IsOpen("Outliner"));
}

// 창을 다시 만들지 못하면 탭은 집에 닫힌 채 남고, 다음에 부를 때 그 자리에 다시 시도한다.
// 프레임마다 다시 시도하지는 않는다.
TEST(ToolElements_DockWindowReopenFailureKeepsTheRecord) {
    WindowBench bench;
    DockHome& home = bench.first;
    REQUIRE(bench.FloatMoved(home, "Clothing") != nullptr);
    const Array<uint8> saved = bench.Save(*home.area);
    bench.CloseLast();
    bench.desktop.fail = ErrorCode::DependencyFailed;
    CHECK(home.area->InvokeTab("Clothing").Error() == ErrorCode::DependencyFailed);
    CHECK(WindowBench::Registers(*home.area, "Clothing") && !home.area->IsOpenInGroup("Clothing"));

    REQUIRE(home.area->RestoreLayout(TestLayoutVersion, saved.View()));
    REQUIRE(bench.windows.Step());
    CHECK(bench.Floating(home) == 0);
    bench.desktop.fail = ErrorCode::None;
    REQUIRE(bench.windows.Step());
    CHECK(bench.desktop.made == 1);
    REQUIRE(home.area->InvokeTab("Clothing"));
    CHECK(bench.desktop.made == 2 && bench.LastIsMoved());
}

// 저장한 문서에서도 탭 하나는 마지막에 있던 창의 것이다. 옛 창의 배치에는 그 탭이 남아 있다.
TEST(ToolElements_DockWindowSavedTabBelongsToTheLatestWindow) {
    WindowBench bench;
    DockHome& home = bench.second;
    DockManager* const area = bench.FloatMoved(home, "Clothing");
    REQUIRE(area != nullptr);
    REQUIRE(home.area->TransferTabTo("Outliner", *area, "Clothing", DockSide::Right));
    bench.CloseLast();
    constexpr IntVec2 Later{1700, 900};
    REQUIRE(bench.docks->OpenTabInNewWindow(*home.window, "Outliner", TabWindowSize));
    bench.desktop.last->Place(Later, MovedWidth, MovedHeight);
    // Run 끝까지 열려 있던 창이다: 주 창이 닫히면 남은 창을 그 모습으로 기록한다.
    bench.first.native->closeRequested = true;
    REQUIRE(bench.windows.Run());
    bench.first.native->closeRequested = false;
    const Array<uint8> opened = bench.Save(*home.area);

    DockHome third;
    bench.AddHome(third, {0, 1000});
    REQUIRE(third.area->RestoreLayout(TestLayoutVersion, opened.View()));
    REQUIRE(bench.windows.Step());
    REQUIRE(bench.Floating(third) == 1 && third.area->IsOpenInGroup("Outliner"));
    UiWindow* const floating = bench.docks->FloatingWindow(*third.window, 0);
    CHECK(static_cast<FakeDockWindow&>(floating->NativeWindow())
              .IsPlacedAt(Later, MovedWidth, MovedHeight));

    // 닫은 뒤에 저장해도 같다. 읽은 문서를 다시 저장해도 차례가 바뀌지 않는다.
    static_cast<FakeDockWindow&>(floating->NativeWindow()).closeRequested = true;
    REQUIRE(bench.windows.Step());
    Array<uint8> closed = bench.Save(*third.area);
    for (int pass = 0; pass < 2; ++pass) {
        REQUIRE(third.area->RestoreLayout(TestLayoutVersion, closed.View()));
        closed = bench.Save(*third.area);
    }

    REQUIRE(third.area->InvokeTab("Outliner"));
    CHECK(bench.desktop.last->IsPlacedAt(Later, MovedWidth, MovedHeight));
    REQUIRE(third.area->InvokeTab("Clothing"));
    CHECK(bench.LastIsMoved() && bench.Floating(third) == 2);
}

// 열려 있던 탭을 모두 모르는 창도 아는 닫힌 탭을 부르면 그 자리에 열리고, 함께 있던 탭은 자리를
// 지킨다. 그 창을 비운 뒤 저장한 배치도 되살아난다.
TEST(ToolElements_DockWindowReopensWithoutItsOpenTab) {
    WindowBench bench;
    DockHome& home = bench.first;
    bench.RegisterTab(*home.area, "Plugin");
    DockManager* area = bench.FloatMoved(home, "Plugin");
    REQUIRE(area != nullptr);
    REQUIRE(home.area->TransferTabTo("Clothing", *area));
    REQUIRE(area->Dock("Clothing", "Plugin", DockSide::Right));
    REQUIRE(home.area->TransferTabTo("Outliner", *area, "Plugin", DockSide::Bottom));
    REQUIRE(home.area->CloseInGroup("Clothing"));
    REQUIRE(home.area->CloseInGroup("Outliner"));
    const Array<uint8> saved = bench.Save(*home.area);

    DockHome& other = bench.second;
    REQUIRE(other.area->RestoreLayout(TestLayoutVersion, saved.View()));
    REQUIRE(bench.windows.Step());
    REQUIRE(bench.Floating(other) == 0);
    REQUIRE(other.area->InvokeTab("Clothing"));
    CHECK(bench.Floating(other) == 1 && bench.LastIsMoved());
    area = bench.docks->FindTabArea(*other.window, "Clothing");
    REQUIRE(area != nullptr && area != other.area.Get());
    CHECK(area->IsOpen("Clothing") && !area->IsOpen("Outliner") && area->KeepsPlace("Outliner"));

    REQUIRE(area->TransferTabTo("Clothing", *other.area, "Details", DockSide::Right));
    REQUIRE(bench.windows.Step());
    REQUIRE(bench.Floating(other) == 0);
    const Array<uint8> emptied = bench.Save(*other.area);
    REQUIRE(other.area->RestoreLayout(TestLayoutVersion, emptied.View()));
    CHECK(other.area->IsOpen("Clothing"));
    REQUIRE(other.area->InvokeTab("Outliner"));
    CHECK(bench.Floating(other) == 1 && bench.LastIsMoved());
}

// 배치를 되살리지 못해 부른 탭만 연 창은 나머지 탭의 자리를 모른다. 비운 뒤에는 기록하지 않아
// 저장한 배치가 깨지지 않는다.
TEST(ToolElements_DockWindowWithoutPlacesIsNotRecorded) {
    WindowBench bench;
    DockHome& home = bench.first;
    bool fails = false;
    REQUIRE(home.area->RegisterSpawner(
        "Broken", Invariant("Broken"), {}, DockRole::Panel, true, true,
        DockTabSpawner::CreateLambda([&bench,
                                      &fails](Allocator& owner) noexcept -> Result<DockTabViews> {
            auto header = SharedPtr<Frame>::TryMake(owner, bench.allocator);
            auto content = SharedPtr<Frame>::TryMake(owner, bench.allocator);
            if (fails || !header || !content) {
                return Result<DockTabViews>::Failure(ErrorCode::DependencyFailed);
            }

            header.Value()->SetDesiredSize(TabTitleSize);
            return Result<DockTabViews>::Success({.header = SharedPtr<Element>(header.Value()),
                                                  .content = SharedPtr<Element>(content.Value())});
        })));
    DockManager* area = bench.FloatMoved(home, "Clothing");
    REQUIRE(area != nullptr);
    REQUIRE(home.area->TransferTabTo("Broken", *area));
    REQUIRE(area->Dock("Broken", "Clothing", DockSide::Right));
    const Array<uint8> saved = bench.Save(*home.area);
    REQUIRE(home.area->RestoreLayout(TestLayoutVersion, saved.View()));
    fails = true;
    REQUIRE(bench.windows.Step());
    CHECK(bench.Floating(home) == 0);

    REQUIRE(home.area->InvokeTab("Clothing"));
    REQUIRE(bench.Floating(home) == 1);
    CHECK(bench.LastIsMoved());
    area = bench.docks->FindTabArea(*home.window, "Clothing");
    REQUIRE(area != nullptr && area != home.area.Get());
    CHECK(area->IsOpen("Clothing") && !area->KeepsPlace("Broken"));
    REQUIRE(area->TransferTabTo("Clothing", *home.area, "Details", DockSide::Right));
    CHECK(!LayoutText(bench.Save(*home.area)).Contains("floating"));
    REQUIRE(bench.windows.Step());
    CHECK(bench.Floating(home) == 0 && WindowBench::Registers(*home.area, "Broken"));
    const Array<uint8> emptied = bench.Save(*home.area);
    CHECK(!LayoutText(emptied).Contains("floating"));
    REQUIRE(home.area->RestoreLayout(TestLayoutVersion, emptied.View()));
}

// 되살릴 창은 모달이 떠 있는 동안 기다리고, 창을 숨기는 실행은 집 창이 보이기를 기다리지 않는다.
// 아직 열지 않은 창은 집의 떠 있는 창을 모두 닫을 때 함께 잊는다.
TEST(ToolElements_DockWindowRestoreWaits) {
    WindowBench bench;
    DockHome& home = bench.second;
    REQUIRE(bench.FloatMoved(home, "Clothing") != nullptr);
    const Array<uint8> saved = bench.Save(*home.area);
    bench.windows.SetWindowFactory(UiWindowSet::WindowFactory::CreateLambda(
        [&bench](const platform::WindowDesc& desc) noexcept -> Result<UniquePtr<platform::Window>> {
            auto window = UniquePtr<FakeDockWindow>::TryMake(
                bench.allocator, bench.desktop, EmptyDesktop, desc.width, desc.height, desc.owner);
            return window ? Result<UniquePtr<platform::Window>>::Success(
                                UniquePtr<platform::Window>(Move(window.Value())))
                          : Result<UniquePtr<platform::Window>>::Failure(window.Error());
        }));
    auto question = SharedPtr<Frame>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(question);
    auto modal = bench.windows.AddModalWindow({.title = Invariant("Ask"), .size = {200, 120}},
                                              question.Value(), *bench.first.window);
    REQUIRE(modal);
    REQUIRE(home.area->RestoreLayout(TestLayoutVersion, saved.View()));
    REQUIRE(bench.windows.Step());
    CHECK(bench.Floating(home) == 0 && !home.area->IsOpenInGroup("Clothing"));
    REQUIRE(bench.windows.CloseModalWindow(modal.Value()));
    REQUIRE(bench.windows.Step());
    REQUIRE(bench.windows.Step());
    CHECK(bench.Floating(home) == 1 && home.area->IsOpenInGroup("Clothing"));

    const int made = bench.desktop.made;
    home.native->shown = false;
    REQUIRE(home.area->RestoreLayout(TestLayoutVersion, saved.View()));
    REQUIRE(bench.windows.Step());
    CHECK(bench.Floating(home) == 0);
    bench.windows.SetWindowsHidden(true);
    REQUIRE(bench.windows.Step());
    CHECK(bench.Floating(home) == 1 && bench.desktop.made == made + 1);
    bench.windows.SetWindowsHidden(false);

    REQUIRE(home.area->RestoreLayout(TestLayoutVersion, saved.View()));
    bench.docks->CloseFloatingWindows(*home.window);
    home.native->shown = true;
    REQUIRE(bench.windows.Step());
    CHECK(bench.Floating(home) == 0 && bench.desktop.made == made + 1);
    CHECK(WindowBench::Registers(*home.area, "Clothing"));
}

// 탭 id가 같은 집 둘의 기록은 섞이지 않는다: 저마다 자기 창의 자리를 저장하고 되살린다.
TEST(ToolElements_DockWindowRecordsStayInTheirHome) {
    WindowBench bench;
    constexpr IntVec2 Later{1700, 900};
    REQUIRE(bench.FloatMoved(bench.first, "Clothing") != nullptr);
    bench.CloseLast();
    CHECK(!LayoutText(bench.Save(*bench.second.area)).Contains("floating"));
    REQUIRE(bench.docks->OpenTabInNewWindow(*bench.second.window, "Clothing", TabWindowSize));
    CHECK(!bench.LastIsMoved());
    bench.desktop.last->Place(Later, MovedWidth, MovedHeight);
    bench.CloseLast();

    // 한 집의 배치를 되살려도 다른 집의 기록은 그대로다.
    const Array<uint8> saved = bench.Save(*bench.second.area);
    REQUIRE(bench.second.area->RestoreLayout(TestLayoutVersion, saved.View()));
    REQUIRE(bench.first.area->InvokeTab("Clothing"));
    CHECK(bench.LastIsMoved() && bench.desktop.last->Owner() == bench.first.native);
    REQUIRE(bench.second.area->InvokeTab("Clothing"));
    CHECK(bench.desktop.last->IsPlacedAt(Later, MovedWidth, MovedHeight));
    CHECK(bench.desktop.last->Owner() == bench.second.native);
}

// 떠 있는 창에서 사이드바에 접은 탭도 접힌 채 돌아온다. 배치를 되살리며 창을 거둘 때는 치던 값을
// 먼저 확정한다.
TEST(ToolElements_DockWindowRestoreKeepsFoldedTabs) {
    WindowBench bench;
    DockHome& home = bench.first;
    auto title = SharedPtr<Frame>::TryMake(bench.allocator, bench.allocator);
    auto field = SharedPtr<FocusField>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(title && field);
    title.Value()->SetDesiredSize(TabTitleSize);
    REQUIRE(home.area->RegisterTab({"Field", title.Value(), field.Value()}));
    // 접은 탭의 단추는 글자를 그린다. 떠난 창은 집의 셰이퍼를 쓴다.
    auto shaper =
        SharedPtr<ui::test::ToolElementsTestShaper>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(shaper);
    home.area->SetTextShaper(shaper.Value());
    DockManager* area = bench.FloatMoved(home, "Field");
    REQUIRE(area != nullptr);
    REQUIRE(home.area->TransferTabTo("Outliner", *area, "Field", DockSide::Right));
    REQUIRE(bench.windows.Step());
    REQUIRE(area->DockToSidebar("Outliner"));
    const DockSidebarSide side = area->SidebarSide("Outliner");
    REQUIRE(side != DockSidebarSide::None);
    const Array<uint8> saved = bench.Save(*home.area);
    UiWindow* const floating = bench.docks->FloatingWindow(*home.window, 0);
    REQUIRE(floating != nullptr && floating->App().SetFocus(0, field.Value()));
    REQUIRE(field.Value()->lost == 0);

    REQUIRE(home.area->RestoreLayout(TestLayoutVersion, saved.View()));
    CHECK(field.Value()->lost == 1);
    REQUIRE(bench.windows.Step());
    REQUIRE(bench.Floating(home) == 1);
    CHECK(bench.LastIsMoved());
    area = bench.docks->FindTabArea(*home.window, "Outliner");
    REQUIRE(area != nullptr && area != home.area.Get());
    CHECK(area->IsOpen("Field") && area->SidebarSide("Outliner") == side);
    CHECK(LayoutText(bench.Save(*home.area)) == LayoutText(saved));
}

} // namespace dock_window_controller_tests_file

} // namespace rocks::ui
