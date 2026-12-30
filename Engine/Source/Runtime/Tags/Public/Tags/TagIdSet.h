#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Tags/TagDictionary.h>
#include <Tags/TagId.h>

namespace rocks::tags {

// 실행 중 태그 집합이다(Docs/Design/TagDictionary.ko.md 5절, UE FGameplayTagContainer 대응).
// 명시 태그(정렬)와, 명시 태그와 그 모든 조상(닫힘 — UE ParentTags 캐시)을 함께 갖는다. 그래서
// 부모 포함 판정(Has)이 이진 탐색 한 번이다.
//
// 사용 예:
//   TagIdSet state(dictionary, allocator);
//   if (auto added = state.TryAdd(dictionary.Find("Status.Stunned")); !added) { ... }
//   state.Has(dictionary.Find("Status"));            // true — 하위 태그가 있다
//   state.HasExact(dictionary.Find("Status"));       // false — 명시하지 않았다
//
// 계약: 사전은 이 집합보다 오래 산다. 태그 인자는 그 사전의 번호(0은 판정에서 false, Add·Remove
// 에서는 Fatal)다. 다른 사전의 집합끼리 비교하면 Fatal이다. 한 집합을 여러 스레드가 함께 바꾸지
// 않는다(읽기만이면 함께 읽어도 된다).
class ROCKS_TAGS_API TagIdSet {
public:
    TagIdSet(const TagDictionary& dictionary, Allocator& allocator) noexcept;
    TagIdSet(TagIdSet&&) noexcept = default;
    TagIdSet& operator=(TagIdSet&&) noexcept = default;
    TagIdSet(const TagIdSet&) = delete;
    TagIdSet& operator=(const TagIdSet&) = delete;
    ~TagIdSet() = default;

    const TagDictionary& Dictionary() const noexcept {
        return *dictionary_;
    }

    // 명시 태그를 더한다. 새로 더했으면 true, 이미 있었으면 false다.
    // 오류: 할당 실패(OutOfMemory) — 실패하면 집합은 바뀌지 않는다.
    Result<bool> TryAdd(TagId tag) noexcept;

    // other와 같은 집합으로 바꾼다. 같은 사전이어야 한다(아니면 Fatal). 오류: 할당 실패 — 집합은
    // 바뀌지 않는다.
    Result<void> TryCopyFrom(const TagIdSet& other) noexcept;

    // 명시 태그를 뺀다(닫힘은 남은 명시 태그로 줄인다 — 할당 없음). 뺐으면 true다.
    bool Remove(TagId tag) noexcept;

    void Clear() noexcept;

    // 명시 태그 수다.
    usize Count() const noexcept {
        return explicit_.Size();
    }

    bool IsEmpty() const noexcept {
        return explicit_.IsEmpty();
    }

    // 명시 태그다(번호 순 — 같은 사전이면 이름 순).
    Span<const TagId> Tags() const noexcept {
        return explicit_.View();
    }

    // 명시 태그와 그 조상이다(번호 순).
    Span<const TagId> TagsWithParents() const noexcept {
        return closure_.View();
    }

    // tag가 명시 태그이거나 명시 태그의 조상인지다(UE HasTag — 집합의 `A.B.C`는 `A.B`를 갖는다).
    bool Has(TagId tag) const noexcept;

    // tag가 명시 태그인지다(UE HasTagExact).
    bool HasExact(TagId tag) const noexcept;

    // other의 명시 태그 중 하나라도 Has인지다. other가 비면 false다(UE HasAny).
    bool HasAny(const TagIdSet& other) const noexcept;

    // other의 명시 태그가 모두 Has인지다. other가 비면 true다(UE HasAll).
    bool HasAll(const TagIdSet& other) const noexcept;

    // HasAny·HasAll의 HasExact 판정판이다.
    bool HasAnyExact(const TagIdSet& other) const noexcept;
    bool HasAllExact(const TagIdSet& other) const noexcept;

private:
    void CheckTag(TagId tag) const noexcept;
    void CheckSameDictionary(const TagIdSet& other) const noexcept;

    const TagDictionary* dictionary_;
    Array<TagId> explicit_;
    Array<TagId> closure_;
};

} // namespace rocks::tags
