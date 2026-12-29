#pragma once

#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <World/TickScheduler.h>
#include <WorldIntegration/Components/BoneSpace.h>
#include <WorldIntegration/Components/PoseableMeshComponent.h>

// PU8g4c 시험 틀 타입이다(EnginePlumeSkeletalMeshWorld.h가 World에 등록한다).
namespace rocks::engine_plume_skeletal_mesh_world_test {

// OnLateTick도 받는 Poseable 메시 컴포넌트다. World 규칙상 lateTick은 생성자에서만 정하므로
// (WorldTypes.h TickSettings) 시험 클래스로 둔다. 공유 skinning 항목 tick phase가 LateUpdate 다음
// phase인지 본다(Docs/Design/Plume/09-DataPorts/09.21-Pu8g4SkeletalMeshPort.ko.md 9.21.5절 tick
// 차례). MoveInLateTick으로 맡긴 뼈 하나를 다음 OnLateTick에서 옮기고 component 공간에 바로
// 반영한다(LateUpdate에서 쓴 pose를 그 뒤 phase가 읽는지 값으로 가린다).
class LateTickPoseableMesh final : public PoseableMeshComponent {
    ROCKS_NATIVE_TYPE(LateTickPoseableMesh, PoseableMeshComponent, 0xef7e5973b9c70de2ull,
                      0xf16cf65dbfe6c64cull)

public:
    explicit LateTickPoseableMesh(Allocator& allocator) noexcept
        : PoseableMeshComponent(allocator) {
        PrimaryTick().lateTick = true;
    }

    // 다음 OnLateTick에서 bone을 component 공간 location으로 옮긴다(한 번). 옮겼으면 lateMoved가
    // 참이 된다.
    void MoveInLateTick(Name bone, const Vec3d& location) noexcept {
        lateBone_ = bone;
        lateLocation_ = location;
        latePending_ = true;
        lateMoved = false;
    }

    void OnLateTick(const TickContext& context) noexcept override {
        if (!latePending_) {
            return;
        }

        latePending_ = false;
        lateMoved = SetBoneLocationByName(lateBone_, lateLocation_, BoneSpace::Component).IsOk();
        if (lateMoved) {
            OnPoseTick(context);
        }
    }

    bool lateMoved = false;

private:
    Name lateBone_;
    Vec3d lateLocation_;
    bool latePending_ = false;
};

} // namespace rocks::engine_plume_skeletal_mesh_world_test
