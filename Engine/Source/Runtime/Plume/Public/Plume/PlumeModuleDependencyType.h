#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 모듈 의존의 방향이다(UE ENiagaraModuleDependencyType).
ROCKS_ENUM()
enum class PlumeModuleDependencyType : uint8 {
    // 의존 모듈이 이 모듈보다 앞에 있어야 한다.
    PreDependency = 0,
    // 의존 모듈이 이 모듈보다 뒤에 있어야 한다.
    PostDependency = 1,
};

} // namespace rocks
