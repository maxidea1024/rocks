#include "GalleryWindow.h"

#include "MainMenu.h"

#include "ColorsPage.h"
#include "ContentBrowser/BrowserPage.h"
#include "ContentBrowser/BrowserDetails.h"
#include "IconsPage.h"
#include "Outliner/OutlinerPage.h"
#include "OutputLog/OutputLogView.h"
#include "ProjectSettings/ProjectSettingsView.h"
#include "TextPage.h"
#include "WebImages/WebImagesPage.h"

#include <Core/Diagnostics/Log.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Lists/TreeView.h>
#include <UiRemoteImage/RemoteImagePresenter.h>
#include <UiWindowHost/Text/FontTextShaper.h>

namespace rocks::ui::gallery {

namespace {

inline constexpr LogCategory LogGallery{"UiDemo.Gallery"};

bool IsActiveDropTarget(Element& root, const Element& target, const Element* hit) noexcept {
    return hit && hit->IsWithin(target) && target.IsInputPathActive(root, true, true);
}

// 탭을 만들다 실패한 단계를 남긴다(self-test·실행 실패의 원인을 바로 알 수 있게).
template <typename T>
Result<SharedPtr<DockManager>> Fail(StringView step, const Result<T>& failed) noexcept {
    Log::Error(LogGallery, "Gallery {Step} failed: {Error}", step,
               StringView(ErrorCodeName(failed.Error())));
    return Result<SharedPtr<DockManager>>::Failure(failed.Error());
}

// 웹 이미지 견본의 주소 바꾸기 실패를 원인과 함께 남긴다(버리지 않는다).
void WarnWebImage(const Result<void>& result, StringView action) noexcept {
    if (!result) {
        Log::Warning(LogGallery, "The gallery could not {Action}: {Error}", action,
                     ErrorCodeName(result.Error()));
    }
}

} // namespace

GalleryWindow::GalleryWindow(Allocator& allocator, FontText& text, const GalleryTextures& textures,
                             const VectorImageAtlas* icons, ColorThemeStore* colorThemes,
                             SharedPtr<LogBuffer> logBuffer, config::ConfigContext* config,
                             RemoteImagePresenter* remoteImages) noexcept
    : allocator_(allocator), strings_(allocator),
      context_{allocator, text, strings_, textures, icons, colorThemes, remoteImages},
      definitions_(allocator), bindings_(allocator), logBuffer_(Move(logBuffer)), config_(config) {
}

Result<SharedPtr<MenuBar>>
GalleryWindow::BuildMainMenu(Application& app, platform::Window& window,
                             const SharedPtr<DockManager>& area) noexcept {
    if (!commands_) {
        return Result<SharedPtr<MenuBar>>::Failure(ErrorCode::NotReady);
    }

    // 끌기 후보는 요소가 창에 붙을 때 스스로 등록한다(DragCandidateLink — 36.3절).
    return gallery::BuildMainMenu(context_, app, definitions_, *commands_, window, area,
                                  browserDock_, layout_.docking, &openProjectSettings_);
}

void GalleryWindow::SetProjectSettingsOpen(Delegate<void()>&& callback) noexcept {
    openProjectSettings_ = Move(callback);
}

Result<void> GalleryWindow::ShareDockShaper(DockManager& area) noexcept {
    if (!dockShaper_) {
        auto shaper = SharedPtr<FontTextShaper>::TryMake(allocator_, allocator_, context_.text);
        if (!shaper) {
            return Result<void>::Failure(shaper.Error());
        }

        dockShaper_ = shaper.Value();
    }

    area.SetTextShaper(dockShaper_);
    return Result<void>::Success();
}

Result<SharedPtr<DockManager>> GalleryWindow::CreateProjectSettings() noexcept {
    if (!projectSettings_) {
        auto shaper = SharedPtr<FontTextShaper>::TryMake(allocator_, allocator_, context_.text);
        if (!shaper) {
            return Result<SharedPtr<DockManager>>::Failure(shaper.Error());
        }

        auto view = SharedPtr<ProjectSettingsView>::TryMake(allocator_, allocator_, context_,
                                                            shaper.Value());
        if (!view) {
            return Result<SharedPtr<DockManager>>::Failure(view.Error());
        }

        auto initialized = view.Value()->Initialize();
        if (!initialized) {
            return Result<SharedPtr<DockManager>>::Failure(initialized.Error());
        }

        projectSettings_ = view.Value();
    }

    auto dock = SharedPtr<DockManager>::TryMake(allocator_, allocator_, DockTabMode::Fixed);
    if (!dock) {
        return dock;
    }

    if (auto shared = ShareDockShaper(*dock.Value()); !shared) {
        return Result<SharedPtr<DockManager>>::Failure(shared.Error());
    }

    auto added = AddTab(*dock.Value(), ProjectSettingsTab, projectSettings_);
    if (!added) {
        return Result<SharedPtr<DockManager>>::Failure(added.Error());
    }

    return dock;
}

const SharedPtr<CommandList>& GalleryWindow::Commands() const noexcept {
    return commands_;
}

const GalleryGrid* GalleryWindow::Widgets() const noexcept {
    return widgets_.grid.Get();
}

void GalleryWindow::LoadWebImage() noexcept {
    if (clearingCache_) {
        return;
    }

    auto& sample = widgets_.webImage;
    cacheMessage_ = {};
    const auto url = sample.url->Editor().GetText();
    WarnWebImage(context_.remoteImages->SetUrl(sample.image, url), "load the web image");
    WarnWebImage(context_.remoteImages->SetUrl(sample.customImage, url),
                 "load the custom web image");
}

void GalleryWindow::SetWebImageCacheStatus(bool clearing, StringView message) noexcept {
    clearingCache_ = clearing;
    cacheMessage_ = message;
    widgets_.webImage.load->SetEnabled(!clearing);
    widgets_.webImage.clear->SetEnabled(!clearing);
    webImages_->SetCacheStatus(clearing, message);
}

void GalleryWindow::ClearWebImageCache() noexcept {
    if (clearingCache_) {
        return;
    }

    auto begun = context_.remoteImages->BeginClearCache();
    if (!begun) {
        SetWebImageCacheStatus(false, ErrorCodeName(begun.Error()));
        return;
    }

    WarnWebImage(context_.remoteImages->SetUrl(widgets_.webImage.image, {}), "clear the web image");
    WarnWebImage(context_.remoteImages->SetUrl(widgets_.webImage.customImage, {}),
                 "clear the custom web image");
    webImages_->Reset();
    SetWebImageCacheStatus(true, "Clearing cache...");
}

bool GalleryWindow::PumpRemoteImages() noexcept {
    if (!context_.remoteImages) {
        return false;
    }

    const bool pending = context_.remoteImages->Pump();
    if (clearingCache_) {
        auto cleared = context_.remoteImages->PollClearCache();
        if (!cleared) {
            SetWebImageCacheStatus(false, ErrorCodeName(cleared.Error()));
        } else if (cleared.Value()) {
            SetWebImageCacheStatus(false, "Cache cleared");
        }
    }

    const bool batchPending = webImages_->Pump();
    const auto& sample = widgets_.webImage;
    StringView caption = cacheMessage_;
    if (caption.IsEmpty()) {
        if (sample.image->ShouldShowLoadingIndicator()) {
            caption = "Loading...";
        } else if (sample.image->State() == image::RemoteImageState::Failed) {
            caption = ErrorCodeName(sample.image->Error());
        }
    }

    if (caption != remoteCaption_ && context_.text.SetText(*sample.status, caption, NormalFont)) {
        remoteCaption_ = caption;
    }

    return pending || batchPending || clearingCache_;
}

const WidgetsPage& GalleryWindow::WidgetsSamples() const noexcept {
    return widgets_;
}

const DragDropPage& GalleryWindow::DragDrop() const noexcept {
    return dragDrop_;
}

const ChartsPage& GalleryWindow::Charts() const noexcept {
    return charts_;
}

EditorPartsPage& GalleryWindow::EditorParts() noexcept {
    return editorParts_;
}

BrowserView* GalleryWindow::ContentBrowser() const noexcept {
    return contentBrowser_.Get();
}

const SharedPtr<DockManager>& GalleryWindow::BrowserDocking() const noexcept {
    return browserDock_;
}

bool GalleryWindow::HandleOsFileDrop(DockManager& area, Vec2 position,
                                     Span<const String> paths) noexcept {
    if (paths.IsEmpty()) {
        return false;
    }

    Application* app = Application::Find(area);
    Element* hit = app ? app->HitTest(position) : nullptr;
    const bool browserAssets = contentBrowser_ && contentBrowser_->AssetView() &&
                               IsActiveDropTarget(area, *contentBrowser_->AssetView(), hit);
    const bool browserTree = contentBrowser_ && contentBrowser_->FolderTree() &&
                             IsActiveDropTarget(area, *contentBrowser_->FolderTree(), hit);
    const uint32 folder = (browserAssets || browserTree)
                              ? contentBrowser_->OsFileDropFolderAt(position, hit)
                              : BrowserNoItem;
    if (browserAssets || (browserTree && folder != BrowserNoItem)) {
        return contentBrowser_->DropFiles(paths, folder);
    }

    if (dragDrop_.sample && dragDrop_.sample->fileZone &&
        IsActiveDropTarget(area, *dragDrop_.sample->fileZone, hit)) {
        dragDrop_.sample->fileZone->ShowFiles(paths);
        return true;
    }

    return false;
}

bool GalleryWindow::UpdateOsFileDrag(DockManager& area, Vec2 position, bool active,
                                     bool* repaint) noexcept {
    Application* app = active ? Application::Find(area) : nullptr;
    Element* hit = app ? app->HitTest(position) : nullptr;
    const bool browserCandidate = active && contentBrowser_ && contentBrowser_->AssetView() &&
                                  contentBrowser_->AssetView()->IsInputPathActive(area, true);
    const bool zoneCandidate = active && dragDrop_.sample && dragDrop_.sample->fileZone &&
                               dragDrop_.sample->fileZone->IsInputPathActive(area, true);
    const bool assetArea =
        browserCandidate && IsActiveDropTarget(area, *contentBrowser_->AssetView(), hit);
    const bool treeArea = active && contentBrowser_ && contentBrowser_->FolderTree() &&
                          IsActiveDropTarget(area, *contentBrowser_->FolderTree(), hit);
    const uint32 folder = (assetArea || treeArea)
                              ? contentBrowser_->OsFileDropFolderAt(position, hit)
                              : BrowserNoItem;
    const bool browser =
        (assetArea && (folder != BrowserNoItem ||
                       contentBrowser_->CurrentFolder() != contentBrowser_->Model().RootId())) ||
        (treeArea && folder != BrowserNoItem);
    const bool zone = zoneCandidate && IsActiveDropTarget(area, *dragDrop_.sample->fileZone, hit);
    if (contentBrowser_) {
        const bool overAssets = browser && assetArea && folder == BrowserNoItem;
        const bool showAssetCandidate = browserCandidate && !(browser && folder != BrowserNoItem);
        if (repaint && (contentBrowser_->IsOsFileDragOver() != overAssets ||
                        contentBrowser_->IsOsFileDragCandidate() != showAssetCandidate)) {
            *repaint = true;
        }

        contentBrowser_->SetOsFileDragState(showAssetCandidate, overAssets);
        if (contentBrowser_->SetOsFileDropFolder(browser ? folder : BrowserNoItem,
                                                 browser && treeArea) &&
            repaint) {
            *repaint = true;
        }
    }

    if (dragDrop_.sample && dragDrop_.sample->fileZone) {
        const auto previous = dragDrop_.sample->fileZone->Verdict();
        if (repaint && previous.ValueOr(false) != zone) {
            *repaint = true;
        }

        dragDrop_.sample->fileZone->SetOsFileDragCandidate(zoneCandidate);
        dragDrop_.sample->fileZone->SetOsFileDragOver(zone);
    }

    return browser || zone;
}

OutputLogView* GalleryWindow::OutputLog() const noexcept {
    return outputLog_.Get();
}

GalleryRichTextSamples& GalleryWindow::RichText() noexcept {
    return richText_;
}

OutlinerView* GalleryWindow::Outliner() const noexcept {
    return outliner_.Get();
}

const TextInputSamples& GalleryWindow::TextInput() const noexcept {
    return widgets_.textInput;
}

const CheckSamples& GalleryWindow::Checks() const noexcept {
    return widgets_.checks;
}

const NumericInputSamples& GalleryWindow::NumericInput() const noexcept {
    return widgets_.numeric;
}

const SharedPtr<ComboBox>& GalleryWindow::ComboSample() const noexcept {
    return widgets_.combo;
}

const GalleryGrid* GalleryWindow::Layout() const noexcept {
    return layout_.grid.Get();
}

const SharedPtr<DockManager>& GalleryWindow::LayoutDocking() const noexcept {
    return layout_.docking;
}

Result<void> GalleryWindow::AddTab(DockManager& area, StringView id,
                                   const SharedPtr<Element>& content) noexcept {
    // 탭 이름은 UE TabTextStyle(NormalText)이고 색은 탭 상태 전경색을 따른다. 탭 역할은 UE
    // 갤러리처럼 Panel이다.
    auto header = MakeText(context_, id);
    if (!header) {
        return Result<void>::Failure(header.Error());
    }

    auto registered = area.RegisterTab({id, header.Value(), content, DockRole::Panel, true});
    if (!registered) {
        return registered;
    }

    return area.OpenTab(id);
}

Result<SharedPtr<DockManager>> GalleryWindow::Create(Span<const WebImageSample> catalog) noexcept {
    if (auto loaded = strings_.Load(); !loaded) {
        return Fail("string table", loaded);
    }

    auto list = SharedPtr<CommandList>::TryMake(allocator_, allocator_, definitions_, bindings_);
    auto area = SharedPtr<DockManager>::TryMake(allocator_, allocator_);
    if (const ErrorCode error = FirstError(list, area); error != ErrorCode::None) {
        return Result<SharedPtr<DockManager>>::Failure(error);
    }

    if (auto shared = ShareDockShaper(*area.Value()); !shared) {
        return Result<SharedPtr<DockManager>>::Failure(shared.Error());
    }

    commands_ = Move(list.Value());
    auto colors = BuildColorsPage(context_, DefaultThemeColors());
    if (!colors) {
        return Fail("colors page", colors);
    }

    auto text = BuildTextPage(context_, richText_);
    if (!text) {
        return Fail("text page", text);
    }

    auto widgets = BuildWidgetsPage(context_);
    if (!widgets) {
        return Fail("widgets page", widgets);
    }

    auto layout = BuildLayoutPage(context_);
    if (!layout) {
        return Fail("layout page", layout);
    }

    auto behavior = BuildBehaviorPage(context_);
    if (!behavior) {
        return Fail("behavior page", behavior);
    }

    auto effects = BuildEffectsPage(context_);
    if (!effects) {
        return Fail("effects page", effects);
    }

    auto iconsPage = BuildIconsPage(context_);
    if (!iconsPage) {
        return Fail("icons page", iconsPage);
    }

    widgets_ = Move(widgets.Value());
    layout_ = Move(layout.Value());
    behavior_ = Move(behavior.Value());
    effects_ = Move(effects.Value());
    DockManager& dock = *area.Value();
    auto result = AddTab(dock, ColorsTab, colors.Value());
    if (result) {
        result = AddTab(dock, TextTab, text.Value());
    }

    if (result) {
        result = AddTab(dock, WidgetsTab, widgets_.root);
    }

    if (result && context_.remoteImages) {
        widgets_.webImage.load->SetOnClicked(
            Delegate<void()>::CreateLambda([this]() noexcept { LoadWebImage(); }));
        widgets_.webImage.url->Editor().SetOnTextCommitted(
            Delegate<void(StringView, TextCommitReason)>::CreateLambda(
                [this](StringView, TextCommitReason reason) noexcept {
                    if (reason == TextCommitReason::Enter) {
                        LoadWebImage();
                    }
                }));
        widgets_.webImage.clear->SetOnClicked(
            Delegate<void()>::CreateLambda([this]() noexcept { ClearWebImageCache(); }));
        auto page = WebImagesPage::Create(
            context_, catalog,
            Delegate<void()>::CreateLambda([this]() noexcept { ClearWebImageCache(); }));
        if (!page) {
            return Fail("web images page", page);
        }

        webImages_ = Move(page.Value());
        result = AddTab(dock, WebImagesTab, webImages_->Root());
    }

    if (result) {
        result = AddTab(dock, LayoutTab, layout_.root);
    }

    if (result) {
        result = AddTab(dock, BehaviorTab, behavior_.root);
    }

    if (result) {
        result = AddTab(dock, EffectsTab, effects_.root);
    }

    if (result) {
        result = AddTab(dock, IconsTab, iconsPage.Value());
    }

    if (result) {
        auto dragDrop = BuildDragDropPage(context_);
        if (!dragDrop) {
            return Fail("drag and drop page", dragDrop);
        }

        dragDrop_ = Move(dragDrop.Value());
        result = AddTab(dock, DragDropTab, dragDrop_.root);
    }

    if (result) {
        auto charts = BuildChartsPage(context_);
        if (!charts) {
            return Fail("charts page", charts);
        }

        charts_ = Move(charts.Value());
        result = AddTab(dock, ChartsTab, charts_.root);
    }

    if (result) {
        auto editorParts = BuildEditorPartsPage(context_);
        if (!editorParts) {
            return Fail("editor parts page", editorParts);
        }

        editorParts_ = Move(editorParts.Value());
        result = AddTab(dock, EditorPartsTab, editorParts_.root);
    }

    if (result) {
        auto outliner = BuildOutlinerPage(context_);
        if (!outliner) {
            return Fail("outliner page", outliner);
        }

        outliner_ = outliner.Value();
        result = AddTab(dock, OutlinerTab, outliner_);
    }

    if (result) {
        auto browser = BuildContentBrowserPage(context_);
        if (!browser) {
            return Fail("content browser page", browser);
        }

        contentBrowser_ = browser.Value();
        auto browserDock = SharedPtr<DockManager>::TryMake(allocator_, allocator_);
        auto assetsHeader = MakeText(context_, BrowserAssetsTab);
        auto detailsHeader = MakeText(context_, DetailsTab);
        if (!browserDock) {
            return Fail("content browser dock", browserDock);
        }

        if (auto shared = ShareDockShaper(*browserDock.Value()); !shared) {
            return Fail("content browser dock shaper", shared);
        }

        if (!assetsHeader) {
            return Fail("content browser assets tab label", assetsHeader);
        }

        if (!detailsHeader) {
            return Fail("content browser details tab label", detailsHeader);
        }

        browserDock_ = browserDock.Value();
        contentBrowser_->SetDetailsDock(browserDock_.Get());
        result = browserDock_->RegisterTab(
            {BrowserAssetsTab, assetsHeader.Value(), contentBrowser_, DockRole::Panel, true});
        if (result) {
            result = browserDock_->RegisterTab({DetailsTab, detailsHeader.Value(),
                                                contentBrowser_->Details(), DockRole::Panel, true});
        }

        if (result) {
            result = browserDock_->OpenTab(BrowserAssetsTab);
        }

        if (result) {
            result = browserDock_->Dock(DetailsTab, BrowserAssetsTab, DockSide::Right,
                                        BrowserDetailsFraction);
        }

        if (result) {
            result = AddTab(dock, ContentBrowserTab, browserDock_);
        }
    }

    if (result) {
        auto shaper = SharedPtr<FontTextShaper>::TryMake(allocator_, allocator_, context_.text);
        auto output =
            SharedPtr<OutputLogView>::TryMake(allocator_, allocator_, logBuffer_, config_);
        if (!shaper) {
            return Fail("output log text shaper", shaper);
        }

        if (!output) {
            return Fail("output log view", output);
        }

        result = output.Value()->Initialize(shaper.Value());
        if (result) {
            outputLog_ = output.Value();
            result = AddTab(dock, OutputLogTab, outputLog_);
        }
    }

    // UE SetForegroundTab("Starship Widgets")다.
    if (result) {
        result = dock.ActivateTab(WidgetsTab);
    }

    if (!result) {
        return Fail("tab registration", result);
    }

    return area;
}

} // namespace rocks::ui::gallery
