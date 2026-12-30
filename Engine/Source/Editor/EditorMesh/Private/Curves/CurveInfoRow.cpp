#include "CurveInfoRow.h"

#include "../EditorMeshLog.h"
#include "CurveInfoList.h"
#include "CurveInfoState.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <SkeletonView/SkeletonNameHighlight.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace curve_info_row_file {

namespace {

constexpr TextLiteral MorphTargetToolTip = Loc("AnimCurves.Type.MorphTarget", "MorphTarget");
constexpr TextLiteral MaterialToolTip = Loc("AnimCurves.Type.Material", "Material");
constexpr TextLiteral BonesToolTip =
    Loc("AnimCurves.BonesToolTip", "The number of bones linked to this curve.");
constexpr TextLiteral MaxLodToolTip =
    Loc("AnimCurves.MaxLodToolTip", "The max LOD this curve is used with.");

constexpr ui::VectorImageKey MorphTargetIcon =
    ui::VectorImageKey::FromPath("MeshEditor/CurveMorphTarget");
constexpr ui::VectorImageKey MaterialIcon =
    ui::VectorImageKey::FromPath("MeshEditor/CurveMaterial");

constexpr float CellGap = 4.0f;
constexpr float FlagGap = 4.0f;

Result<void> PlaceCell(ui::Element& child, const ui::Geometry& row, float x, Vec2 size) noexcept {
    return child.ArrangeIfNeeded(
        row.MakeChild(size, {1, 0, 0, 1, x, (row.size.y - size.y) * 0.5f}, {}, {}));
}

// 열의 왼쪽에 붙이고, 열보다 길면 자른다.
Result<void> PlaceLabel(ui::Element& label, const ui::Geometry& row,
                        const ui::HeaderColumnLayout& column) noexcept {
    const Vec2 size = label.GetDesiredSize();
    const float width = math::Min(size.x, math::Max(0.0f, column.width - CellGap * 2.0f));
    return PlaceCell(label, row, column.x + CellGap, {width, size.y});
}

} // namespace

} // namespace curve_info_row_file

using namespace curve_info_row_file;

CurveInfoRow::CurveInfoRow(Allocator& allocator, CurveInfoList& list) noexcept
    : Element(allocator), allocator_(allocator), list_(list), shownName_(allocator) {
}

CurveInfoRow::~CurveInfoRow() noexcept {
    for (const SharedPtr<ui::CheckBox>& box : flags_) {
        if (box) {
            box->SetOnChanged({});
        }
    }
}

Result<void> CurveInfoRow::Initialize() noexcept {
    if (editor_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto built = BuildFlag(CurveInfoFlag::MorphTarget);
    if (built) {
        built = BuildFlag(CurveInfoFlag::Material);
    }

    if (built) {
        built = BuildCounts();
    }

    return built ? BuildEditor() : Move(built);
}

Result<void> CurveInfoRow::BuildEditor() noexcept {
    auto editor = SharedPtr<ui::InlineEditableText>::TryMake(allocator_, allocator_, list_.Shaper(),
                                                             list_.PlatformServices());
    if (!editor) {
        return Result<void>::Failure(editor.Error());
    }

    // 여럿을 골랐을 때 다시 누르는 것은 하나로 좁히는 것이지 이름 바꾸기가 아니다.
    auto ready = editor.Value()->Initialize(
        {.fontSize = ui::NormalFontSize,
         .isSelected = Delegate<bool()>::CreateLambda(
             [this]() noexcept { return list_.IsOnlySelected(curve_); }),
         .onVerifyTextChanged = Delegate<bool(StringView, Text&)>::CreateLambda(
             [this](StringView text, Text& error) noexcept {
                 error = list_.Edits().NameProblem(curve_, text);
                 return error.IsEmpty();
             }),
         .onTextCommitted = Delegate<void(StringView, ui::TextCommitReason)>::CreateLambda(
             [this](StringView text, ui::TextCommitReason reason) noexcept {
                 HandleCommitted(text, reason == ui::TextCommitReason::Cleared);
             })});
    if (ready) {
        ready = TryAddChild(editor.Value());
    }

    if (ready) {
        editor_ = Move(editor.Value());
        editor_->SetClipping(ui::ElementClipping::OnDemand);
    }

    return ready;
}

Result<void> CurveInfoRow::BuildFlag(CurveInfoFlag flag) noexcept {
    auto box = SharedPtr<ui::CheckBox>::TryMake(allocator_, allocator_);
    auto icon = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    if (!box || !icon) {
        return Result<void>::Failure(!box ? box.Error() : icon.Error());
    }

    icon.Value()->SetDesiredSize(ui::icons::Icon16);
    icon.Value()->SetVisibility(ui::Visibility::HitTestInvisible);
    auto ready = box.Value()->SetThemeCheckBoxStyle(ui::TransparentCheckBoxStyleName,
                                                    ui::DefaultTransparentCheckBoxStyle);
    if (ready) {
        ready = box.Value()->TryAddChild(icon.Value());
    }

    if (ready) {
        ready = ui::SetTextToolTip(
            *box.Value(), allocator_, list_.Shaper(),
            Text(flag == CurveInfoFlag::MorphTarget ? MorphTargetToolTip : MaterialToolTip));
    }

    if (ready) {
        ready = TryAddChild(box.Value());
    }

    if (ready) {
        box.Value()->SetOnChanged(Delegate<void(ui::CheckState)>::CreateLambda(
            [this, flag](ui::CheckState state) noexcept { HandleFlag(flag, state); }));
        flags_[static_cast<usize>(flag)] = Move(box.Value());
        flagIcons_[static_cast<usize>(flag)] = Move(icon.Value());
    }

    return ready;
}

Result<void> CurveInfoRow::BuildCounts() noexcept {
    auto bones = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    auto maxLod = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    if (!bones || !maxLod) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    bones.Value()->SetClipping(ui::ElementClipping::OnDemand);
    maxLod.Value()->SetClipping(ui::ElementClipping::OnDemand);
    auto ready = ui::SetTextToolTip(*bones.Value(), allocator_, list_.Shaper(), Text(BonesToolTip));
    if (ready) {
        ready =
            ui::SetTextToolTip(*maxLod.Value(), allocator_, list_.Shaper(), Text(MaxLodToolTip));
    }

    if (ready) {
        ready = TryAddChild(bones.Value());
    }

    if (ready) {
        ready = TryAddChild(maxLod.Value());
    }

    if (ready) {
        bones_ = Move(bones.Value());
        maxLod_ = Move(maxLod.Value());
    }

    return ready;
}

Result<void> CurveInfoRow::Bind(ui::TableItem item) noexcept {
    const CurveInfoItem* const curve = list_.ItemOf(item.key);
    if (!editor_ || curve == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (curve_ != curve->info.name) {
        CancelEditing();
    }

    item_ = item;
    curve_ = curve->info.name;
    auto bound = BindName(*curve);
    if (bound) {
        bound = ShowFlag(CurveInfoFlag::MorphTarget, curve->info.isMorphTarget);
    }

    if (bound) {
        bound = ShowFlag(CurveInfoFlag::Material, curve->info.isMaterial);
    }

    if (bound) {
        bound = ui::BindPlainLabel(
            *bones_, list_.Shaper(),
            Text::Integer(static_cast<int64>(curve->info.linkedBones.Size())), ui::NormalFontSize);
    }

    if (bound) {
        bound = ui::BindPlainLabel(*maxLod_, list_.Shaper(), Text::Integer(curve->info.maxLod),
                                   ui::NormalFontSize);
    }

    InvalidateLayout();
    return bound;
}

Result<void> CurveInfoRow::BindName(const CurveInfoItem& curve) noexcept {
    editor_->SetReadOnly(!list_.Edits().CanEdit());
    if (editor_->IsInEditMode()) {
        return Result<void>::Success();
    }

    auto bound = shownName_.TryAssign(curve.text.View());
    if (bound) {
        bound = editor_->SetText(curve.text.View());
    }

    if (bound) {
        bound = HighlightSkeletonName(allocator_, *editor_->Label(), curve.text.View(),
                                      curve.text.View(), list_.SearchText());
    }

    // 좁은 열에서 잘린 이름도 읽을 수 있다.
    return bound ? ui::SetTextToolTip(*editor_, allocator_, list_.Shaper(),
                                      Text::FromValue(curve.text.View()))
                 : Move(bound);
}

Result<void> CurveInfoRow::ShowFlag(CurveInfoFlag flag, bool set) noexcept {
    const usize index = static_cast<usize>(flag);
    flags_[index]->SetEnabled(list_.Edits().CanEdit());
    if (auto shown =
            flags_[index]->SetState(set ? ui::CheckState::Checked : ui::CheckState::Unchecked);
        !shown) {
        return shown;
    }

    // 켜진 표시는 줄의 글자색이다. 강조색은 고른 줄의 바탕에 묻힌다. 꺼진 표시는 자리만 알아볼
    // 만큼 흐리다.
    const ui::VectorImageKey icon =
        flag == CurveInfoFlag::MorphTarget ? MorphTargetIcon : MaterialIcon;
    return flagIcons_[index]->SetStyleBrush(
        set ? ui::StyleBrush::SvgForeground(icon, ui::icons::Icon16)
            : ui::StyleBrush::Svg(icon, ui::icons::Icon16, ui::ThemeSlot::White25));
}

// ---- 고치기 ----

void CurveInfoRow::HandleCommitted(StringView text, bool canceled) noexcept {
    if (item_.key == 0) {
        return;
    }

    // 취소는 원래 글로 온다.
    if (!canceled && text != shownName_.View()) {
        // 실패는 편집이 알린다.
        list_.Rename(curve_, text);
    }

    if (!list_.IsRefreshPending()) {
        // 거절된 글을 되돌린다.
        if (auto shown = Bind(item_); !shown) {
            Log::Warning(LogEditorMesh, "A curve row could not be shown: {Error}",
                         ErrorCodeName(shown.Error()));
        }
    }
}

void CurveInfoRow::HandleFlag(CurveInfoFlag flag, ui::CheckState state) noexcept {
    // 실패는 편집이 알린다. 체크는 이미 바뀌었으므로 에셋의 값으로 되돌린다.
    (void)list_.Edits().SetFlag(curve_, flag, state == ui::CheckState::Checked);
    const CurveInfoItem* const curve = list_.State().Find(curve_);
    if (curve == nullptr) {
        return;
    }

    const bool set =
        flag == CurveInfoFlag::MorphTarget ? curve->info.isMorphTarget : curve->info.isMaterial;
    if (auto shown = ShowFlag(flag, set); !shown) {
        Log::Warning(LogEditorMesh, "A curve type could not be shown: {Error}",
                     ErrorCodeName(shown.Error()));
    }
}

void CurveInfoRow::CancelEditing() noexcept {
    if (editor_) {
        editor_->CancelPendingEnter();
        editor_->CancelEditMode();
    }
}

// ---- 부품과 배치 ----

ui::InlineEditableText* CurveInfoRow::Editor() const noexcept {
    return editor_.Get();
}

ui::CheckBox* CurveInfoRow::FlagBox(CurveInfoFlag flag) const noexcept {
    return flags_[static_cast<usize>(flag)].Get();
}

ui::TextLabel* CurveInfoRow::Bones() const noexcept {
    return bones_.Get();
}

ui::TextLabel* CurveInfoRow::MaxLod() const noexcept {
    return maxLod_.Get();
}

Vec2 CurveInfoRow::ComputeDesiredSize(float) const noexcept {
    return {0, CurveInfoRowHeight};
}

Result<void> CurveInfoRow::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!editor_ || list_.Header() == nullptr) {
        return Result<void>::Success();
    }

    const ui::HeaderRow& header = *list_.Header();
    const ui::HeaderColumnLayout name = header.ColumnLayout(CurveInfoNameColumn);
    float width = math::Max(0.0f, name.width - CellGap * 2.0f);
    // 고치는 동안에는 상자가 자리를 다 쓴다.
    if (!editor_->IsInEditMode()) {
        width = math::Min(width, editor_->GetDesiredSize().x);
    }

    auto placed = PlaceCell(*editor_, geometry, name.x + CellGap, {width, geometry.size.y});
    float x = header.ColumnLayout(CurveInfoTypeColumn).x + CellGap;
    for (const SharedPtr<ui::CheckBox>& box : flags_) {
        if (placed) {
            placed = PlaceCell(*box, geometry, x, box->GetDesiredSize());
            x += box->GetDesiredSize().x + FlagGap;
        }
    }

    if (placed) {
        placed = PlaceLabel(*bones_, geometry, header.ColumnLayout(CurveInfoBonesColumn));
    }

    if (placed) {
        placed = PlaceLabel(*maxLod_, geometry, header.ColumnLayout(CurveInfoMaxLodColumn));
    }

    return placed;
}

} // namespace rocks::editor
