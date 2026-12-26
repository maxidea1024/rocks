#pragma once

#include <Abilities/AbilityFailure.h>
#include <Abilities/AbilityHandle.h>
#include <Abilities/AbilityStartCause.h>
#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Object/AssetId.h>
#include <Tags/TagId.h>

namespace rocks {

namespace tags {
class TagIdSet;
} // namespace tags

enum class AbilityEventKind : uint8 {
    // 받아서 쓸 준비가 되었다.
    Granted,
    // 뺐다. 읽거나 만들지 못한 능력이면 Granted 없이 이것만 온다.
    Removed,
    // 시작한다. 능력의 OnActivate를 부르기 직전이다.
    Activated,
    // Ability::Commit으로 비용을 내고 재사용 대기를 걸었다. 비용이나 대기를 들은 쪽이 능력을
    // 끝냈으면 Ended보다 뒤에 온다.
    Committed,
    // 시작하지 못했다.
    Failed,
    // 끝났다. Activated마다 한 번 온다.
    Ended,
};

// 능력의 알림이다(Docs/Design/Abilities 6.4절). 참조는 부르는 동안만 유효하다.
struct AbilityEvent {
    AbilityEventKind kind = AbilityEventKind::Granted;
    AbilityHandle ability{};
    // 능력의 에셋이다.
    AssetId definition{};
    // 능력의 태그와, 부여할 때 더한 태그다. 아직 읽고 있거나 읽지 못한 능력이면 null이다. 읽은
    // 능력이면 Removed에도 있다.
    const tags::TagIdSet* tags = nullptr;
    // 시작시킨 것이다. Activated와 Failed일 때만 정해진다.
    AbilityStartCause cause = AbilityStartCause::Code;
    // Failed일 때만 정해진다.
    AbilityFailure failure = AbilityFailure::None;
    // Failed일 때만 있다. 엔진의 까닭 태그가 먼저이고 능력이 더한 것이 뒤다.
    Span<const tags::TagId> reasons{};
    // Ended일 때, 스스로 끝내지 않고 취소되었는지다.
    bool cancelled = false;
};

} // namespace rocks
