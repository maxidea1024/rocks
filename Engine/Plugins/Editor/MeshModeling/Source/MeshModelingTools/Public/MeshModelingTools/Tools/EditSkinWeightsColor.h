#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::editor {

// Edit Skin Weights가 가중치를 보이는 법이다(UE EWeightColorMode).
ROCKS_ENUM()
enum class EditSkinWeightsColor : uint8 {
    // 지금 본의 가중치다. 0이 검정, 1이 흰색이다.
    Greyscale,
    // 지금 본의 가중치를 colorRamp의 색으로 보인다.
    Ramp,
    // 본마다 정해진 색을 가중치만큼 더한다.
    BoneColors,
    // 머티리얼 그대로다.
    FullMaterial
};

} // namespace rocks::editor
