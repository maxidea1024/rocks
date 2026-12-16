#pragma once

#include <EditorFramework/Menus/MenuFillContext.h>
#include <EditorFramework/Menus/MenuOwnerToken.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Menus/MenuRegistryListener.h>

#include <Core/Memory/SharedPtr.h>

namespace rocks::ui {
class Application;
class Overlay;
class TextShaper;
class ToolBar;
class UiTimer;
} // namespace rocks::ui

namespace rocks::editor {

// 상태 표시줄 도구 막대다(Docs/Design/ScriptRuntime/36-EI6f4.ko.md 32.121절 c2-D6 — UE SStatusBar의
// `LevelEditor.StatusBar.ToolBar`). 등록부 툴바 메뉴 `Shell.StatusBar.ToolBar`를 아이콘만 보이는
// Slim 툴바로 지어 상태 표시줄 줄의 상태 글과 진행 영역 사이 자리(셸 내용의 statusToolBar)에
// 넣는다. 툴바는 지을 때 한 번 채우므로 등록부가 바뀌면 다음 프레임에 다시 짓는다(실패하면 Error 뒤
// 앞 툴바를 둔다 — 주 툴바 ShellToolBar와 같은 규칙). 기능 모듈은 이 메뉴에 묶음·항목을
// 더한다(Sparks `Compile` 묶음). 채우기 문맥에는 명령 목록이 없다(동작 항목만 쓴다).
//
// 사용(셸 RunWindows): Register는 주 메뉴 등록과 함께, Build는 주 창을 조립한 뒤 부른다.
//   ShellStatusBarToolBar statusToolBar(allocator, menus, shaper);
//   (void)statusToolBar.Register();
//   ...
//   (void)statusToolBar.Build(primary.App(), content.statusToolBar);
//
// 수명: 등록부·Application은 이 객체보다 오래 산다(창 집합보다 나중에 만들어 먼저 부순다). 소유
// 스레드 전용이다.
class ShellStatusBarToolBar final : public MenuRegistryListener {
public:
    ShellStatusBarToolBar(Allocator& allocator, MenuRegistry& registry,
                          SharedPtr<ui::TextShaper> shaper) noexcept;
    ~ShellStatusBarToolBar() noexcept override;

    ShellStatusBarToolBar(const ShellStatusBarToolBar&) = delete;
    ShellStatusBarToolBar& operator=(const ShellStatusBarToolBar&) = delete;

    // 툴바 메뉴를 등록한다. 두 번 부르면 AlreadyExists, 나머지는 등록부 오류다(실패하면 등록을
    // 뺀다).
    Result<void> Register() noexcept;

    // 툴바를 지어 host에 넣고 등록부 관찰을 시작한다. 두 번 부르면 AlreadyExists, host가 null이면
    // InvalidArgument, 툴바 메뉴가 등록되지 않았으면 NotFound, 나머지는 할당 오류다.
    Result<void> Build(ui::Application& app, const SharedPtr<ui::Overlay>& host) noexcept;

    // 지금 툴바다(Build 전이면 null — self-test). 다시 짓기 전까지만 쓴다.
    ui::ToolBar* Current() const noexcept {
        return toolBar_.Get();
    }

    // 다음 프레임 다시 짓기를 기다리는지다(self-test).
    bool IsRebuildPending() const noexcept {
        return static_cast<bool>(rebuild_);
    }

    void OnMenusChanged(MenuRegistry& registry, uint64 revision) noexcept override;

private:
    Result<SharedPtr<ui::ToolBar>> MakeToolBar() noexcept;
    void Rebuild() noexcept;

    Allocator& allocator_;
    MenuRegistry& registry_;
    SharedPtr<ui::TextShaper> shaper_;
    MenuOwnerToken owner_;
    MenuFillContext fill_;
    ui::Application* app_ = nullptr;
    SharedPtr<ui::Overlay> host_;
    SharedPtr<ui::ToolBar> toolBar_;
    // 다음 프레임 다시 짓기 예약이다(놓으면 취소).
    SharedPtr<ui::UiTimer> rebuild_;
    bool listening_ = false;
};

} // namespace rocks::editor
