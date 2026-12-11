#pragma once

#include "SettingsContainer.h"

#include <Core/Memory/SharedPtr.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Platform.h>

namespace rocks::ui {

class CommandList;
class TextShaper;
class TextLabel;
class UiTimer;

} // namespace rocks::ui

namespace rocks::editor {

class EditorCommands;
class InspectorClassLayouts;
class InspectorValueEditors;
class SettingsSession;
class SettingsSessionHost;
class SettingsView;
struct PanelContext;

// 설정 패널 인자다. 참조는 패널보다 오래 산다(SettingsEditor·Inspector 모듈). panelId는 패널 ID
// 상수다(Inspector 보기 식별자로도 쓴다).
struct SettingsPanelArgs {
    SettingsSessionHost* host = nullptr;
    SettingsContainer container = SettingsContainer::ProjectSettings;
    StringView panelId{};
    const InspectorValueEditors* editors = nullptr;
    const InspectorClassLayouts* layouts = nullptr;
};

// 설정 패널 내용이다(Docs/Design/RocksStrata 31장 세부 13 — UE Editor Preferences·Project Settings
// 탭). 만들 때 설정 세션을 쥐고(SettingsSessionHost::Acquire) 부서질 때 놓는다. 세션이 없으면 안내
// 글만 보인다. 트리에 붙은 동안 프레임마다 세션의 밀린 일을 Flush하고(세부 10), 셸 Generic
// Undo·Redo를 세션 편집 기록에 잇는다(범위 명령 목록 — 26장 STD88). 소유 스레드 전용이다.
class SettingsPanel final : public ui::Element {
    ROCKS_UI_ELEMENT(SettingsPanel, ui::Element)

public:
    SettingsPanel(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                  ui::Platform platform) noexcept;
    ~SettingsPanel() noexcept override;

    SettingsPanel(const SettingsPanel&) = delete;
    SettingsPanel& operator=(const SettingsPanel&) = delete;

    // 세션을 쥐고 보기를 만든다(세션이 없으면 안내 글). 한 번만 부른다(AlreadyExists). 오류: 인자
    // 없음 InvalidArgument, 부품 만들기 오류, 할당 실패 — 그때 쥔 세션은 놓는다.
    Result<void> Initialize(const SettingsPanelArgs& args, const PanelContext& context) noexcept;

    // 세션을 쥐었는지다(거짓이면 안내 글).
    bool HasSession() const noexcept {
        return session_ != nullptr;
    }

    SettingsSession* Session() const noexcept {
        return session_;
    }

    SettingsView* View() const noexcept {
        return view_.Get();
    }

    // 세션 편집 기록을 되돌린다·다시 한다(범위 명령이 부른다 — 시험도 부른다). 되돌릴 것이 없으면
    // 아무것도 하지 않고, 실패는 Warning이다.
    void Undo() noexcept;
    void Redo() noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    ui::KeyReply OnKeyEvent(const ui::KeyEvent& key) noexcept override;

private:
    Result<void> BuildCommands(EditorCommands* commands) noexcept;
    // 트리에 붙은 뒤 프레임 타이머를 건다(실패는 다음 배치에 다시 한다).
    void StartFrameWork() noexcept;
    void ReleaseSession() noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    ui::Platform platform_;
    SettingsSessionHost* host_ = nullptr;
    SettingsSession* session_ = nullptr;
    SharedPtr<SettingsView> view_;
    SharedPtr<ui::TextLabel> message_;
    SharedPtr<ui::CommandList> commands_;
    SharedPtr<ui::UiTimer> frameTimer_;
    bool initialized_ = false;
};

} // namespace rocks::editor
