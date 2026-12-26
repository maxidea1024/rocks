#pragma once

#include "../EffectSpecState.h"

#include <Abilities/Save/AbilitySavedCallerValue.h>
#include <Abilities/Save/AbilitySavedObject.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <Tags/TagDictionary.h>
#include <Tags/TagIdSet.h>
#include <Tags/Tag.h>

namespace rocks {

class AbilitySystemComponent;

namespace detail {

// 능력 상태의 저장 값과 실행 값 사이의 변환이다(Docs/Design/Abilities 10.1절). 저장한 것과 다른
// World의 다른 Actor에 복구할 수 있다.
struct AbilitySavedValues {
    // component가 가리키는 object를 적는다. 사라졌거나 World 밖의 객체면 None이다. 오류: 할당 실패.
    static Result<void> SaveObject(const AbilitySystemComponent& component, ObjectHandle object,
                                   AbilitySavedObject& out) noexcept;

    // component에서 saved가 가리키는 객체다. 없으면 null이다. 오류: 할당 실패.
    static Result<ObjectHandle> FindObject(const AbilitySystemComponent& component,
                                           const AbilitySavedObject& saved) noexcept;

    // values를 out 끝에 더한다. 오류: 할당 실패.
    static Result<void> SaveCallerValues(const AbilitySystemComponent& component,
                                         const tags::TagDictionary& dictionary,
                                         Span<const EffectSpecState::CallerValue> values,
                                         Allocator& allocator,
                                         Array<AbilitySavedCallerValue>& out) noexcept;

    // saved를 out 끝에 더한다. 사전에 없는 태그로 넣은 값과 유한하지 않은 값은 뺀다. 뺀 태그의 수를
    // skippedTags에 더한다. 오류: 할당 실패, 이름을 만들 수 없으면 그 오류.
    static Result<void> ReadCallerValues(const AbilitySystemComponent& component,
                                         const tags::TagDictionary& dictionary,
                                         const Array<AbilitySavedCallerValue>& saved,
                                         Array<EffectSpecState::CallerValue>& out,
                                         uint32& skippedTags) noexcept;

    // out을 saved의 태그로 바꾼다. 사전에 없는 태그의 수를 skippedTags에 더한다. 오류: 할당 실패.
    static Result<void> ReadTags(const tags::TagSet& saved, tags::TagIdSet& out,
                                 uint32& skippedTags) noexcept;
};

} // namespace detail
} // namespace rocks
