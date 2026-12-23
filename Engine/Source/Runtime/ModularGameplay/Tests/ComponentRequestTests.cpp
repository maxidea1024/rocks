#include "../Private/ActorExtensionCommands.h"
#include "ActorExtensionTestSupport.h"

#include <Base/InitializerList.h>
#include <Config/ConfigContext.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Gameplay/Components/GameFrameworkComponent.generated.h>
#include <Gameplay/Components/GameFrameworkComponent.h>
#include <ModularGameplay/ActorExtensionReceiver.h>
#include <ModularGameplay/ActorExtensionTags.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>

// 컴포넌트 요청 시험이다(Docs/Design/ModularGameplay 3.2–3.5·3.7절, MG2).
namespace rocks::test::component_request_tests_file {

using namespace actor_extension;

namespace {

// hook이 쓰는 게임과 요청이다.
ExtensionGame* hookGame = nullptr;
ComponentRequestHandle* hookRequest = nullptr;

struct HookScope {
    HookScope(ExtensionGame& game, ComponentRequestHandle& request) noexcept {
        hookGame = &game;
        hookRequest = &request;
    }

    ~HookScope() {
        hookGame = nullptr;
        hookRequest = nullptr;
    }
};

} // namespace

// 요청은 지금 있는 Actor와 나중 Actor, 파생 클래스에 닿는다. 관계없거나 수신하지 않는 Actor에는
// 닿지 않는다.
TEST(ComponentRequest_ReachesCurrentAndLaterReceivers) {
    ExtensionGame game;
    REQUIRE(game.Start());
    const ObjectHandle hero = game.Spawn<HeroActor>();
    const ObjectHandle squire = game.Spawn<SquireActor>();
    const ObjectHandle cart = game.Spawn<CartActor>();
    const ObjectHandle rock = game.Spawn<RockActor>();
    REQUIRE(!hero.IsNull() && !squire.IsNull() && !cart.IsNull() && !rock.IsNull());
    CHECK(game.Extensions().IsReceiver(hero) && !game.Extensions().IsReceiver(rock));

    ComponentRequestHandle request = game.Request<HeroActor, Part>();
    CHECK(request.IsValid());
    CHECK(game.Count<Part>(hero) == 1 && game.Count<Part>(squire) == 1);
    CHECK(game.Count<Part>(cart) == 0);
    // RockActor 요청은 받지만 수신하지 않으므로 붙지 않는다.
    ComponentRequestHandle ignored = game.Request<RockActor, Part>();
    CHECK(ignored.IsValid() && game.Count<Part>(rock) == 0);

    const ObjectHandle later = game.Spawn<SquireActor>();
    CHECK(game.Count<Part>(later) == 1);
    // 붙은 컴포넌트는 Actor와 함께 깨어나 시작한다.
    REQUIRE(game.engine->RunFrame());
    auto state = game.Current().GetComponentState(
        game.Current().FindComponent(later, ObjectTypeIdOf<Part>()));
    CHECK(state && state.Value() == ComponentState::Playing);

    request.Reset();
    CHECK(!request.IsValid());
    CHECK(game.Count<Part>(hero) == 0 && game.Count<Part>(squire) == 0 &&
          game.Count<Part>(later) == 0);
    CHECK(game.Count<Part>(game.Spawn<HeroActor>()) == 0);
}

// 같은 요청은 수를 세고 컴포넌트는 하나다. 다른 flag는 거절한다. 껐다가 같은 프레임에 다시 켤 수
// 있다.
TEST(ComponentRequest_SameRequestsAreCounted) {
    ExtensionGame game;
    REQUIRE(game.Start());
    const ObjectHandle hero = game.Spawn<HeroActor>();
    ComponentRequestHandle first = game.Request<HeroActor, Part>();
    ComponentRequestHandle second = game.Request<HeroActor, Part>();
    CHECK(first.IsValid() && second.IsValid());
    CHECK(game.Count<Part>(hero) == 1);
    auto other = game.Extensions().AddComponentRequest(
        ObjectTypeIdOf<HeroActor>(), ObjectTypeIdOf<Part>(), ComponentRequestFlags::AddUnique);
    CHECK(other.Error() == ErrorCode::InvalidArgument);

    first.Reset();
    first.Reset();
    CHECK(game.Count<Part>(hero) == 1);
    ComponentRequestHandle moved(Move(second));
    CHECK(!second.IsValid() && moved.IsValid());
    second.Reset();
    CHECK(game.Count<Part>(hero) == 1);

    // 이동 대입은 가진 요청을 놓는다.
    ComponentRequestHandle extra = game.Request<HeroActor, ExtraPart>();
    CHECK(game.Count<ExtraPart>(hero) == 1);
    extra = Move(moved);
    CHECK(game.Count<ExtraPart>(hero) == 0 && game.Count<Part>(hero) == 1);

    extra.Reset();
    CHECK(game.Count<Part>(hero) == 0);
    ComponentRequestHandle again = game.Request<HeroActor, Part>(ComponentRequestFlags::AddUnique);
    CHECK(game.Count<Part>(hero) == 1);
    REQUIRE(game.engine->RunFrame());
    CHECK(game.Count<Part>(hero) == 1);
}

// MGD5: 두 클래스의 요청이 같은 컴포넌트를 만들면 각자 자기 것만 지운다.
TEST(ComponentRequest_RemovesOnlyItsOwnComponents) {
    ExtensionGame game;
    REQUIRE(game.Start());
    const ObjectHandle squire = game.Spawn<SquireActor>();
    const ObjectHandle hero = game.Spawn<HeroActor>();
    // 게임이 스스로 붙인 것도 건드리지 않는다.
    REQUIRE(game.Current().AddComponent<Part>(squire));
    ComponentRequestHandle onHero = game.Request<HeroActor, Part>();
    ComponentRequestHandle onSquire = game.Request<SquireActor, Part>();
    CHECK(game.Count<Part>(squire) == 3 && game.Count<Part>(hero) == 1);
    onHero.Reset();
    CHECK(game.Count<Part>(squire) == 2 && game.Count<Part>(hero) == 0);
    onSquire.Reset();
    CHECK(game.Count<Part>(squire) == 1);
}

// 3.3.2절: 이미 있는 컴포넌트의 클래스마다 flag가 만들지 정한다.
TEST(ComponentRequest_FlagsLookAtExistingComponents) {
    struct FlagCase {
        TypeId existing;
        ComponentRequestFlags flags;
        bool made;
    };

    const TypeId base = ObjectTypeIdOf<BasePart>();
    const TypeId same = ObjectTypeIdOf<Part>();
    const TypeId child = ObjectTypeIdOf<SpecialPart>();
    const TypeId unrelated = ObjectTypeIdOf<ExtraPart>();
    constexpr ComponentRequestFlags none = ComponentRequestFlags::None;
    constexpr ComponentRequestFlags unique = ComponentRequestFlags::AddUnique;
    constexpr ComponentRequestFlags notChild = ComponentRequestFlags::AddIfNotChild;
    const FlagCase cases[] = {
        {base, none, true},
        {same, none, true},
        {child, none, true},
        {base, unique, true},
        {same, unique, false},
        {child, unique, false},
        {unrelated, unique, true},
        {base, notChild, false},
        {same, notChild, false},
        {child, notChild, true},
        {unrelated, notChild, true},
        {base, unique | notChild, false},
        {child, unique | notChild, false},
        {unrelated, unique | notChild, true},
    };
    ExtensionGame game;
    REQUIRE(game.Start());
    for (const FlagCase& item : cases) {
        const ObjectHandle hero = game.Spawn<HeroActor>();
        REQUIRE(game.Current().AddComponent(hero, item.existing));
        const uint32 before = game.Count<Component>(hero);
        ComponentRequestHandle request = game.Request<HeroActor, Part>(item.flags);
        CHECK(request.IsValid());
        CHECK(game.Count<Component>(hero) == before + (item.made ? 1 : 0));
        request.Reset();
        REQUIRE(game.Current().DestroyActor(hero));
        REQUIRE(game.engine->RunFrame());
    }

    // 파괴 대기 컴포넌트는 없는 것이다.
    const ObjectHandle hero = game.Spawn<HeroActor>();
    auto dying = game.Current().AddComponent<Part>(hero);
    REQUIRE(dying);
    REQUIRE(game.Current().DestroyComponent(dying.Value()));
    ComponentRequestHandle request = game.Request<HeroActor, Part>(unique | notChild);
    CHECK(game.Count<Part>(hero) == 1);
}

// 맵을 바꿔도 요청은 남고 옛 World의 기록은 없다.
TEST(ComponentRequest_SurvivesMapChange) {
    ExtensionGame game;
    REQUIRE(game.Start());
    const ObjectHandle old = game.Spawn<HeroActor>();
    ComponentRequestHandle request = game.Request<HeroActor, Part>();
    CHECK(game.Count<Part>(old) == 1);
    // 그만두기를 잊은 Actor의 기록도 World와 함께 사라진다.
    HeroActor::forgetsToRemove = true;
    REQUIRE(game.OpenAnotherWorld());
    HeroActor::forgetsToRemove = false;
    REQUIRE(game.engine->RunFrame());
    CHECK(!game.Extensions().IsReceiver(old));
    CHECK(game.Describes("receivers: 0"));
    const ObjectHandle hero = game.Spawn<HeroActor>();
    CHECK(game.Count<Part>(hero) == 1);
    request.Reset();
    CHECK(game.Count<Part>(hero) == 0);
}

// handle은 게임보다 오래 살아도 된다.
TEST(ComponentRequest_HandlesOutliveTheGame) {
    EventTrace trace;
    ComponentRequestHandle request;
    ExtensionHandlerHandle handler;
    {
        ExtensionGame game;
        REQUIRE(game.Start());
        const ObjectHandle hero = game.Spawn<HeroActor>();
        CHECK(!hero.IsNull());
        request = game.Request<HeroActor, Part>();
        handler = game.Listen(ObjectTypeIdOf<HeroActor>(), 'h', trace);
        CHECK(request.IsValid() && handler.IsValid());
        CHECK(trace.Took("h+"));
    }

    // 게임이 끝나며 Actor가 수신을 그만두었다.
    CHECK(trace.Took("hR"));
    CHECK(!request.IsValid() && !handler.IsValid());
    request.Reset();
    handler.Reset();
    CHECK(trace.Took(""));
}

// 컴포넌트의 OnAwake 안에서 자기 요청을 놓으면 그 컴포넌트도 사라진다. 실패로 남지 않는다.
TEST(ComponentRequest_ReleasedInsideOnAwake) {
    ExtensionLogs logs;
    ExtensionGame game;
    REQUIRE(game.Start());
    ComponentRequestHandle request = game.Request<HeroActor, Part>();
    HookScope hooks(game, request);
    CHECK(logs.Took(0));
    Part::onAwake = [](Part&) noexcept {
        hookRequest->Reset();
        return Result<void>::Success();
    };
    const ObjectHandle hero = game.Spawn<HeroActor>();
    REQUIRE(!hero.IsNull());
    CHECK(game.Count<Part>(hero) == 0);
    REQUIRE(game.engine->RunFrame());
    CHECK(game.Count<Part>(hero) == 0);
    CHECK(logs.Took(0));

    // 이미 깨어난 Actor면 컴포넌트가 붙는 자리에서 깨어난다. 자기 요청을 놓고 실패한 컴포넌트도
    // 요청의 실패가 아니라 World의 Error만 있다.
    for (const bool fails : {false, true}) {
        Part::onAwake = nullptr;
        request = game.Request<HeroActor, Part>();
        CHECK(game.Count<Part>(hero) == 1);
        REQUIRE(game.Extensions().RemoveReceiver(game.Current(), hero));
        Part::onAwake = fails ? Part::Hook([](Part&) noexcept {
            hookRequest->Reset();
            return Result<void>::Failure(ErrorCode::Unsupported);
        })
                              : Part::Hook([](Part&) noexcept {
                                    hookRequest->Reset();
                                    return Result<void>::Success();
                                });
        REQUIRE(game.Extensions().AddReceiver(game.Current(), hero));
        CHECK(!request.IsValid() && game.Count<Part>(hero) == 0);
        CHECK(logs.Took(fails ? 1 : 0));
    }

    CHECK(game.Describes("receiver classes: 0"));
}

// OnAwake 안의 새 요청은 이 Actor에 한 번만 붙는다.
TEST(ComponentRequest_AddedInsideOnAwake) {
    ExtensionLogs logs;
    ExtensionGame game;
    REQUIRE(game.Start());
    ComponentRequestHandle extra;
    HookScope hooks(game, extra);
    Part::onAwake = [](Part&) noexcept {
        if (!hookRequest->IsValid()) {
            *hookRequest = hookGame->Request<HeroActor, ExtraPart>();
        }

        return Result<void>::Success();
    };
    // 이미 깨어난 Actor와, 깨어나는 도중(SquireActor 단계의 컴포넌트가 HeroActor 단계에
    // 더한다)이다.
    const ObjectHandle awake = game.Spawn<SquireActor>();
    ComponentRequestHandle request = game.Request<SquireActor, Part>();
    CHECK(extra.IsValid());
    CHECK(game.Count<Part>(awake) == 1 && game.Count<ExtraPart>(awake) == 1);
    extra.Reset();
    const ObjectHandle waking = game.Spawn<SquireActor>();
    CHECK(extra.IsValid());
    CHECK(game.Count<Part>(waking) == 1 && game.Count<ExtraPart>(waking) == 1);
    CHECK(game.Count<ExtraPart>(awake) == 1);
    CHECK(logs.Took(0));
}

// 도는 중 수신을 그만두면 남은 요청은 붙지 않고 이미 만든 것은 사라진다.
TEST(ComponentRequest_ReceiverRemovedInsideOnAwake) {
    ExtensionLogs logs;
    ExtensionGame game;
    REQUIRE(game.Start());
    ComponentRequestHandle first = game.Request<HeroActor, Part>();
    ComponentRequestHandle second = game.Request<HeroActor, ExtraPart>();
    const ObjectHandle rock = game.Spawn<HeroActor>();
    CHECK(game.Count<Part>(rock) == 1 && game.Count<ExtraPart>(rock) == 1);
    REQUIRE(game.Extensions().RemoveReceiver(game.Current(), rock));
    CHECK(game.Count<Part>(rock) == 0 && game.Count<ExtraPart>(rock) == 0);
    CHECK(game.Extensions().RemoveReceiver(game.Current(), rock).Error() == ErrorCode::NotFound);

    // 이미 깨어난 Actor라 컴포넌트가 붙는 자리에서 깨어난다.
    Part::onAwake = [](Part& part) noexcept {
        auto* extensions = GetGameInstanceSubsystem<ActorExtensionSubsystem>(part.GetWorld());
        return extensions->RemoveReceiver(part.GetWorld(), part.GetOwner());
    };
    REQUIRE(game.Extensions().AddReceiver(game.Current(), rock));
    CHECK(!game.Extensions().IsReceiver(rock));
    CHECK(game.Count<Part>(rock) == 0 && game.Count<ExtraPart>(rock) == 0);
    CHECK(logs.Took(0));
    Part::onAwake = nullptr;
    REQUIRE(game.Extensions().AddReceiver(game.Current(), rock));
    CHECK(game.Count<Part>(rock) == 1 && game.Count<ExtraPart>(rock) == 1);
}

// SceneComponent는 root에 붙는다. root가 없는 Actor에서는 붙지 않은 채 산다.
TEST(ComponentRequest_SceneComponentsAttachToTheRoot) {
    ExtensionGame game;
    REQUIRE(game.Start());
    ComponentRequestHandle request = game.Request<HeroActor, ScenePart>();
    HeroActor::prepare = [](HeroActor& hero) noexcept {
        auto root = hero.GetWorld().AddComponent<SceneComponent>(hero.Handle());
        return root ? hero.SetRootComponent(root.Value()) : Result<void>::Failure(root.Error());
    };
    const ObjectHandle rooted = game.Spawn<HeroActor>();
    HeroActor::prepare = nullptr;
    const ObjectHandle bare = game.Spawn<HeroActor>();
    World& world = game.Current();
    auto parentOf = [&](ObjectHandle actor) noexcept {
        auto parent = world.With<ScenePart>(world.FindComponent(actor, ObjectTypeIdOf<ScenePart>()),
                                            [](ScenePart& part) noexcept { return part.Parent(); });
        CHECK(parent.IsOk());
        return parent ? parent.Value() : ObjectHandle{};
    };
    auto root =
        world.With<Actor>(rooted, [](Actor& actor) noexcept { return actor.RootComponent(); });
    REQUIRE(root && !root.Value().IsNull());
    CHECK(parentOf(rooted) == root.Value());
    CHECK(parentOf(bare).IsNull());
}

// 잘못된 인자는 거절하고, 붙이지 못한 컴포넌트는 Actor마다 Error를 남기며 나머지를 막지 않는다.
TEST(ComponentRequest_ReportsBadArgumentsAndFailures) {
    ExtensionLogs logs;
    ExtensionGame game;
    REQUIRE(game.Start());
    CHECK(logs.Took(0));
    ActorExtensionSubsystem& extensions = game.Extensions();
    const TypeId hero = ObjectTypeIdOf<HeroActor>();
    const TypeId part = ObjectTypeIdOf<Part>();
    struct BadCase {
        TypeId receiver;
        TypeId component;
    };

    const BadCase bad[] = {
        {TypeId{}, part},
        {hero, TypeId{}},
        {ObjectTypeIdOf<Actor>(), part},
        {part, part},
        {hero, hero},
        {hero, ObjectTypeIdOf<GameFrameworkComponent>()}, // 추상이다.
    };
    for (const BadCase& item : bad) {
        CHECK(extensions.AddComponentRequest(item.receiver, item.component).Error() ==
              ErrorCode::InvalidArgument);
    }

    World& world = game.Current();
    const ObjectHandle first = game.Spawn<HeroActor>();
    const ObjectHandle rock = game.Spawn<RockActor>();
    CHECK(extensions.AddReceiver(world, first).Error() == ErrorCode::AlreadyExists);
    CHECK(extensions.AddReceiver(world, ObjectHandle{}).Error() == ErrorCode::StaleHandle);
    CHECK(extensions.RemoveReceiver(world, rock).Error() == ErrorCode::NotFound);
    REQUIRE(world.DestroyActor(rock));
    CHECK(extensions.AddReceiver(world, rock).Error() == ErrorCode::Destroyed);
    CHECK(logs.Took(0));

    // 등록되지 않은 컴포넌트는 붙일 때 Error다. 요청은 남고 다른 요청은 붙는다.
    ComponentRequestHandle missing = game.Request<HeroActor, UnregisteredPart>();
    CHECK(missing.IsValid());
    CHECK(logs.Took(1));
    ComponentRequestHandle good = game.Request<HeroActor, ExtraPart>();
    const ObjectHandle second = game.Spawn<HeroActor>();
    CHECK(game.Count<ExtraPart>(first) == 1 && game.Count<ExtraPart>(second) == 1);
    CHECK(logs.Took(1));
    missing.Reset();

    // 깨어나지 못한 컴포넌트는 기록에 남지 않는다.
    Part::onAwake = [](Part&) noexcept { return Result<void>::Failure(ErrorCode::Unsupported); };
    ComponentRequestHandle failing = game.Request<HeroActor, Part>();
    CHECK(failing.IsValid());
    CHECK(game.Count<Part>(first) == 0 && game.Count<Part>(second) == 0);
    // World의 기록과 요청 관리자의 기록이 Actor마다 있다.
    CHECK(logs.Took(4));
    CHECK(game.Describes("Part requested 1 times, 0 components"));
    failing.Reset();
    CHECK(logs.Took(0));
}

// 같은 요청의 실패는 여덟 번까지만 남긴다.
TEST(ComponentRequest_FailureLogsAreLimited) {
    ExtensionLogs logs;
    ExtensionGame game;
    REQUIRE(game.Start());
    for (uint32 index = 0; index < 10; ++index) {
        REQUIRE(!game.Spawn<HeroActor>().IsNull());
    }

    CHECK(logs.Took(0));
    ComponentRequestHandle missing = game.Request<HeroActor, UnregisteredPart>();
    CHECK(missing.IsValid());
    CHECK(logs.Took(8));
    REQUIRE(!game.Spawn<HeroActor>().IsNull());
    CHECK(logs.Took(0));
}

// RemoveExtensionReceiver를 잊은 Actor는 사라지면 바로 수신하지 않는다. 기록은 쌓이면 버리고
// World마다 한 번 알린다.
TEST(ComponentRequest_LeakedReceiversAreDropped) {
    constexpr uint32 LeakCount = 64;
    ExtensionLogs logs;
    ExtensionGame game;
    REQUIRE(game.Start());
    HeroActor::forgetsToRemove = true;
    CHECK(logs.Took(0));
    for (uint32 round = 0; round < 2; ++round) {
        ObjectHandle leaked;
        for (uint32 index = 0; index < LeakCount; ++index) {
            leaked = game.Spawn<HeroActor>();
            REQUIRE(!leaked.IsNull());
            REQUIRE(game.Current().DestroyActor(leaked));
        }

        CHECK(game.Extensions().IsReceiver(leaked));
        REQUIRE(game.engine->RunFrame());
        CHECK(!game.Extensions().IsReceiver(leaked));
        // 요청은 사라진 Actor를 지나친다.
        ComponentRequestHandle request = game.Request<HeroActor, Part>();
        CHECK(request.IsValid());
        CHECK(game.Describes("receivers: 64"));
        const ObjectHandle alive = game.Spawn<HeroActor>();
        CHECK(game.Count<Part>(alive) == 1);
        CHECK(game.Describes("receivers: 1"));
        CHECK(logs.Took(0, 1));
        // World가 닫힐 때 남은 것은 이미 알렸다.
        REQUIRE(game.OpenAnotherWorld());
        REQUIRE(game.engine->RunFrame());
        CHECK(logs.Took(0));
    }
}

// 스크립트 진입 안의 파괴는 미뤄지지만, 껐다가 바로 켠 요청은 새 컴포넌트를 만든다.
TEST(ComponentRequest_OffAndOnInsideAScriptEntry) {
    ExtensionLogs logs;
    ExtensionGame game;
    REQUIRE(game.Start());
    World& world = game.Current();
    const ObjectHandle hero = game.Spawn<HeroActor>();
    ComponentRequestHandle unique = game.Request<HeroActor, Part>(ComponentRequestFlags::AddUnique);
    ComponentRequestHandle single = game.Request<HeroActor, SinglePart>();
    const ObjectHandle oldPart = world.FindComponent(hero, ObjectTypeIdOf<Part>());
    CHECK(!oldPart.IsNull() && game.Count<SinglePart>(hero) == 1);
    world.BeginScriptEntry();
    unique.Reset();
    single.Reset();
    unique = game.Request<HeroActor, Part>(ComponentRequestFlags::AddUnique);
    single = game.Request<HeroActor, SinglePart>();
    CHECK(!world.IsPendingDestroy(oldPart));
    CHECK(game.Count<Part>(hero) == 1 && game.Count<SinglePart>(hero) == 1);
    world.EndScriptEntry();
    REQUIRE(game.engine->RunFrame());
    CHECK(!world.GetComponentState(oldPart).IsOk());
    CHECK(game.Count<Part>(hero) == 1 && game.Count<SinglePart>(hero) == 1);
    CHECK(logs.Took(0));
}

// GameInstance가 연 미리보기 World의 Actor는 수신하지 않는다. 수신하려는 Actor도 그대로 생긴다.
TEST(ComponentRequest_PreviewWorldsDoNotReceive) {
    ExtensionLogs logs;
    ExtensionGame game;
    REQUIRE(game.Start());
    ActorExtensionSubsystem& extensions = game.Extensions();
    CHECK(extensions.IsAttachedTo(game.Current()));
    ComponentRequestHandle request = game.Request<HeroActor, Part>();
    REQUIRE(game.OpenAnotherWorld(WorldKind::Preview));
    World& preview = game.Current();
    CHECK(!extensions.IsAttachedTo(preview));
    const ObjectHandle hero = game.Spawn<HeroActor>();
    REQUIRE(!hero.IsNull());
    CHECK(!extensions.IsReceiver(hero) && game.Count<Part>(hero) == 0);
    CHECK(extensions.AddReceiver(preview, hero).Error() == ErrorCode::InvalidArgument);
    REQUIRE(preview.DestroyActor(hero));
    REQUIRE(game.engine->RunFrame());
    REQUIRE(game.OpenAnotherWorld());
    CHECK(game.Count<Part>(game.Spawn<HeroActor>()) == 1);
    CHECK(logs.Took(0));
}

// 할당이 어디서 실패해도 요청은 전부 되거나 전혀 되지 않고, 붙이지 못한 것은 로그에 남는다.
TEST(ComponentRequest_SurvivesAllocationFailures) {
    ExtensionLogs logs;
    ExtensionGame game;
    REQUIRE(game.Start());
    const ObjectHandle hero = game.Spawn<HeroActor>();
    const ObjectHandle squire = game.Spawn<SquireActor>();
    CHECK(logs.Took(0));
    bool failed = true;
    for (uint32 number = 1; failed; ++number) {
        game.allocator.FailAt(number);
        ComponentRequestHandle request = game.Request<HeroActor, Part>();
        ExtensionHandlerHandle handler = game.ListenWith(
            ObjectTypeIdOf<HeroActor>(), [](World&, ObjectHandle, tags::TagId) noexcept {});
        const ObjectHandle late = game.Spawn<HeroActor>();
        failed = game.allocator.failed;
        game.allocator.FailAt(0);
        (void)logs.logs.Pump();
        if (request.IsValid()) {
            const uint32 made = game.Count<Part>(hero) + game.Count<Part>(squire) +
                                (late.IsNull() ? 1 : game.Count<Part>(late));
            CHECK(made == 3 || logs.sink.errors != 0);
        } else {
            CHECK(game.Count<Part>(hero) == 0 && game.Count<Part>(squire) == 0);
        }

        logs.sink.errors = 0;
        logs.sink.warnings = 0;
        request.Reset();
        handler.Reset();
        CHECK(game.Count<Part>(hero) == 0 && game.Count<Part>(squire) == 0);
        CHECK(game.Describes("receiver classes: 0"));
        if (!late.IsNull()) {
            REQUIRE(game.Current().DestroyActor(late));
        }

        REQUIRE(game.engine->RunFrame());
        CHECK(game.Describes("receivers: 2"));
        CHECK(logs.Took(0));
        REQUIRE(number < 1000);
    }
}

// 3.7절: 요청, 처리기, 수신 Actor가 진단에 나온다.
TEST(ComponentRequest_DescribeListsEverything) {
    EventTrace trace;
    ExtensionGame game;
    REQUIRE(game.Start());
    const ObjectHandle hero = game.Spawn<SquireActor>();
    ComponentRequestHandle first = game.Request<HeroActor, Part>(ComponentRequestFlags::AddUnique);
    ComponentRequestHandle second = game.Request<HeroActor, Part>(ComponentRequestFlags::AddUnique);
    ExtensionHandlerHandle handler = game.Listen(ObjectTypeIdOf<HeroActor>(), 'h', trace);
    CHECK(!hero.IsNull() && first.IsValid() && second.IsValid() && handler.IsValid());
    StringBuilder<> text(game.allocator);
    REQUIRE(game.Extensions().Describe(text));
    const StringView shown = text.View();
    CHECK(shown.Contains("receiver classes: 1"));
    CHECK(shown.Contains("HeroActor: 1 handlers"));
    CHECK(shown.Contains("Part requested 2 times, 1 components, unique"));
    CHECK(shown.Contains("receivers: 1") && shown.Contains("SquireActor:"));

    // 수신 Actor는 예순네 줄까지만 보인다.
    for (uint32 index = 0; index < 70; ++index) {
        REQUIRE(!game.Spawn<CartActor>().IsNull());
    }

    CHECK(game.Describes("receivers: 71"));
    CHECK(game.Describes("and 7 more"));
}

// 콘솔 명령이 같은 글을 쓴다. 게임이 없으면 그렇다고 알린다.
TEST(ComponentRequest_DumpCommandWritesTheDescription) {
    struct Transcript final : config::ConsoleSink {
        explicit Transcript(Allocator& allocator) noexcept : text(allocator) {
        }

        Result<void> Write(StringView value) noexcept override {
            return text.TryAppend(value);
        }

        String text;
    };

    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(detail::RegisterActorExtensionCommands(context));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    SystemAllocator allocator;
    auto made = SharedPtr<Transcript>::TryMake(allocator, allocator);
    REQUIRE(made);
    const SharedPtr<Transcript> transcript = made.Value();
    {
        ExtensionGame game;
        game.config.settings = &context;
        REQUIRE(game.Start());
        ComponentRequestHandle request = game.Request<HeroActor, Part>();
        CHECK(request.IsValid());
        REQUIRE(context.ExecuteConsoleLine("game.dumpextensions", transcript));
        REQUIRE(game.engine->RunFrame());
        CHECK(transcript->text.View().Contains("Part requested 1 times, 0 components"));
    }

    transcript->text.Clear();
    REQUIRE(context.ExecuteConsoleLine("game.dumpextensions", transcript));
    REQUIRE(context.Sync());
    CHECK(transcript->text.View().Contains("no game is running"));
}

} // namespace rocks::test::component_request_tests_file
