#pragma once

#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <Object/SubobjectDefaultsContext.h>
#include <World/Actor.h>
#include <World/Primitives/BoxComponent.h>

// 막힌 자리에 만드는 규칙을 시험하는 Actor다(Docs/Design/PhysicsModule 5.7절).
namespace rocks::world_fixture {

// 한 변이 40 cm이고 모든 것을 막는 상자다. 물리로 움직이지 않는다. 자리가 막히면 옮기고, 옮길 수
// 없으면 만들지 않는다(Pawn의 기본값과 같다).
ROCKS_CLASS()
class SpawnCollisionCrate final : public Actor {
    ROCKS_GENERATED_BODY()

public:
    // 한 변의 반이다(cm).
    static constexpr double HalfSize = 20.0;

    explicit SpawnCollisionCrate(Allocator& allocator) noexcept : Actor(allocator) {
        PrimaryReplication().filter = NetFilterKind::Always;
        SetSpawnCollision(SpawnCollisionMethod::AdjustOrFail);
    }

    ROCKS_WORLDTESTFIXTURES_API static Result<void>
    InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept;

    ROCKS_PROPERTY(Subobject, Root) ObjectRef<BoxComponent> box;
    // OnFrameworkPostAwake가 본 루트의 월드 자리와 부른 횟수다.
    ROCKS_PROPERTY(Transient) Vec3d postAwakeLocation;
    ROCKS_PROPERTY(Transient) int32 postAwakeCalls = 0;

protected:
    ROCKS_WORLDTESTFIXTURES_API Result<void> OnFrameworkPostAwake() noexcept override;
};

} // namespace rocks::world_fixture
