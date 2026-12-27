#include "ComponentPicker.h"

#include "../InspectorLog.h"
#include "ComponentCatalog.h"
#include "ComponentPickerRow.h"
#include "ComponentPickerRowSource.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <Localization/TextContext.h>
#include <UiCore/KeyEvent.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Lists/ListView.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral ComponentPickerSearchHint =
    Loc("Inspector.ComponentPicker.Search", "Search Components");

// 검색 줄 둘레 여백이다(Outliner Attach To 선택기와 같다).
constexpr float ComponentPickerPadding = 4.0f;

} // namespace

ComponentPicker::ComponentPicker(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                                 ui::Platform platform) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), platform_(platform),
      filter_(allocator), entries_(allocator), lines_(allocator) {
}

ComponentPicker::~ComponentPicker() noexcept = default;

Result<void> ComponentPicker::Initialize(TypeRegistry& types, PickedHandler&& onPicked,
                                         TypeId excluded) noexcept {
    if (stack_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_ || !onPicked.IsBound()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto collected = ComponentCatalog::Collect(types, entries_); !collected) {
        return collected;
    }

    if (excluded != TypeId{}) {
        if (auto filtered = ComponentCatalog::Exclude(types, excluded, entries_); !filtered) {
            return filtered;
        }
    }

    if (auto built = BuildParts(); !built) {
        return built;
    }

    onPicked_ = Move(onPicked);
    Refresh();
    return Result<void>::Success();
}

Result<void> ComponentPicker::BuildParts() noexcept {
    auto stack = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto search = SharedPtr<ui::SearchBox>::TryMake(allocator_, allocator_, shaper_, platform_);
    auto source = SharedPtr<ComponentPickerRowSource>::TryMake(allocator_, *this);
    if (!stack || !search || !source) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto list = SharedPtr<ui::ListView>::TryMake(allocator_, allocator_, *source.Value());
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    // 바로 거른다(목록이 글자를 따라온다).
    auto ready =
        search.Value()->Initialize({.hint = Text(ComponentPickerSearchHint),
                                    .fontSize = ui::NormalFontSize,
                                    .delayChanges = false,
                                    .onTextChanged = Delegate<void(StringView)>::CreateLambda(
                                        [this](StringView text) noexcept { SetFilter(text); })});
    if (ready) {
        search.Value()->Box()->Editor().SetOnKeyPreview(
            Delegate<ui::KeyReply(const ui::KeyEvent&)>::CreateLambda(
                [this](const ui::KeyEvent& key) noexcept { return PreviewKey(key); }));
        ready = list.Value()->SetRowHeight(ComponentPickerRowHeight);
    }

    if (ready) {
        ready = stack.Value()->TryAddSlot(search.Value(),
                                          ui::StackSlot{.before = ComponentPickerPadding,
                                                        .after = ComponentPickerPadding,
                                                        .crossBefore = ComponentPickerPadding,
                                                        .crossAfter = ComponentPickerPadding});
    }

    if (ready) {
        ready = stack.Value()->TryAddSlot(list.Value(), ui::Fill(1));
    }

    if (ready) {
        ready = TryAddChild(stack.Value());
    }

    if (!ready) {
        return ready;
    }

    // 묶음 제목 줄은 올려도 그대로여야 하므로 올림 바탕은 행이 칠한다.
    ui::TableRowStyle rows = ui::DefaultTableRowStyle();
    rows.evenRowHovered = rows.evenRow;
    rows.oddRowHovered = rows.oddRow;
    list.Value()->SetRowStyle(rows);
    list.Value()->SetSelectionMode(ui::ListSelectionMode::Single);
    list.Value()->SetOnItemClicked(Delegate<void(uint64)>::CreateLambda(
        [this](uint64 key) noexcept { Pick(LineOfKey(key)); }));
    stack_ = stack.Value();
    search_ = search.Value();
    source_ = source.Value();
    list_ = list.Value();
    return Result<void>::Success();
}

ui::KeyReply ComponentPicker::PreviewKey(const ui::KeyEvent& key) noexcept {
    if (key.input.type != input::InputEventType::KeyDown) {
        return ui::KeyReply::Unhandled();
    }

    if (key.input.key == input::Key::Up || key.input.key == input::Key::Down) {
        (void)MoveHighlight(key.input.key == input::Key::Up ? -1 : 1);
        return ui::KeyReply::Handled();
    }

    if (key.input.key == input::Key::Enter && !key.input.repeat) {
        (void)PickHighlighted();
        return ui::KeyReply::Handled();
    }

    return ui::KeyReply::Unhandled();
}

void ComponentPicker::SetFilter(StringView text) noexcept {
    if (filter_.View() == text) {
        return;
    }

    if (!filter_.TryAssign(text)) {
        Log::Warning(LogInspector, "The Add list search could not be applied");
        return;
    }

    Refresh();
}

void ComponentPicker::Refresh() noexcept {
    if (auto collected = CollectLines(); !collected) {
        Log::Warning(LogInspector, "The Add list could not be filtered ({Error})",
                     ErrorCodeName(collected.Error()));
        lines_.Clear();
    }

    list_->ClearSelection();
    list_->Refresh();
    if (auto scrolled = list_->SetScrollOffset(0); !scrolled) {
        Log::Warning(LogInspector, "The Add list could not scroll to its top ({Error})",
                     ErrorCodeName(scrolled.Error()));
    }

    // 글이 있으면 맞는 첫 항목이 강조된다(Enter가 그것이다).
    if (!filter_.View().IsEmpty()) {
        (void)MoveHighlight(1);
    }

    InvalidateLayout();
}

Result<void> ComponentPicker::CollectLines() noexcept {
    lines_.Clear();
    const TextContextSnapshot context = CurrentTextContext();
    const ComponentCatalogEntry* group = nullptr;
    for (uint32 index = 0; index < static_cast<uint32>(entries_.Size()); ++index) {
        const ComponentCatalogEntry& entry = entries_[index];
        auto matched = ComponentCatalog::Matches(entry, filter_.View(), context);
        if (!matched) {
            return Result<void>::Failure(matched.Error());
        }

        if (!matched.Value()) {
            continue;
        }

        // 묶음의 첫 항목 앞에 제목을 둔다.
        if (group == nullptr || group->rank != entry.rank ||
            !group->group.IsIdentical(entry.group)) {
            if (auto pushed = lines_.TryPushBack({.entry = index, .heading = true}); !pushed) {
                return pushed;
            }

            group = &entry;
        }

        if (auto pushed = lines_.TryPushBack({.entry = index}); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

bool ComponentPicker::MoveHighlight(int32 step) noexcept {
    const int64 count = static_cast<int64>(lines_.Size());
    int64 line = step > 0 ? -1 : count;
    if (list_ && !list_->SelectedKeys().IsEmpty()) {
        line = static_cast<int64>(LineOfKey(list_->SelectedKeys()[0]));
    }

    for (line += step; line >= 0 && line < count; line += step) {
        if (!lines_[static_cast<usize>(line)].heading) {
            Highlight(static_cast<usize>(line), step < 0);
            return true;
        }
    }

    return false;
}

void ComponentPicker::Highlight(usize line, bool withHeading) noexcept {
    list_->ClearSelection();
    auto shown = list_->SetItemSelection(KeyOfLine(line), true);
    if (shown) {
        const usize top = withHeading && line > 0 && lines_[line - 1].heading ? line - 1 : line;
        shown = list_->ScrollIndexIntoView(static_cast<uint32>(top));
    }

    if (!shown) {
        Log::Warning(LogInspector, "The Add list could not highlight an item ({Error})",
                     ErrorCodeName(shown.Error()));
    }
}

const ComponentCatalogEntry* ComponentPicker::Highlighted() const noexcept {
    if (!list_ || list_->SelectedKeys().IsEmpty()) {
        return nullptr;
    }

    const usize line = LineOfKey(list_->SelectedKeys()[0]);
    return line < lines_.Size() && !lines_[line].heading ? &entries_[lines_[line].entry] : nullptr;
}

bool ComponentPicker::PickHighlighted() noexcept {
    if (Highlighted() == nullptr) {
        return false;
    }

    Pick(LineOfKey(list_->SelectedKeys()[0]));
    return true;
}

void ComponentPicker::Pick(usize line) noexcept {
    if (line >= lines_.Size() || lines_[line].heading) {
        return;
    }

    // 처리기가 메뉴를 닫아 이 요소를 트리에서 뗄 수 있다 — 부르는 동안 자신을 쥔다.
    const SharedPtr<ui::Element> keep = Parent() ? Parent()->FindChild(this) : SharedPtr<Element>{};
    onPicked_.Execute(entries_[lines_[line].entry]);
}

ui::SearchBox* ComponentPicker::Search() const noexcept {
    return search_.Get();
}

ui::ListView* ComponentPicker::List() const noexcept {
    return list_.Get();
}

SharedPtr<ui::Element> ComponentPicker::FocusDelegate() const noexcept {
    return search_;
}

Vec2 ComponentPicker::ComputeDesiredSize(float) const noexcept {
    if (!search_) {
        return {Width, 0};
    }

    const float rows = static_cast<float>(lines_.Size()) * ComponentPickerRowHeight;
    const float height = search_->GetDesiredSize().y + 2 * ComponentPickerPadding + rows;
    return {Width, math::Min(height, MaxHeight)};
}

Result<void> ComponentPicker::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!stack_) {
        return Result<void>::Success();
    }

    return stack_->ArrangeIfNeeded(geometry.MakeChild(geometry.size, {1, 0, 0, 1, 0, 0}, {}, {}));
}

} // namespace rocks::editor
