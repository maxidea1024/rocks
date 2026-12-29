#pragma once

#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <World/Component.h>
#include <World/SoftEntityId.h>

namespace rocks {

// 다른 Actor의 범위를 자기 Actor의 변환으로 옮기는 편집용 component다(Docs/Design/VirtualTexture
// 9.1.1절, UE UBoundsCopyComponent). 상자를 늘려 쓰는 Actor(볼륨, 상자 메시)에 붙이고 속성 창의
// Copy Rotation과 Copy Bounds를 누른다. 스스로 하는 일은 없고, 옮기는 일은 VirtualTextureEditor
// 모듈이 한다. 편집기 전용이라 쿠킹한 레벨에는 없다.
//
// 사용 예(지형을 덮는 볼륨을 만드는 도구):
//   auto copy = world.AddComponent<BoundsCopyComponent>(volumeActor);
//   auto source = world.MakeEntityRef(allocator, terrain, level);
//   (void)world.With<BoundsCopyComponent>(copy.Value(), [&](BoundsCopyComponent& component) {
//       return component.boundsSourceActor.Assign(source.Value());
//   });
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(EditorOnly, DisplayName = "Bounds Copy", Category = "Utility")
class ROCKS_WORLD_API BoundsCopyComponent final : public Component {
    ROCKS_GENERATED_BODY()

public:
    explicit BoundsCopyComponent(Allocator& allocator) noexcept
        : Component(allocator), boundsSourceActor(allocator) {
    }

    // 범위를 가져올 Actor다. 이 component가 속한 레벨을 기준으로 푼다.
    ROCKS_PROPERTY(Edit, Category = "Transform From Bounds", DisplayName = "Source Actor",
                   Help = "Actor whose rotation and bounds are copied to this actor.")
    SoftEntityId boundsSourceActor;
    ROCKS_PROPERTY(Edit, Category = "Transform From Bounds", Advanced,
                   DisplayName = "Use Colliding Components For Source Bounds",
                   Help = "Count only the primitives of the source actor that collide.")
    bool useCollidingComponentsForSourceBounds = false;
    // 끄면 자기 Actor를 한 변이 2인 상자([-1, 1]³)로 본다.
    ROCKS_PROPERTY(Edit, Category = "Transform From Bounds", Advanced,
                   DisplayName = "Keep Own Bounds Scale",
                   Help = "Scale this actor so that its own bounds match the source bounds. If "
                          "false, the scale becomes half the size of the source bounds.")
    bool keepOwnBoundsScale = false;
    ROCKS_PROPERTY(Edit, Category = "Transform From Bounds", Advanced,
                   EnableIf = "keepOwnBoundsScale",
                   DisplayName = "Use Colliding Components For Own Bounds",
                   Help = "Count only the components of this actor that collide.")
    bool useCollidingComponentsForOwnBounds = false;

    // Copy Bounds가 바꾸는 축이다. 끈 축은 지금 배율을 지킨다. 속성 창은 버튼 옆의 체크 상자로
    // 보인다.
    ROCKS_PROPERTY(Edit, Category = "Transform From Bounds", DisplayName = "X")
    bool copyXBounds = true;
    ROCKS_PROPERTY(Edit, Category = "Transform From Bounds", DisplayName = "Y")
    bool copyYBounds = true;
    ROCKS_PROPERTY(Edit, Category = "Transform From Bounds", DisplayName = "Z")
    bool copyZBounds = true;
};

} // namespace rocks
