#pragma once

#include <Object/ObjectHandle.h>
#include <Object/TypeLease.h>

namespace rocks::detail {

// 컴포넌트에 붙은 묶음 하나다.
struct AttributeSetRecord {
    // 필드 이름과 클래스가 묶음이 붙어 있는 동안 살아 있게 한다.
    TypeLease type;
    ObjectHandle object;
};

} // namespace rocks::detail
