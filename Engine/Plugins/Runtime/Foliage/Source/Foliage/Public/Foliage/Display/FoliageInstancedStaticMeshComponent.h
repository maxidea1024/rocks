#pragma once

#include <Meta/Annotations.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.h>

namespace rocks {

// 칸의 식생 한 묶음을 그리고 부딪히게 하는 인스턴스 컴포넌트다(Docs/Design/Foliage 8.5절 — UE
// UFoliageInstancedStaticMeshComponent). FoliageWorldSubsystem이 만들어 FoliageDisplayActor에 넣고
// 지운다. 저장하지 않는다. 직접 만들거나 인스턴스를 고치지 않는다. 게임이 식생을 없앨 때는
// FoliageWorldSubsystem::RemoveInstance를 쓴다.
//
// 충돌 질의가 식생을 맞혔는지 이 타입으로 안다. 예:
//   if (auto place = foliage->FindInstance(hit.component, hit.item)) { /* 이 식생이다 */ }
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Foliage Instanced Static Mesh", HiddenInPicker)
class ROCKS_FOLIAGE_API FoliageInstancedStaticMeshComponent final
    : public InstancedStaticMeshComponent {
    ROCKS_GENERATED_BODY()

public:
    explicit FoliageInstancedStaticMeshComponent(Allocator& allocator) noexcept;
};

} // namespace rocks
