#pragma once

#include "BehaviorPage.h"
#include "Charts/ChartsPage.h"
#include "Code/CodePage.h"
#include "Curves/CurvesPage.h"
#include "DragDrop/DragDropPage.h"
#include "EditorParts/EditorPartsPage.h"
#include "EffectsPage.h"
#include "FontAssetSample.h"
#include "LayoutPage.h"
#include "GameUi/GameUiPage.h"
#include "Lists/ListsPage.h"
#include "RichText/GalleryRichTextSamples.h"
#include "Timeline/TimelinePage.h"
#include "WebImages/PresenterWebImageLoader.h"
#include "WebImages/WebImageCatalog.h"
#include "WidgetsPage.h"

#include <Core/Diagnostics/RingLogSink.h>
#include <UiFramework/Application/Commands.h>
#include <PlatformWindow/Window.h>
#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/Menus/MenuBar.h>

// UI 갤러리 창이다(UE SStarshipGallery, Docs/Design/UiToolkit 16장). 탭 묶음 하나에 "Colors"·
// "Text"·"Widgets"·"Layout"·"Behavior"·"Effects"를 두고 UE처럼 "Widgets"를 앞에 연다. 창이 열려
// 있는 동안 탭들의 콜백이 참조하는 상태(글꼴·문자열 표·공용 문맥)를 소유하므로 탭 내용보다 오래
// 살아야 한다.
//
// 사용 예:
//   gallery::GalleryWindow gallery(allocator, text);
//   auto area = gallery.Create(catalog.Samples());
//   UiWindowSet windows(allocator, renderer, gallery.Commands(), icons, makeTitle);
//   auto primary = windows.Add(Move(window), area.Value(), title);
//   DockWindowController docks(allocator, windows);
//   (void)docks.Attach(*primary.Value(), area.Value());
//   (void)windows.Run();
namespace rocks::config {

class ConfigContext;
}

namespace rocks::ui {

class NotificationList;

} // namespace rocks::ui

namespace rocks::ui::gallery {

class OutputLogView;
class ProjectSettingsView;
class WebBrowserPage;
class WebImagesPage;

class GalleryWindow {
public:
    // 탭 ID다(레이아웃 저장에도 쓴다). UE 갤러리 탭 이름을 따른다.
    static constexpr StringView ColorsTab = "Colors";
    static constexpr StringView TextTab = "Text";
    static constexpr StringView WidgetsTab = "Widgets";
    static constexpr StringView WebImagesTab = "Web Images";
    static constexpr StringView WebBrowserTab = "Web Browser";
    static constexpr StringView ListsTab = "Lists";
    static constexpr StringView LayoutTab = "Layout";
    static constexpr StringView BehaviorTab = "Behavior";
    static constexpr StringView EffectsTab = "Effects";
    static constexpr StringView IconsTab = "Icons";
    static constexpr StringView DragDropTab = "Drag & Drop";
    static constexpr StringView ChartsTab = "Charts";
    static constexpr StringView CurvesTab = "Curves";
    static constexpr StringView TimelineTab = "Timeline";
    static constexpr StringView CodeTab = "Code";
    static constexpr StringView EditorPartsTab = "Editor Parts";
    static constexpr StringView OutputLogTab = "Output Log";
    static constexpr StringView GameUiTab = "Game UI";
    // 프로젝트 설정 창의 제목이자 그 창 안 탭 이름이다(16.11절).
    static constexpr StringView ProjectSettingsTab = "Project Settings";
    static constexpr StringView TopLevelTabs[] = {
        ColorsTab, TextTab,     WidgetsTab, WebImagesTab,   WebBrowserTab, ListsTab,
        LayoutTab, BehaviorTab, EffectsTab, IconsTab,       DragDropTab,   ChartsTab,
        CurvesTab, TimelineTab, CodeTab,    EditorPartsTab, OutputLogTab,  GameUiTab};

    // icons는 Icons 탭이 보일 SVG 아이콘 목록이다(없으면 빈 탭). colorThemes는 색 선택기의 테마
    // 저장소다(없으면 테마 막대 없음). materials는 Effects 탭 UI Material 묶음의
    // 머티리얼이다(없으면 안내 글자 — 41.15절 b7b1). 모두 창보다 오래 살아야 한다.
    GalleryWindow(Allocator& allocator, FontText& text, const GalleryTextures& textures,
                  const VectorImageAtlas* icons, ColorThemeStore* colorThemes,
                  SharedPtr<RingLogSink> logSink, config::ConfigContext* config,
                  RemoteImagePresenter* remoteImages = nullptr,
                  GalleryMaterials* materials = nullptr) noexcept;
    // Game UI 견본의 화면·위젯을 명시로 놓는다(해체 통지가 빠지지 않게 — 39.3.1절).
    ~GalleryWindow() noexcept;

    GalleryWindow(const GalleryWindow&) = delete;
    GalleryWindow& operator=(const GalleryWindow&) = delete;

    // 문자열 표를 읽고 탭을 만든다. catalog는 Web Images 탭 견본이며 창보다 오래 살아야 한다
    // (WebImageCatalog::Samples 또는 시험 견본). 문자열 파일이 없으면 NotFound다.
    Result<SharedPtr<DockManager>> Create(Span<const WebImageSample> catalog) noexcept;
    const SharedPtr<CommandList>& Commands() const noexcept;
    // 주 메뉴(File·Edit·View·Help)를 만든다(Create 뒤 — MainMenu.h). 명령은 갤러리 명령 목록에
    // 들어가 단축키로도 실행된다. 한 번만 부른다.
    Result<SharedPtr<MenuBar>> BuildMainMenu(Application& app, platform::Window& window,
                                             const SharedPtr<DockManager>& area) noexcept;
    // View > Project Settings... 메뉴가 부를 함수다(창을 여는 쪽 — DemoProjectSettingsWindow). 빈
    // delegate는 메뉴를 끈다. 창보다 먼저 사라지는 대상이면 그 전에 비워야 한다.
    void SetProjectSettingsOpen(Delegate<void()>&& callback) noexcept;
    // 프로젝트 설정 창의 내용(탭 하나인 고정 도킹 영역)을 만든다(16.11절). 보기는 처음 한 번 만들고
    // 다시 부르면 같은 보기를 새 영역에 담는다. 할당 실패는 그 오류다.
    Result<SharedPtr<DockManager>> CreateProjectSettings() noexcept;
    // 창 하나의 알림 목록을 만든다(Docs/Design/UiToolkit 41.2절 — 갤러리 글꼴·창 세션 클립보드).
    // 창 내용 Overlay 맨 위에 두고 그 창 Application에 단다.
    Result<SharedPtr<NotificationList>> MakeNotificationList() noexcept;
    // 갤러리 글꼴로 셰이핑하는 새 shaper다(키 보기 viewer처럼 제 레이블을 만드는 도구가 쓴다). 할당
    // 실패는 그 오류다.
    Result<SharedPtr<TextShaper>> MakeTextShaper() noexcept;

    // 탭의 행 격자와 배치 탭의 도킹 영역이다(Create 뒤에만 유효하다 — self-test가 쓴다).
    const GalleryGrid* Widgets() const noexcept;
    // Widgets 탭 견본 전체다(에디터 기본 부품 self-test — 31.8절).
    const WidgetsPage& WidgetsSamples() const noexcept;
    // 웹 이미지 결과를 화면에 올린다(프레임마다 — 원격 이미지 presenter가 없으면 거짓). 올린
    // 것이 있으면 참(다시 그린다).
    bool PumpRemoteImages() noexcept;
    // 갤러리 견본 문맥이다(창 밖 견본 페이지를 만드는 self-test 접근자 — 16.12절 295).
    GalleryContext& Context() noexcept {
        return context_;
    }

    // Web Images 탭 견본이다(self-test 접근자).
    WebImagesPage* WebImages() const noexcept {
        return webImages_.Get();
    }

    // Output Log 탭 견본이다(self-test 접근자).
    OutputLogView* OutputLog() const noexcept;
    // Text 탭 리치 텍스트 견본이다(Docs/Design/UiToolkit 27.13절 — self-test 접근자).
    GalleryRichTextSamples& RichText() noexcept;
    // Text 탭 글꼴 에셋 견본이다(Docs/Design/Font 14.7절 — self-test 접근자).
    const FontAssetSample& FontAssets() const noexcept;
    // 끌어 놓기 탭 견본이다(Docs/Design/UiToolkit 29.6절 — self-test 접근자).
    const DragDropPage& DragDrop() const noexcept;
    // 차트 탭 견본이다(Docs/Design/UiToolkit 30.5절 — self-test 접근자).
    const ChartsPage& Charts() const noexcept;
    // 곡선 탭과 타임라인 탭 견본이다(Docs/Design/UiToolkit 53.12.9절 — self-test 접근자).
    const CurvesPage& Curves() const noexcept;
    const TimelinePage& Timeline() const noexcept;
    // 코드 탭 견본이다(Docs/Design/UiToolkit 53.13.7절 — self-test 접근자).
    const CodePage& Code() const noexcept;
    // Lists 탭 견본이다(39.2절 — self-test 접근자).
    const ListsPage& Lists() const noexcept;
    // Game UI 탭 견본이다(39.3절 — self-test 접근자).
    const GameUiPage& GameUi() const noexcept;
    // Effects 탭 견본이다(UI Material 묶음 — 41.15절 b7b1, self-test 접근자).
    const EffectsPage& Effects() const noexcept;
    // 에디터 부품 탭 견본이다(Docs/Design/UiToolkit 32.5절 — self-test 접근자).
    EditorPartsPage& EditorParts() noexcept;
    const TextInputSamples& TextInput() const noexcept;
    const CheckSamples& Checks() const noexcept;
    const NumericInputSamples& NumericInput() const noexcept;
    const SharedPtr<ComboBox>& ComboSample() const noexcept;
    const GalleryGrid* Layout() const noexcept;
    const SharedPtr<DockManager>& LayoutDocking() const noexcept;

private:
    Result<void> AddTab(DockManager& area, StringView id,
                        const SharedPtr<Element>& content) noexcept;

    void LoadWebImage() noexcept;
    void ClearWebImageCache() noexcept;
    void SetWebImageCacheStatus(bool clearing, StringView message) noexcept;

    Allocator& allocator_;
    GalleryStrings strings_;
    GalleryContext context_;
    CommandSet definitions_;
    BindingManager bindings_;
    SharedPtr<CommandList> commands_;
    // Game UI 탭의 Widget 층 호스트다(39.3.1절 — 탭 내용보다 먼저 만들고 나중에 부순다).
    UniquePtr<GalleryWidgetHost> widgetHost_;
    WidgetsPage widgets_{};
    // Web Images 탭의 이미지 경계다(공유 presenter — 페이지보다 먼저 만들고 나중에 부순다).
    UniquePtr<PresenterWebImageLoader> webImageLoader_;
    SharedPtr<WebImagesPage> webImages_;
    SharedPtr<WebBrowserPage> webBrowser_;
    ListsPage lists_{};
    StringView remoteCaption_;
    StringView cacheMessage_;
    bool clearingCache_ = false;
    LayoutPage layout_{};
    BehaviorPage behavior_{};
    EffectsPage effects_{};
    DragDropPage dragDrop_{};
    ChartsPage charts_{};
    CurvesPage curves_{};
    TimelinePage timeline_{};
    CodePage code_{};
    EditorPartsPage editorParts_{};
    SharedPtr<RingLogSink> logSink_;
    SharedPtr<OutputLogView> outputLog_;
    SharedPtr<ProjectSettingsView> projectSettings_;
    GameUiPage gameUi_{};
    // 도킹 영역 탭 머리 글자(닫기 툴팁)용 셰이퍼다(처음 쓸 때 만든다).
    SharedPtr<TextShaper> dockShaper_;
    // dockShaper_를 만들고 area에 준다. 할당 실패는 그 오류다.
    Result<void> ShareDockShaper(DockManager& area) noexcept;
    Delegate<void()> openProjectSettings_;
    config::ConfigContext* config_ = nullptr;
    GalleryRichTextSamples richText_;
    FontAssetSample fontAssets_;
};

} // namespace rocks::ui::gallery
