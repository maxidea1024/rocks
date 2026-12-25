#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SkeletonSocketRows.h"

#include "../EditorMeshLog.h"
#include "SkeletonEditing.h"
#include "SkeletonState.h"

#include <Animation/Skeleton.generated.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/NameText.h>
#include <Core/Text/StringBuilder.h>
#include <Inspector/InspectorValueEditors.h>
#include <Localization/Loc.h>
#include <Meta/TypeSchema.h>
#include <Object/EditorDisplayText.h>
#include <ToolElements/Controls/SearchableComboBox.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/ComboBox.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/RotatorInputBox.h>
#include <UiFramework/Controls/VectorInputBox.h>

namespace rocks::editor {

namespace skeleton_socket_rows_file {

namespace {

constexpr TextLiteral MultipleValuesText =
    Loc("SkeletalMeshEditor.SocketDetails.MultipleValues", "Multiple Values");
constexpr TextLiteral NameHintText =
    Loc("SkeletalMeshEditor.SocketDetails.NameHint", "Socket Name...");

constexpr uint64 CategoryKey = 1;
constexpr uint64 FirstRowKey = 2;
constexpr StringView CategoryName = "Socket Parameters";

// SkeletonSocketRow 차례의 필드 도구 이름과 저장 이름이다.
struct RowName {
    StringView field;
    StringView persistId;
};

constexpr RowName RowNames[SkeletonSocketRowCount] = {
    {"name", "Socket Parameters/name"},
    {"boneName", "Socket Parameters/boneName"},
    {"relativeLocation", "Socket Parameters/relativeLocation"},
    {"relativeRotation", "Socket Parameters/relativeRotation"},
    {"relativeScale", "Socket Parameters/relativeScale"},
    {"forceAlwaysAnimated", "Socket Parameters/forceAlwaysAnimated"},
};

Optional<SkeletonSocketRow> RowOf(uint64 key) noexcept {
    return key >= FirstRowKey && key < FirstRowKey + SkeletonSocketRowCount
               ? Optional<SkeletonSocketRow>(static_cast<SkeletonSocketRow>(key - FirstRowKey))
               : Optional<SkeletonSocketRow>();
}

// 벡터와 회전 행의 필드다.
Optional<SocketField> FieldOf(SkeletonSocketRow row) noexcept {
    return FindSocketField(RowNames[static_cast<usize>(row)].field);
}

const FieldSchema* FindSchema(StringView toolName) noexcept {
    for (const FieldSchema& field : GeneratedType<BoneSocket>::Schema().fields) {
        const Span<const char> name = EffectiveToolName(field);
        if (StringView(name.Data(), name.Size()) == toolName) {
            return &field;
        }
    }

    return nullptr;
}

ui::PropertyGridValueWidth WidthOf(SkeletonSocketRow row) noexcept {
    switch (row) {
    case SkeletonSocketRow::Name:
        return ui::PropertyGridTextValueWidth;
    case SkeletonSocketRow::Bone:
        return ui::PropertyGridComboValueWidth;
    case SkeletonSocketRow::Location:
    case SkeletonSocketRow::Rotation:
    case SkeletonSocketRow::Scale:
        return ui::PropertyGridVectorValueWidth(SocketComponentCount);
    case SkeletonSocketRow::AlwaysAnimated:
        break;
    }

    return ui::PropertyGridBoolValueWidth;
}

void WarnRows(const Result<void>& result, StringView action) noexcept {
    if (!result) {
        Log::Warning(LogEditorMesh, "The socket details could not {Action}: {Error}", action,
                     ErrorCodeName(result.Error()));
    }
}

} // namespace

} // namespace skeleton_socket_rows_file

using namespace skeleton_socket_rows_file;

SkeletonSocketRows::SkeletonSocketRows(Allocator& allocator, Args&& args) noexcept
    : allocator_(allocator), args_(Move(args)), bones_(allocator) {
}

SkeletonSocketRows::~SkeletonSocketRows() noexcept = default;

void SkeletonSocketRows::Release() noexcept {
    DropDrag(Drag::None);
    args_ = {};
}

uint64 SkeletonSocketRows::KeyOf(SkeletonSocketRow row) noexcept {
    return FirstRowKey + static_cast<uint64>(row);
}

Span<const SkeletonItemRef> SkeletonSocketRows::Sockets() const noexcept {
    if (!sockets_) {
        return {};
    }

    const Array<SkeletonItemRef>& sockets = *sockets_;
    return sockets.View();
}

// ---- 소켓과 값 ----

bool SkeletonSocketRows::SyncSockets() noexcept {
    if (!args_.state) {
        return false;
    }

    auto next = SocketList::TryMake(allocator_, allocator_);
    Result<void> picked = next ? Result<void>::Success() : Result<void>::Failure(next.Error());
    for (const SkeletonItemRef& ref : args_.state->Selection().Items()) {
        if (picked && ref.IsSocket()) {
            picked = next.Value()->TryPushBack(ref);
        }
    }

    if (!picked) {
        WarnRows(picked, "show the selected sockets");
        const bool shown = !Sockets().IsEmpty();
        DropDrag(Drag::None);
        sockets_ = {};
        return shown;
    }

    const Span<const SkeletonItemRef> before = Sockets();
    bool same = before.Size() == next.Value()->Size();
    for (usize index = 0; same && index < before.Size(); ++index) {
        // 대소문자만 바꾼 이름은 같은 소켓이지만 보이는 글이 다르다.
        const SkeletonItemRef& ref = (*next.Value())[index];
        same = before[index] == ref && IsSameNameText(before[index].name, ref.name);
    }

    if (same) {
        return false;
    }

    // 칸이 새로 만들어지므로 옛 칸의 끌기는 끝을 알리지 않는다.
    DropDrag(Drag::None);
    sockets_ = Move(next.Value());
    WarnRows(ReadValues(), "read the sockets");
    return true;
}

Result<void> SkeletonSocketRows::ReadValues() noexcept {
    values_ = {};
    if (!args_.editing) {
        return Result<void>::Success();
    }

    Array<BoneSocket> read(allocator_);
    if (auto filled = args_.editing->ReadSockets(Sockets(), read); !filled) {
        return filled;
    }

    const Array<BoneSocket>& sockets = read;
    values_ = ShareBoneSocketValues(sockets.View());
    return Result<void>::Success();
}

void SkeletonSocketRows::ShowValues() noexcept {
    if (!args_.state) {
        return;
    }

    Result<void> shown = ReadValues();
    if (shown) {
        shown = ShowCells();
    }

    WarnRows(shown, "show the values of the sockets");
    args_.onValuesShown.ExecuteIfBound();
}

void SkeletonSocketRows::OnAssetsRead() noexcept {
    if (drag_ == Drag::Active) {
        // 단추를 놓을 때까지 남은 움직임은 버린다. 미리 보기는 상태가 이미 끝냈다.
        DropDrag(Drag::Done);
    }
}

Result<void> SkeletonSocketRows::ShowCells() noexcept {
    for (const SocketField field : {SocketField::Location, SocketField::Scale}) {
        const usize slot = static_cast<usize>(field);
        const SharedPtr<ui::VectorInputBox> box = vectors_[slot].Lock();
        if (!box || (drag_ == Drag::Active && dragField_ == field)) {
            continue;
        }

        for (uint32 component = 0; component < SocketComponentCount; ++component) {
            if (auto shown = box->SetComponent(component, values_.components[slot][component]);
                !shown) {
                return shown;
            }
        }
    }

    const SharedPtr<ui::RotatorInputBox> rotation = rotation_.Lock();
    const bool turning = drag_ == Drag::Active && dragField_ == SocketField::Rotation;
    for (uint32 component = 0; rotation && !turning && component < SocketComponentCount;
         ++component) {
        if (auto shown = rotation->SetComponent(
                component,
                values_.components[static_cast<usize>(SocketField::Rotation)][component]);
            !shown) {
            return shown;
        }
    }

    if (const SharedPtr<ui::CheckBox> box = animated_.Lock()) {
        const Optional<bool>& animated = values_.alwaysAnimated;
        const ui::CheckState state = !animated.HasValue() ? ui::CheckState::Indeterminate
                                     : animated.Value()   ? ui::CheckState::Checked
                                                          : ui::CheckState::Unchecked;
        if (auto shown = box->SetState(state); !shown) {
            return shown;
        }
    }

    return ShowBone();
}

// ---- 격자의 원본 ----

uint32 SkeletonSocketRows::RootCount() const noexcept {
    return Sockets().IsEmpty() ? 0 : 1;
}

uint64 SkeletonSocketRows::RootKey(uint32 index) const noexcept {
    (void)index;
    return CategoryKey;
}

uint32 SkeletonSocketRows::ChildCount(uint64 parent) const noexcept {
    return parent == CategoryKey ? SkeletonSocketRowCount : 0;
}

uint64 SkeletonSocketRows::ChildKey(uint64 parent, uint32 index) const noexcept {
    (void)parent;
    return FirstRowKey + index;
}

bool SkeletonSocketRows::Describe(uint64 key, ui::PropertyGridItem& out) const noexcept {
    out.key = key;
    if (key == CategoryKey) {
        auto heading = CategoryText(CategoryName);
        if (!heading) {
            return false;
        }

        out.kind = ui::PropertyGridItemKind::Category;
        out.persistId = CategoryName;
        out.displayName = Move(heading.Value());
        return true;
    }

    const Optional<SkeletonSocketRow> row = RowOf(key);
    if (!row.HasValue()) {
        return false;
    }

    const RowName& names = RowNames[static_cast<usize>(row.Value())];
    const TypeSchema& type = GeneratedType<BoneSocket>::Schema();
    const FieldSchema* const schema = FindSchema(names.field);
    if (schema == nullptr) {
        return false;
    }

    auto name = FieldDisplayName(type, *schema);
    auto help = FieldHelp(type, *schema);
    if (!name || !help) {
        return false;
    }

    out.kind = ui::PropertyGridItemKind::Property;
    out.persistId = names.persistId;
    out.internalName = names.field;
    out.displayName = Move(name.Value());
    out.toolTip = Move(help.Value());
    out.valueWidth = WidthOf(row.Value());
    out.enabled = static_cast<bool>(args_.editing);
    for (const SkeletonItemRef& ref : Sockets()) {
        out.enabled = out.enabled && args_.editing->CanEdit(ref.kind);
    }

    if (const Optional<SocketField> field = FieldOf(row.Value()); field.HasValue()) {
        const usize slot = static_cast<usize>(field.Value());
        out.differsFromDefault = values_.changed[slot];
        for (const Optional<double>& component : values_.components[slot]) {
            out.undetermined = out.undetermined || !component.HasValue();
        }

        return true;
    }

    switch (row.Value()) {
    case SkeletonSocketRow::Name:
        out.undetermined = !values_.name.HasValue();
        out.readOnly = !IsSingle();
        break;
    case SkeletonSocketRow::Bone:
        out.undetermined = !values_.bone.HasValue();
        out.readOnly = !IsSingle();
        break;
    case SkeletonSocketRow::AlwaysAnimated:
        out.undetermined = !values_.alwaysAnimated.HasValue();
        out.differsFromDefault = values_.alwaysAnimatedChanged;
        break;
    case SkeletonSocketRow::Location:
    case SkeletonSocketRow::Rotation:
    case SkeletonSocketRow::Scale:
        break;
    }

    return true;
}

void SkeletonSocketRows::OnResetToDefault(uint64 key) noexcept {
    const Optional<SkeletonSocketRow> row = RowOf(key);
    if (!row.HasValue() || !args_.editing) {
        return;
    }

    // 고치는 동안의 알림이 목록을 바꿀 수 있으므로 쥔다. 실패는 편집이 알린다(아래의 고치기도
    // 같다).
    const SocketList held = sockets_;
    if (const Optional<SocketField> field = FieldOf(row.Value()); field.HasValue()) {
        (void)args_.editing->ResetField(Sockets(), field.Value());
    } else if (row.Value() == SkeletonSocketRow::AlwaysAnimated) {
        (void)args_.editing->SetAlwaysAnimated(Sockets(), BoneSocket{}.forceAlwaysAnimated);
    }

    ShowValues();
}

SkeletonSocketRows::ElementResult
SkeletonSocketRows::MakeValueElement(const ui::PropertyGridItem& item,
                                     Allocator& allocator) noexcept {
    // 놓은 뒤에 격자가 미룬 다시 짓기를 할 수 있다.
    if (!args_.shaper) {
        return ElementResult::Failure(ErrorCode::NotReady);
    }

    const Optional<SkeletonSocketRow> row = RowOf(item.key);
    if (!row.HasValue()) {
        return ElementResult::Failure(ErrorCode::InvalidArgument);
    }

    switch (row.Value()) {
    case SkeletonSocketRow::Name:
        return IsSingle() ? MakeName(allocator) : MakeText(allocator, SkeletonSocketRow::Name);
    case SkeletonSocketRow::Bone:
        return IsSingle() ? MakeBone(allocator) : MakeText(allocator, SkeletonSocketRow::Bone);
    case SkeletonSocketRow::Location:
        return MakeVector(allocator, SocketField::Location);
    case SkeletonSocketRow::Rotation:
        return MakeRotation(allocator);
    case SkeletonSocketRow::Scale:
        return MakeVector(allocator, SocketField::Scale);
    case SkeletonSocketRow::AlwaysAnimated:
        break;
    }

    return MakeAnimated(allocator);
}

// ---- 이름 ----

SkeletonSocketRows::ElementResult SkeletonSocketRows::MakeText(Allocator& allocator,
                                                               SkeletonSocketRow row) noexcept {
    auto box = SharedPtr<ui::EditableTextBox>::TryMake(allocator, allocator, args_.shaper,
                                                       args_.platform, false);
    if (!box) {
        return ElementResult::Failure(box.Error());
    }

    if (auto ready = box.Value()->Initialize({}, InspectorValueFontSize); !ready) {
        return ElementResult::Failure(ready.Error());
    }

    box.Value()->Editor().SetReadOnly(!IsSingle());
    texts_[static_cast<usize>(row)] = WeakPtr<ui::EditableTextBox>(box.Value());
    if (auto shown = ShowText(row); !shown) {
        return ElementResult::Failure(shown.Error());
    }

    return ElementResult::Success(Move(box.Value()));
}

Result<void> SkeletonSocketRows::ShowText(SkeletonSocketRow row) noexcept {
    const SharedPtr<ui::EditableTextBox> box = texts_[static_cast<usize>(row)].Lock();
    if (!box || !args_.state) {
        return Result<void>::Success();
    }

    const Optional<Name>& value = row == SkeletonSocketRow::Name ? values_.name : values_.bone;
    if (!value.HasValue()) {
        // 글을 비우고 뜻을 흐린 글로 보인다(Inspector의 여럿 값과 같다).
        auto cleared = box->Editor().SetText({});
        return cleared ? box->Editor().SetHintText(Text(MultipleValuesText)) : Move(cleared);
    }

    String text(allocator_);
    if (auto copied = args_.editing->CopyNameText(value.Value(), text); !copied) {
        return copied;
    }

    return box->Editor().SetText(text.View());
}

SkeletonSocketRows::ElementResult SkeletonSocketRows::MakeName(Allocator& allocator) noexcept {
    auto made = MakeText(allocator, SkeletonSocketRow::Name);
    const SharedPtr<ui::EditableTextBox> box =
        texts_[static_cast<usize>(SkeletonSocketRow::Name)].Lock();
    if (!made || !box) {
        return made;
    }

    if (auto hinted = box->Editor().SetHintText(Text(NameHintText)); !hinted) {
        return ElementResult::Failure(hinted.Error());
    }

    const WeakPtr<SkeletonSocketRows> weak = WeakFromThis();
    box->Editor().SetOnTextChanged(Delegate<void(StringView)>::CreateLambda(
        [weak, sockets = sockets_](StringView text) noexcept {
            if (const SharedPtr<SkeletonSocketRows> live = weak.Lock()) {
                live->CheckName(sockets, text);
            }
        }));
    box->Editor().SetOnTextCommitted(Delegate<void(StringView, ui::TextCommitReason)>::CreateLambda(
        [weak, sockets = sockets_](StringView text, ui::TextCommitReason reason) noexcept {
            const SharedPtr<SkeletonSocketRows> live = weak.Lock();
            if (live && reason != ui::TextCommitReason::Cleared) {
                live->CommitName(sockets, text);
            }
        }));
    return made;
}

void SkeletonSocketRows::CheckName(const SocketList& sockets, StringView text) noexcept {
    const SharedPtr<ui::EditableTextBox> box =
        texts_[static_cast<usize>(SkeletonSocketRow::Name)].Lock();
    if (!box || !args_.editing || sockets != sockets_) {
        return;
    }

    Text error;
    (void)args_.editing->ValidateName((*sockets)[0], text, error);
    WarnRows(box->SetError(Move(error)), "show a name error");
}

void SkeletonSocketRows::CommitName(const SocketList& sockets, StringView text) noexcept {
    if (!args_.editing) {
        return;
    }

    // 쓸 수 없는 이름이면 앞 이름으로 되돌린다(UE OnSocketNameCommitted). 이름이 바뀌면 고른 것이
    // 바뀌어 격자가 다시 지어진다. 확정이 늦게 와서 다른 소켓을 이미 골랐으면 고른 것은 그대로
    // 둔다.
    const SkeletonItemRef socket = (*sockets)[0];
    Text error;
    if (args_.editing->ValidateName(socket, text, error)) {
        (void)args_.editing->Rename(socket, text, sockets == sockets_);
    }

    const SharedPtr<ui::EditableTextBox> box =
        texts_[static_cast<usize>(SkeletonSocketRow::Name)].Lock();
    if (box && sockets == sockets_) {
        WarnRows(box->SetError(Text()), "clear a name error");
        WarnRows(ShowText(SkeletonSocketRow::Name), "show the name of the socket");
    }
}

// ---- 부모 본 ----

SkeletonSocketRows::ElementResult SkeletonSocketRows::MakeBone(Allocator& allocator) noexcept {
    auto box = SharedPtr<ui::SearchableComboBox>::TryMake(allocator, allocator, args_.shaper,
                                                          args_.platform);
    if (!box) {
        return ElementResult::Failure(box.Error());
    }

    const WeakPtr<SkeletonSocketRows> weak = WeakFromThis();
    if (auto made = box.Value()->Construct(
            {.fontSize = InspectorValueFontSize,
             .onSelectionChanged = Delegate<void(int32, ui::SelectionCause)>::CreateLambda(
                 [weak, sockets = sockets_](int32 index, ui::SelectionCause cause) noexcept {
                     const SharedPtr<SkeletonSocketRows> live = weak.Lock();
                     // 코드가 고른 것은 사용자 편집이 아니다.
                     if (live && cause != ui::SelectionCause::Direct) {
                         live->HandleBonePicked(sockets, index);
                     }
                 }),
             .onOpening = Delegate<void()>::CreateLambda([weak]() noexcept {
                 if (const SharedPtr<SkeletonSocketRows> live = weak.Lock()) {
                     live->HandleBoneOpening();
                 }
             })});
        !made) {
        return ElementResult::Failure(made.Error());
    }

    if (auto filled = FillBones(*box.Value()); !filled) {
        return ElementResult::Failure(filled.Error());
    }

    bone_ = WeakPtr<ui::SearchableComboBox>(box.Value());
    return ElementResult::Success(Move(box.Value()));
}

Result<void> SkeletonSocketRows::FillBones(ui::SearchableComboBox& box) noexcept {
    if (!args_.state || !IsSingle() || !values_.bone.HasValue()) {
        return Result<void>::Success();
    }

    const SkeletonModel& model = args_.state->Model();
    const Name current = values_.bone.Value();
    Array<SkeletonItemRef> bones(allocator_);
    if (auto added = args_.editing->AppendParents(Sockets()[0].kind, bones); !added) {
        return added;
    }

    int32 selected = -1;
    for (usize index = 0; selected < 0 && index < bones.Size(); ++index) {
        selected = bones[index].name == current ? static_cast<int32>(index) : -1;
    }

    String missing(allocator_);
    const bool isMissing = selected < 0;
    if (isMissing) {
        // 에셋에 없는 부모도 이름은 보인다.
        auto kept = args_.editing->CopyNameText(current, missing);
        if (kept) {
            kept = bones.TryInsert(SkeletonItemRef{.kind = SkeletonItemKind::Bone, .name = current},
                                   0);
        }

        if (!kept) {
            return kept;
        }

        selected = 0;
    }

    Array<StringView> texts(allocator_);
    if (auto reserved = texts.TryReserve(bones.Size()); !reserved) {
        return reserved;
    }

    for (const SkeletonItemRef& bone : bones) {
        const bool lost = isMissing && texts.IsEmpty();
        (void)texts.TryPushBack(lost ? missing.View() : model.TextOf(model.Find(bone)));
    }

    const Array<StringView>& options = texts;
    if (auto set = box.SetOptions(options.View(), selected); !set) {
        return set;
    }

    bones_ = Move(bones);
    hasMissingBone_ = isMissing;
    return Result<void>::Success();
}

Result<void> SkeletonSocketRows::ShowBone() noexcept {
    if (!IsSingle()) {
        return ShowText(SkeletonSocketRow::Bone);
    }

    const SharedPtr<ui::SearchableComboBox> box = bone_.Lock();
    if (!box || !values_.bone.HasValue()) {
        return Result<void>::Success();
    }

    // 그대로면 열린 목록을 닫지 않는다.
    const int32 selected = box->Combo() != nullptr ? box->Combo()->SelectedIndex() : -1;
    const bool same = selected >= 0 && static_cast<usize>(selected) < bones_.Size() &&
                      bones_[static_cast<usize>(selected)].name == values_.bone.Value();
    // 에셋에 없는 이름의 항목은 그것이 부모인 동안에만 있다.
    const bool stale = hasMissingBone_ && selected != 0;
    return same && !stale ? Result<void>::Success() : FillBones(*box);
}

void SkeletonSocketRows::HandleBoneOpening() noexcept {
    if (const SharedPtr<ui::SearchableComboBox> box = bone_.Lock()) {
        WarnRows(FillBones(*box), "list the bones");
    }
}

void SkeletonSocketRows::HandleBonePicked(const SocketList& sockets, int32 index) noexcept {
    if (!args_.editing || index < 0 || static_cast<usize>(index) >= bones_.Size() ||
        sockets != sockets_) {
        return;
    }

    const SkeletonItemRef bone = bones_[static_cast<usize>(index)];
    const SkeletonItemRef socket = (*sockets)[0];
    if (values_.bone.HasValue() && values_.bone.Value() != bone.name) {
        if (args_.editing->CanDrop(socket, bone, false)) {
            (void)args_.editing->Reparent(socket, bone, false);
        } else {
            WarnRows(Result<void>::Failure(ErrorCode::PermissionDenied),
                     "move the socket to the picked bone");
        }
    }

    ShowValues();
}

// ---- 변환 ----

SkeletonSocketRows::ElementResult SkeletonSocketRows::MakeVector(Allocator& allocator,
                                                                 SocketField field) noexcept {
    auto box =
        SharedPtr<ui::VectorInputBox>::TryMake(allocator, allocator, args_.shaper, args_.platform);
    if (!box) {
        return ElementResult::Failure(box.Error());
    }

    if (auto ready =
            box.Value()->Initialize(InspectorValueFontSize, {.componentCount = SocketComponentCount,
                                                             .allowSpin = IsSingle(),
                                                             .colorAxisLabels = true});
        !ready) {
        return ElementResult::Failure(ready.Error());
    }

    const WeakPtr<SkeletonSocketRows> weak = WeakFromThis();
    box.Value()->SetOnComponentCommitted(
        Delegate<void(uint32, double, ui::SpinCommitReason)>::CreateLambda(
            [weak, sockets = sockets_, field](uint32 component, double value,
                                              ui::SpinCommitReason reason) noexcept {
                if (const SharedPtr<SkeletonSocketRows> live = weak.Lock()) {
                    live->CommitComponent(sockets, field, component, value, reason);
                }
            }));
    box.Value()->SetOnComponentChanged(Delegate<void(uint32, double)>::CreateLambda(
        [weak, sockets = sockets_](uint32 component, double value) noexcept {
            if (const SharedPtr<SkeletonSocketRows> live = weak.Lock()) {
                live->DragComponent(sockets, component, value);
            }
        }));
    box.Value()->SetOnDragBegin(
        Delegate<void(uint32)>::CreateLambda([weak, sockets = sockets_, field](uint32) noexcept {
            if (const SharedPtr<SkeletonSocketRows> live = weak.Lock()) {
                live->BeginDrag(sockets, field);
            }
        }));
    box.Value()->SetOnDragEnd(Delegate<void(uint32, double)>::CreateLambda(
        [weak, sockets = sockets_](uint32, double) noexcept {
            if (const SharedPtr<SkeletonSocketRows> live = weak.Lock()) {
                live->EndDrag(sockets);
            }
        }));
    vectors_[static_cast<usize>(field)] = WeakPtr<ui::VectorInputBox>(box.Value());
    if (auto shown = ShowCells(); !shown) {
        return ElementResult::Failure(shown.Error());
    }

    return ElementResult::Success(Move(box.Value()));
}

SkeletonSocketRows::ElementResult SkeletonSocketRows::MakeRotation(Allocator& allocator) noexcept {
    auto box =
        SharedPtr<ui::RotatorInputBox>::TryMake(allocator, allocator, args_.shaper, args_.platform);
    if (!box) {
        return ElementResult::Failure(box.Error());
    }

    if (auto ready = box.Value()->Initialize(InspectorValueFontSize,
                                             {.colorAxisLabels = true, .allowSpin = IsSingle()});
        !ready) {
        return ElementResult::Failure(ready.Error());
    }

    const WeakPtr<SkeletonSocketRows> weak = WeakFromThis();
    box.Value()->SetOnComponentCommitted(
        Delegate<void(uint32, double, ui::SpinCommitReason)>::CreateLambda(
            [weak, sockets = sockets_](uint32 component, double value,
                                       ui::SpinCommitReason reason) noexcept {
                if (const SharedPtr<SkeletonSocketRows> live = weak.Lock()) {
                    live->CommitComponent(sockets, SocketField::Rotation, component, value, reason);
                }
            }));
    box.Value()->SetOnComponentChanged(Delegate<void(uint32, double)>::CreateLambda(
        [weak, sockets = sockets_](uint32 component, double value) noexcept {
            if (const SharedPtr<SkeletonSocketRows> live = weak.Lock()) {
                live->DragComponent(sockets, component, value);
            }
        }));
    box.Value()->SetOnBeginSliderMovement(
        Delegate<void(uint32)>::CreateLambda([weak, sockets = sockets_](uint32) noexcept {
            if (const SharedPtr<SkeletonSocketRows> live = weak.Lock()) {
                live->BeginDrag(sockets, SocketField::Rotation);
            }
        }));
    box.Value()->SetOnEndSliderMovement(Delegate<void(uint32, double)>::CreateLambda(
        [weak, sockets = sockets_](uint32, double) noexcept {
            if (const SharedPtr<SkeletonSocketRows> live = weak.Lock()) {
                live->EndDrag(sockets);
            }
        }));
    rotation_ = WeakPtr<ui::RotatorInputBox>(box.Value());
    if (auto shown = ShowCells(); !shown) {
        return ElementResult::Failure(shown.Error());
    }

    return ElementResult::Success(Move(box.Value()));
}

void SkeletonSocketRows::BeginDrag(const SocketList& sockets, SocketField field) noexcept {
    if (!args_.editing || sockets != sockets_ || !IsSingle()) {
        return;
    }

    auto start = args_.editing->ReadSocket((*sockets)[0]);
    if (!start) {
        // 끄는 값은 버려지고, 놓을 때 칸이 에셋의 값으로 돌아간다.
        WarnRows(Result<void>::Failure(start.Error()), "read the dragged socket");
        drag_ = Drag::Done;
        return;
    }

    dragStart_ = start.Value();
    dragField_ = field;
    previewed_ = false;
    drag_ = Drag::Active;
}

void SkeletonSocketRows::DragComponent(const SocketList& sockets, uint32 component,
                                       double value) noexcept {
    // 글을 치는 동안에도 부른다. 그 값은 확정할 때 쓴다.
    if (drag_ != Drag::Active || sockets != sockets_) {
        return;
    }

    BoneSocket next = dragStart_;
    (void)SetSocketComponent(next, dragField_, component, value);
    // 알림 안에서 ShowValues가 돌므로 먼저 표시한다.
    previewed_ = true;
    if (!args_.state->PreviewSocket({.socket = (*sockets)[0], .value = next})) {
        drag_ = Drag::Done;
    }
}

void SkeletonSocketRows::CommitComponent(const SocketList& sockets, SocketField field,
                                         uint32 component, double value,
                                         ui::SpinCommitReason reason) noexcept {
    if (!args_.editing) {
        return;
    }

    if (sockets != sockets_) {
        // 고른 것이 바뀐 뒤에 온 글의 확정이다. 그 칸이 보이던 소켓을 고친다.
        if (reason != ui::SpinCommitReason::Spin) {
            const Array<SkeletonItemRef>& shown = *sockets;
            (void)args_.editing->SetComponent(shown.View(), field, component, value);
        }

        return;
    }

    if (drag_ == Drag::None) {
        const SocketList held = sockets_;
        (void)args_.editing->SetComponent(Sockets(), field, component, value);
        ShowValues();
        return;
    }

    // 끄는 중의 화살표 키도 여기로 온다. 끌기는 이어진다.
    DragComponent(sockets, component, value);
    if (drag_ == Drag::Active && reason == ui::SpinCommitReason::Spin) {
        // 쓰는 동안의 알림이 끌기를 다시 보지 않게 먼저 닫는다.
        drag_ = Drag::Done;
        auto title = TryFormat(allocator_, "Edit {}", SocketFieldName(field));
        (void)args_.editing->CommitPreview(title ? title.Value().View() : SocketFieldName(field));
    }
}

void SkeletonSocketRows::EndDrag(const SocketList& sockets) noexcept {
    if (sockets == sockets_) {
        DropDrag(Drag::None);
        ShowValues();
    }
}

void SkeletonSocketRows::DropDrag(Drag next) noexcept {
    const bool active = drag_ == Drag::Active;
    drag_ = next;
    if (active && previewed_ && args_.state) {
        args_.state->EndPreview();
    }

    previewed_ = false;
}

// ---- 늘 움직임 ----

SkeletonSocketRows::ElementResult SkeletonSocketRows::MakeAnimated(Allocator& allocator) noexcept {
    auto box = SharedPtr<ui::CheckBox>::TryMake(allocator, allocator);
    if (!box) {
        return ElementResult::Failure(box.Error());
    }

    box.Value()->SetOnChanged(Delegate<void(ui::CheckState)>::CreateLambda(
        [weak = WeakFromThis()](ui::CheckState state) noexcept {
            const SharedPtr<SkeletonSocketRows> live = weak.Lock();
            if (live && live->args_.editing) {
                const SocketList held = live->sockets_;
                (void)live->args_.editing->SetAlwaysAnimated(live->Sockets(),
                                                             state == ui::CheckState::Checked);
                live->ShowValues();
            }
        }));
    animated_ = WeakPtr<ui::CheckBox>(box.Value());
    if (auto shown = ShowCells(); !shown) {
        return ElementResult::Failure(shown.Error());
    }

    return ElementResult::Success(Move(box.Value()));
}

// ---- 시험 ----

SharedPtr<ui::EditableTextBox> SkeletonSocketRows::TextBox(SkeletonSocketRow row) const noexcept {
    return texts_[static_cast<usize>(row)].Lock();
}

SharedPtr<ui::SearchableComboBox> SkeletonSocketRows::BoneBox() const noexcept {
    return bone_.Lock();
}

SharedPtr<ui::VectorInputBox> SkeletonSocketRows::VectorBox(SocketField field) const noexcept {
    return vectors_[static_cast<usize>(field)].Lock();
}

SharedPtr<ui::RotatorInputBox> SkeletonSocketRows::RotationBox() const noexcept {
    return rotation_.Lock();
}

SharedPtr<ui::CheckBox> SkeletonSocketRows::AnimatedBox() const noexcept {
    return animated_.Lock();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
