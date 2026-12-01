#include "ReorderList.h"

#include "DragDropReport.h"
#include "RowDragOperation.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/StringBuilder.h>
#include <UiCore/DragEvent.h>
#include <UiCore/PaintList.h>

namespace rocks::ui::gallery {

namespace {

constexpr LogCategory LogReorderList{"UiDemo.DragDrop"};
// 행 글자 왼쪽 여백과 끼울 자리 선 두께다.
constexpr float ReorderTextIndent = 8;
constexpr float ReorderInsertionThickness = 2;

Brush SolidBrush() noexcept {
    Brush brush;
    brush.mode = BrushMode::Image;
    return brush;
}

} // namespace

ReorderList::ReorderList(GalleryContext& context, SharedPtr<TextShaper> shaper,
                         SharedPtr<DragDropStatus> status) noexcept
    : Element(context.allocator), context_(context), shaper_(Move(shaper)), status_(Move(status)),
      initial_(context.allocator), names_(context.allocator), labels_(context.allocator) {
}

Result<void> ReorderList::Initialize(Span<const StringView> names) noexcept {
    initial_.Clear();
    for (const StringView name : names) {
        String copy(context_.allocator);
        auto stored = copy.TryAssign(name);
        if (stored) {
            stored = initial_.TryPushBack(Move(copy));
        }

        if (!stored) {
            return stored;
        }
    }

    return SetNames(names);
}

Result<void> ReorderList::Reset() noexcept {
    Array<StringView> names(context_.allocator);
    auto reserved = names.TryReserve(initial_.Size());
    if (!reserved) {
        return reserved;
    }

    for (const String& name : initial_) {
        (void)names.TryPushBack(name.View());
    }

    selected_.Reset();
    return SetNames(names.View());
}

Result<void> ReorderList::SetNames(Span<const StringView> names) noexcept {
    names_.Clear();
    for (const StringView name : names) {
        String copy(context_.allocator);
        auto stored = copy.TryAssign(name);
        if (stored) {
            stored = names_.TryPushBack(Move(copy));
        }

        if (!stored) {
            return stored;
        }
    }

    return ShowNames();
}

Result<void> ReorderList::ShowNames() noexcept {
    // 행마다 레이블 하나다(남는 레이블은 떼고 모자라면 만든다).
    while (labels_.Size() > names_.Size()) {
        (void)RemoveChild(*labels_[labels_.Size() - 1]);
        (void)labels_.TryRemoveAt(labels_.Size() - 1);
    }

    for (usize i = 0; i < names_.Size(); ++i) {
        if (i == labels_.Size()) {
            auto made = MakeText(context_, names_[i].View());
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            auto added = TryAddChild(made.Value());
            if (added) {
                added = labels_.TryPushBack(made.Value());
            }

            if (!added) {
                return added;
            }
        } else if (auto set = context_.text.SetText(*labels_[i], names_[i].View(), NormalFont);
                   !set) {
            return set;
        }
    }

    InvalidateLayout();
    return Result<void>::Success();
}

usize ReorderList::RowCount() const noexcept {
    return names_.Size();
}

StringView ReorderList::RowName(usize row) const noexcept {
    return row < names_.Size() ? names_[row].View() : StringView{};
}

Optional<usize> ReorderList::Selected() const noexcept {
    return selected_;
}

Optional<usize> ReorderList::InsertionIndex() const noexcept {
    return insertion_;
}

Result<void> ReorderList::MoveRow(usize from, usize to) noexcept {
    if (from >= names_.Size() || to > names_.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 빼고 나면 뒤 자리는 하나 당겨진다. 빼고 넣는 동안 배열이 자라지 않으므로(용량 그대로) 넣기는
    // 실패하지 않는다 — 그래도 실패하면 원래 자리로 되돌린다.
    const usize target = to > from ? to - 1 : to;
    String moved = Move(names_[from]);
    (void)names_.TryRemoveAt(from);
    auto inserted = names_.TryInsert(Move(moved), target);
    if (!inserted) {
        Log::Error(LogReorderList, "A row could not be moved and is lost: {Error}",
                   ErrorCodeName(inserted.Error()));
        (void)ShowNames();
        return inserted;
    }

    selected_ = target;
    return ShowNames();
}

void ReorderList::RemoveRow(usize row) noexcept {
    if (row >= names_.Size()) {
        return;
    }

    (void)names_.TryRemoveAt(row);
    selected_.Reset();
    if (auto shown = ShowNames(); !shown) {
        Log::Warning(LogReorderList, "The reorder list could not be shown: {Error}",
                     ErrorCodeName(shown.Error()));
    }
}

Vec2 ReorderList::RowCenter(usize row) const noexcept {
    const Vec2 local{ReorderListWidth * 0.5f, (static_cast<float>(row) + 0.5f) * ReorderRowHeight};
    return GetGeometry().render.Apply(local);
}

Vec2 ReorderList::ComputeDesiredSize(float) const noexcept {
    return {ReorderListWidth, ReorderRowHeight * static_cast<float>(names_.Size())};
}

Result<void> ReorderList::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    for (usize i = 0; i < labels_.Size(); ++i) {
        const Vec2 size = labels_[i]->GetDesiredSize();
        const float y =
            static_cast<float>(i) * ReorderRowHeight + (ReorderRowHeight - size.y) * 0.5f;
        auto arranged = labels_[i]->ArrangeIfNeeded(
            geometry.MakeChild(size, {1, 0, 0, 1, ReorderTextIndent, y}, {}, {}));
        if (!arranged) {
            return arranged;
        }
    }

    return Result<void>::Success();
}

Result<void> ReorderList::OnPaint(PaintList& list, int32 layer) const noexcept {
    // 바탕(Recessed), 고른 행(Select), 끼울 자리 선(Primary)이다.
    const ThemeColors& theme = list.Theme();
    const Brush solid = SolidBrush();
    const Geometry& geometry = GetGeometry();
    auto painted = list.TryAddBrush(geometry, solid, theme.Get(ThemeSlot::Recessed), layer);
    if (painted && selected_ && selected_.Value() < names_.Size()) {
        const float y = static_cast<float>(selected_.Value()) * ReorderRowHeight;
        painted = list.TryAddBrush(
            geometry.MakeChild({geometry.size.x, ReorderRowHeight}, {1, 0, 0, 1, 0, y}, {}, {}),
            solid, theme.Get(ThemeSlot::Select), layer);
    }

    if (painted && insertion_) {
        const float y = static_cast<float>(insertion_.Value()) * ReorderRowHeight -
                        ReorderInsertionThickness * 0.5f;
        painted = list.TryAddBrush(geometry.MakeChild({geometry.size.x, ReorderInsertionThickness},
                                                      {1, 0, 0, 1, 0, y}, {}, {}),
                                   solid, theme.Get(ThemeSlot::Primary), layer);
    }

    return painted;
}

bool ReorderList::SupportsKeyboardFocus() const noexcept {
    return true;
}

KeyReply ReorderList::OnKeyEvent(const KeyEvent& key) noexcept {
    // 키보드 대안: Alt+위·아래로 고른 행을 옮긴다(29.6절).
    const bool up = key.input.key == input::Key::Up;
    const bool down = key.input.key == input::Key::Down;
    if (key.input.type != input::InputEventType::KeyDown || !key.chord.alt || !(up || down) ||
        !selected_) {
        return Element::OnKeyEvent(key);
    }

    const usize row = selected_.Value();
    if ((up && row == 0) || (down && row + 1 >= names_.Size())) {
        return KeyReply::Handled();
    }

    if (auto moved = MoveRow(row, up ? row - 1 : row + 2); !moved) {
        Log::Warning(LogReorderList, "A row could not be moved: {Error}",
                     ErrorCodeName(moved.Error()));
    }

    return KeyReply::Handled();
}

Optional<float> ReorderList::LocalY(Vec2 position) const noexcept {
    AffineTransform2D inverse;
    if (!GetGeometry().render.TryInverse(inverse)) {
        return {};
    }

    return inverse.Apply(position).y;
}

Optional<usize> ReorderList::RowAt(Vec2 position) const noexcept {
    const Optional<float> y = LocalY(position);
    if (!y || y.Value() < 0) {
        return {};
    }

    const auto row = static_cast<usize>(y.Value() / ReorderRowHeight);
    return row < names_.Size() ? Optional<usize>(row) : Optional<usize>{};
}

PointerReply ReorderList::OnPointerEvent(const PointerEvent& event) noexcept {
    if (event.type == PointerEventType::Down && event.button == input::MouseButton::Left) {
        const Optional<usize> row = RowAt(event.position);
        if (!row) {
            return Element::OnPointerEvent(event);
        }

        pressed_ = row;
        selected_ = row;
        InvalidatePaint();
        return {.handled = true, .capture = true, .detectDrag = true};
    }

    // 문턱 전에 놓으면 그 행을 고른 것이다.
    if (event.type == PointerEventType::Up && pressed_) {
        StringBuilder<> text(context_.allocator);
        if (text.TryAppend("Selected ") && text.TryAppend(RowName(pressed_.Value()))) {
            status_->Report(text.View());
        }

        pressed_.Reset();
        return {.handled = true, .releaseCapture = true};
    }

    return Element::OnPointerEvent(event);
}

void ReorderList::OnPointerCaptureLost(PointerSource source, uint32 user, uint32 pointer) noexcept {
    pressed_.Reset();
    Element::OnPointerCaptureLost(source, user, pointer);
}

PointerReply ReorderList::OnDragDetected(const PointerEvent&) noexcept {
    if (!pressed_) {
        return {};
    }

    const usize row = pressed_.Value();
    pressed_.Reset();
    const SharedPtr<Element> self = Parent() ? Parent()->FindChild(this) : SharedPtr<Element>{};
    auto made = SharedPtr<RowDragOperation>::TryMake(context_.allocator, context_.allocator,
                                                     shaper_, WeakPtr<Element>(self), row);
    auto named = made ? made.Value()->SetName(RowName(row)) : Result<void>::Failure(made.Error());
    if (!named) {
        Log::Warning(LogReorderList, "A row drag could not start: {Error}",
                     ErrorCodeName(named.Error()));
        return {};
    }

    made.Value()->SetOnEnded(MakeEndedReporter(status_));
    return {.handled = true, .beginDrag = made.Value()};
}

void ReorderList::SetInsertion(Optional<usize> insertion) noexcept {
    if (insertion.HasValue() != insertion_.HasValue() ||
        (insertion && insertion.Value() != insertion_.Value())) {
        insertion_ = insertion;
        InvalidatePaint();
    }
}

void ReorderList::OnDragLeave(const DragEvent& event) noexcept {
    SetInsertion({});
    if (auto* operation = DragOperationCast<GalleryDragOperation>(event.operation.Get())) {
        operation->SetVerdict({});
    }
}

DragOverReply ReorderList::OnDragOver(const DragEvent& event) noexcept {
    auto* gallery = DragOperationCast<GalleryDragOperation>(event.operation.Get());
    if (!gallery) {
        return DragOverReply::Unhandled;
    }

    // 같은 목록의 행만 받는다. 끼울 자리는 가장 가까운 행 경계다.
    auto* row = DragOperationCast<RowDragOperation>(gallery);
    const Optional<float> y = LocalY(event.pointer.position);
    if (!row || row->List() != this || !y) {
        gallery->SetVerdict(false);
        SetInsertion({});
        return DragOverReply::Reject;
    }

    const float boundary = math::Max(0.0f, y.Value() / ReorderRowHeight + 0.5f);
    const auto index = static_cast<usize>(boundary);
    SetInsertion(index < names_.Size() ? index : names_.Size());
    gallery->Observe(event);
    gallery->SetVerdict(true);
    return DragOverReply::Accept;
}

bool ReorderList::OnDrop(const DragEvent& event) noexcept {
    auto* row = DragOperationCast<RowDragOperation>(event.operation.Get());
    const Optional<usize> insertion = insertion_;
    SetInsertion({});
    if (!row || row->List() != this || !insertion) {
        return false;
    }

    if (auto moved = MoveRow(row->Row(), insertion.Value()); !moved) {
        Log::Warning(LogReorderList, "A dropped row could not be moved: {Error}",
                     ErrorCodeName(moved.Error()));
        return false;
    }

    ReportDrop(*status_, row->Name(), "the list", false);
    return true;
}

} // namespace rocks::ui::gallery
