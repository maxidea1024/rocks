#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphCurveRow.h"

#include "../../EditorAnimationLog.h"
#include "AnimationGraphCurve.h"
#include "AnimationGraphCurveList.h"

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Localization/Text.h>
#include <ToolElements/Filtering/WordHighlight.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/FontStyle.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace animation_graph_curve_row {

constexpr TextLiteral MorphTargetToolTip =
    Loc("AnimationGraphEditor.Curves.Type.MorphTarget", "Morph Target");
constexpr TextLiteral MaterialToolTip =
    Loc("AnimationGraphEditor.Curves.Type.Material", "Material");
constexpr TextLiteral WeightToolTip = Loc("AnimationGraphEditor.Curves.WeightToolTip",
                                          "The weight of this curve. Changing it turns Override "
                                          "on.");
constexpr TextLiteral OverrideToolTip =
    Loc("AnimationGraphEditor.Curves.OverrideToolTip",
        "Whether this window sets the weight of the curve instead of the animation. The asset is "
        "not changed.");

// 메시 편집기의 커브 표와 같은 아이콘이다.
constexpr ui::VectorImageKey MorphTargetImage =
    ui::VectorImageKey::FromPath("MeshEditor/CurveMorphTarget");
constexpr ui::VectorImageKey MaterialImage =
    ui::VectorImageKey::FromPath("MeshEditor/CurveMaterial");

constexpr float CellGap = 4.0f;
// 값 칸은 행의 위아래를 이만큼 남긴다.
constexpr float WeightInset = 1.0f;

Result<void> PlaceCell(ui::Element& child, const ui::Geometry& row, float x, Vec2 size) noexcept {
    return child.ArrangeIfNeeded(
        row.MakeChild(size, {1, 0, 0, 1, x, (row.size.y - size.y) * 0.5f}, {}, {}));
}

} // namespace animation_graph_curve_row

AnimationGraphCurveRow::AnimationGraphCurveRow(Allocator& allocator,
                                               AnimationGraphCurveList& list) noexcept
    : ui::Element(allocator), allocator_(allocator), list_(list) {
}

AnimationGraphCurveRow::~AnimationGraphCurveRow() noexcept {
    if (weight_) {
        weight_->SetOnDragBegin({});
        weight_->SetOnDragEnd({});
        weight_->SetOnDragCanceled({});
        weight_->SetOnChanged({});
        weight_->SetOnCommitted({});
    }

    if (override_) {
        override_->SetOnChanged({});
    }
}

// --- 칸 만들기 ---

Result<void> AnimationGraphCurveRow::Initialize() noexcept {
    using namespace animation_graph_curve_row;
    if (name_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (auto built = BuildName(); !built) {
        return built;
    }

    auto morphTarget = MakeIcon(MorphTargetImage, MorphTargetToolTip);
    if (!morphTarget) {
        return Result<void>::Failure(morphTarget.Error());
    }

    auto material = MakeIcon(MaterialImage, MaterialToolTip);
    if (!material) {
        return Result<void>::Failure(material.Error());
    }

    morphTarget_ = Move(morphTarget.Value());
    material_ = Move(material.Value());
    Result<void> built = BuildWeight();
    return built ? BuildOverride() : Move(built);
}

Result<void> AnimationGraphCurveRow::BuildName() noexcept {
    auto name = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    Result<void> ready =
        ui::EnableEllipsis(*name.Value(), allocator_, list_.Shaper(), ui::NormalFontSize);
    ready = ready ? TryAddChild(name.Value()) : Move(ready);
    if (ready) {
        name_ = Move(name.Value());
    }

    return ready;
}

Result<SharedPtr<ui::Frame>> AnimationGraphCurveRow::MakeIcon(ui::VectorImageKey image,
                                                              const TextLiteral& toolTip) noexcept {
    using Made = Result<SharedPtr<ui::Frame>>;
    auto icon = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    if (!icon) {
        return Made::Failure(icon.Error());
    }

    icon.Value()->SetDesiredSize(ui::icons::Icon16);
    Result<void> ready = icon.Value()->SetStyleBrush(
        ui::StyleBrush::Svg(image, ui::icons::Icon16, ui::ThemeSlot::Foreground));
    ready = ready ? ui::SetTextToolTip(*icon.Value(), allocator_, list_.Shaper(), Text(toolTip))
                  : Move(ready);
    ready = ready ? TryAddChild(icon.Value()) : Move(ready);
    return ready ? Made::Success(Move(icon.Value())) : Made::Failure(ready.Error());
}

Result<void> AnimationGraphCurveRow::BuildWeight() noexcept {
    using namespace animation_graph_curve_row;
    auto weight = SharedPtr<ui::SpinBox>::TryMake(allocator_, allocator_, list_.Shaper(),
                                                  list_.PlatformServices());
    if (!weight) {
        return Result<void>::Failure(weight.Error());
    }

    ui::SpinBox& spin = *weight.Value();
    Result<void> ready = spin.Initialize(ui::NormalFontSize);
    ready = ready ? spin.SetNumericKind(ui::NumericKind::Float) : Move(ready);
    ready = ready ? ui::SetTextToolTip(spin, allocator_, list_.Shaper(), Text(WeightToolTip))
                  : Move(ready);
    ready = ready ? TryAddChild(weight.Value()) : Move(ready);
    if (!ready) {
        return ready;
    }

    spin.SetOnDragBegin(
        Delegate<void()>::CreateRaw(this, &AnimationGraphCurveRow::HandleDragBegin));
    spin.SetOnDragCanceled(
        Delegate<void()>::CreateLambda([this]() noexcept { isCanceled_ = true; }));
    // 끄는 동안 미룬 값을 이제 보인다.
    spin.SetOnDragEnd(Delegate<void(double)>::CreateLambda([this](double) noexcept { Resync(); }));
    spin.SetOnChanged(
        Delegate<void(double)>::CreateRaw(this, &AnimationGraphCurveRow::HandleChanged));
    spin.SetOnCommitted(Delegate<void(double, ui::SpinCommitReason)>::CreateRaw(
        this, &AnimationGraphCurveRow::HandleCommitted));
    weight_ = Move(weight.Value());
    return ready;
}

Result<void> AnimationGraphCurveRow::BuildOverride() noexcept {
    using namespace animation_graph_curve_row;
    auto box = SharedPtr<ui::CheckBox>::TryMake(allocator_, allocator_);
    if (!box) {
        return Result<void>::Failure(box.Error());
    }

    Result<void> ready =
        ui::SetTextToolTip(*box.Value(), allocator_, list_.Shaper(), Text(OverrideToolTip));
    ready = ready ? TryAddChild(box.Value()) : Move(ready);
    if (ready) {
        box.Value()->SetOnChanged(
            Delegate<void(ui::CheckState)>::CreateLambda([this](ui::CheckState state) noexcept {
                list_.SetOverridden(curve_, state == ui::CheckState::Checked);
                Resync();
            }));
        override_ = Move(box.Value());
    }

    return ready;
}

// --- 보이기 ---

Result<void> AnimationGraphCurveRow::Bind(ui::TableItem item) noexcept {
    const AnimationGraphCurve* const curve = list_.CurveOf(item.key);
    if (!override_ || curve == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    item_ = item;
    curve_ = curve->name;
    morphTarget_->SetVisibility(curve->isMorphTarget ? ui::Visibility::Visible
                                                     : ui::Visibility::Collapsed);
    material_->SetVisibility(curve->isMaterial ? ui::Visibility::Visible
                                               : ui::Visibility::Collapsed);
    Result<void> shown = SyncValue();
    InvalidateLayout();
    return shown;
}

Result<void> AnimationGraphCurveRow::SyncValue() noexcept {
    const AnimationGraphCurve* const curve = list_.CurveOf(item_.key);
    if (!override_ || curve == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const bool canOverride = list_.CanOverride();
    weight_->SetEnabled(canOverride);
    override_->SetEnabled(canOverride);
    Result<void> shown = ShowName(*curve);
    if (shown) {
        shown = override_->SetState(curve->isOverridden ? ui::CheckState::Checked
                                                        : ui::CheckState::Unchecked);
    }

    return shown && !isDragging_ && !weight_->IsDragging() && !weight_->IsEditing()
               ? ShowWeight(*curve)
               : Move(shown);
}

Result<void> AnimationGraphCurveRow::ShowName(const AnimationGraphCurve& curve) noexcept {
    // 내는 커브는 굵다(UE). 글과 글꼴이 그대로면 레이블이 다시 셰이핑하지 않는다.
    Result<void> shown =
        name_->BindText(Text::FromValue(curve.text.View()), list_.Shaper(),
                        {.typeface = curve.isActive ? ui::Typeface::Bold : ui::Typeface::Regular,
                         .size = ui::NormalFontSize});
    if (!shown) {
        return shown;
    }

    Array<String> words(allocator_);
    if (!list_.SearchText().IsEmpty()) {
        String word(allocator_);
        shown = word.TryAssign(list_.SearchText());
        shown = shown ? words.TryPushBack(Move(word)) : Move(shown);
    }

    const Array<String>& searched = words;
    return shown ? ui::HighlightWords(*name_, allocator_, searched.View()) : Move(shown);
}

Result<void> AnimationGraphCurveRow::ShowWeight(const AnimationGraphCurve& curve) noexcept {
    weightCurve_ = curve.name;
    shownWeight_ = curve.value;
    Result<void> shown = weight_->SetSliderRange(curve.low, curve.high);
    return shown ? weight_->SetValue(curve.value) : Move(shown);
}

void AnimationGraphCurveRow::Resync() noexcept {
    // 걸러져 사라진 줄은 목록이 곧 거둔다.
    if (list_.CurveOf(item_.key) == nullptr) {
        return;
    }

    if (auto shown = SyncValue(); !shown) {
        Log::Warning(LogEditorAnimation, "A curve row could not be shown ({Error})",
                     ErrorCodeName(shown.Error()));
    }
}

// --- 값 바꾸기 ---

void AnimationGraphCurveRow::HandleDragBegin() noexcept {
    isDragging_ = true;
    isCanceled_ = false;
    // 치는 동안 휠로 바꾼 것은 그대로 두고 끌기부터 다시 센다.
    isWheeled_ = false;
    list_.BeginWeight(weightCurve_);
}

void AnimationGraphCurveRow::HandleChanged(double value) noexcept {
    const float weight = static_cast<float>(value);
    if (isDragging_) {
        list_.ChangeWeight(weight);
        return;
    }

    // 확정은 HandleCommitted가 이미 썼다. 남은 것은 글을 치는 동안의 휠이다.
    if (!weight_->IsEditing() || (!isWheeled_ && weight == shownWeight_)) {
        return;
    }

    if (!isWheeled_) {
        isWheeled_ = true;
        list_.BeginWeight(weightCurve_);
    }

    if (weight != shownWeight_) {
        list_.ChangeWeight(weight);
        return;
    }

    // 앞의 값으로 돌아왔다(Esc). 바꾸지 않은 것과 같다.
    isWheeled_ = false;
    list_.RevertWeight();
    list_.EndWeight();
}

void AnimationGraphCurveRow::HandleCommitted(double value, ui::SpinCommitReason reason) noexcept {
    const float weight = static_cast<float>(value);
    if (isDragging_) {
        if (isCanceled_) {
            list_.RevertWeight();
        } else {
            list_.ChangeWeight(weight);
        }

        // 끄는 중의 화살표 키면 끌기는 이어진다.
        if (reason == ui::SpinCommitReason::Spin) {
            isDragging_ = false;
            list_.EndWeight();
        }

        return;
    }

    const bool isSame = weight == shownWeight_;
    if (reason == ui::SpinCommitReason::FocusLost && isSame) {
        // 칸을 지나가기만 했거나 글을 앞의 값으로 고치고 나갔다. Override를 켜지 않는다.
        if (isWheeled_) {
            list_.RevertWeight();
        }

        // 치는 동안 재생이 바꾼 값을 보인다.
        Resync();
    } else {
        if (!isWheeled_) {
            list_.BeginWeight(weightCurve_);
        }

        list_.ChangeWeight(weight);
        shownWeight_ = weight;
    }

    isWheeled_ = false;
    list_.EndWeight();
}

// --- 부품과 배치 ---

ui::TextLabel* AnimationGraphCurveRow::NameLabel() const noexcept {
    return name_.Get();
}

ui::Frame* AnimationGraphCurveRow::MorphTargetIcon() const noexcept {
    return morphTarget_.Get();
}

ui::Frame* AnimationGraphCurveRow::MaterialIcon() const noexcept {
    return material_.Get();
}

ui::SpinBox* AnimationGraphCurveRow::Weight() const noexcept {
    return weight_.Get();
}

ui::CheckBox* AnimationGraphCurveRow::Override() const noexcept {
    return override_.Get();
}

Vec2 AnimationGraphCurveRow::ComputeDesiredSize(float) const noexcept {
    return {0, AnimationGraphCurveRowHeight};
}

Result<void> AnimationGraphCurveRow::Arrange(const ui::Geometry& geometry) noexcept {
    using namespace animation_graph_curve_row;
    SetGeometry(geometry);
    if (!override_ || list_.Header() == nullptr) {
        return Result<void>::Success();
    }

    const ui::HeaderRow& header = *list_.Header();
    const ui::HeaderColumnLayout nameColumn = header.ColumnLayout(AnimationGraphCurveNameColumn);
    const Vec2 name = name_->GetDesiredSize();
    const float nameWidth = math::Max(0.0f, nameColumn.width - CellGap * 2.0f);
    Result<void> placed =
        PlaceCell(*name_, geometry, nameColumn.x + CellGap, {math::Min(name.x, nameWidth), name.y});
    float x = header.ColumnLayout(AnimationGraphCurveTypeColumn).x + CellGap;
    ui::Frame* const icons[] = {morphTarget_.Get(), material_.Get()};
    for (ui::Frame* const icon : icons) {
        if (placed && icon->GetVisibility() != ui::Visibility::Collapsed) {
            placed = PlaceCell(*icon, geometry, x, icon->GetDesiredSize());
            x += icon->GetDesiredSize().x + CellGap;
        }
    }

    if (placed) {
        const ui::HeaderColumnLayout column = header.ColumnLayout(AnimationGraphCurveWeightColumn);
        placed = PlaceCell(*weight_, geometry, column.x + CellGap,
                           {math::Max(0.0f, column.width - CellGap * 2.0f),
                            math::Max(0.0f, geometry.size.y - WeightInset * 2.0f)});
    }

    if (placed) {
        const ui::HeaderColumnLayout column =
            header.ColumnLayout(AnimationGraphCurveOverrideColumn);
        placed = PlaceCell(*override_, geometry, column.x + CellGap, override_->GetDesiredSize());
    }

    return placed;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
