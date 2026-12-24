#pragma once

#include "AbilityListTestSupport.h"

#include <Abilities/AbilityEventData.h>
#include <Base/Types.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/Fatal.h>
#include <stdio.h>

// 능력 task 시험의 환경이다(Docs/Design/Abilities 7.1절).
namespace rocks::ability_test {

// 끝내 줄 때까지 도는 능력 하나를 받은 컴포넌트다. 함수가 불린 것을 글로 적는다.
struct AbilityTaskScene : AbilityListScene {
    static constexpr usize NoteBytes = 256;

    AbilityTaskScene() noexcept {
        const ObjectHandle definition = Definition();
        Edit(definition).retrigger = true;
        ability = Give(definition);
        if (!Started(ability)) {
            platform::Fatal("Test ability did not start");
        }
    }

    // 도는 능력이다.
    TestAbility& Running() noexcept {
        return Object(ability);
    }

    void Note(StringView word) noexcept {
        if (!notes.IsEmpty()) {
            (void)notes.TryAppend(" ");
        }

        (void)notes.TryAppend(word);
    }

    // 지난 확인 뒤 적은 것이 정확히 expected인지다. 본 것은 비운다.
    bool Noted(StringView expected) noexcept {
        const bool matched = notes.View() == expected;
        if (!matched) {
            (void)notes.TryAppend("\n");
            printf("  noted: %.*s", static_cast<int>(notes.View().ByteCount()),
                   notes.View().Data());
        }

        notes.Clear();
        return matched;
    }

    // word를 적는 함수다.
    auto Noting(StringView word) noexcept {
        return [this, word]() noexcept { Note(word); };
    }

    void Frame(double seconds = AbilityScene::FrameSeconds) noexcept {
        if (!world.Frame(seconds)) {
            platform::Fatal("Test world did not tick");
        }
    }

    void Send(StringView tag) noexcept {
        AbilityEventData event;
        event.tag = world.Tag(tag);
        if (!Abilities().SendEvent(event)) {
            platform::Fatal("Test event could not be sent");
        }
    }

    void RemoveOwned(StringView tag) noexcept {
        if (!Abilities().RemoveLooseTag(world.Tag(tag))) {
            platform::Fatal("Test tag could not be removed");
        }
    }

    StringBuilder<NoteBytes> notes{world.system};
    AbilityHandle ability;
};

} // namespace rocks::ability_test
