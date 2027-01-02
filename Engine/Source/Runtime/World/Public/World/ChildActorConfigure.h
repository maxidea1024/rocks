#pragma once

#include <Object/ObjectHandle.h>

// 자식 Actor를 끝내기(FinishSpawning) 전에 값을 넣는 콜백이다(Docs/Design/EngineRuntime 47.4절, UE
// UChildActorComponent::CreateChildActor의 CustomizerFunc).
namespace rocks {

class World;

// function이 null이면 부르지 않는다. 콜백 안에서는 자식에 값을 쓰고 Component를 더할 수 있다. 부모
// 컴포넌트는 이미 정해져 있다. 자식을 여기서 없애면 만들기는 Destroyed로 끝난다.
//
// 사용 예:
//   ChildActorConfigure configure{
//       +[](void* user, World& world, ObjectHandle child) noexcept {
//           (void)world.With<Turret>(child, [user](Turret& turret) noexcept {
//               turret.SetTeam(*static_cast<const Team*>(user));
//           });
//       },
//       &team};
//   auto turret = mount.CreateChildActor(configure);
struct ChildActorConfigure {
    void (*function)(void* user, World& world, ObjectHandle child) noexcept = nullptr;
    void* user = nullptr;
};

} // namespace rocks
