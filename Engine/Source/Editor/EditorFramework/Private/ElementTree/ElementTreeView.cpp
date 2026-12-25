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
constexpr TextLiteral PickText = Loc("ElementTree.Pick", "Pick");
constexpr TextLiteral PickingText = Loc("ElementTree.Picking", "Picking (Esc to stop)");
constexpr TextLiteral PickToolTipText =
    Loc("ElementTree.Pick.ToolTip", "Picks the element under the next press in a shell window");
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

// HitTest가 준 요소의 소유 참조다(루트면 앱 루트, 아니면 부모가 쥔 자식 참조 — 없으면 빈 참조).
SharedPtr<ui::Element> ElementRef(ui::UiWindow& window, ui::Element* element) noexcept {
    if (element == nullptr) {
        return {};
    }

    const SharedPtr<ui::Element>& root = window.App().GetRoot();
    if (root.Get() == element) {
        return root;
    }

    ui::Element* parent = element->Parent();
    return parent != nullptr ? parent->FindChild(element) : SharedPtr<ui::Element>{};
}

} // namespace

ElementTreeView::ElementTreeView(Allocator& allocator, ui::UiWindowSet& windows,
                                 SharedPtr<ui::TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), windows_(windows), shaper_(Move(shaper)),
      windowList_(allocator), windowTitles_(allocator), windowOptions_(allocator),
      picker_(allocator, windows), live_(allocator) {
}

ElementTreeView::~ElementTreeView() noexcept {
    // 멈춤 콜백(강조 다시 걸기)을 부르지 않게 먼저 뗀다.
    picker_.SetCallbacks({});
    picker_.Stop();
    Highlight(nullptr, {});
}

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
    details_->SetColor(ui::ColorRef{ui::ColorSource::SubduedForeground});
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

    ElementTreeView* self = this;
    picker_.SetCallbacks({.onHover = ElementTreePicker::ElementHandler::CreateLambda(
                              [self](ui::UiWindow& window, ui::Element* element) noexcept {
                                  self->OnPickHover(window, element);
                              }),
                          .onPick = ElementTreePicker::ElementHandler::CreateLambda(
                              [self](ui::UiWindow& window, ui::Element* element) noexcept {
                                  self->OnPicked(window, element);
                              }),
                          .onStop = Delegate<void()>::CreateLambda([self]() noexcept {
                              self->SyncPickLabel();
                              self->HighlightSelected();
                          })});
    initialized_ = true;
    Refresh();
    return Result<void>::Success();
}

Result<void> ElementTreeView::BuildTopBar() noexcept {
    auto combo = SharedPtr<ui::TextComboBox>::TryMake(allocator_, allocator_, shaper_);
    auto label = ui::MakePlainLabel(allocator_, shaper_, RefreshText, ui::NormalFontSize);
    auto refresh = SharedPtr<ui::Button>::TryMake(allocator_, allocator_);
    auto pickLabel = ui::MakePlainLabel(allocator_, shaper_, PickText, ui::NormalFontSize);
    auto pick = SharedPtr<ui::Button>::TryMake(allocator_, allocator_);
    auto bar = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    if (!combo || !label || !refresh || !pickLabel || !pick || !bar) {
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

    // Pick은 고르기를 켜고 끈다(고르기 중 누름은 고름이 되므로 실제로는 Esc로 멈춘다 — 28.5절 8).
    if (built) {
        built = pick.Value()->Construct(
            ui::Button::Args{.content = pickLabel.Value(),
                             .onClicked = Delegate<void()>::CreateLambda([self]() noexcept {
                                 if (self->IsPicking()) {
                                     self->StopPicking();
                                 } else {
                                     self->StartPicking();
                                 }
                             })});
    }

    if (built) {
        built = ui::SetTextToolTip(*pick.Value(), allocator_, shaper_, PickToolTipText);
    }

    if (built) {
        ui::StackSlot pickSlot = ui::Auto;
        pickSlot.before = ElementTreeRefreshGap;
        built = bar.Value()->TryAddSlot(pick.Value(), pickSlot);
    }

    if (built) {
        built = stack_->TryAddSlot(bar.Value(), ElementTreePaddedSlot());
    }

    if (!built) {
        return built;
    }

    combo_ = combo.Value();
    refresh_ = refresh.Value();
    pick_ = pick.Value();
    pickLabel_ = pickLabel.Value();
    pickLabelText_ = Text(PickText);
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
    // 행이 바탕을 스스로 칠한다. 목록은 글자색만 준다.
    view.SetRowPainting(ui::ListRowPainting::TextColor);
    view.SetSelectionMode(ui::ListSelectionMode::Single);
    view.SetOnSelectionChanged(Delegate<void(ui::SelectionCause)>::CreateLambda(
        [self](ui::SelectionCause) noexcept { self->UpdateDetails(); }));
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

    HighlightSelected();
}

void ElementTreeView::StartPicking() noexcept {
    if (auto started = picker_.Start(); !started) {
        Log::Warning(LogEditorFramework, "The Element Tree could not start picking ({Error})",
                     ErrorCodeName(started.Error()));
    }

    SyncPickLabel();
}

void ElementTreeView::StopPicking() noexcept {
    // 고르기 중이었으면 멈춤 콜백이 글·강조를 맞춘다.
    picker_.Stop();
    SyncPickLabel();
}

void ElementTreeView::OnPickHover(ui::UiWindow& window, ui::Element* element) noexcept {
    Highlight(&window, WeakPtr<ui::Element>(ElementRef(window, element)));
}

void ElementTreeView::OnPicked(ui::UiWindow& window, ui::Element* element) noexcept {
    // 고르기는 끝났다(고름 Up을 기다리는 중 — IsPicking 거짓).
    SyncPickLabel();
    captured_ = &window;
    // 그 창을 뜨고(조상 행이 접힌 채) 고른 행을 찾는다. 앞 고름은 행 번호 키라 뜻이 없다.
    Refresh();
    tree_->ClearSelection();
    usize found = ElementTreeNoEntry;
    for (usize index = 0; element != nullptr && index < source_->EntryCount(); ++index) {
        if (source_->Entry(index).element.Lock().Get() == element) {
            found = index;
            break;
        }
    }

    if (found == ElementTreeNoEntry) {
        if (element != nullptr && source_->Truncated()) {
            Log::Warning(LogEditorFramework,
                         "The picked element is not listed in the Element Tree (more than {Max} "
                         "elements)",
                         ElementTreeMaxRows);
        } else if (element != nullptr) {
            Log::Warning(
                LogEditorFramework,
                "The picked element is not listed in the Element Tree (it is not reachable "
                "from the window root)");
        }

        HighlightSelected();
        return;
    }

    for (uint32 parent = source_->Entry(found).parent; parent != ElementTreeNoParent;
         parent = source_->Entry(parent).parent) {
        if (auto expanded = tree_->SetExpanded(ElementTreeSource::KeyOf(parent), true); !expanded) {
            Log::Warning(LogEditorFramework,
                         "The Element Tree could not expand the picked row's parent ({Error})",
                         ErrorCodeName(expanded.Error()));
        }
    }

    // 고름 콜백이 세부 글과 강조를 맞춘다.
    const uint64 key = ElementTreeSource::KeyOf(found);
    Result<void> revealed = tree_->SetItemSelection(key, true);
    if (revealed) {
        auto index = tree_->FindIndex(key);
        revealed = index ? tree_->ScrollIndexIntoView(index.Value())
                         : Result<void>::Failure(index.Error());
    }

    if (!revealed) {
        Log::Warning(LogEditorFramework,
                     "The Element Tree could not reveal the picked row ({Error})",
                     ErrorCodeName(revealed.Error()));
    }
}

void ElementTreeView::HighlightSelected() noexcept {
    // 고르기 중에는 포인터 아래 요소가 강조다.
    if (picker_.IsPicking() || !tree_) {
        return;
    }

    const Span<const uint64> keys = tree_->SelectedKeys();
    const usize index = keys.Size() == 1 ? source_->IndexOf(keys[0]) : ElementTreeNoEntry;
    const WeakPtr<ui::Element> target =
        index == ElementTreeNoEntry ? WeakPtr<ui::Element>{} : source_->Entry(index).element;
    // 고른 행이 없으면 지우기만 한다(창 목록을 모으지 않는다).
    if (!target.Lock()) {
        Highlight(nullptr, {});
        return;
    }

    Highlight(FindLiveWindow(captured_), target);
}

void ElementTreeView::Highlight(ui::UiWindow* window, const WeakPtr<ui::Element>& target) noexcept {
    if (highlighted_ != nullptr && highlighted_ != window) {
        if (ui::UiWindow* previous = FindLiveWindow(highlighted_)) {
            previous->App().ClearDebugHighlight();
        }
    }

    highlighted_ = nullptr;
    if (window == nullptr) {
        return;
    }

    if (auto set = window->App().SetDebugHighlight(target); !set) {
        Log::Warning(LogEditorFramework,
                     "The Element Tree could not highlight an element ({Error})",
                     ErrorCodeName(set.Error()));
    }

    // 강조가 실제로 걸린 창만 기억한다(지운 창은 다시 건드릴 일이 없다).
    if (window->App().DebugHighlightTarget()) {
        highlighted_ = window;
    }
}

ui::UiWindow* ElementTreeView::FindLiveWindow(const ui::UiWindow* window) noexcept {
    if (window == nullptr) {
        return nullptr;
    }

    if (auto collected = windows_.CollectWindows(live_); !collected) {
        Log::Warning(LogEditorFramework, "The Element Tree could not list the windows ({Error})",
                     ErrorCodeName(collected.Error()));
        return nullptr;
    }

    for (ui::UiWindow* candidate : live_) {
        if (candidate == window) {
            return candidate;
        }
    }

    return nullptr;
}

void ElementTreeView::SyncPickLabel() noexcept {
    pickLabelText_ = picker_.IsPicking() ? Text(PickingText) : Text(PickText);
    if (!pickLabel_) {
        return;
    }

    if (auto bound = ui::BindPlainLabel(*pickLabel_, shaper_, pickLabelText_, ui::NormalFontSize);
        !bound) {
        Log::Warning(LogEditorFramework, "The Element Tree pick label could not be shown ({Error})",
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
