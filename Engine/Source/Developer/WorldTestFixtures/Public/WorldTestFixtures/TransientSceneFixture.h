#pragma once

#include <Meta/Annotations.h>
#include <World/SceneComponent.h>

namespace rocks::world_fixture {

// 저장하지도 복제하지도 않는 장면 component다. 이 아래에 붙은 component를 저장하거나 복제할 때
// 어디에 다시 붙는지 보는 시험이 쓴다(Docs/Design/RocksStrata/59-ActorDuplicate.ko.md 59.9절).
ROCKS_CLASS(Transient)
class TransientSceneComponent final : public SceneComponent {
    ROCKS_GENERATED_BODY()

public:
    using SceneComponent::SceneComponent;
};

} // namespace rocks::world_fixture
