#pragma once

#include <Base/Types.h>

namespace rocks {

// 정점이 본 하나를 따르는 정도다. bone은 메시의 본 계층에서의 번호이고 weight는
// 0–MeshBoneWeights::Total이다.
struct MeshBoneWeight {
    uint16 bone = 0;
    uint16 weight = 0;

    friend constexpr bool operator==(const MeshBoneWeight&,
                                     const MeshBoneWeight&) noexcept = default;
};

} // namespace rocks
