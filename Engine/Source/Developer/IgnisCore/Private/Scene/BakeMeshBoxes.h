#pragma once

#include <Core/Containers/Array.h>
#include <IgnisCore/Scene/BakeScene.h>

#include "BakeBox.h"

namespace rocks::ignis {

// 인스턴스의 장면 상자를 구한다. 메시 하나를 여러 인스턴스가 쓰므로 지역 상자는 처음 쓸 때 한 번만
// 잰다. 결정적 부동소수점 상태에서 스레드 하나가 쓴다.
class BakeMeshBoxes {
public:
    BakeMeshBoxes(const BakeScene& scene, Allocator& allocator) noexcept
        : scene_(&scene), boxes_(allocator) {
    }

    // InstanceBox보다 먼저 한 번 부른다. 실패: OutOfMemory.
    ErrorCode Prepare() noexcept {
        return boxes_.TryResize(scene_->meshes.Size()) ? ErrorCode::None : ErrorCode::OutOfMemory;
    }

    // 메시에 정점이 없으면 비어 있다.
    BakeBox InstanceBox(const BakeInstance& instance) noexcept {
        BakeBox& local = boxes_[instance.mesh];
        if (local.isEmpty) {
            local = BakeMeshBox(scene_->meshes[instance.mesh]);
        }

        return TransformBakeBox(instance.localToWorld, local);
    }

private:
    const BakeScene* scene_;
    Array<BakeBox> boxes_;
};

} // namespace rocks::ignis
