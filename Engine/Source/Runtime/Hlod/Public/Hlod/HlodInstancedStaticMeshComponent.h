#pragma once

#include <Meta/Annotations.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.h>

namespace rocks {

// 셀의 먼 대신에서 같은 메시를 묶어 그리는 인스턴스 컴포넌트다(Docs/Design/Hlod 2.5절 — UE
// UHLODInstancedStaticMeshComponent). 굽기가 만들어 HlodActor에 넣는다. 데이터는 더하지 않는다.
// 디버그 보기와 통계가 보통 인스턴스와 구분하고 쿠킹이 규칙을 따로 고르려고 둔다. 직접 만들지
// 않는다.
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "HLOD Instanced Static Mesh", HiddenInPicker)
class ROCKS_HLOD_API HlodInstancedStaticMeshComponent final : public InstancedStaticMeshComponent {
    ROCKS_GENERATED_BODY()

public:
    explicit HlodInstancedStaticMeshComponent(Allocator& allocator) noexcept;
};

} // namespace rocks
