#include "SkeletonBlendCell.h"

#include "../EditorMeshLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace skeleton_blend_cell_file {

namespace {

// UE FSkeletonTreeBoneItem의 값이다.
constexpr double ScaleDelta = 0.01;
constexpr double WeightSliderMin = 1.0;
constexpr double WeightSliderMax = 10.0;
constexpr double TimeSliderMin = 0.0;
constexpr double TimeSliderMax = 1.0;

void WarnCell(const Result<void>& shown) noexcept {
    if (!shown) {
        Log::Warning(LogEditorMesh, "A blend profile value could not be shown: {Error}",
                     ErrorCodeName(shown.Error()));
    }
}

} // namespace

} // namespace skeleton_blend_cell_file

using namespace skeleton_blend_cell_file;

SkeletonBlendCell::SkeletonBlendCell(Allocator& allocator) noexcept
    : Element(allocator), allocator_(allocator) {
}

SkeletonBlendCell::~SkeletonBlendCell() noexcept {
    if (box_) {
        box_->SetOnDragEnd({});
        box_->SetOnDragCanceled({});
        box_->SetOnCommitted({});
    }
}

Result<void> SkeletonBlendCell::Initialize(Args&& args) noexcept {
    if (box_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!args.shaper || !args.onCommitted.IsBound()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto box = SharedPtr<ui::SpinBox>::TryMake(allocator_, allocator_, args.shaper, args.platform);
    if (!box) {
        return Result<void>::Failure(box.Error());
    }

    ui::SpinBox& spin = *box.Value();
    auto ready = spin.Initialize(ui::NormalFontSize);
    if (ready) {
        ready = spin.SetNumericKind(ui::NumericKind::Float);
    }

    if (ready) {
        ready = spin.SetValueRange(0.0, {});
    }

    if (ready) {
        ready = spin.SetDelta(ScaleDelta);
    }

    if (ready) {
        ready = TryAddChild(box.Value());
    }

    if (!ready) {
        return ready;
    }

    spin.SetClearKeyboardFocusOnCommit(true);
    spin.SetOnDragCanceled(Delegate<void()>::CreateLambda([this]() noexcept { canceled_ = true; }));
    spin.SetOnDragEnd(Delegate<void(double)>::CreateLambda([this](double) noexcept {
        canceled_ = false;
        WarnCell(Show());
    }));
    spin.SetOnCommitted(Delegate<void(double, ui::SpinCommitReason)>::CreateRaw(
        this, &SkeletonBlendCell::HandleCommitted));
    args_ = Move(args);
    box_ = Move(box.Value());
    return Result<void>::Success();
}

Result<void> SkeletonBlendCell::Bind(const Shown& shown) noexcept {
    if (!box_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    shown_ = shown;
    box_->SetEnabled(shown.enabled);
    return Show();
}

void SkeletonBlendCell::CancelEditing() noexcept {
    if (!box_ || committing_ || (!box_->IsDragging() && !box_->IsEditing())) {
        return;
    }

    discarding_ = true;
    if (ui::Application* const application = ui::Application::Find(*this); application != nullptr) {
        application->ReleaseInputForSubtree(*box_);
    }

    WarnCell(Show());
}

bool SkeletonBlendCell::IsTyping() const noexcept {
    return box_ && box_->IsEditing();
}

Result<void> SkeletonBlendCell::Show() noexcept {
    if (box_->IsDragging() || box_->IsEditing()) {
        return Result<void>::Success();
    }

    discarding_ = false;
    active_ = shown_;
    const bool weight = active_.mode == BoneBlendProfileMode::WeightFactor;
    auto shown = box_->SetSliderRange(weight ? WeightSliderMin : TimeSliderMin,
                                      weight ? WeightSliderMax : TimeSliderMax);
    return shown ? box_->SetValue(active_.scale) : Move(shown);
}

void SkeletonBlendCell::HandleCommitted(double value, ui::SpinCommitReason reason) noexcept {
    const float scale = static_cast<float>(value);
    if (!canceled_ && !discarding_ && scale != active_.scale) {
        // 쓰는 동안 행이 다시 묶일 수 있다.
        const Shown edited = active_;
        // Enter 뒤에 초점을 놓으면 같은 값이 다시 온다. 거절된 값도 한 번만 알린다.
        active_.scale = scale;
        committing_ = true;
        const bool written = args_.onCommitted.Execute(edited.profile, edited.joint, scale,
                                                       reason == ui::SpinCommitReason::Spin);
        committing_ = false;
        // 다시 묶이기 전에 옛 값이 보이지 않게 한다. 거절된 값은 되돌린다.
        if (written && shown_.profile == edited.profile && shown_.joint == edited.joint) {
            shown_.scale = scale;
        }
    }

    WarnCell(Show());
}

ui::SpinBox* SkeletonBlendCell::Box() const noexcept {
    return box_.Get();
}

Vec2 SkeletonBlendCell::ComputeDesiredSize(float) const noexcept {
    return box_ ? box_->GetDesiredSize() : Vec2{};
}

Result<void> SkeletonBlendCell::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!box_) {
        return Result<void>::Success();
    }

    const float height = math::Min(box_->GetDesiredSize().y, geometry.size.y);
    return box_->ArrangeIfNeeded(geometry.MakeChild(
        {geometry.size.x, height}, {1, 0, 0, 1, 0, (geometry.size.y - height) * 0.5f}, {}, {}));
}

} // namespace rocks::editor
