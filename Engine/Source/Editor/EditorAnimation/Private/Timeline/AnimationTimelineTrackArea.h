#pragma once

#include "AnimationTimelineDropHandler.h"

#include <Core/Delegate.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <UiCore/KeyEvent.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Popups/MenuAnchor.h>

namespace rocks::editor {

// 타임라인의 트랙을 감싸 편집기의 키, 메뉴, 끌어 놓기를 받는 요소다(Docs/Design/
// AnimationComposition 13.14.6, 13.14.7절). 트랙이 스스로 쓰는 키(Ctrl+D 등)보다 먼저 받는다.
// 처리기를 달지 않으면 아무 일도 하지 않는다. UI 스레드 전용이다.
//
// 사용 예:
//   (void)area->Initialize();
//   (void)area->TryAddChild(lanes);
//   area->SetOnKey(...);                        // 참이면 트랙으로 흘러가지 않는다
//   area->SetMenuFactory(...);
//   (void)area->OpenMenu(event.position, event.userId);
class AnimationTimelineTrackArea final : public ui::Overlay {
    ROCKS_UI_ELEMENT(AnimationTimelineTrackArea, ui::Overlay)

public:
    // 안쪽이 초점을 가졌을 때의 KeyDown이다.
    using KeyHandler = Delegate<bool(const ui::KeyEvent&)>;

    explicit AnimationTimelineTrackArea(Allocator& allocator) noexcept;

    // 메뉴의 자리를 만든다. 한 번만 부른다(AlreadyExists).
    Result<void> Initialize() noexcept;

    // 트랙을 누를 때마다다. 안쪽이 받기 전이고 누름을 막지 않는다. 처리기는 자기를 떼지 않는다.
    void SetOnPressed(Delegate<void(const ui::PointerEvent&)>&& handler) noexcept;
    // 두 처리기의 빈 것은 그 처리기가 실행되는 동안에도 뗄 수 있다(명령이나 끌어 놓기가 창을
    // 닫는다).
    void SetOnKey(KeyHandler&& handler) noexcept;
    void SetDropHandler(AnimationTimelineDropHandler&& handler) noexcept;
    // OpenMenu가 열 내용을 만든다. 비우면 열린 메뉴도 닫는다.
    void SetMenuFactory(ui::MenuAnchor::MenuFactory&& factory) noexcept;
    // position(창 좌표)에 메뉴를 연다. 열려 있으면 닫고 다시 연다. 오류: Initialize 전이거나 배치
    // 전 NotReady, 만들기의 오류.
    Result<void> OpenMenu(Vec2 position, uint32 user) noexcept;
    // Initialize 전에는 null이다.
    ui::MenuAnchor* Menu() const noexcept;

    bool OnPreviewKeyChord(uint32 user, const input::InputEvent& event,
                           ui::KeyChord chord) noexcept override;
    ui::PointerReply OnPreviewPointerDown(const ui::PointerEvent& event) noexcept override;
    ui::DragOverReply OnDragOver(const ui::DragEvent& event) noexcept override;
    bool OnDrop(const ui::DragEvent& event) noexcept override;
    void OnDragLeave(const ui::DragEvent& event) noexcept override;

private:
    Allocator& allocator_;
    SharedPtr<ui::MenuAnchor> menu_;
    Delegate<void(const ui::PointerEvent&)> onPressed_{};
    KeyHandler onKey_{};
    AnimationTimelineDropHandler dropHandler_{};
};

} // namespace rocks::editor
