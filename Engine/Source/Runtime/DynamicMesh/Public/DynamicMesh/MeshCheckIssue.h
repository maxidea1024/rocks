#pragma once

#include <DynamicMesh/MeshCheckRule.h>
#include <DynamicMesh/MeshIndexPair.h>

namespace rocks {

// CheckMesh가 처음 찾은 어긋난 자리다.
struct MeshCheckIssue {
    MeshCheckRule rule = MeshCheckRule::None;
    // 요소의 종류는 rule이 정한다(MeshCheckRule).
    uint32 element = InvalidMeshId;
};

} // namespace rocks
