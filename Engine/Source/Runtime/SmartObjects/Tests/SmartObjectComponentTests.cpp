#include "SmartObjectWorldTestSupport.h"

#include <Ai/Tests/AiCookedSceneSupport.h>

#include <Base/Compiler.h>
#include <EngineAssets/ComponentAssetSlots.h>
#include <SmartObjectsTestFixtures/TestMoodUser.generated.h>
#include <SmartObjectsTestFixtures/TestMoodUser.h>
#include <World/Tests/ComponentEditTestSupport.h>

// Actor를 Smart Object로 만드는 컴포넌트다(Docs/Design/SmartObject 4.9절).
namespace rocks::test {

namespace smart_object_component_tests_file {

namespace {

using namespace smart_object_test;

using Reason = SmartObjectChangeReason;
using State = SmartObjectSlotState;

constexpr uint64 CookedContextHigh = 0x534d4f434f4f4bull; // "SMOCOOK"
constexpr uint64 MissingDefinition = 0x3f;

// 컴포넌트의 event를 받은 기록이다.
struct ComponentEvents {
    bool Listen(WorldScene& scene, ObjectHandle component) noexcept {
        return scene.On(component, [&](SmartObjectComponent& value) noexcept {
            return value.onSmartObjectEvent
                .TryAddLambda(
                    [this](const SmartObjectEvent& event, WeakObjectRef<Actor> actor) noexcept {
                        log.Add(event);
                        interactor = actor.Handle();
                    })
                .IsOk();
        });
    }

    EventLog log;
    // 마지막 event의 상대 Actor다.
    ObjectHandle interactor;
};

// 쿠킹한 정의 에셋 하나와 그것을 로드하는 게임 World다.
struct AssetSeatScene {
    // 엔진이 끝난 뒤에 결합을 푼다.
    struct NativeTagBinding {
        ~NativeTagBinding() {
            tags::UnbindNativeTags(dictionary);
        }

        const tags::TagDictionary& dictionary;
    };

    // 로드 중에 끝난 요청의 통지 함수는 엔진보다 오래 사는 AssetManager가 쥔다. 그래서 엔진
    // 메모리도 에셋 쪽 allocator에서 받는다.
    AssetSeatScene() noexcept
        : definitions(PackageKind::Cooked), binding{definitions.tags.dictionary},
          cooked(definitions.env, CookedContextHigh), world(&definitions.env.allocator) {
    }

    bool Open() noexcept {
        if (!definitions.Ready() || definitions.Slot(1).IsNull() ||
            !definitions.Add(definitions.definition, &SmartObjectDefinition::defaultBehaviors,
                             definitions.Behavior<TestSlotBehavior>(1)) ||
            !tags::BindNativeTags(definitions.tags.dictionary).bound) {
            return false;
        }

        auto package =
            definitions.registry.TryPin<Package>(definitions.access, definitions.package.Handle());
        if (!package || !cooked.Add(Move(package.Value()), DefinitionScene::DefinitionId) ||
            !cooked.Publish()) {
            return false;
        }

        world.subsystems[1] = SmartObjectSubsystem::Type();
        world.config.sharedTags = &definitions.tags.dictionary;
        return world.Start(*cooked.manager).IsOk();
    }

    // 정의 id를 가리키는 컴포넌트가 있는 Actor를 만든다. 실패하면 빈 값이다.
    ObjectHandle Seat(uint64 id, ObjectHandle& component) noexcept {
        World& current = world.Current();
        auto actor = current.SpawnActorDeferred<Actor>();
        if (!actor) {
            return {};
        }

        auto added = current.AddComponent<SmartObjectComponent>(actor.Value());
        if (!added) {
            return {};
        }

        component = added.Value();
        const auto set = current.With<SmartObjectComponent>(
            component, [&](SmartObjectComponent& value) noexcept {
                SoftObjectRef<SmartObjectDefinition> asset(world.allocator);
                return asset.TryAssign(asset_test::FixedId(id), StringView()).IsOk() &&
                       value.SetDefinitionAsset(asset).IsOk();
            });
        return set && set.Value() && current.FinishSpawning(actor.Value()) ? actor.Value()
                                                                           : ObjectHandle{};
    }

    // component로 bool 함수를 부른다. 컴포넌트가 없으면 거짓이다.
    template <class Action>
    bool On(ObjectHandle component, Action&& action) noexcept {
        auto result = world.Current().With<SmartObjectComponent>(component, action);
        return result && result.Value();
    }

    bool Pending(ObjectHandle component) noexcept {
        return On(component,
                  [](SmartObjectComponent& value) noexcept { return value.IsLoadPending(); });
    }

    SmartObjectHandle ObjectOf(ObjectHandle component) noexcept {
        SmartObjectHandle object;
        (void)On(component, [&](SmartObjectComponent& value) noexcept {
            object = value.SmartObject();
            return true;
        });
        return object;
    }

    SharedPtr<const SmartObjectTemplate> DefinitionOf(ObjectHandle component) noexcept {
        SharedPtr<const SmartObjectTemplate> definition;
        (void)On(component, [&](SmartObjectComponent& value) noexcept {
            definition = value.Definition();
            return true;
        });
        return definition;
    }

    SmartObjectSubsystem& Objects() noexcept {
        return *world.Current().GetSubsystem<SmartObjectSubsystem>();
    }

    // 로드를 끝내고 두 frame을 돈다.
    bool Settle() noexcept {
        return cooked.Settle() && world.engine->RunFrame() && world.engine->RunFrame();
    }

    ConditionLogs logs;
    DefinitionScene definitions;
    NativeTagBinding binding;
    ai_cooked::AiCookedScene cooked;
    ai_cooked::AiAssetWorld world;
};

} // namespace

TEST(SmartObjectComponent_RegistersWhereItStands) {
    WorldScene scene;
    REQUIRE(scene.Open());
    SmartObjectSubsystem& objects = scene.Objects();
    ObjectHandle seat;
    const Vec3d place(10.0, 20.0, 30.0);
    const ObjectHandle actor = scene.Seat(place, seat);
    REQUIRE(!actor.IsNull());
    const SmartObjectHandle object = scene.ObjectOf(seat);
    REQUIRE(objects.IsValid(object));
    CHECK(objects.ComponentOf(object) == seat && objects.OwnerActor(object) == actor);
    const auto placed = objects.ObjectTransform(object);
    CHECK(placed && placed.Value().translation == place);

    // 두 번 등록할 수 없다.
    ErrorCode again = ErrorCode::None;
    REQUIRE(scene.On(seat, [&](SmartObjectComponent& value) noexcept {
        again = objects.Register(value).Error();
        return true;
    }));
    CHECK(again == ErrorCode::AlreadyExists && objects.ObjectCount() == 1);
}

TEST(SmartObjectComponent_EventsNameTheUser) {
    WorldScene scene;
    REQUIRE(scene.Open());
    SmartObjectSubsystem& objects = scene.Objects();
    ObjectHandle seat;
    REQUIRE(!scene.Seat(Vec3d{}, seat).IsNull());
    auto user = scene.world->SpawnActor<Actor>();
    ComponentEvents events;
    REQUIRE(user && events.Listen(scene, seat));
    const SmartObjectSlotHandle slot = SlotAt(scene.ObjectOf(seat), 0);
    const auto claim =
        objects.ClaimSlot(slot, SmartObjectClaimPriority::Normal, scene.User(user.Value()));
    REQUIRE(claim);
    CHECK(events.log.Is({Reason::SlotClaimed}) && events.interactor == user.Value());
    REQUIRE(scene.Occupy(claim.Value()));
    CHECK(events.interactor == user.Value());

    // SmartObjectActorUser에서 파생한 값도 된다.
    InstancedStruct<> derived;
    REQUIRE(derived.Emplace<smart_object_fixture::TestMoodUser>(scene.definitions.env.types,
                                                                scene.allocator));
    derived.Get<smart_object_fixture::TestMoodUser>()->userActor =
        WeakObjectRef<Actor>(user.Value());
    events.interactor = ObjectHandle{};
    REQUIRE(objects.SendSlotEvent(slot, {}, derived));
    CHECK(events.interactor == user.Value());

    // 다른 형식의 값이거나 값이 없으면 상대가 없다.
    REQUIRE(objects.SendSlotEvent(slot, {}, scene.Data(1)));
    CHECK(events.interactor.IsNull());
    REQUIRE(objects.ReleaseSlot(claim.Value()));
    CHECK(events.interactor == user.Value());
    REQUIRE(scene.On(seat, [](SmartObjectComponent& value) noexcept {
        return value.IsSmartObjectEnabled() && value.SetSmartObjectEnabled(false) &&
               !value.IsSmartObjectEnabled();
    }));
    CHECK(events.interactor.IsNull() && events.log.Count(Reason::ObjectDisabled) == 1);
    REQUIRE(scene.On(seat, [&](SmartObjectComponent& value) noexcept {
        return value.SetSmartObjectEnabledForReason(scene.Tag("Why.A"), false) &&
               value.SetSmartObjectEnabled(true) && !value.IsSmartObjectEnabled();
    }));
}

// Actor를 없애면 객체도 없어지고, 쓰던 쪽은 한 번 듣는다.
TEST(SmartObjectComponent_DestroyEndsTheObject) {
    WorldScene scene;
    REQUIRE(scene.Open());
    SmartObjectSubsystem& objects = scene.Objects();
    ObjectHandle seat;
    const ObjectHandle actor = scene.Seat(Vec3d{}, seat);
    REQUIRE(!actor.IsNull());
    const SmartObjectSlotHandle slot = SlotAt(scene.ObjectOf(seat), 0);
    EventLog log;
    ComponentEvents events;
    REQUIRE(objects.Subscribe(slot.object, log.Listener()) && events.Listen(scene, seat));
    REQUIRE(scene.Claim(slot).IsSet());
    log.count = 0;
    events.log.count = 0;
    REQUIRE(scene.world->DestroyActor(actor) && scene.Frame());
    CHECK(!objects.IsValid(slot.object) && objects.ObjectCount() == 0);
    CHECK(log.Is({Reason::ComponentUnbound, Reason::SlotReleased, Reason::ObjectDisabled}));

    // 컴포넌트는 풀렸다는 것까지 듣는다.
    CHECK(events.log.Is({Reason::ComponentUnbound}));
}

TEST(SmartObjectComponent_UnloadInterruptsOnce) {
    ConditionLogs logs;
    WorldScene scene(2);
    REQUIRE(scene.Open());
    SmartObjectSubsystem& objects = scene.Objects();
    auto level = scene.world->CreateLevel("Seats");
    REQUIRE(level);
    ObjectHandle seat;
    REQUIRE(!scene.Seat(Vec3d{}, seat, level.Value()).IsNull());
    const SmartObjectSlotHandle slot = SlotAt(scene.ObjectOf(seat), 1);
    const SmartObjectClaimHandle claim = scene.Claim(slot);
    REQUIRE(scene.Occupy(claim));
    uint32 stopped = 0;
    State before = State::Free;
    REQUIRE(objects.SetSlotInvalidated(
        claim, SmartObjectSubsystem::InvalidatedDelegate::CreateLambda(
                   [&](const SmartObjectClaimHandle&, State state) noexcept {
                       ++stopped;
                       before = state;
                   })));
    REQUIRE(scene.world->DestroyLevel(level.Value()) && scene.Frame());
    CHECK(stopped == 1 && before == State::Occupied);
    CHECK(!objects.IsValid(slot) && objects.ObjectCount() == 0 && logs.Total() == 0);
}

// 묶였다는 알림 안에서 자기 Actor를 없애도 된다.
TEST(SmartObjectComponent_ListenerCanDestroyTheActor) {
    WorldScene scene;
    REQUIRE(scene.Ready());
    ObjectHandle seats[2];
    ObjectHandle actors[2];
    for (usize index = 0; index < 2; ++index) {
        actors[index] = scene.Seat(Vec3d{}, seats[index]);
        REQUIRE(!actors[index].IsNull());
    }

    // 첫 컴포넌트를 등록하는 동안 둘째 Actor를 없앤다.
    World& world = *scene.world;
    REQUIRE(scene.On(seats[0], [&](SmartObjectComponent& value) noexcept {
        return value.onSmartObjectEvent
            .TryAddLambda([&](const SmartObjectEvent& event, WeakObjectRef<Actor>) noexcept {
                if (event.reason == Reason::ComponentBound) {
                    (void)world.DestroyActor(actors[0]);
                    (void)world.DestroyActor(actors[1]);
                }
            })
            .IsOk();
    }));
    REQUIRE(world.BeginPlay() && scene.Frame());
    CHECK(scene.Objects().ObjectCount() == 0);
}

// 정의는 등록하지 않은 동안에만 바뀐다.
TEST(SmartObjectComponent_DefinitionIsFixedWhileRegistered) {
    ConditionLogs logs;
    WorldScene scene;
    REQUIRE(scene.Open() && scene.Shape());
    auto actor = scene.world->SpawnActor<Actor>();
    REQUIRE(actor);
    auto added = scene.world->AddComponent<SmartObjectComponent>(actor.Value());
    REQUIRE(added);
    const ObjectHandle seat = added.Value();
    CHECK(!scene.ObjectOf(seat).IsSet());

    // World에 이미 있으면 두는 즉시 등록한다.
    REQUIRE(scene.On(seat, [&](SmartObjectComponent& value) noexcept {
        return value.SetDefinition(scene.Shape()).IsOk();
    }));
    CHECK(scene.ObjectOf(seat).IsSet() && logs.Total() == 0);
    REQUIRE(scene.On(seat, [&](SmartObjectComponent& value) noexcept {
        return value.SetDefinition({}).Error() == ErrorCode::Busy &&
               value.Definition() == scene.Shape();
    }));
    CHECK(logs.Count(LogLevel::Warning, "can't change while it is registered") == 1);

    // 등록을 풀면 바꿀 수 있다.
    REQUIRE(scene.On(seat, [&](SmartObjectComponent& value) noexcept {
        return scene.Objects().Unregister(value).IsOk() && value.SetDefinition({}).IsOk() &&
               !value.Definition();
    }));
    CHECK(!scene.ObjectOf(seat).IsSet() && scene.Objects().ObjectCount() == 0);
}

TEST(SmartObjectComponent_LoadsItsDefinition) {
    AssetSeatScene scene;
    REQUIRE(scene.Open());
    ObjectHandle seats[2];
    ObjectHandle actors[2];
    for (usize index = 0; index < 2; ++index) {
        actors[index] = scene.Seat(DefinitionScene::DefinitionId, seats[index]);
        REQUIRE(!actors[index].IsNull());
        CHECK(scene.Pending(seats[index]) && !scene.ObjectOf(seats[index]).IsSet());
    }

    // 정의를 기다리는 동안 Actor는 시작하지 않는다.
    REQUIRE(scene.world.engine->RunFrame());
    CHECK(!scene.world.Playing(actors[0]));
    REQUIRE(scene.Settle());
    CHECK(scene.world.Playing(actors[0]) && !scene.Pending(seats[0]));
    CHECK(scene.Objects().ObjectCount() == 2 && scene.logs.Total() == 0);

    // 실행 사본은 나눠 쓴다.
    const auto shared = scene.DefinitionOf(seats[0]);
    CHECK(shared && shared == scene.DefinitionOf(seats[1]) && shared->Slots().Size() == 1);
    CHECK(scene.Objects().Definition(scene.ObjectOf(seats[1])) == shared);

    // 기다리는 동안 없앤 Actor의 정의는 버린다.
    const ObjectHandle gone = scene.Seat(DefinitionScene::DefinitionId, seats[0]);
    REQUIRE(!gone.IsNull() && scene.world.Current().DestroyActor(gone) && scene.Settle());
    CHECK(scene.Objects().ObjectCount() == 2 && scene.logs.Total() == 0);
}

TEST(SmartObjectComponent_MissingDefinitionWarns) {
    AssetSeatScene scene;
    REQUIRE(scene.Open());
    ObjectHandle seat;
    const ObjectHandle actor = scene.Seat(MissingDefinition, seat);
    REQUIRE(!actor.IsNull() && scene.Settle());
    CHECK(scene.logs.Count(LogLevel::Warning, "Smart object definition") == 1);
    CHECK(scene.world.Playing(actor) && !scene.ObjectOf(seat).IsSet());
}

#if ROCKS_WITH_EDITOR_DATA
TEST(SmartObjectComponent_DefinitionField) {
    using namespace component_edit_test_support;
    AssetSeatScene scene;
    REQUIRE(scene.Open());
    ObjectHandle seat;
    REQUIRE(!scene.Seat(MissingDefinition, seat).IsNull() && scene.Settle());
    World& world = scene.world.Current();
    ComponentEditTarget target{&world, &world.Objects().Types(), &scene.world.allocator, seat,
                               GeneratedType<SmartObjectComponent>::Id()};
    CHECK(BrokenEditFields<SmartObjectComponent>(target) == 0);
    CHECK(target.CanEdit("definitionAsset"));

    // 편집하면 다시 로드하고, 등록한 동안은 편집할 수 없다.
    EditRecorder recorder(target);
    REQUIRE(recorder.ready && target.EditAsset("definitionAsset",
                                               asset_test::FixedId(DefinitionScene::DefinitionId)));
    world.FlushDeferredEditEffects();
    CHECK(scene.Pending(seat));
    REQUIRE(scene.Settle());
    CHECK(scene.ObjectOf(seat).IsSet() && !target.CanEdit("definitionAsset"));

    // 등록한 동안의 undo는 다음 등록부터 쓴다.
    const SmartObjectHandle object = scene.ObjectOf(seat);
    REQUIRE(recorder.Undo());
    world.FlushDeferredEditEffects();
    CHECK(scene.Objects().IsValid(object) && !scene.Pending(seat));
    const auto again = [&]() noexcept {
        const auto done =
            world.With<SmartObjectComponent>(seat, [&](SmartObjectComponent& value) noexcept {
                return scene.Objects().Unregister(value).IsOk() &&
                       scene.Objects().Register(value).IsOk();
            });
        return done && done.Value();
    };
    REQUIRE(again());
    // 되돌린 값은 없는 에셋이라 기다릴 로드가 없다.
    CHECK(!scene.ObjectOf(seat).IsSet() && !scene.Pending(seat));
    REQUIRE(scene.Settle());
    CHECK(!scene.ObjectOf(seat).IsSet() && !scene.DefinitionOf(seat));
}
#endif

} // namespace smart_object_component_tests_file

} // namespace rocks::test
