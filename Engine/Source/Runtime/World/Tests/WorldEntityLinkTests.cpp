#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/Private/LevelStripAccess.h>
#include <World/World.h>
#include <World/WorldCreationPermit.h>
#include <WorldTestFixtures/ExpandedReferenceFixture.generated.h>
#include <WorldTestFixtures/PrefabFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// 연결이 채운 자리를 게임이 쓴 값과 가리는 시험이다(World::IsFilledByEntityLink). 셀을 나누는 대신
// 행을 Level에 바로 넣는다. 연결을 잇고 놓는 규칙의 끝단 시험은 ScriptLevelLinkTests.cpp에 있다.
namespace rocks::world_entity_link_tests_file {

using world_fixture::ExpandedReferenceLink;
using world_fixture::ExpandedReferenceProbe;
using world_fixture::PrefabLinkActor;

namespace {

template <class T>
Guid FieldIdOf(StringView name) noexcept {
    for (const FieldSchema& field : TypeOf<T>().fields) {
        if (StringView(field.name.Data(), field.name.Size()) == name) {
            return field.id;
        }
    }

    CHECK(false);
    return Guid{};
}

// 가리키는 쪽의 Level 하나와, 뒤에 올리는 대상 Level 하나다.
struct LinkScene {
    LinkScene() noexcept : failing(allocator), types(allocator), modules(types, allocator) {
        REQUIRE(RegisterWorldTypes(modules));
        REQUIRE(generated::WorldTestFixtures::RegisterModuleTypes(modules));
        WorldDesc desc;
        desc.name = "EntityLinks";
        desc.context = {0x454c4e4bull, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        auto made = UniquePtr<World>::TryMake(allocator, failing, types, desc);
        REQUIRE(made);
        world = Move(made.Value());
        REQUIRE(world->Initialize());
        near = NewLevel("Near");
        const ObjectHandle actor = Spawn(near);
        auto added = world->AddComponent<ExpandedReferenceProbe>(actor);
        REQUIRE(added);
        probe = added.Value();
        far = NewLevel("Far");
        door = Spawn(far);
        other = Spawn(near);
    }

    ~LinkScene() {
        CHECK(world->Shutdown());
        world.Reset();
        CHECK(modules.Unregister());
    }

    ObjectHandle NewLevel(StringView name) noexcept {
        auto level = world->CreateLevel(name);
        CHECK(level);
        return level ? level.Value() : ObjectHandle{};
    }

    ObjectHandle Spawn(ObjectHandle level) noexcept {
        SpawnParams params;
        params.level = level;
        auto actor = world->SpawnActor(ObjectTypeIdOf<Actor>(), params);
        CHECK(actor);
        return actor ? actor.Value() : ObjectHandle{};
    }

    // index가 음수가 아니면 배열의 원소다. count는 쿠킹할 때의 원소 수다.
    void AddRow(const Guid& field, int32 index = -1, uint32 count = 0,
                const Guid& member = {}) noexcept {
        const Guid target = world->GetEntityId(door);
        CHECK(world->With<Level>(near, [&](Level& level) noexcept {
            Array<LevelEntityLink>& rows = detail::LevelStripAccess::EntityLinks(level);
            LevelEntityLink row(rows.GetAllocator());
            row.referrer = WeakObjectRef<Object>(probe);
            LevelExpandedReferenceStep step;
            step.field = field;
            step.indexed = index >= 0;
            step.index = step.indexed ? static_cast<uint32>(index) : 0;
            CHECK(row.path.TryPushBack(step));
            if (step.indexed) {
                CHECK(row.counts.TryPushBack(count));
            }

            if (member != Guid{}) {
                LevelExpandedReferenceStep inner;
                inner.field = member;
                CHECK(row.path.TryPushBack(inner));
            }

            row.target.entity = target;
            CHECK(rows.TryPushBack(Move(row)));
        }));
    }

    // 편입하지 않은 PrefabLinkActor다. weakList의 원소는 둘이다.
    void Make(RootRef<Object>& held) noexcept {
        auto permit = world->BeginExternalCreation();
        REQUIRE(permit);
        auto context = permit.Value().CreateContext(allocator);
        REQUIRE(context);
        auto actor = context.Value()->Create<Actor>(ObjectTypeIdOf<PrefabLinkActor>());
        REQUIRE(actor);
        const ObjectHandle handle = actor.Value();
        CHECK(context.Value()->Commit(Span<const ObjectHandle>(&handle, 1),
                                      Span<RootRef<Object>>(&held, 1)));
        auto sized = world->Objects().Resolve<PrefabLinkActor>(world->Access(), handle);
        REQUIRE(sized);
        auto value = sized.Value().Get();
        REQUIRE((value && value.Value()->weakList.TryResize(2)));
    }

    // made를 entity로 편입한다.
    Result<ActorAdoption> Adopt(RootRef<Object> made, const Guid& entity,
                                Span<const ActorAdoptLink> links) noexcept {
        ActorAdoptGroup group;
        group.actorCount = 1;
        ActorAdoptOptions options;
        options.level = near;
        options.entityIds = Span<const Guid>(&entity, 1);
        options.groups = Span<const ActorAdoptGroup>(&group, 1);
        options.entityLinks = links;
        return world->AdoptActors(Span<RootRef<Object>>(&made, 1), options);
    }

    ObjectHandle WeakOf(ObjectHandle actor) noexcept {
        auto weak = world->With<PrefabLinkActor>(
            actor, [](PrefabLinkActor& value) noexcept { return value.weak.Handle(); });
        CHECK(weak);
        return weak && world->HasActor(weak.Value()) ? weak.Value() : ObjectHandle{};
    }

    template <class F>
    void Edit(F&& change) noexcept {
        CHECK(world->With<ExpandedReferenceProbe>(probe, change));
    }

    bool IsFilled(StringView field) noexcept {
        return world->IsFilledByEntityLink(probe, FieldIdOf<ExpandedReferenceProbe>(field));
    }

    SystemAllocator allocator;
    test::NFailAllocator failing;
    TypeRegistry types;
    ModuleRegistration modules;
    UniquePtr<World> world;
    ObjectHandle near;
    ObjectHandle far;
    ObjectHandle probe;
    ObjectHandle door;
    ObjectHandle other;
};

} // namespace

TEST(WorldEntityLinks_FilledFieldsAreTold) {
    LinkScene scene;
    CHECK(!scene.IsFilled("single"));
    scene.AddRow(FieldIdOf<ExpandedReferenceProbe>("single"));
    CHECK(!scene.IsFilled("single")); // 아직 잇지 않았다
    REQUIRE(scene.world->AdoptEntityLinks(scene.near));
    CHECK(scene.IsFilled("single"));
    // 다른 필드와 다른 객체가 아니다.
    CHECK((!scene.IsFilled("locked") && !scene.IsFilled("list") && !scene.IsFilled("link")));
    CHECK(!scene.world->IsFilledByEntityLink(scene.other,
                                             FieldIdOf<ExpandedReferenceProbe>("single")));

    // 게임이 다른 것을 썼다.
    scene.Edit([&](ExpandedReferenceProbe& probe) noexcept {
        probe.single = WeakObjectRef<Object>(scene.other);
    });
    CHECK(!scene.IsFilled("single"));
    // 같은 대상을 다시 썼으면 연결의 값과 가릴 수 없다.
    scene.Edit([&](ExpandedReferenceProbe& probe) noexcept {
        probe.single = WeakObjectRef<Object>(scene.door);
    });
    CHECK(scene.IsFilled("single"));
    // 대상이 있는데 지웠다.
    scene.Edit(
        [](ExpandedReferenceProbe& probe) noexcept { probe.single = WeakObjectRef<Object>(); });
    CHECK(!scene.IsFilled("single"));
}

TEST(WorldEntityLinks_UnloadedTargetsAreStillFilled) {
    LinkScene scene;
    scene.AddRow(FieldIdOf<ExpandedReferenceProbe>("single"));
    REQUIRE(scene.world->AdoptEntityLinks(scene.near));
    REQUIRE(scene.world->DestroyLevel(scene.far));
    REQUIRE(scene.world->Settle());
    CHECK(scene.IsFilled("single")); // 비었지만 게임이 지운 것이 아니다
    scene.Edit([&](ExpandedReferenceProbe& probe) noexcept {
        probe.single = WeakObjectRef<Object>(scene.other);
    });
    CHECK(!scene.IsFilled("single"));
    // 가리키는 쪽이 내려가면 연결도 없다.
    const Guid field = FieldIdOf<ExpandedReferenceProbe>("single");
    REQUIRE(scene.world->DestroyLevel(scene.near));
    REQUIRE(scene.world->Settle());
    CHECK(!scene.world->IsFilledByEntityLink(scene.probe, field));
}

TEST(WorldEntityLinks_ElementsAndMembersAreTold) {
    LinkScene scene;
    scene.Edit([](ExpandedReferenceProbe& probe) noexcept { CHECK(probe.list.TryResize(3)); });
    scene.AddRow(FieldIdOf<ExpandedReferenceProbe>("list"), 1, 3);
    scene.AddRow(FieldIdOf<ExpandedReferenceProbe>("list"), 2, 3);
    scene.AddRow(FieldIdOf<ExpandedReferenceProbe>("link"), -1, 0,
                 FieldIdOf<ExpandedReferenceLink>("target"));
    REQUIRE(scene.world->AdoptEntityLinks(scene.near));
    CHECK((scene.IsFilled("list") && scene.IsFilled("link")));
    // 하나라도 남았으면 그렇다고 한다.
    scene.Edit([&](ExpandedReferenceProbe& probe) noexcept {
        probe.list[1] = WeakObjectRef<Object>(scene.other);
    });
    CHECK(scene.IsFilled("list"));
    scene.Edit([&](ExpandedReferenceProbe& probe) noexcept {
        probe.list[2] = WeakObjectRef<Object>(scene.other);
    });
    CHECK((!scene.IsFilled("list") && scene.IsFilled("link")));
    scene.Edit([&](ExpandedReferenceProbe& probe) noexcept {
        probe.link.target = WeakObjectRef<Object>(scene.other);
    });
    CHECK(!scene.IsFilled("link"));
}

TEST(WorldEntityLinks_ResizedArraysAreTheGames) {
    LinkScene scene;
    scene.Edit([](ExpandedReferenceProbe& probe) noexcept { CHECK(probe.list.TryResize(2)); });
    scene.AddRow(FieldIdOf<ExpandedReferenceProbe>("list"), 0, 2);
    REQUIRE(scene.world->AdoptEntityLinks(scene.near));
    CHECK(scene.IsFilled("list"));
    scene.Edit([](ExpandedReferenceProbe& probe) noexcept { CHECK(probe.list.TryResize(4)); });
    CHECK(!scene.IsFilled("list"));
}

// 읽지 못하면 게임이 바꿨다고 하지 않는다. 진단이 거짓 경고를 내는 것보다 낫다.
TEST(WorldEntityLinks_AllocationFailuresAreNotTheGames) {
    LinkScene scene;
    scene.Edit([](ExpandedReferenceProbe& probe) noexcept { CHECK(probe.list.TryResize(2)); });
    scene.AddRow(FieldIdOf<ExpandedReferenceProbe>("list"), 0, 2);
    REQUIRE(scene.world->AdoptEntityLinks(scene.near));
    bool reached = true;
    for (uint64 attempt = 1; reached; ++attempt) {
        REQUIRE(attempt < 100);
        scene.failing.FailOnAttempt(attempt);
        const bool filled = scene.IsFilled("list");
        reached = scene.failing.Attempts() >= attempt;
        scene.failing.DisableFailure();
        CHECK(filled);
    }
}

// 채우기 바로 앞에 묻는 쪽이다.
struct LinkAsker {
    static bool Ask(void* owner, World&, ObjectHandle referrer,
                    Span<const PathStep> path) noexcept {
        auto& self = *static_cast<LinkAsker*>(owner);
        ++self.calls;
        self.referrer = referrer;
        self.steps = path.Size();
        self.field = path[0].fieldId;
        return self.answer;
    }

    bool answer = false;
    uint32 calls = 0;
    ObjectHandle referrer{};
    usize steps = 0;
    Guid field{};
};

TEST(WorldEntityLinks_FiltersKeepTheirFields) {
    LinkScene scene;
    World& world = *scene.world;
    const Guid single = FieldIdOf<ExpandedReferenceProbe>("single");
    LinkAsker asker;
    LinkAsker other;
    CHECK(world.SetEntityLinkFilter(nullptr, &asker).Error() == ErrorCode::NotFound);
    REQUIRE(world.SetEntityLinkFilter(&LinkAsker::Ask, &asker));
    CHECK(world.SetEntityLinkFilter(&LinkAsker::Ask, &other).Error() == ErrorCode::AlreadyExists);
    CHECK(world.SetEntityLinkFilter(nullptr, &other).Error() == ErrorCode::NotFound);

    // 거짓이면 쓰지 않고 연결을 버린다.
    scene.AddRow(single);
    scene.AddRow(FieldIdOf<ExpandedReferenceProbe>("link"), -1, 0,
                 FieldIdOf<ExpandedReferenceLink>("target"));
    REQUIRE(world.AdoptEntityLinks(scene.near));
    CHECK((asker.calls == 2 && asker.referrer == scene.probe && other.calls == 0));
    CHECK((asker.steps == 2 && asker.field == FieldIdOf<ExpandedReferenceProbe>("link")));
    CHECK((!scene.IsFilled("single") && !scene.IsFilled("link")));
    scene.Edit([](ExpandedReferenceProbe& probe) noexcept {
        CHECK((probe.single.Handle().IsNull() && probe.link.target.Handle().IsNull()));
    });
    asker.answer = true;
    REQUIRE(world.AdoptEntityLinks(scene.far));
    CHECK(asker.calls == 2); // 버린 것은 다시 묻지 않는다

    // 참이면 채운다. 대상이 없으면 묻지 않는다.
    scene.AddRow(single);
    REQUIRE(world.AdoptEntityLinks(scene.near));
    CHECK((asker.calls == 3 && scene.IsFilled("single")));
    REQUIRE(world.DestroyLevel(scene.far));
    REQUIRE(world.Settle());
    scene.AddRow(FieldIdOf<ExpandedReferenceProbe>("locked"));
    REQUIRE(world.AdoptEntityLinks(scene.near));
    CHECK(asker.calls == 3);
    REQUIRE(world.SetEntityLinkFilter(nullptr, &asker));
}

// 메모리가 없어 다 채우지 못하면 다음 Tick이 이어서 한다.
TEST(WorldEntityLinks_ShortagesAreFinishedByTheNextTick) {
    bool reached = true;
    uint32 failures = 0;
    for (uint64 attempt = 1; reached; ++attempt) {
        REQUIRE(attempt < 200);
        LinkScene scene;
        World& world = *scene.world;
        scene.Edit([](ExpandedReferenceProbe& probe) noexcept { CHECK(probe.list.TryResize(2)); });
        scene.AddRow(FieldIdOf<ExpandedReferenceProbe>("single"));
        scene.AddRow(FieldIdOf<ExpandedReferenceProbe>("list"), 1, 2);
        scene.AddRow(FieldIdOf<ExpandedReferenceProbe>("link"), -1, 0,
                     FieldIdOf<ExpandedReferenceLink>("target"));
        scene.failing.FailOnAttempt(attempt);
        const auto linked = world.AdoptEntityLinks(scene.near);
        reached = scene.failing.Attempts() >= attempt;
        scene.failing.DisableFailure();
        if (!linked) {
            ++failures;
            CHECK(linked.Error() == ErrorCode::OutOfMemory);
            REQUIRE(world.Tick(1.0 / 60.0));
        }

        CHECK((scene.IsFilled("single") && scene.IsFilled("list") && scene.IsFilled("link")));
        for (const StringView field : {StringView("single"), StringView("list")}) {
            CHECK(
                !world.TakeEntityLinkNotice(scene.probe, FieldIdOf<ExpandedReferenceProbe>(field)));
        }

        // 다시 할 것이 남지 않았다. 게임이 쓴 것을 되돌리지 않는다.
        scene.Edit(
            [](ExpandedReferenceProbe& probe) noexcept { probe.single = WeakObjectRef<Object>(); });
        REQUIRE(world.Tick(1.0 / 60.0));
        CHECK(!scene.IsFilled("single"));
    }

    CHECK(failures > 3);
}

// 저장하느라 잡은 객체는 읽을 수만 있다. 놓은 뒤에 이어서 한다.
TEST(WorldEntityLinks_BusyReferrersAreFinishedLater) {
    LinkScene scene;
    World& world = *scene.world;
    scene.AddRow(FieldIdOf<ExpandedReferenceProbe>("single"));
    {
        auto pin = world.Objects().PinForEncode(world.Access(), scene.probe);
        REQUIRE(pin);
        const auto linked = world.AdoptEntityLinks(scene.near);
        CHECK((!linked && linked.Error() == ErrorCode::Busy && !scene.IsFilled("single")));
    }

    REQUIRE(world.Tick(1.0 / 60.0));
    CHECK(scene.IsFilled("single"));
}

struct LinkKeeper {
    static bool Keep(void* owner, World&, ObjectHandle referrer, Span<const PathStep> path,
                     const Guid& target) noexcept {
        auto& self = *static_cast<LinkKeeper*>(owner);
        ++self.calls;
        self.referrer = referrer;
        self.target = target;
        return path[0].fieldId == self.kept;
    }

    Guid kept{};
    uint32 calls = 0;
    ObjectHandle referrer{};
    Guid target{};
};

TEST(WorldEntityLinks_ActorLinksCanBeDropped) {
    LinkScene scene;
    World& world = *scene.world;
    const Guid door = world.GetEntityId(scene.door);
    scene.AddRow(FieldIdOf<ExpandedReferenceProbe>("single"));
    scene.AddRow(FieldIdOf<ExpandedReferenceProbe>("link"), -1, 0,
                 FieldIdOf<ExpandedReferenceLink>("target"));
    REQUIRE(world.AdoptEntityLinks(scene.near));
    LinkKeeper keeper{.kept = FieldIdOf<ExpandedReferenceProbe>("link")};
    world.DropActorEntityLinks(scene.other, &LinkKeeper::Keep, &keeper);
    CHECK((keeper.calls == 0 && scene.IsFilled("single")));
    world.DropActorEntityLinks(world.GetOwningActor(scene.probe), &LinkKeeper::Keep, &keeper);
    CHECK((keeper.calls == 2 && keeper.referrer == scene.probe && keeper.target == door));
    CHECK((!scene.IsFilled("single") && scene.IsFilled("link")));
    // 대상이 내려가 있어도 묻는다.
    REQUIRE((world.DestroyLevel(scene.far) && world.Settle()));
    world.DropActorEntityLinks(world.GetOwningActor(scene.probe), &LinkKeeper::Keep, &keeper);
    CHECK((keeper.calls == 3 && scene.IsFilled("link")));
}

// 이어서 하기 전에 레벨을 내렸다.
TEST(WorldEntityLinks_UnfinishedLevelsCanBeUnloaded) {
    LinkScene scene;
    World& world = *scene.world;
    scene.AddRow(FieldIdOf<ExpandedReferenceProbe>("single"));
    scene.failing.FailFromAttempt(1);
    CHECK(!world.AdoptEntityLinks(scene.near));
    scene.failing.DisableFailure();
    REQUIRE(world.DestroyLevel(scene.near));
    REQUIRE((world.Tick(1.0 / 60.0) && world.Tick(1.0 / 60.0)));
    CHECK(world.AdoptEntityLinks(scene.far));
}

// 편입에 넘긴 연결은 대상이 이미 있으면 바로, 없으면 편입될 때 채워진다. 가리키는 쪽이 없어지면
// 그 연결만 없어진다.
TEST(WorldEntityLinks_AdoptedActorsBringTheirLinks) {
    LinkScene scene;
    World& world = *scene.world;
    const Guid single = FieldIdOf<ExpandedReferenceProbe>("single");
    scene.AddRow(single);
    REQUIRE(world.AdoptEntityLinks(scene.near));
    REQUIRE(world.EntityLinkCount() == 1);
    const PathStep weak{FieldIdOf<PrefabLinkActor>("weak")};
    const Guid firstId{0x574c4e4bull, 1};
    const Guid secondId{0x574c4e4bull, 2};
    for (uint32 round = 0; round < 4; ++round) {
        // 둘이 서로를 가리킨다.
        RootRef<Object> first;
        scene.Make(first);
        const ObjectHandle firstActor = first.Handle();
        const ActorAdoptLink toSecond{firstActor, Span<const PathStep>(&weak, 1), secondId};
        REQUIRE(scene.Adopt(Move(first), firstId, Span<const ActorAdoptLink>(&toSecond, 1)));
        CHECK((world.EntityLinkCount() == 2 && scene.WeakOf(firstActor).IsNull()));
        RootRef<Object> second;
        scene.Make(second);
        const ObjectHandle secondActor = second.Handle();
        const ActorAdoptLink toFirst{secondActor, Span<const PathStep>(&weak, 1), firstId};
        REQUIRE(scene.Adopt(Move(second), secondId, Span<const ActorAdoptLink>(&toFirst, 1)));
        CHECK((scene.WeakOf(firstActor) == secondActor && scene.WeakOf(secondActor) == firstActor));
        CHECK(world.EntityLinkCount() == 3);
        REQUIRE(world.DestroyActor(round % 2 == 0 ? firstActor : secondActor));
        REQUIRE(world.Settle());
        CHECK(world.EntityLinkCount() == 2);
        CHECK(scene.WeakOf(round % 2 == 0 ? secondActor : firstActor).IsNull());
        REQUIRE(world.DestroyActor(round % 2 == 0 ? secondActor : firstActor));
        REQUIRE(world.Settle());
        CHECK((world.EntityLinkCount() == 1 && scene.IsFilled("single")));
    }

    // 레벨이 내려가면 남은 것도 없다.
    RootRef<Object> last;
    scene.Make(last);
    const ActorAdoptLink link{last.Handle(), Span<const PathStep>(&weak, 1), secondId};
    REQUIRE(scene.Adopt(Move(last), firstId, Span<const ActorAdoptLink>(&link, 1)));
    REQUIRE(world.DestroyLevel(scene.near));
    REQUIRE(world.Settle());
    CHECK(world.EntityLinkCount() == 0);
}

// 잘못된 연결이면 편입 전체를 하지 않는다.
TEST(WorldEntityLinks_AdoptionRejectsBadLinks) {
    LinkScene scene;
    World& world = *scene.world;
    const PathStep weak{FieldIdOf<PrefabLinkActor>("weak")};
    const Guid id{0x574c4e4bull, 1};
    const Span<const PathStep> path(&weak, 1);
    for (uint32 kind = 0; kind < 3; ++kind) {
        RootRef<Object> made;
        scene.Make(made);
        ActorAdoptLink link{made.Handle(), path, id};
        if (kind == 0) {
            link.referrer = scene.probe; // 편입하는 것이 아니다
        } else if (kind == 1) {
            link.path = {};
        } else {
            link.entity = Guid{};
        }

        const WorldStats before = world.Stats();
        const auto adopted = scene.Adopt(Move(made), id, Span<const ActorAdoptLink>(&link, 1));
        CHECK(adopted.Error() == ErrorCode::InvalidArgument);
        CHECK((world.Stats().actors == before.actors && world.EntityLinkCount() == 0));
    }
}

} // namespace rocks::world_entity_link_tests_file
