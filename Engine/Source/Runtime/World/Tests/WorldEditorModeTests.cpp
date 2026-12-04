#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

// 편집 World 모드 시험이다(Docs/Design/LevelPackage/06-World.ko.md 6.6절 LP-W9): 편집 World의
// Spawn· AddComponent는 등록(OnRegister·OnUnregister)까지만 하고 게임
// hook(OnAwake·OnEnable·OnDisable· OnDestroy)을 부르지 않는다. 활성 전환은 hook 없이 값만 바뀐다.
// Tick 설정 검증은 데이터 검증이라 편집 World도 한다. 게임 World는 같은 순서로 hook을 모두
// 부른다(대조).
using namespace rocks;
namespace world_editor_mode_tests_file {

namespace {

constexpr double FrameSeconds = 1.0 / 60.0;

// hook 호출 수다(hook은 인자가 없어 파일 범위에 둔다).
struct HookCounts {
    uint32 actorAwake = 0;
    uint32 actorEnable = 0;
    uint32 actorDisable = 0;
    uint32 actorDestroy = 0;
    uint32 componentRegister = 0;
    uint32 componentUnregister = 0;
    uint32 componentAwake = 0;
    uint32 componentEnable = 0;
    uint32 componentDisable = 0;
    uint32 componentDestroy = 0;
};

HookCounts counts;

class HookActor final : public Actor {
    ROCKS_NATIVE_TYPE(HookActor, Actor, 0xe706bd6a27f51456ull, 0xb83a8e13462d7207ull)

public:
    explicit HookActor(Allocator& allocator) noexcept : Actor(allocator) {
    }

    Result<void> OnAwake() noexcept override {
        ++counts.actorAwake;
        return Result<void>::Success();
    }

    void OnEnable() noexcept override {
        ++counts.actorEnable;
    }

    void OnDisable() noexcept override {
        ++counts.actorDisable;
    }

    void OnDestroy(EndPlayReason) noexcept override {
        ++counts.actorDestroy;
    }
};

class HookComponent final : public Component {
    ROCKS_NATIVE_TYPE(HookComponent, Component, 0x4963f87db20fca7dull, 0x8566acd9d673f03eull)

public:
    explicit HookComponent(Allocator& allocator) noexcept : Component(allocator) {
    }

    Result<void> OnAwake() noexcept override {
        ++counts.componentAwake;
        return Result<void>::Success();
    }

    void OnEnable() noexcept override {
        ++counts.componentEnable;
    }

    void OnDisable() noexcept override {
        ++counts.componentDisable;
    }

    void OnDestroy(EndPlayReason) noexcept override {
        ++counts.componentDestroy;
    }

protected:
    Result<void> OnRegister() noexcept override {
        ++counts.componentRegister;
        return Result<void>::Success();
    }

    void OnUnregister() noexcept override {
        ++counts.componentUnregister;
    }
};

// 잘못된 Tick 설정(음수 간격)을 기본값으로 가진 Actor·Component다.
class BadTickActor final : public Actor {
    ROCKS_NATIVE_TYPE(BadTickActor, Actor, 0x56493479b804a43aull, 0xfd6129718aa92344ull)

public:
    explicit BadTickActor(Allocator& allocator) noexcept : Actor(allocator) {
        PrimaryTick().tick = true;
        PrimaryTick().intervalSeconds = -1.0;
    }
};

class BadTickComponent final : public Component {
    ROCKS_NATIVE_TYPE(BadTickComponent, Component, 0xb88a714fe1e7452bull, 0x2b36879f66b73c79ull)

public:
    explicit BadTickComponent(Allocator& allocator) noexcept : Component(allocator) {
        PrimaryTick().tick = true;
        PrimaryTick().intervalSeconds = -1.0;
    }
};

struct ModeFixture {
    explicit ModeFixture(WorldKind kind) noexcept : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk() && Register<HookActor>() &&
                     Register<HookComponent>() && Register<BadTickActor>() &&
                     Register<BadTickComponent>();
        WorldDesc desc;
        desc.name = "EditorMode";
        desc.context = {0x45444d44ull, static_cast<uint32>(kind) + 1u};
        desc.timeStep = {FrameSeconds, 0.25, 8};
        desc.kind = kind;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
        }
    }

    ~ModeFixture() {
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

// 편집 World는 등록만, 게임 World는 hook을 모두 부른다(같은 순서의 대조).
TEST(EditorMode_RegistersWithoutGameplayHooks) {
    for (WorldKind kind : {WorldKind::Editor, WorldKind::Game}) {
        counts = HookCounts{};
        ModeFixture fixture(kind);
        REQUIRE(fixture.registered && fixture.world);
        World& world = *fixture.world;
        REQUIRE(world.Initialize());
        const bool game = kind == WorldKind::Game;
        auto actor = world.SpawnActor<HookActor>();
        REQUIRE(actor);
        auto state = world.With<Actor>(actor.Value(),
                                       [](Actor& value) noexcept { return value.GetState(); });
        REQUIRE(state);
        CHECK(state.Value() == ActorState::Initialized);
        CHECK(counts.actorAwake == (game ? 1u : 0u));
        CHECK(counts.actorEnable == (game ? 1u : 0u));

        // Spawn 뒤 AddComponent도 같은 규칙이다(등록은 된다).
        auto component = world.AddComponent<HookComponent>(actor.Value());
        REQUIRE(component);
        CHECK(counts.componentRegister == 1);
        CHECK(counts.componentAwake == (game ? 1u : 0u));
        CHECK(counts.componentEnable == (game ? 1u : 0u));

        // 활성 전환: 편집 World는 값만 바뀌고 hook이 없다.
        auto disabled = world.With<Actor>(actor.Value(), [](Actor& value) noexcept {
            return value.SetEnabled(false).IsOk() && !value.IsEnabled();
        });
        REQUIRE(disabled);
        CHECK(disabled.Value());
        CHECK(counts.actorDisable == (game ? 1u : 0u));
        CHECK(counts.componentDisable == (game ? 1u : 0u));

        // 파괴: 편집 World는 OnUnregister만 받는다.
        REQUIRE(world.DestroyActor(actor.Value()));
        REQUIRE(world.SettleForSave());
        CHECK(counts.componentUnregister == 1);
        CHECK(counts.actorDestroy == (game ? 1u : 0u));
        CHECK(counts.componentDestroy == (game ? 1u : 0u));
        CHECK(world.GetActorLevel(actor.Value()).Error() == ErrorCode::StaleHandle);
        REQUIRE(world.Shutdown());
    }
}

// Tick 설정 검증은 편집 World도 한다(게임 편입에서 떨어질 값을 편집기가 받아 저장하지 않게).
TEST(EditorMode_RejectsInvalidTickSettings) {
    for (WorldKind kind : {WorldKind::Editor, WorldKind::Game}) {
        ModeFixture fixture(kind);
        REQUIRE(fixture.registered && fixture.world);
        World& world = *fixture.world;
        REQUIRE(world.Initialize());
        auto bad = world.SpawnActor<BadTickActor>();
        REQUIRE(!bad);
        CHECK(bad.Error() == ErrorCode::InvalidArgument);

        auto actor = world.SpawnActor<Actor>();
        REQUIRE(actor);
        auto badComponent = world.AddComponent<BadTickComponent>(actor.Value());
        REQUIRE(!badComponent);
        CHECK(badComponent.Error() == ErrorCode::InvalidArgument);
        REQUIRE(world.SettleForSave());
        ObjectHandle listed[2];
        auto count = world.GetComponents(actor.Value(), listed);
        REQUIRE(count);
        CHECK(count.Value() == 0);
        REQUIRE(world.Shutdown());
    }
}

} // namespace world_editor_mode_tests_file
