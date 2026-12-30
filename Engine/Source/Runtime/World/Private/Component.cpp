#include "WorldTags.h"

#include <Base/Compiler.h>

#include <Core/Assert.h>
#include <Platform/Fatal.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <World/WorldLog.h>
#include <Core/Diagnostics/Log.h>

namespace rocks {

World& Component::GetWorld() const noexcept {
    if (world_ == nullptr) {
        platform::Fatal("Component::GetWorld called before the component was added to an actor");
    }

    return *world_;
}

WeakObjectRef<Actor> Component::OwnerActor() const noexcept {
    return WeakObjectRef<Actor>(owner_);
}

bool Component::HasAuthority() const noexcept {
    return world_ == nullptr || world_->HasActorAuthority(owner_);
}

ComponentState Component::GetState() const noexcept {
    return state_;
}

Result<void> Component::SetEnabled(bool enabled) noexcept {
    // 실행 중 API는 생성 setter를 지나고(통지 지점 하나) 활성 전환을 바로 한다(Docs/Design/
    // WorldEditing.ko.md 3.1절 2·3항).
    // setter가 대입 뒤 통지에서 실패해도(Busy) 값이 쓰였으면 전환을 하고 그 오류를 돌려준다. 쓰이지
    // 않았으면 편집이 미뤄 둔 전환을 지우지 않는다.
    HoldEditEffect(EditEffect::Enabled);
    auto assigned = AssignEnabled(enabled);
    if (!assigned && enabled_ != enabled) {
        ReleaseEditEffect(EditEffect::Enabled);
        return assigned;
    }

    (void)TakeEditEffect(EditEffect::Enabled);
    if (world_ == nullptr) {
        return assigned;
    }

    auto applied = world_->SetComponentEnabled(Handle(), enabled);
    if (!assigned) {
        return assigned;
    }

    return applied;
}

bool Component::DeferEditEffect(EditEffect effect) noexcept {
    if (ConsumeEditEffectHold(effect)) {
        return false;
    }

    if (world_ != nullptr && (pendingEditEffects_ & EditEffectBit(effect)) == 0) {
        pendingEditEffects_ |= EditEffectBit(effect);
        world_->QueueEditEffect(Handle());
    }

    return true;
}

#if ROCKS_WITH_EDITOR_DATA
Result<void> Component::BeforeEdit(const EditChange&) noexcept {
    if (state_ == ComponentState::PendingDestroy) {
        return Result<void>::Failure(ErrorCode::Destroyed);
    }

    return Result<void>::Success();
}

void Component::AppendEditorSelectionLines(ShapeLineList&) const noexcept {
}

Result<void> Component::SetLabel(StringView label) noexcept {
    if (label.ByteCount() > MaxLabelBytes) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (state_ == ComponentState::PendingDestroy) {
        return Result<void>::Failure(ErrorCode::Destroyed);
    }

    if (label_.View() == label) {
        return Result<void>::Success();
    }

    return label_.TryAssign(label);
}
#endif

#if ROCKS_WITH_EDITOR_DATA
namespace {

bool IsAuthoredEdit(EditOrigin origin) noexcept {
    return origin == EditOrigin::User || origin == EditOrigin::Tool;
}

} // namespace

bool Component::CanEdit(const EditQuery& query) const noexcept {
    return !IsAuthoredEdit(query.origin) || CanEditField(query);
}

Result<void> Component::CollectEditCompanions(EditCompanions& out) const noexcept {
    const EditChange& change = out.Change();
    return IsAuthoredEdit(change.origin) ? AddLinkedFields(change.memberField, out)
                                         : Result<void>::Success();
}

void Component::AfterEdit(const EditChange& change) noexcept {
    if (change.write == EditWriteState::NotWritten || !IsAuthoredEdit(change.origin)) {
        return;
    }

    if (auto settled = SettleEditedField(change.memberField); !settled) {
        Log::Warning(LogWorld, "Component #{Slot} could not settle an edited value ({Error})",
                     Handle().slot, ErrorCodeName(settled.Error()));
    }
}

bool Component::CanEditField(const EditQuery&) const noexcept {
    return true;
}

Result<void> Component::AddLinkedFields(Guid, EditCompanions&) const noexcept {
    return Result<void>::Success();
}

Result<void> Component::SettleEditedField(Guid) noexcept {
    return Result<void>::Success();
}
#endif

void Component::WarnFieldNotify(ErrorCode error) const noexcept {
    Log::Warning(LogWorld, "Component #{Slot} could not notify a field change ({Error})",
                 Handle().slot, ErrorCodeName(error));
}

void Component::OnEnabledAssigned() noexcept {
    DeferEditEffect(EditEffect::Enabled);
    NoteStateChanged();
}

void Component::NoteStateChanged() noexcept {
    if (transformTracking_ != ComponentTransformTracking::None && world_ != nullptr) {
        world_->MarkComponentMoved(Handle());
    }
}

// 복제 설정(Docs/Design/GameNetworking 6.35절).

Result<void> Component::SetReplicated(bool replicated) noexcept {
    if (auto allowed = CheckReplicationChange(); !allowed) {
        return allowed;
    }

    return AssignReplicated(replicated);
}

Result<void> Component::CheckReplicationChange() noexcept {
    if (world_ == nullptr) {
        return Result<void>::Success();
    }

    if (state_ == ComponentState::PendingDestroy) {
        return Result<void>::Failure(ErrorCode::Destroyed);
    }

    return world_->CheckActorReplicationChange(owner_);
}

void Component::OnReplicationAssigned() noexcept {
    const bool added = state_ == ComponentState::Initialized || state_ == ComponentState::Playing;
    if (world_ != nullptr && added) {
        world_->NoticeAnnouncedActor(ActorNoticeKind::ComponentReplicationChanged, owner_,
                                     Handle());
    }
}

void Component::OnTickSettingsAssigned() noexcept {
    DeferEditEffect(EditEffect::Ticks);
}

Result<void> Component::Destroy() noexcept {
    if (world_ == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return world_->DestroyComponent(Handle());
}

void Component::RequestDestroy() noexcept {
    // 이미 파괴 대기(자기 또는 소유 Actor)면 World가 성공을 돌려준다. 사라진 대상도 할 일이 없다.
    const Result<void> requested = Destroy();
    if (requested || requested.Error() == ErrorCode::StaleHandle ||
        requested.Error() == ErrorCode::Destroyed) {
        return;
    }

    Log::Warning(LogWorld, "Component #{Slot} could not be destroyed on request ({Error}, {Code})",
                 Handle().slot, ErrorCodeName(requested.Error()), DiagRequestDestroyFailed);
}

Result<void> Component::SetTickEnabled(bool enabled) noexcept {
    const bool changed = tickEnabled_ != enabled;
    tickEnabled_ = enabled;
    Result<void> applied = Result<void>::Success();
    if (world_ != nullptr) {
        applied = world_->SetComponentTickEnabled(Handle(), enabled);
    }

    // 하위 클래스가 보조 Tick 항목을 함께 켜고 끄는 자리다(15.6절 — UE SetComponentTickEnabled
    // 재정의).
    if (changed) {
        OnTickEnabledChanged(enabled);
    }

    return applied;
}

void Component::DeclareTickFunction(uint8 function) noexcept {
    ROCKS_ASSERT(function < ComponentTickFunctionCount);
    declaredTickFunctions_ = static_cast<uint8>(declaredTickFunctions_ | (1u << function));
}

// 태그(Docs/Design/EngineRuntime 31.4절).

bool Component::HasTag(Name tag) const noexcept {
    return world_tags::Contains(componentTags_.View(), tag);
}

Result<void> Component::AddTag(Name tag) noexcept {
    if (world_ == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (GetState() == ComponentState::PendingDestroy) {
        return Result<void>::Failure(ErrorCode::Destroyed);
    }

    // 제자리에서 바꾸고 같은 통지를 낸다(Docs/Design/WorldEditing.ko.md 3.1절 3항 — CN-D9).
    const usize before = componentTags_.Size();
    if (auto added = world_tags::Add(componentTags_, world_->Objects(), tag); !added) {
        return added;
    }

    return componentTags_.Size() == before ? Result<void>::Success()
                                           : NotifyChanged<&Component::componentTags_>();
}

Result<void> Component::RemoveTag(Name tag) noexcept {
    if (world_ == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (GetState() == ComponentState::PendingDestroy) {
        return Result<void>::Failure(ErrorCode::Destroyed);
    }

    const usize before = componentTags_.Size();
    if (auto removed = world_tags::Remove(componentTags_, tag); !removed) {
        return removed;
    }

    return componentTags_.Size() == before ? Result<void>::Success()
                                           : NotifyChanged<&Component::componentTags_>();
}

Result<void> Component::SetTags(Span<const Name> tags) noexcept {
    if (world_ == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (GetState() == ComponentState::PendingDestroy) {
        return Result<void>::Failure(ErrorCode::Destroyed);
    }

    if (auto set = world_tags::Set(componentTags_, world_->Objects(), tags); !set) {
        return set;
    }

    return NotifyChanged<&Component::componentTags_>();
}

} // namespace rocks
