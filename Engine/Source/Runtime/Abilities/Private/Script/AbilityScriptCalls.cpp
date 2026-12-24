// Sparks 능력이 부르는 함수다(Docs/Design/Abilities 9.1절). C++의 같은 함수를 부르고, 오류를
// Warning으로 바꾼다.
#include "../AbilityInstance.h"
#include "AbilityScriptCall.h"
#include "AbilityScriptValues.h"

#include <Abilities/Ability.h>
#include <Abilities/AbilitySystemComponent.h>
#include <Abilities/FindAbilitySystem.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Tags/TagValues.h>
#include <World/World.h>

namespace rocks {

namespace {

using Values = detail::AbilityScriptValues;

constexpr detail::AbilityScriptCall AbilityCall(StringView function) noexcept {
    return {"Ability", function};
}

// 이미 끝난 능력을 끝내는 것은 잘못이 아니다.
void CheckAbilityEnd(StringView function, const Result<void>& result) noexcept {
    if (!result && result.Error() != ErrorCode::NotReady) {
        AbilityCall(function).Warn(result.Error());
    }
}

WeakObjectRef<Actor> SpawnFor(Ability& ability, StringView function, ClassRef<Actor> type,
                              const Transform& at) noexcept {
    const auto actor = ability.SpawnActor(type, at);
    if (!actor) {
        AbilityCall(function).Warn(actor.Error());
        return {};
    }

    return WeakObjectRef<Actor>(actor.Value());
}

} // namespace

Name Ability::FindScriptName(StringView text) const noexcept {
    // 정의의 이름은 읽을 때 모두 들어 있다. 없는 이름은 정의에도 없다.
    const AbilitySystemComponent* const abilities = AbilitySystem();
    const NamePool* const names =
        abilities != nullptr ? abilities->GetWorld().Objects().Names() : nullptr;
    const auto found =
        names != nullptr ? names->TryFind(text) : Result<Name>::Failure(ErrorCode::NotFound);
    return found ? found.Value() : Name();
}

bool Ability::ScriptAddFailureReason(const tags::Tag& tag) noexcept {
    constexpr StringView Function("AddFailureReason");
    if (instance_ == nullptr || instance_->reasons == nullptr) {
        AbilityCall(Function).Warn(ErrorCode::WrongContext);
        return false;
    }

    const tags::TagDictionary* const dictionary = AbilitySystem()->GetWorld().Tags();
    const tags::TagId id = dictionary != nullptr ? tags::Resolve(*dictionary, tag) : tags::TagId{};
    return AbilityCall(Function).Check(id.IsValid()
                                           ? instance_->reasons->Add(id)
                                           : Result<void>::Failure(ErrorCode::InvalidArgument));
}

bool Ability::ScriptCommit() noexcept {
    return Commit();
}

bool Ability::ScriptCommitCost() noexcept {
    return CommitCost();
}

bool Ability::ScriptCommitCooldown() noexcept {
    return CommitCooldown();
}

void Ability::ScriptEnd() noexcept {
    CheckAbilityEnd("End", End());
}

void Ability::ScriptCancel() noexcept {
    CheckAbilityEnd("Cancel", Cancel());
}

void Ability::ScriptSetCancelable(bool cancelable) noexcept {
    (void)AbilityCall("SetCancelable").Check(SetCancelable(cancelable));
}

void Ability::ScriptSetBlocking(bool blocking) noexcept {
    (void)AbilityCall("SetBlocking").Check(SetBlocking(blocking));
}

// --- 효과와 대상 ---

WeakObjectRef<AbilityEffectSpecObject> Ability::ScriptMakeEffectSpec(StringView effect) noexcept {
    using Made = Result<WeakObjectRef<AbilityEffectSpecObject>>;
    auto spec = MakeEffectSpec(FindScriptName(effect));
    return AbilityCall("MakeEffectSpec")
        .Object(spec ? Values::Make(AbilitySystem()->GetWorld(), Move(spec.Value()),
                                    instance_->SharedFromThis())
                     : Made::Failure(spec.Error()));
}

Optional<AbilityEffectApplied> Ability::ScriptApplyEffect(StringView effect) noexcept {
    return AbilityCall("ApplyEffect").Value(ApplyEffect(FindScriptName(effect)));
}

Optional<AbilityEffectApplied> Ability::ScriptApplyEffectTo(WeakObjectRef<Object> target,
                                                            StringView effect) noexcept {
    const auto applied = ApplyEffectTo(target.Handle(), FindScriptName(effect));
    const AbilitySystemComponent* const abilities = AbilitySystem();
    if (!applied && applied.Error() == ErrorCode::NotFound && abilities != nullptr &&
        FindAbilitySystem(abilities->GetWorld(), target.Handle()).IsNull()) {
        // 벽에 맞은 것처럼 능력 체계가 없는 대상이다. 잘못이 아니다.
        return {};
    }

    return AbilityCall("ApplyEffectTo").Value(applied);
}

int32 Ability::ScriptApplyEffectToTargets(WeakObjectRef<AbilityTargets> targets,
                                          StringView effect) noexcept {
    constexpr StringView Function("ApplyEffectToTargets");
    const AbilitySystemComponent* const abilities = AbilitySystem();
    if (abilities == nullptr) {
        AbilityCall(Function).Warn(ErrorCode::NotReady);
        return 0;
    }

    // 적용이 이 능력을 끝내도 목록은 남는다.
    const Values::Targets chosen = Values::Read(abilities->GetWorld(), targets);
    return AbilityCall(Function).Count(
        chosen.data != nullptr ? ApplyEffectToTargets(*chosen.data, FindScriptName(effect))
                               : Result<uint32>::Failure(ErrorCode::InvalidArgument));
}

WeakObjectRef<AbilityTargets> Ability::ScriptMakeTargets() noexcept {
    using Made = Result<WeakObjectRef<AbilityTargets>>;
    const AbilitySystemComponent* const abilities = AbilitySystem();
    return AbilityCall("MakeTargets")
        .Object(abilities != nullptr
                    ? Values::Make(abilities->GetWorld(), AbilityTargetData(abilities->GetWorld()),
                                   instance_->SharedFromThis())
                    : Made::Failure(ErrorCode::NotReady));
}

WeakObjectRef<AbilityTargets>
Ability::ScriptFilterTargets(WeakObjectRef<AbilityTargets> targets,
                             const AbilityTargetFilter& filter) noexcept {
    const auto filtered = [&]() noexcept -> Result<WeakObjectRef<AbilityTargets>> {
        using Made = Result<WeakObjectRef<AbilityTargets>>;
        const AbilitySystemComponent* const abilities = AbilitySystem();
        if (abilities == nullptr) {
            return Made::Failure(ErrorCode::NotReady);
        }

        const Values::Targets chosen = Values::Read(abilities->GetWorld(), targets);
        if (chosen.data == nullptr) {
            return Made::Failure(ErrorCode::InvalidArgument);
        }

        auto kept = FilterTargets(*chosen.data, filter);
        return kept ? Values::Make(abilities->GetWorld(), Move(kept.Value()),
                                   instance_->SharedFromThis())
                    : Made::Failure(kept.Error());
    }();
    return AbilityCall("FilterTargets").Object(filtered);
}

WeakObjectRef<Actor> Ability::ScriptSpawnActor(ClassRef<Actor> type, const Transform& at) noexcept {
    return SpawnFor(*this, "SpawnActor", type, at);
}

WeakObjectRef<Actor> Ability::ScriptSpawnActorOf(const Transform& at,
                                                 ClassRef<Actor> type) noexcept {
    return SpawnFor(*this, "SpawnActorOf", type, at);
}

int32 Ability::ScriptEndState(StringView state) noexcept {
    // 쓴 적이 없는 이름이면 그 상태도 없다.
    const Name name = FindScriptName(state);
    return name.IsNone() && !state.IsEmpty() ? 0 : AbilityCall("EndState").Count(EndState(name));
}

int32 Ability::ScriptEndAllStates() noexcept {
    return AbilityCall("EndAllStates").Count(EndAllStates());
}

// --- 조회 ---

WeakObjectRef<AbilitySystemComponent> Ability::ScriptAbilitySystem() const noexcept {
    const AbilitySystemComponent* const abilities = AbilitySystem();
    return WeakObjectRef<AbilitySystemComponent>(abilities != nullptr ? abilities->Handle()
                                                                      : ObjectHandle{});
}

WeakObjectRef<Actor> Ability::ScriptOwnerActor() const noexcept {
    return WeakObjectRef<Actor>(OwnerActor());
}

WeakObjectRef<Actor> Ability::ScriptAvatarActor() const noexcept {
    return WeakObjectRef<Actor>(AvatarActor());
}

WeakObjectRef<Object> Ability::ScriptSourceObject() const noexcept {
    const AbilitySystemComponent* const abilities = AbilitySystem();
    return abilities != nullptr ? Values::ToObject(abilities->GetWorld(), SourceObject())
                                : WeakObjectRef<Object>();
}

} // namespace rocks
