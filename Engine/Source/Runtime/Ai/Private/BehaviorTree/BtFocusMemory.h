#pragma once

#include <Ai/AiTypes.h>
#include <Core/Math/Vector3.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// focus를 두는 노드(RotateToFace task·DefaultFocus service)의 node memory다(UE FBTFocusMemory —
// Docs/Design/AiRuntime 8.13절). 노드가 끝날 때 자기가 둔 focus가 그대로인지 본다.
struct BtFocusMemory {
    ObjectHandle focusActorSet;
    Vec3d focusLocationSet = AiInvalidLocation;
    bool actorSet = false;

    void Reset() noexcept {
        focusActorSet = ObjectHandle{};
        focusLocationSet = AiInvalidLocation;
        actorSet = false;
    }
};

} // namespace rocks
