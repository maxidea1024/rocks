#pragma once

#include <Object/ObjectHandle.h>
#include <Object/TypeLease.h>

namespace rocks::detail {

class AttributeTable;

// 컴포넌트에 붙은 묶음 하나다.
struct AttributeSetRecord {
    // 필드 이름과 클래스가 묶음이 붙어 있는 동안 살아 있게 한다.
    TypeLease type;
    ObjectHandle object;
    // 이 묶음이 붙은 컴포넌트의 수치다.
    AttributeTable* table = nullptr;
    // Sparks 클래스다. World가 만들고 없앤다.
    bool isScript = false;
    // 스크립트가 답하지 못했다고 이미 알렸다.
    bool reportedScript = false;
};

} // namespace rocks::detail
