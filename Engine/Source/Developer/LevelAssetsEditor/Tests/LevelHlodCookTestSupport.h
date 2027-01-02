#pragma once

#include "LevelCellCookTestSupport.h"
#include "LevelEmbedTestSupport.h"

#include <LevelAssets/HlodActorRecord.h>
#include <LevelAssets/HlodCellRecord.h>
#include <LevelAssets/HlodGridRecord.h>
#include <LevelAssets/LevelHlodData.generated.h>
#include <LevelAssets/LevelHlodData.h>
#include <LevelAssetsEditor/LevelHlodDataCook.h>
#include <World/WorldSettings.generated.h>
#include <WorldStreamingEditor/HlodSourceCells.h>
#include <WorldStreamingEditor/StreamingCellId.h>
#include <WorldStreamingEditor/StreamingCellPlan.h>
#include <WorldTestFixtures/SaveFixture.generated.h>

// 구운 HLOD가 있는 레벨의 시험 도구다(LevelHlodCookTests). 굽기를 거치지 않고 결과를 손으로 만든다.
// 쿠킹은 HLOD Actor의 타입을 보지 않으므로 보통 Actor로 대신한다.
namespace rocks::level_hlod_test {

using namespace level_cell_cook_test;
using namespace level_streaming_test;
using level_embed_test::InnerLevel;
using level_embed_test::NewInner;
using level_embed_test::SaveInner;
using world_fixture::SaveActor;
using world_fixture::SaveComponent;

inline constexpr uint64 HlodLevelId = 5720;
inline constexpr AssetId HlodLayerId{Guid{0x484c4f444c415952ull, 1}};
// 단계 0의 자동 격자다(소스 격자의 두 배).
inline constexpr int32 HlodCellSize = CellSize * 2;
inline constexpr int32 HlodLoadingRange = DefaultStreamingLoadingRange * 2;

// Main의 대표 에셋이 아닌, id로 찾는 에셋을 고친다. 저장은 하지 않는다.
template <class T>
T* EditAssetOf(DescriptorScene& scene, AssetId id) noexcept {
    const EditorPackageInfo* info = scene.set.Find(id);
    if (info == nullptr) {
        return nullptr;
    }

    auto representative = scene.set.Registry().FindChild(scene.set.Access(), info->package, "");
    if (!representative) {
        return nullptr;
    }

    auto borrowed =
        scene.set.Registry().ResolveForWrite<T>(scene.set.Access(), representative.Value());
    if (!borrowed) {
        return nullptr;
    }

    auto value = borrowed.Value().Get();
    return value ? value.Value() : nullptr;
}

// scene의 Main에 스트리밍을 켜고 굽기 결과를 붙인다. Main의 Actor는 시험이 둔다.
struct HlodBakeScene {
    explicit HlodBakeScene(DescriptorScene& target) noexcept : scene(target) {
        auto hooked = RegisterLevelHlodDataHooks(scene.hooks);
        auto path = ParseLogicalPath(scene.env.allocator, "/Game/Maps/Main_HlodData");
        ready = scene.ready && hooked && path && EnableStreaming(scene) &&
                scene.set.Create(path.Value(), GeneratedType<LevelHlodData>::Id(), DataId()) &&
                SaveData();
        if (!ready) {
            return;
        }

        registration = Move(hooked.Value());
        hlod = NewInner(scene, HlodLevelId, "/Game/Maps/Main_HlodLevel");
        LevelHlodData* data = Data();
        ready = !hlod.level.IsNull() && data != nullptr && AddGrid(*data) && PointMainAt(DataId());
    }

    static AssetId DataId() noexcept {
        return LevelHlodDataId(FixedId(MainId));
    }

    LevelHlodData* Data() noexcept {
        return EditAssetOf<LevelHlodData>(scene, DataId());
    }

    bool SaveData() noexcept {
        return scene.set.MarkDirty(DataId()) &&
               scene.set.Save(DataId(), scene.lock, EditorSaveOptions{}).IsOk();
    }

    // Main이 data를 가리키게 한다.
    bool PointMainAt(AssetId data) noexcept {
        LevelAsset* main = EditAssetOf<LevelAsset>(scene, FixedId(MainId));
        return main != nullptr && main->hlodData.TryAssign(data, "").IsOk();
    }

    // 지금의 Main을 굽기가 본 것으로 적는다. 셀마다 기록이 있고 행의 해시가 맞으므로 낡지 않은
    // 결과다. 주 격자의 y = 0 칸에 든 Actor만 센다. Main을 저장한다.
    bool FinishBake() noexcept {
        if (!scene.Save()) {
            return false;
        }

        const LevelAsset* main = scene.Asset();
        LevelHlodData* data = Data();
        if (main == nullptr || data == nullptr) {
            return false;
        }

        const Span<const StreamingActorDescriptor> rows = main->streamingDescriptors.View();
        for (usize row = 0; row < rows.Size(); ++row) {
            // 늘 로드하는 Actor는 셀에 들지 않는다.
            if (!rows[row].spatiallyLoaded) {
                continue;
            }

            const auto x = static_cast<int64>(rows[row].boundsMin.x) / CellSize;
            StreamingCellPlan cell(scene.env.allocator);
            for (usize other = 0; other < rows.Size(); ++other) {
                if (rows[other].spatiallyLoaded &&
                    static_cast<int64>(rows[other].boundsMin.x) / CellSize == x &&
                    !cell.rows.TryPushBack(static_cast<uint32>(other))) {
                    return false;
                }
            }

            auto hash = HashHlodSourceRows(scene.env.allocator, rows, cell);
            const Guid id = SourceCell(x);
            if (!hash || (!HasCell(*data, id) && !AddCell(*data, id))) {
                return false;
            }

            for (HlodCellRecord& record : data->cells) {
                if (record.cell == id) {
                    record.rows = hash.Value();
                }
            }
        }

        return true;
    }

    // 세 패키지를 저장한다.
    bool SaveAll() noexcept {
        return SaveInner(scene, hlod) && SaveData() && scene.Save().IsOk();
    }

    // 주 격자의 단계 0에서 x번 칸(y는 0)에 있는 보통 셀의 id다.
    Guid SourceCell(int64 x) noexcept {
        StreamingCellPlan cell(scene.env.allocator);
        cell.placement.x = x;
        Guid out{};
        const bool read = scene.Settings([&](WorldStreamingSettings& settings) noexcept {
            auto id = StreamingCellPlanId(scene.env.allocator, scene.env.names, settings, cell,
                                          SourceCellHlodStage);
            CHECK(id);
            out = id ? id.Value() : Guid{};
        });
        CHECK(read);
        return out;
    }

    static Guid Entity(const Guid& sourceCell) noexcept {
        return HlodActorEntityId(HlodLayerId, sourceCell);
    }

    // x번 칸을 대신하는 Actor의 기록을 더한다. 상자는 그 칸의 안쪽이다.
    bool AddRecord(int64 x) noexcept {
        const Guid source = SourceCell(x);
        LevelHlodData* data = Data();
        if (data == nullptr || (!HasCell(*data, source) && !AddCell(*data, source))) {
            return false;
        }

        const double low = static_cast<double>(x) * CellSize;
        HlodActorRecord record(scene.env.allocator);
        record.entity = Entity(source);
        record.sourceCell = source;
        record.boundsMin = Vec3d(low + 100.0, 100.0, 0.0);
        record.boundsMax = Vec3d(low + 900.0, 900.0, 100.0);
        if (!record.layer.TryAssign(HlodLayerId, "")) {
            return false;
        }

        usize at = 0;
        while (at < data->actors.Size() && GuidLess(data->actors[at].sourceCell, source)) {
            ++at;
        }

        return data->actors.TryInsert(Move(record), at).IsOk() &&
               data->hlodLevel.TryAssign(FixedId(HlodLevelId), "").IsOk();
    }

    // HLOD 레벨에 entity인 Actor를 둔다(실패하면 빈 handle).
    ObjectHandle AddActor(const Guid& entity) noexcept {
        SpawnParams params;
        params.level = hlod.level;
        params.entityGuid = entity;
        auto actor = scene.world->SpawnActor<SaveActor>(params);
        return actor && !scene.AddScene<SaveComponent>(actor.Value(), Vec3d(), true).IsNull()
                   ? actor.Value()
                   : ObjectHandle{};
    }

    // x번 칸을 대신하는 Actor와 그 기록을 더한다(실패하면 빈 handle).
    ObjectHandle Bake(int64 x) noexcept {
        return AddRecord(x) ? AddActor(Entity(SourceCell(x))) : ObjectHandle{};
    }

    DescriptorScene& scene;
    AssetTypeHookRegistration registration;
    InnerLevel hlod;
    bool ready = false;

private:
    bool AddGrid(LevelHlodData& data) noexcept {
        auto grid = scene.env.names.TryIntern("Main:Hlod0");
        auto source = scene.env.names.TryIntern("Main");
        if (!grid || !source) {
            return false;
        }

        HlodGridRecord record;
        record.grid.name = grid.Value();
        record.grid.cellSize = HlodCellSize;
        record.grid.loadingRange = HlodLoadingRange;
        // 굽기는 HLOD 격자를 늘 클라이언트 전용으로 정한다. 쿠킹은 이것까지 견준다.
        record.grid.clientOnlyVisible = true;
        record.sourceGrid = source.Value();
        record.sourceLoadingRange = DefaultStreamingLoadingRange;
        data.publishId = Guid{0x5055424cull, 1};
        return data.grids.TryPushBack(record).IsOk();
    }

    static bool HasCell(const LevelHlodData& data, const Guid& cell) noexcept {
        for (const HlodCellRecord& record : data.cells) {
            if (record.cell == cell) {
                return true;
            }
        }

        return false;
    }

    bool AddCell(LevelHlodData& data, const Guid& cell) noexcept {
        HlodCellRecord record(scene.env.allocator);
        record.cell = cell;
        usize at = 0;
        while (at < data.cells.Size() && GuidLess(data.cells[at].cell, cell)) {
            ++at;
        }

        return data.cells.TryInsert(Move(record), at).IsOk();
    }
};

struct HlodSceneOwner {
    explicit HlodSceneOwner(const char* name) noexcept : owned(name) {
    }

    DescriptorScene owned;
};

// 자기 장면을 가진 굽기 결과다.
struct HlodCookScene : HlodSceneOwner, HlodBakeScene {
    explicit HlodCookScene(const char* name) noexcept : HlodSceneOwner(name), HlodBakeScene(owned) {
    }
};

// 그리는 프로파일의 쿠킹이다.
inline CellCookOptions ClientOptions() noexcept {
    CellCookOptions options;
    options.draws = true;
    return options;
}

} // namespace rocks::level_hlod_test
