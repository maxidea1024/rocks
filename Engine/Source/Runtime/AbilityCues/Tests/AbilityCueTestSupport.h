#pragma once

#include "../../Abilities/Tests/AbilityEffectTestSupport.h"

#include <AbilitiesTestFixtures/TestCueElement.generated.h>
#include <AbilitiesTestFixtures/TestCueElement.h>
#include <AbilityCues/AbilityCue.generated.h>
#include <AbilityCues/AbilityCue.h>
#include <AbilityCues/AbilityCueList.h>
#include <AbilityCues/CueElement.generated.h>

// 연출 에셋을 만드는 시험의 환경이다(Docs/Design/Abilities 11.4절).
namespace rocks::ability_test {

// 연출 에셋을 만드는 에셋 Registry다. 태그는 EffectScene의 것이다.
struct CueScene : EffectScene {
    using EffectScene::EffectScene;

    // 새 패키지의 대표 에셋인 연출 에셋이다. 빈 이름이면 태그가 없다.
    ObjectHandle Cue(StringView tag) noexcept {
        const ObjectHandle made = Representative(TypeIdOf<AbilityCue>());
        EditCue(made).tag = Tag(tag);
        return made;
    }

    AbilityCue& EditCue(ObjectHandle cue) noexcept {
        return Get<AbilityCue>(cue);
    }

    ObjectRefArray<CueElement>& ListOf(ObjectHandle cue, AbilityCueList list) noexcept {
        AbilityCue& data = EditCue(cue);
        ObjectRefArray<CueElement>* const lists[AbilityCueListCount] = {
            &data.started, &data.loop, &data.executed, &data.removed};
        return *lists[static_cast<usize>(list)];
    }

    // cue의 list 끝에 항목 T를 더한다.
    template <class T>
    T& AddElementOf(ObjectHandle cue, AbilityCueList list) noexcept {
        const ObjectHandle made = Sub<T>(cue);
        Append<AbilityCue>(cue, ListOf(cue, list), made);
        return Get<T>(made);
    }

    // cue의 list 끝에 시험 항목을 더한다.
    abilities_fixture::TestCueElement& AddElement(ObjectHandle cue, AbilityCueList list) noexcept {
        return AddElementOf<abilities_fixture::TestCueElement>(cue, list);
    }
};

} // namespace rocks::ability_test
