#include "SkeletonTreeRow.h"

#include "../EditorMeshLog.h"
#include "../MeshListRowPaint.h"
#include "SkeletonModel.h"
#include "SkeletonState.h"
#include "SkeletonTree.h"
#include "SkeletonTreeFilter.h"
#include "SkeletonViewOptions.h"

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/StringBuilder.h>
#include <UiCore/PaintList.h>
#include <UiCore/Style.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Lists/ExpanderArrow.h>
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
        return Text(item.shared ? SharedSkeletonSocketToolTip : SkeletonOnlySocketToolTip);
    case SkeletonItemKind::MeshSocket:
        return Text(item.shared ? SharedMeshSocketToolTip : MeshOnlySocketToolTip);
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

Result<void> PlaceCell(ui::Element& child, const ui::Geometry& row, float x, Vec2 size) noexcept {
    return child.ArrangeIfNeeded(
        row.MakeChild(size, {1, 0, 0, 1, x, (row.size.y - size.y) * 0.5f}, {}, {}));
}

} // namespace

} // namespace skeleton_tree_row_file

using namespace skeleton_tree_row_file;

SkeletonTreeRow::SkeletonTreeRow(Allocator& allocator, SkeletonTree& tree) noexcept
    : Element(allocator), allocator_(allocator), tree_(tree) {
}

SkeletonTreeRow::~SkeletonTreeRow() noexcept = default;

Result<void> SkeletonTreeRow::Initialize() noexcept {
    if (expander_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto expander = SharedPtr<ui::ExpanderArrow>::TryMake(allocator_, allocator_);
    auto icon = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto name = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    auto suffix = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    if (!expander || !icon || !name || !suffix) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto ready = TryAddChild(expander.Value());
    if (ready) {
        ready = TryAddChild(icon.Value());
    }

    if (ready) {
        ready = TryAddChild(name.Value());
    }

    if (ready) {
        ready = TryAddChild(suffix.Value());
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
    suffix_ = Move(suffix.Value());
    suffix_->SetVisibility(ui::Visibility::Collapsed);
    suffix_->SetColor(ui::ColorRef{ui::ColorSource::SubduedForeground});
    return Result<void>::Success();
}

Result<void> SkeletonTreeRow::Bind(ui::TableItem item) noexcept {
    const uint32 index = tree_.Keys().ItemOf(item.key);
    if (!expander_ || index == NoSkeletonItem) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    item_ = item;
    expander_->Bind(item);
    const SkeletonItem& entry = tree_.State().Model().Items()[index];
    auto bound =
        icon_->SetStyleBrush(ui::StyleBrush::Svg(IconOf(entry), IconSize, ui::ThemeSlot::White));
    if (bound) {
        bound = BindName(index);
    }

    if (bound) {
        bound = BindSuffix(entry);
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
    const bool slanted = entry.ref.kind == SkeletonItemKind::Bone && !entry.required;
    auto bound =
        name_->BindText(Text::FromValue(model.TextOf(item)), tree_.Shaper(),
                        {.typeface = slanted ? ui::Typeface::Italic : ui::Typeface::Regular,
                         .size = ui::NormalFontSize});
    if (!bound) {
        return bound;
    }

    if (tree_.Filter().MatchOf(item) == SkeletonItemMatch::Descendant) {
        name_->SetColor(ui::ColorRef::FromTheme(ui::ThemeSlot::White25));
    } else if (IsSubdued(entry)) {
        name_->SetColor(ui::ColorRef{ui::ColorSource::SubduedForeground});
    } else {
        name_->SetColor(ui::ColorRef::FromTheme(ui::ThemeSlot::Foreground));
    }

    return HighlightName(model.TextOf(item));
}

Result<void> SkeletonTreeRow::HighlightName(StringView name) noexcept {
    Array<ui::TextByteRange> found(allocator_);
    const StringView text = tree_.SearchText().TrimAscii();
    for (usize at = 0; !text.IsEmpty() && at < name.ByteCount();) {
        const usize next = name.SliceBytes(at, name.ByteCount() - at).Find(text);
        if (next == StringView::NotFound) {
            break;
        }

        const usize begin = at + next;
        if (auto added = found.TryPushBack({begin, begin + text.ByteCount()}); !added) {
            return added;
        }

        at = begin + text.ByteCount();
    }

    const Array<ui::TextByteRange>& ranges = found;
    return name_->SetHighlightRanges(ranges.View(),
                                     ui::ColorRef::FromTheme(ui::ThemeSlot::Highlight));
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

void SkeletonTreeRow::SetSelected(bool selected) noexcept {
    if (selected_ != selected) {
        selected_ = selected;
        InvalidatePaint();
    }
}

ui::ExpanderArrow* SkeletonTreeRow::Expander() const noexcept {
    return expander_.Get();
}

ui::TextLabel* SkeletonTreeRow::Name() const noexcept {
    return name_.Get();
}

ui::TextLabel* SkeletonTreeRow::Suffix() const noexcept {
    return suffix_.Get();
}

ui::Frame* SkeletonTreeRow::Icon() const noexcept {
    return icon_.Get();
}

Vec2 SkeletonTreeRow::ComputeDesiredSize(float) const noexcept {
    return {0, SkeletonTreeRowHeight};
}

Result<void> SkeletonTreeRow::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!expander_) {
        return Result<void>::Success();
    }

    float x = CellGap;
    const float expanderWidth = expander_->ComputeDesiredSize(1).x;
    auto placed = PlaceCell(*expander_, geometry, x, {expanderWidth, geometry.size.y});
    x += expanderWidth + CellGap;
    if (placed) {
        placed = PlaceCell(*icon_, geometry, x, IconSize);
    }

    x += IconSize.x + IconGap;
    const bool hasSuffix = suffix_->GetVisibility() != ui::Visibility::Collapsed;
    const Vec2 suffixSize = hasSuffix ? suffix_->GetDesiredSize() : Vec2{};
    // 꼬리글은 이름 바로 뒤에 붙고, 자리가 모자라면 이름이 먼저 잘린다.
    const float left = math::Max(0.0f, geometry.size.x - CellGap - x);
    const float reserved = hasSuffix ? math::Min(left, CellGap + suffixSize.x) : 0.0f;
    const float nameWidth = math::Min(name_->GetDesiredSize().x, left - reserved);
    if (placed) {
        placed = PlaceCell(*name_, geometry, x, {nameWidth, name_->GetDesiredSize().y});
    }

    if (placed && hasSuffix) {
        placed = PlaceCell(*suffix_, geometry, x + nameWidth + CellGap, suffixSize);
    }

    return placed;
}

Result<void> SkeletonTreeRow::OnPaint(ui::PaintList& list, int32 layer) const noexcept {
    return PaintMeshListRow(
        list, GetGeometry(),
        {.selected = selected_, .hovered = hoverCount_ != 0, .alternate = item_.listIndex % 2 != 0},
        layer);
}

void SkeletonTreeRow::OnMouseEnter(uint32) noexcept {
    if (++hoverCount_ == 1) {
        InvalidatePaint();
    }
}

void SkeletonTreeRow::OnMouseLeave(uint32) noexcept {
    if (hoverCount_ != 0 && --hoverCount_ == 0) {
        InvalidatePaint();
    }
}

} // namespace rocks::editor
