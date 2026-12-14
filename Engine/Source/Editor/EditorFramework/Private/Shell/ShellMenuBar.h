#pragma once

#include <EditorFramework/Menus/LevelEditorMenuContext.h>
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

// 셸 주 메뉴 막대다(Docs/Design/RocksStrata 25장 STD80·25.5절 6). 등록부의 `Shell.MainMenu` 막대
// 메뉴(하위 메뉴 항목)로 ui::MenuBar를 짓고, 막대 메뉴마다 열 때 등록부에서 채운다. 등록부
// 관찰자로 최상위 목록(하위 메뉴 이름·글자)이 바뀌면 다음 프레임에 새 막대를 지어 같은 자리(창
// 제목 막대 왼쪽에 놓인 host)에 바꿔 넣는다 — 열린 막대 메뉴는 닫힌다. 다시 짓기가 실패하면 Error
// 뒤 앞 막대를 둔다. 등록부·label factory는 이 객체보다 오래 산다. 소유 스레드 전용이다.
class ShellMenuBar final : public MenuRegistryListener {
public:
    ShellMenuBar(Allocator& allocator, MenuRegistry& registry,
                 const PanelLabelFactory& makeLabel) noexcept;
    ~ShellMenuBar() noexcept override;

    ShellMenuBar(const ShellMenuBar&) = delete;
    ShellMenuBar& operator=(const ShellMenuBar&) = delete;

    // 막대를 짓고 관찰을 시작한다(창 조립 때 한 번 — 주 메뉴 factory). 돌려준 host를 창에 놓는다.
    // 두 번 부르면 AlreadyExists, 등록부에 `Shell.MainMenu`가 없으면 NotFound, 나머지는 할당·
    // 가속키 등록 오류다.
    Result<SharedPtr<ui::Element>> Build(ui::Application& app) noexcept;

    // 지금 막대다(Build 전이면 null). 다시 짓기 전까지만 쓴다.
    ui::MenuBar* Current() const noexcept {
        return bar_.Get();
    }

    // 막대 메뉴를 채울 때 명령 항목이 찾을 명령 목록을 더한다(26장 STD89 — 창 단위 목록, 목록은
    // 이 객체보다 오래 산다). 오류는 MenuFillContext::AddCommands의 것이다.
    Result<void> AddCommands(const ui::CommandList& commands) noexcept {
        return fill_.AddCommands(commands);
    }

    // 막대 메뉴 채우기 문맥에 레벨 편집 메뉴 문맥을 넣는다(Docs/Design/RocksStrata 36장 36.3절 18 —
    // 주 메뉴 Select가 찾는다). 값을 복사해 쥔다. 두 번 부르면 AlreadyExists다.
    Result<void> AddMenuContext(const LevelEditorMenuContext& context) noexcept {
        if (fill_.Find<LevelEditorMenuContext>() != nullptr) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }

        menuContext_ = context;
        return fill_.Add(menuContext_);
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

    Allocator& allocator_;
    MenuRegistry& registry_;
    const PanelLabelFactory& makeLabel_;
    ui::Application* app_ = nullptr;
    SharedPtr<ui::MenuContext> context_;
    SharedPtr<ui::Overlay> host_;
    SharedPtr<ui::MenuBar> bar_;
    // 지금 막대의 최상위 목록이다.
    Array<BarItem> signature_;
    // 레벨 편집 메뉴 문맥이다(fill_이 가리킨다).
    LevelEditorMenuContext menuContext_{};
    // 막대 메뉴 채우기 문맥이다(명령 목록·레벨 편집 문맥).
    MenuFillContext fill_;
    // 다음 프레임 다시 짓기 예약이다(놓으면 취소).
    SharedPtr<ui::UiTimer> rebuild_;
    bool listening_ = false;
};

} // namespace rocks::editor
