#pragma once

#include <Abilities/AbilityEffectApplied.h>
#include <Abilities/AbilityEffectSpec.h>
#include <Abilities/Script/AbilityScriptObject.h>
#include <Base/Types.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <ScriptWorld/TraceHit.h>
#include <Tags/Tag.h>
#include <Tags/TagId.h>
#include <World/Actor.h>

namespace rocks {

class AbilityTargets;

namespace detail {
struct AbilityScriptValues;
} // namespace detail

// 효과를 한 번 쓸 때의 값이다(UE FGameplayEffectSpecHandle — Docs/Design/Abilities 9.2절).
// AbilityEffectSpec 하나를 쥐거나 빌린다. 수명은 AbilityScriptObject를 본다. ReceivePrepareCost와
// ReceivePrepareCooldown이 받는 것은 빌린 것이다. 그 함수가 돌아가면 비고, 적용하거나 붙잡지
// 못한다.
//
// 고치는 함수는 되면 참이다. 안 되면 Warning을 남기고 거짓이다.
//
// 사용 예(Sparks):
//   let spec = MakeEffectSpec("Damage") ?? return;
//   _ = spec.SetCallerValue(Tag("Data.Damage"), 25.0);
//   _ = spec.ApplyTo(victim);
ROCKS_CLASS(ScriptType)
class ROCKS_ABILITIES_API AbilityEffectSpecObject final : public AbilityScriptObject {
    ROCKS_GENERATED_BODY()

public:
    explicit AbilityEffectSpecObject(Allocator& allocator) noexcept;
    ~AbilityEffectSpecObject() noexcept;

    // --- 레벨과 크기 ---

    // 레벨이다. 비었으면 0이다.
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "Level") float EffectLevel() const noexcept;
    ROCKS_FUNCTION(ScriptCallable) bool SetLevel(float level) noexcept;

    // CallerMagnitude의 값이다. 넣지 않았으면 비었다.
    ROCKS_FUNCTION(ScriptCallable) bool SetCallerValue(const tags::Tag& tag, float value) noexcept;
    ROCKS_FUNCTION(ScriptCallable)
    bool SetCallerValueByName(StringView name, float value) noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure)
    Optional<float> CallerValue(const tags::Tag& tag) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure)
    Optional<float> CallerValueByName(StringView name) const noexcept;

    // --- 이번 적용에만 ---

    // 기간(초)이다. 시간이 있는 효과만 된다.
    ROCKS_FUNCTION(ScriptCallable) bool SetDuration(float seconds) noexcept;
    // 한 번에 쌓을 수다. 1이 기본이다.
    ROCKS_FUNCTION(ScriptCallable, Pure) int32 StackCount() const noexcept;
    ROCKS_FUNCTION(ScriptCallable) bool SetStackCount(int32 count) noexcept;
    // 붙어 있는 동안 대상에게 더 주는 태그와, 효과의 태그에 더하는 태그다.
    ROCKS_FUNCTION(ScriptCallable) bool AddGrantedTag(const tags::Tag& tag) noexcept;
    ROCKS_FUNCTION(ScriptCallable) bool AddAssetTag(const tags::Tag& tag) noexcept;

    // --- 문맥 ---

    // 능력을 가진 Actor다. 고칠 수 없다. 적용 값이 잡은 수치가 이 Actor의 것이다.
    ROCKS_FUNCTION(ScriptCallable, Pure) WeakObjectRef<Actor> Instigator() const noexcept;
    // 효과를 옮긴 Actor다. 화살이나 폭탄이고, 정하지 않으면 몸 Actor다.
    ROCKS_FUNCTION(ScriptCallable, Pure) WeakObjectRef<Actor> Causer() const noexcept;
    ROCKS_FUNCTION(ScriptCallable) bool SetCauser(WeakObjectRef<Actor> causer) noexcept;
    // 게임이 정하는 객체다. 예: 효과를 준 무기.
    ROCKS_FUNCTION(ScriptCallable, Pure) WeakObjectRef<Object> SourceObject() const noexcept;
    ROCKS_FUNCTION(ScriptCallable) bool SetSourceObject(WeakObjectRef<Object> source) noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure) Optional<TraceHit> Hit() const noexcept;
    ROCKS_FUNCTION(ScriptCallable) bool SetHit(const TraceHit& hit) noexcept;
    // 효과가 시작된 곳이다(cm). 폭발의 가운데처럼 맞은 자리와 다를 때 쓴다.
    ROCKS_FUNCTION(ScriptCallable, Pure) Optional<Vec3d> Origin() const noexcept;
    ROCKS_FUNCTION(ScriptCallable) bool SetOrigin(Vec3d location) noexcept;

    // --- 쓰기 ---

    // target에 적용한다. Actor나 능력 컴포넌트다. 이 값은 바뀌지 않으므로 여러 번 불러도 된다.
    // 능력 체계가 없는 대상이면 로그 없이 비었고, 다른 오류면 Warning을 남긴다. 대상이 받지 않은
    // 것은 오류가 아니라 결과의 Outcome과 Refusal이다.
    ROCKS_FUNCTION(ScriptCallable)
    Optional<AbilityEffectApplied> ApplyTo(WeakObjectRef<Object> target) const noexcept;
    // 대상마다 적용한다. 적용한 수다.
    ROCKS_FUNCTION(ScriptCallable)
    int32 ApplyToTargets(WeakObjectRef<AbilityTargets> targets) const noexcept;
    // 따로 고칠 사본이다. 만들지 못하면 null이다. 사본은 빌린 것이 아니다.
    ROCKS_FUNCTION(ScriptCallable) WeakObjectRef<AbilityEffectSpecObject> Copy() const noexcept;

protected:
    bool HasValue() const noexcept override {
        return Spec() != nullptr;
    }

    void DropValue() noexcept override;

    bool IsBorrowed() const noexcept override {
        return borrowed_ != nullptr;
    }

private:
    friend struct detail::AbilityScriptValues;

    const AbilityEffectSpec* Spec() const noexcept {
        return borrowed_ != nullptr ? borrowed_ : owned_.HasValue() ? &owned_.Value() : nullptr;
    }

    // 고치는 함수다. 값이 없거나 edit이 실패하면 Warning을 남기고 거짓이다.
    template <class Edit>
    bool EditWith(StringView function, Edit&& edit) noexcept;
    // 적용하는 함수가 쓸 값이다. 비었거나 빌린 것이면 Warning을 남기고 null이다.
    const AbilityEffectSpec* Usable(StringView function) const noexcept;
    // World의 사전에서 찾은 번호다. 없는 태그면 비었다.
    tags::TagId FindTag(const tags::Tag& tag) const noexcept;

    ROCKS_NATIVE() Optional<AbilityEffectSpec> owned_;
    // 빌린 동안만 있다. 있으면 owned_보다 먼저다.
    ROCKS_NATIVE() AbilityEffectSpec* borrowed_ = nullptr;
};

} // namespace rocks
