#pragma once

#include "../Selection/LevelDeletion.h"
#include "LevelEditCommands.h"

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <EditorFramework/Panels/PanelContext.h>
#include <EditorViewport/Modes/EditorModeListener.h>
#include <UiCore/Element.h>

namespace rocks {

class Text;

} // namespace rocks

namespace rocks::ui {

class Application;
class CommandList;
class TextLabel;
class UiTimer;

} // namespace rocks::ui

namespace rocks::editor {

class LevelViewportTracker;

// Modes 패널의 내용이다(Docs/Design/RocksStrata/51-EditorModes.ko.md 51.7절 — UE의 모드 탭). 활성
// 모드가 만든 화면 하나를 담는다. 화면이 없는 모드이거나 만들지 못했으면 그 까닭을 글로 보인다.
//
// - 모드가 바뀌면 다음 프레임에 화면을 바꾼다. 화면의 단추가 모드를 바꿔도 그 단추가 자기 이벤트
//   안에서 부서지지 않는다.
// - 화면이 받지 않은 키는 모드 명령 → 편집 명령(Delete 등) → 지금 viewport의 차례로 준다.
//
// 사용 예(패널 내용 함수):
//   auto panel = SharedPtr<EditorModesPanel>::TryMake(context.allocator, context,
//                                                     EditorModesPanel::Args{.modes = &modes});
//   if (auto ready = panel.Value()->Initialize(); !ready) { return ...; }
//
// 수명: 모드 관리자, viewport 추적기, 셸 재료는 이 패널보다 오래 산다. UI 스레드 전용이다.
class EditorModesPanel final : public ui::Element, private EditorModeListener {
    ROCKS_UI_ELEMENT(EditorModesPanel, ui::Element)

public:
    struct Args {
        EditorModeManager* modes = nullptr;
        // null이면 gizmo 끌기를 모르고 키를 viewport에 보내지 않는다(시험).
        const LevelViewportTracker* tracker = nullptr;
    };

    EditorModesPanel(const PanelContext& context, const Args& args) noexcept;
    ~EditorModesPanel() noexcept override;

    // 지금 모드의 화면을 만들고 모드 관리자를 듣는다. 화면을 만들지 못한 것은 오류가 아니다(글로
    // 보인다). 오류: 관리자나 셰이퍼가 없으면 InvalidArgument, 두 번이면 AlreadyExists, 할당 실패.
    Result<void> Initialize() noexcept;

    // 미룬 화면 바꾸기를 지금 한다(창 없는 시험 — 화면에서는 다음 프레임이 한다).
    void FlushPending() noexcept;

    // 활성 모드가 만든 화면이다(글을 보이는 중이면 null).
    ui::Element* ModeContent() const noexcept {
        return message_ ? nullptr : content_.Get();
    }

    // 화면 대신 보이는 글이다(없으면 null).
    const ui::TextLabel* Message() const noexcept {
        return message_.Get();
    }

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    ui::KeyReply OnKeyEvent(const ui::KeyEvent& key) noexcept override;

private:
    void OnModesChanged(EditorModeManager& modes) noexcept override;
    void OnActiveModeChanged(EditorModeManager& modes, StringView previous) noexcept override;

    // Generic 셋의 편집 명령 다섯을 잇는다. 셋이 없으면 Warning 뒤 그 명령 없이 간다.
    Result<void> BuildCommands() noexcept;
    void Schedule() noexcept;
    void Refresh() noexcept;
    void DropContent() noexcept;
    Result<void> ShowContent(const SharedPtr<ui::Element>& content) noexcept;
    Result<void> ShowMessage(const Text& text) noexcept;
    bool ProcessModeCommand(const ui::KeyChord& chord, bool repeat) noexcept;

    PanelContext context_;
    Args args_;
    LevelDeletion deletion_;
    // 활성 모드의 화면이거나 글을 담은 틀이다.
    SharedPtr<ui::Element> content_;
    SharedPtr<ui::TextLabel> message_;
    // 목록이 가리키므로 목록보다 먼저 둔다.
    LevelEditCommands edits_;
    SharedPtr<ui::CommandList> editCommands_;
    SharedPtr<ui::UiTimer> frameTimer_;
    // frameTimer_를 건 창이다(탭이 다른 창으로 옮겨지거나 창이 먼저 사라질 수 있다).
    WeakPtr<ui::Application*> frameTimerApp_;
    bool isPending_ = false;
    bool isListening_ = false;
};

} // namespace rocks::editor
