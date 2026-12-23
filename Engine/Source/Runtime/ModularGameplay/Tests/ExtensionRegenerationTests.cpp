#include "ActorExtensionTestSupport.h"

#include <Base/InitializerList.h>
#include <ModularGameplay/ActorExtensionTags.h>
#include <World/Actor.generated.h>
#include <World/ActorRegeneration.h>
#include <World/Component.generated.h>

// 타입을 다시 읽어 Actor와 컴포넌트가 새 객체가 될 때다(Docs/Design/ModularGameplay 3.4절, MG2).
// 스크립트 다시 읽기가 World에 하는 순서를 그대로 부른다.
namespace rocks::test::extension_regeneration_tests_file {

using namespace actor_extension;

namespace {

struct HandleMoves {
    ObjectHandle from[2];
    ObjectHandle to[2];
};

ObjectHandle RemapMoves(void* user, ObjectHandle old) noexcept {
    const auto& moves = *static_cast<const HandleMoves*>(user);
    for (uint32 index = 0; index < 2; ++index) {
        if (old == moves.from[index] && !old.IsNull()) {
            return moves.to[index];
        }
    }

    return old;
}

// actor와 그 part를 새 객체로 바꾼다. actor의 다른 컴포넌트는 만들지 못한 것이 된다. meanwhile은 옛
// 객체가 끝나고 새 객체가 생기기 전에 부른다.
template <class Callable>
Result<ObjectHandle> Regenerate(ExtensionGame& game, ObjectHandle old, ObjectHandle oldPart,
                                Callable&& meanwhile) noexcept {
    using Output = Result<ObjectHandle>;
    World& world = game.Current();
    ActorRegenerationRecord record(game.allocator);
    ComponentRegenerationRecord partRecord(game.allocator);
    if (auto captured = world.CaptureActorRegeneration(old, record); !captured) {
        return Output::Failure(captured.Error());
    }

    if (auto captured = world.CaptureComponentRegeneration(oldPart, partRecord); !captured) {
        return Output::Failure(captured.Error());
    }

    const ObjectHandle ended[] = {old};
    if (auto end = world.EndActorsForRegeneration(Span<const ObjectHandle>(ended, 1)); !end) {
        return Output::Failure(end.Error());
    }

    meanwhile();
    auto fresh = world.SpawnActorForRegeneration(record.type, record);
    if (!fresh) {
        return fresh;
    }

    auto freshPart = world.AddComponentForRegeneration(fresh.Value(), partRecord.type, partRecord);
    if (!freshPart) {
        return freshPart;
    }

    HandleMoves moves{{old, oldPart}, {fresh.Value(), freshPart.Value()}};
    CHECK(world.RestoreActorRegeneration(fresh.Value(), record, &RemapMoves, &moves).IsOk());
    CHECK(world.RestoreComponentRegeneration(freshPart.Value(), partRecord, &RemapMoves, &moves)
              .IsOk());
    CHECK(world.RemapRegeneratedHandles(&RemapMoves, &moves).IsOk());
    if (auto finished = world.FinishSpawning(fresh.Value()); !finished) {
        return Output::Failure(finished.Error());
    }

    return fresh;
}

} // namespace

// 재생성한 Actor는 컴포넌트를 이어받는다: 둘로 늘지 않고, event가 다시 오지 않고, 요청을 놓으면
// 사라진다. 그 사이 놓인 요청의 것은 사라지고 새 요청의 것은 붙는다.
TEST(ExtensionRegeneration_ActorsKeepTheirComponents) {
    for (const bool releasedMeanwhile : {false, true}) {
        ExtensionLogs logs;
        EventTrace trace;
        ExtensionGame game;
        REQUIRE(game.Start());
        World& world = game.Current();
        const ObjectHandle old = game.Spawn<HeroActor>();
        ComponentRequestHandle request = game.Request<HeroActor, Part>();
        ComponentRequestHandle extra = game.Request<HeroActor, ExtraPart>();
        ComponentRequestHandle late;
        ExtensionHandlerHandle handler = game.Listen(ObjectTypeIdOf<HeroActor>(), 'h', trace);
        CHECK(trace.Took("h+"));
        REQUIRE(game.engine->RunFrame());
        const ObjectHandle oldPart = world.FindComponent(old, ObjectTypeIdOf<Part>());
        REQUIRE(!oldPart.IsNull());

        auto fresh = Regenerate(game, old, oldPart, [&]() noexcept {
            CHECK(!game.Extensions().IsReceiver(old));
            late = game.Request<HeroActor, SinglePart>();
            if (releasedMeanwhile) {
                request.Reset();
            }
        });
        REQUIRE(fresh);
        const ObjectHandle hero = fresh.Value();
        CHECK(game.Extensions().IsReceiver(hero) && !game.Extensions().IsReceiver(old));
        CHECK(game.Count<Part>(hero) == (releasedMeanwhile ? 0u : 1u));
        CHECK(game.Count<ExtraPart>(hero) == 1 && game.Count<SinglePart>(hero) == 1);
        // 이어받았으므로 다시 시작할 수 없다.
        CHECK(game.Extensions().AddReceiver(world, hero).Error() == ErrorCode::AlreadyExists);
        CHECK(trace.Took(""));
        REQUIRE(game.engine->RunFrame());
        CHECK(game.Count<ExtraPart>(hero) == 1);
        request.Reset();
        extra.Reset();
        CHECK(game.Count<Part>(hero) == 0 && game.Count<ExtraPart>(hero) == 0);
        REQUIRE(world.DestroyActor(hero));
        REQUIRE(game.engine->RunFrame());
        CHECK(trace.Took("hR"));
        CHECK(logs.Took(0));
    }
}

// 밖에서 수신을 시작해 준 Actor는 스스로 AddReceiver를 부르지 않는다. 그래도 이어받고, 빠진
// 컴포넌트는 다음 프레임에 붙는다.
TEST(ExtensionRegeneration_ReceiversRegisteredFromOutside) {
    for (const bool releasedMeanwhile : {false, true}) {
        ExtensionLogs logs;
        EventTrace trace;
        ExtensionGame game;
        REQUIRE(game.Start());
        World& world = game.Current();
        ActorExtensionSubsystem& extensions = game.Extensions();
        const ObjectHandle old = game.Spawn<RockActor>();
        REQUIRE(extensions.AddReceiver(world, old));
        ComponentRequestHandle request = game.Request<RockActor, Part>();
        ComponentRequestHandle extra = game.Request<RockActor, ExtraPart>();
        ExtensionHandlerHandle handler = game.Listen(ObjectTypeIdOf<RockActor>(), 'r', trace);
        CHECK(trace.Took("r+"));
        REQUIRE(game.engine->RunFrame());
        const ObjectHandle oldPart = world.FindComponent(old, ObjectTypeIdOf<Part>());

        auto fresh = Regenerate(game, old, oldPart, [&]() noexcept {
            CHECK(!extensions.IsReceiver(old));
            if (releasedMeanwhile) {
                request.Reset();
            }
        });
        REQUIRE(fresh);
        const ObjectHandle rock = fresh.Value();
        CHECK(extensions.IsReceiver(rock));
        REQUIRE(game.engine->RunFrame());
        CHECK(game.Count<Part>(rock) == (releasedMeanwhile ? 0u : 1u));
        CHECK(game.Count<ExtraPart>(rock) == 1);
        CHECK(extensions.AddReceiver(world, rock).Error() == ErrorCode::AlreadyExists);
        CHECK(trace.Took(""));
        REQUIRE(extensions.RemoveReceiver(world, rock));
        CHECK(game.Count<Part>(rock) == 0 && game.Count<ExtraPart>(rock) == 0);
        CHECK(trace.Took("rR"));
        CHECK(logs.Took(0));
    }
}

// Actor는 그대로 두고 컴포넌트만 다시 만들다가 만들지 못하면 다음 프레임에 새로 붙는다.
TEST(ExtensionRegeneration_LostComponentsComeBack) {
    ExtensionLogs logs;
    EventTrace trace;
    ExtensionGame game;
    REQUIRE(game.Start());
    World& world = game.Current();
    const ObjectHandle hero = game.Spawn<HeroActor>();
    ComponentRequestHandle request = game.Request<HeroActor, Part>();
    ExtensionHandlerHandle handler = game.Listen(ObjectTypeIdOf<HeroActor>(), 'h', trace);
    REQUIRE(game.engine->RunFrame());
    CHECK(trace.Took("h+"));
    const ObjectHandle part = world.FindComponent(hero, ObjectTypeIdOf<Part>());
    REQUIRE(!part.IsNull());
    const ObjectHandle ended[] = {part};
    REQUIRE(world.EndComponentsForRegeneration(Span<const ObjectHandle>(ended, 1)));
    HandleMoves none{};
    REQUIRE(world.RemapRegeneratedHandles(&RemapMoves, &none));
    CHECK(game.Count<Part>(hero) == 0);
    REQUIRE(game.engine->RunFrame());
    CHECK(game.Count<Part>(hero) == 1);
    CHECK(trace.Took(""));
    request.Reset();
    CHECK(game.Count<Part>(hero) == 0);
    CHECK(logs.Took(0));
}

// 새로 만들지 못한 Actor의 수신 끝은 다음 프레임에 알린다.
TEST(ExtensionRegeneration_LostActorsSayGoodbye) {
    ExtensionLogs logs;
    EventTrace trace;
    ExtensionGame game;
    REQUIRE(game.Start());
    World& world = game.Current();
    const ObjectHandle squire = game.Spawn<SquireActor>();
    ExtensionHandlerHandle onHero = game.Listen(ObjectTypeIdOf<HeroActor>(), 'h', trace);
    ExtensionHandlerHandle onSquire = game.Listen(ObjectTypeIdOf<SquireActor>(), 's', trace);
    CHECK(trace.Took("h+s+"));
    const ObjectHandle ended[] = {squire};
    REQUIRE(world.EndActorsForRegeneration(Span<const ObjectHandle>(ended, 1)));
    HandleMoves none{};
    REQUIRE(world.RemapRegeneratedHandles(&RemapMoves, &none));
    CHECK(!game.Extensions().IsReceiver(squire));
    CHECK(trace.Took(""));
    REQUIRE(game.engine->RunFrame());
    CHECK(trace.Took("sRhR"));
    CHECK(game.Describes("receivers: 0"));
    REQUIRE(game.engine->RunFrame());
    CHECK(trace.Took(""));
    CHECK(logs.Took(0));
}

} // namespace rocks::test::extension_regeneration_tests_file
