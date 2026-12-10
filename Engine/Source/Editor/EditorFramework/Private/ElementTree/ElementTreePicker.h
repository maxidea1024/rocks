#pragma once

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>

namespace rocks::ui {
class Element;
class UiWindow;
class UiWindowSet;
struct InputPreview;
} // namespace rocks::ui

namespace rocks::editor {

// Element Tree 고르기 상태다(Docs/Design/RocksStrata 28장 28.5절 8 — UE Widget Reflector "Pick
// Hit-Testable Widgets"). Start가 그때 셸 창마다 Application 입력 전처리기(UiToolkit 44.2절)를
// 단다. 포인터 Move는 그 창 HitTest 요소를 onHover로 넘기고 지나가게 둔다. Down은 그 요소를
// onPick으로 넘기고 소비한 뒤 그 포인터의 Up(또는 Cancel)까지 기다려 소비하고 전처리기를 뗀다. 키는
// 모두 소비하고 Esc KeyDown은 고르기를 끝낸다(onStop). 휠은 지나간다.
//
// 사용 예:
//   ElementTreePicker picker(allocator, windows);
//   picker.SetCallbacks({.onHover = ..., .onPick = ..., .onStop = ...});
//   if (auto started = picker.Start(); !started) { Log::Warning(...); }
//
// 수명: windows는 이 객체보다 오래 산다. 콜백은 전처리기 안(라우팅 중)에서 불린다 — 거기서 Stop은
// 불러도 되지만 Start는 그 창 등록이 Busy로 실패한다. 소멸자가 Stop한다. UI 스레드에서만 쓴다.
class ElementTreePicker final {
public:
    // 창과 그 창의 HitTest 요소(없으면 nullptr — 요소는 이 호출 동안만 쓴다)다.
    using ElementHandler = Delegate<void(ui::UiWindow&, ui::Element*)>;

    struct Callbacks {
        ElementHandler onHover;
        ElementHandler onPick;
        // Esc 또는 Stop으로 고르기가 끝났다(고름으로 끝나면 부르지 않는다).
        Delegate<void()> onStop;
    };

    ElementTreePicker(Allocator& allocator, ui::UiWindowSet& windows) noexcept;
    ~ElementTreePicker() noexcept;

    ElementTreePicker(const ElementTreePicker&) = delete;
    ElementTreePicker& operator=(const ElementTreePicker&) = delete;

    void SetCallbacks(Callbacks&& callbacks) noexcept;

    // 고르기를 시작한다(이미 고르기·놓음 대기 중이면 먼저 뗀다). 오류: 창 목록·전처리기 등록
    // 실패(이미 단 것은 뗀다 — 고르기 아님).
    Result<void> Start() noexcept;
    // 고르기를 끝내고 전처리기를 뗀다(고르기 중이었으면 onStop). 고르기가 아니면 아무 일 없다.
    void Stop() noexcept;

    // 고르기 중이다(고른 뒤 놓음을 기다리는 동안은 아니다).
    bool IsPicking() const noexcept {
        return state_ == State::Picking;
    }

    // 전처리기를 단 창 수다(self-test — 놓음 대기 중에도 남아 있다).
    usize HookCount() const noexcept {
        return hooks_.Size();
    }

private:
    enum class State : uint8 {
        Idle,
        Picking,
        // 고른 Down의 Up을 기다린다(그 Up을 소비하고 뗀다).
        Releasing
    };

    struct Hook {
        ui::UiWindow* window = nullptr;
        uint64 id = 0;
    };

    bool Preview(ui::UiWindow& window, const ui::InputPreview& input) noexcept;
    // 다시 모은 창 목록에 남은 창에서만 전처리기를 뗀다.
    void RemoveHooks() noexcept;

    ui::UiWindowSet& windows_;
    Callbacks callbacks_;
    Array<Hook> hooks_;
    // 창 목록 자리다(다시 모을 때 용량을 다시 쓴다 — 떼기가 할당 실패로 막히지 않게).
    Array<ui::UiWindow*> live_;
    State state_ = State::Idle;
    // 고른 Down의 창·포인터다(Releasing).
    const ui::UiWindow* pressedWindow_ = nullptr;
    uint32 pressedPointer_ = 0;
};

} // namespace rocks::editor
