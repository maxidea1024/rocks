#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::tags {

// 태그 목록을 어떻게 맞춰 보는지다(UE EGameplayContainerMatchType — 값 순서 그대로,
// Docs/Design/TagDictionary.ko.md 5절). behavior tree CheckGameplayTagsOnActor decorator 같은
// 판정 노드가 속성으로 쓴다.
ROCKS_ENUM()
enum class TagMatchType : uint8 {
    // 목록의 태그를 하나라도 가지면 참이다(빈 목록은 거짓).
    Any = 0,
    // 목록의 태그를 모두 가지면 참이다(빈 목록은 참).
    All = 1,
};

} // namespace rocks::tags
