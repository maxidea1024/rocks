#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <EditorFramework/Menus/LevelEditorMenuContext.h>
#include <EditorViewport/EditorViewportDisplay.h>
#include <UiCore/Element.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

class CommandList;
class Overlay;

} // namespace rocks::ui

namespace rocks::editor {

class EditorCommands;
class LevelViewportTryoutBar;
class MenuRegistry;
class ShellMenuToolBar;

// Tryout viewport 툴바 채우기 문맥 객체다. 툴바 동적 묶음이 찾아 그 툴바의 표시 값을 다룬다.
struct LevelViewportTryoutBarContext {
    // 채우기 문맥이 형식을 찾는 이름이다(MenuFillContext::Find).
    static constexpr StringView MenuContextName = "LevelViewportTryoutBarContext";

    LevelViewportTryoutBar* bar = nullptr;
};

// 재료다. 모두 툴바보다 오래 산다.
struct LevelViewportTryoutBarArgs {
    SharedPtr<ui::TextShaper> shaper{};
    // 셸 명령 등록부다(null이거나 셋이 없으면 보기 모드 항목이 빠진다).
    EditorCommands* commands = nullptr;
    // 셸 메뉴 등록부다(null이면 툴바가 비어 있다).
    MenuRegistry* menus = nullptr;
    // Settings 메뉴의 묶음이 찾는 셸 문맥이다.
    LevelEditorMenuContext menuContext{};
};

// Tryout 동안 레벨 viewport 위에 놓이는 툴바 줄이다(Docs/Design/RocksStrata 53.5d절 — UE
// SLevelViewport::BuildPIEViewportToolbar): View Modes | Show · Settings와 오른쪽 끝의 마우스 안내.
// 게임 화면의 보기 모드와 표시 항목을 쥔다. 값은 세션마다 처음부터고 저장하지 않는다(UE도 Play
// 클라이언트의 것이라 끝나면 사라진다). 단축키는 게임이 받으므로 메뉴로만 바꾼다.
//
// 사용 예(LevelViewportPanel):
//   (void)bar->Initialize(args);
//   bar->Open(toolBarHint);          // 게임 화면을 끼울 때
//   bar->Display().Apply(view);      // 게임 view를 채울 때마다
//   bar->Close();                    // 게임 화면을 뗄 때
//
// 수명: allocator는 요소보다 오래 산다. UI 스레드 전용이다.
class LevelViewportTryoutBar final : public ui::Element {
    ROCKS_UI_ELEMENT(LevelViewportTryoutBar, Element)

public:
    explicit LevelViewportTryoutBar(Allocator& allocator) noexcept;
    ~LevelViewportTryoutBar() noexcept override;

    // 자리와 명령 목록을 만든다. 한 번만 부른다. 오류: shaper 없음 InvalidArgument, 두 번째
    // AlreadyExists, 할당과 명령 매핑의 오류.
    Result<void> Initialize(const LevelViewportTryoutBarArgs& args) noexcept;

    // 표시 값을 처음으로 돌리고 줄을 보인다. hint는 null이어도 된다(넣지 못하면 Warning 뒤 없이
    // 간다).
    void Open(const SharedPtr<ui::Element>& hint) noexcept;
    // hint를 떼고 줄을 숨긴다(여러 번 불러도 된다).
    void Close() noexcept;

    EditorViewportDisplay& Display() noexcept {
        return display_;
    }

    // 보기 모드와 표시 항목을 view에 넣는다.
    void Apply(render::ViewDesc& view) const noexcept {
        display_.Apply(view);
    }

    // 보기 모드 명령의 목록이다(셋이 없으면 null).
    const ui::CommandList* Commands() const noexcept {
        return commands_.Get();
    }

    // 툴바다(메뉴 등록부가 없거나 아직 짓지 않았으면 null — self-check·시험).
    const ShellMenuToolBar* ToolBar() const noexcept {
        return toolBar_.Get();
    }

    // Settings 콤보의 메뉴를 채운다(ShellTryoutViewportSettingsMenuName).
    Result<void> FillSettings(ui::MenuBuilder& menu) noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    // 이 창의 툴바가 없으면 짓는다. 지었으면 참이다.
    bool EnsureToolBar() noexcept;
    void BuildToolBar(ui::Application& app) noexcept;

    Allocator& allocator_;
    LevelViewportTryoutBarArgs args_;
    LevelViewportTryoutBarContext context_;
    EditorViewportDisplayState display_;
    SharedPtr<ui::CommandList> commands_;
    SharedPtr<ui::Overlay> host_;
    SharedPtr<ui::Element> hint_;
    // 명령 목록과 표시 값을 가리킨다 — 먼저 부순다.
    UniquePtr<ShellMenuToolBar> toolBar_;
    // 지으려 했는지다(실패해도 다시 하지 않는다 — Warning 한 번).
    bool toolBarTried_ = false;
};

} // namespace rocks::editor
