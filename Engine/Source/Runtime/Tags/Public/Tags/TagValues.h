#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <Tags/Tag.h>
#include <Tags/TagDictionary.h>
#include <Tags/TagId.h>
#include <Tags/TagIdSet.h>

// 저장 값(Tag·TagSet)과 실행 값(TagId·TagIdSet) 사이 변환이다(Docs/Design/TagDictionary.ko.md
// 6절).
//
// 모르는 id(사전에 없는 태그 — 지운 태그나 다른 프로젝트의 데이터)는 실행 값에서 빠질 뿐 저장
// 값에서 지우지 않는다(UE 5.5부터 읽기 때 모르는 태그를 지우지 않는 것과 같다). 호출자가 수를 보고
// 경고한다.
//
// 사용 예:
//   TagIdSet state(dictionary, allocator);
//   auto unknown = TryToTagIdSet(dictionary, actorData.tags, state);
//   if (!unknown) { ... }                       // 할당 실패
//   if (unknown.Value() != 0) { Log::Warning(...); }
namespace rocks::tags {

// 저장 태그의 번호다. 빈 값이나 모르는 id면 0이다.
ROCKS_TAGS_API TagId Resolve(const TagDictionary& dictionary, const Tag& tag) noexcept;

// 번호의 저장 값이다. 0이면 빈 Tag다. tag는 0이거나 dictionary의 번호다(범위 밖은 Fatal).
ROCKS_TAGS_API Tag FromTagId(const TagDictionary& dictionary, TagId tag) noexcept;

// out을 비우고 tags의 태그를 넣는다. out은 dictionary의 집합이어야 한다(아니면 Fatal). 건너뛴
// 모르는 id 수(빈 값 포함)를 돌려준다.
// 오류: 할당 실패(OutOfMemory) — out은 그때까지 넣은 태그만 갖는다.
ROCKS_TAGS_API Result<uint32> TryToTagIdSet(const TagDictionary& dictionary, const TagSet& tags,
                                            TagIdSet& out) noexcept;

// out.tags를 set의 명시 태그(번호 순)로 바꾼다.
// 오류: 할당 실패(OutOfMemory) — out.tags는 비어 있을 수 있다.
ROCKS_TAGS_API Result<void> TryFromTagIdSet(const TagIdSet& set, TagSet& out) noexcept;

// tags에 tag이거나 그 하위 태그가 있는지다(부모 포함 — TagIdSet::Has와 같은 뜻). 원소마다 id를
// 찾으므로 느리다 — 편집기·도구용이고 게임 코드는 TagIdSet으로 바꿔 판정한다. tag가 0이면 false다.
ROCKS_TAGS_API bool HasTag(const TagDictionary& dictionary, const TagSet& tags, TagId tag) noexcept;

// tags에 tag 자신이 있는지다(TagIdSet::HasExact와 같은 뜻). 그 밖은 HasTag와 같다.
ROCKS_TAGS_API bool HasTagExact(const TagDictionary& dictionary, const TagSet& tags,
                                TagId tag) noexcept;

// other의 태그를 하나라도·모두 가졌는지다(TagIdSet의 같은 이름과 같은 뜻, exact면 그 태그 자신).
// 비면 Any는 거짓, All은 참이다. 사전에 없는 태그는 아무도 갖지 않은 것이다 — other에 하나라도
// 있으면 All은 거짓이다(TryToTagIdSet이 빼고 바꾼 집합과 다른 점). 느린 까닭은 HasTag와 같다.
ROCKS_TAGS_API bool HasAnyTag(const TagDictionary& dictionary, const TagSet& tags,
                              const TagSet& other, bool exact) noexcept;
ROCKS_TAGS_API bool HasAllTags(const TagDictionary& dictionary, const TagSet& tags,
                               const TagSet& other, bool exact) noexcept;

} // namespace rocks::tags
