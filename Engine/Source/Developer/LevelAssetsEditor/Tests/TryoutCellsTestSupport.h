#pragma once

#include "LevelCellCookTestSupport.h"
#include "LevelStreamingTestSupport.h"

#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <LevelAssets/LevelAdopt.h>
#include <LevelAssetsEditor/TryoutLevelCells.h>
#include <LevelAssetsEditor/TryoutLevelCopy.h>
#include <WorldTestFixtures/NativeEditDataFixture.generated.h>
#include <WorldTestFixtures/NativeEditDataFixture.h>
#include <string.h>

// 편집 레벨을 Tryout으로 떠 셀로 나누는 시험 장면이다.
namespace rocks::tryout_cells_test {

using namespace level_cell_cook_test;
using world_fixture::NativePayloadComponent;
using world_fixture::SaveActor;

// Tryout Engine의 타입 Registry와 World다(편집기와 다른 Registry, 같은 모듈 집합).
struct TryoutHost {
    explicit TryoutHost(WorldKind kind) noexcept
        : names(allocator), types(allocator), modules(types, allocator) {
        if (!names.Initialize() || !asset_test::RegisterAssetTestTypes(modules) ||
            !RegisterWorldTypes(modules) || !RegisterLevelAssetsTypes(modules) ||
            !RegisterFixtureTypes(modules)) {
            return;
        }

        WorldDesc desc;
        desc.name = "TryoutCells";
        desc.kind = kind;
        desc.context = {0x545259434cull, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.objects.names = &names;
        auto made = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (made && made.Value()->Initialize()) {
            world = Move(made.Value());
        }
    }

    ~TryoutHost() {
        if (world) {
            CHECK(world->Shutdown());
        }

        world.Reset();
        CHECK(modules.Unregister());
    }

    SystemAllocator allocator;
    // 편집기와 다른 이름 풀이다.
    NamePool names;
    TypeRegistry types;
    ModuleRegistration modules;
    UniquePtr<World> world;
};

// 편집 장면의 레벨을 Tryout으로 뜨고 편입한다.
struct TryoutCellsScene {
    explicit TryoutCellsScene(const char* name) noexcept
        : scene(name), host(WorldKind::Tryout), body(scene.env.allocator), cells(host.allocator) {
        ready = scene.ready && host.world.Get() != nullptr;
    }

    Result<void> Encode() noexcept {
        if (auto synced = SyncLevelsForTryout(*scene.world); !synced) {
            return Result<void>::Failure(synced.Error());
        }

        if (auto encoded =
                EncodeLevelForTryout(scene.env.allocator, *scene.world, scene.level, nullptr, body);
            !encoded) {
            return encoded;
        }

        return EncodeLevelStreamingForTryout(scene.env.allocator, *scene.world, scene.level,
                                             scene.hooks, scene.set, body);
    }

    Result<PreparedLevel> Prepare(AssetDiagnosticCode* code) noexcept {
        return PrepareTryoutStreamingLevel(host.allocator, *host.world, body, nullptr, cells,
                                           report, code);
    }

    // 주 본문을 나눠 편입한다.
    bool OpenMap() noexcept {
        auto prepared = Prepare(nullptr);
        return prepared && prepared.Value().IsMain() &&
               host.world->ReserveMainLevel(prepared.Value().Level()) &&
               AdoptPreparedTryoutLevel(*host.world, Move(prepared.Value()), report);
    }

    // 셀을 준비해 편입한 Level이다(실패하면 null).
    ObjectHandle OpenCell(uint32 cell) noexcept {
        AssetDiagnosticCode code = AssetDiagnosticCode::CorruptPackage;
        auto prepared = PrepareTryoutCell(host.allocator, *host.world, body, cells, cell, &code);
        CHECK(prepared && code == AssetDiagnosticCode::None);
        if (!prepared) {
            return {};
        }

        CHECK(!prepared.Value().IsMain());
        CHECK(prepared.Value().Asset() == body.level);
        CHECK(prepared.Value().StreamingCell() == static_cast<int32>(cell));
        auto adopted = AdoptPreparedLevel(*host.world, Move(prepared.Value()));
        CHECK(adopted);
        return adopted ? adopted.Value().level : ObjectHandle{};
    }

    // 칸 x의 층 없는 셀이다(없으면 셀 수).
    uint32 CellAt(int64 x) const noexcept {
        uint32 cell = 0;
        while (cell < cells.records.Size() &&
               (cells.records[cell].x != x || !cells.records[cell].layers.IsEmpty())) {
            ++cell;
        }

        return cell;
    }

    // Tryout World에 있는 edit Actor다.
    ObjectHandle Copied(ObjectHandle actor) noexcept {
        return host.world->FindActorByEntityId(scene.world->GetEntityId(actor));
    }

    DescriptorScene scene;
    TryoutHost host;
    TryoutLevelBody body;
    TryoutLevelCells cells;
    TryoutLevelAdoption report;
    bool ready = false;
};

inline bool SetScore(World& world, ObjectHandle actor, int32 score) noexcept {
    return world.With<SaveActor>(actor, [&](SaveActor& value) noexcept { value.score = score; })
        .IsOk();
}

inline int32 ScoreOf(World& world, ObjectHandle actor) noexcept {
    int32 score = -1;
    (void)world.With<SaveActor>(actor, [&](SaveActor& value) noexcept { score = value.score; });
    return score;
}

inline ObjectHandle AddPayloadTo(World& world, ObjectHandle actor,
                                 Span<const uint8> payload) noexcept {
    auto made = world.AddComponent<NativePayloadComponent>(actor);
    const bool set = made && Done(world.With<NativePayloadComponent>(
                                 made.Value(), [&](NativePayloadComponent& value) noexcept {
                                     return value.payload.TryAppend(payload).IsOk();
                                 }));
    return set ? made.Value() : ObjectHandle{};
}

// component의 Tryout 사본이 읽은 payload가 expected고 한 번만 읽었는지다.
inline bool HasPayload(TryoutCellsScene& tryout, ObjectHandle component, ObjectHandle level,
                       Span<const uint8> expected) noexcept {
    auto ref = tryout.scene.world->MakeEntityRef(tryout.scene.env.allocator, component);
    if (!ref) {
        return false;
    }

    World& world = *tryout.host.world;
    return Done(world.With<NativePayloadComponent>(
        world.Resolve(ref.Value(), level), [&](NativePayloadComponent& value) noexcept {
            return value.reads == 1 && !value.readWhileRegistered && value.IsRegistered() &&
                   value.readPurpose == NativeEditDataPurpose::Tryout &&
                   value.payload.Size() == expected.Size() &&
                   (expected.Size() == 0 ||
                    memcmp(value.payload.Data(), expected.Data(), expected.Size()) == 0);
        }));
}

inline bool SameCell(const StreamingCellRecord& left, const StreamingCellRecord& right) noexcept {
    bool same = left.name.View() == right.name.View() && left.grid == right.grid &&
                left.hierarchyLevel == right.hierarchyLevel && left.x == right.x &&
                left.y == right.y && left.z == right.z && left.spatial == right.spatial &&
                left.cellMin == right.cellMin && left.cellMax == right.cellMax &&
                left.contentMin == right.contentMin && left.contentMax == right.contentMax &&
                left.layers.Size() == right.layers.Size() && left.hlod == right.hlod &&
                left.priority == right.priority && left.actorCount == right.actorCount &&
                left.objectCount == right.objectCount &&
                left.baseNavigation == right.baseNavigation;
    for (usize index = 0; same && index < left.layers.Size(); ++index) {
        same = left.layers[index] == right.layers[index];
    }

    return same;
}

} // namespace rocks::tryout_cells_test
