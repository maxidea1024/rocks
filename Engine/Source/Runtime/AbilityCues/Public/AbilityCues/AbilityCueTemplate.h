#pragma once

#include <AbilityCues/AbilityCueIssue.h>
#include <AbilityCues/AbilityCueList.h>
#include <AbilityCues/CueActorSettings.h>
#include <AbilityCues/CueConditionTemplate.h>
#include <AbilityCues/CueElementTemplate.h>
#include <AbilityCues/CuePlacementTemplate.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectHandle.h>
#include <Tags/TagId.h>

namespace rocks {

class ObjectRegistry;

// AbilityCue 에셋의 실행 사본이다(Docs/Design/Abilities 8.4절). World는 에셋 객체 대신 이것을 쓴다.
// 만든 뒤에는 바뀌지 않는다.
struct AbilityCueTemplate {
    AbilityCueTemplate(const tags::TagDictionary& dictionary, Allocator& allocator) noexcept
        : condition(dictionary, allocator), placement(allocator),
          lists{Array<CueElementTemplate>(allocator), Array<CueElementTemplate>(allocator),
                Array<CueElementTemplate>(allocator), Array<CueElementTemplate>(allocator)} {
    }

    const Array<CueElementTemplate>& List(AbilityCueList list) const noexcept {
        return lists[static_cast<usize>(list)];
    }

    AssetId asset{};
    tags::TagId tag{};
    bool callParent = false;
    CueConditionTemplate condition;
    CuePlacementTemplate placement;
    // AbilityCueList 순서다.
    Array<CueElementTemplate> lists[AbilityCueListCount];
    // type이 비면 Actor를 쓰지 않는다.
    CueActorSettings actor{};
};

// 에셋 cue를 읽어 실행 사본을 만든다. 잘못을 찾으면 issues에 모두 더하고 null을 돌려준다. 쿠킹
// 검사도 이것을 부른다. dictionary와 allocator는 사본보다 오래 산다. 오류: cue를 읽지 못함(다른
// 타입이면 TypeMismatch), 할당 실패.
//
// 사용 예:
//   Array<AbilityCueIssue> issues(allocator);
//   auto made = MakeAbilityCueTemplate(assets, access, cue, dictionary, allocator, issues);
//   if (made && !made.Value()) { /* issues를 알린다 */ }
ROCKS_ABILITYCUES_API Result<SharedPtr<const AbilityCueTemplate>>
MakeAbilityCueTemplate(ObjectRegistry& assets, const ObjectAccessContext& access, ObjectHandle cue,
                       const tags::TagDictionary& dictionary, Allocator& allocator,
                       Array<AbilityCueIssue>& issues) noexcept;

} // namespace rocks
