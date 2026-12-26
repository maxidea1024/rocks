#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Tags/TagId.h>
#include <Tags/TagQuery.h>

namespace rocks {

namespace tags {
class TagDictionary;
} // namespace tags

namespace detail {

// source를 빈 query에 베끼고 그 태그의 번호를 tags에 더한다. 오류: 비었거나 모양이 깨졌거나
// dictionary에 없는 태그가 있으면 InvalidArgument, 할당 실패.
Result<void> CopyTagQuery(const tags::TagQuery& source, const tags::TagDictionary& dictionary,
                          tags::TagQuery& query, Array<tags::TagId>& tags) noexcept;

} // namespace detail
} // namespace rocks
