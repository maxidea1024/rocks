#pragma once

#include <EditorFramework/Menus/LevelEditorMenuContext.h>
#include <EditorFramework/Menus/MenuFillContext.h>
#include <EditorFramework/Menus/MenuOwnerToken.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Menus/MenuRegistryListener.h>

#include <Core/Memory/SharedPtr.h>
#include <Core/Text/StringView.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::ui {
class Application;
class Element;
class MessageDialog;
class Overlay;
class TextShaper;
class ToolBar;
class UiTimer;
} // namespace rocks::ui

namespace rocks::editor {

class ShellAssetBrowsing;
class ShellLevels;
class ShellTryout;

// Add 콤보 아이콘이다(Engine/Content/Editor/Icons/Toolbar/AddContent.svg — 36장 36.3절 16).
inline constexpr ui::VectorImageKey ShellAddContentIcon =
    ui::VectorImageKey::FromPath("Toolbar/AddContent");
// Add 콤보 아이콘에 겹치는 + 배지다(AddContentBadge.svg — 44.4.1 5, UE ToolBadgePlus, 초록).
inline constexpr ui::VectorImageKey ShellAddContentBadgeIcon =
    ui::VectorImageKey::FromPath("Toolbar/AddContentBadge");

// 셸 주 툴바다(Docs/Design/RocksStrata 20.11절 STD164–STD166 — UE FLevelEditorToolBar). 등록부
// 메뉴 둘(왼쪽 `Shell.MainToolBar`, 오른쪽 `Shell.MainToolBar.Settings`)로 Slim 툴바 둘을 지어 독
// 영역 위 고정 줄(셸 내용의 툴바 자리)에 [왼쪽 Fill, 오른쪽 Auto]로 놓는다. 툴바는 지을 때 한 번
// 채우므로 등록부가 바뀌면 다음 프레임에 둘 다 다시 짓는다(실패하면 Error 뒤 앞 툴바를 둔다).
// 셸 항목(File: Save Current Level 명령·Browse Level, Play: Tryout Play·Resume·Pause·Skip·Stop
// 명령 — 35.13절 5·35.14절 4, Content: Add 콤보와 그 메뉴의 Get Content — 36장 36.3절 16, Settings
// 콤보)은 Register가 자기 소유자 토큰으로 더한다. 채우기 문맥에는 주 창 명령 목록과
// LevelEditorMenuContext(기능 모듈 동적 묶음용)가 있다.
//
// 사용(셸 RunWindows): Register는 주 메뉴 등록과 함께, Build는 주 창을 조립한 뒤 부른다.
//   ShellToolBar toolBar(allocator, menus, levels, tryout, assetBrowsing, shaper,
//                        {.levels = &levels.Session(), .types = &types, .tryout = &tryout});
//   (void)toolBar.Register();
//   ...
//   (void)toolBar.Build(primary.App(), content.toolBar);
//
// 수명: 등록부·레벨·Tryout·에셋 찾아가기·Application은 이 객체보다 오래 산다(창 집합보다 나중에
// 만들어 먼저 부순다). 소유 스레드 전용이다.
class ShellToolBar final : public MenuRegistryListener {
public:
    ShellToolBar(Allocator& allocator, MenuRegistry& registry, ShellLevels& levels,
                 ShellTryout& tryout, ShellAssetBrowsing& assetBrowsing,
                 SharedPtr<ui::TextShaper> shaper, LevelEditorMenuContext menuContext) noexcept;
    ~ShellToolBar() noexcept override;

    ShellToolBar(const ShellToolBar&) = delete;
    ShellToolBar& operator=(const ShellToolBar&) = delete;

    // 툴바 메뉴 둘·설정 콤보 메뉴와 셸 묶음·항목을 등록한다. 두 번 부르면 AlreadyExists, 나머지는
    // 등록부 오류다(실패하면 더한 것을 모두 뺀다).
    Result<void> Register() noexcept;

    // 툴바를 지어 host에 넣고 등록부 관찰을 시작한다. 명령 항목은 레벨·Tryout의 주 창 명령 목록으로
    // 찾는다(ShellLevels·ShellTryout Initialize 뒤에 부른다 — 아니면 NotReady). 두 번 부르면
    // AlreadyExists, 툴바 메뉴가 등록되지 않았으면 NotFound, 나머지는 할당 오류다.
    Result<void> Build(ui::Application& app, const SharedPtr<ui::Overlay>& host) noexcept;

    // 지금 왼쪽·오른쪽 툴바다(Build 전이면 null — self-test). 다시 짓기 전까지만 쓴다.
    ui::ToolBar* Main() const noexcept {
        return main_.Get();
    }

    ui::ToolBar* Settings() const noexcept {
        return settings_.Get();
    }

    // 다음 프레임 다시 짓기를 기다리는지다(self-test).
    bool IsRebuildPending() const noexcept {
        return static_cast<bool>(rebuild_);
    }

    // Import Content를 할 수 있는지다(툴바가 지어졌고 경로 대화상자를 열 수 있음).
    bool CanImportContent() const noexcept;
    // Import Content다(UE FLevelEditorActionCallbacks::ImportContent): 폴더 경로 대화상자("Choose a
    // location to import the content into", 처음 /Game)를 열고 OK면 그 폴더로 ImportInto다.
    // 실패(Error·오류 대화상자)는 이 객체가 알린다. 오류: 할 수 없음 NotReady, 경로 대화상자 오류.
    Result<void> ImportContent() noexcept;

    // 셸 경로 대화상자가 열려 있는지다(self-test — Import Content를 연 뒤 본다).
    bool IsChoosingImportFolder() const noexcept;

    // 툴바 채우기 문맥의 레벨 편집 메뉴 문맥이다(Build 전이면 null — self-test).
    const LevelEditorMenuContext* MenuContext() const noexcept {
        return fill_.Find<LevelEditorMenuContext>();
    }

    void OnMenusChanged(MenuRegistry& registry, uint64 revision) noexcept override;

private:
    Result<void> RegisterEntries() noexcept;
    Result<SharedPtr<ui::ToolBar>> MakeToolBar(StringView menu, bool showLabels) noexcept;
    // 두 툴바로 줄을 짓는다(성공하면 main_·settings_·row_를 바꾼다).
    Result<SharedPtr<ui::Element>> MakeRow() noexcept;
    void Rebuild() noexcept;
    void BrowseLevel() noexcept;
    bool HasLevel() const noexcept;
    // Add 콤보·Add 메뉴 Get Content를 등록한다(ShellToolBarAdd.cpp).
    Result<void> RegisterAddEntries() noexcept;
    // Play Options 콤보와 그 메뉴를 등록한다(ShellToolBarPlayOptions.cpp — 44.4.1 4).
    Result<void> RegisterPlayOptionsEntries() noexcept;
    // Play Options 메뉴의 흐린 안내 글이다(폭 250에서 줄바꿈, 여백 (16, 3)).
    Result<SharedPtr<ui::Element>> MakePlayTip() noexcept;
    // Play Options 메뉴의 플레이어 수 칸이다. 지금 설정에서 시작하고 바꾸면 바로 저장한다.
    Result<SharedPtr<ui::Element>> MakePlayerCountBox() noexcept;
    // 고른 폴더로 임포트를 연다(실패면 Error와 오류 대화상자).
    void ImportInto(StringView folder) noexcept;
    void ShowImportError(StringView folder, ErrorCode error) noexcept;

    Allocator& allocator_;
    MenuRegistry& registry_;
    ShellLevels& levels_;
    ShellTryout& tryout_;
    ShellAssetBrowsing& assetBrowsing_;
    SharedPtr<ui::TextShaper> shaper_;
    MenuOwnerToken owner_;
    // 툴바 채우기 문맥이다(주 창 명령 목록·레벨 편집 메뉴 문맥).
    MenuFillContext fill_;
    LevelEditorMenuContext menuContext_;
    // Import Content 오류 대화상자다(하나만 연다).
    SharedPtr<ui::MessageDialog> message_;
    ui::Application* app_ = nullptr;
    SharedPtr<ui::Overlay> host_;
    SharedPtr<ui::Element> row_;
    SharedPtr<ui::ToolBar> main_;
    SharedPtr<ui::ToolBar> settings_;
    // 다음 프레임 다시 짓기 예약이다(놓으면 취소).
    SharedPtr<ui::UiTimer> rebuild_;
    bool listening_ = false;
};

} // namespace rocks::editor
