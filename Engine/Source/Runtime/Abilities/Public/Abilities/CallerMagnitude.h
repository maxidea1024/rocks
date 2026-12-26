#pragma once

#include <Abilities/EffectMagnitude.h>
#include <Core/Text/Name.h>
#include <Tags/Tag.h>

namespace rocks {

// 효과를 쓰는 쪽이 넣는 크기다(UE FSetByCallerFloat — Docs/Design/Abilities 3.3절). 태그가 있으면
// 태그로, 없으면 이름으로 찾는다. 넣지 않았으면 적용을 거절한다.
//
// 사용 예:
//   spec.SetCallerValue(tags::DamageAmount, -25.0f);
ROCKS_CLASS(DisplayName = "Set By Caller")
class ROCKS_ABILITIES_API CallerMagnitude final : public EffectMagnitude {
    ROCKS_GENERATED_BODY()

public:
    explicit CallerMagnitude(Allocator& allocator) noexcept : EffectMagnitude(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Magnitude") tags::Tag tag;
    ROCKS_PROPERTY(Edit, Category = "Magnitude") Name name;
    // 켜면 넣지 않아도 되고, 그때는 fallback을 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Magnitude") bool optional = false;
    ROCKS_PROPERTY(Edit, Category = "Magnitude") float fallback = 0.0f;
};

} // namespace rocks
