#include "AbilityRestoreBoard.h"
#include "AbilityScriptLog.h"
#include "AbilityStateText.h"

#include <Abilities/AbilitySystemComponent.generated.h>
#include <Abilities/AbilitySystemComponent.h>
#include <Abilities/Script/AbilityRestore.generated.h>
#include <Core/Move.h>
#include <Object/Event.h>
#include <Object/ObjectRegistry.h>
#include <World/World.h>

namespace rocks::detail {

namespace {

void WarnRestore(ErrorCode error) noexcept {
    WarnAbilityScript("AbilitySystemComponent", "RestoreState", error);
}

} // namespace

AbilityRestoreBoard::AbilityRestoreBoard(Allocator& allocator) noexcept
    : allocator_(&allocator), waiting_(allocator), finished_(allocator) {
}

Result<void> AbilityRestoreBoard::Read(AbilitySystemComponent& component, StringView text,
                                       Record& record) noexcept {
    auto state = AbilityStateText::Read(component.GetWorld(), text);
    if (!state) {
        return Result<void>::Failure(state.Error());
    }

    record.state = Move(state.Value());
    auto lease = component.PreloadState(record.state);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    record.lease = Move(lease.Value());
    record.restores = true;
    return Result<void>::Success();
}

Result<WeakObjectRef<AbilityRestore>> AbilityRestoreBoard::Start(AbilitySystemComponent& component,
                                                                 StringView text) noexcept {
    using Started = Result<WeakObjectRef<AbilityRestore>>;
    World& world = component.GetWorld();
    // 편집 World는 Step을 부르지 않아 끝을 알릴 수 없다.
    if (closed_ || world.Kind() == WorldKind::Editor) {
        return Started::Failure(ErrorCode::NotReady);
    }

    // Step이 옮길 때는 실패하지 않게 두 목록의 자리를 먼저 잡는다.
    const usize needed = waiting_.Size() + 1;
    if (auto reserved = waiting_.TryEnsureCapacity(needed); !reserved) {
        return Started::Failure(reserved.Error());
    }

    if (auto reserved = finished_.TryEnsureCapacity(finished_.Size() + needed); !reserved) {
        return Started::Failure(reserved.Error());
    }

    auto record = SharedPtr<Record>::TryMake(*allocator_, *allocator_);
    if (!record) {
        return Started::Failure(record.Error());
    }

    auto object =
        world.Objects().NewObject<AbilityRestore>(world.Access(), TypeIdOf<AbilityRestore>());
    if (!object) {
        return Started::Failure(object.Error());
    }

    Record& added = *record.Value();
    added.component = component.Handle();
    added.object = Move(object.Value());
    if (!text.IsEmpty()) {
        const auto read = Read(component, text, added);
        if (!read && read.Error() == ErrorCode::OutOfMemory) {
            return Started::Failure(read.Error());
        }

        if (!read) {
            WarnRestore(read.Error());
        }
    }

    for (const SharedPtr<Record>& earlier : waiting_) {
        if (earlier->component == added.component) {
            // 끝을 알릴 객체만 남긴다. 게임이 멈춘 동안에는 오래 남는다.
            earlier->restores = false;
            earlier->state = AbilitySaveState(*allocator_);
            earlier->lease = AbilityStateLease(*allocator_);
        }
    }

    const ObjectHandle handle = added.object.Handle();
    (void)waiting_.TryPushBack(Move(record.Value()));
    return Started::Success(WeakObjectRef<AbilityRestore>(handle));
}

bool AbilityRestoreBoard::IsHere(World& world, ObjectHandle component) noexcept {
    return !world.IsPendingDestroy(component) &&
           world.With<AbilitySystemComponent>(component, [](AbilitySystemComponent&) noexcept {})
               .IsOk();
}

bool AbilityRestoreBoard::IsWaiting(World& world, const Record& record) noexcept {
    if (!record.restores) {
        return false;
    }

    // 막 만든 컴포넌트는 깨어난 뒤에 수치 묶음이 있다. 사라졌으면 기다리지 않는다.
    const auto constructed = world.With<AbilitySystemComponent>(
        record.component, [](AbilitySystemComponent& component) noexcept {
            return component.GetState() == ComponentState::Constructed;
        });
    return constructed && (constructed.Value() || !record.lease.IsFinished());
}

void AbilityRestoreBoard::Finish(World& world, Record& record) noexcept {
    AbilityRestoreReport report;
    bool succeeded = false;
    if (record.restores && IsHere(world, record.component)) {
        const auto restored = world.With<AbilitySystemComponent>(
            record.component, [&](AbilitySystemComponent& component) noexcept {
                return component.RestoreState(record.state, record.lease);
            });
        if (restored) {
            report = restored.Value();
            succeeded = true;
        } else if (IsHere(world, record.component)) {
            // 복구가 부른 게임 코드가 컴포넌트를 없앤 것은 오류가 아니다.
            WarnRestore(restored.Error());
        }
    }

    const ObjectHandle handle = record.object.Handle();
    (void)world.With<AbilityRestore>(handle, [&](AbilityRestore& object) noexcept {
        object.report_ = report;
        object.succeeded_ = succeeded;
        object.finished_ = true;
        object.finished.Broadcast(EventContext{world.Objects(), world.Access(), handle});
    });
}

void AbilityRestoreBoard::Step(World& world) noexcept {
    // 끝을 들은 스크립트의 단계가 지났다.
    finished_.Clear();
    // 부른 게임 코드가 새로 부른 것은 다음 단계에 한다.
    usize left = waiting_.Size();
    usize index = 0;
    for (; left != 0 && index < waiting_.Size(); --left) {
        const SharedPtr<Record> record = waiting_[index];
        if (IsWaiting(world, *record)) {
            ++index;
            continue;
        }

        (void)waiting_.TryRemoveAt(index);
        Finish(world, *record);
        if (closed_) {
            return;
        }

        (void)finished_.TryPushBack(SharedPtr<Record>(record));
    }
}

void AbilityRestoreBoard::Close() noexcept {
    closed_ = true;
    waiting_.Clear();
    finished_.Clear();
}

} // namespace rocks::detail
