#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 모듈 의존을 찾는 범위다(UE ENiagaraModuleDependencyScriptConstraint).
ROCKS_ENUM()
enum class PlumeModuleDependencyConstraint : uint8 {
    // 같은 단계 스크립트 안에서 찾는다.
    SameScript = 0,
    // 시스템·이미터의 모든 단계 스크립트에서 찾는다.
    AllScripts = 1,
};

} // namespace rocks
