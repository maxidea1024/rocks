#pragma once

#include <Object/ObjectAccessContext.h>

namespace rocks {

class ObjectRegistry;

// 객체가 든 registry와 그 접근 문맥이다(StateTreeObjectAccess::HomeOf). World의 객체와 로드된
// 에셋은 서로 다른 registry에 있다.
struct StateTreeObjectHome {
    ObjectRegistry* registry = nullptr;
    ObjectAccessContext access;
};

} // namespace rocks
