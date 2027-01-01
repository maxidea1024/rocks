#pragma once

#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Panels/PanelRegistry.h>

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/String.h>
#include <Localization/Text.h>

namespace rocks::ui {
class Application;
class Element;
class MenuBar;
class MenuContext;
class Overlay;
class UiTimer;
} // namespace rocks::ui

namespace rocks::editor {

// 창 하나의 메뉴 막대다(Docs/Design/RocksStrata 25장 STD80·25.5절 6, MaterialEditor 5.7절 ME1b1).
// 등록부의 막대 메뉴(주 창은 `Shell.MainMenu`, 에셋 편집기 창은 `AssetEditor.<name>.MainMenu`)의
// 하위 메뉴 항목으로 ui::MenuBar를 짓고, 막대 메뉴마다 열 때 등록부에서 채운다. 등록부 관찰자로
// 최상위 목록(하위 메뉴 이름·글자)이 바뀌면 다음 프레임에 새 막대를 지어 같은 자리(창 제목 막대
// 왼쪽에 놓인 host)에 바꿔 넣는다 — 열린 막대 메뉴는 닫힌다. 다시 짓기가 실패하면 Error 뒤 앞
// 막대를 둔다. 등록부·label factory는 이 객체보다 오래 산다. Build에 준 Application(그 창)보다
// 먼저 부순다 — 창을 더하지 못했거나 뺐으면 부르는 쪽이 이 객체를 버린다(창이 먼저 사라진 뒤
// 등록부가 바뀌면 Error 뒤 아무것도 하지 않는다). 소유 스레드 전용이다.
//
// 사용 예(창 메뉴 공장 안):
//   ShellMenuBar bar(allocator, registry, makeLabel);
//   (void)bar.AddCommands(*windowCommands);
//   (void)bar.AddMenuContext(menuContext);          // 형식에 MenuContextName이 있다
//   auto host = bar.Build(app, ShellMainMenuName);  // 창 제목 막대 왼쪽에 놓는다
class ShellMenuBar final : public MenuRegistryListener {
public:
    ShellMenuBar(Allocator& allocator, MenuRegistry& registry,
                 const PanelLabelFactory& makeLabel) noexcept;
    ~ShellMenuBar() noexcept override;

    ShellMenuBar(const ShellMenuBar&) = delete;
    ShellMenuBar& operator=(const ShellMenuBar&) = delete;

    // 등록부의 막대 메뉴 menuName으로 막대를 짓고 관찰을 시작한다(창 조립 때 한 번 — 창 메뉴
    // 공장). 이름은 복사해 쥔다. 돌려준 host를 창에 놓는다. 두 번 부르면 AlreadyExists, 이름이
    // 비면 InvalidArgument, 등록부에 그 메뉴가 없으면 NotFound, 나머지는 할당·가속키 등록 오류다.
    Result<SharedPtr<ui::Element>> Build(ui::Application& app, StringView menuName) noexcept;

    // 막대를 감추거나 다시 보인다(Docs/Design/RocksStrata 43.4.4절 STD394 — 한 창에 막대가 둘일 때
    // 앞 탭의 것만 보인다). 감추면 막대를 빼서 가속키(Alt+글자, F10)를 놓고, 등록부가 바뀌어도 짓지
    // 않는다. 보이면 등록부에서 새로 짓는다. 이 막대의 메뉴 항목 동작 안에서는 부르지 않는다(막대가
    // 사라진다 — 다음 프레임에 부른다). 이미 그 상태면 아무것도 하지 않는다. 오류: Build 전이면
    // NotReady, 다시 짓기·가속키 등록의 오류(감춘 채로 남는다).
    Result<void> SetShown(bool shown) noexcept;

    bool IsShown() const noexcept {
        return shown_;
    }

    // 지금 막대다(Build 전이거나 감췄으면 null). 다시 짓기 전까지만 쓴다.
    ui::MenuBar* Current() const noexcept {
        return bar_.Get();
    }

    // 막대 메뉴를 채울 때 명령 항목이 찾을 명령 목록을 더한다(26장 STD89 — 창 단위 목록, 목록은
    // 이 객체보다 오래 산다). 오류는 MenuFillContext::AddCommands의 것이다.
    Result<void> AddCommands(const ui::CommandList& commands) noexcept {
        return fill_.AddCommands(commands);
    }

    // 더한 명령 목록을 뺀다(없으면 아무 일도 없다). 열린 막대 메뉴가 그 목록을 가리킬 수 있으므로
    // 목록을 놓기 전에 막대를 감춘다(SetShown(false) — 열린 메뉴가 닫힌다).
    void RemoveCommands(const ui::CommandList& commands) noexcept {
        fill_.RemoveCommands(commands);
    }

    // 막대 메뉴 채우기 문맥에 형식 있는 문맥 객체를 넣는다(MenuFillContext::Add — 주 창은 레벨 편집
    // 메뉴 문맥(36장 36.3절 18 — 주 메뉴 Select가 찾는다), 에셋 편집기 창은
    // AssetEditorMenuContext). 객체는 이 객체보다 오래 산다. 같은 형식 두 번이면 AlreadyExists,
    // 가득 차면 CapacityExceeded다.
    template <class T>
    Result<void> AddMenuContext(T& context) noexcept {
        return fill_.Add(context);
    }

    // 막대 메뉴 채우기 문맥이다(self-test — 명령 항목이 찾는 목록).
    const MenuFillContext& FillContext() const noexcept {
        return fill_;
    }

    // 다음 프레임 다시 짓기를 기다리는지다(self-test).
    bool IsRebuildPending() const noexcept {
        return static_cast<bool>(rebuild_);
    }

    void OnMenusChanged(MenuRegistry& registry, uint64 revision) noexcept override;

private:
    // 최상위 목록 한 줄이다(하위 메뉴 이름과 글자 — 글자는 Text 같음으로 비교한다).
    struct BarItem {
        String menu;
        Text label;
    };

    Result<void> CollectSignature(Array<BarItem>& out) noexcept;
    Result<SharedPtr<ui::MenuBar>> MakeBar(Array<BarItem>& signature) noexcept;
    void Rebuild() noexcept;
    // 창 Application이 살아 있으면 그것을, 먼저 사라졌으면 Error 뒤 null을 돌려준다(계약 위반).
    ui::Application* LiveApplication() noexcept;

    Allocator& allocator_;
    MenuRegistry& registry_;
    const PanelLabelFactory& makeLabel_;
    // Build에 준 창 Application이다(창이 먼저 사라졌는지 보려고 약하게 쥔다).
    WeakPtr<ui::Application*> app_;
    // 등록부의 막대 메뉴 이름이다(Build가 복사한다).
    String menuName_;
    SharedPtr<ui::MenuContext> context_;
    SharedPtr<ui::Overlay> host_;
    SharedPtr<ui::MenuBar> bar_;
    // 지금 막대의 최상위 목록이다.
    Array<BarItem> signature_;
    // 막대 메뉴 채우기 문맥이다(명령 목록·문맥 객체).
    MenuFillContext fill_;
    // 다음 프레임 다시 짓기 예약이다(놓으면 취소).
    SharedPtr<ui::UiTimer> rebuild_;
    bool listening_ = false;
    bool shown_ = true;
};

} // namespace rocks::editor
