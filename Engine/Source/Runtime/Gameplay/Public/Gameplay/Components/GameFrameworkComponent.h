#pragma once

#include <Core/Memory/Allocator.h>
#include <Gameplay/GameplayTypes.h>
#include <Meta/Annotations.h>
#include <World/Component.h>

namespace rocks {

// 게임 프레임워크 Actor에 기능을 붙이는 컴포넌트의 기반이다(UE UGameFrameworkComponent —
// Docs/Design/ModularGameplay 2장). transform이 없다. 게임은 붙일 Actor에 맞는 파생을 상속한다:
// PawnComponent, ControllerComponent, PlayerStateComponent, GameStateComponent.
//
// GameInstance의 기능은 GetGameInstanceSubsystem<T>(GetWorld())로 찾는다. GameInstance는 엔진
// Registry의 객체라 World 객체를 빌린 채 빌릴 수 없어 여기서 돌려주지 않는다.
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(Abstract)
class ROCKS_GAMEPLAY_API GameFrameworkComponent : public Component {
    ROCKS_GENERATED_BODY()

public:
    explicit GameFrameworkComponent(Allocator& allocator) noexcept : Component(allocator) {
    }

    // 이 World가 게임 규칙을 정하는 쪽인지다(UE HasAuthority). 서버와 혼자 하는 게임은 참이고
    // 접속한 클라이언트는 거짓이다. 게임플레이 프레임워크 없이 만든 World도 참이다.
    //
    // 사용 예:
    //   if (HasAuthority()) {
    //       GrantStartingItems();
    //   }
    bool HasAuthority() const noexcept;
};

} // namespace rocks
