// Sparks 능력이 때, 입력, 몸의 일을 기다리는 함수다(Docs/Design/Abilities 9.5절).
#include "AbilityScriptValues.h"
#include "AbilityScriptWaits.h"

#include <Abilities/AbilitiesLog.h>
#include <Abilities/Ability.h>
#include <Abilities/Script/AbilityConfirmWait.generated.h>
#include <Abilities/Script/AbilityConfirmWait.h>
#include <Abilities/Script/AbilityInputWait.generated.h>
#include <Abilities/Script/AbilityInputWait.h>
#include <Abilities/Script/AbilityMoveWait.generated.h>
#include <Abilities/Script/AbilityMoveWait.h>
#include <Abilities/Script/AbilityMovementWait.generated.h>
#include <Abilities/Script/AbilityMovementWait.h>
#include <Abilities/Script/AbilityRepeatWait.generated.h>
#include <Abilities/Script/AbilityRepeatWait.h>
#include <Abilities/Script/AbilityStateWait.generated.h>
#include <Abilities/Script/AbilityStateWait.h>
#include <Abilities/Script/AbilityTargetsWait.generated.h>
#include <Abilities/Script/AbilityTargetsWait.h>
#include <Abilities/Script/AbilityTouchWait.generated.h>
#include <Abilities/Script/AbilityTouchWait.h>
#include <Abilities/Script/AbilityWait.generated.h>
#include <Abilities/Tasks/AbilityStateTask.h>
#include <Abilities/Tasks/MoveToLocationTask.h>
#include <Abilities/Tasks/RepeatTask.h>
#include <Abilities/Tasks/WaitConfirmTask.h>
#include <Abilities/Tasks/WaitDelayTask.h>
#include <Abilities/Tasks/WaitInputTask.h>
#include <Abilities/Tasks/WaitMovementModeTask.h>
#include <Abilities/Tasks/WaitTargetsTask.h>
#include <Abilities/Tasks/WaitTouchTask.h>
#include <Abilities/Tasks/WaitVelocityTask.h>
#include <AssetRuntime/AssetManager.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Text/NamePool.h>
#include <CurveAssets/CurveAsset.generated.h>
#include <EngineAssets/FindAssetManager.h>
#include <Object/ObjectAccessContext.h>
#include <World/World.h>

namespace rocks {

namespace {

using Waits = detail::AbilityScriptWaits;
using Values = detail::AbilityScriptValues;

WeakObjectRef<AbilityInputWait> WaitInput(Ability& ability, StringView function,
                                          WaitInputTask::Until until) noexcept {
    return Waits::Begin<AbilityInputWait>(
        ability, function, true, [&](Ability& owner, const Waits::Ref& ref) noexcept {
            return WaitInputTask::Start(owner, until, Waits::HearInto<AbilityInputWait>(ref));
        });
}

WeakObjectRef<AbilityConfirmWait> WaitAnswer(Ability& ability, StringView function,
                                             bool cancelOnly) noexcept {
    return Waits::Begin<AbilityConfirmWait>(
        ability, function, true, [&](Ability& owner, const Waits::Ref& ref) noexcept {
            return WaitConfirmTask::Start(owner, {.cancelOnly = cancelOnly},
                                          Waits::HearInto<AbilityConfirmWait>(ref));
        });
}

WeakObjectRef<AbilityTouchWait> WaitTouch(Ability& ability, StringView function,
                                          WaitTouchTask::When when,
                                          const WeakObjectRef<PrimitiveComponent>& component,
                                          const AbilityTargetFilter& filter, bool once) noexcept {
    return Waits::Begin<AbilityTouchWait>(
        ability, function, once, [&](Ability& owner, const Waits::Ref& ref) noexcept {
            const WaitTouchTask::Options options{
                .when = when, .component = component.Handle(), .filter = filter, .once = once};
            return WaitTouchTask::Start(
                owner, options,
                Waits::HearAs<AbilityTouchWait>(ref, [](World&, const HitResult& hit) noexcept {
                    return Result<TraceHit>::Success(Values::FromHit(hit));
                }));
        });
}

WeakObjectRef<AbilityMovementWait> WaitMode(Ability& ability, StringView function,
                                            const WaitMovementModeTask::Options& options) noexcept {
    return Waits::Begin<AbilityMovementWait>(
        ability, function, options.once, [&](Ability& owner, const Waits::Ref& ref) noexcept {
            return WaitMovementModeTask::Start(owner, options,
                                               Waits::HearInto<AbilityMovementWait>(ref));
        });
}

WeakObjectRef<AbilityTargetsWait> WaitChoice(Ability& ability, StringView function,
                                             const WaitTargetsTask::Options& options) noexcept {
    // task의 함수는 답과 대상을 따로 받는다.
    struct Told {
        TargetAnswer answer;
        const AbilityTargetData& targets;
    };
    using Heard = detail::AbilityTargetsHeard;
    return Waits::Begin<AbilityTargetsWait>(
        ability, function, options.once, [&](Ability& owner, const Waits::Ref& ref) noexcept {
            const auto hear =
                Waits::HearAs<AbilityTargetsWait>(ref, [](World&, const Told& told) noexcept {
                    Heard heard;
                    heard.answer = told.answer;
                    if (told.answer != TargetAnswer::Chosen) {
                        return Result<Heard>::Success(Move(heard));
                    }

                    // 대상을 담지 못해도 골랐다는 답은 남긴다. 그러면 Targets가 null이다.
                    auto copy = told.targets.TryClone();
                    if (copy) {
                        heard.targets.Emplace(Move(copy.Value()));
                    } else {
                        Log::Error(LogAbilities,
                                   "The targets a script chose could not be kept: {Error}",
                                   ErrorCodeName(copy.Error()));
                    }

                    return Result<Heard>::Success(Move(heard));
                });
            return WaitTargetsTask::Start(
                owner, options,
                [hear](TargetAnswer answer, const AbilityTargetData& targets) noexcept {
                    hear(Told{answer, targets});
                });
        });
}

// 읽어 둔 curve의 채널을 베낀다. curve가 null이면 비었다. 오류: 읽지 않은 커브면 NotReady, 하위
// 객체나 MoveToLocationTask가 쓰지 못하는 채널 수면 InvalidArgument, 없는 에셋이면 NotFound, 할당
// 실패.
Result<Array<TangentCurve>> CopyChannels(World& world,
                                         const SoftObjectRef<CurveAsset>& curve) noexcept {
    using Copied = Result<Array<TangentCurve>>;
    Allocator& allocator = world.Objects().ObjectAllocator();
    Array<TangentCurve> channels(allocator);
    if (curve.asset.IsNull()) {
        return Copied::Success(Move(channels));
    }

    if (!curve.objectPath.IsEmpty()) {
        return Copied::Failure(ErrorCode::InvalidArgument);
    }

    AssetManager* const assets = FindAssetManager(world);
    const auto loaded = assets != nullptr ? assets->FindLoadedObject(curve.asset, {})
                                          : Result<ObjectHandle>::Failure(ErrorCode::NotReady);
    if (!loaded) {
        return Copied::Failure(loaded.Error());
    }

    // 부른 곳은 World의 접근 범위 안이다. 에셋의 Registry는 따로 연다.
    ObjectRegistry& registry = assets->Registry();
    const ObjectAccessScope scope(registry.OwnerAccess());
    const auto borrowed = registry.Resolve<CurveAsset>(registry.OwnerAccess(), loaded.Value());
    if (!borrowed) {
        return Copied::Failure(borrowed.Error());
    }

    const auto asset = borrowed.Value().Get();
    if (!asset) {
        return Copied::Failure(asset.Error());
    }

    const usize count = asset.Value()->ChannelCount();
    if (count != 1 && count != MoveToLocationTask::AxisCurveCount) {
        return Copied::Failure(ErrorCode::InvalidArgument);
    }

    for (usize index = 0; index < count; ++index) {
        TangentCurve copy(allocator);
        auto copied = copy.TryCopyFrom(asset.Value()->Channel(index));
        if (copied) {
            copied = channels.TryPushBack(Move(copy));
        }

        if (!copied) {
            return Copied::Failure(copied.Error());
        }
    }

    return Copied::Success(Move(channels));
}

} // namespace

// --- 때 ---

WeakObjectRef<AbilityWait> Ability::ScriptWaitDelay(double seconds) noexcept {
    return Waits::Begin<AbilityWait>(
        *this, "WaitDelay", true, [&](Ability& owner, const Waits::Ref& ref) noexcept {
            return WaitDelayTask::Start(owner, static_cast<float>(seconds),
                                        Waits::HearNothing(ref));
        });
}

WeakObjectRef<AbilityRepeatWait> Ability::ScriptRepeat(double interval, int32 count) noexcept {
    return Waits::Begin<AbilityRepeatWait>(
        *this, "Repeat", false, [&](Ability& owner, const Waits::Ref& ref) noexcept {
            // 0번은 task가 거절한다.
            const RepeatTask::Options options{.interval = static_cast<float>(interval),
                                              .count = count > 0 ? static_cast<uint32>(count) : 0u};
            return RepeatTask::Start(owner, options, Waits::HearInto<AbilityRepeatWait>(ref));
        });
}

// --- 입력과 상태 ---

WeakObjectRef<AbilityInputWait> Ability::ScriptWaitInputPress() noexcept {
    return WaitInput(*this, "WaitInputPress", WaitInputTask::Until::Pressed);
}

WeakObjectRef<AbilityInputWait> Ability::ScriptWaitInputHeld() noexcept {
    return WaitInput(*this, "WaitInputHeld", WaitInputTask::Until::Held);
}

WeakObjectRef<AbilityInputWait> Ability::ScriptWaitInputRelease() noexcept {
    return WaitInput(*this, "WaitInputRelease", WaitInputTask::Until::Released);
}

WeakObjectRef<AbilityConfirmWait> Ability::ScriptWaitConfirm() noexcept {
    return WaitAnswer(*this, "WaitConfirm", false);
}

WeakObjectRef<AbilityConfirmWait> Ability::ScriptWaitCancel() noexcept {
    return WaitAnswer(*this, "WaitCancel", true);
}

WeakObjectRef<AbilityStateWait> Ability::ScriptStartState(StringView state,
                                                          bool endCurrent) noexcept {
    return Waits::Begin<AbilityStateWait>(
        *this, "StartState", true,
        [&](Ability& owner, const Waits::Ref& ref) noexcept -> Result<SharedPtr<AbilityStateTask>> {
            using Started = Result<SharedPtr<AbilityStateTask>>;
            NamePool* const names = world_->Objects().Names();
            if (names == nullptr) {
                return Started::Failure(ErrorCode::Unsupported);
            }

            const auto name = names->TryIntern(state);
            if (!name) {
                return Started::Failure(name.Error());
            }

            return AbilityStateTask::Start(owner, {.name = name.Value(), .endCurrent = endCurrent},
                                           Waits::HearInto<AbilityStateWait>(ref));
        });
}

// --- 몸 ---

WeakObjectRef<AbilityTouchWait>
Ability::ScriptWaitOverlapBegin(WeakObjectRef<PrimitiveComponent> component,
                                const AbilityTargetFilter& filter, bool once) noexcept {
    return WaitTouch(*this, "WaitOverlapBegin", WaitTouchTask::When::OverlapBegan, component,
                     filter, once);
}

WeakObjectRef<AbilityTouchWait>
Ability::ScriptWaitOverlapEnd(WeakObjectRef<PrimitiveComponent> component,
                              const AbilityTargetFilter& filter, bool once) noexcept {
    return WaitTouch(*this, "WaitOverlapEnd", WaitTouchTask::When::OverlapEnded, component, filter,
                     once);
}

WeakObjectRef<AbilityTouchWait> Ability::ScriptWaitHit(WeakObjectRef<PrimitiveComponent> component,
                                                       const AbilityTargetFilter& filter,
                                                       bool once) noexcept {
    return WaitTouch(*this, "WaitHit", WaitTouchTask::When::Hit, component, filter, once);
}

WeakObjectRef<AbilityMovementWait> Ability::ScriptWaitMovementMode(MovementMode mode,
                                                                   bool once) noexcept {
    return WaitMode(*this, "WaitMovementMode",
                    {.mode = Optional<MovementMode>(mode), .once = once});
}

WeakObjectRef<AbilityMovementWait> Ability::ScriptWaitMovementModeChange(bool once) noexcept {
    return WaitMode(*this, "WaitMovementModeChange", {.once = once});
}

WeakObjectRef<AbilityWait> Ability::ScriptWaitVelocity(const Vec3d& direction, double minimumSpeed,
                                                       bool once) noexcept {
    return Waits::Begin<AbilityWait>(
        *this, "WaitVelocity", once, [&](Ability& owner, const Waits::Ref& ref) noexcept {
            return WaitVelocityTask::Start(
                owner, {.direction = direction, .minimumSpeed = minimumSpeed, .once = once},
                Waits::HearNothing(ref));
        });
}

WeakObjectRef<AbilityMoveWait>
Ability::ScriptMoveToLocation(const Vec3d& location, double seconds,
                              const SoftObjectRef<CurveAsset>& curve) noexcept {
    return Waits::Begin<AbilityMoveWait>(
        *this, "MoveToLocation", true,
        [&](Ability& owner,
            const Waits::Ref& ref) noexcept -> Result<SharedPtr<MoveToLocationTask>> {
            const auto channels = CopyChannels(*world_, curve);
            if (!channels) {
                return Result<SharedPtr<MoveToLocationTask>>::Failure(channels.Error());
            }

            return MoveToLocationTask::Start(
                owner,
                {.location = location, .seconds = seconds, .curves = channels.Value().View()},
                Waits::HearInto<AbilityMoveWait>(ref));
        });
}

// --- 조준 ---

WeakObjectRef<AbilityTargetsWait> Ability::ScriptWaitTargets(ClassRef<AbilityTargetActor> type,
                                                             TargetConfirm confirm, double seconds,
                                                             bool once) noexcept {
    return WaitChoice(*this, "WaitTargets",
                      {.type = type, .confirm = confirm, .seconds = seconds, .once = once});
}

WeakObjectRef<AbilityTargetsWait> Ability::ScriptWaitTargetsOf(TargetConfirm confirm,
                                                               ClassRef<AbilityTargetActor> type,
                                                               double seconds, bool once) noexcept {
    return WaitChoice(*this, "WaitTargetsOf",
                      {.type = type, .confirm = confirm, .seconds = seconds, .once = once});
}

WeakObjectRef<AbilityTargetsWait>
Ability::ScriptWaitTargetsWith(WeakObjectRef<AbilityTargetActor> actor, TargetConfirm confirm,
                               double seconds, bool once) noexcept {
    return WaitChoice(
        *this, "WaitTargetsWith",
        {.actor = actor.Handle(), .confirm = confirm, .seconds = seconds, .once = once});
}

} // namespace rocks
