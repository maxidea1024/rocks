#pragma once

#include "CookedLevelTestSupport.h"
#include "LevelCellCookTestSupport.h"
#include "LevelStreamingTestSupport.h"

#include <AssetRuntime/PackageReader.h>
#include <Base/NumericLimits.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/WorldSettings.generated.h>
#include <WorldBody/WorldBody.h>
#include <WorldTestFixtures/EditorOnlyFixture.generated.h>
#include <WorldTestFixtures/SaveFixture.generated.h>
#include <string.h>

// 쿠킹한 스트리밍 레벨을 다시 읽는 시험 도구다(LevelStreamingCookTests·LevelEmbedCookTests).
namespace rocks::cooked_streaming_level_test {

using namespace level_cell_cook_test;
using namespace level_streaming_test;
using cooked_level_test::CookedBulkBytes;
using cooked_level_test::LoadCooked;
using cooked_level_test::LoadedCookedLevel;
using cooked_level_test::MakeLoadRegistry;
using cooked_level_test::WithCookedBody;
using world_fixture::ReferenceProbeComponent;

// 본문 하나에 든 것이다.
struct CellBody {
    explicit CellBody(Allocator& allocator) noexcept : actors(allocator), placements(allocator) {
    }

    bool HasActor(const Guid& entity) const noexcept {
        for (const Guid& actor : actors) {
            if (actor == entity) {
                return true;
            }
        }

        return false;
    }

    // Actor의 entity다(actors 순).
    Array<Guid> actors;
    // SavePlacement 배치의 인스턴스 Guid다.
    Array<Guid> placements;
    bool settings = false;
    bool script = false;
};

// 쿠킹한 본문을 새 Registry로 읽는다.
inline bool ReadBody(AssetEnv& env, Span<const uint8> bytes, const WorldBodyTables& tables,
                     CellBody& out) noexcept {
    return WithCookedBody(
        env, bytes, tables, [&](ObjectRegistry& registry, const Level& level) noexcept {
            bool read = true;
            out.script = !level.LevelScriptActor().IsNull();
            for (const ObjectHandle handle : level.Actors()) {
                const Actor* actor = Pointer<Actor>(registry, handle);
                auto type = registry.AcquireType(registry.OwnerAccess(), handle);
                read = read && actor != nullptr && type &&
                       out.actors.TryPushBack(actor->GetEntityGuid());
                out.settings =
                    out.settings || (type && type.Value().IsA(ObjectTypeIdOf<WorldSettings>()));
            }

            for (const InstancedStruct<>& element : level.Placements()) {
                const SavePlacement* placement = element.Get<SavePlacement>();
                read =
                    read && placement != nullptr && out.placements.TryPushBack(placement->instance);
            }

            return read;
        });
}

// 쿠킹한 패키지를 다시 읽은 레벨이다.
struct CookedStreamingLevel {
    CookedStreamingLevel(DescriptorScene& scene, const CellCook& cooked, uint64 serial) noexcept
        : env(scene.env), cook(cooked), registry(MakeLoadRegistry(scene.env, serial)),
          cells(scene.env.allocator) {
        if (registry.Get() != nullptr && LoadCooked(env, *registry, cook.sink.Bytes(), loaded)) {
            asset = Pointer<LevelAsset>(*registry, loaded.asset);
        }

        if (asset != nullptr && !ReadCells()) {
            asset = nullptr;
        }
    }

    // 셀 표를 검사하고 모든 셀을 cells에 꺼낸다.
    bool ReadCells() noexcept {
        cells.Clear();
        const StreamingCellTable& table = asset->streamingCells;
        if (!CheckStreamingCellTable(table, FixedId(MainId)) || !cells.TryReserve(table.Size())) {
            return false;
        }

        for (usize index = 0; index < table.Size(); ++index) {
            StreamingCellRecord cell(env.allocator);
            if (!ReadStreamingCell(table, index, cell) || !cells.TryPushBack(Move(cell))) {
                return false;
            }
        }

        return true;
    }

    // 자리와 층 수가 같은 셀이다(없으면 null).
    const StreamingCellRecord* Cell(uint16 grid, bool spatial, int64 x, int64 y,
                                    usize layers) const noexcept {
        if (asset == nullptr) {
            return nullptr;
        }

        for (const StreamingCellRecord& cell : cells) {
            if (cell.grid == grid && cell.spatial == spatial && cell.x == x && cell.y == y &&
                cell.layers.Size() == layers) {
                return &cell;
            }
        }

        return nullptr;
    }

    bool Body(const StreamingCellRecord& cell, CellBody& out) noexcept {
        return Read(cell.body, cell.bodyCodec, cell.bodyRawBytes,
                    WorldBodyTables{cell.bodyTypes.View(), cell.bodySubobjects.View()}, out);
    }

    bool MainBody(CellBody& out) noexcept {
        return asset != nullptr &&
               Read(asset->body, asset->bodyCodec, asset->bodyRawBytes,
                    WorldBodyTables{asset->bodyTypes.View(), asset->bodySubobjects.View()}, out);
    }

    // entity가 든 본문 수다. 읽지 못하면 최댓값이다.
    uint32 BodiesWith(const Guid& entity) noexcept {
        uint32 count = 0;
        CellBody main(env.allocator);
        if (!MainBody(main)) {
            return NumericLimits<uint32>::Max();
        }

        count += main.HasActor(entity) ? 1 : 0;
        for (const StreamingCellRecord& cell : cells) {
            CellBody body(env.allocator);
            if (!Body(cell, body)) {
                return NumericLimits<uint32>::Max();
            }

            count += body.HasActor(entity) ? 1 : 0;
        }

        return count;
    }

    // 본문(cell이 null이면 주 본문)을 새 Registry로 읽어 fn(registry, level)을 부른다.
    template <class Fn>
    bool Visit(const StreamingCellRecord* cell, Fn&& fn) noexcept {
        if (asset == nullptr) {
            return false;
        }

        const WorldBodyTables tables =
            cell != nullptr
                ? WorldBodyTables{cell->bodyTypes.View(), cell->bodySubobjects.View()}
                : WorldBodyTables{asset->bodyTypes.View(), asset->bodySubobjects.View()};
        Array<uint8> bytes(env.allocator);
        return CookedBulkBytes(env, *registry, loaded, cook.sink.Bytes(), cook.sidecar.Bytes(),
                               cell != nullptr ? cell->body : asset->body,
                               cell != nullptr ? cell->bodyCodec : asset->bodyCodec,
                               cell != nullptr ? cell->bodyRawBytes : asset->bodyRawBytes, bytes,
                               inPackage) &&
               WithCookedBody(env, bytes.View(), tables, Forward<Fn>(fn));
    }

    // data 행의 쿠킹 byte가 expected인지다.
    bool RowBytesAre(const LevelComponentData& row, Span<const uint8> expected) noexcept {
        Array<uint8> bytes(env.allocator);
        return CookedBulkBytes(env, *registry, loaded, cook.sink.Bytes(), cook.sidecar.Bytes(),
                               row.data, row.codec, row.rawBytes, bytes, inPackage) &&
               bytes.Size() == expected.Size() &&
               memcmp(bytes.Data(), expected.Data(), expected.Size()) == 0;
    }

    // 마지막에 읽은 본문이 패키지 안에 있었는지다.
    bool inPackage = false;
    AssetEnv& env;
    const CellCook& cook;
    UniquePtr<ObjectRegistry> registry;
    LoadedCookedLevel loaded;
    const LevelAsset* asset = nullptr;
    // asset의 셀이다(셀 표 순).
    Array<StreamingCellRecord> cells;

private:
    bool Read(const BulkDataRef& data, WorldBodyCodec codec, uint64 rawBytes,
              const WorldBodyTables& tables, CellBody& out) noexcept {
        Array<uint8> bytes(env.allocator);
        return CookedBulkBytes(env, *registry, loaded, cook.sink.Bytes(), cook.sidecar.Bytes(),
                               data, codec, rawBytes, bytes, inPackage) &&
               ReadBody(env, bytes.View(), tables, out);
    }
};

inline bool SetSpatial(DescriptorScene& scene, ObjectHandle actor, bool spatial) noexcept {
    return Done(scene.world->With<Actor>(
        actor, [&](Actor& value) noexcept { return value.SetSpatiallyLoaded(spatial).IsOk(); }));
}

// from에 참조 Component를 더해 to를 강한 참조로 가리킨다.
inline bool LinkStrong(DescriptorScene& scene, ObjectHandle from, ObjectHandle to) noexcept {
    World& world = *scene.world;
    auto probe = world.AddComponent<ReferenceProbeComponent>(from);
    return probe && Done(world.With<ReferenceProbeComponent>(
                        probe.Value(), [&](ReferenceProbeComponent& value) noexcept {
                            return world.Objects()
                                .SetReference(world.Access(), probe.Value(), value.strong, to)
                                .IsOk();
                        }));
}

// 열린 LevelAsset을 바로 고친다(저장하지 않는다 — 쿠킹은 이 객체를 읽는다).
inline LevelAsset* EditAsset(DescriptorScene& scene) noexcept {
    auto borrowed = scene.set.Registry().ResolveForWrite<LevelAsset>(
        scene.set.Access(), RepresentativeOf(scene.set, MainId));
    if (!borrowed) {
        return nullptr;
    }

    auto value = borrowed.Value().Get();
    return value ? value.Value() : nullptr;
}

inline StreamingActorDescriptor* EditRow(LevelAsset& level, const Guid& entity) noexcept {
    for (StreamingActorDescriptor& row : level.streamingDescriptors) {
        if (row.entity == entity) {
            return &row;
        }
    }

    return nullptr;
}

inline bool RemoveRow(LevelAsset& level, const Guid& entity) noexcept {
    for (usize index = 0; index < level.streamingDescriptors.Size(); ++index) {
        if (level.streamingDescriptors[index].entity == entity) {
            return level.streamingDescriptors.TryRemoveAt(index, 1).IsOk();
        }
    }

    return false;
}

inline bool HasDependency(const PackageContents& contents, uint64 asset,
                          PackageDependencyKind kind) noexcept {
    for (const PackageDependencyEntry& entry : contents.dependencies) {
        if (entry.asset == FixedId(asset) && entry.kind == kind) {
            return true;
        }
    }

    return false;
}

} // namespace rocks::cooked_streaming_level_test
