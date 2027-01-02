#include "ReferenceViewerPanel.h"

#include "../AssetBrowserLog.h"
#include "../AssetEditorMissing.h"
#include "../Model/AssetBrowserIcons.h"
#include "ReferenceViewerTexts.h"
#include "ReferenceViewerTreeRow.h"
#include "ReferenceViewerTreeSource.h"

#include <AssetDatabase/LogicalPath.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringBuilder.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <UiCore/KeyEvent.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/ComboButton.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/Splitter.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Lists/TreeView.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

// 윗줄 여백·간격은 Asset Browser 도구 막대와 같다(22.5절 ST8a4 1).
constexpr Vec4 ReferenceViewerBarPadding{4, 4, 4, 4};
constexpr float ReferenceViewerBarGap = 4.0f;
// 두 트리는 반씩 나눈다(UE 그래프의 왼쪽 참조자·오른쪽 의존).
constexpr float ReferenceViewerColumnShare = 0.5f;
// 머리 열 id다(열 하나 — 정렬·숨기기 없음).
constexpr StringView ReferenceViewerColumnId = "Assets";
// 행 메뉴 Edit... 아이콘이다(Inspector 에셋 칸 Edit와 같다).
constexpr ui::VectorImageKey ReferenceViewerEditIcon = ui::VectorImageKey::FromPath("Common/Edit");
// self-test 뿌리(엔진 머티리얼 — 33.14절 5)와 캡처 파일이다(Saved/RocksStrata).
constexpr StringView ReferenceViewerSelfTestPath = "/Engine/Materials/M_DefaultSurface";
constexpr StringView ReferenceViewerSelfTestName = "M_DefaultSurface";
constexpr StringView ReferenceViewerCaptureFileName = "ReferenceViewer.ppm";

// Filters 메뉴 항목이다(UE 토글 명령 순서 — Management는 Build·Import Owner 둘).
struct ReferenceViewerFilter {
    PackageDependencyKind kind;
    TextLiteral show;
    TextLiteral name;
};

constexpr ReferenceViewerFilter ReferenceViewerFilters[] = {
    {PackageDependencyKind::Hard, ReferenceViewerShowHardText, ReferenceViewerKindHardText},
    {PackageDependencyKind::Soft, ReferenceViewerShowSoftText, ReferenceViewerKindSoftText},
    {PackageDependencyKind::EditorOnly, ReferenceViewerShowEditorOnlyText,
     ReferenceViewerKindEditorOnlyText},
    {PackageDependencyKind::Build, ReferenceViewerShowBuildText, ReferenceViewerKindBuildText},
    {PackageDependencyKind::ImportOwner, ReferenceViewerShowImportOwnerText,
     ReferenceViewerKindImportOwnerText},
};

ui::StackSlot BarSlot() noexcept {
    return {.before = ReferenceViewerBarPadding.y,
            .after = ReferenceViewerBarPadding.w,
            .crossBefore = ReferenceViewerBarPadding.x,
            .crossAfter = ReferenceViewerBarPadding.z};
}

// 논리 경로의 마지막 마디다("/Engine/Materials/M_X" → "M_X").
StringView LastPathSegment(StringView path) noexcept {
    usize at = path.ByteCount();
    while (at > 0 && path.Data()[at - 1] != '/') {
        --at;
    }

    return path.SliceBytes(at, path.ByteCount() - at);
}

bool IsAssetRow(const ReferenceViewerRow& row) noexcept {
    return (row.kind == ReferenceViewerNodeKind::Asset ||
            row.kind == ReferenceViewerNodeKind::Root) &&
           row.entry != nullptr;
}

} // namespace

ReferenceViewerPanel::ReferenceViewerPanel(Allocator& allocator, const AssetIndex& index,
                                           SharedPtr<ui::TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), index_(index), shaper_(Move(shaper)),
      model_(allocator, index) {
}

ReferenceViewerPanel::~ReferenceViewerPanel() noexcept {
    // 메뉴 함수가 this를 잡았다.
    if (filters_) {
        filters_->DisconnectMenu();
    }

    if (rowMenu_) {
        rowMenu_->DisconnectMenu();
    }
}

Result<void> ReferenceViewerPanel::Initialize() noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto stack = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto menu = ui::MenuAnchor::MakeContextAnchor(allocator_);
    if (!stack || !menu) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    stack_ = stack.Value();
    auto ready = BuildBar();
    if (ready) {
        ready = BuildBody();
    }

    if (ready) {
        ready = TryAddChild(stack_);
    }

    if (ready) {
        menu.Value()->SetMenuFactory(
            ui::MenuAnchor::MenuFactory::CreateRaw(this, &ReferenceViewerPanel::MakeRowMenu));
        ready = TryAddChild(menu.Value());
    }

    if (!ready) {
        return ready;
    }

    rowMenu_ = menu.Value();
    initialized_ = true;
    SyncView();
    return Result<void>::Success();
}

Result<void> ReferenceViewerPanel::BuildBar() noexcept {
    auto bar = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    auto root = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    auto filters = SharedPtr<ui::ComboButton>::TryMake(allocator_, allocator_);
    auto label =
        ui::MakePlainLabel(allocator_, shaper_, ReferenceViewerFiltersText, ui::NormalFontSize);
    if (!bar || !root || !filters) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (!label) {
        return Result<void>::Failure(label.Error());
    }

    auto ready = filters.Value()->Construct({.content = label.Value(),
                                             .makeMenu = ui::MenuAnchor::MenuFactory::CreateRaw(
                                                 this, &ReferenceViewerPanel::MakeFiltersMenu)});
    if (ready) {
        ready = bar.Value()->TryAddSlot(root.Value(), {.rule = ui::StackSizeRule::Fill,
                                                       .alignment = ui::StackAlignment::Center});
    }

    if (ready) {
        ready = bar.Value()->TryAddSlot(filters.Value(), {.before = ReferenceViewerBarGap,
                                                          .alignment = ui::StackAlignment::Center});
    }

    if (ready) {
        ready = stack_->TryAddSlot(bar.Value(), BarSlot());
    }

    if (!ready) {
        return ready;
    }

    rootLabel_ = root.Value();
    filters_ = filters.Value();
    return Result<void>::Success();
}

Result<void> ReferenceViewerPanel::BuildBody() noexcept {
    auto body = SharedPtr<ui::Splitter>::TryMake(allocator_, allocator_);
    auto empty = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto hint =
        ui::MakePlainLabel(allocator_, shaper_, ReferenceViewerEmptyText, ui::NormalFontSize);
    if (!body || !empty) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (!hint) {
        return Result<void>::Failure(hint.Error());
    }

    body.Value()->SetOrientation(ui::StackDirection::Horizontal);
    const struct {
        ReferenceViewerSide side;
        TextLiteral title;
    } columns[] = {{ReferenceViewerSide::Referencers, ReferenceViewerReferencersText},
                   {ReferenceViewerSide::Dependencies, ReferenceViewerDependenciesText}};
    for (const auto& column : columns) {
        auto built = BuildColumn(column.side, Text(column.title));
        if (!built) {
            return Result<void>::Failure(built.Error());
        }

        if (auto added =
                body.Value()->AddSlot(built.Value(), {.value = ReferenceViewerColumnShare});
            !added) {
            return added;
        }
    }

    hint.Value()->SetColor(ui::ColorRef{ui::ColorSource::SubduedForeground});
    empty.Value()->SetContentAlignment(ui::StackAlignment::Center, ui::StackAlignment::Center);
    // 바탕은 패널이 그린다. Frame의 기본 brush는 흰 사각형이다.
    auto ready = empty.Value()->SetStyleBrush(ui::StyleBrush::None());
    if (ready) {
        ready = empty.Value()->TryAddChild(hint.Value());
    }

    if (ready) {
        ready = stack_->TryAddSlot(body.Value(), ui::Fill(1));
    }

    if (ready) {
        ready = stack_->TryAddSlot(empty.Value(), ui::Fill(1));
    }

    if (!ready) {
        return ready;
    }

    body_ = body.Value();
    empty_ = empty.Value();
    return Result<void>::Success();
}

Result<SharedPtr<ui::VerticalStack>> ReferenceViewerPanel::BuildColumn(ReferenceViewerSide side,
                                                                       const Text& title) noexcept {
    const auto at = static_cast<usize>(side);
    auto column = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto header = SharedPtr<ui::HeaderRow>::TryMake(allocator_, allocator_, shaper_);
    auto source = SharedPtr<ReferenceViewerTreeSource>::TryMake(allocator_, *this, side);
    if (!column || !header || !source) {
        return Result<SharedPtr<ui::VerticalStack>>::Failure(ErrorCode::OutOfMemory);
    }

    auto tree = SharedPtr<ui::TreeView>::TryMake(allocator_, allocator_, *source.Value());
    if (!tree) {
        return Result<SharedPtr<ui::VerticalStack>>::Failure(tree.Error());
    }

    auto ready = header.Value()->Initialize(ui::NormalFontSize);
    if (ready) {
        auto added = header.Value()->AddColumn({.id = ReferenceViewerColumnId,
                                                .label = title.Clone(),
                                                .sortable = false,
                                                .hideable = false});
        ready = added ? Result<void>::Success() : Result<void>::Failure(added.Error());
    }

    if (ready) {
        ready = tree.Value()->SetRowHeight(ReferenceViewerRowHeight);
    }

    if (ready) {
        ready = column.Value()->TryAddSlot(header.Value(), {});
    }

    if (ready) {
        ready = column.Value()->TryAddSlot(tree.Value(), ui::Fill(1));
    }

    if (!ready) {
        return Result<SharedPtr<ui::VerticalStack>>::Failure(ready.Error());
    }

    ReferenceViewerPanel* self = this;
    tree.Value()->SetOnExpansionChanged(Delegate<void(uint64, bool)>::CreateLambda(
        [self](uint64 key, bool expanded) noexcept { self->OnExpansion(key, expanded); }));
    tree.Value()->SetOnSelectionChanged(Delegate<void(ui::SelectionCause)>::CreateLambda(
        [self, side](ui::SelectionCause) noexcept { self->OnSelection(side); }));
    tree.Value()->SetOnItemDoubleClicked(Delegate<void(uint64)>::CreateLambda(
        [self](uint64 key) noexcept { self->Activate(key, false); }));
    sources_[at] = source.Value();
    trees_[at] = tree.Value();
    return Result<SharedPtr<ui::VerticalStack>>::Success(column.Value());
}

Result<void> ReferenceViewerPanel::SetRoots(Span<const AssetId> roots) noexcept {
    if (!initialized_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto set = model_.SetRoots(roots);
    SyncView();
    if (!set) {
        Log::Warning(LogAssetBrowser, "The Reference Viewer could not show the roots ({Error})",
                     ErrorCodeName(set.Error()));
        return set;
    }

    rootsChanged_.ExecuteIfBound(model_.Roots());
    return set;
}

void ReferenceViewerPanel::SyncView() noexcept {
    // 키가 바뀌었으니 트리 펼침을 모델 것으로 새로 두고 선택을 비운다.
    Array<uint64> expanded(allocator_);
    if (auto listed = model_.ExpandedKeys(expanded); !listed) {
        Log::Warning(LogAssetBrowser,
                     "The Reference Viewer expansion could not be listed ({Error}); the trees "
                     "show collapsed",
                     ErrorCodeName(listed.Error()));
        expanded.Clear();
    }

    syncing_ = true;
    for (usize at = 0; at < ReferenceViewerSideCount; ++at) {
        ui::TreeView& tree = *trees_[at];
        tree.CollapseAll();
        tree.ClearSelection();
        for (uint64 key : expanded) {
            if (static_cast<usize>(model_.Row(key).side) != at) {
                continue;
            }

            if (auto set = tree.SetExpanded(key, true); !set) {
                Log::Warning(LogAssetBrowser,
                             "The Reference Viewer could not expand row {Key} ({Error})", key,
                             ErrorCodeName(set.Error()));
            }
        }

        tree.Refresh();
    }

    syncing_ = false;
    menuKey_ = ReferenceViewerNoKey;
    const bool empty = model_.Roots().IsEmpty();
    body_->SetVisibility(empty ? ui::Visibility::Collapsed : ui::Visibility::Visible);
    empty_->SetVisibility(empty ? ui::Visibility::Visible : ui::Visibility::Collapsed);
    UpdateRootLabel();
    InvalidateLayout();
}

void ReferenceViewerPanel::UpdateRootLabel() noexcept {
    const Span<const AssetId> roots = model_.Roots();
    Text text = Text::FromValue({});
    if (roots.Size() > 1) {
        text = Text::Format(ReferenceViewerRootCountText, {{"Count", roots.Size()}});
    } else if (roots.Size() == 1) {
        const uint64 key = model_.RootKey(ReferenceViewerSide::Dependencies, 0);
        text = NameText(model_.Row(key));
    }

    if (auto bound = ui::BindPlainLabel(*rootLabel_, shaper_, text, ui::NormalFontSize); !bound) {
        Log::Warning(LogAssetBrowser, "The Reference Viewer root name could not be shown ({Error})",
                     ErrorCodeName(bound.Error()));
    }
}

ReferenceViewerRowLook ReferenceViewerPanel::LookOf(const ReferenceViewerRow& row) const noexcept {
    if (row.kind == ReferenceViewerNodeKind::More) {
        return {.icon = ui::icons::Ellipsis,
                .tint = ui::ThemeSlot::White25,
                .nameColor = ui::ColorRef{ui::ColorSource::SubduedForeground}};
    }

    if (row.entry == nullptr) {
        return {.icon = ui::icons::Warning,
                .tint = ui::ThemeSlot::Warning,
                .nameColor = ui::ColorRef::FromTheme(ui::ThemeSlot::Warning)};
    }

    const AssetKindDesc* kind = kinds_ != nullptr ? kinds_->Find(row.entry->type) : nullptr;
    if (kind == nullptr || kind->icon.IsNull()) {
        return {.icon = UnknownAssetTypeIcon, .tint = UnknownAssetTypeTint};
    }

    return {.icon = kind->icon, .tint = kind->tint};
}

Text ReferenceViewerPanel::NameText(const ReferenceViewerRow& row) const noexcept {
    if (row.kind == ReferenceViewerNodeKind::More) {
        return Text::Format(ReferenceViewerMoreText, {{"Count", row.moreCount}});
    }

    if (row.entry != nullptr) {
        return Text::FromValue(LastPathSegment(row.entry->path.View()));
    }

    auto id = TryFormat(allocator_, "{}", row.asset);
    return Text::Format(ReferenceViewerMissingText,
                        {{"Id", Text::FromValue(id ? id.Value().View() : StringView{})}});
}

Text ReferenceViewerPanel::KindsText(uint32 edgeKinds) const noexcept {
    Text joined;
    bool first = true;
    for (const ReferenceViewerFilter& filter : ReferenceViewerFilters) {
        if ((edgeKinds & DependencyKindBit(filter.kind)) == 0) {
            continue;
        }

        joined = first ? Text(filter.name)
                       : Text::Format(ReferenceViewerKindJoinText,
                                      {{"Left", joined}, {"Right", Text(filter.name)}});
        first = false;
    }

    return joined;
}

ui::TreeView* ReferenceViewerPanel::Tree(ReferenceViewerSide side) const noexcept {
    return trees_[static_cast<usize>(side)].Get();
}

bool ReferenceViewerPanel::ShowsEmptyHint() const noexcept {
    return empty_ && empty_->GetVisibility() != ui::Visibility::Collapsed;
}

void ReferenceViewerPanel::OnExpansion(uint64 key, bool expanded) noexcept {
    if (syncing_ || key == ReferenceViewerNoKey) {
        return;
    }

    if (!expanded) {
        model_.Collapse(key);
        return;
    }

    if (auto opened = model_.Expand(key); !opened) {
        Log::Warning(LogAssetBrowser, "The Reference Viewer could not expand row {Key} ({Error})",
                     key, ErrorCodeName(opened.Error()));
        syncing_ = true;
        (void)Tree(model_.Row(key).side)->SetExpanded(key, false);
        syncing_ = false;
    }
}

void ReferenceViewerPanel::OnSelection(ReferenceViewerSide side) noexcept {
    // 고른 것은 한 쪽에만 둔다(Enter·메뉴가 볼 쪽).
    if (!Tree(side)->SelectedKey()) {
        return;
    }

    activeSide_ = side;
    const auto other = side == ReferenceViewerSide::Referencers ? ReferenceViewerSide::Dependencies
                                                                : ReferenceViewerSide::Referencers;
    Tree(other)->ClearSelection();
}

void ReferenceViewerPanel::Activate(uint64 key, bool open) noexcept {
    const ReferenceViewerRow row = model_.Row(key);
    if (row.kind == ReferenceViewerNodeKind::More) {
        // 같은 부모의 키는 그대로다 — 트리만 다시 읽는다.
        if (auto shown = model_.ShowMore(key); !shown) {
            Log::Warning(LogAssetBrowser, "The Reference Viewer could not show more rows ({Error})",
                         ErrorCodeName(shown.Error()));
        }

        Tree(row.side)->Refresh();
        return;
    }

    if (!IsAssetRow(row)) {
        return;
    }

    if (open) {
        OpenAsset(row.asset);
    } else {
        MakeRoot(row.asset);
    }
}

void ReferenceViewerPanel::MakeRoot(AssetId asset) noexcept {
    if (!index_.FindById(asset)) {
        Log::Info(LogAssetBrowser,
                  "The Reference Viewer cannot show {Asset}: it is no longer in the asset index",
                  asset);
        return;
    }

    const AssetId roots[] = {asset};
    (void)SetRoots(roots);
}

bool ReferenceViewerPanel::CanOpenAsset(AssetId asset) const noexcept {
    if (kinds_ == nullptr) {
        return false;
    }

    auto found = index_.FindById(asset);
    return found && kinds_->CanOpen(found.Value()->type);
}

Text ReferenceViewerPanel::EditToolTip(AssetId asset) noexcept {
    const auto found = index_.FindById(asset);
    if (!found || session_ == nullptr || CanOpenAsset(asset)) {
        return {};
    }

    const AssetIndexEntry& entry = *found.Value();
    return AssetEditorMissingText(*session_, kinds_, entry.type, entry.path.View());
}

void ReferenceViewerPanel::OpenAsset(AssetId asset) noexcept {
    if (kinds_ == nullptr) {
        return;
    }

    auto found = index_.FindById(asset);
    if (!found) {
        Log::Info(LogAssetBrowser,
                  "The Reference Viewer cannot open {Asset}: it is no longer in the asset index",
                  asset);
        return;
    }

    const AssetIndexEntry& entry = *found.Value();
    if (!kinds_->CanOpen(entry.type)) {
        if (session_ == nullptr) {
            Log::Info(LogAssetBrowser, "No editor is available for '{Path}'", entry.path.View());
            return;
        }

        NotifyAssetEditorMissing(
            allocator_, notifications_,
            AssetEditorMissingText(*session_, kinds_, entry.type, entry.path.View()),
            entry.path.View());
        return;
    }

    if (auto opened = kinds_->Open(entry.type, asset); !opened) {
        Log::Warning(LogAssetBrowser, "The Reference Viewer could not open {Asset} ({Error})",
                     entry.path.View(), ErrorCodeName(opened.Error()));
    }
}

void ReferenceViewerPanel::ToggleKind(uint32 bit) noexcept {
    if (auto set = model_.SetKinds(model_.Kinds() ^ bit); !set) {
        Log::Warning(LogAssetBrowser, "The Reference Viewer could not change its filters ({Error})",
                     ErrorCodeName(set.Error()));
    }

    SyncView();
}

Result<SharedPtr<ui::Element>> ReferenceViewerPanel::MakeFiltersMenu() noexcept {
    auto context = ui::MenuContext::ForElement(allocator_, *this, shaper_, *filters_);
    if (!context) {
        return Result<SharedPtr<ui::Element>>::Failure(context.Error());
    }

    ReferenceViewerPanel* self = this;
    ui::MenuBuilder menu(context.Value(), filters_.Get());
    menu.BeginSection(ReferenceViewerFiltersText);
    for (const ReferenceViewerFilter& filter : ReferenceViewerFilters) {
        const uint32 bit = DependencyKindBit(filter.kind);
        menu.AddEntry(Text(filter.show),
                      {.execute = Delegate<void()>::CreateLambda(
                           [self, bit]() noexcept { self->ToggleKind(bit); }),
                       .isChecked = Delegate<bool()>::CreateLambda(
                           [self, bit]() noexcept { return (self->model_.Kinds() & bit) != 0; }),
                       .check = ui::MenuCheckKind::Check});
    }

    auto panel = menu.MakePanel();
    return panel ? Result<SharedPtr<ui::Element>>::Success(panel.Value())
                 : Result<SharedPtr<ui::Element>>::Failure(panel.Error());
}

Result<SharedPtr<ui::Element>> ReferenceViewerPanel::MakeRowMenu() noexcept {
    auto context = ui::MenuContext::ForElement(allocator_, *this, shaper_, *rowMenu_);
    if (!context) {
        return Result<SharedPtr<ui::Element>>::Failure(context.Error());
    }

    // 메뉴는 연 때의 에셋 id를 쥔다(행 키는 다시 만들기 뒤 다른 마디일 수 있다).
    ReferenceViewerPanel* self = this;
    const ReferenceViewerRow menuRow = model_.Row(menuKey_);
    const bool asset = IsAssetRow(menuRow);
    const AssetId target = asset ? menuRow.asset : AssetId{};
    ui::MenuBuilder menu(context.Value(), rowMenu_.Get());
    menu.BeginSection(Text(ReferenceViewerNameText));
    menu.AddEntry(Text(ReferenceViewerEditText),
                  {.execute = Delegate<void()>::CreateLambda(
                       [self, target]() noexcept { self->OpenAsset(target); }),
                   .canExecute = Delegate<bool()>::CreateLambda(
                       [self, target]() noexcept { return self->CanOpenAsset(target); }),
                   .icon = ReferenceViewerEditIcon,
                   .toolTip = EditToolTip(target)});
    menu.AddEntry(Text(ReferenceViewerBrowseText),
                  {.execute = Delegate<void()>::CreateLambda([self, target]() noexcept {
                       if (auto shown = self->browsing_->ShowAsset(target); !shown) {
                           Log::Warning(LogAssetBrowser,
                                        "The Reference Viewer could not browse to {Asset} "
                                        "({Error})",
                                        target, ErrorCodeName(shown.Error()));
                       }
                   }),
                   .canExecute = Delegate<bool()>::CreateLambda([self, target]() noexcept {
                       return self->browsing_ != nullptr && self->index_.FindById(target).IsOk();
                   }),
                   .icon = ui::icons::BrowseContent});
    menu.AddEntry(Text(ReferenceViewerMakeRootText),
                  {.execute = Delegate<void()>::CreateLambda(
                       [self, target]() noexcept { self->MakeRoot(target); }),
                   .canExecute = Delegate<bool()>::CreateLambda(
                       [self, target]() noexcept { return self->index_.FindById(target).IsOk(); }),
                   .toolTip = Text(ReferenceViewerMakeRootToolTipText)});
    auto panel = menu.MakePanel();
    return panel ? Result<SharedPtr<ui::Element>>::Success(panel.Value())
                 : Result<SharedPtr<ui::Element>>::Failure(panel.Error());
}

uint64 ReferenceViewerPanel::RowKeyAt(Vec2 window, ReferenceViewerSide& side) const noexcept {
    for (usize at = 0; at < ReferenceViewerSideCount; ++at) {
        const ui::TreeView& tree = *trees_[at];
        if (!tree.GetGeometry().Contains(window)) {
            continue;
        }

        for (usize child = 0; child < tree.ChildCount(); ++child) {
            auto* row = ui::ElementCast<ReferenceViewerTreeRow>(tree.ChildAt(child));
            if (row != nullptr && row->GetGeometry().Contains(window)) {
                side = static_cast<ReferenceViewerSide>(at);
                return row->Key();
            }
        }
    }

    return ReferenceViewerNoKey;
}

Vec2 ReferenceViewerPanel::ComputeDesiredSize(float) const noexcept {
    return stack_ ? stack_->GetDesiredSize() : Vec2{};
}

Result<void> ReferenceViewerPanel::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!initialized_) {
        return Result<void>::Success();
    }

    // 색인이 바뀌었으면 펼침을 지키며 다시 만든다(33.14절 4 — 트리 배치 전).
    if (model_.IsStale()) {
        if (auto rebuilt = model_.Rebuild(); !rebuilt) {
            Log::Warning(LogAssetBrowser, "The Reference Viewer could not rebuild ({Error})",
                         ErrorCodeName(rebuilt.Error()));
        }

        SyncView();
    }

    auto arranged =
        stack_->ArrangeIfNeeded(geometry.MakeChild(geometry.size, {1, 0, 0, 1, 0, 0}, {}, {}));
    if (arranged) {
        arranged = rowMenu_->ArrangeIfNeeded(geometry.MakeChild({}, {1, 0, 0, 1, 0, 0}, {}, {}));
    }

    return arranged;
}

ui::KeyReply ReferenceViewerPanel::OnKeyEvent(const ui::KeyEvent& key) noexcept {
    // Enter는 고른 행을 쓴다(에셋은 종류로 열기, More는 폭 늘리기).
    if (initialized_ && key.input.type == input::InputEventType::KeyDown &&
        key.input.key == input::Key::Enter) {
        if (const Optional<uint64> selected = Tree(activeSide_)->SelectedKey()) {
            Activate(*selected, true);
            return ui::KeyReply::Handled();
        }
    }

    return Element::OnKeyEvent(key);
}

ui::PointerReply ReferenceViewerPanel::OnPointerEvent(const ui::PointerEvent& event) noexcept {
    if (!initialized_ || event.source != ui::PointerSource::Mouse ||
        event.button != input::MouseButton::Right ||
        (event.type != ui::PointerEventType::Down && event.type != ui::PointerEventType::Up)) {
        return Element::OnPointerEvent(event);
    }

    ReferenceViewerSide side = activeSide_;
    const uint64 key = RowKeyAt(event.position, side);
    if (key == ReferenceViewerNoKey || model_.Row(key).kind == ReferenceViewerNodeKind::More) {
        return Element::OnPointerEvent(event);
    }

    if (event.type == ui::PointerEventType::Up) {
        ui::TreeView& tree = *Tree(side);
        tree.ClearSelection();
        if (auto selected = tree.SetItemSelection(key, true); !selected) {
            Log::Warning(LogAssetBrowser,
                         "The Reference Viewer could not select the pressed row ({Error})",
                         ErrorCodeName(selected.Error()));
        }

        menuKey_ = key;
        ui::AffineTransform2D inverse;
        if (GetGeometry().render.TryInverse(inverse)) {
            if (auto opened = rowMenu_->OpenAt(inverse.Apply(event.position), event.userId,
                                               ui::FocusCause::Pointer);
                !opened) {
                Log::Warning(LogAssetBrowser, "The Reference Viewer menu could not open ({Error})",
                             ErrorCodeName(opened.Error()));
            }
        }
    }

    return {.handled = true};
}

bool ReferenceViewerPanel::SelfCheck(const PanelSelfCheckContext& context) noexcept {
    bool passed = true;
    const auto expect = [&passed](bool condition, StringView check) noexcept {
        if (!condition) {
            Log::Error(LogAssetBrowser, "Shell self-test check failed: {Check}", check);
            passed = false;
        }

        return condition;
    };

    expect(ShowsEmptyHint() == model_.Roots().IsEmpty(),
           "the Reference Viewer shows its hint only without roots");
    auto path = ParseLogicalPath(allocator_, ReferenceViewerSelfTestPath);
    auto entry = path ? index_.FindByPath(path.Value())
                      : Result<const AssetIndexEntry*>::Failure(path.Error());
    if (!expect(entry.IsOk(), "the engine material for the Reference Viewer is indexed")) {
        return passed;
    }

    // 셸 연결(항목 메뉴·명령과 같은 길)로 연다 — 열린 이 패널에 뿌리가 온다.
    const AssetId roots[] = {entry.Value()->id};
    if (!expect(browsing_ != nullptr && browsing_->CanShowReferences() &&
                    browsing_->ShowReferences(roots).IsOk(),
                "ShowReferences opens the Reference Viewer")) {
        return passed;
    }

    const uint64 root = model_.RootKey(ReferenceViewerSide::Dependencies, 0);
    expect(model_.Roots().Size() == 1 && model_.Roots()[0] == roots[0] && !ShowsEmptyHint(),
           "the Reference Viewer shows the engine material as its root");
    expect(root != ReferenceViewerNoKey && model_.IsExpanded(root) &&
               Tree(ReferenceViewerSide::Dependencies)->IsExpanded(root),
           "the Reference Viewer root starts expanded");
    if (context.capture.IsBound()) {
        expect(context.capture.Execute(ReferenceViewerCaptureFileName),
               "the Reference Viewer is captured");
        bool drawn = false;
        const ui::TreeView& tree = *Tree(ReferenceViewerSide::Dependencies);
        for (usize child = 0; child < tree.ChildCount(); ++child) {
            auto* row = ui::ElementCast<ReferenceViewerTreeRow>(tree.ChildAt(child));
            drawn = drawn || (row != nullptr && row->Key() == root &&
                              row->NameShown() == ReferenceViewerSelfTestName);
        }

        expect(drawn, "the Reference Viewer draws the root row");
    }

    expect(filters_->Open().IsOk() && filters_->MenuContent() != nullptr,
           "the Reference Viewer Filters menu opens");
    filters_->Close();
    menuKey_ = root;
    expect(MakeRowMenu().IsOk(), "the Reference Viewer row menu is built");
    menuKey_ = ReferenceViewerNoKey;
    return passed;
}

} // namespace rocks::editor
