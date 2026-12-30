#pragma once

#include <Meta/Annotations.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>

// 레벨 메시 묶기 시험의 컴포넌트다(Docs/Design/Prefab/35-Pf9cMeshBatch.ko.md 16.43.2절 MB10): 묶지
// 않는 파생 클래스이면서, 저장되는 이벤트 바인딩의 대상 함수를 가진다.
namespace rocks::mesh_batch_fixture {

ROCKS_CLASS()
class DerivedMeshComponent final : public StaticMeshComponent {
    ROCKS_GENERATED_BODY()

public:
    explicit DerivedMeshComponent(Allocator& allocator) noexcept : StaticMeshComponent(allocator) {
    }

    // componentWake의 처리기다. 시험은 바인딩이 있는지만 본다.
    ROCKS_FUNCTION() void OnNeighborWake(WeakObjectRef<PrimitiveComponent> waking) noexcept {
        (void)waking;
    }
};

} // namespace rocks::mesh_batch_fixture
