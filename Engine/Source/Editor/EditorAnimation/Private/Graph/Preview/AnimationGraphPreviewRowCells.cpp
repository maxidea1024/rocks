#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphPreviewRows.h"

#include "AnimationGraphPreview.h"

#include <Core/Delegate.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/SuggestionTextBox.h>
#include <UiFramework/Layout/StackPanel.h>

// Preview Parameters 줄의 칸이다. 콜백은 줄을 약하게, 자기 칸의 자리(Cell)를 세게 잡는다.
namespace rocks::editor {

namespace animation_graph_preview_row_cells {

constexpr TextLiteral SetByPinText =
    Loc("AnimationGraphEditor.PreviewParameters.SetByPin", "Set by pin");
constexpr TextLiteral RequestText =
    Loc("AnimationGraphEditor.PreviewParameters.Request", "Request");
constexpr TextLiteral RequestToolTip =
    Loc("AnimationGraphEditor.PreviewParameters.RequestToolTip",
        "Ask the state machines of this graph and of the graphs it calls for this transition.");
constexpr TextLiteral RequestNameHint =
    Loc("AnimationGraphEditor.PreviewParameters.RequestNameHint", "Transition name");

// 이름 칸과 단추의 사이다.
constexpr float RequestButtonGap = 4.0f;
// 유지 시간의 하한(ms)이다.
constexpr double MinLifetime = 1.0;

double AxisOf(const AnimationGraphValue& value, uint32 axis) noexcept {
    const float axes[] = {value.x, value.y, value.z};
    return axes[axis];
}

} // namespace animation_graph_preview_row_cells

AnimationGraphPreviewRows::ElementResult
AnimationGraphPreviewRows::MakeValueElement(const ui::PropertyGridItem& item,
                                            Allocator& allocator) noexcept {
    const Row* const row = FindRow(item.key);
    if (row == nullptr || !args_.preview) {
        return ElementResult::Failure(ErrorCode::NotReady);
    }

    switch (row->kind) {
    case RowKind::Parameter:
        return MakeParameter(row->target, allocator);
    case RowKind::RequestName:
        return MakeRequestName(allocator);
    case RowKind::RequestLifetime:
        return MakeRequestLifetime(allocator);
    case RowKind::Group:
    case RowKind::Unreadable:
    case RowKind::RequestGroup:
        break;
    }

    return ElementResult::Failure(ErrorCode::InvalidArgument);
}

AnimationGraphPreviewRows::ElementResult
AnimationGraphPreviewRows::MakeWholeRowElement(const ui::PropertyGridItem& item,
                                               Allocator& allocator) noexcept {
    const Row* const row = FindRow(item.key);
    if (row == nullptr || row->kind != RowKind::Unreadable) {
        return ElementResult::Success({});
    }

    return cells_.MakeText(allocator, args_.ui,
                           Delegate<Text()>::CreateLambda([shown = item.displayName]() noexcept {
                               return shown.text.Clone();
                           }));
}

AnimationGraphPreviewRows::ElementResult
AnimationGraphPreviewRows::MakeParameter(const Target& target, Allocator& allocator) noexcept {
    auto cell = SharedPtr<Cell>::TryMake(allocator_);
    if (!cell) {
        return ElementResult::Failure(cell.Error());
    }

    cell.Value()->target = target;
    ElementResult made = ElementResult::Failure(ErrorCode::InvalidArgument);
    switch (target.type) {
    case AnimationValueType::Bool:
        made = MakeBool(cell.Value(), allocator);
        break;
    case AnimationValueType::Int:
    case AnimationValueType::Float:
        made = MakeScalar(cell.Value(), allocator);
        break;
    case AnimationValueType::Vec2:
    case AnimationValueType::Vec3:
        made = MakeAxes(cell.Value(), allocator);
        break;
    case AnimationValueType::Name:
        made = MakeName(cell.Value(), allocator);
        break;
    }

    if (made) {
        cell.Value()->element = WeakPtr<ui::Element>(made.Value());
    }

    return made;
}

AnimationGraphPreviewRows::ElementResult
AnimationGraphPreviewRows::MakeScalar(const SharedPtr<Cell>& cell, Allocator& allocator) noexcept {
    const WeakPtr<AnimationGraphPreviewRows> weak = WeakFromThis();
    return cells_.MakeNumber(
        allocator, args_.ui,
        {.read = Delegate<Optional<double>()>::CreateLambda(
             [weak, cell]() noexcept -> Optional<double> {
                 const SharedPtr<AnimationGraphPreviewRows> self = weak.Lock();
                 const Optional<AnimationGraphValue> value =
                     self ? self->Read(cell->target) : Optional<AnimationGraphValue>();
                 if (!value) {
                     return {};
                 }

                 return cell->target.type == AnimationValueType::Int
                            ? static_cast<double>(value->intValue)
                            : static_cast<double>(value->x);
             }),
         .write = Delegate<void(double)>::CreateLambda([weak, cell](double value) noexcept {
             if (const SharedPtr<AnimationGraphPreviewRows> self = weak.Lock()) {
                 self->WriteAxis(cell->target, 0, value);
             }
         }),
         .enabled =
             Delegate<bool()>::CreateLambda([cell]() noexcept { return !cell->target.isPin; }),
         .isInteger = cell->target.type == AnimationValueType::Int,
         .isLive = true,
         .drag = Delegate<void(AnimationBlendDrag)>::CreateLambda(
             [weak, cell](AnimationBlendDrag step) noexcept {
                 if (const SharedPtr<AnimationGraphPreviewRows> self = weak.Lock()) {
                     self->Drag(cell, step);
                 }
             })});
}

AnimationGraphPreviewRows::ElementResult
AnimationGraphPreviewRows::MakeAxes(const SharedPtr<Cell>& cell, Allocator& allocator) noexcept {
    const WeakPtr<AnimationGraphPreviewRows> weak = WeakFromThis();
    return cells_.MakeVector(
        allocator, args_.ui,
        {.componentCount = cell->target.type == AnimationValueType::Vec2 ? 2u : 3u,
         .read = Delegate<Optional<double>(uint32)>::CreateLambda(
             [weak, cell](uint32 axis) noexcept -> Optional<double> {
                 const SharedPtr<AnimationGraphPreviewRows> self = weak.Lock();
                 const Optional<AnimationGraphValue> value =
                     self ? self->Read(cell->target) : Optional<AnimationGraphValue>();
                 if (!value) {
                     return {};
                 }

                 return animation_graph_preview_row_cells::AxisOf(*value, axis);
             }),
         .write = Delegate<void(uint32, double)>::CreateLambda(
             [weak, cell](uint32 axis, double value) noexcept {
                 if (const SharedPtr<AnimationGraphPreviewRows> self = weak.Lock()) {
                     self->WriteAxis(cell->target, axis, value);
                 }
             }),
         .enabled =
             Delegate<bool()>::CreateLambda([cell]() noexcept { return !cell->target.isPin; }),
         .drag = Delegate<void(AnimationBlendDrag)>::CreateLambda(
             [weak, cell](AnimationBlendDrag step) noexcept {
                 if (const SharedPtr<AnimationGraphPreviewRows> self = weak.Lock()) {
                     self->Drag(cell, step);
                 }
             })});
}

AnimationGraphPreviewRows::ElementResult
AnimationGraphPreviewRows::MakeBool(const SharedPtr<Cell>& cell, Allocator& allocator) noexcept {
    const WeakPtr<AnimationGraphPreviewRows> weak = WeakFromThis();
    return cells_.MakeCheck(
        allocator, args_.ui,
        {.read =
             Delegate<Optional<bool>()>::CreateLambda([weak, cell]() noexcept -> Optional<bool> {
                 const SharedPtr<AnimationGraphPreviewRows> self = weak.Lock();
                 const Optional<AnimationGraphValue> value =
                     self ? self->Read(cell->target) : Optional<AnimationGraphValue>();
                 return value ? Optional<bool>(value->boolValue) : Optional<bool>();
             }),
         .write = Delegate<void(bool)>::CreateLambda([weak, cell](bool value) noexcept {
             if (const SharedPtr<AnimationGraphPreviewRows> self = weak.Lock()) {
                 self->WriteBool(cell->target, value);
             }
         }),
         .enabled =
             Delegate<bool()>::CreateLambda([cell]() noexcept { return !cell->target.isPin; })});
}

AnimationGraphPreviewRows::ElementResult
AnimationGraphPreviewRows::MakeName(const SharedPtr<Cell>& cell, Allocator& allocator) noexcept {
    if (cell->target.isPin) {
        return cells_.MakeText(allocator, args_.ui, Delegate<Text()>::CreateLambda([]() noexcept {
                                   return Text(animation_graph_preview_row_cells::SetByPinText);
                               }));
    }

    const WeakPtr<AnimationGraphPreviewRows> weak = WeakFromThis();
    return cells_.MakeTextBox(
        allocator, args_.ui,
        {.read = Delegate<Result<void>(String&)>::CreateLambda([weak, cell](String& out) noexcept {
             const SharedPtr<AnimationGraphPreviewRows> self = weak.Lock();
             return self && self->args_.preview ? self->ReadNameText(cell->target, out)
                                                : Result<void>::Failure(ErrorCode::NotReady);
         }),
         .write = Delegate<void(StringView)>::CreateLambda([weak, cell](StringView text) noexcept {
             if (const SharedPtr<AnimationGraphPreviewRows> self = weak.Lock()) {
                 self->WriteName(cell->target, text);
             }
         })});
}

AnimationGraphPreviewRows::ElementResult
AnimationGraphPreviewRows::MakeRequestName(Allocator& allocator) noexcept {
    using namespace animation_graph_preview_row_cells;
    const WeakPtr<AnimationGraphPreviewRows> weak = WeakFromThis();
    auto box = SharedPtr<ui::SuggestionTextBox>::TryMake(allocator, allocator, args_.ui.shaper,
                                                         args_.ui.platform);
    auto line =
        SharedPtr<ui::StackPanel>::TryMake(allocator, allocator, ui::StackDirection::Horizontal);
    if (!box || !line) {
        return ElementResult::Failure(!box ? box.Error() : line.Error());
    }

    auto made = box.Value()->Initialize(
        {.text = requestName_.View(),
         .fontSize = args_.ui.fontSize,
         .commitOnSuggestionSelected = true,
         .onShowingSuggestions = ui::SuggestionTextBox::SuggestionFactory::CreateLambda(
             [weak](StringView typed, Array<String>& out) noexcept {
                 if (const SharedPtr<AnimationGraphPreviewRows> self = weak.Lock()) {
                     self->SuggestNames(typed, out);
                 }
             }),
         .onShowingHistory = ui::SuggestionTextBox::HistoryFactory::CreateLambda(
             [weak](Array<String>& out) noexcept {
                 if (const SharedPtr<AnimationGraphPreviewRows> self = weak.Lock()) {
                     self->SuggestNames({}, out);
                 }
             }),
         .onTextChanged =
             Delegate<void(StringView)>::CreateLambda([weak](StringView text) noexcept {
                 if (const SharedPtr<AnimationGraphPreviewRows> self = weak.Lock()) {
                     self->SetRequestName(text);
                 }
             }),
         .onTextCommitted = ui::SuggestionTextBox::CommitHandler::CreateLambda(
             [weak](StringView text, ui::TextCommitReason) noexcept {
                 if (const SharedPtr<AnimationGraphPreviewRows> self = weak.Lock()) {
                     self->SetRequestName(text);
                 }
             })});
    if (made) {
        made = box.Value()->Box()->Editor().SetHintText(Text(RequestNameHint));
    }

    if (!made) {
        return ElementResult::Failure(made.Error());
    }

    auto button = cells_.MakeButton(
        allocator, args_.ui,
        {.text = Delegate<Text()>::CreateLambda([]() noexcept { return Text(RequestText); }),
         .toolTip = Delegate<Text()>::CreateLambda([]() noexcept { return Text(RequestToolTip); }),
         .enabled = Delegate<bool()>::CreateLambda([weak]() noexcept {
             const SharedPtr<AnimationGraphPreviewRows> self = weak.Lock();
             return self && self->CanRequest();
         }),
         .run = Delegate<void()>::CreateLambda([weak]() noexcept {
             if (const SharedPtr<AnimationGraphPreviewRows> self = weak.Lock()) {
                 self->Request();
             }
         })});
    if (!button) {
        return button;
    }

    made = line.Value()->TryAddSlot(
        box.Value(), {.rule = ui::StackSizeRule::Fill, .alignment = ui::StackAlignment::Center});
    if (made) {
        made = line.Value()->TryAddSlot(
            button.Value(), {.before = RequestButtonGap, .alignment = ui::StackAlignment::Center});
    }

    if (!made) {
        return ElementResult::Failure(made.Error());
    }

    requestBox_ = WeakPtr<ui::SuggestionTextBox>(box.Value());
    return ElementResult::Success(Move(line.Value()));
}

AnimationGraphPreviewRows::ElementResult
AnimationGraphPreviewRows::MakeRequestLifetime(Allocator& allocator) noexcept {
    const WeakPtr<AnimationGraphPreviewRows> weak = WeakFromThis();
    return cells_.MakeNumber(
        allocator, args_.ui,
        {.read = Delegate<Optional<double>()>::CreateLambda([weak]() noexcept -> Optional<double> {
             const SharedPtr<AnimationGraphPreviewRows> self = weak.Lock();
             return self ? Optional<double>(self->requestLifetime_) : Optional<double>();
         }),
         .write = Delegate<void(double)>::CreateLambda([weak](double value) noexcept {
             if (const SharedPtr<AnimationGraphPreviewRows> self = weak.Lock()) {
                 self->requestLifetime_ = value;
                 ++self->requestRevision_;
             }
         }),
         .minimum = animation_graph_preview_row_cells::MinLifetime,
         .isInteger = true});
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
