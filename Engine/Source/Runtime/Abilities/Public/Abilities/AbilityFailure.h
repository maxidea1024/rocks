#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>
#include <Tags/TagId.h>

namespace rocks {

namespace tags {
class TagDictionary;
} // namespace tags

// 능력이 시작하지 않은 까닭이다(Docs/Design/Abilities 6.4절).
ROCKS_ENUM(ScriptType)
enum class AbilityFailure : uint8 {
    None,
    // 능력의 에셋을 아직 읽고 있다.
    NotReady,
    // 몸 Actor가 없다.
    NoAvatar,
    // SetActivationInhibited로 시작을 모두 막았다.
    Inhibited,
    // 이미 돌고 있다.
    AlreadyActive,
    // 재사용 대기가 끝나지 않았다.
    Cooldown,
    // 비용을 낼 수 없다. 비용의 수치가 없거나 셈하지 못한 것도 그렇다.
    Cost,
    // 능력이나 게임이 이 능력의 태그를 막았거나, 소유자가 있으면 안 되는 태그를 가졌다.
    TagsBlocked,
    // 소유자에게 있어야 하는 태그가 없다.
    TagsMissing,
    // 게임이 능력의 inputTag를 막았다(AbilitySystemComponent::BlockInput).
    InputBlocked,
    // 능력의 CanActivate가 거절했거나, 능력들이 서로를 너무 깊이 시작했다.
    Rejected,
    // 시작하는 사이나 비용을 내는 사이에 다른 것이 끝냈다.
    Cancelled,
};

// 이름이다(정적 문자열). 예: "TagsBlocked".
ROCKS_ABILITIES_API const char* AbilityFailureName(AbilityFailure failure) noexcept;

// 까닭의 태그다. 예: Ability.ActivateFail.TagsBlocked. 엔진이 정하므로 게임이 적지 않아도 사전에
// 있다. None이거나 dictionary에 없으면 비었다.
ROCKS_ABILITIES_API tags::TagId AbilityFailureTag(const tags::TagDictionary& dictionary,
                                                  AbilityFailure failure) noexcept;

} // namespace rocks
