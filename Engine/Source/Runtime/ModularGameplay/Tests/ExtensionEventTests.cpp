#include "ActorExtensionTestSupport.h"

#include <ModularGameplay/ActorExtensionTags.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>

// 확장 event 시험이다(Docs/Design/ModularGameplay 3.6절, MG2).
namespace rocks::test::extension_event_tests_file {

using namespace actor_extension;

// 처리기는 자기 클래스와 파생의 Actor를 파생 단계부터 듣고, 그때 그 단계의 컴포넌트가 이미 있다.
TEST(ExtensionEvent_HandlersHearTheirClass) {
    EventTrace trace;
    ExtensionGame game;
    REQUIRE(game.Start());
    ExtensionHandlerHandle onHero = game.Listen(ObjectTypeIdOf<HeroActor>(), 'h', trace);
    ExtensionHandlerHandle onSquire = game.Listen(ObjectTypeIdOf<SquireActor>(), 's', trace);
    ExtensionHandlerHandle onCart = game.Listen(ObjectTypeIdOf<CartActor>(), 'c', trace);
    REQUIRE(onHero.IsValid() && onSquire.IsValid() && onCart.IsValid());
    CHECK(trace.Took(""));

    struct Seen {
        ExtensionGame& game;
        uint32 parts = 0;
        uint32 extras = 0;
    };

    Seen seen{game};
    ComponentRequestHandle part = game.Request<SquireActor, Part>();
    ComponentRequestHandle extra = game.Request<HeroActor, ExtraPart>();
    ExtensionHandlerHandle watching =
        game.ListenWith(ObjectTypeIdOf<SquireActor>(),
                        [&seen](World&, ObjectHandle actor, tags::TagId event) noexcept {
                            if (event == ExtensionReceiverAdded.Id()) {
                                seen.parts = seen.game.Count<Part>(actor);
                                seen.extras = seen.game.Count<ExtraPart>(actor);
                            }
                        });
    const ObjectHandle squire = game.Spawn<SquireActor>();
    REQUIRE(!squire.IsNull());
    CHECK(trace.Took("sAhA"));
    // SquireActor 단계의 알림이라 HeroActor 단계의 컴포넌트는 아직 없다.
    CHECK(seen.parts == 1 && seen.extras == 0);
    CHECK(!game.Spawn<HeroActor>().IsNull());
    CHECK(trace.Took("hA"));

    // 새 처리기는 이미 있는 수신 Actor마다 자기만 받는다. 풀 때도 같다.
    ExtensionHandlerHandle late = game.Listen(ObjectTypeIdOf<HeroActor>(), 'l', trace);
    CHECK(trace.Took("l+l+"));
    late.Reset();
    late.Reset();
    CHECK(trace.Took("l-l-"));

    World& world = game.Current();
    REQUIRE(world.DestroyActor(squire));
    REQUIRE(game.engine->RunFrame());
    CHECK(trace.Took("sRhR"));
}

// 게임이 보내는 event다. 잘못된 요청은 거절한다.
TEST(ExtensionEvent_SendsToTheActorClasses) {
    EventTrace trace;
    ExtensionGame game;
    REQUIRE(game.Start());
    World& world = game.Current();
    const ObjectHandle squire = game.Spawn<SquireActor>();
    const ObjectHandle rock = game.Spawn<RockActor>();
    ExtensionHandlerHandle first = game.Listen(ObjectTypeIdOf<HeroActor>(), '1', trace);
    ExtensionHandlerHandle second = game.Listen(ObjectTypeIdOf<HeroActor>(), '2', trace);
    ExtensionHandlerHandle derived = game.Listen(ObjectTypeIdOf<SquireActor>(), 's', trace);
    CHECK(trace.Took("1+2+s+"));
    ActorExtensionSubsystem& extensions = game.Extensions();
    REQUIRE(ExtensionActorReady.Id().IsValid());
    CHECK(extensions.SendExtensionEvent(world, squire, ExtensionActorReady.Id()).IsOk());
    CHECK(trace.Took("s!1!2!"));
    CHECK(extensions.SendExtensionEvent(world, rock, ExtensionActorReady.Id()).Error() ==
          ErrorCode::NotFound);
    CHECK(extensions.SendExtensionEvent(world, squire, tags::TagId{}).Error() ==
          ErrorCode::InvalidArgument);

    CHECK(extensions.AddExtensionHandler(ObjectTypeIdOf<HeroActor>(), ExtensionHandler{}).Error() ==
          ErrorCode::InvalidArgument);
    const TypeId bad[] = {TypeId{}, ObjectTypeIdOf<Actor>(), ObjectTypeIdOf<Part>()};
    for (const TypeId receiverClass : bad) {
        CHECK(!game.Listen(receiverClass, 'x', trace).IsValid());
    }

    CHECK(trace.Took(""));
}

// 처리기 안에서 자기를 풀고, 다른 처리기를 달고, 수신을 그만둘 수 있다.
TEST(ExtensionEvent_HandlersMayChangeTheList) {
    struct Shared {
        ExtensionGame& game;
        EventTrace& trace;
        ExtensionHandlerHandle self;
        ExtensionHandlerHandle added;
    };

    EventTrace trace;
    ExtensionGame game;
    REQUIRE(game.Start());
    World& world = game.Current();
    const ObjectHandle hero = game.Spawn<HeroActor>();
    Shared shared{game, trace, {}, {}};
    shared.self = game.ListenWith(
        ObjectTypeIdOf<HeroActor>(), [&shared](World&, ObjectHandle, tags::TagId event) noexcept {
            shared.trace.Add('a', event);
            if (event == ExtensionActorReady.Id()) {
                shared.self.Reset();
                shared.added = shared.game.Listen(ObjectTypeIdOf<HeroActor>(), 'n', shared.trace);
            }
        });
    ExtensionHandlerHandle after = game.Listen(ObjectTypeIdOf<HeroActor>(), 'b', trace);
    CHECK(trace.Took("a+b+"));
    ActorExtensionSubsystem& extensions = game.Extensions();
    // 도는 중에 단 처리기는 이번 event를 받지 않는다.
    CHECK(extensions.SendExtensionEvent(world, hero, ExtensionActorReady.Id()).IsOk());
    CHECK(trace.Took("a!a-n+b!"));
    CHECK(extensions.SendExtensionEvent(world, hero, ExtensionActorReady.Id()).IsOk());
    CHECK(trace.Took("b!n!"));

    // 수신을 그만두면 남은 처리기는 이 event를 받지 않고, 끝 알림은 모두 받는다.
    ExtensionHandlerHandle leaving =
        game.ListenWith(ObjectTypeIdOf<HeroActor>(), [](World& playing, ObjectHandle actor,
                                                        tags::TagId event) noexcept {
            if (event == ExtensionActorReady.Id()) {
                auto* found = GetGameInstanceSubsystem<ActorExtensionSubsystem>(playing);
                CHECK(found->RemoveReceiver(playing, actor).IsOk());
            }
        });
    ExtensionHandlerHandle last = game.Listen(ObjectTypeIdOf<HeroActor>(), 'z', trace);
    CHECK(trace.Took("z+"));
    CHECK(extensions.SendExtensionEvent(world, hero, ExtensionActorReady.Id()).IsOk());
    CHECK(trace.Took("b!n!bRnRzR"));
    // HeroActor의 OnDestroy가 다시 그만두지 않게 되돌린다.
    REQUIRE(extensions.AddReceiver(world, hero));
}

// 서로를 끝없이 부르는 처리기는 상한에서 모두 멈추고 Error는 하나다. 그 뒤 event는 다시 간다.
TEST(ExtensionEvent_StopsEndlessHandlers) {
    ExtensionLogs logs;
    ExtensionGame game;
    REQUIRE(game.Start());
    World& world = game.Current();
    const ObjectHandle hero = game.Spawn<HeroActor>();
    struct Counter {
        uint32 calls = 0;
        bool repeats = true;
    };

    Counter counter;
    const auto resend = [&counter](World& playing, ObjectHandle actor, tags::TagId event) noexcept {
        if (event != ExtensionActorReady.Id()) {
            return;
        }

        ++counter.calls;
        if (counter.repeats) {
            auto* found = GetGameInstanceSubsystem<ActorExtensionSubsystem>(playing);
            CHECK(found->SendExtensionEvent(playing, actor, event).Error() ==
                  ErrorCode::CapacityExceeded);
        }
    };
    // 둘이면 갈래마다 다시 내려가는 실수가 끝나지 않는다.
    ExtensionHandlerHandle first = game.ListenWith(ObjectTypeIdOf<HeroActor>(), resend);
    ExtensionHandlerHandle second = game.ListenWith(ObjectTypeIdOf<HeroActor>(), resend);
    CHECK(logs.Took(0));
    ActorExtensionSubsystem& extensions = game.Extensions();
    CHECK(extensions.SendExtensionEvent(world, hero, ExtensionActorReady.Id()).Error() ==
          ErrorCode::CapacityExceeded);
    CHECK(counter.calls == MaxExtensionEventDepth);
    CHECK(logs.Took(1));

    counter.calls = 0;
    counter.repeats = false;
    CHECK(extensions.SendExtensionEvent(world, hero, ExtensionActorReady.Id()).IsOk());
    CHECK(counter.calls == 2);
    CHECK(logs.Took(0));
}

} // namespace rocks::test::extension_event_tests_file
