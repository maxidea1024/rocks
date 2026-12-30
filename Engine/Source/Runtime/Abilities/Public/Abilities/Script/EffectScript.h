#pragma once

#include <Abilities/AbilitySystemComponent.h>
#include <Base/Types.h>
#include <Core/Error.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Text/StringView.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <Object/ObjectRefs.h>
#include <ScriptWorld/TraceHit.h>
#include <Tags/Tag.h>
#include <World/Actor.h>

namespace rocks {

namespace detail {
class EffectScriptRunner;
struct EffectScriptScope;
} // namespace detail

// 효과의 조건과 계산을 Sparks로 쓸 때의 공통 기반이다(Docs/Design/Abilities 9.7절). 직접 파생하지
// 않고 EffectConditionScript, EffectMagnitudeScript, EffectExecutionScript에서 파생한다. 효과
// 에셋의 ScriptEffectCondition, ScriptMagnitudeCalculation, ScriptEffectExecution이 파생 클래스를
// 고른다.
//
// 객체는 World마다 규칙 하나에 하나다. 그 효과를 받는 모든 대상이 함께 쓰므로 필드에 남긴 것에
// 기대지 않는다. 저장하거나 복제하지 않는다.
//
// 아래 함수는 Receive 함수가 도는 동안만 듣는다. 밖에서 부르면 Warning을 남기고 비었거나 0이다.
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(ScriptType, ScriptWorldAccess, Abstract)
class ROCKS_ABILITIES_API EffectScript : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit EffectScript(Allocator& allocator) noexcept;
    ~EffectScript() noexcept;

    // --- 효과의 값 ---

    ROCKS_FUNCTION(ScriptCallable, Pure) float Level() const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure) int32 StackCount() const noexcept;
    // 쓰는 쪽이 넣은 값이다. 넣지 않았으면 비었다.
    ROCKS_FUNCTION(ScriptCallable, Pure)
    Optional<float> CallerValue(const tags::Tag& tag) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure)
    Optional<float> CallerValueByName(StringView name) const noexcept;

    // --- 누가 누구에게 ---

    // 효과를 받는 컴포넌트다.
    ROCKS_FUNCTION(ScriptCallable, Pure)
    WeakObjectRef<AbilitySystemComponent> Target() const noexcept;
    // 효과를 쓴 컴포넌트다. 사라졌거나 원본이 없는 효과면 null이다.
    ROCKS_FUNCTION(ScriptCallable, Pure)
    WeakObjectRef<AbilitySystemComponent> Source() const noexcept;
    // 능력을 가진 Actor다.
    ROCKS_FUNCTION(ScriptCallable, Pure) WeakObjectRef<Actor> Instigator() const noexcept;
    // 효과를 옮긴 Actor다. 화살이나 폭탄이다.
    ROCKS_FUNCTION(ScriptCallable, Pure) WeakObjectRef<Actor> Causer() const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure) WeakObjectRef<Object> SourceObject() const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure) Optional<TraceHit> Hit() const noexcept;
    // 효과가 시작된 곳이다(cm).
    ROCKS_FUNCTION(ScriptCallable, Pure) Optional<Vec3d> Origin() const noexcept;

    // --- 태그 ---

    // 원본 Actor, 효과 자신, 이번 적용에만 더한 태그를 합친 것이다.
    ROCKS_FUNCTION(ScriptCallable, Pure) tags::TagSet SourceTags() const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure) tags::TagSet TargetTags() const noexcept;
    // 그 태그나 그 아래 태그가 있는지다.
    ROCKS_FUNCTION(ScriptCallable, Pure) bool SourceHasTag(const tags::Tag& tag) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure) bool TargetHasTag(const tags::Tag& tag) const noexcept;

protected:
    // 부르는 동안 보이는 것이다. 밖이면 function의 Warning을 남기고 null이다.
    const detail::EffectScriptScope* Scope(StringView function) const noexcept;
    void Warn(StringView function, ErrorCode error) const noexcept;

    ROCKS_NATIVE() Allocator* allocator_;

private:
    friend class detail::EffectScriptRunner;

    bool HasTag(StringView function, bool ofSource, const tags::Tag& tag) const noexcept;
    tags::TagSet CopyTags(StringView function, bool ofSource) const noexcept;

    // EffectScriptRunner가 부르는 동안만 있다.
    ROCKS_NATIVE() const detail::EffectScriptScope* scope_ = nullptr;
};

} // namespace rocks
