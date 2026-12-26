#pragma once

#include <Base/Types.h>
#include <Object/ObjectHandle.h>
#include <Object/TypeLease.h>

namespace rocks::detail {

class AttributeTable;

// 컴포넌트에 붙은 묶음 하나다.
struct AttributeSetRecord {
    // 클래스다. 스크립트를 다시 읽으면 새 것으로 바뀐다(AttributeTable::Refresh).
    TypeLease type;
    ObjectHandle object;
    // 이 묶음이 붙은 컴포넌트의 수치다.
    AttributeTable* table = nullptr;
    // Sparks 클래스다. World가 만들고 없앤다.
    bool isScript = false;
    // 아래 둘을 비운 World::ScriptRevision이다.
    uint32 scriptRevision = 0;
    // 답하지 못했다고 이미 알린 함수다. AttributeScriptFunction마다 한 자리다.
    uint32 reportedScripts = 0;
    // 다시 읽은 클래스에 생긴 수치를 찾았다고 이미 알렸다.
    bool reportedUnattached = false;
    // type이 바뀌었으면 붙일 때의 클래스다. 없어진 필드의 이름과 수치의 필드 형식이 살아 있게
    // 한다.
    TypeLease attached{};
};

} // namespace rocks::detail
