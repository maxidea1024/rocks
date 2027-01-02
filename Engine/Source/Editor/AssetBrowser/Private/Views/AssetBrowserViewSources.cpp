#include "../AssetBrowserLog.h"
#include "AssetBrowserFolderRow.h"
#include "AssetBrowserFolderSource.h"
#include "AssetBrowserSourceArea.h"
#include "AssetBrowserTexts.h"
#include "AssetBrowserView.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <Localization/Loc.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Layout/ExpandableArea.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/Separator.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Layout/Splitter.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Lists/TreeView.h>
#include <UiFramework/Menus/MenuBuilder.h>

// 왼쪽 소스 패널이다(Docs/Design/RocksStrata 22.5.1절): 폭, 보이기, 펼침 영역, 폴더 검색.
namespace rocks::editor {

namespace {

// UE SContentBrowser·SContentBrowserSourceTree 수치다.
constexpr float TopLineThickness = 2.0f;
constexpr float PanelGap = 2.0f;
constexpr Vec4 SourcesPadding{2.0f, 2.0f, 2.0f, 2.0f};
constexpr float SourcesDefaultWidth = 230.0f;
constexpr float SourcesMinimumWidth = 20.0f;
constexpr float AreaGap = 2.0f;
constexpr float AreaHitSize = 8.0f;
constexpr float AreaHeaderHeight = 32.0f;
constexpr float AreaMinimumBody = 88.0f;
constexpr float FavoritesAreaShare = 0.2f;
constexpr float ProjectAreaShare = 0.8f;
// 세로로 쌓은 영역의 번호다.
constexpr usize FavoritesAreaSlot = 0;
constexpr usize ProjectAreaSlot = 1;

constexpr TextLiteral ShowSectionText = Loc("AssetBrowser.Settings.Show", "Show");
constexpr TextLiteral SourcesPanelText = Loc("AssetBrowser.Settings.SourcesPanel", "Sources Panel");
constexpr TextLiteral SourcesPanelToolTipText =
    Loc("AssetBrowser.Settings.SourcesPanel.ToolTip", "Show or hide the sources panel");

void WarnSourcesFailure(const Result<void>& result, StringView action) noexcept {
    if (!result) {
        Log::Warning(LogAssetBrowser, "The Asset Browser could not {Action} ({Error})", action,
                     ErrorCodeName(result.Error()));
    }
}

// 설정에 적힌 폭이다. 쓸 수 없는 값이면 기본 폭이다.
float UsableSourcesWidth(float width) noexcept {
    return math::IsFinite(width) && width >= SourcesMinimumWidth ? width : SourcesDefaultWidth;
}

// 경로의 마지막 이름이다. dropExtension이면 확장자를 뺀다.
StringView LeafName(StringView path, bool dropExtension) noexcept {
    usize begin = 0;
    usize end = path.ByteCount();
    while (end > 0 && (path.Data()[end - 1] == '/' || path.Data()[end - 1] == '\\')) {
        --end;
    }

    for (usize at = end; at > 0; --at) {
        const char value = path.Data()[at - 1];
        if (value == '/' || value == '\\') {
            begin = at;
            break;
        }
    }

    if (dropExtension) {
        for (usize at = end; at > begin + 1; --at) {
            if (path.Data()[at - 1] == '.') {
                end = at - 1;
                break;
            }
        }
    }

    return path.SliceBytes(begin, end - begin);
}

} // namespace

Text AssetBrowserView::ProjectAreaTitle() const noexcept {
    // 엔진만 열었으면 프로젝트 이름이 없다.
    if (engineOnly_) {
        return AssetBrowserEngineRootText;
    }

    const StringView file = session_.ProjectFile();
    const StringView name =
        file.IsEmpty() ? LeafName(session_.Layout().Root(), false) : LeafName(file, true);
    return name.IsEmpty() ? Text(AssetBrowserGameRootText) : Text::FromValue(name);
}

Result<void> AssetBrowserView::BuildSources() noexcept {
    auto source = SharedPtr<AssetBrowserFolderSource>::TryMake(allocator_, *this);
    auto line = SharedPtr<ui::Separator>::TryMake(allocator_, allocator_);
    auto splitter = SharedPtr<ui::Splitter>::TryMake(allocator_, allocator_);
    auto box = SharedPtr<ui::SizeBox>::TryMake(allocator_, allocator_);
    auto panel = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto areas = SharedPtr<ui::Splitter>::TryMake(allocator_, allocator_);
    auto project = SharedPtr<AssetBrowserSourceArea>::TryMake(allocator_, allocator_, shaper_);
    if (!source || !line || !splitter || !box || !panel || !areas || !project) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    folderSource_ = source.Value();
    auto tree = SharedPtr<ui::TreeView>::TryMake(allocator_, allocator_, *folderSource_);
    if (!tree) {
        return Result<void>::Failure(tree.Error());
    }

    auto favorites = MakeFavoritesArea();
    if (!favorites) {
        return Result<void>::Failure(favorites.Error());
    }

    // 폴더는 늘 하나가 골라져 있다(UE SPathView ClearSelectionOnClick(false)).
    tree.Value()->SetClearsSelectionOnEmptyPress(false);
    tree.Value()->SetHighlightsSelectionAncestors(true);
    AssetBrowserView* self = this;
    const AssetBrowserUserSettings& saved = preferences_.Values();
    const bool expanded = saved.expandProject;
    sourcesWidth_ = UsableSourcesWidth(saved.sourcesWidth);
    auto ready = tree.Value()->SetRowHeight(AssetBrowserFolderRowHeight);
    if (ready) {
        ready = project.Value()->Initialize(
            {.title = ProjectAreaTitle(),
             .body = tree.Value(),
             .expanded = expanded,
             .onSearch = Delegate<void(StringView)>::CreateLambda(
                 [self](StringView text) noexcept { self->SetFolderSearch(text); }),
             .onExpansionChanged = Delegate<void(bool)>::CreateLambda(
                 [self](bool open) noexcept { self->ApplyProjectExpansion(open); })});
    }

    // 영역 사이는 어두운 바탕이 보이는 2 px이고, 잡는 너비는 더 넓다.
    areas.Value()->SetOrientation(ui::StackDirection::Vertical);
    ui::SplitterStyle areaStyle = ui::DefaultSplitterStyle();
    areaStyle.handle = ui::StyleBrush::Color(ui::ThemeSlot::Recessed);
    areaStyle.handleHighlight = ui::StyleBrush::None();
    areaStyle.handleSize = AreaGap;
    areaStyle.hitSize = AreaHitSize;
    if (ready) {
        ready = areas.Value()->SetStyle(areaStyle);
    }

    if (ready) {
        ready = areas.Value()->SetMinimumSlotSize(AreaHeaderHeight);
    }

    if (ready) {
        ready = areas.Value()->AddSlot(favorites.Value(), {.value = FavoritesAreaShare});
    }

    if (ready) {
        ready = areas.Value()->AddSlot(project.Value(), {.value = ProjectAreaShare});
    }

    if (ready) {
        ready = panel.Value()->Construct({.content = areas.Value(), .padding = SourcesPadding});
    }

    if (ready) {
        ready = panel.Value()->SetStyleBrush(ui::StyleBrush::Color(ui::ThemeSlot::Panel));
    }

    if (ready) {
        ready = box.Value()->SetWidthOverride(sourcesWidth_);
    }

    if (ready) {
        ready = box.Value()->TryAddChild(panel.Value());
    }

    splitter.Value()->SetOrientation(ui::StackDirection::Horizontal);
    ui::SplitterStyle style = ui::DefaultSplitterStyle();
    style.handleSize = PanelGap;
    if (ready) {
        ready = splitter.Value()->SetStyle(style);
    }

    if (ready) {
        ready = splitter.Value()->AddSlot(
            box.Value(), {.sizeRule = ui::SplitterSizeRule::SizeToContent,
                          .minSize = SourcesMinimumWidth,
                          .onResized = Delegate<void(float)>::CreateLambda(
                              [self](float width) noexcept { self->ResizeSources(width); })});
    }

    if (ready) {
        ready = line.Value()->SetThickness(TopLineThickness);
    }

    if (ready) {
        ready = stack_->TryAddSlot(line.Value(), {});
    }

    if (ready) {
        ready = stack_->TryAddSlot(splitter.Value(), ui::Fill(1));
    }

    if (!ready) {
        return ready;
    }

    // 폭은 끌기를 놓을 때 한 번 저장한다.
    splitter.Value()->SetOnFinishedResizing(Delegate<void()>::CreateLambda(
        [self]() noexcept { (void)self->preferences_.SetSourcesWidth(self->sourcesWidth_); }));
    // 트리에서 고르면 그 폴더로 간다(본체가 고른 것은 다시 가지 않는다).
    tree.Value()->SetOnSelectionChanged(
        Delegate<void(ui::SelectionCause)>::CreateLambda([self](ui::SelectionCause) noexcept {
            if (self->syncingFolders_) {
                return;
            }

            const Optional<uint64> key = self->folders_->SelectedKey();
            if (!key) {
                return;
            }

            const uint32 folder = *key == AssetBrowserAllViewKey
                                      ? AssetBrowserNoFolder
                                      : self->model_.FindFolderByViewKey(*key);
            if (*key != AssetBrowserAllViewKey && folder == AssetBrowserNoFolder) {
                Log::Warning(LogAssetBrowser, "The selected folder row {Key} is not in the model",
                             *key);
                return;
            }

            // 이름 짓는 중인 임시 폴더 행은 고르기만 한다(그 안으로 가지 않는다 — 36.3절 3).
            if (self->IsPendingFolder(*key)) {
                return;
            }

            if (folder != self->CurrentFolder()) {
                self->Navigate(folder, true);
            }
        }));
    folders_ = tree.Value();
    splitter_ = splitter.Value();
    sourcesBox_ = box.Value();
    sourceAreas_ = areas.Value();
    projectArea_ = project.Value();
    ShowFavoritesArea(saved.showFavorites);
    ShowSourcesPanel(saved.showSources);
    return Result<void>::Success();
}

void AssetBrowserView::ApplyAreaSizing() noexcept {
    if (!sourceAreas_) {
        return;
    }

    // 접은 영역은 머리 높이만, 빈 영역은 안내 높이만 쓴다(UE GetExpandedSizeRule).
    const auto apply = [this](usize slot, bool shares) noexcept {
        WarnSourcesFailure(
            sourceAreas_->SetSlotSizing(slot,
                                        shares ? ui::SplitterSizeRule::FractionOfParent
                                               : ui::SplitterSizeRule::SizeToContent,
                                        shares ? AreaHeaderHeight + AreaMinimumBody : 0.0f),
            "size a source area");
    };
    apply(FavoritesAreaSlot,
          ShowsFavorites() && favoritesArea_->IsExpanded() && !favoritesArea_->IsEmpty());
    apply(ProjectAreaSlot, projectArea_->IsExpanded());
}

void AssetBrowserView::ApplyProjectExpansion(bool expanded) noexcept {
    ApplyAreaSizing();
    // 저장하지 못한 까닭은 쓰기가 로그에 남긴다.
    (void)preferences_.SetExpandProject(expanded);
}

void AssetBrowserView::ResizeSources(float width) noexcept {
    sourcesWidth_ = math::Max(width, SourcesMinimumWidth);
    WarnSourcesFailure(sourcesBox_->SetWidthOverride(sourcesWidth_), "resize the sources panel");
}

bool AssetBrowserView::ShowsSources() const noexcept {
    return sourcesBox_ && sourcesBox_->GetVisibility() != ui::Visibility::Collapsed;
}

void AssetBrowserView::ShowSourcesPanel(bool show) noexcept {
    sourcesBox_->SetVisibility(show ? ui::Visibility::Visible : ui::Visibility::Collapsed);
}

void AssetBrowserView::ChooseShowSources(bool show) noexcept {
    (void)preferences_.SetShowSources(show);
    ShowSourcesPanel(show);
}

void AssetBrowserView::RevealFolderTree() noexcept {
    // 트리 행에서 이름을 짓거나 바꾸려면 행이 보여야 한다. 저장한 보이기 설정은 그대로다.
    projectArea_->SetSearching(false, 0);
    ShowSourcesPanel(true);
    projectArea_->Area()->SetExpanded(true);
}

void AssetBrowserView::AddShowMenu(ui::MenuBuilder& menu) noexcept {
    AssetBrowserView* self = this;
    menu.BeginSection(ShowSectionText);
    menu.AddEntry(SourcesPanelText, {.execute = Delegate<void()>::CreateLambda([self]() noexcept {
                                         self->ChooseShowSources(!self->ShowsSources());
                                     }),
                                     .isChecked = Delegate<bool()>::CreateLambda(
                                         [self]() noexcept { return self->ShowsSources(); }),
                                     .check = ui::MenuCheckKind::Check,
                                     .toolTip = Text(SourcesPanelToolTipText)});
    AddShowFavoritesEntry(menu);
}

void AssetBrowserView::SetFolderSearch(StringView text) noexcept {
    if (folderQuery_.View() == text) {
        return;
    }

    // 처음 거르기 전의 펼침을 적어 두었다가 검색을 비우면 되돌린다(UE SPathView).
    if (folderQuery_.IsEmpty()) {
        expandedBeforeSearch_.Clear();
        for (usize at = 0; at < model_.FolderCount(); ++at) {
            const uint64 key = model_.Folder(static_cast<uint32>(at))->viewKey;
            if (folders_->IsExpanded(key)) {
                WarnSourcesFailure(expandedBeforeSearch_.TryPushBack(key),
                                   "remember the expanded folders");
            }
        }
    }

    if (auto kept = folderQuery_.TryAssign(text); !kept) {
        WarnSourcesFailure(kept, "store the folder search");
        return;
    }

    if (folderQuery_.IsEmpty()) {
        folders_->CollapseAll();
        for (const uint64 key : expandedBeforeSearch_) {
            WarnSourcesFailure(folders_->SetExpanded(key, true), "restore an expanded folder");
        }

        expandedBeforeSearch_.Clear();
        SyncFolderTree();
        return;
    }

    SyncFolderTree();
    WarnSourcesFailure(folders_->ExpandAll(), "expand the matching folders");
}

void AssetBrowserView::UpdateFolderMatches() noexcept {
    folderMatches_.Clear();
    if (folderQuery_.IsEmpty()) {
        return;
    }

    const usize count = model_.FolderCount();
    if (auto sized = folderMatches_.TryResize(count); !sized) {
        // 거르지 못하면 모두 보인다.
        folderMatches_.Clear();
        WarnSourcesFailure(Result<void>::Failure(sized.Error()), "filter the folders");
        return;
    }

    for (bool& match : folderMatches_) {
        match = false;
    }

    // 이름이 맞는 폴더와 그 조상이 남는다.
    for (usize at = 0; at < count; ++at) {
        auto folder = static_cast<uint32>(at);
        if (!FolderLabel(folder).Contains(folderQuery_.View(), StringComparison::IgnoreAsciiCase)) {
            continue;
        }

        while (folder != AssetBrowserNoFolder && !folderMatches_[folder]) {
            folderMatches_[folder] = true;
            folder = model_.Folder(folder)->parent;
        }
    }
}

bool AssetBrowserView::IsFolderListed(uint32 folder) const noexcept {
    // 거른 뒤에 더한 폴더는 다음 거르기까지 보인다.
    return IsFolderVisible(folder) && (folder >= folderMatches_.Size() || folderMatches_[folder]);
}

bool AssetBrowserView::CheckSourcesPanel() noexcept {
    bool passed = true;
    const auto expect = [&passed](bool condition, StringView check) noexcept {
        if (!condition) {
            Log::Error(LogAssetBrowser, "Shell self-test check failed: {Check}", check);
            passed = false;
        }
    };

    const bool shown = ShowsSources();
    ShowSourcesPanel(!shown);
    expect(ShowsSources() != shown, "the sources panel can be toggled");
    ShowSourcesPanel(shown);

    // 이름으로 거르면 그 폴더와 조상만 남고, 비우면 원래대로다.
    const uint32 engine = model_.FindFolderByPath(EngineMount);
    const uint32 all = FolderChildCount(AssetBrowserAllViewKey);
    if (engine != AssetBrowserNoFolder && IsFolderVisible(engine)) {
        const AssetBrowserFolder* root = model_.Folder(engine);
        const uint32 children = FolderChildCount(root->viewKey);
        if (children != 0) {
            const uint32 child = model_.FindFolderByViewKey(FolderChildKey(root->viewKey, 0));
            SetFolderSearch(FolderLabel(child));
            expect(IsFolderListed(child) && IsFolderListed(engine),
                   "searching a folder name keeps the folder and its parents");
        }

        SetFolderSearch("\x7f\x7f no such folder \x7f\x7f");
        expect(FolderChildCount(AssetBrowserAllViewKey) == 0,
               "searching a missing folder name leaves no folders");
        SetFolderSearch(StringView());
        expect(FolderChildCount(AssetBrowserAllViewKey) == all &&
                   FolderChildCount(root->viewKey) == children,
               "clearing the folder search shows every folder again");
    }

    const bool locked = locked_;
    SetLocked(true);
    expect(IsLocked(), "the browser can be locked");
    SetLocked(locked);
    return passed;
}

} // namespace rocks::editor
