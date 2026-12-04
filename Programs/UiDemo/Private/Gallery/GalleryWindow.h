#pragma once

#include "BehaviorPage.h"
#include "Charts/ChartsPage.h"
#include "DragDrop/DragDropPage.h"
#include "EditorParts/EditorPartsPage.h"
#include "EffectsPage.h"
#include "LayoutPage.h"
#include "RichText/GalleryRichTextSamples.h"
#include "WebImages/WebImageCatalog.h"
#include "WidgetsPage.h"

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
//   auto area = gallery.Create();
//   UiWindowSet windows(allocator, renderer, gallery.Commands(), icons, makeTitle);
//   auto primary = windows.Add(Move(window), area.Value(), title);
//   DockWindowController docks(allocator, windows);
//   (void)docks.Attach(*primary.Value(), area.Value());
//   (void)windows.Run();
namespace rocks::config {

class ConfigContext;
}

namespace rocks::ui::gallery {

class BrowserView;
class OutlinerView;
class LogBuffer;
class OutputLogView;
class ProjectSettingsView;
class WebImagesPage;

class GalleryWindow {
public:
    // 탭 ID다(레이아웃 저장에도 쓴다). UE 갤러리 탭 이름을 따른다.
    static constexpr StringView ColorsTab = "Colors";
    static constexpr StringView TextTab = "Text";
    static constexpr StringView WidgetsTab = "Widgets";
    static constexpr StringView WebImagesTab = "Web Images";
    static constexpr StringView LayoutTab = "Layout";
    static constexpr StringView BehaviorTab = "Behavior";
    static constexpr StringView EffectsTab = "Effects";
    static constexpr StringView IconsTab = "Icons";
    static constexpr StringView DragDropTab = "Drag & Drop";
    static constexpr StringView ChartsTab = "Charts";
    static constexpr StringView EditorPartsTab = "Editor Parts";
    static constexpr StringView OutlinerTab = "Outliner";
    static constexpr StringView ContentBrowserTab = "Content Browser";
    static constexpr StringView DetailsTab = "Details";
    static constexpr StringView BrowserAssetsTab = "Assets";
    static constexpr StringView OutputLogTab = "Output Log";
    static constexpr StringView TopLevelTabs[] = {
        ColorsTab,      TextTab,     WidgetsTab,        WebImagesTab, LayoutTab,
        BehaviorTab,    EffectsTab,  IconsTab,          DragDropTab,  ChartsTab,
        EditorPartsTab, OutlinerTab, ContentBrowserTab, OutputLogTab};

    // icons는 Icons 탭이 보일 SVG 아이콘 목록이다(없으면 빈 탭). colorThemes는 색 선택기의 테마
    // 저장소다(없으면 테마 막대 없음). 둘 다 창보다 오래 살아야 한다.
    GalleryWindow(Allocator& allocator, FontText& text, const GalleryTextures& textures,
                  const VectorImageAtlas* icons, ColorThemeStore* colorThemes,
                  SharedPtr<LogBuffer> logBuffer, config::ConfigContext* config,
                  RemoteImagePresenter* remoteImages = nullptr) noexcept;

    // 문자열 표를 읽고 탭을 만든다. 문자열 파일이 없으면 NotFound다.
    Result<SharedPtr<DockManager>>
    Create(Span<const WebImageSample> catalog = WebImageCatalog()) noexcept;
    const SharedPtr<CommandList>& Commands() const noexcept;
    // 주 메뉴(File·Edit·View·Help)를 만든다(Create 뒤 — MainMenu.h). 명령은 갤러리 명령 목록에
    // 들어가 단축키로도 실행된다. 한 번만 부른다.
    Result<SharedPtr<MenuBar>> BuildMainMenu(Application& app, platform::Window& window,
                                             const SharedPtr<DockManager>& area) noexcept;
    void SetProjectSettingsOpen(Delegate<void()>&& callback) noexcept;
    Result<SharedPtr<DockManager>> CreateProjectSettings() noexcept;

    // 탭의 행 격자와 배치 탭의 도킹 영역이다(Create 뒤에만 유효하다 — self-test가 쓴다).
    const GalleryGrid* Widgets() const noexcept;
    // Widgets 탭 견본 전체다(에디터 기본 부품 self-test — 31.8절).
    const WidgetsPage& WidgetsSamples() const noexcept;
    bool PumpRemoteImages() noexcept;
    WebImagesPage* WebImages() const noexcept {
        return webImages_.Get();
    }

    // 견본 Outliner 본체다(26.14절 — self-test 접근자).
    OutlinerView* Outliner() const noexcept;
    // 견본 Content Browser 본체다(26.14절 — self-test 접근자).
    BrowserView* ContentBrowser() const noexcept;
    const SharedPtr<DockManager>& BrowserDocking() const noexcept;
    bool HandleOsFileDrop(DockManager& area, Vec2 position, Span<const String> paths) noexcept;
    bool UpdateOsFileDrag(DockManager& area, Vec2 position, bool active,
                          bool* repaint = nullptr) noexcept;
    OutputLogView* OutputLog() const noexcept;
    // Text 탭 리치 텍스트 견본이다(Docs/Design/UiToolkit 27.13절 — self-test 접근자).
    GalleryRichTextSamples& RichText() noexcept;
    // 끌어 놓기 탭 견본이다(Docs/Design/UiToolkit 29.6절 — self-test 접근자).
    const DragDropPage& DragDrop() const noexcept;
    // 차트 탭 견본이다(Docs/Design/UiToolkit 30.5절 — self-test 접근자).
    const ChartsPage& Charts() const noexcept;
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
    WidgetsPage widgets_{};
    SharedPtr<WebImagesPage> webImages_;
    StringView remoteCaption_;
    StringView cacheMessage_;
    bool clearingCache_ = false;
    LayoutPage layout_{};
    BehaviorPage behavior_{};
    EffectsPage effects_{};
    DragDropPage dragDrop_{};
    ChartsPage charts_{};
    EditorPartsPage editorParts_{};
    SharedPtr<OutlinerView> outliner_;
    SharedPtr<BrowserView> contentBrowser_;
    SharedPtr<DockManager> browserDock_;
    SharedPtr<LogBuffer> logBuffer_;
    SharedPtr<OutputLogView> outputLog_;
    SharedPtr<ProjectSettingsView> projectSettings_;
    Delegate<void()> openProjectSettings_;
    config::ConfigContext* config_ = nullptr;
    GalleryRichTextSamples richText_;
};

} // namespace rocks::ui::gallery
