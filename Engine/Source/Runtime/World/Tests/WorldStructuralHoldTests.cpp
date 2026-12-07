#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/String.h>
#include <Object/ObjectSlotHold.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

// 되살릴 수 있는 파괴 시험이다(Docs/Design/RocksStrata/17-StructuralChanges.ko.md 17.7절 ST4c2b):
// DestroyActor·DestroyComponent의 hold 오버로드가 CollectSubtree 목록을 붙잡고, 정리 끝에 부분
// 트리의 이름을 놓으며(회수 전에 같은 이름을 새 Component가 받는다), 회수 뒤 슬롯이 붙잡힌다.
using namespace rocks;
namespace world_structural_hold_tests_file {

namespace {

constexpr double FrameSeconds = 1.0 / 60.0;

class HoldActor final : public Actor {
    ROCKS_NATIVE_TYPE(HoldActor, Actor, 0x3c1f6a0b9e2d4417ull, 0x8a55d2e1c07b9f63ull)

public:
    explicit HoldActor(Allocator& allocator) noexcept : Actor(allocator) {
    }
};

class HoldComponent final : public Component {
    ROCKS_NATIVE_TYPE(HoldComponent, Component, 0x71e4b0c92d5a3f86ull, 0x94c3a17e5b08d2f1ull)

public:
    explicit HoldComponent(Allocator& allocator) noexcept : Component(allocator) {
    }
};

struct HoldFixture {
    HoldFixture() noexcept : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk() && Register<HoldActor>() &&
                     Register<HoldComponent>();
        WorldDesc desc;
        desc.name = "StructuralHold";
        desc.context = {0x53484c44ull, 1u};
        desc.timeStep = {FrameSeconds, 0.25, 8};
        desc.kind = WorldKind::Editor;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
        }
    }

    ~HoldFixture() {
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

    bool Collect() noexcept {
        return world->Objects().Collect(world->Access()).IsOk();
    }

    bool Is(ObjectHandle handle, ObjectLifecycle expected) noexcept {
        auto state = world->Objects().InspectLifecycle(world->Access(), handle);
        return state && state.Value() == expected;
    }

    bool NameOf(ObjectHandle handle, String& out) noexcept {
        out.Clear();
        return world->Objects().GetName(world->Access(), handle, out).IsOk();
    }

    static constexpr usize MaxTokens = 2;
    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken tokens[MaxTokens];
    usize tokenCount = 0;
    bool registered = false;
    UniquePtr<World> world;
};

} // namespace

// Actor 삭제: hold는 CollectSubtree 목록(Actor 뒤 Component 이름 순)이고, 정리·회수 뒤 셋 다
// 붙잡힌다(Retired, generation 그대로). hold를 놓으면 StaleHandle이다.
TEST(StructuralHold_DestroyActorHoldsTheSubtree) {
    HoldFixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto actor = world.SpawnActor<HoldActor>();
    REQUIRE(actor);
    auto first = world.AddComponent<HoldComponent>(actor.Value());
    auto second = world.AddComponent<HoldComponent>(actor.Value());
    REQUIRE(first && second);

    Array<ObjectHandle> subtree(fixture.allocator);
    REQUIRE(world.CollectSubtree(actor.Value(), subtree));
    REQUIRE(subtree.Size() == 3);
    CHECK(subtree[0] == actor.Value());
    CHECK(subtree[1] == first.Value());
    CHECK(subtree[2] == second.Value());

    ObjectSlotHold hold;
    REQUIRE(world.DestroyActor(actor.Value(), hold));
    REQUIRE(hold.Size() == 3);
    // 이미 파괴 대기인 Actor는 다시 붙잡을 수 없다.
    ObjectSlotHold again;
    CHECK(world.DestroyActor(actor.Value(), again).Error() == ErrorCode::InvalidArgument);
    CHECK(again.IsEmpty());

    REQUIRE(world.Settle());
    REQUIRE(fixture.Collect());
    for (const ObjectHandle handle : subtree) {
        CHECK(fixture.Is(handle, ObjectLifecycle::Retired));
    }

    CHECK(world.Objects().Stats().heldSlots == 3);
    hold.Release();
    CHECK(world.Objects().Stats().heldSlots == 0);
    CHECK(world.Objects().InspectLifecycle(world.Access(), actor.Value()).Error() ==
          ErrorCode::StaleHandle);
    REQUIRE(world.Shutdown());
}

// Component 삭제: 정리 끝에 이름을 놓아 회수 전에도 새 Component가 같은 이름을 받는다. hold 없는
// 파괴는 회수까지 이름을 점유한다(대조).
TEST(StructuralHold_DestroyComponentReleasesTheName) {
    HoldFixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto actor = world.SpawnActor<HoldActor>();
    REQUIRE(actor);
    auto plain = world.AddComponent<HoldComponent>(actor.Value());
    auto held = world.AddComponent<HoldComponent>(actor.Value());
    REQUIRE(plain && held);
    String plainName(fixture.allocator);
    String heldName(fixture.allocator);
    REQUIRE(fixture.NameOf(plain.Value(), plainName));
    REQUIRE(fixture.NameOf(held.Value(), heldName));

    ObjectSlotHold hold;
    REQUIRE(world.DestroyComponent(held.Value(), hold));
    CHECK(hold.Size() == 1);
    REQUIRE(world.DestroyComponent(plain.Value()));
    REQUIRE(world.Settle());

    // 회수 전: hold로 지운 이름은 비었고 그냥 지운 이름은 아직 점유다. AddComponent는 가장 작은
    // 빈 번호를 받으므로 hold로 지운 이름(두 번째)을 받는다.
    auto replacement = world.AddComponent<HoldComponent>(actor.Value());
    REQUIRE(replacement);
    String replacementName(fixture.allocator);
    REQUIRE(fixture.NameOf(replacement.Value(), replacementName));
    CHECK(replacementName.View() == heldName.View());
    CHECK(replacementName.View() != plainName.View());

    REQUIRE(fixture.Collect());
    CHECK(fixture.Is(held.Value(), ObjectLifecycle::Retired));
    CHECK(world.Objects().Stats().heldSlots == 1);
    hold.Release();
    REQUIRE(world.Shutdown());
}

// 오류: 비어 있지 않은 hold·장부 밖·모르는 handle·파괴 대기 Actor의 Component.
TEST(StructuralHold_RejectsInvalidRequests) {
    HoldFixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto actor = world.SpawnActor<HoldActor>();
    auto other = world.SpawnActor<HoldActor>();
    REQUIRE(actor && other);
    auto component = world.AddComponent<HoldComponent>(actor.Value());
    REQUIRE(component);

    ObjectSlotHold used;
    REQUIRE(world.DestroyActor(other.Value(), used));
    CHECK(world.DestroyActor(actor.Value(), used).Error() == ErrorCode::InvalidArgument);
    CHECK(world.DestroyComponent(component.Value(), used).Error() == ErrorCode::InvalidArgument);
    CHECK(used.Size() == 1);

    ObjectSlotHold hold;
    CHECK(world.DestroyActor(world.PersistentLevel(), hold).Error() == ErrorCode::StaleHandle);
    REQUIRE(world.DestroyActor(actor.Value()));
    CHECK(world.DestroyComponent(component.Value(), hold).Error() == ErrorCode::InvalidArgument);
    CHECK(hold.IsEmpty());
    REQUIRE(world.Settle());
    used.Release();
    REQUIRE(world.Shutdown());
}

} // namespace world_structural_hold_tests_file
