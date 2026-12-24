#pragma once

#include <Meta/Annotations.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// 능력 컴포넌트가 어디 있는지 스스로 아는 객체다(UE IAbilitySystemInterface —
// Docs/Design/Abilities 2.7절). 컴포넌트가 자기 Actor나 PlayerState가 아닌 곳에 있는 Actor만
// 구현하면 된다. 찾는 쪽은 FindAbilitySystem을 쓴다.
//
// 사용 예(탈것이 운전하는 사람의 능력을 쓴다):
//   ObjectHandle AbilitySystemHandle() const noexcept override {
//       return driverAbilities_;
//   }
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_INTERFACE(NativeOnly)
class ROCKS_ABILITIES_API IAbilitySystemOwner {
    ROCKS_GENERATED_BODY()

public:
    // AbilitySystemComponent의 handle이다. 지금 없으면 null이다.
    virtual ObjectHandle AbilitySystemHandle() const noexcept = 0;

protected:
    ~IAbilitySystemOwner() = default;
};

} // namespace rocks
