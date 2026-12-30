#pragma once

#include <Core/Guid.h>
#include <Ignis/BakeTargetLevel.h>

namespace rocks::bake_extract {

// 대상 Level의 순서다: 에셋 id, 인스턴스 Guid.
inline bool BakeTargetLevelLess(const BakeTargetLevel& left,
                                const BakeTargetLevel& right) noexcept {
    if (!(left.level == right.level)) {
        return GuidLess(left.level.value, right.level.value);
    }

    return GuidLess(left.levelInstance, right.levelInstance);
}

} // namespace rocks::bake_extract
