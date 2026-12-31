#pragma once

#include <IgnisCore/Scene/BakeScene.h>

#include "BakeLightBounds.h"

namespace rocks::ignis {

// box를 비출 수 있는 광원마다 action(광원 번호)을 번호 순서로 부른다. 결정적 부동소수점 상태에서
// 쓴다.
template <class Action>
void ForEachBakeLightReaching(const BakeScene& scene, const BakeBox& box,
                              const Action& action) noexcept {
    for (usize light = 0; light < scene.lights.Size(); ++light) {
        if (DoesBakeLightReachBox(scene.lights[light], box)) {
            action(static_cast<uint32>(light));
        }
    }
}

// 할당의 인스턴스 상자를 비출 수 있는 광원마다 action(광원 번호)을 번호 순서로 부른다. 결정적
// 부동소수점 상태에서 쓴다.
template <class Action>
void ForEachBakeLightNear(const BakeScene& scene, uint32 allocation,
                          const Action& action) noexcept {
    const BakeInstance& instance = scene.instances[scene.allocations[allocation].instance];
    const BakeBox box =
        TransformBakeBox(instance.localToWorld, BakeMeshBox(scene.meshes[instance.mesh]));
    ForEachBakeLightReaching(scene, box, action);
}

} // namespace rocks::ignis
