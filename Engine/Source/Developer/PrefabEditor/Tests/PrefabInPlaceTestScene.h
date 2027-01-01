#pragma once

#include <Object/ObjectRegistry.h>
#include <ReflectionText/TextAssignments.h>
#include <WorldTestFixtures/PrefabFixture.generated.h>
#include <WorldTestFixtures/PrefabOverrideFixture.generated.h>
#include "PrefabRebaseTestScene.h"

// 제자리 갱신 시험의 공용 장면이다(Docs/Design/Prefab/16-Pf7bInPlace.ko.md 16.24.8절 PF7b —
// PrefabInPlaceTests.cpp·PrefabInPlaceRespawnTests.cpp가 함께 쓴다): Shape prefab(main =
// PrefabOverrideActor, side = SaveActor, owner = root·part Component가 있는 SubobjectActor) 저작과
// 다시 저장, 배치·전파, 텍스트 대입, 통지 세기.
namespace rocks::prefab_placement_test::in_place_test {

using namespace rebase_test;
using world_fixture::PrefabEventComponent;
using world_fixture::PrefabOverrideActor;

inline constexpr uint64 ShapeId = 5771;
inline constexpr const char* ShapePath = "/Game/Prefabs/Shape";
// main.value의 원형 값·다시 저장 값·인스턴스 값이다.
inline constexpr int32 BaseValue = 1;
inline constexpr int32 RevisedValue = 5;
inline constexpr int32 InstanceValue = 9;
// owner part의 원형 relative 이동(cm)이다.
inline constexpr double PartX = 12.0;
// owner root의 원형 relative 높이(cm)다.
inline constexpr double RootHeight = 30.0;
// main에 더한 Component의 NodeGuid다.
inline constexpr Guid ComponentNode{0x434f4d50ull, 1};

// world의 object에 텍스트 대입을 게시한다(Map·Set·Name key 쓰기 — 리플렉션 텍스트 경로).
inline Result<void> AssignText(World& world, ObjectHandle object,
                               Span<const reflection_text::TextAssignment> inputs,
                               Allocator& allocator) noexcept {
    ObjectRegistry& registry = world.Objects();
    const ObjectAccessContext access = world.Access();
    ObjectAccessScope scope(access);
    reflection_text::TextCodecOptions options;
    reflection_text::TextDiagnostics diagnostics(allocator);
    auto prepared = reflection_text::PrepareAssignments(
        reflection_text::AssignmentTarget::Live(registry, access, object), inputs, options,
        diagnostics);
    if (!prepared) {
        return Result<void>::Failure(prepared.Error());
    }

    auto published = prepared.Value().Publish();
    return published ? Result<void>::Success() : Result<void>::Failure(published.Error());
}

// object의 PrefabOverrideActor 값을 read로 읽는다(읽지 못하면 fallback).
template <class T, class Read>
T ReadOverride(World& world, ObjectHandle object, T fallback, Read&& read) noexcept {
    auto value = world.With<PrefabOverrideActor>(
        object, [&](PrefabOverrideActor& actor) noexcept { return read(actor); });
    CHECK(value);
    return value ? value.Value() : fallback;
}

inline int32 ValueOf(World& world, ObjectHandle object) noexcept {
    return ReadOverride<int32>(world, object, -1,
                               [](PrefabOverrideActor& actor) noexcept { return actor.value; });
}

inline bool SetValue(World& world, ObjectHandle object, int32 value) noexcept {
    return world
        .With<PrefabOverrideActor>(
            object, [&](PrefabOverrideActor& actor) noexcept { actor.value = value; })
        .IsOk();
}

// 묶어 저장하는 배열 points를 (first, 0), (first + 1, 0)로 둔다.
inline bool SetPoints(World& world, ObjectHandle object, int32 first) noexcept {
    auto set = world.With<PrefabOverrideActor>(object, [&](PrefabOverrideActor& actor) noexcept {
        actor.points.Clear();
        return actor.points.TryPushBack(world_fixture::PrefabOverridePoint{first, 0}).IsOk() &&
               actor.points.TryPushBack(world_fixture::PrefabOverridePoint{first + 1, 0}).IsOk();
    });
    return set && set.Value();
}

// points가 SetPoints(first)로 둔 값인지다.
inline bool PointsAre(World& world, ObjectHandle object, int32 first) noexcept {
    return ReadOverride<bool>(world, object, false, [&](PrefabOverrideActor& actor) noexcept {
        return actor.points.Size() == 2 && actor.points[0].x == first &&
               actor.points[1].x == first + 1;
    });
}

inline bool SetPartner(World& world, ObjectHandle actor, ObjectHandle partner) noexcept {
    return world
        .With<PrefabOverrideActor>(actor,
                                   [&](PrefabOverrideActor& node) noexcept {
                                       return world.Objects().SetReference(world.Access(), actor,
                                                                           node.partner, partner);
                                   })
        .IsOk();
}

inline ObjectHandle PartnerOf(World& world, ObjectHandle actor) noexcept {
    return ReadOverride<ObjectHandle>(
        world, actor, ObjectHandle{},
        [](PrefabOverrideActor& node) noexcept { return node.partner.Handle(); });
}

// scores[key]다(없으면 -1).
inline int32 ScoreAt(World& world, ObjectHandle object, uint32 key) noexcept {
    return ReadOverride<int32>(world, object, -1, [&](PrefabOverrideActor& actor) noexcept {
        const int32* found = actor.scores.Find(key);
        return found != nullptr ? *found : -1;
    });
}

inline Transform RelativeOf(World& world, ObjectHandle scene) noexcept {
    auto relative = world.With<SceneComponent>(
        scene, [](SceneComponent& value) noexcept { return value.RelativeTransform(); });
    CHECK(relative);
    return relative ? relative.Value() : Transform::Identity();
}

inline bool SetRelativeLocation(World& world, ObjectHandle scene, const Vec3d& location) noexcept {
    return world
        .With<SceneComponent>(
            scene,
            [&](SceneComponent& value) noexcept { return value.SetRelativeLocation(location); })
        .IsOk();
}

// object의 모든 통지 대상 통지 수를 센다(소멸하면 구독을 푼다).
struct NotifyCount {
    NotifyCount(World& world, ObjectHandle object) noexcept : world_(world) {
        auto subscribed = world.Objects().TrySubscribeAll(
            world.Access(), object,
            FieldChangeDelegate::CreateLambda([this](ObjectHandle, Guid) noexcept { ++count; }));
        CHECK(subscribed);
        if (subscribed) {
            handle_ = subscribed.Value();
        }
    }

    ~NotifyCount() {
        if (handle_.IsValid()) {
            (void)world_.Objects().Unsubscribe(world_.Access(), handle_);
        }
    }

    NotifyCount(const NotifyCount&) = delete;
    NotifyCount& operator=(const NotifyCount&) = delete;

    uint32 count = 0;

private:
    World& world_;
    FieldNotifyHandle handle_;
};

// Shape prefab 저작과 배치·전파다.
struct InPlaceScene {
    explicit InPlaceScene(const char* name) noexcept : save(name) {
        ready = save.ready && Author();
    }

    World& Edit() noexcept {
        return *save.side.world;
    }

    PrefabWorld& Prefabs() noexcept {
        return *save.side.prefabs;
    }

    Allocator& Alloc() noexcept {
        return save.scene.env.allocator;
    }

    bool Author() noexcept {
        if (!save.NewPrefab(ShapeId, ShapePath)) {
            return false;
        }

        main = save.Spawn<PrefabOverrideActor>();
        side = save.Spawn<SaveActor>();
        owner = save.Spawn<SubobjectActor>();
        if (main.IsNull() || side.IsNull() || owner.IsNull() ||
            !SetValue(Edit(), main, BaseValue) ||
            !SetRelativeLocation(Edit(), RootOf(Edit(), owner), Vec3d(0.0, 0.0, RootHeight))) {
            return false;
        }

        // main.partner = side(원형 참조).
        if (!SetPartner(Edit(), main, side) || !Resave()) {
            return false;
        }

        mainNode = EntityOf(Edit(), main);
        sideNode = EntityOf(Edit(), side);
        ownerNode = EntityOf(Edit(), owner);
        return true;
    }

    // 저장이 묻는 더한 Component NodeGuid다(component면 ComponentNode).
    static Result<Guid> ComponentGuid(ObjectHandle node, void* user) noexcept {
        const auto* self = static_cast<const InPlaceScene*>(user);
        return Result<Guid>::Success(node == self->component ? ComponentNode : Guid{});
    }

    // 원형을 roots(기본 main·side·owner)로 다시 저장한다.
    bool Resave(Span<const ObjectHandle> roots = {}) noexcept {
        const ObjectHandle all[] = {main, side, owner};
        const PrefabNodeGuids guids{&InPlaceScene::ComponentGuid, this};
        return save
            .Save(MakePrefabBodySaveInput(roots.IsEmpty() ? Span<const ObjectHandle>(all) : roots,
                                          guids),
                  ShapeId)
            .IsOk();
    }

    // main에 T Component를 ComponentNode로 더한다(앞 Component는 지운다).
    template <class T>
    bool AddMainComponent() noexcept {
        if (!component.IsNull() && (!Edit().DestroyComponent(component) || !Edit().Settle())) {
            return false;
        }

        auto added = Edit().AddComponent<T>(main);
        component = added ? added.Value() : ObjectHandle{};
        return !component.IsNull();
    }

    Result<PrefabInstanceId> Place(Guid instance = FirstInstance,
                                   const Transform& at = Transform{}) noexcept {
        return save.Place(instance, ShapeId, at);
    }

    Result<void> Rebase(PrefabInstanceId id, PrefabRebaseResult& out,
                        const PrefabRebaseOptions& options = {}) noexcept {
        return RebasePrefabInstance(*save.side.sync, {}, id, options, out);
    }

    ObjectHandle Node(PrefabInstanceId id, const Guid& node) noexcept {
        return NodeOf(Prefabs(), id, node);
    }

    SharedPtr<const PrefabArchetype> CurrentArchetype() noexcept {
        auto source = save.Archetype(ShapeId);
        CHECK(source);
        return source ? source.Value().archetype : SharedPtr<const PrefabArchetype>{};
    }

    SaveScene save;
    ObjectHandle main;
    ObjectHandle side;
    ObjectHandle owner;
    // main에 더한 Component다(AddMainComponent — 없으면 null).
    ObjectHandle component;
    Guid mainNode;
    Guid sideNode;
    Guid ownerNode;
    bool ready = false;
};

} // namespace rocks::prefab_placement_test::in_place_test
