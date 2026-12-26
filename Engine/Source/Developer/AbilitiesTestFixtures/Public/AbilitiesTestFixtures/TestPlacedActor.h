#pragma once

#include <Base/InitializerList.h>
#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Object/AssetId.h>
#include <Object/ObjectRefs.h>
#include <Object/SubobjectDefaultsContext.h>
#include <World/Actor.h>
#include <World/Primitives/BoxComponent.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>

namespace rocks::abilities_fixture {

// 놓을 물체다. 상자 루트에 메시 넷이 붙어 있다. 깨어난 횟수를 센다.
ROCKS_CLASS()
class ROCKS_ABILITIESTESTFIXTURES_API TestPlacedActor final : public Actor {
    ROCKS_GENERATED_BODY()

public:
    static constexpr AssetId Mesh{Guid{0x504c4143ull, 1}};
    static constexpr AssetId Skin{Guid{0x504c4143ull, 2}};
    static constexpr AssetId Paint{Guid{0x504c4143ull, 3}};
    static constexpr Vec3d TowerOffset{0.0, 0.0, 50.0};
    static constexpr Vec3d BarrelOffset{40.0, 0.0, 10.0};
    static constexpr Vec3d RoundsOffset{0.0, 25.0, 0.0};
    static constexpr Vec3d FirstRound{1.0, 2.0, 3.0};
    static constexpr Vec3d SecondRound{4.0, 5.0, 6.0};
    static constexpr double Scale = 2.0;

    explicit TestPlacedActor(Allocator& allocator) noexcept;
    ~TestPlacedActor() noexcept;

    static Result<void> InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept;

    Result<void> OnAwake() noexcept override;

    // 이 클래스의 OnAwake를 부른 수다.
    static uint32 Awakened() noexcept;

protected:
    ROCKS_PROPERTY(Subobject, Root) ObjectRef<BoxComponent> body;
    ROCKS_PROPERTY(Subobject) ObjectRef<StaticMeshComponent> tower;
    ROCKS_PROPERTY(Subobject, AttachParent = "tower") ObjectRef<StaticMeshComponent> barrel;
    ROCKS_PROPERTY(Subobject) ObjectRef<InstancedStaticMeshComponent> rounds;
    ROCKS_PROPERTY(Subobject) ObjectRef<SkeletalMeshComponent> crew;
};

} // namespace rocks::abilities_fixture
