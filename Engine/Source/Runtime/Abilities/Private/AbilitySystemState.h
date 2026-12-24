#pragma once

#include "AbilityWatchList.h"
#include "AttributeTable.h"
#include "TagCountMap.h"

#include <Abilities/AttributeChange.h>
#include <Abilities/TagCountChange.h>
#include <Abilities/TagWatchKind.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>

namespace rocks {

class AbilitySystemComponent;

namespace detail {

struct TagWatchKey {
    tags::TagId tag{};
    TagWatchKind kind = TagWatchKind::Presence;
};

// AbilitySystemComponent가 World에 있는 동안의 상태다. 컴포넌트가 등록될 때 만들고 떠날 때 닫는다.
// 알림을 보내는 동안에는 그쪽도 함께 쥔다.
class ROCKS_ABILITIES_API AbilitySystemState : public EnableSharedFromThis<AbilitySystemState> {
public:
    // Flush 한 번이 보내는 알림의 한도다. 넘으면 감시자들이 서로를 끝없이 부르는 것이다.
    static constexpr uint32 MaxNotifications = 1024;

    // dictionary가 null이면 태그를 쓰지 않는 World다.
    AbilitySystemState(AbilitySystemComponent& component, const tags::TagDictionary* dictionary,
                       Allocator& allocator) noexcept;

    AttributeTable& Attributes() noexcept {
        return attributes_;
    }

    const AttributeTable& Attributes() const noexcept {
        return attributes_;
    }

    // 태그 사전이 없으면 null이다.
    TagCountMap* Tags() noexcept {
        return tags_.HasValue() ? &tags_.Value() : nullptr;
    }

    const TagCountMap* Tags() const noexcept {
        return tags_.HasValue() ? &tags_.Value() : nullptr;
    }

    AbilityWatchList<AttributeKey, AttributeChange>& AttributeWatches() noexcept {
        return attributeWatches_;
    }

    AbilityWatchList<TagWatchKey, TagCountChange>& TagWatches() noexcept {
        return tagWatches_;
    }

    // 모인 알림을 차례로 보낸다. 보내는 가운데나 묶음의 hook 안에서 부르면 바깥의 것이 이어서
    // 보낸다.
    void Flush() noexcept;

    // 컴포넌트가 World를 떠난다.
    void Close() noexcept;

private:
    bool NotifyTag() noexcept;
    bool NotifyAttribute() noexcept;

    AbilitySystemComponent& component_;
    AttributeTable attributes_;
    Optional<TagCountMap> tags_;
    AbilityWatchList<AttributeKey, AttributeChange> attributeWatches_;
    AbilityWatchList<TagWatchKey, TagCountChange> tagWatches_;
    bool flushing_ = false;
};

// 시험과 이 모듈의 안쪽 코드가 컴포넌트의 상태에 닿는 길이다.
struct ROCKS_ABILITIES_API AbilitySystemAccess {
    // 등록되지 않은 컴포넌트면 null이다.
    static AbilitySystemState* State(AbilitySystemComponent& component) noexcept;
};

} // namespace detail
} // namespace rocks
