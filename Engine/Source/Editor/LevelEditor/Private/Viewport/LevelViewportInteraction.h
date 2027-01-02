#pragma once

#include <Base/Types.h>
#include <Core/Delegate.h>
#include <Core/Optional.h>
#include <EditorViewport/EditorViewportInteraction.h>
#include <EditorViewport/Modes/EditorPickedItem.h>
#include <EditorViewport/EditorViewportKey.h>
#include <Input/InputTypes.h>

namespace rocks::ui {

class CommandList;
struct KeyChord;

} // namespace rocks::ui

namespace rocks::editor {

class EditorMode;
class EditorModeManager;
class EditorViewportSnapKeys;
class EditorViewportView;
class LevelViewportGizmo;

// 레벨 viewport의 합성 입력 hook이다(Docs/Design/RocksStrata 42.9절 2 — viewport 슬롯이 하나라
// 묶는다). 입력을 줄 순서와 주인을 정한다(51장 51.5절):
//
// - 키: Tryout 키는 받지 않는다 → 모드 OnKey → 모드 명령 목록 → 스냅 키(42.11절 4). 받지 않은 키는
//   비행 조작과 패널 명령으로 간다. 스냅 키는 gizmo를 끄는 동안에도 받는다.
// - 누름: 모드 → gizmo. 모드가 자기 gizmo 대상을 주면 gizmo → 모드.
// - 클릭·사각형: 모드 → 처리기(패널의 picking).
// - 누름과 키를 받은 쪽만 그 뒤의 끌기·뗌·되풀이를 받는다. 모드가 바뀌면 실제로 뗄 때까지
//   아무에게도 주지 않는다. gizmo를 끄는 동안 모드는 키를 받지 않는다(쥔 키의 되풀이도).
//   선택을 끄는 중에 새로 누른 Alt는 gizmo가 받는다(61장 — 그 자리에 사본을 남긴다).
// - 모드가 편집할 수 없게 되면(Tryout 시작) 모드의 gizmo 대상을 끄던 것은 되돌린다.
//
// 사용 예(레벨 viewport 패널):
//   interaction_ = UniquePtr<LevelViewportInteraction>::TryMake(allocator, *viewport_, *gizmo_,
//                                                               args_.modes);
//   interaction_->SetOnClick(...);
//   viewport_->SetInteraction(interaction_.Get());
//
// 수명: 뷰·gizmo·모드 관리자는 이 객체보다 오래 산다. 셸 UI 스레드 전용이다.
class LevelViewportInteraction final : public EditorViewportInteraction {
public:
    using ClickHandler = Delegate<void(const EditorViewportClick&)>;
    using MarqueeHandler = Delegate<void(const EditorViewportMarquee&)>;
    // 모드가 양보할 키인지다(Tryout 중 Play World 키).
    using YieldQuery = Delegate<bool(const ui::KeyChord&)>;
    // 모드에 입력을 준 뒤다. redraw는 모드가 누름이나 키를 받았는지다.
    using ModeInputHandler = Delegate<void(bool redraw)>;

    // modes가 null이면 편집 모드가 없는 viewport다.
    LevelViewportInteraction(EditorViewportView& view, LevelViewportGizmo& gizmo,
                             EditorModeManager* modes) noexcept
        : view_(view), gizmo_(gizmo), modes_(modes) {
    }

    void SetOnClick(ClickHandler&& handler) noexcept;
    void SetOnMarquee(MarqueeHandler&& handler) noexcept;
    void SetYieldQuery(YieldQuery&& query) noexcept;
    void SetOnModeInput(ModeInputHandler&& handler) noexcept;
    // 누르고 있는 스냅 키다. commands는 단축키를 찾을 viewport 명령 목록이다. 둘 다 이 객체보다
    // 오래 산다. 부르지 않으면 스냅 키가 없다.
    void SetSnapKeys(EditorViewportSnapKeys& keys, const ui::CommandList& commands) noexcept;

    // 활성 모드 mode(Selection이면 null)가 곧 끝난다: 모드가 쥔 누름·키·hover와 gizmo 끌기를
    // 끝낸다. 그 단추와 키를 실제로 뗄 때까지 끌기와 뗌을 버린다.
    void EndMode(EditorMode* mode) noexcept;
    // 활성 모드를 건너뛴다(조종을 놓은 화면 — 54장 STD396). 켜면 모드가 쥔 것을 EndMode와 같이
    // 끝내고, 그동안 모드가 없는 viewport와 같다. 그동안의 EndMode는 아무 일도 하지 않는다.
    void SkipModes(bool skips) noexcept;
    // 마지막 포인터 자리를 새 모드와 gizmo에 다시 준다(마우스를 움직이지 않고 모드를 바꿈).
    void RefreshHover() noexcept;

    // 모드의 gizmo 대상을 끄는 중에 편집이 막혔으면(EditorModeManager::Block) 되돌리고, 단추를 뗄
    // 때까지 버린다. 패널이 OnUpdateRequested에서 부른다.
    void DropBlockedDrag() noexcept;

    bool OnKey(const EditorViewportKey& key) noexcept override;
    bool OnPress(const EditorViewportPointer& pointer) noexcept override;
    void OnDrag(const EditorViewportPointer& pointer) noexcept override;
    void OnRelease(const EditorViewportPointer& pointer) noexcept override;
    void OnPressLost() noexcept override;
    bool OnWheel(const EditorViewportPointer& pointer, float notches) noexcept override;
    void OnHover(const Optional<EditorViewportPointer>& pointer) noexcept override;
    Optional<input::MouseCursor>
    Cursor(const EditorViewportPointer& pointer) const noexcept override;
    void OnClick(const EditorViewportClick& click) noexcept override;
    void OnMarquee(const EditorViewportMarquee& marquee) noexcept override;

    // OnClick에서 모드가 받지 않은 click에 맞은 것을 모드에 묻는다(빈 곳이면 비었다). 모드가
    // 받았으면 참이다. 모드가 없으면 거짓이다.
    bool OnPicked(const EditorViewportClick& click, const EditorPickedItem& item) noexcept;
    void OnViewFocusLost() noexcept override;
    Optional<EditorViewportGizmoMode> GizmoMode() const noexcept override;

private:
    // 누름의 주인이다.
    enum class PressOwner : uint8 {
        None,
        Mode,
        Gizmo,
        // 받은 쪽이 끝났다. 뗄 때까지 버린다.
        Dropped
    };

    // 키의 주인이다.
    enum class KeyOwner : uint8 {
        None,
        // 모드의 OnKey다.
        Mode,
        // 모드의 명령 목록이다.
        Command,
        Snap,
        Dropped
    };

    struct HeldKey {
        KeyOwner owner = KeyOwner::None;
        uint32 user = 0;
    };

    // 활성 모드(없으면 null)로 call을 부른다. 그 안의 모드 전환은 call이 끝난 뒤에 한다.
    template <typename Call>
    void WithMode(const Call& call) noexcept;
    // 활성 모드가 자기 gizmo 대상을 주는지다.
    bool HasModeTarget() const noexcept;
    bool PressMode(EditorMode* mode, const EditorViewportPointer& pointer) noexcept;
    bool PressGizmo(const EditorViewportPointer& pointer) noexcept;
    // 모드에 hover를 준다(이미 떠난 모드에 빈 값을 또 주지 않는다).
    void HoverMode(EditorMode* mode, const Optional<EditorViewportPointer>& pointer) noexcept;
    void NotifyModeInput(bool redraw) noexcept;
    // 새로 누른 키를 스냅 키에 준다. 받았으면 참이고 뗄 때까지 스냅 키의 것이다.
    bool PressSnapKey(HeldKey& held, const EditorViewportKey& key) noexcept;

    EditorViewportView& view_;
    LevelViewportGizmo& gizmo_;
    EditorModeManager* modes_ = nullptr;
    PressOwner press_ = PressOwner::None;
    HeldKey keys_[input::KeyCount];
    // 마지막으로 온 hover 자리다(viewport를 떠났으면 비어 있다).
    Optional<EditorViewportPointer> hover_;
    // 모드가 마지막으로 받은 hover가 빈 값이 아닌지다.
    bool isModeHovered_ = false;
    bool skipsModes_ = false;
    ClickHandler onClick_;
    MarqueeHandler onMarquee_;
    YieldQuery yields_;
    ModeInputHandler onModeInput_;
    EditorViewportSnapKeys* snapKeys_ = nullptr;
    const ui::CommandList* snapCommands_ = nullptr;
};

} // namespace rocks::editor
