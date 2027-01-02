#include "AssetBrowserView.h"

#include "../Actions/AssetBrowserActions.h"
#include "../AssetBrowserLog.h"
#include "AssetBrowserAssetRow.h"
#include "AssetBrowserAssetSource.h"
#include "AssetBrowserClipboard.h"
#include "AssetBrowserDialogPrompter.h"
#include "AssetBrowserFolderRow.h"
#include "AssetBrowserFolderSource.h"
#include "AssetBrowserScrollPanel.h"
#include "AssetBrowserTexts.h"
#include "AssetBrowserViewMetrics.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/LogicalPath.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Import/ImportFileDialog.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/ShellAssetEvents.h>
#include <Localization/Loc.h>
#include <Localization/TextSort.h>
#include <ToolElements/Controls/ActionButton.h>
#include <ToolElements/Controls/Breadcrumb.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/Splitter.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Lists/TileView.h>
#include <UiFramework/Lists/TreeView.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Scrolling/ScrollView.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

// UE SContentBrowser 수치다(견본과 같다 — 22.5절 ST8a4 1).
constexpr float SourcesFraction = 0.18f;
constexpr float NameColumnWidth = 300.0f;
constexpr float TypeColumnWidth = 110.0f;
constexpr float PathColumnWidth = 360.0f;
constexpr float ColumnMinimumWidth = 40.0f;
constexpr Vec2 ToolIconSize{16, 16};
constexpr Vec4 BarPadding{4, 4, 4, 4};
constexpr float BarGap = 4.0f;
constexpr ui::VectorImageKey BackIcon = ui::VectorImageKey::FromPath("Common/ChevronLeft");
constexpr ui::VectorImageKey ForwardIcon = ui::VectorImageKey::FromPath("Common/ChevronRight");
constexpr ui::VectorImageKey ImportIcon = ui::VectorImageKey::FromPath("Common/Import");
// 도구 줄 단추의 그림과 글자 사이다(Import·Filters).
constexpr float ToolIconGap = 4.0f;
// 그림만 있는 도구 단추의 그림 둘레 여백이다(단순 버튼 여백에 더한다).
constexpr Vec4 ToolIconPadding{2.0f, 1.0f, 2.0f, 1.0f};

// 패널 문구다(현지화 — 원문 + 안정 키, 22.5절 ST8a4 7).
constexpr TextLiteral SettingsText = Loc("AssetBrowser.Settings", "Settings");
constexpr TextLiteral ImportText = Loc("AssetBrowser.Import", "Import");
constexpr TextLiteral ImportToolTipText =
    Loc("AssetBrowser.Import.ToolTip", "Import files into the current folder");
constexpr TextLiteral FiltersText = Loc("AssetBrowser.Filters", "Filters");
constexpr TextLiteral ViewTypeText = Loc("AssetBrowser.Settings.ViewType", "View Type");
constexpr TextLiteral TilesText = Loc("AssetBrowser.Settings.Tiles", "Tiles");
constexpr TextLiteral ListText = Loc("AssetBrowser.Settings.List", "List");
constexpr TextLiteral ContentSectionText = Loc("AssetBrowser.Settings.Content", "Content");
constexpr TextLiteral NameColumnText = Loc("AssetBrowser.Column.Name", "Name");
constexpr TextLiteral TypeColumnText = Loc("AssetBrowser.Column.Type", "Type");
constexpr TextLiteral PathColumnText = Loc("AssetBrowser.Column.Path", "Path");
constexpr TextLiteral SearchHintText = Loc("AssetBrowser.SearchHint", "Search {Folder}");
// OS 파일 끌기가 받는 동안의 바닥줄이다(23.5절 세부 5 — 외부 끌기는 장식이 없다).
constexpr TextLiteral FooterDropText =
    Loc("AssetBrowser.Drop.Import", "{Count, plural, one {Import # file} other {Import # files}}");

// 실패한 결과를 원인과 함께 경고한다(버리지 않는다 — 조용한 실패 금지).
template <typename T>
void WarnFailure(const Result<T>& result, StringView action) noexcept {
    if (!result) {
        Log::Warning(LogAssetBrowser, "The Asset Browser could not {Action} ({Error})", action,
                     ErrorCodeName(result.Error()));
    }
}

ui::StackSlot PaddedSlot() noexcept {
    return {.before = BarPadding.y,
            .after = BarPadding.w,
            .crossBefore = BarPadding.x,
            .crossAfter = BarPadding.z};
}

// 비교 키의 부모 키다("game/props/sub" → "game/props", 마운트 키는 빈 값 — All).
StringView ParentKey(StringView key) noexcept {
    for (usize at = key.ByteCount(); at > 0; --at) {
        if (key.Data()[at - 1] == '/') {
            return key.SliceBytes(0, at - 1);
        }
    }

    return StringView();
}

bool ContainsKey(Span<const uint64> keys, uint64 key) noexcept {
    for (const uint64 value : keys) {
        if (value == key) {
            return true;
        }
    }

    return false;
}

} // namespace

AssetBrowserView::AssetBrowserView(Allocator& allocator, EditorAssetSession& session,
                                   ShellAssetEvents& events, TypeRegistry* types,
                                   SharedPtr<ui::TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), session_(session), events_(events), types_(types),
      shaper_(Move(shaper)), allLabel_(allocator), gameRootLabel_(allocator),
      engineRootLabel_(allocator), folderTypeName_(allocator), model_(allocator),
      menuAssets_(allocator), dropPaths_(allocator), dropFolder_(allocator), commitName_(allocator),
      createFolderKey_(allocator), createName_(allocator), folderCreateParentKey_(allocator),
      folderCreateName_(allocator), currentKey_(allocator), history_(allocator), shown_(allocator),
      query_(allocator), typeFilter_(allocator), dialogTarget_(allocator) {
}

AssetBrowserView::~AssetBrowserView() noexcept {
    SetBrowsing(nullptr, nullptr, StringView());
    if (subscription_ != 0) {
        events_.Unsubscribe(subscription_);
    }

    ui::MenuAnchor* anchors[] = {settings_.Get(), filters_.Get(), contextMenu_.Get()};
    for (ui::MenuAnchor* anchor : anchors) {
        if (anchor) {
            anchor->DisconnectMenu();
        }
    }
}

Result<void> AssetBrowserView::Initialize() noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 형식 칸 표시 이름은 이 부품의 문맥으로 푼다(해석 실패는 원문 — 할당 실패와 무효 Text만
    // 오류다).
    AssetBrowserView* self = this;
    model_.SetLabelResolver(
        AssetBrowserLabelResolver::CreateLambda([self](const Text& text, String& out) noexcept {
            if (auto resolved = self->ResolveDisplayText(text, out);
                !resolved && (resolved.Error() == ErrorCode::OutOfMemory ||
                              resolved.Error() == ErrorCode::InvalidArgument)) {
                return resolved;
            }

            return Result<void>::Success();
        }));
    // 글자를 받는 부품용 문구를 푼다(붙기 전이면 원문 — 붙으면 ApplyTextContext가 다시 푼다).
    bool labelsChanged = false;
    if (auto resolved = ResolveLabels(labelsChanged); !resolved) {
        return resolved;
    }

    AttachPreferences();
    thumbnailSize_ = preferences_.Values().thumbnailSize;
    // 엔진 전용이면 엔진 콘텐츠를 늘 보인다(22.5절 ST8a4 9).
    engineOnly_ = session_.IsEngineOnly();
    showEngine_ = engineOnly_;
    auto stack = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    if (!stack) {
        return Result<void>::Failure(stack.Error());
    }

    stack_ = stack.Value();
    auto built = BuildToolbar();
    if (built) {
        built = BuildSources();
    }

    if (built) {
        built = BuildAssetPanel();
    }

    if (built) {
        built = TryAddChild(stack_);
    }

    if (built) {
        built = BuildActions();
    }

    if (built) {
        built = BuildCommands();
    }

    if (!built) {
        return built;
    }

    // 조작 뒤 본체가 이미 다시 만든 revision의 알림은 건너뛴다(22.5절 ST8a5b 7).
    auto subscribed = events_.Subscribe(
        ShellAssetEvents::Listener::CreateLambda([self](uint64 revision) noexcept {
            if (revision != self->model_.Revision()) {
                self->Rebuild();
            }
        }));
    if (!subscribed) {
        return Result<void>::Failure(subscribed.Error());
    }

    subscription_ = subscribed.Value();
    initialized_ = true;
    WarnFailure(header_->SetSortMode(AssetBrowserNameColumn, ui::ColumnSortMode::Ascending),
                "show the name sort");
    if (auto rebuilt = model_.Rebuild(session_, types_, kinds_); !rebuilt) {
        Log::Error(LogAssetBrowser, "The Asset Browser could not list the assets ({Error})",
                   ErrorCodeName(rebuilt.Error()));
    }

    SetViewMode(preferences_.Values().viewMode);
    // 처음 폴더는 프로젝트 /Game, 엔진 전용 /Engine이다(22.5절 ST8a4 8).
    Navigate(model_.FindFolderByPath(engineOnly_ ? EngineMount : GameMount), true);
    return Result<void>::Success();
}

Result<SharedPtr<ui::Button>> AssetBrowserView::MakeIconButton(ui::VectorImageKey icon) noexcept {
    auto frame = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto button = SharedPtr<ui::Button>::TryMake(allocator_, allocator_);
    if (!frame || !button) {
        return Result<SharedPtr<ui::Button>>::Failure(ErrorCode::OutOfMemory);
    }

    frame.Value()->SetDesiredSize(ToolIconSize);
    auto ready = frame.Value()->SetStyleBrush(
        ui::StyleBrush::Svg(icon, ToolIconSize, ui::ThemeSlot::Foreground));
    if (ready) {
        ready = button.Value()->Construct({.content = frame.Value(),
                                           .style = ui::SimpleButtonStyle(),
                                           .contentPadding = ToolIconPadding,
                                           .horizontalAlignment = ui::StackAlignment::Center,
                                           .verticalAlignment = ui::StackAlignment::Center});
    }

    return ready ? Move(button) : Result<SharedPtr<ui::Button>>::Failure(ready.Error());
}

Result<SharedPtr<ui::MenuAnchor>> AssetBrowserView::MakeToolMenu(ui::VectorImageKey icon,
                                                                 const Text& label) noexcept {
    const bool labelled = !label.IsEmpty();
    auto image = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto row = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    auto anchor = SharedPtr<ui::MenuAnchor>::TryMake(allocator_, allocator_);
    if (!image || !row || !anchor) {
        return Result<SharedPtr<ui::MenuAnchor>>::Failure(ErrorCode::OutOfMemory);
    }

    image.Value()->SetDesiredSize(ToolIconSize);
    auto ready = image.Value()->SetStyleBrush(
        ui::StyleBrush::Svg(icon, ToolIconSize, ui::ThemeSlot::Foreground));
    if (ready) {
        ready = row.Value()->TryAddSlot(image.Value(), {.alignment = ui::StackAlignment::Center});
    }

    if (ready && labelled) {
        auto text = ui::MakePlainLabel(allocator_, shaper_, label, ui::NormalFontSize);
        ready =
            text ? row.Value()->TryAddSlot(text.Value(), {.before = ToolIconGap,
                                                          .alignment = ui::StackAlignment::Center})
                 : Result<void>::Failure(text.Error());
    }

    if (ready) {
        ready = anchor.Value()->Construct({.content = row.Value()});
    }

    if (ready) {
        ready = anchor.Value()->SetStyle(labelled ? ui::SimpleLabelButtonStyle()
                                                  : ui::SimpleButtonStyle());
    }

    if (ready) {
        ready = anchor.Value()->SetContentPadding(labelled ? Vec4{} : ToolIconPadding);
        anchor.Value()->SetContentAlignment(ui::StackAlignment::Center, ui::StackAlignment::Center);
    }

    return ready ? Move(anchor) : Result<SharedPtr<ui::MenuAnchor>>::Failure(ready.Error());
}

Result<SharedPtr<ui::Button>> AssetBrowserView::MakeImportButton() noexcept {
    // 아이콘 + 글자 단추다(UE Content Browser 도구 막대 Import — 23.5절 세부 2).
    auto row = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    auto icon = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto label = ui::MakePlainLabel(allocator_, shaper_, ImportText, ui::NormalFontSize);
    auto button = SharedPtr<ui::Button>::TryMake(allocator_, allocator_);
    if (!row || !icon || !label || !button) {
        return Result<SharedPtr<ui::Button>>::Failure(ErrorCode::OutOfMemory);
    }

    icon.Value()->SetDesiredSize(ToolIconSize);
    auto ready = icon.Value()->SetStyleBrush(
        ui::StyleBrush::Svg(ImportIcon, ToolIconSize, ui::ThemeSlot::Foreground));
    if (ready) {
        ready = row.Value()->TryAddSlot(
            icon.Value(), {.after = ToolIconGap, .alignment = ui::StackAlignment::Center});
    }

    if (ready) {
        ready = row.Value()->TryAddSlot(label.Value(), {.alignment = ui::StackAlignment::Center});
    }

    if (ready) {
        ready = button.Value()->Construct({.content = row.Value(),
                                           .style = ui::SimpleLabelButtonStyle(),
                                           .horizontalAlignment = ui::StackAlignment::Center,
                                           .verticalAlignment = ui::StackAlignment::Center});
    }

    if (ready) {
        ready = ui::SetTextToolTip(*button.Value(), allocator_, shaper_, ImportToolTipText);
    }

    AssetBrowserView* self = this;
    if (ready) {
        ready = button.Value()->BindEnabled(
            Delegate<bool()>::CreateLambda([self]() noexcept { return self->CanImportHere(); }));
    }

    if (!ready) {
        return Result<SharedPtr<ui::Button>>::Failure(ready.Error());
    }

    button.Value()->SetOnClicked(
        Delegate<void()>::CreateLambda([self]() noexcept { self->OpenImportDialog(); }));
    return Move(button);
}

Result<void> AssetBrowserView::BuildToolbar() noexcept {
    auto bar = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    auto add = MakeAddButton();
    auto import = MakeImportButton();
    auto back = MakeIconButton(BackIcon);
    auto forward = MakeIconButton(ForwardIcon);
    auto path = SharedPtr<ui::Breadcrumb>::TryMake(allocator_, allocator_, shaper_);
    // Settings는 톱니만 보인다(44.4.5절). 이름은 툴팁과 접근 이름이다.
    auto settings = MakeToolMenu(ui::icons::Settings, {});
    if (!bar || !back || !forward || !path || !settings) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (!add || !import) {
        return Result<void>::Failure(!add ? add.Error() : import.Error());
    }

    auto ready = path.Value()->Initialize(ui::NormalFontSize);
    AssetBrowserView* self = this;
    settings.Value()->SetMenuFactory(
        ui::MenuAnchor::MenuFactory::CreateRaw(this, &AssetBrowserView::MakeSettingsMenu));
    settings.Value()->SetPlacement(ui::MenuPlacement::BelowRight);
    if (ready) {
        ready = settings.Value()->SetAccessibility(SettingsText, {}, ui::AccessibleBehavior::Custom,
                                                   ui::AccessibleBehavior::Auto, false);
    }

    if (ready) {
        ready = ui::SetTextToolTip(*settings.Value(), allocator_, shaper_, SettingsText);
    }

    back.Value()->SetOnClicked(
        Delegate<void()>::CreateLambda([self]() noexcept { (void)self->Back(); }));
    forward.Value()->SetOnClicked(
        Delegate<void()>::CreateLambda([self]() noexcept { (void)self->Forward(); }));
    path.Value()->SetOnCrumbClicked(
        Delegate<void(uint64)>::CreateLambda([self](uint64 key) noexcept {
            self->Navigate(key == AssetBrowserAllViewKey ? AssetBrowserNoFolder
                                                         : self->model_.FindFolderByViewKey(key),
                           true);
        }));
    // Add·Import가 경로 줄 앞 맨 왼쪽이다(UE Content Browser 순서 — 23.5절 세부 2, 33.12절 4).
    const SharedPtr<ui::Element> fixed[] = {add.Value(), import.Value(), back.Value(),
                                            forward.Value()};
    for (const SharedPtr<ui::Element>& part : fixed) {
        if (ready) {
            ready = bar.Value()->TryAddSlot(
                part, {.after = BarGap, .alignment = ui::StackAlignment::Center});
        }
    }

    if (ready) {
        ready = bar.Value()->TryAddSlot(path.Value(), {.rule = ui::StackSizeRule::Fill,
                                                       .alignment = ui::StackAlignment::Center});
    }

    if (ready) {
        ready = bar.Value()->TryAddSlot(
            settings.Value(), {.before = BarGap, .alignment = ui::StackAlignment::Center});
    }

    if (ready && barEnd_) {
        ready = bar.Value()->TryAddSlot(
            barEnd_, {.before = BarGap, .alignment = ui::StackAlignment::Center});
    }

    if (ready) {
        ready = stack_->TryAddSlot(bar.Value(), PaddedSlot());
    }

    if (!ready) {
        return ready;
    }

    add_ = add.Value();
    import_ = import.Value();
    back_ = back.Value();
    forward_ = forward.Value();
    path_ = path.Value();
    settings_ = settings.Value();
    return Result<void>::Success();
}

Result<void> AssetBrowserView::BuildSources() noexcept {
    auto source = SharedPtr<AssetBrowserFolderSource>::TryMake(allocator_, *this);
    auto splitter = SharedPtr<ui::Splitter>::TryMake(allocator_, allocator_);
    if (!source || !splitter) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    folderSource_ = source.Value();
    auto tree = SharedPtr<ui::TreeView>::TryMake(allocator_, allocator_, *folderSource_);
    if (!tree) {
        return Result<void>::Failure(tree.Error());
    }

    auto ready = tree.Value()->SetRowHeight(AssetBrowserFolderRowHeight);
    splitter.Value()->SetOrientation(ui::StackDirection::Horizontal);
    if (ready) {
        ready = splitter.Value()->AddSlot(tree.Value(), {.value = SourcesFraction});
    }

    if (ready) {
        ready = stack_->TryAddSlot(splitter.Value(), ui::Fill(1));
    }

    if (!ready) {
        return ready;
    }

    AssetBrowserView* self = this;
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
    return Result<void>::Success();
}

Result<void> AssetBrowserView::BuildAssetPanel() noexcept {
    auto right = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto filterBar = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    auto filters = MakeToolMenu(ui::icons::Filter, FiltersText);
    auto search =
        SharedPtr<ui::SearchBox>::TryMake(allocator_, allocator_, shaper_, AssetBrowserClipboard());
    auto tileSource =
        SharedPtr<AssetBrowserAssetSource>::TryMake(allocator_, *this, AssetBrowserViewMode::Tiles);
    auto listSource =
        SharedPtr<AssetBrowserAssetSource>::TryMake(allocator_, *this, AssetBrowserViewMode::List);
    auto listColumn = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto tilePanel = SharedPtr<AssetBrowserScrollPanel>::TryMake(allocator_, allocator_);
    auto listPanel = SharedPtr<AssetBrowserScrollPanel>::TryMake(allocator_, allocator_);
    auto listScroll =
        SharedPtr<ui::ScrollView>::TryMake(allocator_, allocator_, ui::StackDirection::Horizontal);
    auto header = SharedPtr<ui::HeaderRow>::TryMake(allocator_, allocator_, shaper_);
    auto footer = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    if (!right || !filterBar || !filters || !search || !tileSource || !listSource || !listColumn ||
        !listScroll || !tilePanel || !listPanel || !header || !footer) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    tileSource_ = tileSource.Value();
    listSource_ = listSource.Value();
    auto tiles = SharedPtr<ui::TileView>::TryMake(allocator_, allocator_, *tileSource_);
    auto list = SharedPtr<ui::ListView>::TryMake(allocator_, allocator_, *listSource_);
    if (!tiles || !list) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    AssetBrowserView* self = this;
    footer.Value()->SetColor(ui::ColorRef{ui::ColorSource::SubduedForeground});
    auto ready = search.Value()->Initialize(
        {.fontSize = ui::NormalFontSize,
         .onTextChanged = Delegate<void(StringView)>::CreateLambda(
             [self](StringView text) noexcept { self->SetSearch(text); })});
    filters.Value()->SetMenuFactory(
        ui::MenuAnchor::MenuFactory::CreateRaw(this, &AssetBrowserView::MakeFiltersMenu));
    if (ready) {
        ready = filterBar.Value()->TryAddSlot(
            filters.Value(), {.after = BarGap, .alignment = ui::StackAlignment::Center});
    }

    if (ready) {
        ready = filterBar.Value()->TryAddSlot(search.Value(), ui::Fill(1));
    }

    if (ready) {
        ready = header.Value()->Initialize(ui::NormalFontSize, ui::SplitterResizeMode::Independent);
    }

    const ui::HeaderColumnArgs columns[] = {
        {.id = "Name",
         .label = NameColumnText,
         .sizing = ui::HeaderColumnSizing::Manual,
         .width = NameColumnWidth,
         .minWidth = ColumnMinimumWidth,
         .hideable = false},
        {.id = "Type",
         .label = TypeColumnText,
         .sizing = ui::HeaderColumnSizing::Manual,
         .width = TypeColumnWidth,
         .minWidth = ColumnMinimumWidth},
        {.id = "Path",
         .label = PathColumnText,
         .sizing = ui::HeaderColumnSizing::Manual,
         .width = PathColumnWidth,
         .minWidth = ColumnMinimumWidth},
    };
    for (const ui::HeaderColumnArgs& column : columns) {
        if (ready) {
            auto added = header.Value()->AddColumn(column);
            ready = added ? Result<void>::Success() : Result<void>::Failure(added.Error());
        }
    }

    if (ready) {
        ready = tiles.Value()->SetTileWidth(AssetTileMetricsOf(thumbnailSize_).Width(), false);
    }

    if (ready) {
        ready = tiles.Value()->SetRowHeight(AssetTileMetricsOf(thumbnailSize_).Height());
    }

    if (ready) {
        ready = list.Value()->SetRowHeight(AssetBrowserListRowHeight);
    }

    if (ready) {
        ready = listColumn.Value()->TryAddSlot(header.Value(), {});
    }

    if (ready) {
        ready = listColumn.Value()->TryAddSlot(list.Value(), ui::Fill(1));
    }

    if (ready) {
        ready = right.Value()->TryAddSlot(filterBar.Value(), PaddedSlot());
    }

    if (ready) {
        ready = tilePanel.Value()->Initialize(tiles.Value(), *tiles.Value());
    }

    if (ready) {
        ready = right.Value()->TryAddSlot(tilePanel.Value(), ui::Fill(1));
    }

    if (ready) {
        // 열 너비의 합이 보이는 영역을 넘으면 머리와 행을 함께 가로로 스크롤한다.
        ready = listScroll.Value()->TryAddChild(listColumn.Value());
    }

    if (ready) {
        ready = listPanel.Value()->Initialize(listScroll.Value(), *list.Value());
    }

    if (ready) {
        ready = right.Value()->TryAddSlot(listPanel.Value(), ui::Fill(1));
    }

    if (ready) {
        ready = right.Value()->TryAddSlot(footer.Value(), PaddedSlot());
    }

    if (ready) {
        ready = splitter_->AddSlot(right.Value(), {.value = 1.0f - SourcesFraction});
    }

    if (!ready) {
        return ready;
    }

    header.Value()->SetCanSelectColumns(true);
    header.Value()->SetOnGetColumnContentWidth(
        ui::HeaderRow::ColumnContentWidthQuery::CreateLambda([self](usize column) noexcept {
            return AssetBrowserAssetRow::MeasureListColumn(*self, column);
        }));
    header.Value()->SetOnSort(ui::HeaderRow::SortRequest::CreateLambda(
        [self](usize column, ui::ColumnSortMode mode) noexcept { self->ApplySort(column, mode); }));
    header.Value()->SetOnColumnsChanged(Delegate<void()>::CreateLambda([self]() noexcept {
        for (usize i = 0; i < self->list_->RowCount(); ++i) {
            self->list_->ChildAt(i)->InvalidateArrangement();
        }
    }));
    // 타일은 카드를 스스로 칠한다.
    tiles.Value()->SetRowPainting(ui::ListRowPainting::TextColor);
    list.Value()->SetRowStyle(AssetListRowStyle());
    ui::ListView* views[] = {tiles.Value().Get(), list.Value().Get()};
    for (ui::ListView* view : views) {
        view->SetSelectionMode(ui::ListSelectionMode::Multi);
        view->SetOnSelectionChanged(
            Delegate<void(ui::SelectionCause)>::CreateLambda([self](ui::SelectionCause) noexcept {
                if (!self->switchingView_) {
                    self->UpdateFooter();
                }
            }));
        // 두 번 누르기: 폴더면 그 폴더로 가고, 에셋이면 그 타입의 여는 쪽으로 연다(24.5절 세부 9 —
        // UE ContentBrowser OpenEditorForAsset).
        view->SetOnItemDoubleClicked(
            Delegate<void(uint64)>::CreateLambda([self](uint64 key) noexcept {
                const AssetBrowserViewEntry entry = self->model_.FindEntryByViewKey(key);
                if (!entry.IsValid()) {
                    return;
                }

                if (entry.folder) {
                    self->Navigate(entry.index, true);
                } else {
                    self->OpenAsset(entry.index);
                }
            }));
    }

    filters_ = filters.Value();
    search_ = search.Value();
    tiles_ = tiles.Value();
    tilePanel_ = tilePanel.Value();
    listPanel_ = listPanel.Value();
    tilePanel_->SetDropView(*this);
    listPanel_->SetDropView(*this);
    list_ = list.Value();
    listScroll_ = listScroll.Value();
    header_ = header.Value();
    footer_ = footer.Value();
    return Result<void>::Success();
}

ui::TreeView* AssetBrowserView::FolderTree() const noexcept {
    return folders_.Get();
}

ui::ListView* AssetBrowserView::AssetView() const noexcept {
    if (mode_ == AssetBrowserViewMode::Tiles) {
        return tiles_.Get();
    }

    return list_.Get();
}

ui::HeaderRow* AssetBrowserView::Header() const noexcept {
    return header_.Get();
}

uint32 AssetBrowserView::CurrentFolder() const noexcept {
    return currentKey_.IsEmpty() ? AssetBrowserNoFolder
                                 : model_.FindFolderByKey(currentKey_.View());
}

bool AssetBrowserView::IsFolderVisible(uint32 folder) const noexcept {
    const AssetBrowserFolder* found = model_.Folder(folder);
    return found != nullptr && model_.IsShown(folder, showEngine_, showPlugins_);
}

StringView AssetBrowserView::KeyOf(uint32 folder) const noexcept {
    const AssetBrowserFolder* found = model_.Folder(folder);
    return found != nullptr ? found->key.View() : StringView();
}

Text AssetBrowserView::FolderText(uint32 folder) const noexcept {
    const AssetBrowserFolder* found = model_.Folder(folder);
    if (found == nullptr) {
        return AssetBrowserAllText;
    }

    // 플러그인 뿌리는 이름 값이다(현지화하지 않는다).
    if (found->parent == AssetBrowserNoFolder && !found->plugin) {
        return found->mount == AssetMount::Engine ? AssetBrowserEngineRootText
                                                  : AssetBrowserGameRootText;
    }

    return Text::FromValue(found->Name());
}

Text AssetBrowserView::TypeText(const AssetBrowserType& type) const noexcept {
    return type.displayName.Clone();
}

StringView AssetBrowserView::TypeLabel(const AssetBrowserType& type) const noexcept {
    return type.label.View();
}

StringView AssetBrowserView::FolderLabel(uint32 folder) const noexcept {
    const AssetBrowserFolder* found = model_.Folder(folder);
    if (found == nullptr) {
        return allLabel_.View();
    }

    if (found->parent == AssetBrowserNoFolder && !found->plugin) {
        return found->mount == AssetMount::Engine ? engineRootLabel_.View() : gameRootLabel_.View();
    }

    return found->Name();
}

uint32 AssetBrowserView::ResolveFolderKey(StringView key, bool& found) const noexcept {
    if (key.IsEmpty()) {
        found = true;
        return AssetBrowserNoFolder;
    }

    const uint32 folder = model_.FindFolderByKey(key);
    found = IsFolderVisible(folder);
    return folder;
}

uint32 AssetBrowserView::FolderChildCount(uint64 key) const noexcept {
    const AssetBrowserFolder* parent =
        key == AssetBrowserAllViewKey ? nullptr : model_.Folder(model_.FindFolderByViewKey(key));
    if (key != AssetBrowserAllViewKey && parent == nullptr) {
        return 0;
    }

    const usize count = parent != nullptr ? parent->children.Size() : model_.RootCount();
    uint32 visible = 0;
    for (usize at = 0; at < count; ++at) {
        visible +=
            IsFolderVisible(parent != nullptr ? parent->children[at] : model_.RootAt(at)) ? 1 : 0;
    }

    return visible;
}

uint64 AssetBrowserView::FolderChildKey(uint64 key, uint32 index) const noexcept {
    // 보이는 자식만 센다(Show Engine Content가 끄면 /Engine 뿌리가 없다).
    const AssetBrowserFolder* parent =
        key == AssetBrowserAllViewKey ? nullptr : model_.Folder(model_.FindFolderByViewKey(key));
    if (key != AssetBrowserAllViewKey && parent == nullptr) {
        return 0;
    }

    const usize count = parent != nullptr ? parent->children.Size() : model_.RootCount();
    uint32 seen = 0;
    for (usize at = 0; at < count; ++at) {
        const uint32 child = parent != nullptr ? parent->children[at] : model_.RootAt(at);
        if (!IsFolderVisible(child)) {
            continue;
        }

        if (seen++ == index) {
            return model_.Folder(child)->viewKey;
        }
    }

    return 0;
}

void AssetBrowserView::Navigate(uint32 folder, bool record) noexcept {
    if (folder != AssetBrowserNoFolder && !IsFolderVisible(folder)) {
        Log::Warning(LogAssetBrowser, "Asset Browser folder {Folder} does not exist or is hidden",
                     folder);
        return;
    }

    // 이름 짓는 중인 임시 폴더는 아직 없다 — 그 안으로 가지 않는다(36장 36.3절 3).
    if (folder != AssetBrowserNoFolder && model_.Folder(folder)->pending) {
        Log::Info(LogAssetBrowser,
                  "The new folder '{Name}' is still being named; it cannot be "
                  "opened yet",
                  model_.Folder(folder)->Name());
        return;
    }

    const StringView key = KeyOf(folder);
    if (!currentKey_.TryAssign(key)) {
        Log::Warning(LogAssetBrowser, "The Asset Browser could not store the current folder");
        return;
    }

    if (record) {
        // 이동마다 앞 이력을 자른다(UE 이력).
        if (historyIndex_ + 1 < history_.Size()) {
            (void)history_.TryRemoveAt(historyIndex_ + 1, history_.Size() - historyIndex_ - 1);
        }

        if (history_.IsEmpty() || history_[history_.Size() - 1].View() != key) {
            String entry(allocator_);
            if (!entry.TryAssign(key) || !history_.TryPushBack(Move(entry))) {
                Log::Warning(LogAssetBrowser, "The Asset Browser history could not grow");
            }
        }

        historyIndex_ = history_.IsEmpty() ? 0 : history_.Size() - 1;
    }

    SyncFolderTree();
    SyncPath();
    const Text hint = Text::Format(SearchHintText, {{"Folder", FolderText(folder)}});
    WarnFailure(search_->Box()->Editor().SetHintText(hint), "show the search hint");
    // 새 폴더는 선택 없이 맨 위부터 보인다(필터·정렬은 스크롤을 그대로 둔다).
    ui::ListView* const views[] = {tiles_.Get(), list_.Get()};
    for (ui::ListView* view : views) {
        view->ClearSelection();
        WarnFailure(view->SetScrollOffset(0), "scroll to the top");
    }

    RefreshAssets(false);
    UpdateHistoryButtons();
}

void AssetBrowserView::SyncFolderTree() noexcept {
    // 트리: 조상을 펼치고 그 폴더를 고른 뒤 보이게 한다.
    const uint32 folder = CurrentFolder();
    const uint64 selectKey =
        folder == AssetBrowserNoFolder ? AssetBrowserAllViewKey : model_.Folder(folder)->viewKey;
    folders_->Refresh();
    WarnFailure(folders_->SetExpanded(AssetBrowserAllViewKey, true), "expand the All folder");
    Array<uint32> path(allocator_);
    if (folder != AssetBrowserNoFolder) {
        if (auto found = model_.PathTo(folder, path); found) {
            for (usize i = 0; i + 1 < path.Size(); ++i) {
                WarnFailure(folders_->SetExpanded(model_.Folder(path[i])->viewKey, true),
                            "expand a parent folder");
            }
        } else {
            WarnFailure(found, "find the folder path");
        }
    }

    syncingFolders_ = true;
    folders_->ClearSelection();
    WarnFailure(folders_->SetItemSelection(selectKey, true), "select the folder");
    syncingFolders_ = false;
    auto index = folders_->FindIndex(selectKey);
    WarnFailure(index, "find the folder row");
    if (index) {
        WarnFailure(folders_->ScrollIndexIntoView(index.Value()), "scroll to the folder");
    }
}

bool AssetBrowserView::Back() noexcept {
    // 사라졌거나 숨긴 폴더는 건너뛴다(PruneHistory가 빼지만 이력과 모델이 어긋나도 막는다).
    for (usize i = historyIndex_; i > 0 && i <= history_.Size(); --i) {
        bool found = false;
        const uint32 folder = ResolveFolderKey(history_[i - 1].View(), found);
        if (found) {
            historyIndex_ = i - 1;
            Navigate(folder, false);
            return true;
        }
    }

    return false;
}

bool AssetBrowserView::Forward() noexcept {
    for (usize i = historyIndex_ + 1; i < history_.Size(); ++i) {
        bool found = false;
        const uint32 folder = ResolveFolderKey(history_[i].View(), found);
        if (found) {
            historyIndex_ = i;
            Navigate(folder, false);
            return true;
        }
    }

    return false;
}

void AssetBrowserView::PruneHistory() noexcept {
    usize kept = 0;
    usize index = 0;
    for (usize i = 0; i < history_.Size(); ++i) {
        bool alive = false;
        (void)ResolveFolderKey(history_[i].View(), alive);
        const bool repeated = kept > 0 && history_[kept - 1].View() == history_[i].View();
        if (alive && !repeated) {
            if (kept != i) {
                history_[kept] = Move(history_[i]);
            }

            ++kept;
        }

        // 지금 자리는 그 자리까지 남은 마지막 항목이다.
        if (i == historyIndex_) {
            index = kept > 0 ? kept - 1 : 0;
        }
    }

    while (history_.Size() > kept) {
        if (auto removed = history_.TryRemoveAt(history_.Size() - 1); !removed) {
            Log::Warning(LogAssetBrowser, "The Asset Browser history could not shrink ({Error})",
                         ErrorCodeName(removed.Error()));
            break;
        }
    }

    historyIndex_ =
        history_.IsEmpty() ? 0 : (index < history_.Size() ? index : history_.Size() - 1);
    UpdateHistoryButtons();
}

void AssetBrowserView::UpdateHistoryButtons() noexcept {
    back_->SetEnabled(historyIndex_ > 0);
    forward_->SetEnabled(historyIndex_ + 1 < history_.Size());
}

Result<void> AssetBrowserView::ResolveLabels(bool& changed) noexcept {
    struct Pair {
        const TextLiteral& text;
        String& out;
    };

    const Pair pairs[] = {{AssetBrowserAllText, allLabel_},
                          {AssetBrowserFolderTypeText, folderTypeName_},
                          {AssetBrowserGameRootText, gameRootLabel_},
                          {AssetBrowserEngineRootText, engineRootLabel_}};
    String shown(allocator_);
    for (const Pair& pair : pairs) {
        // 해석 실패는 ResolveDisplayText가 Error로 남기고 원문 패턴을 담는다. 할당 실패와 무효
        // Text(shown을 채우지 않음)는 오류다.
        shown.Clear();
        if (auto resolved = ResolveDisplayText(pair.text, shown);
            !resolved && (resolved.Error() == ErrorCode::OutOfMemory ||
                          resolved.Error() == ErrorCode::InvalidArgument)) {
            return resolved;
        }

        if (shown.View() != pair.out.View()) {
            if (auto assigned = pair.out.TryAssign(shown.View()); !assigned) {
                return assigned;
            }

            changed = true;
        }
    }

    return model_.ResolveTypeLabels(changed);
}

void AssetBrowserView::ApplyTextContext(const ui::UiHostServices& host) noexcept {
    Element::ApplyTextContext(host);
    if (!initialized_) {
        return;
    }

    // 중간에 실패해도 이미 바뀐 글자는 경로 막대·목록에 반영한다(섞인 채 두지 않는다).
    bool changed = false;
    if (auto resolved = ResolveLabels(changed); !resolved) {
        Log::Error(LogAssetBrowser, "The Asset Browser labels could not be resolved ({Error})",
                   ErrorCodeName(resolved.Error()));
    }

    // 트리 행 이름은 푼 글자를 받는다(InlineEditableText) — 트리도 다시 묶는다.
    if (changed) {
        SyncPath();
        if (folders_) {
            folders_->Refresh();
        }
    }

    const auto culture = CultureTag::Parse(host.TextContext().Culture());
    const bool cultureChanged = culture && culture.Value() != sortedCulture_;
    if (cultureChanged) {
        sortedCulture_ = culture.Value();
    }

    if (changed || cultureChanged) {
        RefreshAssets(true);
    }
}

void AssetBrowserView::SyncPath() noexcept {
    UpdateAddToolTip();
    path_->ClearCrumbs();
    if (!path_->PushCrumb(allLabel_.View(), AssetBrowserAllViewKey)) {
        Log::Warning(LogAssetBrowser, "The All path crumb could not be added");
        return;
    }

    const uint32 folder = CurrentFolder();
    if (folder == AssetBrowserNoFolder) {
        return;
    }

    Array<uint32> path(allocator_);
    if (!model_.PathTo(folder, path)) {
        Log::Warning(LogAssetBrowser, "The Asset Browser path could not be built");
        return;
    }

    for (const uint32 at : path) {
        const AssetBrowserFolder* entry = model_.Folder(at);
        if (!path_->PushCrumb(FolderLabel(at), entry->viewKey)) {
            Log::Warning(LogAssetBrowser, "A path crumb could not be added");
            return;
        }
    }
}

void AssetBrowserView::SetViewMode(AssetBrowserViewMode mode) noexcept {
    ui::ListView* previous = AssetView();
    const bool changed = mode != mode_;
    switchingView_ = changed;
    mode_ = mode;
    tilePanel_->SetVisibility(mode == AssetBrowserViewMode::Tiles ? ui::Visibility::Visible
                                                                  : ui::Visibility::Collapsed);
    listPanel_->SetVisibility(mode == AssetBrowserViewMode::List ? ui::Visibility::Visible
                                                                 : ui::Visibility::Collapsed);
    if (changed && previous) {
        ui::ListView* current = AssetView();
        current->ClearSelection();
        for (const uint64 key : previous->SelectedKeys()) {
            WarnFailure(current->SetItemSelection(key, true), "restore the selection");
        }

        // 숨은 보기의 행이 썸네일을 계속 만들게 하지 않는다.
        previous->ReleaseAllRows();
    }

    // 타일 보기는 Name 오름차순이다 — 그 밖의 정렬은 되돌린다(견본 D14).
    if (mode == AssetBrowserViewMode::Tiles &&
        (sortColumn_ != AssetBrowserSortColumn::Name || !sortAscending_)) {
        ApplySort(AssetBrowserNameColumn, ui::ColumnSortMode::Ascending);
    } else {
        RefreshAssets(false);
    }

    switchingView_ = false;
    UpdateFooter();
}

void AssetBrowserView::ApplySort(usize column, ui::ColumnSortMode mode) noexcept {
    sortColumn_ = column == AssetBrowserTypeColumn   ? AssetBrowserSortColumn::Type
                  : column == AssetBrowserPathColumn ? AssetBrowserSortColumn::Path
                                                     : AssetBrowserSortColumn::Name;
    sortAscending_ = mode != ui::ColumnSortMode::Descending;
    const usize sorted[] = {AssetBrowserNameColumn, AssetBrowserTypeColumn, AssetBrowserPathColumn};
    for (const usize index : sorted) {
        WarnFailure(header_->SetSortMode(index, index == column ? mode : ui::ColumnSortMode::None),
                    "show the column sort");
    }

    RefreshAssets(false);
}

void AssetBrowserView::SetTypeFilter(StringView typeName, bool enabled) noexcept {
    for (usize at = 0; at < typeFilter_.Size(); ++at) {
        if (typeFilter_[at].View() == typeName) {
            if (!enabled) {
                (void)typeFilter_.TryRemoveAt(at);
                RefreshAssets(false);
            }

            return;
        }
    }

    if (!enabled) {
        return;
    }

    String name(allocator_);
    if (!name.TryAssign(typeName) || !typeFilter_.TryPushBack(Move(name))) {
        Log::Warning(LogAssetBrowser, "The Asset Browser type filter could not be stored");
        return;
    }

    RefreshAssets(false);
}

bool AssetBrowserView::IsTypeFilterEnabled(StringView typeName) const noexcept {
    for (const String& name : typeFilter_) {
        if (name.View() == typeName) {
            return true;
        }
    }

    return false;
}

void AssetBrowserView::SetSearch(StringView text) noexcept {
    if (!query_.TryAssign(text)) {
        Log::Warning(LogAssetBrowser, "The Asset Browser search could not be stored");
        return;
    }

    RefreshAssets(false);
}

void AssetBrowserView::SetShowEngineContent(bool show) noexcept {
    SetShownContent(show, showPlugins_);
}

void AssetBrowserView::SetShowPluginContent(bool show) noexcept {
    SetShownContent(showEngine_, show);
}

void AssetBrowserView::SetShownContent(bool engine, bool plugins) noexcept {
    // 엔진 전용이면 늘 켬이다(메뉴 항목도 비활성 — 22.5절 ST8a4 9).
    if (engineOnly_ || (engine == showEngine_ && plugins == showPlugins_)) {
        return;
    }

    showEngine_ = engine;
    showPlugins_ = plugins;
    bool found = false;
    (void)ResolveFolderKey(currentKey_.View(), found);
    PruneHistory();
    if (!found) {
        // 지금 폴더가 숨긴 콘텐츠 아래였다 — /Game으로 간다(이력에 넣는다).
        Navigate(model_.FindFolderByPath(GameMount), true);
        return;
    }

    SyncFolderTree();
    RefreshAssets(true);
}

void AssetBrowserView::RefreshAssets(bool keepScroll) noexcept {
    if (!tiles_ || !list_) {
        return;
    }

    ui::ListView* view = AssetView();
    const bool tile = mode_ == AssetBrowserViewMode::Tiles;
    const double rowHeight =
        tile ? AssetTileMetricsOf(thumbnailSize_).Height() : AssetBrowserListRowHeight;
    const uint32 columns = view->ItemsPerLine();
    // 맨 위 항목 키와 그 안 거리를 적어 둔다(22.5절 ST8a4 10 — Fixed 높이라 목록이 키로 잡지
    // 않는다).
    const double offset = view->ScrollOffset();
    const double topLine = math::Floor(offset / rowHeight);
    const auto topIndex = static_cast<usize>(topLine) * columns;
    const uint64 topKey = keepScroll && topIndex < shown_.Size() ? shown_[topIndex] : 0;
    const double within = offset - topLine * rowHeight;
    Array<uint64> selected(allocator_);
    if (keepScroll && !selected.TryAppend(view->SelectedKeys())) {
        Log::Warning(LogAssetBrowser, "The Asset Browser selection could not be kept");
    }

    Array<StringView> types(allocator_);
    for (const String& name : typeFilter_) {
        if (!types.TryPushBack(name.View())) {
            Log::Warning(LogAssetBrowser, "The Asset Browser type filter could not be applied");
            break;
        }
    }

    const AssetBrowserQuery query{.folder = CurrentFolder(),
                                  .search = query_.View(),
                                  .types = types.View(),
                                  .showEngine = showEngine_,
                                  .showPlugins = showPlugins_,
                                  .sort = sortColumn_,
                                  .ascending = sortAscending_};
    if (auto collected = model_.Collect(query, shown_); !collected) {
        Log::Warning(LogAssetBrowser, "The Asset Browser items could not be collected ({Error})",
                     ErrorCodeName(collected.Error()));
    }

    // 트리에서 이름 짓는 임시 폴더는 자산 보기에 카드를 두지 않는다(편집기 하나 — 36장 STD183).
    if (folderCreateKey_ != 0 && folderCreateInTree_) {
        for (usize at = 0; at < shown_.Size(); ++at) {
            if (shown_[at] == folderCreateKey_) {
                (void)shown_.TryRemoveAt(at, 1);
                break;
            }
        }
    }

    tiles_->Refresh();
    topTile_.Reset();
    list_->Refresh();
    if (keepScroll) {
        // 고른 항목은 키로 다시 고른다(사라진 것은 빠진다).
        view->ClearSelection();
        for (const uint64 key : selected) {
            if (ContainsKey(shown_.View(), key)) {
                WarnFailure(view->SetItemSelection(key, true), "keep the selection");
            }
        }

        double restored = offset;
        if (topKey != 0) {
            if (auto index = view->FindIndex(topKey); index) {
                restored = static_cast<double>(index.Value() / columns) * rowHeight + within;
            }
        }

        WarnFailure(view->SetScrollOffset(restored), "keep the scroll position");
    }

    UpdateFooter();
}

void AssetBrowserView::UpdateFooter() noexcept {
    ui::ListView* view = AssetView();
    if (!footer_ || !view) {
        return;
    }

    footerCount_ = shown_.Size();
    footerSelected_ = view->SelectedKeys().Size();
    const auto count = static_cast<int64>(footerCount_);
    const auto selected = static_cast<int64>(footerSelected_);
    const Text text =
        footerDrop_ != 0
            ? Text::Format(FooterDropText, {{"Count", static_cast<int64>(footerDrop_)}})
        : footerSelected_ == 0 ? Text::Format(AssetBrowserFooterText, {{"Count", count}})
                               : Text::Format(AssetBrowserFooterSelectedText,
                                              {{"Count", count}, {"Selected", selected}});
    WarnFailure(ui::BindPlainLabel(*footer_, shaper_, text, ui::NormalFontSize),
                "show the item count");
}

void AssetBrowserView::ShowDropFooter(usize count) noexcept {
    if (footerDrop_ == count) {
        return;
    }

    footerDrop_ = count;
    UpdateFooter();
}

void AssetBrowserView::Rebuild() noexcept {
    RebuildView();
    KeepCreateEditing();
    KeepFolderEditing();
}

void AssetBrowserView::RebuildView() noexcept {
    kindsRevision_ = kinds_ != nullptr ? kinds_->Revision() : 0;
    auto rebuilt = model_.Rebuild(session_, types_, kinds_);
    if (rebuilt) {
        RestorePendingCreate();
        RestorePendingFolder();
    }

    if (!rebuilt) {
        // 지금 폴더·이력은 그대로 둔다(다음 revision에 되찾는다) — 빈 보기만 그린다.
        Log::Error(LogAssetBrowser, "The Asset Browser could not list the assets ({Error})",
                   ErrorCodeName(rebuilt.Error()));
        SyncFolderTree();
        SyncPath();
        RefreshAssets(false);
        return;
    }

    // 지금 폴더는 비교 키로 다시 찾는다(사라졌으면 남은 가장 가까운 부모, 없으면 All).
    StringView key = currentKey_.View();
    bool found = false;
    uint32 folder = ResolveFolderKey(key, found);
    while (!found) {
        key = ParentKey(key);
        folder = ResolveFolderKey(key, found);
    }

    if (key.ByteCount() == currentKey_.ByteCount()) {
        PruneHistory();
        SyncFolderTree();
        SyncPath();
        RefreshAssets(true);
        return;
    }

    // 지금 폴더가 사라졌다: 이력의 지금 칸을 남은 폴더로 바꾸고 그 폴더로 간 것과 같게 한다(힌트·맨
    // 위·선택 비움 — 22.5절 ST8a4 10).
    String parent(allocator_);
    if (!parent.TryAssign(key)) {
        Log::Warning(LogAssetBrowser, "The Asset Browser could not store the current folder");
    } else if (historyIndex_ < history_.Size()) {
        history_[historyIndex_] = Move(parent);
    }

    PruneHistory();
    Navigate(folder, false);
}

Result<SharedPtr<ui::Element>> AssetBrowserView::MakeFiltersMenu() noexcept {
    auto context = ui::MenuContext::ForElement(allocator_, *this, shaper_, *filters_);
    if (!context) {
        return Result<SharedPtr<ui::Element>>::Failure(context.Error());
    }

    // 범주마다 하위 메뉴다(UE Filters 메뉴 — 33장 STD149). 보이는 형식이 없는 범주는 뺀다. 풀지
    // 못한 형식(Unknown)은 범주 없이 맨 끝 항목이다.
    AssetBrowserView* self = this;
    ui::MenuBuilder menu(context.Value(), filters_.Get());
    menu.BeginSection(FiltersText);
    bool unknownListed = false;
    for (uint32 at = 0; at < AssetCategoryCount; ++at) {
        const uint32 category = AssetCategoryBit(AssetCategoryAt(at));
        bool listed = false;
        for (usize index = 0; index < model_.TypeCount(); ++index) {
            const AssetBrowserType& type = model_.Type(static_cast<uint32>(index));
            if (!IsFilterListed(type)) {
                continue;
            }

            if (type.name.View() == UnknownAssetTypeName) {
                unknownListed = true;
            } else {
                listed = listed || (type.categories & category) != 0;
            }
        }

        if (listed) {
            menu.AddSubMenu(
                AssetCategoryText(AssetCategoryAt(at)),
                ui::MenuFill::CreateLambda([self, category](ui::MenuBuilder& sub) noexcept {
                    return self->FillCategoryFilters(sub, category);
                }));
        }
    }

    if (unknownListed) {
        menu.AddEntry(Text(AssetBrowserUnknownTypeText), TypeFilterAction(UnknownAssetTypeName));
    }

    auto panel = menu.MakePanel();
    return panel ? Result<SharedPtr<ui::Element>>::Success(panel.Value())
                 : Result<SharedPtr<ui::Element>>::Failure(panel.Error());
}

bool AssetBrowserView::IsFilterListed(const AssetBrowserType& type) const noexcept {
    return type.hasKind || type.count != 0 || IsTypeFilterEnabled(type.name.View());
}

Result<void> AssetBrowserView::FillCategoryFilters(ui::MenuBuilder& menu,
                                                   uint32 category) noexcept {
    Array<const AssetBrowserType*> listed(allocator_);
    for (usize index = 0; index < model_.TypeCount(); ++index) {
        const AssetBrowserType& type = model_.Type(static_cast<uint32>(index));
        if (IsFilterListed(type) && type.name.View() != UnknownAssetTypeName &&
            (type.categories & category) != 0) {
            if (auto pushed = listed.TryPushBack(&type); !pushed) {
                return pushed;
            }
        }
    }

    if (auto sorted = SortByShownText(listed.View(), CurrentTextContext(),
                                      [](const AssetBrowserType* type, ShownTextKey& key) noexcept {
                                          if (auto added = key.Append(type->label.View()); !added) {
                                              return added;
                                          }

                                          return key.AppendIdentifier(type->name.View());
                                      });
        !sorted) {
        return sorted;
    }

    for (const AssetBrowserType* type : listed) {
        menu.AddEntry(type->displayName, TypeFilterAction(type->name.View()));
    }

    return Result<void>::Success();
}

ui::MenuAction AssetBrowserView::TypeFilterAction(StringView name) noexcept {
    AssetBrowserView* self = this;
    return {.execute = Delegate<void()>::CreateLambda([self, name]() noexcept {
                self->SetTypeFilter(name, !self->IsTypeFilterEnabled(name));
            }),
            .isChecked = Delegate<bool()>::CreateLambda(
                [self, name]() noexcept { return self->IsTypeFilterEnabled(name); }),
            .check = ui::MenuCheckKind::Check};
}

Result<SharedPtr<ui::Element>> AssetBrowserView::MakeSettingsMenu() noexcept {
    auto context = ui::MenuContext::ForElement(allocator_, *this, shaper_, *settings_);
    if (!context) {
        return Result<SharedPtr<ui::Element>>::Failure(context.Error());
    }

    AssetBrowserView* self = this;
    ui::MenuBuilder menu(context.Value(), settings_.Get());
    menu.BeginSection(ViewTypeText);
    const auto mode = [self](AssetBrowserViewMode value) noexcept -> ui::MenuAction {
        return {.execute = Delegate<void()>::CreateLambda(
                    [self, value]() noexcept { self->ChooseViewMode(value); }),
                .isChecked = Delegate<bool()>::CreateLambda(
                    [self, value]() noexcept { return self->mode_ == value; }),
                .check = ui::MenuCheckKind::Radio};
    };
    menu.AddEntry(TilesText, mode(AssetBrowserViewMode::Tiles));
    menu.AddEntry(ListText, mode(AssetBrowserViewMode::List));
    AddThumbnailMenu(menu);
    menu.BeginSection(ContentSectionText);
    menu.AddEntry(AssetBrowserShowEngineText,
                  {.execute = Delegate<void()>::CreateLambda(
                       [self]() noexcept { self->SetShowEngineContent(!self->showEngine_); }),
                   .canExecute = Delegate<bool()>::CreateLambda(
                       [self]() noexcept { return !self->engineOnly_; }),
                   .isChecked = Delegate<bool()>::CreateLambda(
                       [self]() noexcept { return self->showEngine_; }),
                   .check = ui::MenuCheckKind::Check});
    menu.AddEntry(AssetBrowserShowPluginText,
                  {.execute = Delegate<void()>::CreateLambda(
                       [self]() noexcept { self->SetShowPluginContent(!self->showPlugins_); }),
                   .canExecute = Delegate<bool()>::CreateLambda(
                       [self]() noexcept { return !self->engineOnly_; }),
                   .isChecked = Delegate<bool()>::CreateLambda(
                       [self]() noexcept { return self->showPlugins_; }),
                   .check = ui::MenuCheckKind::Check});
    auto panel = menu.MakePanel();
    return panel ? Result<SharedPtr<ui::Element>>::Success(panel.Value())
                 : Result<SharedPtr<ui::Element>>::Failure(panel.Error());
}

bool AssetBrowserView::SelfCheck(const PanelSelfCheckContext& context) noexcept {
    if (!context.menuAsset.IsNull()) {
        return CaptureAssetMenu(context);
    }

    if (context.sampleAssets) {
        const bool filtered = CheckTypeFilterBrowse(true);
        return CheckPreview(context) && filtered;
    }

    // 처음 상태를 적어 둔다(22.5절 ST8a4 12 — 끝에 되돌린다). 이력·필터는 옮겨 두고 빈 채로 본다.
    const AssetBrowserViewMode mode = mode_;
    const AssetBrowserSortColumn sortColumn = sortColumn_;
    const bool sortAscending = sortAscending_;
    String query(allocator_);
    String current(allocator_);
    Array<uint64> selected(allocator_);
    bool saved = query.TryAssign(query_.View()) && current.TryAssign(currentKey_.View()) &&
                 selected.TryAppend(AssetView()->SelectedKeys()).IsOk();
    Array<String> history(Move(history_));
    Array<String> typeFilter(Move(typeFilter_));
    const usize historyIndex = historyIndex_;
    historyIndex_ = 0;
    query_.Clear();
    if (!saved) {
        Log::Error(LogAssetBrowser, "Shell self-test check failed: the Asset Browser state could "
                                    "be saved");
    }

    // 22장 검사는 엔진 콘텐츠를 본다(프로젝트가 열리면 기본 꺼짐 — 23장 STD58).
    const bool showEngine = showEngine_;
    const bool showPlugins = showPlugins_;
    SetShownContent(true, true);
    bool passed = saved;
    passed = CheckTree() && passed;
    passed = CheckViewFeatures() && passed;
    passed = CheckActions() && passed;
    passed = CheckDropMenu(context) && passed;
    passed = CheckContextMenus() && passed;
    passed = CheckBrowsing() && passed;
    passed = CheckKinds(context) && passed;
    passed = CheckThumbnails(context) && passed;
    passed = CheckPreview(context) && passed;
    if (context.scratchProject) {
        passed = CheckImport() && passed;
        passed = CheckImportOptions(context) && passed;
        passed = CheckNewAsset() && passed;
        passed = CheckNewFolder(context) && passed;
        passed = CheckFolderTree(context) && passed;
        passed = CheckBasicOperations(context) && passed;
        passed = CleanUpSelfTestContent() && passed;
    } else {
        Log::Info(LogAssetBrowser, "The Asset Browser import checks are skipped on a user project");
    }

    SetShownContent(showEngine, showPlugins);
    // 되돌린다: 필터·검색어·폴더·보기·정렬·이력·선택 순서다(이력은 Navigate가 쓰지 않게 끝에 둔다).
    typeFilter_ = Move(typeFilter);
    if (!query_.TryAssign(query.View())) {
        Log::Warning(LogAssetBrowser, "The Asset Browser search could not be restored");
    }

    bool found = false;
    uint32 folder = ResolveFolderKey(current.View(), found);
    Navigate(found ? folder : AssetBrowserNoFolder, false);
    SetViewMode(mode);
    ApplySort(sortColumn == AssetBrowserSortColumn::Type   ? AssetBrowserTypeColumn
              : sortColumn == AssetBrowserSortColumn::Path ? AssetBrowserPathColumn
                                                           : AssetBrowserNameColumn,
              sortAscending ? ui::ColumnSortMode::Ascending : ui::ColumnSortMode::Descending);
    history_ = Move(history);
    historyIndex_ = historyIndex;
    PruneHistory();
    for (const uint64 key : selected) {
        if (ContainsKey(shown_.View(), key)) {
            WarnFailure(AssetView()->SetItemSelection(key, true), "restore the selection");
        }
    }

    UpdateFooter();
    return passed;
}

bool AssetBrowserView::CheckTree() noexcept {
    bool passed = true;
    const auto expect = [&passed](bool condition, StringView check) noexcept {
        if (!condition) {
            Log::Error(LogAssetBrowser, "Shell self-test check failed: {Check}", check);
            passed = false;
        }
    };

    const uint32 engine = model_.FindFolderByPath(EngineMount);
    const AssetBrowserFolder* engineFolder = model_.Folder(engine);
    expect(engineFolder != nullptr && engineFolder->parent == AssetBrowserNoFolder,
           "the /Engine folder is a tree root");
    expect(engineFolder != nullptr && folders_->FindIndex(engineFolder->viewKey).IsOk(),
           "the folder tree shows the /Engine folder");
    expect(folders_->FindIndex(AssetBrowserAllViewKey).IsOk(), "the folder tree shows All");

    // 모든 폴더를 펼친 트리에 보이는 폴더마다 행이 있다(행 원본·자식 키를 화면 쪽에서 본다).
    expect(folders_->ExpandAll().IsOk(), "the folder tree expands every folder");
    bool rows = true;
    for (usize at = 0; at < model_.FolderCount(); ++at) {
        const auto folder = static_cast<uint32>(at);
        rows = rows && (!IsFolderVisible(folder) ||
                        folders_->FindIndex(model_.Folder(folder)->viewKey).IsOk());
    }

    expect(rows, "the expanded folder tree has a row for every visible folder");

    // 폴더마다 트리에서 고르면(사람 클릭과 같은 선택 통지 경로) 그 폴더로 가고 보기 원본 줄이 하위
    // 폴더 + 바로 아래 에셋이다.
    usize direct = 0;
    bool listed = true;
    for (usize at = 0; at < model_.FolderCount(); ++at) {
        const auto folder = static_cast<uint32>(at);
        if (!IsFolderVisible(folder)) {
            continue;
        }

        folders_->ClearSelection();
        const bool selected =
            folders_->SetItemSelection(model_.Folder(folder)->viewKey, true).IsOk() &&
            CurrentFolder() == folder;
        usize expected = FolderChildCount(model_.Folder(folder)->viewKey);
        usize assets = 0;
        for (usize item = 0; item < model_.ItemCount(); ++item) {
            assets += model_.ItemAt(item).folder == folder ? 1 : 0;
        }

        expected += assets;
        direct += assets;
        if (!selected || AssetView() == nullptr || shown_.Size() != expected ||
            tileSource_->RootCount() != expected) {
            Log::Error(LogAssetBrowser,
                       "Shell self-test check failed: selecting folder '{Folder}' in the tree "
                       "shows its {Count} entries",
                       model_.Folder(folder)->path.View(), expected);
            listed = false;
        }
    }

    expect(listed, "selecting each folder shows its subfolders and assets");

    // 색인에서 따로 본다: 모든 항목의 디렉터리가 폴더로 있고, 폴더별 수의 합이 전체다.
    AssetIndex& index = session_.Service().Index();
    Array<const AssetIndexEntry*> entries(allocator_);
    bool directories = index.ListUnder(StringView(), true, entries).IsOk();
    for (const AssetIndexEntry* entry : entries) {
        auto path = ParseLogicalPath(allocator_, entry->path.View());
        directories = directories && path &&
                      model_.FindFolderByPath(path.Value().Directory()) != AssetBrowserNoFolder;
    }

    expect(directories, "every indexed asset's directory is a folder in the tree");
    expect(direct == entries.Size() && model_.ItemCount() == entries.Size(),
           "every indexed asset is shown in one folder");
    expect(direct != 0, "the engine content has at least one asset");
    folders_->CollapseAll();
    WarnFailure(folders_->SetExpanded(AssetBrowserAllViewKey, true), "expand the All folder");
    return passed;
}

bool AssetBrowserView::CheckViewFeatures() noexcept {
    bool passed = true;
    const auto expect = [&passed](bool condition, StringView check) noexcept {
        if (!condition) {
            Log::Error(LogAssetBrowser, "Shell self-test check failed: {Check}", check);
            passed = false;
        }
    };

    AssetIndex& index = session_.Service().Index();
    Array<const AssetIndexEntry*> entries(allocator_);
    expect(index.ListUnder(StringView(), true, entries).IsOk(), "the asset index lists entries");
    // 형식을 푼 첫 에셋이다(모델 순서 — 색인 순서와 같다).
    const AssetBrowserItem* resolved = nullptr;
    for (usize at = 0; resolved == nullptr && at < model_.ItemCount(); ++at) {
        const AssetBrowserItem& item = model_.ItemAt(at);
        if (model_.Type(item.type).name.View() != UnknownAssetTypeName) {
            resolved = &item;
        }
    }

    expect(resolved != nullptr, "an engine asset has a resolved type name");
    if (resolved == nullptr) {
        return passed;
    }

    // 보기 전환: 원본 줄 수와 바닥 줄이 같다(만든 행 수가 아니다).
    Navigate(resolved->folder, true);
    SetViewMode(AssetBrowserViewMode::List);
    const usize listed = listSource_->RootCount();
    const usize listedFooter = footerCount_;
    SetViewMode(AssetBrowserViewMode::Tiles);
    expect(listed == shown_.Size() && listedFooter == listed &&
               tileSource_->RootCount() == listed && footerCount_ == listed,
           "switching between Tiles and List keeps the item count");
    const AssetBrowserType& type = model_.Type(resolved->type);
    expect(ContainsKey(shown_.View(), resolved->viewKey), "the asset's folder shows the asset");
    expect(kinds_ == nullptr || type.hasKind, "a resolved engine asset type has a registered kind");

    // All 검색: 색인을 대소문자 무시 부분 일치로 직접 센 수와 같다.
    const StringView name = resolved->Name();
    usize matches = 0;
    usize typed = 0;
    for (const AssetIndexEntry* entry : entries) {
        const StringView path = entry->path.View();
        StringView leaf = path;
        for (usize at = path.ByteCount(); at > 0; --at) {
            if (path.Data()[at - 1] == '/') {
                leaf = path.SliceBytes(at, path.ByteCount() - at);
                break;
            }
        }

        matches += leaf.Contains(name, StringComparison::IgnoreAsciiCase) ? 1 : 0;
        typed += entry->type == type.id ? 1 : 0;
    }

    Navigate(AssetBrowserNoFolder, true);
    SetSearch(name);
    expect(shown_.Size() == matches && footerCount_ == matches,
           "searching All for an asset name counts the case-insensitive index matches");
    SetSearch("\x7f\x7f no such asset \x7f\x7f");
    expect(shown_.IsEmpty() && footerCount_ == 0, "searching for a missing name shows nothing");
    SetSearch(StringView());

    // 형식 필터: 보이는 항목이 모두 그 형식이고 수가 색인에서 센 것과 같다.
    SetTypeFilter(type.name.View(), true);
    bool allTyped = true;
    for (const uint64 key : shown_) {
        const AssetBrowserViewEntry entry = model_.FindEntryByViewKey(key);
        allTyped = allTyped && entry.IsValid() && !entry.folder &&
                   model_.Type(model_.ItemAt(entry.index).type).id == type.id;
    }

    expect(allTyped && shown_.Size() == typed,
           "the type filter shows exactly the index entries of that type");
    SetTypeFilter(type.name.View(), false);

    // Name 내림 정렬은 폴더 묶음·에셋 묶음 안에서 각각 오름의 역순이다(2차 키 경로까지).
    Navigate(resolved->folder, true);
    SetViewMode(AssetBrowserViewMode::List);
    ApplySort(AssetBrowserNameColumn, ui::ColumnSortMode::Ascending);
    Array<uint64> ascending(allocator_);
    expect(ascending.TryAppend(shown_.View()).IsOk(), "the ascending order could be stored");
    ApplySort(AssetBrowserNameColumn, ui::ColumnSortMode::Descending);
    usize folderCount = 0;
    while (folderCount < ascending.Size() &&
           model_.FindEntryByViewKey(ascending[folderCount]).folder) {
        ++folderCount;
    }

    bool reversed = ascending.Size() == shown_.Size();
    for (usize at = 0; reversed && at < shown_.Size(); ++at) {
        const usize mirror =
            at < folderCount ? folderCount - 1 - at : folderCount + (shown_.Size() - 1 - at);
        reversed = shown_[at] == ascending[mirror];
    }

    expect(reversed, "Name descending reverses each of the folder and asset groups");

    // 뒤로·앞으로가 폴더를 되돌린다.
    const uint32 before = CurrentFolder();
    Navigate(AssetBrowserNoFolder, true);
    expect(Back() && CurrentFolder() == before, "Back returns to the previous folder");
    expect(Forward() && CurrentFolder() == AssetBrowserNoFolder,
           "Forward returns to the next folder");

    // 바닥 줄이 보이는 수와 고른 수를 말한다.
    Navigate(resolved->folder, true);
    WarnFailure(AssetView()->SetItemSelection(resolved->viewKey, true), "select an asset");
    expect(footerCount_ == shown_.Size() && footerSelected_ == 1,
           "the footer counts the shown and selected items");

    // 보기를 바꿔도 고른 것이 남는다(UiDemo 견본 273을 옮김 — ST8a6 리뷰).
    const AssetBrowserViewMode mode = mode_;
    SetViewMode(mode == AssetBrowserViewMode::List ? AssetBrowserViewMode::Tiles
                                                   : AssetBrowserViewMode::List);
    const bool keptOnce =
        AssetView()->SelectedKeys().Size() == 1 && AssetView()->IsSelected(resolved->viewKey);
    SetViewMode(mode);
    expect(keptOnce && AssetView()->SelectedKeys().Size() == 1 &&
               AssetView()->IsSelected(resolved->viewKey) && footerSelected_ == 1,
           "switching between Tiles and List keeps the selection");
    return passed;
}

Vec2 AssetBrowserView::ComputeDesiredSize(float) const noexcept {
    return stack_ ? stack_->GetDesiredSize() : Vec2{};
}

Result<void> AssetBrowserView::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!stack_) {
        return Result<void>::Success();
    }

    arranging_ = true;
    auto arranged =
        stack_->ArrangeIfNeeded(geometry.MakeChild(geometry.size, {1, 0, 0, 1, 0, 0}, {}, {}));
    if (arranged && contextMenu_) {
        arranged =
            contextMenu_->ArrangeIfNeeded(geometry.MakeChild({}, {1, 0, 0, 1, 0, 0}, {}, {}));
    }

    arranging_ = false;
    topTile_.Reset();
    // 배치 중 확정된 이름은 목록 배치가 끝난 뒤 바꾼다(목록 배치 안에서 모델을 바꾸지 않는다 —
    // 22.5절 ST8a5b 7). 새 에셋 임시 항목이면 만들거나 버린다(33.12절 5).
    if (commitKey_ != 0) {
        const uint64 key = commitKey_;
        commitKey_ = 0;
        if (IsPendingCreate(key)) {
            FinishCreateAsset(commitName_.View(), true);
        } else if (IsPendingFolder(key)) {
            FinishCreateFolder(commitName_.View(), true);
        } else {
            StartRename(key, commitName_.View());
        }

        commitName_.Clear();
    }

    if (reopenCreate_) {
        reopenCreate_ = false;
        KeepCreateEditing();
    }

    if (reopenFolder_) {
        reopenFolder_ = false;
        KeepFolderEditing();
    }

    // 행이 만들어진 뒤라 대기 동작(보이기·이름 편집 시작)을 마친다(22.5절 ST8a5b 7, 트리는 36장).
    RunPending();
    RunTreePending();
    return arranged;
}

} // namespace rocks::editor
