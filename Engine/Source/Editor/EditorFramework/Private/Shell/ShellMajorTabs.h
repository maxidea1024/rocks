#pragma once

#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Localization/Text.h>
#include <UiCore/VectorImageKey.h>

namespace rocks {

class Text;

} // namespace rocks

namespace rocks::ui {

class Application;
class DockManager;
class Element;
class Frame;
class Overlay;
class TextLabel;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class HomeView;
class ShellMenuBar;
struct ShellContent;

// 주 창 맨 위 탭 줄의 탭 ID다(Docs/Design/RocksStrata 43.4.4절). 배치 파일에는 적지 않는다.
inline constexpr StringView ShellHomeTabId = "Home";
inline constexpr StringView ShellLevelTabId = "LevelEditor";

// 주 창의 메이저 탭 둘이다(Docs/Design/RocksStrata 43.4.4절 STD392 — UE
// FTabManager::FixLayoutLoadingPrimaryArea). 0번은 아이콘만 보이는 Home, 1번은 레벨 편집기다. 둘 다
// 닫거나 끌지 못한다. 레벨 탭으로 시작하고, Home 화면은 처음 앞에 올 때 만든다.
//
// 앞에 있는 탭은 사용자가 탭을 누르거나 ShowLevel·ShowHome으로 바뀐다. 거기에 딸린 것(메뉴 막대,
// 알림 자리, 키 초점, Home 화면 만들기와 새로 읽기)은 Tick이 다음 프레임 맨 앞에서 맞춘다. 메뉴
// 항목의 동작 안에서 탭을 바꿔도 그 메뉴 막대가 바로 사라지지 않는다.
//
// 사용 예(셸):
//   ShellMajorTabs majorTabs(allocator, content, shaper);
//   (void)majorTabs.Initialize(ShellMajorTabs::HomeFactory::CreateLambda(...), {});
//   panels.SetAreaRevealer(
//       Delegate<void()>::CreateRaw(&majorTabs, &ShellMajorTabs::ShowLevel));
//   majorTabs.Tick();   // 프레임마다
//
// 수명: allocator·메뉴 막대·Application은 이 객체보다 오래 살거나 먼저 뗀다
// (ReleaseMenuBars, SetApplication에 null). UI 스레드 전용이다.
class ShellMajorTabs {
public:
    // Home 화면을 만든다. 실패 원인은 이 객체가 Error로 남긴다.
    using HomeFactory = Delegate<Result<SharedPtr<HomeView>>()>;

    ShellMajorTabs(Allocator& allocator, const ShellContent& content,
                   SharedPtr<ui::TextShaper> shaper) noexcept;
    ~ShellMajorTabs() noexcept;

    ShellMajorTabs(const ShellMajorTabs&) = delete;
    ShellMajorTabs& operator=(const ShellMajorTabs&) = delete;

    // 탭 둘을 달고 레벨 탭을 앞에 세운다. reloadProjects는 Home이 앞에 올 때마다 타일을 다시 묶기
    // 전에 부른다(최근 목록 파일 읽기 — 비면 부르지 않는다). 오류: 두 번 부르면 AlreadyExists,
    // 할당·셰이핑 오류.
    Result<void> Initialize(HomeFactory&& makeHome, Delegate<void()>&& reloadProjects) noexcept;

    // 두 탭의 메뉴 막대(`Shell.MainMenu`·`Shell.HomeMenu`)를 짓고, 앞에 있는 탭의 것만 보인다.
    // 돌려준 요소를 창 제목 막대에 놓는다(창 메뉴 공장 안에서 한 번 부른다). 막대는
    // ReleaseMenuBars까지 산다. 오류: ShellMenuBar::Build·SetShown의 오류, 할당 실패.
    Result<SharedPtr<ui::Element>> BuildMenuBars(ui::Application& app, ShellMenuBar& level,
                                                 ShellMenuBar& home) noexcept;
    void ReleaseMenuBars() noexcept;
    // 키 초점을 옮길 주 창 Application이다(null이면 옮기지 않는다).
    void SetApplication(ui::Application* app) noexcept;

    // 레벨 탭 이름을 정한다: level 이름 뒤에 저장하지 않은 편집이 있으면 `*`를 붙인다. level이
    // 비면(열린 레벨이 없음) "Level Editor"다.
    void SetLevelTitle(StringView level, bool dirty) noexcept;

    // 탭을 앞으로 낸다(이미 앞이면 그대로다). 어디서나 부를 수 있다.
    void ShowLevel() noexcept;
    void ShowHome() noexcept;
    bool IsHomeShown() const noexcept;

    // 바뀐 앞 탭에 딸린 것을 맞추고, Home이 앞이면 타일을 갱신한다(셸 프레임 갱신이 부른다).
    void Tick() noexcept;

    // Home 화면이다(아직 앞에 온 적이 없으면 null).
    HomeView* Home() const noexcept {
        return home_.Get();
    }

    // 지금 열린 레벨의 탭 이름이다(열린 레벨이 없으면 빈 값 — 시험·self-test).
    StringView LevelTitle() const noexcept {
        return levelTitle_.View();
    }

private:
    Result<void> AddTab(StringView id, const Text& name, const ui::VectorImageKey& icon,
                        SharedPtr<ui::Element> content, SharedPtr<ui::TextLabel>& label) noexcept;
    void Show(StringView id) noexcept;
    bool MakeHome() noexcept;
    void ApplyShown(bool home) noexcept;
    void ApplyMenuBars(bool home) noexcept;
    void ApplyFocus(bool home) noexcept;

    Allocator& allocator_;
    SharedPtr<ui::DockManager> tabs_;
    SharedPtr<ui::Element> level_;
    SharedPtr<ui::Frame> notificationArea_;
    float notificationInset_ = 0.0f;
    SharedPtr<ui::TextShaper> shaper_;
    HomeFactory makeHome_;
    Delegate<void()> reloadProjects_;
    // Home 화면을 담는 자리다(화면은 처음 앞에 올 때 넣는다).
    SharedPtr<ui::Overlay> homeHost_;
    SharedPtr<HomeView> home_;
    SharedPtr<ui::TextLabel> levelLabel_;
    String levelTitle_;
    ShellMenuBar* levelBar_ = nullptr;
    ShellMenuBar* homeBar_ = nullptr;
    ui::Application* app_ = nullptr;
    // 레벨 탭에서 마지막으로 키 초점을 가진 요소다(Home에서 돌아올 때 되돌린다).
    WeakPtr<ui::Element> levelFocus_;
    // Tick이 마지막으로 맞춘 앞 탭이다.
    bool homeApplied_ = false;
    // 앞 탭의 막대를 짓지 못했다(Tick이 다시 짓는다).
    bool menuBarsPending_ = false;
};

} // namespace rocks::editor
