#pragma once

#include "PrefabExpandTestScene.h"

#include <ReflectionTestFixtures/ClassWithoutSubobject.h>
#include <World/SceneComponent.generated.h>
#include <WorldTestFixtures/PlacedActorFixture.generated.h>

// 클래스에서 선언이 사라진 prefab 시험의 공용 장면이다(Docs/Design/Prefab/
// 39-VanishedSubobjects.ko.md 16.46.6절). ExpandScene의 source가 원래 클래스로 본문을 만들고,
// ChangedSide가 다른 registry에 시험이 준 PlacedActor를 등록해 해석하고 spawn한다.
namespace rocks::prefab_vanished_test {

using namespace prefab_expand_test_support;
using reflection_fixture::ClassWithoutSubobject;
using world_fixture::PlacedActor;
using world_fixture::PlacedArm;
using world_fixture::PlacedMount;
using world_fixture::PlacedRoot;

inline constexpr double PlaceError = 1.0e-6;
inline constexpr Guid SeatNode{0x5345415400000000ull, 1};
inline constexpr Guid OldNode{0x4f4c444e00000000ull, 1};

inline bool IsNear(const Vec3d& left, const Vec3d& right) noexcept {
    return (left - right).Length() <= PlaceError * math::Max(1.0, right.Length());
}

inline Transform Place(double x, double y, double z, double degrees, double scale) noexcept {
    return Transform(
        Quatd::TryFromAxisAngle(Vec3d::UnitZ(), math::DegreesToRadians(degrees)).Value(),
        Vec3d(x, y, z), Vec3d(scale, scale, scale));
}

inline Transform WorldOf(World& world, ObjectHandle component) noexcept {
    Transform out;
    const auto read = world.With<SceneComponent>(component, [&out](SceneComponent& scene) noexcept {
        auto placed = scene.TryWorldTransform();
        CHECK(placed);
        if (placed) {
            out = placed.Value();
        }
    });
    CHECK(read);
    return out;
}

inline bool IsSamePlace(const Transform& left, const Transform& right) noexcept {
    return IsNear(left.translation, right.translation) && IsNear(left.scale, right.scale) &&
           IsNear(left.rotation.RotateVector(Vec3d::UnitX()),
                  right.rotation.RotateVector(Vec3d::UnitX()));
}

inline ObjectHandle ParentOf(World& world, ObjectHandle component) noexcept {
    auto parent = world.With<SceneComponent>(
        component, [](SceneComponent& scene) noexcept { return scene.Parent(); });
    return parent ? parent.Value() : ObjectHandle{};
}

struct Parts {
    ObjectHandle base;
    ObjectHandle arm;
    ObjectHandle mount;
};

inline Parts PartsOf(World& world, ObjectHandle actor) noexcept {
    Parts parts;
    const auto read = world.With<PlacedActor>(actor, [&parts](PlacedActor& value) noexcept {
        parts = Parts{value.base.Handle(), value.arm.Handle(), value.mount.Handle()};
    });
    CHECK(read);
    return parts;
}

// changed로 PlacedActor를 등록하고 prefab을 해석·spawn하는 쪽이다. 저장하는 쪽은 ExpandScene의
// source다.
struct ChangedSide {
    explicit ChangedSide(uint64 context) noexcept
        : types(allocator), modules(types, allocator), names(allocator), cache(allocator),
          context(context) {
    }

    ~ChangedSide() {
        prefabs.Reset();
        if (world.Get() != nullptr && ready) {
            CHECK(world->Shutdown());
        }

        world.Reset();
        cache.Clear();
        if (registered) {
            CHECK(types.Unregister(token));
        }

        CHECK(modules.Unregister().IsOk());
        CHECK(names.Shutdown().IsOk());
    }

    template <class T>
    bool Add() noexcept {
        return modules.RegisterIfAbsent(GeneratedType<T>::Schema(), GeneratedType<T>::Ops()).IsOk();
    }

    // mount가 거짓이면 PlacedMount 타입을 등록하지 않는다(그 부분과 함께 지운 클래스).
    bool Start(const ClassWithoutSubobject& changed, bool mount = true) noexcept {
        if (!names.Initialize() || !RegisterWorldTypes(modules) || !RegisterPrefabTypes(modules) ||
            !Add<PlacedRoot>() || !Add<PlacedArm>() || (mount && !Add<PlacedMount>()) ||
            !Add<NeedyComponent>() || !Add<NeedyActor>()) {
            return false;
        }

        auto placed = types.Register(changed.Schema(), changed.Ops());
        if (!placed) {
            return false;
        }

        token = placed.Value();
        registered = true;

        WorldDesc desc;
        desc.name = "PrefabVanished";
        desc.context = {ExpandContextKind, context};
        desc.objects.names = &names;
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.kind = WorldKind::Editor;
        auto made = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!made) {
            return false;
        }

        world = Move(made.Value());
        ready = world->Initialize().IsOk();
        PrefabWorldDesc prefabDesc;
        prefabDesc.world = world.Get();
        prefabDesc.cache = &cache;
        prefabDesc.configuration = ClassDefaultsConfiguration::Editor;
        auto prefab = ready ? PrefabWorld::Create(allocator, prefabDesc)
                            : Result<UniquePtr<PrefabWorld>>::Failure(ErrorCode::InvalidArgument);
        if (!prefab) {
            return false;
        }

        prefabs = Move(prefab.Value());
        return true;
    }

    // entries를 지금 클래스로 해석한다(키도 지금 등록으로 다시 센다). 첫 항목이 뿌리다.
    Result<SharedPtr<const PrefabArchetype>>
    Resolve(Span<UniquePtr<PrefabArchetypeInput>> entries) noexcept {
        PrefabResolveInput input(allocator);
        input.root = entries[0]->asset;
        input.names = &names;
        for (UniquePtr<PrefabArchetypeInput>& source : entries) {
            auto key = ComputePrefabResolvedRevision(
                allocator, types, ClassDefaultsConfiguration::Editor,
                PrefabResolveKeyInput{source->contentRevision, source->objectCount,
                                      source->bodyTypes.View(), source->bodySubobjects.View()});
            if (!key) {
                return Result<SharedPtr<const PrefabArchetype>>::Failure(key.Error());
            }

            PrefabResolveEntry entry;
            entry.asset = source->asset;
            source->resolvedRevision = key.Value();
            entry.key = key.Value();
            entry.input = Move(source);
            CHECK(input.entries.TryPushBack(Move(entry)));
        }

        PrefabResolveOutput out(allocator);
        failure = AssetDiagnostic{};
        if (auto done = ResolvePrefabResolveInput(
                allocator, types, ClassDefaultsConfiguration::Editor, Move(input), out, &failure);
            !done) {
            return Result<SharedPtr<const PrefabArchetype>>::Failure(done.Error());
        }

        return Result<SharedPtr<const PrefabArchetype>>::Success(Move(out.root));
    }

    bool Spawn(const SharedPtr<const PrefabArchetype>& archetype, Array<ObjectHandle>& nodes,
               const PrefabOverrideSet* overrides = nullptr) noexcept {
        SpawnPrefabParams params;
        params.level = world->PersistentLevel();
        params.overrides = overrides;
        return nodes.TryResize(archetype->NodeCount()) &&
               SpawnPrefabArchetype(*prefabs, archetype, params, nodes.View(), nullptr, nullptr)
                   .IsOk();
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    NamePool names;
    PrefabArchetypeCache cache;
    uint64 context = 0;
    // 등록한 PlacedActor다. 살아 있는 채로 바꾸는 시험이 RegisterRevision으로 잇는다.
    TypeRegistrationToken token;
    bool registered = false;
    bool ready = false;
    UniquePtr<World> world;
    UniquePtr<PrefabWorld> prefabs;
    AssetDiagnostic failure;
};

// 부분 셋을 저마다 다른 자리에 둔 PlacedActor를 원래 클래스로 만든다.
inline ObjectHandle AuthorPlaced(ExpandScene& scene) noexcept {
    const ObjectHandle actor = scene.Author<PlacedActor>();
    const Parts parts = PartsOf(*scene.source, actor);
    const auto put = [&](ObjectHandle component, const Transform& relative) noexcept {
        auto placed =
            scene.source->With<SceneComponent>(component, [&](SceneComponent& value) noexcept {
                return value.SetRelativeTransform(relative).IsOk();
            });
        CHECK(placed && placed.Value());
    };
    put(parts.base, Place(300.0, -40.0, 20.0, 30.0, 2.0));
    put(parts.arm, Place(15.0, 25.0, 35.0, 90.0, 0.5));
    put(parts.mount, Place(-60.0, 5.0, 7.0, -45.0, 3.0));
    return actor;
}

inline Guid PartNode(ExpandScene& scene, ObjectHandle actor, StringView name) noexcept {
    return PrefabSubobjectNodeGuid(scene.NodeOf(actor), FieldOf<PlacedActor>(name));
}

// 더한 Component 하나의 NodeGuid를 답한다.
inline Result<Guid> AnswerSeat(ObjectHandle, void*) noexcept {
    return Result<Guid>::Success(SeatNode);
}

// path의 node가 archetype에 있으면 spawn한 handle이다.
inline ObjectHandle NodeIn(const PrefabArchetype& archetype, const Array<ObjectHandle>& nodes,
                           Span<const Guid> path, const Guid& node) noexcept {
    auto found = archetype.FindNode(path, node);
    return found ? nodes[found.Value()] : ObjectHandle{};
}

inline Span<const Guid> RootPlacePath() noexcept {
    static const Guid path[] = {FieldOf<SceneComponent>("relativeTransform"),
                                FieldOf<Transform>("translation")};
    return Span<const Guid>(path, 2);
}

// donor(SceneComponent)의 상대 위치를 address의 값 항목으로 둔다.
inline void AddPlace(ExpandScene& scene, SetBuilder& set, uint32 address,
                     ObjectHandle donor) noexcept {
    auto record = scene.Record(donor);
    REQUIRE(record);
    set.ValueAt(record.Value().View(), address, RootPlacePath());
}

// component의 상대 위치를 바꾼 뒤 그 값을 address의 항목으로 둔다. 붙어 있는 component는 부모
// 참조 때문에 기록할 수 없으므로 root를 준다.
inline void AddMoved(ExpandScene& scene, SetBuilder& set, uint32 address, ObjectHandle component,
                     const Vec3d& translation) noexcept {
    auto moved = scene.source->With<SceneComponent>(component, [&](SceneComponent& value) noexcept {
        Transform relative = value.RelativeTransform();
        relative.translation = translation;
        return value.SetRelativeTransform(relative).IsOk();
    });
    REQUIRE(moved && moved.Value());
    AddPlace(scene, set, address, component);
}

} // namespace rocks::prefab_vanished_test
