#include "../AbilitySystemAccess.h"
#include "../AbilitySystemState.h"
#include "../ApplySpecToTargets.h"
#include "../EffectSpecAccess.h"
#include "AbilityObjectRecord.h"
#include "AbilityScriptValues.h"

#include <Abilities/FindAbilitySystem.h>
#include <Abilities/Script/AbilityEffectSpecObject.generated.h>
#include <Abilities/Script/AbilityEffectSpecObject.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Tags/TagValues.h>
#include <World/World.h>

namespace rocks {

namespace {

using Values = detail::AbilityScriptValues;

} // namespace

AbilityEffectSpecObject::AbilityEffectSpecObject(Allocator& allocator) noexcept
    : AbilityScriptObject(allocator) {
}

AbilityEffectSpecObject::~AbilityEffectSpecObject() noexcept = default;

void AbilityEffectSpecObject::DropValue() noexcept {
    owned_.Reset();
}

template <class Edit>
bool AbilityEffectSpecObject::EditWith(StringView function, Edit&& edit) noexcept {
    if (!CheckValue(function)) {
        return false;
    }

    AbilityEffectSpec& spec = borrowed_ != nullptr ? *borrowed_ : owned_.Value();
    return Check(function, edit(spec));
}

const AbilityEffectSpec* AbilityEffectSpecObject::Usable(StringView function) const noexcept {
    if (!CheckValue(function)) {
        return nullptr;
    }

    if (IsBorrowed()) {
        // 비용이나 대기를 셈하는 중이다. 엔진이 뒤에 적용한다.
        Warn(function, ErrorCode::Unsupported);
        return nullptr;
    }

    return Spec();
}

tags::TagId AbilityEffectSpecObject::FindTag(const tags::Tag& tag) const noexcept {
    const tags::TagDictionary* const dictionary = BoundWorld().Tags();
    return dictionary != nullptr ? tags::Resolve(*dictionary, tag) : tags::TagId{};
}

// --- 레벨과 크기 ---

float AbilityEffectSpecObject::EffectLevel() const noexcept {
    return CheckValue("Level") ? Spec()->Level() : 0.0f;
}

bool AbilityEffectSpecObject::SetLevel(float level) noexcept {
    return EditWith("SetLevel",
                    [&](AbilityEffectSpec& spec) noexcept { return spec.SetLevel(level); });
}

bool AbilityEffectSpecObject::SetCallerValue(const tags::Tag& tag, float value) noexcept {
    return EditWith("SetCallerValue", [&](AbilityEffectSpec& spec) noexcept {
        return spec.SetCallerValue(FindTag(tag), value);
    });
}

bool AbilityEffectSpecObject::SetCallerValueByName(StringView name, float value) noexcept {
    return EditWith("SetCallerValueByName", [&](AbilityEffectSpec& spec) noexcept {
        NamePool* const names = BoundWorld().Objects().Names();
        const auto made =
            names != nullptr ? names->TryIntern(name) : Result<Name>::Failure(ErrorCode::NotReady);
        return made ? spec.SetCallerValue(made.Value(), value)
                    : Result<void>::Failure(made.Error());
    });
}

Optional<float> AbilityEffectSpecObject::CallerValue(const tags::Tag& tag) const noexcept {
    return CheckValue("CallerValue") ? Spec()->CallerValue(FindTag(tag)) : Optional<float>();
}

Optional<float> AbilityEffectSpecObject::CallerValueByName(StringView name) const noexcept {
    if (!CheckValue("CallerValueByName")) {
        return {};
    }

    // 아직 없는 이름이면 넣은 값도 없다.
    const NamePool* const names = BoundWorld().Objects().Names();
    const auto found =
        names != nullptr ? names->TryFind(name) : Result<Name>::Failure(ErrorCode::NotFound);
    return found ? Spec()->CallerValue(found.Value()) : Optional<float>();
}

// --- 이번 적용에만 ---

bool AbilityEffectSpecObject::SetDuration(float seconds) noexcept {
    return EditWith("SetDuration",
                    [&](AbilityEffectSpec& spec) noexcept { return spec.SetDuration(seconds); });
}

int32 AbilityEffectSpecObject::StackCount() const noexcept {
    return CheckValue("StackCount") ? static_cast<int32>(Spec()->StackCount()) : 0;
}

bool AbilityEffectSpecObject::SetStackCount(int32 count) noexcept {
    return EditWith("SetStackCount", [&](AbilityEffectSpec& spec) noexcept {
        return count > 0 ? spec.SetStackCount(static_cast<uint32>(count))
                         : Result<void>::Failure(ErrorCode::InvalidArgument);
    });
}

bool AbilityEffectSpecObject::AddGrantedTag(const tags::Tag& tag) noexcept {
    return EditWith("AddGrantedTag", [&](AbilityEffectSpec& spec) noexcept {
        return spec.AddGrantedTag(FindTag(tag));
    });
}

bool AbilityEffectSpecObject::AddAssetTag(const tags::Tag& tag) noexcept {
    return EditWith("AddAssetTag", [&](AbilityEffectSpec& spec) noexcept {
        return spec.AddAssetTag(FindTag(tag));
    });
}

// --- 문맥 ---

WeakObjectRef<Actor> AbilityEffectSpecObject::Instigator() const noexcept {
    return CheckValue("Instigator") ? WeakObjectRef<Actor>(Spec()->Context().instigator)
                                    : WeakObjectRef<Actor>();
}

WeakObjectRef<Actor> AbilityEffectSpecObject::Causer() const noexcept {
    return CheckValue("Causer") ? WeakObjectRef<Actor>(Spec()->Context().causer)
                                : WeakObjectRef<Actor>();
}

bool AbilityEffectSpecObject::SetCauser(WeakObjectRef<Actor> causer) noexcept {
    return EditWith("SetCauser", [&](AbilityEffectSpec& spec) noexcept {
        spec.Context().causer = causer.Handle();
        return Result<void>::Success();
    });
}

WeakObjectRef<Object> AbilityEffectSpecObject::SourceObject() const noexcept {
    return CheckValue("SourceObject")
               ? Values::ToObject(BoundWorld(), Spec()->Context().sourceObject)
               : WeakObjectRef<Object>();
}

bool AbilityEffectSpecObject::SetSourceObject(WeakObjectRef<Object> source) noexcept {
    return EditWith("SetSourceObject", [&](AbilityEffectSpec& spec) noexcept {
        spec.Context().sourceObject = source.Handle();
        return Result<void>::Success();
    });
}

Optional<TraceHit> AbilityEffectSpecObject::Hit() const noexcept {
    if (!CheckValue("Hit")) {
        return {};
    }

    const Optional<HitResult>& hit = Spec()->Context().hit;
    return hit.HasValue() ? Optional<TraceHit>(Values::FromHit(hit.Value())) : Optional<TraceHit>();
}

bool AbilityEffectSpecObject::SetHit(const TraceHit& hit) noexcept {
    return EditWith("SetHit", [&](AbilityEffectSpec& spec) noexcept {
        spec.Context().hit.Emplace(Values::ToHit(hit));
        return Result<void>::Success();
    });
}

Optional<Vec3d> AbilityEffectSpecObject::Origin() const noexcept {
    return CheckValue("Origin") ? Spec()->Context().origin : Optional<Vec3d>();
}

bool AbilityEffectSpecObject::SetOrigin(Vec3d location) noexcept {
    return EditWith("SetOrigin", [&](AbilityEffectSpec& spec) noexcept {
        spec.Context().origin.Emplace(location);
        return Result<void>::Success();
    });
}

// --- 쓰기 ---

Optional<AbilityEffectApplied>
AbilityEffectSpecObject::ApplyTo(WeakObjectRef<Object> target) const noexcept {
    constexpr StringView Function("ApplyTo");
    const AbilityEffectSpec* const spec = Usable(Function);
    if (spec == nullptr) {
        return {};
    }

    // 쓰는 쪽의 컴포넌트는 이미 떠났을 수 있다. 화살이 늦게 맞는 경우다.
    const SharedPtr<detail::AbilityObjectRecord> held = Hold();
    World& world = BoundWorld();
    const ObjectHandle found = FindAbilitySystem(world, target.Handle());
    if (found.IsNull()) {
        return {};
    }

    const SharedPtr<detail::AbilitySystemState> state =
        detail::AbilitySystemAccess::StateOf(world, found);
    const auto applied = state ? state->Effects().Apply(detail::EffectSpecAccess::State(*spec))
                               : Result<AbilityEffectApplied>::Failure(ErrorCode::NotReady);
    if (!applied) {
        Warn(Function, applied.Error());
        return {};
    }

    return Optional<AbilityEffectApplied>(applied.Value());
}

int32 AbilityEffectSpecObject::ApplyToTargets(
    WeakObjectRef<AbilityTargets> targets) const noexcept {
    constexpr StringView Function("ApplyToTargets");
    const AbilityEffectSpec* const spec = Usable(Function);
    if (spec == nullptr) {
        return 0;
    }

    const SharedPtr<detail::AbilityObjectRecord> held = Hold();
    World& world = BoundWorld();
    const Values::Targets chosen = Values::Read(world, targets);
    const auto applied = chosen.data != nullptr
                             ? detail::ApplySpecToTargets(world, *chosen.data, *spec)
                             : Result<uint32>::Failure(ErrorCode::InvalidArgument);
    if (!applied) {
        Warn(Function, applied.Error());
        return 0;
    }

    return static_cast<int32>(applied.Value());
}

WeakObjectRef<AbilityEffectSpecObject> AbilityEffectSpecObject::Copy() const noexcept {
    constexpr StringView Function("Copy");
    if (!CheckValue(Function)) {
        return {};
    }

    auto copied = Spec()->TryClone();
    auto made = copied ? Values::Make(BoundWorld(), Move(copied.Value()), Maker())
                       : Result<WeakObjectRef<AbilityEffectSpecObject>>::Failure(copied.Error());
    if (!made) {
        Warn(Function, made.Error());
        return {};
    }

    return made.Value();
}

} // namespace rocks
