#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/String.h>
#include <Object/ConstructionContext.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <World/WorldCreationPermit.h>

// 바깥에서 만든 Component를 있는 Actor에 넣는 시험이다(Docs/Design/RocksStrata/
// 62-ComponentDuplicate.ko.md 62.3절): MakeComponentName, AdoptComponents, PrepareComponentCluster.
using namespace rocks;
namespace world_component_adoption_tests_file {

namespace {

constexpr double FrameSeconds = 1.0 / 60.0;
constexpr usize MaxBuilt = 4;

uint32 registerCount = 0;

class PlainComponent final : public Component {
    ROCKS_NATIVE_TYPE(PlainComponent, Component, 0x5d20b7e94c8a1f36ull, 0xa1f49c3be07d5282ull)

public:
    using Component::Component;

protected:
    Result<void> OnRegister() noexcept override {
        ++registerCount;
        return Result<void>::Success();
    }
};

namespace twin {

// PlainComponent와 이름의 끝 조각이 같은 다른 타입이다.
class PlainComponent final : public Component {
    ROCKS_NATIVE_TYPE(twin::PlainComponent, Component, 0x0fb3a85c62d9471eull, 0xc86e1d5fb4a03927ull)

public:
    using Component::Component;
};

} // namespace twin

class LonelyComponent final : public Component {
    ROCKS_NATIVE_TYPE(LonelyComponent, Component, 0x84c61ea9f7350bd2ull, 0x39d7f082ac5b6e14ull)

public:
    using Component::Component;

    ComponentTypeRules TypeRules() const noexcept override {
        ComponentTypeRules rules;
        rules.unique = true;
        return rules;
    }
};

// PlainComponent가 있어야 한다.
class NeedsPlain final : public Component {
    ROCKS_NATIVE_TYPE(NeedsPlain, Component, 0xe15b90d43f6c28a7ull, 0x7024cb8e9ad1f563ull)

public:
    using Component::Component;

    ComponentTypeRules TypeRules() const noexcept override {
        static const TypeId needs[] = {ObjectTypeIdOf<PlainComponent>()};
        ComponentTypeRules rules;
        rules.required = needs;
        return rules;
    }
};

struct AdoptFixture {
    explicit AdoptFixture(WorldKind kind = WorldKind::Editor) noexcept
        : types(allocator), modules(types, allocator) {
        registerCount = 0;
        registered = RegisterWorldTypes(modules).IsOk() && Register<PlainComponent>() &&
                     Register<twin::PlainComponent>() && Register<LonelyComponent>() &&
                     Register<NeedsPlain>();
        WorldDesc desc;
        desc.name = "ComponentAdoption";
        desc.context = {0x434d4144ull, 1u};
        desc.timeStep = {FrameSeconds, 0.25, 8};
        desc.kind = kind;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
        }
    }

    ~AdoptFixture() {
        world.Reset();
        while (tokenCount != 0) {
            CHECK(types.Unregister(tokens[--tokenCount]).IsOk());
        }

        CHECK(modules.Unregister().IsOk());
    }

    template <class T>
    bool Register() noexcept {
        auto token = RegisterNativeClass<T>(types);
        if (!token || tokenCount == MaxTokens) {
            return false;
        }

        tokens[tokenCount++] = token.Value();
        return true;
    }

    // outer 아래에 types의 Component를 만들어 공개한다. 이름은 MakeComponentName이 짓는다.
    bool Build(ObjectHandle outer, Span<const TypeId> kinds, Span<RootRef<Object>> out) noexcept {
        Array<String> names(allocator);
        for (const TypeId& kind : kinds) {
            String name(allocator);
            if (!world->MakeComponentName(outer, kind, names.View(), name) ||
                !names.TryPushBack(Move(name))) {
                return false;
            }
        }

        auto permit = world->BeginExternalCreation();
        if (!permit) {
            return false;
        }

        auto context = permit.Value().CreateContext(allocator);
        if (!context) {
            return false;
        }

        ObjectHandle made[MaxBuilt];
        for (usize index = 0; index < kinds.Size(); ++index) {
            auto component =
                context.Value()->Create<Component>(kinds[index], outer, names[index].View());
            if (!component) {
                return false;
            }

            made[index] = component.Value();
        }

        const Span<const ObjectHandle> roots(made, kinds.Size());
        return world->PrepareComponentCluster(*context.Value(), outer, roots).IsOk() &&
               context.Value()->Commit(roots, out).IsOk();
    }

    // actor의 Component 수다. 장부와 Actor의 목록이 다르면 NotSame이다.
    usize CountOf(ObjectHandle actor) noexcept {
        auto count = world->GetComponents(actor, {});
        auto listed = world->With<Actor>(
            actor, [](Actor& value) noexcept { return value.Components().Size(); });
        return count && listed && count.Value() == listed.Value() ? count.Value() : NotSame;
    }

    bool IsAlive(ObjectHandle handle) noexcept {
        auto state = world->Objects().InspectLifecycle(world->Access(), handle);
        return state && state.Value() == ObjectLifecycle::Alive;
    }

    bool InCluster(ObjectHandle handle) noexcept {
        auto member = world->Objects().InspectClusterMembership(world->Access(), handle);
        return member && member.Value();
    }

    static constexpr usize NotSame = ~usize{0};
    static constexpr usize MaxTokens = 4;
    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken tokens[MaxTokens];
    usize tokenCount = 0;
    bool registered = false;
    UniquePtr<World> world;
};

} // namespace

// 목록 끝에 준 차례로 들어가고 hook은 FinishAddingComponent까지 부르지 않는다.
TEST(WorldAdoptComponents_AppendsWithoutHooks) {
    AdoptFixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto actor = world.SpawnActor<Actor>();
    REQUIRE(actor);
    auto first = world.AddComponent<PlainComponent>(actor.Value());
    REQUIRE(first);
    registerCount = 0;

    const TypeId kinds[] = {ObjectTypeIdOf<PlainComponent>(), ObjectTypeIdOf<SceneComponent>(),
                            ObjectTypeIdOf<PlainComponent>()};
    RootRef<Object> held[3];
    REQUIRE(fixture.Build(actor.Value(), kinds, held));
    const ObjectHandle made[] = {held[0].Handle(), held[1].Handle(), held[2].Handle()};
    REQUIRE(world.AdoptComponents(actor.Value(), held));
    CHECK(held[0].Handle().IsNull() && held[1].Handle().IsNull() && held[2].Handle().IsNull());
    CHECK(registerCount == 0);
    REQUIRE(fixture.CountOf(actor.Value()) == 4);
    ObjectHandle listed[4];
    REQUIRE(world.GetComponents(actor.Value(), listed));
    CHECK(listed[0] == first.Value());
    for (usize index = 0; index < 3; ++index) {
        CHECK(listed[index + 1] == made[index]);
        CHECK(world.GetOwningActor(made[index]) == actor.Value());
        REQUIRE(world.FinishAddingComponent(made[index]));
    }

    CHECK(registerCount == 2);
    CHECK(world.FinishAddingComponent(made[0]).Error() == ErrorCode::InvalidArgument);
    // Actor가 소유한다.
    REQUIRE(world.Objects().Collect(world.Access()));
    CHECK(fixture.IsAlive(made[0]) && fixture.IsAlive(made[1]) && fixture.IsAlive(made[2]));
    REQUIRE(world.Shutdown());
}

// 저장된 부착 부모와 socket을 비운다.
TEST(WorldAdoptComponents_ClearsTheSavedParent) {
    AdoptFixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto actor = world.SpawnActor<Actor>();
    REQUIRE(actor);
    auto parent = world.AddComponent<SceneComponent>(actor.Value());
    REQUIRE(parent);
    const TypeId kinds[] = {ObjectTypeIdOf<SceneComponent>()};
    RootRef<Object> held[1];
    REQUIRE(fixture.Build(actor.Value(), kinds, held));
    const ObjectHandle made = held[0].Handle();
    REQUIRE(world.AdoptComponents(actor.Value(), held));
    const auto parentOf = [&]() noexcept {
        auto read = world.With<SceneComponent>(
            made, [](SceneComponent& value) noexcept { return value.Parent(); });
        return read ? read.Value() : made;
    };
    CHECK(parentOf().IsNull());
    // 등록 전에 붙일 수 있다.
    REQUIRE(world.With<SceneComponent>(made, [&](SceneComponent& value) noexcept {
        return value.AttachTo(parent.Value(), AttachmentRules::KeepRelativeTransform());
    }));
    REQUIRE(world.FinishAddingComponent(made));
    CHECK(parentOf() == parent.Value());
    REQUIRE(world.Shutdown());
}

// 함께 넣는 것끼리는 차례와 상관없이 서로를 필요로 할 수 있다. 어긋나면 모두 되돌린다.
TEST(WorldAdoptComponents_ChecksRulesTogether) {
    AdoptFixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto actor = world.SpawnActor<Actor>();
    REQUIRE(actor);
    {
        const TypeId alone[] = {ObjectTypeIdOf<NeedsPlain>()};
        RootRef<Object> held[1];
        REQUIRE(fixture.Build(actor.Value(), alone, held));
        CHECK(world.AdoptComponents(actor.Value(), held).Error() == ErrorCode::DependencyFailed);
        CHECK(fixture.CountOf(actor.Value()) == 0);
    }

    {
        const TypeId both[] = {ObjectTypeIdOf<NeedsPlain>(), ObjectTypeIdOf<PlainComponent>()};
        RootRef<Object> held[2];
        REQUIRE(fixture.Build(actor.Value(), both, held));
        REQUIRE(world.AdoptComponents(actor.Value(), held));
        CHECK(fixture.CountOf(actor.Value()) == 2);
    }

    {
        const TypeId twice[] = {ObjectTypeIdOf<PlainComponent>(), ObjectTypeIdOf<LonelyComponent>(),
                                ObjectTypeIdOf<LonelyComponent>()};
        RootRef<Object> held[3];
        REQUIRE(fixture.Build(actor.Value(), twice, held));
        const ObjectHandle made[] = {held[0].Handle(), held[1].Handle(), held[2].Handle()};
        CHECK(world.AdoptComponents(actor.Value(), held).Error() == ErrorCode::AlreadyExists);
        CHECK(fixture.CountOf(actor.Value()) == 2);
        for (const ObjectHandle handle : made) {
            CHECK(world.GetOwningActor(handle).IsNull());
        }

        REQUIRE(world.Settle());
        REQUIRE(world.Objects().Collect(world.Access()));
        for (const ObjectHandle handle : made) {
            CHECK(!fixture.IsAlive(handle));
        }
    }

    CHECK(registerCount == 0);
    REQUIRE(world.Shutdown());
}

// 잘못된 요청은 준 것을 모두 없애고 Actor를 그대로 둔다. 이미 World에 든 것은 없애지 않는다.
TEST(WorldAdoptComponents_RejectsInvalidRequests) {
    AdoptFixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto actor = world.SpawnActor<Actor>();
    auto other = world.SpawnActor<Actor>();
    REQUIRE(actor && other);
    auto listed = world.AddComponent<PlainComponent>(actor.Value());
    REQUIRE(listed);
    CHECK(world.AdoptComponents(actor.Value(), {}).Error() == ErrorCode::InvalidArgument);

    const TypeId kinds[] = {ObjectTypeIdOf<PlainComponent>()};
    const auto rejects = [&](ObjectHandle target, ObjectHandle outer, ErrorCode expected) noexcept {
        RootRef<Object> held[1];
        if (!fixture.Build(outer, kinds, held)) {
            return false;
        }

        const ObjectHandle made = held[0].Handle();
        const bool refused = world.AdoptComponents(target, held).Error() == expected;
        return refused && held[0].Handle().IsNull() && !fixture.IsAlive(made);
    };
    // Outer가 다르다.
    CHECK(rejects(actor.Value(), other.Value(), ErrorCode::InvalidArgument));
    CHECK(rejects(listed.Value(), actor.Value(), ErrorCode::StaleHandle));
    CHECK(fixture.CountOf(actor.Value()) == 1 && fixture.CountOf(other.Value()) == 0);

    // 앞의 것은 맞고 뒤의 것은 이미 World에 있다.
    {
        RootRef<Object> held[2];
        REQUIRE(fixture.Build(actor.Value(), kinds, Span<RootRef<Object>>(held, 1)));
        const ObjectHandle made = held[0].Handle();
        auto root = world.Objects().TryPin<Object>(world.Access(), listed.Value());
        REQUIRE(root);
        held[1] = Move(root.Value());
        CHECK(world.AdoptComponents(actor.Value(), held).Error() == ErrorCode::InvalidArgument);
        CHECK(!fixture.IsAlive(made));
        CHECK(fixture.IsAlive(listed.Value()));
        CHECK(world.GetOwningActor(listed.Value()) == actor.Value());
    }

    // 빈 자리가 섞였다.
    {
        RootRef<Object> held[2];
        REQUIRE(fixture.Build(actor.Value(), kinds, Span<RootRef<Object>>(held, 1)));
        CHECK(world.AdoptComponents(actor.Value(), held).Error() == ErrorCode::InvalidArgument);
    }

    CHECK(fixture.CountOf(actor.Value()) == 1);
    {
        RootRef<Object> held[1];
        REQUIRE(fixture.Build(other.Value(), kinds, held));
        REQUIRE(world.DestroyActor(other.Value()));
        CHECK(world.AdoptComponents(other.Value(), held).Error() == ErrorCode::Destroyed);
    }

    REQUIRE(world.Settle());
    REQUIRE(world.Shutdown());
}

// 게임 World는 받지 않는다.
TEST(WorldAdoptComponents_RejectsGameWorlds) {
    AdoptFixture fixture(WorldKind::Game);
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto actor = world.SpawnActor<Actor>();
    REQUIRE(actor);
    const TypeId kinds[] = {ObjectTypeIdOf<PlainComponent>()};
    RootRef<Object> held[1];
    REQUIRE(fixture.Build(actor.Value(), kinds, held));
    CHECK(world.AdoptComponents(actor.Value(), held).Error() == ErrorCode::Unsupported);
    CHECK(fixture.CountOf(actor.Value()) == 0);
    REQUIRE(world.Shutdown());
}

// Actor가 Level 클러스터에 들었으면 넣는 Component도 든다. 지우면 회수된다.
TEST(WorldAdoptComponents_JoinsTheActorsCluster) {
    AdoptFixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto actor = world.SpawnActor<Actor>();
    REQUIRE(actor);
    REQUIRE(fixture.InCluster(actor.Value()));
    const TypeId kinds[] = {ObjectTypeIdOf<SceneComponent>()};
    RootRef<Object> held[1];
    REQUIRE(fixture.Build(actor.Value(), kinds, held));
    const ObjectHandle made = held[0].Handle();
    REQUIRE(world.AdoptComponents(actor.Value(), held));
    REQUIRE(world.FinishAddingComponent(made));
    CHECK(fixture.InCluster(made));
    REQUIRE(world.DestroyComponent(made));
    REQUIRE(world.Settle());
    REQUIRE(world.Objects().Collect(world.Access()));
    CHECK(!fixture.IsAlive(made));
    REQUIRE(world.Shutdown());
}

// 번호는 AddComponent와 이어진다. 끝 조각이 같은 두 타입의 이름은 used로 가른다.
TEST(WorldMakeComponentName_SkipsUsedNames) {
    AdoptFixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto actor = world.SpawnActor<Actor>();
    REQUIRE(actor);
    REQUIRE(world.AddComponent<PlainComponent>(actor.Value()));
    String name(fixture.allocator);
    REQUIRE(world.MakeComponentName(actor.Value(), ObjectTypeIdOf<PlainComponent>(), {}, name));
    CHECK(name.View() == "PlainComponent_1");

    Array<String> used(fixture.allocator);
    REQUIRE(used.TryPushBack(Move(name)));
    String other(fixture.allocator);
    // 이 타입은 0번부터 센다. 0번은 Actor에 있고 1번은 방금 지었다.
    REQUIRE(world.MakeComponentName(actor.Value(), ObjectTypeIdOf<twin::PlainComponent>(),
                                    used.View(), other));
    CHECK(other.View() == "PlainComponent_2");
    CHECK(world.MakeComponentName({}, ObjectTypeIdOf<PlainComponent>(), {}, other).Error() ==
          ErrorCode::StaleHandle);
    CHECK(other.IsEmpty());
    REQUIRE(world.Shutdown());
}

} // namespace world_component_adoption_tests_file
