#pragma once

// World의 지형에 높이를 고치는 시험의 공용 틀이다(Docs/Design/Terrain 8.9.2절 — 에디터 데이터
// 빌드): 작은 지형 장면, 더한 edit layer, 되돌릴 수 있는 기록 sink. TerrainLayerHeightsTests와
// TerrainSculptStrokeTests가 쓴다.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Terrain/EditLayers/TerrainToolTargetType.h>
#include <TerrainTools/Edit/TerrainChangeRecord.h>
#include <TerrainTools/World/TerrainComponentOps.h>

#include "TerrainComponentOpsTestSupport.h"

namespace rocks::test::terrain_sculpt_world {

using namespace terrain_component_ops;

// 기록을 사본으로 쥐고 거꾸로 적용할 수 있는 sink다.
class UndoSink final : public TerrainChangeSink {
public:
    struct Held {
        TerrainChangeRecord where;
        Array<uint16> heights{TerrainAllocator()};
        bool exists = true;
    };

    Result<void> RecordChange(const TerrainChangeRecord& change) noexcept override {
        Held held;
        held.where = change;
        held.where.before16 = {};
        held.where.before8 = {};
        held.exists = change.planeExisted;
        if (auto appended = held.heights.TryAppend(change.before16); !appended) {
            return appended;
        }

        return records.TryPushBack(Move(held));
    }

    Result<void> RecordLayerEntry(const TerrainLayerEntryRecord& entry) noexcept override {
        (void)entry;
        return Result<void>::Success();
    }

    // 마지막 기록부터 앞 값을 되돌린다.
    void Undo(World& world) noexcept {
        for (usize index = records.Size(); index > 0; --index) {
            Held& held = records[index - 1];
            auto undone = world.With<TerrainComponent>(
                held.where.component, [&](TerrainComponent& component) noexcept {
                    return component.EditData() != nullptr &&
                           TerrainSwapChangeRect(*component.EditData(), held.where,
                                                 held.heights.View(), {}, held.exists)
                               .IsOk();
                });
            CHECK(undone);
            CHECK(undone && undone.Value());
        }

        records.Clear();
    }

    Array<Held> records{TerrainAllocator()};
};

// 7 quad component로 만든 지형 하나다. 첫 칸은 (0, 0)이고 edit layer는 하나다.
struct SculptScene {
    // hasPattern이면 PartsHeight 무늬, 아니면 높이 0이다.
    SculptScene(int32 countX, int32 countY, bool hasPattern) noexcept {
        if (!fixture.Ready()) {
            return;
        }

        TerrainCreateParams params = PartsParams(countX, countY);
        params.location = Vec3d(0.0, 0.0, OriginZ);
        Array<uint16> heights(TerrainAllocator());
        if (hasPattern && !PartsHeights(params.sizing, heights)) {
            return;
        }

        guid = PartsCreate(GetWorld(), params, heights.View());
        Array<PartsValues> values(TerrainAllocator());
        if (guid == Guid{} || !PartsRead(GetWorld(), guid, values)) {
            return;
        }

        base = values[0].layers[0].layerGuid;
        owner = PartsInfo(GetWorld(), guid)->Owner();
        ready = base != Guid{};
    }

    World& GetWorld() noexcept {
        return *fixture.world;
    }

    TerrainWorldSubsystem& Subsystem() noexcept {
        return *fixture.Subsystem();
    }

    // 맨 위에 표준 layer를 더하고 높이 alpha를 정한다. 실패하면 빈 Guid다.
    Guid AddLayer(float alpha) noexcept {
        TerrainSettings settings(TerrainAllocator());
        TerrainDiscardChangeSink discard;
        auto made = CreateTerrainEditLayer(
            GetWorld(), owner, ObjectTypeIdOf<TerrainStandardLayer>(), Name{}, settings, discard);
        if (!made || !SetTerrainEditLayerAlpha(GetWorld(), owner, made.Value(),
                                               TerrainToolTargetType::Heightmap, alpha)) {
            return Guid{};
        }

        return PartsMerge(GetWorld(), guid) ? made.Value() : Guid{};
    }

    bool RemoveComponent(IntVec2 key) noexcept {
        const ObjectHandle removed[] = {PartsComponent(GetWorld(), guid, key)};
        TerrainDiscardChangeSink discard;
        return RemoveTerrainComponents(GetWorld(), guid, removed, discard).IsOk() &&
               PartsMerge(GetWorld(), guid);
    }

    // layer의 정점 하나다. 정점을 가진 component가 없으면 0이다.
    uint16 LayerHeight(const Guid& layer, int32 x, int32 y) noexcept {
        return ReadOne(x, y, [&](const TerrainEditData& data, Span<uint16> out) noexcept {
            return data.ReadHeights(layer, {IntVec2(x, y), IntVec2(x, y)}, out);
        });
    }

    uint16 MergedHeight(int32 x, int32 y) noexcept {
        return ReadOne(x, y, [&](const TerrainEditData& data, Span<uint16> out) noexcept {
            return data.ReadMergedHeights({IntVec2(x, y), IntVec2(x, y)}, out);
        });
    }

    static constexpr double OriginZ = 50.0;

    TerrainTestLogs logs;
    TerrainTestWorld fixture{WorldKind::Editor, true, true};
    Guid guid;
    Guid base;
    ObjectHandle owner{};
    bool ready = false;

private:
    template <class Read>
    uint16 ReadOne(int32 x, int32 y, Read&& read) noexcept {
        TerrainDiscardChangeSink discard;
        auto edit =
            TerrainWorldEdit::Open(GetWorld(), guid, {IntVec2(x, y), IntVec2(x, y)}, discard);
        CHECK(edit);
        if (!edit) {
            return 0;
        }

        uint16 value = 0;
        auto done = read(edit.Value().Data(), Span<uint16>(&value, 1));
        CHECK(done);
        return done && done.Value().skippedVertices == 0 ? value : uint16{0};
    }
};

} // namespace rocks::test::terrain_sculpt_world

#endif // ROCKS_WITH_EDITOR_DATA
