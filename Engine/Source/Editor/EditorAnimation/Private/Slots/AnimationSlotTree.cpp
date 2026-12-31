#include "AnimationSlotTree.h"

#include "../AssetName.h"
#include "../EditorAnimationLog.h"
#include "AnimationSlotDragOperation.h"
#include "AnimationSlotEdits.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Rect.h>
#include <Core/Move.h>
#include <Input/InputTypes.h>
#include <Localization/Loc.h>
#include <UiCore/Brush.h>
#include <UiCore/DragEvent.h>
#include <UiCore/PaintList.h>
#include <UiCore/Style.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/ThemeColors.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

#include <Base/InitializerList.h>

namespace rocks::editor {

namespace animation_slot_tree {

constexpr float RowHeight = 22.0f;
constexpr float RowPadding = 8.0f;
// 슬롯을 그룹보다 들여 쓰는 너비다.
constexpr float SlotIndent = 16.0f;
constexpr float DropOutline = 1.0f;

constexpr TextLiteral GroupLabel = Loc("AnimationSlots.Tree.Group", "(Group) {Name}");
constexpr TextLiteral SlotLabel = Loc("AnimationSlots.Tree.Slot", "(Slot) {Name}");
constexpr TextLiteral NoNameText =
    Loc("AnimationSlots.Tree.NoName", "None",
        {.note = "Shown in place of the name of a slot or slot group that has no name."});
constexpr TextLiteral OtherSkeletonHint =
    Loc("AnimationSlots.Drop.OtherSkeleton", "The slot belongs to another skeleton");
constexpr TextLiteral ReadOnlyHint =
    Loc("AnimationSlots.Drop.ReadOnly", "The skeleton cannot be changed");
constexpr TextLiteral SameGroupHint =
    Loc("AnimationSlots.Drop.SameGroup", "The slot is already in this group");
constexpr TextLiteral MoveHint = Loc("AnimationSlots.Drop.Move", "Move to {Group}");

// 0은 빈 키다. 그룹은 아래 자리가 0이다.
uint64 KeyOf(const AnimationSlotTreeItem& item) noexcept {
    const uint64 group = (static_cast<uint64>(item.place.group) + 1) << 32;
    return item.isGroup ? group : group | (static_cast<uint64>(item.place.slot) + 1);
}

} // namespace animation_slot_tree

AnimationSlotTree::AnimationSlotTree(Allocator& allocator,
                                     SharedPtr<ui::TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), rows_(allocator),
      filter_(allocator) {
}

AnimationSlotTree::~AnimationSlotTree() noexcept = default;

Result<void> AnimationSlotTree::Initialize(Args&& args) noexcept {
    if (list_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_ || args.edits == nullptr || args.packages == nullptr || !args.makeMenu.IsBound() ||
        !args.onContextMenu.IsBound() || !args.onMoved.IsBound()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto list = SharedPtr<ui::ListView>::TryMake(allocator_, allocator_,
                                                 static_cast<ui::TableRowSource&>(*this));
    auto menu = ui::MenuAnchor::MakeContextAnchor(allocator_);
    if (!list || !menu) {
        return Result<void>::Failure(!list ? list.Error() : menu.Error());
    }

    auto ready = list.Value()->SetRowHeight(animation_slot_tree::RowHeight);
    ready = ready ? TryAddChild(list.Value()) : Move(ready);
    ready = ready ? TryAddChild(menu.Value()) : Move(ready);
    if (!ready) {
        return ready;
    }

    list_ = Move(list.Value());
    menu_ = Move(menu.Value());
    menu_->SetMenuFactory(Move(args.makeMenu));
    args_ = Move(args);
    list_->SetSelectionMode(ui::ListSelectionMode::Single);
    list_->SetOnRowDragDetected(ui::ListView::RowDragHandler::CreateLambda(
        [this](uint64 key, const ui::PointerEvent&) noexcept { return BeginDrag(key); }));
    return ready;
}

void AnimationSlotTree::Release() noexcept {
    if (args_.edits == nullptr) {
        return;
    }

    menu_->DisconnectMenu();
    list_->SetOnRowDragDetected({});
    args_ = {};
    rows_.Clear();
    dropGroup_.Reset();
    list_->Refresh();
}

// ---- 줄 ----

Text AnimationSlotTree::NameText(Name name) const noexcept {
    Text text = ReadNameText(*args_.packages, name);
    return text.IsEmpty() ? Text(animation_slot_tree::NoNameText) : Move(text);
}

Result<void> AnimationSlotTree::MakeRows(StringView text,
                                         Array<AnimationSlotTreeItem>& out) const noexcept {
    const auto matches = [&](Name name) noexcept {
        return text.IsEmpty() || NameText(name).SourcePattern().Contains(text);
    };
    const Span<const AnimationSlotGroup> groups = args_.edits->Draft().Groups();
    for (uint32 group = 0; group < groups.Size(); ++group) {
        const Name name = groups[group].name;
        const bool showsAll = matches(name);
        const usize head = out.Size();
        auto added =
            out.TryPushBack({.isGroup = true, .place = {group, 0}, .name = name, .group = name});
        for (uint32 slot = 0; added && slot < groups[group].slots.Size(); ++slot) {
            const Name shown = groups[group].slots[slot];
            if (showsAll || matches(shown)) {
                added = out.TryPushBack({.place = {group, slot}, .name = shown, .group = name});
            }
        }

        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        // 그룹도 그 슬롯도 맞지 않는다.
        if (!showsAll && out.Size() == head + 1) {
            (void)out.TryPopBack();
        }
    }

    return Result<void>::Success();
}

void AnimationSlotTree::ShowRows(Array<AnimationSlotTreeItem>&& rows) noexcept {
    const AnimationSlotTreeItem* const selected = Selected();
    const Optional<AnimationSlotTreeItem> before = selected != nullptr
                                                       ? Optional<AnimationSlotTreeItem>(*selected)
                                                       : Optional<AnimationSlotTreeItem>();
    rows_ = Move(rows);
    dropGroup_.Reset();
    list_->Refresh();
    // 자리가 밀렸을 수 있어 이름으로 다시 찾는다. 이름이 겹치면 같은 그룹의 것이 먼저다.
    const AnimationSlotTreeItem* found = nullptr;
    for (const AnimationSlotTreeItem& row : rows_) {
        if (!before || row.isGroup != before->isGroup || !(row.name == before->name)) {
            continue;
        }

        const bool isSameGroup = row.group == before->group;
        if (found == nullptr || (isSameGroup && !(found->group == before->group))) {
            found = &row;
        }
    }

    Select(found);
}

Result<void> AnimationSlotTree::Refresh() noexcept {
    if (args_.edits == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    Array<AnimationSlotTreeItem> rows(allocator_);
    if (auto made = MakeRows(filter_.View(), rows); !made) {
        return made;
    }

    ShowRows(Move(rows));
    return Result<void>::Success();
}

Result<void> AnimationSlotTree::SetFilter(StringView text) noexcept {
    if (args_.edits == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    String filter(allocator_);
    Array<AnimationSlotTreeItem> rows(allocator_);
    auto done = filter.TryAssign(text.TrimAscii());
    done = done ? MakeRows(filter.View(), rows) : Move(done);
    if (!done) {
        return done;
    }

    filter_ = Move(filter);
    ShowRows(Move(rows));
    return Result<void>::Success();
}

const AnimationSlotTreeItem* AnimationSlotTree::FindRow(uint64 key) const noexcept {
    for (const AnimationSlotTreeItem& row : rows_) {
        if (animation_slot_tree::KeyOf(row) == key) {
            return &row;
        }
    }

    return nullptr;
}

const AnimationSlotTreeItem* AnimationSlotTree::Selected() const noexcept {
    const Optional<uint64> key = list_ ? list_->SelectedKey() : Optional<uint64>();
    return key ? FindRow(*key) : nullptr;
}

void AnimationSlotTree::Select(const AnimationSlotTreeItem* row) noexcept {
    list_->ClearSelection();
    if (row == nullptr) {
        return;
    }

    if (auto selected = list_->SetItemSelection(animation_slot_tree::KeyOf(*row), true);
        !selected) {
        Log::Warning(LogEditorAnimation, "A slot could not be selected: {Error}",
                     ErrorCodeName(selected.Error()));
    }
}

bool AnimationSlotTree::SelectName(Name name, bool isGroup) noexcept {
    for (uint32 index = 0; index < rows_.Size(); ++index) {
        const AnimationSlotTreeItem& row = rows_[index];
        if (row.isGroup != isGroup || !(row.name == name)) {
            continue;
        }

        Select(&row);
        if (auto shown = list_->ScrollIndexIntoView(index); !shown) {
            Log::Warning(LogEditorAnimation, "A slot could not be shown: {Error}",
                         ErrorCodeName(shown.Error()));
        }

        return true;
    }

    return false;
}

uint32 AnimationSlotTree::RootCount() const noexcept {
    return static_cast<uint32>(rows_.Size());
}

uint64 AnimationSlotTree::RootKey(uint32 index) const noexcept {
    return animation_slot_tree::KeyOf(rows_[index]);
}

Result<SharedPtr<ui::Element>> AnimationSlotTree::CreateRow(Allocator& allocator) noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    auto row = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
    auto label = SharedPtr<ui::TextLabel>::TryMake(allocator, allocator);
    if (!row || !label) {
        return Made::Failure(!row ? row.Error() : label.Error());
    }

    // 바탕은 목록이 칠한다.
    auto ready = row.Value()->SetStyleBrush(ui::StyleBrush::None());
    ready = ready ? row.Value()->TryAddChild(label.Value()) : Move(ready);
    // 긴 이름은 줄이고 전체를 툴팁으로 보인다.
    ready = ready ? ui::EnableEllipsis(*label.Value(), allocator, shaper_, ui::NormalFontSize)
                  : Move(ready);
    if (!ready) {
        return Made::Failure(ready.Error());
    }

    row.Value()->SetContentAlignment(ui::StackAlignment::Fill, ui::StackAlignment::Center);
    return Made::Success(SharedPtr<ui::Element>(row.Value()));
}

Result<void> AnimationSlotTree::BindRow(ui::Element& row, ui::TableItem item) noexcept {
    using namespace animation_slot_tree;
    const AnimationSlotTreeItem* const shown = FindRow(item.key);
    if (shown == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const float left = shown->isGroup ? RowPadding : RowPadding + SlotIndent;
    if (auto padded =
            ui::StaticElementCast<ui::Frame>(row).SetPadding({left, 0.0f, RowPadding, 0.0f});
        !padded) {
        return padded;
    }

    return ui::BindPlainLabel(
        ui::StaticElementCast<ui::TextLabel>(*row.ChildAt(0)), shaper_,
        Text::Format(shown->isGroup ? GroupLabel : SlotLabel, {{"Name", NameText(shown->name)}}),
        ui::NormalFontSize);
}

// ---- 메뉴 ----

const AnimationSlotTreeItem* AnimationSlotTree::RowAt(Vec2 window) const noexcept {
    if (!list_ || !list_->GetGeometry().Contains(window)) {
        return nullptr;
    }

    for (usize at = 0; at < list_->RowCount(); ++at) {
        if (list_->ChildAt(at)->GetGeometry().Contains(window)) {
            return FindRow(list_->ItemAtRow(at).key);
        }
    }

    return nullptr;
}

ui::PointerReply AnimationSlotTree::OnPointerEvent(const ui::PointerEvent& event) noexcept {
    if (args_.edits == nullptr || event.source != ui::PointerSource::Mouse ||
        event.button != input::MouseButton::Right ||
        (event.type != ui::PointerEventType::Down && event.type != ui::PointerEventType::Up)) {
        return Element::OnPointerEvent(event);
    }

    ui::AffineTransform2D inverse;
    if (event.type == ui::PointerEventType::Down) {
        Select(RowAt(event.position));
    } else if (GetGeometry().render.TryInverse(inverse)) {
        args_.onContextMenu.ExecuteIfBound(inverse.Apply(event.position), event.userId);
    }

    return {.handled = true};
}

Result<void> AnimationSlotTree::OpenPopup(Vec2 local, uint32 user) noexcept {
    return args_.edits != nullptr ? menu_->OpenAt(local, user)
                                  : Result<void>::Failure(ErrorCode::NotReady);
}

Vec2 AnimationSlotTree::SelectedPlace() const noexcept {
    const Optional<uint64> key = list_ ? list_->SelectedKey() : Optional<uint64>();
    for (usize at = 0; key && at < list_->RowCount(); ++at) {
        const ui::Geometry& row = list_->ChildAt(at)->GetGeometry();
        ui::AffineTransform2D inverse;
        if (list_->ItemAtRow(at).key == *key && GetGeometry().render.TryInverse(inverse)) {
            const Vec2 place = inverse.Apply(row.render.Apply({0.0f, row.size.y}));
            return {math::Clamp(place.x, 0.0f, GetGeometry().size.x),
                    math::Clamp(place.y, 0.0f, GetGeometry().size.y)};
        }
    }

    return {};
}

// ---- 끌어 놓기 ----

ui::PointerReply AnimationSlotTree::BeginDrag(uint64 key) noexcept {
    const AnimationSlotTreeItem* const row = FindRow(key);
    // 이름이 없는 슬롯은 옮길 수 없다.
    if (args_.edits == nullptr || row == nullptr || row->isGroup || row->name.IsNone() ||
        !args_.edits->CanEdit()) {
        return {};
    }

    auto drag = SharedPtr<AnimationSlotDragOperation>::TryMake(allocator_, shaper_,
                                                               args_.edits->Skeleton(), *row);
    if (!drag) {
        Log::Warning(LogEditorAnimation, "The slot could not be dragged: {Error}",
                     ErrorCodeName(drag.Error()));
        return {};
    }

    drag.Value()->SetLabel(NameText(row->name));
    return ui::PointerReply{.handled = true, .beginDrag = drag.Value()};
}

const AnimationSlotTreeItem* AnimationSlotTree::DropGroup(const ui::DragEvent& event,
                                                          Text& reason) const noexcept {
    using namespace animation_slot_tree;
    const auto* const drag =
        ui::DragOperationCast<AnimationSlotDragOperation>(event.operation.Get());
    const AnimationSlotTreeItem* const under = RowAt(event.pointer.position);
    if (args_.edits == nullptr || drag == nullptr || under == nullptr) {
        return nullptr;
    }

    if (!(drag->Skeleton() == args_.edits->Skeleton())) {
        reason = Text(OtherSkeletonHint);
        return nullptr;
    }

    if (!args_.edits->CanEdit()) {
        reason = Text(ReadOnlyHint);
        return nullptr;
    }

    // 이름이 겹친 그룹은 자리로 가른다. 겹친 슬롯을 하나로 모으는 것은 초안이 한다.
    if (drag->Item().place.group == under->place.group && drag->Item().group == under->group) {
        reason = Text(SameGroupHint);
        return nullptr;
    }

    // 찾기에서 슬롯이 보이면 그 그룹도 보인다.
    return FindRow(KeyOf({.isGroup = true, .place = {under->place.group, 0}}));
}

void AnimationSlotTree::SetDropGroup(const AnimationSlotTreeItem* group) noexcept {
    const Optional<uint32> next =
        group != nullptr ? Optional<uint32>(group->place.group) : Optional<uint32>();
    if (!(dropGroup_ == next)) {
        dropGroup_ = next;
        InvalidatePaint();
    }
}

ui::DragOverReply AnimationSlotTree::OnDragOver(const ui::DragEvent& event) noexcept {
    using namespace animation_slot_tree;
    auto* const drag = ui::DragOperationCast<AnimationSlotDragOperation>(event.operation.Get());
    if (drag == nullptr) {
        return ui::DragOverReply::Unhandled;
    }

    Text reason;
    const AnimationSlotTreeItem* const group = DropGroup(event, reason);
    SetDropGroup(group);
    if (group != nullptr) {
        drag->SetVerdict(ui::DragOverReply::Accept,
                         Text::Format(MoveHint, {{"Group", NameText(group->name)}}));
        return ui::DragOverReply::Accept;
    }

    if (reason.IsEmpty()) {
        drag->SetVerdict(ui::DragOverReply::Unhandled);
        return ui::DragOverReply::Unhandled;
    }

    drag->SetVerdict(ui::DragOverReply::Reject, Move(reason));
    return ui::DragOverReply::Reject;
}

void AnimationSlotTree::OnDragLeave(const ui::DragEvent& event) noexcept {
    SetDropGroup(nullptr);
    if (auto* drag = ui::DragOperationCast<AnimationSlotDragOperation>(event.operation.Get())) {
        drag->SetVerdict(ui::DragOverReply::Unhandled);
    }
}

bool AnimationSlotTree::OnDrop(const ui::DragEvent& event) noexcept {
    SetDropGroup(nullptr);
    Text reason;
    const AnimationSlotTreeItem* const group = DropGroup(event, reason);
    if (group == nullptr) {
        return false;
    }

    // 알림이 줄을 바꿀 수 있어 떠서 준다.
    const AnimationSlotTreeItem target = *group;
    args_.onMoved.ExecuteIfBound(
        ui::DragOperationCast<AnimationSlotDragOperation>(event.operation.Get())->Item(), target);
    return true;
}

Result<void> AnimationSlotTree::OnPaintOverlay(ui::PaintList& list, int32 layer) const noexcept {
    // 보이는 줄 가운데 그 그룹의 것을 한 상자로 두른다.
    Optional<Box2<float>> box;
    for (usize at = 0; dropGroup_ && at < list_->RowCount(); ++at) {
        const AnimationSlotTreeItem* const row = FindRow(list_->ItemAtRow(at).key);
        ui::AffineTransform2D inverse;
        if (row == nullptr || row->place.group != *dropGroup_ ||
            !GetGeometry().render.TryInverse(inverse)) {
            continue;
        }

        const ui::Geometry& shown = list_->ChildAt(at)->GetGeometry();
        const Vec2 from = inverse.Apply(shown.render.Apply({0.0f, 0.0f}));
        const Vec2 to = inverse.Apply(shown.render.Apply(shown.size));
        box = box ? Box2<float>{{math::Min(box->min.x, from.x), math::Min(box->min.y, from.y)},
                                {math::Max(box->max.x, to.x), math::Max(box->max.y, to.y)}}
                  : Box2<float>{from, to};
    }

    if (!box) {
        return Element::OnPaintOverlay(list, layer);
    }

    // 반쯤 가려진 줄도 목록 안에만 그린다.
    const Vec2 size = GetGeometry().size;
    const Vec2 from{math::Max(box->min.x, 0.0f), math::Max(box->min.y, 0.0f)};
    const Vec2 to{math::Min(box->max.x, size.x), math::Min(box->max.y, size.y)};
    if (to.x <= from.x || to.y <= from.y) {
        return Result<void>::Success();
    }

    return list.TryAddBrush(
        GetGeometry().MakeChild(to - from, {1, 0, 0, 1, from.x, from.y}, {}, {}),
        ui::Brush::RoundedBox({0, 0, 0, 0}, 0.0f, list.Theme().Get(ui::ThemeSlot::Primary),
                              animation_slot_tree::DropOutline),
        {1, 1, 1, 1}, layer);
}

// ---- 배치 ----

Vec2 AnimationSlotTree::ComputeDesiredSize(float) const noexcept {
    return {};
}

Result<void> AnimationSlotTree::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!list_) {
        return Result<void>::Success();
    }

    auto arranged =
        list_->ArrangeIfNeeded(geometry.MakeChild(geometry.size, {1, 0, 0, 1, 0, 0}, {}, {}));
    // 메뉴는 여는 지점을 OpenAt이 준다. 원점에 크기 0으로 둔다.
    return arranged ? menu_->ArrangeIfNeeded(geometry.MakeChild({}, {1, 0, 0, 1, 0, 0}, {}, {}))
                    : Move(arranged);
}

} // namespace rocks::editor
