#pragma once

#include "ExpandedLevelTestSupport.h"

#include <Base/Compiler.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/PlacedPrefabs.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <Object/ObjectRegistry.h>
#include <World/Actor.h>
#include <WorldTestFixtures/EditorOnlyFixture.generated.h>

// 레벨에 prefab을 놓고 지우는 편집의 장면이다(PlacedPrefabsTests.cpp,
// PlacedPrefabsRestoreTests.cpp).
#if ROCKS_WITH_EDITOR_DATA

namespace rocks::placed_prefab_edit_test {

using namespace rocks::expanded_level_test;
using editor::PlacedPrefab;
using editor::PrefabPlace;
using editor::TransactionHistory;
using world_fixture::ReferenceProbeComponent;

inline constexpr uint64 PairPrefabId = 5891;
inline constexpr StringView PairPrefabPath = "/Game/Props/Pair";
inline constexpr uint64 PairSalt = 11;
// 두 루트와 그 probe의 NodeGuid다. 환경이 달라도 같은 prefab이 되게 고정한다.
inline constexpr Guid PairLeftNode{0x50414952ull, 1};
inline constexpr Guid PairRightNode{0x50414952ull, 2};
inline constexpr Guid PairLeftProbeNode{0x50414952ull, 3};
inline constexpr Guid PairRightProbeNode{0x50414952ull, 4};
// 어느 에셋도 아닌 ID다.
inline constexpr uint64 UnknownAssetId = 5899;

// 저작 World에서 더한 probe 둘에 NodeGuid를 준다(SavePrefab guids).
struct PairGuids {
    static Result<Guid> Lookup(ObjectHandle handle, void* user) noexcept {
        const auto& self = *static_cast<const PairGuids*>(user);
        if (handle == self.left) {
            return Result<Guid>::Success(PairLeftProbeNode);
        }

        return handle == self.right ? Result<Guid>::Success(PairRightProbeNode)
                                    : Result<Guid>::Failure(ErrorCode::NotFound);
    }

    ObjectHandle left;
    ObjectHandle right;
};

// 배치 하나가 펼쳐진 레벨을 연 세션이다.
struct EditScene {
    explicit EditScene(AssetEnv& owner) noexcept : env(owner), expanded(owner) {
    }

    bool Start(Allocator* levelAllocator = nullptr) noexcept {
        return expanded.Start(env, true, levelAllocator) &&
               expanded.levels->Open(FixedId(GroupLevelId)).IsOk() && !expanded.Expanded().IsNull();
    }

    World& GetWorld() noexcept {
        return *expanded.levels->GetWorld();
    }

    ObjectHandle Level() noexcept {
        return expanded.levels->Level();
    }

    TransactionHistory& History() noexcept {
        return expanded.levels->Document()->History();
    }

    bool IsAlive(ObjectHandle handle) noexcept {
        auto state = GetWorld().Objects().InspectLifecycle(GetWorld().Access(), handle);
        return state && state.Value() == ObjectLifecycle::Alive;
    }

    // 레벨의 배치 수다(펼치지 못한 것도 센다).
    usize PlacedCount() noexcept {
        Array<PlacedPrefab> placed(env.allocator);
        CHECK(editor::ListPlacedPrefabs(GetWorld(), Level(), placed));
        return placed.Size();
    }

    Array<ObjectHandle> ActorsOf(const Guid& key) noexcept {
        Array<ObjectHandle> actors(env.allocator);
        CHECK(editor::AppendPlacedActors(GetWorld(), key, actors));
        return actors;
    }

    // actor에 강한 참조 하나를 가진 Component를 더한다.
    ObjectHandle AddProbe(ObjectHandle actor, ObjectHandle target) noexcept {
        auto probe = GetWorld().AddComponent<ReferenceProbeComponent>(actor);
        return probe && Point(GetWorld(), probe.Value(), target) ? probe.Value() : ObjectHandle{};
    }

    ObjectHandle Pointed(ObjectHandle probe) noexcept {
        auto read = GetWorld().With<ReferenceProbeComponent>(
            probe, [](ReferenceProbeComponent& value) noexcept { return value.strong.Handle(); });
        return read ? read.Value() : ObjectHandle{};
    }

    static bool Point(World& world, ObjectHandle probe, ObjectHandle target) noexcept {
        auto set = world.With<ReferenceProbeComponent>(
            probe, [&](ReferenceProbeComponent& value) noexcept {
                return world.Objects().SetReference(world.Access(), probe, value.strong, target);
            });
        return set.IsOk();
    }

    // 루트 둘이 서로를 강하게 가리키는 prefab을 만들어 저장하고 닫는다.
    bool AuthorPair() noexcept {
        UniquePtr<World> author = MakeGroupWorld(env, "PairAuthor", PairSalt);
        if (author.Get() == nullptr) {
            return false;
        }

        SessionScene& base = expanded.group.base;
        bool saved = false;
        auto level = author->CreateLevel("Author");
        auto path = ParseLogicalPath(env.allocator, PairPrefabPath);
        if (level && path) {
            SpawnParams params;
            params.level = level.Value();
            params.entityGuid = PairLeftNode;
            auto left = author->SpawnActor<SubobjectActor>(params);
            params.entityGuid = PairRightNode;
            auto right = author->SpawnActor<SubobjectActor>(params);
            PairGuids guids;
            bool linked = left && right;
            if (linked) {
                auto leftProbe = author->AddComponent<ReferenceProbeComponent>(left.Value());
                auto rightProbe = author->AddComponent<ReferenceProbeComponent>(right.Value());
                linked = leftProbe && rightProbe &&
                         Point(*author, leftProbe.Value(), right.Value()) &&
                         Point(*author, rightProbe.Value(), left.Value());
                if (linked) {
                    guids = {.left = leftProbe.Value(), .right = rightProbe.Value()};
                }
            }

            auto scope = base.session.BeginWrite();
            if (linked && scope &&
                base.session.Packages().Create(path.Value(), GeneratedType<PrefabAsset>::Id(),
                                               FixedId(PairPrefabId))) {
                const ObjectHandle roots[] = {left.Value(), right.Value()};
                saved =
                    SavePrefab(
                        env.allocator, base.session.Packages(), scope.Value().Lock(), *author,
                        MakePrefabBodySaveInput(roots, PrefabNodeGuids{&PairGuids::Lookup, &guids}),
                        FixedId(PairPrefabId))
                        .IsOk();
            }
        }

        return author->Shutdown().IsOk() && saved &&
               base.session.Packages().Close(FixedId(PairPrefabId)).IsOk();
    }

    AssetEnv& env;
    ExpandedScene expanded;
};

inline PrefabPlace PlaceAt(uint64 prefab, double x) noexcept {
    PrefabPlace place;
    place.prefab = FixedId(prefab);
    place.transform.translation = Vec3d(x, 0.0, 0.0);
    return place;
}

} // namespace rocks::placed_prefab_edit_test

#endif
