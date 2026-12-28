#pragma once

#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 대상 사슬 하나가 움직임을 받을 원본 사슬이다(UE FRetargetChainMapping). 원본 사슬 하나를 여러
// 대상 사슬이 써도 된다.
ROCKS_STRUCT()
struct RetargetChainMap {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Chain") Name targetChain;
    // 비우면 대상 사슬은 옮기지 않고 부모를 따라간다.
    ROCKS_PROPERTY(Edit, Category = "Chain") Name sourceChain;
};

} // namespace rocks
