#pragma once

#include <Abilities/AbilityActivationContext.h>
#include <Abilities/AbilityActivationReasons.h>
#include <Abilities/AbilityHandle.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class AbilitySystemComponent;
struct AbilityDefinitionTemplate;

namespace detail {
class AbilityList;
struct AbilityInstance;
} // namespace detail

// 능력의 행동이다(UE UGameplayAbility — Docs/Design/Abilities 6.2절). 값은 AbilityDefinition에 있고
// 객체는 AbilitySystemComponent가 만들고 갖는다.
//
// 사용 예:
//   ROCKS_CLASS()
//   class ReloadAbility final : public Ability {
//       ROCKS_GENERATED_BODY()
//   public:
//       explicit ReloadAbility(Allocator& allocator) noexcept : Ability(allocator) {}
//
//       // AbilityDefinition의 parameters에 적은 값이 들어온다.
//       ROCKS_PROPERTY(Edit, Category = "Reload") int32 rounds = 30;
//
//       bool CanActivate(const AbilityActivationContext&,
//                        AbilityActivationReasons& reasons) const noexcept override {
//           if (HasSpareAmmo(OwnerActor())) { return true; }
//           (void)reasons.Add(WeaponNoAmmo.Id());
//           return false;
//       }
//
//       void OnActivate(const AbilityActivationContext&) noexcept override {
//           Refill(OwnerActor(), rounds);
//           (void)End();
//       }
//   };
//
// OnActivate가 돌아와도 능력은 끝나지 않는다. End나 Cancel을 불러야 끝난다. 이 객체의 함수 안에서
// 자신을 다시 시작시키면 그 함수가 끝난 뒤에 시작한다.
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(Abstract)
class ROCKS_ABILITIES_API Ability : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit Ability(Allocator& allocator) noexcept;
    ~Ability() noexcept;

    // --- 재정의 ---

    // 다른 조건이 모두 맞은 뒤 마지막으로 묻는다(UE CanActivateAbility). 거짓이면 시작하지 않는다.
    // 게임의 상태를 바꾸면 안 된다. 여기서 능력, 효과, 수치를 바꾸려 하면 Busy다. PerExecution이면
    // 시작할 객체가 아니라 묻는 데만 쓰는 객체가 받는다.
    virtual bool CanActivate(const AbilityActivationContext& context,
                             AbilityActivationReasons& reasons) const noexcept;

    // 시작했다(UE ActivateAbility).
    virtual void OnActivate(const AbilityActivationContext& context) noexcept = 0;

    // 끝났다(UE EndAbility). 어떻게 끝나든 OnActivate마다 한 번 온다. 능력이 건 태그와 막기는 아직
    // 그대로다.
    virtual void OnEnd(bool cancelled) noexcept;

    // 받았을 때와 뺄 때다(UE OnGiveAbility, OnRemoveAbility). PerExecution이면 묻는 데만 쓰는
    // 객체가 받는다.
    virtual void OnGranted() noexcept;
    virtual void OnRemoved() noexcept;

    // 몸 Actor가 바뀌었다(UE OnAvatarSet).
    virtual void OnAvatarSet() noexcept;

    // --- 능력이 부르는 함수 ---

    // 도는 것을 끝낸다. 돌고 있지 않으면 NotReady, CanActivate나 크기 계산 안이면 Busy다.
    Result<void> End() noexcept;

    // 도는 것을 취소로 끝낸다. 오류: SetCancelable(false)면 Unsupported, 나머지는 End와 같다.
    Result<void> Cancel() noexcept;

    // 거짓이면 도는 동안 취소되지 않는다. 능력을 빼거나 컴포넌트가 떠날 때는 그래도 끝난다. 시작할
    // 때마다 참으로 돌아간다. 오류는 End와 같다.
    Result<void> SetCancelable(bool cancelable) noexcept;

    // 거짓이면 도는 동안 blockAbilities를 풀어 둔다. 마무리 동작 가운데 다음 공격을 받아 줄 때
    // 쓴다. 시작할 때마다 참으로 돌아간다. 오류는 End의 것과 할당 실패다.
    Result<void> SetBlocking(bool blocking) noexcept;

    // --- 조회 ---

    // 돌고 있는지다. OnEnd 안에서는 거짓이다.
    bool IsActive() const noexcept;

    // 이 능력을 받은 컴포넌트다. 뺀 뒤나 끝난 PerExecution 객체면 null이다. 아래의 것들도 그때는
    // 비었다.
    AbilitySystemComponent* AbilitySystem() const noexcept;

    // 받은 능력의 handle이다.
    AbilityHandle GrantHandle() const noexcept;

    // 능력을 가진 Actor와 능력이 움직이는 몸 Actor다. 사라졌으면 null이다.
    ObjectHandle OwnerActor() const noexcept;
    ObjectHandle AvatarActor() const noexcept;

    float Level() const noexcept;

    // 능력을 준 물건이다(AbilityGrantOptions::sourceObject). 사라졌는지는 확인하지 않는다.
    ObjectHandle SourceObject() const noexcept;

    // 능력의 데이터다.
    const AbilityDefinitionTemplate* Definition() const noexcept;

private:
    friend class detail::AbilityList;

    // 컴포넌트가 이 객체를 갖는 동안만 있다.
    ROCKS_NATIVE() detail::AbilityInstance* instance_ = nullptr;
};

} // namespace rocks
