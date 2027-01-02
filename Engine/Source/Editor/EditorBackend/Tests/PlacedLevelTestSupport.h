#pragma once

#include "EditorAssetSessionTestSupport.h"
#include "EditorLevelSessionTestSupport.h"

#include <Base/Compiler.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <LevelAssets/LevelAssetsModule.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <LevelAssetsEditor/LevelEditing.h>
#include <Prefab/PrefabArchetypeCache.h>
#include <Prefab/PrefabAsset.generated.h>
#include <Prefab/PrefabLevelPlacements.h>
#include <Prefab/PrefabModule.h>
#include <Prefab/PrefabPlacement.generated.h>
#include <Prefab/PrefabSpawn.h>
#include <PrefabEditor/PrefabEditing.h>
#include <PrefabEditor/PrefabEditorArchetypes.h>
#include <PrefabEditor/PrefabPlacementSync.h>
#include <ProductAssetHooks/ProductAssetHooks.h>
#include <TestSupport/Test.h>
#include <World/Level.generated.h>
#include <World/World.h>
#include <WorldTestFixtures/SubobjectFixture.generated.h>

// prefab을 하나 놓은 레벨이 있는 에셋 세션 장면이다(EditorAssetSessionGroupTests.cpp — 묶음 복사,
// PlacedPrefabLevelTests.cpp — 편집 레벨 세션이 펼치기).
#if ROCKS_WITH_EDITOR_DATA

namespace rocks::placed_level_test {

using namespace rocks::editor_session_test;
using world_fixture::SubobjectActor;

inline constexpr uint64 GroupPrefabId = 5881;
inline constexpr uint64 GroupLevelId = 5882;
inline constexpr StringView GroupPrefabPath = "/Game/Props/Lamp";
inline constexpr StringView GroupLevelPath = "/Game/Maps/Placed";
// 레벨에 놓는 prefab 인스턴스 Guid다.
inline constexpr Guid GroupInstance{0x47525053ull, 1};
// prefab 루트의 NodeGuid다. 환경이 달라도 펼친 Actor의 Entity ID가 같게 고정한다.
inline constexpr Guid GroupRootNode{0x47525053ull, 2};
// World 문맥 Guid의 상위 값이다(World마다 salt가 하위 값).
inline constexpr uint64 GroupWorldContext = 0x47525057ull;
inline constexpr uint64 AuthorSalt = 1;
inline constexpr uint64 PlaceSalt = 2;
// 배치 원점(cm)이다.
inline constexpr double GroupPlaceX = 100.0;
// World 고정 걸음(초)·한 프레임 최대 경과(초)·한 프레임 최대 걸음 수다(배치 시험 장면과 같다).
inline constexpr double GroupFixedStep = 1.0 / 60.0;
inline constexpr double GroupMaxFrameSeconds = 0.25;
inline constexpr uint32 GroupMaxSteps = 8;

inline UniquePtr<World> MakeGroupWorld(AssetEnv& env, const char* name, uint64 salt) noexcept {
    WorldDesc desc;
    desc.name = name;
    desc.kind = WorldKind::Editor;
    desc.context = {GroupWorldContext, salt};
    // 패키지 집합과 같은 이름 pool이다(prefab 저장이 요구한다).
    desc.objects.names = &env.names;
    desc.timeStep = {GroupFixedStep, GroupMaxFrameSeconds, GroupMaxSteps};
    auto made = UniquePtr<World>::TryMake(env.allocator, env.allocator, env.types, desc);
    if (!made || !made.Value()->Initialize()) {
        return UniquePtr<World>();
    }

    return Move(made.Value());
}

// 편집 World 하나와 그 배치 상태(PrefabWorld·배치 hook·편집기 sync)다. 소멸: sync → 배치 →
// PrefabWorld → World.
struct PlacedWorld {
    PlacedWorld(AssetEnv& owner, EditorPackageSet& packages) noexcept
        : env(owner), set(packages), cache(owner.allocator) {
    }

    ~PlacedWorld() {
        sync.Reset();
        placements.Reset();
        prefabs.Reset();
        if (world.Get() != nullptr) {
            CHECK(world->Shutdown());
        }
    }

    PlacedWorld(const PlacedWorld&) = delete;
    PlacedWorld& operator=(const PlacedWorld&) = delete;

    bool Start(uint64 salt) noexcept {
        world = MakeGroupWorld(env, "GroupCopyEditor", salt);
        if (world.Get() == nullptr) {
            return false;
        }

        PrefabWorldDesc desc;
        desc.world = world.Get();
        desc.cache = &cache;
        desc.configuration = ClassDefaultsConfiguration::Editor;
        auto made = PrefabWorld::Create(env.allocator, desc);
        if (!made) {
            return false;
        }

        prefabs = Move(made.Value());
        source.set = &set;
        source.cache = &cache;
        source.types = &env.types;
        source.allocator = &env.allocator;
        auto bound = PrefabLevelPlacements::Create(env.allocator, *prefabs,
                                                   MakePrefabPlacementArchetypes(source));
        if (!bound) {
            return false;
        }

        placements = Move(bound.Value());
        // 편집기 sync다(저장이 배치 기록을 레벨 원소로 거둔다 — 셸 편집 World와 같다).
        auto synced = PrefabPlacementSync::Create(env.allocator, *placements);
        if (!synced) {
            return false;
        }

        sync = Move(synced.Value());
        return true;
    }

    // asset 원형의 지금 revision이다(찾지 못하면 시험 실패와 빈 값).
    ContentHash Revision(AssetId asset) noexcept {
        const PrefabPlacementArchetypes archetypes = MakePrefabPlacementArchetypes(source);
        auto archetype = archetypes.resolve(asset, nullptr, archetypes.user);
        CHECK(archetype);
        return archetype ? archetype.Value().archetype->ResolvedRevision() : ContentHash{};
    }

    AssetEnv& env;
    EditorPackageSet& set;
    PrefabArchetypeCache cache;
    UniquePtr<World> world;
    UniquePtr<PrefabWorld> prefabs;
    PrefabEditorArchetypes source;
    UniquePtr<PrefabLevelPlacements> placements;
    UniquePtr<PrefabPlacementSync> sync;
};

// 레벨 level의 첫 배치 기록이다(없으면 빈 값).
struct GroupPlacedRecord {
    AssetId prefab{};
    ContentHash baseRevision{};
};

inline GroupPlacedRecord FirstGroupPlacement(World& world, ObjectHandle level) noexcept {
    auto read = world.With<Level>(level, [](Level& value) noexcept {
        GroupPlacedRecord out;
        const Span<const InstancedStruct<>> placed = value.Placements();
        const PrefabPlacement* first =
            placed.IsEmpty() ? nullptr : placed[0].Get<PrefabPlacement>();
        if (first != nullptr) {
            out.prefab = first->prefab.asset;
            out.baseRevision = first->baseRevision;
        }

        return out;
    });
    return read ? read.Value() : GroupPlacedRecord{};
}

// 레벨·prefab 묶음 장면이다: 제품 hook을 건 세션(디스크 임시 프로젝트)에 SubobjectActor root
// prefab과 그 인스턴스 하나를 놓은 레벨을 저장하고 둘 다 닫는다. 등록 토큰은 hook 표보다 먼저
// 풀린다(멤버 선언 역순).
struct GroupScene {
    explicit GroupScene(AssetEnv& env) noexcept
        : base(env, "session-group-level-prefab", "session-group-level-prefab-engine"),
          tokens(env.allocator) {
    }

    bool Start(AssetEnv& env) noexcept {
        return RegisterWorldTypes(env.modules) && RegisterLevelAssetsTypes(env.modules) &&
               RegisterPrefabTypes(env.modules) &&
               editor_level_session_test::RegisterLevelSceneFixtures(env.modules) &&
               base.Prepare(env, nullptr) &&
               RegisterProductTypeHooks(nullptr, base.hooks, tokens) && base.Open(env) &&
               AuthorPrefab(env) && PlaceLevel(env) &&
               base.session.Packages().Close(FixedId(GroupLevelId)) &&
               base.session.Packages().Close(FixedId(GroupPrefabId));
    }

    // SubobjectActor 하나를 root로 prefab 패키지를 만들어 저장한다.
    bool AuthorPrefab(AssetEnv& env) noexcept {
        UniquePtr<World> author = MakeGroupWorld(env, "GroupCopyAuthor", AuthorSalt);
        if (author.Get() == nullptr) {
            return false;
        }

        bool saved = false;
        auto level = author->CreateLevel("Author");
        auto path = ParseLogicalPath(env.allocator, GroupPrefabPath);
        if (level && path) {
            SpawnParams params;
            params.level = level.Value();
            params.entityGuid = GroupRootNode;
            auto actor = author->SpawnActor<SubobjectActor>(params);
            auto scope = base.session.BeginWrite();
            if (actor && scope &&
                base.session.Packages().Create(path.Value(), GeneratedType<PrefabAsset>::Id(),
                                               FixedId(GroupPrefabId))) {
                const ObjectHandle roots[] = {actor.Value()};
                saved = SavePrefab(env.allocator, base.session.Packages(), scope.Value().Lock(),
                                   *author, MakePrefabBodySaveInput(roots), FixedId(GroupPrefabId))
                            .IsOk();
            }
        }

        const bool shutDown = author->Shutdown().IsOk();
        return saved && shutDown;
    }

    // 새 레벨에 prefab 인스턴스 하나를 놓고 저장한다.
    bool PlaceLevel(AssetEnv& env) noexcept {
        auto path = ParseLogicalPath(env.allocator, GroupLevelPath);
        if (!path || !NewLevelAsset(env.allocator, base.session.Packages(), env.types, path.Value(),
                                    FixedId(GroupLevelId))) {
            return false;
        }

        PlacedWorld side(env, base.session.Packages());
        if (!side.Start(PlaceSalt)) {
            return false;
        }

        auto opened =
            OpenLevel(env.allocator, base.session.Packages(), *side.world, FixedId(GroupLevelId));
        if (!opened) {
            return false;
        }

        PrefabPlacement placement(env.allocator);
        placement.instanceGuid = GroupInstance;
        placement.transform.translation = Vec3d(GroupPlaceX, 0.0, 0.0);
        placement.baseRevision = side.Revision(FixedId(GroupPrefabId));
        if (placement.baseRevision == ContentHash{} ||
            !placement.prefab.TryAssign(FixedId(GroupPrefabId), StringView()) ||
            !SpawnPrefabPlacement(*side.placements, opened.Value().level, placement) ||
            !side.world->Settle()) {
            return false;
        }

        auto scope = base.session.BeginWrite();
        return scope && SaveLevel(env.allocator, base.session.Packages(), scope.Value().Lock(),
                                  *side.world, opened.Value().level, FixedId(GroupLevelId))
                            .IsOk();
    }

    // id의 Hard 의존이 expected 하나인지.
    bool HardTargetIs(AssetEnv& env, AssetId id, AssetId expected) noexcept {
        Array<const PackageDependencyEntry*> found(env.allocator);
        if (!base.session.Service().Index().Dependencies(
                id, DependencyKindBit(PackageDependencyKind::Hard), found)) {
            return false;
        }

        return found.Size() == 1 && found[0]->asset == expected;
    }

    // level 사본을 편집 World에 열어 배치가 prefab 원형(지금 revision — 원본 original의 키와
    // 다르다)을 펼치는지 보고, 이 확인이 연 패키지(레벨·prefab·원본 prefab)를 닫는다.
    bool CopyPlacesPrefab(AssetEnv& env, AssetId level, AssetId prefab, AssetId original,
                          uint64 salt) noexcept {
        bool placed = false;
        {
            PlacedWorld side(env, base.session.Packages());
            CHECK(side.Start(salt));
            if (side.world.Get() == nullptr || side.placements.Get() == nullptr) {
                return false;
            }

            auto opened = OpenLevel(env.allocator, base.session.Packages(), *side.world, level);
            CHECK(opened);
            if (!opened) {
                return false;
            }

            const GroupPlacedRecord record = FirstGroupPlacement(*side.world, opened.Value().level);
            CHECK(opened.Value().failedPlacements == 0 && !opened.Value().readOnly);
            CHECK(record.prefab == prefab);
            const ContentHash revision = side.Revision(prefab);
            const ContentHash originalRevision = side.Revision(original);
            CHECK(record.baseRevision == revision && revision != originalRevision);
            placed = opened.Value().failedPlacements == 0 && record.prefab == prefab &&
                     record.baseRevision == revision && revision != originalRevision;
        }

        const bool closed = base.session.Packages().Close(level).IsOk() &&
                            base.session.Packages().Close(prefab).IsOk() &&
                            base.session.Packages().Close(original).IsOk();
        CHECK(closed);
        return placed && closed;
    }

    SessionScene base;
    Array<AssetTypeHookRegistration> tokens;
};

} // namespace rocks::placed_level_test

#endif
