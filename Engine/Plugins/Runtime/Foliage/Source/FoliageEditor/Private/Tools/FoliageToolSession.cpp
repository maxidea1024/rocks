#include "FoliageToolSession.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../FoliageEditorLog.h"
#include "FoliageBrushFinder.h"
#include "FoliageEditPrompter.h"

#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Foliage/Display/FoliageWorldSubsystem.h>
#include <Foliage/FoliageAllocator.h>
#include <FoliageTools/Surface/FoliageSurfaceTracer.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.h>
#include <World/World.h>

namespace rocks {

namespace {

// 하나씩 놓기의 붓은 이보다 작게 그리지 않는다(cm).
constexpr double SmallestSingleBrush = 20.0;

} // namespace

FoliageToolSession::FoliageToolSession(FoliageToolContext::Parts&& parts) noexcept
    : context_(Move(parts)) {
}

FoliageToolSession::~FoliageToolSession() {
    brush_.Cancel();
    lasso_.Cancel();
    gizmo_.Cancel();
}

Result<SharedPtr<FoliageToolSession>>
FoliageToolSession::Make(FoliageToolContext::Parts&& parts) noexcept {
    auto made = SharedPtr<FoliageToolSession>::TryMake(FoliageAllocator(), Move(parts));
    if (made) {
        if (auto listed = made.Value()->context_.types.Refresh(); !listed) {
            return Result<SharedPtr<FoliageToolSession>>::Failure(listed.Error());
        }

        made.Value()->context_.types.Update();
    }

    return made;
}

void FoliageToolSession::SetTool(FoliageToolKind tool) noexcept {
    if (tool != tool_) {
        EndPress();
        gizmo_.Cancel();
        tool_ = tool;
    }
}

bool FoliageToolSession::IsPlacingOne() const noexcept {
    if (brush_.IsActive()) {
        return brush_.IsPlacingOne();
    }

    // Shift로 지울 때는 붓을 쓴다.
    return !input_.isShift &&
           (tool_ == FoliageToolKind::Single ||
            (tool_ == FoliageToolKind::Paint && (context_.values.placesOne || input_.placesOne)));
}

// --- 누름

bool FoliageToolSession::AcceptsControl(bool isControl) const noexcept {
    switch (controlType_) {
    case FoliageEditorControlType::RequireCtrl:
        return isControl;
    case FoliageEditorControlType::RequireNoCtrl:
        return !isControl;
    case FoliageEditorControlType::IgnoreCtrl:
        break;
    }

    return true;
}

bool FoliageToolSession::Press(const Ray<double>& ray, const FoliageToolInput& input) noexcept {
    if (!IsFoliageBrushTool(tool_) || isPressed_ || gizmo_.IsDragging() ||
        !AcceptsControl(input.isControl)) {
        return false;
    }

    ray_ = ray;
    input_ = input;
    if (!FindBrush(ray)) {
        return false;
    }

    // 바로 앞에 더한 타입도 칠한다.
    RefreshTypes();
    // 획을 열지 못해도 누름은 먹는다. 넘기면 화면에서 집어 엉뚱한 까닭을 알린다.
    isPressed_ = true;
    if (tool_ != FoliageToolKind::Lasso) {
        (void)brush_.Begin(tool_, ray, input);
    } else if (lasso_.Begin()) {
        StampLasso();
    }

    return true;
}

void FoliageToolSession::SetHeld(const FoliageToolInput& input) noexcept {
    const float pressure = input_.pressure;
    input_ = input;
    input_.pressure = pressure;
}

void FoliageToolSession::Drag(const Ray<double>& ray, const FoliageToolInput& input) noexcept {
    ray_ = ray;
    input_ = input;
    brush_.Move(ray, input);
}

void FoliageToolSession::StampLasso() noexcept {
    if (lasso_.IsActive()) {
        if (const Optional<FoliageSurfaceHit> hit = FindBrush(ray_); hit) {
            lasso_.Stamp(hit->position, input_.isShift);
        }
    }
}

void FoliageToolSession::EndPress() noexcept {
    if (isPressed_) {
        isPressed_ = false;
        brush_.End();
        lasso_.End();
    }
}

bool FoliageToolSession::Cancel() noexcept {
    if (brush_.IsActive() || lasso_.IsActive()) {
        // 버튼은 아직 눌려 있다. 뗄 때까지 다시 시작하지 않는다.
        brush_.Cancel();
        lasso_.Cancel();
        return true;
    }

    if (gizmo_.IsDragging()) {
        gizmo_.Cancel();
        return true;
    }

    if (isPressed_ || !IsFoliageSelectionTool(tool_) || Selection().IsEmpty()) {
        return false;
    }

    actions_.ClearSelection();
    return true;
}

// --- 집기

void FoliageToolSession::Pick(ObjectHandle component, int32 instance,
                              const FoliageToolInput& input) noexcept {
    if (tool_ == FoliageToolKind::Select) {
        PickPlant(component, instance, input.isControl);
        return;
    }

    if (component.IsNull()) {
        return;
    }

    if (tool_ == FoliageToolKind::Fill) {
        RefreshTypes();
        PickActor(component, instance, input.isShift);
        return;
    }

    // 붓이 면을 찾지 못한 자리에 무언가 보인다. 필터가 받는데 충돌이 없으면 그 때문이다.
    bool isSolid = true;
    (void)context_.world.With<PrimitiveComponent>(
        component,
        [&](PrimitiveComponent& picked) noexcept { isSolid = picked.IsCollisionEnabled(); });
    if (isSolid) {
        return;
    }

    FoliageSurfaceTracer tracer(context_.world);
    auto accepted = tracer.Accepts(component, context_.values.filter);
    if (accepted && accepted.Value() && AcceptsControl(input.isControl)) {
        context_.Notify(FoliageEditNoticeKind::NoCollision);
    }
}

void FoliageToolSession::PickPlant(ObjectHandle component, int32 instance, bool toggles) noexcept {
    const auto* foliage = context_.world.GetSubsystem<FoliageWorldSubsystem>();
    Optional<FoliageInstanceKey> key;
    if (foliage != nullptr && !component.IsNull()) {
        if (const auto place = foliage->FindInstance(component, instance); place) {
            key = FoliageInstanceKey{place->cell, place->block, place->id};
        }
    }

    actions_.Pick(key, toggles);
}

void FoliageToolSession::PickActor(ObjectHandle component, int32 instance,
                                   bool isErasing) noexcept {
    FoliageSurfaceTracer tracer(context_.world);
    auto surface = tracer.Describe({.component = component, .item = instance});
    if (!surface || surface.Value().actor.IsNull()) {
        context_.Notify(FoliageEditNoticeKind::NothingToFill);
        return;
    }

    const ObjectHandle actor = surface.Value().actor;
    if (isErasing) {
        actions_.EraseOn(actor);
        return;
    }

    const Optional<uint64> count = actions_.EstimateFill(actor);
    if (!count) {
        return;
    }

    if (*count <= MaxUnaskedFill) {
        actions_.Fill(actor);
        return;
    }

    // 답하는 사이에 모드를 끌 수 있다.
    context_.prompter.AskFill(
        *count, Delegate<void()>::CreateLambda([weak = WeakFromThis(), actor]() noexcept {
            const SharedPtr<FoliageToolSession> session = weak.Lock();
            // 그사이 Tryout이 시작했으면 버린다.
            if (session && session->context_.CanEditLevel()) {
                session->actions_.Fill(actor);
            }
        }));
}

// --- 되풀이

void FoliageToolSession::RefreshTypes() noexcept {
    if (!isTypeListStale_) {
        return;
    }

    isTypeListStale_ = false;
    if (auto listed = context_.types.Refresh(); !listed) {
        Log::Warning(LogFoliageEditor, "The foliage types could not be listed: {Error}",
                     ErrorCodeName(listed.Error()));
    }
}

void FoliageToolSession::Tick(const FoliageToolInput& input) noexcept {
    RefreshTypes();
    context_.types.Update();
    SetHeld(input);
    if (isPressed_ && controlType_ == FoliageEditorControlType::RequireCtrl && !input.isControl) {
        // Ctrl을 떼면 버튼을 뗀 것과 같다(UE). 버튼을 다시 누를 때까지 칠하지 않는다.
        brush_.End();
        lasso_.End();
    }

    if (isPressed_) {
        brush_.SetHeld(input);
        brush_.Stamp();
        if (brush_.IsActive()) {
            // 누르고 있는 동안에도 팔레트의 수가 는다(UE). 세지 못해도 뗀 뒤에 다시 센다.
            (void)context_.types.RecountPlaced();
        }

        StampLasso();
    }

    actions_.Tick();
    palette_.Tick();
}

void FoliageToolSession::Suspend() noexcept {
    EndPress();
    gizmo_.End();
    actions_.Forget();
    palette_.Forget();
}

bool FoliageToolSession::NeedsTick() const noexcept {
    return isPressed_ || gizmo_.IsDragging() || isTypeListStale_ || actions_.NeedsTick() ||
           palette_.NeedsTick() || context_.types.IsWaiting();
}

bool FoliageToolSession::OnTransactionEvent(editor::TransactionEventKind kind) noexcept {
    bool isApplied = false;
    switch (kind) {
    case editor::TransactionEventKind::UndoApplied:
    case editor::TransactionEventKind::RedoApplied:
        isApplied = true;
        break;
    case editor::TransactionEventKind::Finalized:
    case editor::TransactionEventKind::Canceled:
    case editor::TransactionEventKind::Unrecorded:
        break;
    case editor::TransactionEventKind::Started:
    case editor::TransactionEventKind::HistoryChanged:
    case editor::TransactionEventKind::StepRecorded:
        return false;
    }

    gizmo_.OnFoliageChanged();
    actions_.OnFoliageChanged();
    if (isApplied) {
        // 되돌리기가 고른 것을 정했다. 올가미가 처음 고른 것으로 덮지 않는다.
        lasso_.Forget();
    }

    isTypeListStale_ = true;
    return true;
}

// --- 붓의 자리

Optional<FoliageSurfaceHit> FoliageToolSession::FindBrush(const Ray<double>& ray) const noexcept {
    if (!IsFoliageBrushTool(tool_)) {
        return {};
    }

    auto found = FindFoliageBrush(context_.world, ray, context_.values.filter, brush_.Current());
    return found ? found.Value() : Optional<FoliageSurfaceHit>();
}

double FoliageToolSession::ShownBrushRadius() const noexcept {
    return IsPlacingOne() ? math::Max(SmallestSingleBrush, context_.types.LargestSingleRadius())
                          : static_cast<double>(context_.values.brushSize);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
