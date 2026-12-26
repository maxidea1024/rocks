#pragma once

#include "TryoutWindowPlacement.h"

#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/Tryout/TryoutPlaySettings.h>
#include <EditorFramework/Shell/TryoutViewports.h>
#include <Localization/Text.h>
#include <PlatformWindow/Window.h>

namespace rocks::ui {

class CommandList;
class Frame;
class UiWindow;
class UiWindowSet;

} // namespace rocks::ui

namespace rocks::editor {

// 새 창에서 Play할 때의 게임 창이다(Docs/Design/RocksStrata 53.5c절 — UE PlayLevel.cpp
// GeneratePIEViewportWindow). 게임 화면만 든 창 하나를 열고, 자기 TryoutViewports의 자리가 되어
// 게임 화면을 받는다. 셸 Tryout이 하나를 쥐고 세션마다 열고 닫는다.
//
// 사용 예(셸 Tryout):
//   if (auto opened = window.Open(windows, args); !opened) { ... }
//   screenArgs.viewports = &window.Viewports();   // 게임 화면이 이 창에 선다
//   window.Tick();                                // 셸 프레임마다 — 크기를 맞추고 보인다
//   if (Optional<TryoutWindowPlacement> last = window.Close()) { preferences.StoreWindow(*last); }
//
// 창은 숨긴 채 만들고, 한 번 배치해 게임 화면의 크기를 맞춘 뒤 그린 다음에 보인다. Close는 게임
// 화면을 떼고 닫을 표시만 한다. 창은 그 바퀴 끝에 집합이 뺀다(창의 입력을 처리하는 중에도 부를 수
// 있다).
//
// 수명: 창 집합은 창이 빠질 때까지 산다(먼저 부수면 Detach를 부른다). UI 스레드 전용이다.
class TryoutGameWindow final : private TryoutViewportSlot {
public:
    // OS 창을 만드는 함수다(시험이 가짜 창을 준다).
    using WindowMaker =
        Delegate<Result<UniquePtr<platform::Window>>(Allocator&, const platform::WindowDesc&)>;

    struct Args {
        // 크기와 자리, 늘 위에 두기를 읽는다. 두 번째 플레이어부터는 셸이 그 플레이어의 크기와
        // 기억한 자리를 넣는다.
        TryoutPlaySettings settings{};
        // 자리를 모르면 가운데가 아니라 previous의 오른쪽에 놓는다(PlaceNextTryoutWindow).
        bool besidePrevious = false;
        Optional<TryoutWindowPlacement> previous{};
        Text title{};
        // 창 단위 명령이다(PlayWorld — 창이 앞에 있어도 Stop과 Pause의 단축키가 듣는다). 비면 없음.
        SharedPtr<ui::CommandList> commands{};
    };

    explicit TryoutGameWindow(Allocator& allocator) noexcept;
    ~TryoutGameWindow() noexcept;

    TryoutGameWindow(const TryoutGameWindow&) = delete;
    TryoutGameWindow& operator=(const TryoutGameWindow&) = delete;

    void SetWindowMaker(WindowMaker&& maker) noexcept {
        maker_ = Move(maker);
    }

    // windows에 창을 더한다. 집합의 프레임 갱신에서 부른다. 닫는 중인 앞 창이 남았으면 먼저 뺀다.
    // 오류: 이미 열림 AlreadyExists, 집합에 주 창이 없음 NotReady, 창·요소를 만들지 못함.
    Result<void> Open(ui::UiWindowSet& windows, const Args& args) noexcept;

    // 게임 화면을 떼고 창을 닫기 시작한다(열리지 않았으면 무동작). 창의 마지막 크기와 자리를
    // 돌려준다. 최소화하거나 최대화한 창, 한 번도 배치하지 않은 창은 빈 값이다.
    Optional<TryoutWindowPlacement> Close() noexcept;

    // 남은 창을 바로 뺀다(집합을 떼거나 부수기 전).
    void Detach() noexcept;

    // 크기를 맞추고, 그린 창을 보인다. 집합의 프레임 갱신에서 부른다.
    void Tick() noexcept;

    // 게임 화면을 받는 자리다. 창이 없으면 자리도 없다.
    TryoutViewports& Viewports() noexcept {
        return viewports_;
    }

    bool IsOpen() const noexcept {
        return window_ != nullptr && !closing_;
    }

    // 열려 있거나 닫는 중인 창이다(없으면 null).
    ui::UiWindow* Window() const noexcept {
        return window_;
    }

    // 청한 게임 화면 크기다(물리 픽셀 — self-test·시험).
    IntVec2 RequestedSize() const noexcept {
        return wanted_;
    }

    // 청한 크기와 자리다. 열지 않았거나 OS가 자리를 정했으면 빈 값이다.
    Optional<TryoutWindowPlacement> RequestedPlacement() const noexcept {
        return IsOpen() && wantedPosition_ ? Optional<TryoutWindowPlacement>(TryoutWindowPlacement{
                                                 .size = wanted_, .position = *wantedPosition_})
                                           : Optional<TryoutWindowPlacement>();
    }

    // 마지막으로 연 창에 청한 자리다. 창을 닫은 뒤에도 남는다.
    const Optional<IntVec2>& WantedPosition() const noexcept {
        return wantedPosition_;
    }

    // 창을 보였는지다.
    bool IsShown() const noexcept {
        return IsOpen() && stage_ != Stage::Fitting;
    }

    // 집합 listener가 넘긴다.
    bool ShouldClose(const ui::UiWindow& window) const noexcept {
        return closing_ && window_ == &window;
    }

    void OnRemoved(const ui::UiWindow& window) noexcept;

private:
    // 창을 맞추고 보이는 차례다.
    enum class Stage : uint8 {
        // 배치를 보고 자리와 크기를 맞춘다. 맞은 배치를 그린 다음 바퀴에 보인다.
        Fitting,
        // 보인 다음 바퀴다. 숨어 있던 창은 배율이 바뀐 것을 보일 때에야 알 수 있다.
        Settling,
        Shown
    };

    Result<void> ShowTryoutView(const SharedPtr<ui::Element>& view,
                                const SharedPtr<ui::Element>& toolBarHint) noexcept override;
    void HideTryoutView() noexcept override;

    Result<UniquePtr<platform::Window>> MakeWindow(const Args& args) noexcept;
    // 게임 화면 칸의 크기다(물리 픽셀 — 배치 전이면 0).
    IntVec2 ContentPixels() const noexcept;
    // client 원점에서 게임 화면 칸까지다(물리 픽셀).
    IntVec2 ContentOffset() const noexcept;
    // 게임 화면 칸을 청한 자리와 크기로 옮긴다. 이미 맞으면 거짓이다.
    bool FitContent() noexcept;

    Allocator& allocator_;
    TryoutViewports viewports_;
    WindowMaker maker_;
    ui::UiWindowSet* windows_ = nullptr;
    ui::UiWindow* window_ = nullptr;
    SharedPtr<ui::Frame> content_;
    SharedPtr<ui::Element> view_;
    SharedPtr<ui::CommandList> commands_;
    // 청한 게임 화면의 크기와 자리다(물리 픽셀, 자리는 바탕 화면). 자리가 없으면 OS가 놓은 자리에
    // 둔다.
    IntVec2 wanted_{};
    Optional<IntVec2> wantedPosition_;
    Stage stage_ = Stage::Fitting;
    uint32 fits_ = 0;
    // 맞춘 배치의 창 배율이다.
    float fittedScale_ = 1.0f;
    bool closing_ = false;
};

} // namespace rocks::editor
