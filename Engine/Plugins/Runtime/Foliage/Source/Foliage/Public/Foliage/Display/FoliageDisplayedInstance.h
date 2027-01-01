#pragma once

#include <Base/Types.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// 식생 하나를 보이는 인스턴스다(FoliageWorldSubsystem::FindDisplayed의 답).
struct FoliageDisplayedInstance {
    // FoliageInstancedStaticMeshComponent다.
    ObjectHandle component;
    // 그 컴포넌트의 인스턴스 번호다. 충돌 결과의 HitResult::item과 같다.
    int32 index = 0;
};

} // namespace rocks
