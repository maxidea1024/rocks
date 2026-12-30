#include "SkeletonTreeRow.h"

#include "../EditorMeshLog.h"
#include "SkeletonBlendCell.h"
#include "SkeletonBlendProfiles.h"
#include "SkeletonEditing.h"
#include "SkeletonModel.h"
#include "SkeletonNameHighlight.h"
#include "SkeletonRetargetCell.h"
#include "SkeletonState.h"
#include "SkeletonTree.h"
#include "SkeletonTreeFilter.h"
#include "SkeletonViewOptions.h"
#include "SkeletonVirtualBones.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/StringBuilder.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <UiCore/DragEvent.h>
#include <UiCore/Style.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Lists/ExpanderArrow.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Lists/TreeView.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace skeleton_tree_row_file {

namespace {

constexpr TextLiteral NoMeshToolTip =
    Loc("SkeletonTree.Bone.NotInMeshToolTip",
        "This bone exists only on the skeleton, but not on the current mesh");
constexpr TextLiteral NotWeightedToolTip =
    Loc("SkeletonTree.Bone.NotWeightedToolTip",
        "This bone is used by the current mesh, but has no vertices weighted against it");
constexpr TextLiteral WeightedToolTip =
    Loc("SkeletonTree.Bone.WeightedToolTip",
        "This bone (or one of its children) has vertices weighted against it");
constexpr TextLiteral VirtualBoneToolTip =
    Loc("SkeletonTree.VirtualBone.ToolTip",
        "Virtual Bones are added in editor and allow space switching between two different bones "
        "in the skeleton.");
constexpr TextLiteral SkeletonOnlySocketToolTip =
    Loc("SkeletonTree.Socket.SkeletonOnlyToolTip",
        "This socket is on the skeleton only. It is shared with all meshes that use this skeleton");
constexpr TextLiteral MeshOnlySocketToolTip =
    Loc("SkeletonTree.Socket.MeshOnlyToolTip", "This socket is on the current mesh only");
constexpr TextLiteral SharedSkeletonSocketToolTip =
    Loc("SkeletonTree.Socket.SkeletonToolTip",
        "This socket is on the skeleton (shared with all meshes that use the skeleton), and the "
        "current mesh has duplicated version of it");
constexpr TextLiteral SharedMeshSocketToolTip =
    Loc("SkeletonTree.Socket.CustomizedToolTip",
        "This socket is on the current mesh, customizing the socket of the same name on the "
        "skeleton");
constexpr TextLiteral SocketToolTip =
    Loc("SkeletonTree.Socket.ToolTip",
        "{Socket}\n\nHold Alt to duplicate the socket.\nHold Shift to keep the same absolute "
        "location on the new parent bone.");
constexpr TextLiteral SharedMeshSocketSuffix = Loc("SkeletonTree.Socket.MeshSuffix", "[Mesh]");
constexpr TextLiteral MeshOnlySocketSuffix =
    Loc("SkeletonTree.Socket.MeshOnlySuffix", "[Mesh Only]");

constexpr ui::VectorImageKey BoneIcon = ui::VectorImageKey::FromPath("MeshEditor/Bone");
constexpr ui::VectorImageKey NotWeightedBoneIcon =
    ui::VectorImageKey::FromPath("MeshEditor/BoneNonWeighted");
constexpr ui::VectorImageKey NotRequiredBoneIcon =
    ui::VectorImageKey::FromPath("MeshEditor/BoneNotRequired");
constexpr ui::VectorImageKey VirtualBoneIcon =
    ui::VectorImageKey::FromPath("MeshEditor/VirtualBone");
constexpr ui::VectorImageKey SkeletonSocketIcon =
    ui::VectorImageKey::FromPath("MeshEditor/SkeletonSocket");
constexpr ui::VectorImageKey MeshSocketIcon = ui::VectorImageKey::FromPath("MeshEditor/MeshSocket");

// 칸 값은 컴포넌트 트리 행과 같다.
constexpr float CellGap = 4.0f;
constexpr Vec2 IconSize{16.0f, 16.0f};
constexpr float IconGap = 6.0f;
// 번호 글의 길이 상한이다("<4294967295>").
constexpr usize NumberTextCapacity = 16;

ui::VectorImageKey IconOf(const SkeletonItem& item) noexcept {
    switch (item.ref.kind) {
    case SkeletonItemKind::VirtualBone:
        return VirtualBoneIcon;
    case SkeletonItemKind::SkeletonSocket:
        return SkeletonSocketIcon;
    case SkeletonItemKind::MeshSocket:
        return MeshSocketIcon;
    case SkeletonItemKind::Bone:
        break;
    }

    if (!item.required) {
        return NotRequiredBoneIcon;
    }

    return item.weighted ? BoneIcon : NotWeightedBoneIcon;
}

Text ToolTipOf(const SkeletonItem& item) noexcept {
    switch (item.ref.kind) {
    case SkeletonItemKind::VirtualBone:
        return Text(VirtualBoneToolTip);
    case SkeletonItemKind::SkeletonSocket:
        return SocketToolTip.Format({{"Socket", Text(item.shared ? SharedSkeletonSocketToolTip
                                                                 : SkeletonOnlySocketToolTip)}});
    case SkeletonItemKind::MeshSocket:
        return SocketToolTip.Format(
            {{"Socket", Text(item.shared ? SharedMeshSocketToolTip : MeshOnlySocketToolTip)}});
    case SkeletonItemKind::Bone:
        break;
    }

    if (!item.inMesh) {
        return Text(NoMeshToolTip);
    }

    return Text(item.weighted ? WeightedToolTip : NotWeightedToolTip);
}

// 이 항목의 이름을 흐리게 보이는지다(UE GetBoneTextColor·GetTextColor).
bool IsSubdued(const SkeletonItem& item) noexcept {
    switch (item.ref.kind) {
    case SkeletonItemKind::Bone:
        return !item.required || !item.weighted;
    case SkeletonItemKind::SkeletonSocket:
        return item.shared;
    case SkeletonItemKind::VirtualBone:
    case SkeletonItemKind::MeshSocket:
        break;
    }

    return false;
}

// 이름과 retargeting 방식의 글자 색이다. 보통 색은 목록이 행에 준 색을 따른다.
ui::ColorRef TextColorOf(const SkeletonItem& item, SkeletonItemMatch match) noexcept {
    if (match == SkeletonItemMatch::Descendant) {
        return ui::ColorRef::FromTheme(ui::ThemeSlot::White25);
    }

    return IsSubdued(item) ? ui::ColorRef{ui::ColorSource::SubduedForeground}
                           : ui::ColorRef{ui::ColorSource::Foreground};
}

Result<void> PlaceCell(ui::Element& child, const ui::Geometry& row, float x, Vec2 size) noexcept {
    return child.ArrangeIfNeeded(
        row.MakeChild(size, {1, 0, 0, 1, x, (row.size.y - size.y) * 0.5f}, {}, {}));
}

} // namespace

} // namespace skeleton_tree_row_file

using namespace skeleton_tree_row_file;

SkeletonTreeRow::SkeletonTreeRow(Allocator& allocator, SkeletonTree& tree) noexcept
    : Element(allocator), allocator_(allocator), tree_(tree), shownName_(allocator) {
}

SkeletonTreeRow::~SkeletonTreeRow() noexcept = default;

Result<void> SkeletonTreeRow::Initialize() noexcept {
    if (expander_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto expander = SharedPtr<ui::ExpanderArrow>::TryMake(allocator_, allocator_);
    auto icon = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto name = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    auto prefix = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    auto suffix = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    if (!expander || !icon || !name || !prefix || !suffix) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto editor = MakeEditor();
    if (!editor) {
        return Result<void>::Failure(editor.Error());
    }

    auto retargeting = SharedPtr<SkeletonRetargetCell>::TryMake(allocator_, allocator_);
    if (!retargeting) {
        return Result<void>::Failure(retargeting.Error());
    }

    auto ready = retargeting.Value()->Initialize(
        {.shaper = tree_.Shaper(),
         .onPicked = Delegate<void(rocks::Name, BoneTranslationRetarget)>::CreateRaw(
             &tree_, &SkeletonTree::SetRetargetMode)});
    auto blend = SharedPtr<SkeletonBlendCell>::TryMake(allocator_, allocator_);
    if (!blend) {
        return Result<void>::Failure(blend.Error());
    }

    if (ready) {
        ready =
            blend.Value()->Initialize({.shaper = tree_.Shaper(),
                                       .platform = tree_.PlatformServices(),
                                       .onCommitted = SkeletonBlendCell::CommitHandler::CreateRaw(
                                           &tree_, &SkeletonTree::SetBlendScale)});
    }

    if (ready) {
        ready = TryAddChild(expander.Value());
    }

    if (ready) {
        ready = TryAddChild(icon.Value());
    }

    if (ready) {
        ready = TryAddChild(name.Value());
    }

    if (ready) {
        ready = TryAddChild(prefix.Value());
    }

    if (ready) {
        ready = TryAddChild(editor.Value());
    }

    if (ready) {
        ready = TryAddChild(suffix.Value());
    }

    if (ready) {
        ready = TryAddChild(retargeting.Value());
    }

    if (ready) {
        ready = TryAddChild(blend.Value());
    }

    if (!ready) {
        return ready;
    }

    expander_ = Move(expander.Value());
    expander_->SetDrawWires(true);
    icon_ = Move(icon.Value());
    icon_->SetDesiredSize(IconSize);
    icon_->SetVisibility(ui::Visibility::HitTestInvisible);
    name_ = Move(name.Value());
    name_->SetVisibility(ui::Visibility::HitTestInvisible);
    // 긴 이름은 칸의 끝에서 자른다.
    name_->SetClipping(ui::ElementClipping::OnDemand);
    prefix_ = Move(prefix.Value());
    prefix_->SetVisibility(ui::Visibility::Collapsed);
    editor_ = Move(editor.Value());
    editor_->SetVisibility(ui::Visibility::Collapsed);
    editor_->SetClipping(ui::ElementClipping::OnDemand);
    suffix_ = Move(suffix.Value());
    suffix_->SetVisibility(ui::Visibility::Collapsed);
    suffix_->SetColor(ui::ColorRef{ui::ColorSource::SubduedForeground});
    retargeting_ = Move(retargeting.Value());
    retargeting_->SetVisibility(ui::Visibility::Collapsed);
    blend_ = Move(blend.Value());
    blend_->SetVisibility(ui::Visibility::Collapsed);
    return Result<void>::Success();
}

Result<SharedPtr<ui::InlineEditableText>> SkeletonTreeRow::MakeEditor() noexcept {
    using EditorResult = Result<SharedPtr<ui::InlineEditableText>>;
    auto editor = SharedPtr<ui::InlineEditableText>::TryMake(allocator_, allocator_, tree_.Shaper(),
                                                             tree_.PlatformServices());
    if (!editor) {
        return EditorResult::Failure(editor.Error());
    }

    // 여럿을 골랐을 때 다시 누르는 것은 하나로 좁히는 것이지 이름 바꾸기가 아니다.
    auto ready = editor.Value()->Initialize(
        {.fontSize = ui::NormalFontSize,
         .isSelected = Delegate<bool()>::CreateLambda([this]() noexcept {
             const Optional<SkeletonItemRef> target = tree_.Editing().RenameTarget();
             return target.HasValue() && target.Value() == ref_;
         }),
         .onVerifyTextChanged = Delegate<bool(StringView, Text&)>::CreateLambda(
             [this](StringView text, Text& error) noexcept {
                 return tree_.Editing().ValidateName(ref_, text, error);
             }),
         .onTextCommitted = Delegate<void(StringView, ui::TextCommitReason)>::CreateLambda(
             [this](StringView text, ui::TextCommitReason reason) noexcept {
                 HandleCommitted(text, reason == ui::TextCommitReason::Cleared);
             })});
    return ready ? Move(editor) : EditorResult::Failure(ready.Error());
}

void SkeletonTreeRow::HandleCommitted(StringView text, bool cancelled) noexcept {
    if (item_.key == 0) {
        return;
    }

    // 취소는 원래 글로 온다.
    if (!cancelled && text != shownName_.View()) {
        // 실패는 편집이 알린다.
        const SkeletonItemRef renamed = ref_;
        (void)tree_.Editing().Rename(renamed, text);
    }

    if (!tree_.List()->IsRefreshPending()) {
        // 거절된 글을 되돌린다. 실패는 Bind가 Warning으로 남긴다.
        (void)Bind(item_);
    }
}

void SkeletonTreeRow::CancelEditing() noexcept {
    if (editor_) {
        editor_->CancelPendingEnter();
        editor_->CancelEditMode();
    }
}

void SkeletonTreeRow::CancelBlend() noexcept {
    if (blend_) {
        blend_->CancelEditing();
    }
}

Result<void> SkeletonTreeRow::Bind(ui::TableItem item) noexcept {
    const uint32 index = tree_.Keys().ItemOf(item.key);
    if (!expander_ || index == NoSkeletonItem) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const SkeletonItem& entry = tree_.State().Model().Items()[index];
    if (ref_ != entry.ref) {
        CancelEditing();
        hint_.Reset(*this);
    }

    item_ = item;
    ref_ = entry.ref;
    expander_->Bind(item);
    auto bound =
        icon_->SetStyleBrush(ui::StyleBrush::Svg(IconOf(entry), IconSize, ui::ThemeSlot::White));
    if (bound) {
        bound = BindName(index);
    }

    if (bound) {
        bound = BindSuffix(entry);
    }

    if (bound) {
        bound = BindRetargeting(entry);
    }

    if (bound) {
        bound = BindBlend(entry);
    }

    if (bound) {
        bound = ui::SetTextToolTip(*this, allocator_, tree_.Shaper(), ToolTipOf(entry));
    }

    if (!bound) {
        Log::Warning(LogEditorMesh, "Skeleton tree row {Item} could not be shown: {Error}", index,
                     ErrorCodeName(bound.Error()));
    }

    InvalidateLayout();
    return bound;
}

Result<void> SkeletonTreeRow::BindName(uint32 item) noexcept {
    const SkeletonModel& model = tree_.State().Model();
    const SkeletonItem& entry = model.Items()[item];
    const bool renamable = entry.ref.IsRenamable();
    editor_->SetVisibility(renamable ? ui::Visibility::Visible : ui::Visibility::Collapsed);
    name_->SetVisibility(renamable ? ui::Visibility::Collapsed : ui::Visibility::HitTestInvisible);
    prefix_->SetVisibility(entry.ref.kind == SkeletonItemKind::VirtualBone
                               ? ui::Visibility::HitTestInvisible
                               : ui::Visibility::Collapsed);
    ui::TextLabel& label = *Name();
    const ui::ColorRef color = TextColorOf(entry, tree_.Filter().MatchOf(item));
    label.SetColor(color);
    prefix_->SetColor(color);
    if (renamable) {
        return BindEditor(model.TextOf(item));
    }

    const bool slanted = entry.ref.kind == SkeletonItemKind::Bone && !entry.required;
    auto bound =
        name_->BindText(Text::FromValue(model.TextOf(item)), tree_.Shaper(),
                        {.typeface = slanted ? ui::Typeface::Italic : ui::Typeface::Regular,
                         .size = ui::NormalFontSize});
    return bound ? HighlightSkeletonName(allocator_, *name_, model.TextOf(item), model.TextOf(item),
                                         tree_.SearchText())
                 : Move(bound);
}

Result<void> SkeletonTreeRow::BindEditor(StringView name) noexcept {
    editor_->SetReadOnly(!tree_.Editing().CanEdit(ref_.kind));
    if (editor_->IsInEditMode()) {
        return Result<void>::Success();
    }

    const VirtualBoneNameParts parts = ref_.kind == SkeletonItemKind::VirtualBone
                                           ? SplitVirtualBoneName(name)
                                           : VirtualBoneNameParts{.prefix = {}, .rest = name};
    auto bound = shownName_.TryAssign(parts.rest);
    if (bound) {
        bound = editor_->SetText(parts.rest);
    }

    if (bound) {
        bound = HighlightSkeletonName(allocator_, *editor_->Label(), name, parts.rest,
                                      tree_.SearchText());
    }

    if (!bound || parts.prefix.IsEmpty()) {
        prefix_->SetVisibility(ui::Visibility::Collapsed);
        return bound;
    }

    bound = prefix_->BindText(Text::FromValue(parts.prefix), tree_.Shaper(),
                              {.size = ui::NormalFontSize});
    return bound
               ? HighlightSkeletonName(allocator_, *prefix_, name, parts.prefix, tree_.SearchText())
               : Move(bound);
}

Result<void> SkeletonTreeRow::BindSuffix(const SkeletonItem& entry) noexcept {
    StringBuilder<NumberTextCapacity> number(allocator_);
    Text text;
    if (entry.ref.kind == SkeletonItemKind::MeshSocket) {
        text = Text(entry.shared ? SharedMeshSocketSuffix : MeshOnlySocketSuffix);
    } else if (entry.number != NoSkeletonItem &&
               tree_.Options().IsSet(SkeletonViewFlag::ShowBoneIndex)) {
        // 번호는 값이라 언어마다 다른 자릿수 구분을 넣지 않는다.
        if (auto written = number.TryAppendFormat("<{}>", entry.number); !written) {
            return written;
        }

        text = Text::FromValue(number.View());
    }

    if (text.IsEmpty()) {
        suffix_->SetVisibility(ui::Visibility::Collapsed);
        return Result<void>::Success();
    }

    suffix_->SetVisibility(ui::Visibility::HitTestInvisible);
    return suffix_->BindText(text, tree_.Shaper(), {.size = ui::NormalFontSize});
}

Result<void> SkeletonTreeRow::BindRetargeting(const SkeletonItem& entry) noexcept {
    hasRetargeting_ = entry.retargetMode.HasValue();
    SyncColumns();
    if (!hasRetargeting_) {
        retargeting_->Reset();
        return Result<void>::Success();
    }

    const uint32 item = tree_.Keys().ItemOf(item_.key);
    return retargeting_->Bind({.bone = entry.ref.name,
                               .mode = entry.retargetMode.Value(),
                               .color = TextColorOf(entry, tree_.Filter().MatchOf(item)),
                               .enabled = tree_.Editing().CanEdit(entry.ref.kind)});
}

Result<void> SkeletonTreeRow::BindBlend(const SkeletonItem& entry) noexcept {
    const BoneBlendProfile* const profile = tree_.PickedBlendProfile();
    const bool joint = entry.ref.kind == SkeletonItemKind::VirtualBone ||
                       (entry.ref.kind == SkeletonItemKind::Bone &&
                        tree_.State().Model().HasSkeleton() && entry.number != NoSkeletonItem);
    hasBlend_ = profile != nullptr && joint;
    // 접히면 고치던 값이 앞의 본에 확정된다.
    SyncColumns();
    return hasBlend_ ? blend_->Bind({.profile = profile->name,
                                     .joint = entry.ref,
                                     .scale = BlendScaleOf(*profile, entry.ref.name),
                                     .mode = profile->mode,
                                     .enabled = tree_.Editing().CanEdit(SkeletonItemKind::Bone)})
                     : Result<void>::Success();
}

void SkeletonTreeRow::SyncBlendProfile() noexcept {
    const uint32 item = tree_.Keys().ItemOf(item_.key);
    if (!blend_ || item == NoSkeletonItem) {
        return;
    }

    if (auto bound = BindBlend(tree_.State().Model().Items()[item]); !bound) {
        Log::Warning(LogEditorMesh, "Skeleton tree row {Item} could not be shown: {Error}", item,
                     ErrorCodeName(bound.Error()));
    }

    InvalidateLayout();
}

void SkeletonTreeRow::SyncColumns() noexcept {
    if (!retargeting_) {
        return;
    }

    retargeting_->SetVisibility(hasRetargeting_ && tree_.IsRetargetingShown()
                                    ? ui::Visibility::Visible
                                    : ui::Visibility::Collapsed);
    blend_->SetVisibility(hasBlend_ && tree_.IsBlendColumnShown() ? ui::Visibility::Visible
                                                                  : ui::Visibility::Collapsed);
    InvalidateArrangement();
}

ui::ExpanderArrow* SkeletonTreeRow::Expander() const noexcept {
    return expander_.Get();
}

ui::TextLabel* SkeletonTreeRow::Name() const noexcept {
    return ref_.IsRenamable() ? editor_->Label() : name_.Get();
}

ui::TextLabel* SkeletonTreeRow::Prefix() const noexcept {
    return prefix_.Get();
}

ui::InlineEditableText* SkeletonTreeRow::Editor() const noexcept {
    return ref_.IsRenamable() ? editor_.Get() : nullptr;
}

ui::TextLabel* SkeletonTreeRow::Suffix() const noexcept {
    return suffix_.Get();
}

ui::Frame* SkeletonTreeRow::Icon() const noexcept {
    return icon_.Get();
}

SkeletonRetargetCell* SkeletonTreeRow::Retargeting() const noexcept {
    return retargeting_.Get();
}

SkeletonBlendCell* SkeletonTreeRow::Blend() const noexcept {
    return blend_.Get();
}

Vec2 SkeletonTreeRow::ComputeDesiredSize(float) const noexcept {
    return {0, SkeletonTreeRowHeight};
}

Result<void> SkeletonTreeRow::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!expander_) {
        return Result<void>::Success();
    }

    auto placed = ArrangeName(geometry);
    if (placed) {
        placed = ArrangeCell(*retargeting_, SkeletonRetargetColumn, geometry);
    }

    return placed ? ArrangeCell(*blend_, SkeletonBlendColumn, geometry) : Move(placed);
}

Result<void> SkeletonTreeRow::ArrangeCell(ui::Element& cell, usize column,
                                          const ui::Geometry& geometry) noexcept {
    if (cell.GetVisibility() == ui::Visibility::Collapsed) {
        return Result<void>::Success();
    }

    const ui::HeaderColumnLayout place = tree_.Header()->ColumnLayout(column);
    return PlaceCell(cell, geometry, place.x + CellGap,
                     {math::Max(0.0f, place.width - CellGap * 2.0f), geometry.size.y});
}

Result<void> SkeletonTreeRow::ArrangeName(const ui::Geometry& geometry) noexcept {
    // 칸은 머리글 줄의 열 자리를 따른다.
    const ui::HeaderColumnLayout column = tree_.Header()->ColumnLayout(SkeletonNameColumn);
    float x = column.x + CellGap;
    const float expanderWidth = expander_->ComputeDesiredSize(1).x;
    auto placed = PlaceCell(*expander_, geometry, x, {expanderWidth, geometry.size.y});
    x += expanderWidth + CellGap;
    if (placed) {
        placed = PlaceCell(*icon_, geometry, x, IconSize);
    }

    x += IconSize.x + IconGap;
    if (placed && prefix_->GetVisibility() != ui::Visibility::Collapsed) {
        const Vec2 prefixSize = prefix_->GetDesiredSize();
        placed = PlaceCell(*prefix_, geometry, x, prefixSize);
        x += prefixSize.x + CellGap;
    }

    const bool hasSuffix = suffix_->GetVisibility() != ui::Visibility::Collapsed;
    const Vec2 suffixSize = hasSuffix ? suffix_->GetDesiredSize() : Vec2{};
    // 꼬리글은 이름 바로 뒤에 붙고, 자리가 모자라면 이름이 먼저 잘린다.
    const float left = math::Max(0.0f, column.x + column.width - CellGap - x);
    const float reserved = hasSuffix ? math::Min(left, CellGap + suffixSize.x) : 0.0f;
    float nameWidth = left - reserved;
    if (placed && ref_.IsRenamable()) {
        // 고치는 동안에는 상자가 자리를 다 쓴다.
        if (!editor_->IsInEditMode()) {
            nameWidth = math::Min(editor_->GetDesiredSize().x, nameWidth);
        }

        placed = PlaceCell(*editor_, geometry, x, {nameWidth, geometry.size.y});
    } else if (placed) {
        nameWidth = math::Min(name_->GetDesiredSize().x, nameWidth);
        placed = PlaceCell(*name_, geometry, x, {nameWidth, name_->GetDesiredSize().y});
    }

    if (placed && hasSuffix) {
        placed = PlaceCell(*suffix_, geometry, x + nameWidth + CellGap, suffixSize);
    }

    return placed;
}

Result<void> SkeletonTreeRow::OnPaintOverlay(ui::PaintList& list, int32 layer) const noexcept {
    return hint_.Paint(list, layer, GetGeometry());
}

void SkeletonTreeRow::ApplyStyles(const ui::UiHostServices& host) noexcept {
    hint_.ApplyStyles(host);
}

ui::DragOverReply SkeletonTreeRow::OnDragOver(const ui::DragEvent& event) noexcept {
    return hint_.Set(*this, tree_.DragOverRow(item_.key, event));
}

void SkeletonTreeRow::OnDragLeave(const ui::DragEvent& event) noexcept {
    hint_.Reset(*this);
    tree_.LeaveRow(event);
}

bool SkeletonTreeRow::OnDrop(const ui::DragEvent& event) noexcept {
    hint_.Reset(*this);
    return tree_.DropOnRow(item_.key, event);
}

} // namespace rocks::editor
