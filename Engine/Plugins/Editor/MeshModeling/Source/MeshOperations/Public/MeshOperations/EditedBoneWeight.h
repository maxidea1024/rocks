#pragma once

#include <Base/Types.h>

namespace rocks {

// 고치는 중인 가중치 하나다(EditedBoneWeights). weight는 0–1이고, 0이면 기억만 하는 본이다.
struct EditedBoneWeight {
    uint32 bone = 0;
    float weight = 0.0f;

    friend constexpr bool operator==(const EditedBoneWeight&,
                                     const EditedBoneWeight&) noexcept = default;
};

} // namespace rocks
