#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::editor {

// Edit Skin Weights 붓이 지금 본의 가중치를 고치는 법이다(UE EWeightEditOperation —
// Docs/Design/MeshModeling 6.4절).
ROCKS_ENUM()
enum class EditSkinWeightsMode : uint8 {
    // Strength를 더한다.
    Add,
    // Strength로 바꾼다.
    Replace,
    // Strength를 곱한다.
    Multiply,
    // 이웃의 평균 쪽으로 옮긴다. 모든 본을 고치므로 지금 본이 없어도 된다.
    Relax
};

inline constexpr usize EditSkinWeightsModeCount = 4;

} // namespace rocks::editor
