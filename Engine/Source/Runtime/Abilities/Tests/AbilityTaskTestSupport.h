#pragma once

#include "AbilityListTestSupport.h"

#include <Abilities/AbilityEventData.h>
#include <Base/InitializerList.h>
#include <Base/Types.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/Fatal.h>
#include <Tags/TagQuery.h>
#include <Tags/TagQueryBuilder.h>
#include <stdio.h>

// 능력 task 시험의 환경이다(Docs/Design/Abilities 7.1절).
namespace rocks::ability_test {

// 끝내 줄 때까지 도는 능력 하나를 받은 컴포넌트다. 함수가 불린 것을 글로 적는다.
struct AbilityTaskScene : AbilityListScene {
    static constexpr usize NoteBytes = 256;

    explicit AbilityTaskScene(bool withPhysics = false) noexcept
        : AbilityListScene(WorldKind::Game, withPhysics) {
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

    // 능력 체계가 있는 다른 Actor다. 그 컴포넌트는 otherSystem이다.
    ObjectHandle Other() noexcept {
        const ObjectHandle actor = world.Spawn();
        otherSystem = world.Give(actor);
        return actor;
    }

    tags::TagQuery Query(tags::TagQueryExpressionType type,
                         std::initializer_list<StringView> names) noexcept {
        tags::TagQuery query(world.system);
        tags::TagQueryBuilder builder(query);
        builder.Begin(type);
        for (const StringView name : names) {
            builder.Add(assets.Tag(name));
        }

        if (!builder.End().Finish()) {
            platform::Fatal("Test query could not be made");
        }

        return query;
    }

    StringBuilder<NoteBytes> notes{world.system};
    AbilityHandle ability;
    ObjectHandle otherSystem{};
};

} // namespace rocks::ability_test
