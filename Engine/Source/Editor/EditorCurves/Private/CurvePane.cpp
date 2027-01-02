#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "CurvePane.h"

#include "EditorCurvesLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Localization/Loc.h>
#include <ToolElements/Curves/CurveSpace.h>
#include <ToolElements/Curves/CurveView.h>
#include <ToolElements/Curves/GradientEditor.h>
#include <ToolElements/Time/TimeFormat.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Menus/MenuAction.h>
#include <UiFramework/Menus/MenuBuilder.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral ActionsHeading = Loc("CurveCell.Actions", "Curve Actions");
constexpr TextLiteral ShowCurvesText = Loc("CurveCell.ShowCurves", "Show Curves");
constexpr TextLiteral ShowCurvesToolTip =
    Loc("CurveCell.ShowCurvesToolTip", "Toggles displaying the curves for linear colors");
constexpr TextLiteral ShowGradientText = Loc("CurveCell.ShowGradient", "Show Gradient");
constexpr TextLiteral ShowGradientToolTip =
    Loc("CurveCell.ShowGradientToolTip", "Toggles displaying the gradient for linear colors");

// UE FCurveStructCustomization의 DesiredSize와 처음 가로 범위, SColorGradientEditor의 높이다.
constexpr float CurvePaneDesiredWidth = 300.0f;
constexpr float CurvePaneViewHeight = 150.0f;
constexpr float CurvePaneGradientHeight = 75.0f;
constexpr Interval<double> InitialTime{0.0, 5.0};
constexpr Interval<double> InitialValue{0.0, 1.0};
// 키에 맞춘 그라데이션이 양쪽에 더하는 시간의 비율이다.
constexpr double GradientMargin = 0.1;

// 모든 성분의 키가 놓인 시간이다. 키가 없으면 비어 있다.
Optional<Interval<double>> KeyTimes(const CurveBinding& binding) noexcept {
    Optional<Interval<double>> times;
    for (usize part = 0; part < binding.Count(); ++part) {
        for (const TangentCurveKey& key : binding.SourceAt(part).curve.Keys()) {
            times =
                times ? times->ExpandedToInclude(key.time) : Interval<double>(key.time, key.time);
        }
    }

    return times;
}

Interval<double> FitGradient(const Optional<Interval<double>>& keys) noexcept {
    if (!keys) {
        return {0.0, 1.0};
    }

    const double length = keys->Size();
    return length > 0.0 ? Interval<double>(keys->min - length * GradientMargin,
                                           keys->max + length * GradientMargin)
                        : Interval<double>(keys->min, keys->min + 1.0);
}

Result<SharedPtr<ui::Element>> MakeFixedBox(Allocator& allocator, float width, float height,
                                            const SharedPtr<ui::Element>& content) noexcept {
    using Box = Result<SharedPtr<ui::Element>>;
    auto box = SharedPtr<ui::SizeBox>::TryMake(allocator, allocator);
    if (!box) {
        return Box::Failure(box.Error());
    }

    auto built = box.Value()->SetHeightOverride(height);
    if (built && width > 0) {
        built = box.Value()->SetWidthOverride(width);
    }

    if (built) {
        built = box.Value()->TryAddChild(content);
    }

    return built ? Box::Success(box.Value()) : Box::Failure(built.Error());
}

} // namespace

CurvePane::CurvePane(Allocator& allocator, SharedPtr<ui::TextShaper> shaper, ui::Platform platform,
                     SharedPtr<CurveBinding> binding) noexcept
    : StackPanel(allocator, ui::StackDirection::Vertical), allocator_(allocator),
      shaper_(Move(shaper)), platform_(platform), binding_(Move(binding)), curves_(allocator) {
}

CurvePane::~CurvePane() noexcept {
    // 창이 두 화면을 더 오래 쥘 수 있어서 이 객체로 오는 길을 모두 끊는다. 끄는 중이면 화면이
    // 취소하고 묶음을 닫는다. 그 알림은 이 화면이 받지 않는다.
    binding_->RemoveOnChanged(changed_);
    if (gradient_) {
        gradient_->SetMenuExtension({});
        // 비우는 것은 실패하지 않는다.
        (void)gradient_->SetSources({});
    }

    if (view_) {
        view_->SetMenuExtension({});
        view_->SetOnViewChanged({});
        for (const ui::CurveId curve : curves_) {
            view_->RemoveCurve(curve);
        }
    }
}

Result<void> CurvePane::Initialize(const Args& args) noexcept {
    if (view_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    isWindow_ = args.isWindow;
    auto built = AddCurveView(args.fontSize);
    if (built && binding_->IsColor()) {
        built = AddGradient(args.fontSize);
    }

    if (!built) {
        return built;
    }

    auto changed = binding_->AddOnChanged(
        CurveBinding::ChangedHandler::CreateLambda([this]() noexcept { Follow(); }));
    if (!changed) {
        return Result<void>::Failure(changed.Error());
    }

    changed_ = changed.Value();
    view_->SetOnViewChanged(
        ui::CurveView::ChangedHandler::CreateLambda([this]() noexcept { ViewChanged(); }));
    const CurvePaneState& state = State();
    if (state.time && state.value) {
        // 보던 범위라 유효하다.
        (void)view_->SetView(*state.time, *state.value);
    }

    ApplyVisibility();
    Follow();
    return Result<void>::Success();
}

Result<void> CurvePane::AddCurveView(float fontSize) noexcept {
    auto view = SharedPtr<ui::CurveView>::TryMake(allocator_, allocator_, shaper_);
    if (!view) {
        return Result<void>::Failure(view.Error());
    }

    auto built = view.Value()->Initialize({.fontSize = fontSize,
                                           .listener = this,
                                           .timeFormat = {.display = ui::TimeDisplay::Number},
                                           .platform = platform_});
    if (built) {
        built = curves_.TryReserve(binding_->Count());
    }

    if (!built) {
        return built;
    }

    // 여기부터는 실패해도 소멸자가 곡선을 뗀다.
    view_ = view.Value();
    for (usize part = 0; part < binding_->Count(); ++part) {
        auto added = view_->AddCurve(binding_->SourceAt(part));
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        // 예약한 자리라 실패하지 않는다.
        (void)curves_.TryPushBack(added.Value());
    }

    if (isWindow_) {
        viewBox_ = view_;
        return TryAddSlot(viewBox_, ui::Fill(1));
    }

    auto box = MakeFixedBox(allocator_, CurvePaneDesiredWidth, CurvePaneViewHeight, view_);
    if (!box) {
        return Result<void>::Failure(box.Error());
    }

    viewBox_ = box.Value();
    return TryAddSlot(viewBox_, ui::Auto);
}

Result<void> CurvePane::AddGradient(float fontSize) noexcept {
    auto gradient =
        SharedPtr<ui::GradientEditor>::TryMake(allocator_, allocator_, shaper_, platform_);
    if (!gradient) {
        return Result<void>::Failure(gradient.Error());
    }

    if (auto made = gradient.Value()->Initialize({.fontSize = fontSize, .listener = this}); !made) {
        return made;
    }

    gradient_ = gradient.Value();
    // 순서는 CurveAsset 채널과 같다(R·G·B·A).
    auto built = gradient_->SetSources({.red = &binding_->SourceAt(0),
                                        .green = &binding_->SourceAt(1),
                                        .blue = &binding_->SourceAt(2),
                                        .alpha = &binding_->SourceAt(3)});
    if (!built) {
        return built;
    }

    auto box = MakeFixedBox(allocator_, isWindow_ ? 0.0f : CurvePaneDesiredWidth,
                            CurvePaneGradientHeight, gradient_);
    if (!box) {
        return Result<void>::Failure(box.Error());
    }

    gradientBox_ = box.Value();
    const auto fill = [this]() noexcept {
        return ui::MenuFill::CreateLambda(
            [this](ui::MenuBuilder& menu) noexcept { return AddMenuEntries(menu); });
    };
    gradient_->SetMenuExtension(fill());
    view_->SetMenuExtension(fill());
    return TryAddSlot(gradientBox_, ui::Auto);
}

CurvePaneState& CurvePane::State() const noexcept {
    return isWindow_ ? binding_->windowState : binding_->cellState;
}

bool CurvePane::ShowsCurveView() const noexcept {
    return isWindow_ || !gradient_ || State().showsCurves;
}

bool CurvePane::ShowsGradient() const noexcept {
    return gradient_ && State().showsGradient;
}

bool CurvePane::CanToggleCurveView() const noexcept {
    return gradient_ && !isWindow_ && (!ShowsCurveView() || ShowsGradient());
}

bool CurvePane::CanToggleGradient() const noexcept {
    return gradient_ && (!ShowsGradient() || ShowsCurveView());
}

void CurvePane::ToggleCurveView() noexcept {
    if (!CanToggleCurveView()) {
        return;
    }

    CurvePaneState& state = State();
    state.showsCurves = !state.showsCurves;
    // 곡선이 꺼지면 키에 다시 맞춘다.
    state.gradientTime.Reset();
    ApplyVisibility();
    ApplyGradientTime();
}

void CurvePane::ToggleGradient() noexcept {
    if (!CanToggleGradient()) {
        return;
    }

    CurvePaneState& state = State();
    state.showsGradient = !state.showsGradient;
    ApplyVisibility();
    ApplyGradientTime();
}

Result<void> CurvePane::AddMenuEntries(ui::MenuBuilder& menu) noexcept {
    menu.BeginSection(ActionsHeading);
    if (!isWindow_) {
        ui::MenuAction curves{};
        curves.execute = Delegate<void()>::CreateLambda([this]() noexcept { ToggleCurveView(); });
        curves.canExecute =
            Delegate<bool()>::CreateLambda([this]() noexcept { return CanToggleCurveView(); });
        curves.isChecked =
            Delegate<bool()>::CreateLambda([this]() noexcept { return ShowsCurveView(); });
        curves.check = ui::MenuCheckKind::Check;
        curves.toolTip = ShowCurvesToolTip;
        menu.AddEntry(ShowCurvesText, Move(curves));
    }

    ui::MenuAction gradient{};
    gradient.execute = Delegate<void()>::CreateLambda([this]() noexcept { ToggleGradient(); });
    gradient.canExecute =
        Delegate<bool()>::CreateLambda([this]() noexcept { return CanToggleGradient(); });
    gradient.isChecked =
        Delegate<bool()>::CreateLambda([this]() noexcept { return ShowsGradient(); });
    gradient.check = ui::MenuCheckKind::Check;
    gradient.toolTip = ShowGradientToolTip;
    menu.AddEntry(ShowGradientText, Move(gradient));
    return Result<void>::Success();
}

void CurvePane::ApplyVisibility() noexcept {
    const auto shown = [](bool visible) noexcept {
        return visible ? ui::Visibility::Visible : ui::Visibility::Collapsed;
    };
    viewBox_->SetVisibility(shown(ShowsCurveView()));
    if (gradientBox_) {
        gradientBox_->SetVisibility(shown(ShowsGradient()));
    }
}

void CurvePane::Follow() noexcept {
    const CurveDisplay display = binding_->Display();
    if (!ShowsCurves(display)) {
        return;
    }

    CurvePaneState& state = State();
    if (state.display != display || state.asset != binding_->Asset()) {
        state.display = display;
        state.asset = binding_->Asset();
        state.gradientTime.Reset();
        ResetRange();
    }

    ApplyGradientTime();
    // 흐림과 읽기 전용은 곡선의 변경 번호를 올리지 않는다.
    view_->InvalidatePaint();
    if (gradient_) {
        gradient_->InvalidatePaint();
    }
}

void CurvePane::ViewChanged() noexcept {
    CurvePaneState& state = State();
    state.time = view_->Space().Time();
    state.value = view_->Space().Value();
    ApplyGradientTime();
}

void CurvePane::ResetRange() noexcept {
    // 고정된 유한 범위라 실패하지 않는다.
    (void)view_->SetView(InitialTime, InitialValue);
    if (!KeyTimes(*binding_)) {
        return;
    }

    // 배치 전이면 첫 배치에서 맞춘다. 그 전에 화면을 버려도 다음 화면이 다시 맞추게 비워 둔다.
    CurvePaneState& state = State();
    state.time.Reset();
    state.value.Reset();
    // 맞춤은 화면이 읽은 키를 쓴다.
    view_->Refresh();
    view_->FitAll();
}

void CurvePane::ApplyGradientTime() noexcept {
    if (!ShowsGradient()) {
        return;
    }

    if (ShowsCurveView()) {
        // 화면의 범위는 늘 유효하다.
        (void)gradient_->SetTimeRange(view_->Space().Time());
        return;
    }

    Optional<Interval<double>>& time = State().gradientTime;
    const Optional<Interval<double>> keys = KeyTimes(*binding_);
    // 고치는 동안에는 막대가 손 밑에서 움직이지 않게 둔다.
    const bool outside = keys && time && (!time->Contains(keys->min) || !time->Contains(keys->max));
    if (!time || (outside && !binding_->IsEditing())) {
        time = FitGradient(keys);
    }

    // 유한한 키에서 만든 범위라 유효하다.
    (void)gradient_->SetTimeRange(*time);
}

ui::PointerReply CurvePane::OnPreviewPointerDown(const ui::PointerEvent& event) noexcept {
    const bool opens = !isWindow_ && event.button == input::MouseButton::Left &&
                       event.clickCount == 2 && binding_->onOpen.IsBound();
    // 고칠 수 있는 정지점을 두 번 누르면 색 고르기가 먼저다.
    const auto picksColor = [this, &event]() noexcept {
        return ShowsGradient() && !binding_->SourceAt(0).IsReadOnly() &&
               gradient_->IsStopAt(event.position);
    };
    if (!opens || picksColor()) {
        return StackPanel::OnPreviewPointerDown(event);
    }

    // 여는 동안 행이 사라져도 이 화면은 이번 입력이 끝날 때까지 산다.
    binding_->onOpen.Execute(*this, event.position);
    return {.handled = true};
}

void CurvePane::BeginEdit(const Text& label) noexcept {
    String title(allocator_);
    if (auto resolved = ResolveDisplayText(label, title); !resolved) {
        // 이름 없이도 편집은 기록한다("Edit {이름}").
        title.Clear();
    }

    // 이미 연 묶음이 있으면 거절된다. 그 묶음을 닫을 몫은 그대로 둔다.
    if (binding_->BeginEdit(title.View())) {
        opened_ = true;
    }
}

void CurvePane::EndEdit(bool applied) noexcept {
    // 다른 화면이 연 묶음은 그 화면이 닫는다.
    if (opened_ || !binding_->IsEditing()) {
        opened_ = false;
        binding_->EndEdit(applied);
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
