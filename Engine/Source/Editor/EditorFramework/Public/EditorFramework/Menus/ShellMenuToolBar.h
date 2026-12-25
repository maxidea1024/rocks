#pragma once

#include <EditorFramework/Menus/MenuFillContext.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Menus/MenuRegistryListener.h>

#include <Core/Memory/SharedPtr.h>
#include <Core/Text/String.h>

namespace rocks::ui {
class Application;
class Overlay;
class TextShaper;
class ToolBar;
class UiTimer;
} // namespace rocks::ui

namespace rocks::editor {

// 등록부 툴바 메뉴 하나로 지은 Slim 툴바다(Docs/Design/MaterialEditor 5.7절 ME1b2b 세부 2 — 에셋
// 편집기 창 툴바 줄·창 상태 표시줄 도구 막대, 주 창 상태 표시줄 도구 막대, 레벨 viewport 툴바 —
// RocksStrata 37.12절 6). Build가 메뉴 이름을 복사해 쥐고 툴바를 지어 자리(Overlay)에 넣는다.
// 툴바는 지을 때 한 번 채우므로 등록부가 바뀌거나 RequestRebuild가 오면 다음 프레임에 다시
// 짓는다(새 툴바를 먼저 붙이고 앞 툴바를 뗀다 — 실패하면 Error 뒤 앞 툴바를 둔다). 부서질 때 툴바를
// 자리에서 뗀다(블록이 채우기 문맥의 명령 목록을 가리킨다). 채우기 문맥(명령 목록·형식 있는 문맥)은
// Build 전에 더한다. 등록부·shaper·명령 목록·문맥 객체는 이 객체보다 오래 산다. Build에 준
// Application(그 창)보다 먼저 부순다 — 창이 먼저 사라진 뒤 등록부가 바뀌면 Error 뒤 아무것도 하지
// 않는다(ShellMenuBar와 같다). 소유 스레드 전용이다.
//
// 사용 예(에셋 편집기 창 툴바 줄):
//   ShellMenuToolBar toolBar(allocator, registry, shaper, true);
//   (void)toolBar.AddCommands(*windowCommands);
//   (void)toolBar.AddMenuContext(menuContext);
//   (void)toolBar.Build(window.App(), "AssetEditor.MaterialEditor.ToolBar", toolBarHost);
class ROCKS_EDITORFRAMEWORK_API ShellMenuToolBar final : public MenuRegistryListener {
public:
    // showLabels가 거짓이면 아이콘만 보인다(상태 표시줄 도구 막대).
    ShellMenuToolBar(Allocator& allocator, MenuRegistry& registry, SharedPtr<ui::TextShaper> shaper,
                     bool showLabels) noexcept;
    ~ShellMenuToolBar() noexcept override;

    ShellMenuToolBar(const ShellMenuToolBar&) = delete;
    ShellMenuToolBar& operator=(const ShellMenuToolBar&) = delete;

    // 툴바 명령 항목이 찾을 명령 목록을 더한다(오류는 MenuFillContext::AddCommands의 것).
    Result<void> AddCommands(const ui::CommandList& commands) noexcept {
        return fill_.AddCommands(commands);
    }

    // 동적 묶음·동작이 찾을 형식 있는 문맥 객체를 더한다(오류는 MenuFillContext::Add의 것).
    template <class T>
    Result<void> AddMenuContext(T& context) noexcept {
        return fill_.Add(context);
    }

    // 툴바가 따를 활성 항목 이름이다(ToolBarBuilder::SetStyleName — 상태 표시줄은
    // ui::StatusBarToolBarStyleName). 비면 Slim 툴바다. Build 전에 부른다. 오류는 할당 오류다.
    Result<void> SetStyleName(StringView name) noexcept {
        return styleName_.TryAssign(name);
    }

    // menuName 툴바를 지어 host에 넣고 등록부 관찰을 시작한다. 두 번 부르면 AlreadyExists, 이름이
    // 비거나 host가 null이면 InvalidArgument, 등록부에 그 메뉴가 없으면 NotFound, 나머지는 할당·
    // 채우기 오류다(실패하면 host에 아무것도 남기지 않는다).
    Result<void> Build(ui::Application& app, StringView menuName,
                       const SharedPtr<ui::Overlay>& host) noexcept;

    // 지금 툴바다(Build 전이면 null — self-test). 다시 짓기 전까지만 쓴다.
    ui::ToolBar* Current() const noexcept {
        return toolBar_.Get();
    }

    // 툴바 채우기 문맥이다(시험).
    const MenuFillContext& FillContext() const noexcept {
        return fill_;
    }

    // Build에 준 창 Application이 app이고 아직 살아 있는가다(패널이 다른 창으로 옮겨 가면 거짓 —
    // 쓰는 쪽이 툴바를 놓고 새 창에서 다시 짓는다).
    bool IsBuiltFor(const ui::Application& app) const noexcept {
        auto locked = app_.Lock();
        return locked && *locked == &app;
    }

    // 다음 프레임 다시 짓기를 기다리는지다(self-test).
    bool IsRebuildPending() const noexcept {
        return static_cast<bool>(rebuild_);
    }

    // 다음 프레임 다시 짓기를 요청한다(Docs/Design/RocksStrata 37.12절 6 — 콤보 글처럼 채울 때 읽는
    // 값이 바뀌면 쓰는 쪽이 부른다, UE 툴바 글 attribute 대응). Build 전이거나 이미 기다리면 아무
    // 일도 없다. 예약하지 못하면 Error 뒤 앞 툴바가 그대로다.
    void RequestRebuild() noexcept;

    void OnMenusChanged(MenuRegistry& registry, uint64 revision) noexcept override;

private:
    Result<SharedPtr<ui::ToolBar>> MakeToolBar() noexcept;
    void Rebuild() noexcept;
    // 창 Application이 살아 있으면 그것을, 먼저 사라졌으면 Error 뒤 null을 돌려준다(계약 위반).
    ui::Application* LiveApplication() noexcept;

    Allocator& allocator_;
    MenuRegistry& registry_;
    SharedPtr<ui::TextShaper> shaper_;
    bool showLabels_;
    // Build에 준 창 Application이다(창이 먼저 사라졌는지 보려고 약하게 쥔다).
    WeakPtr<ui::Application*> app_;
    // 등록부의 툴바 메뉴 이름이다(Build가 복사한다).
    String menuName_;
    // 툴바가 따를 활성 항목 이름이다(비면 Slim 툴바).
    String styleName_;
    MenuFillContext fill_;
    SharedPtr<ui::Overlay> host_;
    SharedPtr<ui::ToolBar> toolBar_;
    // 다음 프레임 다시 짓기 예약이다(놓으면 취소).
    SharedPtr<ui::UiTimer> rebuild_;
    bool listening_ = false;
};

} // namespace rocks::editor
