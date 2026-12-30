#pragma once

#include <Meta/Annotations.h>
#include <Navigation/NavInvokerSettings.h>
#include <World/Component.h>

namespace rocks {

// 켜져 있는 동안 주인 Actor를 navigation invoker로 등록하는 컴포넌트다(UE
// UNavigationInvokerComponent — Docs/Design/EngineRuntime 42.3절). 활성 tile 모드
// (generateOnlyAroundInvokers)면 navigation이 그 둘레 tileGenerationRadius 안 tile을 짓고
// tileRemovalRadius 밖 tile을 지운다. 활성 tile 모드가 아니면 대기 정렬 seed로만 쓴다(Navigation
// 4.10절).
//
// 사용 예:
//   auto invoker = world.AddComponent<NavigationInvokerComponent>(pawn);
//   (void)world.With<NavigationInvokerComponent>(invoker.Value(),
//       [](NavigationInvokerComponent& value) noexcept { value.SetGenerationRadii(2000.0f,
//       4000.0f); });
//
// 수명: 켤 때(OnEnable) 등록하고 끌 때(OnDisable — 파괴 포함) 푼다. 같은 Actor의 invoker 컴포넌트
// 둘은 Actor 하나로 등록되어 나중에 켜진 값을 쓰고, 하나를 끄면 등록이 풀린다(UE와 같다).
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Navigation Invoker", Category = "Navigation")
class ROCKS_NAVIGATION_API NavigationInvokerComponent final : public Component {
    ROCKS_GENERATED_BODY()

public:
    explicit NavigationInvokerComponent(Allocator& allocator) noexcept;

    // 두 반경(cm)을 바꾼다(UE SetGenerationRadii). 등록된 동안이면 새 값으로 다시 등록한다(다음
    // 갱신부터 — UE는 다시 켤 때까지 옛 값이다, 42.7절 차이 1). 반경이 유한한 0 이상
    // NavInvokerMaxRadius 이하가 아니면 Warning 뒤 값을 바꾸지 않고 InvalidArgument다(UE는 clamp —
    // Navigation 4.4절 차이 23).
    Result<void> SetGenerationRadii(float generationRadius, float removalRadius) noexcept;

    // tile을 짓는 반경이다(UE GetGenerationRadius).
    float GenerationRadius() const noexcept {
        return tileGenerationRadius;
    }

    // tile을 지우는 반경이다(UE GetRemovalRadius).
    float RemovalRadius() const noexcept {
        return tileRemovalRadius;
    }

    // tile을 짓는 반경(cm)이다(UE TileGenerationRadius).
    ROCKS_PROPERTY(Edit, Category = "Navigation", Min = 0.1, Max = 6400000,
                   Help = "Navigation tiles are built within this radius around the owner.")
    float tileGenerationRadius = static_cast<float>(NavInvokerDefaultGenerationRadius);
    // 지은 tile을 지울 수 있는 반경(cm)이다(UE TileRemovalRadius — 모든 invoker 밖이어야 지운다).
    ROCKS_PROPERTY(Edit, Category = "Navigation", Min = 0.1, Max = 6400000,
                   Help = "Navigation tiles outside this radius of every invoker can be removed.")
    float tileRemovalRadius = static_cast<float>(NavInvokerDefaultRemovalRadius);
    // tile을 지을 agent다(UE SupportedAgents — bit i가 설정 agent i).
    ROCKS_PROPERTY(Edit, Category = "Navigation",
                   Help = "Agents to build navigation for (bit i is configured agent i).")
    uint32 supportedAgents = NavInvokerAllAgents;

protected:
    // 주인 Actor를 등록한다(UE Activate).
    void OnEnable() noexcept override;

    // 등록을 푼다(UE Deactivate).
    void OnDisable() noexcept override;

private:
    // 지금 값으로 등록한다(navigation이 없으면 Game·Tryout World에서만 한 번 Warning).
    void RegisterInvoker() noexcept;

    ROCKS_NATIVE() bool missingNavigationWarned_ = false;
    // OnEnable이 등록에 성공했고 OnDisable 전이다(반경 바꾸기는 이때만 다시 등록한다 — 꺼진
    // Actor·Editor World에서 풀 쪽 없는 등록을 남기지 않는다).
    ROCKS_NATIVE() bool invokerRegistered_ = false;
};

} // namespace rocks
