#include "ElementTreeView.h"

#include "ElementTreeRow.h"
#include "ElementTreeSource.h"
#include "ElementTreeText.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Loc.h>
#include <UiCore/ColorRef.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/TextComboBox.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Lists/TreeView.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiWindowHost/Window/UiWindowSet.h>

namespace rocks::editor {

namespace {

// 값 열 폭이다(28.5절 7 — Element 열은 나머지를 채운다).
constexpr float ElementTreeValueColumnWidth = 110.0f;
// Visibility 열 폭이다(가장 긴 이름 "SelfHitTestInvisible"이 들어가게).
constexpr float ElementTreeVisibilityColumnWidth = 150.0f;
// 위 줄·세부 글 여백과 Refresh 단추 앞 간격이다(Outliner 위 줄과 같다).
constexpr Vec4 ElementTreeBarPadding{4, 4, 4, 4};
constexpr float ElementTreeRefreshGap = 4.0f;

constexpr TextLiteral RefreshText = Loc("ElementTree.Refresh", "Refresh");
constexpr TextLiteral RefreshToolTipText =
    Loc("ElementTree.Refresh.ToolTip", "Captures the element tree of the chosen window again");
constexpr TextLiteral ElementColumnText = Loc("ElementTree.Column.Element", "Element");
constexpr TextLiteral VisibilityColumnText = Loc("ElementTree.Column.Visibility", "Visibility");
constexpr TextLiteral DesiredSizeColumnText = Loc("ElementTree.Column.DesiredSize", "Desired Size");
constexpr TextLiteral PositionColumnText = Loc("ElementTree.Column.Position", "Position");
constexpr TextLiteral SizeColumnText = Loc("ElementTree.Column.Size", "Size");

// 열 id다(행이 열 번호로 칸을 고른다 — ElementTreeColumn 순서).
constexpr StringView ElementTreeColumnIds[] = {"Element", "Visibility", "DesiredSize", "Position",
                                               "Size"};
static_assert(sizeof(ElementTreeColumnIds) / sizeof(ElementTreeColumnIds[0]) ==
                  static_cast<usize>(ElementTreeColumn::Count),
              "ElementTreeColumnIds must have one id per column");

ui::StackSlot ElementTreePaddedSlot() noexcept {
    return {.before = ElementTreeBarPadding.y,
            .after = ElementTreeBarPadding.w,
            .crossBefore = ElementTreeBarPadding.x,
            .crossAfter = ElementTreeBarPadding.z};
}

} // namespace

ElementTreeView::ElementTreeView(Allocator& allocator, ui::UiWindowSet& windows,
                                 SharedPtr<ui::TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), windows_(windows), shaper_(Move(shaper)),
      windowList_(allocator), windowTitles_(allocator), windowOptions_(allocator) {
}

ElementTreeView::~ElementTreeView() noexcept = default;

Result<void> ElementTreeView::Initialize() noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto source = SharedPtr<ElementTreeSource>::TryMake(allocator_, allocator_, *this);
    auto stack = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto details = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    if (!source || !stack || !details) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    source_ = source.Value();
    stack_ = stack.Value();
    details_ = details.Value();
    details_->SetColor(ui::ColorRef::FromTheme(ui::ThemeSlot::White25));
    Result<void> built = BuildTopBar();
    if (built) {
        built = BuildHeader();
    }

    if (built) {
        built = BuildTree();
    }

    if (built) {
        built =
            ui::BindPlainLabel(*details_, shaper_, ui::BlankIfEmpty(Text{}), ui::NormalFontSize);
    }

    if (built) {
        built = stack_->TryAddSlot(details_, ElementTreePaddedSlot());
    }

    if (built) {
        built = TryAddChild(stack_);
    }

    if (!built) {
        return built;
    }

    initialized_ = true;
    Refresh();
    return Result<void>::Success();
}

Result<void> ElementTreeView::BuildTopBar() noexcept {
    auto combo = SharedPtr<ui::TextComboBox>::TryMake(allocator_, allocator_, shaper_);
    auto label = ui::MakePlainLabel(allocator_, shaper_, RefreshText, ui::NormalFontSize);
    auto refresh = SharedPtr<ui::Button>::TryMake(allocator_, allocator_);
    auto bar = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    if (!combo || !label || !refresh || !bar) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    ElementTreeView* self = this;
    Result<void> built = combo.Value()->Initialize(
        {.options = {},
         .selected = -1,
         .fontSize = ui::NormalFontSize,
         .onSelectionChanged = ui::TextComboBox::SelectionHandler::CreateLambda(
             [self](int32 index, StringView, ui::SelectionCause) noexcept {
                 if (!self->syncingCombo_ && index >= 0) {
                     (void)self->SelectWindow(static_cast<usize>(index));
                 }
             }),
         .labelFor = ui::TextComboBox::LabelFactory::CreateLambda([self](usize index) noexcept {
             return index < self->windowTitles_.Size() ? self->windowTitles_[index].Clone()
                                                       : Text{};
         })});
    if (built) {
        built = refresh.Value()->Construct(ui::Button::Args{
            .content = label.Value(),
            .onClicked = Delegate<void()>::CreateLambda([self]() noexcept { self->Refresh(); })});
    }

    if (built) {
        built = ui::SetTextToolTip(*refresh.Value(), allocator_, shaper_, RefreshToolTipText);
    }

    if (built) {
        built = bar.Value()->TryAddSlot(combo.Value(), ui::Fill(1));
    }

    if (built) {
        ui::StackSlot refreshSlot = ui::Auto;
        refreshSlot.before = ElementTreeRefreshGap;
        built = bar.Value()->TryAddSlot(refresh.Value(), refreshSlot);
    }

    if (built) {
        built = stack_->TryAddSlot(bar.Value(), ElementTreePaddedSlot());
    }

    if (!built) {
        return built;
    }

    combo_ = combo.Value();
    refresh_ = refresh.Value();
    return Result<void>::Success();
}

Result<void> ElementTreeView::BuildHeader() noexcept {
    auto header = SharedPtr<ui::HeaderRow>::TryMake(allocator_, allocator_, shaper_);
    if (!header) {
        return Result<void>::Failure(header.Error());
    }

    ui::HeaderRow& row = *header.Value();
    const TextLiteral labels[] = {ElementColumnText, VisibilityColumnText, DesiredSizeColumnText,
                                  PositionColumnText, SizeColumnText};
    auto ready = row.Initialize(ui::NormalFontSize);
    for (usize index = 0; ready && index < static_cast<usize>(ElementTreeColumn::Count); ++index) {
        // 첫 열(Element)은 나머지를 채우고 숨길 수 없다. 정렬은 없다(트리 순서가 뜻이다).
        const bool first = index == 0;
        auto added = row.AddColumn(
            {.id = ElementTreeColumnIds[index],
             .label = labels[index],
             .sizing = first ? ui::HeaderColumnSizing::Fill : ui::HeaderColumnSizing::Fixed,
             .width = first ? 1.0f
                      : index == static_cast<usize>(ElementTreeColumn::Visibility)
                          ? ElementTreeVisibilityColumnWidth
                          : ElementTreeValueColumnWidth,
             .sortable = false,
             .hideable = !first});
        ready = added ? Result<void>::Success() : Result<void>::Failure(added.Error());
    }

    if (ready) {
        ready = stack_->TryAddSlot(header.Value(), {});
    }

    if (!ready) {
        return ready;
    }

    ElementTreeView* self = this;
    row.SetCanSelectColumns(true);
    // 열 폭·보이기가 바뀌면 행이 칸을 다시 놓는다(Outliner와 같다).
    row.SetOnColumnsChanged(Delegate<void()>::CreateLambda([self]() noexcept {
        if (!self->tree_) {
            return;
        }

        for (usize i = 0; i < self->tree_->RowCount(); ++i) {
            self->tree_->ChildAt(i)->InvalidateArrangement();
        }
    }));
    header_ = header.Value();
    return Result<void>::Success();
}

Result<void> ElementTreeView::BuildTree() noexcept {
    auto tree = SharedPtr<ui::TreeView>::TryMake(allocator_, allocator_, source_.ToSharedRef());
    if (!tree) {
        return Result<void>::Failure(tree.Error());
    }

    ui::TreeView& view = *tree.Value();
    auto ready = view.SetRowHeight(ElementTreeRowHeight);
    if (ready) {
        ready = stack_->TryAddSlot(tree.Value(), ui::Fill(1));
    }

    if (!ready) {
        return ready;
    }

    ElementTreeView* self = this;
    view.SetSelectionMode(ui::ListSelectionMode::Single);
    view.SetOnSelectionChanged(
        Delegate<void()>::CreateLambda([self]() noexcept { self->UpdateDetails(); }));
    tree_ = tree.Value();
    // 막대 칸만큼 열 머리 오른쪽을 비워 머리와 행 칸을 맞춘다(UE SetAssociatedVerticalScrollBar).
    tree_->SetHeaderRow(header_);
    return Result<void>::Success();
}

ui::TreeView* ElementTreeView::Tree() const noexcept {
    return tree_.Get();
}

ui::HeaderRow* ElementTreeView::Header() const noexcept {
    return header_.Get();
}

ui::TextComboBox* ElementTreeView::WindowCombo() const noexcept {
    return combo_.Get();
}

ui::TextLabel* ElementTreeView::Details() const noexcept {
    return details_.Get();
}

void ElementTreeView::Refresh() noexcept {
    if (!initialized_) {
        return;
    }

    if (auto collected = CollectWindows(); !collected) {
        Log::Warning(LogEditorFramework, "The Element Tree could not list the windows ({Error})",
                     ErrorCodeName(collected.Error()));
        return;
    }

    CaptureSelected();
}

bool ElementTreeView::SelectWindow(usize index) noexcept {
    if (index >= windowList_.Size()) {
        return false;
    }

    // 주소만 기억하고 다시 모은 목록에서 찾는다(그사이 창이 빠졌으면 주 창으로 간다).
    captured_ = windowList_[index];
    Refresh();
    return true;
}

Result<void> ElementTreeView::CollectWindows() noexcept {
    if (auto collected = windows_.CollectWindows(windowList_); !collected) {
        windowList_.Clear();
        return collected;
    }

    selected_ = 0;
    for (usize index = 0; index < windowList_.Size(); ++index) {
        if (windowList_[index] == captured_) {
            selected_ = index;
            break;
        }
    }

    windowTitles_.Clear();
    windowOptions_.Clear();
    Array<StringView> options(allocator_);
    for (usize index = 0; index < windowList_.Size(); ++index) {
        const Text& title = windowList_[index]->Title();
        Result<void> added = windowTitles_.TryPushBack(
            title.IsValid() && !title.IsEmpty() ? title.Clone() : ElementTreeUntitledWindowText());
        // 콤보 선택지는 창 번호 글이다(글자는 labelFor가 제목으로 보인다).
        StringBuilder<16> number(allocator_);
        if (added) {
            added = number.TryAppendFormat("{}", index);
        }

        if (added) {
            auto option = number.TryToString(allocator_);
            added = option ? windowOptions_.TryPushBack(Move(option.Value()))
                           : Result<void>::Failure(option.Error());
        }

        if (!added) {
            return added;
        }
    }

    for (const String& option : windowOptions_) {
        if (auto added = options.TryPushBack(option.View()); !added) {
            return added;
        }
    }

    syncingCombo_ = true;
    Result<void> synced =
        combo_->SetOptions(Span<const StringView>(options.Data(), options.Size()));
    if (synced && !windowList_.IsEmpty()) {
        synced = combo_->Select(static_cast<int32>(selected_));
    }

    syncingCombo_ = false;
    if (!synced) {
        return Result<void>::Failure(synced.Error());
    }

    return Result<void>::Success();
}

void ElementTreeView::CaptureSelected() noexcept {
    if (windowList_.IsEmpty()) {
        captured_ = nullptr;
        source_->Clear();
    } else {
        ui::UiWindow* window = windowList_[selected_];
        captured_ = window;
        if (auto captured = source_->Capture(window->App().GetRoot()); !captured) {
            Log::Warning(LogEditorFramework,
                         "The Element Tree could not capture the window tree ({Error})",
                         ErrorCodeName(captured.Error()));
        }
    }

    tree_->Refresh();
    // 루트를 펼친다(UE 반사기와 같다).
    if (source_->EntryCount() != 0) {
        if (auto expanded = tree_->SetExpanded(ElementTreeSource::KeyOf(0), true); !expanded) {
            Log::Warning(LogEditorFramework, "The Element Tree could not expand the root ({Error})",
                         ErrorCodeName(expanded.Error()));
        }
    }

    UpdateDetails();
}

void ElementTreeView::UpdateDetails() noexcept {
    const Span<const uint64> keys = tree_->SelectedKeys();
    const usize index = keys.Size() == 1 ? source_->IndexOf(keys[0]) : ElementTreeNoEntry;
    if (index == ElementTreeNoEntry) {
        detailsText_ = Text{};
    } else {
        const ElementTreeEntry& entry = source_->Entry(index);
        detailsText_ = entry.element.Lock() ? ElementTreeDetailsText(allocator_, entry)
                                            : ElementTreeReleasedText();
    }

    if (auto bound = ui::BindPlainLabel(*details_, shaper_, ui::BlankIfEmpty(detailsText_),
                                        ui::NormalFontSize);
        !bound) {
        Log::Warning(LogEditorFramework, "The Element Tree details could not be shown ({Error})",
                     ErrorCodeName(bound.Error()));
    }
}

Vec2 ElementTreeView::ComputeDesiredSize(float) const noexcept {
    return stack_ ? stack_->GetDesiredSize() : Vec2{};
}

Result<void> ElementTreeView::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!stack_) {
        return Result<void>::Success();
    }

    return stack_->ArrangeIfNeeded(geometry.MakeChild(geometry.size, {1, 0, 0, 1, 0, 0}, {}, {}));
}

} // namespace rocks::editor
