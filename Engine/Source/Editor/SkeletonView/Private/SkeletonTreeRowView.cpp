#include <SkeletonView/SkeletonTreeRowView.h>

#include "SkeletonViewLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Loc.h>
#include <SkeletonView/SkeletonModel.h>
#include <SkeletonView/SkeletonNameHighlight.h>
#include <SkeletonView/SkeletonTreeFilter.h>
#include <SkeletonView/SkeletonTreeView.h>
#include <SkeletonView/SkeletonViewFlag.h>
#include <SkeletonView/SkeletonViewSettings.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/FontStyle.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiCore/Styles/Typeface.h>
#include <UiCore/VectorImageKey.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Lists/ExpanderArrow.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace skeleton_tree_row_view_file {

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
constexpr Vec2 IconSize{16.0f, 16.0f};
constexpr float IconGap = 6.0f;
// 번호 글의 길이 상한이다("<4294967295>").
constexpr usize NumberTextCapacity = 16;

ui::VectorImageKey DefaultIconOf(const SkeletonItem& item) noexcept {
    switch (item.ref.kind) {
    case SkeletonItemKind::Extra:
        return {};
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

// 이 항목의 이름을 흐리게 보이는지다(UE GetBoneTextColor·GetTextColor).
bool IsSubdued(const SkeletonItem& item) noexcept {
    switch (item.ref.kind) {
    case SkeletonItemKind::Bone:
        return !item.required || !item.weighted;
    case SkeletonItemKind::SkeletonSocket:
        return item.shared;
    case SkeletonItemKind::VirtualBone:
    case SkeletonItemKind::MeshSocket:
    case SkeletonItemKind::Extra:
        break;
    }

    return false;
}

} // namespace

} // namespace skeleton_tree_row_view_file

using namespace skeleton_tree_row_view_file;

SkeletonTreeRowView::SkeletonTreeRowView(Allocator& allocator, SkeletonTreeView& tree) noexcept
    : Element(allocator), allocator_(allocator), tree_(tree) {
}

SkeletonTreeRowView::~SkeletonTreeRowView() noexcept = default;

Result<void> SkeletonTreeRowView::Initialize() noexcept {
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

    Result<void> ready = TryAddChild(expander.Value());
    ready = ready ? TryAddChild(icon.Value()) : Move(ready);
    ready = ready ? TryAddChild(name.Value()) : Move(ready);
    ready = ready ? TryAddChild(suffix.Value()) : Move(ready);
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

// ---- 묶기 ----

Result<void> SkeletonTreeRowView::Bind(ui::TableItem item) noexcept {
    const uint32 index = tree_.Keys().ItemOf(item.key);
    if (!expander_ || index == NoSkeletonItem) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const SkeletonItem& entry = tree_.Source().Model().Items()[index];
    if (ref_ != entry.ref) {
        OnItemChanging();
    }

    item_ = item;
    ref_ = entry.ref;
    expander_->Bind(item);
    Result<void> bound =
        icon_->SetStyleBrush(ui::StyleBrush::Svg(IconOf(entry), IconSize, ui::ThemeSlot::White));
    bound = bound ? BindName(index) : Move(bound);
    bound = bound ? BindSuffix(entry) : Move(bound);
    bound = bound ? BindCells(index) : Move(bound);
    bound = bound ? ui::SetTextToolTip(*this, allocator_, tree_.Shaper(), ToolTipOf(entry))
                  : Move(bound);
    if (!bound) {
        Log::Warning(LogSkeletonView, "Skeleton tree row {Item} could not be shown: {Error}", index,
                     ErrorCodeName(bound.Error()));
    }

    InvalidateLayout();
    return bound;
}

void SkeletonTreeRowView::OnItemChanging() noexcept {
}

Result<void> SkeletonTreeRowView::BindName(uint32 item) noexcept {
    const SkeletonModel& model = tree_.Source().Model();
    const SkeletonItem& entry = model.Items()[item];
    name_->SetColor(TitleColorOf(item));
    auto bound = name_->BindText(
        Text::FromValue(model.TextOf(item)), tree_.Shaper(),
        {.typeface = IsSlanted(entry) ? ui::Typeface::Italic : ui::Typeface::Regular,
         .size = ui::NormalFontSize});
    return bound ? HighlightSkeletonName(allocator_, *name_, model.TextOf(item), model.TextOf(item),
                                         tree_.SearchText())
                 : Move(bound);
}

Result<void> SkeletonTreeRowView::BindCells(uint32) noexcept {
    return Result<void>::Success();
}

ui::VectorImageKey SkeletonTreeRowView::IconOf(const SkeletonItem& entry) const noexcept {
    return DefaultIconOf(entry);
}

bool SkeletonTreeRowView::IsSlanted(const SkeletonItem& entry) const noexcept {
    return entry.ref.kind == SkeletonItemKind::Bone && !entry.required;
}

Text SkeletonTreeRowView::ToolTipOf(const SkeletonItem& entry) const noexcept {
    switch (entry.ref.kind) {
    case SkeletonItemKind::Extra:
        return {};
    case SkeletonItemKind::VirtualBone:
        return Text(VirtualBoneToolTip);
    case SkeletonItemKind::SkeletonSocket:
        return Text(entry.shared ? SharedSkeletonSocketToolTip : SkeletonOnlySocketToolTip);
    case SkeletonItemKind::MeshSocket:
        return Text(entry.shared ? SharedMeshSocketToolTip : MeshOnlySocketToolTip);
    case SkeletonItemKind::Bone:
        break;
    }

    if (!entry.inMesh) {
        return Text(NoMeshToolTip);
    }

    return Text(entry.weighted ? WeightedToolTip : NotWeightedToolTip);
}

ui::ColorRef SkeletonTreeRowView::TitleColorOf(uint32 item) const noexcept {
    if (tree_.Filter().MatchOf(item) == SkeletonItemMatch::Descendant) {
        return ui::ColorRef::FromTheme(ui::ThemeSlot::White25);
    }

    // 보통 색은 목록이 행에 준 색을 따른다.
    return IsSubdued(tree_.Source().Model().Items()[item])
               ? ui::ColorRef{ui::ColorSource::SubduedForeground}
               : ui::ColorRef{ui::ColorSource::Foreground};
}

void SkeletonTreeRowView::ShowTitle(bool shown) noexcept {
    name_->SetVisibility(shown ? ui::Visibility::HitTestInvisible : ui::Visibility::Collapsed);
}

Result<void> SkeletonTreeRowView::BindSuffix(const SkeletonItem& entry) noexcept {
    StringBuilder<NumberTextCapacity> number(allocator_);
    Text text;
    if (entry.ref.kind == SkeletonItemKind::MeshSocket) {
        text = Text(entry.shared ? SharedMeshSocketSuffix : MeshOnlySocketSuffix);
    } else if (entry.number != NoSkeletonItem &&
               IsSkeletonViewFlagSet(tree_.Source().Options(), SkeletonViewFlag::ShowBoneIndex)) {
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

void SkeletonTreeRowView::SyncColumns() noexcept {
    InvalidateArrangement();
}

// ---- 칸 ----

ui::ExpanderArrow* SkeletonTreeRowView::Expander() const noexcept {
    return expander_.Get();
}

ui::TextLabel* SkeletonTreeRowView::Name() const noexcept {
    return name_.Get();
}

ui::TextLabel* SkeletonTreeRowView::Suffix() const noexcept {
    return suffix_.Get();
}

ui::Frame* SkeletonTreeRowView::Icon() const noexcept {
    return icon_.Get();
}

// ---- 배치 ----

Result<void> SkeletonTreeRowView::PlaceCell(ui::Element& child, const ui::Geometry& row, float x,
                                            Vec2 size) noexcept {
    return child.ArrangeIfNeeded(
        row.MakeChild(size, {1, 0, 0, 1, x, (row.size.y - size.y) * 0.5f}, {}, {}));
}

Vec2 SkeletonTreeRowView::ComputeDesiredSize(float) const noexcept {
    return {0, SkeletonTreeRowHeight};
}

Result<void> SkeletonTreeRowView::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!expander_) {
        return Result<void>::Success();
    }

    auto placed = ArrangeNameColumn(geometry);
    return placed ? ArrangeCells(geometry) : Move(placed);
}

Result<void> SkeletonTreeRowView::ArrangeCells(const ui::Geometry&) noexcept {
    return Result<void>::Success();
}

Result<void> SkeletonTreeRowView::ArrangeNameColumn(const ui::Geometry& row) noexcept {
    // 칸은 머리글 줄의 열 자리를 따른다.
    const ui::HeaderColumnLayout column = tree_.Header()->ColumnLayout(SkeletonNameColumn);
    float x = column.x + CellGap;
    const float expanderWidth = expander_->ComputeDesiredSize(1).x;
    auto placed = PlaceCell(*expander_, row, x, {expanderWidth, row.size.y});
    x += expanderWidth + CellGap;
    placed = placed ? PlaceCell(*icon_, row, x, IconSize) : Move(placed);
    if (!placed) {
        return placed;
    }

    x += IconSize.x + IconGap;
    const bool hasSuffix = suffix_->GetVisibility() != ui::Visibility::Collapsed;
    const Vec2 suffixSize = hasSuffix ? suffix_->GetDesiredSize() : Vec2{};
    // 꼬리글은 이름 바로 뒤에 붙고, 자리가 모자라면 이름이 먼저 잘린다.
    const float left = math::Max(0.0f, column.x + column.width - CellGap - x);
    const float reserved = hasSuffix ? math::Min(left, CellGap + suffixSize.x) : 0.0f;
    const auto used = ArrangeTitle(row, x, left - reserved);
    if (!used) {
        return Result<void>::Failure(used.Error());
    }

    return hasSuffix ? PlaceCell(*suffix_, row, x + used.Value() + CellGap, suffixSize)
                     : Result<void>::Success();
}

Result<float> SkeletonTreeRowView::ArrangeTitle(const ui::Geometry& row, float x,
                                                float width) noexcept {
    const Vec2 size = name_->GetDesiredSize();
    const float used = math::Min(size.x, width);
    const auto placed = PlaceCell(*name_, row, x, {used, size.y});
    return placed ? Result<float>::Success(used) : Result<float>::Failure(placed.Error());
}

} // namespace rocks::editor
