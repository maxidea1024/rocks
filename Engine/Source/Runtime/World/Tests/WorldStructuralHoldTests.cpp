#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/String.h>
#include <Object/FieldCodecHooks.h>
#include <Object/ObjectSlotHold.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <Serialization/Archive.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldTestFixtures/SubobjectFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>
#include <string.h>

// 되살릴 수 있는 파괴 시험이다(Docs/Design/RocksStrata/17-StructuralChanges.ko.md 17.7절 ST4c2b):
// DestroyActor·DestroyComponent의 hold 오버로드가 CollectSubtree 목록을 붙잡고, 정리 끝에 부분
// 트리의 이름을 놓으며(회수 전에 같은 이름을 새 Component가 받는다), 회수 뒤 슬롯이 붙잡힌다.
using namespace rocks;
using world_fixture::SubobjectActor;
using world_fixture::SubobjectLogicComponent;
using world_fixture::SubobjectSceneComponent;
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

namespace twin {

// HoldComponent와 마지막 이름 조각이 같은 다른 타입이다. AddComponent 이름이 같은
// `HoldComponent_<n>`이지만 번호는 타입마다 따로 세므로, 빈 이름을 같은 Actor의 다른 타입이
// 받는 경우를 만든다(같은 타입은 회수된 번호를 되쓰지 않는다 — Prefab 10.7절).
class HoldComponent final : public Component {
    ROCKS_NATIVE_TYPE(twin::HoldComponent, Component, 0x5be2097d14c6a3f0ull, 0xd83f61a2c95e0b47ull)

public:
    explicit HoldComponent(Allocator& allocator) noexcept : Component(allocator) {
    }
};

} // namespace twin

struct HoldFixture {
    explicit HoldFixture(WorldKind kind = WorldKind::Editor) noexcept
        : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk() &&
                     generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk() &&
                     Register<HoldActor>() && Register<HoldComponent>() &&
                     Register<twin::HoldComponent>();
        WorldDesc desc;
        desc.name = "StructuralHold";
        desc.context = {0x53484c44ull, 1u};
        desc.timeStep = {FrameSeconds, 0.25, 8};
        desc.kind = kind;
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

    static constexpr usize MaxTokens = 3;
    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken tokens[MaxTokens];
    usize tokenCount = 0;
    bool registered = false;
    UniquePtr<World> world;
};

// 스냅샷의 강한 외부 참조는 모두 import로 쓴다(17.5절 — Admit).
struct ImportAll final : FieldCodecHooks {
    Result<ExternalAdmission>
    AdmitExternalReference(const ExternalReferenceInfo&) noexcept override {
        return Result<ExternalAdmission>::Success(ExternalAdmission::Import);
    }
};

// CollectSubtree(root) 목록을 17.5절 설정으로 찍는다(bytes와 외부 대상 handle).
bool Snapshot(HoldFixture& fixture, ObjectHandle root, Array<uint8>& bytes,
              Array<ObjectHandle>& imports) noexcept {
    World& world = *fixture.world;
    Array<ObjectHandle> nodes(fixture.allocator);
    if (!world.CollectSubtree(root, nodes)) {
        return false;
    }

    ImportAll hooks;
    ObjectGraphSaveOptions options;
    options.externals = GraphExternalPolicy::Admit;
    options.weakExternals = GraphWeakExternalPolicy::Import;
    options.writeNodeTable = true;
    options.unsaveable = UnsaveablePolicy::Keep;
    options.hooks = &hooks;
    auto saved = SaveObjectGraphSet(fixture.allocator, world.Objects(), world.Access(),
                                    nodes.View(), options);
    if (!saved || !bytes.TryAppend(saved.Value().Bytes())) {
        return false;
    }

    for (const GraphExternal& external : saved.Value().Externals()) {
        if (!imports.TryPushBack(external.target)) {
            return false;
        }
    }

    return true;
}

// bytes의 선언 subobject 항목(종류 1) id를 클래스 표에 없는 값으로 바꾼다.
bool ForgetSubobject(Array<uint8>& bytes, const Guid& id) noexcept {
    constexpr uint8 DeclaredKind = 1;
    ArchiveWriter needle(bytes.GetAllocator());
    if (!needle.WriteU8(DeclaredKind) || !needle.WriteGuid(id)) {
        return false;
    }

    const Span<const uint8> pattern = needle.View();
    for (usize at = 0; at + pattern.Size() <= bytes.Size(); ++at) {
        if (memcmp(bytes.Data() + at, pattern.Data(), pattern.Size()) == 0) {
            bytes[at + 1] ^= 0xFF;
            return true;
        }
    }

    return false;
}

// level의 Actor 배열에서 0번 WorldSettings를 뺀 것이다(그 자리가 WorldSettings인지도 본다).
bool LevelActors(World& world, ObjectHandle level, Array<ObjectHandle>& out) noexcept {
    out.Clear();
    const ObjectHandle settings = world.LevelWorldSettings(level);
    auto copied = world.With<Level>(level, [&](Level& value) noexcept {
        const Span<const ObjectHandle> actors = value.Actors();
        if (settings.IsNull() || actors.Size() == 0 || actors[0] != settings) {
            return false;
        }

        for (usize index = 1; index < actors.Size(); ++index) {
            if (!out.TryPushBack(actors[index])) {
                return false;
            }
        }

        return true;
    });
    return copied && copied.Value();
}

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

    // 회수 전: hold로 지운 이름은 비었고 그냥 지운 이름은 아직 점유다. 번호를 0부터 세는 같은
    // 이름 조각의 다른 타입은 점유된 첫 이름을 건너 hold로 지운 이름(두 번째)을 받는다.
    auto replacement = world.AddComponent<twin::HoldComponent>(actor.Value());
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

// 삭제 → undo → redo → undo: 같은 handle·이름·Entity ID·Level 위치·Component 순서가 돌아온다.
// 회수 전이라 슬롯이 아직 붙잡히지 않았으면 InvalidArgument이고 World는 그대로다. 되살린 뒤에도
// 등록이 남아 있는 동안 다른 hold의 삭제는 거부되고, 기록이 hold를 놓으면(17.7절) 같은 hold로 다시
// 지울 수 있다(redo).
TEST(StructuralHold_RestoreActorRevivesTheSameHandles) {
    HoldFixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    const ObjectHandle level = world.PersistentLevel();
    auto first = world.SpawnActor<HoldActor>();
    auto middle = world.SpawnActor<HoldActor>();
    auto last = world.SpawnActor<HoldActor>();
    REQUIRE(first && middle && last);
    auto partA = world.AddComponent<HoldComponent>(middle.Value());
    auto partB = world.AddComponent<HoldComponent>(middle.Value());
    REQUIRE(partA && partB);
    const Guid entity = world.GetEntityId(middle.Value());
    REQUIRE(entity != Guid{});
    String nameB(fixture.allocator);
    REQUIRE(fixture.NameOf(partB.Value(), nameB));

    Array<uint8> bytes(fixture.allocator);
    Array<ObjectHandle> imports(fixture.allocator);
    REQUIRE(Snapshot(fixture, middle.Value(), bytes, imports));
    ObjectSlotHold hold;
    for (uint32 round = 0; round < 2; ++round) {
        REQUIRE(world.DestroyActor(middle.Value(), hold));
        REQUIRE(world.Settle());
        // 위치는 Level 배열의 칸이다(0번은 WorldSettings라 middle은 2번이었다).
        if (round == 0) {
            CHECK(world.RestoreActor(level, bytes.View(), imports.View(), hold, 2).Error() ==
                  ErrorCode::InvalidArgument);
        }

        REQUIRE(fixture.Collect());
        CHECK(world.Objects().Stats().heldSlots == 3);
        CHECK(world.FindActorByEntityId(entity).IsNull());

        auto restored = world.RestoreActor(level, bytes.View(), imports.View(), hold, 2);
        REQUIRE(restored);
        CHECK(restored.Value() == middle.Value());
        CHECK(world.Objects().Stats().heldSlots == 0);
        CHECK(world.GetActorLevel(middle.Value()).IsOk());
        CHECK(world.GetEntityId(middle.Value()) == entity);
        CHECK(world.FindActorByEntityId(entity) == middle.Value());
        Array<ObjectHandle> actors(fixture.allocator);
        REQUIRE(LevelActors(world, level, actors));
        REQUIRE(actors.Size() == 3);
        CHECK(actors[0] == first.Value());
        CHECK(actors[1] == middle.Value());
        CHECK(actors[2] == last.Value());
        ObjectHandle components[2];
        auto listed = world.GetComponents(middle.Value(), Span<ObjectHandle>(components, 2));
        REQUIRE(listed && listed.Value() == 2);
        CHECK(components[0] == partA.Value());
        CHECK(components[1] == partB.Value());
        String restoredName(fixture.allocator);
        REQUIRE(fixture.NameOf(partB.Value(), restoredName));
        CHECK(restoredName.View() == nameB.View());
        CHECK(world.GetComponentState(partA.Value()).IsOk());

        ObjectSlotHold other;
        CHECK(world.DestroyActor(middle.Value(), other).Error() == ErrorCode::InvalidArgument);
        CHECK(other.IsEmpty());
        CHECK(world.GetActorLevel(middle.Value()).IsOk());
        hold.Release();
    }

    // 되살린 뒤 위치 번호가 맞아야 뒤 Actor 삭제가 Level 배열과 어긋나지 않는다(어긋나면 Fatal).
    REQUIRE(world.DestroyActor(last.Value()));
    REQUIRE(world.DestroyActor(first.Value()));
    REQUIRE(world.Settle());
    hold.Release();
    REQUIRE(world.Shutdown());
}

// 지운 사이에 클래스가 선언 부분 하나를 잃어도(스크립트를 다시 올림) 나머지가 되살아난다. 묶인
// Level에서도 그렇다. 시험은 담은 그래프의 항목 id를 클래스가 모르는 값으로 바꿔 만든다. 시험
// 클래스는 part를 여전히 선언하므로 기본값의 새 part가 생긴다.
TEST(StructuralHold_RestoreActorSkipsVanishedSubobject) {
    HoldFixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    const ObjectHandle level = world.PersistentLevel();
    auto actor = world.SpawnActor<SubobjectActor>();
    REQUIRE(actor);
    auto member = world.Objects().InspectClusterMembership(world.Access(), actor.Value());
    REQUIRE(member && member.Value());
    ObjectHandle part;
    ObjectHandle logic;
    REQUIRE(world.With<SubobjectActor>(actor.Value(), [&](SubobjectActor& value) noexcept {
        part = value.Part();
        logic = value.Logic();
    }));
    constexpr int32 EditedSetting = 41;
    constexpr int32 EditedLevel = 5;
    REQUIRE(world.With<SubobjectSceneComponent>(
        part, [](SubobjectSceneComponent& value) noexcept { value.setting = EditedSetting; }));
    REQUIRE(world.With<SubobjectLogicComponent>(
        logic, [](SubobjectLogicComponent& value) noexcept { value.level = EditedLevel; }));

    Array<uint8> bytes(fixture.allocator);
    Array<ObjectHandle> imports(fixture.allocator);
    REQUIRE(Snapshot(fixture, actor.Value(), bytes, imports));
    const Span<const SubobjectSchema> declared = GeneratedType<SubobjectActor>::Schema().subobjects;
    REQUIRE(declared.Size() == 3);
    REQUIRE(ForgetSubobject(bytes, declared[1].id));

    ObjectSlotHold hold;
    REQUIRE(world.DestroyActor(actor.Value(), hold));
    REQUIRE(world.Settle());
    REQUIRE(fixture.Collect());
    auto restored = world.RestoreActor(level, bytes.View(), imports.View(), hold, 1);
    REQUIRE(restored);
    CHECK(restored.Value() == actor.Value());
    auto kept = world.With<SubobjectLogicComponent>(
        logic, [](SubobjectLogicComponent& value) noexcept { return value.level; });
    CHECK(kept && kept.Value() == EditedLevel);
    ObjectHandle fresh;
    REQUIRE(world.With<SubobjectActor>(
        actor.Value(), [&](SubobjectActor& value) noexcept { fresh = value.Part(); }));
    auto setting = world.With<SubobjectSceneComponent>(
        fresh, [](SubobjectSceneComponent& value) noexcept { return value.setting; });
    CHECK(setting && setting.Value() == SubobjectActor::DefaultPartSetting);
    hold.Release();
    REQUIRE(world.Shutdown());
}

// 지운 사이에 root 선언이 바뀌었으면 새 root가 옛 root의 자리와 부착 부모를 이어받고, 그 아래
// 선언 부분도 자리를 지킨다. 시험 클래스의 새 root는 옛 root와 이름이 같아 붙잡아 둔 handle을 다시
// 받는다. 옛 값이 아니라 기본값인지로 새로 만든 것임을 본다.
TEST(StructuralHold_RestoreActorNewRootInheritsPlace) {
    HoldFixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    const ObjectHandle level = world.PersistentLevel();
    auto carrier = world.SpawnActor<SubobjectActor>();
    auto actor = world.SpawnActor<SubobjectActor>();
    REQUIRE(carrier && actor);
    const auto rootOf = [&world](ObjectHandle owner) noexcept {
        auto root =
            world.With<Actor>(owner, [](Actor& value) noexcept { return value.RootComponent(); });
        return root ? root.Value() : ObjectHandle{};
    };
    const ObjectHandle parent = rootOf(carrier.Value());
    const ObjectHandle oldRoot = rootOf(actor.Value());
    const Vec3d place(120.0, -35.0, 8.0);
    const Vec3d partPlace(4.0, 5.0, 6.0);
    constexpr int32 EditedSetting = 41;
    REQUIRE(world.With<SubobjectSceneComponent>(
        oldRoot, [](SubobjectSceneComponent& value) noexcept { value.setting = EditedSetting; }));
    ObjectHandle part;
    REQUIRE(world.With<SubobjectActor>(
        actor.Value(), [&](SubobjectActor& value) noexcept { part = value.Part(); }));
    auto attached = world.With<SceneComponent>(oldRoot, [&](SceneComponent& root) noexcept {
        return root.SetRelativeLocation(place).IsOk() && root.AttachTo(parent).IsOk();
    });
    REQUIRE(attached && attached.Value());
    auto moved = world.With<SceneComponent>(part, [&](SceneComponent& value) noexcept {
        return value.SetRelativeLocation(partPlace).IsOk();
    });
    REQUIRE(moved && moved.Value());

    Array<uint8> bytes(fixture.allocator);
    Array<ObjectHandle> imports(fixture.allocator);
    REQUIRE(Snapshot(fixture, actor.Value(), bytes, imports));
    REQUIRE(ForgetSubobject(bytes, GeneratedType<SubobjectActor>::Schema().subobjects[0].id));
    ObjectSlotHold hold;
    REQUIRE(world.DestroyActor(actor.Value(), hold));
    REQUIRE(world.Settle());
    REQUIRE(fixture.Collect());
    REQUIRE(world.RestoreActor(level, bytes.View(), imports.View(), hold, 2));
    const ObjectHandle newRoot = rootOf(actor.Value());
    CHECK(newRoot == oldRoot);
    auto setting = world.With<SubobjectSceneComponent>(
        newRoot, [](SubobjectSceneComponent& value) noexcept { return value.setting; });
    CHECK(setting && setting.Value() == 0);
    REQUIRE(world.With<SceneComponent>(newRoot, [&](SceneComponent& root) noexcept {
        CHECK(root.Parent() == parent);
        CHECK(root.RelativeTransform().translation == place);
    }));
    REQUIRE(world.With<SceneComponent>(part, [&](SceneComponent& value) noexcept {
        CHECK(value.Parent() == newRoot);
        CHECK(value.RelativeTransform().translation == partPlace);
    }));
    hold.Release();
    REQUIRE(world.Shutdown());
}

// Component 복원: 기록한 목록 위치로 돌아온다. 이름을 새 Component가 차지했으면 AlreadyExists이고
// 슬롯은 다시 붙잡혀 이름이 비면 다시 시도할 수 있다.
TEST(StructuralHold_RestoreComponentKeepsPositionAndName) {
    HoldFixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto actor = world.SpawnActor<HoldActor>();
    REQUIRE(actor);
    ObjectHandle parts[3];
    for (ObjectHandle& part : parts) {
        auto added = world.AddComponent<HoldComponent>(actor.Value());
        REQUIRE(added);
        part = added.Value();
    }

    Array<uint8> bytes(fixture.allocator);
    Array<ObjectHandle> imports(fixture.allocator);
    REQUIRE(Snapshot(fixture, parts[1], bytes, imports));
    ObjectSlotHold hold;
    REQUIRE(world.DestroyComponent(parts[1], hold));
    REQUIRE(world.Settle());
    REQUIRE(fixture.Collect());

    // 이름을 새 Component가 차지했다(같은 이름 조각의 다른 타입은 번호를 0부터 세어 점유된 첫
    // 이름을 건너 빈 이름을 받는다).
    auto squatter = world.AddComponent<twin::HoldComponent>(actor.Value());
    REQUIRE(squatter);
    CHECK(world.RestoreComponent(actor.Value(), bytes.View(), imports.View(), hold, 1).Error() ==
          ErrorCode::AlreadyExists);
    CHECK(fixture.Is(parts[1], ObjectLifecycle::Retired));
    REQUIRE(world.DestroyComponent(squatter.Value()));
    REQUIRE(world.Settle());
    REQUIRE(fixture.Collect());

    auto restored = world.RestoreComponent(actor.Value(), bytes.View(), imports.View(), hold, 1);
    REQUIRE(restored);
    CHECK(restored.Value() == parts[1]);
    ObjectHandle listed[3];
    auto count = world.GetComponents(actor.Value(), Span<ObjectHandle>(listed, 3));
    REQUIRE(count && count.Value() == 3);
    for (usize index = 0; index < 3; ++index) {
        CHECK(listed[index] == parts[index]);
    }

    CHECK(world.GetComponentState(parts[1]).IsOk());
    hold.Release();
    REQUIRE(world.Shutdown());
}

// hold 밖 handle로 만들어진 로드(빈 hold)는 되살리기가 아니라 InvalidArgument이고 World·hold는
// 그대로다. 로드한 노드는 파괴 요청되어 회수 뒤 다시 시도할 수 있다. 범위 밖 위치는 끝에 넣는다.
TEST(StructuralHold_RestoreRejectsAForeignHoldAndRetries) {
    HoldFixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    const ObjectHandle level = world.PersistentLevel();
    auto kept = world.SpawnActor<HoldActor>();
    auto removed = world.SpawnActor<HoldActor>();
    REQUIRE(kept && removed);
    auto part = world.AddComponent<HoldComponent>(removed.Value());
    REQUIRE(part);
    const Guid entity = world.GetEntityId(removed.Value());

    Array<uint8> bytes(fixture.allocator);
    Array<ObjectHandle> imports(fixture.allocator);
    REQUIRE(Snapshot(fixture, removed.Value(), bytes, imports));
    ObjectSlotHold hold;
    REQUIRE(world.DestroyActor(removed.Value(), hold));
    REQUIRE(world.Settle());
    REQUIRE(fixture.Collect());
    REQUIRE(world.Objects().Stats().heldSlots == 2);

    ObjectSlotHold empty;
    CHECK(world.RestoreActor(level, bytes.View(), imports.View(), empty, 1).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(world.FindActorByEntityId(entity).IsNull());
    Array<ObjectHandle> actors(fixture.allocator);
    REQUIRE(LevelActors(world, level, actors));
    CHECK(actors.Size() == 1);
    REQUIRE(world.Settle());
    REQUIRE(fixture.Collect());
    CHECK(world.Objects().Stats().heldSlots == 2);

    constexpr uint32 PastTheEnd = 99;
    auto restored = world.RestoreActor(level, bytes.View(), imports.View(), hold, PastTheEnd);
    REQUIRE(restored);
    CHECK(restored.Value() == removed.Value());
    REQUIRE(LevelActors(world, level, actors));
    REQUIRE(actors.Size() == 2);
    CHECK(actors[0] == kept.Value());
    CHECK(actors[1] == removed.Value());
    CHECK(world.GetComponentState(part.Value()).IsOk());
    hold.Release();
    REQUIRE(world.DestroyActor(removed.Value()));
    REQUIRE(world.Settle());
    REQUIRE(world.Shutdown());
}

// 다른 Actor의 SceneComponent에 붙어 있던 Actor를 되살리면 같은 부모에 다시 붙는다. 부모가 그새
// 없어졌으면 붙이지 않는다.
TEST(StructuralHold_RestoreReattachesToAnOuterParent) {
    HoldFixture fixture;
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    const ObjectHandle level = world.PersistentLevel();
    auto anchor = world.SpawnActor<HoldActor>();
    auto rider = world.SpawnActor<HoldActor>();
    REQUIRE(anchor && rider);
    auto mount = world.AddComponent<SceneComponent>(anchor.Value());
    auto seat = world.AddComponent<SceneComponent>(rider.Value());
    REQUIRE(mount && seat);
    REQUIRE(world.With<SceneComponent>(seat.Value(), [&](SceneComponent& value) noexcept {
        return value.AttachTo(mount.Value());
    }));

    Array<uint8> bytes(fixture.allocator);
    Array<ObjectHandle> imports(fixture.allocator);
    REQUIRE(Snapshot(fixture, rider.Value(), bytes, imports));
    auto parentOf = [&]() noexcept {
        auto parent = world.With<SceneComponent>(
            seat.Value(), [](SceneComponent& value) noexcept { return value.Parent(); });
        return parent ? parent.Value() : ObjectHandle{};
    };

    ObjectSlotHold hold;
    REQUIRE(world.DestroyActor(rider.Value(), hold));
    REQUIRE(world.Settle());
    REQUIRE(fixture.Collect());
    REQUIRE(world.RestoreActor(level, bytes.View(), imports.View(), hold, 1));
    CHECK(parentOf() == mount.Value());
    hold.Release();

    // 부모를 지운 뒤 다시 삭제 → 되살리기: 부착을 비운다.
    REQUIRE(world.DestroyComponent(mount.Value()));
    REQUIRE(world.DestroyActor(rider.Value(), hold));
    REQUIRE(world.Settle());
    REQUIRE(fixture.Collect());
    REQUIRE(world.RestoreActor(level, bytes.View(), imports.View(), hold, 1));
    CHECK(parentOf().IsNull());
    hold.Release();
    REQUIRE(world.Shutdown());
}

// 편집 World가 아니면 구조 복원은 Unsupported다.
TEST(StructuralHold_RestoreRequiresEditorWorld) {
    HoldFixture fixture(WorldKind::Game);
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto actor = world.SpawnActor<HoldActor>();
    REQUIRE(actor);
    ObjectSlotHold hold;
    CHECK(world.RestoreActor(world.PersistentLevel(), {}, {}, hold, 0).Error() ==
          ErrorCode::Unsupported);
    CHECK(world.RestoreComponent(actor.Value(), {}, {}, hold, 0).Error() == ErrorCode::Unsupported);
    REQUIRE(world.Shutdown());
}

} // namespace world_structural_hold_tests_file
