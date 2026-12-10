#pragma once

#include <EditorFramework/Commands/EditorCommandsListener.h>

#include <Core/Memory/SharedPtr.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Platform.h>

namespace rocks::ui {

class CommandBindingTable;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

// Keyboard Shortcuts 패널 이름 칸 최소 폭이다(26.5절 6 — 독 패널 폭, UE 500은 설정 창 폭).
inline constexpr float KeyboardShortcutsNameMinWidth = 300.0f;

// Keyboard Shortcuts 패널 본체다(Docs/Design/RocksStrata 26장 STD90·26.5절 6 — UE Editor
// Preferences › Keyboard Shortcuts). 명령 등록부의 셋 전부로 지은 CommandBindingTable 하나를
// 자식으로 둔다. 표 Initialize는 한 번뿐이라 셋 목록이 바뀌면 새 표를 지어 자식을 바꾼다(검색
// 글자는 비운 채 시작한다). 셋이 하나도 없으면 표 없이 빈 패널이다. 새 표를 짓지 못하면 Error
// 로그와 함께 빈 패널로 둔다(놓인 셋을 가리키는 표를 남기지 않는다).
//
// 수명: commands는 이 본체보다 오래 산다(셸 RunShell 수명). 소멸자가 관찰자를 뗀다. UI 스레드
// 전용이다.
class KeyboardShortcutsView final : public ui::Element, private EditorCommandsListener {
    ROCKS_UI_ELEMENT(KeyboardShortcutsView, ui::Element)

public:
    KeyboardShortcutsView(Allocator& allocator, EditorCommands& commands,
                          SharedPtr<ui::TextShaper> shaper, ui::Platform platform) noexcept;
    ~KeyboardShortcutsView() noexcept override;

    // 등록부 관찰자를 붙이고 첫 표를 짓는다. 오류: 두 번 부르면 AlreadyExists, 빈 shaper
    // InvalidArgument, 할당·표 짓기 오류(그때 관찰자를 다시 뗀다).
    Result<void> Initialize() noexcept;

    // 지금 표다(셋이 없거나 다시 짓기가 실패하면 null — self-test가 읽는다).
    ui::CommandBindingTable* Table() const noexcept {
        return table_.Get();
    }

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    void OnCommandSetsChanged(EditorCommands& commands) noexcept override;

    // 셋 전부로 새 표를 짓는다(셋이 없으면 null 성공).
    Result<SharedPtr<ui::CommandBindingTable>> BuildTable() noexcept;
    // 옛 표를 떼고 table을 자식으로 단다(null이면 떼기만 한다).
    Result<void> ReplaceTable(SharedPtr<ui::CommandBindingTable> table) noexcept;

    Allocator& allocator_;
    EditorCommands& commands_;
    SharedPtr<ui::TextShaper> shaper_;
    ui::Platform platform_;
    SharedPtr<ui::CommandBindingTable> table_;
    bool listening_ = false;
};

} // namespace rocks::editor
