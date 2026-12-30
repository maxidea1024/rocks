#pragma once

#include <Abilities/TagCountChange.h>
#include <Core/Containers/HashMap.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Tags/TagDictionary.h>
#include <Tags/TagIdSet.h>

namespace rocks::detail {

// 태그를 준 쪽이다. 몫을 따로 세어 코드가 효과나 능력의 태그를 지우지 못한다(Docs/Design/Abilities
// 2.5절).
enum class TagGrant : uint8 {
    // 코드가 걸었다.
    Loose,
    // 살아 있는 효과가 준다.
    Effect,
    // 도는 능력이 준다.
    Ability,
};

// 태그마다 몇 번 받았는지 센다(UE FGameplayTagCountContainer). 태그 하나를 더하면 조상의 수도
// 오른다. 바뀐 태그는 알림을 꺼낼 때까지 모인다. 그 사이에 원래 수로 돌아온 태그는 알림이 없다.
//
// 사용 예:
//   TagCountMap map(dictionary, allocator);
//   (void)map.TryAdd(stunned, TagGrant::Effect);
//   while (const Optional<TagCountChange> change = map.PopChange()) { Notify(change.Value()); }
//
// 계약: 사전은 이 값보다 오래 산다. 태그 인자는 그 사전의 번호다(Contains — 아니면 Fatal).
class ROCKS_ABILITIES_API TagCountMap {
public:
    TagCountMap(const tags::TagDictionary& dictionary, Allocator& allocator) noexcept;

    // tag를 count번 준다. 오류: 할당 실패, 수가 넘치면 Overflow. 실패하면 수는 그대로다.
    Result<void> TryAdd(tags::TagId tag, TagGrant grant, uint32 count = 1) noexcept;

    // 그 쪽이 준 것을 count번까지 뺀다. 할당하지 않는다. 반환: 실제로 뺀 수.
    uint32 Remove(tags::TagId tag, TagGrant grant, uint32 count = 1) noexcept;

    // tag와 그 하위 태그를 받은 수다.
    uint32 Count(tags::TagId tag) const noexcept;

    // 마지막으로 PopChange가 알린 Count다.
    uint32 ReportedCount(tags::TagId tag) const noexcept;

    // 그 쪽이 바로 tag에 준 수다. 하위 태그는 세지 않는다.
    uint32 GrantedCount(tags::TagId tag, TagGrant grant) const noexcept;

    // 바로 받은 태그의 집합이다.
    const tags::TagIdSet& Owned() const noexcept {
        return owned_;
    }

    const tags::TagDictionary& Dictionary() const noexcept {
        return owned_.Dictionary();
    }

    // 받은 태그의 집합이 바뀔 때마다 오른다. 수만 바뀌면 그대로다.
    uint64 Revision() const noexcept {
        return revision_;
    }

    // 받은 수가 바뀔 때마다 오른다.
    uint64 CountRevision() const noexcept {
        return countRevision_;
    }

    // 다음 바뀐 태그다. 바뀐 순서대로다. 없으면 비었다.
    Optional<TagCountChange> PopChange() noexcept;

    // 남은 알림을 버린다. 지금 수를 알린 것으로 본다.
    bool DropChanges() noexcept;

private:
    struct Entry {
        uint32 loose = 0;
        uint32 effect = 0;
        uint32 ability = 0;
        // 하위 태그까지 받은 수다.
        uint32 total = 0;
        // 마지막으로 알린 total이다.
        uint32 reported = 0;
        // 알림을 기다리는 다음 태그다. 0이면 끝이다.
        uint32 nextPending = 0;
        bool pending = false;
    };

    static uint32 Entry::* GrantField(TagGrant grant) noexcept;
    void CheckTag(tags::TagId tag) const noexcept;
    void MarkPending(tags::TagId tag, Entry& entry) noexcept;

    tags::TagIdSet owned_;
    // 한 번이라도 받은 태그와 그 조상이다. 수가 0이 되어도 남긴다. 그래서 빼기가 할당하지 않는다.
    HashMap<uint32, Entry> entries_;
    uint64 revision_ = 0;
    uint64 countRevision_ = 0;
    uint32 firstPending_ = 0;
    uint32 lastPending_ = 0;
};

} // namespace rocks::detail
