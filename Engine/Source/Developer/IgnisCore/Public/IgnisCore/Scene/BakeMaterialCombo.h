#pragma once

#include <Object/AssetId.h>

namespace rocks {

// 굽기에서 한 번만 평가하는 머티리얼 조합이다(Docs/Design/Ignis 6장·14.8.3절). 지금은 머티리얼
// 에셋 하나이고 IG4가 static 파라미터 값을 더한다. 슬롯 이름은 넣지 않는다(같은 머티리얼은 슬롯이
// 달라도 한 번만 평가한다).
struct BakeMaterialCombo {
    AssetId material;

    friend constexpr bool operator==(const BakeMaterialCombo&,
                                     const BakeMaterialCombo&) noexcept = default;
};

} // namespace rocks
