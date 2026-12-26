#pragma once

#include <AbilityCues/CueActorSettings.h>
#include <AbilityCues/CueCondition.h>
#include <AbilityCues/CueElement.h>
#include <AbilityCues/CuePlacement.h>
#include <AssetRuntime/Package.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefArray.h>
#include <Tags/Tag.h>

namespace rocks {

// 연출 신호 태그 하나가 무엇을 보이고 들려주는지다(UE AGameplayCueNotify_Looping과
// UGameplayCueNotify_Burst — Docs/Design/Abilities 8.4절). 능력과 효과는 태그만 보내므로 연출을
// 바꿔도 게임 규칙은 그대로다. 태그는 에셋마다 다르다. 폴더와 상관없이 모두 찾아 쓰고, 쿠킹 규칙에
// 적지 않아도 쿠킹한다.
//
// 예(불이 붙는다): tag = AbilityCue.Burn
//     started = [점화 소리], loop = [불꽃 이펙트, 타는 소리], removed = [연기]
// 예(한 번 터진다): tag = AbilityCue.Explosion, executed = [폭발 이펙트, 폭발 소리]
//
// 스레드: 에셋 객체 Registry의 소유 스레드 전용이다.
ROCKS_CLASS()
class ROCKS_ABILITYCUES_API AbilityCue final : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit AbilityCue(Allocator& allocator) noexcept
        : condition(allocator), started(allocator), loop(allocator), executed(allocator),
          removed(allocator) {
    }

    // 맡은 신호다. 하위 태그에 에셋이 없으면 그 신호도 이 에셋이 낸다.
    ROCKS_PROPERTY(Edit, Category = "Cue") tags::Tag tag {};
    // 켜면 이 에셋을 낸 뒤 가장 가까운 조상 태그의 에셋도 낸다.
    ROCKS_PROPERTY(Edit, Category = "Cue") bool callParent = false;

    // 항목들이 함께 쓰는 조건과 자리다. 항목이 따로 정할 수 있다.
    ROCKS_PROPERTY(Edit, Category = "Defaults") CueCondition condition;
    ROCKS_PROPERTY(Edit, Category = "Defaults") CuePlacement placement {};

    // 붙은 순간 한 번 낸다.
    ROCKS_PROPERTY(Edit, Category = "Elements") ObjectRefArray<CueElement> started;
    // 붙어 있는 동안 켜 둔다.
    ROCKS_PROPERTY(Edit, Category = "Elements") ObjectRefArray<CueElement> loop;
    // 즉시 효과나 주기 효과가 실행될 때마다 낸다.
    ROCKS_PROPERTY(Edit, Category = "Elements") ObjectRefArray<CueElement> executed;
    // 떨어질 때 한 번 낸다. 대상이 사라져서 끝나면 내지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Elements") ObjectRefArray<CueElement> removed;

    // 움직임이나 코드가 있는 연출이다. 네 신호를 모두 받는다.
    ROCKS_PROPERTY(Edit, Category = "Actor") CueActorSettings actor {};
};

} // namespace rocks
