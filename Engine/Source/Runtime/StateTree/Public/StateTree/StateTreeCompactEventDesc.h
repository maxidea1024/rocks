#pragma once

#include <Meta/TypeSchema.h>
#include <Tags/Tag.h>

namespace rocks {

// template이 가진 event 서술이다(UE FCompactEventDesc — Docs/Design/StateTree 9.3절). payload 형식
// 등록은 template BindingTypes가 붙잡는다.
struct StateTreeCompactEventDesc {
    tags::Tag tag;
    // 비면 payload를 보지 않는다.
    TypeId payloadType;
};

} // namespace rocks
