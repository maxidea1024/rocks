#pragma once

#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <World/Actor.h>

namespace rocks {

// SpawnEffectAt이 만드는 효과 그릇 Actor다(Docs/Design/Plume/08-Simulation/
// 08.24-Pu5h4SpawnFunctions.ko.md 8.24.1절 — UE ANiagaraActor의 생성 함수 쓰임). root가 효과
// 컴포넌트 하나이고, 그 컴포넌트가 파괴되면 함께 없어진다(PUD192 — 빈 그릇을 남기지 않는다).
// 컴포넌트를 스스로 만들지 않는다(생성 함수가 root를 더한다). 배치할 수 없고 게임 중에 만든 Actor의
// 기본대로 저장하지 않는다.
//
// 사용 예(직접 만들지 않는다 — 생성 함수가 만든 효과의 Actor 찾기):
//   auto spawned = SpawnEffectAt(world, explosion, at);
//   world.With<EffectComponent>(spawned.Value(), [](EffectComponent& effect) noexcept {
//       const ObjectHandle actor = effect.GetOwner(); // EffectActor
//   });
ROCKS_CLASS(WorldOnly, NotPlaceable)
class ROCKS_ENGINEPLUME_API EffectActor final : public Actor {
    ROCKS_GENERATED_BODY()

public:
    explicit EffectActor(Allocator& allocator) noexcept;
};

} // namespace rocks
