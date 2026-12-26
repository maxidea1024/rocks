#include "InitStateTestSupport.h"

#include <ModularGameplayTestFixtures/ModularGameplayTestFixtures.module.generated.h>
#include <Object/ObjectRegistry.h>
#include <stdio.h>
#include <string.h>

namespace rocks::test::init_state {

ROCKS_DEFINE_TAG(InitTestOne, "Test.InitState.One");
ROCKS_DEFINE_TAG(InitTestTwo, "Test.InitState.Two");
ROCKS_DEFINE_TAG(InitTestThree, "Test.InitState.Three");
ROCKS_DEFINE_TAG(InitTestFour, "Test.InitState.Four");
ROCKS_DEFINE_TAG(InitTestStranger, "Test.InitState.Stranger");

namespace {

Result<void> RegisterInitFixtureTypes(ModuleRegistration& modules) noexcept {
    return generated::ModularGameplayTestFixtures::RegisterModuleTypes(modules);
}

} // namespace

void StateTrace::Add(char watcher, char feature, tags::TagId state) noexcept {
    const char number = state == InitTestOne.Id()     ? '1'
                        : state == InitTestTwo.Id()   ? '2'
                        : state == InitTestThree.Id() ? '3'
                        : state == InitTestFour.Id()  ? '4'
                        : !state.IsValid()            ? '0'
                                                      : '?';
    if (length + 3 < sizeof(text)) {
        text[length++] = watcher;
        text[length++] = feature;
        text[length++] = number;
        text[length] = 0;
    }
}

bool StateTrace::Took(const char* expected) noexcept {
    const bool same = strcmp(text, expected) == 0;
    if (!same) {
        printf("  expected '%s', changes '%s'\n", expected, text);
    }

    length = 0;
    text[0] = 0;
    return same;
}

InitGame::InitGame() noexcept {
    config.registerModuleTypes = &RegisterInitFixtureTypes;
}

Result<void> InitGame::Begin() noexcept {
    if (auto started = Start(); !started) {
        return started;
    }

    struct Interned {
        Name& name;
        const char* text;
    };
    const Interned interned[] = {{a, "A"}, {b, "B"}, {c, "C"}};
    for (const Interned& item : interned) {
        auto name = Current().Objects().Names()->TryIntern(item.text);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        item.name = name.Value();
    }

    const tags::TagId states[] = {InitTestOne.Id(), InitTestTwo.Id(), InitTestThree.Id(),
                                  InitTestFour.Id()};
    for (const tags::TagId state : states) {
        if (auto added = Extensions().RegisterInitState(state, InitStatePlacement::Last); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

char InitGame::Letter(Name feature) const noexcept {
    return feature == a ? 'A' : feature == b ? 'B' : feature == c ? 'C' : '?';
}

InitStateHandler InitGame::Record(char watcher, StateTrace& trace) noexcept {
    return Handler([this, watcher, &trace](const InitStateChange& change) noexcept {
        trace.Add(watcher, Letter(change.feature), change.state);
    });
}

InitStateWatchHandle InitGame::Watch(ObjectHandle actor, Name feature, tags::TagId required,
                                     InitStateHandler&& handler, bool callIfReached) noexcept {
    auto watching = Extensions().WatchActorInitState(Current(), actor, feature, required,
                                                     Move(handler), callIfReached);
    return watching ? Move(watching.Value()) : InitStateWatchHandle{};
}

InitStateWatchHandle InitGame::WatchClass(TypeId actorClass, Name feature, tags::TagId required,
                                          InitStateHandler&& handler, bool callIfReached) noexcept {
    auto watching = Extensions().WatchClassInitState(actorClass, feature, required, Move(handler),
                                                     callIfReached);
    return watching ? Move(watching.Value()) : InitStateWatchHandle{};
}

} // namespace rocks::test::init_state
