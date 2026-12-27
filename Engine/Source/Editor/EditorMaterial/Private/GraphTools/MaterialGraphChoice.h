#pragma once

#include <Base/Types.h>
#include <MaterialSchema/MaterialQualityLevel.h>

namespace rocks::editor {

// Preview State의 기능 등급이다(Docs/Design/MaterialEditor 14.3절 — UE Feature Level). 순서는
// 메뉴와 같다.
enum class MaterialPreviewTier : uint8 {
    All,
    Mobile,
    Sm5,
    Sm6
};

// 그래프의 스위치에서 따라갈 쪽을 고르는 조건이다. 처음 값은 모든 쪽을 따라간다.
struct MaterialGraphChoice {
    // None이면 모든 품질이다.
    material::MaterialQualityLevel quality = material::MaterialQualityLevel::None;
    MaterialPreviewTier tier = MaterialPreviewTier::All;
    // 정적 스위치는 값이 고르는 쪽만 따라간다(파라미터는 기본값).
    bool followsStaticSwitches = false;

    friend bool operator==(const MaterialGraphChoice&, const MaterialGraphChoice&) = default;
};

} // namespace rocks::editor
