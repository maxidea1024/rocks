#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Tags/TagIdSet.h>
#include <Tags/TagQuery.h>

namespace rocks::tags {

struct TagRequirements;

// 실행할 때 쓰는 태그 조건이다(Docs/Design/TagDictionary.ko.md 8.1절). required와 ignored는 사전의
// 번호로 풀고, 질의는 저장 값으로 두어 견줄 때 찾는다. 만든 뒤에는 바뀌지 않으므로 어느
// 스레드에서도 읽는다. 사전보다 오래 살지 못한다.
//
// 사용 예:
//   ResolvedTagRequirements conditions(dictionary, allocator);
//   auto unknown = conditions.Read(asset.targetTags);
//   if (!unknown) { return Result<void>::Failure(unknown.Error()); }
//   if (conditions.Matches(*owner.OwnedTags())) { ... }
class ROCKS_TAGS_API ResolvedTagRequirements {
public:
    // 늘 맞는 빈 조건이다.
    ResolvedTagRequirements(const TagDictionary& dictionary, Allocator& allocator) noexcept
        : required_(dictionary, allocator), ignored_(dictionary, allocator), query_(allocator) {
    }

    // source를 푼 것으로 바꾼다. 반환: 사전에 없는 태그의 수다. 0이 아니면 그 태그를 뺀 조건이라
    // 뜻이 달라질 수 있으므로, 부르는 쪽이 알리거나 쓰지 않는다. 오류: 질의의 모양이 깨졌으면
    // InvalidArgument, 할당 실패. 실패하면 빈 조건이 아닐 수 있으므로 버린다.
    Result<uint32> Read(const TagRequirements& source) noexcept;

    // source와 같은 조건으로 바꾼다. 같은 사전의 것이어야 한다(아니면 Fatal). 오류: 할당 실패.
    // 실패하면 빈 조건이 아닐 수 있으므로 버린다.
    Result<void> TryCopyFrom(const ResolvedTagRequirements& source) noexcept;

    bool IsEmpty() const noexcept {
        return required_.IsEmpty() && ignored_.IsEmpty() && query_.IsEmpty();
    }

    // tags가 조건에 맞는지다. 빈 조건은 늘 맞는다. 같은 사전의 집합이어야 한다(아니면 Fatal).
    bool Matches(const TagIdSet& tags) const noexcept;

    const TagIdSet& Required() const noexcept {
        return required_;
    }

    const TagIdSet& Ignored() const noexcept {
        return ignored_;
    }

    const TagQuery& Query() const noexcept {
        return query_;
    }

private:
    Result<void> CopyQuery(const TagQuery& source) noexcept;

    TagIdSet required_;
    TagIdSet ignored_;
    TagQuery query_;
};

} // namespace rocks::tags
