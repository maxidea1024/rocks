#pragma once

#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 본 to를 본 from에 맞춘다(Docs/Design/PoseRetarget 4.3절 — UE FPinBoneData).
ROCKS_STRUCT()
struct PinBonePair {
    ROCKS_GENERATED_BODY()

    // PinBoneSettings::fromSide의 본이다. 대상의 가상 본은 쓸 수 없다.
    ROCKS_PROPERTY(Edit, Category = "Bones") Name from;
    // 대상의 본이다.
    ROCKS_PROPERTY(Edit, Category = "Bones") Name to;
};

} // namespace rocks
