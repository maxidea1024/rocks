#include "PrefabOverrideTestScene.h"

#include <Base/InitializerList.h>
#include <PrefabEditor/PrefabPlacementSync.h>
#include <ReflectionTestFixtures/ClassWithoutSubobject.h>
#include <WorldTestFixtures/PlacedActorFixture.generated.h>

// 놓인 prefab 인스턴스가 있는 채로 클래스의 선언이 사라진 뒤의 저장 기록이다(Docs/Design/Prefab/
// 39-VanishedSubobjects.ko.md 16.46.6·16.46.9절). 원형을 정리하면 사용자가 고치지 않은 override가
// 생기지 않고, 정리하지 않은 원형은 오류로 거부된다.
using namespace rocks;
using reflection_fixture::ClassWithoutSubobject;
using world_fixture::PlacedActor;
using world_fixture::PlacedArm;
using world_fixture::PlacedMount;
using world_fixture::PlacedRoot;

namespace rocks::prefab_override_test::vanished_capture_file {

namespace {

constexpr Guid CaptureInstance{0x56434150, 1};
constexpr Vec3d ArmPlace{15.0, 25.0, 35.0};
constexpr Vec3d MovedArm{-5.0, 6.0, 7.0};
constexpr usize PlacedParts = 3;

struct LiveParts {
    ObjectHandle part[PlacedParts];
};

LiveParts PartsOf(World& world, ObjectHandle actor) noexcept {
    LiveParts parts;
    CHECK(world.With<PlacedActor>(actor, [&parts](PlacedActor& value) noexcept {
        parts = LiveParts{{value.base.Handle(), value.arm.Handle(), value.mount.Handle()}};
    }));
    return parts;
}

bool MoveTo(World& world, ObjectHandle component, const Vec3d& place) noexcept {
    auto moved = world.With<SceneComponent>(component, [&](SceneComponent& value) noexcept {
        Transform relative = value.RelativeTransform();
        relative.translation = place;
        return value.SetRelativeTransform(relative).IsOk();
    });
    return moved && moved.Value();
}

struct RemapRow {
    ObjectHandle olds[PlacedParts + 1];
    ObjectHandle news[PlacedParts + 1];
};

// 새로 만들지 않은 부분은 옛 handle 그대로라 listener가 잃은 것으로 본다.
ObjectHandle RemapOne(void* user, ObjectHandle old) noexcept {
    const auto* row = static_cast<const RemapRow*>(user);
    for (usize index = 0; index < PlacedParts + 1; ++index) {
        if (!old.IsNull() && row->olds[index] == old && !row->news[index].IsNull()) {
            return row->news[index];
        }
    }

    return old;
}

// PlacedActor 하나를 놓은 World다. 다시 등록할 수 있게 PlacedActor만 token을 쥔다.
struct CaptureScene {
    explicit CaptureScene(uint64 context) noexcept
        : types(allocator), modules(types, allocator), names(allocator), cache(allocator),
          original(allocator), context(context) {
    }

    ~CaptureScene() {
        prefabs.Reset();
        if (world.Get() != nullptr) {
            CHECK(world->Shutdown());
        }

        world.Reset();
        archetype = {};
        cache.Clear();
        if (registered) {
            CHECK(types.Unregister(token));
        }

        CHECK(modules.Unregister());
        CHECK(names.Shutdown());
    }

    template <class T>
    bool Add() noexcept {
        return modules.RegisterIfAbsent(GeneratedType<T>::Schema(), GeneratedType<T>::Ops()).IsOk();
    }

    UniquePtr<World> MakeWorld(const char* name, uint64 number) noexcept {
        WorldDesc desc;
        desc.name = name;
        desc.context = {CollectContextKind, number};
        desc.objects.names = &names;
        desc.timeStep = {FrameSeconds, 0.25, 8};
        auto made = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!made || !made.Value()->Initialize()) {
            return {};
        }

        return Move(made.Value());
    }

    // 원형을 만들고 set 없이 놓는다.
    bool Start() noexcept {
        if (!names.Initialize() || !RegisterWorldTypes(modules) || !RegisterPrefabTypes(modules) ||
            !Add<PlacedRoot>() || !Add<PlacedArm>() || !Add<PlacedMount>() ||
            !original.Begin<PlacedActor>()) {
            return false;
        }

        auto placed = types.Register(original.Schema(), original.Ops());
        if (!placed) {
            return false;
        }

        token = placed.Value();
        registered = true;
        if (!Author()) {
            return false;
        }

        world = MakeWorld("VanishedCapture", context * 2 + 1);
        if (world.Get() == nullptr) {
            return false;
        }

        PrefabWorldDesc desc;
        desc.world = world.Get();
        desc.cache = &cache;
        desc.configuration = ClassDefaultsConfiguration::Editor;
        auto made = PrefabWorld::Create(allocator, desc);
        if (!made) {
            return false;
        }

        prefabs = Move(made.Value());
        SpawnPrefabParams params;
        params.level = world->PersistentLevel();
        params.transform.translation = Vec3d(SpawnX, SpawnY, 0.0);
        params.instanceGuid = CaptureInstance;
        params.tracked = true;
        auto spawned = SpawnPrefabArchetype(*prefabs, archetype, params);
        if (!spawned) {
            return false;
        }

        instance = spawned.Value().instance;
        return true;
    }

    // 만드는 World는 여기서 끝낸다. 클래스를 다시 등록할 때 옛 객체가 남지 않는다.
    bool Author() noexcept {
        UniquePtr<World> source = MakeWorld("VanishedAuthor", context * 2);
        if (source.Get() == nullptr) {
            return false;
        }

        const bool made = Encode(*source);
        return source->Shutdown().IsOk() && made;
    }

    bool Encode(World& source) noexcept {
        auto level = source.CreateLevel("Source");
        if (!level) {
            return false;
        }

        SpawnParams params;
        params.level = level.Value();
        auto actor = source.SpawnActor<PlacedActor>(params);
        if (!actor || !MoveTo(source, PartsOf(source, actor.Value()).part[1], ArmPlace)) {
            return false;
        }

        const ObjectHandle roots[] = {actor.Value()};
        PrefabBodyEncodeResult encoded(allocator);
        if (!EncodePrefabBody(allocator, source.Objects(), types, source.Access(), roots, {},
                              encoded)) {
            return false;
        }

        PrefabArchetypeInput input(allocator);
        input.asset = CollectAsset;
        input.contentRevision =
            ComputePrefabContentRevision(encoded.bytes.View(), encoded.nodeInfo.View());
        input.objectCount = encoded.description.objectCount;
        input.body = Move(encoded.bytes);
        input.nodeInfo = Move(encoded.nodeInfo);
        input.bodyTypes = Move(encoded.description.types);
        input.bodySubobjects = Move(encoded.description.subobjects);
        auto key = ComputePrefabResolvedRevision(
            allocator, types, ClassDefaultsConfiguration::Editor,
            PrefabResolveKeyInput{input.contentRevision, input.objectCount, input.bodyTypes.View(),
                                  input.bodySubobjects.View()});
        if (!key) {
            return false;
        }

        input.resolvedRevision = key.Value();
        auto made = ResolvePrefabArchetype(allocator, types, ClassDefaultsConfiguration::Editor,
                                           Move(input));
        if (!made) {
            return false;
        }

        archetype = Move(made.Value());
        return true;
    }

    // 놓인 Actor를 next 클래스로 다시 만든다.
    bool Reload(const ClassWithoutSubobject& next) noexcept {
        const ObjectHandle old = prefabs->FindInstance(instance)->actors[0];
        const LiveParts before = PartsOf(*world, old);
        ActorRegenerationRecord record(allocator);
        const ObjectHandle batch[] = {old};
        if (!world->CaptureActorRegeneration(old, record) ||
            !world->EndActorsForRegeneration(batch)) {
            return false;
        }

        auto revised = types.RegisterRevision(token, next.Schema(), next.Ops());
        if (!revised) {
            return false;
        }

        token = revised.Value();
        auto fresh = world->SpawnActorForRegeneration(record.type, record);
        if (!fresh) {
            return false;
        }

        const LiveParts after = PartsOf(*world, fresh.Value());
        RemapRow row;
        row.olds[PlacedParts] = old;
        row.news[PlacedParts] = fresh.Value();
        for (usize index = 0; index < PlacedParts; ++index) {
            row.olds[index] = before.part[index];
            row.news[index] = after.part[index];
        }

        if (!world->RestoreActorRegeneration(fresh.Value(), record, &RemapOne, &row) ||
            !world->RemapRegeneratedHandles(&RemapOne, &row) ||
            !world->FinishSpawning(fresh.Value())) {
            return false;
        }

        world->ReleaseRegenerationSlot(old);
        return true;
    }

    Result<void> Capture(PrefabPlacement& out) noexcept {
        return CapturePrefabPlacement(*prefabs, instance, {}, out);
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    NamePool names;
    PrefabArchetypeCache cache;
    ClassWithoutSubobject original;
    uint64 context = 0;
    TypeRegistrationToken token;
    bool registered = false;
    SharedPtr<const PrefabArchetype> archetype;
    UniquePtr<World> world;
    UniquePtr<PrefabWorld> prefabs;
    PrefabInstanceId instance;
};

} // namespace

// 고치지 않은 인스턴스는 부분이 사라져도 override가 없다. 일반 부분과 root 모두 본다.
TEST(PrefabVanishedCapture_NoStrayOverrides) {
    for (const bool root : {false, true}) {
        CaptureScene scene(root ? 702 : 701);
        REQUIRE(scene.Start());
        PrefabPlacement before(scene.allocator);
        REQUIRE(scene.Capture(before));
        REQUIRE(before.overrides.values.IsEmpty());
        ClassWithoutSubobject next(scene.allocator);
        REQUIRE(next.Begin<PlacedActor>());
        REQUIRE(root ? next.Remove("base") && next.MakeRoot("arm") && next.Attach("mount", "arm")
                     : next.Remove("arm"));
        next.DropDefaultsHook();
        REQUIRE(scene.Reload(next));
        REQUIRE(scene.prefabs->RefreshVanishedInstances() == 1);
        PrefabPlacement after(scene.allocator);
        REQUIRE(scene.Capture(after));
        CHECK(after.overrides.values.IsEmpty());
        CHECK(after.overrides.keys.IsEmpty());
        CHECK(after.overrides.added.IsEmpty());
        CHECK(after.overrides.removed.IsEmpty());
        CHECK(after.baseRevision == before.baseRevision);
        CHECK(after.transform.translation == before.transform.translation);
    }
}

// 남은 부분을 고친 값은 정리한 뒤에도 그 부분의 override로 모인다.
TEST(PrefabVanishedCapture_LiveEditSurvives) {
    CaptureScene scene(703);
    REQUIRE(scene.Start());
    const PrefabInstanceRecord* record = scene.prefabs->FindInstance(scene.instance);
    REQUIRE(record != nullptr);
    REQUIRE(MoveTo(*scene.world, PartsOf(*scene.world, record->actors[0]).part[1], MovedArm));
    ClassWithoutSubobject next(scene.allocator);
    REQUIRE(next.Begin<PlacedActor>() && next.Remove("mount"));
    next.DropDefaultsHook();
    REQUIRE(scene.Reload(next));
    REQUIRE(scene.prefabs->RefreshVanishedInstances() == 1);
    PrefabPlacement after(scene.allocator);
    REQUIRE(scene.Capture(after));
    REQUIRE(after.overrides.values.Size() == 1);
    const PrefabValueOverride& value = after.overrides.values[0];
    const ObjectHandle arm = PartsOf(*scene.world, record->actors[0]).part[1];
    auto node = record->archetype->FindNode(after.overrides.addresses[value.address - 1]);
    REQUIRE(node);
    CHECK(record->nodes[node.Value()] == arm);
    CHECK(after.overrides.removed.IsEmpty());
}

// 정리하지 않은 원형으로 모으면 프로그램을 끝내지 않고 오류를 돌려준다.
TEST(PrefabVanishedCapture_UnrefreshedIsRefused) {
    CaptureScene scene(704);
    REQUIRE(scene.Start());
    ClassWithoutSubobject next(scene.allocator);
    REQUIRE(next.Begin<PlacedActor>() && next.Remove("arm"));
    next.DropDefaultsHook();
    REQUIRE(scene.Reload(next));
    PrefabPlacement refused(scene.allocator);
    const Result<void> captured = scene.Capture(refused);
    CHECK(!captured && captured.Error() == ErrorCode::Unsupported);
    REQUIRE(scene.prefabs->RefreshVanishedInstances() == 1);
    PrefabPlacement accepted(scene.allocator);
    CHECK(scene.Capture(accepted));
}

} // namespace rocks::prefab_override_test::vanished_capture_file
