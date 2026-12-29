#pragma once

#include <Core/Memory/Allocator.h>
#include <WorldIntegration/Components/PoseableMeshComponent.h>

// PU8g4c 시험 틀 타입이다(EnginePlumeSkeletalMeshWorld.h가 World에 등록한다).
namespace rocks::engine_plume_skeletal_mesh_world_test {

// OnLateTick도 받는 Poseable 메시 컴포넌트다. World 규칙상 lateTick은 생성자에서만 정하므로
// (WorldTypes.h TickSettings) 시험 클래스로 둔다. 공유 skinning 항목 tick phase가 LateUpdate 다음
// phase인지 본다(Docs/Design/Plume/09-DataPorts/09.21-Pu8g4SkeletalMeshPort.ko.md 9.21.5절 tick
// 차례).
class LateTickPoseableMesh final : public PoseableMeshComponent {
    ROCKS_NATIVE_TYPE(LateTickPoseableMesh, PoseableMeshComponent, 0xef7e5973b9c70de2ull,
                      0xf16cf65dbfe6c64cull)

public:
    explicit LateTickPoseableMesh(Allocator& allocator) noexcept
        : PoseableMeshComponent(allocator) {
        PrimaryTick().lateTick = true;
    }
};

} // namespace rocks::engine_plume_skeletal_mesh_world_test
