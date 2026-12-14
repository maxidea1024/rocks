#pragma once

#include "Values/ValueOrBlackboardKeyRules.h"

#include <Base/Guid.h>
#include <Core/Guid.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Tags/TagDictionary.h>
#include <World/World.h>

// 태그 노드 설명 글자 도우미다(Docs/Design/AiRuntime 8.19절). template은 사전 없이 만들므로 정적
// 설명은 안정 id 글자이고, 실행 값 설명은 World 사전의 이름이다.
namespace rocks::bt_tag_text {

// 태그 안정 id 글자를 붙인다(빈 id는 None).
inline Result<void> AppendTagId(String& out, const Guid& tag) noexcept {
    if (tag == Guid{}) {
        return out.TryAppend("None");
    }

    return value_or_key::AppendFormatted(out, "{}", tag);
}

// World 사전의 태그 이름을 붙인다(빈 id는 None, 사전이 없거나 사전에 없는 태그는 안정 id 글자).
inline Result<void> AppendTagName(String& out, const World& world, const Guid& tag) noexcept {
    const tags::TagDictionary* dictionary = world.Tags();
    if (tag == Guid{} || dictionary == nullptr) {
        return AppendTagId(out, tag);
    }

    const tags::TagId id = dictionary->FindById(tag);
    if (!id.IsValid()) {
        return AppendTagId(out, tag);
    }

    return out.TryAppend(dictionary->Name(id));
}

} // namespace rocks::bt_tag_text
