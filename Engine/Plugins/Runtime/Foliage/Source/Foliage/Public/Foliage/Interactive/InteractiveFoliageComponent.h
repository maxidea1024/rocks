#pragma once

#include <Meta/Annotations.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>

namespace rocks {

// InteractiveFoliageActor가 그리는 메시다(Docs/Design/Foliage 14.2절 — UE
// UInteractiveFoliageComponent). 메시를 다 읽었거나 바꿨을 때 액터에 알려 캡슐을 맞추게 한다.
// 그 밖에는 StaticMeshComponent와 같다. 다른 액터에 더해 쓰지 않는다.
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Interactive Foliage", Category = "Foliage")
class ROCKS_FOLIAGE_API InteractiveFoliageComponent : public StaticMeshComponent {
    ROCKS_GENERATED_BODY()

public:
    explicit InteractiveFoliageComponent(Allocator& allocator) noexcept
        : StaticMeshComponent(allocator) {
    }

protected:
    void OnMeshInfoChanged() noexcept override;
};

} // namespace rocks
