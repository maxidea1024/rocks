// 이름과 공개 전 채우기를 정한 AddComponent의 시험이다(Docs/Design/Prefab/35-Pf9cMeshBatch.ko.md
// 16.43.9절 MR7): 정한 이름과 채운 값을 등록 hook이 본다, 쓰이는 이름과 실패한 채우기는 아무것도
// 남기지 않는다, 빈 옵션은 자동 이름이다.
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/NameComponent.h>
#include <Core/Text/String.h>
#include <Object/ConstructionContext.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/World.h>

namespace rocks::test::world_component_create_options_tests_file {

namespace {

constexpr uint64 CreateOptionsContext = 0x4352454154454full;
constexpr double CreateOptionsStep = 1.0 / 60.0;
constexpr int32 CreateOptionsValue = 42;
constexpr ErrorCode CreateOptionsFailure = ErrorCode::Unsupported;
constexpr StringView ChosenName = "Made_7";

// 등록할 때의 값과 이름을 남긴다.
class CreateOptionsComponent final : public Component {
    ROCKS_NATIVE_TYPE(CreateOptionsComponent, Component, 0x41d07be2935cf86aull,
                      0xb3096e1fd2845c7bull)

public:
    using Component::Component;

    int32 placed = 0;
    static inline int32 seenAtRegister = 0;
    static inline uint32 registrations = 0;

protected:
    Result<void> OnRegister() noexcept override {
        ++registrations;
        seenAtRegister = placed;
        return Result<void>::Success();
    }
};

struct CreateOptionsWorld {
    explicit CreateOptionsWorld(WorldKind kind) noexcept
        : types(allocator), modules(types, allocator) {
        CreateOptionsComponent::seenAtRegister = 0;
        CreateOptionsComponent::registrations = 0;
        if (!RegisterWorldTypes(modules)) {
            return;
        }

        auto made = RegisterNativeClass<CreateOptionsComponent>(types);
        if (!made) {
            return;
        }

        token = made.Value();
        hasToken = true;
        WorldDesc desc;
        desc.name = "CreateOptions";
        desc.context = {CreateOptionsContext, 1};
        desc.timeStep = {CreateOptionsStep, 0.25, 8};
        desc.kind = kind;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!created || !created.Value()->Initialize()) {
            return;
        }

        world = Move(created.Value());
        auto spawned = world->SpawnActor<Actor>();
        actor = spawned ? spawned.Value() : ObjectHandle{};
        ready = spawned.IsOk();
    }

    ~CreateOptionsWorld() {
        world.Reset();
        if (hasToken) {
            CHECK(types.Unregister(token).IsOk());
        }

        CHECK(modules.Unregister().IsOk());
    }

    Result<ObjectHandle> Add(const ComponentCreateOptions& options) noexcept {
        return world->AddComponent(actor, ObjectTypeIdOf<CreateOptionsComponent>(), options);
    }

    bool IsNamed(ObjectHandle component, StringView name) noexcept {
        String actual(allocator);
        return world->Objects().GetName(world->Access(), component, actual) &&
               actual.View() == name;
    }

    usize Count() noexcept {
        auto count = world->GetComponents(actor, {});
        CHECK(count);
        return count ? count.Value() : 0;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken token{};
    bool hasToken = false;
    UniquePtr<World> world;
    ObjectHandle actor;
    bool ready = false;
};

struct PrepareState {
    uint32 calls = 0;
    bool fails = false;

    static Result<void> Run(ConstructionContext& context, ObjectHandle staged,
                            void* user) noexcept {
        auto& self = *static_cast<PrepareState*>(user);
        ++self.calls;
        auto component = context.GetForWrite<CreateOptionsComponent>(staged);
        if (!component) {
            return Result<void>::Failure(component.Error());
        }

        component.Value()->placed = CreateOptionsValue;
        return self.fails ? Result<void>::Failure(CreateOptionsFailure) : Result<void>::Success();
    }

    ComponentCreateOptions Options(StringView name) noexcept {
        ComponentCreateOptions options;
        options.name = name;
        options.prepare = &Run;
        options.user = this;
        return options;
    }
};

} // namespace

TEST(WorldComponentCreateOptions_NameAndValuesAreSeenAtRegister) {
    for (const WorldKind kind : {WorldKind::Game, WorldKind::Editor}) {
        CreateOptionsWorld fixture(kind);
        REQUIRE(fixture.ready);
        PrepareState state;
        auto added = fixture.Add(state.Options(ChosenName));
        REQUIRE(added);
        CHECK(state.calls == 1);
        CHECK(CreateOptionsComponent::registrations == 1);
        CHECK(CreateOptionsComponent::seenAtRegister == CreateOptionsValue);
        CHECK(fixture.IsNamed(added.Value(), ChosenName));
        CHECK(fixture.world->GetOwningActor(added.Value()) == fixture.actor);
    }
}

TEST(WorldComponentCreateOptions_EmptyOptionsNameLikeAddComponent) {
    CreateOptionsWorld fixture(WorldKind::Game);
    REQUIRE(fixture.ready);
    auto first = fixture.Add(ComponentCreateOptions{});
    auto second = fixture.world->AddComponent<CreateOptionsComponent>(fixture.actor);
    PrepareState state;
    auto third = fixture.Add(state.Options(StringView()));
    REQUIRE(first && second && third);
    CHECK(fixture.IsNamed(first.Value(), "CreateOptionsComponent_0"));
    CHECK(fixture.IsNamed(second.Value(), "CreateOptionsComponent_1"));
    CHECK(fixture.IsNamed(third.Value(), "CreateOptionsComponent_2"));
    CHECK(state.calls == 1);
}

// 쓰이는 이름은 바꾸지 않고 거부한다. 파괴를 요청한 컴포넌트는 회수될 때까지 이름을 쥔다.
TEST(WorldComponentCreateOptions_TakenNameIsRefused) {
    CreateOptionsWorld fixture(WorldKind::Game);
    REQUIRE(fixture.ready);
    PrepareState state;
    auto first = fixture.Add(state.Options(ChosenName));
    REQUIRE(first);
    auto same = fixture.Add(state.Options(ChosenName));
    REQUIRE(!same);
    CHECK(same.Error() == ErrorCode::AlreadyExists);
    CHECK(state.calls == 1);
    CHECK(fixture.Count() == 1);

    REQUIRE(fixture.world->DestroyComponent(first.Value()));
    auto pending = fixture.Add(state.Options(ChosenName));
    REQUIRE(!pending);
    CHECK(pending.Error() == ErrorCode::AlreadyExists);

    REQUIRE(fixture.world->Settle());
    auto uncollected = fixture.Add(state.Options(ChosenName));
    REQUIRE(!uncollected);
    CHECK(uncollected.Error() == ErrorCode::AlreadyExists);

    REQUIRE(fixture.world->Objects().Collect(fixture.world->Access()));
    auto again = fixture.Add(state.Options(ChosenName));
    CHECK(again);
}

TEST(WorldComponentCreateOptions_FailedPrepareLeavesNothing) {
    CreateOptionsWorld fixture(WorldKind::Game);
    REQUIRE(fixture.ready);
    PrepareState state;
    state.fails = true;
    auto failed = fixture.Add(state.Options(ChosenName));
    REQUIRE(!failed);
    CHECK(failed.Error() == CreateOptionsFailure);
    CHECK(fixture.Count() == 0);
    CHECK(CreateOptionsComponent::registrations == 0);

    // 이름도 남지 않는다.
    state.fails = false;
    auto added = fixture.Add(state.Options(ChosenName));
    REQUIRE(added);
    CHECK(fixture.IsNamed(added.Value(), ChosenName));
}

TEST(WorldComponentCreateOptions_BadNameIsRefused) {
    CreateOptionsWorld fixture(WorldKind::Game);
    REQUIRE(fixture.ready);
    char letters[MaxNameComponentBytes + 1];
    for (char& letter : letters) {
        letter = 'a';
    }

    PrepareState state;
    auto added = fixture.Add(state.Options(StringView(letters, sizeof(letters))));
    REQUIRE(!added);
    CHECK(added.Error() == ErrorCode::InvalidArgument);
    CHECK((state.calls == 0 && fixture.Count() == 0));
}

} // namespace rocks::test::world_component_create_options_tests_file
