#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SkeletonBoneRows.h"

#include "../EditorMeshLog.h"
#include "BoneOffsetMath.h"
#include "SkeletonBonePose.h"
#include "SkeletonState.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/NameText.h>
#include <Localization/Loc.h>
#include <SkeletonView/BoneTransformText.h>
#include <SkeletonView/SkeletonSelection.h>

namespace rocks::editor {

namespace skeleton_bone_rows_file {

namespace {

constexpr uint64 BoneCategoryKey = 1;
constexpr uint64 TransformsCategoryKey = 2;
constexpr uint64 FirstRowKey = 3;

// SkeletonBoneRow 차례의 글이다. 이름이 빈 행은 이름 칸이 비었다.
struct RowText {
    TextLiteral name;
    StringView persistId;
    StringView internalName;
};

constexpr RowText RowTexts[SkeletonBoneRowCount] = {
    {Loc("SkeletalMeshEditor.BoneDetails.Name", "Bone Name"), "Bone/BoneName", "BoneName"},
    {Loc("SkeletalMeshEditor.BoneDetails.Shown", "Shown Transforms"), "Transforms/TransformType",
     "TransformType"},
    {Loc("SkeletalMeshEditor.BoneDetails.Bone", "Bone"), "Transforms/Bone", "Bone"},
    {Loc("SkeletalMeshEditor.BoneDetails.Reference", "Reference"), "Transforms/Reference",
     "Reference"},
    {ui::TransformRowNames[0], "Transforms/Bone/Location", "Location"},
    {ui::TransformRowNames[1], "Transforms/Bone/Rotation", "Rotation"},
    {ui::TransformRowNames[2], "Transforms/Bone/Scale", "Scale"},
    {ui::TransformRowNames[0], "Transforms/Reference/Location", "ReferenceLocation"},
    {ui::TransformRowNames[1], "Transforms/Reference/Rotation", "ReferenceRotation"},
    {ui::TransformRowNames[2], "Transforms/Reference/Scale", "ReferenceScale"},
};

constexpr TextLiteral BoneCategoryText = Loc("SkeletalMeshEditor.BoneDetails.Category", "Bone");
constexpr TextLiteral TransformsCategoryText =
    Loc("SkeletalMeshEditor.BoneDetails.Transforms", "Transforms");

constexpr StringView ResetTitle = "Reset to Default";
constexpr StringView PasteTitle = "Paste Transform";
// ui::TransformRow의 차례다.
constexpr StringView SetTitles[ui::TransformRowCount] = {"Set Location", "Set Rotation",
                                                         "Set Scale"};
constexpr ui::TransformRow AllRows[ui::TransformRowCount] = {
    ui::TransformRow::Location, ui::TransformRow::Rotation, ui::TransformRow::Scale};

Optional<SkeletonBoneRow> RowOf(uint64 key) noexcept {
    return key >= FirstRowKey && key < FirstRowKey + SkeletonBoneRowCount
               ? Optional<SkeletonBoneRow>(static_cast<SkeletonBoneRow>(key - FirstRowKey))
               : Optional<SkeletonBoneRow>();
}

// 변환 행이나 펼침 행이 가리키는 것이다. row가 비면 세 행 모두다.
struct TransformTarget {
    SkeletonBoneTransform transform = SkeletonBoneTransform::Bone;
    Optional<ui::TransformRow> row{};
};

Optional<TransformTarget> TargetOf(uint64 key) noexcept {
    const Optional<SkeletonBoneRow> row = RowOf(key);
    if (!row.HasValue() || row.Value() < SkeletonBoneRow::Bone) {
        return {};
    }

    if (row.Value() < SkeletonBoneRow::BoneLocation) {
        return TransformTarget{.transform = row.Value() == SkeletonBoneRow::Bone
                                                ? SkeletonBoneTransform::Bone
                                                : SkeletonBoneTransform::Reference};
    }

    const uint32 index =
        static_cast<uint32>(row.Value()) - static_cast<uint32>(SkeletonBoneRow::BoneLocation);
    return TransformTarget{.transform =
                               static_cast<SkeletonBoneTransform>(index / ui::TransformRowCount),
                           .row = static_cast<ui::TransformRow>(index % ui::TransformRowCount)};
}

void WarnRows(const Result<void>& result, StringView action) noexcept {
    if (!result) {
        Log::Warning(LogEditorMesh, "The bone details could not {Action}: {Error}", action,
                     ErrorCodeName(result.Error()));
    }
}

} // namespace

} // namespace skeleton_bone_rows_file

using namespace skeleton_bone_rows_file;

SkeletonBoneRows::SkeletonBoneRows(Allocator& allocator, Args&& args) noexcept
    : allocator_(allocator), args_(Move(args)), pose_(allocator), solver_(allocator) {
}

SkeletonBoneRows::~SkeletonBoneRows() noexcept = default;

void SkeletonBoneRows::Release() noexcept {
    DropDrag(Drag::None);
    bones_ = {};
    args_ = {};
}

uint64 SkeletonBoneRows::KeyOf(SkeletonBoneRow row) noexcept {
    return FirstRowKey + static_cast<uint64>(row);
}

Span<const SkeletonItemRef> SkeletonBoneRows::Bones() const noexcept {
    if (!bones_) {
        return {};
    }

    const Array<SkeletonItemRef>& bones = *bones_;
    return bones.View();
}

// ---- 본과 값 ----

bool SkeletonBoneRows::SyncBones() noexcept {
    if (!args_.state) {
        return false;
    }

    auto next = BoneList::TryMake(allocator_, allocator_);
    Result<void> picked = next ? Result<void>::Success() : Result<void>::Failure(next.Error());
    if (picked && !args_.state->Selection().HasSocket()) {
        picked = next.Value()->TryAppend(args_.state->Selection().Items());
    }

    if (!picked) {
        WarnRows(picked, "show the selected bones");
        const bool shown = !Bones().IsEmpty();
        DropDrag(Drag::None);
        bones_ = {};
        return shown;
    }

    const Span<const SkeletonItemRef> before = Bones();
    bool same = before.Size() == next.Value()->Size();
    for (usize index = 0; same && index < before.Size(); ++index) {
        // 대소문자만 바꾼 이름은 같은 본이지만 보이는 글이 다르다.
        const SkeletonItemRef& ref = (*next.Value())[index];
        same = before[index] == ref && IsSameNameText(before[index].name, ref.name);
    }

    if (same) {
        return false;
    }

    // 칸이 새로 만들어지므로 옛 칸의 끌기는 끝을 알리지 않는다.
    DropDrag(Drag::None);
    bones_ = Move(next.Value());
    ReadPose();
    WarnRows(ReadValues(), "read the bones");
    return true;
}

void SkeletonBoneRows::ReadPose() noexcept {
    const auto read = args_.source ? args_.source->Read(pose_) : Result<void>::Success();
    if (!read && !readFailed_) {
        WarnRows(read, "read the previewed pose");
    }

    readFailed_ = !read.IsOk();
    if (readFailed_) {
        pose_.Clear();
    }
}

Result<void> SkeletonBoneRows::ReadValues() noexcept {
    Values& bone = values_[static_cast<usize>(SkeletonBoneTransform::Bone)];
    Values& reference = values_[static_cast<usize>(SkeletonBoneTransform::Reference)];
    bone = {};
    reference = {};
    hasRealBone_ = false;
    for (bool& changed : changed_) {
        changed = false;
    }

    if (!args_.pose || Bones().IsEmpty()) {
        return Result<void>::Success();
    }

    if (auto built = solver_.Build(pose_, args_.pose->Offsets()); !built) {
        return built;
    }

    bone.known = true;
    reference.known = true;
    bool first = true;
    for (const SkeletonItemRef& ref : Bones()) {
        const uint32 joint = pose_.Find(ref);
        reference.known = reference.known && joint != NoSkeletonJoint;
        bone.known = bone.known && joint != NoSkeletonJoint && pose_.Joints()[joint].evaluated;
        const bool isReal = ref.kind == SkeletonItemKind::Bone;
        const Transform offset = isReal ? args_.pose->Find(ref.name) : Transform();
        hasRealBone_ = hasRealBone_ || isReal;
        for (const ui::TransformRow row : AllRows) {
            const usize slot = static_cast<usize>(row);
            changed_[slot] = changed_[slot] || !IsOffsetRowIdentity(offset, row);
            if (reference.known) {
                const TransformRowNumbers numbers =
                    ReadTransformRow(pose_.References()[joint], row);
                reference.rows[slot].Add(numbers, row);
                reference.first[slot] = first ? numbers : reference.first[slot];
            }

            if (bone.known) {
                const TransformRowNumbers numbers = ReadTransformRow(
                    world_[slot] ? solver_.Place(joint) : solver_.Local(joint), row);
                bone.rows[slot].Add(numbers, row);
                bone.first[slot] = first ? numbers : bone.first[slot];
            }
        }

        first = false;
    }

    // 하나라도 값이 없으면 모두 빈 칸이다.
    for (Values& values : values_) {
        if (!values.known) {
            values = {};
        }
    }

    return Result<void>::Success();
}

void SkeletonBoneRows::ShowValues() noexcept {
    if (!args_.state || Bones().IsEmpty()) {
        return;
    }

    StopInterruptedDrag();
    ReadPose();
    Result<void> shown = ReadValues();
    if (shown) {
        shown = ShowName();
    }

    if (shown) {
        shown = ShowCells();
    }

    WarnRows(shown, "show the values of the bones");
    args_.onValuesShown.ExecuteIfBound();
}

void SkeletonBoneRows::OnAssetsRead() noexcept {
    if (drag_ == Drag::Active) {
        DropDrag(Drag::Done);
    }
}

// ---- 격자의 원본 ----

uint32 SkeletonBoneRows::RootCount() const noexcept {
    return Bones().IsEmpty() ? 0 : 2;
}

uint64 SkeletonBoneRows::RootKey(uint32 index) const noexcept {
    return index == 0 ? BoneCategoryKey : TransformsCategoryKey;
}

uint32 SkeletonBoneRows::ChildCount(uint64 parent) const noexcept {
    if (parent == BoneCategoryKey) {
        return 1;
    }

    if (parent == TransformsCategoryKey) {
        return 1 + (IsShown(SkeletonBoneTransform::Bone) ? 1u : 0u) +
               (IsShown(SkeletonBoneTransform::Reference) ? 1u : 0u);
    }

    return parent == KeyOf(SkeletonBoneRow::Bone) || parent == KeyOf(SkeletonBoneRow::Reference)
               ? ui::TransformRowCount
               : 0;
}

uint64 SkeletonBoneRows::ChildKey(uint64 parent, uint32 index) const noexcept {
    if (parent == BoneCategoryKey) {
        return KeyOf(SkeletonBoneRow::Name);
    }

    if (parent == TransformsCategoryKey) {
        if (index == 0) {
            return KeyOf(SkeletonBoneRow::Shown);
        }

        return KeyOf(index == 1 && IsShown(SkeletonBoneTransform::Bone)
                         ? SkeletonBoneRow::Bone
                         : SkeletonBoneRow::Reference);
    }

    return KeyOf(parent == KeyOf(SkeletonBoneRow::Bone) ? SkeletonBoneRow::BoneLocation
                                                        : SkeletonBoneRow::ReferenceLocation) +
           index;
}

bool SkeletonBoneRows::Describe(uint64 key, ui::PropertyGridItem& out) const noexcept {
    out.key = key;
    if (key == BoneCategoryKey || key == TransformsCategoryKey) {
        const bool isBone = key == BoneCategoryKey;
        out.kind = ui::PropertyGridItemKind::Category;
        out.persistId = isBone ? StringView("Bone") : StringView("Transforms");
        out.displayName = isBone ? BoneCategoryText : TransformsCategoryText;
        return true;
    }

    const Optional<SkeletonBoneRow> row = RowOf(key);
    if (!row.HasValue()) {
        return false;
    }

    const RowText& texts = RowTexts[static_cast<usize>(row.Value())];
    out.kind = ui::PropertyGridItemKind::Property;
    out.persistId = texts.persistId;
    out.internalName = texts.internalName;
    out.displayName = texts.name;
    const Optional<TransformTarget> target = TargetOf(key);
    if (!target.HasValue()) {
        // 읽기 전용 행의 칸은 꺼진다. 묶음을 고르는 단추는 늘 눌린다.
        out.readOnly = row.Value() == SkeletonBoneRow::Name;
        out.undetermined = out.readOnly && !IsSingle();
        out.valueWidth = row.Value() == SkeletonBoneRow::Name
                             ? ui::PropertyGridTextValueWidth
                             : ui::PropertyGridVectorValueWidth(ui::TransformComponentCount);
        return true;
    }

    const bool isBone = target.Value().transform == SkeletonBoneTransform::Bone;
    const Values& values = ValuesOf(target.Value().transform);
    out.enabled = isBone ? CanEdit() : values.known;
    out.readOnly = !isBone;
    if (!target.Value().row.HasValue()) {
        out.kind = ui::PropertyGridItemKind::Group;
        for (const bool changed : changed_) {
            out.differsFromDefault = out.differsFromDefault || (isBone && changed);
        }

        return true;
    }

    const usize slot = static_cast<usize>(target.Value().row.Value());
    out.valueWidth = ui::PropertyGridVectorValueWidth(ui::TransformComponentCount);
    out.differsFromDefault = isBone && changed_[slot];
    for (const Optional<double>& component : values.rows[slot].Components()) {
        out.undetermined = out.undetermined || !component.HasValue();
    }

    return true;
}

bool SkeletonBoneRows::InitialExpansion(const ui::PropertyGridItem& item, bool advanced,
                                        bool defaultExpanded) const noexcept {
    return item.kind == ui::PropertyGridItemKind::Group ? !advanced : defaultExpanded;
}

SkeletonBoneRows::ElementResult SkeletonBoneRows::MakeValueElement(const ui::PropertyGridItem& item,
                                                                   Allocator& allocator) noexcept {
    // 놓은 뒤에 격자가 미룬 다시 짓기를 할 수 있다.
    if (!args_.shaper) {
        return ElementResult::Failure(ErrorCode::NotReady);
    }

    if (item.key == KeyOf(SkeletonBoneRow::Name)) {
        return MakeName(allocator);
    }

    if (item.key == KeyOf(SkeletonBoneRow::Shown)) {
        return MakeShown(allocator);
    }

    const Optional<TransformTarget> target = TargetOf(item.key);
    if (!target.HasValue()) {
        return ElementResult::Failure(ErrorCode::InvalidArgument);
    }

    if (target.Value().row.HasValue()) {
        return MakeTransform(allocator, target.Value().transform, target.Value().row.Value());
    }

    // 펼침 행의 값 칸은 비었다.
    auto empty = SharedPtr<ui::Element>::TryMake(allocator, allocator);
    return empty ? ElementResult::Success(Move(empty.Value()))
                 : ElementResult::Failure(empty.Error());
}

SkeletonBoneRows::ElementResult
SkeletonBoneRows::MakeNameExtension(const ui::PropertyGridItem& item,
                                    Allocator& allocator) noexcept {
    const Optional<TransformTarget> target = TargetOf(item.key);
    const bool hasButton = args_.shaper && target.HasValue() && target.Value().row.HasValue() &&
                           target.Value().transform == SkeletonBoneTransform::Bone;
    return hasButton ? MakeSpaceButton(allocator, target.Value().row.Value())
                     : ElementResult::Success({});
}

// ---- 되돌리기와 클립보드 ----

void SkeletonBoneRows::OnResetToDefault(uint64 key) noexcept {
    const Optional<TransformTarget> target = TargetOf(key);
    if (!target.HasValue() || target.Value().transform != SkeletonBoneTransform::Bone ||
        !CanEdit()) {
        return;
    }

    if (target.Value().row.HasValue()) {
        const ui::TransformRow row = target.Value().row.Value();
        ResetRows({&row, 1});
    } else {
        ResetRows(AllRows);
    }
}

void SkeletonBoneRows::ResetRows(Span<const ui::TransformRow> rows) noexcept {
    // 고치는 동안의 알림이 목록을 바꿀 수 있으므로 쥔다.
    const BoneList held = bones_;
    Array<PreviewBoneOffset> changes(allocator_);
    Result<void> ready = changes.TryReserve(Bones().Size());
    for (const SkeletonItemRef& ref : Bones()) {
        if (!ready || ref.kind != SkeletonItemKind::Bone) {
            continue;
        }

        PreviewBoneOffset change{.bone = ref.name, .offset = args_.pose->Find(ref.name)};
        for (const ui::TransformRow row : rows) {
            ResetOffsetRow(change.offset, row);
        }

        ready = changes.TryPushBack(change);
    }

    WarnRows(ready, "reset the bones");
    if (ready) {
        // 실패는 자세가 알린다(아래의 고치기도 같다).
        (void)args_.pose->Set(ResetTitle, changes.View());
    }

    ShowValues();
}

bool SkeletonBoneRows::CanCopy(uint64 key) const noexcept {
    const Optional<TransformTarget> target = TargetOf(key);
    return target.HasValue() && args_.platform.writeClipboardText != nullptr &&
           ValuesOf(target.Value().transform).known;
}

void SkeletonBoneRows::OnCopy(uint64 key) noexcept {
    if (!CanCopy(key)) {
        return;
    }

    const TransformTarget target = TargetOf(key).Value();
    const Values& values = ValuesOf(target.transform);
    String text(allocator_);
    auto written =
        target.row.HasValue()
            ? FormatBoneTransformRow(target.row.Value(),
                                     values.first[static_cast<usize>(target.row.Value())], text)
            : FormatBoneTransform(values.first, text);
    if (written) {
        written = args_.platform.writeClipboardText(text.View());
    }

    WarnRows(written, "copy a transform");
}

bool SkeletonBoneRows::CanPaste(uint64 key) const noexcept {
    const Optional<TransformTarget> target = TargetOf(key);
    return target.HasValue() && target.Value().transform == SkeletonBoneTransform::Bone &&
           args_.platform.readClipboardText != nullptr && CanEdit();
}

void SkeletonBoneRows::OnPaste(uint64 key) noexcept {
    if (!CanPaste(key)) {
        return;
    }

    const TransformTarget target = TargetOf(key).Value();
    String text(allocator_);
    TransformRowNumbers rows[ui::TransformRowCount];
    auto read = args_.platform.readClipboardText(text);
    if (read) {
        read = target.row.HasValue()
                   ? ParseBoneTransformRow(target.row.Value(), text.View(),
                                           rows[static_cast<usize>(target.row.Value())])
                   : ParseBoneTransform(text.View(), rows);
    }

    if (!read) {
        WarnRows(read, "paste a transform");
        return;
    }

    Array<BonePoseEdit> edits(allocator_);
    Result<void> ready = edits.TryReserve(ui::TransformRowCount);
    for (const ui::TransformRow row : AllRows) {
        if (!ready || (target.row.HasValue() && target.row.Value() != row)) {
            continue;
        }

        BonePoseEdit edit{.row = row, .world = IsWorld(row)};
        for (uint32 index = 0; index < ui::TransformComponentCount; ++index) {
            edit.components[index] = rows[static_cast<usize>(row)].components[index];
        }

        ready = edits.TryPushBack(edit);
    }

    if (!ready) {
        WarnRows(ready, "paste a transform");
        return;
    }

    const Array<BonePoseEdit>& pasted = edits;
    Edit(bones_, PasteTitle, pasted.View());
    ShowValues();
}

// ---- 값 고치기 ----

BonePoseEdit SkeletonBoneRows::MakeEdit(ui::TransformRow row, uint32 component,
                                        double value) const noexcept {
    BonePoseEdit edit{.row = row,
                      .world = IsWorld(row),
                      .keepRatio = row == ui::TransformRow::Scale && keepRatio_};
    if (component < ui::TransformComponentCount) {
        edit.components[component] = value;
    }

    return edit;
}

Result<void> SkeletonBoneRows::Solve(const BoneList& bones, Span<const BonePoseEdit> edits,
                                     Array<PreviewBoneOffset>& out) noexcept {
    ReadPose();
    if (auto built = solver_.Build(pose_, args_.pose->CommittedOffsets()); !built) {
        return built;
    }

    Array<uint32> joints(allocator_);
    if (auto reserved = joints.TryReserve(bones->Size()); !reserved) {
        return reserved;
    }

    const Array<SkeletonItemRef>& refs = *bones;
    for (const SkeletonItemRef& ref : refs) {
        const uint32 joint = pose_.Find(ref);
        if (joint != NoSkeletonJoint && pose_.Joints()[joint].evaluated) {
            (void)joints.TryPushBack(joint);
        }
    }

    const Array<uint32>& found = joints;
    return solver_.Edit(found.View(), edits, out);
}

void SkeletonBoneRows::Edit(const BoneList& bones, StringView title,
                            Span<const BonePoseEdit> edits) noexcept {
    // 고치는 동안의 알림이 목록을 바꿀 수 있으므로 쥔다.
    const BoneList held = bones;
    Array<PreviewBoneOffset> changes(allocator_);
    if (auto solved = Solve(held, edits, changes); !solved) {
        WarnRows(solved, "change the bones");
        return;
    }

    if (!changes.IsEmpty()) {
        (void)args_.pose->Set(title, changes.View());
    }
}

void SkeletonBoneRows::BeginDrag(const BoneList& bones, ui::TransformRow row,
                                 uint32 component) noexcept {
    if (bones != bones_ || !IsSingle() || !CanEdit()) {
        return;
    }

    dragRow_ = row;
    dragComponent_ = component;
    dragRevision_ = args_.pose->Revision();
    previewed_ = false;
    drag_ = Drag::Active;
}

void SkeletonBoneRows::DragComponent(const BoneList& bones, uint32 component,
                                     double value) noexcept {
    // 글을 치는 동안에도 부른다. 그 값은 확정할 때 쓴다.
    StopInterruptedDrag();
    if (drag_ != Drag::Active || bones != bones_) {
        return;
    }

    const BoneList held = bones;
    const BonePoseEdit edit = MakeEdit(dragRow_, component, value);
    Array<PreviewBoneOffset> changes(allocator_);
    Result<void> moved = Solve(held, {&edit, 1}, changes);
    if (moved) {
        // 알림 안에서 ShowValues가 돌므로 먼저 표시한다.
        const bool before = previewed_;
        previewed_ = true;
        moved = args_.pose->Preview(changes.View());
        previewed_ = moved || before;
    }

    if (!moved) {
        WarnRows(moved, "drag a bone value");
        DropDrag(Drag::Done);
    }
}

void SkeletonBoneRows::CommitComponent(const BoneList& bones, ui::TransformRow row,
                                       uint32 component, double value,
                                       ui::SpinCommitReason reason) noexcept {
    if (!args_.pose) {
        return;
    }

    BonePoseEdit edit = MakeEdit(row, component, value);
    // 고치지 않고 떠난 칸도 보이던 값을 확정한다.
    edit.unlessShared = true;
    const StringView title = SetTitles[static_cast<usize>(row)];
    if (bones != bones_) {
        // 고른 것이 바뀐 뒤에 온 글의 확정이다. 그 칸이 보이던 본을 고친다.
        if (reason != ui::SpinCommitReason::Spin) {
            Edit(bones, title, {&edit, 1});
        }

        return;
    }

    if (drag_ == Drag::None) {
        Edit(bones, title, {&edit, 1});
        ShowValues();
        return;
    }

    // 끄는 중의 화살표 키도 여기로 온다. 끌기는 이어진다.
    DragComponent(bones, component, value);
    if (drag_ == Drag::Active && reason == ui::SpinCommitReason::Spin) {
        // 쓰는 동안의 알림이 끌기를 다시 보지 않게 먼저 닫는다.
        drag_ = Drag::Done;
        previewed_ = false;
        (void)args_.pose->Commit(title);
    }
}

void SkeletonBoneRows::EndDrag(const BoneList& bones) noexcept {
    if (bones == bones_) {
        DropDrag(Drag::None);
        ShowValues();
    }
}

void SkeletonBoneRows::StopInterruptedDrag() noexcept {
    if (drag_ != Drag::Active) {
        return;
    }

    // 첫 움직임 뒤에는 이 끌기의 미리 보기가 있어야 한다.
    const bool kept =
        previewed_ ? args_.pose->IsPreviewing() : args_.pose->Revision() == dragRevision_;
    if (!kept) {
        drag_ = Drag::Done;
        previewed_ = false;
    }
}

void SkeletonBoneRows::DropDrag(Drag next) noexcept {
    const bool drops = drag_ == Drag::Active && previewed_ && args_.pose;
    drag_ = next;
    previewed_ = false;
    if (drops) {
        args_.pose->CancelPreview();
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
