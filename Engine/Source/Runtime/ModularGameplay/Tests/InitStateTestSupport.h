#pragma once

#include "ActorExtensionTestSupport.h"

#include <ModularGameplayTestFixtures/TestInitComponent.h>
#include <Tags/NativeTag.h>

// 초기화 상태 시험이 함께 쓰는 태그·게임·기록이다(Docs/Design/ModularGameplay 4.8절, MG3).
namespace rocks::test::init_state {

using namespace actor_extension;
using modular_gameplay_fixture::InitChangingAct;
using modular_gameplay_fixture::InitHeardAct;
using modular_gameplay_fixture::InitWait;
using modular_gameplay_fixture::TestInitComponent;

extern tags::NativeTag InitTestOne;
extern tags::NativeTag InitTestTwo;
extern tags::NativeTag InitTestThree;
extern tags::NativeTag InitTestFour;
// 순서에 넣지 않는 태그다.
extern tags::NativeTag InitTestStranger;

// 감시자가 들은 변화를 "<감시자><기능><상태>"로 쓴다. 상태는 1–4, 비었으면 0이다. 예: "xA2".
struct StateTrace {
    void Add(char watcher, char feature, tags::TagId state) noexcept;
    // text와 같은지 보고 비운다.
    bool Took(const char* expected) noexcept;

    char text[256] = {};
    uint32 length = 0;
};

// 순서 One, Two, Three, Four를 정한 게임이다. 기능 이름은 A, B, C다.
struct InitGame : ExtensionGame {
    InitGame() noexcept;

    // 게임을 시작하고 순서를 넣는다.
    Result<void> Begin() noexcept;

    // feature를 state로 옮긴다. 구현 객체는 비운다.
    Result<void> Change(ObjectHandle actor, Name feature, tags::TagId state) noexcept {
        return Extensions().ChangeFeatureInitState(Current(), actor, feature, {}, state);
    }

    char Letter(Name feature) const noexcept;

    // trace에 watcher로 기록하는 처리기다.
    InitStateHandler Record(char watcher, StateTrace& trace) noexcept;

    template <class Callable>
    InitStateHandler Handler(Callable&& callable) noexcept {
        auto made = InitStateHandler::TryCreate(allocator, Forward<Callable>(callable));
        return made ? Move(made.Value()) : InitStateHandler{};
    }

    InitStateWatchHandle Watch(ObjectHandle actor, Name feature, tags::TagId required,
                               InitStateHandler&& handler, bool callIfReached = false) noexcept;
    InitStateWatchHandle WatchClass(TypeId actorClass, Name feature, tags::TagId required,
                                    InitStateHandler&& handler,
                                    bool callIfReached = false) noexcept;

    Name a;
    Name b;
    Name c;
};

} // namespace rocks::test::init_state
