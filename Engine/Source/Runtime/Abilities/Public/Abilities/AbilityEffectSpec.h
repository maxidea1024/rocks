#pragma once

#include <Abilities/AbilityEffectContext.h>
#include <Abilities/AbilityEffectTemplate.h>
#include <Base/Types.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Tags/TagId.h>

namespace rocks {

class AbilitySystemComponent;

namespace detail {
class EffectSpecState;
struct EffectSpecAccess;
} // namespace detail

// 효과를 한 번 쓸 때의 값이다(UE FGameplayEffectSpec — Docs/Design/Abilities 3.5절).
// AbilitySystemComponent::MakeEffectSpec이 만들고, 그때 원본의 태그와 snapshot인 수치를 잡는다.
// 적용은 대상마다 이것을 베껴 쓰고 이것은 바꾸지 않는다. 그래서 하나로 여러 대상에 적용해도 된다.
//
// 사용 예:
//   auto spec = abilities.MakeEffectSpec(burn, AbilityTemplateSet::Root, level);
//   if (!spec) { return Result<void>::Failure(spec.Error()); }
//   (void)spec.Value().SetCallerValue(damageAmount, 25.0f);
//
// 수명: 원본 컴포넌트보다 오래 살아도 된다. 만든 World, 태그 사전, context의 custom에 든 형식의
// 등록보다 오래 살지 못한다. 옮긴 뒤의 원본은 다시 대입하거나 없애기만 한다.
//
// 대상의 World는 원본의 World와 태그 사전이 같아야 한다.
//
// 스레드: 원본 World의 게임 스레드 전용이다.
class ROCKS_ABILITIES_API AbilityEffectSpec {
public:
    AbilityEffectSpec(AbilityEffectSpec&&) noexcept;
    AbilityEffectSpec& operator=(AbilityEffectSpec&&) noexcept;
    ~AbilityEffectSpec();

    AbilityEffectSpec(const AbilityEffectSpec&) = delete;
    AbilityEffectSpec& operator=(const AbilityEffectSpec&) = delete;

    // 잡은 값까지 베낀다. 오류: context의 custom을 베낄 수 없으면 Unsupported, 할당 실패.
    Result<AbilityEffectSpec> TryClone() const noexcept;

    const AbilityEffectTemplate& Effect() const noexcept;

    // --- 레벨과 문맥 ---

    float Level() const noexcept;
    // 오류: 유한하지 않으면 InvalidArgument.
    Result<void> SetLevel(float level) noexcept;

    const AbilityEffectContext& Context() const noexcept;
    AbilityEffectContext& Context() noexcept;

    // --- 쓰는 쪽이 넣는 크기 ---

    // CallerMagnitude의 값이다. 같은 태그나 이름에 다시 넣으면 바뀐다. 오류: 사전에 없는 태그, 빈
    // 이름, 유한하지 않은 값이면 InvalidArgument, 할당 실패.
    Result<void> SetCallerValue(tags::TagId tag, float value) noexcept;
    Result<void> SetCallerValue(Name name, float value) noexcept;

    // 넣은 값이다. 넣지 않았으면 비었다.
    Optional<float> CallerValue(tags::TagId tag) const noexcept;
    Optional<float> CallerValue(Name name) const noexcept;

    // --- 이번 적용에만 ---

    // 기간(초)을 정한다. 효과의 기간, 최대 기간, EffectDurationSet의 수치를 보지 않고 이대로
    // 쓴다. UE SetDuration의 bLockDuration은 최대 기간과 두 수치를 그 뒤에도 적용한다. 오류:
    // Timed인 효과가 아니면 Unsupported, AbilityMinimumSeconds보다 짧거나 유한하지 않으면
    // InvalidArgument.
    Result<void> SetDuration(float seconds) noexcept;

    // 한 번에 쌓을 수다. 1이 기본이다. 오류: 0이면 InvalidArgument.
    Result<void> SetStackCount(uint32 count) noexcept;
    uint32 StackCount() const noexcept;

    // 붙어 있는 동안 대상에게 더 주는 태그다. 오류: 사전에 없는 번호면 InvalidArgument, 할당 실패.
    Result<void> AddGrantedTag(tags::TagId tag) noexcept;

    // 효과의 태그를 더한다. 태그 조건에서 원본의 태그와 함께 본다. 오류는 위와 같다.
    Result<void> AddAssetTag(tags::TagId tag) noexcept;

private:
    friend struct detail::EffectSpecAccess;

    explicit AbilityEffectSpec(UniquePtr<detail::EffectSpecState>&& state,
                               Allocator& allocator) noexcept;

    bool IsKnownTag(tags::TagId tag) const noexcept;

    UniquePtr<detail::EffectSpecState> state_;
    Allocator* allocator_;
};

} // namespace rocks
