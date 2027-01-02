#pragma once

#include <Base/Types.h>
#include <Object/ObjectHandle.h>
#include <World/Physics/HitResult.h>

namespace rocks {

// 컴포넌트의 인스턴스 하나다. 다시 적용할 때 지금 다루는 식생 자신을 질의에서 뺀다. component가
// null이면 아무것도 가리키지 않는다.
struct FoliageSurfaceItem {
    friend bool operator==(const FoliageSurfaceItem&, const FoliageSurfaceItem&) = default;

    ObjectHandle component;
    // 인스턴스 번호다. 인스턴스가 없는 컴포넌트면 NoBodyIndex다.
    int32 item = NoBodyIndex;
};

} // namespace rocks
