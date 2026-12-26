#pragma once

#include <Abilities/AbilityTargetData.h>
#include <Abilities/Script/AbilityScriptObject.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Text/StringView.h>
#include <Meta/Annotations.h>
#include <Object/InstancedStruct.h>
#include <Object/ObjectRefs.h>
#include <ScriptWorld/TraceHit.h>
#include <World/Actor.h>

namespace rocks {

namespace detail {
struct AbilityScriptValues;
} // namespace detail

// 조준이 고른 것의 목록이다(UE FGameplayAbilityTargetDataHandle — Docs/Design/Abilities 9.2절).
// AbilityTargetData 하나를 쥔다. 수명은 AbilityScriptObject를 본다.
//
// 사용 예(Sparks — 폭발에 닿은 모두에게 피해를 준다. 능력 안이다):
//   let targets = MakeTargets() ?? return;
//   for (actor in touched) { _ = targets.AddActor(actor); }
//   _ = ApplyEffectToTargets(targets, "Damage");
ROCKS_CLASS(ScriptType)
class ROCKS_ABILITIES_API AbilityTargets final : public AbilityScriptObject {
    ROCKS_GENERATED_BODY()

public:
    explicit AbilityTargets(Allocator& allocator) noexcept;
    ~AbilityTargets() noexcept;

    // --- 읽기 ---
    // 없는 번호면 비었다. 게임이 C++로 만든 항목은 Count에 들지만 읽지 못한다.

    // 항목의 수다. 한 항목이 Actor 여럿을 가질 수 있다.
    ROCKS_FUNCTION(ScriptCallable, Pure) int32 Count() const noexcept;
    // index번째 항목이 고른 Actor들이다. 사라진 것은 뺀다.
    ROCKS_FUNCTION(ScriptCallable, Pure)
    Array<WeakObjectRef<Actor>> ActorsAt(int32 index) const noexcept;
    // 모든 항목의 Actor들이다. 겹친 것과 사라진 것은 뺀다.
    ROCKS_FUNCTION(ScriptCallable, Pure) Array<WeakObjectRef<Actor>> AllActors() const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure) bool HasActor(WeakObjectRef<Actor> actor) const noexcept;
    // 고른 자리다(cm). 맞은 자리나 고른 자리가 아니면 비었다.
    ROCKS_FUNCTION(ScriptCallable, Pure) Optional<Vec3d> LocationAt(int32 index) const noexcept;
    // 고르기 시작한 곳이다(cm).
    ROCKS_FUNCTION(ScriptCallable, Pure) Optional<Vec3d> OriginAt(int32 index) const noexcept;
    // 맞은 자리다. World.Physics가 주는 것과 같다.
    ROCKS_FUNCTION(ScriptCallable, Pure) Optional<TraceHit> HitAt(int32 index) const noexcept;

    // --- 넣기 ---
    // 넣지 못하면 Warning을 남기고 거짓이다.

    ROCKS_FUNCTION(ScriptCallable) bool AddActor(WeakObjectRef<Actor> actor) noexcept;
    ROCKS_FUNCTION(ScriptCallable) bool AddHit(const TraceHit& hit) noexcept;
    ROCKS_FUNCTION(ScriptCallable) bool AddLocation(Vec3d origin, Vec3d location) noexcept;
    // targets의 항목을 모두 뒤에 붙인다.
    ROCKS_FUNCTION(ScriptCallable) bool Append(WeakObjectRef<AbilityTargets> targets) noexcept;

protected:
    bool HasValue() const noexcept override;
    void DropValue() noexcept override;

private:
    friend struct detail::AbilityScriptValues;

    // index번째 항목이다. 없으면 null이다.
    const InstancedStruct<>* FindItem(int32 index) const noexcept;
    // 넣는 함수다. 값이 없거나 add가 실패하면 Warning을 남기고 거짓이다.
    template <class Add>
    bool AddWith(StringView function, Add&& add) noexcept;

    ROCKS_NATIVE() Allocator* allocator_;
    // 값을 놓으면 비었다.
    ROCKS_NATIVE() Optional<AbilityTargetData> data_;
};

} // namespace rocks
